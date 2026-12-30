#include "story_api.h"
#include "story_wave.h"
#include "command_session.h"
#include "../audio.h"
#include "../../tools/SlyForgeSDK/guest/include/sly/story.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>

namespace slyforge::commands::storyApi {
namespace {
namespace sound = sly::audio;
namespace talk = sly::dialogue;
namespace film = sly::timeline;
using Handle = uint64_t;

// All access, including removal on reload, happens on the game thread.
Data* foreground{};
unsigned liveVoices{};
constexpr unsigned MaxVoices = 16;
constexpr float MaxCoord = 1e6f;

bool validPosition(sound::Position p) {
    return std::abs(p.x) <= MaxCoord && std::abs(p.y) <= MaxCoord && std::abs(p.z) <= MaxCoord;
}
template<size_t N> bool label(const char (&value)[N], bool optional = false) {
    for (size_t i = 0; i < N; ++i) {
        if (!value[i]) return i != 0 || optional;
        if (value[i] < 32 || value[i] > 126 || value[i] == '&') return false;
    }
    return false;
}
template<class T> T read(const void* in) {
    T result;
    std::memcpy(&result, in, sizeof result);
    return result;
}
template<class T> Status send(void* out, unsigned size, const T& value) {
    if (!out || size != sizeof value) return Status::Invalid;
    std::memcpy(out, &value, size);
    return Status::Ok;
}

struct Voice {
    CPcmStream sink;
    Wave wave{};
    std::vector<int16_t> pcm;
    Handle id{};
    sound::State state{};
    sound::Emitter emitter{};
    float fadeDuration{};
    unsigned cursor{};
    bool paused{};
    Voice() { ++liveVoices; }
    ~Voice() {
        std::lock_guard lock(g_mtxSound);
        sink.Close();
        --liveVoices;
    }

    // Queue at most 4 x 50 ms. Even a one-sample loop is expanded with
    // logarithmically many copies rather than repeated calls to the mixer.
    bool fill() {
        const unsigned block = wave.rate / 20;
        for (int i = 0; i < CPcmStream::kcBuffer && sink.FCanPush(); ++i) {
            if (cursor >= wave.frames) break;
            const auto left = wave.frames - cursor;
            const auto* start = pcm.data() + cursor * wave.channels;
            if (state.looping && left < block) {
                std::array<int16_t, 4800> buffer;
                std::copy_n(start, left * wave.channels, buffer.data());
                // Finish one rotated period, then double the complete prefix.
                const auto head = std::min(cursor, block - left);
                std::copy_n(pcm.data(), head * wave.channels, buffer.data() + left * wave.channels);
                unsigned count = left + head;
                while (count < block) {
                    const auto n = std::min(count, block - count);
                    std::copy_n(buffer.data(), n * wave.channels, buffer.data() + count * wave.channels);
                    count += n;
                }
                if (!sink.FPush(buffer.data(), block)) return false;
                cursor = (cursor + block) % wave.frames;
            } else {
                const auto n = std::min(block, left);
                if (!sink.FPush(start, n, !state.looping && n == left)) return false;
                cursor += n;
                if (state.looping && cursor == wave.frames) cursor = 0;
            }
        }
        return sink.CBufferQueued() > 0;
    }

    void mix(float gain, const CameraView* camera) {
        float pan{};
        if (fadeDuration) gain *= state.fadeRemaining / fadeDuration;
        if (emitter.radius) {
            if (!camera) gain = 0;
            else {
                const auto& c = *camera;
                const auto& p = emitter.position;
                const float dx = p.x-c.position.x, dy = p.y-c.position.y, dz = p.z-c.position.z;
                const auto d = std::sqrt(dx*dx + dy*dy + dz*dz);
                gain *= std::max(0.f, 1.f - d / emitter.radius);
                if (d > .001f) {
                    const auto& f = c.forward;
                    const auto& u = c.up;
                    pan = std::clamp(((f.y*u.z-f.z*u.y)*dx + (f.z*u.x-f.x*u.z)*dy +
                                      (f.x*u.y-f.y*u.x)*dz) / d, -1.f, 1.f);
                }
            }
        }
        state.left = gain * std::min(1.f, 1.f - pan);
        state.right = gain * std::min(1.f, 1.f + pan);
        sink.SetLevels(state.left, state.right);
    }

