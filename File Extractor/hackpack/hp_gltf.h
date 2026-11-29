#pragma once
// Bentley's Hackpack: level reports, texture decoding to RGBA, a whole level as glTF 2.0 (static + actor meshes with
// materials, textures, skins, lights, cameras and markers) and a software preview render of it, for checking the
// decoders against the game (--hackpack-dump scene / meshes / export / render).
#include <unordered_map>

#include <nlohmann/json.hpp>

#include "hp_scene.h"

namespace hp {

// ---------------------------------------------------------------- coverage
// What the installer does with each kind of file / cooked item: "decoded" = converted to our little-endian install
// form (lossless, rebuilt exactly by --verify-source); "parsed" = read by a decoder here but stored as the original
// bytes (small records: the runtime reads them with the same readers); "kept" = not decoded yet.
inline const char* installCodecFor(std::string_view ext, std::string_view tag) {
    if (ext == "xmb") return "decoded (XMB -> XMBL)";
    if (tag == "TEXR") return "decoded (GTF -> HTEX)";
    if (ext == "hkx" || tag == "HKAF" || tag == "HKSF" || tag == "HVKF") return "decoded (HKX -> native tables HKN1 + rebuild tail; others: packfile -> LE)";
    if (ext == "sbnk" || tag == "SBKF") return "parsed (SCREAM bank, kept)";
    if (ext == "xvag") return "parsed (stream, kept)";
    if (tag == "MESH") return "decoded (MVTX/MIDX/MEDG -> HVTX/HIDX/HEDG; MHDR/MSHH/OUTL parsed, kept)";
    if (tag == "DIRF" || tag == "ENTF" || tag == "LVLF" || tag == "GMTF") return "decoded (XMB -> XMBL)";
    if (tag == "MATL" || tag == "GEOB" || tag == "LITB" || tag == "EMIT" || tag == "CAMC" || tag == "PNDC" || tag == "SPDS" || tag == "PVS " ||
        tag == "GINS" || tag == "LINS" || tag == "EINS" || tag == "PNTC" || tag == "SPIS")
        return "parsed (scene records, kept)";
    return "kept (original)";
}
// a scene item parses when every record in it reads within its chunk (with at most 3 bytes of padding left)
inline bool sceneItemParses(const Bytes& d, const CookedChunk& it) {
    bool ok = true, any = false;
    std::function<void(const CookedChunk&)> walk = [&](const CookedChunk& c) {
        if (c.container) {
            for (const auto& k : c.children) walk(k);
            return;
        }
        if (c.name() == "MTLH") {
            any = true;
            ok &= Material::parse(&d[c.payloadOffset()], c.payloadSize()).has_value();
            return;
        }
        const Record r = readHeaderRecord(d, c);
        if (r.fields.empty()) return;  // a part without a schema (e.g. SKEL's BONS array, SPDP points, TAG2)
        any = true;
        ok &= r.used <= r.size && r.size - r.used < 4;
    };
    walk(it);
    return ok && any;
}
inline std::string formatStats(const Psarc& p) {
    struct Row {
        size_t count = 0, decoded = 0;
        uint64_t bytes = 0, decodedBytes = 0;
    };
    std::map<std::string, Row> files, items;
    for (size_t i = 1; i < p.entries().size(); ++i) {
        const auto& e = p.entries()[i];
        const std::string ext = extOf(e.name);
        auto& r = files[ext];
        ++r.count, r.bytes += e.size;
        if (ext == "xmb") {
            try {
                XmbDoc::parse(p.read(i));
                ++r.decoded, r.decodedBytes += e.size;
            } catch (...) {
            }
        } else if (ext == "str") {
            if (StringTable::parse(p.read(i))) ++r.decoded, r.decodedBytes += e.size;
        } else if (ext == "hkx" || ext == "sbnk") {
            try {
                if (ext == "hkx") hk::read(p.read(i));
                else audio::ScreamBank::parse(p.read(i));
                ++r.decoded, r.decodedBytes += e.size;
            } catch (...) {
            }
        } else if (ext == "xvag") {
            if (audio::Xvag::parse(p.read(i))) ++r.decoded, r.decodedBytes += e.size;
        } else if (ext == "san.cooked") {
            const Cooked c = Cooked::parse(p.read(i));
            ++r.decoded, r.decodedBytes += e.size;  // container fully parsed
            for (const auto& [prof, it] : c.items()) {
                auto& ir = items[std::string(it->name())];
                ++ir.count, ir.bytes += it->payloadSize();
                bool dec = false;
                const std::string_view t = it->name();
                if (t == "TEXR") {
                    for (const auto& k : it->children)
                        if (k.name() == "TGTF") dec = Gtf::parse(&c.raw[k.payloadOffset()], k.payloadSize()).has_value();
                } else if (t == "MESH") {
                    const auto m = MeshItem::parse(c.raw, *it);
                    dec = m.has_value();
                    if (m)
                        for (const auto& s : m->subMeshes) dec = dec && MeshItem::decode(c.raw, s).has_value();
                } else if ((t == "HKAF" || t == "HKSF" || t == "HVKF" || t == "SBKF") && it->children.size() == 2) {
                    const auto& dd = it->children[1];
                    const Bytes pl(c.raw.begin() + dd.payloadOffset(), c.raw.begin() + dd.end());
                    try {
                        if (t == "SBKF") audio::ScreamBank::parse(pl);
                        else hk::read(pl);
                        dec = true;
                    } catch (...) {
                    }
                } else if (std::string(installCodecFor("", t)).rfind("parsed", 0) == 0) {
                    dec = sceneItemParses(c.raw, *it);
                } else if (std::string(installCodecFor("", t)).rfind("decoded", 0) == 0) {
                    dec = it->children.size() == 2 && XmbDoc::isXmb(&c.raw[it->children[1].payloadOffset()], it->children[1].payloadSize());
                }
                if (dec) ++ir.decoded, ir.decodedBytes += it->payloadSize();
            }
        }
    }
    std::ostringstream o;
    auto table = [&](const char* title, const std::map<std::string, Row>& m, bool cooked) {
        o << title << "\n";
        uint64_t all = 0, dec = 0;
        for (const auto& [k, r] : m) {
            all += r.bytes, dec += r.decodedBytes;
            o << "  " << std::left << std::setw(12) << (k.empty() ? "(none)" : k) << std::right << std::setw(7) << r.count << std::setw(14) << r.bytes
              << "  parsed " << std::setw(6) << r.decoded << "  " << (cooked ? installCodecFor("", k) : installCodecFor(k, "")) << "\n";
        }
        o << "  bytes parsed/decoded: " << dec << " of " << all << "\n";
    };
    table("archive files (extension, count, bytes):", files, false);
    table("cooked level items (tag, count, payload bytes):", items, true);
    return o.str();
}


// ---------------------------------------------------------------- reports
// every MESH of a level: decoded or not, vertex layouts, Edge configurations, install codec round trips
inline std::string meshReport(const Cooked& c) {
    const Bytes& d = c.raw;
    size_t items = 0, subs = 0, plain = 0, plainOk = 0, edge = 0, edgeOk = 0, segs = 0, codecOk[3] = {0, 0, 0}, codecTried[3] = {0, 0, 0};
    std::map<std::string, size_t> layouts, configs, failures;
    for (const auto& [prof, it] : c.items()) {
        if (it->name() != "MESH") continue;
        ++items;
        const auto m = MeshItem::parse(d, *it);
        if (!m) {
            ++failures["MHDR"];
            continue;
        }
        for (const auto& s : m->subMeshes) {
            ++subs;
            ++layouts[(s.medg ? "edge " : "plain ") + s.header.layoutText()];
            const auto g = MeshItem::decode(d, s);
            if (s.medg) {
                ++edge;
                if (g) ++edgeOk;
                if (!s.edge) ++failures["MEDG layout"];
                else
                    for (const auto& e : s.edge->segments) {
                        ++segs;
                        char b[96];
                        std::snprintf(b, sizeof b, "in %d/%d out %d flavour %02x matrix %d", e.inputVertexFormatId, e.secondaryInputVertexFormatId,
                                      e.outputVertexFormatId, e.indexesFlavorAndSkinningFlavor, e.skinningMatrixFormat);
                        ++configs[b];
                    }
                const Bytes orig(d.begin() + s.medg->payloadOffset(), d.begin() + s.medg->end());
                ++codecTried[2];
                if (auto h = medgToHedg(orig, s.header)) {
                    try {
                        if (hedgToMedg(*h) == orig) ++codecOk[2];
                    } catch (...) {
                    }
                }
            } else {
                ++plain;
                if (g) ++plainOk;
                else ++failures["plain decode"];
                if (s.mvtx) {
                    const Bytes orig(d.begin() + s.mvtx->payloadOffset(), d.begin() + s.mvtx->end());
                    ++codecTried[0];
                    if (auto h = mvtxToHvtx(orig, s.header))
                        if (hvtxToMvtx(*h) == orig) ++codecOk[0];
                }
                if (s.midx) {
                    const Bytes orig(d.begin() + s.midx->payloadOffset(), d.begin() + s.midx->end());
                    ++codecTried[1];
                    if (hidxToMidx(midxToHidx(orig)) == orig) ++codecOk[1];
                }
            }
        }
    }
    std::ostringstream o;
    o << "MESH items " << items << ", sub-meshes " << subs << "\n  plain (MVTX/MIDX): " << plainOk << "/" << plain << " decoded\n  Edge (MEDG): "
      << edgeOk << "/" << edge << " decoded, " << segs << " segments\n";
    o << "codecs (exact round trip): MVTX->HVTX " << codecOk[0] << "/" << codecTried[0] << ", MIDX->HIDX " << codecOk[1] << "/" << codecTried[1]
      << ", MEDG->HEDG " << codecOk[2] << "/" << codecTried[2] << "\n";
    o << "vertex layouts:\n";
    for (const auto& [k, n] : layouts) o << "  " << std::setw(6) << n << "  " << k << "\n";
    o << "Edge configurations:\n";
    for (const auto& [k, n] : configs) o << "  " << std::setw(6) << n << "  " << k << "\n";
    for (const auto& [k, n] : failures) o << "FAILED " << k << ": " << n << "\n";
    return o.str();
}

inline std::string hashText(uint32_t h, const XmbNames& names) {
    char b[16];
    std::snprintf(b, sizeof b, "%08x", h);
    std::string s = b;
    if (auto n = names.find(h)) s += "(" + *n + ")";
    return s;
}
// a material parameter word: a float when it looks like one, else hex
inline std::string paramText(uint32_t w) {
    float f;
    std::memcpy(&f, &w, 4);
    const uint32_t e = (w >> 23) & 0xFF;
    if (w == 0 || (e >= 100 && e <= 150)) return xmbFloat(f);
    char b[16];
    std::snprintf(b, sizeof b, "0x%08x", w);
    return b;
}
// the scene records of a level as text, with the links resolved
inline std::string sceneText(const Cooked& c, const XmbNames& baseNames) {
    const Level L = Level::load(c);
    XmbNames names = baseNames;
    for (const auto& [h, t] : L.textures) names.add(t.name);
    for (const auto& [h, m] : L.materials) names.add(m.name);
    for (const auto& [h, g] : L.geoms) names.add(g.name);
    for (const auto& in : L.instances) names.add(in.name);
    for (const auto& f : shaderFamilies()) names.add(f.name);
    std::ostringstream o;
    o << "textures " << L.textures.size() << ", materials " << L.materials.size() << ", meshes " << L.meshes.size() << ", geom defs "
      << L.geoms.size() << ", lights " << L.lights.size() << ", emitters " << L.emitters.size() << ", cameras " << L.cameras.size() << ", points "
      << L.points.size() << ", splines " << L.splines.size() << ", PVS regions " << L.pvsRegions.size() << ", instances " << L.instances.size() << "\n";
    o << "\n# materials (name family blend cull flags sort textures colour)\n";
    std::map<std::string, size_t> fam;
    for (const auto& [h, m] : L.materials) {
        ++fam[m.familyName()];
        auto tex = [&](const char* what, uint32_t th) {
            if (!th) return std::string();
            auto it = L.textures.find(th);
            return std::string(" ") + what + "=" + (it != L.textures.end() ? it->second.name : hashText(th, names) + "(missing)");
        };
        char col[64];
        std::snprintf(col, sizeof col, " colour=#%02x%02x%02x%02x spec=#%02x%02x%02x%02x^%g", m.diffuseColor[0], m.diffuseColor[1], m.diffuseColor[2],
                      m.diffuseColor[3], m.specColor[0], m.specColor[1], m.specColor[2], m.specColor[3], double(m.specPower));
        o << m.name << " " << m.familyName() << " blend=" << int(m.blendMode) << " cull=" << int(m.cullMode) << " flags=0x" << std::hex << int(m.flags)
          << std::dec << " sort=0x" << std::hex << int(m.sortLayer) << std::dec << " clamp=" << int(m.clampModeU) << "," << int(m.clampModeV)
          << tex("diffuse", m.diffuseHash) << tex("normal", m.normalMapHash) << tex("spec", m.specularMapHash) << tex("env", m.envMapHash)
          << tex("decal", m.decalMapHash) << col;
        o << " params=";
        for (uint32_t e : m.extra) o << (L.textures.count(e) ? L.textures.at(e).name : paramText(e)) << ",";
        if (m.anim) o << " anim{" << recordText(*m.anim) << "}";
        o << "\n";
    }
    o << "families:";
    for (const auto& [k, n] : fam) o << " " << k << " " << n;
    o << "\n\n# geometry definitions (name lods bones locators)\n";
    for (const auto& [h, g] : L.geoms) {
        o << g.name << " lods=";
        for (const auto& [mh, dist] : g.lods) o << hashText(mh, names) << (L.meshes.count(mh) ? "" : "(missing)") << "@" << xmbFloat(dist) << " ";
        if (!g.bones.empty()) o << "bones=" << g.bones.size() << "(" << g.bones[0].name << "...) ";
        for (const auto& l : g.locators) o << "locator=" << l.str("name") << "@" << l.str("boneName") << " ";
        o << recordText(g.header, &names) << "\n";
    }
    auto defs = [&](const char* title, const std::map<uint32_t, Record>& m) {
        o << "\n# " << title << "\n";
        for (const auto& [h, r] : m) o << recordText(r, &names) << "\n";
    };
    defs("lights", L.lights);
    o << "\n# emitters\n";
    for (const auto& [h, r] : L.emitters) {
        o << recordText(r, &names) << "\n";
        if (auto it = L.emitterParams.find(h); it != L.emitterParams.end())
            for (const Record& e : it->second) o << "  " << recordText(e, &names) << "\n";
    }
    defs("cameras", L.cameras), defs("points", L.points), defs("splines", L.splines);
    for (const auto& [h, pts] : L.splinePoints) {
        o << "spline " << hashText(h, names) << " points:";
        for (const auto& p : pts) o << " (" << xmbFloat(p[0]) << ", " << xmbFloat(p[1]) << ", " << xmbFloat(p[2]) << ")";
        o << "\n";
    }
    o << "\n# PVS regions\n";
    for (const auto& r : L.pvsRegions) o << recordText(r, &names) << "\n";
    o << "\n# instances (kind def-kind name position parent)\n";
    std::map<std::string, size_t> linked, unlinked;
    for (const auto& in : L.instances) {
        const char* dk = L.defKind(in);
        (std::string(dk) == "?" ? unlinked : linked)[in.kind]++;
        const auto& p = in.local.p;
        o << in.kind << " " << dk << " " << in.name << " (" << xmbFloat(p[0]) << ", " << xmbFloat(p[1]) << ", " << xmbFloat(p[2]) << ")";
        if (in.parent >= 0) o << " parent=" << L.instances[size_t(in.parent)].name;
        else if (in.parentHash) o << " parent=" << hashText(in.parentHash, names) << "(not an instance)";
        if (in.rec.u("parentPartHash")) o << " part=" << hashText(in.rec.u("parentPartHash"), names);
        o << " flags=0x" << std::hex << in.flags << std::dec << "\n";
    }
    o << "linked defs:";
    for (const auto& [k, n] : linked) o << " " << k << " " << n;
    o << "; unresolved:";
    for (const auto& [k, n] : unlinked) o << " " << k << " " << n;
    o << "\n";
    for (const auto& p : L.problems) o << "PROBLEM " << p << "\n";
    return o.str();
}

// skin binding check: per bone, the vertices it dominates and how far their centre is from the bone's bind position
// (GeomDef BONS); a right palette puts each centre near its bone
inline std::string skinReport(const Cooked& c, const std::string& geomName) {
    const Level L = Level::load(c);
    const auto gi = L.geoms.find(xmbHash(geomName));
    if (gi == L.geoms.end()) throw std::runtime_error("no geometry definition " + geomName);
    const GeomDef& g = gi->second;
    std::ostringstream o;
    o << g.name << ": " << g.bones.size() << " bones\n";
    if (g.lods.empty() || !L.meshes.count(g.lods[0].first)) return o.str() + "no mesh\n";
    const auto item = MeshItem::parse(c.raw, *L.meshes.at(g.lods[0].first));
    std::vector<std::array<double, 4>> acc(g.bones.size() + 1);
    double ext = 0;
    size_t verts = 0, outOfRange = 0;
    for (const auto& s : item->subMeshes) {
        const auto geo = MeshItem::decode(c.raw, s);
        if (!geo || geo->weights.empty()) continue;
        for (size_t i = 0; i < geo->pos.size(); ++i) {
            const auto& w = geo->weights[i];
            const int k = int(std::max_element(w.begin(), w.end()) - w.begin());
            const uint16_t b = geo->joints[i][size_t(k)];
            const size_t slot = b < g.bones.size() ? b : g.bones.size();
            outOfRange += b >= g.bones.size();
            for (int e = 0; e < 3; ++e) acc[slot][size_t(e)] += geo->pos[i][size_t(e)], ext = std::max(ext, double(std::fabs(geo->pos[i][size_t(e)])));
            acc[slot][3] += 1, ++verts;
        }
    }
    double sum = 0, n = 0;
    for (size_t b = 0; b < g.bones.size(); ++b) {
        if (!acc[b][3]) continue;
        const auto& p = g.bones[b].position;
        const double dx = acc[b][0] / acc[b][3] - p[0], dy = acc[b][1] / acc[b][3] - p[1], dz = acc[b][2] / acc[b][3] - p[2];
        const double dist = std::sqrt(dx * dx + dy * dy + dz * dz);
        sum += dist * acc[b][3], n += acc[b][3];
        char line[160];
        std::snprintf(line, sizeof line, "  %3zu %-28s %6.0f verts, centre %.3f from the bone\n", b, g.bones[b].name.c_str(), acc[b][3], dist);
        o << line;
    }
    char t[200];
    std::snprintf(t, sizeof t, "%zu skinned vertices, %zu with a bone outside the skeleton; mean centre-to-bone distance %.3f (model extent %.3f)\n", verts,
                  outOfRange, n ? sum / n : 0.0, ext);
    return o.str() + t;
}

// ---------------------------------------------------------------- textures -> RGBA8 (level 0, face 0)
struct Image {
    uint32_t w = 0, h = 0;
    std::vector<uint8_t> rgba;
};
inline void dxtColorBlock(const uint8_t* b, uint8_t out[16][4], bool dxt1) {
    const uint16_t c0 = le16(b), c1 = le16(b + 2);
    uint8_t pal[4][4];
    auto expand = [](uint16_t c, uint8_t* o) {
        o[0] = uint8_t((c >> 11 & 31) * 255 / 31), o[1] = uint8_t((c >> 5 & 63) * 255 / 63), o[2] = uint8_t((c & 31) * 255 / 31), o[3] = 255;
    };
    expand(c0, pal[0]), expand(c1, pal[1]);
    for (int k = 0; k < 3; ++k) {
        if (!dxt1 || c0 > c1) pal[2][k] = uint8_t((2 * pal[0][k] + pal[1][k]) / 3), pal[3][k] = uint8_t((pal[0][k] + 2 * pal[1][k]) / 3);
        else pal[2][k] = uint8_t((pal[0][k] + pal[1][k]) / 2), pal[3][k] = 0;
    }
    pal[2][3] = 255, pal[3][3] = (dxt1 && c0 <= c1) ? 0 : 255;
    const uint32_t bits = le32(b + 4);
    for (int i = 0; i < 16; ++i) std::memcpy(out[i], pal[bits >> (2 * i) & 3], 4);
}
// One level (w x h) of a texture to RGBA8. src: the level's first byte, avail: the bytes from there. installed: the
// level is in its HTEX form (htexConverted: linear rows, little-endian pixels), else as the GTF stores it (swizzled
// power-of-two levels, big-endian pixels). DXT blocks are the same in both.
inline std::optional<Image> decodeTextureLevel(const uint8_t* src, size_t avail, const GtfTexture& t, uint32_t w, uint32_t h, bool installed) {
    Image im;
    im.w = w, im.h = h;
    if (!im.w || !im.h) return std::nullopt;
    im.rgba.assign(size_t(im.w) * im.h * 4, 255);
    if (t.dxt()) {
        const int bs = t.base() == 0x86 ? 8 : 16;
        const uint32_t bw = (im.w + 3) / 4, bh = (im.h + 3) / 4;
        if (size_t(bw) * bh * size_t(bs) > avail) return std::nullopt;
        for (uint32_t by = 0; by < bh; ++by)
            for (uint32_t bx = 0; bx < bw; ++bx) {
                const uint8_t* b = src + (size_t(by) * bw + bx) * size_t(bs);
                uint8_t px[16][4];
                dxtColorBlock(b + (bs == 16 ? 8 : 0), px, bs == 8);
                if (t.base() == 0x87)
                    for (int i = 0; i < 16; ++i) px[i][3] = uint8_t(((b[i / 2] >> (4 * (i & 1))) & 15) * 17);
                else if (t.base() == 0x88) {
                    uint8_t a[8] = {b[0], b[1]};
                    if (a[0] > a[1])
                        for (int k = 1; k < 7; ++k) a[k + 1] = uint8_t(((7 - k) * a[0] + k * a[1]) / 7);
                    else {
                        for (int k = 1; k < 5; ++k) a[k + 1] = uint8_t(((5 - k) * a[0] + k * a[1]) / 5);
                        a[6] = 0, a[7] = 255;
                    }
                    uint64_t bits = 0;
                    for (int k = 0; k < 6; ++k) bits |= uint64_t(b[2 + k]) << (8 * k);
                    for (int i = 0; i < 16; ++i) px[i][3] = a[bits >> (3 * i) & 7];
                }
                for (int i = 0; i < 16; ++i) {
                    const uint32_t x = bx * 4 + uint32_t(i & 3), y = by * 4 + uint32_t(i >> 2);
                    if (x < im.w && y < im.h) std::memcpy(&im.rgba[(size_t(y) * im.w + x) * 4], px[i], 4);
                }
            }
        return im;
    }
    const int bpp = t.bytesPerPixel();
    if (!bpp || size_t(im.w) * im.h * size_t(bpp) > avail) return std::nullopt;
    std::vector<uint8_t> lin(size_t(im.w) * im.h * size_t(bpp));
    const bool pow2 = !(im.w & (im.w - 1)) && !(im.h & (im.h - 1));
    const bool le = installed && htexConverted(t);   // (HTEX: linear rows already, pixels little-endian)
    if (t.linear() || !pow2 || le) {
        const size_t pitch = t.linear() && t.pitch ? t.pitch : size_t(im.w) * size_t(bpp);
        for (uint32_t y = 0; y < im.h; ++y)
            if (size_t(y) * pitch + size_t(im.w) * size_t(bpp) <= avail) std::memcpy(&lin[size_t(y) * im.w * size_t(bpp)], src + size_t(y) * pitch, size_t(im.w) * size_t(bpp));
    } else
        deswizzle(src, lin.data(), im.w, im.h, bpp);
    if (le)   // (back to the GTF's byte order: one pixel word reversed)
        for (size_t p = 0; p + size_t(bpp) <= lin.size(); p += size_t(bpp)) std::reverse(lin.data() + p, lin.data() + p + bpp);
    for (size_t i = 0; i < size_t(im.w) * im.h; ++i) {
        uint8_t* o = &im.rgba[i * 4];
        const uint8_t* p = &lin[i * size_t(bpp)];
        switch (t.base()) {
            case 0x81: o[0] = o[1] = o[2] = p[0]; break;
            case 0x85: o[0] = p[1], o[1] = p[2], o[2] = p[3], o[3] = p[0]; break;
            case 0x8B: o[0] = p[1], o[1] = p[0], o[2] = 0; break;
            default: {
                const uint16_t v = be16(p);
                if (t.base() == 0x84) o[0] = uint8_t((v >> 11 & 31) * 255 / 31), o[1] = uint8_t((v >> 5 & 63) * 255 / 63), o[2] = uint8_t((v & 31) * 255 / 31);
                else if (t.base() == 0x83) o[3] = uint8_t((v >> 12) * 17), o[0] = uint8_t((v >> 8 & 15) * 17), o[1] = uint8_t((v >> 4 & 15) * 17), o[2] = uint8_t((v & 15) * 17);
                else o[3] = (v & 0x8000) ? 255 : 0, o[0] = uint8_t((v >> 10 & 31) * 255 / 31), o[1] = uint8_t((v >> 5 & 31) * 255 / 31), o[2] = uint8_t((v & 31) * 255 / 31);
            }
        }
    }
    return im;
}
inline std::optional<Image> decodeGtfTexture(const uint8_t* g, size_t n, const GtfTexture& t) {
    if (t.dataOffset >= n) return std::nullopt;
    return decodeTextureLevel(g + t.dataOffset, n - t.dataOffset, t, t.width, t.height, false);
}
inline std::optional<Image> decodeTexture(const Bytes& d, const TextureRef& t) {
    if (!t.tgtf || t.tgtf->external) return std::nullopt;
    const uint8_t* g = &d[t.tgtf->payloadOffset()];
    size_t n = t.tgtf->payloadSize();
    const bool installed = t.tgtf->codec == 2;   // (HTEX: the GTF after its 16-byte header)
    if (installed) {
        if (n < 16) return std::nullopt;
        g += 16, n -= 16;
    }
    const auto gtf = Gtf::parse(g, n);
    if (!gtf || gtf->textures.empty()) return std::nullopt;
    const GtfTexture& tx = gtf->textures[0];
    if (tx.dataOffset >= n) return std::nullopt;
    return decodeTextureLevel(g + tx.dataOffset, n - tx.dataOffset, tx, tx.width, tx.height, installed);
}

// ---------------------------------------------------------------- PNG (stored deflate: no compressor needed)
inline uint32_t crc32(const uint8_t* p, size_t n, uint32_t c = 0) {
    static const auto table = [] {
        std::array<uint32_t, 256> t{};
        for (uint32_t i = 0; i < 256; ++i) {
            uint32_t v = i;
            for (int k = 0; k < 8; ++k) v = (v & 1) ? 0xEDB88320u ^ (v >> 1) : v >> 1;
            t[i] = v;
        }
        return t;
    }();
    c = ~c;
    for (size_t i = 0; i < n; ++i) c = table[(c ^ p[i]) & 0xFF] ^ (c >> 8);
    return ~c;
}
inline Bytes encodePng(const Image& im) {
    Bytes raw;
    raw.reserve(size_t(im.h) * (size_t(im.w) * 4 + 1));
    for (uint32_t y = 0; y < im.h; ++y) {
        raw.push_back(0);
        raw.insert(raw.end(), im.rgba.begin() + long(size_t(y) * im.w * 4), im.rgba.begin() + long(size_t(y + 1) * im.w * 4));
    }
    Bytes z{0x78, 0x01};
    for (size_t o = 0; o < raw.size() || o == 0;) {
        const size_t k = std::min<size_t>(65535, raw.size() - o);
        z.push_back(o + k == raw.size() ? 1 : 0), z.push_back(uint8_t(k)), z.push_back(uint8_t(k >> 8)), z.push_back(uint8_t(~k)), z.push_back(uint8_t(~k >> 8));
        z.insert(z.end(), raw.begin() + long(o), raw.begin() + long(o + k));
        o += k;
        if (!k) break;
    }
    uint32_t a = 1, b = 0;
    for (uint8_t c : raw) a = (a + c) % 65521, b = (b + a) % 65521;
    for (int i = 3; i >= 0; --i) z.push_back(uint8_t((b << 16 | a) >> (8 * i)));
    Bytes png{0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    auto chunk = [&](const char* tag, const Bytes& data) {
        for (int i = 3; i >= 0; --i) png.push_back(uint8_t(data.size() >> (8 * i)));
        const size_t at = png.size();
        png.insert(png.end(), tag, tag + 4);
        png.insert(png.end(), data.begin(), data.end());
        const uint32_t c = crc32(&png[at], png.size() - at);
        for (int i = 3; i >= 0; --i) png.push_back(uint8_t(c >> (8 * i)));
    };
    Bytes ihdr;
    for (uint32_t v : {im.w, im.h})
        for (int i = 3; i >= 0; --i) ihdr.push_back(uint8_t(v >> (8 * i)));
    ihdr.insert(ihdr.end(), {8, 6, 0, 0, 0});
    chunk("IHDR", ihdr), chunk("IDAT", z), chunk("IEND", {});
    return png;
}

// ---------------------------------------------------------------- the level, ready to draw
// What both the glTF export and the preview use: decoded meshes per geometry definition (LOD 0), materials,
// textures, and the drawable instances with their world transforms.
struct LevelDraw {
    struct Prim {
        MeshGeometry geo;
        const Material* material = nullptr;
        bool shadow = false;  // shadow-volume geometry (SlyShadowMap family, or position-only Edge segments)
    };
    struct Model {
        std::vector<Prim> prims;
        const GeomDef* def = nullptr;
    };
    Level level;
    std::map<uint32_t, Model> models;  // by GeomDef name hash
    struct Item {
        int instance;
        Transform world;
        uint32_t geom;
    };
    std::vector<Item> items;
    size_t decodeFailures = 0;
    // one GeomDef's LOD 0 sub-meshes, decoded (decode false: none; the caller reads them: agl, from the install)
    static Model buildModel(const Cooked& c, const Level& L, const GeomDef& g, size_t& decodeFailures, bool decode = true) {
        Model m;
        m.def = &g;
        if (decode && !g.lods.empty())
            if (auto mi = L.meshes.find(g.lods[0].first); mi != L.meshes.end())
                if (auto item = MeshItem::parse(c.raw, *mi->second))
                    for (const auto& s : item->subMeshes) {
                        auto geo = MeshItem::decode(c.raw, s);
                        if (!geo) {
                            ++decodeFailures;
                            continue;
                        }
                        Prim p;
                        p.geo = std::move(*geo);
                        if (auto mt = L.materials.find(s.header.materialHash); mt != L.materials.end()) p.material = &mt->second;
                        p.shadow = (p.material && std::string(p.material->familyName()) == "SlyShadowMap") || (s.medg && p.geo.uv[0].empty() && p.geo.nrm.empty());
                        m.prims.push_back(std::move(p));
                    }
        return m;
    }
    // the models the level's mesh particle emitters emit (EMPH emitObjType 1: emitObjHash = a GeomDef's LOD 0 mesh),
    // which no instance places
    void addEmittedModels(const Cooked& c, bool decode = true) {
        for (const auto& [h, recs] : level.emitterParams)
            for (const Record& r : recs)
                if (r.tag == "EMPH" && r.u("emitObjType") == 1)
                    for (const auto& [gh, g] : level.geoms)
                        if (!g.lods.empty() && g.lods[0].first == r.u("emitObjHash") && !models.count(gh)) models[gh] = buildModel(c, level, g, decodeFailures, decode);
    }
    // includeEntityOwned: also the instances entities own (prefabs, menus); onlyGeom: just this geometry definition
    // (by name), once, at the origin
    // decode false: the models and items only (prims empty; the caller reads the meshes itself: agl, from the install)
    static LevelDraw build(const Cooked& c, bool includeEntityOwned, const std::string& onlyGeom = {}, bool decode = true) {
        LevelDraw D;
        D.level = c.sceneTable.empty() ? Level::load(c) : Level::fromTable(c, c.sceneTable);
        const Level& L = D.level;
        Instance single;
        if (!onlyGeom.empty()) {
            single.kind = "GINS", single.defHash = xmbHash(onlyGeom), single.name = onlyGeom;
            if (!L.geoms.count(single.defHash)) throw std::runtime_error("no geometry definition " + onlyGeom);
            D.level.instances.push_back(single);
        }
        for (int i = 0; i < int(L.instances.size()); ++i) {
            const Instance& in = L.instances[size_t(i)];
            if (!onlyGeom.empty() && i + 1 != int(L.instances.size())) continue;
            if (in.kind != "GINS" || !L.geoms.count(in.defHash)) continue;
            if (!includeEntityOwned && Level::entityOwned(in)) continue;
            bool ownedAncestor = false;
            for (int p = in.parent; p >= 0; p = L.instances[size_t(p)].parent)
                if (!includeEntityOwned && Level::entityOwned(L.instances[size_t(p)])) ownedAncestor = true;
            if (ownedAncestor) continue;
            if (!D.models.count(in.defHash)) D.models[in.defHash] = buildModel(c, L, L.geoms.at(in.defHash), D.decodeFailures, decode);
            D.items.push_back({i, L.world(in), in.defHash});
        }
        return D;
    }
};

// ---------------------------------------------------------------- glTF 2.0
inline std::array<float, 12> affineInverse(const Transform& t) {  // 3x3 inverse + translation, as columns x y z p
    const float a = t.x[0], b = t.y[0], c = t.z[0], d = t.x[1], e = t.y[1], f = t.z[1], g = t.x[2], h = t.y[2], i = t.z[2];
    const float A = e * i - f * h, B = -(d * i - f * g), C = d * h - e * g;
    float det = a * A + b * B + c * C;
    if (std::fabs(det) < 1e-20f) det = 1e-20f;
    const float inv[9] = {A / det, -(b * i - c * h) / det, (b * f - c * e) / det, B / det, (a * i - c * g) / det, -(a * f - c * d) / det,
                          C / det, -(a * h - b * g) / det, (a * e - b * d) / det};  // row-major
    std::array<float, 12> m{};
    for (int col = 0; col < 3; ++col)
        for (int row = 0; row < 3; ++row) m[size_t(col * 3 + row)] = inv[row * 3 + col];
    for (int row = 0; row < 3; ++row) m[size_t(9 + row)] = -(inv[row * 3] * t.p[0] + inv[row * 3 + 1] * t.p[1] + inv[row * 3 + 2] * t.p[2]);
    return m;
}
inline Transform toTransform(const std::array<float, 12>& m) {
    Transform t;
    t.x = {m[0], m[1], m[2]}, t.y = {m[3], m[4], m[5]}, t.z = {m[6], m[7], m[8]}, t.p = {m[9], m[10], m[11]};
    return t;
}
struct GltfStats {
    size_t nodes = 0, meshes = 0, primitives = 0, materials = 0, textures = 0, skins = 0, lights = 0, cameras = 0, markers = 0, triangles = 0;
};
// a whole level: <out>/<name>.gltf + .bin + textures/*.png
// onlyGeom: just that geometry definition at the origin (e.g. a character with its skin, for animation tools)
inline GltfStats exportLevelGltf(const Cooked& c, const fs::path& outDir, const std::string& name, bool includeEntityOwned, const std::string& onlyGeom = {}) {
    using nlohmann::json;
    const LevelDraw D = LevelDraw::build(c, includeEntityOwned, onlyGeom);
    const Level& L = D.level;
    GltfStats st;
    fs::create_directories(outDir / "textures");
    Bytes bin;
    json gl;
    gl["asset"] = {{"version", "2.0"}, {"generator", "SafeHouse cane-extractor --hackpack-dump export"}};
    gl["extensionsUsed"] = json::array({"KHR_lights_punctual", "KHR_materials_unlit"});
    json buffers = json::array(), views = json::array(), accessors = json::array(), meshes = json::array(), nodes = json::array(), mats = json::array(),
         texs = json::array(), images = json::array(), skins = json::array(), cams = json::array(), lights = json::array();
    auto addView = [&](const void* p, size_t n, int target) {
        while (bin.size() % 4) bin.push_back(0);
        const size_t at = bin.size();
        bin.insert(bin.end(), static_cast<const uint8_t*>(p), static_cast<const uint8_t*>(p) + n);
        json v = {{"buffer", 0}, {"byteOffset", at}, {"byteLength", n}};
        if (target) v["target"] = target;
        views.push_back(v);
        return int(views.size() - 1);
    };
    auto addAccessor = [&](const void* p, size_t count, int comps, int ctype, size_t compBytes, int target, bool normalized = false, bool minmax = false) {
        json a = {{"bufferView", addView(p, count * size_t(comps) * compBytes, target)}, {"componentType", ctype}, {"count", count}};
        static const char* types[] = {"", "SCALAR", "VEC2", "VEC3", "VEC4"};
        a["type"] = types[comps];
        if (normalized) a["normalized"] = true;
        if (minmax && ctype == 5126) {
            const float* f = static_cast<const float*>(p);
            std::vector<float> mn(size_t(comps), 1e30f), mx(size_t(comps), -1e30f);
            for (size_t i = 0; i < count; ++i)
                for (int k = 0; k < comps; ++k) mn[size_t(k)] = std::min(mn[size_t(k)], f[i * size_t(comps) + size_t(k)]), mx[size_t(k)] = std::max(mx[size_t(k)], f[i * size_t(comps) + size_t(k)]);
            a["min"] = mn, a["max"] = mx;
        }
        accessors.push_back(a);
        return int(accessors.size() - 1);
    };
    // textures (diffuse maps as PNG)
    std::map<uint32_t, int> texIndex;
    auto texture = [&](uint32_t h) -> int {
        if (auto it = texIndex.find(h); it != texIndex.end()) return it->second;
        int idx = -1;
        if (auto t = L.textures.find(h); t != L.textures.end())
            if (auto im = decodeTexture(c.raw, t->second)) {
                std::string fn = fs::path(t->second.name).stem().string();
                for (auto& ch : fn)
                    if (!std::isalnum((unsigned char)ch) && ch != '_' && ch != '-') ch = '_';
                char suf[16];
                std::snprintf(suf, sizeof suf, "_%08x.png", h);
                fn += suf;
                const Bytes png = encodePng(*im);
                std::ofstream(outDir / "textures" / fn, std::ios::binary).write(reinterpret_cast<const char*>(png.data()), std::streamsize(png.size()));
                images.push_back({{"uri", "textures/" + fn}, {"name", t->second.name}});
                texs.push_back({{"source", int(images.size() - 1)}});
                idx = int(texs.size() - 1);
            }
        texIndex[h] = idx;
        return idx;
    };
    std::map<const Material*, int> matIndex;
    auto material = [&](const Material* m) -> int {
        if (!m) return -1;
        if (auto it = matIndex.find(m); it != matIndex.end()) return it->second;
        json j = {{"name", m->name}};
        // diffuseColor bytes: 0x80 = 1.0 (the PS2-era convention the colours follow: 7f/80 on most materials)
        json pbr = {{"baseColorFactor", {std::min(1.0, m->diffuseColor[0] / 128.0), std::min(1.0, m->diffuseColor[1] / 128.0),
                                         std::min(1.0, m->diffuseColor[2] / 128.0), std::min(1.0, m->diffuseColor[3] / 128.0)}},
                    {"metallicFactor", 0.0}, {"roughnessFactor", 1.0}};
        if (int t = texture(m->diffuseHash); t >= 0) {
            pbr["baseColorTexture"] = {{"index", t}};
            texs[size_t(t)]["sampler"] = 0;
        }
        j["pbrMetallicRoughness"] = pbr;
        if (m->alphaBlend() || m->additive()) j["alphaMode"] = "BLEND";
        else if (m->alphaTest()) j["alphaMode"] = "MASK", j["alphaCutoff"] = 8.0 / 255.0;
        if (m->doubleSided()) j["doubleSided"] = true;
        if (m->additive()) j["extensions"] = {{"KHR_materials_unlit", json::object()}};
        json ex = {{"shaderFamily", m->familyName()}, {"blendMode", m->blendMode}, {"cullMode", m->cullMode}, {"flags", m->flags},
                   {"sortLayer", m->sortLayer}, {"clampModeU", m->clampModeU}, {"clampModeV", m->clampModeV}, {"specPower", m->specPower}};
        auto texName = [&](uint32_t h) { return L.textures.count(h) ? json(L.textures.at(h).name) : json(nullptr); };
        if (m->normalMapHash) ex["normalMap"] = texName(m->normalMapHash);
        if (m->specularMapHash) ex["specularMap"] = texName(m->specularMapHash);
        if (m->envMapHash) ex["envMap"] = texName(m->envMapHash);
        if (m->decalMapHash) ex["decalMap"] = texName(m->decalMapHash);
        json params = json::array();
        for (uint32_t e : m->extra) params.push_back(paramText(e));
        ex["params"] = params;
        if (m->anim) {
            json a = json::object();
            for (const auto& [k, v] : m->anim->fields) a[k] = fieldText(v);
            ex["uvAnimation"] = a;
        }
        j["extras"] = ex;
        mats.push_back(j);
        return matIndex[m] = int(mats.size() - 1);
    };
    // meshes: one per geometry definition
    std::map<uint32_t, int> meshIndex;
    for (const auto& [gh, model] : D.models) {
        json prims = json::array();
        for (const auto& p : model.prims) {
            if (p.shadow || p.geo.indices.empty()) continue;
            const MeshGeometry& g = p.geo;
            json attrs = {{"POSITION", addAccessor(g.pos.data(), g.pos.size(), 3, 5126, 4, 34962, false, true)}};
            if (g.nrm.size() == g.pos.size()) {
                std::vector<std::array<float, 3>> n = g.nrm;
                for (auto& v : n) {
                    const float l = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
                    v = l > 1e-6f ? std::array<float, 3>{v[0] / l, v[1] / l, v[2] / l} : std::array<float, 3>{0, 0, 1};
                }
                attrs["NORMAL"] = addAccessor(n.data(), n.size(), 3, 5126, 4, 34962);
            }
            for (int k = 0; k < 2; ++k)
                if (g.uv[k].size() == g.pos.size()) attrs["TEXCOORD_" + std::to_string(k)] = addAccessor(g.uv[k].data(), g.uv[k].size(), 2, 5126, 4, 34962);
            if (g.col.size() == g.pos.size()) attrs["_COLOR_PS3"] = addAccessor(g.col.data(), g.col.size(), 4, 5121, 1, 34962, true);
            if (g.weights.size() == g.pos.size() && model.def && !model.def->bones.empty()) {
                bool ok = true;
                for (const auto& j : g.joints)
                    for (uint16_t v : j) ok &= v < model.def->bones.size();
                if (ok) {
                    attrs["JOINTS_0"] = addAccessor(g.joints.data(), g.joints.size(), 4, 5123, 2, 34962);
                    std::vector<std::array<float, 4>> w = g.weights;
                    for (auto& v : w) {
                        const float s = v[0] + v[1] + v[2] + v[3];
                        if (s > 0) v = {v[0] / s, v[1] / s, v[2] / s, v[3] / s};
                        else v = {1, 0, 0, 0};
                    }
                    attrs["WEIGHTS_0"] = addAccessor(w.data(), w.size(), 4, 5126, 4, 34962);
                }
            }
            json prim = {{"attributes", attrs}, {"indices", addAccessor(g.indices.data(), g.indices.size(), 1, 5125, 4, 34963)}, {"mode", 4}};
            if (int m = material(p.material); m >= 0) prim["material"] = m;
            prims.push_back(prim);
            ++st.primitives, st.triangles += g.indices.size() / 3;
        }
        if (prims.empty()) continue;
        meshes.push_back({{"name", model.def ? model.def->name : std::string("mesh")}, {"primitives", prims}});
        meshIndex[gh] = int(meshes.size() - 1);
    }
    // nodes: every instance (geometry, lights, emitters, points, splines) in its parent hierarchy, plus the cameras
    std::vector<int> nodeOf(L.instances.size(), -1);
    std::set<int> drawn;
    for (const auto& it : D.items) drawn.insert(it.instance);
    auto matrix = [](const Transform& t) { return json(t.matrix()); };
    for (size_t i = 0; i < L.instances.size(); ++i) {
        const Instance& in = L.instances[i];
        if (!onlyGeom.empty() && !drawn.count(int(i))) continue;
        json n = {{"name", in.name.empty() ? in.kind : in.name}, {"matrix", matrix(in.local)}};
        json ex = {{"kind", in.kind}, {"def", L.defKind(in)}, {"flags", in.flags}};
        if (in.kind == "GINS" && drawn.count(int(i)) && meshIndex.count(in.defHash)) {
            n["mesh"] = meshIndex[in.defHash];
            const GeomDef& g = L.geoms.at(in.defHash);
            // a skin: the GeomDef skeleton (BONS world bind transforms) as joint nodes under the instance
            bool skinned = false;
            for (const auto& p : D.models.at(in.defHash).prims) skinned |= !p.shadow && !p.geo.weights.empty();
            if (skinned && !g.bones.empty()) {
                std::vector<Transform> bw(g.bones.size());
                std::map<uint32_t, size_t> byName;
                for (size_t b = 0; b < g.bones.size(); ++b)
                    bw[b] = Transform::fromBasis(g.bones[b].xBasis, g.bones[b].zBasis, g.bones[b].position, {1, 1, 1}), byName[g.bones[b].nameHash] = b;
                std::vector<int> jn(g.bones.size());
                std::vector<float> ibm;
                for (size_t b = 0; b < g.bones.size(); ++b) {
                    const auto pit = byName.find(g.bones[b].parentNameHash);
                    const bool hasParent = pit != byName.end() && pit->second != b;
                    const Transform local = hasParent ? toTransform(affineInverse(bw[pit->second])) * bw[b] : bw[b];
                    nodes.push_back({{"name", g.bones[b].name}, {"matrix", matrix(local)}});
                    jn[b] = int(nodes.size() - 1);
                    const auto inv = toTransform(affineInverse(bw[b])).matrix();
                    ibm.insert(ibm.end(), inv.begin(), inv.end());
                }
                for (size_t b = 0; b < g.bones.size(); ++b) {
                    const auto pit = byName.find(g.bones[b].parentNameHash);
                    if (pit != byName.end() && pit->second != b) nodes[size_t(jn[pit->second])]["children"].push_back(jn[b]);
                }
                json roots = json::array();
                for (size_t b = 0; b < g.bones.size(); ++b) {
                    const auto pit = byName.find(g.bones[b].parentNameHash);
                    if (pit == byName.end() || pit->second == b) roots.push_back(jn[b]);
                }
                skins.push_back({{"name", g.name}, {"joints", jn}, {"inverseBindMatrices", addAccessor(ibm.data(), g.bones.size(), 16 / 4, 5126, 4 * 4, 0)}});
                skins.back()["inverseBindMatrices"] = int(accessors.size() - 1);
                accessors.back()["type"] = "MAT4", accessors.back()["count"] = g.bones.size();
                n["skin"] = int(skins.size() - 1);
                n["children"] = roots;
                ++st.skins;
            }
        } else if (in.kind == "LINS" && L.lights.count(in.defHash)) {
            const Record& r = L.lights.at(in.defHash);
            const uint32_t col = r.u("color");
            json light = {{"name", r.str("name")}, {"type", "point"}, {"intensity", r.f("intensity")},
                          {"color", {((col >> 24) & 255) / 255.0, ((col >> 16) & 255) / 255.0, ((col >> 8) & 255) / 255.0}}};
            if (r.get("endAtten")) light["range"] = std::max(0.01f, r.f("endAtten"));
            lights.push_back(light);
            n["extensions"] = {{"KHR_lights_punctual", {{"light", int(lights.size() - 1)}}}};
            ++st.lights;
        } else
            ++st.markers;
        n["extras"] = ex;
        nodes.push_back(n);
        nodeOf[i] = int(nodes.size() - 1);
    }
    json sceneRoots = json::array();
    for (size_t i = 0; i < L.instances.size(); ++i) {
        if (nodeOf[i] < 0) continue;
        const int p = L.instances[i].parent;
        if (p >= 0 && nodeOf[size_t(p)] >= 0) nodes[size_t(nodeOf[size_t(p)])]["children"].push_back(nodeOf[i]);
        else sceneRoots.push_back(nodeOf[i]);
    }
    for (const auto& [h, r] : L.cameras) {
        if (!onlyGeom.empty()) break;
        cams.push_back({{"name", r.str("name")}, {"type", "perspective"},
                        {"perspective", {{"yfov", r.f("fov") * 3.14159265 / 180.0}, {"znear", 0.1}, {"zfar", 5000.0}, {"aspectRatio", 16.0 / 9.0}}}});
        const Transform t = Transform::fromBasis(r.v3("xBasis"), r.v3("zBasis"), r.v3("pos"), {1, 1, 1});
        nodes.push_back({{"name", r.str("name")}, {"camera", int(cams.size() - 1)}, {"matrix", matrix(t)}});
        sceneRoots.push_back(int(nodes.size() - 1));
        ++st.cameras;
    }
    gl["samplers"] = json::array({{{"magFilter", 9729}, {"minFilter", 9987}, {"wrapS", 10497}, {"wrapT", 10497}}});
    gl["scenes"] = json::array({{{"name", name}, {"nodes", sceneRoots}}});
    gl["scene"] = 0;
    buffers.push_back({{"uri", name + ".bin"}, {"byteLength", bin.size()}});
    gl["buffers"] = buffers, gl["bufferViews"] = views, gl["accessors"] = accessors, gl["meshes"] = meshes, gl["nodes"] = nodes;
    gl["materials"] = mats, gl["textures"] = texs, gl["images"] = images;
    if (!skins.empty()) gl["skins"] = skins;
    if (!cams.empty()) gl["cameras"] = cams;
    gl["extensions"] = {{"KHR_lights_punctual", {{"lights", lights}}}};
    std::ofstream(outDir / (name + ".bin"), std::ios::binary).write(reinterpret_cast<const char*>(bin.data()), std::streamsize(bin.size()));
    std::ofstream(outDir / (name + ".gltf")) << gl.dump(1);
    st.nodes = nodes.size(), st.meshes = meshes.size(), st.materials = mats.size(), st.textures = texs.size();
    return st;
}

// ---------------------------------------------------------------- software preview (a check render, not the port's
// renderer): unlit diffuse texture x material colour, the material's blend / cull / depth state, near-plane clipping.
struct PreviewCamera {
    Transform view;  // camera -> world (x right, y up, z backwards)
    float fovY = 60.0f;
    bool valid = false;
};
inline Image renderPreview(const LevelDraw& D, const Bytes& raw, const PreviewCamera& cam, uint32_t W, uint32_t H, float background = 0.0f) {
    Image img;
    img.w = W, img.h = H;
    img.rgba.assign(size_t(W) * H * 4, 0);
    for (size_t i = 0; i < size_t(W) * H; ++i) img.rgba[i * 4 + 3] = 255;
    std::vector<float> depth(size_t(W) * H, 1e30f);
    std::vector<float> accum(size_t(W) * H * 3, background);
    const auto inv = affineInverse(cam.view);
    const Transform toCam = toTransform(inv);
    const float f = 1.0f / std::tan(cam.fovY * 3.14159265f / 360.0f), aspect = float(W) / float(H), zn = 0.05f;
    std::unordered_map<uint32_t, std::optional<Image>> texCache;
    auto tex = [&](uint32_t h) -> const Image* {
        auto it = texCache.find(h);
        if (it == texCache.end()) {
            std::optional<Image> im;
            if (auto t = D.level.textures.find(h); t != D.level.textures.end()) im = decodeTexture(raw, t->second);
            it = texCache.emplace(h, std::move(im)).first;
        }
        return it->second ? &*it->second : nullptr;
    };
    struct V {
        float x, y, z, u, v, l;  // camera space position, uv, light
    };
    struct Job {
        const LevelDraw::Prim* prim;
        Transform world;
        float dist;
    };
    std::vector<Job> opaque, blended;
    for (const auto& it : D.items) {
        const auto& m = D.models.at(it.geom);
        const auto c = toCam * it.world;
        for (const auto& p : m.prims) {
            if (p.shadow) continue;
            const bool blend = p.material && (p.material->alphaBlend() || p.material->additive());
            (blend ? blended : opaque).push_back({&p, c, -c.p[2]});
        }
    }
    std::sort(blended.begin(), blended.end(), [](const Job& a, const Job& b) { return a.dist > b.dist; });
    auto draw = [&](const Job& j, bool blend) {
        const MeshGeometry& g = j.prim->geo;
        const Material* mt = j.prim->material;
        const Image* t = mt ? tex(mt->diffuseHash) : nullptr;
        const float cr = mt ? mt->diffuseColor[0] / 128.0f : 1, cg = mt ? mt->diffuseColor[1] / 128.0f : 1, cb = mt ? mt->diffuseColor[2] / 128.0f : 1,
                    ca = mt ? std::min(1.0f, mt->diffuseColor[3] / 128.0f) : 1;
        const int mode = mt ? mt->blendMode : 0;
        const bool cull = !(mt && mt->doubleSided()), zwrite = !blend && (!mt || mt->depthWrite() || true), ztest = !mt || mt->depthTest() || !blend;
        const bool clampU = mt && mt->clampModeU == 1, clampV = mt && mt->clampModeV == 1;
        std::vector<V> cv(g.pos.size());
        const bool lit = g.nrm.size() == g.pos.size() && !(mt && (mt->additive() || mt->alphaBlend()));
        for (size_t i = 0; i < g.pos.size(); ++i) {
            const auto p = j.world.apply(g.pos[i]);
            float l = 1;
            if (lit) {  // a simple headlight (camera-space light from the upper left) so the shapes and normals read
                auto n = j.world.applyDir(g.nrm[i]);
                const float len = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
                if (len > 1e-6f) {  // ambient + key (upper left, camera space) + fill (right) + a little rim
                    const float nx = n[0] / len, ny = n[1] / len, nz = n[2] / len;
                    l = 0.32f + 0.72f * std::max(0.0f, -0.45f * nx + 0.55f * ny + 0.70f * nz) + 0.22f * std::max(0.0f, 0.70f * nx + 0.05f * ny + 0.71f * nz) +
                        0.15f * std::pow(1.0f - std::fabs(nz), 3.0f);
                }
            }
            cv[i] = {p[0], p[1], p[2], g.uv[0].size() == g.pos.size() ? g.uv[0][i][0] : 0.0f, g.uv[0].size() == g.pos.size() ? g.uv[0][i][1] : 0.0f, l};
        }
        auto sample = [&](float u, float v, float out[4]) {
            if (!t) {
                out[0] = out[1] = out[2] = out[3] = 1;
                return;
            }
            u = clampU ? std::clamp(u, 0.0f, 1.0f) : u - std::floor(u);
            v = clampV ? std::clamp(v, 0.0f, 1.0f) : v - std::floor(v);
            const float fx = u * float(t->w) - 0.5f, fy = v * float(t->h) - 0.5f;
            const int x0 = int(std::floor(fx)), y0 = int(std::floor(fy));
            const float ax = fx - float(x0), ay = fy - float(y0);
            for (int k = 0; k < 4; ++k) out[k] = 0;
            for (int dy = 0; dy < 2; ++dy)
                for (int dx = 0; dx < 2; ++dx) {
                    int x = x0 + dx, y = y0 + dy;
                    x = ((x % int(t->w)) + int(t->w)) % int(t->w), y = ((y % int(t->h)) + int(t->h)) % int(t->h);
                    const float w = (dx ? ax : 1 - ax) * (dy ? ay : 1 - ay);
                    const uint8_t* px = &t->rgba[(size_t(y) * t->w + size_t(x)) * 4];
                    for (int k = 0; k < 4; ++k) out[k] += w * px[k] / 255.0f;
                }
        };
        for (size_t k = 0; k + 2 < g.indices.size(); k += 3) {
            // clip the triangle against the near plane (z = -zn)
            std::vector<V> poly = {cv[g.indices[k]], cv[g.indices[k + 1]], cv[g.indices[k + 2]]}, clipped;
            for (size_t a = 0; a < poly.size(); ++a) {
                const V &p = poly[a], &q = poly[(a + 1) % poly.size()];
                const bool pin = p.z <= -zn, qin = q.z <= -zn;
                if (pin) clipped.push_back(p);
                if (pin != qin) {
                    const float s = (-zn - p.z) / (q.z - p.z);
                    clipped.push_back({p.x + s * (q.x - p.x), p.y + s * (q.y - p.y), -zn, p.u + s * (q.u - p.u), p.v + s * (q.v - p.v), p.l + s * (q.l - p.l)});
                }
            }
            if (clipped.size() < 3) continue;
            struct S {
                float sx, sy, iz, uz, vz, l;
            };
            std::vector<S> sv;
            for (const auto& p : clipped) {
                const float iz = 1.0f / -p.z;
                sv.push_back({(p.x * f / aspect * iz * 0.5f + 0.5f) * float(W), (0.5f - p.y * f * iz * 0.5f) * float(H), iz, p.u * iz, p.v * iz, p.l});
            }
            for (size_t a = 1; a + 1 < sv.size(); ++a) {
                const S &A = sv[0], &B = sv[a], &C = sv[a + 1];
                const float area = (B.sx - A.sx) * (C.sy - A.sy) - (B.sy - A.sy) * (C.sx - A.sx);
                if (std::fabs(area) < 1e-12f) continue;
                if (cull && area > 0) continue;  // the game culls clockwise faces (screen y down flips the sign)
                const int x0 = std::max(0, int(std::floor(std::min({A.sx, B.sx, C.sx})))), x1 = std::min(int(W) - 1, int(std::ceil(std::max({A.sx, B.sx, C.sx}))));
                const int y0 = std::max(0, int(std::floor(std::min({A.sy, B.sy, C.sy})))), y1 = std::min(int(H) - 1, int(std::ceil(std::max({A.sy, B.sy, C.sy}))));
                for (int y = y0; y <= y1; ++y)
                    for (int x = x0; x <= x1; ++x) {
                        const float px = float(x) + 0.5f, py = float(y) + 0.5f;
                        const float w0 = ((B.sx - px) * (C.sy - py) - (B.sy - py) * (C.sx - px)) / area;
                        const float w1 = ((C.sx - px) * (A.sy - py) - (C.sy - py) * (A.sx - px)) / area;
                        const float w2 = 1 - w0 - w1;
                        if (w0 < 0 || w1 < 0 || w2 < 0) continue;
                        const float iz = w0 * A.iz + w1 * B.iz + w2 * C.iz, z = 1.0f / iz;
                        const size_t pi = size_t(y) * W + size_t(x);
                        if (ztest && z > depth[pi]) continue;
                        float s[4];
                        sample((w0 * A.uz + w1 * B.uz + w2 * C.uz) * z, (w0 * A.vz + w1 * B.vz + w2 * C.vz) * z, s);
                        const float sh = w0 * A.l + w1 * B.l + w2 * C.l;
                        const float r = s[0] * cr * sh, gg = s[1] * cg * sh, b = s[2] * cb * sh, al = s[3] * ca;
                        if (mt && mt->alphaTest() && al < 8.0f / 255.0f) continue;
                        float* o = &accum[pi * 3];
                        if (!blend || mode <= 1) o[0] = r, o[1] = gg, o[2] = b;
                        else if (mode == 2) o[0] = o[0] * (1 - al) + r * al, o[1] = o[1] * (1 - al) + gg * al, o[2] = o[2] * (1 - al) + b * al;
                        else if (mode == 3) o[0] += r * al, o[1] += gg * al, o[2] += b * al;
                        else o[0] = std::max(0.0f, o[0] - r * al), o[1] = std::max(0.0f, o[1] - gg * al), o[2] = std::max(0.0f, o[2] - b * al);
                        if (zwrite) depth[pi] = z;
                    }
            }
        }
    };
    for (const auto& j : opaque) draw(j, false);
    for (const auto& j : blended) draw(j, true);
    for (size_t i = 0; i < size_t(W) * H; ++i)
        for (int k = 0; k < 3; ++k) img.rgba[i * 4 + size_t(k)] = uint8_t(std::clamp(accum[i * 3 + size_t(k)], 0.0f, 1.0f) * 255.0f + 0.5f);
    return img;
}
// box-filter an image down by an integer factor (supersampled renders)
inline Image downsample(const Image& in, uint32_t f) {
    if (f <= 1) return in;
    Image o;
    o.w = in.w / f, o.h = in.h / f;
    o.rgba.assign(size_t(o.w) * o.h * 4, 255);
    for (uint32_t y = 0; y < o.h; ++y)
        for (uint32_t x = 0; x < o.w; ++x)
            for (int k = 0; k < 3; ++k) {
                uint32_t sum = 0;
                for (uint32_t dy = 0; dy < f; ++dy)
                    for (uint32_t dx = 0; dx < f; ++dx) sum += in.rgba[((size_t(y) * f + dy) * in.w + size_t(x) * f + dx) * 4 + size_t(k)];
                o.rgba[(size_t(y) * o.w + x) * 4 + size_t(k)] = uint8_t(sum / (f * f));
            }
    return o;
}
// a camera that frames everything drawn: from above (top) or from the front (+z, looking down -z), turned yaw degrees
// about the vertical axis (e.g. 35 for a three-quarter view)
inline PreviewCamera fitCamera(const LevelDraw& D, bool top, float aspect, float yaw = 0.0f, float pitch = 0.0f) {
    std::array<float, 3> mn{1e30f, 1e30f, 1e30f}, mx{-1e30f, -1e30f, -1e30f};
    for (const auto& it : D.items)
        for (const auto& p : D.models.at(it.geom).prims) {
            if (p.shadow) continue;
            for (const auto& v : p.geo.pos) {
                const auto w = it.world.apply(v);
                for (int k = 0; k < 3; ++k) mn[size_t(k)] = std::min(mn[size_t(k)], w[size_t(k)]), mx[size_t(k)] = std::max(mx[size_t(k)], w[size_t(k)]);
            }
        }
    PreviewCamera c;
    if (mn[0] > mx[0]) return c;
    const std::array<float, 3> ctr{(mn[0] + mx[0]) / 2, (mn[1] + mx[1]) / 2, (mn[2] + mx[2]) / 2};
    c.fovY = 40, c.valid = true;
    const float t = std::tan(c.fovY * 3.14159265f / 360.0f);
    if (pitch != 0.0f && !top) {  // from above at an angle: frame the bounding sphere
        const float r = 0.5f * std::sqrt((mx[0] - mn[0]) * (mx[0] - mn[0]) + (mx[1] - mn[1]) * (mx[1] - mn[1]) + (mx[2] - mn[2]) * (mx[2] - mn[2]));
        const float a = yaw * 3.14159265f / 180.0f, p = pitch * 3.14159265f / 180.0f;
        const float tx = t * std::min(1.0f, aspect), dist = r / std::sin(std::atan(tx)) * 0.85f;
        const std::array<float, 3> z{std::sin(a) * std::cos(p), std::sin(p), std::cos(a) * std::cos(p)};
        c.view = Transform::fromBasis({std::cos(a), 0, -std::sin(a)}, z, {ctr[0] + z[0] * dist, ctr[1] + z[1] * dist, ctr[2] + z[2] * dist}, {1, 1, 1});
        return c;
    }
    if (top) {
        const float half = std::max((mx[2] - mn[2]) / 2, (mx[0] - mn[0]) / 2 / aspect) * 1.05f;
        c.view = Transform::fromBasis({1, 0, 0}, {0, 1, 0}, {ctr[0], mx[1] + half / t, ctr[2]}, {1, 1, 1});
        c.view.y = {0, 0, -1};  // looking down -y with screen-up = -z
    } else {
        const float rad = std::sqrt((mx[0] - mn[0]) * (mx[0] - mn[0]) + (mx[2] - mn[2]) * (mx[2] - mn[2])) / 2;
        const float half = std::max((mx[1] - mn[1]) / 2, rad / aspect) * 1.08f;
        const float a = yaw * 3.14159265f / 180.0f, ca = std::cos(a), sa = std::sin(a), dist = rad + half / t;
        c.view = Transform::fromBasis({ca, 0, -sa}, {sa, 0, ca}, {ctr[0] + sa * dist, ctr[1], ctr[2] + ca * dist}, {1, 1, 1});
    }
    return c;
}
// the level's own camera (the first CameraDef), else a view of everything drawn from above-front
inline PreviewCamera levelCamera(const LevelDraw& D) {
    PreviewCamera c;
    for (const auto& [h, r] : D.level.cameras) {
        c.view = Transform::fromBasis(r.v3("xBasis"), r.v3("zBasis"), r.v3("pos"), {1, 1, 1});
        c.fovY = r.f("fov") > 1 ? r.f("fov") : 60;
        c.valid = true;
        return c;
    }
    return c;
}

}  // namespace hp
