#pragma once
#include "host.h"
#include <unordered_map>
#include <vector>

namespace slyforge::library { struct Package; }
namespace slyforge::commands {
struct Session;
namespace actorBinding {
struct Key {
    int32_t record, oid, oidInstance;
    int id() const { return oidInstance == -1 ? oid : oidInstance; }
};
struct Notice { Key key; float radiusCm; };
struct Snapshot {
    float x,y,z;
    int32_t hp,hpMax,active,guard,targetOid,alert;
};
static_assert(sizeof(Key)==12 && sizeof(Notice)==16 && sizeof(Snapshot)==36);

struct Rule {
    int group{}, cid{}, sourceGroup{};
    bool added{};
};
using Rules = std::unordered_map<int,Rule>;
class Store {
public:
    // Only the verified package can supply this immutable per-world grant.
    // Code reload retains it, while Session drops every pending ticket.
    void bind(const library::Package&, int record);
    Status query(Session&, uint32_t, const void*, uint32_t, void*, uint32_t);
    Status prepare(Session&, uint32_t, const void*, uint32_t, uint32_t, std::vector<uint8_t>&);
    Status commit(Session&, uint32_t, const std::vector<uint8_t>&, uint64_t);
private:
    struct Action;
    Status resolve(Session&, Key, Snapshot*, Action*);
    Rules rules;
    int record{-1};
    uint32_t serial{};
};
}
}
