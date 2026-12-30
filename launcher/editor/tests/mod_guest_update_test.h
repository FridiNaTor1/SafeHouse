// Included by mod_packages_test.cpp. Use the existing SDK sample as a
// synthetic dual-region guest, with no disc files or real user profile.
void guestUpdateTests(const World& world, const std::string& sample) {
    const auto folder = world.root / "guest-update";
    const World w{folder, folder / "Mods", folder / "shader-engine.sly3mod"};
    const std::string id = "shader-engine";
    const auto live = w.mods / "Packages" / id;
    const auto meta = w.mods / ".slyforge";
    const auto grant = meta / "grants" / (id + ".json");
    const auto leftover = meta / "grants" / (id + ".json.new");
    const auto secondLeftover = meta / "grants" / (id + ".json.new.1");
    const auto cover = meta / "covers" / (id + ".png");
    const auto pending = meta / "pending" / id;
    const auto rollback = meta / "rollback" / id;
    const auto other = w.mods / "Packages/other/mod.json";
    const auto editor = folder / "Projects/personal.slyn";
    const auto settings = meta / "shader-engine.json";
    write(other, manifest("other"));
    write(editor, "editor data");
    write(settings, "player settings");
    write(folder / "save.dat", "player save");
    write(meta / "library.lock", "");

    const auto archive = [&](const std::string& version) {
        auto entries = unzip(sample);
        std::erase_if(entries, [](const auto& e) { return e.name == "cover.png"; });
        for (auto& e : entries) if (e.name == "mod.json") {
            auto doc = nlohmann::json::parse(e.data);
            doc["id"] = id;
            doc["version"] = version;
            doc["regions"] = {"Europe", "USA"};
            e.data = doc.dump();
        }
        unsigned char pixels[4*4*4]{};
        pixels[0] = static_cast<unsigned char>(version.at(0));
        size_t length = 0;
        auto* png = tdefl_write_image_to_png_file_in_memory(pixels, 4, 4, 4, &length);
        if (!png) throw std::runtime_error("guest cover fixture");
        entries.push_back({"cover.png", std::string(static_cast<char*>(png), length)});
        mz_free(png);
        write(w.archive, zipOf(entries));
    };
    const auto review = [&] { return guest::reviewArchive(w.archive, w.mods, "Europe"); };
    const auto unchanged = [&](auto operation, const std::string& why) {
        const auto before = tree(folder);
        bool failed = false;
        try { operation(); } catch (const std::exception&) { failed = true; }
        check(failed, why + " should fail");
        check(tree(folder) == before, why + " changed existing data");
    };
    const auto blockedUpdate = [&](auto operation, const std::string& why) {
        // Keep the old grant readable so the failure happens at publication,
        // after moving the live package, rollback snapshot and cover.
#ifdef _WIN32
        const auto held = CreateFileW(grant.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                      nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (held == INVALID_HANDLE_VALUE) throw std::runtime_error("Cannot hold the test grant.");
        unchanged(operation, why);
        CloseHandle(held);
#else
        // Open files can be replaced on POSIX. Exhaust the bounded set of
        // temporary names instead, even on a runner with root permissions.
        const auto candidate = [&](unsigned i) { return meta / "grants" / (id + ".json.new." + std::to_string(i)); };
        for (unsigned i = 2; i <= 1024; ++i) fs::create_directory(candidate(i));
        unchanged(operation, why);
        for (unsigned i = 2; i <= 1024; ++i) fs::remove(candidate(i));
#endif
    };

    archive("1.0.0");
    write(live / "mod.json", R"({"format_version":3})");
    write(live / "personal.slyn", "private project");
    unchanged(review, "format number alone");
    fs::remove(live / "personal.slyn");
    fs::remove(live / "mod.json");
    fs::remove(live);

    auto first = review();
    fs::create_directories(grant);
    unchanged([&] { guest::approve(w.mods, *first); }, "blocked first approval");
    fs::remove(grant);
    write(leftover, "interrupted temporary grant");
    write(secondLeftover, "another interrupted write");
    guest::approve(w.mods, *first);
    const auto original = tree(live);
    const auto art = read(cover);
    check(!art.empty() && guest::list(w.mods, "USA").at(id).runs, "first dual-region approval");

    archive("2.0.0");
    const auto manifestFile = live / "mod.json";
    const auto bytes = read(manifestFile);
    // Simulate exit between the first and second moves of a guest update.
    const auto approval = read(grant);
    const auto interrupted = pending / first->digest;
    fs::create_directories(pending);
    fs::rename(live, interrupted);
    write(pending / "personal.slyn", "unknown");
    unchanged(review, "unrecognized item beside pending package");
    fs::remove(pending / "personal.slyn");
    write(interrupted / "personal.slyn", "unknown");
    unchanged(review, "unlisted pending package file");
    fs::remove(interrupted / "personal.slyn");
    write(interrupted / "mod.json", bytes + " ");
    unchanged(review, "pending digest mismatch");
    write(interrupted / "mod.json", bytes);
    auto otherGrant = nlohmann::json::parse(approval);
    otherGrant["permissions"].push_back("different.permission");
    write(grant, otherGrant.dump());
    unchanged(review, "pending grant mismatch");
    write(grant, approval);
    write(live / "personal.slyn", "unrelated");
    unchanged(review, "occupied live destination during recovery");
    fs::remove(live / "personal.slyn");
    fs::remove(live);
    auto retry = review();
    check(retry->replaces && retry->replacedDigest == first->digest && fs::is_empty(pending) &&
          tree(live) == original && read(grant) == approval && read(cover) == art &&
          guest::list(w.mods, "USA").at(id).runs, "retry did not restore the approved package");
    retry.reset();
    check(tree(live) == original && read(grant) == approval, "cancel after recovery changed the old mod");
    write(manifestFile, bytes + " ");
    unchanged(review, "edited package under an existing approval");
    write(manifestFile, bytes);
    auto second = review();
    auto stale = review();
    const auto update = [&] { guest::approve(w.mods, *second); };
    write(live / "personal.slyn", "keep me");
    unchanged(review, "unlisted file in an installed guest");
    unchanged(update, "personal file added during review");
    fs::remove(live / "personal.slyn");
    blockedUpdate(update, "late grant failure with an approved version");
    check(guest::list(w.mods, "Europe").at(id).runs, "old grant after failed upgrade");
    update();
    check(tree(rollback / first->digest) == original && read(cover) != art, "Studio rollback and replacement cover");
    unchanged([&] { guest::approve(w.mods, *stale); }, "another approved update during review");
    stale.reset();
    auto same = review();
    guest::approve(w.mods, *same);
    check(tree(rollback / first->digest) == original, "reinstall lost the previous version");

    archive("3.0.0");
    auto third = review();
    const auto upgrade = [&] { guest::approve(w.mods, *third); };
    write(rollback / first->digest / "personal.slyn", "private file");
    unchanged(upgrade, "modified rollback snapshot");
    unchanged([&] { guest::retire(w.mods, id, second->digest); }, "removal with a modified snapshot");
    fs::remove(rollback / first->digest / "personal.slyn");
    write(pending / "unknown", "keep");
    unchanged(upgrade, "interrupted Studio update");
    fs::remove(pending / "unknown");
    blockedUpdate(upgrade, "grant failure after rotating the prior snapshot");
    guest::disable(w.mods, id);
    const auto disabled = tree(live);
    fs::rename(live, pending / second->digest);
    auto disabledRetry = review();
    check(disabledRetry->replacedDigest == second->digest && tree(live) == disabled && fs::is_empty(pending) &&
          !fs::exists(grant) && !guest::list(w.mods, "Europe").at(id).approved &&
          tree(rollback / first->digest) == original, "recovery enabled a disabled mod or changed rollback");
    disabledRetry.reset();
    const auto secondBytes = read(manifestFile);
    write(manifestFile, secondBytes + " ");
    unchanged(upgrade, "disabled mod changed during review");
    write(manifestFile, secondBytes);
    const char* unchecked = "a picture an earlier version stored without checking it";
    write(cover, unchecked);
    upgrade();
    check(read(cover) != unchecked, "update kept the old picture");
    write(cover, unchecked);
    check(!fs::exists(rollback / first->digest) && fs::exists(rollback / second->digest) &&
          fs::is_empty(pending) && guest::list(w.mods, "USA").at(id).digest == third->digest,
          "exactly one Studio rollback after two updates");
    check(!guest::retire(w.mods, id, third->digest), "guest removal cleanup");
    check(!fs::exists(live) && !fs::exists(rollback) && !fs::exists(pending) && !fs::exists(cover) &&
          !fs::exists(grant) && fs::is_empty(meta / "stage"), "removal left managed guest files");
    check(read(leftover) == "interrupted temporary grant" && read(secondLeftover) == "another interrupted write",
          "guest approval or removal changed interrupted temporary files");
    check(read(other) == manifest("other") && read(editor) == "editor data" && read(settings) == "player settings" &&
          read(folder / "save.dat") == "player save", "guest update affected unrelated files");
    std::puts("Guest updates: inventory, stale reviews, grant failure, Studio rollback and removal");
}
