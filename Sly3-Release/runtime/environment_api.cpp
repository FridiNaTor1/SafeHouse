#include "environment_api.h"
#include "environment_api_draw.h"
#include "command_session.h"
#include "../../tools/SlyForgeSDK/guest/include/sly/environment.h"
#include "../render.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <numbers>

namespace slyforge::commands::environmentApi {
namespace {
namespace draw = sly::render;
namespace water = sly::water;
namespace fx = sly::vfx;
constexpr float tau = 2.f * std::numbers::pi_v<float>;

struct Lease {
    const Store* owner{};
    uint64_t id{};
};
template<class T> struct Layer {
    Lease lease;
    T value{};
};
struct Weather {
    // Precipitation, mist, wind, darkening. Retarget from the current mix.
    glm::vec4 current{}, from{}, to{};
    float elapsed{}, duration{};
    double clock{};
};
constexpr glm::vec4 climates[] = {
    {0,0,0,0}, {.68f,.36f,.25f,.2f}, {0,.9f,.04f,.09f}, {1,.7f,1,.47f}
};
struct Sky {
    unsigned width{}, height{};
    std::vector<uint8_t> pixels;
};
struct Surface {
    water::WaterRequest request{};
    glm::vec3 origin{};
    double seconds{};
};
struct Stream {
    fx::Spawn request{};
    double seconds{};
};

// Global channels have independent owners. Water and particles are pooled
// across sessions. No guest pointers or decoded asset references survive commit.
Layer<draw::EffectRequest> effect;
Layer<Weather> weather;
Layer<draw::Environment> environment;
Layer<float> timeOfDay;
Layer<draw::Fog> fog;
Layer<Sky> panorama;
std::array<Layer<Surface>,4> surfaces;
std::array<Layer<Stream>,fx::MaxPerWorld> streams;

template<class Fn> bool visitLayers(Fn fn) {
    if (fn(effect) || fn(weather) || fn(environment) || fn(timeOfDay) ||
        fn(fog) || fn(panorama)) return true;
    for (auto& s : surfaces) if (fn(s)) return true;
    return false;
}
bool range(float n, float lo=0, float hi=1) { return n>=lo && n<=hi; }
bool valid(draw::Color c) { return range(c.r) && range(c.g) && range(c.b); }
glm::vec3 rgb(draw::Color c) { return {c.r,c.g,c.b}; }
bool valid(const fx::Parameters& p) {
    const auto& v=p.position;
    return std::abs(v.x)<=1e6f && std::abs(v.y)<=1e6f && std::abs(v.z)<=1e6f &&
           valid(p.color) && range(p.radius,0,500) && range(p.size,.5f,80) &&
           range(p.speed,0,600) && range(p.lifetime,.1f,8) && range(p.opacity) &&
           p.count && p.count<=fx::MaxParticles;
}
bool valid(const water::Parameters& p) {
    return valid(p.color) && range(p.width,10,5000) && range(p.length,10,5000) &&
           range(p.wavelength,std::max({10.f,p.width/10,p.length/10}),5000) &&
           range(p.amplitude,0,std::min(100.f,p.wavelength*.25f)) && std::abs(p.speed)<=500 &&
           range(p.reflection) && range(p.foam) && range(p.opacity) && std::abs(p.height)<=500;
}

// Ticket zero validates without mutating. Recheck grants, ownership, assets,
// instance lifetime and quotas at the frame boundary before replacing state.
Status apply(Session& session, const Store* owner, uint32_t op, const void* input,
             size_t size, uint64_t ticket) {
    if (op<260 || op>270) return Status::Unsupported;
    if (!(session.rights & (op>=267 && op<=269 ? EffectsWrite : RenderWrite))) return Status::Denied;
    auto read=[&](auto& value) {
        if (!input || size!=sizeof value) return false;
        std::memcpy(&value,input,sizeof value);
        return true;
    };
    auto assign=[&](auto& layer, auto&& value) {
        if (layer.lease.owner && layer.lease.owner!=owner) return Status::Conflict;
        if (ticket) {
            layer.value=std::move(value);
            layer.lease={owner,ticket};
        }
        return Status::Ok;
    };
    switch (op) {
    case 260: {
        draw::EffectRequest e{};
        if (!read(e) || (e.effect!=draw::Tint && e.effect!=draw::Vignette) ||
            !valid(e.settings.color) || !range(e.settings.strength,0,.8f)) return Status::Invalid;
        return assign(effect,e);
    }
    case 261: {
        draw::WeatherRequest w{};
        if (!read(w) || w.profile>=std::size(climates) || !range(w.seconds,0,60)) return Status::Invalid;
        auto next=weather.value;
        next.from=next.current;
        next.to=climates[w.profile];
        next.elapsed=0;
        next.duration=w.seconds;
        if (!w.seconds) next.current=next.to;
        return assign(weather,next);
    }
    case 262: {
        draw::Environment e{};
        if (!read(e) || !valid(e.zenith) || !valid(e.horizon) || !valid(e.sun) ||
            !range(e.ambient) || !range(e.sunlight) || !range(e.reflection) || !range(e.opacity) ||
            !range(e.rotation,-360,360) || !range(e.exposure,0,2)) return Status::Invalid;
        return assign(environment,e);
    }
    case 263: {
        float hour{};
        if (!read(hour) || !(hour>=0 && hour<24)) return Status::Invalid;
        return assign(timeOfDay,hour);
    }
    case 264: {
        draw::Fog f{};
        if (!read(f) || !valid(f.color) || !range(f.density) ||
            !(f.nearCm>=1 && f.farCm>f.nearCm && f.farCm<=1e6f)) return Status::Invalid;
        return assign(fog,f);
    }
    case 265: {
        uint64_t image{};
        if (!read(image)) return Status::Invalid;
        if (!(session.rights & AssetsRead)) return Status::Denied;
        if (panorama.lease.owner && panorama.lease.owner!=owner) return Status::Conflict;
        const assetApi::Decoded* data{};
        const sly::assets::Info* info{};
        const assetApi::Bytes* source{};
        if (!session.assets.view(image,data,info,source)) return Status::Stale;
        if (!info || info->role!=sly::assets::Image || !info->height || info->height>512 ||
            info->width!=2*info->height || !data || data->rgba.size()!=4u*info->width*info->height)
            return Status::Invalid;
        if (!ticket) return Status::Ok;
        return assign(panorama,Sky{info->width,info->height,data->rgba});
    }
    case 266: {
        water::WaterRequest r{};
        if (!read(r) || !valid(r.settings)) return Status::Invalid;
        glm::mat4 world(1);
        if (!session.scene.transform(r.surface,world)) return Status::Stale;
        Layer<Surface>* available{};
        unsigned owned=0;
        for (auto& s : surfaces) {
            if (s.lease.owner==owner) {
                if (s.value.request.surface==r.surface)
                    return assign(s,Surface{r,glm::vec3(world[3]),s.value.seconds});
                ++owned;
            }
            if (!s.lease.owner) available=&s;
        }
        if (!available || owned>=2) return Status::Limit;
        return assign(*available,Surface{r,glm::vec3(world[3])});
    }
    case 267: {
        fx::Spawn r{};
        if (!read(r) || r.effect<fx::Sparks || r.effect>fx::Fireflies || !valid(r.settings))
            return Status::Invalid;
        Layer<Stream>* available{};
        unsigned owned=0;
        for (auto& stream : streams) {
            if (stream.lease.owner==owner) ++owned;
            if (!stream.lease.owner) available=&stream;
        }
        if (!available || owned>=fx::MaxPerMod) return Status::Limit;
        return assign(*available,Stream{r});
    }
    case 268:
    case 269: {
        fx::Change r{};
        if (op==268 ? (!read(r) || r.reserved || !valid(r.settings)) : !read(r.emitter))
            return Status::Invalid;
        for (auto& stream : streams) if (stream.lease.owner==owner && stream.lease.id==r.emitter) {
            if (ticket) {
                if (op==269) stream={};
                else stream.value.request.settings=r.settings;
            }
            return Status::Ok;
        }
        return Status::Stale;
    }
    case 270: {
        uint64_t handle{};
        if (!read(handle)) return Status::Invalid;
        bool found=visitLayers([&](auto& layer) {
            if (layer.lease.owner!=owner || layer.lease.id!=handle) return false;
            if (ticket) layer={};
            return true;
        });
        return found ? Status::Ok : Status::Stale;
    }
    }
    return Status::Unsupported;
}
} // namespace

Status Store::prepare(Session& session, uint32_t op, const void* input, uint32_t n,
                      uint32_t m, std::vector<uint8_t>& bytes) {
    if (m!=sizeof(uint64_t)) return Status::Invalid;
    auto status=apply(session,this,op,input,n,0);
    if (status==Status::Ok) bytes.assign(static_cast<const uint8_t*>(input),static_cast<const uint8_t*>(input)+n);
    return status;
}
Status Store::commit(Session& session, uint32_t op, const std::vector<uint8_t>& bytes, uint64_t ticket) {
    if (!ticket) return Status::Invalid;
    return apply(session,this,op,bytes.data(),bytes.size(),ticket);
}
void Store::clear() {
    visitLayers([&](auto& layer) {
        if (layer.lease.owner==this) layer={};
        return false;
    });
    for (auto& stream : streams) if (stream.lease.owner==this) stream={};
}
void Store::tick(Session& session, float dt) {
    if (!std::isfinite(dt) || dt<0) return;
    if (weather.lease.owner==this) {
        auto& w=weather.value;
        w.clock+=dt;
        if (w.elapsed<w.duration) {
            w.elapsed=std::min(w.elapsed+dt,w.duration);
            w.current=glm::mix(w.from,w.to,glm::smoothstep(0.f,w.duration,w.elapsed));
        }
    }
    for (auto& stream : streams) if (stream.lease.owner==this) stream.value.seconds+=dt;
    for (auto& surface : surfaces) if (surface.lease.owner==this) {
        glm::mat4 world(1);
        if (!session.scene.transform(surface.value.request.surface,world)) surface={};
        else {
            surface.value.origin=glm::vec3(world[3]);
            surface.value.seconds+=dt;
        }
    }
}

namespace {
struct SkyLight {
    glm::vec3 sunDir, tint, horizon, zenith;
    float daylight{}, alpha{}, turn{}, exposure{};
    SkyLight() {
        const auto& env=environment.value;
        turn=glm::radians(env.rotation);
        const float phase=((timeOfDay.lease.owner ? timeOfDay.value : 12.f)-6.f)*tau/24.f;
        sunDir={std::cos(turn)*std::cos(phase),std::sin(turn)*std::cos(phase),std::sin(phase)};
        daylight=glm::smoothstep(-.25f,.25f,sunDir.z);
        const float dusk=1.f-glm::smoothstep(0.f,.45f,std::abs(sunDir.z));
        const auto& climate=weather.value.current;
        tint=glm::mix(glm::vec3(.18f,.25f,.45f),glm::vec3(1),daylight)*
             glm::mix(glm::vec3(1),glm::vec3(1,.64f,.4f),dusk);
        zenith=rgb(env.zenith);
        horizon=rgb(env.horizon);
        exposure=env.exposure*(1.f-climate.w);
        alpha=(environment.lease.owner || panorama.lease.owner || timeOfDay.lease.owner) ?
               env.opacity : glm::clamp(climate.y*.65f+climate.w,0.f,.9f);
    }

