#include "guest.h"
#include "input_prompt.h"
#ifdef SLY_RUNTIME_BEHAVIOR
#include "behavior_bridge.h"
#endif

#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <limits>

using namespace slyforge;
using Bytes = std::vector<uint8_t>;
#define CHECK(test) do { if (!(test)) { std::fprintf(stderr, "%d failed: %s (%s)\n", __LINE__, #test, guest.error().c_str()); return 1; } } while (0)

namespace {
// Tiny wasm32 test inputs with the two public imports and bounded LEB section sizes.
void append(Bytes& to, const Bytes& data) { to.insert(to.end(), data.begin(), data.end()); }
void block(Bytes& to, const Bytes& data)
{
    size_t n = data.size();
    while (n >= 128) { to.push_back(uint8_t(n | 128)); n >>= 7; }
    to.push_back(uint8_t(n));
    append(to, data);
}
void name(Bytes& to, std::string_view text) { block(to, Bytes(text.begin(), text.end())); }

const Bytes success{0x41, 0};
const Bytes loop{0x03, 0x40, 0x0c, 0, 0x0b};
Bytes fixture(Bytes init = success, Bytes update = {}, Bytes shutdown = {}, bool world = false, const Bytes* event = nullptr,
              const Bytes* service = nullptr, bool caller = false, uint8_t maxPages = 1,
              const Bytes* canvas = nullptr, bool input = false, bool camera = false)
{
    Bytes result{0,97,115,109,1,0,0,0};
    auto section = [&](uint8_t id, Bytes data) { result.push_back(id); block(result, data); };
    Bytes types{5, 96,1,127,1,127, 96,2,127,127,1,127, 96,0,1,127, 96,1,125,0, 96,0,0};
    if (camera) { ++types[0]; append(types, {96,2,126,125,1,127}); } // (i64, f32) -> i32
    if (event) { ++types[0]; append(types, {96,3,127,127,127,0}); }
    if (caller) { ++types[0]; append(types, {96,5,127,127,127,127,127,1,127}); }
    section(1, types);
    Bytes imports{2};
    name(imports, "sly"); name(imports, camera ? "sly_camera_acquire" : input ? "sly_ui_input" : world ? "sly_world_get_current" : "sly_runtime_get_api_version");
    append(imports, {0,uint8_t(input)});
    name(imports, "sly"); name(imports, camera ? "sly_camera_set_fov" : canvas ? "sly_ui_submit" : caller ? "sly_mod_call" : "sly_hud_set_message");
    append(imports, {0, uint8_t((caller || camera) ? types[0]-1 : 1)});
    section(2, imports);
    Bytes functionTypes = event ? Bytes{4,2,3,4,5} : Bytes{3,2,3,4};
    if (service) { ++functionTypes[0]; functionTypes.push_back(1); }
    section(3, functionTypes);
    section(5, {1,1,1,maxPages});
    Bytes exports{4};
    name(exports, "memory"); append(exports, {2,0});
    name(exports, "sly_mod_init"); append(exports, {0,2});
    name(exports, "sly_mod_update"); append(exports, {0,3});
    name(exports, "sly_mod_shutdown"); append(exports, {0,4});
    if (event) { ++exports[0]; name(exports, "sly_mod_event"); append(exports, {0,5}); }
    if (service) {
        ++exports[0]; name(exports, "sly_mod_service"); append(exports, {0,uint8_t(event ? 6 : 5)});
    }
    section(7, exports);
    std::vector<Bytes> functions{init, update, shutdown};
    if (event) functions.push_back(*event);
    if (service) functions.push_back(*service);
    Bytes code{uint8_t(functions.size())};
    for (const auto& instructions : functions) {
        Bytes body{0};
        append(body, instructions);
        body.push_back(11);
        block(code, body);
    }
    section(10, code);
    if (canvas) {
        Bytes data{1,0,65,33,11}; // Deliberately unaligned.
        block(data,*canvas);
        section(11,data);
    } else section(11, {1,0,65,16,11,2,'O','K'});
    return result;
}
// Attempt the version import n times per entry, using a private i32 counter.
Bytes repeatVersion(uint8_t n) {
    return {65,8,65,n,0x36,2,0, 3,64, 65,0,16,0,26,
            65,8,65,8,0x28,2,0,65,1,0x6b,0x36,2,0, 65,8,0x28,2,0,13,0,11};
}

#ifdef SLY_RUNTIME_BEHAVIOR
// Emit a two-argument import followed by a trap if the status differs.
// Input lives at byte 1 and the canvas at byte 33. Offset 127 encodes -1.
void expectUi(Bytes& code, bool draw, Status expected, bool badSize = false, bool badAddress = false)
{
    append(code, {65,uint8_t(badAddress ? 127 : draw ? 33 : 1),65});
    if (badSize) code.push_back(1);
    else if (draw) append(code, {0x88,0x13}); // sizeof(ui::Canvas), signed LEB128
    else code.push_back(sizeof(ui::Input));
    append(code, {16,uint8_t(draw),65,uint8_t(int(expected) & 127),71,4,64,0,11});
}
void checkWord(Bytes& code, uint8_t offset, uint8_t value)
{
    append(code, {65,offset,40,2,0,65,value,71,4,64,0,11});
}

int uiTests(Host& host, Guest& guest)
{
    constexpr auto hud = Basic | HudWrite, draw = hud | UiDraw, menu = draw | UiInput;
    auto frame = [&] { return host.endFrame() == Status::Ok && host.beginFrame() == Status::Ok; };
    Context owner{}, pending{};
    for (auto mask : {hud | UiInput, Basic | UiDraw, menu | VehicleControl, draw | AbilityControl,
                      draw | UiMenu, draw | HudPanel})
        CHECK(host.grant(mask, mask, owner) == Status::Denied && !owner.owner);
    CHECK(host.grant(menu, draw, owner) == Status::Denied);
    CHECK(host.grant(draw, draw, owner) == Status::Ok && host.ownsUi(owner));
    CHECK(host.authorizeUi(owner, UiInput) == Status::Denied);
    CHECK(host.authorizeUi(owner, Basic) == Status::Denied);
    CHECK(host.stageReplacement(owner, pending) == Status::Ok && !host.ownsUi(pending));
    CHECK(host.authorizeUi(pending, UiDraw) == Status::Denied);
    CHECK(host.commitReplacement(owner, pending) == Status::Ok && !host.ownsUi(owner) && host.ownsUi(pending));
    CHECK(host.revoke(owner) == Status::Ok && host.revoke(pending) == Status::Ok && !host.ownsUi(pending));

    ui::Canvas canvas{};
    CHECK(canvas.rect(8, 8, 26, 12, 0x112233ff));
    auto packet = [&] {
        Bytes bytes(sizeof(canvas));
        std::memcpy(bytes.data(), &canvas, sizeof(canvas));
        return bytes;
    };
    auto data = packet();
    Bytes submit;
    expectUi(submit, true, Status::Invalid, true, true);
    expectUi(submit, true, Status::Ok);
    expectUi(submit, true, Status::Limit, false, true);
    // Mutate the original buffer immediately after submitting a valid frame.
    append(submit,{65,33,65,0,54,2,0});
    const auto passive = fixture(success, submit, {}, false, nullptr, nullptr, false, 1, &data);
    CHECK(!guest.load(passive, hud, hud) && !guest.load(passive, draw, hud));
    CHECK(guest.load(passive, draw, draw) && !guest.uiCanvas());
    CHECK(guest.update(0.f) && guest.uiCanvas() && guest.uiCanvas()->count == 1);
    CHECK(guest.uiCanvas()->items[0].rgba == 0x112233ff);
    CHECK(!guest.replaceCode({}) && guest.uiCanvas());
    CHECK(host.endFrame() == Status::Ok && guest.uiCanvas());
    CHECK(host.beginFrame() == Status::Ok && guest.uiCanvas());
    Guest second(host);
    CHECK(second.load(passive, draw, draw) && second.update(0.f));
    CHECK(second.uiCanvas() && second.uiCanvas() != guest.uiCanvas());
    CHECK(guest.update(0.f) && !guest.uiCanvas() && second.uiCanvas()); // empty clears only this guest
    CHECK(guest.replaceCode(passive) && guest.update(0.f) && guest.uiCanvas());
    CHECK(guest.replaceCode(passive) && !guest.uiCanvas());
    second.clearUi();
    CHECK(!second.uiCanvas() && second.shutdown() && guest.shutdown());

    canvas.count = 33;
    data = packet();
    Bytes invalid;
    expectUi(invalid, true, Status::Invalid);
    CHECK(guest.load(fixture(success, invalid, {}, false, nullptr, nullptr, false, 1, &data), draw, draw));
    CHECK(guest.update(0.f) && !guest.uiCanvas() && guest.shutdown());
    canvas.count = canvas.modal = 1;
    data = packet();
    Bytes denied;
    expectUi(denied, true, Status::Denied);
    CHECK(guest.load(fixture(success, denied, {}, false, nullptr, nullptr, false, 1, &data), draw, draw));
    guest.setUiInput({1,ui::Confirm,ui::Right,0});
    CHECK(guest.update(0.f) && !guest.uiCanvas() && guest.shutdown());

    // No memory lookup during init, service, world events or shutdown.
    Bytes blocked;
    expectUi(blocked, false, Status::Denied, false, true);
    expectUi(blocked, true, Status::Denied, false, true);
    Bytes returnsZero = blocked;
    append(returnsZero, success);
    Bytes update{65,1,65,42,54,2,0};
    expectUi(update, false, Status::Invalid, true);
    checkWord(update, 1, 42); // failed read preserved the sentinel
    expectUi(update, false, Status::Ok);
    checkWord(update, 1, 1);
    checkWord(update, 5, ui::Confirm);
    checkWord(update, 9, ui::Right);
    checkWord(update, 13, 0);
    expectUi(update, false, Status::Limit, false, true);
    expectUi(update, true, Status::Ok);
    expectUi(update, true, Status::Limit, false, true);
    auto interactive = fixture(returnsZero, update, blocked, false, &blocked, &returnsZero, false, 1, &data, true);
    Guest::Services provider{true};
    CHECK(!guest.load(interactive, draw, draw, &provider));
    CHECK(!guest.load(interactive, menu, draw, &provider));
    CHECK(guest.load(interactive, menu, menu, &provider));
    CHECK(guest.notify(Guest::WorldEvent::Loaded) && !guest.uiCanvas());
    uint32_t reply = 42;
    CHECK(guest.invoke(1, 7, reply) == Status::Ok && !reply && !guest.uiCanvas());
    guest.setUiInput({1,ui::Confirm,ui::Right,0});
    CHECK(guest.update(0.f) && guest.uiCanvas() && guest.uiCanvas()->modal);
    CHECK(frame() && !guest.uiCanvas()); // even if the guest tick is skipped
    guest.setUiInput({1,ui::Confirm,ui::Right,0});
    CHECK(guest.update(0.f) && guest.uiCanvas());
    guest.setUiInput({});
    CHECK(!guest.uiCanvas());
    CHECK(frame());
    guest.setUiInput({1,ui::Confirm,ui::Right,0});
    CHECK(guest.update(0.f) && guest.uiCanvas());
    CHECK(guest.notify(Guest::WorldEvent::Unloading) && !guest.uiCanvas() && guest.shutdown());

    Bytes idle;
    expectUi(idle, false, Status::Ok);
    for (uint8_t offset : {1,5,9,13}) checkWord(idle, offset, 0);
    append(idle, denied);
    CHECK(guest.load(fixture(success, idle, {}, false, nullptr, nullptr, false, 1, &data, true), menu, menu));
    guest.setUiInput({1,ui::Confirm,ui::Right,0});
    CHECK(frame() && guest.update(0.f) && !guest.uiCanvas()); // stale input
    CHECK(frame());
    guest.setUiInput({1,ui::Confirm,ui::Right,1});
    CHECK(guest.update(0.f) && !guest.uiCanvas() && guest.shutdown());

    Bytes trap = submit;
    trap.push_back(0);
    CHECK(guest.load(fixture(success, trap, {}, false, nullptr, nullptr, false, 1, &data), menu, menu));
    guest.setUiInput({1,0,0,0});
    CHECK(!guest.update(0.f) && !guest.uiCanvas() && !guest.alive());
    CHECK(guest.load(passive, draw, draw) && guest.update(0.f) && guest.uiCanvas());
    CHECK(host.endFrame() == Status::Ok && host.unloadWorld() == Status::Ok && !guest.uiCanvas());
    CHECK(host.loadWorld(4) == Status::Ok && host.beginFrame() == Status::Ok && !guest.uiCanvas());
    guest.abandon();
    std::puts("UI grants, unaligned I/O, quotas, modal expiry, ownership, reload and teardown passed");
    return 0;
}
#endif
} // namespace

