// Standalone C++17 regression. Build with -I Libraries/include and assertions enabled.
#include "../../Sly3-Release/studio_face.h"
#include <cassert>
#include <cmath>
#include <cstdio>
using namespace studio_face;
using namespace studio_speech;
static void checkOnset() {
    const std::vector<Key> cues{{0,13900},{4,13901},{10,13897},{17,13900}};
    auto apply=[&](float t) {
        auto s=evaluate(cues,t,3.f);
        const auto beat=phraseAccent(cues,t,3.f,&s.activity);
        s.accent=beat;
        finishLine(s,3.f);
        assert(s.time==t && s.active && s.accent==beat);
        return s.pose;
    };
    const float clock=1.001f/60.f;
    const auto raw=evaluate(cues,clock,3.f).pose;
    const auto first=apply(clock);
    assert(raw.lower>.48f && first.lower>.10f && first.lower<.13f);
    assert(!apply(0).lower && !apply(0).upper);
    assert(apply(4.f/60.f).lower==shape(13901).lower);
    assert(apply(10.f/60.f).lower==shape(13897).lower);
    assert(apply(17.f/60.f).lower==shape(13900).lower);
    assert(apply(clock).lower==first.lower);
    for (int fps : {30,60,120,240}) {
        float jump=0.f,last=0.f;
        for(int i=1;i<=fps/15;++i){
            float t=float(i)/fps;
            auto pose=apply(t);
            assert(pose.lower==apply(t).lower && std::isfinite(pose.lower));
            jump=std::max(jump,std::abs(pose.lower-last));
            last=pose.lower;
        }
        std::printf("%d FPS max step at entry %.6f\n",fps,jump);
        assert(jump<(fps==30?.25f:.17f));
    }
    std::printf("2123 first frame %.6f -> %.6f\n",raw.lower,first.lower);
}

int main() {
    checkOnset();
    const auto rest=solve(Sample{},0.f);
    static_assert(Count==20);
    int varied[Count]={};
    for(const auto& bone:rest)assert(bone==glm::mat4(1.f));
    for (int first=13895;first<=13901;first++)
    for (int next=13895;next<=13901;next++) {
        const std::vector<Key> cues{{0,first},{8,next},{16,13901},{28,13900},{51,13895}};
        for(int i=0;i<=240;i++) {
            float t=i/240.f;
            Sample s=evaluate(cues,t,1.f);
            s.accent=phraseAccent(cues,t,1.f,&s.activity);
            s.lead=s.activity*phraseAccent(cues,t+.072f,1.f);
            s.follow=s.activity*phraseAccent(cues,t-.105f,1.f);
            finishLine(s,1.f);
            const auto pose=solve(s,.31f*s.activity+.38f*s.accent);
            assert(pose==solve(s,.31f*s.activity+.38f*s.accent));
            if(!i||i==240)assert(rest==pose);
            if(i==32)assert(s.pose.nativeDrop==shape(next).nativeDrop);
            if(i==64)assert(s.pose.nativeDrop<0.f);
            if(i==112)assert(s.pose.nativeDrop>2.f);
            for (int k=0;k<Count;k++) {
                const auto& m=pose[k];
                assert(std::abs(glm::determinant(m)-1.f)<1e-5f);
                for (int j=0;j<4;j++)for(int l=0;l<4;l++)assert(std::isfinite(m[j][l]));
                assert(glm::length(m[3]-rest[k][3])<1.1f);
                varied[k]+=m!=rest[k];
            }
        }
    }
    for (int k:varied)assert(k>0);
    puts("PASS 20 local joints, neutral and repeat poses, 49 cue pairs, 11809 poses");
}
