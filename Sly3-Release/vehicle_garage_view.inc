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

void DrawGarage(const FONTBRX& font)
{
    const auto* icons = PfontHudIcons();
    const auto& cards = s_menu.gallery;
    const size_t focus = s_menu.focus, begin = FirstInCategory(focus), end = EndOfCategory(focus);
    const auto& item = cards[focus];
    const auto& card = item.card.profile;
    const size_t count = end - begin;
    const bool groups = cards.size() > count;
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
