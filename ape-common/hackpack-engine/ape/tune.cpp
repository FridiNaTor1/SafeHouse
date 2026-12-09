#include "tune.h"

#include <cmath>
#include <unordered_map>

#include "xmb.h"

namespace ape {

namespace {

struct Default {
    TuneType type;
    const char* key;
    float f[3];
    int32_t i;
    uint8_t c[4];
    const char* s;
    uint32_t origin;
};

// TUNE(type, address, key, value...) -> one Default
constexpr Default makeBool(uint32_t o, const char* k, int v) { return {TuneType::Bool, k, {0, 0, 0}, v, {0, 0, 0, 0}, nullptr, o}; }
constexpr Default makeInt(uint32_t o, const char* k, int32_t v) { return {TuneType::Int, k, {0, 0, 0}, v, {0, 0, 0, 0}, nullptr, o}; }
constexpr Default makeFloat(uint32_t o, const char* k, float v) { return {TuneType::Float, k, {v, 0, 0}, 0, {0, 0, 0, 0}, nullptr, o}; }
constexpr Default makeVec2(uint32_t o, const char* k, float x, float y) { return {TuneType::Vec2, k, {x, y, 0}, 0, {0, 0, 0, 0}, nullptr, o}; }
constexpr Default makeVec3(uint32_t o, const char* k, float x, float y, float z) { return {TuneType::Vec3, k, {x, y, z}, 0, {0, 0, 0, 0}, nullptr, o}; }
constexpr Default makeColour(uint32_t o, const char* k, int r, int g, int b, int a) {
    return {TuneType::Colour, k, {0, 0, 0}, 0, {uint8_t(r), uint8_t(g), uint8_t(b), uint8_t(a)}, nullptr, o};
}
constexpr Default makeString(uint32_t o, const char* k, const char* v) { return {TuneType::String, k, {0, 0, 0}, 0, {0, 0, 0, 0}, v, o}; }
constexpr Default makeHash(uint32_t o, const char* k, uint32_t v) { return {TuneType::Hash, k, {0, 0, 0}, int32_t(v), {0, 0, 0, 0}, nullptr, o}; }

#define TUNE(type, address, key, ...) make##type(address, key, __VA_ARGS__),
const Default kDefaults[] = {
#include "tune_defaults.inc"
};
#undef TUNE

std::unordered_map<uint32_t, size_t>& index() {
    static std::unordered_map<uint32_t, size_t> m;
    return m;
}

} // namespace

std::vector<TuneVar>& Tune_Registry() {
    static std::vector<TuneVar> reg = [] {
        // the static constructors' work: every variable with its default, in their order
        std::vector<TuneVar> r;
        r.reserve(sizeof(kDefaults) / sizeof(kDefaults[0]));
        for (const Default& d : kDefaults) {
            TuneVar v;
            v.key = d.key;
            v.hash = HashName(d.key);
            v.type = d.type;
            v.origin = d.origin;
            v.b = d.i != 0;
            v.i = d.i;
            v.f = d.f[0];
            v.v[0] = d.f[0], v.v[1] = d.f[1], v.v[2] = d.f[2];
            for (int k = 0; k < 4; ++k) v.c[k] = d.c[k];
            v.h = uint32_t(d.i);
            if (d.s) v.s = d.s;
            r.push_back(std::move(v));
        }
        return r;
    }();
    return reg;
}

TuneVar* Tune_Find(uint32_t hash) {
    auto& reg = Tune_Registry();
    auto& idx = index();
    if (idx.empty())
        for (size_t k = reg.size(); k-- > 0;) idx[reg[k].hash] = k;   // the first registered wins, as the linear search
    const auto it = idx.find(hash);
    return it == idx.end() ? nullptr : &reg[it->second];
}

TuneVar* TuneRef::get() const {
    if (!m_var) {
        m_var = Tune_Find(m_key);
        if (!m_var) {
            Log("tuning variable %s is not registered (porting error)", m_key);
            static TuneVar dummy;
            m_var = &dummy;
        }
    }
    return m_var;
}

bool Tuning_LoadXml(const char* path, bool keepStrings) {
    TraceCall("Tuning_LoadXml", "%s %d", path, keepStrings ? 1 : 0);
    XmbDoc doc(path);
    if (!doc.Load()) return false;
    const XmbNode tuning = doc.FindRoot(HashName("Tuning"));
    if (!tuning) return false;
    constexpr uint32_t kName = HashName("Name"), kValue = HashName("Value");
    for (XmbNode var = tuning.FirstChild(HashName("var")); var; var = var.NextSibling(HashName("var"))) {
        uint32_t name = 0;
        if (var.GetU32(kName, &name, 0) != 0) continue;
        TuneVar* t = Tune_Find(name);
        if (!t) continue;   // a key this build of the game does not register (the original only printed its name)
        switch (t->type) {
        case TuneType::Hash: {
            uint32_t h;
            if (var.GetU32(kValue, &h, 0) == 0) t->h = h;
            break;
        }
        case TuneType::String: {
            // the original looks "value" up by its spelled name (0x3c37f4 hashes it: the same hash as "Value")
            if (const char* s = var.GetString(kValue)) {
                (void)keepStrings;   // (+0x48's copy and the debug copy are the same string here)
                t->s = s;
            }
            break;
        }
        case TuneType::Colour: {
            uint8_t c[4];
            static const uint8_t zero[4] = {0, 0, 0, 0};
            if (var.GetColour(kValue, c, zero) == 0)
                for (int k = 0; k < 4; ++k) t->c[k] = c[k];
            break;
        }
        case TuneType::Vec3: {
            float v[3];
            static const float zero[3] = {0, 0, 0};
            if (var.GetVec3(kValue, v, zero) == 0) t->v[0] = v[0], t->v[1] = v[1], t->v[2] = v[2];
            break;
        }
        case TuneType::Vec2: {
            float v[2];
            static const float zero[2] = {0, 0};
            if (var.GetVec2(kValue, v, zero) == 0) t->v[0] = v[0], t->v[1] = v[1];
            break;
        }
        case TuneType::Float: {
            float f;
            if (var.GetFloat(kValue, &f, 0.0f) == 0) t->f = f;
            break;
        }
        case TuneType::Int: {
            int32_t i;
            if (var.GetInt(kValue, &i, 0) == 0) t->i = i;
            break;
        }
        case TuneType::Bool: {
            bool b;
            if (var.GetBool(kValue, &b, false) == 0) t->b = b;
            break;
        }
        }
    }
    return true;
}

} // namespace ape
