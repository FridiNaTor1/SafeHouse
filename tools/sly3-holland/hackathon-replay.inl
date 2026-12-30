// Optional Holland replay driver. Included only in the QA build of hackgame3.cpp.
// Reads the PAL job and the active board. Its only output is two sticks per seat.
LO* PloJobScpt();

namespace hackathon_replay
{
int Board()
{
    static const bool enabled = std::getenv("SLY3_HACKATHON_REPLAY") != nullptr;
    if (!enabled || g_disc.Region() != DISCREGION::Europe) return 0;
    LO* job = PloJobScpt();
    const CRef* value = job ? job->pframe->PrefFindBinding(SYMID(1946), 0) : nullptr;
    if (!value || value->m_tagk != TAGK_S32 || value->m_n < 0 || value->m_n > 5) return 0;
    return value->m_n + 1;
}

// Project the world direction onto the camera's right and forward axes.
void Stick(glm::vec2 direction, glm::vec2 facing, float* axes)
{
    axes[0] = direction.x * facing.y - direction.y * facing.x;
    axes[1] = glm::dot(direction, facing);
}

void Aim(int board, LO* ship, const glm::vec3& pos, float axes[4])
{
    if (board < 3 || HackShip3State(ship) != 1 || s_cExitOpen > 0) return;
    const auto* bossRef = PloJobScpt()->pframe->PrefFindBinding(SYMID(5015), 0);
    const LO* boss = bossRef && bossRef->m_tagk == TAGK_Basic
                         ? dynamic_cast<const LO*>(bossRef->m_pbasic) : nullptr;
    const int bossId = HackIds().oidBoss;
    if (board == 6 && (!boss || boss->oid != bossId)) return;

    const int side = HackSide3(ship);
    float best = 1e30f;
    glm::vec2 target(0.f);
    for (LO* enemy : g_psw->mpcidaplo[S3CID(0x49)])
    {
        if (!enemy->fInWorld || (enemy->oid == bossId && enemy != boss) || HackSide3(enemy) == side) continue;
        int hp = 0;
        if (!FHackHp3(enemy, false, &hp) || hp <= 0) continue;
        const glm::vec3 delta = PosAloCenter(static_cast<ALO*>(enemy)) - pos;
        const glm::vec2 xy(delta);
        // Prefer the registered boss, except when an escort is less than half as far away.
        const float distance = glm::dot(xy, xy) * (board == 6 && enemy == boss ? .25f : 1.f);
        if (std::fabs(delta.z) > 160.f || distance < 1.f || distance >= best) continue;
        best = distance;
        target = xy;
    }
    const glm::vec2 facing(g_cm.mat[0]);
    if (best < 1e30f && glm::length(facing) >= .001f)
        Stick(glm::normalize(target), glm::normalize(facing), axes + 2);
}

struct Threat { glm::vec2 offset, velocity; bool projectile; };

void Penalty(const Threat& threat, glm::vec2 last, glm::vec2 next, float start, float end, bool late, float& score)
{
    glm::vec2 gap = next - threat.offset - threat.velocity * end;
    if (late && threat.projectile)
    {
        // Fast projectiles can cross a ship between two prediction samples.
        const glm::vec2 from = last - threat.offset - threat.velocity * start;
        const glm::vec2 step = gap - from;
        const float hit = std::clamp(-glm::dot(from, step) / std::max(.001f, glm::dot(step, step)), 0.f, 1.f);
        gap = from + step * hit;
    }
    const float distance = glm::length(gap);
    const float radius = threat.projectile ? 160.f : 190.f;
    const float risk = std::max(0.f, 1.f - distance / radius);
    score += 340.f * risk * risk / (1.f + 5.f * end);
    if (distance < 65.f) score += 115.f;
}

// Compare 16 directions and neutral using the native ship's stick response.
bool Steer(int board, int seat, int frame, LO* ship, const glm::vec3& pos, glm::vec2 goal, float axes[4])
{
    if (!board || frame < 43590 || s_cExitOpen > 0 || HackShip3State(ship) != 1) return false;
    glm::vec2 facing(g_cm.mat[0]);
    if (glm::length(facing) < .001f) return false;
    facing = glm::normalize(facing);
    const int side = HackSide3(ship);
    const glm::vec2 origin(pos), velocity(VelAloPos(static_cast<ALO*>(ship)));
    std::vector<Threat> threats;
    for (int id : {S3CID(0x49), S3CID(0x4A)})
    {
        for (LO* obj : g_psw->mpcidaplo[id])
        {
            if (!obj->fInWorld || HackSide3(obj) == side) continue;
            const auto body = static_cast<ALO*>(obj);
            const glm::vec3 offset = PosAloCenter(body) - pos;
            if (std::fabs(offset.z) > 140.f || glm::length(offset) > 1550.f) continue;
            int hp = 0;
            if (id == S3CID(0x49) && (!FHackHp3(obj, false, &hp) || hp <= 0)) continue;
            threats.push_back({glm::vec2(offset), glm::vec2(VelAloPos(body)), id == S3CID(0x4A)});
        }
    }
    const bool late = board >= 5;
    if (!late && threats.empty()) return false;
    if (board == 5)
    {
        // Keep the two patrols in opposite corners, away from the core.
        const glm::vec2 path[] = {{639.f, -683.f}, {639.f, -258.f}, {214.f, -683.f}};
        goal = path[(std::max(0, frame - 43620) / 84) % 3];
        if (seat == 0) goal = -goal;
    }
    else if (board == 6)
    {
        const float sign = seat == 0 ? 1.f : -1.f;
        goal = glm::vec2(-sign * 610.f, sign * ((frame / 96) % 2 ? 520.f : 275.f));
    }
    float best = 1e30f;
    glm::vec2 move(0.f);
    for (int k = 0; k <= 16; ++k)
    {
        const float angle = k * .39269908f;
        const glm::vec2 direction = k == 16 ? glm::vec2(0.f) : glm::vec2(std::cos(angle), std::sin(angle));
        float score = 0.f;
        glm::vec2 last(0.f);
        float start = 0.f;
        for (float end : {.05f, .10f, .17f, .24f, .32f, .43f, .55f})
        {
            const float u = (1.f - std::exp(-5.f * end)) * .2f;
            const glm::vec2 next = u * velocity + (late ? 1000.f : 880.f) * (end - u) * direction;
            const glm::vec2 p = origin + next;
            if (board == 5)
            {
                const float inside = std::max(0.f, 560.f - glm::length(p));
                score += .00055f * inside * inside;
            }
            const float edge = std::max(std::fabs(p.x), std::fabs(p.y));
            if (edge > 860.f) score += .0009f * (edge - 860.f) * (edge - 860.f);
            if (std::fabs(p.x) < 270.f && std::fabs(p.y) < 140.f) score += 2.4f;
            if (end > .54f) score += glm::length(p - goal) * .008f;
            for (const Threat& threat : threats)
                Penalty(threat, last, next, start, end, late, score);
            last = next;
            start = end;
        }
        if (score < best) { best = score; move = direction; }
    }
    Stick(move, facing, axes);
    return true;
}
} // namespace hackathon_replay
