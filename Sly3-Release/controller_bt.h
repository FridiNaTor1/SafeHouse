#pragma once

#ifdef _WIN32
#include <cstddef>
#include <string>

struct BluetoothSpeakerDevice
{
    std::string path;
    unsigned short product = 0;
};

// Use the playing pad or, before input is available, a single unambiguous Sony Bluetooth pad.
bool IsBluetoothPad(const char* path, unsigned short product);
BluetoothSpeakerDevice FindBluetoothDialogueDevice(const std::string& activePath, unsigned short product = 0);
inline std::string FindBluetoothSpeaker(unsigned short product)
{
    return FindBluetoothDialogueDevice({}, product).path;
}

bool OpenBluetoothSpeaker(const std::string& path, unsigned short product);
bool BluetoothSpeakerReady();
// Interleaved 48 kHz stereo. Single audio-thread producer, detached before closing the speaker.
// False means the caller should play the block on the normal game output instead.
bool SubmitBluetoothDialogue(const float* stereo, std::size_t frames);
void CloseBluetoothSpeaker();
bool BluetoothSpeakerSelfTest();
#endif
