#pragma once
// GT cockpit bindings. To update after a model edit, generate the
// Studio model header named body. gt_cockpit.h uses it automatically.
namespace model_body {
struct Pivot { float x, y, z; };
struct Binding { unsigned index; Pivot model_pivot; };
inline constexpr Binding node_gt_steering{0u, {-0.3300000f, 1.0549999f, 0.3150000f}};
inline constexpr Binding node_gt_speed_needle{1u, {-0.3880000f, 1.1230000f, 0.5050000f}};
inline constexpr Binding node_gt_rpm_needle{2u, {-0.2720000f, 1.1230000f, 0.5050000f}};
inline constexpr Binding node_gt_accelerator{3u, {-0.2320000f, 0.7700000f, 0.4150000f}};
inline constexpr Binding node_gt_brake{4u, {-0.4140000f, 0.7700000f, 0.4150000f}};
inline constexpr Binding node_gt_selector{5u, {0.0000000f, 0.6650000f, -0.1050000f}};
}
