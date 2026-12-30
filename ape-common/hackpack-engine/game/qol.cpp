// The PC QoL in the game's menus (game/qol.h; notes/QOL.md): Exit Game and the More Settings page.
#include "qol.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include <GLFW/glfw3.h>

#include "../ape/core.h"
#include "agl/headless.h"
#include "../middleware/sound.h"
#include "../ui/gui_widget.h"
#include "audio_devices_sdl.h"
#include "controller_family.h"
#include "director.h"
#include "display.h"
#include "game.h"
#include "hackpack_settings.h"
#include "monitor_select.h"
#include "sparkrunner.h"
#if BENTLEY_AGL
#include "agl/agl.h"
#endif

namespace game::qol {
namespace {

// ---------------------------------------------------------------- texts
// columns: English, French, Italian, German, Spanish, Dutch, Portuguese, Danish, Finnish, Norwegian, Swedish, Polish,
// Russian (Sly2-Release porttext.cpp's words where it has the same option)
constexpr int kLangs = 13;
const char* const kText[int(Txt::Count)][kLangs] = {
    /* ExitGame */ {"Exit Game", "Quitter le jeu", "Esci dal gioco", "Spiel beenden", "Salir del juego", "Spel afsluiten",
                    "Sair do jogo", "Afslut spil", "Lopeta peli", "Avslutt spillet", "Avsluta spelet", "Wyjdź z gry", "Выйти из игры"},
    /* QuitLauncher */ {"Quit to Launcher", "Retour au lanceur", "Torna al launcher", "Zurück zum Launcher", "Volver al lanzador",
                        "Terug naar de launcher", "Voltar ao launcher", "Tilbage til launcheren", "Palaa käynnistimeen",
                        "Tilbake til startprogrammet", "Tillbaka till startprogrammet", "Wróć do launchera", "Вернуться в лаунчер"},
    /* QuitConfirm */ {"Are you sure you want to quit the game?", "Voulez-vous vraiment quitter le jeu ?", "Vuoi davvero uscire dal gioco?",
                       "Möchtest du das Spiel wirklich beenden?", "¿Seguro que quieres salir del juego?",
                       "Weet je zeker dat je het spel wilt afsluiten?", "Tens a certeza de que queres sair do jogo?",
                       "Er du sikker på, at du vil afslutte spillet?", "Haluatko varmasti lopettaa pelin?",
                       "Er du sikker på at du vil avslutte spillet?", "Vill du verkligen avsluta spelet?", "Czy na pewno chcesz wyjść z gry?",
                       "Вы уверены, что хотите выйти из игры?"},
    /* MoreSettings */ {"More Settings", "Plus d'options", "Altre impostazioni", "Weitere Einstellungen", "Más ajustes",
                        "Meer instellingen", "Mais definições", "Flere indstillinger", "Lisää asetuksia", "Flere innstillinger",
                        "Fler inställningar", "Więcej ustawień", "Другие настройки"},
    /* WindowMode */ {"Window Mode", "Mode d'affichage", "Modalità finestra", "Fenstermodus", "Modo de ventana", "Venstermodus",
                      "Modo de janela", "Vinduestilstand", "Ikkunatila", "Vindusmodus", "Fönsterläge", "Tryb okna", "Режим окна"},
    /* Windowed */ {"Windowed", "Fenêtré", "In finestra", "Fenster", "Ventana", "Venster", "Janela", "Vindue", "Ikkuna", "Vindu",
                    "Fönster", "Okno", "Оконный"},
    /* Borderless */ {"Borderless", "Sans bordure", "Senza bordi", "Randlos", "Sin bordes", "Randloos", "Sem margens", "Uden kant",
                      "Reunaton", "Rammeløs", "Kantlöst", "Bez ramki", "Без рамки"},
    /* Fullscreen */ {"Fullscreen", "Plein écran", "Schermo intero", "Vollbild", "Pantalla completa", "Volledig scherm",
                      "Ecrã inteiro", "Fuld skærm", "Koko näyttö", "Fullskjerm", "Helskärm", "Pełny ekran", "Полный экран"},
    /* VSync */ {"VSync", "VSync", "VSync", "VSync", "VSync", "VSync", "VSync", "VSync", "VSync", "VSync", "VSync", "VSync", "VSync"},
    /* FrameRate */ {"Frame Rate", "Fréquence d'images", "Frequenza fotogrammi", "Bildrate", "Velocidad de fotogramas", "Framerate",
                     "Taxa de fotogramas", "Billedhastighed", "Kuvataajuus", "Bildefrekvens", "Bildfrekvens", "Limit klatek",
                     "Частота кадров"},
    /* Uncapped */ {"Uncapped", "Illimitée", "Illimitata", "Unbegrenzt", "Sin límite", "Onbeperkt", "Ilimitada", "Ubegrænset",
                    "Rajoittamaton", "Ubegrenset", "Obegränsad", "Bez limitu", "Без ограничения"},
    /* HudPlacement */ {"HUD Placement", "Position du HUD", "Posizione HUD", "HUD-Position", "Posición del HUD", "HUD-positie",
                        "Posição do HUD", "HUD-placering", "HUD:n sijoittelu", "HUD-plassering", "HUD-placering", "Położenie HUD",
                        "Положение HUD"},
    /* MatchScreen */ {"Match Screen", "Selon l'écran", "Come lo schermo", "Wie Bildschirm", "Igual que la pantalla", "Zoals scherm",
                       "Igual ao ecrã", "Som skærmen", "Näytön mukaan", "Som skjermen", "Som skärmen", "Jak ekran", "По экрану"},
    /* EdgeSmoothing */ {"Edge Smoothing", "Lissage des contours", "Smussatura bordi", "Kantenglättung", "Suavizado de bordes",
                         "Randafvlakking", "Suavização de arestas", "Kantudjævning", "Reunojen pehmennys", "Kantutjevning",
                         "Kantutjämning", "Wygładzanie krawędzi", "Сглаживание краёв"},
    /* Renderer */ {"Renderer", "Moteur de rendu", "Renderer", "Renderer", "Renderizador", "Renderer", "Renderizador", "Renderer",
                    "Renderöinti", "Renderer", "Renderare", "Renderer", "Рендерер"},
    /* Auto */ {"Auto", "Auto", "Automatico", "Automatisch", "Automático", "Automatisch", "Automático", "Automatisk", "Automaattinen",
                "Automatisk", "Automatiskt", "Auto", "Авто"},
    /* AudioOutput */ {"Audio Output", "Sortie audio", "Uscita audio", "Audioausgabe", "Salida de audio", "Audio-uitvoer",
                       "Saída de áudio", "Lydudgang", "Äänen ulostulo", "Lydutgang", "Ljudutgång", "Wyjście audio", "Аудиовыход"},
    /* SystemDefault */ {"System Default", "Par défaut", "Predefinito", "Systemstandard", "Predeterminado", "Systeemstandaard",
                         "Predefinição", "Systemstandard", "Järjestelmän oletus", "Systemstandard", "Systemstandard", "Domyślne",
                         "По умолчанию"},
    /* ButtonIcons */ {"Button Icons", "Icônes", "Icone", "Symbole", "Iconos", "Symbolen", "Ícones", "Knapikoner", "Kuvakkeet",
                       "Ikoner", "Knappikoner", "Ikony przycisków", "Значки кнопок"},
    /* AfterRestart */ {"(on restart)", "(au redémarrage)", "(al riavvio)", "(nach Neustart)", "(al reiniciar)", "(na herstart)",
                        "(ao reiniciar)", "(efter genstart)", "(uudelleenkäynnistys)", "(etter omstart)", "(efter omstart)",
                        "(po restarcie)", "(после перезапуска)"},
    /* KeyboardControls */ {"Keyboard Controls", "Commandes clavier", "Comandi tastiera", "Tastatursteuerung", "Controles de teclado",
                            "Toetsenbordbesturing", "Controlos do teclado", "Tastaturstyring", "Näppäimistön ohjaus", "Tastaturkontroller",
                            "Tangentbordskontroller", "Sterowanie klawiaturą", "Управление клавиатурой"},
    /* TapToStart */ {"Tap the screen", "Touchez l'écran", "Tocca lo schermo", "Tippe auf den Bildschirm", "Toca la pantalla",
                      "Tik op het scherm", "Toca no ecrã", "Tryk på skærmen", "Napauta näyttöä", "Trykk på skjermen",
                      "Tryck på skärmen", "Dotknij ekranu", "Коснитесь экрана"},
    // (hp-aa: the display options; Sly2-Release porttext.cpp's PTX_Resolution / Native / Upscaling / UpscalePreset /
    // UpscaleSharpness / UltraQuality / Quality / Balanced / Performance, Polish and Russian ours)
    /* Resolution */ {"Resolution", "Résolution", "Risoluzione", "Auflösung", "Resolución", "Resolutie", "Resolução", "Opløsning",
                      "Resoluutio", "Oppløsning", "Upplösning", "Rozdzielczość", "Разрешение"},
    /* Native */ {"Native", "Native", "Nativa", "Nativ", "Nativa", "Native", "Nativa", "Original", "Natiivi", "Original", "Original",
                  "Natywna", "Родное"},
    /* Upscaling */ {"Upscaling", "Mise à l'échelle", "Upscaling", "Hochskalierung", "Reescalado", "Opschaling", "Aumento de resolução",
                     "Opskalering", "Skaalaus", "Oppskalering", "Uppskalning", "Skalowanie", "Масштабирование"},
    /* UpscalePreset */ {"Preset", "Préréglage", "Preimpostazione", "Voreinstellung", "Ajuste", "Voorinstelling", "Predefinição", "Niveau",
                         "Esiasetus", "Nivå", "Nivå", "Profil", "Профиль"},
    /* UpscaleSharpness */ {"Sharpness", "Netteté", "Nitidezza", "Schärfe", "Nitidez", "Scherpte", "Nitidez", "Skarphed", "Terävyys",
                            "Skarphet", "Skärpa", "Ostrość", "Резкость"},
    /* UltraQuality */ {"Ultra Quality", "Ultra qualité", "Qualità ultra", "Ultra-Qualität", "Calidad ultra", "Ultrakwaliteit",
                        "Qualidade ultra", "Ultrakvalitet", "Ultralaatu", "Ultrakvalitet", "Ultrakvalitet", "Ultra jakość", "Ультра качество"},
    /* Quality */ {"Quality", "Qualité", "Qualità", "Qualität", "Calidad", "Kwaliteit", "Qualidade", "Kvalitet", "Laatu", "Kvalitet",
                   "Kvalitet", "Jakość", "Качество"},
    /* Balanced */ {"Balanced", "Équilibré", "Bilanciato", "Ausgewogen", "Equilibrado", "Gebalanceerd", "Equilibrado", "Balanceret",
                    "Tasapainoinen", "Balansert", "Balanserad", "Zrównoważony", "Баланс"},
    /* Performance */ {"Performance", "Performance", "Prestazioni", "Leistung", "Rendimiento", "Prestaties", "Desempenho", "Ydelse",
                       "Suorituskyky", "Ytelse", "Prestanda", "Wydajność", "Производительность"},
    /* AspectRatio */ {"Aspect Ratio", "Format d'image", "Formato", "Seitenverhältnis", "Proporción", "Beeldverhouding",
                       "Proporção", "Billedformat", "Kuvasuhde", "Sideforhold", "Bildformat", "Proporcje ekranu", "Соотношение сторон"},
    /* DeleteSave */ {"Delete", "Supprimer", "Elimina", "Löschen", "Eliminar", "Wissen", "Eliminar",
                      "Slet", "Poista", "Slett", "Radera", "Usuń", "Удалить"},
    /* DeleteSaveConfirm */ {"Delete this save file?", "Supprimer cette sauvegarde ?", "Eliminare questo salvataggio?",
                             "Diesen Speicherstand löschen?", "¿Eliminar esta partida?", "Dit spelbestand verwijderen?",
                             "Eliminar esta gravação?", "Slet dette gemte spil?", "Poistetaanko tämä tallennus?",
                             "Slette denne lagringen?", "Ta bort den här sparfilen?", "Usunąć ten zapis?", "Удалить это сохранение?"},
    /* NoSaves */ {"No save files", "Aucune sauvegarde", "Nessun salvataggio", "Keine Speicherstände", "No hay partidas guardadas",
                   "Geen spelbestanden", "Sem gravações", "Ingen gemte spil", "Ei tallennuksia", "Ingen lagringer",
                   "Inga sparfiler", "Brak zapisów", "Нет сохранений"},
    /* UnreadableSave */ {"Unreadable save", "Sauvegarde illisible", "Salvataggio illeggibile", "Speicherstand unlesbar", "Partida ilegible",
                          "Spelbestand onleesbaar", "Gravação ilegível", "Gemte spil kan ikke læses", "Tallennusta ei voi lukea",
                          "Lagringen kan ikke leses", "Sparfilen kan inte läsas", "Nie można odczytać zapisu", "Не удалось прочитать сохранение"},
    /* SaveFailed */ {"Could not update the save files.", "Impossible de modifier les sauvegardes.", "Impossibile aggiornare i salvataggi.",
                      "Speicherstände konnten nicht geändert werden.", "No se han podido actualizar las partidas.",
                      "De spelbestanden konden niet worden bijgewerkt.", "Não foi possível atualizar as gravações.",
                      "Kunne ikke opdatere gemte spil.", "Tallennustiedostoja ei voitu päivittää.", "Kunne ikke oppdatere lagringene.",
                      "Det gick inte att uppdatera sparfilerna.", "Nie udało się zaktualizować zapisów.", "Не удалось обновить сохранения."},
    /* Stages */ {"Stages", "Niveaux", "Livelli", "Level", "Niveles", "Levels", "Níveis",
                  "Baner", "Kentät", "Brett", "Nivåer", "Poziomy", "Уровни"},
    /* Challenges */ {"Challenges", "Défis", "Sfide", "Aufgaben", "Desafíos", "Uitdagingen", "Desafios",
                      "Udfordringer", "Haasteet", "Utfordringer", "Utmaningar", "Wyzwania", "Испытания"},
    /* LoadSaveConfirm */ {"Load this save?\nUnsaved progress will be lost.",
                          "Charger cette sauvegarde ?\nLa progression non sauvegardée sera perdue.",
                          "Caricare questo salvataggio?\nI progressi non salvati andranno persi.",
                          "Diesen Spielstand laden?\nNicht gespeicherter Fortschritt geht verloren.",
                          "¿Cargar esta partida?\nSe perderá el progreso no guardado.",
                          "Dit spelbestand laden?\nNiet-opgeslagen voortgang gaat verloren.",
                          "Carregar esta gravação?\nO progresso não guardado será perdido.",
                          "Indlæs dette gemte spil?\nFremskridt, der ikke er gemt, går tabt.",
                          "Ladataanko tämä tallennus?\nTallentamaton edistyminen menetetään.",
                          "Laste inn denne lagringen?\nUlagret fremdrift går tapt.",
                          "Läsa in den här sparfilen?\nFramsteg som inte har sparats går förlorade.",
                          "Wczytać ten zapis?\nNiezapisane postępy zostaną utracone.",
                          "Загрузить это сохранение?\nНесохранённый прогресс будет потерян."},
    /* SparkRunnerTilt */ {"Spark Runner Tilt", "Inclinaison Spark Runner", "Inclinazione Spark Runner", "Spark Runner-Neigung",
                          "Inclinación de Spark Runner", "Spark Runner-kanteling", "Inclinação do Spark Runner", "Spark Runner-hældning",
                          "Spark Runnerin kallistus", "Spark Runner-helling", "Spark Runner-lutning", "Przechył w Spark Runner",
                          "Наклон в Spark Runner"},
    /* TiltMouse */ {"Mouse", "Souris", "Mouse", "Maus", "Ratón", "Muis", "Rato", "Mus", "Hiiri", "Mus", "Mus", "Mysz", "Мышь"},
    /* TiltStick */ {"Analog Stick", "Stick analogique", "Levetta analogica", "Analogstick", "Palanca analógica", "Analoge stick",
                    "Manípulo analógico", "Analogpind", "Analogitatti", "Analogspak", "Analogspak", "Gałka analogowa", "Аналоговый стик"},
    /* VideoSettings */ {"Video Settings", "Paramètres vidéo", "Impostazioni video", "Videoeinstellungen", "Ajustes de vídeo",
                         "Video-instellingen", "Configurações de vídeo", "Videoindstillinger", "Videoasetukset",
                         "Videoinnstillinger", "Videoinställningar", "Ustawienia obrazu", "Настройки видео"},
    /* AudioSettings */ {"Audio Settings", "Paramètres audio", "Impostazioni audio", "Audioeinstellungen", "Ajustes de audio",
                         "Audio-instellingen", "Configurações de áudio", "Lydindstillinger", "Ääniasetukset",
                         "Lydinnstillinger", "Ljudinställningar", "Ustawienia dźwięku", "Настройки звука"},
    /* Controls */ {"Controls", "Commandes", "Comandi", "Steuerung", "Controles", "Besturing", "Controles", "Styring",
                    "Ohjaimet", "Kontroller", "Kontroller", "Sterowanie", "Управление"},
    /* ControllerControls */ {"Controller Controls", "Commandes de la manette", "Comandi del controller",
                              "Controllerbelegung", "Controles del mando", "Controllerbesturing", "Controles do comando",
                              "Controllerknapper", "Peliohjaimen painikkeet", "Kontrollerknapper", "Handkontrollens knappar",
                              "Przyciski kontrolera", "Кнопки геймпада"},
    /* AlwaysShowLod0 */ {"Always Show LOD 0", "Toujours afficher le LOD 0", "Mostra sempre LOD 0", "Immer LOD 0 anzeigen",
                         "Mostrar siempre LOD 0", "Altijd LOD 0 tonen", "Sempre mostrar LOD 0", "Vis altid LOD 0",
                         "Näytä aina LOD 0", "Vis alltid LOD 0", "Visa alltid LOD 0", "Zawsze pokazuj LOD 0",
                         "Всегда показывать LOD 0"},
    /* PressStart */ {"Press \u100F", "Appuie sur \u100F", "Premi \u100F", "Drücke \u100F", "Pulsa \u100F",
                     "Druk op \u100F", "Carrega em \u100F", "Tryk på \u100F", "Paina \u100F", "Trykk på \u100F",
                     "Tryck på \u100F", "Naciśnij \u100F", "Нажмите \u100F"},
    /* Language */ {"Language", "Langue", "Lingua", "Sprache", "Idioma", "Taal", "Idioma", "Sprog", "Kieli",
                     "Språk", "Språk", "Język", "Язык"},
    /* UploadToCloud */ {"Upload to cloud", "Envoyer dans le cloud", "Carica nel cloud", "In die Cloud hochladen", "Subir a la nube", "Naar de cloud uploaden", "Enviar para a nuvem", "Upload til skyen", "Lähetä pilveen", "Last opp til skyen", "Ladda upp till molnet", "Wyślij do chmury", "Загрузить в облако"},
    /* CrossSaves */ {"Cross-Saves", "Cross-Saves", "Cross-Saves", "Cross-Saves", "Cross-Saves", "Cross-Saves", "Cross-Saves", "Cross-Saves", "Cross-Saves", "Cross-Saves", "Cross-Saves", "Cross-Saves", "Cross-Saves"},
    /* CloudWait */ {"Contacting ShadowNet...", "Connexion à ShadowNet...", "Connessione a ShadowNet...", "Verbindung zu ShadowNet...", "Conectando con ShadowNet...", "Verbinden met ShadowNet...", "A contactar o ShadowNet...", "Kontakter ShadowNet...", "Yhdistetään ShadowNetiin...", "Kontakter ShadowNet...", "Kontaktar ShadowNet...", "Łączenie z ShadowNet...", "Связь с ShadowNet..."},
    /* CloudUploadAsk */ {"Upload %s to the cloud?", "Envoyer %s dans le cloud ?", "Caricare %s nel cloud?", "%s in die Cloud hochladen?", "¿Subir %s a la nube?", "%s naar de cloud uploaden?", "Enviar %s para a nuvem?", "Upload %s til skyen?", "Lähetetäänkö %s pilveen?", "Laste opp %s til skyen?", "Ladda upp %s till molnet?", "Wysłać %s do chmury?", "Загрузить %s в облако?"},
    /* CloudReplace */ {"This replaces your cloud save:", "Ceci remplace ta sauvegarde cloud :", "Questo sostituisce il tuo salvataggio cloud:", "Dies ersetzt deinen Cloud-Spielstand:", "Esto sustituye tu partida en la nube:", "Dit vervangt je cloudopslag:", "Isto substitui a tua gravação na nuvem:", "Dette erstatter dit cloud-gemte spil:", "Tämä korvaa pilvitallennuksesi:", "Dette erstatter skylagringen din:", "Det här ersätter din molnsparning:", "To zastąpi twój zapis w chmurze:", "Это заменит твоё облачное сохранение:"},
    /* CloudNoSave */ {"There is no cloud save yet.", "Il n'y a pas encore de sauvegarde cloud.", "Non c'è ancora un salvataggio cloud.", "Es gibt noch keinen Cloud-Spielstand.", "Aún no hay partida en la nube.", "Er is nog geen cloudopslag.", "Ainda não há gravação na nuvem.", "Der er intet cloud-gemt spil endnu.", "Pilvitallennusta ei vielä ole.", "Det finnes ingen skylagring ennå.", "Det finns ingen molnsparning än.", "Nie ma jeszcze zapisu w chmurze.", "Облачного сохранения пока нет."},
    /* CloudDownloadAsk */ {"Download it into %s?", "La télécharger dans %s ?", "Scaricarlo in %s?", "In %s herunterladen?", "¿Descargarla en %s?", "Downloaden naar %s?", "Transferir para %s?", "Download det til %s?", "Ladataanko se kohteeseen %s?", "Laste den ned til %s?", "Ladda ner den till %s?", "Pobrać go do: %s?", "Скачать его в %s?"},
    /* CloudSlotsFull */ {"All 30 save slots are in use: this overwrites %s unless you delete another save first.", "Les 30 emplacements sont utilisés : ceci écrase %s, sauf si tu supprimes d'abord une autre sauvegarde.", "Tutti i 30 slot sono occupati: questo sovrascrive %s, a meno che tu non elimini prima un altro salvataggio.", "Alle 30 Speicherplätze sind belegt: Dies überschreibt %s, wenn du nicht zuerst einen anderen Spielstand löschst.", "Las 30 ranuras están ocupadas: esto sobrescribe %s salvo que antes elimines otra partida.", "Alle 30 plaatsen zijn in gebruik: dit overschrijft %s, tenzij je eerst een andere opslag verwijdert.", "Os 30 espaços estão ocupados: isto substitui %s, a não ser que apagues outra gravação primeiro.", "Alle 30 pladser er i brug: Dette overskriver %s, medmindre du først sletter et andet gemt spil.", "Kaikki 30 paikkaa ovat käytössä: tämä korvaa kohteen %s, ellet ensin poista toista tallennusta.", "Alle 30 plassene er i bruk: Dette overskriver %s med mindre du sletter en annen lagring først.", "Alla 30 platser används: det här skriver över %s om du inte först raderar en annan sparfil.", "Wszystkie 30 miejsc jest zajętych: to nadpisze %s, chyba że najpierw usuniesz inny zapis.", "Все 30 слотов заняты: это перезапишет %s, если сначала не удалить другое сохранение."},
    /* CloudUploaded */ {"Uploaded to the cloud.", "Envoyée dans le cloud.", "Caricato nel cloud.", "In die Cloud hochgeladen.", "Subida a la nube.", "Naar de cloud geüpload.", "Enviada para a nuvem.", "Uploadet til skyen.", "Lähetetty pilveen.", "Lastet opp til skyen.", "Uppladdad till molnet.", "Wysłano do chmury.", "Загружено в облако."},
    /* CloudDownloaded */ {"Downloaded into %s.", "Téléchargée dans %s.", "Scaricato in %s.", "In %s heruntergeladen.", "Descargada en %s.", "Gedownload naar %s.", "Transferida para %s.", "Downloadet til %s.", "Ladattu kohteeseen %s.", "Lastet ned til %s.", "Nedladdad till %s.", "Pobrano do: %s.", "Скачано в %s."},
    /* CloudNetwork */ {"Cannot reach ShadowNet.", "Impossible de joindre ShadowNet.", "Impossibile raggiungere ShadowNet.", "ShadowNet ist nicht erreichbar.", "No se puede conectar con ShadowNet.", "ShadowNet is niet bereikbaar.", "Não é possível contactar o ShadowNet.", "ShadowNet kan ikke nås.", "ShadowNetiin ei saada yhteyttä.", "Får ikke kontakt med ShadowNet.", "Det går inte att nå ShadowNet.", "Nie można połączyć się z ShadowNet.", "Не удаётся связаться с ShadowNet."},
    /* CloudFailed */ {"ShadowNet refused the request.", "ShadowNet a refusé la demande.", "ShadowNet ha rifiutato la richiesta.", "ShadowNet hat die Anfrage abgelehnt.", "ShadowNet rechazó la solicitud.", "ShadowNet heeft het verzoek geweigerd.", "O ShadowNet recusou o pedido.", "ShadowNet afviste anmodningen.", "ShadowNet hylkäsi pyynnön.", "ShadowNet avviste forespørselen.", "ShadowNet avvisade begäran.", "ShadowNet odrzucił żądanie.", "ShadowNet отклонил запрос."},
    /* CloudSignIn */ {"Sign in to ShadowNet through the SafeHouse launcher.", "Connecte-toi à ShadowNet via le lanceur SafeHouse.", "Accedi a ShadowNet dal launcher di SafeHouse.", "Melde dich über den SafeHouse-Launcher bei ShadowNet an.", "Inicia sesión en ShadowNet desde el lanzador de SafeHouse.", "Log in bij ShadowNet via de SafeHouse-launcher.", "Inicia sessão no ShadowNet através do launcher SafeHouse.", "Log ind på ShadowNet via SafeHouse-launcheren.", "Kirjaudu ShadowNetiin SafeHouse-käynnistimen kautta.", "Logg inn på ShadowNet via SafeHouse-launcheren.", "Logga in på ShadowNet via SafeHouse-startprogrammet.", "Zaloguj się do ShadowNet w launcherze SafeHouse.", "Войди в ShadowNet через лаунчер SafeHouse."},
    /* CloudVerify */ {"Verify your email address in the SafeHouse launcher first.", "Vérifie d'abord ton adresse e-mail dans le lanceur SafeHouse.", "Verifica prima il tuo indirizzo email nel launcher di SafeHouse.", "Bestätige zuerst deine E-Mail-Adresse im SafeHouse-Launcher.", "Verifica primero tu correo en el lanzador de SafeHouse.", "Bevestig eerst je e-mailadres in de SafeHouse-launcher.", "Verifica primeiro o teu e-mail no launcher SafeHouse.", "Bekræft først din e-mailadresse i SafeHouse-launcheren.", "Vahvista ensin sähköpostiosoitteesi SafeHouse-käynnistimessä.", "Bekreft e-postadressen din i SafeHouse-launcheren først.", "Bekräfta först din e-postadress i SafeHouse-startprogrammet.", "Najpierw potwierdź adres e-mail w launcherze SafeHouse.", "Сначала подтверди почту в лаунчере SafeHouse."},
    /* CloudOfficial */ {"ShadowNet is only available in official SafeHouse builds.", "ShadowNet n'est disponible que dans les versions officielles de SafeHouse.", "ShadowNet è disponibile solo nelle build ufficiali di SafeHouse.", "ShadowNet ist nur in offiziellen SafeHouse-Builds verfügbar.", "ShadowNet solo está disponible en las versiones oficiales de SafeHouse.", "ShadowNet is alleen beschikbaar in officiële SafeHouse-builds.", "O ShadowNet só está disponível nas versões oficiais do SafeHouse.", "ShadowNet er kun tilgængeligt i officielle SafeHouse-builds.", "ShadowNet on saatavilla vain virallisissa SafeHouse-versioissa.", "ShadowNet er bare tilgjengelig i offisielle SafeHouse-bygg.", "ShadowNet finns bara i officiella SafeHouse-byggen.", "ShadowNet jest dostępny tylko w oficjalnych wersjach SafeHouse.", "ShadowNet доступен только в официальных сборках SafeHouse."},
    /* ShadowNetNotice */ {"You are not signed in to ShadowNet.\nOnline leaderboards and Cross-Saves are not available.\nSign in through the SafeHouse launcher.", "Tu n'es pas connecté à ShadowNet.\nLes classements en ligne et les Cross-Saves ne sont pas disponibles.\nConnecte-toi via le lanceur SafeHouse.", "Non hai effettuato l'accesso a ShadowNet.\nClassifiche online e Cross-Saves non sono disponibili.\nAccedi dal launcher di SafeHouse.", "Du bist nicht bei ShadowNet angemeldet.\nOnline-Bestenlisten und Cross-Saves sind nicht verfügbar.\nMelde dich über den SafeHouse-Launcher an.", "No has iniciado sesión en ShadowNet.\nLas clasificaciones en línea y los Cross-Saves no están disponibles.\nInicia sesión desde el lanzador de SafeHouse.", "Je bent niet ingelogd bij ShadowNet.\nOnlineklassementen en Cross-Saves zijn niet beschikbaar.\nLog in via de SafeHouse-launcher.", "Não tens sessão iniciada no ShadowNet.\nAs classificações online e os Cross-Saves não estão disponíveis.\nInicia sessão através do launcher SafeHouse.", "Du er ikke logget ind på ShadowNet.\nOnline-ranglister og Cross-Saves er ikke tilgængelige.\nLog ind via SafeHouse-launcheren.", "Et ole kirjautunut ShadowNetiin.\nVerkon tulostaulukot ja Cross-Saves eivät ole käytettävissä.\nKirjaudu SafeHouse-käynnistimen kautta.", "Du er ikke logget inn på ShadowNet.\nNettbaserte topplister og Cross-Saves er ikke tilgjengelige.\nLogg inn via SafeHouse-launcheren.", "Du är inte inloggad på ShadowNet.\nOnlinetopplistor och Cross-Saves är inte tillgängliga.\nLogga in via SafeHouse-startprogrammet.", "Nie jesteś zalogowany do ShadowNet.\nRankingi online i Cross-Saves są niedostępne.\nZaloguj się w launcherze SafeHouse.", "Ты не вошёл в ShadowNet.\nОнлайн-таблицы лидеров и Cross-Saves недоступны.\nВойди через лаунчер SafeHouse."},
    /* ScoresLocal */ {"Local", "Local", "Locale", "Lokal", "Local", "Lokaal", "Local", "Lokal", "Paikallinen", "Lokal", "Lokal", "Lokalny", "Локальный"},
    /* ScoresOnline */ {"ShadowNet", "ShadowNet", "ShadowNet", "ShadowNet", "ShadowNet", "ShadowNet", "ShadowNet", "ShadowNet", "ShadowNet", "ShadowNet", "ShadowNet", "ShadowNet", "ShadowNet"},
    /* ScoresLoading */ {"Loading...", "Chargement...", "Caricamento...", "Wird geladen...", "Cargando...", "Laden...", "A carregar...", "Indlæser...", "Ladataan...", "Laster inn...", "Laddar...", "Wczytywanie...", "Загрузка..."},
    /* ScoresNoDebug */ {"Debug mode is on: scores are not sent to ShadowNet.", "Mode Debug actif : les scores ne sont pas envoyés à ShadowNet.", "Modalità Debug attiva: i punteggi non vengono inviati a ShadowNet.", "Debug-Modus ist an: Punkte werden nicht an ShadowNet gesendet.", "Modo Debug activo: las puntuaciones no se envían a ShadowNet.", "Debug-modus staat aan: scores worden niet naar ShadowNet gestuurd.", "Modo Debug ativo: as pontuações não são enviadas para o ShadowNet.", "Debug-tilstand er slået til: Point sendes ikke til ShadowNet.", "Vianetsintätila on päällä: pisteitä ei lähetetä ShadowNetiin.", "Feilsøkingsmodus er på: Poeng sendes ikke til ShadowNet.", "Felsökningsläget är på: poäng skickas inte till ShadowNet.", "Tryb debugowania jest włączony: wyniki nie są wysyłane do ShadowNet.", "Режим отладки включён: очки не отправляются в ShadowNet."},
    /* SpeedrunSent */ {"Time sent to ShadowNet.", "Temps envoyé à ShadowNet.", "Tempo inviato a ShadowNet.", "Zeit an ShadowNet gesendet.", "Tiempo enviado a ShadowNet.", "Tijd naar ShadowNet gestuurd.", "Tempo enviado para o ShadowNet.", "Tid sendt til ShadowNet.", "Aika lähetetty ShadowNetiin.", "Tid sendt til ShadowNet.", "Tid skickad till ShadowNet.", "Czas wysłany do ShadowNet.", "Время отправлено в ShadowNet."},
    /* MotionControls */ {"Motion Controls", "Commandes de mouvement", "Controlli di movimento", "Bewegungssteuerung", "Controles de movimiento",
                          "Bewegingsbesturing", "Controles de movimento", "Bevægelsesstyring", "Liikeohjaus", "Bevegelseskontroll",
                          "Rörelsekontroll", "Sterowanie ruchem", "Управление движением"},
};

Host g_host;

int langColumn() {
    if (g_host.language) return g_host.language();
    const std::string s = Language_Get().strings ? Language_Get().strings : "English";
    static const struct { const char* name; int col; } map[] = {
        {"French", 1}, {"Italian", 2}, {"German", 3}, {"Spanish", 4}, {"SpanishLtm", 4}, {"Dutch", 5}, {"Portuguese", 6},
        {"PortugueseBr", 6}, {"Danish", 7}, {"Finnish", 8}, {"Norwegian", 9}, {"Swedish", 10}, {"Polish", 11}, {"Russian", 12}};
    for (const auto& m : map)
        if (s == m.name) return m.col;
    return 0;
}

// the host's services (qol.h Host), the Hackpack's own where the host leaves them empty
GLFWwindow* hostWindow() { return g_host.window ? g_host.window() : ape::ApeCore_Window(); }
std::string hostUserDir() { return g_host.userDir ? g_host.userDir() : ape::Config().userDir; }
// the rows' spacing (the Hackpack: its Options page's rows are 70 apart, ours 45: nine rows in the height of its six;
// more than nine closer together, a little smaller, in that height; a host may set its own)
float rowSpacing() { return g_host.rowSpacing; }
float rowsHeight() { return g_host.rowsHeight; }
void play(const char* sound) {
    if (g_host.play) g_host.play(sound);
    else snd::SoundMgr_Play(sound);
}
void pageSounds() {
    if (g_host.pageSounds) g_host.pageSounds();
    else menuPageSounds();
}
void loadSettings(const std::string& dir, cane::settings::HackpackSettings& out) {
    if (g_host.loadSettings) g_host.loadSettings(dir, out);
    else cane::settings::loadHackpack(cane::path(dir), out);
}
std::vector<std::pair<std::string, std::string>> languageOptions() { return g_host.languages ? g_host.languages() : Language_Options(); }

bool quitToLauncher() {
    const char* e = std::getenv("SAFEHOUSE_LAUNCHER");
    return e && std::strcmp(e, "collection") == 0;
}

// ---------------------------------------------------------------- the More Settings page
enum class Section { Root, Video, Audio, Controls };
enum class Row { Video, Audio, Controls, WindowMode, VSync, FrameRate, HudPlacement, Resolution, Upscaling, UpscalePreset, UpscaleSharpness, Msaa, EdgeSmoothing,
                 Renderer, AudioOutput, ButtonIcons, Keyboard, Controller, AspectRatio, SparkRunnerTilt, Lod0, Language };
struct RowDef {
    Row row;
    const char* id;
    Txt label;
    Section section;
};
const RowDef kRows[] = {
    {Row::Video, "PcVideo", Txt::VideoSettings, Section::Root},
    {Row::Audio, "PcAudio", Txt::AudioSettings, Section::Root},
    {Row::Controls, "PcControls", Txt::Controls, Section::Root},
    {Row::Language, "PcLanguage", Txt::Language, Section::Root},
    {Row::WindowMode, "PcWindowMode", Txt::WindowMode, Section::Video},
    {Row::VSync, "PcVSync", Txt::VSync, Section::Video},
    {Row::AspectRatio, "PcAspectRatio", Txt::AspectRatio, Section::Video},
    {Row::FrameRate, "PcFrameRate", Txt::FrameRate, Section::Video},
    {Row::HudPlacement, "PcHudPlacement", Txt::HudPlacement, Section::Video},
    {Row::Resolution, "PcResolution", Txt::Resolution, Section::Video},
    {Row::Upscaling, "PcUpscaling", Txt::Upscaling, Section::Video},
    {Row::UpscalePreset, "PcUpscalePreset", Txt::UpscalePreset, Section::Video},
    {Row::UpscaleSharpness, "PcUpscaleSharpness", Txt::UpscaleSharpness, Section::Video},
    {Row::Msaa, "PcMsaa", Txt::Count, Section::Video},
    {Row::EdgeSmoothing, "PcEdgeSmoothing", Txt::EdgeSmoothing, Section::Video},
    {Row::Renderer, "PcRenderer", Txt::Renderer, Section::Video},
    {Row::Lod0, "PcLod0", Txt::AlwaysShowLod0, Section::Video},
    {Row::AudioOutput, "PcAudioOutput", Txt::AudioOutput, Section::Audio},
    {Row::Keyboard, "PcKeyboard", Txt::KeyboardControls, Section::Controls},
    {Row::Controller, "PcController", Txt::ControllerControls, Section::Controls},
    {Row::ButtonIcons, "PcButtonIcons", Txt::ButtonIcons, Section::Controls},
    {Row::SparkRunnerTilt, "PcSparkRunnerTilt", Txt::SparkRunnerTilt, Section::Controls},
};
// the Keyboard Controls page: the PS3 buttons (system_settings.h order) in two columns of eight
const char* const kKeyNames[16] = {"Up", "Down", "Left", "Right", "Square", "Circle", "Cross", "Triangle",
                                   "Start", "Select", "L1", "R1", "L2", "R2", "L3", "R3"};
constexpr const char* kPcRow = "MoreSettings";
constexpr float kValueX = 70.0f, kControlsValueX = 130.0f, kValueRight = 355.0f, kValueScale = 0.85f;
constexpr float kAudioValueX = -350.0f;

struct Page {
    bool open = false;
    std::string page;                      // "Common.3DElements.Options_Game"
    std::string header;                    // the header's own text (back on close)
    std::vector<std::pair<gui::Widget*, bool>> hidden;   // the page's widgets we hid, with their visibility
    cane::settings::HackpackSettings s;
    std::vector<std::string> devices;      // the Audio Output row's choices ("" the default)
    bool devicesShown = false;
    std::string focus;
    float rowScale = 1.0f;
    bool dirty = false;
    Section section = Section::Root;
    bool keys = false, controllerKeys = false;
    int capture = -1;                      // the button waiting for a key (-1 none)
    float keyCooldown = 0, captureTime = 0;
    bool captureArmed = false;             // (every key let go since the capture started)
} g;

gui::Widget* find(const std::string& path) { return gui::Gui_Find(path); }

// a row shown on the page (the audio devices where they can be listed; the upscaler's preset and sharpness while it is on,
// as Sly 2's display options)
// (hp-android) a phone / tablet has no window mode, keyboard page or output device choice (notes/ANDROID.md)
bool rowShown(const RowDef& d) {
    if (d.section != g.section) return false;
    if (g_host.offered && !g_host.offered(d.id)) return false;
    const Row r = d.row;
#if defined(__ANDROID__) || defined(CANE_IOS)
    if (r == Row::WindowMode || r == Row::Keyboard) return false;
#elif defined(__SWITCH__)
    if (r == Row::WindowMode || r == Row::Renderer) return false;   // (always the whole screen, on deko3d)
#endif
    if (r == Row::UpscalePreset || r == Row::UpscaleSharpness) return g.s.upscale.enabled != 0;
    return true;
}
const char* rowLabel(const RowDef& d) {
    if (d.row == Row::SparkRunnerTilt && g_host.motionRow) return Text(Txt::MotionControls);
    return d.row == Row::Msaa ? "MSAA" : Text(d.label);
}
// the renderer's display options from the page's values (at once, as Sly 2's)
void applyDisplay() {
#if BENTLEY_AGL
    agl::SetDisplayOptions(display::AglOptions(g.s));
#endif
}

bool edgeOn() {
    const std::string* v = g.s.unknown.find("Graphics", "Edge Smoothing");
    return !v || *v != "Off";
}

constexpr const char* kTiltModes[] = {"Auto", "Gyro", "Mouse", "Stick"};

int tiltMode() {
    const auto* mode = g.s.unknown.find("Spark Runner", "Tilt Input");
    if (mode)
        for (int i = 0; i < int(std::size(kTiltModes)); ++i)
            if (*mode == kTiltModes[i]) return i;
    return 0;
}

std::string valueText(Row r) {
    auto& sy = g.s.system;
    switch (r) {
    case Row::WindowMode: return Text(sy.windowMode == 2 ? Txt::Fullscreen : sy.windowMode == 1 ? Txt::Borderless : Txt::Windowed);
    case Row::VSync: return sy.vsyncEnabled ? "$STR_ON" : "$STR_OFF";
    case Row::FrameRate: return sy.frameRate >= ape::display::kUncappedFrameRate ? std::string(Text(Txt::Uncapped)) : std::to_string(sy.frameRate);
    case Row::AspectRatio:
        return sy.aspectMode == cane::settings::Aspect_Fit ? Text(Txt::MatchScreen) : cane::settings::hackpackAspect(sy.aspectMode).name;
    case Row::SparkRunnerTilt: {
        const char* labels[] = {Text(Txt::Auto), "Gyro", Text(Txt::TiltMouse), Text(Txt::TiltStick)};
        return labels[tiltMode()];
    }
    case Row::HudPlacement: {
        static const char* const names[] = {"4:3", "16:9", "16:10"};
        return g.s.hudPlacement >= 0 && g.s.hudPlacement < 3 ? std::string(names[g.s.hudPlacement]) : std::string(Text(Txt::MatchScreen));
    }
    case Row::Resolution: {
        // (Sly 2: "Native (W x H)" or the scene's "W x H")
        GLFWwindow* win = hostWindow();
        int fw = 1280, fh = 720;
        if (win) glfwGetFramebufferSize(win, &fw, &fh);
        const auto size = ape::display::InternalResolution(display::PictureSize(fw, fh), sy.internalResolutionHeight);
        const std::string dimensions = std::to_string(size.width) + " x " + std::to_string(size.height);
        return sy.internalResolutionHeight > 0 ? dimensions : std::string(Text(Txt::Native)) + " (" + dimensions + ")";
    }
    case Row::Upscaling: return g.s.upscale.enabled ? "$STR_ON" : "$STR_OFF";
    case Row::UpscalePreset: {
        static const Txt names[] = {Txt::UltraQuality, Txt::Quality, Txt::Balanced, Txt::Performance};
        static const int percent[] = {77, 67, 59, 50};
        const int i = std::clamp(g.s.upscale.preset, 0, 3);
        return std::string(Text(names[i])) + " (" + std::to_string(percent[i]) + "%)";
    }
    case Row::UpscaleSharpness: return std::to_string(g.s.upscale.sharpness) + "%";
    case Row::Msaa: {
        const int n = ape::display::EffectiveMsaa(sy.msaaEnabled != 0, sy.msaaSamples);
        return n ? std::to_string(n) + "x" : std::string("$STR_OFF");
    }
    case Row::EdgeSmoothing: return edgeOn() ? "$STR_ON" : "$STR_OFF";
    case Row::Renderer: {
        std::string v = sy.renderer == 1 ? "Vulkan" : sy.renderer == 2 ? "OpenGL" : Text(Txt::Auto);
#if BENTLEY_AGL
        // (read at start: a choice the running game is not on applies at the next start)
        const bool running = sy.renderer == 0 || (sy.renderer == 1) == agl::IsVulkan();
        if (!running) v += std::string(" ") + Text(Txt::AfterRestart);
#endif
        return v;
    }
    case Row::AudioOutput: {
        std::string n = cane::audio::cleanName(g.s.game.outputDevice);
        if (n.empty()) return Text(Txt::SystemDefault);
        return n;
    }
    case Row::Language:
        for (const auto& [key, label] : languageOptions())
            if (key == g.s.game.language) return label;
        return Text(Txt::SystemDefault);
    case Row::Lod0: return cane::settings::hackpackLod0(g.s) ? "$STR_ON" : "$STR_OFF";
    case Row::Video: case Row::Audio: case Row::Controls: case Row::Keyboard: case Row::Controller: return {};
    case Row::ButtonIcons:
        return sy.promptStyle <= 0 ? std::string(Text(Txt::Auto)) : std::string(cane::input::promptStyleName(sy.promptStyle));
    }
    return {};
}

int cycle(int v, int n, int dir) { return ((v + dir) % n + n) % n; }

// a row changed by dir (-1 / +1); applied at once where the game can (the window, the swap, the cap, the HUD, the
// edge smoothing, the output device, the icons); the renderer at the next start
void change(Row r, int dir) {
    auto& sy = g.s.system;
    switch (r) {
    case Row::WindowMode: sy.windowMode = cycle(sy.windowMode, 3, dir); break;
    case Row::VSync: sy.vsyncEnabled = !sy.vsyncEnabled; break;
    case Row::FrameRate: sy.frameRate = ape::display::StepFrameRate(sy.frameRate, dir); break;
    case Row::AspectRatio: sy.aspectMode = cycle(sy.aspectMode, cane::settings::kHackpackAspectCount, dir); break;
    case Row::SparkRunnerTilt: {
        const char* mode = kTiltModes[cycle(tiltMode(), int(std::size(kTiltModes)), dir)];
        g.s.unknown.set("Spark Runner", "Tilt Input", mode);
        sr::SetTiltMode(mode);
        break;
    }
    case Row::HudPlacement: g.s.hudPlacement = cycle(g.s.hudPlacement, cane::settings::kHudPlacementCount, dir); break;
    case Row::Resolution: sy.internalResolutionHeight = ape::display::StepInternalHeight(sy.internalResolutionHeight, dir); break;
    case Row::Upscaling: g.s.upscale.enabled = !g.s.upscale.enabled; break;
    case Row::UpscalePreset: g.s.upscale.preset = cycle(std::clamp(g.s.upscale.preset, 0, 3), 4, dir); break;
    case Row::UpscaleSharpness: g.s.upscale.sharpness = std::clamp((g.s.upscale.sharpness / 10 + dir) * 10, 0, 100); break;
    case Row::Msaa: {
        const int current = ape::display::EffectiveMsaa(sy.msaaEnabled != 0, sy.msaaSamples);
        const int next = ape::display::StepMsaa(current, dir);
        sy.msaaEnabled = next > 1;
        if (next > 1) sy.msaaSamples = next;
        break;
    }
    case Row::EdgeSmoothing: g.s.unknown.set("Graphics", "Edge Smoothing", edgeOn() ? "Off" : "Morphological"); break;
    case Row::Renderer: sy.renderer = cycle(sy.renderer, 3, dir); break;
    case Row::AudioOutput: {
        if (g.devices.empty()) return;
        int i = 0;
        for (size_t k = 0; k < g.devices.size(); ++k)
            if (cane::audio::cleanName(g.devices[k]) == cane::audio::cleanName(g.s.game.outputDevice)) i = int(k);
        g.s.game.outputDevice = g.devices[size_t(cycle(i, int(g.devices.size()), dir))];
        if (g_host.setOutputDevice) g_host.setOutputDevice(g.s.game.outputDevice);
        else snd::SoundMgr_SetOutputDevice(g.s.game.outputDevice);
        break;
    }
    case Row::Language: {
        const auto languages = languageOptions();
        const auto selected = std::find_if(languages.begin(), languages.end(), [](const auto& option) {
            return option.first == g.s.game.language;
        });
        const int index = selected == languages.end() ? 0 : int(selected - languages.begin());
        g.s.game.language = languages[cycle(index, int(languages.size()), dir)].first;
        if (g_host.setLanguage) g_host.setLanguage(g.s.game.language);
        else Language_Apply(g.s.game.language);
        break;
    }
    case Row::Lod0: {
        const bool on = !cane::settings::hackpackLod0(g.s);
        g.s.unknown.set("Graphics", cane::settings::kHackpackLod0Key, on ? "On" : "Off");
#if BENTLEY_AGL
        agl::Debug().lod0 = on || std::getenv("BENTLEY_AGL_LOD0");
#endif
        break;
    }
    case Row::Video: case Row::Audio: case Row::Controls: case Row::Keyboard: case Row::Controller: return;
    case Row::ButtonIcons:
        sy.promptStyle = cycle(sy.promptStyle, cane::input::kPromptStyleLast + 1, dir);
        if (g_host.setPromptStyle) g_host.setPromptStyle(sy.promptStyle);
        else ape::Config().promptStyle = sy.promptStyle;
        break;
    }
    if (r == Row::AspectRatio) display::Current().aspectMode = sy.aspectMode;
    if (r == Row::WindowMode || r == Row::VSync || r == Row::FrameRate || r == Row::HudPlacement) {
        display::Options o = display::Current();
        o.windowMode = sy.windowMode, o.vsync = sy.vsyncEnabled != 0, o.frameRate = sy.frameRate, o.hudPlacement = g.s.hudPlacement;
        display::Load(o);
        display::Apply(hostWindow());
    }
#if BENTLEY_AGL
    if (r == Row::EdgeSmoothing) agl::SetDefaultAntiAlias(edgeOn() ? agl::AntiAlias::Morphological : agl::AntiAlias::Off);
#endif
    if (r == Row::Resolution || r == Row::Upscaling || r == Row::UpscalePreset || r == Row::UpscaleSharpness || r == Row::Msaa) applyDisplay();
    g.dirty = true;
    ape::TraceCall("MoreSettings_Set", "%d %s", int(r), valueText(r).c_str());
}

void fitText(gui::Widget& label, float scale, float maxWidth) {
    float width = 0, height = 0;
    gui::Label_Measure(label, &width, &height);
    label.scale[0] = label.scale[1] = std::min(scale, maxWidth / std::max(1.0f, width));
}

void refresh() {
    for (const RowDef& d : kRows) {
        gui::Widget* v = find(g.page + ".Menu." + d.id);
        if (!v || !v->visible) continue;
        const std::string value = valueText(d.row);
        v->SetString(value);
        fitText(*v, kValueScale * g.rowScale, kValueRight - v->position[0]);
        for (const char* arrow : {"SelectL", "SelectR"})
            if (gui::Widget* a = v->Child(arrow)) a->SetVisible(g.focus == d.id && !value.empty());
    }
}

void save() {
    if (!g.dirty) return;
    // (the file read again first: the Options page's own values or the launcher's changes since are kept)
    const std::string userDir = hostUserDir();
    const auto dir = cane::path(userDir);
    cane::settings::HackpackSettings now;
    loadSettings(userDir, now);
    now.system.windowMode = g.s.system.windowMode;
    now.system.vsyncEnabled = g.s.system.vsyncEnabled;
    now.system.aspectMode = g.s.system.aspectMode;
    now.system.frameRate = g.s.system.frameRate;
    now.system.renderer = g.s.system.renderer;
    now.system.promptStyle = g.s.system.promptStyle;
    now.hudPlacement = g.s.hudPlacement;
    now.game.outputDevice = g.s.game.outputDevice;
    now.game.language = g.s.game.language;
    now.unknown.set("Graphics", "Edge Smoothing", edgeOn() ? "Morphological" : "Off");
    if (const auto* lod = g.s.unknown.find("Graphics", cane::settings::kHackpackLod0Key))
        now.unknown.set("Graphics", cane::settings::kHackpackLod0Key, *lod);
    if (const auto* mode = g.s.unknown.find("Spark Runner", "Tilt Input"))
        now.unknown.set("Spark Runner", "Tilt Input", *mode);
    now.system.internalResolutionHeight = g.s.system.internalResolutionHeight;
    now.system.msaaEnabled = g.s.system.msaaEnabled;
    now.system.msaaSamples = g.s.system.msaaSamples;
    now.upscale = g.s.upscale;
    for (int i = 0; i < 16; ++i) {
        now.system.keyboardBindings[i] = g.s.system.keyboardBindings[i];
        now.system.gamepadBindings[i] = g.s.system.gamepadBindings[i];
    }
    const bool ok = userDir.empty() ? false : g_host.saveSettings ? g_host.saveSettings(userDir, now) : cane::settings::saveHackpack(dir, now);
    g.dirty = !ok;
    ape::TraceCall("MoreSettings_Save", "%d", ok ? 1 : 0);
}

// the page's last own row's y (the More Settings row goes 70 below it)
float lastRowY(gui::Widget* data) {
    float y = 0;
    for (auto& c : data->children)
        if (c->takeFocus && c->name != kPcRow && c->name.rfind("Pc", 0) != 0) y = std::max(y, c->position[1]);
    return y;
}
// ---------------------------------------------------------------- the Keyboard Controls page
std::string keyLabel(int i) { return "PcKey" + std::string(i < 10 ? "0" : "") + std::to_string(i); }

void setPcRowsShown(bool on) {
    for (const RowDef& d : kRows) {
        const bool shown = on && rowShown(d);
        if (gui::Widget* l = find(g.page + ".Data." + d.id)) l->SetVisible(shown);
        if (gui::Widget* v = find(g.page + ".Menu." + d.id)) v->SetVisible(shown);
    }
}
void setKeyRowsShown(bool on) {
    for (int i = 0; i < 16; ++i) {
        if (gui::Widget* l = find(g.page + ".Data." + keyLabel(i))) l->SetVisible(on);
        if (gui::Widget* v = find(g.page + ".Menu." + keyLabel(i))) v->SetVisible(on);
    }
}
std::string bindingName(int i) {
    using namespace cane::input;
    const auto& system = g.s.system;
    if (!g.controllerKeys) return cane::settings::names::nameOf(cane::settings::names::keys(), system.keyboardBindings[i]);
    const int binding = system.gamepadBindings[i];
    const auto family = tracker().family();
    const auto button = fromGlfwBinding(binding);
    if (family != Family::Keyboard && button != Button::Count) return buttonLabel(button, family);
    return cane::settings::names::nameOf(cane::settings::names::padButtons(), binding);
}
void keysRefresh() {
    for (int i = 0; i < 16; ++i)
        if (gui::Widget* v = find(g.page + ".Menu." + keyLabel(i))) {
            const std::string value = g.capture == i ? "..." : bindingName(i);
            if (v->string != value) {
                v->SetString(value);
                fitText(*v, 0.7f, i < 8 ? 180.0f : 142.0f);
            }
            for (const char* arrow : {"SelectL", "SelectR"})
                if (gui::Widget* a = v->Child(arrow)) a->SetVisible(false);
        }
}
// the rows in column order (the left column's eight, then the right's), whatever their y
void keysNav(gui::MenuNav& nav, int focus) {
    nav.focus = 0;
    nav.Build(find(g.page + ".Data"));
    std::stable_sort(nav.items.begin(), nav.items.end(), [](gui::Widget* a, gui::Widget* b) { return a->name < b->name; });
    nav.SetFocus(focus, true);
}
void keysOpen(gui::MenuNav& nav, bool controller) {
    gui::Widget* data = find(g.page + ".Data");
    gui::Widget* menu = find(g.page + ".Menu");
    gui::Widget* labelTmpl = data ? data->Child(g_host.rowTemplate) : nullptr;
    gui::Widget* valueTmpl = menu ? menu->Child(g_host.rowTemplate) : nullptr;
    if (!data || !menu || !labelTmpl || !valueTmpl) return;
    setPcRowsShown(false);
    for (int i = 0; i < 16; ++i) {
        const int col = i / 8, row = i % 8;
        gui::Widget* l = data->Child(keyLabel(i));
        if (!l) l = gui::Gui_CloneChild(*labelTmpl, data, keyLabel(i));
        gui::Widget* v = menu->Child(keyLabel(i));
        if (!v) v = gui::Gui_CloneChild(*valueTmpl, menu, keyLabel(i));
        // (two columns in the page's width: the labels and keys smaller than the Options page's rows)
        l->SetString(kKeyNames[i]), l->position[0] = col ? 60.0f : -390.0f, l->position[1] = row * rowSpacing(), l->focused = false;
        fitText(*l, 0.85f, col ? 174.0f : 190.0f);
        v->position[0] = col ? 253.0f : -175.0f;
        v->position[1] = row * rowSpacing();
        v->wrap = 2000;
    }
    setKeyRowsShown(true);
    g.keys = true;
    g.controllerKeys = controller;
    g.capture = -1;
    if (gui::Widget* h = find(g.page + ".Header.Msg"))
        h->SetString(Text(controller ? Txt::ControllerControls : Txt::KeyboardControls));
    keysNav(nav, 0);
    keysRefresh();
}
void showSection(gui::MenuNav& nav, Section section, const char* focus = "");

void keysClose(gui::MenuNav& nav) {
    setKeyRowsShown(false);
    g.keys = false;
    g.capture = -1;
    showSection(nav, Section::Controls, g.controllerKeys ? "PcController" : "PcKeyboard");
}
// the first key or mouse button pressed (after every key was let go), or -1; Escape cancels (-2)
int pollKey() {
    GLFWwindow* w = hostWindow();
    if (!w) return -1;
    bool any = false;
    int got = -1;
    for (int k = GLFW_KEY_SPACE; k <= GLFW_KEY_LAST; ++k)
        if (glfwGetKey(w, k) == GLFW_PRESS) {
            any = true;
            if (got < 0) got = k;
        }
    for (int b = 0; b < cane::settings::kMouseButtonCount; ++b)
        if (glfwGetMouseButton(w, b) == GLFW_PRESS) {
            any = true;
            if (got < 0) got = cane::settings::kMouseBindingBase + b;
        }
    if (!g.captureArmed) {
        if (!any) g.captureArmed = true;
        return -1;
    }
    if (got == GLFW_KEY_ESCAPE) return -2;
    return got;
}
int pollController() {
    if (auto* w = hostWindow(); w && glfwGetKey(w, GLFW_KEY_ESCAPE) == GLFW_PRESS) return -2;
    bool connected = false;
    const int binding = g_host.padBinding ? g_host.padBinding(&connected) : ape::PadPhysicalBinding();
    if (!g_host.padBinding) connected = ape::PadPhysicalConnected();
    if (!g.captureArmed) {
        g.captureArmed = connected && binding < 0;
        return -1;
    }
    return binding;
}

bool keysUpdate(gui::MenuNav& nav, float dt, uint32_t pressed, uint32_t held) {
    if (g.capture >= 0) {
        g.captureTime -= dt;
        int binding = -2;
        if (g.captureTime > 0) {
            if (g.controllerKeys) binding = pollController();
            else if (!(g.captureArmed && (pressed & ape::Pad_Circle))) binding = pollKey();
        }
        if (binding == -1) return false;
        if (binding >= 0) {
            auto& system = g.s.system;
            const int action = g.capture;
            if (g.controllerKeys) {
                // Swap an occupied button so a remap keeps both actions available.
                for (int i = 0; i < 16; ++i)
                    if (i != action && system.gamepadBindings[i] == binding)
                        system.gamepadBindings[i] = system.gamepadBindings[action];
                system.gamepadBindings[action] = binding;
                if (!g_host.setBindings)
                    std::copy(std::begin(system.gamepadBindings), std::end(system.gamepadBindings), ape::Config().gamepadBindings);
            } else {
                system.keyboardBindings[action] = binding;
                if (!g_host.setBindings) ape::Config().keyboardBindings[action] = binding;
            }
            if (g_host.setBindings) g_host.setBindings(system.keyboardBindings, system.gamepadBindings);
            g.dirty = true;
            save();
            play(".PauseMenu_Select");
            ape::TraceCall(g.controllerKeys ? "MoreSettings_Pad" : "MoreSettings_Key", "%s %d", kKeyNames[action], binding);
        } else {
            play(".PauseMenu_Back");
        }
        g.capture = -1;
        g.captureArmed = false;
        g.keyCooldown = 0.25f;
        keysRefresh();
        return false;
    }
    keysRefresh();
    if (g.keyCooldown > 0) {
        g.keyCooldown -= dt;
        return false;
    }
    const int r = nav.Update(dt, held, pressed);
    if (r == 2) {
        play(".PauseMenu_Back");
        play(".TurnPage");
        keysClose(nav);
        return false;
    }
    if ((pressed & (ape::Pad_Left | ape::Pad_Right)) && !nav.items.empty()) {
        nav.SetFocus((nav.focus + 8) % int(nav.items.size()));
        play(".PauseMenu_Scroll");
    }
    if (r == 1 && !nav.items.empty()) {
        play(".PauseMenu_Select");
        g.capture = nav.focus;
        g.captureTime = 6.0f;
        g.captureArmed = false;
        keysRefresh();
    }
    return false;
}
// the page's rows (cloned once from the Options page's Vibration label / switch) laid out top down: the shown ones 45
// apart, or closer and a little smaller when more than nine are shown (the upscaler's rows), within the same height;
// the focus kept on its row (nav rebuilt)
void layoutRows(gui::MenuNav& nav) {
    gui::Widget* data = find(g.page + ".Data");
    gui::Widget* menu = find(g.page + ".Menu");
    if (!data || !menu) return;
    gui::Widget* labelTmpl = data->Child(g_host.rowTemplate);
    gui::Widget* valueTmpl = menu->Child(g_host.rowTemplate);
    int count = 0;
    for (const RowDef& d : kRows) count += rowShown(d) ? 1 : 0;
    const float spacing = count > 1 ? std::min(rowSpacing(), rowsHeight() / float(count - 1)) : rowSpacing();
    g.rowScale = std::max(0.75f, spacing / rowSpacing());
    const float valueX = g.section == Section::Controls ? kControlsValueX : kValueX;
    float y = 0;
    for (const RowDef& d : kRows) {
        const bool shown = rowShown(d);
        const bool audioDevice = d.row == Row::AudioOutput;
        gui::Widget* l = data->Child(d.id);
        if (!l && labelTmpl) l = gui::Gui_CloneChild(*labelTmpl, data, d.id), l->focused = false;
        gui::Widget* v = menu->Child(d.id);
        if (!v && valueTmpl) v = gui::Gui_CloneChild(*valueTmpl, menu, d.id);
        if (l) {
            const float base = labelTmpl && labelTmpl->scale[0] > 0 ? labelTmpl->scale[0] : 1.0f;
            l->SetString(rowLabel(d)), l->position[1] = y, l->SetVisible(shown), l->wrap = std::max(l->wrap, 1000.0f);
            const float width = (d.section == Section::Root && d.row != Row::Language) || audioDevice ? 700.0f : valueX - l->position[0] - 60.0f;
            fitText(*l, base * g.rowScale, width);
        }
        if (v) {
            // Audio Output has its own line so the system's full device name can use the panel's width.
            v->position[0] = audioDevice ? kAudioValueX : valueX;
            v->position[1] = audioDevice ? y + rowSpacing() * 1.25f : y;
            v->SetVisible(shown);
            v->wrap = 0;
        }
        if (shown) y += spacing;
    }
    if (!nav.items.empty() || g.open) {
        const std::string keep = g.focus;
        nav.focus = 0;
        nav.Build(data);
        for (size_t i = 0; i < nav.items.size(); ++i)
            if (nav.items[i]->name == keep) nav.SetFocus(int(i), true);
    }
}

void showSection(gui::MenuNav& nav, Section section, const char* focus) {
    static const Txt titles[] = {Txt::MoreSettings, Txt::VideoSettings, Txt::AudioSettings, Txt::Controls};
    g.section = section;
    g.focus = focus;
    const char* title = Text(titles[int(section)]);
    if (gui::Widget* header = find(g.page + ".Header.Msg")) header->SetString(title);
    layoutRows(nav);
    if (!nav.items.empty()) g.focus = nav.items[size_t(nav.focus)]->name;
    refresh();
    ape::TraceCall("MoreSettings_Page", "%s @%d", title, ape::Frame());
}
} // namespace

void SetHost(const Host& host) { g_host = host; }
const Host& GetHost() { return g_host; }

const char* Text(Txt t) {
    const int i = int(t);
    if (i < 0 || i >= int(Txt::Count)) return "";
    return kText[i][langColumn()];
}

std::string ExitLabel() { return Text(quitToLauncher() ? Txt::QuitLauncher : Txt::ExitGame); }

gui::Widget* EnsureExitRow(gui::Widget* menu, const char* tmplName, float y) {
    if (!menu) return nullptr;
    gui::Widget* w = menu->Child("ExitGame");
    if (!w) {
        gui::Widget* t = menu->Child(tmplName);
        if (!t) return nullptr;
        w = gui::Gui_CloneChild(*t, menu, "ExitGame");
        w->wrap = std::max(w->wrap, 1000.0f);   // (one line, as the other rows)
        w->focused = false;
    }
    w->position[1] = y;
    w->SetString(ExitLabel());
    return w;
}

void ShowExitPrompt() {
    Hud_Show("Prompt");
    if (gui::Widget* d = gui::Gui_Find("Common.3DElements.Prompt.Desc.Text.Msg")) d->SetString(Text(Txt::QuitConfirm));
    if (gui::Widget* b = gui::Gui_Find("Common.3DElements.Prompt.Button.Text.Msg")) b->SetString("$BUTTON_X $STR_YES $BUTTON_CIRCLE $STR_NO");
}

void ExitGame() {
    ape::TraceCall("ExitGame", "@%d", ape::Frame());
    if (GLFWwindow* w = hostWindow()) glfwSetWindowShouldClose(w, GLFW_TRUE);
}

void EnsureMoreRow(const std::string& page) {
    gui::Widget* data = find(page + ".Data");
    if (!data) return;
    gui::Widget* row = data->Child(kPcRow);
    if (!row) {
        gui::Widget* t = data->Child(g_host.moreTemplate);
        if (!t) return;
        row = gui::Gui_CloneChild(*t, data, kPcRow);
        row->focused = false;
    }
    row->SetString(Text(Txt::MoreSettings));
    row->position[1] = lastRowY(data) + g_host.moreStep;
    row->SetVisible(!g.open);
}

void MorePage_Open(const std::string& page, gui::MenuNav& nav) {
    g = Page{};
    g.open = true;
    g.page = page;
    loadSettings(hostUserDir(), g.s);
    g.s.system.internalResolutionHeight = std::min(g.s.system.internalResolutionHeight, ape::display::kMaxInternalHeight);
#if !defined(__ANDROID__) && !defined(__SWITCH__)
    const cane::audio::DeviceList list = cane::audio::listDevices();
#else
    const cane::audio::DeviceList list;   // (the system's output: no device row)
#endif
    g.devicesShown = list.available && !ape::Headless();
    if (std::getenv("SAFEHOUSE_FAKE_AUDIO_DEVICES")) g.devicesShown = list.available;
    if (g.devicesShown) g.devices = cane::audio::deviceChoices(list.outputs, g.s.game.outputDevice);
    gui::Widget* data = find(page + ".Data");
    gui::Widget* menu = find(page + ".Menu");
    if (!data || !menu) return;
    // the page's own rows and values out of the way (their visibility kept for the way back)
    for (gui::Widget* f : {data, menu})
        for (auto& c : f->children)
            if (c->name.rfind("Pc", 0) != 0) g.hidden.emplace_back(c.get(), c->visible), c->SetVisible(false);
    if (gui::Widget* row = data->Child(kPcRow)) row->SetVisible(false);
    if (gui::Widget* h = find(page + ".Header.Msg")) g.header = h->string;
    pageSounds();
    showSection(nav, Section::Root);
    ape::TraceCall("MoreSettings", "open @%d", ape::Frame());
}

bool MorePage_IsOpen() { return g.open; }

bool MorePage_Update(gui::MenuNav& nav, float dt, uint32_t pressed, uint32_t held) {
    if (!g.open) return true;
    if (g.keys) return keysUpdate(nav, dt, pressed, held);
    const int r = nav.Update(dt, held, pressed);
    if (r == 2) {
        play(".PauseMenu_Back");
        play(".TurnPage");
        if (g.section != Section::Root) {
            const char* focus = g.section == Section::Video ? "PcVideo" : g.section == Section::Audio ? "PcAudio" : "PcControls";
            showSection(nav, Section::Root, focus);
            return false;
        }
        save();
        for (auto& [w, vis] : g.hidden) w->SetVisible(vis);
        setPcRowsShown(false);
        setKeyRowsShown(false);
        if (gui::Widget* h = find(g.page + ".Header.Msg")) h->SetString(g.header);
        if (gui::Widget* pc = find(g.page + ".Data." + kPcRow)) pc->SetVisible(true);
        g.open = false;
        ape::TraceCall("MoreSettings", "close @%d", ape::Frame());
        return true;
    }
    const std::string row = nav.items.empty() ? std::string() : nav.items[size_t(nav.focus)]->name;
    if (row != g.focus) g.focus = row, refresh();
    if (g.section == Section::Root && row != "PcLanguage") {
        if (r == 1 && !row.empty()) {
            pageSounds();
            showSection(nav, row == "PcVideo" ? Section::Video : row == "PcAudio" ? Section::Audio : Section::Controls);
        }
        return false;
    }
    if (row == "PcKeyboard" || row == "PcController") {
        if (r == 1) {
            pageSounds();
            keysOpen(nav, row == "PcController");
        }
        return false;
    }
    const int dir = (pressed & ape::Pad_Right) ? 1 : (pressed & ape::Pad_Left) ? -1 : r == 1 ? 1 : 0;
    if (dir)
        for (const RowDef& d : kRows)
            if (row == d.id) {
                change(d.row, dir);
                play(g.dirty ? ".PauseMenu_Toggle" : ".PauseMenu_Negative");
                save();
                if (d.row == Row::Language) {
                    showSection(nav, g.section, d.id);
                } else if (d.row == Row::Upscaling) {
                    layoutRows(nav);
                }
                refresh();
                break;
            }
    return false;
}

} // namespace game::qol
