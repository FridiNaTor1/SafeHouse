#pragma once

// The Studio level grid uses integer cells. Keep this traversal in sync with
// LevelNpcPaths.Clear so a saved route means the same thing during F5.
#include <nlohmann/json.hpp>
#include <array>
#include <cmath>
#include <string>
#include <vector>

namespace level_npcs {
constexpr int gridSize = 64;
constexpr size_t maxActors = 16, maxStops = 32;

struct Cell {
    int x = 0, y = 0;
    bool operator==(const Cell&) const = default;
};
struct Patrol {
    int id = 0;
    std::string kind;
    std::vector<Cell> path; // Includes the actor's own start cell.
};
struct Plan {
    std::vector<Patrol> actors;
    std::array<bool, gridSize * gridSize> ground{};
};

template<class Ground>
bool clearSegment(Cell a, Cell b, Ground ground)
{
    const int dx = std::abs(b.x - a.x), dy = std::abs(b.y - a.y);
    const int sx = (a.x < b.x) - (b.x < a.x), sy = (a.y < b.y) - (b.y < a.y);
    int nx = dy, ny = dx;
    while (a != b) {
        const bool horizontal = nx <= ny, vertical = ny <= nx;
        // An exact corner touches both side cells, even on the way back.
        if (horizontal && vertical && (!ground(a.x + sx, a.y) || !ground(a.x, a.y + sy))) return false;
        if (horizontal) { a.x += sx; nx += 2 * dy; }
        if (vertical) { a.y += sy; ny += 2 * dx; }
        if (!ground(a.x, a.y)) return false;
    }
    return true;
}

template<class Ground>
bool validate(const nlohmann::json& npcs, Ground ground, Plan& out, std::string& error,
              int spawnX = -1, int spawnY = -1)
{
    using Json = nlohmann::json;
    auto fail = [&](const char* reason) { error = reason; return false; };
    auto integer = [](const Json& value, int lo, int hi) {
        return value.is_number_integer() && value >= lo && value <= hi;
    };
    auto cell = [&](const Json& value, Cell& c) {
        if (!value.contains("x") || !value.contains("y") ||
            !integer(value["x"], 0, gridSize - 1) || !integer(value["y"], 0, gridSize - 1)) return false;
        c = {value["x"].get<int>(), value["y"].get<int>()};
        return ground(c.x, c.y);
    };
    Plan plan;
    if (!npcs.is_array() || npcs.size() > maxActors) return fail("Expected up to 16 NPCs.");
    for (const auto& actor : npcs) {
        Cell home;
        if (actor.size() != 5 || !actor.contains("id") || !integer(actor["id"], 1, 2147483647) ||
            !actor.contains("kind") || !actor.contains("route") || !cell(actor, home))
            return fail("Each NPC needs an ID, type, route and a start on land.");
        if (actor["kind"] != "guard" && actor["kind"] != "endo" && actor["kind"] != "ecto")
            return fail("Unsupported NPC type.");
        if (home == Cell{spawnX, spawnY}) return fail("NPC starts on the player's spawn.");
        const int id = actor["id"].get<int>();
        for (const auto& other : plan.actors)
            if (other.id == id || other.path.front() == home) return fail("Duplicate NPC ID or start cell.");
        const auto& route = actor["route"];
        if (!route.is_array() || route.size() > maxStops) return fail("Expected up to 32 stops per NPC.");
        Patrol patrol{id, actor["kind"].get<std::string>(), {home}};
        for (const auto& stop : route) {
            Cell target;
            if (stop.size() != 2 || !cell(stop, target) || target == patrol.path.back() ||
                !clearSegment(patrol.path.back(), target, ground))
                return fail("NPC route has a repeated stop or crosses a gap, water or a crate.");
            patrol.path.push_back(target);
        }
        plan.actors.push_back(std::move(patrol));
    }
    if (!plan.actors.empty())
        for (int i = 0; i < gridSize * gridSize; ++i)
            plan.ground[i] = ground(i % gridSize, i / gridSize);
    out = std::move(plan);
    return true;
}
} // namespace level_npcs
