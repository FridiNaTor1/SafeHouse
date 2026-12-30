// Read-only Studio inspector. Takes one extracted object container and returns
// either rig metadata or local matrices of one verified clip on stdout.
#include "pal_aseg_pose.h"

#include <charconv>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string_view>

namespace {
using namespace sly3::pal;
using Bytes = std::span<const std::uint8_t>;
using Reader = pal_aseg_detail::Reader;

void check(bool valid, const char* message) {
    if (!valid) throw std::runtime_error(message);
}

unsigned decimal(std::wstring_view value) {
    check(!value.empty() && value.size() <= 9, "Invalid numeric argument.");
    unsigned result = 0;
    for (const auto digit : value) {
        check(digit >= L'0' && digit <= L'9', "Expected an unsigned decimal argument.");
        result = result * 10 + unsigned(digit - L'0');
    }
    return result;
}

std::vector<std::uint8_t> read_source(const std::filesystem::path& path) {
    check(std::filesystem::is_regular_file(path), "Expected a local object file.");
    std::ifstream input(path, std::ios::binary | std::ios::ate);
    const std::streamoff length = input.tellg();
    check(length >= 15 && length <= 8 * 1024 * 1024, "Invalid object file size.");
    std::vector<std::uint8_t> bytes(static_cast<std::size_t>(length));
    input.seekg(0);
    check(bool(input.read(reinterpret_cast<char*>(bytes.data()), length)), "Could not read object file.");
    return bytes;
}

struct Object {
    std::size_t start, body, end;
    unsigned cid, oid;
    std::uint8_t selector;
    std::int16_t script_module;
    unsigned graph{}; // direct child = 0
};

std::vector<Object> table(Reader& reader) {
    const auto count = reader.u16();
    check(count <= 2048 && count <= (reader.end - reader.cursor) / 13, "Invalid object count.");
    std::vector<Object> result;
    for (unsigned i = 0; i < count; ++i) {
        Object row{};
        row.start = reader.cursor;
        row.selector = reader.u8();
        check(row.selector <= 3, "Unsupported object selector.");
        if (row.selector == 1) {
            const auto stages = reader.u8(), keys = reader.u8();
            reader.take(2u * stages + 4u * keys);
        }
        row.cid = reader.u16();
        row.oid = reader.u32();
        row.script_module = reader.i16();
        const auto size = reader.u32();
        check(row.cid < 512, "Invalid object class.");
        row.body = reader.cursor;
        reader.take(size);
        row.end = reader.cursor;
        result.push_back(row);
    }
    return result;
}

Object actor_in(Bytes bytes, unsigned oid, unsigned cid) {
    check(oid > 0 && cid >= 0x33 && cid <= 0x43, "Expected a character class and object identifier.");
    Reader reader{bytes, 0, bytes.size()};
    std::optional<Object> match;
    for (const auto& actor : table(reader)) {
        if (actor.oid != oid || actor.cid != cid) continue;
        check(!match && actor.selector <= 1, "Ambiguous or unsupported character instance.");
        match = actor;
    }
    const auto padding = bytes.subspan(reader.cursor);
    check(padding.size() < 16 && std::ranges::all_of(padding, [](auto b) { return b == 0; }),
          "Unexpected data after object table.");
    check(match.has_value(), "No matching character in object table.");
    return *match;
}

// Geometry precedes the actor options and is not required for motion inspection.
// Accept only a complete child table bounded by the options terminator and
// the actor's final length-prefixed name. Never search for isolated clip IDs.
std::vector<Object> children_of(Bytes bytes, const Object& actor, std::size_t start) {
    unsigned candidates = 0;
    for (auto pos = start; pos + 17 <= actor.end; ++pos) {
        if (bytes[pos - 2] != 0xff || bytes[pos - 1] != 0xff || bytes[pos + 2] > 3) continue;
        const unsigned n = unsigned(bytes[pos]) + 256u * bytes[pos + 1];
        if (!n || n > 2048 || n > (actor.end - pos - 4) / 13) continue;
        if (bytes[pos + 2] != 1 && bytes[pos + 4] > 1) continue;
        check(++candidates <= 32768, "Too many candidate tables.");
        Reader input{bytes, pos, actor.end};
        try {
            auto children = table(input);
            const auto length = input.u16();
            if (length > 1024 || input.end - input.cursor != length) continue;
            const auto name = input.take(length);
            if (std::ranges::any_of(name, [](auto c) { return c < 32; })) continue;
            return children;
        } catch (const std::runtime_error&) {
            // An interior byte sequence failed the table boundary checks.
        }
    }
    throw std::runtime_error("No complete character child table.");
}

std::vector<Object> clips_of(Bytes bytes, const std::vector<Object>& children) {
    std::vector<Object> clips;
    for (const auto& child : children) {
        if (child.cid == 0x82) clips.push_back(child);
        if (child.cid == 0x84 && child.selector <= 1) {
            Reader graph{bytes, child.body, child.end};
            for (auto entry : table(graph))
                if (entry.cid == 0x82) {
                    entry.graph = child.oid;
                    clips.push_back(entry);
                }
        }
        check(clips.size() <= 4096, "Too many clips.");
    }
    return clips;
}

// Accessories and child actors each have their own node numbering. Decode the
// complete record first, then project it onto the selected body's OID and
// validate each retained joint before any sampling.
PalAsegClip decode(Bytes bytes, const Object& row, unsigned oid, const PalAsegRig& rig,
                   std::vector<std::size_t>* references = nullptr) {
    // LoadSwObjsFromBrx reads an optional Splice module index here. It is not
    // a skeletal target. Verify its exact serialized value without executing scripts.
    check(row.end - row.body <= 512 * 1024 && row.script_module >= -1, "Unsupported clip envelope.");
    const PalAsegEnvelope envelope{row.body, row.selector, row.script_module};
    std::vector<PalAsegClipOption> options;
    auto clip = read_pal_aseg_record(bytes, row.end, row.start, row.oid, oid,
        static_cast<std::uint16_t>(rig.rest.size()), {}, &envelope, false,
        PalAsegAuxiliaryScalars::read_constant_and_animated, &options);
    if (references) {
        // Offsets are relative to the verified ASEG payload. Only fields that
        // were actually parsed as object references may be compared regionally.
        for (const auto& c : clip.channels) references->push_back(c.source_offset - row.body);
        // See game/aseg3.cpp and asegevent.cpp. These event operands are
        // object, mesh group, collision, effect or eye shader identifiers.
        // Leave event times, floating values and all other operands opaque.
        for (std::size_t group = 0; group < clip.events.size(); ++group) {
            for (const auto& event : clip.events[group]) {
                const auto field = event.source_offset - row.body + (group == 1 ? 3u : 1u);
                switch (event.kind) {
                case 4: case 7: case 8:
                    references->push_back(field);
                    break;
                case 13: case 14: case 15: case 16: case 17: case 20:
                    references->push_back(field);
                    references->push_back(field + 4);
                    break;
                default: break;
                }
            }
        }
    }
    const bool anyTarget = !clip.channels.empty();
    std::erase_if(clip.channels, [oid](const auto& channel) { return channel.target_oid != oid; });
    for (const auto& channel : clip.channels)
        check(channel.node < rig.rest.size(), "Channel exceeds selected body rig.");
    check(clip.duration_ticks != 0, "Zero tick interval.");
    check(clip.end_offset == row.end && clip.duration_ticks <= 3600 &&
          clip.playback_multiplier > 0 && clip.playback_multiplier <= 100 &&
          clip.channels.size() <= 1024 && (clip.duration_ticks + 1u) * rig.rest.size() <= 120000,
          "Unsupported clip duration, rate or dimensions.");
    if (clip.channels.empty()) {
        check(!anyTarget, "Other object tracks.");
        check(clip.auxiliary_scalars.empty(), "Parameter tracks only.");
        check(std::ranges::all_of(clip.events, [](const auto& g) { return g.empty(); }), "Event tracks only.");
        throw std::runtime_error("No tracks.");
    }
    check(std::ranges::any_of(clip.channels, [](const auto& c) {
        return !c.flags && (c.vector_kind >= 0 || c.scalar_kind >= 0);
    }), "No enabled motion channels.");
    return clip;
}

// trk3.cpp binds vector kinds 0..3 and scalar kind 0 to real constant tracks.
// A keyed curve that happens to match on integer ticks may still vary between
// samples. Do not silently turn one of those into a held pose.
bool fixed_body(const PalAsegClip& clip) {
    return std::ranges::all_of(clip.channels, [](const auto& c) {
        return c.flags || (c.vector_kind <= 3 && c.scalar_kind <= 0);
    });
}

template<class T>
void number(std::string& out, T value) {
    char text[48];
    auto [end, status] = std::to_chars(text, text + sizeof(text), value);
    check(status == std::errc{}, "Number formatting failed.");
    out.append(text, end);
}

void pose(std::string* out, const std::vector<NodeAffineTransform>& nodes) {
    if (out) out->push_back('[');
    for (const auto& node : nodes) {
        if (out) out->append(&node == nodes.data() ? "[" : ",[");
        bool first = true;
        for (const auto& row : node.rows) for (float v : row) {
            check(std::isfinite(v) && std::abs(v) <= 1e7f, "Invalid transform.");
            if (!out) continue;
            if (!first) out->push_back(',');
            first = false;
            number(*out, v);
        }
        if (out) out->push_back(']');
    }
    if (out) out->push_back(']');
}

bool sample(const PalAsegRig& rig, const PalAsegClip& clip, std::string* out) {
    std::vector<NodeAffineTransform> first;
    bool changed = false;
    const bool fixed = fixed_body(clip);
    // Indexing literal constants needs one native evaluation. Decoding still
    // asks the source sampler for every tick in the original inclusive range.
    const unsigned last = fixed && !out ? 0u : unsigned(clip.duration_ticks);
    for (unsigned t = 0; t <= last; ++t) {
        const auto frame = sample_pal_aseg_pose(rig, clip, static_cast<float>(t));
        if (out && t) out->push_back(',');
        pose(out, frame);
        if (!t) first = frame;
        else if (!fixed && !changed) {
            for (std::size_t i = 0; i < frame.size() && !changed; ++i)
                for (unsigned r = 0; r < 4; ++r)
                    for (unsigned c = 0; c < 3; ++c)
                        if (std::abs(frame[i].rows[r][c] - first[i].rows[r][c]) > 1e-6f) changed = true;
        }
    }
    if (!fixed) {
        check(changed, "The selected rig does not move.");
        return false;
    }
    // Compare the evaluated pose against this rig's own bind transforms.
    // Use a conservative tolerance above the editor's metre/TRS noise floor.
    bool differs = false;
    for (std::size_t i = 0; i < first.size(); ++i)
        for (unsigned r = 0; r < 4; ++r)
            for (unsigned c = 0; c < 3; ++c) {
                const float d = std::abs(first[i].rows[r][c] - rig.rest[i].rows[r][c]);
                if (d > (r == 3 ? 0.0002f : 0.00001f)) return true;
                differs |= d != 0.f;
            }
    throw std::runtime_error(differs ? "Pose below precision limit." : "Exact bind pose.");
}

void describe(std::string& out, const PalAsegClip& clip) {
    out += "{\"id\":"; number(out, clip.id);
    out += ",\"ticks\":"; number(out, clip.duration_ticks);
    out += ",\"rate\":"; number(out, clip.playback_multiplier);
}

std::string inspect(Bytes bytes, unsigned oid, unsigned cid, std::optional<unsigned> offset) {
    const auto actor = actor_in(bytes, oid, cid);
    const auto body = bytes.subspan(actor.body, actor.end - actor.body);
    const auto count = Reader{body, 0, body.size()}.u16();
    check(count && count <= 512, "Unsupported joint count.");
    const auto rig = read_pal_aseg_rig(body, PalAsegIkTopology::catalog_ancestor_chain);
    const auto children = children_of(bytes, actor, actor.body + rig.source.end_offset);
    const auto rows = clips_of(bytes, children);
    std::string out;
    if (offset) {
        pose(nullptr, rig.rest);
        const auto selected = std::ranges::find(rows, *offset, &Object::start);
        check(selected != rows.end(), "Clip does not belong to this actor.");
        auto clip = decode(bytes, *selected, oid, rig);
        describe(out, clip);
        out += ",\"frames\":[";
        const bool fixed = sample(rig, clip, &out);
        out += fixed ? "],\"pose\":true}" : "]}";
        return out;
    }

    out += "{\"rest\":";
    pose(&out, rig.rest);
    out += ",\"parents\":[";
    for (std::size_t i = 0; i < rig.parents.size(); ++i) {
        if (i) out.push_back(',');
        number(out, rig.parents[i]);
    }
    out += "],\"clips\":[";
    std::size_t kept = 0, work = 0;
    // Keep unavailable entries discoverable by number and exact record offset.
    // Codes only, never raw parser output or bytes embedded in a game asset.
    std::string notices;
    auto skip = [&](const Object& row, unsigned reason) {
        if (!notices.empty()) notices.push_back(',');
        notices += "{\"id\":"; number(notices, row.oid);
        notices += ",\"offset\":"; number(notices, row.start);
        notices += ",\"reason\":"; number(notices, reason);
        notices.push_back('}');
    };
    for (const auto& row : rows) {
        if (work > 32000000) { skip(row, 4); continue; }
        try {
            std::vector<std::size_t> references;
            auto clip = decode(bytes, row, oid, rig, &references);
            work += (rig.rest.size() + clip.channels.size()) * (fixed_body(clip) ? 1u : 1u + clip.duration_ticks);
            check(work <= 32000000, "Preview work limit exceeded.");
            const bool fixed = sample(rig, clip, nullptr);
            if (kept++) out.push_back(',');
            describe(out, clip);
            if (fixed) out += ",\"pose\":true";
            out += ",\"offset\":"; number(out, row.start);
            out += ",\"graph\":"; number(out, row.graph);
            out += ",\"references\":[";
            for (std::size_t i = 0; i < references.size(); ++i) {
                if (i) out.push_back(',');
                number(out, references[i]);
            }
            out.push_back(']');
            out.push_back('}');
        } catch (const std::runtime_error& error) {
            const std::string_view reason = error.what();
            if (reason == "No enabled motion channels.") skip(row, 1);
            else if (reason == "The selected rig does not move.") skip(row, 2);
            else if (reason == "Unsupported clip duration, rate or dimensions.") skip(row, 3);
            else if (reason == "Preview work limit exceeded.") skip(row, 4);
            else if (reason == "Zero tick interval.") skip(row, 6);
            else if (reason == "Other object tracks.") skip(row, 7);
            else if (reason == "No tracks.") skip(row, 8);
            else if (reason == "Event tracks only.") skip(row, 9);
            else if (reason == "PAL ASEG: unsupported clip data gate") skip(row, 10);
            else if (reason == "Exact bind pose.") skip(row, 11);
            else if (reason == "Pose below precision limit.") skip(row, 12);
            else if (reason == "Parameter tracks only.") skip(row, 13);
            else skip(row, 5);
        }
    }
    out += "],\"skipped\":"; number(out, rows.size() - kept);
    out += ",\"notices\":["; out += notices; out += "]}";
    return out;
}
} // namespace

int wmain(int argc, wchar_t** argv) {
    try {
        check(argc == 4 || argc == 5, "Usage: SlyMotionReader <object file> <oid> <cid> [clip offset]");
        const auto oid = decimal(argv[2]), cid = decimal(argv[3]);
        std::optional<unsigned> offset;
        if (argc == 5) offset = decimal(argv[4]);
        const auto result = inspect(read_source(argv[1]), oid, cid, offset);
        return std::fwrite(result.data(), 1, result.size(), stdout) == result.size() ? 0 : 1;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "%s\n", e.what());
        return 2;
    }
}
