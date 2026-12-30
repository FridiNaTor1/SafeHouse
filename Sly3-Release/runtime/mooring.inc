// Included beside WorldTile::State. Only transforms and visible group indices
// cross the level change. Textures and geometry belong to the installed game.
struct BerthPose {
    int oid;
    std::vector<glm::mat4> mats;
    std::vector<uint8_t> visible;
    std::vector<std::vector<glm::mat4>> bones;
};
static std::vector<BerthPose> poses;
static glm::vec3 localWheel{};

bool holdPose(SW* world, ALO* ship, ALO* skipper) {
    poses.clear();
    if (!world || !ship) return false;
    auto* ref=PxfObj(ship);
    if (!ref) return false;
    const auto inv=glm::inverse(ref->matWorld);
    bool wheel=false;
    for (auto& item:world->aploAll) {
        auto* child=dynamic_cast<ALO*>(item.get());
        if (!child || !child->fInWorld) continue;
        auto* root=child;
        while (root && root!=ship && root!=skipper) root=root->paloParent;
        if (root!=ship) continue;
        if (child->oid==44234 && PxfObj(child)) {
            localWheel=glm::vec3(inv*PxfObj(child)->matWorld[3]);
            wheel=true;
        }
        if (!child->pglobset || child->pglobset->aglob.empty()) continue;
        SCENEGLOBSET draw;
        draw.pglobset=child->pglobset;
        PlaceSceneEntry(child,draw);
        if (std::none_of(draw.afVisible.begin(),draw.afVisible.end(),[](auto n){return n!=0;})) continue;
        for (auto& m:draw.amatGlob) m=inv*m;
        for (auto& group:draw.aamatBone) for (auto& m:group) m=inv*m;
        poses.push_back({int(child->oid),std::move(draw.amatGlob),std::move(draw.afVisible),std::move(draw.aamatBone)});
    }
    std::printf("atlas: vessel groups=%zu wheel=%.1f,%.1f,%.1f\n",poses.size(),localWheel.x,localWheel.y,localWheel.z);
    return wheel && !poses.empty();
}
glm::vec3 mooredWheel(glm::vec3 centre,glm::vec2 outward) {
    return centre+glm::vec3(glm::vec2(-outward.y,outward.x)*localWheel.x-outward*localWheel.y,localWheel.z);
}
// The same two spans and the same contact planes are used on both
// sides of a world change. Do not mount them while vessels can sail here.
static bool addWalkSurfaces(Parts& parts,const glm::mat4& hull,glm::vec3 shore,
                            harbour::Walkway& path,float& length,float& normalZ) {
    // The aft deck and gangway have static collision for the duration of
    // this port visit. Keep the deck at the original wheel marker's height.
    auto box=[&](glm::mat4 transform,glm::vec3 low,glm::vec3 high) {
        SOE b;
        sceneApi::buildBox(b,low,high);
        return parts.addSolid(b,transform);
    };
    constexpr float edge=505.f;
    const float deck=localWheel.z-4.f;
    if (!box(hull,{-1730,-edge,deck-130},{-940,edge,deck}) ||
        !box(hull,{-940,-530,300},{1590,530,561})) return false;
    const glm::vec3 end(hull*glm::vec4(localWheel.x,edge,deck+2.f,1.f));

    path=harbour::route(shore,end,-glm::vec3(hull[0]));
    const glm::vec3 stops[]{path.shore,path.crown,path.deck};
    const auto across=glm::normalize(path.half);
    const float half=glm::length(path.half);
    length=0.f; normalZ=1.f;
    for (int i=0;i<2;++i) {
        const auto span=stops[i+1]-stops[i];
        const float run=glm::cross(across,span).z;
        const float size=glm::length(span);
        if (!(run>std::abs(span.z) && size>50.f && size<6000.f)) return false;
        normalZ=std::min(normalZ,run/std::hypot(run,span.z));
        const glm::mat4 walk(glm::vec4(across,0),glm::vec4(span/size,0),
                            glm::vec4(0,0,1,0),glm::vec4(stops[i],1));
        if (!box(walk,{-half,-3,-12},{half,size+3,0})) return false;
        length+=glm::length(glm::vec2(span));
    }
    return true;
}

