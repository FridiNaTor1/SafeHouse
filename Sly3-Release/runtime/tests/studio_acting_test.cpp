// Standalone regression test. Compile with -I Sly3-Release -I Libraries/include.
#include "studio_acting.h"
#include "studio_direction.h"
#include <cassert>
#include <cstdio>

int main() {
    using namespace studio_acting;
    using studio_speech::Sample;
    static_assert(Count==12);
    assert(direction(1577)==-1 && direction(1674)>0 && direction(4641)>0);
    assert(direction(-1)==0 && direction(0)==0);
    for(const auto& m:solve({})) assert(m==glm::mat4(1.f));
    for(auto line: {1577,1674,4641,-1}) {
        Sample q;
        q.active=true; q.direction=direction(line); q.emphasis=.28f; q.accent=.5f;
        const auto basic=target(q,Mode::Auto);
        assert(target(q,Mode::Neutral).mouth==0.f);
        assert(target(q,Mode::Angry).brow<0 && target(q,Mode::Happy).brow>0);
        assert((line==-1)==(basic.mouth==0));
        q.pose=studio_speech::shape(13901);
        assert(target(q,Mode::Auto).mouth==basic.mouth);
        for(int fps: {30,60,120}) {
            Drive d{};
            const float dt=1.f/fps;
            for(int i=0;i<fps;i++) {
                update(d,q,dt,Mode::Auto);
                Drive before=d;
                update(d,q,0,Mode::Happy);
                assert(d.brow==before.brow && d.mouth==before.mouth);
                const auto p=solve(d);
                for(const auto& m:p) {
                    const float det=glm::determinant(m);
                    assert(det>.70f && det<1.17f);
                    assert(m[0][0]==1.f && m[3][0]==0.f);
                }
                assert(p[LipL]==p[LipR]);
                if(i==fps-1) {
                    assert(std::abs(basic.brow-d.brow)<.00001f);
                    assert(std::abs(basic.mouth-d.mouth)<.00001f);
                    const glm::vec4 v(19.f,5.45f,65.4f,1.f);
                    const auto delta=p[PullR]*v-v;
                    if(line==1577) assert(delta.z<-.5f);
                    if(line==1674) assert(delta.z>1.3f && delta.y>.6f);
                }
            }
            for(int i=0;i<fps;i++) update(d,{},dt,Mode::Auto);
            assert(!d.visible());
            update(d,q,.8f,Mode::Happy);
            assert(d.brow>0);
            update(d,{},-1.f,Mode::Auto);
            assert(!d.visible());
        }
    }
    std::puts("OK - auto, overrides, closures, pivots, release, pause, clock reset at 30/60/120 Hz");
}
