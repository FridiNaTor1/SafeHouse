// Compiled by Test-Story.py with small, deterministic session fixtures.
#include "command_session.h"
#include "story_wave.h"
#include "../audio.h"
#include "../../tools/SlyForgeSDK/guest/include/sly/story.h"
#include <cassert>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <thread>

// No Bluetooth controller in the isolated mixer test.
std::string ActiveSonyControllerPath() { return {}; }
unsigned SonyControllerGeneration() { return 0; }

using namespace slyforge;
using namespace slyforge::commands;
namespace story = storyApi;
namespace audio = sly::audio;
namespace talk = sly::dialogue;
namespace film = sly::timeline;

using Bytes = std::vector<uint8_t>;
Bytes wave() {
    // Mono signed 16-bit, 8 kHz, one two-sample period. Exercise tiny loops.
    return {'R','I','F','F',40,0,0,0,'W','A','V','E','f','m','t',' ',16,0,0,0,1,0,1,0,
            64,31,0,0,128,62,0,0,2,0,16,0,'d','a','t','a',4,0,0,0,0,64,0,32};
}

template<class T> Status command(Session& session, unsigned op, const T& in, uint64_t ticket=100) {
    Bytes bytes;
    const auto status = session.story.prepare(session, op, &in, sizeof in, 8, bytes);
    if (status != Status::Ok) return status;
    return session.story.commit(session, op, bytes, ticket);
}
template<class T> T get(Session& s, unsigned op, uint64_t id) {
    T result{};
    assert(s.story.query(s, op, &id, sizeof id, &result, sizeof result) == Status::Ok);
    return result;
}
int main() {
    Host host;
    assert(host.start() == Status::Ok && host.loadWorld(1) == Status::Ok);
    Session s{}, other{};
    s.host = other.host = &host;
    s.base = other.base = Basic | CameraRead | CameraWrite;
    assert(host.grant(s.base, s.base, s.who) == Status::Ok);
    assert(host.grant(other.base, other.base, other.who) == Status::Ok);
    assert(host.beginFrame() == Status::Ok);
    const CameraView base{{0,0,0},{0,1,0},{0,0,1},60};
    host.sampleCamera(base);
    s.assets.bytes = wave();
    for (unsigned i=0; i<48; ++i) {
        Bytes truncated(s.assets.bytes.begin(), s.assets.bytes.begin()+i);
        assert(story::validateWave(truncated) == Status::Invalid);
    }
    for (unsigned i : {0,4,8,12,16,20,22,28,32,34,36,40}) {
        auto malformed = wave();
        malformed[i] = 255;
        assert(story::validateWave(malformed) == Status::Invalid);
    }
    assert(story::validateWave(Bytes(1024*1024+1)) == Status::Limit);
    const auto clip = audio::Clip{42, audio::Effects, 1};
    assert(command(s,300,clip) == Status::Denied);
    Bytes malformedRequest;
    assert(s.story.prepare(s,300,&clip,sizeof clip,4,malformedRequest) == Status::Invalid);
    const unsigned grants = AudioWrite | DialogueWrite | CinematicWrite | AnimationWrite;
    other.rights = s.rights = grants;
    assert(s.story.prepare(s,300,&clip,sizeof clip-1,8,malformedRequest) == Status::Invalid);
    assert(s.story.prepare(s,300,&clip,sizeof clip,8,malformedRequest) == Status::Ok);
    s.rights = 0;
    assert(s.story.commit(s,300,malformedRequest,5) == Status::Denied);
    s.rights = grants;
    assert(command(s,300,audio::Clip{44,0,1}) == Status::Stale);
    assert(command(s,300,audio::Clip{42,3,1}) == Status::Invalid);
    assert(command(s,302,audio::Gain{0,NAN}) == Status::Invalid);
    assert(command(s,302,audio::Gain{0,0}) == Status::Ok);
    assert(command(s,300,clip,1) == Status::Ok);
    assert(command(other,303,audio::Fade{1,0,0}) == Status::Stale);
    assert(command(s,301,audio::Emitter{1,{100,0,0},200}) == Status::Ok);
    assert(command(s,302,audio::Gain{0,0.8f}) == Status::Ok);
    auto state = get<audio::State>(s,315,1);
    assert(state.left == 0 && state.right == .4f);
    for (int i=0; i<12; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(15));
        s.story.tick(s,.015f);
    }
    assert(command(s,303,audio::Fade{1,.5f,0}) == Status::Ok);
    s.story.tick(s,.25f);
    state = get<audio::State>(s,315,1);
    assert(state.right == .2f && state.fadeRemaining == .25f);
    s.story.tick(s,0);
    assert(get<audio::State>(s,315,1).fadeRemaining == .25f);
    s.story.tick(s,.25f);
    assert(command(s,303,audio::Fade{1,0,0}) == Status::Stale);
    assert(command(s,302,audio::Gain{0,0}) == Status::Ok);
    for (unsigned i=0; i<4; ++i) assert(command(s,300,clip,i+1) == Status::Ok);
    assert(command(s,300,clip) == Status::Limit);
    s.story.clear();
    puts("PASS WAV, playback, attenuation, pan, gain, fade, pause, quota, ownership");
    assert(command(s,302,audio::Gain{2,0}) == Status::Ok);
    talk::Script script{5,2,{{42,"Operator","Pick one.","",2,{{"Enter",1},{"Exit",talk::End}}},
                              {0,"Operator","Door open.","",0,{}}}};
    script.nodes[0].options[0].next = 0;
    assert(command(s,304,script) == Status::Invalid);
    script.nodes[0].options[0].next = 1;
    assert(command(s,304,script,7) == Status::Ok);
    assert(command(other,304,script) == Status::Conflict);
    assert(story::modal() && ui::valid(*story::canvas()));
    assert(command(s,305,talk::Selection{7,2,0}) == Status::Invalid);
    assert(command(s,305,talk::Selection{7,0,0}) == Status::Ok);
    assert(get<talk::State>(s,316,7).node == 1 && ui::valid(*story::canvas()));
    assert(command(s,306,uint64_t(7)) == Status::Ok && !story::modal());
    assert(command(s,304,script,8) == Status::Ok);
    story::sample({1,ui::Down|ui::Confirm,0,0});
    s.story.tick(s,.02f);
    auto result = get<talk::State>(s,316,8);
    assert(!result.active && result.chosen == 1 && !story::modal());
    assert(command(s,304,script,9) == Status::Ok);
    const talk::Selection queued{9,1,0};
    assert(s.story.prepare(s,305,&queued,sizeof queued,8,malformedRequest) == Status::Ok);
    story::sample({1,ui::Confirm,0,0});
    s.story.tick(s,.02f);
    assert(s.story.commit(s,305,malformedRequest,99) == Status::Stale);
    story::sample({});
    s.story.tick(s,0);
    assert(!story::modal() && !story::canvas());
    puts("PASS dialogue branches, ASCII HUD bounds, controller, unavailable, close");
    film::Track track{};
    track.id = 1;
    track.count = 3;
    track.duration = 3;
    track.onSkip = 4;
    track.bindings = {42,71,{0,20,0},0};
    track.keys[0] = {0,{0,0,0},90,0,60,film::Linear,"Here",1};
    track.keys[1] = {1,{100,0,0},90,0,80,film::Cut,"There",2};
    track.keys[2] = {2,{200,0,0},90,0,80,film::Cut,"End",4};
    assert(command(s,302,audio::Gain{1,0}) == Status::Ok);
    uint64_t lease{};
    assert(host.acquireCamera(s.who,lease) == Status::Ok);
    assert(command(s,307,track,10) == Status::Conflict);
    assert(host.releaseCamera(s.who,lease) == Status::Ok);
    assert(command(s,307,track,10) == Status::Ok);
    assert(host.acquireCamera(s.who,lease) == Status::Conflict);
    assert(ui::valid(*story::canvas()));
    s.story.tick(s,.5f);
    CameraView view{};
    assert(host.applyCamera(view) && view.position.x == 50 && view.position.y == 20 && view.fovY == 70);
    assert(s.animation.at == .5f);
    assert(command(s,308,film::Scrub{10,NAN,0}) == Status::Invalid);
    assert(command(s,308,film::Scrub{10,1.5f,0}) == Status::Ok);
    assert(host.applyCamera(view) && view.position.x == 100);
    assert(get<film::State>(s,317,10).events == 3 && s.animation.at == 1.5f);
    assert(command(s,308,film::Scrub{10,.5f,0}) == Status::Ok);
    assert(get<film::State>(s,317,10).events == 3);
    assert(command(s,309,uint64_t(10)) == Status::Ok);
    assert(!story::modal() && !host.applyCamera(view) && s.animation.at == -1);
    assert(get<film::State>(s,317,10).events == 7);
    assert(command(s,307,track,11) == Status::Ok);
    assert(command(s,310,uint64_t(11)) == Status::Ok);
    assert(get<film::State>(s,317,11).events == 1 && !host.applyCamera(view));
    assert(command(s,307,track,12) == Status::Ok);
    s.story.tick(s,3);
    assert(get<film::State>(s,317,12).outcome == film::Finished && !host.applyCamera(view));
    track.bindings.animation = 999;
    assert(command(s,307,track,13) == Status::Stale && !story::modal() && !host.applyCamera(view));
    track.bindings.animation = 71;
    assert(command(s,307,track,14) == Status::Ok);
    assert(host.endFrame() == Status::Ok);
    s.story.clear();
    assert(!story::modal() && !host.applyCamera(view) && s.animation.at == -1);
    puts("PASS camera, bound animation fixture, event deduplication, seek, skip, stop, unload");
    ShutdownAudio();
}