bool WorldTile::crossing(SW* active,glm::vec3 centre,glm::vec2 outward,glm::vec3 shore) {
    if (!active || active!=g_psw || poses.empty() || (state && state->live())) return false;
    const glm::mat4 hull({-outward.y,outward.x,0.f,0.f},{-outward.x,-outward.y,0.f,0.f},
                         {0.f,0.f,1.f,0.f},glm::vec4(centre,1.f));
    Parts parts;
    float length,normalZ;
    auto next=std::make_unique<State>();
    if (!addWalkSurfaces(parts,hull,shore,next->route,length,normalZ)) return false;
    next->world=active; next->serial=active->serial; next->code="crossing";
    next->body=acquireBody(active);
    if (!next->body) return false;
    auto* body=next->body->alo;
    body->asoe.swap(parts.physics);
    for (auto& e:body->asoe) e.palo=body;
    SetLoSt(active,body,1); AddLo(active,body); CheckLoRootNow(active,body);
    if (!FLoActive(body) || !Poxa(body)) return false;
    for (auto& draw:next->draws.aglobset) draw.oid=body->oid;
    state=std::move(next);
    return true;
}
// A passage reuses the loaded terrain and ship materials. Its floor has
// independent collision, even where the original tunnel was scenery only.
static bool buildPassage(Parts& parts,const sly::atlas::Passage& p,glm::vec2 outward,
                         const GLOBSET& land,SHD* wood,const HarbourArt& art) {
    using namespace sly::atlas;
    const glm::vec2 across(-outward.y,outward.x);
    const glm::vec3 origin(p.mouthX,p.mouthY,p.waterZ);
    const float top=float(p.quayZ-p.waterZ);
    const float span=p.cutStart+20.f;
    const float half=p.halfWidth;
    const float end=p.quayDistance+65.f;
    const glm::mat4 local(glm::vec4(outward,0,0),glm::vec4(across,0,0),
                          glm::vec4(0,0,1,0),glm::vec4(origin,1));
    auto floor=[&](glm::mat4 pose,float length,float width,float depth) {
        SOE box;
        sceneApi::buildBox(box,{0,-width,-depth},{length,width,0});
        return parts.addSolid(box,pose);
    };
    const float length=std::hypot(span,float(p.floorRise));
    glm::mat4 ramp(1.f);
    ramp[0]=glm::vec4(span/length,0,-p.floorRise/length,0);
    ramp[2]=glm::vec4(-ramp[0].z,0,ramp[0].x,0);
    ramp[3]=glm::vec4(0,0,top+p.floorRise-3.f,1);
    glm::mat4 pier(1.f);
    pier[3]=glm::vec4(span-10.f,0,top,1);
    if (!floor(local*ramp,length+4.f,half*.8f,25.f) ||
        !floor(local*pier,end-span+10.f,half+56.f,top+45.f)) return false;

    Harbour pieces{};
    pieces.paving=p.stone;
    auto add=[&](PieceKind kind,int x,int y,int z,int w,int d,int h,int yaw,unsigned material) {
        pieces.pieces[pieces.count++]={short(x),short(y),short(z),static_cast<unsigned short>(w),
            static_cast<unsigned short>(d),static_cast<unsigned short>(h),short(yaw),kind,material};
    };
    const int z=int(top), edge=int(end), side=p.halfWidth+28;
    // Close the unfinished exterior of the single-sided mountain. Taper
    // both shoulders down to the sea so the dock reads as a sheltered bay.
    const int mouth=(p.cutStart+p.cutEnd)/2;
    const int lintel=z+p.height-20;
    add(Beam,0,mouth,lintel,2*side+185,102,57,0,p.cliff);
    add(Bank,0,mouth-115,lintel+35,2*side+340,490,300,-2,p.cliff);
    add(Quay,0,(edge+int(span)-10)/2,-45,(side+28)*2,edge-int(span)+10,z+45,0,p.cliff);
    for (int sign:{-1,1}) {
        add(Beam,sign*(side-22),mouth,z-10,81,104,p.height+24,0,p.cliff);
        add(Bank,sign*(side+335),mouth-340,-260,840,1480,z+1020,sign*10,p.cliff);
        add(Rock,sign*(side+1080),mouth-380,-185,1300,1840,z+890,sign*20,p.cliff);
        add(Bank,sign*(side+2310),mouth-275,-270,2210,1720,z+630,-sign*13,p.cliff);
        add(Rock,sign*(side+3420),mouth+280,-140,1610,2110,z+278,sign*16,p.cliff);
        add(Rock,sign*(side+210),p.cutEnd-35,-80,430,515,z+200,sign*11,p.cliff);
        add(Rock,sign*(side+420),p.cutEnd+150,-115,510,620,z+83,-sign*18,p.cliff);
        add(Pile,sign*side,edge-63,-53,47,47,z+88,0,0);
        add(Beacon,sign*(side-10),p.cutEnd+17,z,42,42,158,0,0);
    }
    add(Beam,0,edge-6,z-36,(side+20)*2,25,30,0,0);
    harbour::Waterfront quay(origin,outward,land,wood,art);
    parts.scene.aglobset.push_back(quay.build(pieces));
    parts.meshes+=pieces.count;
    if (p.pathHalfWidth) {
        const glm::vec3 foot=origin+glm::vec3(outward*float(p.pathStart)-across*float(p.pathRight),
                                              float(p.pathZ-p.waterZ));
        const glm::vec3 topStep=origin+glm::vec3(outward*float(p.pathEnd)-across*float(p.endRight),
                                                 float(p.endZ-p.waterZ));
        const auto axis=glm::normalize(topStep-foot);
        const auto left=glm::normalize(glm::cross(glm::vec3(0,0,1),axis));
        const glm::mat4 incline(glm::vec4(axis,0),glm::vec4(left,0),
                                glm::vec4(glm::cross(axis,left),0),glm::vec4(foot,1));
        const glm::mat4 landing(glm::vec4(outward,0,0),glm::vec4(across,0,0),
                                glm::vec4(0,0,1,0),glm::vec4(topStep,1));
        const int run=int(std::round(glm::length(topStep-foot)));
        const int width=p.pathHalfWidth;
        if (!floor(incline,run+5.f,width,20.f) || !floor(landing,p.apron,width+60.f,37.f)) return false;
        // The visible boards and the continuous walking surface share the
        // same transform. Shallow battens avoid a sawtooth camera on stairs.
        Harbour boards{};
        auto beam=[&](int x,int y,int z,int w,int depth,int h) {
            boards.pieces[boards.count++]={short(x),short(y),short(z),static_cast<unsigned short>(w),
                static_cast<unsigned short>(depth),static_cast<unsigned short>(h),0,Beam,0};
        };
        auto emit=[&](const glm::mat4& pose){
            harbour::Waterfront builder({0,0,0},{1,0},land,wood,art);
            auto mesh=builder.build(boards);
            for (auto& m:mesh.amatGlob) m=pose*m;
            mesh.posBounds=glm::vec3(pose[3]);
            parts.scene.aglobset.push_back(std::move(mesh));
            parts.meshes+=boards.count;
            boards.count=0;
        };
        beam(0,run/2,-21,width*2,run+6,21);
        const int spacing=std::max(57,run/29+1);
        for (int j=spacing;j<run-35;j+=spacing) beam(0,j,0,width*2-30,10,3);
        for (int sign:{-1,1}) beam(sign*(width-5),run/2,-26,14,run,36);
        emit(incline);
        beam(0,p.apron/2,-38,(width+60)*2,p.apron+16,38);
        emit(landing);
        for (float f:{.33f,.66f,.98f}) {
            const auto post=glm::mix(foot,topStep,f);
            const int height=int(post.z-std::min(p.pathZ,p.endZ))+70;
            for (int sign:{-1,1}) beam(sign*(width-38),0,-height,34,36,height-12);
            beam(0,0,-58,2*width,30,30);
            auto support=landing;
            support[3]=glm::vec4(post,1);
            emit(support);
        }
    }
    return true;
}

