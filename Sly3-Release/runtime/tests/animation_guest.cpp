#include <sly/animation.h>

int probe(sly_handle_t asset, sly_handle_t entity, sly_handle_t binding, sly_handle_t instance) {
    using namespace sly::animation;
    Page page{};
    Pose pose{};
    Handle joint{};
    sly::command::Ticket ticket{};
    return listClips(asset,0,page) + getJoint(binding,"tip",joint) + getPose(joint,pose)
        + bindRig(entity,asset,ticket) + play(entity,page.clips[0].handle,.25f,ticket)
        + setState(entity,"drop",ticket) + stop(instance,.1f,ticket);
}
