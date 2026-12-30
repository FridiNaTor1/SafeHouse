// Visual settings belong to a project and world, separate from native physics records.
namespace edimpl {
namespace {
const char* EnvText(const char* nl, const char* en) { return EditorLanguage()=="nl" ? nl : en; }
auto EnvPath(const std::filesystem::path& dir, int record)
{
    return dir / "atmosphere" / (std::to_string(record)+".json");
}
void EnvSlider(const char* label, float& v, float low, float high, const char* format="%.2f")
{
    ImGui::TextUnformatted(label);
    ImGui::SetNextItemWidth(-FLT_MIN);
    ImGui::PushID(label);
    ImGui::SliderFloat("##value",&v,low,high,format,ImGuiSliderFlags_AlwaysClamp);
    ImGui::PopID();
}
void EnvColor(const char* label, glm::vec3& color)
{
    ImGui::TextUnformatted(label);
    ImGui::SetNextItemWidth(-FLT_MIN);
    ImGui::PushID(label);
    ImGui::ColorEdit3("##rgb",&color.x,ImGuiColorEditFlags_DisplayRGB | ImGuiColorEditFlags_Uint8);
    ImGui::PopID();
}
}

namespace {
// A host reload must leave the live editor intact if a submitted profile is
// invalid. A removed profile deliberately restores the game's own environment.
bool LoadEditorAtmosphere(const std::filesystem::path& dir, int record,
    slyforge::Atmosphere& active, slyforge::Atmosphere& saved, slyforge::Atmosphere& staged,
    bool& failed, bool startup)
{
    const auto file=EnvPath(dir,record);
    std::error_code ec;
    slyforge::Atmosphere candidate;
    const bool present=std::filesystem::exists(file,ec);
    const bool ok=!ec && (!present || slyforge::atmosphere_file::load(file,record,candidate));
    if (!ok && !startup) return false;
    if (!ok) candidate={};
    active=saved=staged=candidate;
    failed=false;
    return ok;
}
}

void CEditor::LoadAtmosphere()
{
    if (!LoadEditorAtmosphere(m_proj.dir,m_eo.record,m_atmosphere,m_savedAtmosphere,
                              m_stagedAtmosphere,m_atmosphereWriteFailed,true))
        Status(EnvText("Ongeldig sfeerprofiel. De gewone weergave blijft actief.","Invalid atmosphere profile. The original view is active."));
}

bool CEditor::SaveAtmosphere(bool apply)
{
    using namespace slyforge::atmosphere_file;
    auto path = EnvPath(m_proj.dir,m_eo.record);
    auto temp=path;
    temp += ".tmp";
    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(),ec);
    if (!ec)
    {
        std::ofstream out(temp,std::ios::binary|std::ios::trunc);
        if (out) out << encode(m_atmosphere,m_eo.record).dump() << '\n';
        out.close();
        slyforge::Atmosphere check;
        if (out && load(temp,m_eo.record,check) && check == m_atmosphere)
        {
            std::filesystem::rename(temp,path,ec);
            if (!ec)
            {
                if (check != m_stagedAtmosphere) m_proj.markAuthoringDirty();
                m_stagedAtmosphere = check;
                m_atmosphereWriteFailed = false;
                if (apply)
                {
                    m_savedAtmosphere = check;
                    Status(EnvText("Sfeer toegepast. Bewaar het project met Ctrl+S.","Environment applied. Save the project with Ctrl+S."));
                }
                return true;
            }
        }
        std::filesystem::remove(temp,ec);
    }
    if (!m_atmosphereWriteFailed) m_proj.markAuthoringDirty();
    m_atmosphereWriteFailed = true;
    Status(EnvText("Sfeer opslaan mislukt. Controleer het project.","Could not save this environment. Check the project."));
    return false;
}

