#pragma once
// The words of the trophy message in Sly 1, 2 and 3 (sly_trophies.h). tools/make-trophy-assets.py reads this file too:
// the message's fonts hold the letters used here and in the trophies' names. {} is the number.
#include <string>

namespace cane::trophies {

struct Words {
    const char* code;
    const char* one;        // over a trophy's name
    const char* fromSave;   // over the number, when a loaded save proves several at once
    const char* many;       // over the number, when many are earned together
    const char* number;
};
inline constexpr Words kWords[] = {
    {"en", "Trophy unlocked", "From this save", "Trophies unlocked", "{} trophies"},
    {"fr", "Trophée débloqué", "Grâce à cette sauvegarde", "Trophées débloqués", "{} trophées"},
    {"it", "Trofeo sbloccato", "Da questo salvataggio", "Trofei sbloccati", "{} trofei"},
    {"de", "Trophäe freigeschaltet", "Aus diesem Spielstand", "Trophäen freigeschaltet", "{} Trophäen"},
    {"es", "Trofeo desbloqueado", "De esta partida guardada", "Trofeos desbloqueados", "{} trofeos"},
    {"nl", "Trofee ontgrendeld", "Uit deze savegame", "Trofeeën ontgrendeld", "{} trofeeën"},
    {"pt", "Troféu desbloqueado", "Deste jogo guardado", "Troféus desbloqueados", "{} troféus"},
    {"da", "Trofæ låst op", "Fra dette gemte spil", "Trofæer låst op", "{} trofæer"},
    {"fi", "Palkinto avattu", "Tästä tallennuksesta", "Palkintoja avattu", "{} palkintoa"},
    {"nb", "Trofé låst opp", "Fra dette lagrede spillet", "Trofeer låst opp", "{} trofeer"},
    {"sv", "Trofé upplåst", "Från det här sparade spelet", "Troféer upplåsta", "{} troféer"},
    {"pl", "Trofeum odblokowane", "Z tego zapisu gry", "Odblokowane trofea", "Trofea: {}"},
    {"ru", "Получен приз", "Из этого сохранения", "Получены призы", "Призов: {}"},
    {"ja", "トロフィーを獲得しました", "このセーブデータから", "トロフィーを獲得しました", "トロフィー {}個"},
    {"ko", "트로피를 획득했습니다", "이 저장 데이터에서", "트로피를 획득했습니다", "트로피 {}개"},
};
inline const Words& WordsFor(const std::string& language) {
    const std::string base = language.substr(0, language.find('-'));
    for (const Words& w : kWords)
        if (base == w.code) return w;
    return kWords[0];
}

}  // namespace cane::trophies