bool WorldTile::moor(SW* active, SW* source,glm::vec3 centre,glm::vec2 outward,glm::vec3 shore,
                     const sly::atlas::Harbour& design,const sly::atlas::Passage& passage,const HarbourArt& art) {
    if (!active || active!=g_psw || !source || source==active || poses.empty() || (state && state->live())) return false;
    const glm::mat4 hull({-outward.y,outward.x,0.f,0.f},{-outward.x,-outward.y,0.f,0.f},
                         {0.f,0.f,1.f,0.f},glm::vec4(centre,1.f));
    Parts parts;
    size_t railIndex=~size_t(0);
    for (auto& pose:poses) {
        auto list=AploOfOid(source,pose.oid);
        ALO* model=nullptr;
        for (auto* object:list) {
            auto* candidate=dynamic_cast<ALO*>(object);
            if (candidate && candidate->pglobset && candidate->pglobset->aglob.size()==pose.mats.size()) {
                model=candidate; break;
            }
        }
        if (!model) continue;
        SCENEGLOBSET draw;
        draw.fTransform=true;
        draw.pglobset=placement(*model->pglobset,glm::mat4(1.f));
        draw.pglobset->asphereset.clear();
        draw.amatGlob=pose.mats;
        draw.afVisible=pose.visible;
        draw.aamatBone=pose.bones;
        draw.apglInst.resize(draw.amatGlob.size());
        for (auto& mat:draw.amatGlob) mat=hull*mat;
        for (auto& set:draw.aamatBone) for (auto& mat:set) mat=hull*mat;
        draw.gAlpha=draw.gAlpha2=1.f;
        if (pose.oid==26725) railIndex=parts.scene.aglobset.size();
        parts.scene.aglobset.push_back(std::move(draw));
        ++parts.meshes;
    }
    if (!parts.meshes) { std::fprintf(stderr,"atlas: native ship unavailable on shore\n"); return false; }
    float length,normalZ;
    harbour::Walkway path;
    if (!addWalkSurfaces(parts,hull,shore,path,length,normalZ)) return false;
    const auto end=glm::vec3(hull*glm::vec4(localWheel.x,505.f,localWheel.z-2.f,1.f));
    const auto right=-glm::vec3(hull[0]);
    const float deck=localWheel.z-4.f;
    SHD* wood=harbour::deckMaterial(parts.scene);
    parts.scene.aglobset.push_back(harbour::gangway(shore,end,right,wood,art));
    std::printf("atlas: gangway deck=%.1f normalZ=%.3f shader=%d crown=%.1f,%.1f,%.1f\n",deck,
                normalZ,wood ? wood->id : -1,path.crown.x,path.crown.y,path.crown.z);
    auto next=std::make_unique<State>();
    next->railIndex=railIndex;
    next->art=art;
    next->route=path;
    // Keep only the changed scenery groups on the native side. Other
    // groups, actors, mission triggers and water keep the normal draw path.
    const auto* link=passage.level[0] ? &passage : nullptr;
    const harbour::Channel channel(centre,outward,shore,&design,link);
    bool opened=false;
    for(auto* obj:AploOfOid(active,1)) {
        auto* land=dynamic_cast<ALO*>(obj);
        if (!land || !land->pglobset || land->pglobset->aglob.size()<100) continue;
        SCENEGLOBSET draw;
        draw.pglobset=placement(*land->pglobset,glm::mat4(1.f));
        PlaceSceneEntry(land,draw);
        auto& gs=draw.pglobset->aglob;
        if (draw.amatGlob.size()!=gs.size() || draw.afVisible.size()!=gs.size()) continue;
        const unsigned changed=channel.cut(draw,&next->shoreOverride);
        if (link) {
            if (changed<2 || !buildPassage(parts,*link,outward,*land->pglobset,wood,art)) return false;
            opened=true;
        }
        if (design.count) {
            harbour::Waterfront port(centre,outward,*land->pglobset,wood,art);
            parts.scene.aglobset.push_back(port.build(design));
            parts.meshes+=design.count;
        }
        if (changed) {
            draw.aamatBone.clear();
            draw.apxfOwner.clear();
            draw.apglInst.resize(gs.size());
            parts.scene.aglobset.push_back(std::move(draw));
            std::printf("atlas: port fairway reshaped %u scenery groups\n",changed);
        }
        break;
    }
    if (link && !opened) return false;
    next->world=active; next->serial=active->serial; next->code="berth";
    next->meshes=parts.meshes+1; next->draws=std::move(parts.scene);
    next->body=acquireBody(active);
    if (!next->body) return false;
    auto* body=next->body->alo;
    body->asoe.swap(parts.physics);
    for (auto& e:body->asoe) e.palo=body;
    SetLoSt(active,body,1); AddLo(active,body); CheckLoRootNow(active,body);
    if (!FLoActive(body) || !Poxa(body)) return false;
    for (auto& draw:next->draws.aglobset) draw.oid=body->oid;
    state=std::move(next);
    std::printf("atlas: moored groups=%u ramp=%.1f rise=%.1f centre=%.1f %.1f %.1f\n",
                parts.meshes,length,end.z-shore.z,centre.x,centre.y,centre.z);
    return true;
}
