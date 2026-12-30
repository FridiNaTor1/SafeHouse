// SlyForge selection overlay. Accumulate the selected triangles in one mask so
// strip edges, shared seams and overlapping parts don't produce wireframes.
// The result is a short set of ImGui contours. No second scene draw, GPU
// readback or changes to the level's materials are needed.
struct CEditor::OutlineCache
{
    struct Surface
    {
        const GLOB* mesh;
        const glm::mat4* model;
        const std::vector<glm::mat4>* bones;
    };
    std::vector<Surface> surfaces;
    std::vector<glm::vec4> clip;
    std::vector<uint8_t> mask;
    std::vector<ImVec2> loop, points;
    std::vector<int> ends;
    uint64_t previous = 0;
    int width = 0, height = 0, first = 0, last = 0;
    static constexpr int pad = 5;

    // Sample at pixel centres. Adjacent triangles share the same half-open
    // span convention, even with opposite winding or a horizontal edge.
    void triangle(ImVec2 a, ImVec2 b, ImVec2 c, int& work)
    {
        if (a.y > b.y) std::swap(a, b);
        if (b.y > c.y) std::swap(b, c);
        if (a.y > b.y) std::swap(a, b);
        auto bound = [](float x, int limit) {
            return int(std::ceil(std::clamp(x - 0.5f, 1.f, float(limit - 1))));
        };
        auto at = [](ImVec2 p, ImVec2 q, float y) {
            return p.x + (q.x - p.x) * ((y - p.y) / (q.y - p.y));
        };
        const int lo = bound(a.y, height), hi = bound(c.y, height);
        if (hi <= lo) return;
        first = std::min(first, lo);
        last = std::max(last, hi);
        for (int row = lo; row < hi && work > 0; ++row)
        {
            const float y = row + .5f;
            int x = bound(at(a, c, y), width);
            int end = bound(y < b.y ? at(a, b, y) : at(b, c, y), width);
            if (end < x) std::swap(x, end);
            std::memset(mask.data() + row * width + x, 1, end - x);
            work -= 16 + end - x;
        }
    }

    // Reversed Z, infinite far plane. Clip against the near plane before
    // dividing so a triangle passing behind the camera never flips the mask.
    void project(const glm::vec4& a, const glm::vec4& b, const glm::vec4& c, int& work)
    {
        const glm::vec4* verts[] = {&a, &b, &c};
        ImVec2 poly[4];
        int n = 0;
        auto emit = [&](glm::vec4 p) {
            if (!(p.w > 0.f)) return false;
            const float x = p.x / p.w, y = p.y / p.w;
            if (!std::isfinite(x) || !std::isfinite(y)) return false;
            poly[n++] = {pad + (.5f + .5f * std::clamp(x, -32768.f, 32768.f)) * (width - 2*pad),
                         pad + (.5f - .5f * std::clamp(y, -32768.f, 32768.f)) * (height - 2*pad)};
            return true;
        };
        auto prev = c;
        for (const auto* v : verts)
        {
            const float d0 = prev.w - prev.z, d1 = v->w - v->z;
            if ((d0 < 0.f) != (d1 < 0.f) && !emit(prev + (*v - prev) * (d0 / (d0 - d1)))) return;
            if (d1 >= 0.f && !emit(*v)) return;
            prev = *v;
        }
        for (int i = 2; i < n; ++i) triangle(poly[0], poly[i-1], poly[i], work);
    }

    // Walk the boundary with filled pixels on the right. Every closed
    // component has an eastbound top edge. A byte's second bit marks that
    // edge visited. The zero border keeps the neighbour lookups in bounds.
    void trace(const st::forge::Pane& view)
    {
        const int step[] = {1, width, -1, -width};
        const int dx[] = {1,0,-1,0}, dy[] = {0,1,0,-1};
        const float sx = view.size().x / (width - 2*pad), sy = view.size().y / (height - 2*pad);
        int remaining = 36000;
        for (int row = first; row < last; ++row)
            for (int col = 1; col < width - 1; ++col)
            {
                const int start = row * width + col;
                if (mask[start] != 1 || mask[start-width]) continue;
                loop.clear();
                int q = start, d = 0, x = col, y = row;
                do
                {
                    if (--remaining < 0) return;
                    if (!d) mask[q] |= 2;
                    loop.push_back({view.min.x + (x-pad)*sx, view.min.y + (y-pad)*sy});
                    x += dx[d];
                    y += dy[d];
                    if (!mask[q + step[d]]) d = (d + 1) & 3;
                    else
                    {
                        q += step[d];
                        const int left = (d + 3) & 3;
                        if (mask[q + step[left]]) { q += step[left]; d = left; }
                    }
                } while (q != start || d != 0);

                // A light three-point filter tames one-pixel stair steps.
                const size_t count = loop.size();
                if (count < 10) continue;
                if (points.size() + count/2 > 7200) return;
                for (size_t i = 0; i < count; i += 2)
                {
                    const auto& a = loop[i ? i-1 : count-1];
                    const auto& b = loop[i];
                    const auto& c = loop[i+1];
                    points.push_back({(a.x + 2*b.x + c.x)*.25f, (a.y + 2*b.y + c.y)*.25f});
                }
                ends.push_back(int(points.size()));
            }
    }