int main(int argc, char** argv)
{
    Host host;
    Guest guest(host);
    // Prompt tokens must work in the printable, bounded guest text channels.
    auto renderPrompts = [](std::string_view text) {
        std::string out;
        if (!prompts::parse(text, [&](std::string_view run, std::size_t action) {
            if (action == prompts::literal) out.append(run);
            else { out += '['; out += prompts::glyphs[action]; out += ']'; }
        })) return std::string(text);
        return out;
    };
    CHECK(renderPrompts("Cross pressed 100%") == "Cross pressed 100%");
    CHECK(renderPrompts("%%{input:Cross} %{input:Cross}") == "%{input:Cross} [X]");
    CHECK(renderPrompts("A&2 %{input:L1}%{input:R1}!") == "A&2 [L][R]!");
    CHECK(renderPrompts("%{input:} %{input:Jump} %{input:cross}") == "%{input:} %{input:Jump} %{input:cross}");
    CHECK(renderPrompts("%{input:Circle} %{input:Square") == "[O] %{input:Square");
    CHECK(renderPrompts("%{input:Up} %{input:Right} %{input:Down} %{input:Left}") == "[^] [>] [v] [<]");
    for (std::size_t i = 0; i < prompts::buttons.size(); ++i)
        CHECK(renderPrompts("%{input:" + std::string(prompts::buttons[i]) + "}") ==
              std::string("[") + prompts::glyphs[i] + "]");
    constexpr auto grants = Basic | HudWrite;
    CHECK(host.start() == Status::Ok && host.loadWorld(4) == Status::Ok);
    CHECK(host.beginFrame() == Status::Ok);
    {
        // A real host import with a 64-bit lease followed by a float. Windows
        // ARM64 uses x1 and s0 here, while Windows x64 uses rdx and xmm2.
        CameraView view{{0,0,20},{1,0,0},{0,0,1},50};
        host.sampleCamera(view);
        const Bytes fov{
            65,16,16,0,4,64,0,11,           // acquire(&lease), trap on error
            65,16,41,3,0,                   // i64.load lease
            67,0,0,0x87,0x42,16,1,4,64,0,11 // set_fov(lease, 67.5f), trap on error
        };
        constexpr auto rights = Basic | CameraWrite;
        auto camera = fixture(success, fov, {}, false, nullptr, nullptr, false, 1, nullptr, false, true);
        CHECK(guest.load(std::move(camera), rights, rights) && guest.update(.016f));
        CHECK(host.applyCamera(view) && view.fovY == 67.5f);
        CHECK(guest.shutdown() && !host.applyCamera(view));
    }
    const auto hello = fixture({65,16,65,2,16,1});
    CHECK(!guest.load({}, grants, grants));
    CHECK(!guest.load(hello, grants, Basic));
    CHECK(!guest.load(hello, Basic, Basic));
    CHECK(host.message().empty());
    CHECK(guest.load(hello, grants, grants) && host.message() == "OK");
    CHECK(!guest.load(hello, grants, grants) && host.message() == "OK");
    CHECK(!guest.update(std::numeric_limits<float>::quiet_NaN()));
    using Event = Guest::WorldEvent;
    CHECK(!guest.listens() && !guest.notify(Event::Loaded));
    const Bytes empty{};
    const auto listener = fixture({65,16,65,1,16,1}, {}, {}, false, &empty);
    const auto rejected = fixture({65,16,65,1,16,1,26,65,1});
    const auto slow = fixture({65,16,65,1,16,1}, {}, {}, false, &loop);
    for (int i = 0; i < 32; ++i) {
        CHECK(!guest.replaceCode({}) && host.message() == "OK");
        CHECK(!guest.replaceCode(rejected) && host.message() == "OK");
        CHECK(!guest.replaceCode(slow) && host.message() == "OK");
        CHECK(guest.error().find("instruction limit") != std::string::npos);
        CHECK(guest.update(.016f) && guest.replaceCode(listener) && host.message() == "O");
        CHECK(guest.listens() && !guest.notify(Event::Loaded));
        CHECK(guest.replaceCode(hello) && host.message() == "OK");
    }
    CHECK(guest.replaceCode(fixture(success, {}, loop)) && host.message().empty());
    CHECK(guest.replaceCode(listener) && guest.error().find("retired shutdown failed") != std::string::npos);
    CHECK(guest.notify(Event::Unloading) && !guest.notify(Event::Unloading));
    CHECK(!guest.replaceCode(hello) && !guest.update(.016f));
    CHECK(guest.shutdown() && host.message().empty());
    CHECK(guest.load(hello, grants, grants));
    CHECK(host.endFrame() == Status::Ok && !guest.replaceCode(listener));
    CHECK(host.beginFrame() == Status::Ok && host.message() == "OK");
    std::puts("32 staged reload cycles, event budgets, retired shutdown and rollback passed");
    CHECK(guest.update(0.016f) && guest.shutdown() && host.message().empty());
    CHECK(guest.load(fixture({65,1,16,0,26,65,1,40,2,0,65,1,71}), grants, grants));
    CHECK(guest.shutdown()); // unaligned guest version output and LE readback
    const auto query = fixture({65,1,16,0,26,65,1,41,3,0,80}, {}, {}, true); // i64.load, i64.eqz
    CHECK(!guest.load(query, grants, grants)); // denied call must leave memory zeroed
    CHECK(guest.load(query, grants | WorldRead, grants | WorldRead));
    CHECK(guest.shutdown());
    CHECK(!guest.load(fixture({65,127,16,0}, {}, {}, true), WorldRead, WorldRead));
    CHECK(!guest.load(fixture({65,127,16,0}), grants, grants)); // offset UINT32_MAX
    CHECK(!guest.load(fixture({65,127,65,2,16,1}), grants, grants));
    CHECK(!guest.load(fixture({65,16,65,49,16,1}), grants, grants));
    CHECK(!guest.load(fixture({65,0,65,1,16,1}), grants, grants)); // embedded NUL
    CHECK(!guest.load(fixture({65,127,40,2,0}), grants, grants)); // OOB load
    CHECK(!guest.load(fixture({0xff}), grants, grants)); // malformed opcode
    auto spin = loop;
    append(spin, success);
    CHECK(!guest.load(fixture(spin), grants, grants));
    CHECK(guest.error().find("instruction limit") != std::string::npos);
    std::printf("init trap: %s\n", guest.error().c_str());
    CHECK(guest.load(fixture({65,16,65,2,16,1}, loop), grants, grants));
    CHECK(!guest.update(0.01f) && host.message().empty());
    CHECK(guest.error().find("instruction limit") != std::string::npos);
    std::printf("update trap: %s\n", guest.error().c_str());
    CHECK(guest.load(fixture(success, {}, loop), grants, grants));
    CHECK(!guest.shutdown() && guest.error().find("instruction limit") != std::string::npos);
    std::printf("shutdown trap: %s\n", guest.error().c_str());
    CHECK(guest.load(fixture(success, {3,64,65,1,16,0,26,12,0,11}), grants, grants));
    CHECK(!guest.update(0.01f) && guest.error().find("host call limit") != std::string::npos);
    std::printf("host trap: %s\n", guest.error().c_str());

    auto frame = [&] { return host.endFrame() == Status::Ok && host.beginFrame() == Status::Ok; };
#ifdef SLY_RUNTIME_BEHAVIOR
    CHECK(uiTests(host, guest) == 0);
#else
    Context unsupported{};
    CHECK(host.grant(grants | UiDraw, grants | UiDraw, unsupported) == Status::Unsupported);
#endif
    // Two batches of 64 attempts fit. A third must trap before the caller
    // sees a new import and must not charge or invalidate a second principal.
    Bytes batch = repeatVersion(32);
    append(batch, repeatVersion(32));
    Guest other(host);
    CHECK(guest.load(fixture(success, batch), grants, grants));
    CHECK(other.load(fixture(success, batch), grants, grants));
    CHECK(frame() && guest.update(0.f) && guest.update(0.f));
    CHECK(other.update(0.f) && other.update(0.f));
    CHECK(!guest.update(0.f) && !guest.alive() && guest.error().find("host call limit") != std::string::npos);
    CHECK(frame() && other.update(0.f) && other.update(0.f) && other.shutdown());

    // No-event shutdown is also teardown. The version import must return Denied.
    CHECK(guest.load(fixture(success, {}, {65,0,16,0,65,126,71,4,64,0,11}), grants, grants));
    CHECK(guest.shutdown());
    CHECK(guest.load(fixture(success, {}, {3,64,65,1,16,0,26,12,0,11}), grants, grants));
    CHECK(!guest.shutdown() && guest.error().find("host call limit") != std::string::npos);

    Guest::Services provider{true};
    Bytes service = repeatVersion(32);
    append(service, {32,1}); // Echo the input after the denied import attempts.
    CHECK(guest.load(fixture(success, {}, {}, false, nullptr, &service), grants, grants, &provider));
    uint32_t reply = 0;
    for (unsigned i = 0; i != 4; ++i)
        CHECK(guest.invoke(1, 42, reply) == Status::Ok && reply == 42);
    CHECK(guest.invoke(1, 99, reply) == Status::Internal && reply == 42);
    CHECK(!guest.alive() && guest.error().find("host call limit") != std::string::npos);

    service = {32,1};
    CHECK(guest.load(fixture(success, {}, {}, false, nullptr, &service), grants, grants, &provider));
    Guest::Services consumer{false, {{"OK", &guest}}};
    Bytes four;
    for (int i = 0; i != 4; ++i) {
        // First eight calls accept 42, later requests must leave the sentinel intact.
        append(four,{65,0,65,7,54,2,0,65,16,65,2,65,1,65,42,65,0,16,1,
                     65,122,65,0,32,0,168,27,71,4,64,0,11,
                     65,0,40,2,0,65,7,65,42,32,0,168,27,71,4,64,0,11});
    }
    auto caller = fixture(success, four, {}, false, nullptr, nullptr, true);
    CHECK(other.load(caller, grants, grants, &consumer));
    CHECK(frame() && other.update(0.f) && other.update(0.f) && other.update(1.f));
    CHECK(frame() && other.update(0.f) && other.shutdown() && guest.shutdown());

    // Grow from one page to two, use the new range and fail the next grow
    // without losing the previous contents or mapping an out-of-range address.
    const auto grow = fixture({65,1,64,0,65,1,71,4,64,0,11,
        65,128,128,4,16,0,26,65,1,64,0,65,127,71,4,64,0,11,
        65,128,128,4,40,2,0,65,1,71}, {}, {}, false, nullptr, nullptr, false, 2);
    CHECK(guest.load(grow, grants, grants) && guest.memoryBytes() == 131072);
    CHECK(guest.shutdown() && !guest.memoryBytes());
    CHECK(guest.load(fixture(success, {32,0,16,3}), grants, grants));
    CHECK(!guest.update(.01f) && guest.error().find("stack") != std::string::npos);
    auto automatic = hello;
    // Insert a start section immediately before code. The policy blocks it before WAMR.
    auto pos = automatic.begin() + 8;
    while (pos != automatic.end() && *pos != 10) {
        CHECK(automatic.end()-pos >= 2 && automatic.end()-pos >= 2 + pos[1]);
        pos += 2 + pos[1];
    }
    CHECK(pos != automatic.end());
    automatic.insert(pos,{8,1,4});
    CHECK(!guest.load(automatic,grants,grants) && guest.error() == "automatic start forbidden");
    std::puts("shared quotas, teardown, growth, stack and start policy passed");
    for (int i = 0; i < 32; ++i) {
        CHECK(guest.load(hello, grants, grants));
        CHECK(guest.shutdown() && host.message().empty());
    }
    CHECK(guest.load(hello, grants, grants));
    CHECK(host.endFrame() == Status::Ok && host.unloadWorld() == Status::Ok);
    CHECK(host.loadWorld(4) == Status::Ok && host.beginFrame() == Status::Ok);
    CHECK(!guest.update(0.016f) && host.message().empty());
    if (argc >= 3) {
        std::ifstream in(argv[1], std::ios::binary);
        CHECK(in.good());
        Bytes bytes(std::istreambuf_iterator<char>{in}, {});
        CHECK(guest.load(std::move(bytes), grants, grants));
        CHECK(host.message() == argv[2]);
        std::printf("compiled guest HUD (%zu bytes): %s\n", host.message().size(), argv[2]);
        CHECK(guest.update(0.016f) && guest.shutdown() && host.message().empty());
    }
#ifdef SLY_RUNTIME_BEHAVIOR
    {
        using namespace slyforge::behavior;
        AbilityFrame styleFrame{};
        styleFrame.header = {Ability, Appearance};
        StyleResult style{styleFrame.header};
        CHECK(style.polygon(0xffffffff,IconPoint{-36,0},IconPoint{12,-34},IconPoint{12,34}));
        CHECK(valid(styleFrame,style));
        style.layers[0].corners[1].y = -35;
        CHECK(!valid(styleFrame,style));
        style.layers[0].corners[1].y = 0;
        style.trail.lifeSeconds = .5f;
        CHECK(valid(styleFrame,style));
        style.trail.growth = std::numeric_limits<float>::quiet_NaN();
        CHECK(!valid(styleFrame,style));
        styleFrame.header.phase = Register;
        AbilityResult reg{styleFrame.header};
        reg.actions = AddToMenu | DefineStyle;
        CHECK(!valid(styleFrame,reg));
        styleFrame.context = SupportsStyle;
        CHECK(valid(styleFrame,reg));
        reg.actions = DefineStyle;
        CHECK(!valid(styleFrame,reg));
        styleFrame.context |= SupportsMotion;
        reg.actions = DefineStyle | DefineMotion | EquipL2;
        CHECK(!valid(styleFrame,reg));
        styleFrame.testWorld = true;
        CHECK(valid(styleFrame,reg));
        {
            VehicleFrame request{};
            request.header = {Vehicle, Register};
            VehicleResult registered{request.header};
            registered.action = AddToMenu | DefineObject | DefineParts;
            request.health = SupportsParts;
            CHECK(!valid(request, registered));
            request.health |= SupportsObject;
            CHECK(!valid(request, registered)); // ordinary world
            request.testWorld = 1;
            CHECK(supportsObject(request) && valid(request, registered));
            registered.action = AddToMenu;
            CHECK(!valid(request, registered)); // no fallback to a car
            registered.action |= DefineObject | DefineGarage;
            CHECK(!valid(request, registered));
            ObjectFrame object{{Vehicle, ObjectControl}, ObjectAir};
            ObjectResult command{object.header, 50.f, -50.f, 25.f, -180.f, 75.f, -75.f};
            CHECK(valid(object, command));
            command.roll = std::numeric_limits<float>::quiet_NaN();
            CHECK(!valid(object, command));
            command.pitch = command.roll = 20.f;
            object.mode = ObjectWater;
            CHECK(!valid(object, command));
            command.up = 0.f;
            CHECK(valid(object, command));
            command.pitch = -20.01f;
            CHECK(!valid(object, command));
            command.pitch = 0.f;
            command.yawRate = 180.1f;
            CHECK(!valid(object, command));
            command.yawRate = 0.f;
            command.right = std::numeric_limits<float>::infinity();
            CHECK(!valid(object, command));
            command.right = 0.f;
            command.header.phase = Control;
            CHECK(!valid(object, command));
            command.header = object.header;
            registered.action = AddToMenu | DefineObject | DefineDeck;
            CHECK(!valid(request, registered));
            request.health |= SupportsDeck;
            CHECK(valid(request, registered));
            DeckResult deck{command, LeaveHelm, 0, 0};
            CHECK(valid(object, deck));
            object.held = OnDeck;
            CHECK(!valid(object, deck));
            deck.action = UseStation;
            CHECK(!valid(object, deck));
            object.held |= AtPort | StationReady;
            CHECK(valid(object, deck));
            deck.walkRight = std::numeric_limits<float>::quiet_NaN();
            CHECK(!valid(object, deck));
            deck.walkRight = 1.f;
            deck.action = TakeHelm;
            CHECK(valid(object, deck));
            object.mode = ObjectAir;
            CHECK(!valid(object, deck));
            object.mode = 0;
            CHECK(!valid(object, command));
        }
        {
            reg.actions |= DefineParts;
            CHECK(!valid(styleFrame, reg));
            styleFrame.context |= SupportsParts;
            CHECK(valid(styleFrame, reg));
            VehicleFrame car{};
            car.header = {Vehicle, Register};
            VehicleResult registered{car.header};
            registered.action = AddToMenu | DefineParts;
            CHECK(!valid(car, registered));
            car.health = SupportsParts;
            CHECK(valid(car, registered));
            PartLayout layout{{Vehicle, ModelLayout}};
            CHECK(!valid(layout.header, layout));
            CHECK(layout.add(82) && layout.add(1) && !layout.add(1));
            CHECK(valid(layout.header, layout));
            CHECK(!valid(Header{Ability, ModelLayout}, layout));
            layout.nodes[1] = 82;
            CHECK(!valid(layout.header, layout));
            layout.nodes[1] = 1;
            PoseResult pose{{Vehicle, ModelPose}};
            CHECK(validPose(pose.header, layout, pose));
            CHECK(pose.add(82, {1,2,-3}, {1,0,0}, -67.5f));
            CHECK(pose.move(1, {0, 0.3f, 0}) && !pose.move(1, {}));
            CHECK(validPose(pose.header, layout, pose));
            CHECK(!validPose(Header{Ability, ModelPose}, layout, pose));
            auto bad = pose;
            bad.parts[1].node = 82;
            CHECK(!validPose(pose.header, layout, bad));
            bad.parts[1].node = 2;
            CHECK(!validPose(pose.header, layout, bad));
            bad = pose;
            bad.parts[0].axis = {};
            CHECK(!validPose(pose.header, layout, bad));
            bad = pose;
            bad.parts[1].pivot.z = std::numeric_limits<float>::quiet_NaN();
            CHECK(!validPose(pose.header, layout, bad));
            bad = pose;
            bad.parts[0].offset.x = std::numeric_limits<float>::infinity();
            CHECK(!validPose(pose.header, layout, bad));
            bad = pose;
            bad.parts[0].degrees = 3601.f;
            CHECK(!validPose(pose.header, layout, bad));
            bad.count = 0xffffffffu;
            CHECK(!validPose(pose.header, layout, bad));
            for (unsigned i = 2; i < MaxPosedParts; ++i) {
                CHECK(layout.add(i) && pose.move(i, {}));
            }
            CHECK(!layout.add(96) && !pose.move(96, {}));
            CHECK(valid(layout.header, layout) && validPose(pose.header, layout, pose));
            layout.count = MaxPosedParts + 1;
            CHECK(!valid(layout.header, layout) && !validPose(pose.header, layout, pose));
        }
        MotionResult motion{{Ability,MotionProfile},-45,130,.12f};
        CHECK(valid(motion.header,motion));
        motion.upperCm = std::numeric_limits<float>::quiet_NaN();
        CHECK(!valid(motion.header,motion));
        VehicleFrame input{};
        input.header = {Vehicle,Register};
        VehicleResult accepted{input.header};
        accepted.action = AddToMenu | DefineMotion;
        CHECK(!valid(input,accepted));
        input.health = SupportsMotion;
        CHECK(valid(input,accepted));
        accepted.action = DefineMotion;
        CHECK(!valid(input,accepted));
        accepted.action = AddToMenu | DefineGarage;
        CHECK(!supportsGarage(input) && !valid(input,accepted));
        input.health = SupportsGarage;
        CHECK(supportsGarage(input) && valid(input,accepted));
        accepted.action |= DefineMotion;
        CHECK(!valid(input,accepted));
        input.health |= SupportsMotion;
        CHECK(valid(input,accepted));
        accepted.action |= 2048;
        CHECK(!valid(input,accepted));
        accepted.action = DefineGarage;
        CHECK(!valid(input,accepted));
        input.header.phase = GarageProfile;
        CHECK(!supportsGarage(input));
        auto card = garage::car(input.header, "Cars", "Canal Coupe");
        CHECK(valid(input,card) && card.count == 20);
        for (auto shape : {garage::Shape::Car, garage::Shape::Ship, garage::Shape::Bike, garage::Shape::Plane,
                           garage::Shape::Helicopter, garage::Shape::Rocket}) {
            auto icon = garage::icon(input.header,shape,"Vehicles","Tuned",0xff0000ff,0x443399ff);
            CHECK(valid(input,icon));
            bool paint{}, trim{};
            for (unsigned i = 0; i < icon.count; ++i) {
                paint |= icon.layers[i].rgba == 0x443399ff;
                trim |= icon.layers[i].rgba == 0xff0000ff;
            }
            CHECK(paint && trim);
        }
        CHECK(!card.polygon(0xffffffff,IconPoint{1,1},IconPoint{8,5},IconPoint{4,5}));
        CHECK(!valid(input,garage::car(input.header,"Leading ", "Car")));
        CHECK(!valid(input,garage::car(input.header,"","Car")));
        CHECK(!valid(input,garage::car(input.header,"Cars","&2X")));
        CHECK(!valid(input,garage::car(input.header,"Cars","Car",0x12345600)));
        CHECK(!valid(input,garage::car(input.header,"12345678901234567890123456789012","Car")));
        card.layers[0].corners[1].x = 37;
        CHECK(!valid(input,card));
        card.layers[0].corners[1].x = 36;
        card.layers[0].count = 8;
        CHECK(!valid(input,card));
        card.layers[0].count = 7;
        card.layers[0].rgba = 0xff225500;
        CHECK(!valid(input,card));
        card = {input.header, "Bikes", "Ride", 0x443399ff};
        CHECK(!valid(input,card));
        CHECK(!card.polygon(0xffffffff,IconPoint{-37,0},IconPoint{12,-34},IconPoint{12,34}));
        CHECK(card.polygon(0xffffffff,IconPoint{-36,0},IconPoint{12,-34},IconPoint{12,34}));
        CHECK(card.count == 1 && valid(input,card));
        card.count = 21;
        CHECK(!valid(input,card));
        card.count = 1;
        card.header.phase = MenuLayout;
        CHECK(!valid(input,card));
        card.header = input.header;
        for (char& ch : card.name) ch = 'x';
        CHECK(!valid(input,card));
        motion = {{Vehicle,MotionProfile},0,0,0,10,1.3f,.45f,.85f,.7f};
        CHECK(valid(motion.header,motion));
        CHECK(!valid(Header{Ability,MotionProfile},motion));
        motion.followSeconds = .12f;
        CHECK(!valid(motion.header,motion));
        motion.followSeconds = 0;
        motion.closeSeconds = 0;
        CHECK(!valid(motion.header,motion));
        motion.closeSeconds = 1;
        motion.swing = 1.01f;
        CHECK(!valid(motion.header,motion));
        motion.swing = 1;
        motion.distanceMultiplier = std::numeric_limits<float>::infinity();
        CHECK(!valid(motion.header,motion));
        input.header = {Vehicle,MenuLayout};
        MenuResult menu{input.header};
        CHECK(valid(input,menu) && menu.add(Remove,"Return") && !valid(input,menu));
        input.flags = Parked;
        CHECK(menu.add(Place,"Move") && valid(input,menu) && !menu.add(Place));
        menu.rows[1].action = Remove;
        CHECK(!valid(input,menu));
        menu.rows[1].action = Place;
        menu.doorButton = InteractSquare;
        CHECK(menu.text(menu.title,"Coup\xc3\xa9") && valid(input,menu));
        for (auto bad : {"&2T","a\nb","\xc0\x80","\xe0\x80\x80","\xed\xa0\x80","\xf4\x90\x80\x80","\xc3"})
            CHECK(menu.text(menu.prompt,bad) && !valid(input,menu));
        CHECK(menu.text(menu.prompt,"Enter") && valid(input,menu));
        input.flags = Driving;
        CHECK(!valid(input,menu));
        menu.count = 0;
        CHECK(valid(input,menu));
        for (char& ch : menu.notice) ch = 'x';
        CHECK(!valid(input,menu));
        CHECK(!guest.load(fixture(), Basic | UiMenu, Basic | UiMenu));
        CHECK(!guest.load(fixture(), Basic | UiMenu | AbilityControl, Basic | UiMenu | AbilityControl));
        Header h{Ability,Presentation};
        PanelResult panel{h};
        CHECK(valid(h,panel));
        CHECK(panel.button(472,404) && panel.bar(499,410,85,6,40,0xff5566ff)
              && panel.label(586,402,14,"72%") && valid(h,panel));
        panel.items[1].value = 101;
        CHECK(!valid(h,panel));
        panel.items[1].value = 0;
        panel.items[1].x = std::numeric_limits<int>::max();
        CHECK(!valid(h,panel));
        panel.items[1].x = 499;
        panel.items[2].text[0] = 9;
        CHECK(!valid(h,panel));
        panel.items[2].text[0] = '7';
        CHECK(valid(h,panel));
        panel.header.kind = h.kind = Vehicle;
        CHECK(!valid(h,panel));
        panel = PanelResult{h};
        CHECK(panel.rect(12,12,120,21,0x443399ff));
        while (panel.count < 12) CHECK(panel.rect(12,12,5,5,0xffffffff));
        CHECK(valid(h,panel) && !panel.rect(12,12,3,3,0xffffffff));
        ++panel.count;
        CHECK(!valid(h,panel));
        CHECK(!guest.load(fixture(), Basic | HudPanel, Basic | HudPanel));
        AbilityFrame a{};
        a.header = {Ability, Register};
        AbilityResult r{};
        r.header = a.header;
        r.actions = EquipR2;
        CHECK(!valid(a,r));
        a.testWorld = 1;
        CHECK(valid(a,r));
        a.header.phase = r.header.phase = Activate;
        r.actions = GadgetBeginJump;
        CHECK(!valid(a,r));
        r.actions |= GadgetAllow;
        CHECK(valid(a,r));
        a.header.phase = r.header.phase = Propulsion;
        r.actions = GadgetExhaust;
        r.emitterHalfSpanCm = std::numeric_limits<float>::quiet_NaN();
        CHECK(!valid(a,r));
        VehicleFrame v{};
        v.header = {Vehicle, Placement};
        VehicleResult o{};
        o.header = v.header;
        o.action = Ahead;
        o.clearanceCm = 115;
        CHECK(valid(v,o));
        o.clearanceCm = 601;
        CHECK(!valid(v,o));
        v.header.phase = o.header.phase = Interaction;
        v.flags = Driving;
        o.action = AllowMenu;
        CHECK(!valid(v,o));
        v.flags = Parked;
        o.action = AllowDoor;
        v.doorDistanceCm = 301;
        CHECK(!valid(v,o));
        v.doorDistanceCm = 100;
        CHECK(valid(v,o));
        CHECK(!setApproach(v,o,43,.55f,2));
        CHECK(o.action == AllowDoor);
        v.interactionFeatures = SupportsApproach;
        CHECK(setApproach(v,o,43,.55f,2) && valid(v,o));
        auto request = o;
        request.approachSpeed = 1.01f;
        CHECK(!valid(v,request));
        request = o;
        request.handleReachCm = 0;
        CHECK(!valid(v,request));
        request = o;
        request.approachSeconds = std::numeric_limits<float>::quiet_NaN();
        CHECK(!valid(v,request));
        request = o;
        request.action = DefineApproach;
        CHECK(!valid(v,request));
        v.flags = Driving;
        CHECK(!valid(v,o));
        v.flags = Parked;
        v.interactionFeatures = 0;
        CHECK(!valid(v,o));
        v.header.phase = o.header.phase = WaterContact;
        o.action = 2;
        o.sinkSeconds = 1.6f;
        o.sinkSpeedCm = 130.f;
        v.depthCm = 100;
        v.thresholdCm = 50;
        v.flags = Driving | SinkEnabled;
        CHECK(!valid(v,o));
        v.flags |= FatalEnabled;
        CHECK(valid(v,o));
        v.header.phase = o.header.phase = GuardImpact;
        v.health = 8;
        o.damage = 9;
        o.recovery = 0;
        CHECK(!valid(v,o));
    }
    if (argc == 5 || argc == 6) {
        using namespace slyforge::behavior;
        std::ifstream jet(argv[3], std::ios::binary), car(argv[4], std::ios::binary);
        CHECK(jet.good() && car.good());
        Bytes thrust(std::istreambuf_iterator<char>{jet}, {}), drive(std::istreambuf_iterator<char>{car}, {});
        constexpr auto jetRights = Basic | AbilityControl, carRights = Basic | VehicleControl;
        CHECK(!guest.load(thrust, grants, grants));
        CHECK(!guest.load(thrust, jetRights, carRights));
        CHECK(guest.load(thrust, jetRights, jetRights));
        AbilityFrame missingGrant{};
        missingGrant.header = {Ability, Presentation};
        PanelResult denied{};
        CHECK(!Guest::dispatch(&guest,0,&missingGrant,sizeof missingGrant,&denied,sizeof denied));
        Scope pack(Jetpack, "test:jetpack", Guest::dispatch, &guest);
        AbilityFrame in{{Jetpack, Reservoir},1,0,0,100,0,100,30,26,36,45};
        AbilityResult out{};
        CHECK(!run("unrelated", .5f, in, out));
        CHECK(run("test:jetpack", .5f, in, out) && out.fuel == 85 && out.heat == 18);
        CHECK(guest.shutdown());
        CHECK(guest.load(drive, carRights, carRights));
        CHECK(!run("test:jetpack", .5f, in, out));
        Scope coupe(Coupe, "test:coupe", Guest::dispatch, &guest);
        VehicleFrame input{{Coupe, Impact}};
        input.health = 100;
        input.impactKmh = 32;
        input.thresholdKmh = 12;
        input.damagePerKmh = 1.25f;
        VehicleResult result{};
        CHECK(run("test:coupe", .016f, input, result) && result.damage == 25);
        CHECK(guest.shutdown());
        std::printf("compiled behavior frames: fuel %.1f heat %.1f damage %d\n", out.fuel, out.heat, result.damage);
        // Optional sixth argument is a compiled vehicle with an invalid card.
        // A denied profile must stay absent. Failed replacements must leave
        // the prior module, card and motion profile alive.
        if (argc == 6) {
            std::ifstream malformed(argv[5], std::ios::binary);
            CHECK(malformed.good());
            Bytes bad(std::istreambuf_iterator<char>{malformed}, {});
            CHECK(guest.load(drive, carRights, carRights));
            CHECK(guest.registration(false) == AddToMenu && !guest.garage());
            input.header = {Vehicle, GarageProfile};
            GarageResult reply{};
            CHECK(!Guest::dispatch(&guest, 0, &input, sizeof input, &reply, sizeof reply));
            CHECK(guest.shutdown());
            constexpr auto menuRights = carRights | UiMenu;
            CHECK(guest.load(drive, menuRights, menuRights));
            CHECK(guest.registration(true) == AddToMenu && guest.garage() && guest.motion());
            CHECK(valid(input,*guest.garage()) && !Guest::dispatch(&guest, 0, &input, sizeof input, &reply, sizeof reply));
            const auto prior = *guest.garage();
            bool restart{};
            CHECK(!guest.replaceCode(bad,&restart) && restart);
            CHECK(guest.alive() && guest.motion() && guest.garage()
                  && std::string(guest.garage()->name) == prior.name);
            CHECK(guest.replaceCode(drive) && guest.garage() && guest.motion());
            std::printf("vehicle garage card %s / %s (%u layers), grants and reload passed\n",
                        guest.garage()->category, guest.garage()->name, guest.garage()->count);
            CHECK(guest.shutdown() && !guest.garage());
            CHECK(guest.load(bad, menuRights, menuRights));
            CHECK(!guest.registration(false) && !guest.alive() && !guest.garage());
        }
    }
#endif
    CHECK(host.endFrame() == Status::Ok);
    std::puts("WAMR guest tests passed");
}
