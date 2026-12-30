#pragma once
// Trophies of Sly 1, 2 and 3 (docs/TROPHIES.md): The Sly Collection's sets, which come with SafeHouse (assets/trophies),
// over the store that the Hackpack uses (trophies.h: the file beside the saves, the sync with the player's account).
//
// The game's part is small and the same in all three:
//   Start(host)          once the user folder is known; Stop() at the end
//   Changed()            wherever a value that a trophy looks at may have changed (coins, a task's state, ...): it only
//                        sets a mark, so it costs nothing and may be called from any thread
//   SaveLoaded()         a save became the current game: what it proves is given at once, as one message
//   Frame(dt, prove)     once per frame of the main loop, when the current game's state is the player's own (never while
//                        a menu looks into another save): only after a mark it asks prove() for the trophies that the
//                        state proves now, a bit per trophy number, and gives those that are new
//   Message(...)         the line to draw, as a finished picture: nullptr nearly always, and then nothing is to be done
// The platinum (0) is the store's: it comes when all the others are there. There is no sound, by the owner's wish.
#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace cane::trophies {

inline constexpr int kCount = 36;   // each set's size
using Proof = uint64_t;             // bit n: trophy n's condition is met
constexpr Proof Bit(int id) { return Proof(1) << id; }

struct Host {
    std::string game;                      // "sly1", "sly2", "sly3"
    std::filesystem::path userDir;         // the game's user folder
    std::function<std::string()> language; // the text's language now: "en", "fr", "nb", "ja", ...
    std::string component;                 // the client's name for the sync ("sly1")
    bool messages = true;                  // Settings.ini [Display] Trophy Messages
};
void Start(const Host& host);
void Stop();
bool Started();
void ShowMessages(bool on);

namespace detail {
inline std::atomic<int> g_mark{0};   // 0 nothing, 1 changed, 2 a save was loaded
void Give(Proof proof, bool fromSave);
void Tick(float dt);
const std::string& Game();
}
inline void Changed() {
    int none = 0;
    detail::g_mark.compare_exchange_strong(none, 1, std::memory_order_relaxed);
}
inline void SaveLoaded() { detail::g_mark.store(2, std::memory_order_relaxed); }

template <class Prove>
void Frame(float dt, Prove&& prove) {
    if (!Started()) return;
    if (detail::g_mark.load(std::memory_order_relaxed)) {
        const int mark = detail::g_mark.exchange(0, std::memory_order_relaxed);
        detail::Give(prove(), mark == 2);
    }
    detail::Tick(dt);
}

// The message as a picture (RGBA, straight alpha, top row first), to be drawn at its own size in pixels with its right
// end at the place the game chooses, moved to the right by `slide` (0..1) of its width and with `alpha`. `serial`
// changes with the pixels: upload the texture then.
struct Line {
    const uint8_t* rgba = nullptr;
    int width = 0, height = 0;
    unsigned serial = 0;
    float alpha = 0, slide = 0;
};
// pictureHeight: the height in pixels of the picture it is drawn into; maxWidth: the room, in pixels. mayShow: false
// during films, loading and where text or a prompt is in the way: the message waits.
const Line* Message(float dt, int pictureHeight, int maxWidth, bool mayShow);
bool MessageWaiting();

// ---- The Trophies page (sly_page.cpp; what is on it: trophy_page.h, the same as the Hackpack's), over the game's menu,
// which has no input while it is open. The game asks Update every frame and draws what Draw gives: rectangles out of one
// picture, in their order. It is all made here, on a worker, when the page opens, with letters of its own.
namespace page {
std::string Label();   // "Trophies" in the game's language (UTF-8)
void Open();
void Close();
bool IsOpen();
struct Input {
    int move = 0;                // rows down (up: negative)
    bool close = false;          // the menus' back buttons
    bool pointer = false;        // the mouse or a finger is over the picture: at (x, y), in its pixels
    float x = 0, y = 0;
    bool moved = false, held = false, clicked = false;
    int wheel = 0;               // up is positive
};
enum class Did { Nothing, Moved, Closed };   // (for the menus' sounds)
Did Update(float dt, const Input& input);
struct Quad {
    float x0, y0, x1, y1, u0, v0, u1, v1;   // pixels of the game's picture, its left top is (0, 0); the picture's place
    uint8_t c[4];                           // the colour to multiply with, straight alpha
    bool sign;                              // the game draws its own sign of the menus' back button in this place instead
};
struct Drawing {
    std::vector<Quad> quads;
    const uint8_t* rgba = nullptr;          // RGBA, straight alpha, top row first
    int width = 0, height = 0;
    unsigned serial = 0;                    // changes with the pixels: upload the texture then
};
// touch: a phone's on-screen buttons are shown: the page keeps out of their places. nullptr: not made yet.
const Drawing* Draw(int pictureWidth, int pictureHeight, bool touch);
}  // namespace page

// The set as it comes with the program (also the launcher's): {} for another game.
struct Set {
    const char* json = nullptr;   // as an install's trophies/trophies.json, without the pictures' files
    size_t jsonSize = 0;
    const uint8_t* sheet = nullptr;   // a PNG: 128 x 128 per trophy, six in a row
    size_t sheetSize = 0;
};
Set SetOf(const std::string& game);
inline constexpr int kSheetCell = 128, kSheetRow = 6;

// ctest
bool SelfTest(const std::filesystem::path& scratch, const std::filesystem::path& pictures);

}  // namespace cane::trophies
