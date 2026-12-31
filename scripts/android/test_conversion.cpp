// Linux host check, once with each game's -I directory. No disc, decoder library or Android SDK.
#include "workpool.h"
#include "../../platform/installer/android_conversion.h"

#include <atomic>
#include <cassert>
#include <iostream>
#include <iterator>
#include <unistd.h>

namespace fs = std::filesystem;
using cane::installer::AndroidConversionLimits;

static void checkLimits()
{
    constexpr const char* workers = "SLY_ANDROID_CONVERT_THREADS";
    constexpr const char* memory = "SLY_ANDROID_CONVERT_BUDGET_MB";
    unsetenv(workers);
    unsetenv(memory);
    auto limits = AndroidConversionLimits::read();
    assert(limits.threads == 1 && limits.budget == (128ull << 20));
    for (const char* invalid : {"", "-1", "3x", " 32", "99999999999999"})
    {
        setenv(workers, invalid, 1);
        setenv(memory, invalid, 1);
        limits = AndroidConversionLimits::read();
        assert(limits.threads == 1 && limits.budget == (128ull << 20));
    }
    setenv(workers, "0", 1);
    setenv(memory, "1", 1);
    limits = AndroidConversionLimits::read();
    assert(limits.threads == 1 && limits.budget == (64ull << 20));
    setenv(workers, "16", 1);
    setenv(memory, "1536", 1);
    setenv("SLY2N_CONVERT_THREADS", "16", 1);
    limits = AndroidConversionLimits::read();
    assert(limits.threads == 2 && limits.budget == (256ull << 20));
    assert(limits.weight("music", 16 << 20) == (192ull << 20));
    assert(limits.weight("dialog", 1024) == 8192);
    CWorkPool pool(int(limits.threads), limits.budget, true);
    assert(pool.Cthread() == 2);
    std::atomic<int> running{0}, finished{0};
    for (int i = 0; i < 80; ++i)
    {
        const auto weight = limits.weight(i % 2 ? "movie" : "world", 1);
        assert(weight > limits.budget);
        pool.Push([&] {
            ++running;
            std::this_thread::yield();
            assert(running == 1);
            --running;
            ++finished;
        }, weight);
    }
    pool.Wait();
    assert(finished == 80);
}

// Synthetic packets use the game's four-byte private-stream tag. The test decoder
// exposes the same interface, and rejects concurrent decoder lifetimes.
struct Reader
{
    std::vector<std::pair<uint32_t, std::vector<uint8_t>>> packets;
    std::size_t next = 0;
    bool failed = false, elementary = false;
    bool FElementary() const { return elementary; }
    bool FReadFailed() const { return failed; }
    bool FNextPacket(uint32_t* id, const uint8_t** data, std::size_t* size)
    {
        if (next == packets.size()) return false;
        const auto& packet = packets[next++];
        *id = packet.first;
        *data = packet.second.data();
        *size = packet.second.size();
        return true;
    }
};

struct Decoder
{
    static inline int live = 0;
    bool m_fHeader = false;
    int m_rate = 0;
    std::deque<int16_t> m_pcm;
    Decoder() { ++live; assert(live == 1); }
    ~Decoder() { --live; }
    void AddPacket(const uint8_t* p, std::size_t n)
    {
        assert(n == 6);
        if (p[3] == 99) return;
        m_fHeader = true;
        m_rate = 32000 + p[3];
        m_pcm.insert(m_pcm.end(), p + 4, p + n);
    }
};

struct Track { int rate; std::vector<int16_t> asample; };

static void checkMovie(const fs::path& folder)
{
    const auto path = folder / "Movies" / "test.m2v";
    Reader source;
    source.packets.push_back({0xE0, {0, 1, 2}});
    for (int frame = 0; frame < 2; ++frame)
        for (int number = 11; number > 0; --number)
            source.packets.push_back({0xBD, {0, 0, 0, uint8_t(number), uint8_t(number), uint8_t(frame)}});
    source.packets.push_back({0xBD, {0, 0, 0, 0}});
    source.packets.push_back({0xBD, {0, 0, 0, 99, 0, 0}});
    source.packets.push_back({0xE0, {3, 0, 4}});
    int written = 0;
    uint64_t bytes = 0;
    std::string error;
    auto write = [&](int number, const Track& track) {
        ++written;
        assert(!Decoder::live && written == number && track.rate == 32000 + number);
        const auto value = int16_t(number);
        assert(track.asample == std::vector<int16_t>({value, 0, value, 1}));
        return true;
    };
    auto run = [&](Reader input, const fs::path& file, auto writer) {
        error.clear();
        written = 0;
        return cane::installer::convertMovie<Decoder, Track>(input, file, bytes, writer, error);
    };
    assert(run(source, path, write) && written == 11 && bytes == 6 && error.empty());
    {
        std::ifstream in(path, std::ios::binary);
        const std::string video(std::istreambuf_iterator<char>{in}, {});
        assert(video == std::string("\0\1\2\3\0\4", 6));
    }
    assert(!run(source, path / "blocked", write) && !error.empty());
    auto failed = source;
    failed.failed = true;
    assert(!run(failed, path, write) && !written && !error.empty());
    auto elementary = source;
    elementary.elementary = true;
    assert(!run(elementary, path, write) && !written && !error.empty());
    assert(!run(Reader{}, path, write) && !written && !error.empty());
    auto stop = [&](int, const Track&) { ++written; error = "audio write failed"; return false; };
    assert(!run(source, path, stop) && written == 1 && error == "audio write failed");
}

int main()
{
    checkLimits();
    const auto folder = fs::temp_directory_path() / ("safehouse-conversion-" + std::to_string(getpid()));
    if (!fs::create_directory(folder)) return 1;
    checkMovie(folder);
    fs::remove_all(folder);
    std::cout << "Android converter limits, movie packets and failures passed\n";
}
