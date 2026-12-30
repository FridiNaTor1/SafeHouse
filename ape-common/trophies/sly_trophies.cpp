// See sly_trophies.h. The message is made here as a finished picture, on a worker, with letters of its own
// (assets/trophies/names-latin.ttf, names-cjk.otf): the same look in all three games and in every language, whatever
// letters the game's font has, and one textured rectangle for the game's renderer.
#include "sly_trophies.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <deque>
#include <fstream>
#include <thread>
#include <vector>

#include "shadownet/tasks.h"
#include "shadownet/trophies.h"
#include "trophies.h"
#include "trophy_fonts.h"
#include "trophy_ui_internal.h"
#include "trophy_words.h"

#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#endif
// (private copies: the games have their own stb_image and stb_truetype, which these must not clash with)
#define STB_IMAGE_STATIC
#define STBI_ONLY_PNG
#define STBI_NO_STDIO
#define STB_IMAGE_IMPLEMENTATION
#include <stb/stb_image.h>
#define STBTT_STATIC
#define STB_TRUETYPE_IMPLEMENTATION
#include <stb/stb_truetype.h>
#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic pop
#endif

namespace cane::trophies {
namespace {

// ---------------------------------------------------------------- the picture
struct Picture {
    int w = 0, h = 0;
    std::vector<uint8_t> rgba;
};
struct Job {   // what a message says
    std::string game, head, name;
    int icon = -1;
};

struct Colour {
    float r, g, b, a;
};
constexpr Colour kPanel{22 / 255.f, 24 / 255.f, 30 / 255.f, 0.92f}, kEdge{78 / 255.f, 84 / 255.f, 98 / 255.f, 0.92f},
    kHead{176 / 255.f, 182 / 255.f, 194 / 255.f, 1.f}, kName{1, 1, 1, 1};

// (pixels as floats, alpha multiplied in, until the picture is finished)
struct Canvas {
    int w, h;
    std::vector<float> p;
    Canvas(int width, int height) : w(width), h(height), p(size_t(width) * size_t(height) * 4, 0.f) {}
    void put(int x, int y, const Colour& c, float cover) {
        if (x < 0 || y < 0 || x >= w || y >= h || cover <= 0) return;
        float* d = &p[(size_t(y) * size_t(w) + size_t(x)) * 4];
        const float a = c.a * std::min(cover, 1.f), k = 1 - a;
        d[0] = c.r * a + d[0] * k, d[1] = c.g * a + d[1] * k, d[2] = c.b * a + d[2] * k, d[3] = a + d[3] * k;
    }
    void box(float x0, float y0, float x1, float y1, float radius, const Colour& c) {
        const float cx = (x0 + x1) / 2, cy = (y0 + y1) / 2, hx = (x1 - x0) / 2 - radius, hy = (y1 - y0) / 2 - radius;
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                const float qx = std::fabs(float(x) + 0.5f - cx) - hx, qy = std::fabs(float(y) + 0.5f - cy) - hy;
                const float ox = std::max(qx, 0.f), oy = std::max(qy, 0.f);
                const float d = std::sqrt(ox * ox + oy * oy) + std::min(std::max(qx, qy), 0.f) - radius;
                put(x, y, c, 0.5f - d);
            }
    }
    Picture finish() const {
        Picture out{w, h, std::vector<uint8_t>(p.size())};
        for (size_t i = 0; i < p.size(); i += 4) {
            const float a = p[i + 3];
            for (int c = 0; c < 3; ++c) out.rgba[i + size_t(c)] = uint8_t(std::lround(std::clamp(a > 0 ? p[i + size_t(c)] / a : 0.f, 0.f, 1.f) * 255));
            out.rgba[i + 3] = uint8_t(std::lround(std::clamp(a, 0.f, 1.f) * 255));
        }
        return out;
    }
};

struct Fonts {
    stbtt_fontinfo latin{}, cjk{};
    bool ok = false;
    Fonts() {
        ok = stbtt_InitFont(&latin, cane_trophies_names_latin, 0) && stbtt_InitFont(&cjk, cane_trophies_names_cjk, 0);
    }
    const stbtt_fontinfo* of(int cp, int* glyph) const {
        for (const stbtt_fontinfo* f : {&latin, &cjk})
            if ((*glyph = stbtt_FindGlyphIndex(f, cp)) != 0) return f;
        return nullptr;
    }
};
std::vector<int> codepoints(const std::string& s) {
    std::vector<int> out;
    for (size_t i = 0; i < s.size();) {
        const uint8_t c = uint8_t(s[i]);
        const int n = c < 0x80 ? 1 : c >= 0xF0 ? 4 : c >= 0xE0 ? 3 : 2;
        int cp = n == 1 ? c : c & (0xFF >> (n + 1));
        for (int k = 1; k < n && i + size_t(k) < s.size(); ++k) cp = (cp << 6) | (uint8_t(s[i + size_t(k)]) & 0x3F);
        out.push_back(cp);
        i += size_t(n);
    }
    return out;
}
float widthOf(const Fonts& fonts, const std::vector<int>& text, float size) {
    float w = 0;
    for (int cp : text) {
        int g = 0, advance = 0, left = 0;
        const stbtt_fontinfo* f = fonts.of(cp, &g);
        if (!f) continue;
        stbtt_GetGlyphHMetrics(f, g, &advance, &left);
        w += float(advance) * stbtt_ScaleForMappingEmToPixels(f, size);
    }
    return w;
}
void draw(Canvas& canvas, const Fonts& fonts, const std::vector<int>& text, float x, float baseline, float size, const Colour& colour) {
    for (int cp : text) {
        int g = 0, advance = 0, left = 0;
        const stbtt_fontinfo* f = fonts.of(cp, &g);
        if (!f) continue;
        const float scale = stbtt_ScaleForMappingEmToPixels(f, size), x0 = std::floor(x);
        int w = 0, h = 0, ox = 0, oy = 0;
        if (uint8_t* bits = stbtt_GetGlyphBitmapSubpixel(f, scale, scale, x - x0, 0, g, &w, &h, &ox, &oy)) {
            for (int j = 0; j < h; ++j)
                for (int i = 0; i < w; ++i) canvas.put(int(x0) + ox + i, int(std::lround(baseline)) + oy + j, colour, bits[j * w + i] / 255.f);
            stbtt_FreeBitmap(bits, nullptr);
        }
        stbtt_GetGlyphHMetrics(f, g, &advance, &left);
        x += float(advance) * scale;
    }
}
// the picture of trophy `id` out of the sheet, `size` pixels wide, its left top corner at (x, y)
void drawIcon(Canvas& canvas, const std::string& game, int id, float x, float y, float size) {
    const Set set = SetOf(game);
    int w = 0, h = 0, n = 0;
    uint8_t* sheet = set.sheet ? stbi_load_from_memory(set.sheet, int(set.sheetSize), &w, &h, &n, 4) : nullptr;
    if (!sheet) return;
    const int cx = id % kSheetRow * kSheetCell, cy = id / kSheetRow * kSheetCell;
    if (id >= 0 && cx + kSheetCell <= w && cy + kSheetCell <= h) {
        constexpr int kSub = 4;   // (samples a side in a pixel)
        const float step = float(kSheetCell) / size;
        for (int j = 0; j < int(std::ceil(size)); ++j)
            for (int i = 0; i < int(std::ceil(size)); ++i) {
                float sum[4] = {};
                for (int k = 0; k < kSub * kSub; ++k) {
                    const int sx = std::min(int((float(i) + (float(k % kSub) + 0.5f) / kSub) * step), kSheetCell - 1);
                    const int sy = std::min(int((float(j) + (float(k / kSub) + 0.5f) / kSub) * step), kSheetCell - 1);
                    const uint8_t* s = sheet + (size_t(cy + sy) * size_t(w) + size_t(cx + sx)) * 4;
                    const float a = s[3] / 255.f;
                    for (int c = 0; c < 3; ++c) sum[c] += s[c] / 255.f * a;
                    sum[3] += a;
                }
                if (sum[3] <= 0) continue;
                canvas.put(int(x) + i, int(y) + j, {sum[0] / sum[3], sum[1] / sum[3], sum[2] / sum[3], sum[3] / (kSub * kSub)}, 1);
            }
    }
    stbi_image_free(sheet);
}

// s: pixels per unit; the message is 64 units high in a picture of 720
Picture make(const Job& job, float s, int maxWidth) {
    static const Fonts fonts;
    if (!fonts.ok) return {};
    const std::vector<int> head = codepoints(job.head);
    std::vector<int> name = codepoints(job.name);
    const float left = job.icon >= 0 ? 68 * s : 18 * s, right = 18 * s;
    const float room = std::max(float(maxWidth) - left - right, 60 * s);
    float sizeHead = 14 * s, sizeName = 21 * s;
    if (const float w = widthOf(fonts, head, sizeHead); w > room) sizeHead *= room / w;
    if (const float w = widthOf(fonts, name, sizeName); w > room) {
        sizeName = std::max(sizeName * room / w, 15 * s);
        if (widthOf(fonts, name, sizeName) > room) {
            const std::vector<int> dots = codepoints("...");
            while (!name.empty() && widthOf(fonts, name, sizeName) + widthOf(fonts, dots, sizeName) > room) name.pop_back();
            name.insert(name.end(), dots.begin(), dots.end());
        }
    }
    const float text = std::max(widthOf(fonts, head, sizeHead), widthOf(fonts, name, sizeName));
    const int w = int(std::ceil(left + text + right)), h = int(std::ceil(64 * s));
    Canvas canvas(w, h);
    const float line = std::max(1.f, 1.25f * s);
    canvas.box(0, 0, float(w), float(h), 12 * s, kEdge);
    canvas.box(line, line, float(w) - line, float(h) - line, 12 * s - line, {kPanel.r, kPanel.g, kPanel.b, 1});
    for (float& v : canvas.p) v *= kPanel.a;
    if (job.icon >= 0) drawIcon(canvas, job.game, job.icon, std::round(8 * s), std::round(7 * s), std::round(50 * s));
    draw(canvas, fonts, head, left, 25 * s, sizeHead, kHead);
    draw(canvas, fonts, name, left, 48 * s, sizeName, kName);
    return canvas.finish();
}

// ---------------------------------------------------------------- the messages
constexpr float kIn = 0.35f, kHold = 4.0f, kOut = 0.35f;
constexpr size_t kMostInARow = 4;   // more waiting than this: the rest as one number

struct Entry {
    std::vector<int> ids;
    bool fromSave = false;
};
struct State {
    Host host;
    bool started = false;
    bool grouping = false;      // (Give: the ids of one go are collected, not queued one by one)
    std::vector<int> group;
    std::deque<Entry> queue;    // the first is the one that is shown or made
    shadownet::Task<Picture> task;
    Picture picture;            // of queue.front() (empty: not made yet)
    int madeFor = 0;            // the picture height it was made for
    unsigned serial = 0;
    float t = 0;
    Line line;
};
State& S() {
    static State s;
    return s;
}
void nextEntry() {
    State& s = S();
    s.queue.pop_front();
    s.task.cancel();
    s.picture = {};
    s.t = 0;
}
Job jobOf(const Entry& e) {
    const State& s = S();
    const Words& words = WordsFor(ape::trophies::Language());
    Job job;
    job.game = s.host.game;
    if (e.ids.size() == 1) {
        job.icon = e.ids[0];
        const ape::trophies::Trophy* t = ape::trophies::Find(e.ids[0]);
        job.head = words.one;
        job.name = t ? ape::trophies::Name(*t) : std::string();
    } else {
        job.head = e.fromSave ? words.fromSave : words.many;
        job.name = words.number;
        job.name.replace(job.name.find("{}"), 2, std::to_string(e.ids.size()));
    }
    return job;
}
}  // namespace

