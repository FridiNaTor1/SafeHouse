// Animation playback: the level's animations (native tables, read in place) and their sampling (see anim.h).
#include "anim.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "../diagnostics.h"

namespace world {

namespace {
std::string fixedName(const hp::Cooked& c, const hp::CookedChunk& h, size_t at, size_t len) {
    if (h.payloadSize() < at + 1) return {};
    const char* p = reinterpret_cast<const char*>(&c.raw[h.payloadOffset() + at]);
    return std::string(p, strnlen(p, std::min<size_t>(len, h.payloadSize() - at)));
}
}  // namespace

// ---------------------------------------------------------------- AnimClip
void AnimClip::Sample(float t, std::vector<Qs>& tracks, std::vector<float>* floats) const {
    t = std::clamp(t, 0.0f, duration);
    view.sample(t, tracks, floats);
}

const std::vector<int>& AnimClip::BoneMap(const hp::hk::Skeleton& sk) const {
    for (const auto& [s, m] : m_boneMaps)
        if (s == &sk) return m;
    std::vector<int> map(size_t(view.h.numTracks), -1);
    for (size_t t = 0; t < map.size(); ++t) {
        if (t < trackNames.size() && !trackNames[t].empty()) {
            for (size_t k = 0; k < sk.bones.size(); ++k) {
                if (sk.bones[k] == trackNames[t]) {
                    map[t] = int(k);
                    break;
                }
                if (map[t] < 0 && UnqualifiedBoneName(sk.bones[k]) == trackNames[t]) map[t] = int(k);
            }
        } else if (t < trackToBone.size())
            map[t] = trackToBone[t];
    }
    m_boneMaps.emplace_back(&sk, std::move(map));
    return m_boneMaps.back().second;
}

std::array<float, 4> AnimClip::Motion(float t) const {
    if (motion.empty()) return {0, 0, 0, 0};
    const float f = duration > 0 ? std::clamp(t / duration, 0.0f, 1.0f) * float(motion.size() - 1) : 0.0f;
    const size_t i = std::min(size_t(f), motion.size() - 1), j = std::min(i + 1, motion.size() - 1);
    const float k = f - float(i);
    std::array<float, 4> out{};
    for (int c = 0; c < 4; ++c) out[size_t(c)] = motion[i][size_t(c)] + (motion[j][size_t(c)] - motion[i][size_t(c)]) * k;
    return out;
}

float AnimClip::Float(const std::vector<float>& floats, const char* slot, float def) const {
    for (size_t i = 0; i < floatSlots.size() && i < floats.size(); ++i)
        if (floatSlots[i] == slot) return floats[i];
    return def;
}

// ---------------------------------------------------------------- AnimLib
void AnimLib::Clear() {
    m_cooked = nullptr;
    m_anims.clear();
    m_skeletons.clear();
    m_skelChunks.clear();
    m_skeletonsRead = false;
}

void AnimLib::Index(const hp::Cooked& cooked) {
    Clear();
    m_cooked = &cooked;
    for (const auto& [prof, it] : cooked.items()) {
        if (it->children.size() != 2) continue;
        const hp::CookedChunk& h = it->children[0];
        if (it->name() == "HKAF" && h.name() == "HKAH") {
            Entry e;
            e.name = fixedName(cooked, h, 1, 64);
            e.data = &it->children[1];
            // the key the game finds it by: the hash of its name, or (an HKAH of 136+ bytes: a streamed FTD's
            // animation, Sly 4) the FTD directory's own hash at +132, which is the AnimSet's AnimName
            // (Murray_Combat_PunchCharge_SpinAttack_Start.anim.hkx is keyed Murray_Attack_SpinAttack_Start)
            uint32_t key = ape::HashName(e.name);
            if (h.payloadSize() >= 136) std::memcpy(&key, &cooked.raw[h.payloadOffset() + 132], 4);
            if (!e.name.empty()) m_anims.emplace(key, std::move(e));
        } else if (it->name() == "HKSF" && h.name() == "HKSH") {
            m_skelChunks.push_back({fixedName(cooked, h, 1, 64), &it->children[1]});
        }
    }
}

std::vector<std::string> AnimLib::Names() const {
    std::vector<std::string> out;
    for (const auto& [h, e] : m_anims) out.push_back(e.name);
    return out;
}

const AnimClip* AnimLib::Find(const std::string& name) { return Find(ape::HashName(name)); }

const AnimClip* AnimLib::Find(uint32_t nameHash) {
    auto it = m_anims.find(nameHash);
    if (it == m_anims.end() || !m_cooked) return nullptr;
    Entry& e = it->second;
    if (e.tried) return e.clip.get();
    e.tried = true;
    const hp::CookedChunk& d = *e.data;
    const auto view = hp::hkn::AnimView::open(m_cooked->raw, d.payloadOffset(), d.payloadSize());
    if (!view) {
        if (!hp::hkn::isNative(m_cooked->raw.data() + d.payloadOffset(), d.payloadSize())) ape::Log("anim: %s: not in the native form (reinstall)", e.name.c_str());
        return nullptr;   // (an animation the install could not convert: the runtime cannot play it)
    }
    const uint8_t* blob = m_cooked->raw.data() + d.payloadOffset();
    const hp::hkn::Header hd = *hp::hkn::header(blob, d.payloadSize());
    const hp::hkn::AnimHeader& h = view->h;
    auto c = std::make_unique<AnimClip>();
    c->name = e.name;
    c->view = *view;
    c->skeletonName = hp::hkn::str(blob, hd, h.skeletonName);
    c->duration = h.duration;
    c->trackToBone.resize(h.bindingCount);
    for (uint32_t i = 0; i < h.bindingCount; ++i) c->trackToBone[i] = hp::hkn::rd<int32_t>(blob + h.bindings + i * 4);
    c->trackNames.resize(h.trackNameCount);
    for (uint32_t i = 0; i < h.trackNameCount; ++i)
        c->trackNames[i] = hp::hkn::str(blob, hd, hp::hkn::rd<hp::hkn::TrackName>(blob + h.trackNames + i * 8).name);
    c->motion.resize(h.motionCount);
    if (h.motionCount) std::memcpy(c->motion.data(), blob + h.motion, size_t(h.motionCount) * 16);
    if (auto sk = hp::hkn::readSkeleton(blob, d.payloadSize())) {
        c->skeleton = std::make_unique<hp::hk::Skeleton>(std::move(*sk));
        c->floatSlots = c->skeleton->floatSlots;
    }
    e.clip = std::move(c);
    return e.clip.get();
}

const hp::hk::Skeleton* AnimLib::Skeleton(const std::string& name) {
    if (!m_skeletonsRead && m_cooked) {
        m_skeletonsRead = true;
        for (const auto& [hname, d] : m_skelChunks) {
            auto sk = hp::hkn::readSkeleton(m_cooked->raw.data() + d->payloadOffset(), d->payloadSize());
            if (!sk) {
                if (!hp::hkn::isNative(m_cooked->raw.data() + d->payloadOffset(), d->payloadSize()))
                    ape::Log("anim: skeleton %s: not in the native form (reinstall)", hname.c_str());
                continue;
            }
            auto p = std::make_unique<hp::hk::Skeleton>(std::move(*sk));
            const uint32_t h = ape::HashName(p->name), hh = ape::HashName(hname);
            if (!m_skeletons.count(hh)) m_skeletons.emplace(hh, std::make_unique<hp::hk::Skeleton>(*p));
            if (!m_skeletons.count(h)) m_skeletons.emplace(h, std::move(p));
        }
    }
    auto it = m_skeletons.find(ape::HashName(name));
    if (it == m_skeletons.end() && clipSkeletons && !name.empty()) {
        const uint32_t h = ape::HashName(name);
        std::vector<uint32_t> keys;
        for (const auto& [k, e] : m_anims) keys.push_back(k);
        for (uint32_t k : keys) {
            const AnimClip* c = Find(k);
            if (!c || !c->skeleton) continue;
            if (ape::HashName(c->skeletonName) != h && ape::HashName(c->skeleton->name) != h) continue;
            it = m_skeletons.emplace(h, std::make_unique<hp::hk::Skeleton>(*c->skeleton)).first;
            break;
        }
        if (it == m_skeletons.end()) m_skeletons.emplace(h, nullptr);   // (looked for once)
        it = m_skeletons.find(h);
    }
    return it == m_skeletons.end() ? nullptr : it->second.get();
}

// ---------------------------------------------------------------- AnimPlayer
void AnimPlayer::Play(const AnimClip* c, float s, float blendSeconds, EndState e, bool motion, float startTime) {
    clip = c;
    speed = s;
    end = e;
    extractMotion = motion;
    accumulateMotion = false;
    done = false;
    // a negative speed plays from the end back to the start (speed -1000: the clip's first frame at once)
    time = c ? (s < 0 ? c->duration - startTime : startTime) : 0;
    loopOffset = 0;
    blend = std::max(0.0f, blendSeconds);
    blendTime = 0;
}

bool AnimPlayer::Advance(float dt) {
    if (blend > 0 && blendTime < blend) blendTime = std::min(blend, blendTime + dt);
    if (!clip || done) return false;
    const float d = clip->duration;
    time += dt * speed;
    if (end == EndState::Loop && d > 0) {
        const float unwrapped = time;
        time = std::fmod(time, d);
        if (time < 0) time += d;
        loopOffset += unwrapped - time;
        return false;
    }
    if ((speed >= 0 && time >= d) || (speed < 0 && time <= 0)) {
        time = std::clamp(time, 0.0f, d);
        done = true;
        return true;
    }
    return false;
}

Qs Lerp(const Qs& a, const Qs& b, float t) {
    Qs o;
    for (int i = 0; i < 3; ++i) {
        o.t[size_t(i)] = a.t[size_t(i)] + (b.t[size_t(i)] - a.t[size_t(i)]) * t;
        o.s[size_t(i)] = a.s[size_t(i)] + (b.s[size_t(i)] - a.s[size_t(i)]) * t;
    }
    float dot = 0;
    for (int i = 0; i < 4; ++i) dot += a.r[size_t(i)] * b.r[size_t(i)];
    const float sb = dot < 0 ? -1.0f : 1.0f;
    float len = 0;
    for (int i = 0; i < 4; ++i) {
        o.r[size_t(i)] = a.r[size_t(i)] * (1 - t) + b.r[size_t(i)] * sb * t;
        len += o.r[size_t(i)] * o.r[size_t(i)];
    }
    len = std::sqrt(len);
    if (len > 0)
        for (auto& c : o.r) c /= len;
    return o;
}

}  // namespace world
