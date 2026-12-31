// Tests of our SCREAM and the SoundMgr facade on synthetic banks (no game data). ctest: bentley_audio.
#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include "../../ape-common/name_hash.h"
#include "audio_out.h"
#include "scream.h"
#include "soundmgr.h"
#include "xvag.h"

using scream::Bytes;

namespace {

namespace audio = ape::audio;

int g_fail = 0;
#define CHECK(c)                                                     \
    do {                                                             \
        if (!(c)) {                                                  \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); \
            ++g_fail;                                                \
        }                                                            \
    } while (0)

void be32(Bytes& b, size_t at, uint32_t v) {
    if (b.size() < at + 4) b.resize(at + 4);
    b[at] = uint8_t(v >> 24), b[at + 1] = uint8_t(v >> 16), b[at + 2] = uint8_t(v >> 8), b[at + 3] = uint8_t(v);
}
void be16(Bytes& b, size_t at, uint16_t v) {
    if (b.size() < at + 2) b.resize(at + 2);
    b[at] = uint8_t(v >> 8), b[at + 1] = uint8_t(v);
}
void le32(Bytes& b, uint32_t v) {
    for (int i = 0; i < 4; ++i) b.push_back(uint8_t(v >> (8 * i)));
}
void tag(Bytes& b, const char* t) { b.insert(b.end(), t, t + 4); }

// a grain: type, the u24 (an offset into the grain data, or a control grain's 3 bytes), the delay (ticks)
struct G {
    uint8_t type;
    uint32_t u24;
    uint32_t delay = 0;
};
struct SoundSpec {
    std::string name;
    int8_t volume = 127, group = 0;
    uint16_t flags = 0;
    uint8_t maxInstances = 0;
    std::vector<G> grains;
};

