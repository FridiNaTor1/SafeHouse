// The PS3 pad from the window. See input.h.
#include "input.h"

#include "input_script.h"

#include <GLFW/glfw3.h>

#include "coop_glfw.h"
#include "pcsettings.h"
#include "rumble.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>

namespace cane::sly4 {
namespace {

uint8_t axisByte(float v) { return uint8_t(std::lround(std::clamp(v, -1.0f, 1.0f) * 127.5f + 127.5f)); }

// a gamepad's state as the PS3 pad (GLFW's mapped layout); false: not there
bool gamepad(int jid, ape::PadState& device, ape::PhysicalPadButtons& physical) {
    GLFWgamepadstate s;
    if (!glfwJoystickIsGamepad(jid) || !glfwGetGamepadState(jid, &s)) return false;
    for (int i = 0; i <= GLFW_GAMEPAD_BUTTON_LAST && i < 15; ++i) physical[size_t(i)] = s.buttons[i] == GLFW_PRESS;
    physical[15] = s.axes[GLFW_GAMEPAD_AXIS_LEFT_TRIGGER] > 0.5f;
    physical[16] = s.axes[GLFW_GAMEPAD_AXIS_RIGHT_TRIGGER] > 0.5f;
    device.connected = true;
    // (the controller remapping of Settings.ini / More Settings, PadBindingBits' order; by default GLFW's
    // d-pad, X / B / A / Y = Square / Circle / Cross / Triangle, Start, Back = Select, the bumpers, triggers and sticks)
    device.buttons = ape::MapPadButtons(physical, pc::GamepadBindings());
    device.lx = axisByte(s.axes[GLFW_GAMEPAD_AXIS_LEFT_X]);
    device.ly = axisByte(s.axes[GLFW_GAMEPAD_AXIS_LEFT_Y]);
    device.rx = axisByte(s.axes[GLFW_GAMEPAD_AXIS_RIGHT_X]);
    device.ry = axisByte(s.axes[GLFW_GAMEPAD_AXIS_RIGHT_Y]);
    // its accelerometer through SDL, where it has one (the SIXAXIS's: the QTE's shake, the safe's tilt gear)
    device.hasAccel = rumble::Accel(jid, -1, device.accel);
    return true;
}

// the devices with a new press this frame and the pads that went away (one GameInput per run)
cane::coop::DevicePoller& poller() {
    static cane::coop::DevicePoller p;
    return p;
}

uint32_t keyboard(GLFWwindow* window) {
    uint32_t b = 0;
    auto key = [&](int k) { return glfwGetKey(window, k) == GLFW_PRESS; };
    if (key(GLFW_KEY_UP) || key(GLFW_KEY_W)) b |= ape::Pad_Up;
    if (key(GLFW_KEY_DOWN) || key(GLFW_KEY_S)) b |= ape::Pad_Down;
    if (key(GLFW_KEY_LEFT) || key(GLFW_KEY_A)) b |= ape::Pad_Left;
    if (key(GLFW_KEY_RIGHT) || key(GLFW_KEY_D)) b |= ape::Pad_Right;
    if (key(GLFW_KEY_ENTER) || key(GLFW_KEY_KP_ENTER)) b |= ape::Pad_Cross | ape::Pad_Start;
    if (key(GLFW_KEY_SPACE)) b |= ape::Pad_Start;
    if (key(GLFW_KEY_ESCAPE) || key(GLFW_KEY_BACKSPACE)) b |= ape::Pad_Circle;
    // (the Load Game page: Delete deletes, U uploads to the cloud, Tab opens Cross-Saves, Page Up / Down turn the page)
    if (key(GLFW_KEY_DELETE)) b |= ape::Pad_Square;
    if (key(GLFW_KEY_U)) b |= ape::Pad_Triangle;
    if (key(GLFW_KEY_TAB)) b |= ape::Pad_Select;
    if (key(GLFW_KEY_PAGE_UP)) b |= ape::Pad_L1;
    if (key(GLFW_KEY_PAGE_DOWN)) b |= ape::Pad_R1;
    if (key(GLFW_KEY_V)) b |= ape::Pad_R2;
    return b;
}
}  // namespace

uint32_t MenuButtons(const ape::PadState& pad) {
    uint32_t b = pad.buttons;
    if (pad.ly < 64) b |= ape::Pad_Up;
    if (pad.ly > 191) b |= ape::Pad_Down;
    if (pad.lx < 64) b |= ape::Pad_Left;
    if (pad.lx > 191) b |= ape::Pad_Right;
    return b;
}

GameInput::GameInput() = default;
GameInput::~GameInput() = default;

// (a scripted seat's device: no GLFW joystick has this id)
constexpr int kScriptJid = 1000;

void GameInput::SetSeatScript(int seat, const std::string& spec) {
    if (seat < 1 || seat >= cane::coop::kMaxPlayers) return;
    m_script[size_t(seat)] = spec.empty() ? nullptr : std::make_unique<ape::InputScript>(spec);
}

int GameInput::KeyboardSeat() const {
    for (int i = 1; i < m_seats.players(); ++i)
        if (m_seats.seated(i) && m_seats.device(i).kind == cane::coop::DeviceKind::KeyboardMouse) return i;
    return -1;
}

void GameInput::SetPlayers(int n) {
    n = std::clamp(n, 1, cane::coop::kMaxPlayers);
    if (n == m_seats.players()) return;
    m_seats.setPlayers(n);
    // (player 1 keeps the device it pressed last; the new seats wait for other ones)
    if (n > 1 && m_lastP1.kind != cane::coop::DeviceKind::None) m_seats.assign(0, m_lastP1);
}

const ape::PadState& GameInput::Sample(GLFWwindow* window, const ape::InputScript* script, int frame) {
    using cane::coop::DeviceKind;
    const int n = m_seats.players();
    const bool many = n > 1;
    // (tests: a scripted seat is seated while wanted)
    for (int i = 1; i < n; ++i)
        if (m_script[size_t(i)] && !m_seats.seated(i)) m_seats.assign(i, cane::coop::gamepadDevice(kScriptJid + i, "script"));
    if (window) {
        // the devices pressed this frame: player 1's last one, and the waiting seats' takers
        for (const cane::coop::Device& d : poller().poll(window)) {
            const int seat = m_seats.seatOf(d);
            if (many && seat < 0 && m_seats.waiting() > 0 && d != m_lastP1) {
                const int to = m_seats.offer(d);
                if (to > 0 && to < cane::coop::kMaxPlayers && d.kind == DeviceKind::Gamepad) m_instance[size_t(to)] = rumble::PressedInstance(d.jid);
                continue;
            }
            if (!many || seat <= 0) {
                if (d.kind == DeviceKind::Gamepad && d != m_lastP1) m_instance[0] = rumble::PressedInstance(d.jid);
                m_lastP1 = d;
            }
        }
        for (int jid : poller().takeGone()) m_seats.disconnected(jid);
    }
    auto heldByOther = [&](DeviceKind kind, int jid) {
        for (int i = 1; i < n; ++i)
            if (m_seats.seated(i) && m_seats.device(i).kind == kind && (kind != DeviceKind::Gamepad || m_seats.device(i).jid == jid)) return true;
        return false;
    };
    // player 1: the keyboard and the first gamepad, but not what the other seats hold
    ape::PadState device;
    std::optional<uint32_t> keys;
    m_p1Jid = -1;
    if (window) {
        if (!(many && heldByOther(DeviceKind::KeyboardMouse, -1))) keys = keyboard(window);
        for (int j = GLFW_JOYSTICK_1; j <= GLFW_JOYSTICK_LAST; ++j) {
            if (many && heldByOther(DeviceKind::Gamepad, j)) continue;
            ape::PhysicalPadButtons physical{};
            if (!gamepad(j, device, physical)) continue;
            m_pad[0].TrackPhysical(device, physical);
            m_p1Jid = j;
            break;
        }
    }
    m_pad[0].Read(device, keys, script, frame);
    // the other players: their seats' devices
    for (int i = 1; i < n; ++i) {
        if (!m_seats.seated(i)) continue;
        const cane::coop::Device& seat = m_seats.device(i);
        ape::PadState d;
        std::optional<uint32_t> k;
        if (seat.kind == DeviceKind::Gamepad && seat.jid >= kScriptJid) {
            d.connected = true;
        } else if (window && seat.kind == DeviceKind::KeyboardMouse) {
            k = keyboard(window);
            d.connected = true;
        } else if (window && seat.kind == DeviceKind::Gamepad) {
            ape::PhysicalPadButtons physical{};
            if (gamepad(seat.jid, d, physical)) m_pad[size_t(i)].TrackPhysical(d, physical);
        }
        m_pad[size_t(i)].Read(d, k, m_script[size_t(i)].get(), frame);
    }
    return m_pad[0].State();
}

int GameInput::SeatJid(int seat) const {
    if (seat <= 0 || seat >= m_seats.players() || !m_seats.seated(seat)) return -1;
    const cane::coop::Device& d = m_seats.device(seat);
    return d.kind == cane::coop::DeviceKind::Gamepad && d.jid < kScriptJid ? d.jid : -1;
}

}  // namespace cane::sly4
