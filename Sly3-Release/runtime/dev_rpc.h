#pragma once

#include <atomic>
#include <chrono>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include "dev_history.h"
#include "dev_capture.h"
#include "dev_debug.h"

namespace slyforge::commands::assetApi { class Store; }
namespace slyforge::dev {
class ShaderQueue;
inline constexpr unsigned MaxSessionRequests = 32;
inline constexpr unsigned ProfilePage = 128;
inline constexpr unsigned MaxFrame = 65536; // UTF-8 bytes, excluding the length prefix.

// One pipe worker produces at most one command. Only the simulation thread
// touches the lease or invokes the native service. A zero FOV releases it.
class CameraQueue {
    using Clock = std::chrono::steady_clock;
    struct Command {
        uint64_t owner{}, epoch{};
        unsigned serial{};
        float fov{};
        Clock::time_point deadline{};
    } command, lease;
    enum class Phase { Idle, Pending, Running, Done };
    std::atomic<Phase> phase{Phase::Idle};
    std::atomic<uint64_t> owner{1};
    std::function<bool()> connected; // Only the pipe worker probes the transport.
    int result{};
public:
    explicit CameraQueue(std::function<bool()> probe = {}) : connected(std::move(probe)) {}
    void revoke() { ++owner; }
    int submit(const Snapshot&, float fov, std::chrono::milliseconds timeout);
    void pump(const Snapshot&, const std::function<bool(float)>& apply);
};

// Only the pipe worker reads files. The engine consumes one owned byte buffer
// at a simulation boundary. Neither thread waits for the other during teardown.
class ReloadQueue {
public:
    using Bytes = std::vector<uint8_t>;
    struct Candidate {
        Bytes code;
        ReloadStatus failure = ReloadStatus::Rejected; // empty code only
        std::shared_ptr<commands::assetApi::Store> assets{};
    };
    struct Reply {
        ReloadStatus status = ReloadStatus::Rejected;
        uint64_t frame{};
        int error{};
    };
    using Loader = std::function<Candidate(const std::string&, const std::string&, const std::string&)>;
    using Apply = std::function<ReloadStatus(Candidate)>;
    explicit ReloadQueue(Loader loader, std::function<bool()> probe = {})
        : load(std::move(loader)), connected(std::move(probe)) {}
    Reply submit(const Snapshot&, const std::string& id, const std::string& digest,
                 const std::string& stage, std::chrono::milliseconds timeout);
    void pump(const Snapshot&, const Apply&, History* history = nullptr, const std::string& project = {});
private:
    using Clock = std::chrono::steady_clock;
    enum class Phase { Idle, Pending, Running, Done };
    std::atomic<Phase> phase{Phase::Idle};
    Loader load;
    std::function<bool()> connected;
    Candidate staged;
    Clock::time_point deadline{};
    uint64_t epoch{};
    unsigned serial{};
    Reply reply{};
};

// Each connection starts in a fresh random namespace. A read pins one immutable
// snapshot. Re-authentication and refresh invalidate the previous handle range.
struct Session {
    explicit Session(uint64_t seed, CameraQueue* queue = nullptr, ReloadQueue* reload = nullptr,
                     const History* source = nullptr, uint64_t streamId = 0,
                     DebugControl* control = nullptr, const FrameHistory* timing = nullptr, ShaderQueue* shader = nullptr)
        : next(seed), edits(queue), reloads(reload), history(source), stream(streamId),
          debugger(control), frames(timing), shaders(shader) {}
    Session(const Session&) = delete;
    ~Session();
    void revoke();
    uint64_t next{}, world{};
    CameraQueue* const edits;
    ReloadQueue* const reloads;
    const History* const history;
    const uint64_t stream;
    DebugControl* const debugger;
    const FrameHistory* const frames;
    ShaderQueue* const shaders;
    uint64_t subscription{};
    uint64_t debugId{};
    bool authenticated{}, monitor{}, profiling{}, debugging{}, capturing{}, shaderEditing{};
    Snapshot pinned{};
    void release() { world = 0; pinned = {}; }
};

std::string respond(std::string_view request, std::string_view token,
                    Session& session, const Snapshot& state,
                    std::chrono::milliseconds timeout = std::chrono::seconds(1));
}
