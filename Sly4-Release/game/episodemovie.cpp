// The movies between the jobs. See episodemovie.h.
#include "episodemovie.h"
#include "data.h"
#include "game.h"
#include "movie.h"

#include "agl/agl.h"
#include "pad_state.h"

#include <exception>

namespace cane::sly4 {

struct EpisodeMovie::Impl {
    GameApp& app;
    std::unique_ptr<BinkMovie> movie;
    MovieFrame next;
    bool haveNext = false;
    float time = 0;
    agl::Texture2D texture = 0;
    explicit Impl(GameApp& a) : app(a) {}
    ~Impl() {
        if (texture) agl::DestroyTexture2D(texture);
    }
};

EpisodeMovie::EpisodeMovie(GameApp& app, const std::string& path) : m(std::make_unique<Impl>(app)) {
    try {
        m->movie = std::make_unique<BinkMovie>(installedFile(app.Root(), app.Manifest(), path));
        m->haveNext = m->movie->Next(&m->next);
        app.Trace("movie %s: %lld frames", path.c_str(), static_cast<long long>(m->movie->FrameCount()));
    } catch (const std::exception& error) {
        app.Trace("movie %s: %s", path.c_str(), error.what());
        m->movie.reset();
    }
}

EpisodeMovie::~EpisodeMovie() = default;

bool EpisodeMovie::Update(float dt, uint32_t pressed) {
    if (!m->movie) return false;
    if (pressed & (ape::Pad_Start | ape::Pad_Circle)) {
        m->app.Trace("movie skipped at %.2f s", m->time);
        return false;
    }
    m->time += dt;
    while (m->haveNext && m->next.seconds <= m->time + 1e-4) {
        if (m->texture) agl::DestroyTexture2D(m->texture);
        m->texture = agl::CreateTexture2D(m->next.width, m->next.height, m->next.rgba.data());
        m->haveNext = m->movie->Next(&m->next);
    }
    return m->haveNext || m->time < float(double(m->movie->FramesDecoded()) * m->movie->FrameSeconds());
}

void EpisodeMovie::Draw() {
    // (the 1280x720 space, letterboxed, as the startup movie)
    const uint8_t black[4] = {0, 0, 0, 255};
    agl::Set2DScale(1, 1);
    agl::Begin2D(m->app.Window());
    agl::Clear2D(black);
    if (!m->texture) return;
    const float w = 1280, h = 720;
    const agl::Vertex2D v[6] = {{0, 0, 0, 0, 255, 255, 255, 255}, {w, 0, 1, 0, 255, 255, 255, 255},
                                {w, h, 1, 1, 255, 255, 255, 255}, {0, 0, 0, 0, 255, 255, 255, 255},
                                {w, h, 1, 1, 255, 255, 255, 255}, {0, h, 0, 1, 255, 255, 255, 255}};
    agl::Draw2D(m->texture, v, 6, 0);
}

}  // namespace cane::sly4