    void rebuild(const st::forge::Pane& view, const glm::mat4& camera)
    {
        points.clear();
        ends.clear();
        const auto size = view.size();
        const float scale = std::min({1.f, 1920.f / size.x, 1200.f / size.y});
        width = int(std::ceil(size.x * scale)) + 2*pad;
        height = int(std::ceil(size.y * scale)) + 2*pad;
        mask.assign(size_t(width) * height, 0);
        first = height;
        last = 0;
        // Bound both tiny-triangle setup work and overdraw by large surfaces.
        int work = 24000000;
        for (const auto& surface : surfaces)
        {
            const GLOB& g = *surface.mesh;
            clip.resize(g.avtx.size());
            const auto mvp = camera * *surface.model;
            for (size_t j = 0; j < g.avtx.size(); ++j)
            {
                const auto& vertex = g.avtx[j];
                const glm::vec4 pos(vertex.pos, 1.f);
                glm::vec4 skin(0);
                unsigned weight = 0;
                if (surface.bones)
                    for (size_t k = 0; k < std::size(vertex.aw); ++k)
                        if (vertex.aw[k] && vertex.abone[k] < surface.bones->size())
                        {
                            skin += ((*surface.bones)[vertex.abone[k]] * pos) * float(vertex.aw[k]);
                            weight += vertex.aw[k];
                        }
                clip[j] = weight ? camera * (skin / float(weight)) : mvp * pos;
            }
            for (size_t j = 0; j + 2 < g.aindex.size(); j += 3)
            {
                const auto a = g.aindex[j], b = g.aindex[j+1], c = g.aindex[j+2];
                if (a < clip.size() && b < clip.size() && c < clip.size()) project(clip[a],clip[b],clip[c],work);
                if (work <= 0) return;
            }
        }
        trace(view);
    }
};

void CEditor::DrawSelectionOutline()
{
    const auto& view = m_forgeLayout.viewport;
    if (!m_plSel || !(view.size().x > 0 && view.size().y > 0)) return;
    if (!m_outlineCache) m_outlineCache = std::make_shared<OutlineCache>();
    auto& cache = *m_outlineCache;
    cache.surfaces.clear();
    const auto camera = m_cam.MatWorldToClip(g_display.rAspectPicture);

    // Per-session cache. Geometry lives until the level reloads. A move,
    // a camera change, a bone pose or a visibility change invalidates it.
    uint64_t key = 14695981039346656037ull;
    auto mix = [&](const auto& value) {
        const auto* bytes = reinterpret_cast<const unsigned char*>(&value);
        for (size_t i = 0; i < sizeof(value); ++i) key = (key ^ bytes[i]) * 1099511628211ull;
    };
    mix(view.min);
    mix(view.max);
    mix(camera);
    mix(m_proj.revision());

    // A group template can have many independent placements with the same
    // OID. Match the live owner, then use that placement's visible groups.
    const size_t count = std::min(m_apalo.size(), m_scene.aglobset.size());
    size_t vertices = 0, indices = 0;
    auto collect = [&](const LO* owner) {
        if (!owner || FHidden(owner)) return;
        const size_t begin = cache.surfaces.size();
        for (size_t k = 0; k < count; ++k)
        {
            if (m_apalo[k] != owner)
            {
                const auto proxy=m_sceneProxyOwners.find(m_apalo[k]);
                if (proxy==m_sceneProxyOwners.end() || proxy->second!=owner) continue;
            }
            const auto& placement = m_scene.aglobset[k];
            if (!placement.pglobset || !(placement.gAlpha > 0.f) || placement.irtgt >= 0) continue;
            const auto& groups = placement.pglobset->aglob;
            for (size_t i = 0; i < groups.size() && i < placement.amatGlob.size(); ++i)
            {
                if (i < placement.afVisible.size() && !placement.afVisible[i]) continue;
                const auto& g = groups[i];
                const auto& geom = g.iglobTemplate >= 0 && size_t(g.iglobTemplate) < groups.size()
                    ? groups[size_t(g.iglobTemplate)] : g;
                if (geom.meshk != MESHK_Strips || geom.fNoMesh || geom.aindex.empty()) continue;
                if (cache.surfaces.size() >= 1024 || geom.avtx.size() > 98304 - vertices ||
                    geom.aindex.size() > 384000 - indices)
                {
                    // Oversized world geometry must not leave partial edges.
                    cache.surfaces.resize(begin);
                    return;
                }
                vertices += geom.avtx.size();
                indices += geom.aindex.size();
                const auto* bones = i < placement.aamatBone.size() && !placement.aamatBone[i].empty()
                    ? &placement.aamatBone[i] : nullptr;
                cache.surfaces.push_back({&geom, &placement.amatGlob[i], bones});
                mix(k);
                mix(i);
                mix(&geom);
                mix(placement.amatGlob[i]);
                if (bones) for (const auto& bone : *bones) mix(bone);
            }
        }
    };
    collect(m_plSel);
    for (size_t i = 0; i < m_asel.size() && i < 63; ++i)
        if (m_asel[i] != m_plSel) collect(m_asel[i]);
    if (cache.surfaces.empty()) return;
    if (key != cache.previous)
    {
        cache.previous = key;
        cache.rebuild(view, camera);
    }

    auto* dl = ImGui::GetBackgroundDrawList();
    int start = 0;
    for (const int end : cache.ends)
    {
        const auto* p = cache.points.data() + start;
        dl->AddPolyline(p, end-start, IM_COL32(29,17,11,166), ImDrawFlags_Closed, 3.25f);
        dl->AddPolyline(p, end-start, IM_COL32(255,195,79,238), ImDrawFlags_Closed, 1.65f);
        start = end;
    }
}
