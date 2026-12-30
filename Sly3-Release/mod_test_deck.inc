// Included inside namespace slyforge by mod_test_object.cpp.
// Coordinates are centimetres in the hull's local frame, from its waterline.
// The guest only supplies walking intent. All support heights, reachability,
// cooldowns and draw transforms belong to this isolated water test.
struct TestDeck {
    static constexpr int rows = 99, columns = 55, cells = rows * columns;
    static constexpr int midX = rows / 2, midY = columns / 2;
    static constexpr float interval = 1.15f;
    std::array<float, cells> height{};
    std::array<int, cells> parent{};
    std::array<glm::vec3, 2> stations{};
    glm::vec2 step{}, center{};
    glm::vec3 point{}, burst{};
    float beam{}, focus{}, cooldown{}, scale{};
    int helm{}, cell{};
    unsigned uses{};
    bool onFoot{}, returning{};

    glm::vec2 xy(int i) const {
        return center + glm::vec2(i / columns - midX, i % columns - midY) * step;
    }

    int at(glm::vec2 p) const {
        const auto d = (p - center) / step;
        const int x = int(std::round(d.x)) + midX, y = int(std::round(d.y)) + midY;
        return x >= 0 && x < rows && y >= 0 && y < columns ? x * columns + y : -1;
    }

    bool adjacent(int a, int b) const {
        return b >= 0 && b < cells && height[b] > 0 && std::abs(a % columns - b % columns) <= 1
            && std::abs(height[a] - height[b]) <= .108f * beam;
    }

    // At the wheel, full lateral travel lands at the centre of either
    // marker. Farther along the hull, keep the passages by the cabin open
    // without treating the rail's horizontal top as standing room.
    float lateralLimit(float x) const {
        const float gap = std::abs(x - stations[0].x) / beam;
        const float blend = glm::smoothstep(.15f, .52f, gap);
        return glm::mix(stations[0].y - center.y, .72f*beam, blend);
    }

    // Sample sloping deck surfaces as well as flat ones. Cap projected
    // triangle work even when a mesh contains thousands of overlapping faces.
    void raster(const GLOBSET& geometry, float line) {
        int budget = 6'000'000;
        std::array<float, cells> riser{};
        for (const auto& g : geometry.aglob) {
            for (std::size_t n = 2; n < g.aindex.size(); n += 3) {
                const auto p = g.avtx[g.aindex[n-2]].pos;
                const auto q = g.avtx[g.aindex[n-1]].pos;
                const auto r = g.avtx[g.aindex[n]].pos;
                const auto a = q - p, b = r - p, normal = glm::cross(a, b);
                const float length = glm::length(normal);
                if (std::abs(normal.z) < .001f || std::abs(normal.z) < .45f * length) continue;
                const bool steep = std::abs(normal.z) < .70f * length;
                const auto lo = (glm::vec2(glm::min(p, glm::min(q, r))) - center) / step;
                const auto hi = (glm::vec2(glm::max(p, glm::max(q, r))) - center) / step;
                const int x0 = std::max(0, midX + int(std::ceil(lo.x)));
                const int y0 = std::max(0, midY + int(std::ceil(lo.y)));
                const int x1 = std::min(rows-1, midX + int(std::floor(hi.x)));
                const int y1 = std::min(columns-1, midY + int(std::floor(hi.y)));
                for (int x = x0; x <= x1; ++x) for (int y = y0; y <= y1; ++y) {
                    if (--budget < 0) throw std::runtime_error("deck surface complexity limit");
                    const int i = x * columns + y;
                    const auto d = xy(i) - glm::vec2(p);
                    const float u = (d.x*b.y - d.y*b.x) / normal.z, v = (d.y*a.x - d.x*a.y) / normal.z;
                    if (u < -.001f || v < -.001f || u + v > 1.001f) continue;
                    const float h = p.z + u*a.z + v*b.z - line;
                    if (h <= .18f * beam || h > 1.28f * beam) continue;
                    if (!steep) height[i] = std::max(height[i], h);
                    else if (!riser[i] || h < riser[i]) riser[i] = h;
                }
            }
        }
        // A sloping stair riser is support only where its actual triangle
        // lies between two adjacent treads. Never fill gaps in the mesh.
        for (int i = columns; i < cells-columns; ++i) {
            if (height[i] || !riser[i]) continue;
            const auto lo = std::min(height[i-columns], height[i+columns]);
            const auto hi = std::max(height[i-columns], height[i+columns]);
            if (lo > 0 && hi-lo < .12f*beam && lo < riser[i] && riser[i] < hi) height[i] = riser[i];
        }
    }

