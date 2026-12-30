// See talkwiiu.h.
#ifdef __WIIU__
#include "talkwiiu.h"
#include "../platform/platform.h"
#include <cstdio>
#include <cstring>
#include <string>

namespace
{
struct TALKOPT { bool fSubtitles = true, fRadio = true; };
std::string SzFile() { return (cane::userDirectory() / "WiiU.ini").string(); }
TALKOPT& Opt()
{
    static TALKOPT s_opt = [] {
        TALKOPT o;
        if (std::FILE* pf = std::fopen(SzFile().c_str(), "r"))
        {
            char sz[128];
            while (std::fgets(sz, sizeof(sz), pf))
            {
                const char* p = std::strchr(sz, '=');
                if (!p) continue;
                const bool fOn = std::strstr(p, "On") != nullptr;
                if (!std::strncmp(sz, "Play Subtitles", 14)) o.fSubtitles = fOn;
                else if (!std::strncmp(sz, "Radio on GamePad", 16)) o.fRadio = fOn;
            }
            std::fclose(pf);
        }
        return o;
    }();
    return s_opt;
}
void Save()
{
    const TALKOPT& o = Opt();
    if (std::FILE* pf = std::fopen(SzFile().c_str(), "w"))
    {
        std::fprintf(pf, "Play Subtitles = %s\nRadio on GamePad = %s\n", o.fSubtitles ? "On" : "Off", o.fRadio ? "On" : "Off");
        std::fclose(pf);
    }
}
}  // namespace

bool FPlaySubtitles() { return Opt().fSubtitles; }
bool FRadioOnPad() { return Opt().fRadio; }
void TogglePlaySubtitles() { Opt().fSubtitles = !Opt().fSubtitles; Save(); }
void ToggleRadioOnPad() { Opt().fRadio = !Opt().fRadio; Save(); }
#endif
