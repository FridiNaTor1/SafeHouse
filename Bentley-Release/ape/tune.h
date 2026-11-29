#pragma once
// Tuning variables (Ape's TuneVar: EBOOT 0x3c6318-0x3c6610). On the PS3 each key is a static object built by the
// static constructors (TuneVar::TuneVar registers it in the array at 0xebaa5c, the count at 0xebd61c) with its default;
// Tuning_LoadXml then overwrites the values from Scripts/Tuning.xmb. Here the registry is built at start-up from
// tune_defaults.inc, which holds every variable the original registers (1,735: key, type, default; generated from an
// RPCS3 dump by tools/hackpack/hp_tuning_defaults.py), in the original's registration order, so lookups and the XML's
// "first match wins" behave the same.
//
// Game code reads a variable through a TuneRef, resolved once by its key's hash:
//     static ape::TuneRef s_enable("Game.LoadingScreen.Enable");
//     if (s_enable->b) ...
#include <cstdint>
#include <string>
#include <vector>

#include "ape.h"

namespace ape {

// TuneVar vf08 (the type the XML loader switches on)
enum class TuneType : uint8_t { Bool = 0, Int = 1, Float = 2, Vec2 = 3, Vec3 = 4, Colour = 5, String = 6, Hash = 7 };

struct TuneVar {
    const char* key = "";
    uint32_t hash = 0;      // +0x44 Xmb_HashName(key)
    TuneType type = TuneType::Bool;
    uint32_t origin = 0;    // the variable's address in the PS3's memory (for porters: grep the decompiler output)
    // the value (+0x48; vec3 at +0x50 on the PS3)
    bool b = false;
    int32_t i = 0;
    float f = 0;
    float v[3] = {0, 0, 0};
    uint8_t c[4] = {0, 0, 0, 0};
    uint32_t h = 0;
    std::string s;
};

// the registry, in registration order
std::vector<TuneVar>& Tune_Registry();
TuneVar* Tune_Find(uint32_t hash);
inline TuneVar* Tune_Find(const char* key) { return Tune_Find(HashName(key)); }

// Tuning_LoadXml 0x3c6610: <Tuning><var Name=".." Value=".."/>... ; returns false if the file is missing.
// keepStrings (the caller's flag at Game+10): string values are also copied to the variable's own buffer.
bool Tuning_LoadXml(const char* path, bool keepStrings);

// a variable the code reads (looked up once; a missing key is a porting error, reported once and backed by a zero)
class TuneRef {
public:
    explicit TuneRef(const char* key) : m_key(key) {}
    TuneVar* operator->() const { return get(); }
    TuneVar& operator*() const { return *get(); }

private:
    TuneVar* get() const;
    const char* m_key;
    mutable TuneVar* m_var = nullptr;
};

} // namespace ape
