#pragma once

#ifdef SLY_RUNTIME_BEHAVIOR
#include "../tools/SlyForgeSDK/guest/include/sly/object.h"

#include <filesystem>
#include <glm/vec3.hpp>
#include <memory>
#include <string>
#include <vector>

struct ALO;
struct CAMERA;
struct SCENE;
struct SW;
namespace sly3 { struct MODRIGIDMODEL; struct RigidPose; }

namespace slyforge {
// Set only by the explicit test command line. Zero preserves the normal
// vehicle path. The manifest and the guest must independently opt in.
inline unsigned requestedObjectMode{};
// A road preview keeps the existing vehicle registration and driver.
// Only the free air and water modes request the ObjectControl ABI.
inline bool requestedGroundPreview{};
inline bool privateObjectRequested() { return requestedObjectMode || requestedGroundPreview; }
// A local session file, never a package path or a guest-controlled resource.
inline std::filesystem::path requestedObjectPreview;
std::shared_ptr<sly3::MODRIGIDMODEL> readLocalObjectPreview();
struct TestDeck;
struct DeckDrawing;

struct TestObject {
    static std::shared_ptr<TestObject> load(const std::filesystem::path&, const std::string&,
                                            const behavior::PartLayout*, unsigned serial, bool enableDeck = false);
    bool sample(bool available);
    void advance(const behavior::DeckResult&, float seconds, unsigned long long tick);
    void camera(CAMERA&) const;
    void drawHint() const;

    std::shared_ptr<sly3::MODRIGIDMODEL> model;
    std::shared_ptr<const sly3::RigidPose> layout;
    std::shared_ptr<TestDeck> deck;
    std::string key;
    unsigned serial{};
    behavior::ObjectFrame frame{};
    bool paused{}, ready{};
    glm::vec3 center{}, halfSize{};
    float waterline{}, wakeSpeed{}, wakeHeading{};
};

TestObject* currentTestObject(SW* world);

class TestObjectDrawScope {
    SCENE& scene;
    std::unique_ptr<DeckDrawing> player;
    bool appended{};
public:
    TestObjectDrawScope(SCENE&, SW*, const std::vector<ALO*>&);
    ~TestObjectDrawScope();
    TestObjectDrawScope(const TestObjectDrawScope&) = delete;
    TestObjectDrawScope& operator=(const TestObjectDrawScope&) = delete;
};
}
#endif
