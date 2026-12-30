// ShadowNet client library tests (ctest: shadownet-client) and a small command line for the checks against a private
// server (scripts/test-shadownet.py; never in ctest: it needs a WarriorSpy program).
//   cane-shadownet-tests                      the offline unit tests
//   cane-shadownet-tests --cli COMMAND ...    one call with the session in SAFEHOUSE_SHADOWNET_DIR; prints JSON
#include <atomic>
#include <chrono>
#include <cstdio>
#include <functional>
#include <iostream>
#include <thread>
#include <vector>

#if !defined(_WIN32) && !defined(__SWITCH__)
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#endif

#include "shadownet/shadownet.h"
#include "shadownet/tasks.h"
#include "shadownet/crosssave.h"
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

// (POSIX only: the private server of this test) A server that accepts and never answers. While a request waits for it,
// nothing that a game's own thread asks may wait, too.
static void silentServer(const fs::path& dir) {
#if !defined(_WIN32) && !defined(__SWITCH__)
    const int listener = ::socket(AF_INET, SOCK_STREAM, 0);
    sockaddr_in at{};
    at.sin_family = AF_INET;
    at.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    socklen_t size = sizeof at;
    CHECK(::bind(listener, reinterpret_cast<sockaddr*>(&at), size) == 0 && ::listen(listener, 16) == 0 &&
          ::getsockname(listener, reinterpret_cast<sockaddr*>(&at), &size) == 0);
    ::setenv("SHADOWNET_SERVER", ("127.0.0.1:" + std::to_string(ntohs(at.sin_port)) + ":" + std::string(64, '0')).c_str(), 1);
    // The game's client and the launcher's, both signed in. (Never destroyed: requests are still under way at the end.)
    Client& game = *new Client("hackpack", dir);
    Client& launcher = *new Client("launcher", dir);
    CHECK(launcher.store().write({std::string(32, 'k'), {{"id", 7}, {"thieftag", "Raccoon"}}}));
    std::ofstream(dir / "scores.json") << "{\"7\": {\"AlterEgoC\": \"damaged\"}, \"8\": 3}";
    using clock = std::chrono::steady_clock;
    const auto quick = [](const char* what, auto&& fn) {
        const auto start = clock::now();
        fn();
        const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(clock::now() - start).count();
        if (ms > 100) std::fprintf(stderr, "FAIL %s took %d ms\n", what, int(ms)), ++failures;
    };
    const auto ask = [&](Client& c, auto fn) {   // one more request that waits
        auto task = std::make_unique<Task<int>>();
        task->start([&c, fn] { return fn(c), 0; });
        return task;
    };
    std::vector<std::unique_ptr<Task<int>>> tasks;
    const std::vector<std::function<void(Client&)>> requests = {
        [](Client& c) { c.refreshAccount(); }, [](Client& c) { c.saves(); }, [](Client& c) { c.uploadSave("hackpack", "save", "", {}, 0, -1); },
        [](Client& c) { c.downloadSave("hackpack"); }, [](Client& c) { c.board("hackpack.AlterEgo.AlterEgoA", 0, 5, View::Around); },
        [](Client& c) { c.handInWaitingScores(); }, [](Client& c) { c.trophies("hackpack", {{1, 1}}); }, [](Client& c) { c.changePassword("password", "password"); }};
    for (const auto& r : requests) quick("starting a request", [&] { tasks.push_back(ask(game, r)), tasks.push_back(ask(launcher, r)); });
    for (size_t i = 0; i < 2 * requests.size() - 2; ++i) CHECK(::accept(listener, nullptr, nullptr) >= 0);   // (no score waits: two ask nothing)
    for (Client* c : {&game, &launcher}) {
        quick("signedIn()", [&] { CHECK(c->signedIn()); });
        quick("account()", [&] { CHECK(c->account().value("thieftag", "") == "Raccoon"); });
        quick("accountState()", [&] { CHECK(game::accountState(*c) == game::Account::Ready); });
    }
    quick("handing in a score", [&] { tasks.push_back(ask(game, [](Client& c) { c.submit("hackpack.AlterEgo.AlterEgoA", 500, false, {}); })); });
    CHECK(::accept(listener, nullptr, nullptr) >= 0);
    CHECK(fs::exists(dir / "scores.json"));   // (kept before anything was asked)
    quick("handing in another", [&] { tasks.push_back(ask(launcher, [](Client& c) { c.submit("hackpack.AlterEgo.AlterEgoB", 500, false, {}); })); });
    auto& menu = *new crosssave::Session("hackpack", dir / "user");
    quick("a Load menu's request", [&] { menu.fetchMeta(); });
    for (const auto& t : tasks)
        if (t->ready()) t->take();   // (the two that had nothing to ask)
        else CHECK(t->running());
    quick("leaving the page", [&] { tasks.clear(); });
    {   // refuse(): what waits ends within a moment, what is asked then fails at once, and afterwards all is as before
        Task<std::string> waiting, late;
        const auto asking = [&] { return launcher.saves().error.code; };
        waiting.start(asking);
        CHECK(::accept(listener, nullptr, nullptr) >= 0);
        const auto start = clock::now();
        spy::refuse(true);
        while (waiting.running() && clock::now() - start < std::chrono::seconds(2)) std::this_thread::sleep_for(std::chrono::milliseconds(5));
        CHECK(clock::now() - start < std::chrono::milliseconds(500) && waiting.ready() && waiting.take() == "network");
        quick("a refused request", [&] { CHECK(launcher.saves().error.code == "network"); });
        spy::refuse(false);
        late.start(asking);
        CHECK(::accept(listener, nullptr, nullptr) >= 0 && late.running());
    }
    quick("signing out here", [&] { game.forget(); });
    quick("signedIn() of the other", [&] { CHECK(!launcher.signedIn()); });
    ::unsetenv("SHADOWNET_SERVER");
#else
    (void)dir;
#endif
}