// ---------------------------------------------------------------- the game's side
void Start(const Host& host) {
    State& s = S();
    if (s.started) return;
    s.host = host;
    ape::trophies::Config c;
    c.game = host.game;
    const Set set = SetOf(host.game);
    c.setText.assign(set.json ? set.json : "", set.jsonSize);
    c.userDir = host.userDir;
    c.language = host.language;
    c.component = host.component;
    ape::trophies::Init(c);
    s.started = true;
    detail::g_mark.store(0);
}
void Stop() {
    State& s = S();
    if (!s.started) return;
    s.started = false;
    ape::trophies::Shutdown();
    ape::trophies::detail::ClearPopups();
}
bool Started() { return S().started; }
void ShowMessages(bool on) {
    State& s = S();
    s.host.messages = on;
    if (!on) ape::trophies::detail::ClearPopups();
}

void detail::Give(Proof proof, bool fromSave) {
    State& s = S();
    std::vector<int> ids;
    for (int id = 1; id < kCount; ++id)
        if ((proof & Bit(id)) && !ape::trophies::Unlocked(id)) ids.push_back(id);
    if (ids.empty()) return;
    s.grouping = fromSave && ids.size() > 1;
    ape::trophies::UnlockAll(ids);
    s.grouping = false;
    if (!s.group.empty()) {
        // (the platinum, when the save proves all the others, has its own message after the number)
        const bool platinum = s.group.back() == 0;
        if (platinum) s.group.pop_back();
        if (s.host.messages && !s.group.empty()) s.queue.push_back({s.group, s.group.size() > 1});
        if (s.host.messages && platinum) s.queue.push_back({{0}, false});
        s.group.clear();
    }
}
void detail::Tick(float dt) { ape::trophies::Frame(dt); }

