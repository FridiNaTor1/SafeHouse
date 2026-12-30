#pragma once

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <numbers>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace sly3::pal {

struct PalAsegVectorKey {
    std::array<float, 3> value{}, incoming{}, outgoing{};
};

struct PalAsegChannel {
    std::size_t source_offset{}, end_offset{};
    std::uint32_t target_oid{};
    std::uint16_t node{};
    std::int8_t vector_kind = -1, scalar_kind = -1;
    std::uint8_t flags{}; // Nonzero disables normal PAL binding; sampling does not change this flag.
    std::uint16_t vector_table{}, scalar_table{};
    std::vector<PalAsegVectorKey> vectors;
    std::vector<std::array<float, 3>> scalars; // Value, incoming derivative, outgoing derivative.
};

struct PalAsegEvent {
    std::size_t source_offset{};
    std::uint8_t kind{};
    std::uint16_t tick{};              // Used only by event group 1.
    std::vector<std::uint8_t> payload; // Preserved, not dispatched by the track sampler.
};

struct PalAsegAuxiliaryScalar {
    std::size_t source_offset, end_offset;
    std::uint8_t selector;
    std::uint32_t target_oid;
    std::int8_t kind;
    std::optional<float> constant_value;
    std::uint16_t table;
    std::vector<std::array<float, 3>> keys;
};

enum class PalAsegAuxiliaryScalars { reject, read_animated, read_constant_and_animated };

// The offline reader retains each assignment in authored order. Runtime callers
// must implement and opt into the extra option behavior before accepting it.
struct PalAsegFloatProperty {
    std::int16_t key;
    float value;
};
struct PalAsegClipOption {
    std::size_t source_offset, end_offset;
    std::variant<std::array<float, 3>, std::array<float, 2>, PalAsegFloatProperty> value;
};

struct PalAsegAutoStart {
    float start_seconds;
    float rate;
    std::uint32_t flags;
};

struct PalAsegClip {
    std::uint32_t id{}, actor_oid{};
    std::uint16_t duration_ticks{}, node_count{};
    float playback_multiplier = 1.f;
    std::int32_t binding_priority{}; // ASEG +0x5C, passed to 0x28F380.
    std::optional<PalAsegAutoStart> auto_start;
    std::size_t source_offset{}, channels_end{}, end_offset{};
    std::vector<std::vector<std::uint16_t>> tables;
    std::vector<PalAsegChannel> channels;
    std::vector<PalAsegAuxiliaryScalar> auxiliary_scalars;
    std::array<std::vector<PalAsegEvent>, 3> events;
};

namespace pal_aseg_detail {

inline void require(bool condition, const char *message) {
    if (!condition)
        throw std::runtime_error(std::string("PAL ASEG: ") + message);
}

struct Reader {
    std::span<const std::uint8_t> bytes;
    std::size_t cursor{}, end{};
    std::span<const std::uint8_t> take(std::size_t count) {
        require(cursor <= end && end <= bytes.size() && count <= end - cursor, "truncated field");
        auto result = bytes.subspan(cursor, count);
        cursor += count;
        return result;
    }
    std::uint8_t u8() { return take(1)[0]; }
    std::int8_t i8() { return std::bit_cast<std::int8_t>(u8()); }
    std::uint16_t u16() {
        const auto b = take(2);
        return static_cast<std::uint16_t>(b[0] | b[1] << 8);
    }
    std::int16_t i16() { return std::bit_cast<std::int16_t>(u16()); }
    std::uint32_t u32() {
        const auto b = take(4);
        return std::uint32_t(b[0]) | std::uint32_t(b[1]) << 8 | std::uint32_t(b[2]) << 16 | std::uint32_t(b[3]) << 24;
    }
    float f32() {
        const float value = std::bit_cast<float>(u32());
        require(std::isfinite(value), "nonfinite scalar");
        return value;
    }
};

// The same three tangent scales and pi/32 step as game/trk3.cpp. The
// original decoder uses positive binary32 intermediates truncated toward
// zero. Apply that rounding locally without changing the process FP mode.
inline float tangent_lane(unsigned lane, std::uint8_t scale) {
    require(scale < 3, "unsupported packed tangent scale");
    static const auto magnitudes = [] {
        constexpr std::array<double, 3> factors{60., 10., 10.};
        constexpr float step = std::numbers::pi_v<float> / 32.f;
        const auto narrow = [](double positive) {
            const float rounded = static_cast<float>(positive);
            return static_cast<double>(rounded) > positive ? std::nextafter(rounded, 0.f) : rounded;
        };
        std::array<std::array<float, 16>, 3> table{};
        for (std::size_t i = 0; i < table.front().size(); ++i) {
            const float angle = narrow(static_cast<double>(i) * step);
            const float slope = narrow(std::tan(static_cast<double>(angle)));
            for (std::size_t s = 0; s < factors.size(); ++s)
                table[s][i] = narrow(static_cast<double>(slope) * factors[s]);
        }
        return table;
    }();
    const float magnitude = magnitudes[scale][lane & 15u];
    return (lane & 16u) ? -magnitude : magnitude;
}

inline std::array<float, 3> tangent(std::uint16_t packed, std::uint8_t scale) {
    return {tangent_lane(packed, scale), tangent_lane(packed >> 5, scale), tangent_lane(packed >> 10, scale)};
}

inline float hermite(float a, float b, float outgoing, float incoming, float u, float seconds) {
    const float v = 1.f - u;
    return v * v * (1.f + 2.f * u) * a + u * u * (3.f - 2.f * u) * b + u * v * v * seconds * outgoing -
           u * u * v * seconds * incoming;
}

inline void check_time(const PalAsegClip &clip, float tick) {
    if (!std::isfinite(tick) || tick < 0.f || tick > clip.duration_ticks)
        throw std::invalid_argument("PAL ASEG sample is outside the inclusive clip interval");
}

struct Interval {
    std::size_t left, right;
    float u, seconds;
};
inline Interval interval(const PalAsegClip &clip, std::uint16_t table, float tick, std::size_t keys) {
    require(table < clip.tables.size(), "missing key time table");
    const auto &times = clip.tables[table];
    require(times.size() >= 2 && times.size() == keys, "key count differs from table");
    // 0x12D0F0 chooses the following segment on equality at an interior key.
    const auto upper = std::upper_bound(times.begin(), times.end(), tick);
    const auto right = std::min(static_cast<std::size_t>(upper - times.begin()), times.size() - 1);
    require(right > 0 && times[right] > times[right - 1], "invalid key interval");
    const float width = static_cast<float>(times[right] - times[right - 1]);
    return {right - 1, right, (tick - times[right - 1]) / width, width / 60.f};
}
} // namespace pal_aseg_detail

struct PalAsegTarget {
    std::uint32_t oid{};
    std::uint16_t node_count{};
};

struct PalAsegEnvelope {
    std::size_t body_offset;
    std::uint8_t selector;
    std::int16_t instance_root;
};

namespace pal_aseg_detail {

// 0x135FB0 reads this same payload after inline gate 0 or external attachment.
// The stream reader's origin determines the offsets reported by the clip and tracks.
inline PalAsegClip read_payload(Reader input, PalAsegClip result,
    std::span<const PalAsegTarget> foreign_targets, bool allow_empty, bool verify_targets,
    PalAsegAuxiliaryScalars auxiliary_scalars = PalAsegAuxiliaryScalars::reject) {
    result.duration_ticks = input.u16();
    const auto table_count = input.u16();
    const auto table_size = input.u16();
    const auto tables_start = input.cursor;
    require(result.duration_ticks != 0 || allow_empty, "zero clip duration");
    for (unsigned i = 0; i < table_count; ++i) {
        const auto mode = input.u8(), count = input.u8();
        require(mode <= 1 && count >= 2, "unsupported key time table");
        std::vector<std::uint16_t> table;
        for (unsigned j = 0; j < count; ++j)
            table.push_back(mode ? input.u16() : input.u8());
        require(table.front() == 0 && table.back() == result.duration_ticks, "time table endpoints differ");
        for (std::size_t j = 1; j < table.size(); ++j)
            require(table[j] > table[j - 1], "nonincreasing key times");
        result.tables.push_back(std::move(table));
    }
    require(input.cursor - tables_start == table_size, "serialized table size differs");
    const auto channel_count = input.i16();
    require(channel_count > 0 || (channel_count == 0 && allow_empty), "empty channel array");
    const auto check_table = [&](std::uint16_t table, std::uint16_t count) {
        require(table < result.tables.size() && result.tables[table].size() == count, "key count differs from table");
    };
    constexpr std::array scales{1.f / 16.f, 1.f / 1024.f, 1.f / 1024.f};
    for (int i = 0; i < channel_count; ++i) {
        PalAsegChannel channel{};
        channel.source_offset = input.cursor;
        channel.target_oid = input.u32(); // 0x136E28 preserves object identity in the bound target.
        channel.node = input.u16();
        if (verify_targets && channel.target_oid == result.actor_oid) {
            require(channel.node < result.node_count, "channel node exceeds actor rig");
        } else if (verify_targets) {
            const auto target = std::find_if(foreign_targets.begin(), foreign_targets.end(),
                                             [&](const PalAsegTarget &candidate) {
                                                 return candidate.oid == channel.target_oid;
                                             });
            require(target != foreign_targets.end(), "channel targets another actor");
            require(channel.node < target->node_count, "channel node exceeds foreign rig");
        }
        channel.vector_kind = input.i8();
        const auto kind = channel.vector_kind;
        if (kind == 0 || kind == 1) {
            PalAsegVectorKey key{};
            key.value.fill(static_cast<float>(kind)); // Runtime zero/one references 0x136190/0x1361A0.
            channel.vectors.push_back(key);
        } else if (kind == 2) {
            // 0x351DCC points at 0x12D218, which copies 12 serialized bytes.
            PalAsegVectorKey key{};
            for (float &axis : key.value)
                axis = input.f32();
            channel.vectors.push_back(key);
        } else if (kind == 3) {
            const auto scale = input.u8();
            require(scale < scales.size(), "unsupported vector scale");
            PalAsegVectorKey key{};
            for (float &axis : key.value)
                axis = static_cast<float>(input.i16()) * scales[scale];
            channel.vectors.push_back(key);
        } else if (kind == 4 || kind == 5) {
            // 0x12D330 and 0x12D908 read fixed axes, then tangent(s)/value floats in axis order.
            const auto allocation = input.u32();
            channel.vector_table = input.u16();
            const auto count = input.u16();
            const auto mask = input.u8();
            check_table(channel.vector_table, count);
            require(mask > 0 && mask < 8, "unsupported float vector layout");
            const unsigned width = std::popcount(static_cast<unsigned>(mask));
            const unsigned axis_words = kind == 4 ? 3u : 2u;
            require(allocation == 4u * (3u - width + axis_words * width * count), "float allocation size differs");
            PalAsegVectorKey fixed{};
            for (unsigned axis = 0; axis < 3; ++axis)
                if (!(mask & (1u << axis)))
                    fixed.value[axis] = input.f32();
            for (unsigned j = 0; j < count; ++j) {
                auto key = fixed;
                for (unsigned axis = 0; axis < 3; ++axis) {
                    if (mask & (1u << axis)) {
                        key.incoming[axis] = input.f32();
                        key.outgoing[axis] = kind == 4 ? input.f32() : key.incoming[axis];
                        key.value[axis] = input.f32();
                    }
                }
                channel.vectors.push_back(key);
            }
        } else if (kind == 6 || kind == 7) {
            const auto allocation = input.u32();
            channel.vector_table = input.u16();
            const auto count = input.u16();
            const auto mask = input.u8(), scale = input.u8();
            check_table(channel.vector_table, count);
            require(mask > 0 && mask < 8, "unsupported packed vector layout");
            if (scale >= scales.size())
                throw std::runtime_error("PAL ASEG " + std::to_string(result.id) + " actor " +
                    std::to_string(result.actor_oid) + " channel offset " + std::to_string(channel.source_offset) +
                    ": unsupported packed tangent scale " + std::to_string(scale));
            const unsigned width = std::popcount(static_cast<unsigned>(mask));
            const unsigned tangent_words = kind == 6 ? 2u : 1u;
            require(allocation == 2u * (3u - width + count * (tangent_words + width)),
                    "packed allocation size differs");
            std::array<float, 3> fixed{};
            for (unsigned axis = 0; axis < 3; ++axis)
                if (!(mask & (1u << axis)))
                    fixed[axis] = static_cast<float>(input.i16()) * scales[scale];
            for (unsigned j = 0; j < count; ++j) {
                PalAsegVectorKey key{};
                key.incoming = tangent(input.u16(), scale);
                key.outgoing = kind == 6 ? tangent(input.u16(), scale) : key.incoming;
                for (unsigned axis = 0; axis < 3; ++axis)
                    key.value[axis] =
                        mask & (1u << axis) ? static_cast<float>(input.i16()) * scales[scale] : fixed[axis];
                channel.vectors.push_back(key);
            }
        } else
            require(kind == -1, "unsupported vector kind");
        channel.scalar_kind = input.i8();
        if (channel.scalar_kind == 0)
            channel.scalars.push_back({input.f32(), 0.f, 0.f});
        else if (channel.scalar_kind == 1) {
            channel.scalar_table = input.u16();
            const auto count = input.u16();
            check_table(channel.scalar_table, count);
            for (unsigned j = 0; j < count; ++j)
                channel.scalars.push_back({input.f32(), input.f32(), input.f32()});
        } else
            require(channel.scalar_kind == -1, "unsupported scalar kind");
        channel.flags = input.u8();
        channel.end_offset = input.cursor;
        result.channels.push_back(std::move(channel));
    }
    result.channels_end = input.cursor;
    const auto auxiliary_count = input.u8();
    require(auxiliary_count == 0 || auxiliary_scalars != PalAsegAuxiliaryScalars::reject,
        "unsupported auxiliary scalar list");
    for (unsigned i = 0; i < auxiliary_count; ++i) {
        // 0x136364-0x136408 reads the selector, object and scalar type.
        // Type 1 uses the table and float triples read by 0x12F030.
        PalAsegAuxiliaryScalar track{};
        track.source_offset = input.cursor;
        track.selector = input.u8();
        track.target_oid = input.u32();
        track.kind = input.i8();
        if (track.kind == 0 && auxiliary_scalars == PalAsegAuxiliaryScalars::read_constant_and_animated) {
            // 0x12EF4C -> 0x2BC280 installs vtable 0x351CB8. Its reader at 0x12EFE0 reads one float.
            track.constant_value = input.f32();
        } else {
            require(track.kind == 1, "unsupported auxiliary scalar kind");
            track.table = input.u16();
            const auto count = input.u16();
            check_table(track.table, count);
            for (unsigned j = 0; j < count; ++j)
                track.keys.push_back({input.f32(), input.f32(), input.f32()});
        }
        track.end_offset = input.cursor;
        result.auxiliary_scalars.push_back(std::move(track));
    }
    // 0x320230 dispatch table for the event field readers in 0x1364A0.
    constexpr std::array event_sizes{26u, 2u, 6u, 8u, 4u, 6u, 0u, 8u, 8u, 0u, 0u, 4u, 4u, 8u,
                                     8u, 8u, 8u, 12u, 0u, 0u, 12u, 2u, 4u, 0u, 24u, 4u, 4u};
    for (unsigned group = 0; group < 3; ++group) {
        const auto count = input.u8();
        for (unsigned i = 0; i < count; ++i) {
            PalAsegEvent event{};
            event.source_offset = input.cursor;
            event.kind = input.u8();
            if (group == 1)
                event.tick = input.u16();
            require(event.kind < event_sizes.size(), "unsupported event kind");
            const auto payload = input.take(event_sizes[event.kind]);
            event.payload.assign(payload.begin(), payload.end());
            result.events[group].push_back(std::move(event));
        }
    }
    require(input.cursor == input.end, "trailing bytes after events");
    return result;
}

} // namespace pal_aseg_detail

// Formats traced by Audit-PalTrainingAseg.py to 0x135FB0, 0x12D078,
// 0x12DED0, 0x12E0B0, 0x12E7E0, 0x12EFE0 and 0x12F030. Unsupported
// channels/events reject the object rather than silently skipping their bytes.
inline PalAsegClip read_pal_aseg_record(std::span<const std::uint8_t> bytes, std::size_t owner_end,
                                      std::size_t record, std::uint32_t clip_id, std::uint32_t actor_oid,
                                      std::uint16_t node_count, std::span<const PalAsegTarget> foreign_targets,
                                      const PalAsegEnvelope *authored_envelope, bool verify_targets,
                                      PalAsegAuxiliaryScalars auxiliary_scalars = PalAsegAuxiliaryScalars::reject,
                                      std::vector<PalAsegClipOption>* export_options = nullptr) {
    using namespace pal_aseg_detail;
    require(owner_end <= bytes.size() && record <= owner_end && owner_end - record >= 13, "clip outside owner");
    Reader input{bytes, record, owner_end};
    const auto selector = input.u8();
    require(selector == (authored_envelope ? authored_envelope->selector : 0), "clip identity mismatch");
    if (selector == 1) {
        const auto stages = input.u8(), keys = input.u8();
        input.take(2u * stages + 4u * keys); // 0x151E24-0x151E60 reads the selector lists.
    }
    require(selector <= 1 && input.u16() == 0x82 && input.u32() == clip_id
            && input.i16() == (authored_envelope ? authored_envelope->instance_root : -1), "clip identity mismatch");
    const auto size = input.u32();
    require(!authored_envelope || input.cursor == authored_envelope->body_offset, "clip envelope body offset differs");
    require(size <= owner_end - input.cursor, "clip envelope exceeds owner");
    input.end = input.cursor + size;
    PalAsegClip result{};
    result.id = clip_id;
    result.actor_oid = actor_oid;
    result.node_count = node_count;
    result.source_offset = record;
    result.end_offset = input.end;
    std::vector<PalAsegClipOption> options;
    for (auto option = input.i16(); option != -1; option = input.i16()) {
        if (option == 0x71) {
            // EE 0x101D38 reads two tagged floats and an immediate integer for 0x136DB8.
            require(!result.auto_start && input.u16() == 0x0001, "invalid auto-start time tag");
            const auto start = input.f32();
            require(input.u16() == 0x0001, "invalid auto-start rate tag");
            const auto rate = input.f32();
            require(input.u16() == 0x100b, "invalid auto-start flags tag");
            result.auto_start = PalAsegAutoStart{start, rate, input.u32()};
        } else if (option == 0x73) result.playback_multiplier = input.f32();
        else if (option == 0x76) result.binding_priority = std::bit_cast<std::int32_t>(input.u32()); // 0x32E670.
        else if (export_options && (option == 0x74 || option == 0x75 || option == 0x05)) {
            const auto start = input.cursor - 2;
            if (option == 0x74) {
                // EE 0x136998 evaluates c0 + w * (c1 + w * c2) from ASEG+0x70.
                const std::array coefficients{input.f32(), input.f32(), input.f32()};
                options.push_back({start, input.cursor, coefficients});
            } else if (option == 0x75) {
                // The two floats at ASEG+0x80 bound the factor stored at clock+0x4C.
                const std::array bounds{input.f32(), input.f32()};
                options.push_back({start, input.cursor, bounds});
            } else {
                // 0x1003F8 -> 0x13B640 -> 0x24B368 writes to this ASEG's script dictionary.
                require(input.u16() == 0x15, "invalid float property key tag");
                const auto key = input.i16();
                require(input.u16() == 1, "invalid float property value tag");
                const PalAsegFloatProperty property{key, input.f32()};
                options.push_back({start, input.cursor, property});
            }
        } else require(false, "unsupported clip options");
    }
    require(input.u8() == 0, "unsupported clip data gate");
    auto clip = read_payload(input, std::move(result), foreign_targets, authored_envelope != nullptr, verify_targets,
        auxiliary_scalars);
    if (export_options) *export_options = std::move(options);
    return clip;
}

inline PalAsegClip read_pal_aseg(std::span<const std::uint8_t> bytes, std::size_t actor_body, std::uint16_t actor_class,
                                 std::uint32_t actor_oid, std::size_t record, std::uint32_t clip_id,
                                 std::span<const PalAsegTarget> foreign_targets = {},
                                 const PalAsegEnvelope *authored_envelope = nullptr,
                                 PalAsegAuxiliaryScalars auxiliary_scalars = PalAsegAuxiliaryScalars::reject) {
    using namespace pal_aseg_detail;
    require(actor_body >= 13 && actor_body <= bytes.size(), "invalid actor envelope");
    Reader actor{bytes, actor_body - 13, bytes.size()};
    require(actor.u8() == 0 && actor.u16() == actor_class && actor.u32() == actor_oid, "actor identity mismatch");
    (void)actor.u16();
    const auto actor_size = actor.u32();
    require(actor_size >= 2 && actor_size <= bytes.size() - actor_body, "actor envelope exceeds resource");
    const auto node_count = actor.u16();
    require(record >= actor_body, "clip outside actor");
    return read_pal_aseg_record(bytes, actor_body + actor_size, record, clip_id, actor_oid, node_count,
                                foreign_targets, authored_envelope, true, auxiliary_scalars);
}

// Inclusive isolated-clip sampling. Playback wrapping, rate and graph blending
// are separate runtime operations; an exact duration is not implicitly phase zero.
inline std::array<float, 3> sample_pal_aseg_vector(const PalAsegClip &clip, const PalAsegChannel &channel, float tick) {
    using namespace pal_aseg_detail;
    check_time(clip, tick);
    require(channel.vector_kind >= 0 && !channel.vectors.empty(), "channel has no vector");
    if (channel.vector_kind <= 3)
        return channel.vectors.front().value;
    const auto segment = interval(clip, channel.vector_table, tick, channel.vectors.size());
    const auto &a = channel.vectors[segment.left];
    const auto &b = channel.vectors[segment.right];
    std::array<float, 3> value{};
    for (unsigned axis = 0; axis < 3; ++axis)
        value[axis] =
            hermite(a.value[axis], b.value[axis], a.outgoing[axis], b.incoming[axis], segment.u, segment.seconds);
    return value;
}

inline float sample_pal_aseg_scalar(const PalAsegClip &clip, const PalAsegChannel &channel, float tick) {
    using namespace pal_aseg_detail;
    check_time(clip, tick);
    require(channel.scalar_kind >= 0 && !channel.scalars.empty(), "channel has no scalar");
    if (channel.scalar_kind == 0)
        return channel.scalars.front()[0];
    const auto segment = interval(clip, channel.scalar_table, tick, channel.scalars.size());
    const auto &a = channel.scalars[segment.left];
    const auto &b = channel.scalars[segment.right];
    return hermite(a[0], b[0], a[2], b[1], segment.u, segment.seconds);
}

} // namespace sly3::pal