namespace {
// Bound the actual collision surface. A level can store several disjoint basins on
// one water object and its pivot can be well away from every one of them.
struct WaterBounds
{
    glm::vec3 lo{1e30f}, hi{-1e30f};
    void add(const glm::vec3& point)
    {
        if (!std::isfinite(glm::dot(point,point))) return;
        lo=glm::min(lo,point);
        hi=glm::max(hi,point);
    }
    bool valid() const { return hi.x>lo.x && hi.y>lo.y; }
    slyforge::WaterArea area() const
    {
        glm::vec3 center=(hi+lo)*.5f;
        center.z=hi.z;
        return {center,glm::clamp(glm::vec2(hi-lo)*.5f,glm::vec2(25.f),glm::vec2(100000.f))};
    }
};

bool JoinWaterAreas(slyforge::WaterArea& a, const slyforge::WaterArea& b)
{
    if (std::abs(a.center.z-b.center.z)>1.f) return false;
    const auto a0=glm::vec2(a.center)-a.halfSize, a1=glm::vec2(a.center)+a.halfSize;
    const auto b0=glm::vec2(b.center)-b.halfSize, b1=glm::vec2(b.center)+b.halfSize;
    const auto overlap=glm::min(a1,b1)-glm::max(a0,b0);
    if (overlap.x<-.01f || overlap.y<-.01f) return false;
    const auto lo=glm::min(a0,b0), hi=glm::max(a1,b1), extent=hi-lo;
    // Merge only if the resulting rectangle adds no appreciable dry land.
    const float covered=4.f*(a.halfSize.x*a.halfSize.y+b.halfSize.x*b.halfSize.y)
        - std::max(0.f,overlap.x)*std::max(0.f,overlap.y);
    if (extent.x*extent.y>covered*1.001f || extent.x>200000.f || extent.y>200000.f) return false;
    a.center=glm::vec3((lo+hi)*.5f,a.center.z);
    a.halfSize=extent*.5f;
    return true;
}
}

bool CEditor::SetWaterAnchor(ALO* water, bool all)
{
    auto& e=m_atmosphere;
    if (!water)
    {
        if (all) { Status(T("No level-owned water surfaces are available.")); return false; }
        auto aim=m_cam.pos + DirPlace()*1400.f;
        glm::vec3 hit;
        if (m_top.active)
        {
            const auto& view=m_forgeLayout.viewport;
            if (!AimPlacement((view.min.x+view.max.x)*.5f,(view.min.y+view.max.y)*.5f,hit))
            {
                Status(EnvText("Verschuif de kaart tot er grond in het midden ligt.",
                               "Pan the map until the centre is over terrain."));
                return false;
            }
            e.waterCenter=hit+glm::vec3(0,0,10);
        }
        else e.waterCenter=FSnapDown(aim,hit) ? hit+glm::vec3(0,0,10) : aim;
        e.waterHalfSize=glm::vec2(1000.f);
        e.waterOid=0;
        e.waterGroup=-1;
        e.waterAreas.clear();
        e.water=true;
        return true;
    }

    std::string message;
    const bool ok=CollectWaterAnchor(water,all,m_waterSurfaces,m_apalo,m_scene,
        glm::vec2(glm::mat3(MatWorld(water))*WaterFlow(water)),e,&message);
    if (!message.empty()) Status(message);
    return ok;
}

