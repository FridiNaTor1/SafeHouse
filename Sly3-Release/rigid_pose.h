#pragma once

#ifdef SLY_RUNTIME_BEHAVIOR
#include "runtime/behavior_bridge.h"

#include <cstddef>
#include <memory>
#include <span>
#include <string>
#include <vector>

struct SCENEGLOBSET;

namespace sly3
{
struct MODGADGETATTACHMENT;
struct MODRIGIDMODEL;

// Immutable per-model mapping. No guest pointers or GPU resource ownership.
struct RigidPose
{
    struct Group { unsigned node; std::vector<std::size_t> batches; };
    std::vector<Group> groups;

    RigidPose(const MODRIGIDMODEL& model, std::span<const unsigned> nodes);
    void Apply(SCENEGLOBSET& draw, const std::string& key, const slyforge::behavior::PoseResult& pose) const;
};

std::shared_ptr<const RigidPose> BindGadgetPose(const MODGADGETATTACHMENT& attachment,
                                               const slyforge::behavior::PartLayout& layout);
}
#endif
