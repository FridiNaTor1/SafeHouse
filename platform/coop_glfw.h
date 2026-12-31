#pragma once
// Local co-op (coop.h) on GLFW: the devices that pressed a button this step (the "press any button to join"
// assignment), the gamepads that went away, a device's controller family for its icons. One poller per game; call
// poll() once per game step with the window (keyboard and mouse need it; null: gamepads only).
#include <GLFW/glfw3.h>

#include <array>
#include <string>
#include <vector>

#include "controller_family.h"
#include "coop.h"

namespace cane::coop {

class DevicePoller {
public:
    // The devices with a new press this step (a button, a stick or trigger pushed past half way; any key or mouse
    // button for the keyboard + mouse). Escape and the debug keys (F1..F12) do not count: they belong to the menus.
    std::vector<Device> poll(GLFWwindow* window) {
        std::vector<Device> apressed;
        cane::input::ensureFallbackMappings();
        for (int jid = GLFW_JOYSTICK_1; jid <= GLFW_JOYSTICK_LAST; ++jid) {
            GLFWgamepadstate st{};
            const bool fThere = glfwJoystickPresent(jid) && glfwJoystickIsGamepad(jid) && !cane::input::ignoredSteamDuplicate(jid) &&
                                cane::input::readGamepadState(jid, &st);
            if (!fThere) {
                if (m_afPresent[size_t(jid)]) m_ajidGone.push_back(jid);
                m_afPresent[size_t(jid)] = false;
                m_amask[size_t(jid)] = 0;
                continue;
            }
            const uint32_t mask = maskOf(st, jid);
            // (a pad's first poll: what it holds then is no press)
            const uint32_t pressed = m_afPresent[size_t(jid)] ? mask & ~m_amask[size_t(jid)] : 0;
            m_afPresent[size_t(jid)] = true;
            m_amask[size_t(jid)] = mask;
            if (pressed) {
                const char* guid = glfwGetJoystickGUID(jid);
                apressed.push_back(gamepadDevice(jid, guid ? guid : ""));
            }
        }
        if (window) {
            bool fNow = false;
            for (int key = GLFW_KEY_SPACE; key <= GLFW_KEY_LAST; ++key) {
                if (key == GLFW_KEY_ESCAPE || (key >= GLFW_KEY_F1 && key <= GLFW_KEY_F25)) continue;
                if (glfwGetKey(window, key) == GLFW_PRESS) { fNow = true; break; }
            }
            for (int b = GLFW_MOUSE_BUTTON_1; b <= GLFW_MOUSE_BUTTON_LAST && !fNow; ++b)
                if (glfwGetMouseButton(window, b) == GLFW_PRESS) fNow = true;
            if (fNow && !m_fKeyboardPrev) apressed.push_back(keyboardDevice());
            m_fKeyboardPrev = fNow;
        }
        return apressed;
    }
    // The gamepads that went away since the last call (Seats::disconnected).
    std::vector<int> takeGone() {
        std::vector<int> a;
        a.swap(m_ajidGone);
        return a;
    }
    // A gamepad's state now (false: not there).
    static bool gamepadState(int jid, GLFWgamepadstate* pst) {
        return jid >= GLFW_JOYSTICK_1 && jid <= GLFW_JOYSTICK_LAST && glfwJoystickPresent(jid) && glfwJoystickIsGamepad(jid) &&
               cane::input::readGamepadState(jid, pst);
    }

private:
    static uint32_t maskOf(const GLFWgamepadstate& st, int jid) {
        uint32_t mask = 0;
        for (int b = 0; b <= GLFW_GAMEPAD_BUTTON_LAST; ++b)
            if (st.buttons[b] == GLFW_PRESS) mask |= 1u << b;
        int bit = GLFW_GAMEPAD_BUTTON_LAST + 1;
        for (int axis : {GLFW_GAMEPAD_AXIS_LEFT_X, GLFW_GAMEPAD_AXIS_LEFT_Y, GLFW_GAMEPAD_AXIS_RIGHT_X, GLFW_GAMEPAD_AXIS_RIGHT_Y}) {
            const float v = st.axes[axis] - cane::input::restAxis(jid, axis);
            if (v > 0.5f) mask |= 1u << bit;
            if (v < -0.5f) mask |= 1u << (bit + 1);
            bit += 2;
        }
        for (int axis : {GLFW_GAMEPAD_AXIS_LEFT_TRIGGER, GLFW_GAMEPAD_AXIS_RIGHT_TRIGGER}) {
            if ((st.axes[axis] + 1.0f) * 0.5f > 0.5f) mask |= 1u << bit;
            ++bit;
        }
        return mask;
    }
    std::array<uint32_t, GLFW_JOYSTICK_LAST + 1> m_amask{};
    std::array<bool, GLFW_JOYSTICK_LAST + 1> m_afPresent{};
    std::vector<int> m_ajidGone;
    bool m_fKeyboardPrev = true;   // (the key that chose the menu row is still held at the first poll)
};

// The icons' family for a device (the keyboard's own; a pad's by its identification).
inline cane::input::Family familyOf(const Device& d) {
    if (d.kind == DeviceKind::Gamepad && d.jid >= 0) return cane::input::identify(d.jid).family;
    return cane::input::Family::Keyboard;
}

// A device's short name for the menus ("Keyboard + Mouse", "DualSense", the pad's name).
inline std::string deviceName(const Device& d) {
    if (d.kind == DeviceKind::KeyboardMouse) return "Keyboard + Mouse";
    if (d.kind != DeviceKind::Gamepad) return "(press a button)";
    const char* name = d.jid >= 0 ? glfwGetGamepadName(d.jid) : nullptr;
    if (!name || !*name) name = d.jid >= 0 ? glfwGetJoystickName(d.jid) : nullptr;
    return name && *name ? std::string(name) : "Controller " + std::to_string(d.jid + 1);
}

}  // namespace cane::coop
