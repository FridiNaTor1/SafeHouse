// See sly_trophies.h. The message is made here as a finished picture, on a worker, with letters of its own
// (assets/trophies/names-latin.ttf, names-cjk.otf): the same look in all three games and in every language, whatever
// letters the game's font has, and one textured rectangle for the game's renderer.
#include "sly_trophies.h"
#include "sly_paint.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <deque>
#include <fstream>
#include <thread>
#include <tuple>
#include <vector>

#include "shadownet/tasks.h"
#include "shadownet/trophies.h"
#include "trophies.h"
#include "trophy_ui_internal.h"
#include "trophy_words.h"

namespace cane::trophies {
namespace {

using namespace paint;

// ---------------------------------------------------------------- the picture
struct Job {   // what a message says
    std::string game, head, name;
    int icon = -1;
};

constexpr Colour kPanel{22 / 255.f, 24 / 255.f, 30 / 255.f, 0.92f}, kEdge{78 / 255.f, 84 / 255.f, 98 / 255.f, 0.92f},
    kHead{176 / 255.f, 182 / 255.f, 194 / 255.f, 1.f}, kName{1, 1, 1, 1};

// s: pixels per unit; the message is 64 units high in a picture of 720
Picture make(const Job& job, float s, int maxWidth) {
    if (!fontsReady()) return {};
    const std::vector<int> head = codepoints(job.head);
    std::vector<int> name = codepoints(job.name);
    const float left = job.icon >= 0 ? 68 * s : 18 * s, right = 18 * s;
    const float room = std::max(float(maxWidth) - left - right, 60 * s);
    float sizeHead = 14 * s, sizeName = 21 * s;
    if (const float w = widthOf(head, sizeHead); w > room) sizeHead *= room / w;
    if (const float w = widthOf(name, sizeName); w > room) {
        sizeName = std::max(sizeName * room / w, 15 * s);
        if (widthOf(name, sizeName) > room) {
            const std::vector<int> dots = codepoints("...");
            while (!name.empty() && widthOf(name, sizeName) + widthOf(dots, sizeName) > room) name.pop_back();
            name.insert(name.end(), dots.begin(), dots.end());
        }
    }
    const float text = std::max(widthOf(head, sizeHead), widthOf(name, sizeName));
    const int w = int(std::ceil(left + text + right)), h = int(std::ceil(64 * s));
    Canvas canvas(w, h);
    const float line = std::max(1.f, 1.25f * s);
    canvas.box(0, 0, float(w), float(h), 12 * s, kEdge);
    canvas.box(line, line, float(w) - line, float(h) - line, 12 * s - line, {kPanel.r, kPanel.g, kPanel.b, 1});
    for (float& v : canvas.p) v *= kPanel.a;
    if (const Set set = SetOf(job.game); job.icon >= 0) icon(canvas, decode(set.sheet, set.sheetSize), job.icon, std::round(8 * s), std::round(7 * s), std::round(50 * s));
    draw(canvas, head, left, 25 * s, sizeHead, kHead);
    draw(canvas, name, left, 48 * s, sizeName, kName);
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
    page::Close();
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
const std::string& detail::Game() { return S().host.game; }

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
namespace {
void savePam(const std::filesystem::path& file, int w, int h, const std::vector<uint8_t>& rgba) {
    std::ofstream f(file, std::ios::binary);
    f << "P7\nWIDTH " << w << "\nHEIGHT " << h << "\nDEPTH 4\nMAXVAL 255\nTUPLTYPE RGB_ALPHA\nENDHDR\n";
    f.write(reinterpret_cast<const char*>(rgba.data()), std::streamsize(rgba.size()));
}
// (the page over a grey picture, its rectangles' pixels taken without a filter)
void savePage(const std::filesystem::path& file, const page::Drawing& d, int w, int h) {
    std::vector<uint8_t> out(size_t(w) * size_t(h) * 4, 128);
    for (const page::Quad& q : d.quads)
        for (int y = int(q.y0); y < int(q.y1) && !q.sign; ++y)
            for (int x = int(q.x0); x < int(q.x1); ++x) {
                const float fx = (float(x) + 0.5f - q.x0) / (q.x1 - q.x0), fy = (float(y) + 0.5f - q.y0) / (q.y1 - q.y0);
                const int u = std::clamp(int((q.u0 + (q.u1 - q.u0) * fx) * float(d.width)), 0, d.width - 1);
                const int v = std::clamp(int((q.v0 + (q.v1 - q.v0) * fy) * float(d.height)), 0, d.height - 1);
                const uint8_t* s = d.rgba + (size_t(v) * size_t(d.width) + size_t(u)) * 4;
                uint8_t* t = &out[(size_t(y) * size_t(w) + size_t(x)) * 4];
                const int a = s[3] * q.c[3] / 255;
                for (int c = 0; c < 3; ++c) t[c] = uint8_t((s[c] * q.c[c] / 255 * a + t[c] * (255 - a)) / 255);
                t[3] = 255;
            }
    savePam(file, w, h, out);
}
}  // namespace

bool SelfTest(const std::filesystem::path& scratch, const std::filesystem::path& pictures) {
    bool ok = true;
    auto check = [&](bool c, const char* what) {
        if (!c) std::fprintf(stderr, "sly trophies selftest FAILED: %s\n", what), ok = false;
    };
    std::error_code ec;
    std::filesystem::remove_all(scratch, ec);
    if (!pictures.empty()) std::filesystem::create_directories(pictures, ec);
    check(fontsReady(), "the fonts");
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
            for (const auto* texts : {&t.name, &t.detail})
                for (const auto& [code, text] : *texts)
                    for (int cp : codepoints(text)) check(cp < 0x20 || haveLetter(cp), "a letter of a name or text");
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
        // the page: in every language and shape every text is there and nothing leaves the picture
        for (const Words& w : kWords) {
            language = w.code;
            for (const auto [width, height, touch] : {std::tuple{1920, 1080, false}, {960, 720, false}, {3840, 1080, false}, {3120, 1440, true}}) {
                if (width != 1920 && language != "de" && language != "ja") continue;
                page::Open();
                const page::Drawing* d = nullptr;
                for (int i = 0; i < 20000 && !(d = page::Draw(width, height, touch)); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(1));
                check(d && d->width <= 4096 && d->height <= 4096 && d->quads.size() > 60, "the page's picture");
                if (!d) break;
                const unsigned made = d->serial;
                const float left = touch ? 330.f / 720.f * float(height) : 0, right = float(width) - left;
                int steps = 0;
                do {
                    d = page::Draw(width, height, touch);
                    for (size_t i = 1; i < d->quads.size(); ++i) {   // (the first: the whole picture made darker)
                        const page::Quad& q = d->quads[i];
                        check(q.x0 >= left && q.x1 <= right && q.y0 >= 0 && q.y1 <= float(height) && q.x0 <= q.x1, "inside the picture");
                    }
                    page::Input in;
                    in.move = 6;
                    if (page::Update(0, in) != page::Did::Moved) break;
                } while (++steps < 20);
                check(steps == 6 && d->serial == made, "36 rows, all in one picture");
                if (!pictures.empty()) savePage(pictures / ("page-" + std::string(game) + "-" + w.code + "-" + std::to_string(width) + ".pam"), *d, width, height);
                page::Input in;
                in.close = true;
                check(page::Update(0, in) == page::Did::Closed && !page::IsOpen(), "the page closes");
            }
        }
        language = "en";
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
                savePam(pictures / (std::string(game) + "-" + w.code + ".pam"), p.w, p.h, p.rgba);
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
