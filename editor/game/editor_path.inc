// The map editor (editor_impl.h, shared: editor/game/editor_path.inc): curves of the PATH family (cids 0x0A..0x0E: paths for AI / lasers / emitters / camera
// zones, pipes and ladders, ledges, rails, nav polygons; ropes are paths with rope options). Points are stored in the
// path's own space (its LOX matrix under its transform reference). Edits patch the points (and cubic tangents) in the
// part, move the live LOXPATH vectors and refresh its cached curve; what the game derives from a path at its start
// (nav polygons, ropes, laser timings, camera zones, a guard's place on it) is built again after a reload or in a play
// test. Shared by Sly 2 and Sly 3 (the same curve records; class numbers by EDCID).
#include "editor_impl.h"

#if CANE_EDITOR_3D && EDFEAT_CURVES

#include "physworld.h"

namespace edimpl
{

bool CEditor::FPathLive(const LO* plo, PATHDATA& pd) const
{
    const auto it = m_mpobj.find(plo);
    if (it == m_mpobj.end() || it->second.ipath < 0 || !FIsLoDerivedFrom(plo, EDCID(0x0A))) return false;
    const LOXPATH* p = static_cast<const LOXPATH*>(plo);
    const EDITFIELD& f = m_rec.afield[it->second.ipath];
    if (p->avecF4.size() != std::size_t(f.i)) return FPathRead(plo, pd);
    pd.crvk = f.k;
    pd.fClosed = f.eopid != 0;
    pd.apos = p->avecF4;
    pd.avIn = f.k ? p->avec140 : std::vector<glm::vec3>();
    pd.avOut = f.k ? p->avec144 : std::vector<glm::vec3>();
    return true;
}

bool CEditor::FPathRead(const LO* plo, PATHDATA& pd) const
{
    const auto it = m_mpobj.find(plo);
    if (it == m_mpobj.end() || it->second.ipath < 0) return false;
    const EDITFIELD& f = m_rec.afield[it->second.ipath];
    const std::size_t c = std::size_t(f.i);
    const std::size_t cb = 4 + c * 16 + (f.k ? c * 24 : 0);
    const std::vector<uint8_t>* pab = nullptr;
    if (!FLocate(f.ib, cb, pd.rel, pd.ib) || !(pab = m_proj.partRef(pd.rel)) || pd.ib + cb > pab->size()) return false;
    const uint8_t* pb = pab->data() + pd.ib;
    pd.crvk = int8_t(pb[0]);
    pd.fClosed = pb[1] != 0;
    uint16_t cStored;
    std::memcpy(&cStored, pb + 2, 2);
    if (cStored != c) return false;
    pd.ag.resize(c);
    std::memcpy(pd.ag.data(), pb + 4, c * 4);
    auto vecs = [&](std::size_t ib, std::vector<glm::vec3>& a) {
        a.resize(c);
        for (std::size_t i = 0; i < c; ++i) std::memcpy(&a[i], pb + ib + 12 * i, 12);
    };
    vecs(4 + 4 * c, pd.apos);
    pd.avIn.clear();
    pd.avOut.clear();
    if (pd.crvk)
    {
        vecs(4 + 16 * c, pd.avIn);
        vecs(4 + 28 * c, pd.avOut);
    }
    return true;
}

void CEditor::PathLive(LO* plo, const PATHDATA& pd)
{
    if (!FIsLoDerivedFrom(plo, EDCID(0x0A))) return;
    LOXPATH* p = static_cast<LOXPATH*>(plo);
    p->avecF4 = pd.apos;
    if (pd.crvk)
    {
        p->avec140 = pd.avIn;
        p->avec144 = pd.avOut;
    }
#if EDGAME_SLY3
    InvalidateCrvOfLo(plo);   // (rebuilt from the points at its next use)
#else
    RefreshCrvOfLo(plo);
#endif
}

bool CEditor::FPathWrite(LO* plo, const PATHDATA& pd, const std::string& label)
{
    PATHDATA cur;
    if (!FPathRead(plo, cur) || cur.apos.size() != pd.apos.size()) { Status(T("this path is not stored in a binary part")); return false; }
    // atomic: every number finite, or nothing is written
    auto finite = [](const std::vector<glm::vec3>& a) {
        for (const glm::vec3& v : a)
            if (!std::isfinite(v.x) || !std::isfinite(v.y) || !std::isfinite(v.z) || std::fabs(v.x) > 1e7f || std::fabs(v.y) > 1e7f || std::fabs(v.z) > 1e7f) return false;
        return true;
    };
    if (!finite(pd.apos) || !finite(pd.avIn) || !finite(pd.avOut)) { Status(T("rejected: a point has an invalid number")); PathLive(plo, cur); return false; }
    const std::size_t c = pd.apos.size();
    std::vector<uint8_t> ab(c * 12 + (pd.crvk ? c * 24 : 0));
    std::memcpy(ab.data(), pd.apos.data(), c * 12);
    if (pd.crvk)
    {
        std::memcpy(ab.data() + c * 12, pd.avIn.data(), c * 12);
        std::memcpy(ab.data() + c * 24, pd.avOut.data(), c * 12);
    }
    m_proj.begin(label);
    const bool fOk = m_proj.patch(cur.rel, cur.ib + 4 + 4 * c, ab.data(), ab.size());
    m_proj.end();
    if (fOk) PathLive(plo, pd);
    return fOk;
}

glm::mat4 CEditor::MatPathSpace(const LO* plo) const { return MatWorld(plo); }

glm::vec3 CEditor::PathPivot(const LO* plo, const PATHDATA& pd) const
{
    (void)plo;
    if (pd.apos.empty()) return glm::vec3(0.0f);
    if (m_pivot == 1) return pd.apos.front();
    if (m_pivot == 2) return glm::vec3(0.0f);
    if (m_pivot == 3 && m_ipoint >= 0 && m_ipoint < int(pd.apos.size())) return pd.apos[std::size_t(m_ipoint)];
    glm::vec3 lo = pd.apos[0], hi = pd.apos[0];
    for (const glm::vec3& p : pd.apos) { lo = glm::min(lo, p); hi = glm::max(hi, p); }
    return (lo + hi) * 0.5f;
}

bool CEditor::FPathTransform(LO* plo, const glm::mat4& mWorld, const std::string& label)
{
    // mWorld: a change in world space (about the world origin) applied to every point; tangents by its 3 x 3
    PATHDATA pd;
    if (!FPathRead(plo, pd)) return false;
    const glm::mat4 toWorld = MatPathSpace(plo), toPath = glm::inverse(toWorld);
    const glm::mat4 m = toPath * mWorld * toWorld;
    const glm::mat3 r(m);
    for (glm::vec3& p : pd.apos) p = glm::vec3(m * glm::vec4(p, 1.0f));
    for (glm::vec3& v : pd.avIn) v = r * v;
    for (glm::vec3& v : pd.avOut) v = r * v;
    return FPathWrite(plo, pd, label);
}

bool CEditor::FSnapDown(const glm::vec3& w, glm::vec3& hit)
{
    if (!m_fPhysReady)
    {
        // the level's own collision (class 0x31's entries, pcrc.cpp ApsoeLevel), their world geometry made current
        RefreshSwPhysWorldNow(m_psw.get());
        m_apsoeLevel.clear();
        for (LO* plo : m_psw->mpcidaplo[EDCID(0x31)])
            for (SOE& soe : static_cast<ALO*>(plo)->asoe)
                if (!soe.f48) m_apsoeLevel.push_back(&soe);
        m_fPhysReady = true;
    }
    LSG lsg{};
    const glm::vec3 a = w + glm::vec3(0, 0, 150.0f), b = w - glm::vec3(0, 0, 6000.0f);
    if (!PsoeHitTestLineObjects(0, a, b, m_apsoeLevel, &lsg)) return false;
    hit = a + (b - a) * lsg.t0;
    return std::isfinite(hit.x) && std::isfinite(hit.y) && std::isfinite(hit.z);
}

bool CEditor::FPathSnap(LO* plo, int ipoint, const std::string& label)
{
    PATHDATA pd;
    if (!FPathRead(plo, pd)) return false;
    const glm::mat4 toWorld = MatPathSpace(plo), toPath = glm::inverse(toWorld);
    int c = 0;
    for (int i = 0; i < int(pd.apos.size()); ++i)
    {
        if (ipoint >= 0 && i != ipoint) continue;
        glm::vec3 hit;
        if (!FSnapDown(glm::vec3(toWorld * glm::vec4(pd.apos[std::size_t(i)], 1.0f)), hit)) continue;
        pd.apos[std::size_t(i)] = glm::vec3(toPath * glm::vec4(hit, 1.0f));
        ++c;
    }
    if (!c) { Status("snap: no collision below"); return false; }
    const bool fOk = FPathWrite(plo, pd, label);
    if (fOk) Status(Fmt(T("snapped %d point(s) onto the collision below"), c));
    return fOk;
}

void CEditor::ReapplyPathsFromParts()
{
    for (auto& [plo, o] : m_mpobj)
    {
        if (o.ipath < 0) continue;
        PATHDATA pd;
        if (FPathRead(plo, pd) && FIsLoDerivedFrom(plo, EDCID(0x0A)) && static_cast<const LOXPATH*>(plo)->avecF4 != pd.apos) PathLive(const_cast<LO*>(plo), pd);
    }
}

// Sample each segment in its own time interval. A uniform pass over the entire
// time range can skip short segments and cut corners, even on a linear path.
static std::vector<glm::vec3> PathRoute(LO* plo, const PATHDATA& pd, const glm::mat4& world)
{
    std::vector<glm::vec3> route;
    if (pd.apos.empty()) return route;
    const CRV* curve = pd.crvk ? PcrvFromLo(plo) : nullptr;
    const int steps = curve && curve->ag.size() == pd.apos.size() ? std::clamp(4096 / int(pd.apos.size()), 1, 16) : 1;
    route.reserve(pd.apos.size() * steps + 1);
    for (std::size_t i = 0; i < pd.apos.size(); ++i)
    {
        if (i && steps > 1)
        {
            const float a = curve->ag[i-1], b = curve->ag[i];
            for (int j = 1; b > a && j < steps; ++j)
            {
                glm::vec3 point;
                EvalCrv(curve, a + (b - a) * (float(j) / steps), &point, nullptr);
                route.push_back(point); // EvalCrv returns world coordinates.
            }
        }
        route.emplace_back(world * glm::vec4(pd.apos[i], 1.f));
    }
    if (pd.fClosed && route.back() != route.front()) route.push_back(route.front());
    return route;
}

#if EDGAME_SLY3
bool CEditor::FrameSelectedPath()
{
    PATHDATA pd;
    if (m_cam.fMat || !FPathLive(m_plSel, pd) || pd.apos.empty()) return false;
    const auto& pane = m_forgeLayout.viewport;
    if (pane.size().x < 40.f || pane.size().y < 40.f || !(g_display.rAspectPicture > 0.f)) return false;

    const auto route = PathRoute(m_plSel, pd, MatPathSpace(m_plSel));
    glm::vec3 lo = route.front(), hi = lo;
    for (const auto& p : route)
    {
        if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z)) return false;
        lo = glm::min(lo, p);
        hi = glm::max(hi, p);
    }
    const glm::vec3 target = (lo + hi) * .5f, span = hi - lo;
    const bool vertical = span.z > std::hypot(span.x, span.y);
    m_cam.pitch = vertical ? -20.f : -62.f;
    // On a narrow viewport a long level path reads better along the height.
    if (!vertical && std::max(span.x, span.y) > 1.25f * std::min(span.x, span.y))
        m_cam.yaw = (span.y > span.x) == (pane.size().y > pane.size().x) ? 90.f : 0.f;
    const auto dir = m_cam.Dir();
    const auto right = glm::normalize(glm::cross(dir, glm::vec3(0, 0, 1)));
    const auto up = glm::cross(right, dir);
    // LayoutForgeView already excludes all panels. Fit the projected route to
    // 70% of the limiting dimension, including depth changes along the curve.
    const float hy = .70f * std::tan(glm::radians(std::clamp(m_cam.fovY, 15.f, 100.f)) * .5f);
    const float hx = hy * g_display.rAspectPicture;
    float distance = 100.f;
    float left = 1e30f, bottom = 1e30f, rightEdge = -1e30f, top = -1e30f;
    for (const auto& p : route)
    {
        const auto v = p - target;
        const float x = glm::dot(v, right), y = glm::dot(v, up), z = glm::dot(v, dir);
        distance = std::max(distance, 2.f * m_cam.sNear - z);
        left = std::min(left, x + hx * z);
        rightEdge = std::max(rightEdge, x - hx * z);
        bottom = std::min(bottom, y + hy * z);
        top = std::max(top, y - hy * z);
    }
    distance = std::max({distance, (rightEdge - left) / (2.f * hx), (top - bottom) / (2.f * hy)});
    m_cam.pos = target - distance * dir + .5f * (left + rightEdge) * right + .5f * (bottom + top) * up;
    return true;
}
#endif

