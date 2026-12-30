// Included in mod_packages_test.cpp. Use only synthetic clip bodies and
// corrections. Both launcher paths and the actual runtime reader are exercised.
void motionPackages(const World& world) {
    namespace motion = ::sly3::motion;
    using J = nlohmann::json;
    const auto root = world.root / "motions";
    const World w{root, root / "Mods", root / "set.sly3mod"};
    const auto hash = [](const std::string& value) { return cane::sha256Hex(value.data(), value.size()); };
    const auto clip = [&](int id) {
        auto item = J::parse(R"({"v":1,"ticks":60,"slots":3,
            "targets":[{"region":"Europe","world":3,"group":2,"oid":72,"cid":51},
                       {"region":"USA","world":4,"group":5,"oid":73,"cid":51}],
            "tracks":[{"slot":2,"parent":0,"kind":"translation","step":false,
                       "keys":[[0,0,0,0],[60,1,0,0]]}]})");
        item["aseg"] = id;
        item["hash"] = hash("clip" + std::to_string(id));
        item["targets"][0]["owner"] = hash("PAL actor");
        item["targets"][1]["owner"] = hash("USA actor");
        return item;
    };
    const auto path = [](const std::string& id) { return "files/SlyForge/Animations/" + id + "/Motion.json"; };
    const auto meta = [](const std::string& id, int version) {
        auto doc = J::parse(manifest(id));
        doc["category"] = "animation";
        doc["regions"] = J::array({"Europe", "USA"});
        doc["motion_overlay"] = version;
        return doc;
    };
    const auto pack = [&](const std::string& id, const std::string& bytes, int version = 2) {
        return zipOf({{path(id), bytes}, {"mod.json", meta(id, version).dump()}});
    };
    const J set = {{"v", 2}, {"motions", J::array({clip(101), clip(102)})}};
    const std::string good = pack("pair", set.dump());
    motion::active.clear();
    write(w.archive, good);
    const auto pkg = mods::importArchive(w.archive, w.mods, "sly3", "Europe v1.00", 3);
    check(read(pkg.dir / path(pkg.id)) == set.dump() && motion::active.empty(), "verified set installed unchanged");
    check(mods::discover(w.mods / "Packages", "sly3", "Europe v1.00", 3).packages.size() == 1, "PAL discovery");

    // The handheld library stores data packages disabled until the user chooses
    // to activate them. It must not bypass the desktop validator.
    const auto portable = root / "mobile" / "Mods";
    cane::sly3mods::Library library(portable, "USA", 3);
    std::string error;
    check(library.importFile(w.archive, error), "handheld motion import");
    const auto installed = library.list(error);
    check(installed.size() == 1 && !installed.front().enabled && installed.front().compatible, "motion set initially disabled");
    check(library.setEnabled("pair", true, error) && read(portable / "Packages" / "pair" / path("pair")) == set.dump(),
          "handheld motion enable");

    for (const bool pal : {true, false}) {
        motion::active.clear();
        motion::load(pkg, pal ? "Europe" : "USA");
        if (motion::active.size() != 2) throw std::runtime_error("valid motion pair was not loaded");
        const auto& a = motion::active.front();
        const auto& b = motion::active.back();
        check(a.aseg == 101 && b.aseg == 102 && a.setId && a.setId == b.setId &&
              a.target.oid == (pal ? 72 : 73), "both clips select the requested edition");
        int actor = 1, first = 2, second = 3;
        const auto observe = [&](unsigned serial, int* record, int oid, const std::string& bytes) {
            const bool owner = record == &actor;
            motion::observe(serial, a.target.world, a.target.group, oid, owner ? 51 : 0x82,
                            record, owner ? nullptr : &actor, bytes.data(), bytes.size());
            if (!owner) motion::loadedSegment(serial, record, 1.f);
        };
        for (unsigned serial : {1u, 2u}) {
            observe(serial, &actor, a.target.oid, pal ? "PAL actor" : "USA actor");
            observe(serial, &first, 101, "clip101");
            check(!motion::fullyBound(a), "missing sibling withholds the set");
            observe(serial, &second, 102, serial == 1 ? "wrong clip" : "clip102");
            check(motion::fullyBound(a) == (serial == 2) && motion::fullyBound(b) == (serial == 2),
                  "bad clip withholds siblings and a fresh world can rebind");
        }
    }

    // Clip B is completely legal JSON but cannot bind to the real rig or
    // duration. A cannot display a frame merely because A itself is valid.
    for (int defect : {1,2,3,4}) {
        auto source = set;
        auto& secondClip = source["motions"][1];
        if (defect == 1) secondClip["ticks"] = 61;
        if (defect == 2) secondClip["tracks"][0]["slot"] = 1;
        motion::active.clear();
        motion::install(motion::input::decode(pkg, source.dump(), "Europe"));
        int owner, left, right;
        const auto& a = motion::active[0];
        const auto& b = motion::active[1];
        for (unsigned serial : {21u,22u}) {
            const auto body = [&](int* object, int id, const std::string& data) {
                motion::observe(serial, 3, 2, id, object == &owner ? 51 : 0x82, object,
                    object == &owner ? nullptr : &owner, data.data(), data.size());
            };
            const auto parentOf = [&](int slot) { return slot == 1 && serial == 21 ? -1 : 0; };
            body(&owner, 72, "PAL actor"); body(&left, 101, "clip101"); body(&right, 102, "clip102");
            motion::loadedSegment(serial, &left, 1.f);
            check(!motion::compatibleSet(a, 3, parentOf), "unread B duration withholds A");
            if (serial != 21 || defect != 3)
                motion::loadedSegment(serial, &right, serial == 21 && defect == 4 ?
                    std::numeric_limits<float>::quiet_NaN() : (serial == 21 ? 1.f : float(b.ticks) / 60.f));
            check(motion::compatibleSet(a, 3, parentOf) == (serial == 22) &&
                  motion::compatibleSet(b, 3, parentOf) == (serial == 22),
                  "ticks, parent, skipped load and NaN block every sibling until a valid new world");
        }
    }

    motion::active.clear();
    auto legacy = clip(101);
    legacy["tracks"][0]["keys"][1][1] = 9;
    write(w.archive, pack("single", legacy.dump(), 1));
    const auto old = mods::importArchive(w.archive, w.mods, "sly3", "Europe", 3);
    motion::load(old, "Europe");
    const auto oldWins = [] {
        return !motion::active.empty() && motion::active.front().aseg == 101 &&
               motion::active.front().tracks.front().keys.back().value[0] == 9.f;
    };
    check(oldWins() && motion::active.size() == 1, "legacy version 1");
    auto bad = set;
    bad["motions"][1]["tracks"][0]["keys"][1][0] = 0;
    write(pkg.dir / path(pkg.id), bad.dump());
    motion::load(pkg, "Europe");
    check(oldWins() && motion::active.size() == 1, "invalid last clip cannot replace the first");
    write(pkg.dir / path(pkg.id), set.dump());
    motion::load(pkg, "Europe");
    check(!oldWins() && motion::active.size() == 2, "set replaces exact older clip and adds its sibling");
    motion::load(old, "Europe");
    check(oldWins() && motion::active.size() == 2 && motion::active.back().aseg == 102, "later single clip wins only its own binding");
    const auto invalid = [&](const char* description, const J& data) {
        w.refused(description, pack("broken", data.dump()));
    };
    invalid("bad last key", bad);
    check(!library.importFile(w.archive, error) && library.list(error).size() == 1, "handheld rejects damaged set");
    bad = set; bad["motions"].erase(1); invalid("one clip in v2", bad);
    bad = set; bad["motions"][1]["aseg"] = 101; invalid("duplicate clip ID", bad);
    bad = set; bad["motions"][1]["slots"] = 4; invalid("different slot count", bad);
    bad = set; bad["motions"][1]["tracks"][0]["parent"] = 1; invalid("different parent", bad);
    bad = set; bad["motions"][1]["targets"][1]["oid"] = 74; invalid("different USA binding on a PAL import", bad);
    bad = set; bad["motions"][0]["targets"].erase(1); bad["motions"][1]["targets"].erase(1);
    invalid("manifest claims missing USA", bad);
    bad = set; bad["motions"][1]["v"] = 2; invalid("nested motion set", bad);
    w.refused("v2 manifest with v1 payload", pack("broken", legacy.dump()));
    w.refused("v1 manifest with v2 payload", pack("broken", set.dump(), 1));
    w.refused("extra set file", zipOf({{"mod.json",meta("broken",2).dump()},{path("broken"),set.dump()},{"other.bin","x"}}));
    w.refused("wrong motion path", zipOf({{"mod.json",meta("broken",2).dump()},{path("other"),set.dump()}}));
    w.refused("duplicate JSON member", pack("broken", "{\"v\":2," + set.dump().substr(1)));
    auto bytes = set.dump();
    bytes.resize(motion::input::limit, ' ');
    check(motion::input::decode(pkg, bytes, "Europe").size() == 2, "1 MiB boundary");
    w.refused("over 1 MiB", pack("broken", bytes + " "));
    motion::active.clear();
    auto full = set;
    for (int id = 103; id < 165; ++id) full["motions"].push_back(clip(id));
    motion::install(motion::input::decode(pkg, full.dump(), "Europe"));
    check(motion::active.size() == 64, "exactly 64 clips");
    full["motions"].push_back(clip(165)); invalid("65 clips", full);
    J overflow = {{"v", 2}, {"motions", J::array({legacy, clip(165)})}};
    write(pkg.dir / path(pkg.id), overflow.dump());
    motion::load(pkg, "Europe");
    check(motion::active.size() == 64 && !oldWins(), "overflow leaves pending replacement untouched");
    motion::load(old, "Europe");
    check(motion::active.size() == 64 && oldWins(), "replacement at capacity");
    motion::active.clear();

    // Two variants with the same ASEG and the very same bytes. Only their
    // positions differ. Each edition has its own verified actor and addresses.
    const auto syntheticOwner = [](bool pal) {
        std::string body(100, pal ? 'P' : 'U');
        const std::string clipData = pal ? "PAL clip" : "USA clip";
        for (size_t position : {20u, 50u})
            body.replace(position + (pal ? 0u : 1u), clipData.size(), clipData);
        return body;
    };
    const auto exact = [&](int variant) {
        J item = clip(101);
        item["v"] = 3;
        item.erase("aseg"); item.erase("hash");
        for (size_t i = 0; i < 2; ++i) {
            J site = item["targets"][i];
            site["owner"] = hash(syntheticOwner(!i));
            item["targets"][i] = J{{"site",site},{"aseg",i ? 112 : 118},
                {"hash",hash(i ? "USA clip" : "PAL clip")},{"bodyOffset",20 + int(i) + variant * 30}};
        }
        return item;
    };
    const J variants = {{"v",3},{"motions",J::array({exact(0),exact(1)})}};
    write(w.archive, pack("variants", variants.dump(), 3));
    const auto variantPkg = mods::importArchive(w.archive, w.mods, "sly3", "Europe", 3);
    check(library.importFile(w.archive, error), "portable exact overlay");
    for (bool pal : {false,true}) {
        const auto region = pal ? "Europe" : "USA";
        motion::active.clear();
        motion::load(variantPkg, region);
        check(motion::active.size() == 2, "two distinct variants");
        if (motion::active.size() != 2) throw std::runtime_error("variant import failed");
        const auto& a = motion::active[0];
        const auto& b = motion::active[1];
        check(a.aseg == (pal ? 118 : 112) && a.hash == b.hash && a.bodyOffset != b.bodyOffset, "per-edition selectors");
        int owner, left, right, stream, wrong;
        const std::string body = syntheticOwner(pal);
        const std::string bytes = pal ? "PAL clip" : "USA clip";
        const auto start = [&](unsigned serial) {
            motion::observe(serial, a.target.world, a.target.group, a.target.oid, 51, &owner, nullptr,
                            body.data(), body.size(), &stream, 400);
        };
        const auto see = [&](unsigned serial, int* record, size_t offset, const std::string& data, int* input, int id) {
            motion::observe(serial, a.target.world, a.target.group, id, 0x82, record, &owner,
                            data.data(), data.size(), input, 400 + offset);
            motion::loadedSegment(serial, record, 1.f);
        };
        start(1);
        see(1, &right, a.bodyOffset, bytes, &wrong, a.aseg);
        see(1, &left, a.bodyOffset + 1, bytes, &stream, a.aseg);
        check(!a.binding.segment && !b.binding.segment, "foreign stream and adjacent offset ignored");
        see(1, &right, b.bodyOffset, bytes, &stream, b.aseg);
        check(!a.binding.segment && b.binding.segment == &right && !motion::fullyBound(b),
              "only the requested sibling can bind");
        see(1, &left, a.bodyOffset, bytes, &stream, a.aseg);
        check(motion::fullyBound(a) && motion::fullyBound(b) && a.binding.segment == &left &&
              b.binding.segment == &right, "variants remain distinct in reverse discovery order");
        see(1, &right, a.bodyOffset, bytes, &stream, a.aseg);
        check(!motion::fullyBound(b), "ambiguous exact record invalidates group");
        start(2);
        see(2, &left, a.bodyOffset, "tampered", &stream, a.aseg);
        check(a.binding.rejected, "wrong exact hash");
        start(3);
        see(3, &left, a.bodyOffset, bytes, &stream, a.aseg + 1);
        check(a.binding.rejected, "wrong ID at exact offset");
        auto one = variants;
        one["motions"].erase(0);
        motion::install(motion::input::decode(variantPkg, one.dump(), region));
        check(motion::active.size() == 2 && motion::active[0].setId && !motion::active[1].setId,
              "one v3 overlay replaces just its addressed sibling");
        one["motions"][0]["targets"].erase(1);
        auto local = variantPkg;
        local.regions = {"Europe"};
        check(motion::input::decode(local, one.dump(), "Europe v1.00").size() == 1, "one edition and one variant");
    }
    const auto badV3 = [&](const char* description, const J& data) {
        w.refused(description, pack("broken", data.dump(), 3));
    };
    bad = variants; bad["motions"][1]["targets"][1]["bodyOffset"] = 21; badV3("duplicate other-edition offset", bad);
    bad = variants; bad["motions"][0]["targets"][0]["bodyOffset"] = 0; badV3("zero offset", bad);
    bad = variants; bad["motions"][0]["targets"][0]["bodyOffset"] = 8388608; badV3("oversized offset", bad);
    bad = variants; bad["motions"][0]["targets"][1]["hash"] = "bad"; badV3("malformed other-edition hash", bad);
    bad = variants; bad["motions"][0]["targets"][1].erase("aseg"); badV3("missing other-edition variant", bad);
    bad = variants; bad["motions"][1]["targets"][1]["site"]["oid"] = 99; badV3("mixed actors", bad);
    bad = variants; bad["motions"].clear(); badV3("empty v3", bad);
    badV3("v3 manifest v2 body", set);
    invalid("v2 manifest v3 body", variants);
    motion::active.clear();

    // Optional interoperability proof: read exactly Studio's synthetic
    // export, with no extraction or import from a user's real profile.
    if (const char* file = std::getenv("SLY3_MOTION_STUDIO_FIXTURE"); file && *file) {
        const auto generated = mods::importArchive(mods::pathOf(file), w.mods, "sly3", "Europe", 3);
        const auto contents = read(generated.dir / path(generated.id));
        check(J::parse(contents) == variants, "Studio and native v3 fixtures differ");
        for (const bool pal : {true,false}) {
            motion::active.clear();
            motion::load(generated, pal ? "Europe" : "USA");
            check(motion::active.size() == 2 && motion::active.front().aseg == (pal ? 118 : 112) &&
                motion::active.back().bodyOffset == (pal ? 50u : 51u), "Studio v3 package loaded");
        }
        motion::active.clear();
    }
}