namespace {
// Shared by the interactive tool and the read-only Studio bounds query.
// Results are committed only after all checks, including the area limit.
bool CollectWaterAnchor(ALO* water, bool all, const std::vector<ALO*>& surfaces,
    const std::vector<ALO*>& placements, const SCENE& scene, glm::vec2 flow,
    slyforge::Atmosphere& e, std::string* message)
{
    if (!water) return false;
    std::vector<slyforge::WaterArea> areas;
    auto collect=[&](ALO* item)
    {
        if (!item) return false;
        WaterBounds combined;
        for (const auto& entry : item->asoe)
        {
            WaterBounds bounds;
            const glm::mat4 mat=entry.pxf ? entry.pxf->matWorld : glm::mat4(1.f);
            for (const auto& p : entry.geomLocal.apos)
                bounds.add(glm::vec3(mat*glm::vec4(p,1.f)));
            if (!bounds.valid()) continue;
            if (all) areas.push_back(bounds.area());
            combined.add(bounds.lo);
            combined.add(bounds.hi);
        }
        // Visual-only objects use transformed vertices instead of oversized bounding spheres.
        if (!combined.valid())
        {
            for (size_t k=0;k<std::min(placements.size(),scene.aglobset.size());++k)
            {
                if (placements[k]!=item) continue;
                const auto& placed=scene.aglobset[k];
                if (!placed.pglobset) continue;
                const auto& globs=placed.pglobset->aglob;
                for (size_t j=0;j<std::min(globs.size(),placed.amatGlob.size());++j)
                    for (const auto& v : globs[j].avtx)
                        combined.add(glm::vec3(placed.amatGlob[j]*glm::vec4(v.pos,1.f)));
            }
            if (!combined.valid()) return false;
            areas.push_back(combined.area());
        }
        else if (!all) areas.push_back(combined.area());
        return true;
    };
    int skipped=0;
    if (all) { for (ALO* item : surfaces) if (!collect(item)) ++skipped; }
    else if (!collect(water)) ++skipped;
    if (areas.empty())
    {
        if (message) *message=EnvText("Geen watergeometrie gevonden. Gebruik Nieuw vlak.","No water geometry found. Use New patch.");
        return false;
    }
    if (areas.size()>slyforge::MaxWaterAreas)
    {
        bool joined=true;
        while (joined && areas.size()>slyforge::MaxWaterAreas)
        {
            joined=false;
            for (size_t i=0;i<areas.size() && areas.size()>slyforge::MaxWaterAreas;++i)
                for (size_t j=i+1;j<areas.size() && areas.size()>slyforge::MaxWaterAreas;)
                {
                    if (JoinWaterAreas(areas[i],areas[j])) { areas.erase(areas.begin()+j); joined=true; }
                    else ++j;
                }
        }
        if (areas.size()>slyforge::MaxWaterAreas)
        {
            if (message) *message=Fmt(EnvText("%zu aparte vlakken, maximaal %u. Kies één oppervlak.",
                                "%zu separate patches exceed the limit of %u. Choose one surface."),
                       areas.size(),slyforge::MaxWaterAreas);
            return false;
        }
    }
    e.waterCenter=areas.front().center;
    e.waterHalfSize=areas.front().halfSize;
    e.waterOid=water->oid;
    e.waterGroup=water->ichannel;
    e.waterAreas.clear();
    if (all) e.waterAreas=std::move(areas);
    e.water=true;
    e.waterFlow=glm::clamp(flow,glm::vec2(-5000.f),glm::vec2(5000.f));
    if (message) *message=Fmt(EnvText("Watervlakken geselecteerd: %zu. Zonder geometrie: %d.","Water patches selected: %zu. Missing geometry: %d."),
               all ? e.waterAreas.size() : size_t(1),skipped);
    return true;
}
}
void CEditor::DrawEnvironment(int section, ALO* water)
{
    auto tr = EnvText;
    auto& e=m_atmosphere;
    ImGui::PushID(section);
    if (ImGui::Button(tr("Toepassen","Apply"))) SaveAtmosphere();
    ImGui::SameLine();
    if (ImGui::Button(tr("Herstel","Revert"))) e=m_savedAtmosphere;
    ImGui::SameLine();
    if (ImGui::Button(tr("Origineel","Original"))) e={};
    EdTip(tr("Herstel de originele omgeving van dit level.","Restore the original environment of this level."));
    ImGui::TextWrapped("%s",tr("Loslaten past de wijziging toe. Ctrl+S bewaart het project.",
                                "Release to apply. Ctrl+S saves the project."));
    ImGui::Separator();
    if (section==14)
    {
        if (water && ImGui::Button(tr("Op dit water","Use this surface")) && SetWaterAnchor(water)) SelectOnly(water);
        const char* newPatch=tr("Nieuw vlak","New patch");
        if (water && ImGui::GetContentRegionAvail().x>ImGui::GetItemRectSize().x+ImGui::CalcTextSize(newPatch).x+
            ImGui::GetStyle().FramePadding.x*2+ImGui::GetStyle().ItemSpacing.x) ImGui::SameLine();
        if (ImGui::Button(newPatch)) SetWaterAnchor(nullptr);
        if (ImGui::Checkbox(tr("Watereffect","Water effect"),&e.water) && e.water && water &&
            e.waterOid==0 && e.waterCenter==glm::vec3(0.f) && e.waterHalfSize==glm::vec2(2400.f))
        {
            if (!SetWaterAnchor(water,AllWaterSelected())) e.water=false;
        }
        if (e.water)
        {
            if (!e.waterAreas.empty()) ImGui::TextWrapped(tr("Geselecteerde watervlakken (%zu)","Selected water patches (%zu)"),e.waterAreas.size());
            else if (e.waterOid) ImGui::Text("%s #%d", tr("Watervlak","Surface"),e.waterOid);
            else ImGui::TextUnformatted(tr("Vrij watervlak","Standalone water patch"));
            if (ImGui::CollapsingHeader(tr("Kleur, golven en reflectie","Colour, waves and reflection")))
            {
                EnvColor(tr("Waterkleur","Water tint"),e.waterColor);
                EnvSlider(tr("Dekking","Opacity"),e.waterOpacity,0,1);
                EnvSlider(tr("Golfhoogte","Wave height"),e.waveHeight,0,250,"%.1f cm");
                EnvSlider(tr("Golflengte","Wavelength"),e.waveLength,30,5000,"%.0f cm");
                EnvSlider(tr("Golfsnelheid","Wave speed"),e.waveSpeed,-5,5);
                EnvSlider(tr("Schuim","Foam"),e.foam,0,1);
                EnvSlider(tr("Reflectie","Reflection"),e.waterReflection,0,1);
            }
            if (ImGui::TreeNode(e.waterAreas.empty() ? tr("Plaats en afmetingen","Placement and dimensions")
                                                       : tr("Visuele stroming","Visual flow")))
            {
                if (e.waterAreas.empty())
                {
                    ImGui::TextUnformatted("X / Y / Z  (cm)");
                    ImGui::SetNextItemWidth(-FLT_MIN);
                    ImGui::DragFloat3("##center",&e.waterCenter.x,5,-500000,500000,"%.1f",ImGuiSliderFlags_AlwaysClamp);
                    ImGui::TextUnformatted(tr("Breedte en lengte (cm)","Width and length (cm)"));
                    glm::vec2 full=e.waterHalfSize*2.f;
                    ImGui::SetNextItemWidth(-FLT_MIN);
                    if (ImGui::DragFloat2("##size",&full.x,10,50,200000,"%.0f",ImGuiSliderFlags_AlwaysClamp)) e.waterHalfSize=full*.5f;
                }
                ImGui::TextUnformatted(tr("Visuele stroming X / Y (cm/s)","Visual flow X / Y (cm/s)"));
                ImGui::SetNextItemWidth(-FLT_MIN);
                ImGui::DragFloat2("##flow",&e.waterFlow.x,1,-5000,5000,"%.1f",ImGuiSliderFlags_AlwaysClamp);
                ImGui::TreePop();
            }
        }
    }
    else if (section==16)
    {
        if (ImGui::Button(tr("Avond","Dusk"))) {
            e.sky=true; e.skyMix=1; e.zenith={.11f,.12f,.29f};e.horizon={.89f,.45f,.34f}; e.clouds=true; e.moon=false;
        }
        ImGui::SameLine();
        if (ImGui::Button(tr("Maanlicht","Moonlight"))) {
            e.sky=true; e.skyMix=1; e.zenith={.035f,.055f,.16f};e.horizon={.13f,.26f,.42f};
            e.clouds=true;e.cloudCover=.38f;e.moon=true;e.moonLight=.48f;
            e.moonYaw=std::remainder(m_cam.yaw,360.f);e.moonElevation=20;
        }
        ImGui::SetNextItemWidth(-FLT_MIN);
        if (ImGui::BeginCombo("##other",tr("Lucht van ander level…","Sky from another level…")))
        {
            int found=0;
            for (const auto& level : m_inst.worlds)
            {
                if (level.record==m_eo.record) continue;
                slyforge::Atmosphere saved;
                if (!slyforge::atmosphere_file::load(EnvPath(m_proj.dir,level.record),level.record,saved) ||
                    (!saved.sky && !saved.clouds && !saved.moon)) continue;
                ++found;
                if (ImGui::Selectable(level.code.c_str())) {
                    auto sky=e;
                    e=saved;
                    // Copy only sky, clouds and moon, retaining water and local fog.
                    e.water=sky.water; e.waterOid=sky.waterOid;e.waterGroup=sky.waterGroup;e.waterColor=sky.waterColor;
                    e.waterAreas=sky.waterAreas;
                    e.waterCenter=sky.waterCenter;e.waterHalfSize=sky.waterHalfSize;e.waterFlow=sky.waterFlow;
                    e.waterOpacity=sky.waterOpacity;e.waveHeight=sky.waveHeight;e.waveLength=sky.waveLength;
                    e.waveSpeed=sky.waveSpeed;e.foam=sky.foam;e.waterReflection=sky.waterReflection;
                    e.fog=sky.fog;e.fogColor=sky.fogColor;e.fogNear=sky.fogNear;e.fogFar=sky.fogFar;
                    e.fogBase=sky.fogBase;e.fogHeight=sky.fogHeight;e.fogDensity=sky.fogDensity;
                    e.fogNoise=sky.fogNoise;e.fogOpacity=sky.fogOpacity;
                }
            }
            if (!found) ImGui::TextWrapped("%s",tr("Pas eerst een lucht toe in een ander projectlevel.","Apply a sky to another level of this project first."));
            ImGui::EndCombo();
        }
        ImGui::Checkbox(tr("Lucht","Sky"),&e.sky);
        if (e.sky) {
            EnvColor("Horizon",e.horizon);
            EnvColor(tr("Hoogste punt","Zenith"),e.zenith);
            EnvSlider(tr("Mengen met originele lucht","Blend with original sky"),e.skyMix,0,1);
        }
        ImGui::Separator();
        ImGui::Checkbox(tr("Volumetrische wolken","Volumetric clouds"),&e.clouds);
        if (e.clouds) {
            EnvSlider(tr("Bewolking","Coverage"),e.cloudCover,0,1);
            EnvSlider(tr("Wolkendichtheid","Cloud density"),e.cloudDensity,0,1);
            EnvSlider(tr("Windsnelheid","Wind speed"),e.cloudSpeed,-8,8);
            EnvSlider(tr("Wolkenhoogte","Altitude"),e.cloudHeight,500,100000,"%.0f cm");
        }
        ImGui::Separator();
        ImGui::Checkbox(tr("Maan en maanlicht","Moon and moonlight"),&e.moon);
        if (e.moon) {
            EnvColor(tr("Lichtkleur","Light colour"),e.moonColor);
            EnvSlider(tr("Lichtsterkte","Light intensity"),e.moonLight,0,2);
            EnvSlider(tr("Richting","Azimuth"),e.moonYaw,-180,180,"%.1f deg");
            EnvSlider(tr("Elevatie","Elevation"),e.moonElevation,-5,90,"%.1f deg");
            EnvSlider(tr("Schijnbare diameter","Angular diameter"),e.moonSize,.25f,20,"%.1f deg");
        }
    }
    else
    {
        ImGui::Checkbox(tr("Volumetrische mist","Volumetric fog"),&e.fog);
        ImGui::TextWrapped("%s",tr("Dichtheid bepaalt hoe snel de mist opbouwt. Dekking begrenst hoe ondoorzichtig hij kan worden.",
            "Density controls how fast the mist builds. Opacity caps how much of the scene it can hide."));
        if (e.fog) {
            EnvColor(tr("Mistkleur","Fog colour"),e.fogColor);
            EnvSlider(tr("Dichtheid","Density"),e.fogDensity,0,2);
            EnvSlider(tr("Maximale dekking","Maximum opacity"),e.fogOpacity,0,1);
            EnvSlider(tr("Begin","Start"),e.fogNear,0,99000,"%.0f cm");
            e.fogFar=std::max(e.fogFar,e.fogNear+1);
            EnvSlider(tr("Einde","End"),e.fogFar,e.fogNear+1,150000,"%.0f cm");
            EnvSlider(tr("Basis","Base height"),e.fogBase,-500000,500000,"%.0f cm");
            EnvSlider(tr("Laagdikte","Layer depth"),e.fogHeight,10,100000,"%.0f cm");
            EnvSlider(tr("Variatie","Variation"),e.fogNoise,0,1);
        }
    }
    ImGui::Separator();
    ImGui::PopID();
}
}