// a synthetic bank (klBS v8 in SBXF, the layout of notes/FORMATS.md)
struct BankBuilder {
    std::vector<SoundSpec> sounds;
    Bytes gdata;    // the grain data
    Bytes samples;  // block 1
    // a VAG sample: `frames` frames of a square wave (filter 0, shift 0, nibbles +-7); the end flag on the last
    uint32_t AddSample(int frames, bool loop) {
        const uint32_t at = uint32_t(samples.size());
        Bytes s(16, 0);  // the 16-byte header (type 0)
        for (int f = 0; f < frames; ++f) {
            uint8_t fr[16] = {0x00, 0x00};
            const uint8_t nib = (f & 1) ? 0x9 : 0x7;
            for (int i = 2; i < 16; ++i) fr[i] = uint8_t(nib | nib << 4);
            if (loop) fr[1] = f == 0 ? 6 : 2;
            if (f == frames - 1) fr[1] |= 1;
            s.insert(s.end(), fr, fr + 16);
        }
        samples.insert(samples.end(), s.begin(), s.end());
        return at;
    }
    // a tone record (0x18 bytes, then module 10: the envelope in seconds); its offset in the grain data
    uint32_t AddTone(uint32_t sample, uint32_t size, int8_t vol = 127, int8_t priority = 10, bool loop = false, float release = 0.0f) {
        const uint32_t at = uint32_t(gdata.size());
        Bytes t(0x18, 0);
        t[0] = uint8_t(priority), t[1] = uint8_t(vol), t[2] = uint8_t(int8_t(-74)), t[3] = 66;  // 22031 Hz
        t[8] = 2, t[9] = 2;
        be16(t, 0xA, 0x80FF), be16(t, 0xC, 0xDFE0);
        be16(t, 0xE, uint16_t(0x0100 | (loop ? 0x40 : 0)));  // modules right after +0x18 (no 0x4000 / 0x8000 floats)
        be32(t, 0x10, sample), be32(t, 0x14, size);
        const size_t m = t.size();
        be32(t, m, 10), be32(t, m + 4, 0x34);
        auto f = [&](size_t o, float v) {
            uint32_t u;
            std::memcpy(&u, &v, 4);
            be32(t, m + 8 + o, u);
        };
        // attack 0, decay 0, sustain 1 held, release
        f(0, 0), be32(t, m + 12, 0), f(8, 0), be32(t, m + 20, 0), f(16, 1), f(20, 1), f(24, 0), be32(t, m + 36, 0), be32(t, m + 40, 1);
        f(36, release), be32(t, m + 48, 0);
        be32(t, t.size(), 0);  // the end of the modules
        gdata.insert(gdata.end(), t.begin(), t.end());
        return at;
    }
    uint32_t AddData(const Bytes& d) {
        const uint32_t at = uint32_t(gdata.size());
        gdata.insert(gdata.end(), d.begin(), d.end());
        while (gdata.size() % 4) gdata.push_back(0);
        return at;
    }
    Bytes Build() const {
        Bytes k(0x40, 0);
        std::memcpy(k.data(), "klBS", 4);
        be32(k, 4, 8), be32(k, 8, 0x100);
        be16(k, 0x16, uint16_t(sounds.size()));
        const size_t soundTable = 0x40, grainTable = soundTable + 12 * sounds.size();
        size_t ng = 0;
        for (auto& s : sounds) ng += s.grains.size();
        const size_t gd = grainTable + 8 * ng;
        const size_t names = gd + gdata.size() + (16 - (gd + gdata.size()) % 16) % 16;
        be32(k, 0x1C, uint32_t(soundTable)), be32(k, 0x20, uint32_t(grainTable)), be32(k, 0x34, uint32_t(gd)), be32(k, 0x38, uint32_t(names));
        size_t g = 0;
        for (size_t i = 0; i < sounds.size(); ++i) {
            const auto& s = sounds[i];
            const size_t e = soundTable + 12 * i;
            k.resize(std::max(k.size(), e + 12));
            k[e] = uint8_t(s.volume), k[e + 1] = uint8_t(s.group);
            k[e + 4] = uint8_t(s.grains.size()), k[e + 5] = s.maxInstances;
            be16(k, e + 6, s.flags);
            be32(k, e + 8, uint32_t(8 * g));
            for (const G& gr : s.grains) {
                be32(k, grainTable + 8 * g, uint32_t(gr.type) << 24 | (gr.u24 & 0xFFFFFF));
                be32(k, grainTable + 8 * g + 4, gr.delay);
                ++g;
            }
        }
        k.resize(gd);
        k.insert(k.end(), gdata.begin(), gdata.end());
        k.resize(names);
        Bytes nb(16, 0);  // name block: name[8], the table's and the strings' offsets; 16-byte entries
        std::memcpy(nb.data(), "TESTBANK", 8);
        be32(nb, 8, 16), be32(nb, 12, uint32_t(16 + 16 * sounds.size()));
        Bytes strings;
        for (size_t i = 0; i < sounds.size(); ++i) {
            const size_t e = 16 + 16 * i;
            nb.resize(e + 16);
            be32(nb, e, uint32_t(strings.size()));
            be16(nb, e + 12, uint16_t(i));
            strings.insert(strings.end(), sounds[i].name.begin(), sounds[i].name.end());
            strings.push_back(0);
        }
        nb.insert(nb.end(), strings.begin(), strings.end());
        k.insert(k.end(), nb.begin(), nb.end());
        while (k.size() % 16) k.push_back(0);
        Bytes d;  // SBXD: u32 3, u32 2 blocks, (offset, size) x 2 from the payload
        be32(d, 0, 3), be32(d, 4, 2), be32(d, 8, 0x20), be32(d, 12, uint32_t(k.size()));
        be32(d, 16, uint32_t(0x20 + k.size())), be32(d, 20, uint32_t(samples.size()));
        d.resize(0x20);
        d.insert(d.end(), k.begin(), k.end());
        d.insert(d.end(), samples.begin(), samples.end());
        Bytes out;
        tag(out, "SBXF");
        le32(out, 0);
        tag(out, "SBXH"), le32(out, 8), le32(out, 0);
        tag(out, "SBXD"), le32(out, uint32_t(4 + d.size()));
        out.insert(out.end(), d.begin(), d.end());
        const uint32_t total = uint32_t(out.size() - 4);
        out[4] = uint8_t(total), out[5] = uint8_t(total >> 8), out[6] = uint8_t(total >> 16), out[7] = uint8_t(total >> 24);
        return out;
    }
};

uint32_t W(uint8_t a, uint8_t b, uint8_t c) { return uint32_t(a) << 16 | uint32_t(b) << 8 | c; }

