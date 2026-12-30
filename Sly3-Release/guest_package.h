#pragma once

#include "guest_preflight.h"
#ifdef __SWITCH__
#include "../platform/switch/mod_path.h"
#endif
#include "runtime/command_rights.h"
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <nlohmann/json.hpp>
#include <set>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif
#include "../platform/shader_packs.h"

namespace slyforge {
inline void SafeGuestPath(const std::filesystem::path& path) {
    namespace fs = std::filesystem;
    auto check = preflight::Reader::require;
#ifdef __SWITCH__
    check(cane::sly3mods::sdPath(path), "invalid SD package path");
#endif
    for (fs::path p = path; !p.empty(); p = p.parent_path()) {
#ifdef __SWITCH__
        if (p == "sdmc:") break;
#endif
#ifdef _WIN32
        const auto attrs = GetFileAttributesW(p.c_str());
        check(attrs != INVALID_FILE_ATTRIBUTES && !(attrs & FILE_ATTRIBUTE_REPARSE_POINT), "missing or linked package file");
#else
        check(!fs::is_symlink(fs::symlink_status(p)), "linked package file");
#endif
        if (p == p.root_path()) break;
    }
}
inline std::vector<uint8_t> ReadGuestFile(const std::filesystem::path& path, size_t maxBytes) {
    namespace fs = std::filesystem;
    auto check = preflight::Reader::require;
    SafeGuestPath(path);
    check(fs::is_regular_file(path) && fs::hard_link_count(path) == 1, "invalid staged file");
    auto size = fs::file_size(path);
    check(size > 0 && size <= maxBytes, "invalid staged file size");
    std::ifstream in(path, std::ios::binary);
    std::vector<uint8_t> data(static_cast<size_t>(size));
    check(in.read(reinterpret_cast<char*>(data.data()), data.size()).good() && in.peek() == EOF, "incomplete staged file");
    return data;
}
inline nlohmann::json GuestJson(const std::vector<uint8_t>& raw) {
    using json = nlohmann::json;
    auto check = preflight::Reader::require;
    std::vector<std::set<std::string>> keys;
    return json::parse(raw, [&](int depth, json::parse_event_t event, json& value) {
        check(depth <= 8, "manifest nested too deeply");
        if (event == json::parse_event_t::object_start) keys.emplace_back();
        if (event == json::parse_event_t::object_end) keys.pop_back();
        if (event == json::parse_event_t::key)
            check(keys.back().insert(value.get<std::string>()).second, "duplicate manifest property");
        return true;
    });
}

// Staged Test World or approved installation. This consumes the explicitly staged, fixed-layout v3 package.
// The process must grant both test capabilities separately from the manifest.
// Never register a test package in the general Mods/Packages overlay resolver.
inline bool ReadStagedGuest(const std::filesystem::path& stagedDir, std::vector<uint8_t>& bytes, std::string& error,
                            std::string* behavior, std::string* key, bool* worldRequested = nullptr,
                            std::vector<uint8_t>* installedManifest = nullptr, bool* extended = nullptr, bool* panel = nullptr,
                            bool* menu = nullptr, bool* independentUi = nullptr) {
    if (worldRequested) *worldRequested = false;
    if (independentUi) *independentUi = false;
    namespace fs = std::filesystem;
    using json = nlohmann::json;
    bytes.clear();
    error.clear();
    try {
        auto check = preflight::Reader::require;
#ifdef __SWITCH__
        check(cane::sly3mods::sdPath(stagedDir), "expected SD package");
#else
        check(stagedDir.is_absolute() && stagedDir.lexically_normal() == stagedDir, "expected absolute staged package");
#endif
        auto raw = ReadGuestFile(stagedDir / "mod.json", 65536);
        auto m = GuestJson(raw);
        if (installedManifest) {
            *installedManifest = raw;
            if (!m.at("runtime").contains("behavior")) behavior = nullptr;
        }
        check(m.at("format") == "safehouse-mod" && m.at("format_version").is_number_integer() &&
              m.at("format_version") == 3 && m.at("game") == "sly3", "expected SafeHouse Sly 3 guest package v3");
        const auto id = m.at("id").get<std::string>();
        check(!id.empty() && id.size() <= 64 && id.front() != '.' && id.back() != '.' &&
              id.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_.-") == std::string::npos, "invalid package id");
        const auto& runtime = m.at("runtime");
        auto requested = m.at("permissions");
        // level.patch is always last. Only approved discovery can bind it to a
        // matching installation. Keep the original grants intact for the digest.
        check(requested.is_array(),"invalid guest permissions");
        check(installedManifest || !m.contains("atmospheres"), "atmospheres require an approved library");
        if (m.contains("levelParts")) {
            check(installedManifest && !requested.empty() && requested.back()=="level.patch",
                  "level parts require an approved library and a final level.patch grant");
            requested.erase(requested.end()-1);
        }
        check(requested.size()<=39,"invalid guest permissions");
        bool provide=false, call=false;
        if (installedManifest) {
            // Service permissions must follow the base grants. The resolver also
            // checks every target against the direct, compatible providers.
            while (!requested.empty() && requested.back().get<std::string>().starts_with("services.call.")) {
                requested.erase(requested.end()-1);
                call=true;
            }
            if (!requested.empty() && requested.back()=="services.provide") {
                requested.erase(requested.end()-1);
                provide=true;
            }
        }
        uint32_t extra{};
#ifdef SLY_RUNTIME_BEHAVIOR
        while (installedManifest && !requested.empty()) {
            const auto bit = commands::right(requested.back().get_ref<const std::string&>());
            if (!bit) break;
            check(!(extra & bit), "duplicate command permission");
            extra |= bit;
            requested.erase(requested.end()-1);
        }
#endif
        if (extra & (commands::EntityWrite | commands::PlayerWrite | commands::PhysicsWrite))
            check(!behavior && std::find(requested.begin(), requested.end(), "player.read") != requested.end()
                  && std::find(requested.begin(), requested.end(), "entity.read") != requested.end(),
                  "actor movement requires player.read and entity.read on a standalone mod");
        if (extra & commands::EquipmentWrite)
            check(behavior && runtime.at("abi")=="behavior.2" && runtime.at("behavior")=="ability",
                  "equipment.write requires an ability");
        if (extra & (commands::VehicleRead | commands::VehicleWrite))
            check(behavior && runtime.at("abi")=="behavior.2" && runtime.at("behavior")=="vehicle",
                  "vehicle commands require a vehicle");
        if (extra & commands::AssetsWrite)
            check(extra & commands::AssetsRead,"assets.write requires assets.read");
        if (m.contains("assets"))
            check(extra & commands::AssetsRead,"declared assets require an approved library and assets.read");
        // These grants need an approved library record. Strip in reverse
        // canonical order so duplicates and reordered grants still fail.
        const bool uiInput = installedManifest && !behavior && !requested.empty() && requested.back()=="ui.input";
        if (uiInput) requested.erase(requested.end()-1);
        const bool uiDraw = installedManifest && !behavior && !requested.empty() && requested.back()=="ui.draw";
        if (uiDraw) requested.erase(requested.end()-1);
        check(!uiInput || uiDraw, "ui.input requires ui.draw");
#ifndef SLY_RUNTIME_BEHAVIOR
        check(!uiDraw, "custom UI requires a runtime with behavior support");
#endif
        const bool cameraWrite = installedManifest && !requested.empty() && requested.back()=="camera.write";
        if (cameraWrite) requested.erase(requested.end()-1);
        const bool cameraRead = installedManifest && !requested.empty() && requested.back()=="camera.read";
        if (cameraRead) requested.erase(requested.end()-1);
        const bool gadgetRead = installedManifest && !behavior && !requested.empty() && requested.back()=="gadget.read";
        if (gadgetRead) requested.erase(requested.end()-1);
#ifndef SLY_RUNTIME_BEHAVIOR
        check(!gadgetRead, "gadget.read requires a runtime with gadget support");
#endif
        if (installedManifest && !behavior) {
            for (const char* grant : {"entity.read", "player.read"})
                if (!requested.empty() && requested.back()==grant) requested.erase(requested.end()-1);
        }
        std::string kind, target;
        if (behavior) {
            kind = runtime.at("behavior").get<std::string>();
            target = runtime.at("key").get<std::string>();
            const bool v2 = runtime.at("abi") == "behavior.2";
            if (extended) *extended = v2;
            const bool wantsMenu = v2 && kind == "vehicle" && !requested.empty() && requested.back()=="ui.menu";
            if (wantsMenu) requested.erase(requested.end()-1);
            if (menu) *menu = wantsMenu;
            const bool wantsPanel = v2 && !requested.empty() && requested.back()=="hud.panel";
            if (wantsPanel) requested.erase(requested.end()-1);
            if (panel) *panel = wantsPanel;
            check((kind == (v2 ? "ability" : "jetpack") && target == id + (v2 ? ":ability" : ":jetpack")) ||
                  (kind == (v2 ? "vehicle" : "coupe") && target == id), "invalid behavior key");
            check(runtime == json{{"abi",v2 ? "behavior.2" : "behavior.1"},{"entrypoint","binaries/main.wasm"},{"behavior",kind},{"key",target}},
                  "unsupported behavior ABI or entrypoint");
            check(requested == json::array({"runtime.basic","behavior." + kind}), "invalid behavior permissions");
            // Normalize only after validating the exact original manifest.
            if (!v2) kind = kind == "jetpack" ? "ability" : "vehicle";
        } else {
            check(runtime == json{{"abi","0.1"},{"entrypoint","binaries/main.wasm"}}, "unsupported guest ABI or entrypoint");
            check(requested == json::array({"runtime.basic","hud.write"}) ||
                  requested == json::array({"hud.write","runtime.basic"}) ||
                  (worldRequested && requested == json::array({"runtime.basic","hud.write","world.read"})), "unsupported test permissions");
        }
        // Only installed discovery resolves dependencies. A bare staged module
        // has no grant record for its providers and must never bypass the graph.
        check(installedManifest || !m.contains("dependencies") || m.at("dependencies")==json::array(),
              "dependent package requires an approved library");
        auto module = ReadGuestFile(stagedDir / "binaries" / "main.wasm", 8 * 1024 * 1024);
        preflight::Imports imports;
        if (!ValidateGuest(module.data(), module.size(), error, imports, behavior != nullptr, provide, call,
                           cameraRead, cameraWrite, uiDraw, uiInput, gadgetRead)) return false;
        // The shared launcher and game reader must reject a malformed v2
        // before any install, replacement or consent is applied. ABI validation
        // itself remains standalone and does not depend on a JSON library.
        if (imports.shaderPipeline) {
            check(!behavior && id==packs::engine && requested.size()==3 && requested.back()=="world.read",
                  "Shader pipelines require shader-engine, HUD and world.read");
            try { (void)packs::embedded(module.data(),module.size()); }
            catch (const std::exception&) { throw "invalid shader pipeline"; }
        }
        if (independentUi) *independentUi = imports.independentUi;
        if (behavior) { *behavior = kind; *key = target; }
        if (worldRequested) *worldRequested = !behavior && requested.size() == 3 && requested.back()=="world.read";
        bytes.swap(module);
        return true;
    } catch (const char* reason) { error = reason; }
      catch (const std::exception&) { error = "invalid or unreadable staged guest package"; }
    return false;
}
inline bool ReadTestPackage(const std::filesystem::path& dir, std::vector<uint8_t>& bytes, std::string& error,
                            bool* worldRequested = nullptr) {
    return ReadStagedGuest(dir, bytes, error, nullptr, nullptr, worldRequested);
}
inline bool ReadBehaviorPackage(const std::filesystem::path& dir, std::vector<uint8_t>& bytes, std::string& error,
                                std::string& behavior, std::string& key, bool* extended = nullptr, bool* panel = nullptr, bool* menu = nullptr) {
    behavior.clear();
    key.clear();
    return ReadStagedGuest(dir, bytes, error, &behavior, &key, nullptr, nullptr, extended, panel, menu);
}
} // namespace slyforge
