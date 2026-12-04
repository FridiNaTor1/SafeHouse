#pragma once

#include <string>
#include <vector>

#ifdef _WIN32
struct SDL_hid_device_;

struct ControllerSpeakerDevice
{
    std::string path;
    std::string output;
};

inline constexpr unsigned short kDualShock4V2 = 0x09cc;
inline constexpr unsigned short kDualSense = 0x0ce6;

ControllerSpeakerDevice FindControllerSpeaker(const std::vector<std::string>& outputs, unsigned short product);
std::string DefaultWindowsAudioOutput();
SDL_hid_device_* OpenControllerSpeaker(const std::string& path, unsigned short product, unsigned char& previousRoute);
void CloseControllerSpeaker(SDL_hid_device_* device, unsigned short product, unsigned char previousRoute);
#endif
