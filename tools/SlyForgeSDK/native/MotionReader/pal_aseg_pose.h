#pragma once

#include "pal_angle_axis.h"
#include "pal_aseg_tracks.h"
#include "pal_class_2f_nodes.h"

namespace sly3::pal {

namespace pal_aseg_pose_detail {
using Vec = std::array<float, 3>;
inline float dot(const Vec &a, const Vec &b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
inline Vec sub(const Vec &a, const Vec &b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
inline Vec cross(const Vec &a, const Vec &b) {
    return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
}
inline float length(const Vec &a) { return std::sqrt(dot(a, a)); }
inline Vec unit(Vec a) {
    const float norm = length(a);
    pal_aseg_detail::require(std::isfinite(norm) && norm > 1e-8f, "singular IK direction");
    for (float &v : a)
        v /= norm;
    return a;
}
inline NodeAffineTransform rotation(float x, float y, float z, float w) {
    return {{{{1 - 2 * (y * y + z * z), 2 * (x * y + z * w), 2 * (x * z - y * w)},
              {2 * (x * y - z * w), 1 - 2 * (x * x + z * z), 2 * (y * z + x * w)},
              {2 * (x * z + y * w), 2 * (y * z - x * w), 1 - 2 * (x * x + y * y)},
              {0, 0, 0}}}};
}
inline NodeAffineTransform axis_rotation(float angle, const Vec &axis) {
    const float sine = std::sin(angle * .5f);
    return rotation(axis[0] * sine, axis[1] * sine, axis[2] * sine, std::cos(angle * .5f));
}
inline std::pair<float, Vec> angle_axis(const Vec &from, const Vec &to) { return pal_angle_axis(from, to); }
inline Vec point(const NodeAffineTransform &matrix, const Vec &value) {
    Vec result{};
    for (unsigned axis = 0; axis < 3; ++axis)
        result[axis] = matrix.rows[0][axis] * value[0] + matrix.rows[1][axis] * value[1] +
                       matrix.rows[2][axis] * value[2] + matrix.rows[3][axis];
    return result;
}
inline Vec point_in_parent(const std::vector<NodeAffineTransform> &locals, const std::vector<int> &parents, int node,
                           int parent, Vec value) {
    std::size_t traversed = 0;
    while (node != parent) {
        pal_aseg_detail::require(node >= 0 && static_cast<std::size_t>(node) < locals.size() &&
                                     traversed++ < locals.size(),
                                 "IK attachment is not an ancestor");
        value = point(locals[node], value);
        node = parents[node];
    }
    return value;
}
// Retain precision until the rest cache is built: Bentley's authored arms are
// almost collinear, so rounding every composed point destroys the bend plane.
// This matches the source-coordinate export oracle, not an EE rounding model.
inline std::array<double, 3> rest_point_in_parent(const std::vector<NodeAffineTransform> &locals,
                                                  const std::vector<int> &parents, int node, int parent,
                                                  std::array<double, 3> value) {
    std::size_t traversed = 0;
    while (node != parent) {
        pal_aseg_detail::require(node >= 0 && static_cast<std::size_t>(node) < locals.size() &&
                                     traversed++ < locals.size(),
                                 "IK rest attachment is not an ancestor");
        const auto &rows = locals[node].rows;
        std::array<double, 3> next{};
        for (unsigned axis = 0; axis < 3; ++axis)
            next[axis] = rows[0][axis] * value[0] + rows[1][axis] * value[1] + rows[2][axis] * value[2] + rows[3][axis];
        value = next;
        node = parents[node];
    }
    return value;
}
inline Vec target_in_parent(const std::vector<NodeAffineTransform> &locals, const std::vector<int> &parents, int target,
                            int parent, const Vec &value) {
    const auto world_point = point_in_parent(locals, parents, target, -1, value);
    if (parent < 0)
        return world_point;
    auto world = locals[parent];
    while (parents[parent] >= 0) {
        parent = parents[parent];
        world = compose_node_affine(locals[parent], world);
    }
    const float determinant = dot(world.rows[0], cross(world.rows[1], world.rows[2]));
    pal_aseg_detail::require(std::isfinite(determinant) && std::abs(determinant) > 1e-8f, "singular IK parent");
    return point(invert_node_affine(world), world_point);
}
inline NodeAffineTransform vector_pose(NodeAffineTransform rest, int kind, const Vec &value) {
    if (kind == 1)
        rest.rows[3] = value;
    else if (kind == 12)
        for (unsigned axis = 0; axis < 3; ++axis)
            rest.rows[axis][axis] = value[axis];
    else if (kind == 6) {
        const float sx = std::sin(value[0] * .5f), sy = std::sin(value[1] * .5f), sz = std::sin(value[2] * .5f);
        const float cx = std::cos(value[0] * .5f), cy = std::cos(value[1] * .5f), cz = std::cos(value[2] * .5f);
        auto basis = rotation(sx * cy * cz - cx * sy * sz, cx * sy * cz + sx * cy * sz, cx * cy * sz - sx * sy * cz,
                              cx * cy * cz + sx * sy * sz);
        basis.rows[3] = rest.rows[3];
        rest = basis;
    } else
        pal_aseg_detail::require(false, "unsupported animated transform node kind");
    return rest;
}
} // namespace pal_aseg_pose_detail

struct PalAsegIk {
    int first{}, second{}, tip{}, target{}, parent{};
    std::array<float, 3> tip_offset{}, target_offset{}, first_point{}, bend_axis{};
    float length_a{}, length_b{}, rest_angle{};
};
struct PalAsegRig {
    Class2fNodes source;
    std::vector<NodeAffineTransform> rest;
    std::vector<int> parents;
    std::vector<PalAsegIk> controllers;
};

namespace pal_aseg_pose_detail {

inline void solve_ik(const PalAsegRig& rig, const PalAsegIk& controller,
                     std::vector<NodeAffineTransform>& locals, const Vec& goal, float twist_angle) {
    const auto target = sub(goal, controller.first_point);
    const float distance = length(target);
    const float a = controller.length_a, b = controller.length_b;
    const float cosine = (distance * distance - a * a - b * b) / (2.f * a * b);
    // 0x1A62C8–0x1A63F4 rotates the saved second-joint basis.
    const auto bend = axis_rotation(pal_ik_acos(std::clamp(cosine, -1.f, 1.f)) - controller.rest_angle,
                                   controller.bend_axis);
    const auto second_translation = locals[controller.second].rows[3];
    locals[controller.second] = compose_node_affine(bend, rig.rest[controller.second]);
    locals[controller.second].rows[3] = second_translation;
    // 0x1A63F8 restores the first basis before following the tip's local chain.
    const auto first_translation = locals[controller.first].rows[3];
    locals[controller.first] = rig.rest[controller.first];
    locals[controller.first].rows[3] = first_translation;
    const auto tip = point_in_parent(locals, rig.parents, controller.tip, controller.parent, controller.tip_offset);
    const auto [angle, axis] = angle_axis(sub(tip, controller.first_point), target);
    // 0x1A63F8–0x1A65B4 aims the chain, then twists around the goal.
    const auto aim = axis_rotation(angle, axis);
    const auto twist = axis_rotation(twist_angle, unit(target));
    locals[controller.first] = compose_node_affine(compose_node_affine(twist, aim), rig.rest[controller.first]);
    locals[controller.first].rows[3] = first_translation;
}

} // namespace pal_aseg_pose_detail

// The original node loader is shared with static meshes. Scalar IK records
// follow it: 0x1A6148 caches rest lengths and the local bend axis.
enum class PalAsegIkTopology { direct_joints, catalog_ancestor_chain };

inline PalAsegRig read_pal_aseg_rig(std::span<const std::uint8_t> body,
                                    PalAsegIkTopology topology = PalAsegIkTopology::direct_joints) {
    using namespace pal_aseg_pose_detail;
    PalAsegRig rig;
    rig.source = read_class_2f_nodes(body);
    const auto transforms = compose_class_2f_node_transforms(rig.source);
    for (std::size_t index = 0; index < rig.source.nodes.size(); ++index) {
        const auto reference = decode_node_reference(rig.source.nodes[index].link);
        pal_aseg_detail::require(reference.source == NodeReferenceSource::none ||
                                     (reference.source == NodeReferenceSource::object && reference.index >= 0 &&
                                      static_cast<std::size_t>(reference.index) < index),
                                 "pose rig requires earlier local parents");
        rig.parents.push_back(reference.source == NodeReferenceSource::none ? -1 : reference.index);
        rig.rest.push_back(transforms[index].local);
    }
    pal_aseg_detail::Reader input{body, rig.source.end_offset, body.size()};
    const auto count = input.u8();
    for (unsigned i = 0; i < count; ++i) {
        PalAsegIk controller;
        controller.first = input.i16();
        controller.second = input.i16();
        controller.tip = input.i16();
        for (float &axis : controller.tip_offset)
            axis = input.f32();
        controller.target = input.i16();
        for (float &axis : controller.target_offset)
            axis = input.f32();
        for (int node : {controller.first, controller.second, controller.tip, controller.target})
            pal_aseg_detail::require(node >= 0 && static_cast<std::size_t>(node) < rig.rest.size(),
                                     "IK node exceeds rig");
        controller.parent = rig.parents[controller.first];
        const bool direct = rig.parents[controller.second] == controller.first;
        pal_aseg_detail::require(controller.target < controller.first && controller.second != controller.first &&
                                     (direct || topology == PalAsegIkTopology::catalog_ancestor_chain),
                                 "unsupported IK controller topology");
        if (!direct)
            (void)point_in_parent(rig.rest, rig.parents, controller.second, controller.first, {});
        (void)point_in_parent(rig.rest, rig.parents, controller.tip, controller.second, controller.tip_offset);
        const auto first = rest_point_in_parent(rig.rest, rig.parents, controller.first, controller.parent, {});
        const auto second = rest_point_in_parent(rig.rest, rig.parents, controller.second, controller.parent, {});
        const auto tip =
            rest_point_in_parent(rig.rest, rig.parents, controller.tip, controller.parent,
                                 {controller.tip_offset[0], controller.tip_offset[1], controller.tip_offset[2]});
        std::array<double, 3> upper{}, lower{};
        for (unsigned n = 0; n < 3; ++n) {
            upper[n] = second[n] - first[n];
            lower[n] = tip[n] - second[n];
            controller.first_point[n] = static_cast<float>(first[n]);
        }
        const double a = std::hypot(upper[0], upper[1], upper[2]), b = std::hypot(lower[0], lower[1], lower[2]);
        std::array<double, 3> axis{upper[1] * lower[2] - upper[2] * lower[1], upper[2] * lower[0] - upper[0] * lower[2],
                                   upper[0] * lower[1] - upper[1] * lower[0]};
        const double axis_length = std::hypot(axis[0], axis[1], axis[2]);
        pal_aseg_detail::require(a > 0 && b > 0, "zero rest IK bone length");
        if (axis_length > std::bit_cast<float>(0x322bcc77u)) {
            for (double &component : axis)
                component /= axis_length;
        } else {
            const auto fallback =
                pal_angle_axis(
                    {static_cast<float>(upper[0]), static_cast<float>(upper[1]), static_cast<float>(upper[2])},
                    {static_cast<float>(lower[0]), static_cast<float>(lower[1]), static_cast<float>(lower[2])})
                    .second;
            for (unsigned n = 0; n < 3; ++n)
                axis[n] = fallback[n];
        }
        controller.length_a = static_cast<float>(a);
        controller.length_b = static_cast<float>(b);
        controller.rest_angle = static_cast<float>(std::acos(
            std::clamp((upper[0] * lower[0] + upper[1] * lower[1] + upper[2] * lower[2]) / (a * b), -1., 1.)));
        if (direct) {
            for (unsigned n = 0; n < 3; ++n) {
                const auto &row = rig.rest[controller.first].rows[n];
                controller.bend_axis[n] = static_cast<float>(axis[0] * row[0] + axis[1] * row[1] + axis[2] * row[2]);
            }
        } else {
            // 0x1A6268-0x1A6274 passes both joint parents to 0x28F030.
            // Transform the rest axis from the first parent's coordinates into
            // the second parent's coordinates (direction, w=0; full inverse).
            int parent = rig.parents[controller.second];
            auto basis = rig.rest[parent];
            while (parent != controller.first) {
                parent = rig.parents[parent];
                basis = compose_node_affine(rig.rest[parent], basis);
            }
            const float det = pal_aseg_pose_detail::dot(basis.rows[0],
                pal_aseg_pose_detail::cross(basis.rows[1], basis.rows[2]));
            pal_aseg_detail::require(std::isfinite(det) && std::abs(det) > 1e-8f, "singular IK intermediate parent");
            const auto inverse = invert_node_affine(basis);
            for (unsigned n = 0; n < 3; ++n)
                controller.bend_axis[n] = static_cast<float>(axis[0] * inverse.rows[0][n] +
                    axis[1] * inverse.rows[1][n] + axis[2] * inverse.rows[2][n]);
        }
        rig.controllers.push_back(controller);
    }
    std::sort(rig.controllers.begin(), rig.controllers.end(),
              [](const auto &a, const auto &b) { return a.first < b.first; });
    for (std::size_t i = 1; i < rig.controllers.size(); ++i)
        pal_aseg_detail::require(rig.controllers[i - 1].first != rig.controllers[i].first, "duplicate IK first joint");
    return rig;
}

// One normally bound clip. Root motion remains with the physics owner through
// its original disabled-channel flags. Graph clocks and blending are separate.
inline std::vector<NodeAffineTransform> sample_pal_aseg_pose(const PalAsegRig &rig, const PalAsegClip &clip,
                                                             float tick) {
    using namespace pal_aseg_pose_detail;
    pal_aseg_detail::check_time(clip, tick);
    pal_aseg_detail::require(clip.node_count == rig.rest.size(), "clip and pose rig node counts differ");
    auto locals = rig.rest;
    std::vector<const PalAsegChannel *> scalars(rig.rest.size(), nullptr);
    for (const auto &channel : clip.channels) {
        if (channel.flags)
            continue;
        pal_aseg_detail::require(channel.node < locals.size(), "pose channel exceeds rig");
        if (channel.vector_kind >= 0)
            locals[channel.node] = vector_pose(rig.rest[channel.node], rig.source.nodes[channel.node].kind,
                                               sample_pal_aseg_vector(clip, channel, tick));
        if (channel.scalar_kind >= 0) {
            pal_aseg_detail::require(!scalars[channel.node], "duplicate scalar pose binding");
            scalars[channel.node] = &channel;
        }
    }
    // 0x28D198 updates joints in node order; target nodes precede each pair.
    for (const auto &controller : rig.controllers) {
        const auto *channel = scalars[controller.first];
        if (!channel)
            continue;
        scalars[controller.first] = nullptr;
        const auto goal =
            target_in_parent(locals, rig.parents, controller.target, controller.parent, controller.target_offset);
        solve_ik(rig, controller, locals, goal, sample_pal_aseg_scalar(clip, *channel, tick));
    }
    for (const auto *channel : scalars)
        pal_aseg_detail::require(!channel, "scalar channel has no supported IK controller");
    return locals;
}

} // namespace sly3::pal