void CEditor::DrawPaths()
{
    if (!m_fShowPaths) return;
    ImDrawList* dl = ImGui::GetBackgroundDrawList();
    const auto& io = ImGui::GetIO();
    const auto mouse = io.MousePos;
    const bool nl = EditorLanguage() == "nl";
    const ImU32 dark = IM_COL32(10, 20, 32, 235), cyan = IM_COL32(66, 227, 255, 255);
    st::forge::Pane pane{{0, 0}, io.DisplaySize};
#if EDGAME_SLY3
    if (m_fLibraryRun) pane = m_forgeLayout.viewport;
#endif
    auto draw = [&](LO* plo, bool selected) {
        PATHDATA pd;
        if (!FPathLive(plo, pd) || pd.apos.empty()) return;
        const auto world = MatPathSpace(plo);
        const ImU32 color = selected ? cyan : st::u32(plo->Cid() == EDCID(0x0A) ? st::accent : st::text2, 0.45f);
        auto project = [&](const glm::vec3& point, ImVec2& s) {
            return FProject(point, s) && std::isfinite(s.x) && std::isfinite(s.y);
        };
        std::vector<ImVec2> line;
        float length = 0.f;
        auto stroke = [&]() {
            if (line.size() < 2) return;
            if (selected) dl->AddPolyline(line.data(), int(line.size()), dark, 0, 6.f);
            dl->AddPolyline(line.data(), int(line.size()), color, 0, selected ? 3.f : 1.5f);
            if (!selected || length < 24.f || !std::isfinite(length)) return;
            // Put a few arrows at equal screen distances, independent of knot density.
            const int count = int(std::clamp(length / 130.f, 1.f, 4.f));
            const float stride = length / count;
            float next = stride * .5f;
            for (std::size_t i = 1; i < line.size(); ++i)
            {
                const auto a = line[i-1], b = line[i];
                const float dx = b.x - a.x, dy = b.y - a.y;
                const float len = std::hypot(dx, dy);
                if (len <= 0.f) continue;
                for (; next <= len; next += stride)
                {
                    const float u = dx / len, v = dy / len;
                    const float x = a.x + next * u, y = a.y + next * v;
                    if (!pane.contains({x, y})) continue;
                    const ImVec2 tip(x + u * 9.f, y + v * 9.f);
                    const ImVec2 left(x - u * 5.f - v * 6.f, y - v * 5.f + u * 6.f);
                    const ImVec2 right(x - u * 5.f + v * 6.f, y - v * 5.f - u * 6.f);
                    dl->AddTriangleFilled(tip, left, right, IM_COL32(255, 219, 94, 255));
                    dl->AddTriangle(tip, left, right, dark, 1.5f);
                }
                next -= len;
            }
        };
        for (const auto& point : PathRoute(plo, pd, world))
        {
            ImVec2 s;
            if (!project(point, s)) { stroke(); line.clear(); length = 0.f; continue; }
            if (!line.empty()) length += std::hypot(s.x - line.back().x, s.y - line.back().y);
            line.push_back(s);
        }
        stroke();
        if (!selected) return;

        if (m_fLibraryRun && !m_fCurveMode)
        {
            ImVec2 start;
            if (project(glm::vec3(world * glm::vec4(pd.apos.front(), 1.f)), start) && pane.contains(start))
            {
                dl->AddCircleFilled(start, 8.f, dark);
                dl->AddCircleFilled(start, 6.f, IM_COL32(104, 255, 161, 255));
            }
            return;
        }

        int hover = -1;
        float nearest = 10.f;
        std::vector<ImVec2> points(pd.apos.size());
        for (std::size_t i = 0; i < points.size(); ++i)
        {
            auto& p = points[i];
            if (!project(glm::vec3(world * glm::vec4(pd.apos[i], 1.f)), p)) { p = {-1.f, -1.f}; continue; }
#if EDGAME_SLY3
            if (m_fScripted && i == 1 && pane.contains(p)) m_detailTestPoints["path.point"] = p;
#endif
            const float distance = std::hypot(mouse.x - p.x, mouse.y - p.y);
            if (distance < nearest && !io.WantCaptureMouse && m_axisDrag < 0 && pane.contains(mouse))
            {
                nearest = distance;
                hover = int(i);
            }
        }
        if (hover >= 0)
        {
            const glm::vec3 p(world * glm::vec4(pd.apos[hover], 1.f));
            ImGui::SetTooltip(nl ? "Punt %d  /  wereld (cm)\nX %.1f   Y %.1f   Z %.1f" : "Point %d  /  world (cm)\nX %.1f   Y %.1f   Z %.1f",
                              hover, p.x, p.y, p.z);
            if (ImGui::IsMouseClicked(ImGuiMouseButton_Left))
            {
                m_ipoint = hover;
                m_fCurveMode = true;
                m_fClickPending = false;
            }
        }
        const bool dense = points.size() > 24;
        for (const auto& p : points)
        {
            if (!pane.contains(p)) continue;
            dl->AddCircleFilled(p, dense ? 3.8f : 7.f, dark);
            dl->AddCircleFilled(p, dense ? 2.4f : 5.f, cyan);
        }
        // Keep labels clear of one another, even for a dense curve.
        std::vector<st::forge::Pane> labels;
        auto label = [&](ImVec2 pos, const char* text, ImU32 ink) {
            const auto size = ImGui::CalcTextSize(text);
            const st::forge::Pane box{pos, {pos.x + size.x + 10.f, pos.y + size.y + 4.f}};
            if (!pane.contains(pos) || !pane.contains(box.max)) return false;
            for (const auto& b : labels)
                if (box.min.x < b.max.x && box.max.x > b.min.x && box.min.y < b.max.y && box.max.y > b.min.y) return false;
            dl->AddRectFilled(pos, box.max, dark, 4.f);
            dl->AddText({pos.x + 5.f, pos.y + 2.f}, ink, text);
            labels.push_back(box);
            return true;
        };
        for (std::size_t i = 0; i < points.size(); ++i)
        {
            const auto p = points[i];
            if (!pane.contains(p)) continue;
            const bool active = int(i) == m_ipoint || int(i) == hover;
            const bool end = !pd.fClosed && i + 1 == points.size();
            const auto ink = active ? IM_COL32(255, 211, 92, 255) : i == 0 ? IM_COL32(104, 255, 161, 255)
                : end ? IM_COL32(255, 154, 119, 255) : cyan;
            if (active || !i || end)
            {
                dl->AddCircleFilled(p, active ? 9.f : 7.f, dark);
                dl->AddCircleFilled(p, active ? 7.f : 5.f, ink);
            }
            else continue;
            char text[32];
            std::snprintf(text, sizeof(text), i == 0 ? "Start %zu" : end ? (nl ? "Eind %zu" : "End %zu") : "%zu", i);
            const float y = p.y - ImGui::GetTextLineHeight() - 9.f;
            const float left = p.x - ImGui::CalcTextSize(text).x - 19.f;
            if (!label({p.x + 9.f, y}, text, ink) && !label({left, y}, text, ink)
                && !label({p.x + 9.f, p.y + 9.f}, text, ink)) label({left, p.y + 9.f}, text, ink);
        }
    };
    if (m_fShowAllPaths)
        for (const auto& [plo, o] : m_mpobj)
            if (o.ipath >= 0 && plo != m_plSel && glm::length(PosWorld(plo) - m_cam.pos) < 6000.0f) draw(const_cast<LO*>(plo), false);
    if (m_plSel) draw(m_plSel, true);
}