// render `seconds`: the RMS of every 10 ms
std::vector<float> RenderBlocks(double seconds) {
    const int block = 480;
    std::vector<float> rms, buf(size_t(block) * 2);
    for (int i = 0; i < int(seconds * 100 + 0.5); ++i) {
        scream::Render(buf.data(), block);
        double a = 0;
        for (float v : buf) a += double(v) * v;
        rms.push_back(float(std::sqrt(a / double(buf.size()))));
    }
    return rms;
}
int FirstLoud(const std::vector<float>& r, float th = 1e-3f, int from = 0) {
    for (int i = from; i < int(r.size()); ++i)
        if (r[size_t(i)] > th) return i;
    return -1;
}
int LastLoud(const std::vector<float>& r, float th = 1e-3f) {
    for (int i = int(r.size()) - 1; i >= 0; --i)
        if (r[size_t(i)] > th) return i;
    return -1;
}

void Reset() {
    scream::Shutdown();
    scream::Config c;
    c.randomSeed = 1234;
    scream::Init(c);
}

void TestBankAndTone() {
    Reset();
    BankBuilder b;
    const uint32_t s0 = b.AddSample(200, false);  // 200 x 28 samples at 22031 Hz = 0.254 s
    const uint32_t t0 = b.AddTone(s0, 16 + 200 * 16);
    b.sounds.push_back({"Beep", 127, 0, 0, 0, {{1, t0, 0}}});
    b.sounds.push_back({"Empty", 127, 0, 0, 0, {}});
    const scream::BankHandle bh = scream::BankLoad(b.Build(), "test");
    CHECK(bh != 0);
    CHECK(scream::BankSoundCount(bh) == 2);
    CHECK(scream::BankSoundName(bh, 0) == "Beep");
    CHECK(scream::BankFindSound(bh, "beep") == 0);
    CHECK(scream::PlaySoundByName(bh, "Empty") == 0);  // no grains: not played
    const scream::SoundHandle h = scream::PlaySound(bh, 0);
    CHECK(h != 0 && scream::IsSoundAlive(h));
    const auto r = RenderBlocks(0.6);
    const int on = FirstLoud(r), off = LastLoud(r);
    CHECK(on >= 0 && on <= 1);
    CHECK(off >= 23 && off <= 27);  // 0.254 s
    CHECK(!scream::IsSoundAlive(h));
}

void TestLegacyMpegTone(uint32_t version, uint32_t frameHeader, uint32_t rate, size_t frameSize,
                        size_t frameCount, int8_t note, uint8_t fine) {
    if (!scream::HaveMp3Decoder()) return;
    Reset();
    BankBuilder b;
    constexpr size_t headerSize = 0x80;
    b.samples.resize(headerSize + frameCount * frameSize);
    be32(b.samples, 0x00, version);
    be32(b.samples, 0x0C, rate);
    be32(b.samples, 0x1C, uint32_t(frameSize));
    be32(b.samples, 0x24, rate / 10);  // 100 ms, shorter than the encoded frames
    be32(b.samples, 0x2C, 3);
    for (size_t frame = 0; frame < frameCount; ++frame)
        be32(b.samples, headerSize + frame * frameSize, frameHeader);  // zero side information and spectral data
    const uint32_t tone = b.AddTone(0, uint32_t(b.samples.size()));
    b.gdata[tone + 2] = uint8_t(note);
    b.gdata[tone + 3] = fine;
    be16(b.gdata, tone + 0xE, 0x1100);
    b.sounds.push_back({"MpegTone", 127, 0, 0, 0, {{1, tone, 0}}});
    const auto bank = scream::BankLoad(b.Build(), "mpeg-test");
    CHECK(bank != 0);
    const auto handle = scream::PlaySound(bank, 0);
    RenderBlocks(0.08);
    CHECK(scream::IsSoundAlive(handle));
    RenderBlocks(0.04);
    CHECK(!scream::IsSoundAlive(handle));
}