    explicit TestDeck(const TestObject& object) {
        center = glm::vec2(object.center);
        beam = object.halfSize.y;
        if (beam < 8.f || object.halfSize.x < 15.f) throw std::runtime_error("deck too small to walk");
        step = {object.halfSize.x / 52.f, beam / 29.f};
        scale = std::clamp(.11f * beam / 115.f, .025f, .22f);
        raster(*object.model->geometry, object.waterline);

        // Choose a clear crossing near the stern. Both stations can be
        // reached from the wheel with purely lateral stick movement.
        int best = 10000;
        helm = -1;
        for (int row = 5; row < rows - 5; ++row) {
            const int c = row * columns + midY;
            if (height[c] <= 0) continue;
            int width = 0;
            while (width < 21 && adjacent(c+width, c+width+1) && adjacent(c-width, c-width-1)
                   && std::abs(height[c+width+1] - height[c]) < .16f * beam
                   && std::abs(height[c-width-1] - height[c]) < .16f * beam) ++width;
            if (width < 13) continue;
            // Leave floor behind the helm so a raised stern fitting can't hide
            // the walker from the chase camera when the player first steps off.
            int clear = 0;
            while (clear < 4 && std::abs(height[c - (clear + 1) * columns] - height[c]) <= .108f * beam)
                ++clear;
            const int score = std::abs(row - (midX - 32)) + 3 * std::max(0, 19 - width) + 5 * (4 - clear);
            if (score >= best) continue;
            best = score;
            helm = c;
            const int span = std::min(width-2, 17);
            stations[0] = {xy(c+span), height[c+span]};
            stations[1] = {xy(c-span), height[c-span]};
        }
        if (helm < 0) throw std::runtime_error("no walkable deck crossing on water object");
        cell = helm;
        point = {xy(cell), height[cell]};

        // A single flood fill gives every reachable cell a finite, downhill
        // route in edge count back to the helm. Never cross an open gap.
        parent.fill(-1);
        std::vector<int> queue{helm};
        parent[helm] = helm;
        for (std::size_t j = 0; j < queue.size(); ++j) {
            const int i = queue[j];
            for (const int k : {i-columns, i+columns, i-1, i+1}) {
                if (!adjacent(i,k) || parent[k] >= 0) continue;
                const auto p = xy(k);
                if (std::abs(p.y - center.y) > lateralLimit(p.x) + .5f*step.y) continue;
                parent[k] = i;
                queue.push_back(k);
            }
        }
        if (trace())
            std::printf("guest deck ready: key=%s cells=%zu helm=%.2f,%.2f,%.2f rail=%.2f scale=%.4f\n",
                        object.key.c_str(), queue.size(), point.x, point.y, point.z,
                        stations[0].y-center.y, scale);
    }

    unsigned flags() const {
        using namespace behavior;
        if (!onFoot) return 0;
        if (returning) return OnDeck | ReturningToHelm;
        unsigned result = OnDeck;
        const float side = point.y - center.y;
        const auto station = glm::vec2(stations[side > 0.f ? 0 : 1]);
        if (glm::distance(glm::vec2(point), station) <= .14f*beam) {
            result |= side > 0.f ? AtPort : AtStarboard;
            if (cooldown <= 0.f) result |= StationReady;
        }
        return result;
    }

    void walk(glm::vec2 delta) {
        const int count = 1 + int(std::max(std::abs(delta.x)/step.x, std::abs(delta.y)/step.y) * 2.f);
        delta /= float(count);
        for (int n = 0; n < count; ++n) {
            // Slide along an edge when one component is obstructed.
            for (int axis = 0; axis < 2; ++axis) {
                auto p = glm::vec2(point);
                p[axis] += delta[axis];
                const float limit = lateralLimit(p.x);
                p.y = std::clamp(p.y, center.y - limit, center.y + limit);
                const int k = at(p);
                if (!adjacent(cell, k) || parent[k] < 0) continue;
                if (k/columns != cell/columns && k%columns != cell%columns) {
                    const int inner = (cell/columns)*columns + k%columns;
                    if (!adjacent(cell, inner) || !adjacent(inner, k)) continue;
                }
                point.x = p.x;
                point.y = p.y;
                cell = k;
            }
        }
    }

    void returnHome(float remaining) {
        while (remaining > 0.f) {
            const int next = parent[cell];
            const auto delta = xy(next) - glm::vec2(point);
            const float distance = glm::length(delta);
            if (distance > remaining) {
                point += glm::vec3(delta * (remaining/distance), 0);
                return;
            }
            point = {xy(next), height[next]};
            remaining -= distance;
            cell = next;
            if (cell == helm) {
                returning = onFoot = false;
                break;
            }
        }
    }

