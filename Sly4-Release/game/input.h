#pragma once
// The PS3 pad from the window: the first gamepad (GLFW's mapped layout: A = Cross, B = Circle, X = Square, Y = Triangle,
// the shoulders L1 / R1, the triggers L2 / R2, the sticks) and the keyboard (arrows / WASD, Enter = Cross and START,
// Space = START, Escape / Backspace = Circle; Delete = Square, U = Triangle, Tab = Select, Page Up / Down = L1 / R1), with --input's scripted presses over it (ape::PadInput).
#include "pad_input.h"
#include "pad_state.h"

#include "coop.h"   // (platform/: the shared seats of the co-op layer, docs/COOP.md)

#include <array>
#include <memory>
#include <string>

struct GLFWwindow;

namespace ape { class InputScript; }

namespace cane::sly4 {

// the buttons a menu reads: the pad's, with a full push of the left stick as the d-pad
uint32_t MenuButtons(const ape::PadState& pad);

class GameInput {
public:
    GameInput();
    ~GameInput();
    // one sample per frame; window null (headless): only the script
    const ape::PadState& Sample(GLFWwindow* window, const ape::InputScript* script, int frame);
    const ape::PadState& State() const { return m_pad[0].State(); }
    // the players the game wants now (2 while a 2-player minigame runs; the local split screen's 2..4, game/localcoop.h;
    // else 1). With n > 1 the seats 2..n (docs/COOP.md, the shared coop::Seats) go to the first presses of devices
    // player 1 is not using: other gamepads, or the keyboard when player 1 plays on a pad (or a pad when player 1 is
    // on the keyboard); player 1 then reads everything else. Back to 1: the seats are freed.
    void SetPlayers(int n);
    int Players() const { return m_seats.players(); }
    // player (seat) i's pad this frame (i >= 1); null while the seat is not wanted or waits for a device
    const ape::PadState* Pad(int seat) const {
        return seat >= 1 && seat < cane::coop::kMaxPlayers && m_seats.players() > seat && m_seats.seated(seat) ? &m_pad[size_t(seat)].State() : nullptr;
    }
    const ape::PadState* Player2() const { return Pad(1); }
    // the seat waits for a device (the "press any button" note)
    bool Waiting(int seat) const { return seat >= 1 && m_seats.players() > seat && !m_seats.seated(seat); }
    bool Player2Waiting() const { return Waiting(1); }
    const cane::coop::Seats& Seats() const { return m_seats; }
    // the seat that plays on the keyboard + mouse (-1: player 1's, or nobody's)
    int KeyboardSeat() const;
    // (tests) seat i's scripted input (the --input syntax) instead of a device: seated at once while wanted
    void SetSeatScript(int seat, const std::string& spec);
    // (the rumble, game/rumble.h) the gamepad player 1 reads (GLFW id; -1 none); seat i's gamepad (-1: none, the
    // keyboard, a scripted seat); the SDL instance of a seat's very pad when two share a GUID (-1: by the GUID)
    int Player1Jid() const { return m_p1Jid; }
    int SeatJid(int seat) const;
    int SeatInstance(int seat) const { return seat >= 0 && seat < cane::coop::kMaxPlayers ? m_instance[size_t(seat)] : -1; }

private:
    std::array<ape::PadInput, cane::coop::kMaxPlayers> m_pad;
    cane::coop::Seats m_seats;
    cane::coop::Device m_lastP1;   // the device player 1 pressed last (it keeps it when the seats open)
    std::array<std::unique_ptr<ape::InputScript>, cane::coop::kMaxPlayers> m_script;
    int m_p1Jid = -1;
    std::array<int, cane::coop::kMaxPlayers> m_instance{-1, -1, -1, -1};
};

}  // namespace cane::sly4
