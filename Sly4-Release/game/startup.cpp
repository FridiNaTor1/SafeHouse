// The boot before the title: the startup cards and the Sanzaru movie. See startup.h.
#include "startup.h"
#include "data.h"
#include "game.h"
#include "movie.h"

#include "agl/agl.h"
#include "gui/gui_widget.h"
#include "pad_state.h"
#include "psarc.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <stdexcept>
#include <string>

namespace cane::sly4 {
namespace {

constexpr int kCardWidth = 1280, kCardHeight = 720;
// (RPCS3, GameApp phase 5's substate: delay, fade in, hold, fade out; the unattended pair takes about 12.4 s)
constexpr float kFadeInAt = 0.167f, kFade = 1.0f, kHold = 4.0f, kSkipAfter = 2.35f;
constexpr uint32_t kSkipButtons = ape::Pad_Cross | ape::Pad_Circle | ape::Pad_Square | ape::Pad_Triangle | ape::Pad_Start;
constexpr const char* kCards[] = {"GUI/Screens/Epilepsy_EN.tga", "GUI/Screens/Sony_EN.tga"};
constexpr const char* kMovie = "MOVIES/SANZARUSPLASH.BIK";

agl::Texture2D loadCard(const Assets& archive, const char* path) {
    constexpr size_t maxTgaSize = 4 * kCardWidth * kCardHeight + 4096;
    const auto bytes = readMember(archive, path, maxTgaSize);
    // (both US cards are authored at 1280x720: the extent is checked before decoding)
    if (bytes.size() < 18 || (bytes[12] | bytes[13] << 8) != kCardWidth || (bytes[14] | bytes[15] << 8) != kCardHeight)
        throw std::runtime_error("Unexpected startup card dimensions: " + std::string(path));
    int width, height;
    std::vector<uint8_t> rgba;
    if (!gui::DecodeTga(bytes.data(), bytes.size(), &width, &height, rgba))
        throw std::runtime_error("Could not decode startup card: " + std::string(path));
    const agl::Texture2D texture = agl::CreateTexture2D(width, height, rgba.data());
    if (!texture) throw std::runtime_error("Could not upload startup card: " + std::string(path));
    return texture;
}

// a full-screen picture in the 1280x720 space (letterboxed), tinted by opacity over black
void drawPicture(GLFWwindow* window, agl::Texture2D texture, uint8_t opacity) {
    const uint8_t black[4] = {0, 0, 0, 255};
    agl::Set2DScale(1, 1);
    agl::Begin2D(window);
    agl::Clear2D(black);
    if (!texture || !opacity) return;
    const float w = kCardWidth, h = kCardHeight;
    const agl::Vertex2D v[6] = {{0, 0, 0, 0, 255, 255, 255, opacity}, {w, 0, 1, 0, 255, 255, 255, opacity},
                                {w, h, 1, 1, 255, 255, 255, opacity}, {0, 0, 0, 0, 255, 255, 255, opacity},
                                {w, h, 1, 1, 255, 255, 255, opacity}, {0, h, 0, 1, 255, 255, 255, opacity}};
    agl::Draw2D(texture, v, 6, 0);
}

}  // namespace

struct Startup::Impl {
    GameApp& app;
    int card = 0;
    float time = 0;           // in the current card / the movie
    float fadeOutAt = kFadeInAt + kFade + kHold;
    agl::Texture2D cardTexture = 0;
    std::unique_ptr<BinkMovie> movie;
    MovieFrame next;          // the decoded frame waiting for its time
    bool haveNext = false;
    agl::Texture2D movieTexture = 0;

    explicit Impl(GameApp& a) : app(a) {}
    ~Impl() {
        if (cardTexture) agl::DestroyTexture2D(cardTexture);
        if (movieTexture) agl::DestroyTexture2D(movieTexture);
    }
    void startCard() {
        if (cardTexture) agl::DestroyTexture2D(cardTexture);
        cardTexture = loadCard(app.Archive(), kCards[card]);
        time = 0;
        fadeOutAt = kFadeInAt + kFade + kHold;
        app.Trace("startup card %s", kCards[card]);
    }
    void startMovie() {
        if (cardTexture) agl::DestroyTexture2D(cardTexture);
        cardTexture = 0;
        app.SetPhase(Phase::StartupMovie);
        time = 0;
        movie = std::make_unique<BinkMovie>(installedFile(app.Root(), app.Manifest(), kMovie));
        // (its sound: the Bink tracks 100 .. 103 mixed, movie.cpp; 0 when the FFmpeg build lacks binkaudio_dct)
        app.Trace("startup movie %s: %lld frames, %d sound tracks", kMovie, static_cast<long long>(movie->FrameCount()),
                  movie->AudioTracks());
        haveNext = movie->Next(&next);
    }
    // the movie's frame for the current time (decoding past the ones whose time has gone)
    // false after the last frame's time
    bool advanceMovie() {
        while (haveNext && next.seconds <= time + 1e-4) {
            if (movieTexture) agl::DestroyTexture2D(movieTexture);
            movieTexture = agl::CreateTexture2D(next.width, next.height, next.rgba.data());
            haveNext = movie->Next(&next);
        }
        return haveNext || time < float(double(movie->FramesDecoded()) * movie->FrameSeconds());
    }
};

Startup::Startup(GameApp& app) : m(std::make_unique<Impl>(app)) {
    app.SetPhase(Phase::StartupCards);
    m->startCard();
}

Startup::~Startup() = default;

bool Startup::Update(float dt, uint32_t pressed) {
    m->time += dt;
    if (!m->movie) {
        if ((pressed & kSkipButtons) && m->time >= kFadeInAt + kFade + kSkipAfter)
            m->fadeOutAt = std::min(m->fadeOutAt, m->time);
        if (m->time < m->fadeOutAt + kFade) return true;
        if (++m->card < int(std::size(kCards))) m->startCard();
        else m->startMovie();
        return true;
    }
    // (the movie: START, or Circle / Escape, skips it; the original's skip buttons are not verified yet)
    if (pressed & (ape::Pad_Start | ape::Pad_Circle)) {
        m->app.Trace("startup movie skipped at %.2f s", m->time);
        return false;
    }
    if (!m->advanceMovie()) {
        m->app.Trace("startup movie: %lld frames", static_cast<long long>(m->movie->FramesDecoded()));
        return false;
    }
    return true;
}

void Startup::Draw(int, int) {
    GLFWwindow* window = m->app.Window();
    if (m->movie) {
        drawPicture(window, m->movieTexture, 255);
        return;
    }
    const float t = m->time;
    const float opacity = std::clamp(std::min(t - kFadeInAt, m->fadeOutAt + kFade - t), 0.0f, kFade) / kFade;
    drawPicture(window, m->cardTexture, uint8_t(std::lround(255 * opacity)));
}

}  // namespace cane::sly4