void CEditor::DrawPathInspector(LO* plo)
{
    PATHDATA pd;
    if (!FPathLive(plo, pd)) return;
    const bool nl=EditorLanguage()=="nl";
    ImGui::TextWrapped("%zu %s  ·  %s  ·  %s",pd.apos.size(),nl ? "punten" : "points",
        pd.crvk ? T("cubic") : T("linear"),pd.fClosed ? (nl ? "gesloten" : "closed") : "open");
    if (ImGui::Button(m_fCurveMode ? (nl ? "Klaar met bewerken" : "Finish editing") : T("Edit points"),{-1,0}))
    {
        m_fCurveMode=!m_fCurveMode;
        m_ipoint=-1;
        if (m_fCurveMode) { m_tool=1; m_gizmo=0; }
        else m_tool=0;
    }
#if EDGAME_SLY3
    if (m_fScripted && ImGui::IsItemVisible())
    {
        const auto a=ImGui::GetItemRectMin(), b=ImGui::GetItemRectMax();
        m_detailTestPoints["path.edit"]={(a.x+b.x)*.5f,(a.y+b.y)*.5f};
    }
#endif
    if (!m_fCurveMode) return;
    if (m_ipoint>=int(pd.apos.size())) m_ipoint=-1;
    ImGui::PushStyleColor(ImGuiCol_Text,st::vec(st::muted));
    if (m_ipoint>=0)
        ImGui::TextWrapped(nl ? "Punt %d geselecteerd. Sleep een as om het te verplaatsen." :
            "Point %d selected. Drag an axis to move it.",m_ipoint);
    else ImGui::TextWrapped("%s",nl ? "Klik op een punt in de scène om het te verplaatsen." :
        "Click a point in the scene to move it.");
    ImGui::PopStyleColor();
    if (m_ipoint>=0 && ImGui::Button(T("Whole curve"),{-1,0})) m_ipoint=-1;
    if (ImGui::CollapsingHeader(nl ? "Draaipunt en uitlijnen###pathSnap" : "Pivot and snapping###pathSnap"))
    {
        const char* apiv[] = {T("Curve middle"), T("First point"), T("Object origin"), T("Selected point")};
        ImGui::TextUnformatted(T("Pivot"));
        ImGui::SetNextItemWidth(-1);
        ImGui::Combo("##pathPivot", &m_pivot, apiv, 4);
        if (m_ipoint>=0 && ImGui::Button(T("Snap point"),{-1,0}))
            FPathSnap(plo,m_ipoint,"Snap point "+std::to_string(m_ipoint)+" of "+std::to_string(plo->oid));
        if (ImGui::Button(T("Snap all"),{-1,0})) FPathSnap(plo,-1,"Snap path "+std::to_string(plo->oid));
        ImGui::Checkbox(T("Snap on drop"), &m_fSnapCollision);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", T("Points dropped by the gizmo land on the level's collision below them"));
    }
    if (!ImGui::CollapsingHeader(nl ? "Puntenlijst###pathPoints" : "Point list###pathPoints")) return;
    if (ImGui::BeginTable("pts", 2, ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY | ImGuiTableFlags_SizingStretchProp, ImVec2(0, std::min(200.0f, 26.0f * float(pd.apos.size() + 1)))))
    {
        ImGui::TableSetupColumn("#", ImGuiTableColumnFlags_WidthFixed, 30);
        ImGui::TableSetupColumn(EditorLanguage() == "nl" ? "Punt (lokaal)" : "Point (local)");
        ImGui::TableHeadersRow();
        for (std::size_t i = 0; i < pd.apos.size(); ++i)
        {
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            if (ImGui::Selectable(std::to_string(i).c_str(), int(i) == m_ipoint, ImGuiSelectableFlags_SpanAllColumns | ImGuiSelectableFlags_AllowOverlap)) { m_ipoint = int(i); m_fCurveMode = true; }
            ImGui::TableNextColumn();
            ImGui::PushID(int(i));
            ImGui::SetNextItemWidth(-1);
            glm::vec3 p = pd.apos[i];
            if (ImGui::InputFloat3("##p", glm::value_ptr(p), "%.1f", ImGuiInputTextFlags_EnterReturnsTrue))
            {
                PATHDATA pn;
                if (!FPathRead(plo, pn) || i >= pn.apos.size()) { ImGui::PopID(); continue; }
                pn.apos[i] = p;
                FPathWrite(plo, pn, "Set point " + std::to_string(i) + " of path " + std::to_string(plo->oid));
            }
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
    ImGui::PushStyleColor(ImGuiCol_Text, st::vec(st::muted));
    ImGui::TextWrapped("%s", T("Built again when the world starts (see Reload / Play test): nav polygons, ropes, laser timing, camera zones, a guard's place on it."));
    ImGui::PopStyleColor();
}

}  // namespace edimpl

#endif