void TestWholeSampleLoop() {
    Reset();
    BankBuilder b;
    const uint32_t sample = b.AddSample(200, false);
    const uint32_t tone = b.AddTone(sample, 16 + 200 * 16);
    be16(b.gdata, tone + 0xE, 0x2100);  // whole-sample loop and the envelope module
    b.sounds.push_back({"WholeSampleLoop", 127, 0, 0, 0, {{1, tone, 0}}});
    const scream::BankHandle bank = scream::BankLoad(b.Build(), "test");
    const scream::SoundHandle handle = scream::PlaySound(bank, 0);
    const auto output = RenderBlocks(1.0);
    CHECK(FirstLoud(output) >= 0 && LastLoud(output) >= 95);
    CHECK(scream::IsSoundAlive(handle));
    scream::StopSound(handle);
    CHECK(LastLoud(RenderBlocks(0.1)) < 1);
    CHECK(!scream::IsSoundAlive(handle));
}

void TestDelaysAndRegisters() {
    Reset();
    BankBuilder b;
    const uint32_t s0 = b.AddSample(40, false);
    const uint32_t t0 = b.AddTone(s0, 16 + 40 * 16);
    b.sounds.push_back({"Twice", 127, 0, 0, 0, {{1, t0, 0}, {1, t0, 240}}});  // a tone, 240 ticks (1 s) later another
    // test register (cmp 1: the next grain only if local reg 0 == 5)
    b.sounds.push_back({"IfReg", 127, 0, 0, 0, {{34, W(0, 1, 5), 0}, {1, t0, 0}}});
    // reg 1 = 3; loop { reg 1 -= 1; reg 2 += 1; if reg 1 == 0: continue (leave) }
    b.sounds.push_back({"Loop",
                        127,
                        0,
                        0,
                        0,
                        {{30, W(1, 3, 0), 0}, {21, 0, 0}, {33, W(1, 0, 0), 0}, {32, W(2, 0, 0), 0}, {34, W(1, 1, 0), 0}, {23, 0, 0}, {22, 0, 0}, {38, 0, 100}}});
    b.sounds.push_back({"Global", 127, 0, 0, 0, {{30, W(0xFF, 42, 0), 0}, {38, 0, 100}}});  // global register 1 = 42
    const scream::BankHandle bh = scream::BankLoad(b.Build(), "test");
    scream::PlaySound(bh, 0);
    auto r = RenderBlocks(1.5);
    const int second = FirstLoud(r, 1e-3f, 20);
    CHECK(second >= 99 && second <= 102);  // 1 s (+- a tick)

    scream::PlaySound(bh, 1);
    r = RenderBlocks(0.3);
    CHECK(FirstLoud(r) < 0);  // reg 0 is 0: skipped
    scream::PlayParams pp;
    pp.mask = scream::PlayParams::kReg0;
    pp.regs[0] = 5;
    scream::PlaySound(bh, 1, &pp);
    r = RenderBlocks(0.3);
    CHECK(FirstLoud(r) >= 0);

    const scream::SoundHandle hl = scream::PlaySound(bh, 2);
    RenderBlocks(0.05);  // one pass of a loop per tick at most: 3 passes in 2 ticks
    CHECK(scream::GetSoundReg(hl, 2) == 0 && scream::GetSoundReg(hl, 3) == 3);

    scream::PlaySound(bh, 3);
    RenderBlocks(0.02);
    CHECK(scream::GetGlobalReg(1) == 42);
}

void TestStopAndOnStop() {
    Reset();
    BankBuilder b;
    const uint32_t s0 = b.AddSample(4, true);  // a looping tone
    const uint32_t tl = b.AddTone(s0, 16 + 4 * 16, 127, 10, true, 0.0f);
    const uint32_t s1 = b.AddSample(60, false);
    const uint32_t tt = b.AddTone(s1, 16 + 60 * 16, 127, 10, false);
    b.sounds.push_back({"~Loop", 127, 0, 0, 0, {{1, tl, 0}, {43, 0, 0}, {1, tt, 0}}});  // on stop: a tail tone
    b.sounds.push_back({"Stopper", 127, 0, 0, 0, {{1, tl, 0}, {24, 0, 24}}});           // the stop grain at 0.1 s
    const scream::BankHandle bh = scream::BankLoad(b.Build(), "test");
    const scream::SoundHandle h = scream::PlaySound(bh, 0);
    auto r = RenderBlocks(1.0);
    CHECK(FirstLoud(r) >= 0 && LastLoud(r) >= 95);  // loops
    CHECK(scream::IsSoundAlive(h));
    scream::StopSound(h);
    r = RenderBlocks(0.5);
    const int last = LastLoud(r);
    CHECK(last >= 5 && last <= 9);  // the tail tone (60 frames = 0.076 s) after the stop
    CHECK(!scream::IsSoundAlive(h));

    scream::PlaySound(bh, 1);
    r = RenderBlocks(0.5);
    CHECK(LastLoud(r) >= 9 && LastLoud(r) <= 11);
}

