// Bentley's Hackpack physics: unit tests on synthetic scenes (no game data). ctest: bentley-physics.
#include <cstdio>
#include <cstdlib>

#include "bphys.h"

using namespace bphys;

static int g_fail = 0;
#define CHECK(c, ...)                                                   \
    do {                                                                \
        if (!(c)) {                                                     \
            std::printf("FAIL %s:%d: %s: ", __FILE__, __LINE__, #c);    \
            std::printf(__VA_ARGS__);                                   \
            std::printf("\n");                                          \
            ++g_fail;                                                   \
        }                                                               \
    } while (0)

static BodyCinfo fixedBox(const Vec3& pos, const Vec3& half, float friction = 0.5f, float restitution = 0.4f) {
    BodyCinfo c;
    c.name = "floor", c.shape = std::make_shared<BoxShape>(half, 0.0f), c.position = pos;
    c.material.friction = friction, c.material.restitution = restitution;
    return c;
}
static BodyCinfo ball(const Vec3& pos, float r = 0.5f, float mass = 5) {
    BodyCinfo c;
    c.name = "ball", c.shape = std::make_shared<SphereShape>(r), c.position = pos;
    c.motion = MotionType::SphereInertia, c.quality = Quality::Moving, c.mass = mass;
    const float ii = 1 / (0.4f * mass * r * r);
    c.inertiaInvLocal = {ii, ii, ii};
    c.angularDamping = 0, c.deactivationClass = 2;
    return c;
}
static std::shared_ptr<MeshShape> gridMesh(int n, float cell, float y) {  // n x n quads, 2 triangles each, CCW from above
    auto m = std::make_shared<MeshShape>();
    for (int z = 0; z <= n; ++z)
        for (int x = 0; x <= n; ++x) m->verts.push_back({(x - n / 2.0f) * cell, y, (z - n / 2.0f) * cell});
    for (int z = 0; z < n; ++z)
        for (int x = 0; x < n; ++x) {
            const uint32_t a = uint32_t(z * (n + 1) + x), b = a + 1, c = a + uint32_t(n + 1), d = c + 1;
            m->tris.insert(m->tris.end(), {a, c, b, b, c, d});
        }
    m->build();
    return m;
}

static void testFreeFall() {
    World w;
    const BodyId b = w.addBody(ball({0, 100, 0}));
    w.body(b)->deactivationClass = 0;
    const float dt = 1.0f / 60;
    float v = 0, y = 100;
    for (int i = 0; i < 120; ++i) {
        w.step(dt);
        v += -9.8f * dt, y += v * dt;
    }
    CHECK(std::fabs(w.body(b)->linVel.y - v) < 1e-4f, "v %f vs %f", w.body(b)->linVel.y, v);
    CHECK(std::fabs(w.body(b)->xf.t.y - y) < 1e-3f, "y %f vs %f", w.body(b)->xf.t.y, y);
}

static void testRestAndSleep() {
    World w;
    w.addBody(fixedBox({0, -1, 0}, {10, 1, 10}));
    const BodyId b = w.addBody(ball({0, 0.6f, 0}));
    for (int i = 0; i < 240; ++i) w.step(1.0f / 60);
    const Body& bb = *w.body(b);
    CHECK(std::fabs(bb.xf.t.y - 0.5f) < 0.02f, "rest height %f", bb.xf.t.y);
    CHECK(std::fabs(bb.linVel.y) < 0.05f, "rest velocity %f", bb.linVel.y);
    CHECK(!bb.active, "a resting ball sleeps");
    w.setLinearVelocity(b, {1, 0, 0});
    CHECK(w.body(b)->active, "setLinearVelocity wakes");
}

static void testBounce() {
    World w;
    w.addBody(fixedBox({0, -1, 0}, {10, 1, 10}, 0.5f, 1.0f));
    BodyCinfo c = ball({0, 5.5f, 0});
    c.material.restitution = 0.64f;  // combined e = sqrt(0.64 * 1) = 0.8
    const BodyId b = w.addBody(c);
    float peak = 0, prev = 0;
    bool bounced = false;
    for (int i = 0; i < 300; ++i) {
        w.step(1.0f / 60);
        const float vy = w.body(b)->linVel.y;
        if (prev < 0 && vy > 0) bounced = true;
        if (bounced) peak = std::max(peak, w.body(b)->xf.t.y - 0.5f);
        if (bounced && vy < 0 && prev > 0) break;
        prev = vy;
    }
    // drop height 5 -> rebound about e^2 * 5 = 3.2 (time stepping costs a little)
    CHECK(bounced && peak > 2.9f && peak < 3.4f, "rebound peak %f", peak);
}

static void testRollIncline() {
    // a 20 degree slope as a rotated box; a rolling ball accelerates at 5/7 g sin(theta)
    World w;
    const float th = 20 * 3.14159265f / 180;
    BodyCinfo slope = fixedBox({0, 0, 0}, {50, 1, 5}, 1.0f, 0);
    slope.rotation = axisAngle({0, 0, 1}, -th);
    w.addBody(slope);
    const Vec3 up = rotate(slope.rotation, {0, 1, 0});
    BodyCinfo c = ball(up * 1.5f, 0.5f);
    c.material.friction = 1.0f, c.material.restitution = 0;
    const BodyId b = w.addBody(c);
    for (int i = 0; i < 30; ++i) w.step(1.0f / 60);  // settle onto the slope
    const Vec3 down = rotate(slope.rotation, {1, 0, 0});
    const float v0 = dot(w.body(b)->linVel, down);
    for (int i = 0; i < 60; ++i) w.step(1.0f / 60);
    const float a = (dot(w.body(b)->linVel, down) - v0) / 1.0f;
    const float expect = 5.0f / 7.0f * 9.8f * std::sin(th);
    CHECK(std::fabs(a - expect) < 0.05f * expect, "rolling acceleration %f vs %f", a, expect);
}

static void testSlideFriction() {
    World w;
    w.addBody(fixedBox({0, -1, 0}, {50, 1, 50}, 0.5f, 0));
    BodyCinfo c;
    c.shape = std::make_shared<BoxShape>(Vec3{0.5f, 0.5f, 0.5f}, 0.0f);
    c.motion = MotionType::BoxInertia, c.quality = Quality::Moving, c.mass = 1, c.position = {0, 0.5f, 0};
    c.inertiaInvLocal = {6, 6, 6}, c.material.friction = 0.5f, c.material.restitution = 0, c.deactivationClass = 0;
    const BodyId b = w.addBody(c);
    for (int i = 0; i < 20; ++i) w.step(1.0f / 60);
    w.setLinearVelocity(b, {5, 0, 0});
    for (int i = 0; i < 30; ++i) w.step(1.0f / 60);
    const float v = w.body(b)->linVel.x;
    const float expect = 5 - 0.5f * 9.8f * 0.5f;  // mu g t, mu = sqrt(0.5 * 0.5)
    CHECK(std::fabs(v - expect) < 0.15f, "slide velocity %f vs %f", v, expect);
    CHECK(std::fabs(w.body(b)->xf.t.y - 0.5f) < 0.02f, "box height %f", w.body(b)->xf.t.y);
}

static void testQueries() {
    World w;
    w.addBody(fixedBox({0, 0, 0}, {1, 1, 1}));
    BodyCinfo s;
    s.shape = std::make_shared<SphereShape>(1.0f), s.position = {10, 0, 0};
    w.addBody(s);
    BodyCinfo m;
    m.shape = gridMesh(8, 2, -5), m.name = "mesh";
    w.addBody(m);
    std::vector<Vec3> cube;
    std::vector<float> planes;
    BoxShape({1, 1, 1}, 0).polytope(cube, planes);
    BodyCinfo cv;
    cv.shape = std::make_shared<ConvexVerticesShape>(cube, planes, 0.0f), cv.position = {0, 0, 10};
    w.addBody(cv);
    RayHit h;
    CHECK(w.castRay({-5, 0, 0}, {5, 0, 0}, h) && h.body == 0 && std::fabs(h.fraction - 0.4f) < 1e-5f && h.normal.x < -0.99f, "ray box %f", h.fraction);
    CHECK(w.castRay({20, 0, 0}, {0, 0, 0}, h) && std::fabs(h.fraction - 0.45f) < 1e-5f && h.normal.x > 0.99f, "ray sphere %f", h.fraction);
    CHECK(w.castRay({3, 0, 3}, {3, -10, 3}, h) && h.body == 2 && std::fabs(h.fraction - 0.5f) < 1e-5f && h.normal.y > 0.99f, "ray mesh %f", h.fraction);
    CHECK(w.castRay({0, 0, 20}, {0, 0, 0}, h) && h.body == 3 && std::fabs(h.fraction - 0.45f) < 1e-5f, "ray convex %f", h.fraction);
    CastHit ch;
    SphereShape probe(0.5f);
    Transform from;
    from.t = {3, 5, 3};
    CHECK(w.linearCast(probe, from, {3, -10, 3}, ch) && ch.body == 2 && std::fabs(ch.fraction - 9.5f / 15) < 1e-3f, "linear cast %f", ch.fraction);
    // mesh tree vs brute force
    const auto& mesh = static_cast<const MeshShape&>(*w.body(2)->shape);
    Aabb q{{-3, -6, -1}, {1, -4, 2}};
    size_t viaTree = 0, brute = 0;
    mesh.query(q, [&](uint32_t) { ++viaTree; });
    for (uint32_t t = 0; t < mesh.triangleCount(); ++t) {
        Aabb tb;
        for (int k = 0; k < 3; ++k) tb.add(mesh.verts[mesh.tris[t * 3 + k]]);
        brute += tb.overlaps(q);
    }
    CHECK(viaTree == brute && brute > 0, "mesh query %zu vs %zu", viaTree, brute);
}

static void testFrameSubsteps() {
    World w;
    w.addBody(ball({0, 10, 0}));
    w.stepFrame(1.0f / 60);
    CHECK(w.stepCount() == 1, "1/60 -> %llu steps", (unsigned long long)w.stepCount());
    w.stepFrame(0.1f);
    CHECK(w.stepCount() == 3, "0.1 -> 2 more steps (%llu)", (unsigned long long)w.stepCount());
    w.stepFrame(1e-6f);
    CHECK(w.stepCount() == 3, "tiny frames are skipped");
}

static void testTriggerAndFilter() {
    World w;
    BodyCinfo t = fixedBox({0, 0, 0}, {1, 1, 1});
    t.trigger = true, t.name = "trigger";
    const BodyId tid = w.addBody(t);
    BodyCinfo c = ball({-3, 0, 0});
    c.gravityFactor = 0, c.linearVelocity = {6, 0, 0}, c.deactivationClass = 0;
    const BodyId b = w.addBody(c);
    int entered = 0, left = 0;
    w.onTrigger = [&](BodyId tr, BodyId o, TriggerEvent e) {
        CHECK(tr == tid && o == b, "trigger ids");
        (e == TriggerEvent::Entered ? entered : left)++;
    };
    for (int i = 0; i < 90; ++i) w.step(1.0f / 60);
    CHECK(entered == 1 && left == 1, "trigger events %d %d", entered, left);
    CHECK(std::fabs(w.body(b)->linVel.x - 6) < 1e-4f, "triggers do not push (%f)", w.body(b)->linVel.x);
    GroupFilter f;
    f.disableCollisionsBetween(1, 2);
    CHECK(!f.isCollisionEnabled(GroupFilter::calcFilterInfo(1), GroupFilter::calcFilterInfo(2)), "layer off");
    CHECK(f.isCollisionEnabled(GroupFilter::calcFilterInfo(1), GroupFilter::calcFilterInfo(3)), "layer on");
    CHECK(!f.isCollisionEnabled(GroupFilter::calcFilterInfo(3, 7, 1, 2), GroupFilter::calcFilterInfo(3, 7, 2, 0)), "same group, ignored sub id");
    CHECK(f.isCollisionEnabled(GroupFilter::calcFilterInfo(3, 7, 1, 3), GroupFilter::calcFilterInfo(3, 7, 2, 0)), "same group, other sub id");
}

static void testToi() {
    World w;
    const BodyId wall = w.addBody(fixedBox({0, 0, 0}, {0.05f, 5, 5}));  // a thin wall
    BodyCinfo c = ball({-5, 0, 0}, 0.25f);
    c.gravityFactor = 0, c.linearVelocity = {120, 0, 0}, c.deactivationClass = 0, c.material.restitution = 1;
    const BodyId b = w.addBody(c);
    int impacts = 0;
    w.onToiContact = [&](BodyId moving, BodyId fixed) {
        CHECK(moving == b && fixed == wall, "continuous contact bodies %u and %u", moving, fixed);
        ++impacts;
    };
    for (int i = 0; i < 3; ++i) w.step(1.0f / 60);
    CHECK(w.body(b)->xf.t.x < 0, "no tunnelling (x %f)", w.body(b)->xf.t.x);
    CHECK(w.manifolds().empty(), "the ball separated from the wall within the impact step");
    CHECK(impacts == 1, "continuous contact count %d", impacts);
}

static void testBulletThroughTriangleSkin() {
    WorldCinfo info;
    info.gravity = {};
    World w(info);
    BodyCinfo floor;
    floor.shape = gridMesh(2, 1, 0);
    const BodyId surface = w.addBody(floor);

    // On the first frame there is no manifold yet, the sphere overlaps the
    // front of the triangle, and the far endpoint clears the back of it.
    BodyCinfo c = ball({0.1f, 0.07f, 0}, 0.1f);
    c.quality = Quality::Bullet;
    c.allowedPenetrationDepth = 0.04f;
    c.linearVelocity = {0, -10, 0};
    const BodyId bullet = w.addBody(c);
    int impacts = 0;
    w.onToiContactPoint = [&](const ContactEvent& impact, const Transform&) {
        CHECK(impact.a == bullet && impact.b == surface && impact.normal.y > 0.99f && impact.impulse > 0,
              "reports the resolved front-face impact");
        CHECK(w.body(bullet)->xf.t.y > 0 && w.body(bullet)->xf.t.y < c.position.y,
              "listener sees the body at the impact");
        ++impacts;
    };
    w.stepFrame(1.0f / 15);
    CHECK(impacts == 1, "continuous contact count %d", impacts);
    CHECK(w.body(bullet)->xf.t.y > 0 && w.body(bullet)->linVel.y > 0,
          "bullet bounces before its full step ends");
}

static void testCharacterCapsuleWall() {
    // the System Cracker ship (CHARACTER capsule, no rotation, snapped to the floor height and given its velocity
    // every frame, starting at 20 m/s): a 45 degree mesh wall stops it (no tunnelling at 20 m/s) and it slides along the wall
    World w;
    BodyCinfo floor;
    floor.shape = gridMesh(40, 2, 0);
    floor.material.friction = 0;  // the arena kit's (RPCS3: the ship's contacts have friction 0)
    w.addBody(floor);
    auto wall = std::make_shared<MeshShape>();  // the plane x + z = 10, facing the origin, 0..6 m high
    for (float y : {0.0f, 6.0f})
        for (float t : {-30.0f, 30.0f}) wall->verts.push_back({5 + t, y, 5 - t});
    wall->tris = {0, 2, 1, 1, 2, 3};
    wall->build();
    BodyCinfo wb;
    wb.shape = wall;
    wb.material.friction = 0;
    w.addBody(wb);
    BodyCinfo c;
    c.shape = std::make_shared<CapsuleShape>(Vec3{0, 0.5f, 0}, Vec3{0, 4.0f, 0}, 1.5f);
    c.motion = MotionType::SphereInertia, c.quality = Quality::Character, c.mass = 1, c.inertiaInvLocal = {2.5f, 2.5f, 2.5f};
    c.maxAngularVelocity = 0, c.gravityFactor = 9.75f, c.allowedPenetrationDepth = 0.01f;
    c.material.friction = 0.1f, c.material.restitution = 0.4f;
    c.position = {0, 1.0f, 0};
    const BodyId s = w.addBody(c);
    const Vec3 dir = normalized(Vec3{1, 0, 0.2f});  // into the wall, at an angle
    w.setLinearVelocity(s, dir * 20);
    for (int i = 0; i < 90; ++i) {
        Transform x = w.body(s)->xf;
        x.t.y = 1.0f, x.r = Quat{};
        w.setTransform(s, x);
        // the game's control: the velocity the step left, accelerated towards the stick's
        const Vec3 vh{w.body(s)->linVel.x, 0, w.body(s)->linVel.z};
        Vec3 dv = dir * 20 - vh;
        if (len(dv) > 25.0f / 30) dv = normalized(dv) * (25.0f / 30);
        w.setLinearVelocity(s, {vh.x + dv.x, w.body(s)->linVel.y, vh.z + dv.z});
        w.stepFrame(1.0f / 30);
    }
    const Vec3 p = w.body(s)->xf.t;
    CHECK(p.x + p.z < 10 - 1.5f + 0.05f, "capsule stays in front of the wall (x + z = %f)", p.x + p.z);
    CHECK(p.x - p.z > 20, "capsule slides along the wall (x - z = %f)", p.x - p.z);
    CHECK(std::fabs(p.y - 1.0f) < 0.2f, "capsule height %f", p.y);
}

static void testMeshWelding() {
    // a ball rolling over many triangle edges keeps a smooth height (no internal-edge bumps)
    World w;
    BodyCinfo m;
    m.shape = gridMesh(20, 1, 0), m.material.friction = 1, m.material.restitution = 0;
    w.addBody(m);
    BodyCinfo c = ball({-8, 0.5f, -0.3f}, 0.5f);
    c.linearVelocity = {6, 0, 0.5f}, c.material.restitution = 0, c.material.friction = 1;
    const BodyId b = w.addBody(c);
    float maxVy = 0;
    for (int i = 0; i < 90; ++i) {
        w.step(1.0f / 60);
        if (i > 20) maxVy = std::max(maxVy, std::fabs(w.body(b)->linVel.y));
    }
    CHECK(maxVy < 0.02f, "vertical velocity while rolling %f", maxVy);
    CHECK(std::fabs(w.body(b)->xf.t.y - 0.5f) < 0.02f, "rolling height %f", w.body(b)->xf.t.y);
}

static void testBoxStack() {
    World w;
    w.addBody(fixedBox({0, -1, 0}, {10, 1, 10}));
    BodyCinfo c;
    c.shape = std::make_shared<BoxShape>(Vec3{0.5f, 0.5f, 0.5f}, 0.0f);
    c.motion = MotionType::BoxInertia, c.quality = Quality::Moving, c.mass = 1, c.inertiaInvLocal = {6, 6, 6};
    c.material.restitution = 0;
    c.position = {0, 0.55f, 0};
    const BodyId b1 = w.addBody(c);
    c.position = {0.1f, 1.65f, 0};
    const BodyId b2 = w.addBody(c);
    for (int i = 0; i < 180; ++i) w.step(1.0f / 60);
    CHECK(std::fabs(w.body(b1)->xf.t.y - 0.5f) < 0.03f && std::fabs(w.body(b2)->xf.t.y - 1.5f) < 0.05f, "stack %f %f",
          w.body(b1)->xf.t.y, w.body(b2)->xf.t.y);
    CHECK(std::fabs(w.body(b2)->xf.r.w) > 0.999f, "the top box stays upright (w %f)", w.body(b2)->xf.r.w);
}

static void testHavokSolverRules() {
    // measured on the game (notes/PHYSICS.md 2): a ball resting under a strong gravity factor does not bounce, a
    // deep penetration recovers gently, a new impact bounces with restitution x (approach + the step's gravity)
    {
        World w;
        w.addBody(fixedBox({0, -1, 0}, {50, 1, 50}));
        BodyCinfo c = ball({0, 2.7357f, 0}, 2.7357f);
        c.gravityFactor = 9.75f, c.material.restitution = 0.4f;
        const BodyId b = w.addBody(c);
        w.setGravity({0, -19.6f, 0});
        for (int i = 0; i < 30; ++i) w.step(1.0f / 30);
        CHECK(std::fabs(w.body(b)->linVel.y) < 0.05f, "resting ball vy %f", w.body(b)->linVel.y);
        CHECK(std::fabs(w.body(b)->xf.t.y - 2.7357f) < 0.02f, "resting ball y %f", w.body(b)->xf.t.y);
    }
    {
        World w;
        w.addBody(fixedBox({0, -1, 0}, {50, 1, 50}));
        BodyCinfo c = ball({0, 0.6f, 0}, 2.7357f);  // 2.1 m deep
        const BodyId b = w.addBody(c);
        w.step(1.0f / 30);  // no contact yet (collide runs after integrate)
        w.step(1.0f / 30);
        const float up = (w.body(b)->xf.t.y - 0.6f) / (2 / 30.0f);
        CHECK(w.body(b)->linVel.y < 1.2f && w.body(b)->xf.t.y < 0.7f, "deep push-out v %f y %f (avg %f)", w.body(b)->linVel.y, w.body(b)->xf.t.y, up);
    }
    {
        // gravityFactor 9.75 x 19.6: dropped from 0.2 m above the floor the ball lands within a step at 6.4 m/s
        // and the step after leaves at 0.4 x 6.4 m/s (the game: 5.18, notes/PHYSICS.md 5)
        World w;
        w.addBody(fixedBox({0, -1, 0}, {50, 1, 50}));
        BodyCinfo c = ball({0, 2.7357f + 0.2047f, 0}, 2.7357f);
        c.gravityFactor = 9.75f, c.material.restitution = 0.4f;
        const BodyId b = w.addBody(c);
        w.setGravity({0, -19.6f, 0});
        w.step(1.0f / 30);
        w.step(1.0f / 30);
        CHECK(w.body(b)->linVel.y > 2.0f && w.body(b)->linVel.y < 3.0f, "bounce vy %f", w.body(b)->linVel.y);
    }
    {
        // the welding code of a flat grid's inner edges is 15 (coplanar), of its rim 30 (open)
        auto m = gridMesh(2, 1, 0);
        int flat = 0, open = 0;
        for (uint32_t t = 0; t < m->triangleCount(); ++t)
            for (int e = 0; e < 3; ++e) (m->weldCode(t, e) == 15 ? flat : open) += 1;
        CHECK(flat == 16 && open == 8, "welding codes: %d coplanar, %d open", flat, open);
    }
}

static void testCompoundQueries() {
    auto sphere = std::make_shared<SphereShape>(0.5f);
    auto compound = std::make_shared<CompoundShape>(std::vector<CompoundShape::Child>{
        {sphere, {{}, {-2, 0, 0}}},
        {sphere, {{}, {2, 0, 0}}},
    });
    WorldCinfo ci;
    ci.gravity = {};
    World w(ci);
    BodyCinfo moving;
    moving.shape = compound;
    moving.motion = MotionType::Keyframed;
    const BodyId proxy = w.addBody(moving);
    BodyCinfo trigger = fixedBox({0, 0, 0}, {0.25f, 0.4f, 0.4f});
    trigger.trigger = true;
    const BodyId gap = w.addBody(trigger);
    trigger.position = {2, 0, 0};
    const BodyId touching = w.addBody(trigger);
    const BodyId wall = w.addBody(fixedBox({5, 0, 0}, {0.25f, 1, 1}));

    std::vector<BodyId> overlaps;
    w.getPenetrations(proxy, overlaps);
    CHECK(overlaps == std::vector<BodyId>{touching}, "penetrations use child shapes, including the gap");
    int entered = 0, left = 0;
    w.onTrigger = [&](BodyId zone, BodyId body, TriggerEvent event) {
        CHECK(zone == touching && zone != gap && body == proxy, "trigger reports the parent body");
        if (event == TriggerEvent::Entered) ++entered;
        else ++left;
    };
    w.step(1.0f / 60);
    w.step(1.0f / 60);
    CHECK(entered == 1 && left == 0, "compound trigger events fire once per parent pair");

    CastHit cast;
    CHECK(w.linearCast(*compound, {}, {5, 0, 0}, cast, 0, proxy) && cast.body == wall &&
          std::fabs(cast.fraction - 0.45f) < 1e-4f, "sweep returns the earlier child, fraction %f", cast.fraction);
    RayHit ray;
    CHECK(w.castRay({0, 0, 0}, {4, 0, 0}, ray) && ray.body == proxy && ray.shapeKey == 1 &&
          std::fabs(ray.fraction - 0.375f) < 1e-4f, "ray returns the first child key, fraction %f", ray.fraction);

    w.setPosition(proxy, {0, 0, 4});
    w.step(1.0f / 60);
    CHECK(left == 1, "moving the parent clears overlap");

    w.suspendBody(proxy);
    CHECK(!w.body(proxy) && !w.castRay({0, 0, 4}, {4, 0, 4}, ray), "the inactive body leaves the query world");
    w.restoreBody(proxy, {});
    CHECK(w.body(proxy) && w.body(proxy)->shape == compound, "restoring the proxy retains its id and shape");
    w.step(1.0f / 60);
    CHECK(entered == 2 && left == 1, "restoring at the contact position enters again");
}

static void testSuspendedHinge() {
    WorldCinfo info;
    info.gravity = {};
    World w(info);
    const BodyId parent = w.addBody(fixedBox({0, 0, 0}, {0.25f, 0.25f, 0.25f}));
    const BodyId child = w.addBody(ball({0, 2, 0}));
    w.setLimitedHinge(parent, child, {0, 1, 0}, {0, 0, 1}, 0.5f, 1.0f, 0.1f);

    w.suspendBody(parent);
    w.step(1.0f / 60);
    CHECK(!w.body(parent) && w.body(child), "hinge waits for its suspended parent");

    w.restoreBody(parent, {});
    w.suspendBody(child);
    w.step(1.0f / 60);
    CHECK(w.body(parent) && !w.body(child), "hinge waits for its suspended child");

    w.removeBody(child);
    w.step(1.0f / 60);
}

int main() {
    testFreeFall();
    testRestAndSleep();
    testBounce();
    testRollIncline();
    testSlideFriction();
    testQueries();
    testCompoundQueries();
    testSuspendedHinge();
    testFrameSubsteps();
    testTriggerAndFilter();
    testToi();
    testBulletThroughTriangleSkin();
    testCharacterCapsuleWall();
    testMeshWelding();
    testBoxStack();
    testHavokSolverRules();
    std::printf(g_fail ? "bentley-physics: %d FAILED\n" : "bentley-physics: all passed\n", g_fail);
    return g_fail ? 1 : 0;
}
