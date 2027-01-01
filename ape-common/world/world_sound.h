#pragma once
// The level's positional sound volumes on the shared ape::audio SoundMgr (the same mechanism the Hackpack's
// BentleyWorld runs on its own SoundMgr wrapper, notes/AUDIO.md "Ambient triggers"):
//   the ambient trigger (Entities.xmb <h_e65ddb0f Bank sound objPrefix>, C8dd910): while the listener is inside the
//     trigger's box grown by the sound's SPMD fade distances the loop plays at the box's point nearest the listener at
//     1 - fade^curve, and is killed when the listener leaves;
//   the sound zone trigger (<h_184a4683 SoundZone MixState h_48ad591b objPrefix>, Sly 4 FUN_00212dc8 / Cb19de8): the
//     zone (reverb row of SoundZones.xmb) while the listener is inside, its MixState active with it.
// The host gives the trigger bodies (the level's Havok triggers named objPrefix*) and the listener each frame.
#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace world {

class SoundVolumes {
public:
    struct Box {
        std::string name;
        std::array<float, 4> rot{0, 0, 0, 1};   // the body's rotation (x y z w) and position; lo / hi in its space
        std::array<float, 3> pos{}, lo{}, hi{};
    };
    struct Def {
        std::string prefix, sound, zone, mixState;
        float mixFade = 0.5f;
    };
    // the definitions (an entity document's ambient / sound zone defs)
    void AddDef(const Def& d) { m_defs.push_back(d); }
    const std::vector<Def>& Defs() const { return m_defs; }
    // a trigger body: kept when its name starts with a definition's objPrefix
    bool AddBox(const Box& b);
    void Update(const std::array<float, 3>& listener);
    void Stop();   // every loop killed, the zone / mix states left (level unload)
    void Clear() { Stop(), m_defs.clear(), m_boxes.clear(); }
    size_t Count() const { return m_boxes.size(); }

private:
    struct Live {
        Box box;
        const Def* def = nullptr;
        size_t defIndex = 0;
        bool active = false, settings = false;
        uint32_t handle = 0;
        float ext[6]{}, curve = 1;
    };
    std::vector<Def> m_defs;
    std::vector<Live> m_boxes;
    std::vector<size_t> m_zoneStack;   // the zone triggers the listener is in (the latest wins)
};

}  // namespace world