    bool advance(float dt, float gain, const CameraView* camera) {
        std::lock_guard lock(g_mtxSound);
        if (!dt) {
            if (!paused) sink.Stop();
            paused = true;
            return true;
        }
        if (fadeDuration && (state.fadeRemaining -= dt) <= 0) return false;
        if (!fill()) return false;
        state.seconds = float(sink.CFramePlayed() % wave.frames) / float(wave.rate);
        mix(gain, camera);
        if (paused) sink.Start();
        paused = false;
        return true;
    }
};

Status makeVoice(const Session& session, sound::Clip clip, Handle id, float offset, float gain,
                 std::unique_ptr<Voice>& out) {
    if (!clip.asset) { out.reset(); return Status::Ok; }
    const auto* bytes = session.assets.wave(clip.asset);
    if (!bytes) return Status::Stale;
    Wave wave;
    if (auto s = parseWave(*bytes, wave); s != Status::Ok) return s;
    const auto cursor = unsigned(offset * wave.rate);
    if (cursor >= wave.frames) { out.reset(); return Status::Ok; }
    if (liveVoices >= MaxVoices && !out) return Status::Limit;
    auto voice = std::make_unique<Voice>();
    voice->wave = wave;
    voice->pcm.resize(wave.frames * wave.channels);
    std::memcpy(voice->pcm.data(), bytes->data() + wave.offset, voice->pcm.size() * sizeof(int16_t));
    voice->id = id;
    voice->state = {clip.bus, clip.loop, offset, gain, gain, 0};
    voice->cursor = cursor;
    std::lock_guard lock(g_mtxSound);
    if (!voice->sink.FOpen(wave.channels, wave.rate) || !voice->fill()) return Status::NotReady;
    voice->mix(gain, nullptr);
    out = std::move(voice);
    out->sink.Start();
    return Status::Ok;
}

Status checkScript(const Session& session, const talk::Script& script) {
    if (!script.id || !script.count || script.count > 5) return Status::Invalid;
    unsigned reachable = 1;
    for (unsigned i = 0; i < script.count; ++i) {
        const auto& n = script.nodes[i];
        if (!(reachable & (1u << i)) || !label(n.speaker) || !label(n.line) ||
            !label(n.continuation, true) || n.count > 2) return Status::Invalid;
        if (n.speech) {
            if (!(session.rights & AudioWrite)) return Status::Denied;
            if (!session.assets.wave(n.speech)) return Status::Stale;
        }
        for (unsigned j = 0; j < n.count; ++j) {
            const auto& option = n.options[j];
            if (!label(option.text)) return Status::Invalid;
            if (option.next == talk::End) continue;
            if (option.next <= i || option.next >= script.count) return Status::Invalid;
            reachable |= 1u << option.next;
        }
    }
    return Status::Ok;
}

Status checkTrack(const Session& session, const film::Track& track) {
    const auto& b = track.bindings;
    if (!(session.base & CameraWrite) || (b.music && !(session.rights & AudioWrite)) ||
        (b.animation && !(session.rights & AnimationWrite))) return Status::Denied;
    if (b.music && !session.assets.wave(b.music)) return Status::Stale;
    if (!track.id || !track.count || track.count > 10 || !(track.duration > 0 && track.duration <= 300) ||
        track.keys[0].at != 0 || !validPosition(b.origin) || b.reserved) return Status::Invalid;
    unsigned events{};
    float previous = -1;
    for (unsigned i = 0; i < track.count; ++i) {
        const auto& k = track.keys[i];
        const auto& p = k.position;
        const auto& o = b.origin;
        if (!(k.at > previous && k.at <= track.duration && k.fovY >= 20 && k.fovY <= 110 &&
              std::abs(k.pitch) <= 89 && std::abs(k.yaw) <= 360) || k.interpolation > film::Ease ||
            !validPosition(p) || !validPosition({p.x+o.x, p.y+o.y, p.z+o.z}) || !label(k.subtitle, true) ||
            (k.event & (k.event-1u)) || (events & k.event)) return Status::Invalid;
        events |= k.event;
        previous = k.at;
    }
    return (track.onSkip & ~events) ? Status::Invalid : Status::Ok;
}

CameraView pose(const film::Track& track, unsigned key, float t) {
    const auto& a = track.keys[key];
    const auto& b = track.keys[std::min(key+1, track.count-1)];
    float u = a.at == b.at || a.interpolation == film::Cut ? 0.f : (t-a.at)/(b.at-a.at);
    if (a.interpolation == film::Ease) u = u*u*(3.f-2.f*u);
    auto lerp = [u](float x, float y) { return x + (y-x)*u; };
    const auto& origin = track.bindings.origin;
    const auto& x = a.position;
    const auto& y = b.position;
    constexpr float radians = 0.01745329252f;
    const auto yaw = (a.yaw + u * std::remainder(b.yaw-a.yaw, 360.f)) * radians;
    const auto pitch = lerp(a.pitch, b.pitch) * radians;
    return {{lerp(x.x+origin.x, y.x+origin.x), lerp(x.y+origin.y, y.y+origin.y),
             lerp(x.z+origin.z, y.z+origin.z)},
            {std::cos(yaw)*std::cos(pitch), std::sin(yaw)*std::cos(pitch), std::sin(pitch)},
            {-std::cos(yaw)*std::sin(pitch), -std::sin(yaw)*std::sin(pitch), std::cos(pitch)},
            lerp(a.fovY, b.fovY)};
}
} // namespace

struct Data {
    Session* owner{};
    std::array<std::unique_ptr<Voice>, 4> voices;
    std::unique_ptr<Voice> soundtrack;
    float gains[3]{1.f, 1.f, 1.f};
    talk::Script script{};
    talk::State dialog{};
    film::Track track{};
    film::State playback{};
    Handle conversation{}, sequence{}, camera{};
    ui::Canvas overlay{};
    unsigned pressed{};
    bool unavailable{};
    float idle{};

