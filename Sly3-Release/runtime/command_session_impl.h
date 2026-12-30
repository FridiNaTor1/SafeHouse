#pragma once
#include "command_session.h"
#include "asset_api_impl.h"
#include "spatial_api.h"
#include "actor_motion_impl.h"
#include "actor_binding_impl.h"
#include "../../platform/mod_config.h"
#include "../joy.h"
#include "../pcinput.h"
#include "world_map.h"
#include "../promptglyph.h"
#include "../region.h"
#include "../langstore.h"
#include "../vehicle_host.h"
#include "../modgadget.h"
#include "../gadget.h"
#include "gadget_api.h"

namespace slyforge::commands {
namespace config = cane::mods::config;
inline bool validSaveKey(std::string_view key) {
    return !key.empty() && key.size()<32 &&
        key.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_-")==key.npos;
}
inline void Session::loadValues() {
    if (loaded) return;
    if (storage.empty()) throw std::runtime_error("Missing mod storage.");
    const auto path=storage/"v1.json";
    if (std::filesystem::exists(path)) {
        const auto data=config::read(path);
        config::require(data.is_object() && data.size()<=16,"Invalid mod data.");
        decltype(values) saved;
        for (const auto& [key,bytes]:data.items()) {
            config::require(validSaveKey(key) && bytes.is_array() && !bytes.empty() && bytes.size()<=512,"Invalid mod field.");
            for (const auto& byte:bytes)
                config::require(byte.is_number_unsigned() && byte.get<uint64_t>()<=255,"Invalid mod byte.");
            saved.emplace(key,bytes.get<std::vector<uint8_t>>());
        }
        values=std::move(saved);
    }
    loaded=true;
}

struct ItemState { int32_t registered, enabled, available, slot; };
inline ItemState inventory(int id) {
    const auto* def=sly3::FindGadgetDefinition(id);
    return {def && def->registered, def && def->enabled, GuestGadgetAllowed(id), GuestGadgetSlot(id)};
}

inline Status Session::commit(bool& moved) {
    const auto op=pending.op;
    if (op>=200 && op<=340) {
        who=pending.who;
        const bool teleport=op==321 || op==324 || op==326;
        if (teleport && moved) return Status::Conflict;
        const auto result=route(op,[&](auto& store) {return store.commit(*this,op,pending.bytes,pending.ticket);});
        if (teleport && result==Status::Ok) moved=true;
        return result;
    }
    if (op>=121 && op<=123) return lights.commit(op,pending.bytes,pending.ticket);
    if ((op>=60 && op<=63) || (op>=71 && op<=73)) {
        if (moved) return Status::Conflict;
        const auto status=op>=71 ? garage.commit(vehicle,op,pending.boarding) :
                                   actorMotion::commit(*host,pending.who,pending.motion,op);
        moved=status==Status::Ok;
        return status;
    }
    if (op==112) return assets.load(pending.bytes);
    if (op==51) return host->setCamera(pending.who,pending.lease,pending.view);
    if (op==45) {
        const auto& c=pending.controls;
        return sly3::RequestGuestDrive(g_psw,vehicle,c[0],c[1],c[2]) ? Status::Ok : Status::Conflict;
    }
    if (op==31 || op==32) {
        loadValues();
        auto next=values;
        if (op==32) {
            if (!next.erase(pending.key)) return Status::Stale;
        } else {
            if (next.size()>=16 && !next.count(pending.key)) return Status::Limit;
            next[pending.key]=pending.bytes;
        }
        if (values==next) return Status::Ok;
        config::ensureDirectory(storage.parent_path());
        config::ensureDirectory(storage);
        config::writeAtomic(storage/"v1.json",config::Json(next).dump());
        values=std::move(next);
        return Status::Ok;
    }
    if (op>=41 && op<=44)
        return sly3::RequestGuestVehicle(g_psw,vehicle,op) ? Status::Ok : Status::Conflict;
    const auto* def=sly3::FindGadgetDefinition(gadget);
    if (!def || !def->usesGuestActions()) return Status::Stale;
    if (op==15) return gadgetApi::commit(gadget,pending.bytes,pending.ticket);
    if (op==12)
        return SetGuestGadgetEquipped(gadget,pending.argument) ? Status::Ok : Status::Conflict;
    if (op==13 && !def->registered) return Status::Conflict;
    if (!sly3::SetGuestAvailability(gadget,op!=14,op==11 || (op==13 && pending.argument!=0))) return Status::Stale;
    if (op==14) ForgetGuestGadget(gadget);
    else RefreshGuestGadgets();
    return Status::Ok;
}

inline void Session::cancelDrive() {
    const auto op=pending.op;
    if (pending.ticket && (op==45 || op==321 || op==324 || op==326 || op==340 || (op>=60 && op<=63) || (op>=71 && op<=73))) {
        replies[cursor++ % replies.size()]={pending.ticket,Status::Conflict};
        pending={};
    }
}

// A loading callback cannot advance the simulation, fire, move a player,
// save progress or perform an arbitrary queued action before the first tick.
inline bool Session::flushSeaSetup() {
    if (!pending.ticket) return false;
    bool setup=pending.op==sly::assets::Request || pending.op==sly::atlas::Mount;
    if (pending.op==sly::ship::Control && pending.bytes.size()>=sizeof(sly::ship::Request)) {
        sly::ship::Request request{};
        std::memcpy(&request,pending.bytes.data(),sizeof request);
        setup=request.deck==0 || request.deck==9;
    }
    if (!setup) {
        replies[cursor++ % replies.size()]={pending.ticket,Status::NotReady};
        pending={};
        return false;
    }
    bool moved=false;
    flush(false,moved);
    return true;
}

inline void Session::flush(bool allowDrive, bool& moved) {
    if (!allowDrive) cancelDrive();
    if (!host || !pending.ticket) return;
    auto& reply=replies[cursor++ % replies.size()];
    reply={pending.ticket,Status::Internal};
    inCommit=true;
    try { reply.status=commit(moved); } catch (...) { /* local I/O failure */ }
    inCommit=false;
    pending={};
}

inline bool Session::event(uint32_t topic, uint32_t& value, uint32_t& detail) {
    if (topic==3) return true;
    if (topic==4) {
        const auto state=inventory(gadget);
        value=uint32_t(state.slot+1);
        detail=uint32_t(state.registered | state.enabled<<1 | state.available<<2);
        const uint32_t current=value | detail<<8;
        if (current==lastGadget) return false;
        lastGadget=current;
        return true;
    }
    if (topic==5) {
        auto state=sly3::GuestVehicleState(g_psw,vehicle);
        if (state.flags==lastVehicle) return false;
        value=lastVehicle=state.flags;
        detail=0;
        return true;
    }
    return false;
}

inline int32_t Session::run(void* owner,Context who,uint32_t op,const void* in,uint32_t n,void* out,uint32_t m) {
    auto& self=*static_cast<Session*>(owner);
    if (!self.host) return int32_t(Status::NotReady);
    return int32_t(self.dispatch(who,op,in,n,out,m));
}

inline Status Session::dispatch(Context who,uint32_t op,const void* in,uint32_t n,void* out,uint32_t m) {
    const uint64_t now=host->frameSerial();
    if (now!=frame) { frame=now; queries=0; }
    auto send=[&](const auto& reply) {
        if (m!=sizeof reply) return Status::Invalid;
        std::memcpy(out,&reply,sizeof reply);
        return Status::Ok;
    };
    auto u32=[&](size_t offset=0) {
        uint32_t v{};
        std::memcpy(&v,static_cast<const uint8_t*>(in)+offset,sizeof v);
        return v;
    };
    if (op==1) {
        if (n!=8 || m!=4) return Status::Invalid;
        uint64_t ticket{};
        std::memcpy(&ticket,in,8);
        if (!ticket) return Status::Invalid;
        if (ticket==pending.ticket) return Status::NotReady;
        for (const auto& reply:replies) if (reply.ticket==ticket) return send(int32_t(reply.status));
        return Status::Stale;
    }
    if (op==2) {
        if (!(rights&Subscribe)) return Status::Denied;
        if (n!=8 || m || u32()<3 || u32()>5 || u32(4)>1) return Status::Invalid;
        if ((u32()==4 && !(rights&EquipmentWrite)) || (u32()==5 && !(rights&VehicleRead))) return Status::Denied;
        if (u32(4)) topics|=1u<<u32();
        else topics&=~(1u<<u32());
        return Status::Ok;
    }
    if (op>=101 && op<=106) {
        if (op<=103 ? !(rights&PhysicsRead) : op==106 ? !(rights&NavigationRead) : !(base&WorldRead))
            return Status::Denied;
        if (op==105) {
            if (n!=sizeof(sly::spatial::ZoneRequest)) return Status::Invalid;
            uint64_t world{};
            std::memcpy(&world,in,8);
            auto checked=host->checkWorld(who,world);
            if (checked!=Status::Ok) return checked;
        }
        if ((queries+=op==106 ? 4 : 1)>8) return Status::Limit;
        return Status(spatialQuery(op,in,n,out,m));
    }
    if (op==20 || op==21) {
        if (!(rights&InputRead)) return Status::Denied;
        if (n!=4) return Status::Invalid;
        const auto action=u32();
        // Private sea camera sample. Standard pad actions and glyphs keep
        // their original range and layout, including on a normal campaign.
        if (op==20 && action==20 && m==4*sizeof(float)) {
            if (!(base&CameraWrite) || !atlasApi::ownsMap(&levels)) return Status::Denied;
            struct { float pan, tilt, x, y; } sample{};
            // MouseOrbitDelta reads this tick without consuming the input.
            if (g_pcinput.fMouseCamera) MouseOrbitDelta(&sample.pan,&sample.tilt);
            sample.x=g_pcinput.fPadInvertCameraX ? -g_joy.xRight : g_joy.xRight;
            sample.y=g_pcinput.fPadInvertCameraY ? -g_joy.yRight : g_joy.yRight;
            return send(sample);
        }
        if (action>=20) return Status::Invalid;
        if (op==20) {
            struct { float value; uint32_t pressed,released; } data{};
            if (action<16) {
                unsigned bit=1u<<action;
                data.value=(g_joy.grfbtn&bit)?1.f:0.f;
                data.pressed=(g_joy.grfbtnPressed&bit)!=0;
                data.released=(g_joy.grfbtnReleased&bit)!=0;
            } else {
                const float axes[]={g_joy.xLeft,g_joy.yLeft,g_joy.xRight,g_joy.yRight};
                data.value=std::clamp(axes[action-16],-1.f,1.f);
            }
            return send(data);
        }
        struct { uint32_t family; char label[60]; } glyph{uint32_t(PromptFamily()),{}};
        static constexpr char codes[]="_{}!++++lrLRTOXS()";
        std::string text=PromptLabelFor(codes[action<16?action:16+(action-16)/2]);
        if ((action==16 || action==17) && PromptKeyboardActive()) {
            // Left stick axes normally have no text glyph. Match the physical
            // movement bindings, including remaps and non-US keyboard layouts.
            // PchzKeyName may reuse one buffer, so copy the first name now.
            const auto& keys=g_pcinput.keyboard;
            text=PchzKeyName(keys[action==16 ? PCA_Left : PCA_Up]);
            text+=' ';
            text+=PchzKeyName(keys[action==16 ? PCA_Right : PCA_Down]);
        } else if (action>=4 && action<=7) {
            constexpr const char* names[]={"Up","Right","Down","Left"};
            text=names[action-4];
        }
        if (text.empty()) return Status::Unsupported;
        if (text.size()>=sizeof glyph.label) return Status::Limit;
        std::memcpy(glyph.label,text.data(),text.size());
        return send(glyph);
    }
    if (op==22) {
        if (!(rights&LocaleRead)) return Status::Denied;
        if (n) return Status::Invalid;
        static constexpr const char* codes[]={"en","fr","it","de","es","nl","pt","da","fi","no","sv","ja","ko","zh"};
        const int language=LangText();
        const char* code=FStoreTextShown()?SzLangStoreCode(g_nLang):nullptr;
        if (!g_seaLocale.empty()) code=g_seaLocale.c_str();
        if (!code && language>=0 && language<LANG_Max) code=codes[language];
        if (!code || !*code || std::strlen(code)>=32) return Status::NotReady;
        char locale[32]{};
        std::memcpy(locale,code,std::strlen(code));
        return send(locale);
    }
    if (op==23) {
        std::string_view name(static_cast<const char*>(in),n);
        if (!config::validKey(name) || m!=sizeof(double)) return Status::Invalid;
        for (const auto& [key,value]:settings) if (key==name) return send(value);
        return Status::Stale;
    }

    Request req;
    req.op=op;
    if ((op>=200 && op<=340) || op==355) {
        this->who=who;
        if (op%20>=15) {
            // Bound actor lookups use the pre-indexed project instance and
            // the normal per-guest Host::MaxCalls budget. They do not consume
            // the eight spatial query slots or starve later actor callbacks.
            if (op!=355 && ++queries>8) return Status::Limit;
            return route(op,[&](auto& store) {return store.query(*this,op,in,n,out,m);});
        }
        if (m!=sizeof(uint64_t)) return Status::Invalid;
        if (op==325 && now<nextDiskWrite) return Status::Limit;
        if (pending.ticket) return Status::Busy;
        req.who=who;
        auto checked=route(op,[&](auto& store) {return store.prepare(*this,op,in,n,m,req.bytes);});
        if (checked!=Status::Ok) return checked;
    } else if (op>=120 && op<=123) {
        if (!(rights & (op==120 ? RenderRead : RenderWrite))) return Status::Denied;
        if (op==120) return lights.dispatch(op,in,n,out,m);
        if (auto s=lights.prepare(op,in,n,m,req.bytes); s!=Status::Ok) return s;
    } else if (op>=70 && op<=73) {
        if (vehicle.empty() || !(rights & (op==70 ? VehicleRead : VehicleWrite))) return Status::Denied;
        if (op==70) {
            if (n || m!=sizeof(vehicleApi::Garage)) return Status::Invalid;
            vehicleApi::Garage snapshot{};
            if (auto s=garage.read(vehicle,snapshot); s!=Status::Ok) return s;
            return send(snapshot);
        }
        if (m!=8) return Status::Invalid;
        if (auto s=garage.decode(vehicle,op,in,n,req.boarding); s!=Status::Ok) return s;
    } else if (op>=60 && op<=63) {
        const auto grant = op==63 ? PhysicsWrite : op==62 ? PlayerWrite : EntityWrite;
        if (!(rights & grant)) return Status::Denied;
        req.who=who;
        if (auto s=actorMotion::prepare(*host,who,op,in,n,m,req.motion); s!=Status::Ok) return s;
    } else if (op>=110 && op<=113) {
        if (!(rights & (op<112?AssetsRead:AssetsWrite))) return Status::Denied;
        if (op!=112) return assets.dispatch(op,in,n,out,m);
        if (auto s=assets.prepare(in,n,m,req.bytes); s!=Status::Ok) return s;
    } else if (op==50 || op==51) {
        if (!(base&CameraWrite)) return Status::Denied;
        if (m!=8) return Status::Invalid;
        if (op==50) {
            if (n!=4 || u32()>1) return Status::Invalid;
            uint64_t lease{};
            if (auto s=host->acquireCameraMode(who,u32()!=0,lease); s!=Status::Ok) return s;
            return send(lease);
        }
        static_assert(sizeof(CameraView)==40);
        if (n!=8+sizeof(CameraView)) return Status::Invalid;
        req.who=who;
        std::memcpy(&req.lease,in,8);
        std::memcpy(&req.view,static_cast<const uint8_t*>(in)+8,sizeof req.view);
    } else if (op==15 || op==16) {
        if (!(rights&EquipmentWrite)) return Status::Denied;
        if (gadget<0) return Status::NotReady;
        if (op==16) return gadgetApi::inspect(gadget,in,n,out,m);
        if (auto s=gadgetApi::prepare(gadget,in,n,m,req.bytes); s!=Status::Ok) return s;
    } else if (op>=10 && op<=14) {
        if (!(rights&EquipmentWrite)) return Status::Denied;
        if (gadget<0) return Status::NotReady;
        if (n!=((op==12 || op==13) ? 4u : 0u)) return Status::Invalid;
        if (op==10) return send(inventory(gadget));
        if (n) std::memcpy(&req.argument,in,4);
        if (op==12 && (req.argument< -1 || req.argument>2)) return Status::Invalid;
        if (op==13 && u32()>1) return Status::Invalid;
    } else if (op>=30 && op<=32) {
        if (!(rights&(op==30?SaveRead:SaveWrite)) || storage.empty()) return Status::Denied;
        if (op==31 ? (n<=32 || n>544) : n!=32) return Status::Invalid;
        auto raw=std::string_view(static_cast<const char*>(in),32);
        auto end=raw.find('\0');
        if (end==raw.npos || raw.find_first_not_of('\0',end)!=raw.npos || !validSaveKey(raw.substr(0,end))) return Status::Invalid;
        req.key=raw.substr(0,end);
        if (op==30) {
            if (!m || m>512) return Status::Invalid;
            loadValues();
            auto it=values.find(req.key);
            if (it==values.end()) return Status::Stale;
            if (it->second.size()!=m) return Status::Invalid;
            std::memcpy(out,it->second.data(),m);
            return Status::Ok;
        }
        if (now<nextDiskWrite) return Status::Limit;
        if (op==31) req.bytes.assign(static_cast<const uint8_t*>(in)+32,static_cast<const uint8_t*>(in)+n);
    } else if (op>=40 && op<=45) {
        if (!(rights&(op==40?VehicleRead:VehicleWrite)) || vehicle.empty()) return Status::Denied;
        if (op==45) {
            if (n!=sizeof req.controls) return Status::Invalid;
            std::memcpy(req.controls.data(),in,n);
            const auto& c=req.controls;
            if (!(std::abs(c[0])<=1.f && c[1]>=0.f && c[1]<=1.f && std::abs(c[2])<=1.f))
                return Status::Invalid;
        } else if (n) return Status::Invalid;
        if (op==40) return send(sly3::GuestVehicleState(g_psw,vehicle));
    } else return Status::Unsupported;
    if (m!=8) return Status::Invalid;
    if (pending.ticket) return Status::Busy;
    static thread_local uint64_t ticket{};
    if (op==31 || op==32 || op==325) nextDiskWrite=now+30;
    req.ticket=++ticket;
    pending=std::move(req);
    return send(pending.ticket);
}
} // namespace slyforge::commands
