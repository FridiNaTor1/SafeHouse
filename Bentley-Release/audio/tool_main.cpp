// bentley-audio: checks of our SCREAM against the game's data (notes/AUDIO.md). ROOT is a folder of the game's
// files (Audio/..., Levels/...: `cane-extractor --hackpack-dump extract`); nothing is played on a speaker, every
// render goes to a WAV file.
//
//   bentley-audio list ROOT BANK                       the bank's sounds and their grains
//   bentley-audio render ROOT BANK SOUND OUT.wav [--seconds S] [--stop-at S] [--reg N=V] [--greg N=V]
//                                                      [--set-reg-at S:N=V] [--bank OTHER]... [--log]
//   bentley-audio stream ROOT FILE.xvag OUT.wav        an XVAG stream decoded
//   bentley-audio census ROOT [--seconds S]            every bank (loose and in the cooked levels), every sound
//   bentley-audio replay ROOT CALLS.tsv OUT.wav [--log] a call list (from the RPCS3 trace) rendered
// Common: --hevag FILE (data/hevag.bin or the EBOOT's table) for the HEVAG streams.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <set>
#include <sstream>

#include "scream.h"
#include "xvag.h"

namespace fs = std::filesystem;
using scream::Bytes;

namespace {

fs::path g_root;
bool g_log = false;

bool ReadFile(const fs::path& p, Bytes& out) {
    std::ifstream f(p, std::ios::binary);
    if (!f) return false;
    out.assign(std::istreambuf_iterator<char>(f), {});
    return true;
}
// a game path: case-insensitive under ROOT (the game's paths and the archive's differ in case: Audio/MiniGames)
bool ReadGameFile(const std::string& path, Bytes& out) {
    std::string p = path;
    std::replace(p.begin(), p.end(), '\\', '/');
    if (ReadFile(g_root / p, out)) return true;
    fs::path cur = g_root;
    std::stringstream ss(p);
    std::string part;
    while (std::getline(ss, part, '/')) {
        if (part.empty()) continue;
        bool found = false;
        std::error_code ec;
        for (auto& e : fs::directory_iterator(cur, ec)) {
            std::string a = e.path().filename().string(), b = part;
            std::transform(a.begin(), a.end(), a.begin(), ::tolower);
            std::transform(b.begin(), b.end(), b.begin(), ::tolower);
            if (a == b) {
                cur = e.path(), found = true;
                break;
            }
        }
        if (!found) return false;
    }
    return ReadFile(cur, out);
}

bool WriteWav(const fs::path& p, const std::vector<float>& st, int channels, int rate) {
    std::ofstream f(p, std::ios::binary);
    if (!f) return false;
    auto u32 = [&](uint32_t v) { f.write(reinterpret_cast<const char*>(&v), 4); };
    auto u16 = [&](uint16_t v) { f.write(reinterpret_cast<const char*>(&v), 2); };
    const uint32_t data = uint32_t(st.size() * 2);
    f.write("RIFF", 4), u32(36 + data), f.write("WAVEfmt ", 8), u32(16), u16(1), u16(uint16_t(channels)), u32(uint32_t(rate));
    u32(uint32_t(rate * channels * 2)), u16(uint16_t(channels * 2)), u16(16), f.write("data", 4), u32(data);
    for (float v : st) {
        const int16_t s = int16_t(std::clamp(std::lround(v * 32767.0f), -32768L, 32767L));
        u16(uint16_t(s));
    }
    return true;
}

void InitEngine(const std::string& hevagPath) {
    scream::Config c;
    c.readFile = ReadGameFile;
    if (!hevagPath.empty()) ReadFile(hevagPath, c.hevagTable);
    if (g_log) c.log = [](const std::string& s) { std::cout << s << "\n"; };
    scream::Init(c);
}

std::string Arg(std::vector<std::string>& a, const std::string& name, const std::string& def = {}) {
    for (size_t i = 0; i + 1 < a.size(); ++i)
        if (a[i] == name) {
            std::string v = a[i + 1];
            a.erase(a.begin() + long(i), a.begin() + long(i) + 2);
            return v;
        }
    return def;
}
std::vector<std::string> Args(std::vector<std::string>& a, const std::string& name) {
    std::vector<std::string> out;
    for (std::string v; !(v = Arg(a, name)).empty();) out.push_back(v);
    return out;
}
bool Flag(std::vector<std::string>& a, const std::string& name) {
    auto it = std::find(a.begin(), a.end(), name);
    if (it == a.end()) return false;
    a.erase(it);
    return true;
}

scream::BankHandle LoadBankFile(const std::string& path) {
    Bytes b;
    if (!ReadGameFile(path, b) && !ReadFile(path, b)) {
        std::cerr << "no file " << path << "\n";
        return 0;
    }
    return scream::BankLoad(std::move(b), fs::path(path).stem().string());
}

// every SBXF inside a file (loose banks, cooked levels' SBKD)
std::vector<Bytes> BanksIn(const Bytes& d) {
    std::vector<Bytes> out;
    for (size_t i = 0; i + 8 <= d.size(); ++i) {
        if (std::memcmp(&d[i], "SBXF", 4) != 0) continue;
        const uint32_t z = uint32_t(d[i + 4]) | uint32_t(d[i + 5]) << 8 | uint32_t(d[i + 6]) << 16 | uint32_t(d[i + 7]) << 24;
        if (z < 8 || i + 4 + z > d.size()) continue;
        out.emplace_back(d.begin() + long(i), d.begin() + long(i + 4 + z));
        i += 3 + z;
    }
    return out;
}

double Rms(const std::vector<float>& s) {
    double a = 0;
    for (float v : s) a += double(v) * v;
    return s.empty() ? 0 : std::sqrt(a / double(s.size()));
}

int CmdList(std::vector<std::string> a) {
    if (a.size() < 2) return 2;
    g_root = a[0];
    InitEngine({});
    const scream::BankHandle b = LoadBankFile(a[1]);
    if (!b) return 1;
    for (int i = 0, n = scream::BankSoundCount(b); i < n; ++i) std::cout << i << "\t" << scream::BankSoundName(b, i) << "\n";
    return 0;
}

int CmdRender(std::vector<std::string> a) {
    const double seconds = std::stod(Arg(a, "--seconds", "6"));
    const double stopAt = std::stod(Arg(a, "--stop-at", "-1"));
    const auto regs = Args(a, "--reg"), gregs = Args(a, "--greg"), regsAt = Args(a, "--set-reg-at"), others = Args(a, "--bank");
    const std::string hevag = Arg(a, "--hevag");
    g_log = Flag(a, "--log");
    if (a.size() < 4) return 2;
    g_root = a[0];
    InitEngine(hevag);
    for (const auto& o : others) LoadBankFile(o);
    const scream::BankHandle b = LoadBankFile(a[1]);
    if (!b) return 1;
    int idx = scream::BankFindSound(b, a[2]);
    if (idx < 0 && !a[2].empty() && std::isdigit(static_cast<unsigned char>(a[2][0]))) idx = std::stoi(a[2]);
    if (idx < 0) {
        std::cerr << "no sound " << a[2] << "\n";
        return 1;
    }
    for (const auto& g : gregs) scream::SetGlobalReg(std::stoi(g), int8_t(std::stoi(g.substr(g.find('=') + 1))));
    scream::PlayParams pp;
    for (const auto& r : regs) {
        const int n = std::stoi(r);
        if (n >= 1 && n <= 4) pp.mask |= scream::PlayParams::kReg0 << (n - 1), pp.regs[n - 1] = int8_t(std::stoi(r.substr(r.find('=') + 1)));
    }
    const scream::SoundHandle h = scream::PlaySound(b, idx, &pp);
    if (!h) {
        std::cerr << "not started\n";
        return 1;
    }
    std::vector<float> out(size_t(seconds * scream::kSampleRate) * 2);
    const int block = 480;
    for (size_t f = 0; f < out.size() / 2; f += block) {
        const double t = double(f) / scream::kSampleRate;
        if (stopAt >= 0 && t >= stopAt && t < stopAt + double(block) / scream::kSampleRate) scream::StopSound(h);
        for (const auto& s : regsAt) {  // S:N=V
            const double at = std::stod(s);
            if (t >= at && t < at + double(block) / scream::kSampleRate) {
                const std::string rest = s.substr(s.find(':') + 1);
                scream::SetSoundReg(h, std::stoi(rest), int8_t(std::stoi(rest.substr(rest.find('=') + 1))));
            }
        }
        scream::Render(&out[f * 2], int(std::min<size_t>(block, out.size() / 2 - f)));
    }
    WriteWav(a[3], out, 2, scream::kSampleRate);
    std::cout << scream::BankSoundName(b, idx) << ": " << seconds << " s, rms " << Rms(out) << ", alive at end " << scream::IsSoundAlive(h) << "\n";
    scream::Shutdown();
    return 0;
}

int CmdStream(std::vector<std::string> a) {
    const std::string hevagPath = Arg(a, "--hevag");
    if (a.size() < 3) return 2;
    g_root = a[0];
    auto file = std::make_shared<Bytes>();
    if (!ReadGameFile(a[1], *file) && !ReadFile(a[1], *file)) return 1;
    Bytes hv;
    scream::HevagTable t;
    if (!hevagPath.empty() && ReadFile(hevagPath, hv)) t = scream::HevagTableFromBytes(hv);
    std::string err;
    auto s = scream::OpenXvag(file, t.empty() ? nullptr : &t, &err);
    if (!s) {
        std::cerr << err << "\n";
        return 1;
    }
    std::vector<int16_t> pcm(size_t(4096 * s->Channels()));
    std::vector<float> out;
    for (int n; (n = s->Read(pcm.data(), 4096)) > 0;)
        for (size_t i = 0; i < size_t(n * s->Channels()); ++i) out.push_back(pcm[i] / 32768.0f);
    WriteWav(a[2], out, s->Channels(), s->Rate());
    std::cout << a[1] << ": " << s->Channels() << " ch, " << s->Rate() << " Hz, " << out.size() / size_t(s->Channels()) << " frames\n";
    return 0;
}

int CmdCensus(std::vector<std::string> a) {
    const double seconds = std::stod(Arg(a, "--seconds", "2"));
    const std::string hevag = Arg(a, "--hevag");
    std::map<std::string, int> problems;
    if (a.empty()) return 2;
    g_root = a[0];
    scream::Config c;
    c.readFile = ReadGameFile;
    if (!hevag.empty()) ReadFile(hevag, c.hevagTable);
    c.log = [&](const std::string& s) {
        for (const char* k : {"failed", "not found", "outside", "none in this game", "no free", "instance limit", "has no grains"})
            if (s.find(k) != std::string::npos && ++problems[k] <= 3) std::cout << "  (" << s << ")\n";
    };
    scream::Init(c);
    int banks = 0, sounds = 0, started = 0, audible = 0;
    std::set<std::string> seen;
    std::vector<float> buf(size_t(scream::kSampleRate / 10) * 2);
    for (auto& e : fs::recursive_directory_iterator(g_root)) {
        const std::string ext = e.path().extension().string();
        if (ext != ".sbnk" && ext != ".cooked") continue;
        Bytes d;
        ReadFile(e.path(), d);
        int k = 0;
        for (Bytes& bb : BanksIn(d)) {
            const std::string key = std::to_string(bb.size()) + ":" + std::to_string(std::hash<std::string>()(std::string(bb.begin(), bb.end())));
            if (!seen.insert(key).second) continue;
            const scream::BankHandle b = scream::BankLoad(std::move(bb), e.path().stem().string() + "#" + std::to_string(k++));
            if (!b) {
                ++problems["bank parse"];
                continue;
            }
            ++banks;
            for (int i = 0, n = scream::BankSoundCount(b); i < n; ++i) {
                ++sounds;
                const scream::SoundHandle h = scream::PlaySound(b, i);
                if (!h) continue;
                ++started;
                double rms = 0;
                for (double t = 0; t < seconds; t += 0.1) {
                    if (t >= seconds - 0.5) scream::StopSound(h);
                    scream::Render(buf.data(), int(buf.size() / 2));
                    rms = std::max(rms, Rms(buf));
                }
                audible += rms > 1e-4;
                scream::StopAll();
            }
            scream::BankUnload(b);
        }
    }
    const auto st = scream::GetStats();
    std::cout << "banks " << banks << ", sounds " << sounds << ", started " << started << ", audible " << audible << ", ticks " << st.ticks << "\n";
    for (auto& [k, n] : problems) std::cout << "  " << k << ": " << n << "\n";
    scream::Shutdown();
    return 0;
}

// a call list: one call per line, tab-separated: time (s), call, arguments
//   bank   PATH ID                      load a bank under the trace's id (its klBS address)
//   play   ID INDEX HANDLE [mask vol pan pitch bend regs emask lowpass send gain]   PlaySound, SndPlayParams
//   params HANDLE mask vol pan pitch bend regs emask lowpass send gain              SetSoundParams
//   stop   HANDLE MODE                  StopSound (mode 1 kills the voices, 0 releases them)
//   reg    HANDLE REG VALUE             SetSoundReg
//   volumes MASTER G0 .. G30            the master and group volumes (peeked from the game's table)
//   pause / continue MASK               PauseGroups / ContinueGroups
int CmdReplay(std::vector<std::string> a) {
    const std::string hevag = Arg(a, "--hevag");
    const double extra = std::stod(Arg(a, "--tail", "2"));
    g_log = Flag(a, "--log");
    if (a.size() < 3) return 2;
    g_root = a[0];
    InitEngine(hevag);
    std::ifstream in(a[1]);
    struct Call {
        double t;
        std::vector<std::string> f;
    };
    std::vector<Call> calls;
    for (std::string line; std::getline(in, line);) {
        if (line.empty() || line[0] == '#') continue;
        std::stringstream ss(line);
        Call c;
        std::string t;
        std::getline(ss, t, '\t');
        c.t = std::stod(t);
        for (std::string f; std::getline(ss, f, '\t');) c.f.push_back(f);
        calls.push_back(std::move(c));
    }
    std::sort(calls.begin(), calls.end(), [](const Call& x, const Call& y) { return x.t < y.t; });
    std::map<std::string, scream::BankHandle> banks;
    std::map<std::string, scream::SoundHandle> handles;  // the trace's handle -> ours
    const double end = (calls.empty() ? 0 : calls.back().t) + extra;
    std::vector<float> out(size_t(end * scream::kSampleRate) * 2 + 2);
    size_t ci = 0, played = 0, failed = 0;
    auto params = [](const std::vector<std::string>& f, size_t i) {
        scream::PlayParams p;
        if (f.size() < i + 6) return p;
        p.mask = uint32_t(std::stoul(f[i], nullptr, 16));
        p.volume = std::stof(f[i + 1]), p.pan = std::stoi(f[i + 2]), p.pitchMod = std::stoi(f[i + 3]), p.bend = std::stof(f[i + 4]);
        const uint32_t r = uint32_t(std::stoul(f[i + 5], nullptr, 16));
        for (int k = 0; k < 4; ++k) p.regs[k] = int8_t(r >> (24 - 8 * k));
        p.mask &= scream::PlayParams::kPitch | scream::PlayParams::kBend | scream::PlayParams::kVolume | scream::PlayParams::kPan |
                  scream::PlayParams::kEffect | (0xFu << 16);
        if (f.size() >= i + 10 && (p.mask & scream::PlayParams::kEffect)) {  // effect mask, low-pass, send, gain
            p.lowpassHz = std::stof(f[i + 7]), p.reverbSend = std::stof(f[i + 8]), p.effectGain = std::stof(f[i + 9]);
            p.user = uint32_t(std::stoul(f[i + 6], nullptr, 16));  // (the effect mask, for `effect` below)
        } else
            p.mask &= ~scream::PlayParams::kEffect;
        return p;
    };
    // the effect block changes only the fields its mask names (2 low-pass, 0xe0 sends, 0x800 the gain): the rest
    // keep the handle's last values
    struct Fx {
        float lp = 23999, send = 0, gain = 1;
        bool lpSet = false;   // the filter slot 1 given once: kLowpass from then on
    };
    std::map<std::string, Fx> fx;
    auto effect = [&](const std::string& h, scream::PlayParams& p) {
        if (!(p.mask & scream::PlayParams::kEffect)) return;
        Fx& e = fx[h];
        if (p.user & 2) e.lp = p.lowpassHz, e.lpSet = true;
        if (p.user & 0xE0) e.send = p.reverbSend;
        if (p.user & 0x800) e.gain = p.effectGain;
        p.lowpassHz = e.lp, p.reverbSend = e.send, p.effectGain = e.gain, p.user = 0;
        if (e.lpSet) p.mask |= scream::PlayParams::kLowpass;
    };
    for (size_t f = 0; f < out.size() / 2;) {
        const double t = double(f) / scream::kSampleRate;
        for (; ci < calls.size() && calls[ci].t <= t; ++ci) {
            const auto& c = calls[ci].f;
            if (c.empty()) continue;
            if (c[0] == "bank" && c.size() >= 3) banks[c[2]] = LoadBankFile(c[1]);
            else if (c[0] == "play" && c.size() >= 4) {
                auto pp = params(c, 4);
                fx.erase(c[3]);
                effect(c[3], pp);
                const scream::SoundHandle h = banks.count(c[1]) ? scream::PlaySound(banks[c[1]], std::stoi(c[2]), &pp) : 0;
                handles[c[3]] = h;
                h ? ++played : ++failed;
            } else if (c[0] == "params" && c.size() >= 2 && handles.count(c[1])) {
                auto pp = params(c, 2);
                effect(c[1], pp);
                scream::SetSoundParams(handles[c[1]], pp);
            }
            else if (c[0] == "stop" && c.size() >= 3 && handles.count(c[1])) scream::StopSound(handles[c[1]], c[2] == "1");  // (mode 1: voices killed, 0: released)
            else if (c[0] == "reg" && c.size() >= 4 && handles.count(c[1])) scream::SetSoundReg(handles[c[1]], std::stoi(c[2]), int8_t(std::stoi(c[3])));
            else if (c[0] == "pause" && c.size() >= 2) scream::PauseGroups(uint32_t(std::stoul(c[1], nullptr, 16)));
            else if (c[0] == "continue" && c.size() >= 2) scream::ContinueGroups(uint32_t(std::stoul(c[1], nullptr, 16)));
            else if (c[0] == "volumes" && c.size() >= 33) {  // master, then the 31 group volumes
                scream::SetMasterVolume(std::stof(c[1]));
                for (int g = 0; g < 31; ++g) scream::SetGroupVolume(g, std::stof(c[size_t(2 + g)]));
            }
        }
        const size_t n = std::min<size_t>(scream::kFramesPerTick, out.size() / 2 - f);
        scream::Render(&out[f * 2], int(n));
        f += n;
    }
    WriteWav(a[2], out, 2, scream::kSampleRate);
    std::cout << "replay: " << calls.size() << " calls, " << played << " sounds started, " << failed << " not, " << end << " s\n";
    scream::Shutdown();
    return 0;
}

}  // namespace

int main(int argc, char** argv) {
    std::vector<std::string> a(argv + 1, argv + argc);
    if (a.empty()) {
        std::cerr << "bentley-audio list|render|stream|census|replay ... (see tool_main.cpp)\n";
        return 2;
    }
    const std::string cmd = a[0];
    a.erase(a.begin());
    int r = 2;
    if (cmd == "list") r = CmdList(a);
    else if (cmd == "render") r = CmdRender(a);
    else if (cmd == "stream") r = CmdStream(a);
    else if (cmd == "census") r = CmdCensus(a);
    else if (cmd == "replay") r = CmdReplay(a);
    if (r == 2) std::cerr << "bad arguments\n";
    return r;
}
