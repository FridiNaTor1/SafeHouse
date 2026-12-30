// ShadowNet client library tests (ctest: shadownet-client) and a small command line for live checks against the
// server (scripts/test-shadownet-live.py; never in ctest: it needs the network and an official-build key).
//   cane-shadownet-tests                      the offline unit tests
//   cane-shadownet-tests --cli COMMAND ...    one API call with the session in SAFEHOUSE_SHADOWNET_DIR; prints JSON
#include <cassert>
#include <cstdio>
#include <iostream>
#include <thread>

#include "shadownet/shadownet.h"
#include "shadownet/tasks.h"
#include "shadownet/saves.h"
#include "shadownet/speedrun.h"
#include "shadownet/trophies.h"

using namespace shadownet;

static int failures = 0;
static void setVariable(const char* name, const char* value) {
#ifdef _WIN32
    _putenv_s(name, value ? value : "");
#else
    if (value) setenv(name, value, 1);
    else unsetenv(name);
#endif
}
#define CHECK(x)                                                                \
    do {                                                                        \
        if (!(x)) {                                                             \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x);   \
            ++failures;                                                         \
        }                                                                       \
    } while (0)

static int unitTests(const fs::path& scratch) {
    CHECK(base64("") == "");
    CHECK(base64("f") == "Zg==");
    CHECK(base64("fo") == "Zm8=");
    CHECK(base64("foo") == "Zm9v");
    CHECK(base64(std::string("\x00\xff\x10", 3)) == "AP8Q");
    CHECK(sha256Hex("") == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    CHECK(sha256Hex("abc") == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    CHECK(sha256Hex(std::string(1000, 'a')) == "41edece42d63e8d9bf515a9ba6932e1c20cbc9f5a5d134645adb5db1b9737ea3");
    CHECK(Client::urlEncode("a b/ü") == "a%20b%2F%C3%BC");
    CHECK(formatTimeMs(3723456) == "1:02:03.456");
    CHECK(formatTimeMs(61001) == "1:01.001");
    const std::string p = platform();
    CHECK(!p.empty());
    CHECK(!version().empty());

    // the session store: 0600, atomic, round trip, and the lock between threads
    std::error_code ec;
    fs::remove_all(scratch, ec);
    SessionStore store(scratch / "sn");
    CHECK(store.usable());
    {
        CHECK(store.ensureDir());
        FileLock lock(store.lockFile());
        Session s;
        s.refreshToken = "r1";
        s.accessToken = "a1";
        s.accessExpires = now() + 100;
        s.account = {{"thieftag", "Tester"}};
        CHECK(store.write(s));
    }
    const Session back = store.read();
    CHECK(back.refreshToken == "r1" && back.accessToken == "a1" && back.account.value("thieftag", "") == "Tester");
#if !defined(_WIN32)
    struct stat st{};
    CHECK(::stat(store.file().c_str(), &st) == 0 && (st.st_mode & 0777) == 0600);
    CHECK(::stat(store.dir().c_str(), &st) == 0 && (st.st_mode & 0777) == 0700);
#endif
    {
        std::atomic<int> inside{0}, maxInside{0};
        std::vector<std::thread> threads;
        for (int i = 0; i < 4; ++i)
            threads.emplace_back([&] {
                for (int k = 0; k < 20; ++k) {
                    FileLock lock(store.lockFile());
                    const int n = ++inside;
                    int m = maxInside.load();
                    while (n > m && !maxInside.compare_exchange_weak(m, n)) {}
                    std::this_thread::sleep_for(std::chrono::microseconds(200));
                    --inside;
                }
            });
        for (auto& t : threads) t.join();
        CHECK(maxInside.load() == 1);
    }
    store.erase();
    CHECK(!store.read().valid());

    // a client without a session folder is signed out, and auth calls say so without any request
    Client none("test", fs::path());
    CHECK(!none.signedIn());
    if (availability() == Availability::Available) {
        auto r = none.saves();
        CHECK(!r.ok() && r.error.code == "signed_out");
    } else {
        auto r = none.games();
        CHECK(!r.ok() && r.error.code == "unavailable");
    }

    // tasks
    Task<int> t;
    CHECK(t.idle());
    t.start([] { return 42; });
    for (int i = 0; i < 500 && !t.ready(); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(2));
    CHECK(t.ready() && t.take() == 42 && t.idle());

    // local slots: the free-slot rule (never over a save), all slots used -> -1, the backup of a replaced save
    {
        const fs::path user = scratch / "user";
        std::string err;
        CHECK(saves::freeSlot("sly2", user) == 0);
        CHECK(saves::writeSlot("sly2", user, 0, "AAAA", "Episode 1 - 3%", {{"percent", 3}}, 5, err));
        CHECK(saves::freeSlot("sly2", user) == 1);
        const auto l = saves::list("sly2", user);
        CHECK(l.size() == 1 && l[0].summary == "Episode 1 - 3%" && l[0].size == 4);
        for (int i = 1; i < 30; ++i) saves::writeSlot("sly2", user, i, "B", "", {}, 0, err);
        CHECK(saves::freeSlot("sly2", user) == -1);
        CHECK(saves::writeSlot("sly2", user, 0, "CCCC", "", {}, 0, err));
        std::string back;
        CHECK(saves::readFile(user / "Saves" / "save1.shadownet-backup", back) && back == "AAAA");
        CHECK(saves::slotFile("hackpack", user, 3) == user / "Saves" / "SAVE_03" / "save.dat");
        CHECK(saves::supported("sly4") && saves::slotFile("sly4", user, 3) == user / "Saves" / "SAVE_03" / "save.dat");
        CHECK(saves::slotName("sly4", 2) == "Save File #3");
        CHECK(saves::freeSlot("sly1", user) == 0 && saves::slotCount("sly1") == 30);
        speedrun::init(user);
        CHECK(!speedrun::active());
        std::ofstream(user / "speedrun.txt") << "sly2.any\n";
        setVariable(speedrun::kOfferEnv, nullptr);
        speedrun::init(user);
        CHECK(!speedrun::offered() && !speedrun::active());   // (not offered: a run it is started with is ignored)
        setVariable(speedrun::kOfferEnv, "1");
        speedrun::init(user);
        CHECK(speedrun::board() == "sly2.any" && speedrun::category() == "any");
        std::ofstream(user / "speedrun.txt") << "bad board!\n";
        speedrun::init(user);
        CHECK(!speedrun::active());
        speedrun::Timer t;
        t.start();
        CHECK(t.running() && !t.done());
        t.stop();
        CHECK(t.done() && t.ms() >= 0);
    }
    // trophies: the union merge (earliest time, nothing lost), the local file (atomic, locked, dirty until synced)
    {
        using trophies::Set;
        const Set a{{1, 100}, {3, 300}}, b{{3, 250}, {7, 700}, {1, 0}};
        const Set m = trophies::merge(a, b);
        CHECK((m == Set{{1, 100}, {3, 250}, {7, 700}}));
        CHECK(trophies::merge(b, a) == m && trophies::merge(m, m) == m && trophies::merge(m, {}) == m);
        CHECK((trophies::merge(Set{{2, 0}}, Set{{2, 50}}) == Set{{2, 50}}));   // (a real time beats an unknown one)
        CHECK(trophies::covered(a, m) && !trophies::covered(m, a) && trophies::covered({}, a));
        CHECK(!trophies::covered(Set{{3, 200}}, m));   // (an earlier time is something the other lacks)
        CHECK(trophies::gameSet("sly4") && trophies::gameSet("sly4")->platinum == 0 && trophies::gameSet("hackpack")->count == 15);
        CHECK(!trophies::gameSet("sly2"));
        const fs::path user = scratch / "trophy-user";
        CHECK(trophies::directory(user) == user / "Saves");
        fs::create_directories(user, ec);
        std::ofstream(user / "trophies_dir.txt") << (scratch / "real" / "Saves").string() << "\n";
        CHECK(trophies::directory(user) == scratch / "real" / "Saves");
        const fs::path f = trophies::file(trophies::directory(user));
        CHECK(trophies::load(f).unlocked.empty());
        CHECK(trophies::unlock(f, "hackpack", 3, 1790000000));
        CHECK(!trophies::unlock(f, "hackpack", 3, 1790000500));   // (once)
        CHECK(trophies::unlock(f, "hackpack", 14));
        trophies::Local l = trophies::load(f);
        CHECK(l.game == "hackpack" && l.dirty && l.unlocked.size() == 2 && l.unlocked.at(3) == 1790000000 && l.unlocked.at(14) > 1790000000);
        // a remote union merged back: dirty clears only when the remote covers everything local
        l = trophies::update(f, [](trophies::Local& x) {
            x.unlocked = trophies::merge(x.unlocked, Set{{5, 1790000100}});
            x.dirty = !trophies::covered(x.unlocked, Set{{5, 1790000100}});
        });
        CHECK(l.dirty && l.unlocked.size() == 3);
        // two threads unlocking at once: both kept
        std::thread t1([&] { for (int i = 20; i < 40; ++i) trophies::unlock(f, "hackpack", i); });
        std::thread t2([&] { for (int i = 40; i < 60; ++i) trophies::unlock(f, "hackpack", i); });
        t1.join(), t2.join();
        CHECK(trophies::load(f).unlocked.size() == 43);
        // a damaged file: an empty set, the bytes kept as .bad
        std::ofstream(f, std::ios::trunc) << "{not json";
        CHECK(trophies::load(f).unlocked.empty());
        fs::path bad = f;
        bad += ".bad";
        CHECK(fs::exists(bad));
        // the sync without a session: no request, the file untouched
        Client offline("tests", scratch / "no-session");
        auto r = trophies::sync(offline, f, "hackpack");
        CHECK(!r.ok() && (r.error.code == "signed_out" || r.error.code == "unavailable"));
    }
    // the app key: present exactly in official builds (never printed)
    CHECK(kOfficialBuild == !appKey().empty());
    fs::remove_all(scratch, ec);
    std::printf("shadownet: %s, platform %s, version %s, official build %s\n", failures ? "FAILED" : "ok", p.c_str(), version().c_str(),
                kOfficialBuild ? "yes" : "no");
    return failures ? 1 : 0;
}

static void print(const Result<json>& r) {
    if (r.ok()) std::cout << json({{"ok", true}, {"value", r.value}}).dump() << std::endl;
    else std::cout << json({{"ok", false}, {"status", r.error.status}, {"code", r.error.code}, {"message", r.error.message}, {"data", r.error.data}}).dump()
                   << std::endl;
}

static std::string readFile(const std::string& p) {
    std::ifstream f(p, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(f), {});
}

static int cli(int argc, char** argv) {
    Client c("tests");
    const std::string cmd = argc > 2 ? argv[2] : "";
    auto arg = [&](int i) { return argc > 2 + i ? std::string(argv[2 + i]) : std::string(); };
    if (cmd == "register") print(c.registerAccount(arg(1), arg(2), arg(3), arg(4), "tests"));
    else if (cmd == "login") print(c.login(arg(1), arg(2), "tests"));
    else if (cmd == "verify") print(c.verifyEmail(arg(1)));
    else if (cmd == "resend") print(c.resendVerification());
    else if (cmd == "account") print(c.refreshAccount());
    else if (cmd == "country") print(c.updateAccount({{"country", arg(1)}}));
    else if (cmd == "password") print(c.changePassword(arg(1), arg(2)));
    else if (cmd == "forgot") print(c.forgotPassword(arg(1)));
    else if (cmd == "reset") print(c.resetPassword(arg(1), arg(2), arg(3)));
    else if (cmd == "logout") print(c.logout());
    else if (cmd == "delete") print(c.deleteAccount(arg(1)));
    else if (cmd == "countries") print(c.countries());
    else if (cmd == "games") print(c.games());
    else if (cmd == "saves") print(c.saves());
    else if (cmd == "meta") print(c.saveMeta(arg(1)));
    else if (cmd == "upload") print(c.uploadSave(arg(1), readFile(arg(2)), arg(3), {{"percent", 5}}, now(), std::atoi(arg(4).c_str())));
    else if (cmd == "delete-save") print(c.deleteSave(arg(1)));
    else if (cmd == "download") {
        auto r = c.downloadSave(arg(1));
        if (r.ok()) {
            std::ofstream(arg(2), std::ios::binary) << r.value.data;
            std::cout << json({{"ok", true}, {"value", {{"revision", r.value.revision}, {"size", r.value.data.size()}, {"sha256", r.value.sha256}}}}).dump()
                      << std::endl;
        } else {
            print({{}, r.error});
        }
    } else if (cmd == "submit") print(c.submit(arg(1), std::atoll(arg(2).c_str()), arg(3) == "debug", arg(3) == "mods" ? std::vector<std::string>{"x"} : std::vector<std::string>{}));
    else if (cmd == "board") print(c.board(arg(1), 0, 10, arg(2), arg(3)));
    else if (cmd == "boards") print(c.boards(arg(1)));
    else if (cmd == "me") print(c.myBest(arg(1)));
    else if (cmd == "trophies") print(trophies::getAll(c));
    else if (cmd == "trophy-unlock") {   // trophy-unlock FILE GAME ID [AT]: into the local file (no request)
        const bool added = trophies::unlock(arg(1), arg(2), std::atoi(arg(3).c_str()), std::atoll(arg(4).c_str()));
        std::cout << json({{"ok", true}, {"added", added}, {"local", trophies::toJson(trophies::load(arg(1)))}}).dump() << std::endl;
    } else if (cmd == "trophy-sync") {   // trophy-sync FILE GAME: the game's sync
        auto r = trophies::sync(c, arg(1), arg(2));
        json set = json::array();
        for (const auto& [id, at] : r.value) set.push_back({{"id", id}, {"at", at}});
        if (r.ok()) std::cout << json({{"ok", true}, {"value", set}, {"local", trophies::toJson(trophies::load(arg(1)))}}).dump() << std::endl;
        else print({{}, r.error});
    } else if (cmd == "signed-in") std::cout << (c.signedIn() ? "yes" : "no") << std::endl;
    else if (cmd == "expire") {   // test hook: forget the access token so that the next call refreshes
        FileLock lock(c.store().lockFile());
        Session s = c.store().read();
        s.accessExpires = 0;
        c.store().write(s);
        std::cout << "{\"ok\":true}" << std::endl;
    } else {
        std::cerr << "unknown command" << std::endl;
        return 2;
    }
    return 0;
}

int main(int argc, char** argv) {
    if (argc > 1 && std::string(argv[1]) == "--cli") return cli(argc, argv);
    const fs::path scratch = argc > 1 ? fs::path(argv[1]) : fs::temp_directory_path() / ("shadownet-tests-" + std::to_string(now()));
    return unitTests(scratch);
}
