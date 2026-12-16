#include <sly/level.h>
#define LINE_(x) #x
#define LINE(x) LINE_(x)
#define VERIFY(x) do { if (!(x)) { sly::log(SLY_LOG_WARNING,"Level failure " LINE(__LINE__) " " #x); __builtin_trap(); } } while (0)
using namespace sly;
namespace lv=sly::level;
static lv::Handle h;
static command::Ticket t;
static unsigned frame;
static sly_vec3_t entry;
static sly_vec3_t actor() {
    sly_handle_t a{};
    sly_vec3_t p{};
    VERIFY(player::entity(a)==SLY_OK && entity::position(a,p)==SLY_OK);
    return p;
}
static lv::State state() {
    lv::State value{};
    VERIFY(lv::inspect(h,value)==SLY_OK);
    return value;
}
static void result(int expected=SLY_OK) {
    int status=88;
    VERIFY(command::getResult(t,status)==SLY_OK);
    if (status!=expected) {
        char msg[]="Result mismatch -0, frame 000";
        msg[17]=char('0'+(-status%10));
        msg[26]=char('0'+frame/100); msg[27]=char('0'+frame/10%10); msg[28]=char('0'+frame%10);
        sly::log(SLY_LOG_WARNING,msg);
        __builtin_trap();
    }
}
int sly_mod_init() {return SLY_OK;}
void sly_mod_shutdown() {}
void sly_mod_update(float) {
    ++frame;
    if (frame==26) {
        lv::Descriptor map{1,73001,2,2,1};
        map.zone[0]={2200,-1500,440,500,0x21b187};
        map.zone[1]={6200,-1500,550,500,0xf5a240};
        map.spawn[0]={0,1250,1250,0};
        map.spawn[1]={1,1250,1250,0};
        map.portal[0]={0,1,160};
        if (!enabled) {
            VERIFY(lv::registerLevel(map,t)==SLY_E_DENIED && t==0);
            lv::State s{};
            VERIFY(lv::inspect(1,s)==SLY_E_DENIED);
            VERIFY(lv::enter(1,0,t)==SLY_E_DENIED && t==0);
            sly::log(SLY_LOG_INFO,"Level denial passed");
        } else {
            auto broken=map;
            broken.zone[1]=map.zone[0];
            VERIFY(lv::registerLevel(broken,t)==SLY_E_INVALID_ARGUMENT);
            broken=map; broken.portal[0].to=5;
            VERIFY(lv::registerLevel(broken,t)==SLY_E_INVALID_ARGUMENT);
            broken=map; broken.spawn[0].yaw=__builtin_nanf("");
            VERIFY(lv::registerLevel(broken,t)==SLY_E_INVALID_ARGUMENT);
            VERIFY(lv::registerLevel(map,t)==SLY_OK && t);
        }
    }
    if (!enabled) return;
    switch(frame) {
    case 27: {
        result(); h=t;
        auto s=state();
        VERIFY(s.loadedMask==0 && !s.inside);
        if (s.checkpoint!=lv::NoSpawn) {
            VERIFY(s.checkpoint==1 && s.savedValue==37);
            sly::log(SLY_LOG_INFO,"Checkpoint restored");
        }
        VERIFY(lv::enter(h^0x10000,0,t)==SLY_E_STALE_HANDLE);
        VERIFY(lv::enter(h,2,t)==SLY_E_INVALID_ARGUMENT);
        VERIFY(lv::loadZone(h,1,t)==SLY_OK);
        break;
    }
    case 28: {
        result();
        VERIFY(state().loadedMask==2);
        terrain::Patch p{h,1,0};
        p.heights[0]=720;
        VERIFY(terrain::applyPatch(p,t)==SLY_E_INVALID_ARGUMENT);
        for (unsigned i=0;i<lv::Cells;i++) {
            p.heights[i]=180;
            p.rgb[i]=i%2 ? 0x54a1dc : 0x2961ba;
        }
        VERIFY(terrain::applyPatch(p,t)==SLY_OK);
        break;
    }
    case 29: {
        result();
        VERIFY(state().revision[1]==1);
        VERIFY(terrain::applyPatch({h,1,0},t)==SLY_E_STALE_HANDLE);
        VERIFY(lv::unloadZone(h,1,t)==SLY_OK);
        break;
    }
    case 30: result(); VERIFY(state().loadedMask==0); break;
    case 45: entry=actor(); VERIFY(lv::enter(h,0,t)==SLY_OK); break;
    case 46: result(); VERIFY(state().inside && state().loadedMask==1); break;
    case 51:
        VERIFY(__builtin_fabsf(actor().x-3450)<20 && actor().z>entry.z+400);
        VERIFY(lv::unloadZone(h,0,t)==SLY_OK);
        break;
    case 52:
        result(SLY_E_CONFLICT);
        VERIFY(terrain::applyPatch({h,0,0},t)==SLY_OK);
        break;
    case 53: result(SLY_E_CONFLICT); VERIFY(state().revision[0]==0); break;
    case 84: VERIFY(lv::usePortal(h,0,t)==SLY_OK); break;
    case 85: result(); VERIFY(state().spawn==1 && state().loadedMask==3); break;
    case 88: {
        auto p=actor();
        VERIFY(__builtin_fabsf(p.x-7450)<20 && __builtin_fabsf(p.z-entry.z-730)<25);
        VERIFY(lv::usePortal(h,0,t)==SLY_OK);
        break;
    }
    case 89: result(SLY_E_CONFLICT); VERIFY(lv::unloadZone(h,0,t)==SLY_OK); break;
    case 90: result(); VERIFY(state().loadedMask==2); VERIFY(lv::setCheckpoint(h,1,37,t)==SLY_OK); break;
    case 91: result(); VERIFY(state().checkpoint==1 && state().savedValue==37); break;
    case 121: VERIFY(lv::exit(h,t)==SLY_OK); break;
    case 122: result(); VERIFY(!state().inside && state().loadedMask==0); break;
    case 139: {
        auto p=actor();
        VERIFY(__builtin_fabsf(p.x-entry.x)<25 && __builtin_fabsf(p.y-entry.y)<25 && __builtin_fabsf(p.z-entry.z)<25);
        sly::log(SLY_LOG_INFO,"Level probe passed");
        break;
    }
    }
}
