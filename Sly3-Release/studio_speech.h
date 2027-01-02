#pragma once
#include <algorithm>
#include <cmath>
#include <vector>

namespace studio_speech {
struct Pose {
    float upper{}, lower{}, left{}, right{}, spread{}, forward{}, chin{}, nativeDrop{};
};
struct Key { int tick, goal; };
struct Sample {
    Pose pose{};
    bool active=false;
    int from=0,to=0;
    float mix=0.f,time=0.f,accent=0.f,activity=0.f;
    float lead=0.f,follow=0.f; // neighbouring beats, never delayed lip samples
    int line=0, gesture=0;
    float direction=0.f, emphasis=0.f;
};
inline Pose shape(int goal) {
    // Local centimetres on top of JT100/JT103. The corners stay taut even
    // when the upper lip lifts. Rest and compressed lips are distinct.
    switch(goal) {
    case 13895: return {};
    case 13896: return {.095f,.205f,-.005f,-.037f,.11f,.01f,.095f,.40f};
    case 13897: return {.080f,.355f,-.025f,-.054f,-.020f,.045f,.155f,1.90f};
    case 13898: return {.052f,.225f,-.085f,-.035f,-.26f,.19f,.105f,1.05f};
    case 13899: return {.102f,.465f,-.117f,-.049f,-.205f,.165f,.215f,1.52f};
    case 13900: return {.115f,.58f,-.048f,-.135f,-.060f,.035f,.25f,2.10f};
    case 13901: return {-.045f,-.045f,-.048f,-.057f,-.055f,.065f,0.f,-.05f};
    default: return {};
    }
}
inline void append(std::vector<Key>& keys,int tick,int value) {
    if(value==-1) return;
    if(!keys.empty() && tick==keys.back().tick) keys.back().goal=value;
    else if(keys.empty() || tick>keys.back().tick) keys.push_back({tick,value});
}
inline Sample evaluate(const std::vector<Key>& keys,float time,float duration) {
    if(keys.empty() || !std::isfinite(time) || time<0 || !(time<duration)) return {};
    // Search in the same units as the audio clock so even long tracks hit
    // each tick exactly. All motion is a pure function of the line time.
    auto it=std::upper_bound(keys.begin(),keys.end(),time,
        [](float t,const Key& k){return t<k.tick/60.f;});
    const Key a=it==keys.begin() ? Key{0,0}:*(it-1);
    const bool last=it==keys.end() || it->tick/60.f>=duration;
    const float stop=last ? duration : it->tick/60.f;
    const int goal=last ? 0 : it->goal;
    const Pose l=shape(a.goal),r=shape(goal);
    const float start=a.tick/60.f;
    if(time==start) return {l,true,a.goal,goal,0.f,time};
    const float span=(stop-start)*60.f;
    const float elapsed=(time-start)*60.f;
    const float remaining=(stop-time)*60.f;
    auto ease=[](float x) {
        x=std::clamp(x,0.f,1.f);
        return x*x*(3.f-2.f*x);
    };

    // Give lip contact a brief hold, even through closely spaced cues.
    // Round or spread the muzzle ahead of the jaw, then arrive together.
    const bool contact=a.goal==13901;
    const bool closing=goal==13901;
    const bool round=goal==13898 || goal==13899;
    const bool rest=a.goal==13895;
    const float usable=(contact || rest) ? span-std::min(1.5f,.3f*span) : span;
    auto approach=[&](float ticks) {
        return ease(1.f-remaining/std::min(usable,ticks));
    };
    const float jaw=approach(closing ? 4.f : 5.5f);
    const float lip=approach(closing ? 4.f : 6.f);
    const float width=approach(round ? 9.f : 7.5f);

    // Keep the lip seal on time but let the cheeks flow through it.
    // The leading side gathers first. Short intervals retain the same
    // order through a bounded ease bias, with zero speed at both keys.
    auto corner=[&](float ticks,float bias) {
        float v=ease(1.f-remaining/std::min(span,ticks));
        return v+bias*v*(1.f-v);
    };
    const bool gather=round || goal==13900 || closing;
    const float left=corner(gather ? 7.f : 6.5f,gather ? -.06f : .10f);
    const float right=corner(gather ? 8.5f : 7.f,gather ? .22f : -.06f);

    // Let long gaps reach full rest even between identical vowels (e.g.
    // PAL 2142, ticks 151..254). Keep short connected syllables voiced.
    const float settle=contact ? 0.f : .18f*ease((elapsed-1.f)/12.f);
    const float pause=(last || goal==13895) ? 1.f : ease((span-25.f)/16.f);
    const float release=pause*ease((elapsed-6.f)/17.f);
    const float jawHold=(1.f-settle)*(1.f-release);
    const float lipHold=(1.f-.5f*settle)*(1.f-release);
    auto blend=[](float x,float y,float u){return x+(y-x)*u;};
    return {{blend(l.upper*lipHold,r.upper,lip),
             blend(l.lower*jawHold,r.lower,jaw),
             blend(l.left*lipHold,r.left,left),
             blend(l.right*lipHold,r.right,right),
             blend(l.spread*lipHold,r.spread,width),
             blend(l.forward*lipHold,r.forward,width),
             blend(l.chin*jawHold,r.chin,jaw),
             blend(l.nativeDrop*jawHold,r.nativeDrop,jaw)},true,a.goal,goal,jaw,time};
}
// Give the upper face a broader beat than individual phonemes. The envelope
// uses the recorded timeline, so pause, seeking and repeated draws agree.
inline float phraseAccent(const std::vector<Key>& keys,float time,float duration,float* activity=nullptr) {
    if(activity) *activity=0.f;
    float lead=0.f,follow=0.f; // neighbouring beats, never delayed lip samples
    int line=0, gesture=0;
    float direction=0.f, emphasis=0.f;
    if (!(time>0.f && time<duration) || keys.empty()) return 0.f;
    const float tick=time*60.f;
    const float end=duration*60.f;
    auto smooth=[](float x) {
        x=std::clamp(x,0.f,1.f);
        return x*x*(3.f-2.f*x);
    };
    float peak=0.f, engagement=0.f;
    auto first=std::lower_bound(keys.begin(),keys.end(),tick-22.f,
        [](const Key& k,float t){return k.tick<t;});
    for(auto i=first;i!=keys.end() && i->tick<tick+14.f && i->tick<end;++i) {
        // Open vowels carry emphasis. A phrase onset after a closure has
        // a smaller secondary cue. Nearby peaks merge without accumulating.
        const bool onset=i==keys.begin() || (i-1)->goal==13895 || (i-1)->goal==13901;
        float weight=i->goal==13900 ? 1.f : (i->goal==13899 ? .61f : 0.f);
        if(onset && i->goal>=13896 && i->goal<=13899) weight=std::max(weight,.48f);
        const float offset=tick-i->tick+2.f;
        const float envelope=smooth(1.f-std::abs(offset)/(offset<0 ? 11.f : 19.f));
        peak=std::max(peak,weight*envelope);
        if(i->goal>=13896 && i->goal<=13901)
            engagement=std::max(engagement,smooth(1.6f-std::abs(offset)/(offset<0 ? 7.f : 12.f)));
    }
    const float gate=smooth(tick/5.f)*smooth((end-tick)/9.f);
    if(activity) *activity=engagement*gate;
    return peak*gate;
}

// The first marker can be a fully open vowel at tick zero (2123 on
// both regions). Ease in the extra layer on the existing audio clock.
// There is no frame history or delay, even on a seek or repeated draw.
// Markers in the final 50 ms may outlast a localized recording.
inline void finishLine(Sample& sample,float duration) {
    if (!sample.active) return;
    auto edge=[](float seconds) {
        float x=std::clamp(seconds*20.f,0.f,1.f);
        return x*x*(3.f-2.f*x);
    };
    const float tail=edge(duration-sample.time);
    const float gate=edge(sample.time)*tail;
    auto& p=sample.pose;
    p.upper*=gate;
    p.lower*=gate;
    p.left*=gate;
    p.right*=gate;
    p.spread*=gate;
    p.forward*=gate;
    p.chin*=gate;
    p.nativeDrop*=gate;
    // phraseAccent already has its own onset.
    sample.accent*=tail;
}
Sample current(const void* actor);
} // namespace studio_speech
