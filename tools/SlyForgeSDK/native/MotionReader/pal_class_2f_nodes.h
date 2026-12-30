#pragma once

#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <span>
#include <stdexcept>
#include <variant>
#include <vector>

namespace sly3::pal {

enum class NodeReferenceSource : std::uint8_t {
    object,
    parent,
    base_stack,
    none
};

struct NodeReference {
    NodeReferenceSource source;
    std::int32_t index;
};

// 0x28C8F0 dispatches on bits 12–13. Only the parent case strips
// bits 12–15 before indexing the selected object's node array.
inline NodeReference decode_node_reference(std::int16_t link) {
    switch (static_cast<std::uint16_t>(link) & 0x3000u) {
    case 0x0000:
        return {NodeReferenceSource::object, link};
    case 0x1000:
        return {NodeReferenceSource::parent, link & ~0xf000};
    case 0x2000:
        return {NodeReferenceSource::base_stack, -1};
    default:
        return {NodeReferenceSource::none, -1};
    }
}

struct NodeAffineTransform {
    // Three basis vectors followed by translation. The PAL loader adds w = 0,0,0,1.
    using Rows = std::array<std::array<float, 3>, 4>;
    Rows rows;
};

// 0x28EE78 calls VU0 entry 0x0C. Its four column operations are
// at byte offsets 0x60-0xD8 of the MPG upload at .vutext + 0x10.
// Basis vectors use homogeneous w=0, translation uses w=1.
inline NodeAffineTransform compose_node_affine(
    const NodeAffineTransform& parent, const NodeAffineTransform& local) {
    NodeAffineTransform result{};
    for (std::size_t column = 0; column < 4; ++column) {
        for (std::size_t component = 0; component < 3; ++component) {
            float value = parent.rows[0][component] * local.rows[column][0];
            value += parent.rows[1][component] * local.rows[column][1];
            value += parent.rows[2][component] * local.rows[column][2];
            if (column == 3) {
                value += parent.rows[3][component];
            }
            result.rows[column][component] = value;
        }
    }
    return result;
}

// Affine inverse from 0x11D768. The three cross products form the
// cofactor rows, which are stored as columns after transposition.
inline NodeAffineTransform invert_node_affine(const NodeAffineTransform& transform) {
    const auto cross = [](const auto& a, const auto& b) {
        return std::array<float, 3>{a[1] * b[2] - a[2] * b[1],
                                    a[2] * b[0] - a[0] * b[2],
                                    a[0] * b[1] - a[1] * b[0]};
    };
    const auto& columns = transform.rows;
    const std::array cofactors{cross(columns[1], columns[2]),
                               cross(columns[2], columns[0]),
                               cross(columns[0], columns[1])};
    float determinant = columns[0][0] * cofactors[0][0];
    determinant += columns[0][1] * cofactors[0][1];
    determinant += columns[0][2] * cofactors[0][2];
    const float reciprocal = 1.0f / determinant;
    NodeAffineTransform inverse{};
    for (std::size_t component = 0; component < 3; ++component) {
        for (std::size_t column = 0; column < 3; ++column) {
            inverse.rows[column][component] = cofactors[component][column] * reciprocal;
        }
        float translation = inverse.rows[0][component] * -columns[3][0];
        translation += inverse.rows[1][component] * -columns[3][1];
        translation += inverse.rows[2][component] * -columns[3][2];
        inverse.rows[3][component] = translation;
    }
    return inverse;
}

// Matrix calculation at 0x23D77C–0x23D898. The attached node is at
// object +0x48, the reference node at +0x50 and its attachment's parent
// at node +0xA0. The caller applies revisions and dependent updates.
inline NodeAffineTransform solve_class_2f_translation(
    const NodeAffineTransform& attachment_world,
    const NodeAffineTransform& reference_world,
    const NodeAffineTransform* attachment_parent_world,
    const std::array<float, 3>& requested_translation) {
    auto requested_world = reference_world;
    requested_world.rows[3] = requested_translation;
    const auto reference_relative = compose_node_affine(
        invert_node_affine(attachment_world), reference_world);
    const NodeAffineTransform identity{{{{1, 0, 0}, {0, 1, 0}, {0, 0, 1}, {0, 0, 0}}}};
    const auto requested_parent_space = compose_node_affine(
        invert_node_affine(attachment_parent_world ? *attachment_parent_world : identity),
        requested_world);
    return compose_node_affine(requested_parent_space, invert_node_affine(reference_relative));
}

struct NodeTranslationReference {
    // Kinds 8 and 14 initialize identity, then negate the referenced translation.
    std::int16_t link;
};

// 0x28CCF8–0x28CD68 builds a local identity transform with the
// negated local translation of the referenced node (kinds 8 and 14).
inline NodeAffineTransform make_inverse_translation_node(const NodeAffineTransform& referenced) {
    return {{{{1, 0, 0}, {0, 1, 0}, {0, 0, 1},
              {-referenced.rows[3][0], -referenced.rows[3][1], -referenced.rows[3][2]}}}};
}

struct Class2fNode {
    std::int16_t link;
    std::int16_t kind;
    std::uint32_t key;
    std::uint8_t flags;
    std::size_t modifiers_offset;
    std::size_t modifiers_size;
    std::variant<NodeAffineTransform, NodeTranslationReference> transform;
};

struct Class2fNodes {
    std::vector<Class2fNode> nodes;
    std::size_t end_offset;
};

struct ResolvedNodeTransform {
    NodeAffineTransform local;
    NodeAffineTransform world;
};

// First-pass composition at 0x28EE08–0x28EEE8. External parent and
// base-stack transforms must be supplied by the object loader.
inline std::vector<ResolvedNodeTransform> compose_class_2f_node_transforms(
    const Class2fNodes& source,
    std::span<const ResolvedNodeTransform> parent_nodes = {},
    const ResolvedNodeTransform* base_node = nullptr) {
    std::vector<ResolvedNodeTransform> result;
    result.reserve(source.nodes.size());
    const auto resolve = [&](std::int16_t link) -> const ResolvedNodeTransform* {
        const auto ref = decode_node_reference(link);
        if (ref.source == NodeReferenceSource::none) {
            return nullptr;
        }
        if (ref.source == NodeReferenceSource::base_stack) {
            if (base_node) {
                return base_node;
            }
        } else {
            const auto nodes = ref.source == NodeReferenceSource::object
                ? std::span<const ResolvedNodeTransform>{result} : parent_nodes;
            if (ref.index >= 0 && static_cast<std::size_t>(ref.index) < nodes.size()) {
                return &nodes[ref.index];
            }
        }
        throw std::runtime_error("Unresolved PAL transform node link");
    };
    for (const auto& node : source.nodes) {
        const auto* parent = resolve(node.link);
        NodeAffineTransform local{};
        if (const auto* affine = std::get_if<NodeAffineTransform>(&node.transform)) {
            local = *affine;
        } else {
            const auto* reference = resolve(std::get<NodeTranslationReference>(node.transform).link);
            if (!reference) {
                throw std::runtime_error("Missing PAL translation reference");
            }
            local = make_inverse_translation_node(reference->local);
        }
        result.push_back({local, parent ? compose_node_affine(parent->world, local) : local});
    }
    return result;
}

// The first operation of the class 0x2F loader (0x23C720) calls 0x28C9D8.
// Offsets are relative to the start of the isolated object body.
inline Class2fNodes read_class_2f_nodes(std::span<const std::uint8_t> body) {
    std::size_t cursor = 0;
    const auto take = [&](std::size_t count) {
        if (count > body.size() - cursor) {
            throw std::runtime_error("Truncated PAL class 0x2F node section");
        }
        const auto bytes = body.subspan(cursor, count);
        cursor += count;
        return bytes;
    };
    const auto read_i16 = [&]() {
        const auto bytes = take(2);
        const auto bits = static_cast<std::uint16_t>(bytes[0] | (bytes[1] << 8));
        return std::bit_cast<std::int16_t>(bits);
    };
    const auto read_u32 = [&]() {
        const auto bytes = take(4);
        return std::uint32_t{bytes[0]} | (std::uint32_t{bytes[1]} << 8) |
            (std::uint32_t{bytes[2]} << 16) | (std::uint32_t{bytes[3]} << 24);
    };

    const auto count = read_i16();
    if (count < 0 || static_cast<std::size_t>(count) > (body.size() - cursor) / 11) {
        throw std::runtime_error("Invalid PAL class 0x2F node count");
    }
    Class2fNodes result{};
    result.nodes.reserve(static_cast<std::size_t>(count));
    for (int i = 0; i < count; ++i) {
        Class2fNode node{};
        node.link = read_i16();
        node.kind = read_i16();
        node.key = read_u32();
        node.flags = take(1)[0];

        node.modifiers_offset = cursor;
        if (node.flags & 0x01) {
            take(4);
        } else if (node.flags & 0x02) {
            take(8);
        }
        if (node.flags & 0x04) {
            take(1);
        }
        if (node.flags & 0x08) {
            take(51);
        }
        if (node.flags & 0x10) {
            take(9);
        }
        if (node.flags & 0x20) {
            take(12);
        }
        node.modifiers_size = cursor - node.modifiers_offset;

        // Jump table at 0x32A5F0. All other kinds read the serialized affine rows.
        // Read raw rows before the original loader's kind-specific postprocessing.
        if (node.kind == 8 || node.kind == 14) {
            node.transform = NodeTranslationReference{read_i16()};
        } else {
            NodeAffineTransform affine{};
            for (auto& row : affine.rows) {
                for (auto& component : row) {
                    component = std::bit_cast<float>(read_u32());
                }
            }
            node.transform = affine;
        }
        result.nodes.push_back(node);
    }
    result.end_offset = cursor;
    return result;
}

struct Class2fShapeRenderEntry {
    std::uint16_t class_id;
    std::array<std::uint8_t, 36> payload;
};

struct Class2fShapePrefix {
    std::array<std::int16_t, 3> node_links;
    std::uint32_t object_word;
    std::int8_t mode;
    std::array<float, 3> center;
    float radius;
    std::int16_t shape_count;
    std::size_t shape_offset;
    std::vector<Class2fShapeRenderEntry> render_entries;
    std::vector<std::uint32_t> render_keys;
    std::array<std::span<const std::uint8_t>, 3> auxiliary_node_lists;
};

// node_end is the endpoint of read_class_2f_nodes, not the end of 0x28C9D8.
inline Class2fShapePrefix read_class_2f_shape_prefix(
    std::span<const std::uint8_t> body, std::size_t node_end) {
    if (node_end > body.size()) {
        throw std::runtime_error("Truncated PAL class 0x2F shape prefix");
    }
    auto offset = node_end;
    const auto take = [&](std::size_t length) {
        if (length > body.size() - offset) {
            throw std::runtime_error("Truncated PAL class 0x2F auxiliary node lists");
        }
        const auto bytes = body.subspan(offset, length);
        offset += length;
        return bytes;
    };
    const auto read_count = [&]() {
        const auto count = take(1)[0];
        if (count > 127) {
            throw std::runtime_error("Invalid PAL signed auxiliary node count");
        }
        return count;
    };
    // 0x1A5FB0 reads four signed links and two float triples per entry.
    const auto first = take(std::size_t{take(1)[0]} * 32);
    // 0x1827F8 reads two signed links and two signed bytes per entry.
    const auto second = take(std::size_t{read_count()} * 6);
    // 0x26F598 reads a byte, four floats, two float triples and a link list.
    const auto third_count = read_count();
    const auto third_offset = offset;
    for (unsigned index = 0; index < third_count; ++index) {
        take(41);
        take(std::size_t{read_count()} * 2);
    }
    const auto third = body.subspan(third_offset, offset - third_offset);
    const auto bytes = body.subspan(offset);
    if (bytes.size() < 31) {
        throw std::runtime_error("Truncated PAL class 0x2F shape prefix");
    }
    const auto read_i16 = [&](std::size_t offset) {
        const auto bits = static_cast<std::uint16_t>(bytes[offset] | (bytes[offset + 1] << 8));
        return std::bit_cast<std::int16_t>(bits);
    };
    const auto read_u32 = [&](std::size_t offset) {
        return std::uint32_t{bytes[offset]} | (std::uint32_t{bytes[offset + 1]} << 8) |
            (std::uint32_t{bytes[offset + 2]} << 16) | (std::uint32_t{bytes[offset + 3]} << 24);
    };
    const auto read_float = [&](std::size_t offset) {
        return std::bit_cast<float>(read_u32(offset));
    };

    // The final three links at 0x28CEB4 precede a word at 0x23C754.
    // 0x18D138 reads the mode, four floats and the counts before its shape loop.
    // 0x18D1A8 reads a signed count of 0x237518 render records.
    // 0x18D210 then reads an unsigned count of 32-bit keys.
    std::size_t cursor = 27;
    const auto require = [&](std::size_t length) {
        if (length > bytes.size() - cursor) {
            throw std::runtime_error("Truncated PAL class 0x2F pre-shape list");
        }
    };
    std::vector<Class2fShapeRenderEntry> render_entries;
    const auto entry_count = std::bit_cast<std::int8_t>(bytes[cursor++]);
    for (int index = 0; index < entry_count; ++index) {
        require(38);
        const auto class_id = read_i16(cursor);
        // The class-181 constructor at 0x113A60 uses the same 36-byte
        // payload read by 0x237578, as verified in p_ext/307 and m_ext/391.
        if (class_id < 175 || class_id > 181) {
            throw std::runtime_error("Unsupported PAL class 0x2F pre-shape render class");
        }
        Class2fShapeRenderEntry entry{static_cast<std::uint16_t>(class_id), {}};
        cursor += 2;
        for (auto& byte : entry.payload) {
            byte = bytes[cursor++];
        }
        render_entries.push_back(entry);
    }
    require(1);
    const auto key_count = bytes[cursor++];
    require(std::size_t{key_count} * 4 + 2);
    std::vector<std::uint32_t> render_keys;
    render_keys.reserve(key_count);
    for (unsigned index = 0; index < key_count; ++index) {
        render_keys.push_back(read_u32(cursor));
        cursor += 4;
    }
    const auto shape_count = read_i16(cursor);
    if (shape_count < 0) {
        throw std::runtime_error("Invalid PAL class 0x2F shape count");
    }
    return {{read_i16(0), read_i16(2), read_i16(4)}, read_u32(6),
        std::bit_cast<std::int8_t>(bytes[10]),
        {read_float(11), read_float(15), read_float(19)}, read_float(23),
        shape_count, offset + cursor + 2, std::move(render_entries), std::move(render_keys),
        {first, second, third}};
}

} // namespace sly3::pal