    void advance(const behavior::DeckResult& reply, float dt) {
        using namespace behavior;
        const auto before = glm::vec2(point);
        const auto oldFlags = flags();
        cooldown = std::max(0.f, cooldown - dt);
        if (reply.action == LeaveHelm && !onFoot) onFoot = true;
        if (reply.action == TakeHelm && onFoot) returning = true;
        if (reply.action == UseStation && (oldFlags & StationReady)) {
            cooldown = interval;
            burst = stations[(oldFlags & AtPort) ? 0 : 1];
            ++uses;
        }
        if (returning) returnHome(1.7f * beam * dt);
        else if (onFoot) {
            const glm::vec2 input(reply.walkForward, -reply.walkRight);
            walk(input * (beam * dt / std::max(1.f, glm::length(input))));
            point.z += (height[cell] - point.z) * std::min(1.f, dt * 19.f);
        }
        focus = std::clamp(focus + dt * (onFoot ? 3.2f : -2.6f), 0.f, 1.f);
        const auto moved = glm::vec2(point) - before;
        if (glm::length(moved) < .001f || !g_psw) return;
        auto* actor = sly3::PloSly3(g_psw);
        if (!actor || !actor->fInWorld) return;
        auto actual = PosAloCenter(static_cast<ALO*>(actor));
        // The native walk cycle runs on the isolated world's flat collision
        // pad. Keep it well inside that pad even during long repeated turns.
        if (std::hypot(actual.x, actual.y) > 5000.f) {
            if (auto* stepActor = PstepFromLo(actor)) {
                actual.x = actual.y = 0.f;
                SetStepPos(stepActor, actual);
            }
        }
        const auto aim = glm::vec2(actual) + glm::normalize(moved) * 120.f;
        const float goal[3] = {aim.x, aim.y, 0.f};
        sly3::ActorWalkToward3(actor, goal, .55f, false);
    }

    void effects(SCENEGLOBSET& draw, const glm::mat4& hull) const {
        // Only negotiated decks have these three batches, just before wake.
        const auto first = draw.amatGlob.size() - 4;
        for (int i = 0; i < 2; ++i) {
            draw.afVisible[first+i] = onFoot && !returning;
            const float radius = beam * (cooldown > 0.f ? .062f : .103f);
            draw.amatGlob[first+i] = glm::scale(glm::translate(hull, stations[i] + glm::vec3(0,0,.026f*beam)), glm::vec3(radius));
        }
        const float phase = (interval - cooldown) / interval;
        const float side = burst.y > center.y ? 1.f : -1.f;
        const auto offset = glm::vec3(0,side*(.4f + phase*.79f),.15f + .46f * std::sin(phase * 3.141593f));
        draw.afVisible[first+2] = cooldown > .1f;
        draw.amatGlob[first+2] = glm::scale(glm::translate(hull, burst + beam*offset),
                                          glm::vec3(beam*(.09f+.45f*phase)));
    }
};

// The live scene owns cached GPU resources. Save only the draw pose, never
// mutate world joints and restore the exact matrices before the next pass.
struct DeckDrawing {
    struct Part {
        std::size_t index;
        glm::vec3 bounds, light;
        float radius, lightRadius, scale;
        std::vector<glm::mat4> transforms;
        std::vector<std::vector<glm::mat4>> bones;
    };
    SCENE& scene;
    std::vector<Part> parts;

    DeckDrawing(SCENE& scene, SW* world, const std::vector<ALO*>& actors, const TestObject& object,
                const glm::mat4& hull) : scene(scene) {
        auto* player = sly3::PloSly3(world);
        if (!player || !player->fInWorld) return;
        const auto& deck = *object.deck;
        const auto actual = PosAloCenter(static_cast<ALO*>(player));
        const auto place = glm::translate(glm::scale(glm::translate(hull, deck.point), glm::vec3(deck.scale)),
                                          glm::vec3(-actual.x, -actual.y, 0));
        for (std::size_t i = 0; i < actors.size() && i < scene.aglobset.size(); ++i) {
            if (!actors[i] || (actors[i] != player && !FLoInParentChain(actors[i], player))) continue;
            auto& g = scene.aglobset[i];
            if (g.amatGlob.empty()) continue;
            parts.push_back({i, g.posBounds, g.posLight, g.sBoundsRadius, g.sRadiusLight, g.sDrawScale,
                             g.amatGlob, g.aamatBone});
            for (auto& m : g.amatGlob) m = place * m;
            for (auto& group : g.aamatBone) for (auto& m : group) m = place * m;
            g.posBounds = glm::vec3(place * glm::vec4(g.posBounds, 1));
            g.posLight = glm::vec3(place * glm::vec4(g.posLight, 1));
            g.sBoundsRadius *= deck.scale;
            g.sRadiusLight *= deck.scale;
            g.sDrawScale *= deck.scale;
        }
        if (trace())
            std::printf("guest deck draw: frame=%d key=%s actor=%d parts=%zu world=%.2f,%.2f,%.2f scale=%.4f\n",
                        g_iframeMain, object.key.c_str(), player->oid, parts.size(),
                        place[3].x + place[0].x*actual.x + place[1].x*actual.y,
                        place[3].y + place[0].y*actual.x + place[1].y*actual.y,
                        place[3].z + place[0].z*actual.x + place[1].z*actual.y, deck.scale);
    }

    ~DeckDrawing() {
        for (auto& part : parts) {
            auto& g = scene.aglobset[part.index];
            g.posBounds = part.bounds;
            g.posLight = part.light;
            g.sBoundsRadius = part.radius;
            g.sRadiusLight = part.lightRadius;
            g.sDrawScale = part.scale;
            g.amatGlob.swap(part.transforms);
            g.aamatBone.swap(part.bones);
        }
    }
};