void TestPriorityAndLimits() {
    Reset();
    BankBuilder b;
    const uint32_t s0 = b.AddSample(4, true);
    const uint32_t lo = b.AddTone(s0, 16 + 64, 127, 5, true);
    const uint32_t hi = b.AddTone(s0, 16 + 64, 127, 50, true);
    b.sounds.push_back({"Low", 127, 0, 0, 0, {{1, lo, 0}}});
    b.sounds.push_back({"High", 127, 0, 0, 0, {{1, hi, 0}}});
    b.sounds.push_back({"Limited", 127, 0, 0x08, 2, {{1, lo, 0}}});  // at most 2 at once, more refused
    const scream::BankHandle bh = scream::BankLoad(b.Build(), "test");
    for (int i = 0; i < scream::kVoices; ++i) scream::PlaySound(bh, 1);
    RenderBlocks(0.02);
    CHECK(scream::GetStats().voices == scream::kVoices);
    const scream::SoundHandle low = scream::PlaySound(bh, 0);  // every voice is a higher priority: no voice
    RenderBlocks(0.05);
    CHECK(!scream::IsSoundAlive(low));
    scream::StopAll();
    for (int i = 0; i < scream::kVoices; ++i) scream::PlaySound(bh, 0);
    RenderBlocks(0.02);
    const scream::SoundHandle high = scream::PlaySound(bh, 1);  // steals the oldest low one
    RenderBlocks(0.05);
    CHECK(scream::IsSoundAlive(high));
    CHECK(scream::GetStats().voices == scream::kVoices);
    scream::StopAll();
    RenderBlocks(0.02);
    CHECK(scream::PlaySound(bh, 2) != 0);
    CHECK(scream::PlaySound(bh, 2) != 0);
    CHECK(scream::PlaySound(bh, 2) == 0);
}

void TestGroupsAndDucker() {
    Reset();
    BankBuilder b;
    const uint32_t s0 = b.AddSample(4, true);
    const uint32_t t0 = b.AddTone(s0, 16 + 64, 127, 10, true);
    // a ducker (grain 10): group 2's sound ducks group 1 to 0.25 (attack / release 0.05 s); off again at its end
    Bytes dk(24, 0);
    be16(dk, 0, 0), be16(dk, 2, 2), be32(dk, 4, 1u << 1), be32(dk, 8, 0x4000), be32(dk, 12, 0x0CCC), be32(dk, 16, 0x0CCC);
    const uint32_t duck = b.AddData(dk);
    Bytes off(24, 0);
    be16(off, 0, 0x8000);
    const uint32_t duckOff = b.AddData(off);
    b.sounds.push_back({"Music", 127, 1, 0, 0, {{1, t0, 0}}});
    b.sounds.push_back({"Dialog", 0, 2, 0, 0, {{10, duck, 0}, {38, 0, 120}, {10, duckOff, 0}}});
    const scream::BankHandle bh = scream::BankLoad(b.Build(), "test");
    scream::PlaySound(bh, 0);
    auto r = RenderBlocks(0.2);
    const float full = r.back();
    CHECK(full > 0.01f);
    scream::PauseGroups(1u << 1);
    r = RenderBlocks(0.1);
    CHECK(r.back() < 1e-5f);
    scream::ContinueGroups(1u << 1);
    r = RenderBlocks(0.1);
    CHECK(std::abs(r.back() - full) < full * 0.05f);
    scream::PlaySound(bh, 1);
    r = RenderBlocks(0.3);
    CHECK(std::abs(r.back() - full * 0.25f) < full * 0.05f);
    r = RenderBlocks(0.7);  // the ducker goes at 0.5 s, released in 0.05 s
    CHECK(std::abs(r.back() - full) < full * 0.05f);
    scream::SetGroupVolume(1, 0.5f);
    r = RenderBlocks(0.1);
    CHECK(std::abs(r.back() - full * 0.5f) < full * 0.05f);
}

