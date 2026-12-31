#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

// ABI 0.1 policy before WAMR sees any bytes. This checks structure and authority.
// The pinned interpreter must still validate instructions and type-check bodies.
namespace slyforge {
namespace preflight {
// The v1 writers now budget the full WebAssembly custom-section payload.
// Previously both readers accepted 64 KiB of JSON *after* reading the name.
// Preserve those exact old modules without rewriting their approved bytes.
inline constexpr std::string_view shaderV1Name = "slyforge.shaders.1";
inline constexpr std::string_view shaderV2Name = "slyforge.shaders.2";
inline constexpr std::string_view shaderImagesName = "slyforge.images.1";
inline constexpr size_t shaderSkyBytes = 512u * 256u * 3u;
inline constexpr size_t shaderWaterBytes = 256u * 256u * 3u;
inline constexpr size_t maxShaderSectionBytes = 64 * 1024;
static_assert(shaderV1Name.size() == 18 && shaderV2Name.size() == 18);
enum class ShaderSize { Invalid, Current, LegacyV1 };
inline ShaderSize shaderSize(std::string_view key, size_t payload, size_t json) {
    if ((key != shaderV1Name && key != shaderV2Name) || !json || json > maxShaderSectionBytes ||
        payload != 1 + key.size() + json) return ShaderSize::Invalid;
    if (payload <= maxShaderSectionBytes) return ShaderSize::Current;
    return key == shaderV1Name ? ShaderSize::LegacyV1 : ShaderSize::Invalid;
}

struct Reader {
    const uint8_t* p;
    size_t left;
    static void require(bool ok, const char* message) {
        if (!ok) throw message;
    }
    Reader take(size_t n) {
        require(n <= left, "truncated wasm section");
        Reader r{p, n};
        p += n;
        left -= n;
        return r;
    }
    uint8_t byte() { return *take(1).p; }
    uint32_t number(uint32_t limit = UINT32_MAX) {
        uint32_t v = 0;
        for (unsigned shift = 0; shift <= 28; shift += 7) {
            uint8_t b = byte();
            require(shift != 28 || b <= 15, "wasm integer overflow");
            v |= uint32_t(b & 127) << shift;
            if (!(b & 128)) {
                require(shift == 0 || b != 0, "noncanonical wasm length or index");
                require(v <= limit, "wasm limit exceeded");
                return v;
            }
        }
        throw "unterminated wasm integer";
    }
    std::string_view name() {
        auto r = take(number(128));
        return {reinterpret_cast<const char*>(r.p), r.left};
    }
    char scalar() {
        const auto t = byte();
        require(t >= 0x7c && t <= 0x7f, "unsupported wasm value type");
        return "ilfd"[0x7f - t];
    }
    void constant() {
        require(byte() == 0x41, "expected i32.const");
        for (int i = 0; ; ++i) {
            auto b = byte();
            require(i < 4 || b <= 7 || (b >= 120 && b <= 127), "bad i32.const");
            if (!(b & 128)) break;
        }
        require(byte() == 0x0b, "expected end of constant");
    }
};

// A bounded, headerless RGB8 payload. Keep the wire check independent of
// JSON and image decoders. packs::embedded checks the single profile owner.
struct ShaderImages {
    Reader sky{}, water{};
};
inline ShaderImages readShaderImages(Reader& s) {
    const uint8_t flags = s.byte();
    Reader::require(flags >= 1 && flags <= 3, "invalid shader image flags");
    const size_t sky = (flags & 1) ? shaderSkyBytes : 0;
    const size_t water = (flags & 2) ? shaderWaterBytes : 0;
    Reader::require(s.left == sky + water, "invalid shader image byte count");
    return {s.take(sky), s.take(water)};
}

struct Imports {
    bool independentUi{};
    bool legacyShaderSize{};
    bool shaderPipeline{};
};

inline Imports check(Reader all, bool behavior, bool provide, bool call, bool cameraRead, bool cameraWrite,
                     bool uiDraw = false, bool uiInput = false, bool gadgetRead = false) {
    auto require = Reader::require;
    require(!uiInput || uiDraw, "ui.input requires ui.draw");
    require(!behavior || !uiDraw, "ui.draw requires a standalone HUD guest");
    require(!behavior || !gadgetRead, "gadget.read requires a standalone HUD guest");
    constexpr unsigned messageImport = 2, drawImport = 1u << 11, inputImport = 1u << 12, gadgetImport = 1u << 13;
    constexpr unsigned logImport = 1u << 14, entityStateImport = 1u << 15;
    constexpr uint8_t header[]{0,97,115,109,1,0,0,0};
    for (auto v : header) require(all.byte() == v, "expected WebAssembly v1");
    std::vector<std::string> types;
    std::vector<uint32_t> functions;
    uint32_t imported = 0, count = 0, exports = 0, imports = 0;
    uint8_t previous = 0;
    unsigned sections = 0;
    bool memory = false, code = false, shaderSources = false, legacyShaderSize = false, shaderPipeline = false;
    bool shaderImages = false;
    while (all.left) {
        require(++sections <= 64, "too many sections");
        auto id = all.byte();
        Reader s = all.take(all.number());
        require(!id || id > previous, "duplicate or unordered wasm section");
        if (id) previous = id;
        switch (id) {
        case 0: {
            const auto payload = s.left;
            auto key = s.name();
            if (key == shaderImagesName) {
                require(shaderPipeline && !shaderImages, "expected one image section after shader pipeline v2");
                (void)readShaderImages(s);
                shaderImages = true;
                break;
            }
            if (key == shaderV1Name || key == shaderV2Name) {
                // Inert source data covered by the same approval as the module.
                // The renderer validates the chosen pack before compiling it.
                const auto size = shaderSize(key, payload, s.left);
                require(!behavior && !shaderSources && size != ShaderSize::Invalid,
                        "invalid shader source section");
                legacyShaderSize = size == ShaderSize::LegacyV1;
                shaderPipeline = key == shaderV2Name;
                shaderSources = true;
                s.take(s.left);
                break;
            }
            require(key == "name" || key == "producers" || key == "target_features"
                    || key.substr(0, 7) == ".debug_", "unsupported custom section");
            s.take(s.left);
            break;
        }
        case 1:
            for (auto n = s.number(512); n; --n) {
                require(s.byte() == 0x60, "expected wasm function");
                std::string sig;
                for (auto j = s.number(32); j; --j) sig += s.scalar();
                sig += ':';
                if (s.number(1)) sig += s.scalar();
                types.push_back(sig);
            }
            break;
        case 2:
            // Read UI and gadget names even without grants so a missing permission
            // gives a useful diagnostic. Each import still needs its own unique bit.
            imported = s.number((behavior ? 3 : 7) + unsigned(call) + unsigned(cameraRead) + 4u*unsigned(cameraWrite) + 4u);
            for (auto n = imported; n; --n) {
                require(s.name() == "sly", "foreign guest import");
                auto name = s.name();
                require(s.byte() == 0, "only function imports are allowed");
                auto type = s.number();
                require(type < types.size(), "invalid import type");
                // The caller chooses the ABI. A module cannot combine or select its own grants.
                if (name == "sly_ui_submit") require(uiDraw, "sly_ui_submit requires ui.draw");
                if (name == "sly_ui_input") require(uiInput, "sly_ui_input requires ui.input and ui.draw");
                if (name == "sly_gadget_get_state") require(gadgetRead, "sly_gadget_get_state requires gadget.read");
                const unsigned flag =
                    name == "sly_mod_command" ? 65536 :
                    name == "sly_runtime_log" ? logImport :
                    name == "sly_gadget_get_state" ? gadgetImport :
                    name == "sly_ui_submit" ? drawImport :
                    name == "sly_ui_input" ? inputImport :
                    cameraRead && name == "sly_camera_get_state" ? 64 :
                    cameraWrite && name == "sly_camera_acquire" ? 128 :
                    cameraWrite && name == "sly_camera_set_view" ? 256 :
                    cameraWrite && name == "sly_camera_set_fov" ? 512 :
                    cameraWrite && name == "sly_camera_release" ? 1024 :
                    call && name == "sly_mod_call" ? 8 : behavior
                    ? (name == "sly_mod_read_frame" ? 1 : name == "sly_mod_submit_frame" ? 2 : 0)
                    : (name == "sly_runtime_get_api_version" ? 1 : name == "sly_hud_set_message" ? messageImport : name == "sly_world_get_current" ? 4 :
                       name == "sly_player_get_entity" ? 16 : name == "sly_entity_get_position" ? 32 :
                       name == "sly_entity_get_state" ? entityStateImport : 0);
                require(flag && !(imports & flag), "unrecognized or repeated guest import");
                const auto sig = flag == 65536 ? "iiiii:i" : flag == logImport ? "iii:i" :
                    flag == drawImport || flag == inputImport || flag == gadgetImport ? "ii:i" :
                    flag == 1024 ? "l:i" : flag == 512 ? "lf:i" :
                    flag == 256 || flag == 32 || flag == entityStateImport ? "li:i" : flag == 8 ? "iiiii:i" :
                    flag >= 64 || (!behavior && flag != 2) ? "i:i" : "ii:i";
                require(types[type] == sig, "incorrect guest import signature");
                imports |= flag;
                functions.push_back(type);
            }
            break;
        case 3:
            count = s.number(4096);
            for (auto n = count; n; --n) {
                auto type = s.number();
                require(type < types.size(), "invalid function type");
                functions.push_back(type);
            }
            break;
        case 4:
            if (s.number(1)) {
                require(s.byte() == 0x70 && s.number() == 1, "unbounded or invalid table");
                auto min = s.number(64);
                require(s.number(64) >= min, "bad table limits");
            }
            break;
        case 5: {
            require(s.number() == 1 && s.number() == 1, "expected one bounded private wasm32 memory");
            auto min = s.number(256);
            require(min > 0 && s.number(256) >= min, "bad guest memory limits");
            memory = true;
            break;
        }
        case 6:
            for (auto n = s.number(64); n; --n) {
                require(s.scalar() == 'i' && s.byte() <= 1, "bad global");
                s.constant();
            }
            break;
        case 7:
            for (auto n = s.number(provide ? 6 : 5); n; --n) {
                auto name = s.name();
                auto kind = s.byte();
                auto index = s.number();
                if (name == "memory") {
                    require(kind == 2 && !index && !(exports & 8), "invalid memory export");
                    exports |= 8;
                    continue;
                }
                require(!kind && index >= imported && index < functions.size(), "invalid function export");
                unsigned flag = name == "sly_mod_init" ? 1 : name == "sly_mod_update" ? 2 :
                                name == "sly_mod_shutdown" ? 4 : name == "sly_mod_event" ? 32 :
                                provide && name == "sly_mod_service" ? 16 : 0;
                require(flag && !(exports & flag), "unexpected guest export");
                require(types[functions[index]] == (flag == 32 ? "iii:" : flag == 16 ? "ii:i" : flag == 1 ? ":i" : flag == 2 ? "f:" : ":"),
                        "bad guest lifecycle signature");
                exports |= flag;
            }
            break;
        case 8: throw "automatic start forbidden";
        case 9:
            for (auto n = s.number(64); n; --n) {
                require(s.number() == 0, "only active table segments supported");
                s.constant();
                for (auto i = s.number(64); i; --i) require(s.number() < functions.size(), "bad table entry");
            }
            break;
        case 10:
            require(s.number() == count, "function count mismatch");
            for (auto n = count; n; --n) {
                auto body = s.take(s.number(1024 * 1024));
                uint32_t locals = 0;
                for (auto i = body.number(512); i; --i) {
                    locals += body.number(4096 - locals);
                    body.scalar();
                }
                require(body.left && body.p[body.left - 1] == 11, "incomplete function body");
            }
            code = true;
            break;
        case 11:
            for (auto n = s.number(1024); n; --n) {
                require(s.number() == 0, "only active data supported");
                s.constant();
                s.take(s.number());
            }
            break;
        default: throw "unsupported wasm section";
        }
        require(!s.left, "trailing wasm section bytes");
    }
    require(!call || (imports & 8), "services.call requires a call to sly::call");
    require(!provide || (exports & 16), "services.provide requires SLY_SERVICE");
    require(!behavior || (imports & 3) == 3, "missing behavior frame imports");
    require(code && memory && (exports & 15) == 15, "missing guest memory or lifecycle exports");
    // A grant alone cannot free the shared text HUD. Check actual function
    // imports, including code reachable only from init or shutdown.
    return {uiDraw && (imports & drawImport) && !(imports & messageImport), legacyShaderSize, shaderPipeline};
}
} // namespace preflight

inline bool ValidateGuest(const uint8_t* bytes, size_t size, std::string& error, preflight::Imports& imports, bool behavior = false,
                          bool provide = false, bool call = false, bool cameraRead = false, bool cameraWrite = false,
                          bool uiDraw = false, bool uiInput = false, bool gadgetRead = false) {
    error.clear();
    imports = {};
    try {
        preflight::Reader::require(bytes && size <= 8 * 1024 * 1024, "invalid guest module size");
        imports = preflight::check({bytes, size}, behavior, provide, call, cameraRead, cameraWrite, uiDraw, uiInput, gadgetRead);
        return true;
    } catch (const char* reason) {
        error = reason;
        return false;
    }
}
inline bool ValidateGuest(const uint8_t* bytes, size_t size, std::string& error, bool behavior = false,
                          bool provide = false, bool call = false, bool cameraRead = false, bool cameraWrite = false,
                          bool uiDraw = false, bool uiInput = false, bool gadgetRead = false) {
    preflight::Imports imports;
    return ValidateGuest(bytes, size, error, imports, behavior, provide, call, cameraRead, cameraWrite, uiDraw, uiInput, gadgetRead);
}
} // namespace slyforge