bool MessageWaiting() { return !S().queue.empty(); }

const Line* Message(float dt, int pictureHeight, int maxWidth, bool mayShow) {
    State& s = S();
    if (s.queue.empty() || !s.started) return nullptr;
    if (s.queue.size() > kMostInARow && s.picture.rgba.empty() && !s.task.running()) {
        // (many at once, e.g. everything unlocked in the debug menu: a number for all but a platinum at the end)
        Entry all;
        while (!s.queue.empty() && s.queue.front().ids != std::vector<int>{0}) {
            all.ids.insert(all.ids.end(), s.queue.front().ids.begin(), s.queue.front().ids.end());
            s.queue.pop_front();
        }
        s.queue.push_front(all);
    }
    if (!mayShow) {
        if (s.t > 0) {   // (interrupted: again from the start later, unless it was up long enough to be read)
            if (s.t > kIn + 1.5f) nextEntry();
            else s.t = 0;
        }
        return nullptr;
    }
    if (s.task.ready()) {
        s.picture = s.task.take();
        ++s.serial;
        if (s.picture.rgba.empty()) {   // (it could not be made)
            nextEntry();
            return nullptr;
        }
    }
    if (s.task.running()) return nullptr;
    if (s.picture.rgba.empty() || s.madeFor != pictureHeight) {
        s.madeFor = pictureHeight;
        const float scale = std::max(float(pictureHeight) / 720.f, 0.55f);
        s.task.start([job = jobOf(s.queue.front()), scale, maxWidth] { return make(job, scale, maxWidth); });
        return nullptr;
    }
    s.t += std::clamp(dt, 0.f, 0.1f);
    if (s.t >= kIn + kHold + kOut) {
        nextEntry();
        return nullptr;
    }
    const float in = std::min(s.t / kIn, 1.f), out = std::max((s.t - kIn - kHold) / kOut, 0.f);
    s.line.rgba = s.picture.rgba.data();
    s.line.width = s.picture.w, s.line.height = s.picture.h;
    s.line.serial = s.serial;
    s.line.slide = (1 - in) * (1 - in) * (1 - in) + out * out;
    s.line.alpha = std::min(1.f, in * 2) * (1 - out);
    return &s.line;
}