void TestChildAndBranch() {
    Reset();
    BankBuilder b;
    const uint32_t s0 = b.AddSample(40, false);
    const uint32_t t0 = b.AddTone(s0, 16 + 40 * 16);
    Bytes c(0x14, 0);  // start child: volume 127, pan 0, mode 1 (the child's volume x the grain's), sound 1
    be32(c, 0, 127), be32(c, 4, 0), c[8] = 1, be32(c, 12, 1);
    const uint32_t child = b.AddData(c);
    Bytes br(0x14, 0);  // branch to sound 1 (voices kept)
    be32(br, 12, 1);
    br[9] = 1;
    const uint32_t branch = b.AddData(br);
    b.sounds.push_back({"Parent", 127, 0, 0, 0, {{5, child, 0}, {38, 0, 0}}});
    b.sounds.push_back({"Child", 127, 0, 0, 0, {{1, t0, 0}}});
    b.sounds.push_back({"Brancher", 127, 0, 0, 0, {{8, branch, 0}, {1, t0, 0}}});
    const scream::BankHandle bh = scream::BankLoad(b.Build(), "test");
    const scream::SoundHandle p = scream::PlaySound(bh, 0);
    RenderBlocks(0.02);
    CHECK(scream::ChildCount(p) == 1);
    auto r = RenderBlocks(0.2);
    CHECK(FirstLoud(r) == 0);
    RenderBlocks(0.3);
    CHECK(!scream::IsSoundAlive(p));  // waited for the child, then ended
    const scream::SoundHandle h = scream::PlaySound(bh, 2);
    r = RenderBlocks(0.3);
    CHECK(FirstLoud(r) >= 0);
    CHECK(!scream::IsSoundAlive(h));
}

void TestPitchAndRandom() {
    Reset();
    BankBuilder b;
    const uint32_t s0 = b.AddSample(200, false);
    const uint32_t t0 = b.AddTone(s0, 16 + 200 * 16);
    b.sounds.push_back({"Beep", 127, 0, 0, 0, {{1, t0, 0}}});
    // rand play (48): 1 of 2 one-grain choices (a tone, nothing), mode 1 avoiding the last pick
    Bytes rp(0x18, 0);
    rp[0] = 2, rp[1] = 1, rp[2] = 1, rp[3] = 1;
    for (int i = 5; i < 0x15; ++i) rp[size_t(i)] = 0xFF;
    const uint32_t rpo = b.AddData(rp);
    b.sounds.push_back({"Alt", 127, 0, 0, 0, {{48, rpo, 0}, {1, t0, 0}, {20, 0, 0}}});
    const scream::BankHandle bh = scream::BankLoad(b.Build(), "test");
    scream::PlayParams pp;
    pp.mask = scream::PlayParams::kPitch;
    pp.pitchMod = 1536;  // an octave up: half as long
    scream::PlaySound(bh, 0, &pp);
    auto r = RenderBlocks(0.4);
    CHECK(LastLoud(r) >= 11 && LastLoud(r) <= 14);
    int loud = 0;
    for (int i = 0; i < 6; ++i) {
        scream::PlaySound(bh, 1);
        r = RenderBlocks(0.3);
        loud += FirstLoud(r) >= 0;
    }
    CHECK(loud == 3);  // never the same pick twice: tone, nothing, tone, ...
    CHECK(scream::DopplerPitch(0) == 0);
    CHECK(scream::DopplerPitch(34.02f) > 230 && scream::DopplerPitch(34.02f) < 236);  // 1536 log2(1 / 0.9) = 233.5
}

