#pragma once

#include <string>
#include <vector>

#ifdef _WIN32
struct SDL_hid_device_;

struct DS4SpeakerDevice
{
    std::string path;
    std::string output;
};

DS4SpeakerDevice FindDS4Speaker(const std::vector<std::string>& outputs);
SDL_hid_device_* OpenDS4Speaker(const std::string& path, unsigned char& previousRoute);
void CloseDS4Speaker(SDL_hid_device_* device, unsigned char previousRoute);
#endif