// ---------------------------------------------------------------- tests
bool SelfTest(const std::filesystem::path& scratch, const std::filesystem::path& pictures) {
    bool ok = true;
    auto check = [&](bool c, const char* what) {
        if (!c) std::fprintf(stderr, "sly trophies selftest FAILED: %s\n", what), ok = false;
    };
    std::error_code ec;
    std::filesystem::remove_all(scratch, ec);
    const Fonts fonts;
    check(fonts.ok, "the fonts");
    // the sets: 36 each, one platinum, every language of the program, every letter of every name drawable
    for (const char* game : {"sly1", "sly2", "sly3"}) {
        std::string language = "en";
        Host host;
        host.game = game, host.userDir = scratch / game, host.language = [&] { return language; };
        Start(host);
        check(ape::trophies::HaveData() && ape::trophies::Count() == kCount, "the set");
        for (const auto& t : ape::trophies::List()) {
            check((t.id == 0) == (t.grade == ape::trophies::Grade::Platinum) && t.pid == (t.id ? 0 : -1), "the platinum is 0");
            for (const Words& w : kWords) check(t.name.count(w.code) && t.detail.count(w.code), "a language");
            for (const auto& [code, name] : t.name)
                for (int cp : codepoints(name)) {
                    int g = 0;
                    if (!fonts.of(cp, &g)) check(false, "a letter of a name");
                }
        }
        // the mark: nothing without it, only what is new with it
        int asked = 0;
        auto prove = [&](Proof p) { return [&asked, p] { return ++asked, p; }; };
        Frame(0.f, prove(Bit(3)));
        check(asked == 0 && !ape::trophies::Unlocked(3), "nothing without a mark");
        Changed();
        Frame(0.f, prove(Bit(3) | Bit(0)));
        Frame(0.f, prove(~Proof(0)));
        check(asked == 1 && ape::trophies::Unlocked(3) && !ape::trophies::Unlocked(0) && ape::trophies::EarnedCount() == 1, "one new one");
        check(S().queue.size() == 1 && !S().queue[0].fromSave, "its message");
        // a loaded save: one message for all of it; a later change does not take its mark away
        SaveLoaded();
        Changed();
        Frame(0.f, prove(Bit(3) | Bit(4) | Bit(5) | Bit(6)));
        check(S().queue.size() == 2 && S().queue[1].fromSave && S().queue[1].ids.size() == 3, "one message for a save");
        SaveLoaded();
        Frame(0.f, prove(~Proof(0)));
        check(ape::trophies::EarnedCount() == kCount && S().queue.size() == 4 && S().queue[3].ids == std::vector<int>{0},
              "the platinum when all the others are there, by itself");
        // the messages one after the other; none while they may not show
        int shown = 0;
        unsigned serial = S().serial;
        for (int i = 0; i < 20000 && MessageWaiting(); ++i) {
            const Line* l = Message(0.05f, 720, 600, i % 40 < 30 || i > 400);
            if (l && l->serial != serial) serial = l->serial, ++shown;
            if (l) check(l->width <= 600 && l->height == 64 && l->alpha >= 0 && l->alpha <= 1, "a message's size");
            if (!l) std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        check(shown == 4 && !MessageWaiting(), "four messages");
        ShowMessages(false);
        Stop();
        // again: the file is kept, and nothing is given twice; with the messages off none is made
        Start(host);
        check(ape::trophies::EarnedCount() == kCount, "the file beside the saves");
        Stop();
        // pictures of the message, for a look
        if (!pictures.empty()) {
            std::filesystem::create_directories(pictures, ec);
            const Set set = SetOf(game);
            const auto j = shadownet::json::parse(set.json, set.json + set.jsonSize);
            for (const Words& w : kWords) {
                const Picture p = make({game, w.one, j["trophies"][34]["name"][w.code].get<std::string>(), 34}, 1.5f, 700);
                std::ofstream f(pictures / (std::string(game) + "-" + w.code + ".pam"), std::ios::binary);
                f << "P7\nWIDTH " << p.w << "\nHEIGHT " << p.h << "\nDEPTH 4\nMAXVAL 255\nTUPLTYPE RGB_ALPHA\nENDHDR\n";
                f.write(reinterpret_cast<const char*>(p.rgba.data()), std::streamsize(p.rgba.size()));
            }
        }
    }
    check(SetOf("sly4").json == nullptr, "no set for another game");
    std::filesystem::remove_all(scratch, ec);
    std::printf("sly trophies selftest: %s\n", ok ? "ok" : "FAILED");
    return ok;
}

}  // namespace cane::trophies

// ---------------------------------------------------------------- the store's side (trophies.cpp)
namespace ape::trophies::detail {
void QueuePopup(int id) {
    cane::trophies::State& s = cane::trophies::S();
    if (s.grouping) s.group.push_back(id);
    else if (s.host.messages) s.queue.push_back({{id}, false});
}
void PopupFrame(float) {}
void ClearPopups() {
    cane::trophies::State& s = cane::trophies::S();
    s.queue.clear();
    s.task.cancel();
    s.picture = {};
    s.t = 0;
}
void ReleaseUi() {}
void SetFonts(const std::vector<std::string>&) {}
}  // namespace ape::trophies::detail
