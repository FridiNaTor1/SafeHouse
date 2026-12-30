// HUD-only presentation. All guest responses have been checked and copied
// by the simulation. No WAMR calls, file reads or input sampling here.
namespace {
using RGBA = glm::vec4;
using XY = glm::vec2;

void GarageLabel(const FONTBRX& font, const std::string& text, float x, float y,
                 float height, float width, RGBA color, const FONTBRX* glyphs = nullptr)
{
    g_hud.DrawTextBox(font, glyphs, text, x - 320, (y - 224) * 1.1f, height,
        glyphs ? 1.f : Fit(font, text, height, width), 1, 0, 0, 1, 0, color,
        RGBA(1), RGBA(0), kDepth + 3000, false);
}

void GaragePoly(std::initializer_list<XY> points, RGBA color, float layer)
{
    std::array<XY, 18> tris;
    if (points.size() < 3 || points.size() > 8) return;
    unsigned n = 0;
    for (auto i = points.begin()+1; i+1 != points.end(); ++i) {
        tris[n++] = *points.begin();
        tris[n++] = *i;
        tris[n++] = *(i+1);
    }
    g_hud.FillScreenTris(tris.data(), n, color, (kDepth + layer) / 16777216.f);
}

void Stripe(float x, float y, float w, float h, float slant, RGBA color, float layer)
{
    GaragePoly({{x+slant,y}, {x+w+slant,y}, {x+w,y+h}, {x,y+h}}, color, layer);
}

void DrawGarageIcon(const slyforge::behavior::GarageResult& card, XY origin, float scale)
{
    if (!card.count) {
        // A neutral wheel badge for packages that predate the optional card.
        for (int i = 0; i < 3; ++i) {
            const float r = (31.f - i * 6) * scale, t = r * .42f;
            GaragePoly({origin + XY(-t,-r), origin + XY(t,-r), origin + XY(r,-t), origin + XY(r,t),
                        origin + XY(t,r), origin + XY(-t,r), origin + XY(-r,t), origin + XY(-r,-t)},
                        i == 1 ? RGBA(242,192,89,128) : RGBA(24,22,54,128), 500 + i*16);
        }
        for (int i = 0; i < 3; ++i) {
            const float angle = 2.0943951f * i;
            XY d(std::sin(angle), std::cos(angle)), side(-d.y, d.x);
            GaragePoly({origin-side*(4*scale),origin+side*(4*scale),origin+(21.f*d+side*2.f)*scale,
                       origin+(21.f*d-side*2.f)*scale}, RGBA(242,192,89,128), 580);
        }
        return;
    }
    for (unsigned i = 0; i < card.count; ++i) {
        const auto& layer = card.layers[i];
        const auto point = [&](unsigned j) {
            const auto v = layer.corners[j];
            return origin + XY(v.x, v.y) * scale;
        };
        std::array<XY, 15> tris;
        int n = 0;
        for (unsigned j = 1; j+1 < layer.count; ++j) {
            tris[n++] = point(0);
            tris[n++] = point(j);
            tris[n++] = point(j+1);
        }
        const unsigned c = layer.rgba;
        g_hud.FillScreenTris(tris.data(), n, RGBA(c >> 24, (c >> 16) & 255, (c >> 8) & 255,
            ((c & 255) + 1) >> 1), (kDepth + 500 + i*16) / 16777216.f);
    }
}

void GarageButton(const FONTBRX& font, const FONTBRX* icons, char button, float x, float y, float width)
{
    if (icons && PromptFamily() != cane::input::Family::Keyboard &&
        (g_pcinput.fAlwaysOriginalPs || PromptGlyphFor(button).kind != PROMPTGLYPH::Original)) {
        GarageLabel(font, std::string("&2")+button+"&.", x,y-1,19,width,RGBA(255,255,255,0),icons);
        return;
    }
    // A key can be a mouse button or "Right Shift". Size the keycap
    // independently so that it cannot eat into the category or action text.
    std::string key = PromptLabelFor(button);
    if (key.empty() || key == "Unbound") key = StrPort(PTX_KeyUnbound);
    else {
        // Keep the side of modifier bindings legible on a compact category key.
        if (key.rfind("Left ",0) == 0) key.replace(0,5,"L ");
        else if (key.rfind("Right ",0) == 0) key.replace(0,6,"R ");
        key = StrToGameText(key);
    }
    const float w = std::clamp(10.f + 7.f*float(key.size()), 26.f, width);
    Stripe(x-w*.5f-1, y+1, w,16,2,RGBA(215,218,248,128),1200);
    Stripe(x-w*.5f, y+2, w-2,14,2,RGBA(33,26,68,128),1220);
    // HUD glyphs and solid quads use different vertical scales about the centre.
    const float top = y + 3.f - (y - 224.f) * .022f;
    GarageLabel(font,key,x,top,11,w-5,RGBA(251,250,255,0));
}

void DrawArenaBadge(const FONTBRX& font)
{
    const RGBA ink(14,13,35,128), gold(255,209,75,128), ivory(255,251,218,128);
    for (int face : {1, -1}) {
        const float side = float(face), x = 319.f - 67.f * side;
        const RGBA shell = face > 0 ? RGBA(31,222,219,128) : RGBA(255,111,35,128);
        const RGBA rim = face > 0 ? RGBA(152,255,243,128) : gold;
        const RGBA shade = face > 0 ? RGBA(14,87,134,128) : RGBA(165,43,47,128);
        // Keep both windings identical when the heads tilt toward each other.
        const auto p = [=](float u, float v) {
            return XY(x + u - side * .11f * (v-177), v + side * .11f * u);
        };
        const float outer = x - 39.f * side;
        Stripe(outer-10,168,20,4,4*side,rim,120);
        GaragePoly({p(-10,202),p(10,202),p(0,221)},shell,140);
        GaragePoly({p(-5,202),p(5,202),p(0,216)},ivory,160);

        // Aerial and crown distinguish the two silhouettes even without colour.
        if (face > 0) {
            GaragePoly({p(-2,144),p(2,144),p(2,155),p(-2,155)},rim,190);
            GaragePoly({p(-5,138),p(5,138),p(5,146),p(-5,146)},rim,200);
        } else {
            for (float u : {-15.f, 0.f, 15.f}) {
                const float y = u == 0 ? 136.f : 142.f;
                GaragePoly({p(u-4,y),p(u+4,y),p(u+5,156),p(u-5,156)},rim,200);
            }
        }
        GaragePoly({p(-27,181),p(27,181),p(22,199),p(12,206),p(-12,206),p(-22,199)},shade,240);
        GaragePoly({p(-24,187),p(24,187),p(19,196),p(-19,196)},shell,260);
        for (float u : {-30.f, 30.f}) {
            GaragePoly({p(u-8,181),p(u-5,177),p(u+6,177),p(u+8,193),p(u-6,193)},shell,300);
            GaragePoly({p(u-8,183),p(u+7,183),p(u+7,187),p(u-8,187)},rim,320);
        }
        GaragePoly({p(-30,163),p(-21,151),p(21,151),p(30,163),p(28,186),
                    p(19,190),p(-19,190),p(-28,186)},ink,370);
        GaragePoly({p(-28,163),p(-20,152),p(20,152),p(28,163),p(26,184),
                    p(18,187),p(-18,187),p(-26,184)},shell,390);
        GaragePoly({p(-26,161),p(-20,152),p(20,152),p(24,157)},rim,420);
        const float a = 4.f * side;
        GaragePoly({p(a-21,169),p(a-16,164),p(a+17,164),p(a+21,168),
                    p(a+20,181),p(a-15,182),p(a-21,179)},ink,450);
        for (float u : {a-8, a+8})
            GaragePoly({p(u-3,168),p(u+3,168),p(u+3,178),p(u-3,178)},ivory,470);
    }

    GaragePoly({{323,136},{335,136},{312,177},{304,177}},gold,600);
    GaragePoly({{321,187},{331,187},{304,221}},gold,610);
    GaragePoly({{289,180},{303,158},{338,158},{349,180},{335,202},{300,202}},gold,700);
    GaragePoly({{292,180},{304,161},{336,161},{346,180},{334,199},{302,199}},ink,720);
    GarageLabel(font,"VS",319,168,24,43,RGBA(255,250,220,0));
}

void DrawArenaTab(const FONTBRX& font)
{
    if (s_menu.arenaIndex >= s_menu.arenas.size()) return;
    const auto* icons = PfontHudIcons();
    const auto& card = s_menu.arenas[s_menu.arenaIndex];
    const bool nl = LangText() == LANG_Dutch;
    const RGBA ink(14,13,35,128), gold(255,208,83,128), white(245,242,255,0), muted(196,189,233,0);
    const RGBA cyan(76,231,228,128);
    GaragePoly({{146,91},{508,91},{508,335},{488,354},{137,354},{137,106}}, RGBA(4,4,19,78),0);
    GaragePoly({{142,84},{502,84},{502,331},{484,347},{131,347},{131,98}},ink,20);
    GaragePoly({{146,89},{497,89},{497,127},{136,127},{136,101}},RGBA(47,45,95,128),40);
    Stripe(136,127,361,3,0,cyan,48);
    Stripe(141,87,111,3,3,gold,54);
    for (int i=0; i<3; ++i) Stripe(149+8*i,96,5,20,4.6f,i ? gold : cyan,64);
    GarageLabel(font,"Arena",247,94,23,134,white);
    if (!s_menu.arenaOnly) {
        Stripe(326,92,161,29,6,RGBA(31,22,65,128),65);
        GarageButton(font,icons,'L',350,97,36);
        GarageLabel(font,"Garage",409,98,17,77,RGBA(255,221,131,0));
        GarageButton(font,icons,'R',468,97,36);
    } else GarageLabel(font,nl ? "Hier oproepen" : "Spawn here",407,98,16,155,muted);
    DrawArenaBadge(font);
    if (s_menu.arenas.size() > 1) {
        for (float d : {-1.f,1.f}) {
            const float x = 319.f + d*156.f;
            GaragePoly({{x,180},{x-11*d,169},{x-11*d,191}},gold,940);
        }
    }
    GarageLabel(font,StrToGameText(card.title),319,231,20,307,white);
    for (unsigned i=0; i<2; ++i) {
        const float y = 257.f + 27*i;
        const bool selected = s_menu.arenaRow == i;
        Stripe(156,y,318,24,5,selected ? RGBA(65,62,132,128) : RGBA(37,30,68,128),1000);
        if (selected) {
            Stripe(156,y,5,24,5,gold,1010);
            GaragePoly({{170,y+6},{178,y+12},{170,y+18}},gold,1020);
        }
        const char* text = i ? (nl ? "Gevecht bekijken" : "Watch fight") :
                               (nl ? "Zelf spelen" : "Play here");
        GarageLabel(font,text,319,y+4,16,268,selected ? white : muted);
    }
    Rect(147,314,487,315,RGBA(66,54,102,128),1050);
    GarageButton(font,icons,'X',208,320,44);
    GarageLabel(font,StrPort(PTX_VehicleChoose),269,322,14,73,white);
    GarageButton(font,icons,'O',347,320,44);
    GarageLabel(font,StrPort(PTX_VehicleBack),408,322,14,73,white);
}

void DrawGarage(const FONTBRX& font)
{
    if (s_menu.arenaTab) { DrawArenaTab(font); return; }
    const auto* icons = PfontHudIcons();
    const auto& cards = s_menu.gallery;
    const size_t focus = s_menu.focus, begin = FirstInCategory(focus), end = EndOfCategory(focus);
    const auto& item = cards[focus];
    const auto& card = item.card.profile;
    const size_t count = end - begin;
    const bool arenaNext = !s_menu.arenas.empty() && end == cards.size();
    const bool groups = cards.size() > count || !s_menu.arenas.empty();
    const bool redirect = AnotherIsParked();
    const auto title = layout.title.empty() ? StrPort(PTX_Vehicles) : layout.title;
    const auto category = card.count ? StrToGameText(card.category) : StrPort(PTX_Vehicles);
    const auto tint = card.count ? card.accent : 0xffc64aff;
    const RGBA ink(14,13,35,128), gold(255,208,83,128), white(245,242,255,0), muted(196,189,233,0);
    const RGBA paint(tint>>24,(tint>>16)&255,(tint>>8)&255,128);
    const auto stroke = [&](float x, float y, float height, float weight, RGBA color, float layer) {
        Stripe(x,y,weight,height,.23f*height,color,layer);
    };

    // Cut corners leave a little of the playfield visible behind the menu.
    const float top = 84, bottom = 347;
    GaragePoly({{146,top+7},{508,top+7},{508,bottom-12},{488,bottom+7},{137,bottom+7},{137,top+22}},
               RGBA(4,4,19,78), 0);
    GaragePoly({{142,top},{502,top},{502,bottom-16},{484,bottom},{131,bottom},{131,top+14}},
               ink, 20);
    GaragePoly({{146,top+5},{497,top+5},{497,top+43},{136,top+43},{136,top+17}},
               RGBA(66,48,119,128), 40);
    Stripe(136,top+43,361,3,0,gold,48);
    Stripe(141,top+3,111,3,3,paint,54);
    for (int i=0; i<3; ++i) stroke(149+8*i,96,20,5, i == 0 ? RGBA(245,242,255,128) : gold,64);
    GarageLabel(font,title,247,94,23,134,white);
    Stripe(326,92,161,29,6,RGBA(31,22,65,128),65);
    if (groups) {
        GarageButton(font,icons,'L',350,97,36);
        GarageButton(font,icons,'R',468,97,36);
    }
    GarageLabel(font,category,409,98,17,groups ? 77 : 136, RGBA(255,221,131,0));
    if (arenaNext) {
        Stripe(376,133,117,25,4,RGBA(28,78,99,128),1150);
        GarageLabel(font,"Arena",410,137,15,62,RGBA(144,249,241,0));
        GarageButton(font,icons,'R',468,136,35);
    }

    // Garage strip. For two vehicles show one neighbour, never a repeated
    // card implying an extra parked object. Keep the hero centred.
    const auto cell = [&](size_t i, float x, bool hero) {
        const float h = hero ? 81 : 61, w = hero ? 118 : 83;
        const float topY = 180-h*.5f, left = x-w*.5f;
        const RGBA edge = hero ? gold : RGBA(75,63,109,128);
        Stripe(left-5,topY,w,h,10,edge,110);
        Stripe(left-2,topY+3,w-6,h-6,10,hero ? RGBA(97,76,155,128) : RGBA(47,39,81,128),130);
        GaragePoly({{left+7,topY+3},{left+w+1,topY+3},{left+w-2,topY+h*.41f},{left+2,topY+h*.63f}},
                   hero ? RGBA(137,108,193,128) : RGBA(64,53,102,128),145);
        if (hero) {
            Stripe(x-49,207,96,6,5,RGBA(32,23,66,100),185);
            Stripe(x-48,216,94,3,3,paint,200);
        }
        DrawGarageIcon(cards[i].card.profile, {x,180}, hero ? 1.26f : .91f);
        if (cards[i].parked) {
            Stripe(x+w*.5f-19,topY-2,19,17,3,ink,910);
            GarageLabel(font,"P",x+w*.5f-8,topY,13,14,RGBA(109,248,200,0));
        }
    };
    if (count > 1) {
        if (count == 2) cell(focus == begin ? begin+1 : begin,focus == begin ? 386.f : 252.f,false);
        else {
            cell(focus == begin ? end-1 : focus-1,211,false);
            cell(focus+1 == end ? begin : focus+1,427,false);
        }
        for (float d : {-1.f,1.f}) {
            const float x = 319.f + d*165.f;
            GaragePoly({{x,180},{x-11*d,169},{x-11*d,191}},gold,940);
        }
        for (size_t i=begin; i<end; ++i) {
            const float x = 319 + (float(i-begin) - .5f*float(count-1))*11;
            Stripe(x-4,225,7,3,1,i==focus ? gold : RGBA(103,93,145,128),950);
        }
    }
    cell(focus,count == 2 ? (focus == begin ? 266.f : 372.f) : 319.f,true);
    GarageLabel(font, StrToGameText(s_menu.name),319,231,20,308,white);
    const auto action = [&](float y, const std::string& label, bool selected) {
        Stripe(156,y,318,24,5,selected ? RGBA(84,55,137,128) : RGBA(37,30,68,128),1000);
        if (selected) {
            Stripe(156,y,5,24,5,gold,1010);
            GaragePoly({{170,y+6},{178,y+12},{170,y+18}},gold,1020);
        }
        GarageLabel(font,label,319,y+4,16,268,selected ? white : muted);
    };
    if (redirect) {
        const auto parked = std::find_if(cards.begin(),cards.end(),[](const auto& c){ return c.parked; });
        if (parked != cards.end()) {
            GarageLabel(font, StrPort(PTX_VehicleReturnFirst),319,260,15,309,muted);
            action(284,StrToGameText(CardTitle(*parked)),true);
        }
    } else for (unsigned i = 0; i < RowCount(); ++i) {
        const auto fallback = layout.actions[i] == ModVehicleMenuChoice::Despawn ?
            PTX_VehicleRemove : s_menu.parked ? PTX_VehicleMove : PTX_VehicleSpawn;
        action((RowCount() == 1 ? 270.f : 257.f) + 27*i,
               layout.labels[i].empty() ? StrPort(fallback) : layout.labels[i],s_menu.selected == i);
    }
    Rect(147,314,487,315,RGBA(66,54,102,128),1050);
    GarageButton(font,icons,'X',208,320,44);
    GarageLabel(font,StrPort(PTX_VehicleChoose),269,322,14,73,white);
    GarageButton(font,icons,'O',347,320,44);
    GarageLabel(font,StrPort(PTX_VehicleBack),408,322,14,73,white);
}
} // namespace