    glm::vec3 sample(glm::vec3 ray) const {
        const auto& p=panorama.value;
        glm::vec3 color;
        if (panorama.lease.owner) {
            // +X at the center, +Z at the top. Wrap longitude only. The
            // original decoder keeps the first file scanline at row zero.
            float u=(std::atan2(ray.y,ray.x)-turn)/tau+.5f;
            float v=std::acos(std::clamp(ray.z,-1.f,1.f))/(tau*.5f);
            float x=glm::fract(u)*float(p.width)-.5f;
            float y=std::clamp(v*float(p.height)-.5f,0.f,float(p.height-1));
            const int i=int(std::floor(x)), j=int(y);
            auto pixel=[&](int a, int b) {
                unsigned k=(unsigned(std::min(b,int(p.height)-1))*p.width+
                           unsigned((a+int(p.width))%int(p.width)))*4;
                return glm::vec3(p.pixels[k],p.pixels[k+1],p.pixels[k+2])/255.f;
            };
            color=glm::mix(glm::mix(pixel(i,j),pixel(i+1,j),glm::fract(x)),
                           glm::mix(pixel(i,j+1),pixel(i+1,j+1),glm::fract(x)),glm::fract(y));
        } else {
            color=glm::mix(horizon,zenith,std::sqrt(std::max(0.f,ray.z)));
            const float spot=std::max(glm::dot(ray,sunDir),0.f);
            color+=rgb(environment.value.sun)*environment.value.sunlight*daylight*
                   (.38f*std::pow(spot,24.f)+glm::smoothstep(.998f,.9996f,spot));
        }
        color=glm::mix(color,glm::vec3(.65f,.72f,.81f),weather.value.current.y*.76f);
        return glm::clamp(color*tint*exposure,0.f,1.f);
    }
};

// Triangulate once per row of samples. A shared vertex between adjoining
// cells has identical position and color, including across longitude zero.
template<int Width, class Vertex, class Sample>
void grid(int height, std::vector<Vertex>& out, Sample sample) {
    std::array<Vertex,Width+1> row;
    out.reserve(out.size()+6*Width*height);
    for (int j=0; j<=height; ++j) {
        Vertex last{};
        for (int i=0; i<=Width; ++i) {
            auto v=sample(float(i)/Width,float(j)/height);
            if (j && i) out.insert(out.end(),{last,row[i],v,last,v,row[i-1]});
            if (j) last=row[i];
            row[i]=v;
        }
    }
}
ScreenVertex screenVertex(float u,float v,glm::vec3 c,float a) {
    return {{640*u,448*v},glm::vec4(255.f*c,128*a),0,{}};
}
} // namespace

void publish() {
    // One stable forward-light identity. Using the engine's update path also
    // invalidates its cached light selection when the lease disappears.
    static bool published=false;
    const bool active=environment.lease.owner || timeOfDay.lease.owner || weather.value.current.w>0;
    if (!active && !published) return;
    if (!active || (!published && WorldLights().actx.size()>=256)) {
        if (published) SetWorldLight(&published,LIGHTREC{},LIGHTSEL{},false,false);
        published=false;
        return;
    }
    const SkyLight sky;
    const auto& env=environment.value;
    LIGHTREC record;
    record.dirOrPos=-sky.sunDir;
    record.angularOffset=env.ambient*.4f;
    record.angularScale=-env.sunlight*sky.daylight*.27f;
    record.rgba=glm::vec4(rgb(env.sun)*sky.tint,1.f)*sky.exposure;
    LIGHTSEL selection;
    selection.gConst=selection.gBright=255.f*(record.angularOffset-record.angularScale)*sky.exposure;
    selection.fShadow=0;
    SetWorldLight(&published,record,selection,false,true);
    published=true;
}

void applyFog(RENDEROPTS& opts) {
    const float haze=weather.value.current.y;
    if (!fog.lease.owner && haze<=0) return;
    if (fog.lease.owner) {
        const auto& f=fog.value;
        opts.fFog=f.density>0;
        opts.sFogNear=f.nearCm;
        opts.sFogFar=f.farCm;
        opts.uFogMax=f.density;
        const auto c=glm::uvec3(rgb(f.color)*255.f+.5f);
        opts.rgbaFog=c.x|(c.y<<8)|(c.z<<16);
        return;
    }
    const auto c=glm::uvec3(255.f*SkyLight{}.sample(glm::vec3(0,1,0))+.5f);
    uint32_t color=0;
    for (unsigned i=0; i<3; ++i) {
        const float base=float((opts.rgbaFog>>(8*i))&255u);
        color|=uint32_t(std::lerp(base,float(c[i]),opts.fFog ? haze : 1.f)+.5f)<<(8*i);
    }
    opts.rgbaFog=color;
    opts.sFogNear=std::lerp(opts.fFog ? opts.sFogNear : 3000.f,250.f,haze);
    opts.sFogFar=std::lerp(opts.fFog ? opts.sFogFar : 30000.f,3400.f,haze);
    opts.uFogMax=std::lerp(opts.fFog ? opts.uFogMax : 0.f,1.f,haze);
    opts.fFog=true;
}

bool hasSky() {
    return environment.lease.owner || timeOfDay.lease.owner || panorama.lease.owner ||
           weather.value.current.y>0;
}
bool hasPost() { return effect.lease.owner && effect.value.settings.strength>0; }
bool hasParticles() {
    return weather.value.current.x>0 ||
        std::any_of(streams.begin(),streams.end(),[](auto& e){ return e.lease.owner; }) ||
        std::any_of(surfaces.begin(),surfaces.end(),[](auto& e){ return e.lease.owner; });
}
void sky(const glm::mat4& worldToClip, std::vector<ScreenVertex>& out) {
    if (!hasSky()) return;
    const SkyLight lighting;
    const glm::mat4 inv=glm::inverse(worldToClip);
    // Infinite far plane at reversed Z=0 gives a direction independent of
    // camera translation. The sky moves with camera rotation, not position.
    auto sample=[&](float u,float v) {
        const glm::vec3 ray=glm::vec3(inv*glm::vec4(u*2-1,1-v*2,0,1));
        const float length=glm::length(ray);
        const auto dir=length>0 && std::isfinite(length) ? ray/length : glm::vec3(1,0,0);
        return screenVertex(u,v,lighting.sample(dir),lighting.alpha);
    };
    if (panorama.lease.owner) grid<96>(54,out,sample);
    else grid<48>(27,out,sample);
}
void post(std::vector<ScreenVertex>& out) {
    if (!hasPost()) return;
    auto& e=effect.value;
    auto sample=[&](float u,float v) {
        float a=e.settings.strength;
        if (e.effect==draw::Vignette) a*=glm::smoothstep(.42f,1.3f,glm::length(glm::vec2(2*u-1,2*v-1)));
        return screenVertex(u,v,rgb(e.settings.color),a);
    };
    if (e.effect==draw::Tint) grid<1>(1,out,sample);
    else grid<20>(14,out,sample);
}

namespace {
float randomUnit(uint32_t seed) {
    seed=(seed^(seed>>16))*0x7feb352du;
    seed=(seed^(seed>>15))*0x846ca68bu;
    return float((seed^(seed>>16))&0xffff)/65536.f;
}
void waves(const Surface& surface,const glm::mat4& matrix,glm::vec3 camera,
           const SkyLight& sky,std::vector<ParticleVertex>& out) {
    const auto& p=surface.request.settings;
    const float k=tau/p.wavelength, a=p.amplitude;
    const float phase=tau*float(std::fmod(surface.seconds*p.speed/p.wavelength,1.));
    const float second=tau*float(std::fmod(surface.seconds*p.speed*.78/p.wavelength,1.));
    grid<24>(24,out,[&](float u,float v) {
        const float x=(u-.5f)*p.width, y=(v-.5f)*p.length;
        const float f=k*(.87f*x+.48f*y)-phase;
        const float g=k*(.4f*x-.9f*y)-second;
        const float wave=.7f*std::sin(f)+.3f*std::sin(g);
        const glm::vec3 world=surface.origin+glm::vec3(x,y,p.height+a*wave);
        const float d1=.7f*a*k*std::cos(f),d2=.3f*a*k*std::cos(g);
        const auto n=glm::normalize(glm::vec3(-.87f*d1-.4f*d2,-.48f*d1+.9f*d2,1));
        const auto view=(camera-world)/std::max(glm::distance(camera,world),.01f);
        const auto reflected=glm::reflect(-view,n);
        const float fresnel=.14f+.86f*std::pow(1.f-std::clamp(std::abs(glm::dot(n,view)),0.f,1.f),5.f);
        glm::vec3 c=rgb(p.color)*sky.tint*std::clamp(.65f+.35f*glm::dot(n,sky.sunDir),.3f,1.f);
        c=glm::mix(c,sky.sample(reflected),fresnel*p.reflection*environment.value.reflection);
        const float foam=p.foam*glm::smoothstep(.48f,.94f,wave)*std::min(1.f,a*k*4.f);
        c=glm::mix(c,glm::vec3(.87f,.98f,1),foam);
        return ParticleVertex{matrix*glm::vec4(world,1),{},0,0,glm::vec4(c*255.f,p.opacity*127.f)};
    });
}
} // namespace

void particles(const glm::mat4& matrix, glm::vec3 camera, std::vector<ParticleVertex>& out) {
    const SkyLight sky;
    for (const auto& layer : surfaces) if (layer.lease.owner && layer.value.request.settings.opacity>0)
        waves(layer.value,matrix,camera,sky,out);

    // All guest particles use the native translucent, depth-tested pass.
    // The alpha tapers to zero at the edges of each billboard.
    const auto mt=glm::transpose(matrix);
    const float sx=glm::length(glm::vec3(mt[0])), sy=glm::length(glm::vec3(mt[1]));
    auto sprite=[&](glm::vec3 pos,glm::vec3 color,float alpha,float size,float stretch,float slant) {
        const auto clip=matrix*glm::vec4(pos,1);
        if (!(clip.w>1 && std::abs(clip.x)<1.2f*clip.w && std::abs(clip.y)<1.2f*clip.w && alpha>.001f)) return;
        const float r=std::min(size*sx,.055f*clip.w);
        const float h=std::min(size*sy*stretch,.1f*clip.w);
        const glm::vec4 dx(r,0,0,0),dy(h*slant,h,0,0);
        const ParticleVertex middle{clip,{},0,0,glm::vec4(color*255.f,127.f*alpha)};
        auto outer=middle;
        outer.rgba.a=0;
        auto left=outer,right=outer,top=outer,bottom=outer;
        left.clip-=dx; right.clip+=dx; top.clip+=dy; bottom.clip-=dy;
        out.insert(out.end(),{middle,left,top,middle,top,right,middle,right,bottom,middle,bottom,left});
    };
    for (const auto& stream : streams) {
        if (!stream.lease.owner) continue;
        const auto& e=stream.value.request;
        const auto& p=e.settings;
        const glm::vec3 origin(p.position.x,p.position.y,p.position.z);
        if (glm::distance(camera,origin)>12000.f || p.opacity==0) continue;
        for (unsigned i=0; i<p.count; ++i) {
            uint32_t key=p.seed+i*19u;
            const double cycle=stream.value.seconds/p.lifetime+randomUnit(key);
            const float t=float(std::fmod(cycle,1.));
            key+=uint32_t(std::fmod(cycle,65536.))*131u;
            float angle=tau*randomUnit(key+1);
            const float size=p.size*(.6f+.4f*randomUnit(key+2));
            const float alpha=p.opacity*std::sin(tau*.5f*t);
            float radius=p.radius*std::sqrt(randomUnit(key+3));
            const float travel=p.lifetime*p.speed*(.6f+.4f*randomUnit(key+4));
            float z=travel*t;
            if (e.effect==fx::Sparks) {
                radius+=travel*.36f*t;
                z-=travel*1.1f*t*t;
            } else if (e.effect==fx::Smoke) {
                radius*=.5f+t;
                angle+=1.2f*t;
            } else {
                angle+=tau*t;
                z=.2f*travel*std::sin(angle+t*tau);
            }
            const auto pos=origin+glm::vec3(std::cos(angle)*radius,std::sin(angle)*radius,z);
            sprite(pos,rgb(p.color),alpha,e.effect==fx::Smoke ? size*(.6f+2*t) : size,
                   e.effect==fx::Sparks ? 2.f : 1.f,0);
        }
    }

    const float rain=weather.value.current.x;
    if (rain<=0) return;
    const float wind=weather.value.current.z;
    const float time=float(std::fmod(weather.value.clock,256.));
    // World-space periodic cells around the current eye. Moving the camera
    // through the volume never moves a drop relative to nearby geometry.
    for (unsigned i=0; i<384; ++i) {
        auto wrap=[](float d) { return d-std::floor(d+.5f); };
        const glm::vec3 pos=camera+glm::vec3(
            2600*wrap(randomUnit(i*3)-camera.x/2600+time*.0625f),
            2600*wrap(randomUnit(i*3+1)-camera.y/2600),
            1800*wrap(randomUnit(i*3+2)-camera.z/1800-time*.75f));
        sprite(pos,{.78f,.86f,1.f},.8f*rain,1.35f,22+10*wind,-.06f-.1f*wind);
    }
}
} // namespace slyforge::commands::environmentApi