void TestSoundMgr() {
    CHECK(ape::HashName("Name") == 0x0024728bu);
    CHECK(ape::HashName("Small") == 0x04b59ce7u);
    audio::InitParams ip;
    ip.openOutput = true;  // SDL_AUDIODRIVER=dummy under ctest: nothing reaches a speaker
    audio::Init(ip);
    BankBuilder b;
    const uint32_t s0 = b.AddSample(4, true);
    const uint32_t t0 = b.AddTone(s0, 16 + 64, 127, 10, true);
    b.sounds.push_back({"~Hum", 127, 0, 1, 0, {{1, t0, 0}}});   // (flags bit 0: a looping sound, 0x4dcadc)
    b.sounds.push_back({"Tone", 127, 0, 0, 0, {}});
    b.sounds.push_back({".Tone", 127, 0, 0, 0, {}});
    b.sounds.push_back({".Pulse", 127, 0, 0, 0, {}});
    b.sounds.push_back({"~Pulse", 127, 0, 0, 0, {}});
    Bytes bank = b.Build();
    tag(bank, "SPMD"), le32(bank, 76), le32(bank, 1);
    const size_t record = bank.size();
    bank.resize(record + 68);
    const auto writeLE = [&](size_t at, uint32_t v) {
        for (int i = 0; i < 4; ++i) bank[at + size_t(i)] = uint8_t(v >> (8 * i));
    };
    writeLE(4, uint32_t(bank.size() - 4));
    writeLE(record, ape::HashName("~Hum"));
    writeLE(record + 39, std::bit_cast<uint32_t>(35.0f));
    writeLE(record + 47, std::bit_cast<uint32_t>(1.0f));
    CHECK(audio::LoadBankFromMemory(std::move(bank), "TEST"));
    const audio::SoundDef* d = audio::FindSound("~HUM");  // by the XMB hash: any case
    CHECK(d && d->index == 0 && d->looping);
    CHECK(d && std::abs(d->maxAudible - 31.5f) < 1e-4f);
    CHECK(audio::FindSound("Hum") == nullptr);
    CHECK(audio::FindSoundForPlayback("hum") == d);
    const auto* tone = audio::FindSound("Tone");
    CHECK(tone && audio::FindSoundForPlayback("Tone") == tone);
    const auto* markedTone = audio::FindSound(".Tone");
    CHECK(markedTone && audio::FindSoundForPlayback(".Tone") == markedTone);
    CHECK(audio::FindSoundForPlayback("~..Tone") == tone);
    const auto* pulse = audio::FindSound(".Pulse");
    CHECK(pulse && audio::FindSoundForPlayback("Pulse") == pulse);
    const auto* ambientPulse = audio::FindSound("~Pulse");
    CHECK(ambientPulse && audio::FindSoundForPlayback("~Pulse") == ambientPulse);
    CHECK(audio::FindSoundForPlayback(".Hum") == nullptr);
    CHECK(audio::FindSoundForPlayback("") == nullptr);
    audio::SoundDef* e = audio::EditSound("~Hum");
    e->minDist = 1, e->maxDist = 11, e->volCurve = 1;
    audio::Listener l;  // at the origin, looking down -z
    audio::SetListener(l);
    auto sp = audio::Compute3D(*e, l, {5, 0, 0}, {}, false);
    CHECK(sp.pan == 90);  // on the right
    CHECK(std::abs(sp.volume - 0.6f) < 1e-4f);
    sp = audio::Compute3D(*e, l, {-3, 0, 0}, {}, false);
    CHECK(sp.pan == 270);
    sp = audio::Compute3D(*e, l, {0, 0, -20}, {}, false);
    CHECK(sp.pan == 0 && sp.volume == 0);
    audio::PlayRequest rq;
    rq.flags = audio::PlayRequest::k3D;
    rq.pos = {4, 0, 0};
    const audio::Handle h = audio::Play(d, rq);
    CHECK(h != 0 && audio::IsPlaying(h));
    audio::Update(0.016f);
    // past its cut-off (+0x28) a looping 3D sound is stopped and kept virtual (0x3193e8), back in range it starts
    // again (0x311b5c); a one-shot is not started past it
    {
        e->maxAudible = 8;
        CHECK(scream::IsSoundAlive(audio::ScreamHandle(h)));
        audio::Listener far = l;
        far.pos = {30, 0, 0};
        audio::SetListener(far);
        audio::Update(0.016f);
        CHECK(audio::IsPlaying(h) && audio::ScreamHandle(h) == 0);
        audio::SetListener(l);
        audio::Update(0.016f);
        CHECK(audio::IsPlaying(h) && scream::IsSoundAlive(audio::ScreamHandle(h)));
        audio::PlayRequest farRq = rq;
        farRq.pos = {40, 0, 0};
        const audio::Handle v = audio::Play(d, farRq);   // a loop out of range: virtual at once
        CHECK(v != 0 && audio::IsPlaying(v) && audio::ScreamHandle(v) == 0);
        audio::Stop(v, true);
        CHECK(!audio::IsPlaying(v));
        e->maxAudible = 60;
    }
    audio::LoadMixStates({{"SFX", "Music", "Dialog"}, {"MixState", "User1", "User2", "User3"}, {"Quiet", "=.25", "NOP", "=0"}});
    CHECK(audio::GroupIndex("Dialog") == 2);
    CHECK(audio::SetMixState("Quiet", 0));
    CHECK(std::abs(scream::GroupVolume(0) - 0.25f) < 1e-5f && scream::GroupVolume(2) == 0.0f && scream::GroupVolume(1) == 1.0f);
    // ActivateMixState: the active states stack (the latest that sets a group wins); off -> back to the others / full
    audio::LoadMixStates({{"SFX", "Music", "Dialog"}, {"MixState", "User1", "User2", "User3"}, {"Quiet", "=.25", "NOP", "=0"},
                            {"Half", "=.5", "=.5", "NOP"}});
    CHECK(audio::ActivateMixState("Quiet", true, 0));
    CHECK(audio::ActivateMixState("Half", true, 0));
    CHECK(std::abs(scream::GroupVolume(0) - 0.5f) < 1e-5f && std::abs(scream::GroupVolume(1) - 0.5f) < 1e-5f && scream::GroupVolume(2) == 0.0f);
    CHECK(audio::ActivateMixState("Half", false, 0));
    CHECK(std::abs(scream::GroupVolume(0) - 0.25f) < 1e-5f && scream::GroupVolume(1) == 1.0f);
    CHECK(audio::ActivateMixState("Quiet", false, 0));
    CHECK(scream::GroupVolume(0) == 1.0f && scream::GroupVolume(2) == 1.0f);
    CHECK(!audio::ActivateMixState("Nope", true, 0));
    // the SoundMgr's "Default" definition (0xe94920): min 40, max 60, start cut-off 60
    {
        const audio::SoundDef def0;
        CHECK(def0.minDist == 40 && def0.maxDist == 60 && def0.maxAudible == 60 && def0.distPerReg == 1);
    }
    audio::Stop(h, true);
    CHECK(!audio::IsPlaying(h));

    audio::PlayRequest voice;
    voice.exclusivityGroup = ape::HashName("Dialog");
    voice.exclusivityPriority = 2;
    const audio::Handle initialVoice = audio::Play(d, voice);
    CHECK(initialVoice != 0 && audio::IsPlaying(initialVoice));
    CHECK(audio::Play(d, voice) == 0);
    voice.exclusivityPriority = 1;
    CHECK(audio::Play(d, voice) == 0);

    audio::PlayRequest other = voice;
    other.exclusivityGroup = ape::HashName("Announcer");
    const audio::Handle otherVoice = audio::Play(d, other);
    CHECK(otherVoice != 0 && audio::IsPlaying(otherVoice));

    voice.exclusivityPriority = 3;
    const audio::Handle replacement = audio::Play(d, voice);
    CHECK(replacement != 0 && audio::IsPlaying(replacement));
    CHECK(!audio::IsPlaying(initialVoice) && audio::IsPlaying(otherVoice));
    audio::Stop(replacement, true);
    const audio::Handle nextVoice = audio::Play(d, voice);
    CHECK(nextVoice != 0 && audio::IsPlaying(nextVoice));
    audio::Stop(nextVoice, true);
    audio::Stop(otherVoice, true);
    audio::Shutdown();
}

}  // namespace

int main() {
    TestBankAndTone();
    TestLegacyMpegTone(1, 0xFFFB68C0u, 32000, 360, 8, -68, 124);  // padded bank tone
    TestLegacyMpegTone(0, 0xFFF364C0u, 24000, 144, 5, -72, 0);
    TestWholeSampleLoop();
    TestDelaysAndRegisters();
    TestStopAndOnStop();
    TestPriorityAndLimits();
    TestGroupsAndDucker();
    TestChildAndBranch();
    TestPitchAndRandom();
    scream::Shutdown();
    TestSoundMgr();
    if (g_fail) std::printf("%d failure(s)\n", g_fail);
    else std::printf("bentley_audio: all tests passed\n");
    return g_fail ? 1 : 0;
}
