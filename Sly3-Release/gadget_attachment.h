#pragma once

#include <array>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

struct ACTOR;
struct ALO;
struct SW;
struct SCENE;

namespace sly3
{
struct MODGADGET;
struct MODGADGETATTACHMENT;

std::shared_ptr<const MODGADGETATTACHMENT> ReadGadgetAttachment(const std::filesystem::path& path, int joint,
    const std::array<float, 3>& offset, const std::array<float, 3>& rotation, float scale, std::string& error);
bool CheckGadgetAttachment(const std::filesystem::path& path, std::string& error);
const MODGADGET* PEquippedGadget(ACTOR* actor);

// Draw a rigid attachment beside the player's own geometry for this render, without adding a world actor.
class GadgetAttachmentDrawScope
{
public:
    GadgetAttachmentDrawScope(SCENE& scene, const std::vector<ALO*>& actors, SW* world);
    ~GadgetAttachmentDrawScope();
    GadgetAttachmentDrawScope(const GadgetAttachmentDrawScope&) = delete;
    GadgetAttachmentDrawScope& operator=(const GadgetAttachmentDrawScope&) = delete;

private:
    SCENE& m_scene;
    bool m_appended = false;
};
}
