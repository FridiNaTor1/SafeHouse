// sky.cpp: the sky (cid 0x61: e.g. world 8's three background globs, the clouds and the dome): placed at the camera
// every frame. Ported from the decomp's matching C: 0x1EF850 (vt slot 15), 0x1EF8C8 (vt slot 16).
#include "activate.h"
#include "game/sly3.h"
#include "scene.h"
#include "scenesw.h"
#include "render.h"
#include <cmath>
#include "alo.h"
#include "cm.h"
#include "lo.h"
#include "so.h"
#include "sw.h"
#include "update.h"

// orig: 0x001EF850 (orig3 0x238CA0, Sly 3 slot 17, the flags word at +0x3C / +0x128 bit 3; vt slot 15: the ALO's post-load (0x1F36A8), always active (kind 1), updated every frame (+0x40
// |= 2), not iced (+0x148 bit 35 cleared))
void PostLoadSky(SW* psw, LO* plo)
{
    SetLoSt(psw, plo, 1);  // 0x1A6CA8
    if (plo->iupd >= 0) psw->aupd[static_cast<size_t>(plo->iupd)].grf |= 2;
    else plo->grfUpd |= 2;
    Sort(static_cast<ALO*>(plo)).grf148 &= ~(uint64_t(1) << 35);
}

namespace
{
// orig: 0x001EF8C8 (vt slot 16: the ALO's update (0x1F36E0), then at the camera's position (CM +0x90, 0x2DDFA0 +
// 0x30), keeping its own height unless +0x150, through vt slot 29)
void UpdateSky(LO* plo)
{
    if (PFNUPDATE pfn = PfnUpdateOrig(0x1F36E0)) pfn(plo);
    ALO* palo = static_cast<ALO*>(plo);
    glm::vec3 v = g_cm.pos;
    if (!plo->U32Field(0, 0x150, 0)) v.z = PosAloCenter(palo).z;  // 0x1A62E8
    SetAloPos(palo, v);
}

struct INITSKY
{
    INITSKY() { RegisterLoUpdate(0x1EF8C8, UpdateSky); }
} s_initsky;
// PAL 0x17D868 / USA 0x17D878 (class 0x80, slot 21). The Guru's
// possession glow is a camera-facing mesh. The root stays on his model
// for activation and fades. Place only the drawn groups in each view.
void PlacePossessionGlow(const ALO* palo, SCENEGLOBSET& sgs, const CAMERA& cam)
{
    if (!sgs.pglobset || sgs.amatGlob.empty() || palo->axf.empty()) return;
    const auto& groups = sgs.pglobset->aglob;
    if (sgs.amatGlob.size() != groups.size() || sgs.apxfOwner.size() != groups.size()) return;
    const glm::vec3 forward = cam.Dir();
    const float yaw = glm::radians(cam.yaw);
    const glm::vec3 left = cam.fMat ? cam.mat[1] : glm::vec3(-std::sin(yaw), std::cos(yaw), 0.0f);
    const glm::vec3 up = cam.fMat ? cam.mat[2] : glm::cross(forward, left);
    const float scale = 1.83f * std::tan(0.5f * glm::radians(cam.fovY));
    const glm::mat4 frame(glm::vec4(-forward, 0.0f), glm::vec4(-left * scale, 0.0f),
                          glm::vec4(up * scale, 0.0f), glm::vec4(cam.pos + forward * 750.0f, 1.0f));
    // Rebuild from the authored transforms, never from a previous view.
    const XF* root = palo->axf[0].get();
    const glm::mat4 delta = frame * glm::inverse(root->matWorld);
    for (size_t i = 0; i < groups.size(); ++i)
    {
        const XF* owner = sgs.apxfOwner[i];
        glm::mat4 m = owner && owner != root ? delta * owner->matWorld : frame;
        if (groups[i].fMatrix) m *= groups[i].dmat;
        sgs.amatGlob[i] = m;
    }
    sgs.posBounds = glm::vec3(frame[3]);
    sgs.fBounds = false;
}
}  // namespace

// orig3: 0x238D08 (SKY 0x6E vt slot 21, the draw): for each camera of SW +0x3EB8 the sky's glob set is drawn with the
// object's matrix moved to the camera's position (0x2BA818 SetTranslation), keeping the object's own height unless
// +0x130 (Sly 2's UpdateSky moved the object every frame instead). Natively: the scene entries of the SKY objects are
// moved by the drawn camera's offset after their placement (so --camera-ram's camera and the free camera also get it).
// (PC, the split screen: each view's camera after the first) the skies already placed at one camera moved by d (the
// next camera less the last one; z only for the skies that follow it): PlaceSkiesAtCamera adds the camera's offset from
// the sky's own place, so calling it again per view added the views' offsets up (views 3 / 4 of four lost their sky)
void MoveSkies(SCENE& scene, const std::vector<ALO*>& apalo, const glm::vec3& d, const CAMERA& cam)
{
    for (size_t i = 0; i < scene.aglobset.size() && i < apalo.size(); ++i)
    {
        const ALO* palo = apalo[i];
        if (palo->Cid() == 0x80)
        {
            PlacePossessionGlow(palo, scene.aglobset[i], cam);
            continue;
        }
        if (palo->Cid() != S3CID(0x61) || palo->axf.empty()) continue;
        glm::vec3 e = d;
        if (!palo->U32Field(0, 0x130, 0)) e.z = 0.0f;
        SCENEGLOBSET& sgs = scene.aglobset[i];
        for (glm::mat4& m : sgs.amatGlob) m[3] += glm::vec4(e, 0.0f);
        sgs.posBounds += e;
    }
}

void PlaceSkiesAtCamera(SCENE& scene, const std::vector<ALO*>& apalo, const CAMERA& cam)
{
    for (size_t i = 0; i < scene.aglobset.size() && i < apalo.size(); ++i)
    {
        const ALO* palo = apalo[i];
        if (palo->Cid() == 0x80)
        {
            PlacePossessionGlow(palo, scene.aglobset[i], cam);
            continue;
        }
        if (palo->Cid() != S3CID(0x61) || palo->axf.empty()) continue;
        const glm::vec3 pos(palo->axf[0]->matWorld[3]);
        glm::vec3 d = cam.pos - pos;
        if (!palo->U32Field(0, 0x130, 0)) d.z = 0.0f;
        SCENEGLOBSET& sgs = scene.aglobset[i];
        for (glm::mat4& m : sgs.amatGlob) m[3] += glm::vec4(d, 0.0f);
        sgs.posBounds += d;
        // The camera-relative dome can cover the horizon beyond its authored world-space sphere.
        sgs.fBounds = false;
    }
}
