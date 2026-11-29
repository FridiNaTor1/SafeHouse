#pragma once
// The game's audio output: our SCREAM mixer (scream::Render, 48 kHz stereo float) played through SDL2, on the
// Audio Output device setting (platform/audio_devices.h: a name, "" the system default; a missing device plays on
// the default and is taken again when it is back). Tests run it with SDL_AUDIODRIVER=dummy (nothing reaches a
// speaker). Without SDL2 (BENTLEY_AUDIO_SDL2 unset) the output is a no-op and the mixer is driven by the caller.
#include <string>

namespace bentley::audio {

bool OpenOutput(const std::string& deviceSetting);  // "" = system default
void CloseOutput();
bool OutputOpen();
std::string OutputDevice();          // the device open now ("" the default)
void PollOutputDevice();             // once a second or so: follows unplug / replug of the chosen device
void SetOutputDevice(const std::string& deviceSetting);
void SetOutputPaused(bool paused);   // (the app in the background)

}  // namespace bentley::audio
