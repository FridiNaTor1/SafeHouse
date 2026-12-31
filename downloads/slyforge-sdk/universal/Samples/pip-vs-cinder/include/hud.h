#pragma once
#include "duel.h"

namespace duel {
constexpr unsigned night = 0x10182cf5, slate = 0x394765ff, mint = 0x5ef3d4ff;
constexpr unsigned ember = 0xff9260ff, gold = 0xffdc70ff, warning = 0xff6758ff;
constexpr unsigned paper = 0xf6f8ffff, quiet = 0xb9c8e8ff;

inline void draw(ui::Canvas& c, const Bout& b, bool active, bool nl, bool failed, bool busy, bool watching) {
    c.reset(active);
    if (!active) {
        // The native Test World inventory prompt stays visible before modal capture.
        c.rect(144, 117, 352, 65, night);
        c.rect(144, 117, 4, 65, mint);
        c.label(160, 126, 158, 16, "PIP  vs  CINDER", paper);
        if (failed) {
            c.label(160, 154, 318, 13, nl ? "Heropen de Testwereld" : "Reopen Test World", warning);
        } else {
            c.label(327, 128, 154, 13, busy ? (nl ? "Camera bezet" : "Camera busy")
                                           : (nl ? "Pip  /  3 rondes" : "Pip  /  3 rounds"), busy ? gold : quiet);
            c.label(160, 154, 40, 13, nl ? "Houd" : "Hold");
            c.button(202, 151, ui::LeftStick);
            c.label(244, 154, 78, 13, nl ? "vast. Tik" : "and tap");
            c.button(325, 151, ui::Previous);
            c.label(367, 154, 116, 13, busy ? (nl ? "om te herhalen" : "to retry")
                                               : (nl ? "om te starten" : "to start"), mint);
        }
        return;
    }
    const char* round = b.round == 0 ? (nl ? "RONDE 1/3" : "ROUND 1/3") :
                        b.round == 1 ? (nl ? "RONDE 2/3" : "ROUND 2/3") : (nl ? "RONDE 3/3" : "ROUND 3/3");
    // Keep the native portrait clear on both sides of the 4:3 canvas.
    c.rect(170, 18, 300, 44, night);
    c.label(182, 24, 88, 14, watching ? "PIP / AI" : (nl ? "PIP / JIJ" : "PIP / YOU"), mint);
    c.label(278, 25, 94, 13, round, paper);
    c.label(388, 24, 70, 14, "CINDER", ember);
    c.rect(182, 45, 114, 8, slate);
    c.rect(344, 45, 114, 8, slate);
    c.bar(182, 45, 114, 8, int(b.hp[Pip]), b.stun ? warning : mint);
    c.bar(344, 45, 114, 8, int(b.hp[Cinder]), ember);

    // Every cue has words as well as color. The bar under the cue fills to impact.
    const char* cue = nl ? "Maak je klaar" : "Get ready";
    unsigned ink = paper;
    int meter = 0;
    switch (b.beat) {
    case Beat::Win: cue = nl ? "Gewonnen!   /   3 van 3" : "Victory!   /   3 of 3"; ink = mint; break;
    case Beat::Loss: cue = nl ? "Cinder wint" : "Cinder wins"; ink = ember; break;
    case Beat::RoundWon: cue = nl ? "Ronde gewonnen" : "Round clear"; ink = mint; break;
    case Beat::Approach:
        cue = watching ? (nl ? "Cinder nadert" : "Cinder closes in") :
                         (nl ? "Wacht op de aanval" : "Watch Cinder"); break;
    case Beat::Tell:
        meter = int(100 * b.progress());
        if (b.timer <= .34f) {
            cue = b.evade ? (nl ? "Ontwijken" : "Dodging") :
                  watching ? (nl ? "Aanval!" : "Attack!") : (nl ? "ONTWIJK NU" : "DODGE NOW");
            ink = b.evade ? mint : warning;
        } else {
            cue = b.sweep() ? (nl ? "Draai   /   wacht" : "Spin   /   wait") :
                              (nl ? "Stoot   /   wacht" : "Ram   /   wait");
            ink = gold;
        }
        break;
    case Beat::Swing:
    case Beat::Open:
        if (b.stun) { cue = nl ? "Geraakt" : "Hit taken"; ink = warning; }
        else if (b.evade > .17f) { cue = nl ? "Ontwijken" : "Dodging"; ink = mint; }
        else if (!b.close()) { cue = watching ? (nl ? "Afstand" : "Out of reach") :
                                                (nl ? "Ga naar rechts" : "Move right"); ink = gold; }
        else { cue = watching ? "Opening!" : (nl ? "SLA NU" : "STRIKE NOW"); ink = mint; }
        meter = b.beat == Beat::Open ? int(100 * (1 - b.progress())) : 100;
        break;
    case Beat::Stagger: cue = nl ? "Treffer!" : "Counter hit!"; ink = mint; break;
    default: break;
    }
    if (b.recoil && !b.done() && b.beat != Beat::Tell) {
        cue = b.close() ? (nl ? "Geblokkeerd" : "Guarded") : (nl ? "Te ver" : "Out of reach");
        ink = gold;
    }
    c.rect(194, 68, 252, 37, night);
    c.rect(194, 68, 4, 37, ink);
    c.label(210, 75, 228, 16, cue, ink);
    if (meter > 0) c.bar(198, 101, 248, 4, meter, ink);

    c.rect(73, 365, 494, 60, night);
    if (b.beat == Beat::Win || b.beat == Beat::Loss) {
        c.label(87, 375, 458, 13, nl ? "Na 5 seconden terug naar je personage" :
                                        "Back to your character after 5 seconds", paper);
    } else if (watching) {
        c.label(87, 375, 458, 13, nl ? "Je kijkt naar Pip tegen Cinder" : "Watching Pip fight Cinder", mint);
    } else {
        c.label(87, 375, 124, 13, nl ? "Links / rechts" : "Left / right", paper);
        c.button(217, 371, ui::Confirm);
        c.label(259, 375, 89, 13, nl ? "Slaan" : "Strike", mint);
        c.button(359, 371, ui::Next);
        c.label(401, 375, 82, 13, nl ? "Ontwijk" : "Dodge", b.recharge ? quiet : gold);
        c.rect(489, 378, 61, 6, slate);
        c.bar(489, 378, 61, 6, int(100 * (1 - b.recharge / evadeCooldown)), gold);
    }
    c.button(81, 397, ui::Previous);
    c.label(122, 400, 81, 13, nl ? "Opnieuw" : "Restart", quiet);
    if (!b.done())
        c.label(204, 400, 151, 12, watching ? (nl ? "Omhoog om te spelen" : "Hold Up to play")
                                          : (nl ? "Omhoog om te kijken" : "Hold Up to watch"), gold);
    c.button(359, 397, ui::Back);
    c.label(399, 400, 150, 13, nl ? "Verlaat arena" : "Leave arena", quiet);
}
} // namespace duel
