#pragma once
// cane-extractor --hackpack-dump: Havok and audio commands (hp-havok, 2026-11-24).
//   hkx FILE [MAX]                     a Havok file (packfile or tagfile) as text: every object and member
//   anim-stats DIR|PSARC               decode every animation: quantization use, block seam errors, failures
//   anim IN OUTDIR [SKEL] [MATCH]     animations -> glTF (+ a PNG sheet of stick-figure poses); IN: an .hkx or a
//                                      .san.cooked (its HKAF resources whose path contains MATCH); SKEL: an .hkx or
//                                      .san.cooked holding the skeleton (found by the binding's skeleton name)
//   hkx-le-check DIR|PSARC             every packfile -> little-endian -> back: exact? and decodes the same?
//   sbnk FILE OUTDIR                  a SCREAM bank (.sbnk, or a cooked SBKD payload): text dump + one WAV per sample
//   xvag FILE OUT.wav [TABLE]          an XVAG stream as WAV (TABLE: the EBOOT or data/hevag.bin, for HEVAG)
//   audio-stats DIR|PSARC [TABLE]      parse every bank and stream; decode every stream (MPEG needs FFmpeg)
//   physics IN OUTDIR [MATCH]          physics files (an .hkx, or a .san.cooked's HVKF resources whose path contains
//                                      MATCH) -> <name>.txt (bodies, motions, materials, shapes) + <name>.obj (world)
//   hkx-list DIR|PSARC [MATCH]         every Havok file (name contains MATCH): skeletons, animations (frames, skeleton)
//   anim-render LEVEL GEOM ANIM OUTDIR [MATCH]  a character (GEOM, e.g. STATIC_Bentley, in the cooked LEVEL) skinned
//                                      by an animation (ANIM: an .hkx, or a .san.cooked + MATCH) -> 720 px PNG frames
//   hkx-census DIR                     classes, formats and animation kinds over every .hkx / cooked level in DIR
#include <iostream>

#define STB_IMAGE_WRITE_STATIC
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb/stb_image_write.h"

#include "hp_formats.h"
#include "hp_anim.h"
#include "hp_animrender.h"
#include "hp_audio.h"
#include "hp_physics.h"