static int unitTests(const fs::path& scratch) {
    CHECK(sha256Hex("") == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    CHECK(sha256Hex("abc") == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    CHECK(sha256Hex(std::string(1000, 'a')) == "41edece42d63e8d9bf515a9ba6932e1c20cbc9f5a5d134645adb5db1b9737ea3");
    CHECK(spy::unhex("00ff10") == std::string("\x00\xff\x10", 3) && spy::hex(spy::unhex("00ff10")) == "00ff10");
    CHECK(spy::unhex("0").empty() && spy::unhex("0g").empty());
    CHECK(Client::validThieftag("Sly") && Client::validThieftag("FridiNaTor") && !Client::validThieftag("7Sly") && !Client::validThieftag("Sly.C"));
    CHECK(Client::validPassword("correct horse") && !Client::validPassword("short") && !Client::validPassword(std::string(31, 'x')));
    CHECK(stageBoard("hackpack.AlterEgo.AlterEgoT") == "AlterEgoT" && stageBoard("hackpack.AlterEgo.AlterEgoU").empty() &&
          stageBoard("hackpack.AlterEgo.SparkRunnerA").empty() && stageBoard("sly2.any").empty());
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
        s.key = std::string(32, '\x81');
        s.account = {{"id", 1}, {"thieftag", "Tester"}};
        CHECK(store.write(s));
    }
    const Session back = store.read();
    CHECK(back.key == std::string(32, '\x81') && back.account.value("thieftag", "") == "Tester");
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
    // the first ShadowNet's session file: signed out
    std::ofstream(store.file()) << R"({"refresh_token":"r1","access_token":"a1","account":{"thieftag":"Tester"}})";
    CHECK(!store.read().valid());
    store.erase();

    // a client without a session is signed out, and what needs one says so without any request
    for (const fs::path& dir : {fs::path(), scratch / "sn"}) {
        Client none("test", dir);
        CHECK(!none.signedIn());
        CHECK(none.saves().error.code == "signed_out");
        CHECK(none.submit("hackpack.AlterEgo.AlterEgoA", 5, false, {}).error.code == "signed_out");
        CHECK(none.submit("hackpack.AlterEgo.AlterEgoA", 5, true, {}).error.code == "cheat_flags");
        CHECK(none.submit("sly2.any", 5, false, {}).error.code == "unknown_board");
        CHECK(!none.handInWaitingScores());
        CHECK(none.boards("hackpack").value["boards"].size() == 60 && none.boards("sly1").value["boards"].empty());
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
        // (a downloaded save whose game writes no summary: the launcher's own from the upload is not shown as one)
        CHECK(saves::writeSlot("sly2", user, 1, "DDDD", "Save 1 - 2026-12-30", {}, 0, err));
        CHECK(saves::list("sly2", user)[1].summary.empty());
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
    // no session, one of the first ShadowNet, and damaged files: signed out, with an account that can be asked
    {
        const fs::path dir = scratch / "sessions";
        const Client c("tests", dir);
        CHECK(!c.signedIn() && c.account().value("id", int64_t(0)) == 0);
        fs::create_directories(dir, ec);
        const std::string key(64, 'a');
        for (const std::string text : {std::string("{\"refresh_token\": \"x\", \"account\": {\"id\": 1, \"thieftag\": \"Sly\"}}"), std::string("[1"), std::string("null"),
                                       "{\"device_key\": \"" + key + "\"}", "{\"device_key\": \"" + key + "\", \"account\": {\"id\": \"1\", \"thieftag\": 2}}",
                                       std::string("{\"device_key\": 5, \"account\": []}")}) {
            std::ofstream(dir / "session.json") << text;
            CHECK(!c.signedIn() && c.account().value("thieftag", "none").size() >= 3);
        }
        std::ofstream(dir / "session.json") << "{\"device_key\": \"" << key << "\", \"account\": {\"id\": 1, \"thieftag\": \"Sly\"}}";
        CHECK(c.signedIn() && c.account().value("id", int64_t(0)) == 1);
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
        CHECK(trophies::gameSet("sly1") && trophies::gameSet("sly2") && trophies::gameSet("sly3")->count == 36 && !trophies::gameSet("sly5"));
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
        CHECK(!r.ok() && r.error.code == "signed_out");
    }
    silentServer(scratch / "silent");
    fs::remove_all(scratch, ec);
    std::printf("shadownet: %s, platform %s, version %s\n", failures ? "FAILED" : "ok", p.c_str(), version().c_str());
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

// ending upload GAME USERDIR REVISION | meta GAME | score BOARD VALUE | trophy FILE GAME: what a game has asked on a worker
// when the player quits: the program ends right afterwards, as the games do.
static void ending(const std::string& what, const std::string& a, const std::string& b, const std::string& d) {
    if (what == "upload" || what == "meta") {
        static crosssave::Session session(a, b);
        if (what == "upload") session.upload(0, "Slot one", {{"percent", 7}}, now(), std::atoi(d.c_str()));
        else session.fetchMeta();
        return;
    }
    static Client client("hackpack");
    if (what == "score") {
        Task<int> t;
        t.start([a, b] { return client.submit(a, std::atoll(b.c_str()), false, {}).ok() ? 1 : 0; });
    } else {
        static Task<Result<trophies::Set>> t;
        t.start([a, b] { return trophies::sync(client, a, b); });
    }
}

static int cli(int argc, char** argv) {
    const std::string game = env("COMPONENT");
    Client c(game.empty() ? "launcher" : game);
    const std::string cmd = argc > 2 ? argv[2] : "";
    auto arg = [&](int i) { return argc > 2 + i ? std::string(argv[2 + i]) : std::string(); };
    if (cmd == "ending") ending(arg(1), arg(2), arg(3), arg(4));
    else if (cmd == "register") print(c.registerAccount(arg(1), arg(2)));
    else if (cmd == "login") print(c.login(arg(1), arg(2)));
    else if (cmd == "account") print(c.refreshAccount());
    else if (cmd == "password") print(c.changePassword(arg(1), arg(2)));
    else if (cmd == "everywhere") print(c.signOutEverywhere(arg(1)));
    else if (cmd == "logout") print(c.logout());
    else if (cmd == "delete") print(c.deleteAccount(arg(1)));
    else if (cmd == "saves") print(c.saves());
    else if (cmd == "meta") print(c.saveMeta(arg(1)));
    else if (cmd == "upload")   // upload GAME FILE SUMMARY REVISION
        print(c.uploadSave(arg(1), readFile(arg(2)), arg(3), {{"percent", 5}}, now(), std::atoi(arg(4).c_str())));
    else if (cmd == "delete-save") print(c.deleteSave(arg(1)));
    else if (cmd == "download") {
        auto r = c.downloadSave(arg(1));
        if (r.ok()) std::ofstream(arg(2), std::ios::binary) << r.value.data;
        print({{{"revision", r.value.revision}, {"size", r.value.data.size()}, {"sha256", r.value.sha256}}, r.error});
    } else if (cmd == "submit") print(c.submit(arg(1), std::atoll(arg(2).c_str()), false, {}));
    else if (cmd == "waiting") print({json::object(), c.handInWaitingScores()});
    else if (cmd == "board")   // board ID [global|friends|around] [OFFSET]
        print(c.board(arg(1), std::atoi(arg(3).c_str()), 10, arg(2) == "friends" ? View::Friends : arg(2) == "around" ? View::Around : View::Global));
    else if (cmd == "me") print(c.myBest(arg(1)));
    else if (cmd == "trophy-unlock") {   // trophy-unlock FILE GAME ID [AT]: into the local file (no request)
        const bool added = trophies::unlock(arg(1), arg(2), std::atoi(arg(3).c_str()), std::atoll(arg(4).c_str()));
        print({{{"added", added}, {"local", trophies::toJson(trophies::load(arg(1)))}}, {}});
    } else if (cmd == "trophy-sync") {   // trophy-sync FILE GAME: the game's sync
        auto r = trophies::sync(c, arg(1), arg(2));
        print({trophies::toJson(trophies::load(arg(1))), r.error});
    } else if (cmd == "crosssave") {   // crosssave GAME DIR: a game's own Load menu, slot 1 up and down into slot 2
        crosssave::Session s(arg(1), arg(2));
        crosssave::Result r;
        json said = json::array();
        const auto wait = [&] {
            while (!s.poll(r)) std::this_thread::sleep_for(std::chrono::milliseconds(2));
            said.push_back({{"outcome", int(r.outcome)}, {"exists", r.meta.exists}, {"summary", r.meta.summary}});
        };
        s.fetchMeta(), wait();
        s.upload(0, "Slot one", {{"percent", 7}}, now(), r.meta.exists ? r.meta.revision : 0), wait();
        s.fetchMeta(), wait();
        s.download(1, r.meta), wait();
        print({said, {}});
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