    ~Data() { if (foreground == this) foreground = nullptr; }
    Voice* find(Handle handle) const {
        for (const auto& voice : voices) if (voice && voice->id == handle) return voice.get();
        return nullptr;
    }
    void render() {
        overlay.reset(true);
        if (dialog.active) {
            const auto& node = script.nodes[dialog.node];
            overlay.rect(42, 256, 556, 153, 0x101930f3);
            overlay.rect(42, 256, 4, 153, 0x60dcdaff);
            overlay.label(60, 267, 450, 18, node.speaker, 0x88f2eaff);
            overlay.label(60, 290, 516, 16, node.line);
            if (*node.continuation) overlay.label(60, 310, 516, 16, node.continuation);
            for (unsigned j = 0; j < node.count; ++j) {
                const int y = 335 + 28 * int(j);
                const bool on = j == dialog.highlight;
                overlay.rect(58, y, 415, 25, on ? 0xf6d876ff : 0x273753ff);
                overlay.label(70, y + 4, 392, 16, node.options[j].text, on ? 0x121934ff : 0xffffffffu);
                if (on) overlay.button(480, y + 2, ui::Confirm);
            }
            if (!node.count) overlay.button(58, 366, ui::Confirm);
            overlay.button(544, 366, ui::Back);
        } else {
            const auto& key = track.keys[playback.key];
            // Keep the stock health emblem clear at every aspect ratio.
            overlay.rect(0, 394, 640, 54, 0x040712ff);
            if (*key.subtitle) overlay.label(44, 402, 492, 17, key.subtitle);
            overlay.button(552, 401, ui::Back);
            overlay.bar(44, 428, 544, 3, int(100 * playback.seconds / track.duration), 0x60dcdaff);
        }
    }
    void release() {
        foreground = nullptr;
        pressed = 0;
        unavailable = false;
        soundtrack.reset();
        dialog.active = 0;
    }
    Status select(Session& session, unsigned option) {
        const auto& node = script.nodes[dialog.node];
        if (option >= node.count) return Status::Invalid;
        const auto next = node.options[option].next;
        if (next != talk::End) {
            const auto speech = script.nodes[next].speech;
            if (speech && !(session.rights & AudioWrite)) return Status::Denied;
            if (auto s = makeVoice(session, {speech, sound::Speech, 0}, conversation, 0.f,
                                   gains[sound::Speech], soundtrack); s != Status::Ok) return s;
            dialog.node = next;
            dialog.highlight = 0;
            idle = 0;
            render();
        } else release();
        dialog.chosen = option;
        return Status::Ok;
    }
    void finish(Session& session, film::Outcome reason) {
        if (reason == film::Skipped) {
            playback.events |= track.onSkip;
            playback.seconds = track.duration;
            playback.key = track.count-1;
        }
        playback.outcome = reason;
        if (camera && session.host) session.host->releaseTimelineCamera(session.who, camera);
        if (track.bindings.animation) session.animation.seek(session, track.bindings.animation, 0.f, false);
        camera = 0;
        release();
    }
    Status seek(Session& session, float at, bool reposition) {
        unsigned key = 0;
        while (key+1 < track.count && track.keys[key+1].at <= at) ++key;
        auto s = session.host->setCamera(session.who, camera, pose(track, key, at));
        const auto& b = track.bindings;
        if (s == Status::Ok && b.animation) s = session.animation.seek(session, b.animation, at, true);
        if (s == Status::Ok && reposition)
            s = makeVoice(session, {b.music, sound::Music, 0}, sequence, at, gains[sound::Music], soundtrack);
        if (s != Status::Ok) {
            finish(session, film::Interrupted);
            return s;
        }
        playback.seconds = at;
        playback.key = key;
        // A monotonic set lets a guest detect each event exactly once across
        // repeated reads, scrubs and skips by comparing to its prior snapshot.
        for (unsigned i = 0; i <= key; ++i) playback.events |= track.keys[i].event;
        render();
        return Status::Ok;
    }
    void advanceScene(Session& session, float dt) {
        const auto buttons = pressed;
        pressed = 0;
        if (dialog.active) {
            idle += dt;
            if (unavailable || idle > 90 || (buttons & ui::Back) || !(session.rights & DialogueWrite)) {
                release();
                return;
            }
            const auto count = script.nodes[dialog.node].count;
            if ((buttons & (ui::Up | ui::Down)) && count == 2) {
                dialog.highlight ^= 1;
                idle = 0;
                render();
            }
            if (buttons & ui::Confirm) {
                if (!count || select(session, dialog.highlight) != Status::Ok) release();
            }
        } else {
            if (unavailable || !(session.rights & CinematicWrite) ||
                (track.bindings.animation && !(session.rights & AnimationWrite)) ||
                (track.bindings.music && !(session.rights & AudioWrite))) {
                finish(session, film::Interrupted);
                return;
            }
            if (buttons & ui::Back) {
                finish(session, film::Skipped);
                return;
            }
            const auto t = std::min(track.duration, playback.seconds + dt);
            if (seek(session, t, false) == Status::Ok && t >= track.duration) finish(session, film::Finished);
        }
    }
};

bool modal() { return foreground != nullptr; }
const ui::Canvas* canvas() { return foreground ? &foreground->overlay : nullptr; }
void sample(const ui::Input& input) {
    if (!foreground) return;
    if (!input.available) foreground->unavailable = true;
    foreground->pressed |= input.pressed;
}

namespace {
Status check(const Session& session, const Data* data, unsigned op, const void* input, unsigned bytes) {
    constexpr unsigned sizes[]{sizeof(sound::Clip), sizeof(sound::Emitter), sizeof(sound::Gain),
        sizeof(sound::Fade), sizeof(talk::Script), sizeof(talk::Selection), sizeof(Handle),
        sizeof(film::Track), sizeof(film::Scrub), sizeof(Handle), sizeof(Handle)};
    if (op < 300 || op > 310) return Status::Unsupported;
    if (!(session.rights & (op <= 303 ? AudioWrite : op <= 306 ? DialogueWrite : CinematicWrite)))
        return Status::Denied;
    if (!input || bytes != sizes[op-300]) return Status::Invalid;
    switch (op) {
    case 300: {
        const auto in = read<sound::Clip>(input);
        if (!in.asset || in.bus > sound::Speech || in.loop > 1) return Status::Invalid;
        if (!session.assets.wave(in.asset)) return Status::Stale;
        if (liveVoices >= MaxVoices || (data && std::all_of(data->voices.begin(), data->voices.end(),
            [](const auto& voice) { return bool(voice); }))) return Status::Limit;
        return Status::Ok;
    }
    case 301: {
        const auto in = read<sound::Emitter>(input);
        if (!(session.base & CameraRead)) return Status::Denied;
        if (!validPosition(in.position) || !(in.radius >= 1 && in.radius <= MaxCoord)) return Status::Invalid;
        return data && data->find(in.voice) ? Status::Ok : Status::Stale;
    }
    case 302: {
        const auto in = read<sound::Gain>(input);
        return in.bus <= sound::Speech && in.value >= 0 && in.value <= 1 ? Status::Ok : Status::Invalid;
    }
    case 303: {
        const auto in = read<sound::Fade>(input);
        if (in.reserved || !(in.seconds >= 0 && in.seconds <= 10)) return Status::Invalid;
        const auto* voice = data ? data->find(in.voice) : nullptr;
        if (!voice) return Status::Stale;
        return voice->fadeDuration && in.seconds > 0 ? Status::Conflict : Status::Ok;
    }
    case 304: return foreground ? Status::Conflict : checkScript(session, read<talk::Script>(input));
    case 305:
    case 306: {
        if (!data || !data->dialog.active || data->conversation != read<Handle>(input)) return Status::Stale;
        if (op == 306) return Status::Ok;
        const auto in = read<talk::Selection>(input);
        if (in.reserved || in.option >= data->script.nodes[data->dialog.node].count) return Status::Invalid;
        return Status::Ok;
    }
    case 307: return foreground ? Status::Conflict : checkTrack(session, read<film::Track>(input));
    default:
        if (!data || !data->camera || data->sequence != read<Handle>(input)) return Status::Stale;
        if (op == 308) {
            const auto in = read<film::Scrub>(input);
            if (in.reserved || !(in.seconds >= 0 && in.seconds <= data->track.duration)) return Status::Invalid;
            if (data->track.bindings.music && !(session.rights & AudioWrite)) return Status::Denied;
            if (data->track.bindings.animation && !(session.rights & AnimationWrite)) return Status::Denied;
        }
        return Status::Ok;
    }
}
} // namespace

Store::Store() = default;
Store::~Store() { clear(); }
void Store::clear() {
    if (data && data->camera) data->finish(*data->owner, film::Interrupted);
    data.reset();
}

Status Store::prepare(Session& session, uint32_t op, const void* input, uint32_t n,
                      uint32_t m, std::vector<uint8_t>& bytes) {
    if (m != sizeof(Handle)) return Status::Invalid;
    if (auto s = check(session, data.get(), op, input, n); s != Status::Ok) return s;
    const auto* p = static_cast<const uint8_t*>(input);
    bytes.assign(p, p+n);
    // A native confirm can advance the graph between prepare and flush.
    if (op == 305) bytes.push_back(static_cast<uint8_t>(data->dialog.node));
    return Status::Ok;
}

Status Store::commit(Session& session, uint32_t op, const std::vector<uint8_t>& bytes, uint64_t ticket) {
    if (!ticket || bytes.empty() || bytes.size() > 1024) return Status::Invalid;
    const void* input = bytes.data();
    const auto n = static_cast<unsigned>(bytes.size()) - unsigned(op == 305);
    if (op == 305 && data && bytes.back() != data->dialog.node) return Status::Stale;
    if (auto s = check(session, data.get(), op, input, n); s != Status::Ok) return s;
    if (!session.host) return Status::NotReady;
    if (!data) {
        data = std::make_unique<Data>();
        data->owner = &session;
    }
    auto& d = *data;
    switch (op) {
    case 300: {
        const auto clip = read<sound::Clip>(input);
        for (auto& voice : d.voices)
            if (!voice) return makeVoice(session, clip, ticket, 0.f, d.gains[clip.bus], voice);
        return Status::Limit;
    }
    case 301: {
        const auto in = read<sound::Emitter>(input);
        CameraView view{};
        if (auto s = session.host->getCamera(session.who, view); s != Status::Ok) return s;
        auto& voice = *d.find(in.voice);
        voice.emitter = in;
        std::lock_guard lock(g_mtxSound);
        voice.mix(d.gains[voice.state.bus], &view);
        return Status::Ok;
    }
    case 302: {
        const auto in = read<sound::Gain>(input);
        CameraView view{};
        const bool listener = (session.base & CameraRead) &&
            session.host->getCamera(session.who, view) == Status::Ok;
        d.gains[in.bus] = in.value;
        std::lock_guard lock(g_mtxSound);
        for (auto& voice : d.voices)
            if (voice && voice->state.bus == in.bus) voice->mix(in.value, listener ? &view : nullptr);
        if (d.soundtrack && d.soundtrack->state.bus == in.bus) d.soundtrack->mix(in.value, nullptr);
        return Status::Ok;
    }
    case 303: {
        const auto in = read<sound::Fade>(input);
        for (auto& voice : d.voices) if (voice && voice->id == in.voice) {
            if (in.seconds == 0) voice.reset();
            else voice->fadeDuration = voice->state.fadeRemaining = in.seconds;
            return Status::Ok;
        }
        return Status::Stale;
    }
    case 304: {
        const auto script = read<talk::Script>(input);
        if (auto s = makeVoice(session, {script.nodes[0].speech, sound::Speech, 0}, ticket, 0.f,
                               d.gains[sound::Speech], d.soundtrack); s != Status::Ok) return s;
        d.script = script;
        d.conversation = ticket;
        d.dialog = {script.id, 0, 0, talk::End, 1};
        d.idle = 0;
        d.render();
        foreground = &d;
        return Status::Ok;
    }
    case 305: return d.select(session, read<talk::Selection>(input).option);
    case 306: d.release(); return Status::Ok;
    case 307: {
        if (auto s = session.host->acquireTimelineCamera(session.who, d.camera); s != Status::Ok) return s;
        d.track = read<film::Track>(input);
        d.sequence = ticket;
        d.playback = {d.track.id, 0, 0, film::Playing, 0.f};
        foreground = &d;
        try {
            const auto s = d.seek(session, 0.f, true);
            if (s != Status::Ok) d.sequence = 0;
            return s;
        } catch (...) {
            d.finish(session, film::Interrupted);
            d.sequence = 0;
            return Status::Internal;
        }
    }
    case 308:
        try { return d.seek(session, read<film::Scrub>(input).seconds, true); }
        catch (...) { d.finish(session, film::Interrupted); return Status::Internal; }
    case 309: d.finish(session, film::Skipped); return Status::Ok;
    case 310: d.finish(session, film::Stopped); return Status::Ok;
    default: return Status::Unsupported;
    }
}

Status Store::query(Session& session, uint32_t op, const void* input, uint32_t n, void* out, uint32_t m) {
    if (op < 315 || op > 317) return Status::Unsupported;
    if (!(session.rights & (op == 315 ? AudioWrite : op == 316 ? DialogueWrite : CinematicWrite)))
        return Status::Denied;
    constexpr unsigned sizes[]{sizeof(sound::State), sizeof(talk::State), sizeof(film::State)};
    if (!input || n != sizeof(Handle) || !out || m != sizes[op-315]) return Status::Invalid;
    auto id = read<Handle>(input);
    if (!data || !id) return Status::Stale;
    if (op == 315) {
        const auto* voice = data->find(id);
        if (voice) return send(out, m, voice->state);
    } else if (op == 316 && id == data->conversation) return send(out, m, data->dialog);
    else if (op == 317 && id == data->sequence) return send(out, m, data->playback);
    return Status::Stale;
}

void Store::tick(Session& session, float dt) {
    if (!data) return;
    if (!session.host) { clear(); return; }
    if (!std::isfinite(dt) || dt < 0.f) dt = 0.f;
    auto& d = *data;
    try {
        if (&d == foreground && (dt > 0 || d.unavailable || (d.pressed & ui::Back)))
            d.advanceScene(session, dt);
        if (d.soundtrack && (!(session.rights & AudioWrite) ||
            !d.soundtrack->advance(dt, d.gains[d.soundtrack->state.bus], nullptr))) d.soundtrack.reset();
        CameraView view{};
        bool sampled = false;
        for (auto& voice : d.voices) {
            if (!voice) continue;
            if (!(session.rights & AudioWrite)) { voice.reset(); continue; }
            if (voice->emitter.radius && !sampled && dt > 0 && (session.base & CameraRead)) {
                if (session.host->getCamera(session.who, view) != Status::Ok) view = {};
                sampled = true;
            }
            if (!voice->advance(dt, d.gains[voice->state.bus], view.fovY ? &view : nullptr)) voice.reset();
        }
    } catch (...) {
        // Device allocation failures must not strand input or camera ownership.
        clear();
    }
}
} // namespace slyforge::commands::storyApi
