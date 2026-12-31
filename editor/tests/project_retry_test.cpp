// Link with cane_editor_core and miniz. This fixture never needs game data.
#include "core/project.h"
#include <chrono>
#include <cstdio>
#include <stdexcept>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

using namespace cane::editor;
namespace {
void require(bool ok, const std::string& reason) {
    if (!ok) throw std::runtime_error(reason);
}

struct Scratch {
    fs::path dir;
    Scratch() {
        dir = fs::temp_directory_path() / ("studio-retry-" +
            std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
        require(fs::create_directory(dir), "fresh scratch");
    }
    ~Scratch() { std::error_code ec; fs::remove_all(dir, ec); }
};
}

int main() try {
    Scratch local;
    for (auto game : {"sly2", "sly3"}) {
        Installation inst;
        inst.game = game;
        inst.dir = local.dir / (inst.game + "-install");
        inst.region = "Europe";
        const std::string main = "Worlds/A/World/A.bin", reverted = "Worlds/A/World/B.bin";
        require(writeFile(inst.dir / pathOf(main), {1,2}) && writeFile(inst.dir / pathOf(reverted), {3,4}), "seed");
        Project project;
        std::string msg;
        const fs::path root = local.dir / game;
        require(project.create(root, "Workshop", inst, msg), "create " + msg);
        require(!project.dirty() && project.setPart(main, {1,5}) && project.dirty(), "first edit");
        require(project.undo() && !project.dirty() && project.redo() && project.dirty(), "undo to clean project");
        require(project.setPart(reverted, {3,6}), "edit B");
        require(project.save(msg), "first save " + msg);
        const auto stale = root / cane::mods::kFilesFolder / pathOf(reverted);
        require(fs::exists(stale) && project.undo() && project.dirty(), "undo B");
#ifdef _WIN32
        auto h = CreateFileW(stale.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                             OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        require(h != INVALID_HANDLE_VALUE, "cannot lock B");
        bool saved = project.save(msg);
        CloseHandle(h);
#else
        // A non-empty directory at the old location also makes remove() fail.
        auto aside = local.dir / "parked";
        fs::rename(stale, aside);
        fs::create_directory(stale);
        require(writeFile(stale / "keep", {1}), "setup");
        bool saved = project.save(msg);
        fs::remove(stale / "keep");
        fs::remove(stale);
        fs::rename(aside, stale);
#endif
        require(!saved && project.dirty() && msg.find(reverted) != std::string::npos, "false success");
        require(fs::exists(stale) && project.canRedo(), "failed save lost history");
        require(project.redo() && project.dirty() && project.undo() && project.dirty(), "failed save lost retry");
        msg.clear();
        require(project.save(msg) && !fs::exists(stale) && !project.dirty(), "retry");
        Project check;
        require(check.open(root, inst, msg), "reload " + msg);
        require(check.historyError.empty(), check.historyError);
        std::vector<uint8_t> bytes;
        require(check.readPart(main, bytes) && bytes == std::vector<uint8_t>{1,5}, "unrelated edit lost");
        require(check.readPart(reverted, bytes) && bytes == std::vector<uint8_t>{3,4}, "B returned");
        require(!check.dirty() && check.redo() && check.dirty() && check.undo() && !check.dirty(), "return to reopened save");
        require(check.undo() && check.dirty() && check.redo() && !check.dirty(), "redo to reopened save");
        require(check.redo() && check.save(msg) && fs::exists(stale), "redo failed");
        require(check.undo() && check.save(msg) && !fs::exists(stale), "second undo");
        require(check.undo() && check.setPart(main, {1,8}) && check.dirty() && !check.canRedo(), "branch at saved depth");
        require(check.undo() && check.dirty() && check.redo() && check.dirty(), "discarded save is unreachable");
        require(check.save(msg), "branch save");
        check.markAuthoringDirty();
        require(check.undo() && check.redo() && check.dirty(), "authoring dirty lost on redo");
        require(check.save(msg) && !check.dirty(), "save authoring");
        check.begin("Drag");
        require(check.setPart(main, {1,7}) && !check.save(msg), "half-applied drag was saved");
        check.cancel();
        require(!check.dirty() && check.readPart(main, bytes) && bytes == std::vector<uint8_t>{1,8}, "cancelled drag");
        for (auto bad : {"../wrong", "/absolute", "C:/elsewhere", "\\rooted", "part:stream"})
            require(!check.setPart(bad, {7}), "invalid part accepted");
    }
    std::puts("PASS save failure, retry, unrelated edit, redo, undo, invalid part paths, save point, history branch, non-world edit, interrupted drag");
    return 0;
} catch (const std::exception& e) { std::fprintf(stderr, "%s\n", e.what()); return 1; }
