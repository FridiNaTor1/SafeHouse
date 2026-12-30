// Link with cane_editor_model and miniz. Pass the built-in attachment and body
// GLBs from the two format 3 sample projects as arguments.
#ifdef NDEBUG
#undef NDEBUG
#endif
#include "../asset_api_impl.h"
#include <cassert>
#include <cstdio>
#include <fstream>

namespace api = slyforge::commands::assetApi;
using namespace sly::assets;
using slyforge::Status;

static Status resolve(api::Store& store, std::string_view id, Role role, Handle& h) {
    Lookup key{role, {}};
    assert(id.size() <= MaxId);
    std::memcpy(key.id, id.data(), id.size());
    return store.dispatch(Resolve, &key, sizeof key, &h, sizeof h);
}
static Status info(api::Store& store, Handle h, Info& out) {
    return store.dispatch(GetInfo, &h, sizeof h, &out, sizeof out);
}

int main(int argc, char** argv) {
    assert(argc == 3);
    api::Store a, b;
    for (int i = 1; i < argc; ++i) {
        std::ifstream f(argv[i], std::ios::binary);
        assert(f);
        api::Bytes model(std::istreambuf_iterator<char>{f}, {});
        const char* id = i == 1 ? "attachment" : "body";
        assert(a.bind({{id, model}}) && b.bind({{id, model}}));
        Handle first{}, other{};
        Info reply{};
        assert(resolve(a, id, Model, first) == Status::Ok);
        assert(resolve(a, id, Model, other) == Status::Ok && first == other);
        assert(resolve(b, id, Model, other) == Status::Ok && first != other);
        assert(info(a, other, reply) == Status::Stale && info(b, first, reply) == Status::Stale);
        api::Bytes request;
        assert(a.prepare(&first, sizeof first, 8, request) == Status::Ok);
        assert(b.load(request) == Status::Stale);
        assert(a.load(request) == Status::Ok && a.load(request) == Status::Ok);
        assert(info(a, first, reply) == Status::Ok && reply.ready && reply.bytes == model.size());
        std::printf("%s bytes=%u parts=%u verts=%u triangles=%u min=(%f,%f,%f) max=(%f,%f,%f)\n", id,
            reply.bytes, reply.parts, reply.vertices, reply.triangles, reply.min[0], reply.min[1], reply.min[2],
            reply.max[0], reply.max[1], reply.max[2]);
        assert(a.bind({{id, model}}));
        assert(a.load(request) == Status::Stale && info(a, first, reply) == Status::Stale);
        assert(resolve(a, id, Model, other) == Status::Ok && other != first);
        assert(info(a, other, reply) == Status::Ok && !reply.ready && !reply.vertices);
        a.clear();
        assert(info(a, other, reply) == Status::Stale);
        model.pop_back();
        api::Decoded decoded;
        assert(api::decodeModel(model, decoded, reply) == Status::Invalid);
    }

    cane::editor::model::Image pixels{"stripe", 2, 1, {12, 34, 56, 78, 90, 12, 34, 56}};
    auto encoded = cane::editor::model::pngBytes(pixels);
    api::Decoded decoded;
    Info image{};
    assert(api::decodeImage(encoded, decoded, image) == Status::Ok);
    assert(image.width == 2 && image.height == 1 && decoded.rgba == pixels.rgba);
    assert(!a.bind({{"badge.png", encoded}, {"badge.glb", encoded}}));
    assert(!a.bind({{"body.png", encoded}}));
    assert(!a.bind({{"../badge.png", encoded}}));
    assert(!a.bind({{"large.glb", api::Bytes(1024 * 1024 + 1)}}));
    assert(!a.bind({{"body", encoded}, {"attachment", encoded}}));
    assert(!a.bind({{"com9.png", encoded}}));
    {
        api::Files files;
        for (int i = 0; i < 32; ++i) files.emplace_back("tile" + std::to_string(i) + ".png", encoded);
        assert(a.bind(files));
        auto staged = api::Store::stageReload(files);
        assert(staged);
        Handle last{};
        api::Bytes request;
        assert(resolve(*staged, "tile31", Image, last) == Status::Ok);
        assert(staged->prepare(&last, sizeof last, 8, request) == Status::Ok);
        assert(staged->load(request) == Status::Ok);
        assert(info(*staged, last, image) == Status::Ok && image.ready);
        files.emplace_back("tile32.png", encoded);
        assert(!a.bind(files) && !api::Store::stageReload(files));
        files.back().first = "body"; // One built-in model gets its own slot and byte allowance.
        assert(a.bind(files));
        files.front().second.back() ^= 1;
        assert(!api::Store::stageReload(files));
        assert(info(*staged, last, image) == Status::Ok && image.ready);
    }
    {
        api::Files files;
        for (int i = 0; i < 8; ++i) files.emplace_back("clip" + std::to_string(i) + ".wav", api::Bytes(1024 * 1024));
        files.emplace_back("attachment", api::Bytes(1024 * 1024));
        assert(a.bind(files));
        files.emplace_back("extra.glb", api::Bytes(1));
        assert(!a.bind(files));
    }
    {
        const auto texture = cane::editor::model::pngBytes({"solid", 1024, 1024, api::Bytes(4 * 1024 * 1024)});
        api::Files files;
        Handle handles[9]{};
        for (int i = 0; i < 9; ++i) files.emplace_back("tex" + std::to_string(i) + ".png", texture);
        assert(a.bind(files));
        api::Bytes request;
        for (int i = 0; i < 9; ++i) {
            assert(resolve(a, "tex" + std::to_string(i), Image, handles[i]) == Status::Ok);
            assert(a.prepare(&handles[i], sizeof(Handle), 8, request) == Status::Ok);
            assert(a.load(request) == (i < 8 ? Status::Ok : Status::Limit));
        }
        assert(info(a, handles[8], image) == Status::Ok && !image.ready);
        assert(a.dispatch(Release, &handles[0], sizeof(Handle), nullptr, 0) == Status::Ok);
        assert(a.load(request) == Status::Ok);
    }
    const std::string full(MaxId, 'a');
    assert(a.bind({{full + ".png", encoded}}));
    Handle h = 21;
    assert(resolve(a, full, Model, h) == Status::Invalid && h == 21);
    assert(resolve(a, full, Image, h) == Status::Ok && h != 21);
    assert(resolve(a, std::string_view("a\0b", 3), Image, h) == Status::Invalid);
    assert(a.dispatch(Release, &h, sizeof h, &image, 1) == Status::Invalid);
    api::Bytes request;
    assert(a.prepare(&h, 8, 8, request) == Status::Ok);
    assert(a.dispatch(Release, &h, 8, nullptr, 0) == Status::Ok);
    assert(resolve(a, full, Image, h) == Status::Ok && a.load(request) == Status::Stale);
    auto old = h;
    a.resetHandles();
    assert(info(a, old, image) == Status::Stale);
    assert(resolve(a, full, Image, h) == Status::Ok && h!=old);
    assert(info(a, h, image) == Status::Ok && !image.ready && image.bytes==encoded.size());
    // A failed decode must leave active requests, handles and bytes intact.
    auto invalid = encoded;
    invalid.back() ^= 1;
    assert(!api::Store::stageReload({{"tile.png", encoded}, {"tail.png", invalid}}));
    assert(!api::Store::stageReload({{"sound.wav", encoded}}));
    assert(!api::Store::stageReload({{"actor.glb", encoded}}));
    assert(!api::Store::stageReload({{"body", encoded}}));
    assert(info(a, h, image) == Status::Ok && !image.ready);
    auto replacement = api::Store::stageReload({{"tile.png", encoded}});
    assert(replacement && a.prepare(&h, 8, 8, request) == Status::Ok);
    a.resetHandles();
    a.swap(*replacement);
    assert(a.load(request) == Status::Stale && info(a, h, image) == Status::Stale);
    assert(resolve(a, "tile", Image, h) == Status::Ok && info(a, h, image) == Status::Ok && !image.ready);
    assert(a.prepare(&h, 8, 8, request) == Status::Ok && a.load(request) == Status::Ok);
    assert(info(a, h, image) == Status::Ok && image.ready && image.width == 2 && image.height == 1);
    encoded.back() ^= 1;
    assert(api::decodeImage(encoded, decoded, image) == Status::Invalid);
    std::puts("PASS private stores, reload, quotas, revoked requests, RGBA and GLB");
}
