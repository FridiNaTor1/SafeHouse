#pragma once

#include "dev_entry.h"
#include "dev_snapshot.h"
#include <atomic>
#include <optional>
#include <string_view>

namespace slyforge::dev {
// Single simulation producer. Readers only pin small immutable records, never
// a game object, a snapshot full of entities or the transport's session token.
class History {
public:
    static constexpr unsigned Capacity = 64, PageSize = 16;
    struct Event {
        uint64_t sequence, frame;
        unsigned serial;
        int record;
        const char* kind;
        std::string modId;
    };
    using Entry = std::shared_ptr<const Event>;
    struct Page {
        uint64_t next{}, dropped{};
        bool more{};
        unsigned size{};
        std::array<Entry, PageSize> items{};
    };

    // Called at the same outer-frame boundary as the inspector. An unavailable
    // snapshot is not a world exit. Only unload or a new identity ends a world.
    bool observe(const Snapshot& state) {
        if (!state.inWorld || !state.worldEpoch || !state.worldSerial || state.record < 0) return false;
        const bool changed = epoch != state.worldEpoch || serial != state.worldSerial;
        if (changed) unload();
        frame = state.frame;
        if (changed) {
            epoch = state.worldEpoch;
            serial = state.worldSerial;
            record = state.record;
            emit("world.loaded");
        }
        if (paused != state.paused) {
            paused = state.paused;
            emit(paused ? "world.paused" : "world.resumed");
        }
        return changed;
    }

    void unload() {
        if (serial) emit("world.unloaded");
        epoch = serial = 0;
        paused = false;
    }

    void started(const std::string& id) { if (!id.empty()) emit("mod.started", id); }
    void stopped(const std::string& id, bool ok) {
        if (!id.empty()) emit(ok ? "mod.stopped" : "mod.failed", id);
    }
    void reloaded(const std::string& id, ReloadStatus status) {
        if (!id.empty()) emit(status == ReloadStatus::Applied ? "reload.applied" :
            status == ReloadStatus::RestartRequired ? "reload.restartRequired" : "reload.rejected", id);
    }

    std::optional<Page> read(uint64_t cursor, unsigned count) const {
        if (!count || count > PageSize) return {};
        // Copy at most a page. If the producer laps us, take a fresh watermark
        // and calculate the entire gap from the client's original cursor.
        for (int attempt = 0; attempt < 3; ++attempt) {
            const uint64_t end = published.load();
            if (cursor > end) return {};
            Page page;
            page.next = cursor;
            if (end - cursor > Capacity) {
                page.dropped = end - cursor - Capacity;
                page.next += page.dropped;
            }
            while (page.next < end && page.size < count) {
                auto item = entries[page.next % Capacity].load();
                if (!item || item->sequence != page.next + 1) break;
                page.items[page.size++] = std::move(item);
                ++page.next;
            }
            if (page.next == end || page.size == count) {
                page.more = page.next < end;
                return page;
            }
        }
        return {};
    }
private:
    uint64_t frame{}, epoch{};
    unsigned serial{};
    int record{};
    bool paused{};
    std::array<PublishedEntry<Entry>, Capacity> entries{};
    std::atomic<uint64_t> published{};

    void emit(const char* kind, const std::string& id = {}) {
        if (!serial || id.size() > 64) return;
        const auto previous = published.load();
        if (previous == UINT64_MAX) return;
        Entry event = std::make_shared<Event>(Event{previous + 1, frame, serial, record, kind, id});
        entries[previous % Capacity].store(std::move(event));
        published.store(previous + 1);
    }
};
}