namespace hp {

// every archive file / cooked resource of a folder of extracted files, or of a decrypted .psarc, whose name ends
// in one of exts (lower case, e.g. ".hkx"); cooked levels are opened and their resources (XXXD payloads) passed on
inline void forEachAsset(const fs::path& where, const std::vector<std::string>& exts, const std::function<bool(const Bytes&)>& keep,
                         const std::function<void(const std::string&, const Bytes&)>& fn) {
    auto wanted = [&](const std::string& n) {
        const std::string l = lower(n);
        for (const auto& e : exts)
            if (l.size() >= e.size() && l.compare(l.size() - e.size(), e.size(), e) == 0) return true;
        return false;
    };
    auto cooked = [&](const std::string& n, Bytes b) {
        const Cooked c = Cooked::parse(std::move(b));
        for (const auto& r : c.resources)
            if (keep(r.data)) fn(n + ":" + r.group + ":" + r.path, r.data);
    };
    if (fs::is_regular_file(where)) {
        Psarc p(std::make_shared<FileSource>(where.string()));
        for (size_t i = 0; i < p.entries().size(); ++i) {
            const std::string& n = p.entries()[i].name;
            if (n.find(".san.cooked") != std::string::npos) cooked(n, p.read(i));
            else if (wanted(n)) fn(n, p.read(i));
        }
        return;
    }
    for (const auto& e : fs::recursive_directory_iterator(where)) {
        if (!e.is_regular_file()) continue;
        const std::string n = e.path().string();
        if (n.find(".san.cooked") != std::string::npos) cooked(n, readFile(e.path()));
        else if (wanted(n)) fn(n, readFile(e.path()));
    }
}
inline void forEachHkx(const fs::path& where, const std::function<void(const std::string&, const Bytes&)>& fn) {
    forEachAsset(where, {".hkx"}, [](const Bytes& b) { return hk::isHkx(b.data(), b.size()); }, fn);
}
inline int mediaDump(const std::vector<std::string>& args) {
    const std::string cmd = args[0];
    auto arg = [&](size_t i) { return i < args.size() ? args[i] : std::string(); };
    if (cmd == "hkx") {
        const Bytes b = readFile(arg(1));
        const hk::Doc d = hk::read(b);
        std::cout << hk::dumpDoc(d, arg(2).empty() ? 16 : size_t(std::stoul(arg(2))));
        return 0;
    }
    if (cmd == "hkx-census") {
        std::map<std::string, size_t> classes, formats, errors;
        size_t files = 0;
        forEachHkx(arg(1), [&](const std::string& name, const Bytes& b) {
            ++files;
            try {
                const hk::Doc d = hk::read(b);
                ++formats[d.format + " " + d.version];
                for (const auto& o : d.objects) ++classes[o.cls];
                for (const auto& u : d.unknownClasses) ++errors["unknown class " + u];
            } catch (const std::exception& e) {
                ++errors[e.what()];
                if (errors[e.what()] == 1) std::cerr << name << ": " << e.what() << "\n";
            }
        });
        std::cout << files << " files\n";
        for (auto& [k, v] : formats) std::cout << "format " << v << " " << k << "\n";
        for (auto& [k, v] : classes) std::cout << "class " << v << " " << k << "\n";
        for (auto& [k, v] : errors) std::cout << "error " << v << " " << k << "\n";
        return errors.empty() ? 0 : 1;
    }
    if (cmd == "anim") {
        // inputs: (name, bytes) of animation files
        std::vector<std::pair<std::string, Bytes>> in;
        const std::string match = lower(arg(4));
        auto load = [&](const fs::path& f, const std::string& m, std::vector<std::pair<std::string, Bytes>>& out) {
            if (f.string().find(".san.cooked") != std::string::npos) {
                const Cooked c = Cooked::parse(readFile(f));
                for (const auto& r : c.resources)
                    if (hk::isHkx(r.data.data(), r.data.size()) && (m.empty() || lower(r.path).find(m) != std::string::npos)) out.push_back({r.path, r.data});
            } else
                out.push_back({f.filename().string(), readFile(f)});
        };
        load(arg(1), match, in);
        std::vector<hk::Skeleton> skels;
        auto addSkeletons = [&](const Bytes& b) {
            try {
                const hk::Doc d = hk::read(b);
                for (const hk::Object* o : d.all("hkaSkeleton", hk::hackpackClassLayout())) skels.push_back(hk::readSkeleton(*o));
            } catch (...) {
            }
        };
        if (!arg(3).empty() && arg(3) != "-") {
            std::vector<std::pair<std::string, Bytes>> sk;
            load(arg(3), "", sk);
            for (auto& [n, b] : sk) addSkeletons(b);
        }
        fs::create_directories(arg(2));
        size_t n = 0;
        for (auto& [name, b] : in) {
            const hk::Doc d = hk::read(b);
            addSkeletons(b);
            auto clips = hk::readClips(d);
            for (auto& c : clips) {
                std::string base = name;
                for (auto& ch : base)
                    if (ch == '\\' || ch == '/' || ch == ':') ch = '_';
                if (clips.size() > 1) base += "_" + std::to_string(n);
                c.name = base;
                const hk::Skeleton* sk = nullptr;
                for (const auto& s : skels)
                    if (s.name == c.skeletonName && s.bones.size() >= c.trackToBone.size()) sk = &s;
                const hk::Skeleton flat = hk::flatSkeleton(c);
                if (!sk) sk = &flat;
                std::ofstream(fs::path(arg(2)) / (base + ".gltf")) << hk::clipToGltf(*sk, c);
                const hk::Image im = hk::poseSheet(*sk, c, 8);
                if (std::getenv("HP_ANIM_FRAMES")) {  // one 640 x 640 PNG per frame (for GIFs)
                    const fs::path dir = fs::path(arg(2)) / base;
                    fs::create_directories(dir);
                    const hk::PoseView v = hk::clipView(*sk, c, 640, 640);
                    for (size_t f = 0; f < c.poses.size(); ++f) {
                        const hk::Image fr = hk::renderPose(*sk, hk::modelPositions(*sk, hk::fullPose(*sk, c, f)), v);
                        char nm[32];
                        std::snprintf(nm, sizeof nm, "f%04zu.png", f);
                        stbi_write_png((dir / nm).string().c_str(), fr.w, fr.h, 3, fr.px.data(), fr.w * 3);
                    }
                }
                stbi_write_png((fs::path(arg(2)) / (base + ".png")).string().c_str(), im.w, im.h, 3, im.px.data(), im.w * 3);
                std::cout << base << ": " << c.frames << " frames, " << c.duration << " s, " << c.trackToBone.size() << " tracks, skeleton "
                          << sk->name << " (" << sk->bones.size() << " bones)\n";
                ++n;
            }
        }
        return n ? 0 : 1;
    }
    if (cmd == "hkx-le-check") {
        size_t packs = 0, converted = 0, same = 0, exact = 0, tag = 0;
        std::map<std::string, size_t> fails;
        forEachHkx(arg(1), [&](const std::string& name, const Bytes& b) {
            if (!hk::isBigEndianPackfile(b.data(), b.size())) { ++tag; return; }
            ++packs;
            const auto le = hk::packfileSwapped(b);
            if (!le) {
                if (++fails["not convertible"] <= 3) std::cerr << name << ": not convertible\n";
                return;
            }
            ++converted;
            const auto back = hk::packfileSwapped(*le);
            if (back && *back == b) ++exact;
            else if (++fails["round trip differs"] <= 3) {
                size_t at = 0;
                if (back)
                    while (at < b.size() && (*back)[at] == b[at]) ++at;
                std::cerr << name << ": round trip differs" << (back ? " at " + std::to_string(at) : std::string(" (not convertible back)")) << "\n";
            }
            std::string t0 = hk::dumpDoc(hk::read(b), 1u << 30), t1;
            try {
                t1 = hk::dumpDoc(hk::read(*le), 1u << 30);
            } catch (const std::exception& e) {
                t1 = e.what();
            }
            t0 = t0.substr(t0.find('\n')), t1 = t1.substr(std::min(t1.size(), t1.find('\n')));
            if (t0 == t1) ++same;
            else if (++fails["decodes differently"] <= 3) std::cerr << name << ": the little-endian copy decodes differently\n";
        });
        std::cout << packs << " packfiles (+" << tag << " tagfiles, little-endian already): " << converted << " converted, " << exact
                  << " round trips exact, " << same << " decode identically\n";
        for (auto& [k, v] : fails) std::cout << "  " << v << " " << k << "\n";
        return fails.empty() ? 0 : 1;
    }
    auto hevagTable = [&](const std::string& path) -> std::optional<audio::HevagTable> {
        if (path.empty()) return std::nullopt;
        const Bytes t = readFile(path);
        if (auto h = audio::hevagTableFromBytes(t)) return h;
        return audio::hevagTableFromElf(t);
    };
    if (cmd == "sbnk") {
        const audio::ScreamBank bank = audio::ScreamBank::parse(readFile(arg(1)));
        fs::create_directories(arg(2));
        std::ofstream(fs::path(arg(2)) / "bank.txt") << bank.text();
        size_t n = 0;
        for (size_t i = 0; i < bank.sounds.size(); ++i)
            for (size_t g = 0; g < bank.sounds[i].grains.size(); ++g) {
                const auto& gr = bank.sounds[i].grains[g];
                if (gr.type != 1 || !gr.tone() || uint64_t(gr.sampleOffset()) + gr.sampleSize() > bank.block1.size()) continue;
                const auto pcm = audio::decodeVag(&bank.block1[gr.sampleOffset()], gr.sampleSize());
                std::string name = bank.sounds[i].name.empty() ? "sound" + std::to_string(i) : bank.sounds[i].name;
                for (auto& c : name)
                    if (!std::isalnum(uint8_t(c)) && c != '_' && c != '-') c = '_';
                const Bytes w = audio::wav(pcm, 1, int(std::lround(gr.rate())));
                std::ofstream(fs::path(arg(2)) / (std::to_string(i) + "_" + name + "_" + std::to_string(g) + ".wav"), std::ios::binary)
                    .write(reinterpret_cast<const char*>(w.data()), std::streamsize(w.size()));
                ++n;
            }
        std::cout << bank.sounds.size() << " sounds, " << n << " samples -> " << arg(2) << "\n";
        return 0;
    }
    if (cmd == "xvag") {
        const Bytes b = readFile(arg(1));
        const auto x = audio::Xvag::parse(b);
        if (!x) throw std::runtime_error("Not an XVAG");
        const auto table = hevagTable(arg(3));
        const audio::Pcm p = audio::decodeXvag(b, table ? &*table : nullptr);
        std::cout << x->codecName() << ", " << x->channels << " channels, " << x->rate << " Hz, " << x->samples << " samples, interleave "
                  << x->interleave << (x->be ? "" : ", little-endian") << "\n";
        if (!p.error.empty()) throw std::runtime_error(p.error);
        const Bytes w = audio::wav(p.samples, p.channels, p.rate);
        std::ofstream(arg(2), std::ios::binary).write(reinterpret_cast<const char*>(w.data()), std::streamsize(w.size()));
        std::cout << "Wrote " << arg(2) << " (" << p.samples.size() / size_t(std::max(1, p.channels)) << " frames)\n";
        return 0;
    }
    if (cmd == "audio-stats") {
        const auto table = hevagTable(arg(2));
        std::map<std::string, size_t> st;
        size_t banks = 0, sounds = 0, samples = 0, streams = 0, decoded = 0, sampleFrames = 0;
        double seconds = 0;
        forEachAsset(arg(1), {".sbnk", ".xvag"}, [](const Bytes& b) { return audio::ScreamBank::is(b); }, [&](const std::string& name, const Bytes& b) {
            try {
                if (audio::ScreamBank::is(b)) {
                    const auto bank = audio::ScreamBank::parse(b);
                    ++banks, sounds += bank.sounds.size();
                    for (auto& [t, n] : bank.grainTypes) st["grain type " + std::to_string(t)] += n;
                    for (const auto& s : bank.sounds)
                        for (const auto& g : s.grains)
                            if (g.type == 1 && g.tone() && uint64_t(g.sampleOffset()) + g.sampleSize() <= bank.block1.size()) {
                                sampleFrames += audio::decodeVag(&bank.block1[g.sampleOffset()], g.sampleSize()).size();
                                ++samples;
                            } else if (g.type == 1)
                                ++st["sample outside block 1"];
                } else if (const auto x = audio::Xvag::parse(b)) {
                    ++streams;
                    ++st[std::string("xvag ") + x->codecName() + " " + std::to_string(x->channels) + "ch"];
                    const auto p = audio::decodeXvag(b, table ? &*table : nullptr);
                    if (p.error.empty()) {
                        ++decoded;
                        seconds += double(p.samples.size()) / double(std::max(1, p.channels)) / double(std::max(1, p.rate));
                        const size_t want = x->samples;
                        const size_t got = p.samples.size() / size_t(std::max(1, p.channels));
                        if (want && got + 1152 < want) ++st["xvag shorter than its sample count"];
                    } else
                        ++st["xvag not decoded: " + p.error];
                }
            } catch (const std::exception& e) {
                if (++st[std::string("error ") + e.what()] == 1) std::cerr << name << ": " << e.what() << "\n";
            }
        });
        std::cout << banks << " banks, " << sounds << " sounds, " << samples << " bank samples (" << sampleFrames << " sample frames); " << streams
                  << " streams, " << decoded << " decoded (" << int(seconds) << " s of audio)\n";
        for (auto& [k, v] : st) std::cout << "  " << v << " " << k << "\n";
        return 0;
    }
    if (cmd == "physics") {
        std::vector<std::pair<std::string, Bytes>> in;
        const std::string m = lower(arg(3));
        if (arg(1).find(".san.cooked") != std::string::npos) {
            const Cooked c = Cooked::parse(readFile(arg(1)));
            for (const auto& r : c.resources)
                if (r.group == "HVKF" && hk::isHkx(r.data.data(), r.data.size()) && (m.empty() || lower(r.path).find(m) != std::string::npos)) in.push_back({r.path, r.data});
        } else
            in.push_back({fs::path(arg(1)).filename().string(), readFile(arg(1))});
        fs::create_directories(arg(2));
        for (auto& [name, b] : in) {
            const hk::Doc d = hk::read(b);
            hk::PhysicsDump pd{d, {}, {}, 0, 0, {}};
            pd.run();
            std::string base = name;
            for (auto& ch : base)
                if (ch == '\\' || ch == '/' || ch == ':') ch = '_';
            std::ofstream(fs::path(arg(2)) / (base + ".txt")) << pd.text.str();
            std::ofstream(fs::path(arg(2)) / (base + ".obj")) << pd.obj();
            std::cout << base << ": " << pd.shapes << " shapes, " << pd.triangles << " mesh triangles, " << pd.world.tri.size() << " OBJ triangles\n";
        }
        return in.empty() ? 1 : 0;
    }
    if (cmd == "anim-render") {
        const Cooked level = Cooked::parse(readFile(arg(1)));
        std::vector<std::pair<std::string, Bytes>> anims;
        const std::string m = lower(arg(5));
        if (arg(3).find(".san.cooked") != std::string::npos) {
            const Cooked c = Cooked::parse(readFile(arg(3)));
            for (const auto& r : c.resources)
                if (r.group == "HKAF" && (m.empty() || lower(r.path).find(m) != std::string::npos)) anims.push_back({r.path, r.data});
        } else
            anims.push_back({arg(3), readFile(arg(3))});
        if (anims.empty()) throw std::runtime_error("no animation");
        std::vector<hk::Skeleton> skels;
        for (const auto& r : level.resources)
            if (r.group == "HKSF" || r.group == "HKAF")
                try {
                    const hk::Doc sd = hk::read(r.data);
                    for (const hk::Object* o : sd.all("hkaSkeleton", hk::hackpackClassLayout())) skels.push_back(hk::readSkeleton(*o));
                } catch (...) {
                }
        const hk::Doc d = hk::read(anims[0].second);
        for (const hk::Object* o : d.all("hkaSkeleton", hk::hackpackClassLayout())) skels.push_back(hk::readSkeleton(*o));
        const auto clips = hk::readClips(d);
        if (clips.empty()) throw std::runtime_error("no animation in " + anims[0].first);
        const hk::Skeleton* sk = nullptr;
        for (const auto& s : skels)
            if (s.name == clips[0].skeletonName && s.bones.size() >= clips[0].trackToBone.size() && (!sk || s.bones.size() > sk->bones.size())) sk = &s;
        if (!sk) throw std::runtime_error("no skeleton " + clips[0].skeletonName);
        const auto st = SkinnedClipRender::run(level, arg(2), *sk, clips[0], arg(4));
        std::cout << anims[0].first << " on " << arg(2) << ": " << clips[0].frames << " frames, skeleton " << sk->name << " (" << sk->bones.size()
                  << " bones), mesh bones matched " << st.matched << "/" << st.bones << ", bind vs reference pose " << st.bindError << ", "
                  << st.vertices << " vertices\n";
        return 0;
    }
    if (cmd == "hkx-list") {
        const std::string m = lower(arg(2));
        forEachHkx(arg(1), [&](const std::string& name, const Bytes& b) {
            if (!m.empty() && lower(name).find(m) == std::string::npos) return;
            std::cout << name << ":";
            try {
                const hk::Doc d = hk::read(b);
                for (const hk::Object* o : d.all("hkaSkeleton", hk::hackpackClassLayout())) std::cout << " skeleton " << o->s("name") << " (" << (o->get("bones") ? o->get("bones")->size() : 0) << " bones)";
                for (const auto& c : hk::readClips(d)) std::cout << " animation of " << c.skeletonName << " (" << c.frames << " frames, " << c.duration << " s)";
                if (!d.all("hkpRigidBody", hk::hackpackClassLayout()).empty()) std::cout << " " << d.all("hkpRigidBody", hk::hackpackClassLayout()).size() << " rigid bodies";
            } catch (const std::exception& e) {
                std::cout << " FAILED: " << e.what();
            }
            std::cout << "\n";
        });
        return 0;
    }
    if (cmd == "anim-stats") {
        std::map<std::string, size_t> stats, errors;
        size_t files = 0, clips = 0, seams = 0;
        double worstT = 0, worstR = 0;
        std::string worstName;
        forEachHkx(arg(1), [&](const std::string& name, const Bytes& b) {
            ++files;
            try {
                const hk::Doc d = hk::read(b);
                for (const hk::Object* a : d.all("hkaSplineCompressedAnimation", hk::hackpackClassLayout())) {
                    const auto sa = hk::SplineAnimation::parse(*a, &stats);
                    ++clips;
                    // the same frame is stored at the end of block b and the start of block b + 1
                    const int per = std::max(1, sa.maxFramesPerBlock - 1);
                    for (size_t k = 0; k + 1 < sa.blocks.size(); ++k) {
                        for (size_t t = 0; t < sa.blocks[k].tracks.size(); ++t) {
                            const auto& A = sa.blocks[k].tracks[t];
                            const auto& B = sa.blocks[k + 1].tracks[t];
                            const auto p0 = hk::SplineAnimation::part(A.pos, float(per)), p1 = hk::SplineAnimation::part(B.pos, 0);
                            auto q0 = hk::SplineAnimation::part(A.rot, float(per)), q1 = hk::SplineAnimation::part(B.rot, 0);
                            double dt = 0, dq = 0, dot = 0;
                            for (int c = 0; c < 3; ++c) dt = std::max(dt, double(std::fabs(p0[size_t(c)] - p1[size_t(c)])));
                            for (int c = 0; c < 4; ++c) dot += double(q0[size_t(c)]) * q1[size_t(c)];
                            dq = 1.0 - std::fabs(dot);
                            ++seams;
                            if (dt > worstT) worstT = dt, worstName = name;
                            worstR = std::max(worstR, dq);
                        }
                    }
                }
            } catch (const std::exception& e) {
                if (++errors[e.what()] == 1) std::cerr << name << ": " << e.what() << "\n";
            }
        });
        std::cout << files << " files, " << clips << " spline animations, " << seams << " block seams checked\n";
        std::cout << "worst seam: translation " << worstT << " (" << worstName << "), rotation 1-|dot| " << worstR << "\n";
        for (auto& [k, v] : stats) std::cout << "  " << v << " " << k << "\n";
        for (auto& [k, v] : errors) std::cout << "error " << v << " " << k << "\n";
        return errors.empty() ? 0 : 1;
    }
    return -1;
}

}  // namespace hp
