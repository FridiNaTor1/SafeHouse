// The trophy UI's texts in every language Bentley's Hackpack and Sly 4 have (the Hackpack's 16 string files: English,
// English (UK), French, Italian, German, Spanish (Latin America / Spain), Dutch, Portuguese (+ Brazil), Finnish,
// Swedish, Danish, Norwegian, Polish, Russian; Sly 4's US disc: English, French, Spanish, Portuguese), and Japanese and
// Korean for Sly 1, 2 and 3. The trophies' own names and details come from their set (trophies.cpp).
// tools/make-trophy-assets.py reads this file: the letters used here are in the Sly games' trophy fonts.
#include <cstring>
#include <string>

#include "trophy_ui_internal.h"

namespace ape::trophies::detail {
namespace {
// columns: en fr it de es nl pt da fi no sv pl ru ja ko
constexpr const char* kCodes[] = {"en", "fr", "it", "de", "es", "nl", "pt", "da", "fi", "no", "sv", "pl", "ru", "ja", "ko"};
constexpr int kLangs = int(sizeof kCodes / sizeof *kCodes);

const char* const kText[int(Txt::Count)][kLangs] = {
    /* Unlocked */ {"Trophy unlocked", "Trophée débloqué", "Trofeo sbloccato", "Trophäe freigeschaltet", "Trofeo desbloqueado", "Trofee ontgrendeld",
                    "Troféu desbloqueado", "Trofæ låst op", "Palkinto avattu", "Trofé låst opp", "Trofé upplåst", "Trofeum odblokowane", "Получен приз",
                 "トロフィーを獲得しました", "트로피를 획득했습니다"},
    /* Trophies */ {"Trophies", "Trophées", "Trofei", "Trophäen", "Trofeos", "Trofeeën", "Troféus", "Trofæer", "Palkinnot", "Trofeer", "Troféer", "Trofea",
                    "Призы",
                 "トロフィー", "트로피"},
    /* Hidden */ {"Hidden trophy", "Trophée caché", "Trofeo nascosto", "Versteckte Trophäe", "Trofeo oculto", "Verborgen trofee", "Troféu oculto",
                  "Skjult trofæ", "Piilotettu palkinto", "Skjult trofé", "Dold trofé", "Ukryte trofeum", "Скрытый приз",
                 "隠しトロフィー", "숨겨진 트로피"},
    /* Locked */ {"Locked", "Verrouillé", "Bloccato", "Gesperrt", "Bloqueado", "Vergrendeld", "Bloqueado", "Låst", "Lukittu", "Låst", "Låst", "Zablokowane",
                  "Не получен",
                 "未獲得", "미획득"},
    /* Bronze */ {"Bronze", "Bronze", "Bronzo", "Bronze", "Bronce", "Brons", "Bronze", "Bronze", "Pronssi", "Bronse", "Brons", "Brąz", "Бронза",
                 "ブロンズ", "브론즈"},
    /* Silver */ {"Silver", "Argent", "Argento", "Silber", "Plata", "Zilver", "Prata", "Sølv", "Hopea", "Sølv", "Silver", "Srebro", "Серебро",
                 "シルバー", "실버"},
    /* Gold */ {"Gold", "Or", "Oro", "Gold", "Oro", "Goud", "Ouro", "Guld", "Kulta", "Gull", "Guld", "Złoto", "Золото",
                 "ゴールド", "골드"},
    /* Platinum */ {"Platinum", "Platine", "Platino", "Platin", "Platino", "Platina", "Platina", "Platin", "Platina", "Platina", "Platina", "Platyna",
                    "Платина",
                 "プラチナ", "플래티넘"},
    /* Synced */ {"Synced with your ShadowNet account", "Synchronisé avec votre compte ShadowNet", "Sincronizzato con il tuo account ShadowNet",
                  "Mit deinem ShadowNet-Konto synchronisiert", "Sincronizado con tu cuenta de ShadowNet", "Gesynchroniseerd met je ShadowNet-account",
                  "Sincronizado com a sua conta ShadowNet", "Synkroniseret med din ShadowNet-konto", "Synkronoitu ShadowNet-tilisi kanssa",
                  "Synkronisert med ShadowNet-kontoen din", "Synkroniserat med ditt ShadowNet-konto", "Zsynchronizowano z kontem ShadowNet",
                  "Синхронизировано с аккаунтом ShadowNet",
                 "ShadowNetアカウントと同期済み", "ShadowNet 계정과 동기화됨"},
    /* Syncing */ {"Syncing with ShadowNet...", "Synchronisation avec ShadowNet...", "Sincronizzazione con ShadowNet...", "Synchronisiere mit ShadowNet...",
                   "Sincronizando con ShadowNet...", "Synchroniseren met ShadowNet...", "A sincronizar com o ShadowNet...", "Synkroniserer med ShadowNet...",
                   "Synkronoidaan ShadowNetin kanssa...", "Synkroniserer med ShadowNet...", "Synkroniserar med ShadowNet...",
                   "Synchronizacja z ShadowNet...", "Синхронизация с ShadowNet...",
                 "ShadowNetと同期中...", "ShadowNet과 동기화하는 중..."},
    /* Pending */ {"Saved on this device; syncs with ShadowNet when you are online",
                   "Enregistré sur cet appareil ; synchronisé avec ShadowNet dès que vous êtes en ligne",
                   "Salvato su questo dispositivo; si sincronizza con ShadowNet quando sei online",
                   "Auf diesem Gerät gespeichert; wird mit ShadowNet synchronisiert, sobald du online bist",
                   "Guardado en este dispositivo; se sincroniza con ShadowNet cuando estés en línea",
                   "Opgeslagen op dit apparaat; wordt gesynchroniseerd met ShadowNet zodra je online bent",
                   "Guardado neste dispositivo; sincroniza com o ShadowNet quando estiver online",
                   "Gemt på denne enhed; synkroniseres med ShadowNet, når du er online",
                   "Tallennettu tälle laitteelle; synkronoidaan ShadowNetiin, kun olet verkossa",
                   "Lagret på denne enheten; synkroniseres med ShadowNet når du er på nett",
                   "Sparat på den här enheten; synkroniseras med ShadowNet när du är online",
                   "Zapisano na tym urządzeniu; zsynchronizuje się z ShadowNet, gdy będziesz online",
                   "Сохранено на этом устройстве; синхронизируется с ShadowNet, когда вы будете в сети",
                 "この機器に保存済み。オンラインになるとShadowNetと同期します", "이 기기에 저장됨. 온라인이 되면 ShadowNet과 동기화됩니다"},
    /* SignedOut */ {"Saved on this device. Sign in to ShadowNet in the SafeHouse launcher to sync them across devices.",
                     "Enregistrés sur cet appareil. Connectez-vous à ShadowNet dans le lanceur SafeHouse pour les synchroniser entre vos appareils.",
                     "Salvati su questo dispositivo. Accedi a ShadowNet nel launcher SafeHouse per sincronizzarli tra i dispositivi.",
                     "Auf diesem Gerät gespeichert. Melde dich im SafeHouse-Launcher bei ShadowNet an, um sie geräteübergreifend zu synchronisieren.",
                     "Guardados en este dispositivo. Inicia sesión en ShadowNet en el lanzador de SafeHouse para sincronizarlos entre dispositivos.",
                     "Opgeslagen op dit apparaat. Meld je aan bij ShadowNet in de SafeHouse-launcher om ze tussen apparaten te synchroniseren.",
                     "Guardados neste dispositivo. Inicie sessão no ShadowNet no launcher SafeHouse para os sincronizar entre dispositivos.",
                     "Gemt på denne enhed. Log ind på ShadowNet i SafeHouse-starteren for at synkronisere dem mellem enheder.",
                     "Tallennettu tälle laitteelle. Kirjaudu ShadowNetiin SafeHouse-käynnistimessä synkronoidaksesi ne laitteiden välillä.",
                     "Lagret på denne enheten. Logg inn på ShadowNet i SafeHouse-startprogrammet for å synkronisere dem mellom enheter.",
                     "Sparade på den här enheten. Logga in på ShadowNet i SafeHouse-startprogrammet för att synkronisera dem mellan enheter.",
                     "Zapisano na tym urządzeniu. Zaloguj się do ShadowNet w programie uruchamiającym SafeHouse, aby synchronizować je między urządzeniami.",
                     "Сохранено на этом устройстве. Войдите в ShadowNet в лаунчере SafeHouse, чтобы синхронизировать их между устройствами.",
                 "この機器に保存済み。SafeHouseランチャーでShadowNetにサインインすると、ほかの機器と同期できます。", "이 기기에 저장됨. SafeHouse 런처에서 ShadowNet에 로그인하면 다른 기기와 동기화할 수 있습니다."},
    /* Local */ {"Saved on this device", "Enregistrés sur cet appareil", "Salvati su questo dispositivo", "Auf diesem Gerät gespeichert",
                 "Guardados en este dispositivo", "Opgeslagen op dit apparaat", "Guardados neste dispositivo", "Gemt på denne enhed",
                 "Tallennettu tälle laitteelle", "Lagret på denne enheten", "Sparade på den här enheten", "Zapisano na tym urządzeniu",
                 "Сохранено на этом устройстве",
                 "この機器に保存済み", "이 기기에 저장됨"},
    /* Failed */ {"Could not sync with ShadowNet (kept on this device; tried again later)",
                  "Synchronisation avec ShadowNet impossible (conservés sur cet appareil ; nouvel essai plus tard)",
                  "Impossibile sincronizzare con ShadowNet (conservati su questo dispositivo; nuovo tentativo più tardi)",
                  "Synchronisierung mit ShadowNet fehlgeschlagen (auf diesem Gerät behalten; später erneut versucht)",
                  "No se pudo sincronizar con ShadowNet (se conservan en este dispositivo; se reintentará más tarde)",
                  "Synchroniseren met ShadowNet mislukt (bewaard op dit apparaat; later opnieuw geprobeerd)",
                  "Não foi possível sincronizar com o ShadowNet (mantidos neste dispositivo; nova tentativa mais tarde)",
                  "Kunne ikke synkronisere med ShadowNet (beholdt på denne enhed; prøves igen senere)",
                  "Synkronointi ShadowNetiin epäonnistui (säilytetään tällä laitteella; yritetään myöhemmin uudelleen)",
                  "Kunne ikke synkronisere med ShadowNet (beholdt på denne enheten; prøves igjen senere)",
                  "Det gick inte att synkronisera med ShadowNet (sparas på den här enheten; försöker igen senare)",
                  "Nie udało się zsynchronizować z ShadowNet (zachowano na tym urządzeniu; ponowna próba później)",
                  "Не удалось синхронизировать с ShadowNet (сохранено на устройстве; повторная попытка позже)",
                 "ShadowNetと同期できませんでした（この機器に保存済み。あとでもう一度試します）", "ShadowNet과 동기화하지 못했습니다(이 기기에 저장됨. 나중에 다시 시도합니다)"},
    /* NoData */ {"Trophy names and icons are not installed: update the game files in the SafeHouse launcher.",
                  "Les noms et icônes des trophées ne sont pas installés : mettez à jour les fichiers du jeu dans le lanceur SafeHouse.",
                  "Nomi e icone dei trofei non sono installati: aggiorna i file di gioco nel launcher SafeHouse.",
                  "Namen und Symbole der Trophäen sind nicht installiert: Aktualisiere die Spieldateien im SafeHouse-Launcher.",
                  "Los nombres e iconos de los trofeos no están instalados: actualiza los archivos del juego en el lanzador de SafeHouse.",
                  "Namen en pictogrammen van de trofeeën zijn niet geïnstalleerd: werk de spelbestanden bij in de SafeHouse-launcher.",
                  "Os nomes e ícones dos troféus não estão instalados: atualize os ficheiros do jogo no launcher SafeHouse.",
                  "Trofæernes navne og ikoner er ikke installeret: Opdater spilfilerne i SafeHouse-starteren.",
                  "Palkintojen nimiä ja kuvakkeita ei ole asennettu: päivitä pelitiedostot SafeHouse-käynnistimessä.",
                  "Trofeenes navn og ikoner er ikke installert: Oppdater spillfilene i SafeHouse-startprogrammet.",
                  "Troféernas namn och ikoner är inte installerade: uppdatera spelfilerna i SafeHouse-startprogrammet.",
                  "Nazwy i ikony trofeów nie są zainstalowane: zaktualizuj pliki gry w programie uruchamiającym SafeHouse.",
                  "Названия и значки призов не установлены: обновите файлы игры в лаунчере SafeHouse.",
                 "トロフィーの名前と画像がありません。SafeHouseランチャーでゲームファイルを更新してください。", "트로피 이름과 그림이 설치되어 있지 않습니다. SafeHouse 런처에서 게임 파일을 업데이트하세요."},
    /* Back */ {"Back", "Retour", "Indietro", "Zurück", "Atrás", "Terug", "Voltar", "Tilbage", "Takaisin", "Tilbake", "Tillbaka", "Wstecz", "Назад",
                 "戻る", "뒤로"},
};

int column(const std::string& language) {
    std::string base = language.substr(0, language.find('-'));
    if (base == "nb") base = "no";
    for (int i = 0; i < kLangs; ++i)
        if (base == kCodes[i]) return i;
    return 0;
}
} // namespace

const char* Text(Txt t, const std::string& language) {
    const int i = int(t);
    if (i < 0 || i >= int(Txt::Count)) return "";
    return kText[i][column(language)];
}

} // namespace ape::trophies::detail
