// See porttext.h.

#include "porttext.h"
#include "langstore.h"
#include "region.h"

#include "pcinput.h"
#include "../platform/sly2_action_bindings.h"
#include "../platform/system_settings.h"

#include <GLFW/glfw3.h>

#include <cstdint>
#include <cstdlib>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <map>
#include <mutex>
#include <string>

namespace
{
// The columns are the game's language order (region.h LANGUAGE): English, French, Italian, German, Spanish, Dutch,
// Portuguese, Danish, Finnish, Norwegian, Swedish, Japanese, Korean. English is the port's original text (the USA disc).
// G: the game's own words (its text in that language: the menus' On / Off 0x48 / 0x49 / 0x51 / 0x52, the Binocucom
// 0x2AC, the "Operation:" job names, a job 0x6B / 0x138); P: ours. The French text says "tu" and puts a space before
// a colon, as the game's does; the Japanese text uses the game's ASCII ':' and "(O)ボタン:" button style; the Korean
// text the Korean disc's words (켜짐 / 꺼짐, 작업 for a job, 바이노큐컴, 보물) and only syllables its fonts can compose
// (their jamo lack the finals ㄽ ㄾ ㄿ ㅋ).
constexpr int CLANG = 13;
struct ROW
{
    PTX ptx;
    const char* asz[CLANG];
};

// clang-format off
constexpr ROW s_arow[] = {
    // G: the game's separators
    {PTX_Sep, {": ", " : ", ": ", ": ", ": ", ": ", ": ", ": ", ": ", ": ", ": ", ":", ": "}},
    {PTX_GlyphSep, {": ", " : ", ": ", ": ", ": ", ": ", ": ", ": ", ": ", ": ", ": ", "ボタン:", " : "}},
    {PTX_ListFirst, {" ", " ", " ", " ", " ", " ", " ", " ", " ", " ", " ", "", " "}},
    {PTX_ListSep, {", ", ", ", ", ", ", ", ", ", ", ", ", ", ", ", ", ", ", ", ", ", "、", ", "}},
    {PTX_ListEnd, {".", ".", ".", ".", ".", ".", ".", ".", ".", ".", ".", "。", "."}},
    // G: the menus' On / Off (gender-neutral forms: Spanish and Portuguese use the Binocucom option's Sí / No;
    // P: the Finnish Päällä / Pois, the game's "Käytössä / Pois käytöstä" too long for the wheel)
    {PTX_On, {"On", "Oui", "Sì", "Ein", "Sí", "aan", "Sim", "Til", "Päällä", "På", "På", "オン", "켜짐"}},
    {PTX_Off, {"Off", "Non", "No", "Aus", "No", "uit", "Não", "Fra", "Pois", "Av", "Av", "オフ", "꺼짐"}},

    // P: the display options
    {PTX_AspectRatio, {"Aspect Ratio", "Format d'image", "Formato", "Seitenverhältnis", "Proporción",
        "Beeldverhouding", "Proporção do ecrã", "Billedformat", "Kuvasuhde", "Bildeformat", "Bildformat", "アスペクト比",
        "화면 비율"}},
    {PTX_FitToScreen, {"Fit to Screen", "Adapter à l'écran", "Adatta allo schermo", "Bildschirmfüllend",
        "Ajustar a la pantalla", "Schermvullend", "Ajustar ao ecrã", "Tilpas til skærmen", "Sovita näyttöön",
        "Tilpass skjermen", "Anpassa till skärmen", "画面に合わせる", "화면에 맞춤"}},
    {PTX_Resolution, {"Resolution", "Résolution", "Risoluzione", "Auflösung", "Resolución", "Resolutie", "Resolução",
        "Opløsning", "Resoluutio", "Oppløsning", "Upplösning", "解像度", "해상도"}},
    {PTX_Native, {"Native", "Native", "Nativa", "Nativ", "Nativa", "Native", "Nativa", "Original", "Natiivi",
        "Original", "Original", "ネイティブ", "네이티브"}},
    {PTX_FrameRate, {"Frame Rate", "Fréquence d'images", "Frequenza fotogrammi", "Bildrate", "Velocidad de fotogramas",
        "Framerate", "Taxa de fotogramas", "Billedhastighed", "Kuvataajuus", "Bildefrekvens", "Bildfrekvens",
        "フレームレート", "프레임 속도"}},
    {PTX_WindowMode, {"Window Mode", "Mode d'affichage", "Modalità finestra", "Fenstermodus", "Modo de ventana",
        "Venstermodus", "Modo de janela", "Vinduestilstand", "Ikkunatila", "Vindusmodus", "Fönsterläge",
        "ウィンドウモード", "창 모드"}},
    {PTX_Windowed, {"Windowed", "Fenêtré", "In finestra", "Fenster", "Ventana", "Venster", "Janela", "Vindue",
        "Ikkuna", "Vindu", "Fönster", "ウィンドウ", "창"}},
    {PTX_Borderless, {"Borderless", "Sans bordure", "Senza bordi", "Randlos", "Sin bordes", "Randloos", "Sem margens",
        "Uden kant", "Reunaton", "Rammeløs", "Kantlöst", "ボーダーレス", "테두리 없음"}},
    {PTX_Fullscreen, {"Fullscreen", "Plein écran", "Schermo intero", "Vollbild", "Pantalla completa",
        "Volledig scherm", "Ecrã inteiro", "Fuld skærm", "Koko näyttö", "Fullskjerm", "Helskärm", "フルスクリーン", "전체 화면"}},
    {PTX_VSync, {"VSync", "VSync", "VSync", "VSync", "VSync", "VSync", "VSync", "VSync", "VSync", "VSync", "VSync",
        "VSync", "수직 동기화"}},
    {PTX_DrawDistance, {"Draw Distance", "Distance d'affichage", "Distanza visiva", "Sichtweite",
        "Distancia de dibujado", "Zichtafstand", "Distância de visualização", "Tegneafstand", "Piirtoetäisyys",
        "Tegneavstand", "Ritavstånd", "ドローディスタンス", "가시 거리"}},

    // P: the pause menu's entry, the options' pages (the game's "Quit Game" verbs: Quitter, Esci, beenden, Salir, ...)
    {PTX_ExitToDesktop, {"Exit to Desktop", "Quitter vers le bureau", "Esci al desktop", "Zurück zum Desktop",
        "Salir al escritorio", "Afsluiten naar bureaublad", "Sair para o ambiente de trabalho",
        "Afslut til skrivebordet", "Poistu työpöydälle", "Avslutt til skrivebordet", "Avsluta till skrivbordet",
        "デスクトップに戻る", "바탕 화면으로 나가기"}},
    {PTX_DisplayOptions, {"Display Options...", "Options d'affichage...", "Opzioni video...", "Anzeigeoptionen...",
        "Opciones de pantalla...", "Weergaveopties...", "Opções de visualização...", "Skærmindstillinger...",
        "Näyttöasetukset...", "Skjerminnstillinger...", "Bildskärmsalternativ...", "画面設定", "화면 설정..."}},
    {PTX_ControlsAndPrompts, {"Controls and Prompts...", "Commandes et icônes...", "Controlli e icone...",
        "Steuerung und Symbole...", "Controles e iconos...", "Besturing en symbolen...", "Controlos e ícones...",
        "Styring og ikoner...", "Ohjaimet ja kuvakkeet...", "Kontroller og ikoner...", "Kontroller och ikoner...",
        "操作とボタン表示", "조작과 버튼 표시..."}},

    // P: the controls options (G: the Binocucom's name in each language, text 0x2AC)
    {PTX_ButtonIcons, {"Button Icons", "Icônes", "Icone", "Symbole", "Iconos", "Symbolen", "Ícones", "Knapikoner",
        "Kuvakkeet", "Ikoner", "Knappikoner",
        "ボタンアイコン", "버튼 아이콘"}},
    {PTX_Auto, {"Auto", "Auto", "Automatico", "Automatisch", "Automático", "Automatisch", "Automático", "Automatisk",
        "Automaattinen", "Automatisk", "Automatiskt", "自動", "자동"}},
    {PTX_OriginalPsIcons, {"Original PlayStation Icons", "Icônes PlayStation d'origine", "Icone PlayStation originali",
        "Original-PlayStation-Symbole", "Iconos originales de PlayStation", "Originele PlayStation-symbolen",
        "Ícones originais da PlayStation", "Originale PlayStation-ikoner", "Alkuperäiset PS-kuvakkeet",
        "Originale PlayStation-ikoner", "Ursprungliga PlayStation-ikoner", "PlayStationのオリジナルアイコン", "원래 PlayStation 아이콘"}},
    {PTX_InstantSkip, {"Instant Skip Cutscenes", "Saut direct des cinématiques", "Salto immediato dei filmati",
        "Szenen sofort überspringen", "Saltar escenas al instante", "Filmpjes direct overslaan",
        "Saltar cenas de imediato", "Spring sekvenser over straks", "Ohita välianimaatiot heti",
        "Hopp over sekvenser straks", "Hoppa över sekvenser direkt", "ムービーをすぐスキップ", "동영상 바로 건너뛰기"}},
    {PTX_MouseCamera, {"Mouse Camera", "Caméra à la souris", "Telecamera col mouse", "Kamera mit Maus",
        "Cámara con ratón", "Camera met muis", "Câmara com o rato", "Kamera med mus", "Kamera hiirellä",
        "Kamera med mus", "Kamera med mus", "マウスでカメラ操作", "마우스 카메라"}},
    {PTX_MouseSensitivity, {"Mouse Sensitivity", "Sensibilité de la souris", "Sensibilità del mouse",
        "Mausempfindlichkeit", "Sensibilidad del ratón", "Muisgevoeligheid", "Sensibilidade do rato",
        "Musens følsomhed", "Hiiren herkkyys", "Musefølsomhet", "Muskänslighet", "マウス感度", "마우스 감도"}},
    {PTX_MouseAimSensitivity, {"Mouse Aim Sensitivity", "Sensibilité de visée (souris)", "Sensibilità mira (mouse)",
        "Zielempfindlichkeit (Maus)", "Sensibilidad de mira (ratón)", "Muisgevoeligheid bij richten",
        "Sensibilidade de mira (rato)", "Musens følsomhed ved sigte", "Hiiren herkkyys tähdätessä",
        "Musefølsomhet ved sikting", "Muskänslighet vid sikte", "ねらう時のマウス感度", "마우스 조준 감도"}},
    {PTX_MouseWheelZoom, {"Mouse Wheel Zoom", "Zoom à la molette", "Zoom con la rotellina",
        "Zoom mit Mausrad", "Zoom con la rueda", "Zoomen met scrollwiel",
        "Zoom com a roda do rato", "Zoom med rullehjul", "Zoomaus hiiren rullalla",
        "Zoom med musehjul", "Zooma med mushjulet", "ホイールでズーム", "마우스 휠 줌"}},
    {PTX_MouseInMenus, {"Mouse in Menus", "Souris dans les menus", "Mouse nei menu", "Maus in Menüs",
        "Ratón en los menús", "Muis in menu's", "Rato nos menus", "Mus i menuer", "Hiiri valikoissa", "Mus i menyer",
        "Mus i menyer", "メニューでマウスを使う", "메뉴에서 마우스 사용"}},
    {PTX_MouseAimInHacking, {"Mouse Aim in Hacking", "Visée à la souris (piratage)", "Mira col mouse (hacking)",
        "Mauszielen beim Hacken", "Apuntar con ratón (hackeo)", "Richten met muis bij hacken",
        "Mira com o rato (pirataria)", "Sigt med mus ved hacking", "Hiiritähtäys hakkeroinnissa",
        "Sikt med mus ved hacking", "Sikta med mus vid hackning", "ハッキング中のマウス操作", "해킹에서 마우스 조준"}},
    {PTX_KeyboardMapping, {"Keyboard Mapping...", "Configuration du clavier...", "Configurazione tastiera...",
        "Tastaturbelegung...", "Asignación de teclas...", "Toetsenbordindeling...", "Configuração do teclado...",
        "Tastaturtildeling...", "Näppäimistön määritys...", "Tastaturoppsett...", "Tangentbordsinställning...",
        "キーボード設定", "키보드 설정..."}},
    {PTX_ResetKeyboardMapping, {"Reset Keyboard Mapping", "Réinitialiser le clavier", "Ripristina la tastiera",
        "Tastaturbelegung zurücksetzen", "Restablecer teclas", "Toetsenbordindeling herstellen", "Repor o teclado",
        "Nulstil tastaturtildeling", "Palauta näppäimistön oletukset", "Tilbakestill tastaturoppsett",
        "Återställ tangentbordet", "キーボード設定を元に戻す", "키보드 설정 초기화"}},

    // P: the keyboard mapping's rows (the PS2 buttons: the Japanese with the game's icons, as its own text names them)
    {PTX_MoveForward, {"Move Forward", "Avancer", "Avanti", "Vorwärts", "Avanzar", "Vooruit", "Avançar", "Fremad",
        "Eteenpäin", "Fremover", "Framåt", "前へ移動", "앞으로 이동"}},
    {PTX_MoveBack, {"Move Back", "Reculer", "Indietro", "Rückwärts", "Retroceder", "Achteruit", "Recuar", "Bagud",
        "Taaksepäin", "Bakover", "Bakåt", "後ろへ移動", "뒤로 이동"}},
    {PTX_MoveLeft, {"Move Left", "Aller à gauche", "Sinistra", "Links", "Izquierda", "Links", "Esquerda", "Venstre",
        "Vasemmalle", "Venstre", "Vänster", "左へ移動", "왼쪽으로 이동"}},
    {PTX_MoveRight, {"Move Right", "Aller à droite", "Destra", "Rechts", "Derecha", "Rechts", "Direita", "Højre",
        "Oikealle", "Høyre", "Höger", "右へ移動", "오른쪽으로 이동"}},
    {PTX_Square, {"Square", "Carré", "Quadrato", "Quadrat", "Cuadrado", "Vierkant", "Quadrado", "Firkant", "Neliö",
        "Firkant", "Fyrkant", "&2S&.ボタン", "&2S&. 버튼"}},
    {PTX_Circle, {"Circle", "Rond", "Cerchio", "Kreis", "Círculo", "Rondje", "Círculo", "Cirkel", "Ympyrä", "Sirkel",
        "Cirkel", "&2O&.ボタン", "&2O&. 버튼"}},
    {PTX_Cross, {"Cross", "Croix", "Croce", "Kreuz", "Cruz", "Kruisje", "Cruz", "Kryds", "Risti", "Kryss", "Kryss",
        "&2X&.ボタン", "&2X&. 버튼"}},
    {PTX_Triangle, {"Triangle", "Triangle", "Triangolo", "Dreieck", "Triángulo", "Driehoek", "Triângulo", "Trekant",
        "Kolmio", "Trekant", "Triangel", "&2T&.ボタン", "&2T&. 버튼"}},
    {PTX_Start, {"Start", "Start", "Start", "Start", "Start", "Start", "Start", "Start", "Start", "Start", "Start",
        "STARTボタン", "START 버튼"}},
    {PTX_Select, {"Select", "Select", "Select", "Select", "Select", "Select", "Select", "Select", "Select", "Select",
        "Select", "SELECTボタン", "SELECT 버튼"}},
    {PTX_CameraLeft, {"Camera Left", "Caméra gauche", "Visuale sinistra", "Kamera links", "Cámara izquierda",
        "Camera links", "Câmara esquerda", "Kamera venstre", "Kamera vasemmalle", "Kamera venstre",
        "Kamera vänster", "カメラ左", "카메라 왼쪽"}},
    {PTX_CameraRight, {"Camera Right", "Caméra droite", "Visuale destra", "Kamera rechts", "Cámara derecha",
        "Camera rechts", "Câmara direita", "Kamera højre", "Kamera oikealle", "Kamera høyre", "Kamera höger",
        "カメラ右", "카메라 오른쪽"}},
    {PTX_CameraUp, {"Camera Up", "Caméra haut", "Visuale su", "Kamera hoch", "Cámara arriba",
        "Camera omhoog", "Câmara cima", "Kamera op", "Kamera ylös", "Kamera opp", "Kamera upp", "カメラ上", "카메라 위"}},
    {PTX_CameraDown, {"Camera Down", "Caméra bas", "Visuale giù", "Kamera runter", "Cámara abajo",
        "Camera omlaag", "Câmara baixo", "Kamera ned", "Kamera alas", "Kamera ned", "Kamera ner", "カメラ下", "카메라 아래"}},
    {PTX_TankLeftTrack, {"Tank: Left Track", "Char : chenille gauche", "Carro: cingolo sinistro", "Panzer: linke Kette",
        "Tanque: oruga izquierda", "Tank: linkerrups", "Tanque: lagarta esquerda", "Tank: venstre bælte",
        "Panssari: vasen tela", "Stridsvogn: venstre belte", "Stridsvagn: vänster band", "戦車：左キャタピラ", "탱크: 왼쪽 궤도"}},
    {PTX_TankRightTrack, {"Tank: Right Track", "Char : chenille droite", "Carro: cingolo destro", "Panzer: rechte Kette",
        "Tanque: oruga derecha", "Tank: rechterrups", "Tanque: lagarta direita", "Tank: højre bælte",
        "Panssari: oikea tela", "Stridsvogn: høyre belte", "Stridsvagn: höger band", "戦車：右キャタピラ", "탱크: 오른쪽 궤도"}},
    {PTX_PressAKey, {"press a key (Esc cancels)", "appuie sur une touche (Échap : annuler)",
        "premi un tasto (Esc annulla)", "Taste drücken (Esc bricht ab)", "pulsa una tecla (Esc cancela)",
        "druk op een toets (Esc annuleert)", "prime uma tecla (Esc cancela)", "tryk på en tast (Esc annullerer)",
        "paina näppäintä (Esc peruuttaa)", "trykk på en tast (Esc avbryter)", "tryck på en tangent (Esc avbryter)",
        "キーを押してください(Escでキャンセル)", "키를 누르세요 (Esc: 취소)"}},

    // P: key and mouse names (the other keys keep their keycaps' names: Enter, Tab, Esc, ...)
    {PTX_KeyUnbound, {"Unbound", "Non assignée", "Non assegnato", "Nicht belegt", "Sin asignar", "Niet toegewezen",
        "Não atribuída", "Ikke tildelt", "Ei määritetty", "Ikke tildelt", "Ej tilldelad", "未設定", "지정 안 됨"}},
    {PTX_KeySpace, {"Space", "Espace", "Spazio", "Leertaste", "Espacio", "Spatiebalk", "Espaço", "Mellemrum",
        "Välilyönti", "Mellomrom", "Mellanslag", "スペース", "스페이스"}},
    {PTX_KeyUp, {"Up Arrow", "Flèche haut", "Freccia su", "Pfeil hoch", "Flecha arriba", "Pijl omhoog",
        "Seta cima", "Pil op", "Nuoli ylös", "Pil opp", "Pil upp", "上キー", "위쪽 화살표"}},
    {PTX_KeyDown, {"Down Arrow", "Flèche bas", "Freccia giù", "Pfeil runter", "Flecha abajo", "Pijl omlaag",
        "Seta baixo", "Pil ned", "Nuoli alas", "Pil ned", "Pil ner", "下キー", "아래쪽 화살표"}},
    {PTX_KeyLeft, {"Left Arrow", "Flèche gauche", "Freccia sinistra", "Pfeil links", "Flecha izquierda", "Pijl links",
        "Seta esquerda", "Pil venstre", "Vasen nuoli", "Pil venstre", "Pil vänster", "左キー", "왼쪽 화살표"}},
    {PTX_KeyRight, {"Right Arrow", "Flèche droite", "Freccia destra", "Pfeil rechts", "Flecha derecha", "Pijl rechts",
        "Seta direita", "Pil højre", "Oikea nuoli", "Pil høyre", "Pil höger", "右キー", "오른쪽 화살표"}},
    // (%s: Shift / Ctrl / Alt)
    {PTX_KeyLeftMod, {"Left %s", "%s gauche", "%s sinistro", "%s links", "%s izquierdo", "Linker %s", "%s esquerdo",
        "Venstre %s", "Vasen %s", "Venstre %s", "Vänster %s", "左%s", "왼쪽 %s"}},
    {PTX_KeyRightMod, {"Right %s", "%s droite", "%s destro", "%s rechts", "%s derecho", "Rechter %s", "%s direito",
        "Højre %s", "Oikea %s", "Høyre %s", "Höger %s", "右%s", "오른쪽 %s"}},
    {PTX_MouseLeft, {"Left Mouse", "Clic gauche", "Tasto sinistro", "Linke Maustaste", "Botón izquierdo",
        "Linkermuisknop", "Botão esquerdo", "Venstre museknap", "Hiiren vasen", "Venstre museknapp",
        "Vänster musknapp", "マウス左", "마우스 왼쪽"}},
    {PTX_MouseRight, {"Right Mouse", "Clic droit", "Tasto destro", "Rechte Maustaste", "Botón derecho",
        "Rechtermuisknop", "Botão direito", "Højre museknap", "Hiiren oikea", "Høyre museknapp", "Höger musknapp",
        "マウス右", "마우스 오른쪽"}},
    {PTX_MouseMiddle, {"Middle Mouse", "Clic central", "Tasto centrale", "Mittlere Maustaste", "Botón central",
        "Middelste muisknop", "Botão do meio", "Midterste knap", "Hiiren keski", "Midtre museknapp",
        "Mittenmusknapp", "マウス中", "마우스 가운데"}},
    {PTX_MouseN, {"Mouse %d", "Souris %d", "Mouse %d", "Maustaste %d", "Ratón %d", "Muisknop %d", "Rato %d",
        "Museknap %d", "Hiiri %d", "Museknapp %d", "Musknapp %d", "マウス%d", "마우스 %d"}},
    {PTX_WheelUp, {"Wheel Up", "Molette haut", "Rotellina su", "Mausrad hoch", "Rueda arriba", "Scrollwiel omhoog",
        "Roda para cima", "Rullehjul op", "Rulla ylös", "Musehjul opp", "Mushjul upp", "ホイール上", "휠 위"}},
    {PTX_WheelDown, {"Wheel Down", "Molette bas", "Rotellina giù", "Mausrad runter", "Rueda abajo",
        "Scrollwiel omlaag", "Roda para baixo", "Rullehjul ned", "Rulla alas", "Musehjul ned", "Mushjul ner",
        "ホイール下", "휠 아래"}},
    {PTX_Mouse, {"Mouse", "Souris", "Mouse", "Maus", "Ratón", "Muis", "Rato", "Mus", "Hiiri", "Mus", "Mus", "マウス", "마우스"}},

    // P: the cutscene skip hint (Circle, as in every region: gameplay keeps the USA buttons)
    {PTX_HoldToSkip, {"Hold &2O&. to skip", "Maintiens &2O&. pour passer", "Tieni premuto &2O&. per saltare",
        "&2O&. halten zum Überspringen", "Mantén &2O&. para saltar", "Houd &2O&. ingedrukt om over te slaan",
        "Mantém &2O&. para saltar", "Hold &2O&. nede for at springe over", "Ohita pitämällä &2O&. pohjassa",
        "Hold &2O&. inne for å hoppe over", "Håll &2O&. för att hoppa över", "&2O&.ボタン長押しでスキップ", "&2O&. 버튼을 길게 눌러 건너뛰기"}},
    {PTX_HoldToSkipNoIcons, {"Hold Circle to skip", "Maintiens Rond pour passer", "Tieni premuto Cerchio per saltare",
        "Kreis halten zum Überspringen", "Mantén Círculo para saltar", "Houd Rondje ingedrukt om over te slaan",
        "Mantém Círculo para saltar", "Hold Cirkel nede for at springe over", "Ohita pitämällä Ympyrää pohjassa",
        "Hold Sirkel inne for å hoppe over", "Håll Cirkel för att hoppa över", "丸ボタン長押しでスキップ", "동그라미 버튼을 길게 눌러 건너뛰기"}},
    {PTX_SafeDialKeyboard, {"Hold %s until the light comes on. Then hold %s, then %s, stopping at each light.",
        "Maintiens %s jusqu'au signal lumineux, puis %s, puis %s, en t'arrêtant à chaque signal.",
        "Tieni premuto %s fino al segnale luminoso, poi %s e infine %s, fermandoti a ogni segnale.",
        "Halte %s bis zum Lichtsignal, dann %s und danach %s. Halte bei jedem Signal an.",
        "Mantén %s hasta que se encienda la luz. Luego usa %s y %s, parando en cada señal.",
        "Houd %s ingedrukt tot het lampje oplicht. Doe hetzelfde met %s en daarna met %s.",
        "Mantém %s até a luz acender. Repete com %s e depois com %s.",
        "Hold %s nede, til lyset tændes. Gentag med %s og derefter %s.",
        "Pidä %s pohjassa, kunnes valo syttyy. Toista näppäimillä %s ja %s.",
        "Hold %s inne til lyset tennes. Gjenta med %s og deretter %s.",
        "Håll nere %s tills lampan tänds. Upprepa med %s och sedan %s.",
        "ランプが点くまで%sを押し続けよう。次に%s、最後に%sを押し続けよう。", "불이 켜질 때까지 %s 키를 누르고 있으세요. 그다음 %s, 마지막으로 %s 키를 불이 켜질 때마다 멈추면서 누르세요."}},

    // P: Replay Jobs (G: the word for a job: Abandon Job 0x6B, Jobs 0x138; the "Operation:" style of the game's
    // operation jobs, Operation: Wet Tiger 0x1BE; the Japanese names an operation "作戦" as its job names do not)
    {PTX_ReplayJobs, {"Replay Jobs", "Rejouer des missions", "Rigioca incarichi", "Aufträge wiederholen",
        "Repetir misiones", "Taken opnieuw spelen", "Repetir tarefas", "Spil job igen", "Pelaa keikkoja uudelleen",
        "Spill oppdrag på nytt", "Spela om uppdrag", "ミッションをリプレイ", "작업 다시 하기"}},
    {PTX_ReplayJob, {"Replay Job", "Rejouer la mission", "Rigioca l'incarico", "Auftrag wiederholen",
        "Repetir misión", "Taak opnieuw spelen", "Repetir a tarefa", "Spil jobbet igen", "Pelaa keikka uudelleen",
        "Spill oppdraget på nytt", "Spela om uppdraget", "リプレイする", "다시 하기"}},
    {PTX_OpHippoDrop, {"Operation: Hippo Drop", "Opération : Hippo-largage", "Operazione Ippo-lancio",
        "Operation: Nilpferd-Abwurf", "Operación: Hipopótamo en picado", "Operatie Nijlpaarddropping",
        "Operação: Hipopótamo em Queda", "Operation: Flodhestedrop", "Operaatio: Virtahepopudotus",
        "Operasjon Flodhestslipp", "Operation Flodhästsläpp", "ヒッポ・ドロップ作戦", "작전명: 하마 투하"}},
    {PTX_ReplayOperation, {"Replay the whole operation in sequence:", "Rejoue toute l'opération dans l'ordre :",
        "Rigioca l'intera operazione in sequenza:", "Spiele die ganze Operation der Reihe nach:",
        "Juega de nuevo toda la operación en orden:", "Speel de hele operatie opnieuw, in volgorde:",
        "Repete a operação inteira por ordem:", "Spil hele operationen igen i rækkefølge:",
        "Pelaa koko operaatio uudelleen järjestyksessä:", "Spill hele operasjonen på nytt i rekkefølge:",
        "Spela om hela operationen i ordning:", "作戦をはじめから順番にリプレイ:", "작전 전체를 순서대로 다시 하기:"}},

    // P: the save / load pages' page indicator (Q4: more slots, paged with L1 / R1; menu.cpp StrSlotPage)
    {PTX_SlotPage, {"Page %d / %d", "Page %d / %d", "Pagina %d / %d", "Seite %d / %d", "Página %d / %d",
        "Pagina %d / %d", "Página %d / %d", "Side %d / %d", "Sivu %d / %d", "Side %d / %d", "Sida %d / %d",
        "ページ%d/%d", "페이지 %d / %d"}},

    // the display options' frame-rate limit: none (R19; the launcher's "Uncapped")
    {PTX_Uncapped, {"Uncapped", "Illimitée", "Illimitata", "Unbegrenzt", "Sin límite", "Onbeperkt", "Ilimitada",
        "Ubegrænset", "Rajoittamaton", "Ubegrenset", "Obegränsad", "無制限", "제한 없음"}},

    // P: the display options' Long Shadows
    {PTX_LongShadows, {"Long Shadows", "Ombres longues", "Ombre lunghe", "Lange Schatten", "Sombras largas",
        "Lange schaduwen", "Sombras longas", "Lange skygger", "Pitkät varjot", "Lange skygger", "Långa skuggor",
        "長い影", "긴 그림자"}},
    // P: Invert Controls... (G: the views' names: the camera of 0x2AC "Move Camera", the Binocucom 0x2AC, the turret of
    // 0x53 "Invert Turret Controls"; the Japanese 反転 of the mouse rows above, ゴーグル / 砲台 of 0x54 / 0x56 there)
    {PTX_InvertControlsPage, {"Invert Controls...", "Commandes inversées...", "Inversione controlli...",
        "Steuerung umkehren...", "Control invertido...", "Besturing omkeren...", "Inverter controlos...",
        "Spejl styring...", "Käänteinen ohjaus...", "Vend kontroller...", "Kasta om kontroller...", "操作の反転", "조작 반전..."}},
    {PTX_PadInvertCameraX, {"Invert Camera X", "Inverser l'axe X de la caméra", "Inverti asse X della visuale",
        "Kamera-X-Achse umkehren", "Invertir eje X de la cámara", "X-as camera omkeren", "Inverter eixo X da Câmara",
        "Spejl kameraets X-akse", "Käänteinen kameran X-akseli", "Vend kameraets X-akse", "Invertera kamerans X-axel",
        "カメラ左右反転", "카메라 좌우 반전"}},
    {PTX_PadInvertCameraY, {"Invert Camera Y", "Inverser l'axe Y de la caméra", "Inverti asse Y della visuale",
        "Kamera-Y-Achse umkehren", "Invertir eje Y de la cámara", "Y-as camera omkeren", "Inverter eixo Y da Câmara",
        "Spejl kameraets Y-akse", "Käänteinen kameran Y-akseli", "Vend kameraets Y-akse", "Invertera kamerans Y-axel",
        "カメラ上下反転", "카메라 상하 반전"}},
    {PTX_MouseInvertCameraX, {"Invert Mouse X (Camera)", "Inverser X souris (caméra)", "Inverti X mouse (visuale)",
        "Maus-X umkehren (Kamera)", "Invertir X ratón (cámara)", "X-as muis omkeren (camera)",
        "Inverter X do rato (Câmara)", "Spejl musens X (kamera)", "Käänteinen hiiren X (kamera)",
        "Vend musens X (kamera)", "Invertera musens X (kamera)", "マウス左右反転(カメラ)", "마우스 좌우 반전 (카메라)"}},
    {PTX_MouseInvertCameraY, {"Invert Mouse Y (Camera)", "Inverser Y souris (caméra)", "Inverti Y mouse (visuale)",
        "Maus-Y umkehren (Kamera)", "Invertir Y ratón (cámara)", "Y-as muis omkeren (camera)",
        "Inverter Y do rato (Câmara)", "Spejl musens Y (kamera)", "Käänteinen hiiren Y (kamera)",
        "Vend musens Y (kamera)", "Invertera musens Y (kamera)", "マウス上下反転(カメラ)", "마우스 상하 반전 (카메라)"}},
    {PTX_MouseInvertBinocX, {"Invert Mouse X (Binocucom)", "Inverser X souris (Binocom)", "Inverti X mouse (Binocom)",
        "Maus-X umkehren (S.-Kom.)", "Invertir X ratón (bino-com)", "X-as muis omkeren (Contactkijker)",
        "Inverter X do rato (Binocucom)", "Spejl musens X (binocucom)", "Käänteinen hiiren X (radiokiikari)",
        "Vend musens X (kikkertwalkie)", "Invertera musens X (binokucom)", "マウス左右反転(ゴーグル)", "마우스 좌우 반전 (바이노큐컴)"}},
    {PTX_MouseInvertBinocY, {"Invert Mouse Y (Binocucom)", "Inverser Y souris (Binocom)", "Inverti Y mouse (Binocom)",
        "Maus-Y umkehren (S.-Kom.)", "Invertir Y ratón (bino-com)", "Y-as muis omkeren (Contactkijker)",
        "Inverter Y do rato (Binocucom)", "Spejl musens Y (binocucom)", "Käänteinen hiiren Y (radiokiikari)",
        "Vend musens Y (kikkertwalkie)", "Invertera musens Y (binokucom)", "マウス上下反転(ゴーグル)", "마우스 상하 반전 (바이노큐컴)"}},
    {PTX_MouseInvertTurretX, {"Invert Mouse X (Turret)", "Inverser X souris (tourelles)", "Inverti X mouse (torrette)",
        "Maus-X umkehren (Geschütz)", "Invertir X ratón (torretas)", "X-as muis omkeren (geschut)",
        "Inverter X do rato (Torre)", "Spejl musens X (skydetårn)", "Käänteinen hiiren X (tykki)",
        "Vend musens X (tårn)", "Invertera musens X (stridstorn)", "マウス左右反転(砲台)", "마우스 좌우 반전 (포탑)"}},
    {PTX_MouseInvertTurretY, {"Invert Mouse Y (Turret)", "Inverser Y souris (tourelles)", "Inverti Y mouse (torrette)",
        "Maus-Y umkehren (Geschütz)", "Invertir Y ratón (torretas)", "Y-as muis omkeren (geschut)",
        "Inverter Y do rato (Torre)", "Spejl musens Y (skydetårn)", "Käänteinen hiiren Y (tykki)",
        "Vend musens Y (tårn)", "Invertera musens Y (stridstorn)", "マウス上下反転(砲台)", "마우스 상하 반전 (포탑)"}},
    {PTX_AutoCameraRotation, {"Automatic Camera Rotation", "Rotation auto caméra", "Rotazione auto telecamera",
        "Automatische Kameradrehung", "Giro automático de cámara", "Automatische camerarotatie",
        "Rotação automática da câmara", "Automatisk kamerarotation", "Kameran automaattikääntö",
        "Automatisk kamerarotasjon", "Automatisk kamerarotation", "カメラ自動回転", "카메라 자동 회전"}},
    // P: display.h fTunnelStick (the dive tunnel at Kaine Island)
    {PTX_TunnelStick, {"Dive Tunnel: Left Stick Swims", "Tunnel : nager au stick gauche", "Tunnel: nuoto con stick sinistro",
        "Tauchtunnel: linker Stick schwimmt", "Túnel: nadar con stick izquierdo", "Duiktunnel: zwemmen met linkerstick",
        "Túnel: nadar com stick esquerdo", "Dykketunnel: venstre stik svømmer", "Tunneli: vasen tatti ui",
        "Dykketunnel: venstre stikke svømmer", "Dyktunnel: vänster spak simmar", "トンネル: 左スティックでおよぐ", "터널: 왼쪽 스틱으로 이동"}},
    {PTX_AdvancedBindings, {"Advanced Input Mapping", "Attribution avancée des commandes", "Assegnazione avanzata comandi",
        "Erweiterte Tastenbelegung", "Asignación avanzada de controles", "Geavanceerde knoptoewijzing",
        "Mapeamento avançado de controlos", "Avanceret knaptildeling", "Laajennettu näppäinkartoitus",
        "Avansert knappetilordning", "Avancerad knapptilldelning", "くわしい操作のわりあて", "고급 입력 설정"}},
    {PTX_ActionBindings, {"Action Bindings...", "Attribuer les commandes...", "Assegna comandi...",
        "Aktionen belegen...", "Asignar acciones...", "Acties toewijzen...", "Atribuir ações...",
        "Tildel handlinger...", "Määritä toiminnot...", "Tilordne handlinger...", "Tilldela åtgärder...", "操作をわりあてる",
        "동작 지정..."}},
    {PTX_ActionKeyboard, {"Keyboard and Mouse...", "Clavier et souris...", "Tastiera e mouse...",
        "Tastatur und Maus...", "Teclado y ratón...", "Toetsenbord en muis...", "Teclado e rato...",
        "Tastatur og mus...", "Näppäimistö ja hiiri...", "Tastatur og mus...", "Tangentbord och mus...", "キーボードとマウス",
        "키보드와 마우스..."}},
    {PTX_ActionController, {"Controller...", "Manette...", "Controller...", "Controller...", "Mando...", "Controller...",
        "Comando...", "Controller...", "Peliohjain...", "Kontroller...", "Handkontroll...", "コントローラ", "컨트롤러..."}},
    {PTX_ResetAdvancedBindings, {"Reset Advanced Input Mapping", "Réinitialiser les commandes", "Ripristina comandi avanzati",
        "Belegung zurücksetzen", "Restablecer controles avanzados", "Standaardbesturing herstellen",
        "Repor controlos avançados", "Nulstil avanceret styring", "Palauta toimintojen oletukset",
        "Tilbakestill avanserte kontroller", "Återställ avancerade kontroller", "わりあてをもどす", "고급 입력 설정 초기화"}},
    {PTX_CaptureAction, {"Press input (Esc: cancel, Del: clear)", "Appuie (Échap : annuler, Suppr : effacer)",
        "Premi un comando (Esc: annulla, Canc: cancella)", "Eingabe (Esc: Abbruch, Entf: löschen)",
        "Pulsa (Esc: cancelar, Supr: borrar)", "Druk (Esc: annuleren, Del: wissen)",
        "Prime (Esc: cancelar, Del: limpar)", "Tryk (Esc: annuller, Del: ryd)", "Paina (Esc: peruuta, Del: poista)",
        "Trykk (Esc: avbryt, Del: fjern)", "Tryck (Esc: avbryt, Del: rensa)", "ボタンをおす (Esc:やめる、Del:けす)",
        "입력하세요 (Esc: 취소, Del: 지우기)"}},
    // P: the Remap page (remappage.h; 2026-11-10)
    {PTX_Trophies, {"Trophies", "Trophées", "Trofei", "Trophäen", "Trofeos", "Trofeeën", "Troféus", "Trofæer",
        "Palkinnot", "Trofeer", "Troféer", "トロフィー", "트로피"}},   // (the Trophies page, trophies.h)
    {PTX_RemapPage, {"Remap Controls...", "Réattribuer les commandes...", "Riassegna i comandi...", "Steuerung belegen...",
        "Reasignar controles...", "Besturing toewijzen...", "Reatribuir controlos...", "Tildel styring...",
        "Määritä ohjaimet...", "Tilordne kontroller...", "Tilldela kontroller...", "操作のわりあて", "조작 변경..."}},
    {PTX_RemapTitle, {"Remap Controls", "Réattribuer les commandes", "Riassegna i comandi", "Steuerung belegen",
        "Reasignar controles", "Besturing toewijzen", "Reatribuir controlos", "Tildel styring", "Määritä ohjaimet",
        "Tilordne kontroller", "Tilldela kontroller", "操作のわりあて", "조작 변경"}},
    {PTX_RemapAction, {"Action", "Action", "Azione", "Aktion", "Acción", "Actie", "Ação", "Handling", "Toiminto",
        "Handling", "Åtgärd", "アクション", "동작"}},
    {PTX_RemapKeyboard, {"Keyboard / Mouse", "Clavier / souris", "Tastiera / mouse", "Tastatur / Maus", "Teclado / ratón",
        "Toetsenbord / muis", "Teclado / rato", "Tastatur / mus", "Näppäimistö / hiiri", "Tastatur / mus",
        "Tangentbord / mus", "キーボード/マウス", "키보드 / 마우스"}},
    {PTX_RemapController, {"Controller", "Manette", "Controller", "Controller", "Mando", "Controller", "Comando",
        "Controller", "Peliohjain", "Kontroller", "Handkontroll", "コントローラ", "컨트롤러"}},
    {PTX_RemapReset, {"Reset to Defaults", "Valeurs par défaut", "Ripristina predefiniti", "Standard wiederherstellen",
        "Restablecer valores", "Standaard herstellen", "Repor predefinições", "Nulstil til standard", "Palauta oletukset",
        "Tilbakestill til standard", "Återställ standard", "しょきせっていにもどす", "기본값으로 되돌리기"}},
    {PTX_RemapBack, {"Back", "Retour", "Indietro", "Zurück", "Atrás", "Terug", "Voltar", "Tilbage", "Takaisin", "Tilbake",
        "Tillbaka", "もどる", "뒤로"}},
    {PTX_RemapChange, {"Change", "Changer", "Cambia", "Ändern", "Cambiar", "Wijzigen", "Mudar", "Skift", "Vaihda", "Endre",
        "Ändra", "かえる", "변경"}},
    {PTX_RemapClear, {"Clear", "Effacer", "Cancella", "Löschen", "Borrar", "Wissen", "Limpar", "Ryd", "Poista", "Fjern",
        "Rensa", "けす", "지우기"}},
    {PTX_RemapPressKey, {"Press a key or mouse button (Esc: cancel, Del: clear)",
        "Appuie sur une touche ou un bouton de souris (Échap : annuler, Suppr : effacer)",
        "Premi un tasto o un pulsante del mouse (Esc: annulla, Canc: cancella)",
        "Taste oder Maustaste drücken (Esc: Abbruch, Entf: löschen)",
        "Pulsa una tecla o un botón del ratón (Esc: cancelar, Supr: borrar)",
        "Druk op een toets of muisknop (Esc: annuleren, Del: wissen)",
        "Prime uma tecla ou um botão do rato (Esc: cancelar, Del: limpar)",
        "Tryk på en tast eller museknap (Esc: annuller, Del: ryd)",
        "Paina näppäintä tai hiiren painiketta (Esc: peruuta, Del: poista)",
        "Trykk en tast eller museknapp (Esc: avbryt, Del: fjern)",
        "Tryck på en tangent eller musknapp (Esc: avbryt, Del: rensa)", "キーかマウスボタンをおす (Esc:やめる、Del:けす)",
        "키나 마우스 버튼을 누르세요 (Esc: 취소, Del: 지우기)"}},
    {PTX_RemapPressButton, {"Press a controller button (Esc or wait: cancel, Del: clear)",
        "Appuie sur un bouton de la manette (Échap ou attendre : annuler, Suppr : effacer)",
        "Premi un pulsante del controller (Esc o attendi: annulla, Canc: cancella)",
        "Controllertaste drücken (Esc oder warten: Abbruch, Entf: löschen)",
        "Pulsa un botón del mando (Esc o espera: cancelar, Supr: borrar)",
        "Druk op een controllerknop (Esc of wachten: annuleren, Del: wissen)",
        "Prime um botão do comando (Esc ou esperar: cancelar, Del: limpar)",
        "Tryk på en knap på controlleren (Esc eller vent: annuller, Del: ryd)",
        "Paina ohjaimen painiketta (Esc tai odota: peruuta, Del: poista)",
        "Trykk en knapp på kontrolleren (Esc eller vent: avbryt, Del: fjern)",
        "Tryck på en knapp på handkontrollen (Esc eller vänta: avbryt, Del: rensa)",
        "コントローラのボタンをおす (Escかまつ:やめる、Del:けす)", "컨트롤러 버튼을 누르세요 (Esc 또는 기다리기: 취소, Del: 지우기)"}},
    {PTX_RemapFixed, {"fixed", "fixe", "fisso", "fest", "fijo", "vast", "fixo", "fast", "kiinteä", "fast", "fast", "こてい",
        "고정"}},
    // P: VR Settings (vr.h)
    {PTX_VrSettings, {"VR Settings", "Réglages VR", "Impostazioni VR", "VR-Einstellungen", "Ajustes de RV",
        "VR-instellingen", "Definições de RV", "VR-indstillinger", "VR-asetukset", "VR-innstillinger", "VR-inställningar", "VR設定",
        "VR 설정"}},
    {PTX_VrMode, {"VR Mode", "Mode VR", "Modalità VR", "VR-Modus", "Modo RV", "VR-modus", "Modo RV", "VR-tilstand",
        "VR-tila", "VR-modus", "VR-läge", "VRモード", "VR 모드"}},
    {PTX_VrImmersive, {"Immersive", "Immersif", "Immersiva", "Immersiv", "Inmersivo", "Immersief", "Imersivo", "Immersiv",
        "Immersiivinen", "Immersiv", "Immersiv", "イマーシブ", "몰입형"}},
    {PTX_VrFlatScreen, {"Flat Screen", "Écran plat", "Schermo piatto", "Flacher Bildschirm", "Pantalla plana",
        "Plat scherm", "Ecrã plano", "Flad skærm", "Litteä näyttö", "Flat skjerm", "Platt skärm", "フラット画面", "평면 화면"}},
    {PTX_VrVignette, {"Comfort Vignette", "Vignette de confort", "Vignettatura comfort", "Komfort-Vignette",
        "Viñeta de confort", "Comfortvignet", "Vinheta de conforto", "Komfortvignet", "Mukavuusvinjetti",
        "Komfortvignett", "Komfortvinjett", "ビネット", "멀미 방지 비네트"}},
    {PTX_VrLow, {"Low", "Faible", "Bassa", "Schwach", "Baja", "Laag", "Baixa", "Lav", "Matala", "Lav", "Låg", "よわい",
        "낮음"}},
    {PTX_VrMedium, {"Medium", "Moyenne", "Media", "Mittel", "Media", "Middel", "Média", "Middel", "Keskitaso", "Middels",
        "Medel", "ふつう", "보통"}},
    {PTX_VrHigh, {"High", "Forte", "Alta", "Stark", "Alta", "Hoog", "Alta", "Høj", "Korkea", "Høy", "Hög", "つよい", "높음"}},
    {PTX_VrScreenSize, {"Screen Size", "Taille de l'écran", "Dimensione schermo", "Bildschirmgröße", "Tamaño de pantalla",
        "Schermgrootte", "Tamanho do ecrã", "Skærmstørrelse", "Näytön koko", "Skjermstørrelse", "Skärmstorlek", "画面サイズ",
        "화면 크기"}},
    {PTX_VrSmall, {"Small", "Petit", "Piccolo", "Klein", "Pequeña", "Klein", "Pequeno", "Lille", "Pieni", "Liten", "Liten",
        "ちいさい", "작게"}},
    {PTX_VrLarge, {"Large", "Grand", "Grande", "Groß", "Grande", "Groot", "Grande", "Stor", "Suuri", "Stor", "Stor", "おおきい",
        "크게"}},
    {PTX_VrRefreshRate, {"Refresh Rate", "Fréquence d'affichage", "Frequenza di aggiornamento", "Bildwiederholrate",
        "Frecuencia de actualización", "Verversingssnelheid", "Taxa de atualização", "Opdateringshastighed",
        "Virkistystaajuus", "Oppdateringsfrekvens", "Uppdateringsfrekvens", "リフレッシュレート", "주사율"}},
    {PTX_VrWorldScale, {"World Scale", "Échelle du monde", "Scala del mondo", "Weltgröße", "Escala del mundo",
        "Wereldschaal", "Escala do mundo", "Verdensskala", "Maailman mittakaava", "Verdensskala", "Världsskala",
        "ワールドスケール", "월드 크기"}},
    {PTX_VrRecenter, {"Recenter View", "Recentrer la vue", "Ricentra la visuale", "Ansicht zentrieren", "Recentrar la vista",
        "Beeld centreren", "Recentrar a vista", "Centrer visningen", "Keskitä näkymä", "Sentrer visningen",
        "Centrera vyn", "ビューをもどす", "시점 재설정"}},
    {PTX_VrCutscenes, {"Cutscenes", "Cinématiques", "Filmati", "Zwischensequenzen", "Escenas", "Tussenfilmpjes",
        "Cenas", "Mellemsekvenser", "Välivideot", "Mellomsekvenser", "Mellansekvenser", "ムービー", "동영상"}},
    {PTX_VrRcTable, {"RC Car Table View (Beta)", "Voiture RC vue de la table (bêta)", "Auto RC dal tavolo (beta)",
        "RC-Auto vom Tisch (Beta)", "Coche RC desde la mesa (beta)", "RC-auto vanaf de tafel (bèta)",
        "Carro RC da mesa (beta)", "RC-bil fra bordet (beta)", "RC-auto pöydältä (beta)", "RC-bil fra bordet (beta)",
        "RC-bil från bordet (beta)", "RCカー テーブルビュー", "RC 카 테이블 보기 (베타)"}},
    {PTX_QuitToLauncher, {"Quit to Launcher", "Retour au lanceur", "Torna al launcher", "Zurück zum Launcher",
        "Volver al lanzador", "Terug naar de launcher", "Voltar ao launcher", "Tilbage til launcheren",
        "Palaa käynnistimeen", "Tilbake til startprogrammet", "Tillbaka till startprogrammet", "ランチャーに戻る", "런처로 나가기"}},
    // P: (audio) the options' Audio Devices page (menu.cpp AentAudio)
    {PTX_AudioDevicesPage, {"Audio Devices...", "Périphériques audio...", "Dispositivi audio...", "Audiogeräte...",
        "Dispositivos de audio...", "Audioapparaten...", "Dispositivos de áudio...", "Lydenheder...", "Äänilaitteet...",
        "Lydenheter...", "Ljudenheter...", "オーディオデバイス", "오디오 장치..."}},
    {PTX_OutputDevice, {"Output", "Sortie", "Uscita", "Ausgabe", "Salida", "Uitvoer", "Saída", "Udgang", "Ulostulo",
        "Utgang", "Utgång", "スピーカー", "출력"}},
    {PTX_InputDevice, {"Microphone", "Microphone", "Microfono", "Mikrofon", "Micrófono", "Microfoon", "Microfone",
        "Mikrofon", "Mikrofoni", "Mikrofon", "Mikrofon", "マイク", "마이크"}},
    {PTX_HeadsetOutputDevice, {"Headset Output", "Sortie du casque", "Uscita cuffie", "Headset-Ausgabe",
        "Salida de auriculares", "Headsetuitvoer", "Saída dos auscultadores", "Headsetudgang", "Kuulokkeiden ulostulo",
        "Hodesettutgang", "Headsetutgång", "ヘッドセット", "헤드셋 출력"}},
    {PTX_SystemDefault, {"System Default", "Par défaut", "Predefinito", "Systemstandard", "Predeterminado",
        "Systeemstandaard", "Predefinição", "Systemstandard", "Järjestelmän oletus", "Systemstandard", "Systemstandard",
        "オート", "시스템 기본값"}},
    {PTX_SameAsOutput, {"Same as Output", "Comme la sortie", "Come l'uscita", "Wie Ausgabe", "Igual que la salida",
        "Zelfde als uitvoer", "Igual à saída", "Samme som udgang", "Sama kuin ulostulo", "Samme som utgang",
        "Samma som utgång", "スピーカーとおなじ", "출력과 같음"}},
    {PTX_ControllerSpeaker, {"Controller Speaker", "Haut-parleur manette", "Altoparlante controller",
        "Controller-Lautsprecher", "Altavoz del mando", "Controllerspeaker", "Altifalante do comando",
        "Controllerhøjttaler", "Ohjaimen kaiutin", "Kontrollerhøyttaler", "Handkontrollens högtalare", "コントローラースピーカー",
        "컨트롤러 스피커"}},
    {PTX_NotConnected, {"%s (not connected)", "%s (non connecté)", "%s (non collegato)", "%s (nicht verbunden)",
        "%s (no conectado)", "%s (niet verbonden)", "%s (não ligado)", "%s (ikke tilsluttet)", "%s (ei yhdistetty)",
        "%s (ikke tilkoblet)", "%s (inte ansluten)", "%s (なし)", "%s (연결 안 됨)"}},
    // P: (splitscreen3.h) the split screen's binding screen (the Japanese: kana and ASCII only)
    {PTX_SplitTitle, {"Split Screen", "Écran partagé", "Schermo condiviso", "Geteilter Bildschirm", "Pantalla dividida",
        "Gedeeld scherm", "Ecrã dividido", "Delt skærm", "Jaettu näyttö", "Delt skjerm", "Delad skärm", "2プレイヤー",
        "화면 분할"}},
    {PTX_SplitPlayerN, {"Player %d", "Joueur %d", "Giocatore %d", "Spieler %d", "Jugador %d", "Speler %d", "Jogador %d",
        "Spiller %d", "Pelaaja %d", "Spiller %d", "Spelare %d", "プレイヤー%d", "플레이어 %d"}},
    {PTX_SplitPress, {"Player %d, press &2X&. / %s", "Joueur %d, appuyez sur &2X&. / %s", "Giocatore %d, premi &2X&. / %s",
        "Spieler %d, drücke &2X&. / %s", "Jugador %d, pulsa &2X&. / %s", "Speler %d, druk op &2X&. / %s",
        "Jogador %d, prime &2X&. / %s", "Spiller %d, tryk på &2X&. / %s", "Pelaaja %d, paina &2X&. / %s",
        "Spiller %d, trykk &2X&. / %s", "Spelare %d, tryck på &2X&. / %s", "プレイヤー%d: &2X&. / %s", "플레이어 %d: &2X&. / %s"}},
    {PTX_SplitReconnect, {"Player %d's controller was disconnected: press &2X&. / %s",
        "Manette du joueur %d déconnectée : appuyez sur &2X&. / %s", "Controller del giocatore %d scollegato: premi &2X&. / %s",
        "Controller von Spieler %d getrennt: drücke &2X&. / %s", "Mando del jugador %d desconectado: pulsa &2X&. / %s",
        "Controller van speler %d losgekoppeld: druk op &2X&. / %s", "Comando do jogador %d desligado: prime &2X&. / %s",
        "Spiller %ds controller er afbrudt: tryk på &2X&. / %s", "Pelaajan %d ohjain irrotettu: paina &2X&. / %s",
        "Spiller %ds kontroller er frakoblet: trykk &2X&. / %s", "Spelare %ds handkontroll har kopplats från: tryck på &2X&. / %s",
        "プレイヤー%dのコントローラーがない: &2X&. / %s", "플레이어 %d 컨트롤러 연결 끊김: &2X&. / %s"}},
    {PTX_SplitKeyboard, {"Keyboard and Mouse", "Clavier et souris", "Tastiera e mouse", "Tastatur und Maus",
        "Teclado y ratón", "Toetsenbord en muis", "Teclado e rato", "Tastatur og mus", "Näppäimistö ja hiiri",
        "Tastatur og mus", "Tangentbord och mus", "キーボード", "키보드와 마우스"}},
    {PTX_SplitWaiting, {"waiting", "en attente", "in attesa", "wartet", "esperando", "wacht", "à espera", "venter",
        "odottaa", "venter", "väntar", "まって", "대기 중"}},
    {PTX_SplitLayout, {"Layout", "Disposition", "Disposizione", "Aufteilung", "Disposición", "Indeling", "Disposição",
        "Opdeling", "Asettelu", "Oppsett", "Layout", "レイアウト", "화면 배치"}},
    {PTX_SplitLayoutAuto, {"Auto", "Auto", "Auto", "Auto", "Auto", "Auto", "Auto", "Auto", "Auto", "Auto", "Auto", "オート",
        "자동"}},
    {PTX_SplitLayoutSide, {"Side by Side", "Côte à côte", "Affiancati", "Nebeneinander", "Lado a lado", "Naast elkaar",
        "Lado a lado", "Side om side", "Rinnakkain", "Side om side", "Sida vid sida", "よこならび", "좌우로 나란히"}},
    {PTX_SplitLayoutStacked, {"Stacked (Original)", "Superposés (original)", "Sovrapposti (originale)",
        "Übereinander (Original)", "Apiladas (original)", "Boven elkaar (origineel)", "Empilhados (original)",
        "Over hinanden (original)", "Päällekkäin (alkuperäinen)", "Over hverandre (original)", "Över varandra (original)",
        "たてならび (オリジナル)", "위아래 (오리지널)"}},
    {PTX_SplitFourPlayers, {"4 Players (Experimental)", "4 joueurs (expérimental)", "4 giocatori (sperimentale)",
        "4 Spieler (experimentell)", "4 jugadores (experimental)", "4 spelers (experimenteel)", "4 jogadores (experimental)",
        "4 spillere (eksperimentel)", "4 pelaajaa (kokeellinen)", "4 spillere (eksperimentell)", "4 spelare (experimentell)",
        "4プレイヤー (テスト)", "4인 플레이 (실험용)"}},
    // P: (copsmap3.h) Cops and Robbers on the other hubs (the Japanese: kana and ASCII only)
    {PTX_CopsMap, {"Map", "Carte", "Mappa", "Karte", "Mapa", "Kaart", "Mapa", "Kort", "Kartta", "Kart", "Karta", "マップ",
        "맵"}},
    {PTX_CopsMapOriginal, {"The original game", "Le jeu original", "Il gioco originale", "Das Originalspiel", "El juego original", "Het originele spel", "O jogo original", "Det originale spil", "Alkuperäinen peli", "Det originale spillet", "Originalspelet", "オリジナル",
        "오리지널 게임"}},
    {PTX_CopsMapNative, {"New map: loot, safe points, power-ups", "Nouvelle carte : butin, points sûrs, bonus", "Nuova mappa: bottino, punti sicuri, potenziamenti", "Neue Karte: Beute, sichere Orte, Power-ups", "Mapa nuevo: botín, puntos seguros, potenciadores", "Nieuwe kaart: buit, veilige plekken, power-ups", "Novo mapa: saque, pontos seguros, power-ups", "Nyt kort: bytte, sikre steder, power-ups", "Uusi kartta: saalis, turvapaikat, tehosteet", "Nytt kart: bytte, trygge steder, power-ups", "Ny karta: byte, säkra platser, power-ups", "あたらしいマップ",
        "새 맵: 보물, 안전 지점, 파워업"}},
    {PTX_CopsFirstTo, {"First to 5 points wins!", "Le premier à 5 points gagne !", "Vince chi arriva a 5 punti!", "Wer zuerst 5 Punkte hat, gewinnt!", "¡Gana el primero en llegar a 5 puntos!", "Wie het eerst 5 punten heeft, wint!", "Ganha quem chegar primeiro a 5 pontos!", "Først til 5 point vinder!", "Ensimmäinen 5 pisteeseen voittaa!", "Først til 5 poeng vinner!", "Först till 5 poäng vinner!", "5ポイントでかち!",
        "5점을 먼저 얻으면 승리!"}},
    {PTX_CopsSlyLoot, {"Sly has the loot!", "Sly a le butin !", "Sly ha il bottino!", "Sly hat die Beute!", "¡Sly tiene el botín!", "Sly heeft de buit!", "O Sly tem o saque!", "Sly har byttet!", "Slyllä on saalis!", "Sly har byttet!", "Sly har bytet!", "スライがおたからをゲット!",
        "슬라이가 보물을 가졌습니다!"}},
    {PTX_CopsDelivered, {"Loot delivered!", "Butin livré !", "Bottino consegnato!", "Beute abgeliefert!", "¡Botín entregado!", "Buit afgeleverd!", "Saque entregue!", "Byttet er afleveret!", "Saalis toimitettu!", "Byttet er levert!", "Bytet levererat!", "おたからをとどけた!",
        "보물 배달 완료!"}},
    {PTX_CopsDropped, {"Sly dropped the loot!", "Sly a lâché le butin !", "Sly ha perso il bottino!", "Sly hat die Beute fallen lassen!", "¡Sly ha soltado el botín!", "Sly heeft de buit laten vallen!", "O Sly deixou cair o saque!", "Sly tabte byttet!", "Sly pudotti saaliin!", "Sly mistet byttet!", "Sly tappade bytet!", "スライがおたからをおとした!",
        "슬라이가 보물을 떨어뜨렸습니다!"}},
    {PTX_CopsCaught, {"Carmelita caught Sly!", "Carmelita a attrapé Sly !", "Carmelita ha preso Sly!", "Carmelita hat Sly erwischt!", "¡Carmelita ha atrapado a Sly!", "Carmelita heeft Sly gepakt!", "A Carmelita apanhou o Sly!", "Carmelita fangede Sly!", "Carmelita nappasi Slyn!", "Carmelita tok Sly!", "Carmelita fångade Sly!", "カルメリータがスライをつかまえた!",
        "카멜리타가 슬라이를 잡았습니다!"}},
    {PTX_CopsKnockedOut, {"Sly knocked Carmelita out!", "Sly a assommé Carmelita !", "Sly ha messo KO Carmelita!", "Sly hat Carmelita ausgeknockt!", "¡Sly ha noqueado a Carmelita!", "Sly heeft Carmelita uitgeschakeld!", "O Sly pôs a Carmelita KO!", "Sly slog Carmelita ud!", "Sly tyrmäsi Carmelitan!", "Sly slo ut Carmelita!", "Sly slog ut Carmelita!", "スライがカルメリータをたおした!",
        "슬라이가 카멜리타를 쓰러뜨렸습니다!"}},
    {PTX_CopsPowerSly, {"Smoke Bombs: &2L&.", "Bombes fumigènes : &2L&.", "Bombe fumogene: &2L&.", "Rauchbomben: &2L&.", "Bombas de humo: &2L&.", "Rookbommen: &2L&.", "Bombas de fumo: &2L&.", "Røgbomber: &2L&.", "Savupommit: &2L&.", "Røykbomber: &2L&.", "Rökbomber: &2L&.", "スモークボム: &2L&.",
        "연막탄: &2L&."}},
    {PTX_CopsPowerCarm, {"Power-up: &2L&.", "Bonus : &2L&.", "Potenziamento: &2L&.", "Power-up: &2L&.", "Potenciador: &2L&.", "Power-up: &2L&.", "Poder: &2L&.", "Power-up: &2L&.", "Tehoste: &2L&.", "Power-up: &2L&.", "Power-up: &2L&.", "パワーアップ: &2L&.",
        "파워업: &2L&."}},
    {PTX_CopsYouCarry, {"You have the loot: get it to a safe point!", "Vous avez le butin : apportez-le à un point sûr !", "Hai il bottino: portalo a un punto sicuro!", "Du hast die Beute: bring sie zu einem sicheren Ort!", "¡Tienes el botín: llévalo a un punto seguro!", "Je hebt de buit: breng hem naar een veilige plek!", "Tens o saque: leva-o para um ponto seguro!", "Du har byttet: bring det til et sikkert sted!", "Saalis on sinulla: vie se turvapaikkaan!", "Du har byttet: få det til et trygt sted!", "Du har bytet: ta det till en säker plats!", "おたからをセーフポイントへ!",
        "보물을 안전 지점으로 가져가세요!"}},
    {PTX_CopsSlyWins, {"Sly Wins!", "Sly gagne !", "Vince Sly!", "Sly gewinnt!", "¡Gana Sly!", "Sly wint!", "O Sly ganha!", "Sly vinder!", "Sly voittaa!", "Sly vinner!", "Sly vinner!", "スライのかち!",
        "슬라이의 승리!"}},
    {PTX_CopsCarmWins, {"Carmelita Wins!", "Carmelita gagne !", "Vince Carmelita!", "Carmelita gewinnt!", "¡Gana Carmelita!", "Carmelita wint!", "A Carmelita ganha!", "Carmelita vinder!", "Carmelita voittaa!", "Carmelita vinner!", "Carmelita vinner!", "カルメリータのかち!",
        "카멜리타의 승리!"}},
    // P: (hackmp3.h) the hackers' select (the names: the Japanese disc's katakana)
    {PTX_HackCharNames, {"Bentley|Sly|Penelope|Carmelita|Murray|Panda King", "Bentley|Sly|Penelope|Carmelita|Murray|Roi Panda", "Bentley|Sly|Penelope|Carmelita|Murray|Re Panda", "Bentley|Sly|Penelope|Carmelita|Murray|Panda-König", "Bentley|Sly|Penelope|Carmelita|Murray|Rey Panda", "Bentley|Sly|Penelope|Carmelita|Murray|Pandakoning", "Bentley|Sly|Penelope|Carmelita|Murray|Rei Panda", "Bentley|Sly|Penelope|Carmelita|Murray|Pandakongen", "Bentley|Sly|Penelope|Carmelita|Murray|Pandakuningas", "Bentley|Sly|Penelope|Carmelita|Murray|Pandakongen", "Bentley|Sly|Penelope|Carmelita|Murray|Pandakungen", "ベントレー|スライ|ペネロペ|カルメリータ|マーレイ|パンダキング",
        "벤틀리|슬라이|페넬로페|카멜리타|머레이|팬더킹"}},
    {PTX_HackSelectTitle, {"Choose your hacker", "Choisissez votre hacker", "Scegli il tuo hacker", "Wähle deinen Hacker", "Elige tu hacker", "Kies je hacker", "Escolhe o teu hacker", "Vælg din hacker", "Valitse hakkerisi", "Velg hackeren din", "Välj din hackare", "ハッカーをえらぼう",
        "해커를 선택하세요"}},
    {PTX_HackSelectHint, {"&2+&. Choose   &2X&. Ready   &2O&. Back", "&2+&. Choisir   &2X&. Prêt   &2O&. Retour", "&2+&. Scegli   &2X&. Pronto   &2O&. Indietro", "&2+&. Wählen   &2X&. Bereit   &2O&. Zurück", "&2+&. Elegir   &2X&. Listo   &2O&. Atrás", "&2+&. Kiezen   &2X&. Klaar   &2O&. Terug", "&2+&. Escolher   &2X&. Pronto   &2O&. Voltar", "&2+&. Vælg   &2X&. Klar   &2O&. Tilbage", "&2+&. Valitse   &2X&. Valmis   &2O&. Takaisin", "&2+&. Velg   &2X&. Klar   &2O&. Tilbake", "&2+&. Välj   &2X&. Redo   &2O&. Tillbaka", "&2+&. えらぶ   &2X&. OK   &2O&. もどる",
        "&2+&. 선택   &2X&. 준비   &2O&. 뒤로"}},
    {PTX_HackReady, {"Ready!", "Prêt !", "Pronto!", "Bereit!", "¡Listo!", "Klaar!", "Pronto!", "Klar!", "Valmis!", "Klar!", "Redo!", "OK!",
        "준비 완료!"}},
    {PTX_HackChoose, {"Choose", "Choisir", "Scegli", "Wählen", "Elegir", "Kiezen", "Escolher", "Vælg", "Valitse", "Velg", "Välj", "えらぶ",
        "선택"}},
    {PTX_HackOriginal, {"The original Hackathon", "Le Hackathon original", "L'Hackathon originale", "Der Original-Hackathon", "El Hackathon original", "De originele Hackathon", "O Hackathon original", "Det originale Hackathon", "Alkuperäinen Hackathon", "Det originale Hackathon", "Det ursprungliga Hackathon", "オリジナル",
        "오리지널 해킹 대결"}},
    {PTX_HackTeam, {"One team: every hacker docks to clear a level", "Une équipe : chaque hacker s'amarre pour finir le niveau", "Una squadra: ogni hacker attracca per finire il livello", "Ein Team: jeder Hacker dockt an, um das Level zu schaffen", "Un equipo: cada hacker atraca para superar el nivel", "Eén team: elke hacker koppelt aan om het level te halen", "Uma equipa: cada hacker atraca para passar o nível", "Ét hold: hver hacker lægger til for at klare banen", "Yksi joukkue: jokainen hakkeri telakoituu läpäistäkseen tason", "Ett lag: hver hacker legger til for å klare brettet", "Ett lag: varje hackare dockar för att klara banan", "チームプレイ: みんなでドックへ",
        "팀 플레이: 모든 해커가 도착하면 레벨 완료"}},
    // P: (duel3.h) the Biplane Duel's free-for-all (the pilots are "Player N" there; the original duel keeps its texts)
    {PTX_DuelPlayers, {"Players", "Joueurs", "Giocatori", "Spieler", "Jugadores", "Spelers", "Jogadores", "Spillere", "Pelaajat", "Spillere", "Spelare", "プレイヤー",
        "플레이어"}},
    {PTX_DuelOriginal, {"The original duel", "Le duel original", "Il duello originale", "Das Originalduell", "El duelo original", "Het originele duel", "O duelo original", "Den originale duel", "Alkuperäinen kaksintaistelu", "Den originale duellen", "Den ursprungliga duellen", "オリジナル",
        "오리지널 대결"}},
    {PTX_DuelFreeForAll, {"Free-for-all: each kill counts for its shooter", "Chacun pour soi : chaque avion abattu compte pour le tireur", "Tutti contro tutti: ogni abbattimento conta per chi spara", "Jeder gegen jeden: jeder Abschuss zählt für den Schützen", "Todos contra todos: cada derribo cuenta para quien dispara", "Ieder voor zich: elke treffer telt voor de schutter", "Todos contra todos: cada abate conta para quem dispara", "Alle mod alle: hvert nedskud tæller for skytten", "Kaikki kaikkia vastaan: pudotus lasketaan ampujalle", "Alle mot alle: hver nedskyting teller for skytteren", "Alla mot alla: varje nedskjutning räknas för skytten", "バトルロイヤル: うちおとすとポイント",
        "개인전: 격추한 플레이어가 점수 획득"}},
    {PTX_DuelNPlayers, {"%d Players", "%d joueurs", "%d giocatori", "%d Spieler", "%d jugadores", "%d spelers", "%d jogadores", "%d spillere", "%d pelaajaa", "%d spillere", "%d spelare", "%dプレイヤー",
        "플레이어 %d명"}},
    {PTX_DuelDescFFA, {"Up to four pilots dogfight over Holland. Every plane shot down counts for its shooter: the first to 10 wins!", "Jusqu'à quatre pilotes s'affrontent au-dessus de la Hollande. Chaque avion abattu compte pour le tireur : le premier à 10 gagne !", "Fino a quattro piloti si sfidano sull'Olanda. Ogni aereo abbattuto conta per chi spara: vince il primo a 10!", "Bis zu vier Piloten kämpfen über Holland. Jedes abgeschossene Flugzeug zählt für den Schützen: Wer zuerst 10 hat, gewinnt!", "Hasta cuatro pilotos combaten sobre Holanda. Cada avión derribado cuenta para quien dispara: ¡gana el primero en llegar a 10!", "Tot vier piloten vechten boven Holland. Elk neergeschoten vliegtuig telt voor de schutter: wie het eerst 10 heeft, wint!", "Até quatro pilotos combatem sobre a Holanda. Cada avião abatido conta para quem dispara: ganha o primeiro a chegar a 10!", "Op til fire piloter kæmper over Holland. Hvert nedskudt fly tæller for skytten: først til 10 vinder!", "Jopa neljä lentäjää taistelee Hollannin yllä. Jokainen pudotettu kone lasketaan ampujalle: ensimmäinen 10:een voittaa!", "Opptil fire piloter kjemper over Holland. Hvert nedskutt fly teller for skytteren: først til 10 vinner!", "Upp till fyra piloter strider över Holland. Varje nedskjutet plan räknas för skytten: först till 10 vinner!", "4にんまでのパイロットがたたかう! うちおとすと1ポイント 10ポイントでかち!",
        "최대 네 명의 파일럿이 네덜란드 하늘에서 공중전을 벌입니다. 비행기를 격추한 플레이어가 점수를 얻고, 먼저 10점을 얻으면 승리합니다!"}},
    {PTX_DuelFirstTo, {"First to %d kills wins!", "Le premier à %d avions abattus gagne !", "Vince chi arriva a %d abbattimenti!", "Wer zuerst %d Abschüsse hat, gewinnt!", "¡Gana el primero en llegar a %d derribos!", "Wie het eerst %d treffers heeft, wint!", "Ganha quem chegar primeiro a %d abates!", "Først til %d nedskydninger vinder!", "Ensimmäinen %d pudotukseen voittaa!", "Først til %d nedskytinger vinner!", "Först till %d nedskjutningar vinner!", "%dポイントでかち!",
        "%d대를 먼저 격추하면 승리!"}},
    {PTX_DuelShotDown, {"%s shot down %s!", "%s a abattu %s !", "%s ha abbattuto %s!", "%s hat %s abgeschossen!", "¡%s derribó a %s!", "%s heeft %s neergeschoten!", "%s abateu %s!", "%s skød %s ned!", "%s pudotti: %s!", "%s skjøt ned %s!", "%s sköt ned %s!", "%sが%sをうちおとした!",
        "%s, %s 격추!"}},
    {PTX_DuelLeads, {"%s leads!", "%s mène !", "%s è in testa!", "%s führt!", "¡%s va en cabeza!", "%s staat voor!", "%s está na frente!", "%s fører!", "%s johtaa!", "%s leder!", "%s leder!", "%sがリード!",
        "%s 선두!"}},
    {PTX_DuelWins, {"%s Wins!", "%s gagne !", "Vince %s!", "%s gewinnt!", "¡Gana %s!", "%s wint!", "%s ganha!", "%s vinder!", "%s voittaa!", "%s vinner!", "%s vinner!", "%sのかち!",
        "%s의 승리!"}},
    {PTX_DuelCrashed, {"%s crashed!", "%s s'est écrasé !", "%s si è schiantato!", "%s ist abgestürzt!", "¡%s se estrelló!", "%s is neergestort!", "%s caiu!", "%s styrtede ned!", "%s syöksyi maahan!", "%s styrtet!", "%s störtade!", "%sがついらく!",
        "%s 추락!"}},
    {PTX_GalleonFreeForAll, {"Free-for-all: the last ship afloat wins the round", "Chacun pour soi : le dernier navire à flot gagne la manche", "Tutti contro tutti: l'ultima nave a galla vince il round", "Jeder gegen jeden: Das letzte Schiff über Wasser gewinnt die Runde", "Todos contra todos: el último barco a flote gana la ronda", "Ieder voor zich: het laatste schip dat blijft drijven wint de ronde", "Todos contra todos: o último navio a flutuar ganha a ronda", "Alle mod alle: det sidste skib oven vande vinder runden", "Kaikki kaikkia vastaan: viimeinen pinnalla oleva laiva voittaa erän", "Alle mot alle: det siste skipet flytende vinner runden", "Alla mot alla: det sista fartyget flytande vinner rundan", "バトルロイヤル: さいごまでのこったふねがかち",
        "개인전: 마지막까지 남은 배가 라운드 승리"}},
    {PTX_GalleonDescFFA, {"Up to four captains battle at sea: the Guru with Dimitri at the helm, the Panda King with his daughter. The last ship afloat wins the round: three rounds win!", "Jusqu'à quatre capitaines s'affrontent en mer : le Gourou avec Dimitri à la barre, le Roi Panda avec sa fille. Le dernier navire à flot gagne la manche : trois manches pour gagner !", "Fino a quattro capitani si sfidano in mare: il Guru con Dimitri al timone, il Re Panda con sua figlia. L'ultima nave a galla vince il round: vince chi ne conquista tre!", "Bis zu vier Kapitäne kämpfen auf See: der Guru mit Dimitri am Steuer, der Panda-König mit seiner Tochter. Das letzte Schiff über Wasser gewinnt die Runde: drei Runden gewinnen!", "Hasta cuatro capitanes combaten en el mar: el Gurú con Dimitri al timón, el Rey Panda con su hija. El último barco a flote gana la ronda: ¡tres rondas para ganar!", "Tot vier kapiteins vechten op zee: de Goeroe met Dimitri aan het roer, de Pandakoning met zijn dochter. Het laatste schip dat blijft drijven wint de ronde: drie rondes winnen!", "Até quatro capitães combatem no mar: o Guru com o Dimitri ao leme, o Rei Panda com a filha. O último navio a flutuar ganha a ronda: três rondas para ganhar!", "Op til fire kaptajner kæmper til søs: Guruen med Dimitri ved roret, Pandakongen med sin datter. Det sidste skib oven vande vinder runden: tre runder vinder!", "Jopa neljä kapteenia taistelee merellä: Guru Dimitri ruorissa, Pandakuningas tyttärensä kanssa. Viimeinen pinnalla oleva laiva voittaa erän: kolme erää voittaa!", "Opptil fire kapteiner kjemper til sjøs: Guruen med Dimitri ved roret, Pandakongen med datteren sin. Det siste skipet flytende vinner runden: tre runder vinner!", "Upp till fyra kaptener strider till sjöss: gurun med Dimitri vid rodret, pandakungen med sin dotter. Det sista fartyget flytande vinner rundan: tre rundor vinner!", "4にんまでのせんちょうがうみでたたかう! さいごまでのこったふねがラウンドのかち 3ラウンドでかち!",
        "최대 네 명의 선장이 바다에서 싸웁니다. 스승은 디미트리가 키를 잡고, 팬더킹은 딸과 함께합니다. 마지막까지 남은 배가 라운드를 이기고, 세 라운드를 이기면 승리합니다!"}},
    {PTX_GalleonFirstTo, {"First to %d rounds wins!", "Le premier à %d manches gagne !", "Vince chi arriva a %d round!", "Wer zuerst %d Runden gewinnt, siegt!", "¡Gana el primero en llegar a %d rondas!", "Wie het eerst %d rondes wint, wint!", "Ganha quem chegar primeiro a %d rondas!", "Først til %d runder vinder!", "Ensimmäinen %d erään voittaa!", "Først til %d runder vinner!", "Först till %d rundor vinner!", "%dラウンドでかち!",
        "%d라운드를 먼저 이기면 승리!"}},
    {PTX_GalleonSank, {"%s sank %s!", "%s a coulé %s !", "%s ha affondato %s!", "%s hat %s versenkt!", "¡%s hundió a %s!", "%s heeft %s laten zinken!", "%s afundou %s!", "%s sænkede %s!", "%s upotti: %s!", "%s senket %s!", "%s sänkte %s!", "%sが%sをしずめた!",
        "%s, %s 격침!"}},
    {PTX_GalleonSunk, {"%s went down!", "%s a sombré !", "%s è affondato!", "%s ist gesunken!", "¡%s se hundió!", "%s is gezonken!", "%s afundou!", "%s gik ned!", "%s upposi!", "%s sank!", "%s sjönk!", "%sがしずんだ!",
        "%s 침몰!"}},
    {PTX_GalleonRound, {"%s wins the round!", "%s gagne la manche !", "%s vince il round!", "%s gewinnt die Runde!", "¡%s gana la ronda!", "%s wint de ronde!", "%s ganha a ronda!", "%s vinder runden!", "%s voittaa erän!", "%s vinner runden!", "%s vinner rundan!", "%sがラウンドのかち!",
        "%s 라운드 승리!"}},
    {PTX_GalleonNoneAfloat, {"No ship left afloat!", "Plus aucun navire à flot !", "Nessuna nave è rimasta a galla!", "Kein Schiff mehr über Wasser!", "¡No queda ningún barco a flote!", "Geen schip blijft drijven!", "Nenhum navio ficou a flutuar!", "Intet skib er oven vande!", "Yksikään laiva ei jäänyt pinnalle!", "Ingen skip flyter lenger!", "Inget fartyg flyter längre!", "のこったふねはない!",
        "남은 배가 없습니다!"}},
    // P: the display options' Monitor (settings v22; a monitor's own name is shown as the system gives it)
    {PTX_Monitor, {"Monitor", "Écran", "Monitor", "Monitor", "Monitor", "Monitor", "Monitor", "Skærm", "Näyttö", "Skjerm", "Skärm", "モニター",
        "모니터"}},
    {PTX_Primary, {"Primary", "Principal", "Principale", "Primär", "Principal", "Primair", "Principal", "Primær", "Ensisijainen", "Primær", "Primär", "メイン",
        "기본"}},
    // P: Sly 2's display options (its texts; the Japanese in kana, the font's)
    {PTX_FastShadows, {"Fast Shadows", "Ombres rapides", "Ombre veloci", "Schnelle Schatten", "Sombras rápidas",
        "Snelle schaduwen", "Sombras rápidas", "Hurtige skygger", "Nopeat varjot", "Raske skygger", "Snabba skuggor",
        "こうそくなかげ", "빠른 그림자"}},
    {PTX_OutlineThickness, {"Outline Thickness", "Épaisseur des contours", "Spessore dei contorni", "Konturstärke",
        "Grosor del contorno", "Dikte van de omlijning", "Espessura do contorno", "Konturtykkelse", "Ääriviivojen paksuus",
        "Konturtykkelse", "Konturtjocklek", "りんかくせんのふとさ", "외곽선 두께"}},
    {PTX_Upscaling, {"Upscaling", "Mise à l'échelle", "Upscaling", "Hochskalierung", "Reescalado", "Opschaling",
        "Aumento de resolução", "Opskalering", "Skaalaus", "Oppskalering", "Uppskalning", "アップスケール", "업스케일링"}},
    {PTX_UpscaleMethod, {"Method", "Méthode", "Metodo", "Methode", "Método", "Methode", "Método", "Metode", "Menetelmä",
        "Metode", "Metod", "ほうしき", "방식"}},
    {PTX_UpscalePreset, {"Preset", "Préréglage", "Preimpostazione", "Voreinstellung", "Ajuste", "Voorinstelling",
        "Predefinição", "Niveau", "Esiasetus", "Nivå", "Nivå", "プリセット", "프리셋"}},
    {PTX_UpscaleSharpness, {"Sharpness", "Netteté", "Nitidezza", "Schärfe", "Nitidez", "Scherpte", "Nitidez", "Skarphed",
        "Terävyys", "Skarphet", "Skärpa", "シャープネス", "선명도"}},
    {PTX_UltraQuality, {"Ultra Quality", "Ultra qualité", "Qualità ultra", "Ultra-Qualität", "Calidad ultra",
        "Ultrakwaliteit", "Qualidade ultra", "Ultrakvalitet", "Ultralaatu", "Ultrakvalitet", "Ultrakvalitet",
        "ウルトラクオリティ", "울트라 품질"}},
    {PTX_Quality, {"Quality", "Qualité", "Qualità", "Qualität", "Calidad", "Kwaliteit", "Qualidade", "Kvalitet", "Laatu",
        "Kvalitet", "Kvalitet", "クオリティ", "품질"}},
    {PTX_Balanced, {"Balanced", "Équilibré", "Bilanciato", "Ausgewogen", "Equilibrado", "Gebalanceerd", "Equilibrado",
        "Balanceret", "Tasapainoinen", "Balansert", "Balanserad", "バランス", "균형"}},
    {PTX_Performance, {"Performance", "Performance", "Prestazioni", "Leistung", "Rendimiento", "Prestaties", "Desempenho",
        "Ydelse", "Suorituskyky", "Ytelse", "Prestanda", "パフォーマンス", "성능"}},
    // P: the display options' HUD Placement (display.h hudPlacement) and its Match Screen (the picture's own shape)
    {PTX_HudPlacement, {"HUD Placement", "Position du HUD", "Posizione HUD", "HUD-Position", "Posición del HUD", "HUD-positie", "Posição do HUD", "HUD-placering", "HUD:n sijoittelu", "HUD-plassering", "HUD-placering", "HUDのいち",
        "HUD 위치"}},
    {PTX_MatchScreen, {"Match Screen", "Selon l'écran", "Come lo schermo", "Wie Bildschirm", "Igual que la pantalla", "Zoals scherm", "Igual ao ecrã", "Som skærmen", "Näytön mukaan", "Som skjermen", "Som skärmen", "画面に合わせる",
        "화면에 맞춤"}},
    // P: ShadowNet (cloudsave.cpp, speedrun.cpp): Cross-Saves on the data access pages, speedrunner mode's status
    {PTX_CloudUpload, {"Upload to Cloud", "Envoyer dans le cloud", "Carica nel cloud", "In die Cloud hochladen", "Subir a la nube", "Uploaden naar de cloud", "Enviar para a nuvem", "Upload til skyen", "Lähetä pilveen", "Last opp til skyen", "Ladda upp till molnet", "クラウドにアップロード",
        "클라우드에 업로드"}},
    {PTX_CrossSaves, {"Cross-Saves", "Cross-Saves", "Cross-Saves", "Cross-Saves", "Cross-Saves", "Cross-Saves", "Cross-Saves", "Cross-Saves", "Cross-Saves", "Cross-Saves", "Cross-Saves", "クロスセーブ",
        "크로스 세이브"}},
    {PTX_CloudWait, {"Connecting to ShadowNet...", "Connexion à ShadowNet...", "Connessione a ShadowNet...", "Verbindung mit ShadowNet...", "Conectando con ShadowNet...", "Verbinden met ShadowNet...", "A ligar ao ShadowNet...", "Forbinder til ShadowNet...", "Yhdistetään ShadowNetiin...", "Kobler til ShadowNet...", "Ansluter till ShadowNet...", "ShadowNetにせつぞく中...",
        "ShadowNet에 연결 중..."}},
    {PTX_CloudReplace, {"This replaces your cloud save:", "Cela remplace ta sauvegarde dans le cloud :", "Sostituirà il tuo salvataggio nel cloud:", "Das ersetzt deinen Cloud-Spielstand:", "Esto sustituye tu partida en la nube:", "Dit vervangt je opgeslagen spel in de cloud:", "Isto substitui o teu jogo guardado na nuvem:", "Dette erstatter dit gemte spil i skyen:", "Tämä korvaa pilvitallennuksesi:", "Dette erstatter det lagrede spillet ditt i skyen:", "Det här ersätter ditt sparade spel i molnet:", "クラウドのセーブデータをうわがきします:",
        "클라우드 저장 데이터를 바꿉니다:"}},
    {PTX_CloudUploadAsk, {"Upload this save to the cloud?", "Envoyer cette sauvegarde dans le cloud ?", "Caricare questo salvataggio nel cloud?", "Diesen Spielstand in die Cloud hochladen?", "¿Subir esta partida a la nube?", "Dit opgeslagen spel naar de cloud uploaden?", "Enviar este jogo guardado para a nuvem?", "Upload dette gemte spil til skyen?", "Lähetetäänkö tämä tallennus pilveen?", "Laste opp dette lagrede spillet til skyen?", "Ladda upp det här sparade spelet till molnet?", "このセーブデータをクラウドにアップロードしますか?",
        "이 저장 데이터를 클라우드에 업로드할까요?"}},
    {PTX_CloudUploaded, {"Your save is now in the cloud.", "Ta sauvegarde est maintenant dans le cloud.", "Il tuo salvataggio ora è nel cloud.", "Dein Spielstand ist jetzt in der Cloud.", "Tu partida ya está en la nube.", "Je opgeslagen spel staat nu in de cloud.", "O teu jogo guardado está agora na nuvem.", "Dit gemte spil er nu i skyen.", "Tallennuksesi on nyt pilvessä.", "Det lagrede spillet ditt er nå i skyen.", "Ditt sparade spel finns nu i molnet.", "セーブデータをクラウドにアップロードしました。",
        "저장 데이터가 클라우드에 업로드되었습니다."}},
    {PTX_CloudSave, {"Cloud save:", "Sauvegarde cloud :", "Salvataggio nel cloud:", "Cloud-Spielstand:", "Partida en la nube:", "Opgeslagen spel in de cloud:", "Jogo guardado na nuvem:", "Gemt spil i skyen:", "Pilvitallennus:", "Lagret spill i skyen:", "Sparat spel i molnet:", "クラウドのセーブデータ:",
        "클라우드 저장 데이터:"}},
    {PTX_CloudNoSave, {"You have no cloud save yet.", "Tu n'as pas encore de sauvegarde dans le cloud.", "Non hai ancora un salvataggio nel cloud.", "Du hast noch keinen Cloud-Spielstand.", "Aún no tienes ninguna partida en la nube.", "Je hebt nog geen opgeslagen spel in de cloud.", "Ainda não tens nenhum jogo guardado na nuvem.", "Du har endnu ikke noget gemt spil i skyen.", "Sinulla ei ole vielä pilvitallennusta.", "Du har ikke noe lagret spill i skyen ennå.", "Du har inget sparat spel i molnet än.", "クラウドにセーブデータがまだありません。",
        "아직 클라우드 저장 데이터가 없습니다."}},
    {PTX_CloudDownloadAsk, {"Download it as Save %d (page %d)?", "La télécharger comme sauvegarde %d (page %d) ?", "Scaricarlo come salvataggio %d (pagina %d)?", "Als Spielstand %d (Seite %d) herunterladen?", "¿Descargarla como partida %d (página %d)?", "Downloaden als opgeslagen spel %d (pagina %d)?", "Transferi-lo como jogo guardado %d (página %d)?", "Download det som gemt spil %d (side %d)?", "Ladataanko se tallennukseksi %d (sivu %d)?", "Laste det ned som lagret spill %d (side %d)?", "Ladda ner det som sparat spel %d (sida %d)?", "セーブデータ%d(ページ%d)にダウンロードしますか?",
        "저장 %d (%d페이지)에 다운로드할까요?"}},
    {PTX_CloudSlotsFull, {"All 30 saves are in use: the download will overwrite Save 1. To keep it, delete another save first. Download anyway?", "Les 30 sauvegardes sont utilisées : le téléchargement remplacera la sauvegarde 1. Pour la garder, supprime d'abord une autre sauvegarde. Télécharger quand même ?", "Tutti i 30 salvataggi sono occupati: il download sovrascriverà il salvataggio 1. Per conservarlo, elimina prima un altro salvataggio. Scaricare comunque?", "Alle 30 Spielstände sind belegt: Der Download überschreibt Spielstand 1. Um ihn zu behalten, lösche zuerst einen anderen Spielstand. Trotzdem herunterladen?", "Las 30 partidas están ocupadas: la descarga sobrescribirá la partida 1. Para conservarla, borra antes otra partida. ¿Descargar de todos modos?", "Alle 30 plekken zijn in gebruik: de download overschrijft opgeslagen spel 1. Verwijder eerst een ander opgeslagen spel om het te houden. Toch downloaden?", "Os 30 espaços estão ocupados: a transferência vai substituir o jogo guardado 1. Para o manter, apaga primeiro outro jogo guardado. Transferir mesmo assim?", "Alle 30 pladser er brugt: downloadet overskriver gemt spil 1. Slet først et andet gemt spil for at beholde det. Download alligevel?", "Kaikki 30 tallennuspaikkaa ovat käytössä: lataus korvaa tallennuksen 1. Säilyttääksesi sen poista ensin jokin toinen tallennus. Ladataanko silti?", "Alle 30 plassene er i bruk: nedlastingen overskriver lagret spill 1. Slett et annet lagret spill først for å beholde det. Laste ned likevel?", "Alla 30 platser används: nedladdningen skriver över sparat spel 1. Ta först bort ett annat sparat spel för att behålla det. Ladda ner ändå?", "30このセーブデータがすべて使われています。ダウンロードするとセーブデータ1をうわがきします。のこしたいときは、さきにほかのセーブデータを消してください。ダウンロードしますか?",
        "저장 데이터 30개를 모두 사용 중입니다. 다운로드하면 저장 1을 덮어씁니다. 저장 1을 남기려면 먼저 다른 저장 데이터를 지우세요. 다운로드할까요?"}},
    {PTX_CloudDownloaded, {"Downloaded as Save %d (page %d).", "Téléchargée comme sauvegarde %d (page %d).", "Scaricato come salvataggio %d (pagina %d).", "Als Spielstand %d (Seite %d) heruntergeladen.", "Descargada como partida %d (página %d).", "Gedownload als opgeslagen spel %d (pagina %d).", "Transferido como jogo guardado %d (página %d).", "Downloadet som gemt spil %d (side %d).", "Ladattu tallennukseksi %d (sivu %d).", "Lastet ned som lagret spill %d (side %d).", "Nedladdat som sparat spel %d (sida %d).", "セーブデータ%d(ページ%d)にダウンロードしました。",
        "저장 %d (%d페이지)에 다운로드했습니다."}},
    {PTX_CloudSignIn, {"Sign in to ShadowNet in the SafeHouse launcher first.", "Connecte-toi d'abord à ShadowNet dans le lanceur SafeHouse.", "Accedi prima a ShadowNet nel launcher di SafeHouse.", "Melde dich zuerst im SafeHouse-Launcher bei ShadowNet an.", "Primero inicia sesión en ShadowNet en el lanzador de SafeHouse.", "Meld je eerst aan bij ShadowNet in de SafeHouse-launcher.", "Primeiro inicia sessão no ShadowNet no launcher do SafeHouse.", "Log først ind på ShadowNet i SafeHouse-launcheren.", "Kirjaudu ensin ShadowNetiin SafeHouse-käynnistimessä.", "Logg først inn på ShadowNet i SafeHouse-startprogrammet.", "Logga först in på ShadowNet i SafeHouse-startprogrammet.", "さきにSafeHouseランチャーでShadowNetにサインインしてください。",
        "먼저 SafeHouse 런처에서 ShadowNet에 로그인하세요."}},
    {PTX_CloudVerify, {"Verify your email address in the SafeHouse launcher first.", "Vérifie d'abord ton adresse e-mail dans le lanceur SafeHouse.", "Verifica prima il tuo indirizzo e-mail nel launcher di SafeHouse.", "Bestätige zuerst deine E-Mail-Adresse im SafeHouse-Launcher.", "Primero verifica tu dirección de correo en el lanzador de SafeHouse.", "Bevestig eerst je e-mailadres in de SafeHouse-launcher.", "Primeiro confirma o teu endereço de e-mail no launcher do SafeHouse.", "Bekræft først din e-mailadresse i SafeHouse-launcheren.", "Vahvista ensin sähköpostiosoitteesi SafeHouse-käynnistimessä.", "Bekreft først e-postadressen din i SafeHouse-startprogrammet.", "Bekräfta först din e-postadress i SafeHouse-startprogrammet.", "さきにSafeHouseランチャーでメールアドレスをかくにんしてください。",
        "먼저 SafeHouse 런처에서 이메일 주소를 인증하세요."}},
    {PTX_CloudOfficial, {"ShadowNet is only available in official SafeHouse builds.", "ShadowNet n'est disponible que dans les versions officielles de SafeHouse.", "ShadowNet è disponibile solo nelle versioni ufficiali di SafeHouse.", "ShadowNet gibt es nur in offiziellen SafeHouse-Versionen.", "ShadowNet solo está disponible en las versiones oficiales de SafeHouse.", "ShadowNet is alleen beschikbaar in officiële SafeHouse-versies.", "O ShadowNet só está disponível nas versões oficiais do SafeHouse.", "ShadowNet findes kun i officielle SafeHouse-versioner.", "ShadowNet on käytettävissä vain virallisissa SafeHouse-versioissa.", "ShadowNet finnes bare i offisielle SafeHouse-versjoner.", "ShadowNet finns bara i officiella SafeHouse-versioner.", "ShadowNetはこうしきのSafeHouseでのみ使えます。",
        "ShadowNet은 공식 SafeHouse 버전에서만 사용할 수 있습니다."}},
    {PTX_CloudNetwork, {"ShadowNet cannot be reached right now.", "Impossible de joindre ShadowNet pour le moment.", "Al momento ShadowNet non è raggiungibile.", "ShadowNet ist gerade nicht erreichbar.", "Ahora mismo no se puede conectar con ShadowNet.", "ShadowNet is nu niet bereikbaar.", "Não é possível ligar ao ShadowNet neste momento.", "ShadowNet kan ikke nås lige nu.", "ShadowNetiin ei saada nyt yhteyttä.", "ShadowNet kan ikke nås akkurat nå.", "ShadowNet kan inte nås just nu.", "いまShadowNetにせつぞくできません。",
        "지금은 ShadowNet에 연결할 수 없습니다."}},
    {PTX_CloudFailed, {"Something went wrong. Please try again later.", "Une erreur s'est produite. Réessaie plus tard.", "Qualcosa è andato storto. Riprova più tardi.", "Etwas ist schiefgelaufen. Versuche es später noch einmal.", "Algo ha fallado. Inténtalo de nuevo más tarde.", "Er ging iets mis. Probeer het later opnieuw.", "Algo correu mal. Tenta novamente mais tarde.", "Noget gik galt. Prøv igen senere.", "Jokin meni pieleen. Yritä myöhemmin uudelleen.", "Noe gikk galt. Prøv igjen senere.", "Något gick fel. Försök igen senare.", "うまくいきませんでした。あとでやりなおしてください。",
        "문제가 생겼습니다. 나중에 다시 시도하세요."}},
    {PTX_CloudUnreadable, {"This save cannot be read.", "Cette sauvegarde est illisible.", "Impossibile leggere questo salvataggio.", "Dieser Spielstand kann nicht gelesen werden.", "No se puede leer esta partida.", "Dit opgeslagen spel kan niet worden gelezen.", "Não é possível ler este jogo guardado.", "Dette gemte spil kan ikke læses.", "Tätä tallennusta ei voi lukea.", "Dette lagrede spillet kan ikke leses.", "Det här sparade spelet kan inte läsas.", "このセーブデータは読めません。",
        "이 저장 데이터를 읽을 수 없습니다."}},
    {PTX_CloudWriteFailed, {"The save could not be written.", "Impossible d'écrire la sauvegarde.", "Impossibile scrivere il salvataggio.", "Der Spielstand konnte nicht geschrieben werden.", "No se ha podido escribir la partida.", "Het opgeslagen spel kon niet worden geschreven.", "Não foi possível escrever o jogo guardado.", "Det gemte spil kunne ikke skrives.", "Tallennusta ei voitu kirjoittaa.", "Det lagrede spillet kunne ikke skrives.", "Det sparade spelet kunde inte skrivas.", "セーブデータをほぞんできませんでした。",
        "저장 데이터를 쓸 수 없습니다."}},
    {PTX_SpeedrunSending, {"Sending your time...", "Envoi de ton temps...", "Invio del tempo...", "Deine Zeit wird gesendet...", "Enviando tu tiempo...", "Je tijd wordt verstuurd...", "A enviar o teu tempo...", "Sender din tid...", "Aikaasi lähetetään...", "Sender tiden din...", "Skickar din tid...", "タイムをおくっています...",
        "기록을 보내는 중..."}},
    {PTX_SpeedrunSent, {"Time sent to ShadowNet.", "Temps envoyé à ShadowNet.", "Tempo inviato a ShadowNet.", "Zeit an ShadowNet gesendet.", "Tiempo enviado a ShadowNet.", "Tijd verstuurd naar ShadowNet.", "Tempo enviado para o ShadowNet.", "Tiden er sendt til ShadowNet.", "Aika lähetetty ShadowNetiin.", "Tiden er sendt til ShadowNet.", "Tiden har skickats till ShadowNet.", "タイムをShadowNetにおくりました。",
        "기록을 ShadowNet에 보냈습니다."}},
    {PTX_SpeedrunBest, {"New personal best!", "Nouveau record personnel !", "Nuovo record personale!", "Neue persönliche Bestzeit!", "¡Nuevo récord personal!", "Nieuw persoonlijk record!", "Novo recorde pessoal!", "Ny personlig rekord!", "Uusi henkilökohtainen ennätys!", "Ny personlig rekord!", "Nytt personbästa!", "じこベストこうしん!",
        "개인 최고 기록!"}},
    {PTX_SpeedrunDebug, {"Debug mode is on: the time is not sent.", "Mode débogage activé : le temps n'est pas envoyé.", "Modalità debug attiva: il tempo non viene inviato.", "Debug-Modus ist an: Die Zeit wird nicht gesendet.", "El modo de depuración está activado: el tiempo no se envía.", "Debugmodus staat aan: de tijd wordt niet verstuurd.", "O modo de depuração está ligado: o tempo não é enviado.", "Debug-tilstand er slået til: tiden sendes ikke.", "Virheenkorjaustila on päällä: aikaa ei lähetetä.", "Feilsøkingsmodus er på: tiden sendes ikke.", "Felsökningsläget är på: tiden skickas inte.", "デバッグモードがオンなので、タイムはおくりません。",
        "디버그 모드가 켜져 있어 기록을 보내지 않습니다."}},
    {PTX_SpeedrunMods, {"Mods are active: the time is not sent.", "Des mods sont actifs : le temps n'est pas envoyé.", "Mod attive: il tempo non viene inviato.", "Mods sind aktiv: Die Zeit wird nicht gesendet.", "Hay mods activos: el tiempo no se envía.", "Er zijn mods actief: de tijd wordt niet verstuurd.", "Há mods ativos: o tempo não é enviado.", "Der er aktive mods: tiden sendes ikke.", "Modeja on käytössä: aikaa ei lähetetä.", "Mods er aktive: tiden sendes ikke.", "Moddar är aktiva: tiden skickas inte.", "MODを使っているので、タイムはおくりません。",
        "모드가 켜져 있어 기록을 보내지 않습니다."}},
    {PTX_SpeedrunCheats, {"Cheat codes were used: the time is not sent.", "Des codes de triche ont été utilisés : le temps n'est pas envoyé.", "Sono stati usati dei trucchi: il tempo non viene inviato.", "Cheat-Codes wurden benutzt: Die Zeit wird nicht gesendet.", "Se han usado trucos: el tiempo no se envía.", "Er zijn cheatcodes gebruikt: de tijd wordt niet verstuurd.", "Foram usados códigos de batota: o tempo não é enviado.", "Der er brugt snydekoder: tiden sendes ikke.", "Huijauskoodeja käytettiin: aikaa ei lähetetä.", "Juksekoder ble brukt: tiden sendes ikke.", "Fuskkoder användes: tiden skickas inte.", "チートを使ったので、タイムはおくりません。",
        "치트 코드를 사용하여 기록을 보내지 않습니다."}},
    {PTX_SpeedrunNotSent, {"The time could not be sent.", "Impossible d'envoyer le temps.", "Impossibile inviare il tempo.", "Die Zeit konnte nicht gesendet werden.", "No se ha podido enviar el tiempo.", "De tijd kon niet worden verstuurd.", "Não foi possível enviar o tempo.", "Tiden kunne ikke sendes.", "Aikaa ei voitu lähettää.", "Tiden kunne ikke sendes.", "Tiden kunde inte skickas.", "タイムをおくれませんでした。",
        "기록을 보낼 수 없습니다."}},
    {PTX_VehicleEnter, {"Get in", "Monter", "Sali", "Einsteigen", "Subir", "Instappen", "Entrar",
        "Stig ind", "Nouse kyytiin", "Stig inn", "Kliv in", "のる", "타기"}},
    {PTX_VehicleExit, {"Get out", "Descendre", "Scendi", "Aussteigen", "Bajar", "Uitstappen", "Sair",
        "Stig ud", "Nouse kyydistä", "Stig ut", "Kliv ur", "おりる", "내리기"}},
    {PTX_Vehicles, {"Vehicles", "Véhicules", "Veicoli", "Fahrzeuge", "Vehículos", "Voertuigen", "Veículos",
        "Køretøjer", "Ajoneuvot", "Kjøretøy", "Fordon", "くるま", "차량"}},
    {PTX_VehicleSpawn, {"Spawn in front", "Placer devant", "Posiziona davanti", "Vorn abstellen", "Colocar delante", "Plaats voor je", "Colocar à frente",
        "Placér foran", "Sijoita eteen", "Plasser foran", "Placera framför", "まえにおく", "앞에 놓기"}},
    {PTX_VehicleMove, {"Move in front", "Déplacer devant", "Sposta davanti", "Nach vorn bewegen", "Mover delante", "Verplaats voor je", "Mover para a frente",
        "Flyt frem", "Siirrä eteen", "Flytt frem", "Flytta fram", "まえにうごかす", "앞으로 옮기기"}},
    {PTX_VehicleRemove, {"Remove vehicle", "Retirer le véhicule", "Rimuovi veicolo", "Fahrzeug entfernen", "Retirar vehículo", "Verwijder auto", "Remover veículo",
        "Fjern køretøj", "Poista ajoneuvo", "Fjern kjøretøy", "Ta bort fordon", "くるまをけす", "차량 없애기"}},
    {PTX_VehicleChoose, {"Choose", "Choisir", "Scegli", "Wählen", "Elegir", "Kies", "Escolher",
        "Vælg", "Valitse", "Velg", "Välj", "えらぶ", "선택"}},
    {PTX_VehicleBack, {"Back", "Retour", "Indietro", "Zurück", "Volver", "Terug", "Voltar",
        "Tilbage", "Takaisin", "Tilbake", "Tillbaka", "もどる", "뒤로"}},
    {PTX_VehicleNoParking, {"No room for the vehicle", "Pas de place pour le véhicule", "Non c'è spazio per il veicolo",
        "Kein Platz für das Fahrzeug", "No hay espacio para el vehículo", "Geen plek voor de auto", "Sem espaço para o veículo",
        "Ingen plads til køretøjet", "Ei tilaa ajoneuvolle", "Ingen plass til kjøretøyet", "Ingen plats för fordonet", "くるまをおくばしょがない",
        "차량을 놓을 공간이 없습니다"}},
    {PTX_VehicleReturnFirst, {"Return this vehicle first", "Rentrez ce véhicule d'abord", "Prima ritira il veicolo", "Erst dieses Fahrzeug zurückgeben", "Devuelve primero este vehículo", "Breng eerst dit voertuig terug", "Devolve este veículo primeiro",
        "Aflever først dette køretøj", "Palauta tämä ajoneuvo ensin", "Lever dette kjøretøyet først", "Lämna tillbaka fordonet först", "さきにくるまをもどす",
        "이 차량을 먼저 반납하세요"}},
    {PTX_ShaderPage, {"Shaders...", "Shaders...", "Shader...", "Shader...", "Shaders...", "Shaders...",
        "Shaders...", "Shadere...", "Varjostimet...", "Shadere...", "Shaders...", "シェーダー...", "셰이더..."}},
    {PTX_ShaderEffects, {"All effects", "Tous les effets", "Tutti gli effetti", "Alle Effekte", "Todos los efectos", "Alle effecten",
        "Todos os efeitos", "Alle effekter", "Kaikki tehosteet", "Alle effekter", "Alla effekter", "すべてのエフェクト", "모든 효과"}},
    {PTX_ShaderSky, {"Sky", "Ciel", "Cielo", "Himmel", "Cielo", "Hemel",
        "Céu", "Himmel", "Taivas", "Himmel", "Himmel", "そら", "하늘"}},
    {PTX_ShaderMoon, {"Moon", "Lune", "Luna", "Mond", "Luna", "Maan",
        "Lua", "Måne", "Kuu", "Måne", "Måne", "つき", "달"}},
    {PTX_ShaderClouds, {"Cloud density", "Densité nuageuse", "Densità nubi", "Wolkendichte", "Densidad de nubes", "Wolkendichtheid",
        "Densidade de nuvens", "Skytæthed", "Pilvien tiheys", "Skytetthet", "Molntäthet", "くものこさ", "구름 밀도"}},
    {PTX_ShaderFog, {"Fog density", "Brume", "Densità nebbia", "Nebeldichte", "Densidad de niebla", "Mistdichtheid",
        "Nevoeiro", "Tågetæthed", "Sumun tiheys", "Tåketetthet", "Dimtäthet", "きりのこさ", "안개 밀도"}},
    {PTX_ShaderGuardLights, {"Guard lights in fog", "Faisceaux de garde", "Luci nella nebbia", "Licht im Nebel", "Luces en la niebla", "Lichtbundels in mist",
        "Luzes no nevoeiro", "Lys i tåge", "Valot sumussa", "Lys i tåke", "Ljus i dimma", "きりのライト", "안개 속 경비병 조명"}},
    {PTX_ShaderWater, {"Water", "Eau", "Acqua", "Wasser", "Agua", "Water",
        "Água", "Vand", "Vesi", "Vann", "Vatten", "みず", "물"}},
    {PTX_ShaderReflections, {"Water reflections", "Reflets sur l'eau", "Riflessi sull'acqua", "Wasserspiegelung", "Reflejos en el agua", "Waterreflecties",
        "Reflexos na água", "Spejlinger i vand", "Veden heijastukset", "Speilinger i vann", "Vattenspeglingar", "みずのはんしゃ", "수면 반사"}},
    {PTX_ShaderFoam, {"Foam", "Écume", "Schiuma", "Gischt", "Espuma", "Schuim",
        "Espuma", "Skum", "Vaahto", "Skum", "Skum", "あわ", "거품"}},
    {PTX_ShaderReset, {"Reset shaders", "Rétablir les shaders", "Ripristina shader", "Shader zurücksetzen", "Restablecer shaders", "Shaders herstellen",
        "Repor shaders", "Nulstil shadere", "Palauta varjostimet", "Tilbakestill shadere", "Återställ shaders", "シェーダーをリセット", "셰이더 초기화"}},
    {PTX_ShaderBloom, {"Bloom", "Halo lumineux", "Bagliore", "Leuchten", "Resplandor", "Lichtgloed",
        "Brilho difuso", "Lysglød", "Valon hehku", "Lysglød", "Ljussken", "ひかりのにじみ", "빛 번짐"}},
    {PTX_ShaderGrading, {"Color grading", "Étalonnage", "Tonalità", "Farbkorrektur", "Ajuste de color", "Kleurcorrectie",
        "Ajuste de cor", "Farvejustering", "Värisäätö", "Fargejustering", "Färgjustering", "いろちょうせい", "색 보정"}},
    {PTX_ShaderPathTracing, {"Screen-space lighting", "Éclairage à l'écran", "Luce a schermo", "Licht im Bildraum", "Luz en pantalla", "Schermruimtebelichting",
        "Luz no ecrã", "Lys i skærmrummet", "Ruututilan valaistus", "Lys i skjermrommet", "Ljus i skärmutrymmet", "がめんのライティング", "화면 공간 조명"}},
    {PTX_ShaderBalance, {"Balance", "Équilibre", "Equilibrio", "Balance", "Equilibrio", "Balans",
        "Equilíbrio", "Balance", "Tasapaino", "Balanse", "Balans", "バランス", "균형"}},
    {PTX_GraphicsPreset, {"Graphics", "Graphismes", "Grafica", "Grafik", "Gráficos", "Beeldkwaliteit",
        "Gráficos", "Grafik", "Grafiikka", "Grafikk", "Grafik", "がしつ", "그래픽 품질"}},
    {PTX_PresetCustom, {"Custom", "Personnalisé", "Personalizzato", "Eigene", "Personalizado", "Aangepast",
        "Personalizado", "Egen", "Mukautettu", "Egen", "Anpassad", "カスタム", "사용자 지정"}},
    {PTX_PresetLow, {"Low", "Basse", "Bassa", "Niedrig", "Baja", "Laag",
        "Baixa", "Lav", "Matala", "Lav", "Låg", "ひくい", "낮음"}},
    {PTX_PresetMedium, {"Medium", "Moyenne", "Media", "Mittel", "Media", "Gemiddeld",
        "Média", "Middel", "Keskitaso", "Middels", "Medel", "ふつう", "보통"}},
    {PTX_PresetHigh, {"High", "Élevée", "Alta", "Hoch", "Alta", "Hoog",
        "Alta", "Høj", "Korkea", "Høy", "Hög", "たかい", "높음"}},
    {PTX_PresetUltra, {"Ultra", "Ultra", "Ultra", "Ultra", "Ultra", "Ultra",
        "Ultra", "Ultra", "Ultra", "Ultra", "Ultra", "ウルトラ", "울트라"}},
    {PTX_PresetCinematic, {"Cinematic", "Cinéma", "Cinema", "Kino", "Cine", "Filmisch",
        "Cinema", "Film", "Elokuva", "Film", "Film", "シネマ", "시네마틱"}},
    {PTX_CinematicFallback, {"Ultra (auto)", "Ultra (auto)", "Ultra (auto)", "Ultra (Auto)", "Ultra (auto)", "Ultra (auto)",
        "Ultra (auto)", "Ultra (auto)", "Ultra (auto)", "Ultra (auto)", "Ultra (auto)", "ウルトラ (じどう)", "울트라 (자동)"}},
    // P: Graphics in the pause menu
    {PTX_GfxDisplay, {"Display", "Écran", "Schermo", "Anzeige", "Pantalla", "Scherm",
        "Ecrã", "Skærm", "Näyttö", "Skjerm", "Skärm", "がめん", "화면"}},
    {PTX_GfxWorld, {"World", "Monde", "Mondo", "Welt", "Mundo", "Wereld",
        "Mundo", "Verden", "Maailma", "Verden", "Värld", "ワールド", "세계"}},
    {PTX_GfxTextures, {"Textures", "Textures", "Texture", "Texturen", "Texturas", "Textures",
        "Texturas", "Teksturer", "Tekstuurit", "Teksturer", "Texturer", "テクスチャ", "텍스처"}},
    {PTX_GfxMaterials, {"Materials", "Matériaux", "Materiali", "Materialien", "Materiales", "Materialen",
        "Materiais", "Materialer", "Materiaalit", "Materialer", "Material", "マテリアル", "재질"}},
    {PTX_GfxShaders, {"Shaders", "Shaders", "Shader", "Shader", "Shaders", "Shaders",
        "Shaders", "Shadere", "Varjostimet", "Shadere", "Shaders", "シェーダー", "셰이더"}},
    {PTX_GfxScale, {"Render scale", "Échelle de rendu", "Scala di rendering", "Renderskalierung", "Escala de renderizado", "Renderschaal",
        "Escala de renderização", "Renderingsskala", "Piirtotarkkuus", "Gjengivelsesskala", "Renderingsskala", "レンダリングスケール", "렌더링 배율"}},
    {PTX_GfxAniso, {"Anisotropic filtering", "Filtrage anisotrope", "Filtro anisotropico", "Anisotroper Filter", "Filtro anisotrópico", "Anisotrope filtering",
        "Filtro anisotrópico", "Anisotropisk filter", "Anisotrooppinen suodatus", "Anisotropisk filter", "Anisotropisk filtrering", "テクスチャフィルター", "비등방성 필터링"}},
    {PTX_GfxMipFilter, {"Mipmap filtering", "Filtre mipmap", "Filtro mipmap", "Mipmap-Filter", "Filtro mipmap", "Mipmapfilter",
        "Filtro mipmap", "Mipmap-filter", "Mipmap-suodatus", "Mipmap-filter", "Mipmap-filter", "ミップマップフィルター", "밉맵 필터"}},
    {PTX_GfxBias, {"Mip bias", "Décalage mip", "Bias mip", "Mip-Versatz", "Sesgo mip", "Mipverschuiving",
        "Desvio mip", "Mip-forskydning", "Mip-siirtymä", "Mip-forskyvning", "Mip-förskjutning", "ミップバイアス", "밉맵 편향"}},
    {PTX_GfxMaxMip, {"Max mip level", "Niveau mip max.", "Livello mip max.", "Max. Mip-Stufe", "Nivel mip máx.", "Max. mipniveau",
        "Nível mip máx.", "Maks. mip-niveau", "Suurin mip-taso", "Maks. mip-nivå", "Max. mip-nivå", "ミップレベル", "최대 밉맵 단계"}},
    {PTX_GfxBilinear, {"Bilinear", "Bilinéaire", "Bilineare", "Bilinear", "Bilineal", "Bilineair",
        "Bilinear", "Bilineær", "Bilineaarinen", "Bilineær", "Bilinjär", "バイリニア", "이중 선형"}},
    {PTX_GfxTrilinear, {"Trilinear", "Trilinéaire", "Trilineare", "Trilinear", "Trilineal", "Trilineair",
        "Trilinear", "Trilineær", "Trilineaarinen", "Trilineær", "Trilinjär", "トライリニア", "삼중 선형"}},
    {PTX_GfxFull, {"Full", "Tous", "Tutti", "Alle", "Todos", "Alle",
        "Todos", "Alle", "Kaikki", "Alle", "Alla", "すべて", "전체"}},
    {PTX_GfxBaseOnly, {"Base only", "Base seule", "Solo base", "Nur Basis", "Solo base", "Alleen basis",
        "Só base", "Kun basis", "Vain perus", "Kun basis", "Endast bas", "ベースのみ", "기본만"}},
    {PTX_GfxPom, {"Depth (POM)", "Profondeur (POM)", "Profondità (POM)", "Tiefe (POM)", "Profundidad (POM)", "Diepte (POM)",
        "Profundidade (POM)", "Dybde (POM)", "Syvyys (POM)", "Dybde (POM)", "Djup (POM)", "ふかさ (POM)", "깊이 (POM)"}},
    {PTX_GfxPbr, {"Lighting (PBR)", "Éclairage (PBR)", "Luce (PBR)", "Licht (PBR)", "Iluminación (PBR)", "Belichting (PBR)",
        "Luz (PBR)", "Lys (PBR)", "Valo (PBR)", "Lys (PBR)", "Ljus (PBR)", "ひかり (PBR)", "조명 (PBR)"}},
    {PTX_GfxRange, {"POM distance", "Distance POM", "Distanza POM", "POM-Reichweite", "Distancia POM", "POM-afstand",
        "Distância POM", "POM-afstand", "POM-etäisyys", "POM-avstand", "POM-avstånd", "POMのきょり", "POM 거리"}},
    {PTX_GfxFade, {"POM fade", "Transition POM", "Transizione POM", "POM-Übergang", "Transición POM", "POM-overgang",
        "Transição POM", "POM-overgang", "POM-häivytys", "POM-overgang", "POM-övergång", "POMフェード", "POM 전환"}},
    {PTX_GfxPack, {"Shader pack", "Pack de shaders", "Pacchetto shader", "Shaderpaket", "Pack de shaders", "Shaderpakket",
        "Pacote de shaders", "Shaderpakke", "Varjostinpaketti", "Shaderpakke", "Shaderpaket", "シェーダーパック", "셰이더 팩"}},
    {PTX_GfxBounces, {"Light bounces", "Rebonds de lumière", "Rimbalzi di luce", "Lichtreflexionen", "Rebotes de luz", "Lichtkaatsingen",
        "Reflexos de luz", "Lysrefleksioner", "Valon heijastukset", "Lysrefleksjoner", "Ljusreflektioner", "ひかりのはんしゃ", "빛 반사 횟수"}},
    {PTX_GfxReload, {"Reload from disk", "Recharger les fichiers", "Ricarica file", "Dateien neu laden", "Recargar archivos", "Bestanden herladen",
        "Recarregar ficheiros", "Genindlæs filer", "Lataa tiedostot uudelleen", "Last inn filer på nytt", "Läs in filer igen", "よみなおす", "파일 다시 불러오기"}},
    {PTX_GfxWatch, {"Auto-reload edits", "Rechargement auto", "Ricarica automatica", "Automatisch neu laden", "Recarga automática", "Automatisch herladen",
        "Recarga automática", "Genindlæs automatisk", "Automaattinen lataus", "Last inn automatisk", "Läs in automatiskt", "じどうよみこみ", "자동 새로 고침"}},
    {PTX_GfxLocal, {"Local", "Local", "Locale", "Lokal", "Local", "Lokaal",
        "Local", "Lokal", "Paikallinen", "Lokal", "Lokal", "ローカル", "로컬"}},
    {PTX_GfxInactive, {"Enable Shader Engine in Mods and restart the game.", "Active Shader Engine dans Mods et relance le jeu.", "Attiva Shader Engine in Mod e riavvia il gioco.", "Shader Engine unter Mods aktivieren und das Spiel neu starten.", "Activa Shader Engine en Mods y reinicia el juego.", "Schakel Shader Engine in bij Mods en herstart het spel.",
        "Ativa o Shader Engine em Mods e reinicia o jogo.", "Aktivér Shader Engine i Mods, og genstart spillet.", "Ota Shader Engine käyttöön modeissa ja käynnistä peli uudelleen.", "Slå på Shader Engine i Mods og start spillet på nytt.", "Aktivera Shader Engine i Mods och starta om spelet.", "ModsでShader Engineをオンにしてさいきどう", "모드에서 Shader Engine을 켜고 게임을 다시 시작하세요."}},
    {PTX_GfxTrust, {"Only load shaders you trust.", "Ne charge que des shaders fiables.", "Carica solo shader affidabili.", "Nur vertrauenswürdige Shader laden.", "Carga solo shaders de confianza.", "Laad alleen shaders die je vertrouwt.",
        "Carrega só shaders de confiança.", "Indlæs kun shadere, du stoler på.", "Lataa vain luotettavia varjostimia.", "Last kun inn shadere du stoler på.", "Läs bara in shaders du litar på.", "しんらいできるシェーダーのみ", "신뢰할 수 있는 셰이더만 불러오세요."}},
    {PTX_GfxPackError, {"Shader error. Check the log.", "Erreur de shader. Consulte le journal.", "Errore shader. Controlla il registro.", "Shaderfehler. Siehe Protokoll.", "Error de shader. Consulta el registro.", "Shaderfout. Controleer het logboek.",
        "Erro de shader. Consulta o registo.", "Shaderfejl. Se loggen.", "Varjostinvirhe. Katso loki.", "Shaderfeil. Se loggen.", "Shaderfel. Se loggen.", "シェーダーエラー", "셰이더 오류. 로그를 확인하세요."}},
    {PTX_GfxSaveError, {"Settings could not be saved.", "Réglages non enregistrés.", "Impossibile salvare le impostazioni.", "Einstellungen nicht gespeichert.", "No se pudieron guardar los ajustes.", "Instellingen konden niet worden opgeslagen.",
        "Não foi possível guardar as opções.", "Kunne ikke gemme indstillinger.", "Asetuksia ei voitu tallentaa.", "Kunne ikke lagre innstillingene.", "Inställningarna kunde inte sparas.", "せっていをセーブできません", "설정을 저장하지 못했습니다."}},
    {PTX_GfxCustomHint, {"Editing preset values switches to Custom.", "Changer les valeurs du profil passe en mode personnalisé.", "Modifica i valori del profilo per passare a Personalizzato.", "Profilwerte ändern wechselt zu Eigene.", "Cambiar valores del perfil activa Personalizado.", "Wijzig een profielwaarde om over te gaan naar Aangepast.",
        "Alterar valores do perfil ativa o modo Personalizado.", "Ændres profilværdier, skiftes der til Egen.", "Profiilin muokkaus vaihtaa tilaan Mukautettu.", "Endring av profilverdier bytter til Egen.", "Ändrar du profilvärden aktiveras Anpassad.", "へんこうするとカスタムになります", "기본값을 바꾸면 사용자 지정으로 전환합니다."}},
    {PTX_GfxRestart, {"Filter changes take effect after restart.", "Les filtres changent au redémarrage.", "I filtri cambiano al riavvio.", "Filteränderungen gelten nach dem Neustart.", "Los filtros cambian al reiniciar.", "Filters veranderen na een herstart.",
        "Os filtros mudam ao reiniciar.", "Filtre ændres ved genstart.", "Suodattimet vaihtuvat uudelleenkäynnistyksessä.", "Filtre endres etter omstart.", "Filtren ändras vid omstart.", "フィルターはさいきどうでかわります", "다시 시작하면 필터가 바뀝니다."}},
    {PTX_GfxFsrHint, {"Changing this setting turns off FSR 1.", "Ce réglage désactive FSR 1.", "La modifica disattiva FSR 1.", "Ändern deaktiviert FSR 1.", "Cambiar este ajuste desactiva FSR 1.", "Wijzig je deze waarde, dan gaat FSR 1 uit.",
        "Alterar esta opção desativa o FSR 1.", "Ændringer slår FSR 1 fra.", "Muutos poistaa FSR 1:n käytöstä.", "Endring slår av FSR 1.", "Ändring stänger av FSR 1.", "へんこうするとFSR 1はオフになります", "이 설정을 바꾸면 FSR 1이 꺼집니다."}},
    {PTX_GfxMaterialHint, {"Only compatible materials show these effects.", "Ces effets exigent des matériaux compatibles.", "Gli effetti richiedono materiali compatibili.", "Nur kompatible Materialien zeigen diese Effekte.", "Solo los materiales compatibles muestran estos efectos.", "Deze effecten zijn zichtbaar op geschikte materialen.",
        "Só materiais compatíveis mostram estes efeitos.", "Kun egnede materialer viser disse effekter.", "Vain sopivat materiaalit näyttävät nämä tehosteet.", "Bare egnede materialer viser disse effektene.", "Endast lämpliga material visar dessa effekter.", "たいおうするマテリアルのみ", "지원하는 재질에만 효과가 표시됩니다."}},
    {PTX_GfxRangeHint, {"A shorter distance reduces GPU load.", "Une distance plus courte allège le travail du GPU.", "Una distanza minore riduce il carico della GPU.", "Eine kürzere Distanz entlastet die GPU.", "Una distancia menor reduce la carga de la GPU.", "Een kortere afstand ontlast de videokaart.",
        "Uma distância menor reduz o esforço da GPU.", "Kortere afstand aflaster grafikprocessoren.", "Lyhyempi etäisyys keventää GPU:n kuormaa.", "Kortere avstand avlaster grafikkortet.", "Kortare avstånd avlastar grafikkortet.", "きょりをみじかくするとGPUのふたんがへります", "거리가 짧을수록 GPU 부하가 줄어듭니다."}},
};
// clang-format on
static_assert(std::size(s_arow) == PTX_Max, "one row per PTX");

constexpr bool FRowsInOrder()
{
    for (int i = 0; i < PTX_Max; ++i)
        if (s_arow[i].ptx != i) return false;
    return true;
}
static_assert(FRowsInOrder(), "the rows in PTX order");

int IlangTable()
{
    // (the text's language: a store language's own, or the disc's that it falls back to; region.h LangText)
    // (test: SLY2N_PORTTEXTLANG=N the PC texts' column N (0..12) whatever the game's language: their layouts' screenshots)
    static const int s_langTest = std::getenv("SLY2N_PORTTEXTLANG") ? std::atoi(std::getenv("SLY2N_PORTTEXTLANG")) : -1;
    const int lang = s_langTest >= 0 ? s_langTest : LangText();
    const int ilang = lang >= 0 && lang < CLANG ? lang : LANG_English;
    // (the Japanese column needs a font with kana: no disc the port plays has one (SLY2N_FONTLIST), its text would draw
    // blank, so English; the Korean column needs the Korean disc's font, langstore.h; the Latin columns are folded to the font's
    // letters: StrToGameText)
    if (ilang == LANG_Japanese || (ilang == LANG_Korean && !FKoreanTextShown())) return LANG_English;
    return ilang;
}

const char* SzRow(PTX ptx) { return s_arow[ptx].asz[IlangTable()]; }

#include "porttext_actions.inc"

// the language writes decimals with a comma
bool FDecimalComma()
{
    switch (IlangTable())
    {
    case LANG_English: case LANG_Japanese: case LANG_Korean: return false;
    default: return true;
    }
}
}  // namespace

std::string StrToGameText(const std::string& utf8)
{
    // the game's text keeps characters >= 0x80 as UTF-8 already (region.h)
    if (FWideText())
    {
        const int ilang = IlangTable();
        return ilang == LANG_Japanese || ilang == LANG_Korean ? utf8 : StrFoldLatinForWideFont(utf8, ilang);   // (langstore.h)
    }
    // the other discs' text is Latin-1 (their fonts' glyphs 0x20..0xFF)
    std::string out;
    out.reserve(utf8.size());
    for (size_t i = 0; i < utf8.size();)
    {
        const uint8_t b = uint8_t(utf8[i]);
        uint32_t ch = b;
        size_t cb = 1;
        if (b >= 0xC0 && b < 0xE0 && i + 1 < utf8.size()) { ch = ((b & 0x1Fu) << 6) | (uint8_t(utf8[i + 1]) & 0x3Fu); cb = 2; }
        else if (b >= 0xE0 && b < 0xF0 && i + 2 < utf8.size()) { ch = 0x100; cb = 3; }
        else if (b >= 0xF0) { ch = 0x100; cb = 4; }
        out += ch < 0x100 ? char(ch) : '?';
        i += cb;
    }
    return out;
}

bool FQuitToLauncher()
{
    static const bool s_f = [] {
        const char* sz = std::getenv("SAFEHOUSE_LAUNCHER");
        return sz && std::string(sz) == "collection";
    }();
    return s_f;
}

std::string StrPort(PTX ptx)
{
    if (ptx < 0 || ptx >= PTX_Max) return "";
    return StrToGameText(SzRow(ptx));
}

std::string StrPortActionName(cane::sly2input::Action action)
{
    const size_t index = size_t(action);
    if (index >= cane::sly2input::kActionCount) return {};
    const int lang = IlangTable();
    return StrToGameText(lang == LANG_English ? cane::sly2input::kActions[index].label : s_actionNames[index].text[lang - 1]);
}

std::string StrPortActionGroup(std::string_view group)
{
    const int lang = IlangTable();
    if (lang != LANG_English)
        for (const auto& row : s_actionGroups)
            if (row.group == group) return StrToGameText(row.text[lang - 1]);
    return StrToGameText(std::string(group));
}

std::string StrPortValue(PTX ptxLabel, const std::string& value) { return StrPort(ptxLabel) + StrPort(PTX_Sep) + value; }

std::string StrPortOnOff(PTX ptxLabel, bool f) { return StrPortValue(ptxLabel, StrPort(f ? PTX_On : PTX_Off)); }

std::string StrPortDecimal(float g, int cdigits)
{
    char ach[32];
    std::snprintf(ach, sizeof(ach), "%.*f", cdigits, double(g));
    std::string str = ach;
    if (FDecimalComma())
        for (char& ch : str)
            if (ch == '.') ch = ',';
    return str;
}

bool FPortEnglish() { return IlangTable() == LANG_English; }

std::string StrPortKeyName(int key)
{
    if (FPortEnglish()) return PchzKeyName(key);
    char ach[96];
    auto fmt = [&](PTX ptx, const char* szArg) {
        std::snprintf(ach, sizeof(ach), SzRow(ptx), szArg);
        return StrToGameText(ach);
    };
    namespace st = cane::settings;
    if (st::mouseBinding(key))
    {
        const int i = key - st::kMouseBindingBase;
        switch (i)
        {
        case 0: return StrPort(PTX_MouseLeft);
        case 1: return StrPort(PTX_MouseRight);
        case 2: return StrPort(PTX_MouseMiddle);
        case 8: return StrPort(PTX_WheelUp);
        case 9: return StrPort(PTX_WheelDown);
        default:
            if (i >= 3 && i <= 7)
            {
                std::snprintf(ach, sizeof(ach), SzRow(PTX_MouseN), i + 1);
                return StrToGameText(ach);
            }
            return StrPort(PTX_Mouse);
        }
    }
    switch (key)
    {
    case GLFW_KEY_UNKNOWN: return StrPort(PTX_KeyUnbound);
    case GLFW_KEY_SPACE: return StrPort(PTX_KeySpace);
    case GLFW_KEY_UP: return StrPort(PTX_KeyUp);
    case GLFW_KEY_DOWN: return StrPort(PTX_KeyDown);
    case GLFW_KEY_LEFT: return StrPort(PTX_KeyLeft);
    case GLFW_KEY_RIGHT: return StrPort(PTX_KeyRight);
    case GLFW_KEY_LEFT_SHIFT: return fmt(PTX_KeyLeftMod, "Shift");
    case GLFW_KEY_RIGHT_SHIFT: return fmt(PTX_KeyRightMod, "Shift");
    case GLFW_KEY_LEFT_CONTROL: return fmt(PTX_KeyLeftMod, IlangTable() == LANG_German ? "Strg" : "Ctrl");
    case GLFW_KEY_RIGHT_CONTROL: return fmt(PTX_KeyRightMod, IlangTable() == LANG_German ? "Strg" : "Ctrl");
    case GLFW_KEY_LEFT_ALT: return fmt(PTX_KeyLeftMod, "Alt");
    case GLFW_KEY_RIGHT_ALT: return fmt(PTX_KeyRightMod, "Alt");
    default: break;
    }
    // (the layout's own key names come from the system as UTF-8: "Ö" on a Swedish keyboard)
    return StrToGameText(PchzKeyName(key));
}

// ------------------------------------------------------------ the PC wording of the game's own messages
// The PS2's memory card messages, said for a PC (the save data in the save folder, "do not close the game"): the USA /
// European ids (USA ids; the European discs' are the same below 0x6D) in English .. Swedish (the game's language
// order without Japanese), and the Japanese disc's own ids (its messages differ). All P (ours), in each language's
// own terms of the original messages (its save file, auto-save and "save game" option, its "you" / imperative). Null:
// that language's original says nothing of the PS2 (the European headset options).
namespace
{
struct PCROW
{
    int idUsa;
    const char* asz[11];
};
// clang-format off
constexpr PCROW s_apcrow[] = {
    {0x11, {
        "No save folder was found\n\nSly 2 requires 100 KB of free space\n\nPlease check the save folder or you will not be able to save your progress\n",
        "Aucun dossier de sauvegarde n'a été trouvé.\n\nSly 2 nécessite 100 KB d'espace libre.\n\nVérifie le dossier de sauvegarde, sinon tu ne pourras pas sauvegarder ta partie.\n",
        "Nessuna cartella di salvataggio trovata.\n\nSly 2 richiede 100 KB di spazio libero.\n\nControlla la cartella di salvataggio, altrimenti sarà impossibile salvare i progressi.\n",
        "Es wurde kein Speicherordner gefunden.\n\nSly 2 benötigt 100 KB freien Speicherplatz.\n\nBitte überprüfe den Speicherordner, sonst kannst du deinen Spielstand nicht speichern.\n",
        "No se ha encontrado la carpeta de partidas guardadas.\n\nSly 2 requiere 100KB de espacio libre.\n\nComprueba la carpeta de partidas guardadas o no podrás guardar tus datos.\n",
        "Er is geen map voor opgeslagen spellen gevonden\n\nSly 2 vereist 100 KB vrije ruimte\n\nControleer de map, anders kun je je voortgang niet opslaan\n",
        "Não foi encontrada nenhuma pasta de jogos guardados\n\nO Sly 2 requer 100 KB de espaço livre\n\nVerifica a pasta de jogos guardados ou não poderás guardar o progresso do jogo\n",
        "Der blev ikke fundet nogen mappe til gemte spil\n\nSly 2 kræver 100 KB ledig plads\n\nKontrollér mappen, ellers kan du ikke gemme udviklingen i spillet\n",
        "Tallennuskansiota ei löytynyt\n\nSly 2 vaatii 100 KB vapaata tilaa\n\nTarkista tallennuskansio, muuten et voi tallentaa edistymistäsi\n",
        "Fant ingen mappe for lagrede spill\n\nSly 2 trenger 100 KB ledig plass\n\nKontroller mappen, ellers vil du ikke kunne lagre\n",
        "Ingen mapp för sparade spel hittades\n\nSly 2 kräver 100 KB ledigt utrymme\n\nKontrollera mappen, annars kommer du inte att kunna spara dina framsteg\n"}},
    {0x12, {
        "The Sly 2 save data could not be read\n\nIf you do not reset it then you will not be able to save your progress\n\nDo you want to reset it?",
        "Les données de sauvegarde de Sly 2 sont illisibles.\n\nSi tu ne les réinitialises pas, tu ne pourras pas sauvegarder ta partie.\n\nRéinitialiser les données ?",
        "Impossibile leggere i dati di salvataggio di Sly 2.\n\nSe non verranno reimpostati sarà impossibile salvare i progressi.\n\nVuoi reimpostarli?",
        "Die Sly 2-Speicherdaten können nicht gelesen werden.\n\nWenn du sie nicht zurücksetzt, kannst du deinen Spielstand nicht speichern.\n\nMöchtest du sie zurücksetzen?",
        "No se pueden leer los datos guardados de Sly 2.\n\nSi no los restableces, no podrás guardar tus datos.\n\n¿Deseas restablecerlos?",
        "De opgeslagen gegevens van Sly 2 kunnen niet worden gelezen\n\nAls je ze niet opnieuw instelt, kun je je voortgang niet opslaan\n\nWil je ze opnieuw instellen?",
        "Não é possível ler os dados guardados do Sly 2\n\nSe não os repuseres, não poderás guardar o progresso do jogo\n\nQueres repor os dados?",
        "Sly 2-lagerdataene kan ikke læses\n\nHvis du ikke nulstiller dem, kan du ikke gemme udviklingen i spillet\n\nVil du nulstille dem?",
        "Sly 2 -tallennustietoja ei voi lukea\n\nJos et palauta niitä alkutilaan, et voi tallentaa edistymistäsi\n\nPalautetaanko tallennustiedot alkutilaan?",
        "Sly 2-lagringsdataene kan ikke leses\n\nHvis du ikke tilbakestiller dem, vil du ikke kunne lagre\n\nVil du tilbakestille dem?",
        "Sparinformationen för Sly 2 kan inte läsas\n\nOm du inte återställer den så kommer du inte att kunna spara dina framsteg\n\nVill du återställa den?"}},
    {0x13, {
        "\nResetting the Sly 2 save data\n\nPlease do not close the game\n",
        "\nRéinitialisation des données de sauvegarde de Sly 2.\n\nNe pas fermer le jeu.\n",
        "\nReimpostazione dei dati di salvataggio di Sly 2 in corso...\n\nNon chiudere il gioco!\n",
        "\nSetzt die Sly 2-Speicherdaten zurück.\n\nBitte das Spiel nicht beenden.\n",
        "\nRestableciendo los datos guardados de Sly 2...\n\nNo cierres el juego.\n",
        "\nBezig met het opnieuw instellen van de opgeslagen gegevens van Sly 2\n\nSluit het spel niet af\n",
        "\nA repor os dados guardados do Sly 2\n\nNão feches o jogo\n",
        "\nNulstiller Sly 2-lagerdataene\n\nDu må ikke lukke spillet\n",
        "\nPalautetaan Sly 2 -tallennustietoja alkutilaan\n\nÄlä sulje peliä\n",
        "\nTilbakestiller Sly 2-lagringsdataene\n\nIkke lukk spillet\n",
        "\nÅterställer sparinformationen för Sly 2\n\nAvsluta inte spelet\n"}},
    {0x14, {
        "An error occurred while resetting the Sly 2 save data\n\nYou will not be able to save your progress\n",
        "Erreur lors de la réinitialisation des données de sauvegarde de Sly 2.\n\nTu ne pourras pas sauvegarder ta partie.\n",
        "Errore durante la reimpostazione dei dati di salvataggio di Sly 2.\n\nSarà impossibile salvare i progressi.\n",
        "Fehler beim Zurücksetzen der Sly 2-Speicherdaten.\n\nDu kannst deinen Spielstand nicht speichern.\n",
        "Se ha producido un error al restablecer los datos guardados de Sly 2.\n\nNo podrás guardar tus datos.\n",
        "Er is een fout opgetreden bij het opnieuw instellen van de opgeslagen gegevens van Sly 2\n\nJe kunt je voortgang niet opslaan\n",
        "Ocorreu um erro ao repor os dados guardados do Sly 2\n\nNão poderás guardar o progresso do jogo\n",
        "Der opstod en fejl under nulstillingen af Sly 2-lagerdataene\n\nDu kan ikke gemme udviklingen i spillet\n",
        "Sly 2 -tallennustietojen palauttaminen epäonnistui\n\nEt voi tallentaa edistymistäsi\n",
        "Det oppstod en feil under tilbakestillingen av Sly 2-lagringsdataene\n\nDu vil ikke kunne lagre\n",
        "Ett fel uppstod när sparinformationen för Sly 2 skulle återställas\n\nDu kommer inte att kunna spara dina framsteg\n"}},
    {0x15, {
        "No Sly 2 save data was found\n\nSly 2 requires 100 KB of free disk space\n\nIf you do not create save data then you will not be able to save your progress\n\nDo you want to create Sly 2 save data?",
        "Aucun fichier de sauvegarde Sly 2.\n\nSly 2 nécessite 100 KB d'espace libre sur le disque.\n\nPour sauvegarder la partie, un fichier Sly 2 est nécessaire.\n\nCréer un fichier Sly 2 ?",
        "Nessun salvataggio di Sly 2.\n\nSly 2 richiede 100 KB di spazio libero su disco.\n\nSe non verrà creato un file di salvataggio di Sly 2 sarà impossibile salvare i progressi.\n\nVuoi creare un file di salvataggio di Sly 2?",
        "Keine Sly 2-Speicherdatei vorhanden.\n\nSly 2 benötigt 100 KB freien Speicherplatz auf dem Datenträger.\n\nWenn du keine Sly 2-Speicherdatei erstellst, kannst du deinen Spielstand nicht speichern.\n\nMöchtest du eine Sly 2-Speicherdatei erstellen?",
        "No hay archivo de datos de Sly 2.\n\nSly 2 requiere 100KB de espacio libre en el disco.\n\nSi no creas un archivo de datos de Sly 2, no podrás guardar tus datos.\n\n¿Deseas crear un archivo de datos de Sly 2?",
        "Geen opslagbestand van Sly 2\n\nSly 2 vereist 100 KB vrije schijfruimte\n\nAls je geen opslagbestand van Sly 2 maakt, kun je je voortgang niet opslaan\n\nWil je een opslagbestand van Sly 2 maken?",
        "Não existe nenhum ficheiro guardado para o Sly 2\n\nO Sly 2 requer 100 KB de espaço livre no disco\n\nSe não criares um ficheiro para guardar o Sly 2, não poderás guardar o progresso do jogo\n\nQueres criar um ficheiro para guardar o Sly 2?",
        "Der er ingen Sly 2-lagerfil\n\nSly 2 kræver 100 KB ledig diskplads\n\nDu vil ikke kunne gemme udviklingen i spillet, med mindre du opretter en Sly 2-lagerfil\n\nVil du oprette en Sly 2-lagerfil?",
        "Sly 2 -tallennustiedostoa ei ole\n\nSly 2 vaatii 100 KB vapaata levytilaa\n\nJos et luo Sly 2 -tallennustiedostoa, et voi tallentaa edistymistäsi\n\nLuodaanko Sly 2 -tallennustiedosto?",
        "Det er ingen Sly 2-Lagringsfil\n\nSly 2 trenger 100 KB ledig diskplass\n\nHvis du ikke oppretter en Sly 2-Lagringsfil, vil du ikke kunne lagre\n\nVil du opprette en Sly 2-Lagringsfil?",
        "Det finns ingen Sly 2-sparfil\n\nSly 2 kräver 100 KB ledigt diskutrymme\n\nOm du inte skapar en Sly 2-sparfil så kommer du inte att kunna spara dina framsteg\n\nVill du skapa en Sly 2-sparfil?"}},
    {0x16, {
        "\nCreating the Sly 2 save data\n\nPlease do not close the game\n",
        "\nCréation du fichier de sauvegarde Sly 2.\n\nNe pas fermer le jeu.\n",
        "\nCreazione del file di salvataggio di Sly 2 in corso...\n\nNon chiudere il gioco!\n",
        "\nErstellt eine Sly 2-Speicherdatei.\n\nBitte das Spiel nicht beenden.\n",
        "\nCreando el archivo de datos de Sly 2...\n\nNo cierres el juego.\n",
        "\nBezig met het maken van het opslagbestand van Sly 2\n\nSluit het spel niet af\n",
        "\nA criar o ficheiro para guardar o Sly 2\n\nNão feches o jogo\n",
        "\nOpretter Sly 2-lagerfilen\n\nDu må ikke lukke spillet\n",
        "\nLuodaan Sly 2 -tallennustiedostoa\n\nÄlä sulje peliä\n",
        "\nOppretter Sly 2-Lagringsfilen\n\nIkke lukk spillet\n",
        "\nSkapar Sly 2-sparfilen\n\nAvsluta inte spelet\n"}},
    {0x17, {
        "An error occurred while creating the Sly 2 save data\n\nYour progress is not being saved\n",
        "Erreur lors de la création du fichier de sauvegarde Sly 2.\n\nTa progression n'est pas sauvegardée.\n",
        "Errore durante la creazione del file di salvataggio di Sly 2.\n\nI progressi non vengono salvati.\n",
        "Fehler beim Erstellen der Sly 2-Speicherdatei.\n\nDein Spielstand wird nicht gespeichert.\n",
        "Se ha producido un error al crear el archivo de datos de Sly 2.\n\nNo se están guardando tus datos.\n",
        "Er is een fout opgetreden bij het maken van het opslagbestand van Sly 2\n\nJe voortgang wordt niet opgeslagen\n",
        "Ocorreu um erro ao criar o ficheiro para guardar o Sly 2\n\nO progresso do jogo não está a ser guardado\n",
        "Der opstod en fejl under oprettelsen af Sly 2-lagerfilen\n\nUdviklingen i spillet gemmes ikke\n",
        "Sly 2 -tallennustiedoston luominen epäonnistui\n\nEdistymistäsi ei tallenneta\n",
        "Det oppstod en feil under opprettelsen av Sly 2-Lagringsfilen\n\nSpillet blir ikke lagret\n",
        "Ett fel uppstod när Sly 2-sparfilen skulle skapas\n\nDina framsteg sparas inte\n"}},
    {0x18, {
        "There is not enough free disk space for the Sly 2 save data\n\nSly 2 requires 100 KB of free space\n\nPlease free up some disk space or you will not be able to save your progress\n",
        "Espace disque insuffisant pour la sauvegarde de Sly 2.\n\nSly 2 nécessite 100 KB d'espace libre.\n\nLibère de l'espace disque, sinon tu ne pourras pas sauvegarder ta partie.\n",
        "Spazio su disco insufficiente per il salvataggio di Sly 2.\n\nSly 2 richiede 100 KB di spazio libero.\n\nLibera spazio su disco, altrimenti sarà impossibile salvare i progressi.\n",
        "Auf dem Datenträger ist nicht genug Speicherplatz für die Sly 2-Speicherdatei.\n\nSly 2 benötigt 100 KB freien Speicherplatz.\n\nBitte schaffe Platz auf dem Datenträger, sonst kannst du deinen Spielstand nicht speichern.\n",
        "No hay suficiente espacio libre en el disco para el archivo de datos de Sly 2.\n\nSly 2 requiere 100KB de espacio libre.\n\nLibera espacio en el disco o no podrás guardar tus datos.\n",
        "Er is niet genoeg vrije schijfruimte voor het opslagbestand van Sly 2\n\nSly 2 vereist 100 KB vrije ruimte\n\nMaak schijfruimte vrij, anders kun je je voortgang niet opslaan\n",
        "Não existe espaço livre suficiente no disco para o ficheiro do Sly 2\n\nO Sly 2 requer 100 KB de espaço livre\n\nLiberta espaço no disco ou não poderás guardar o progresso do jogo\n",
        "Der er ikke nok ledig diskplads til Sly 2-lagerfilen\n\nSly 2 kræver 100 KB ledig plads\n\nFrigør diskplads, ellers kan du ikke gemme udviklingen i spillet\n",
        "Levyllä ei ole tarpeeksi vapaata tilaa Sly 2 -tallennustiedostolle\n\nSly 2 vaatii 100 KB vapaata tilaa\n\nVapauta levytilaa, muuten et voi tallentaa edistymistäsi\n",
        "Det er ikke nok ledig diskplass til Sly 2-Lagringsfilen\n\nSly 2 trenger 100 KB ledig plass\n\nFrigjør diskplass, ellers vil du ikke kunne lagre\n",
        "Det finns inte tillräckligt med ledigt diskutrymme för Sly 2-sparfilen\n\nSly 2 kräver 100 KB ledigt utrymme\n\nFrigör diskutrymme, annars kommer du inte att kunna spara dina framsteg\n"}},
    {0x1A, {
        "\nSaving...\n\nPlease do not close the game\n",
        "\nSauvegarde en cours...\n\nNe pas fermer le jeu.\n",
        "\nSalvataggio in corso...\n\nNon chiudere il gioco!\n",
        "\nSpeichert ...\n\nBitte das Spiel nicht beenden.\n",
        "\nGuardando...\n\nNo cierres el juego.\n",
        "\nBezig met opslaan...\n\nSluit het spel niet af\n",
        "\nA guardar...\n\nNão feches o jogo\n",
        "\nGemmer...\n\nDu må ikke lukke spillet\n",
        "\nTallennetaan...\n\nÄlä sulje peliä\n",
        "\nLagrer...\n\nIkke lukk spillet\n",
        "\nSparar...\n\nAvsluta inte spelet\n"}},
    {0x1D, {
        "An error occurred while writing the Sly 2 save data\n\nData may be corrupted\n\nYour progress is not being saved\n",
        "Erreur lors de l'écriture du fichier de sauvegarde Sly 2.\n\nLes données sont peut-être corrompues.\n\nTa progression n'est pas sauvegardée.\n",
        "Errore durante la scrittura del file di salvataggio di Sly 2.\n\nI dati possono essere danneggiati.\n\nI progressi non vengono salvati.\n",
        "Fehler beim Speichern der Sly 2-Speicherdatei.\n\nDie Daten können beschädigt sein.\n\nDein Spielstand wird nicht gespeichert.\n",
        "Se ha producido un error al escribir el archivo de datos de Sly 2.\n\nLos datos pueden estar dañados.\n\nNo se están guardando tus datos.\n",
        "Er is een fout opgetreden bij het schrijven van het opslagbestand van Sly 2\n\nGegevens zijn mogelijk beschadigd\n\nJe voortgang wordt niet opgeslagen\n",
        "Ocorreu um erro ao gravar o ficheiro do Sly 2\n\nOs dados poderão estar corrompidos\n\nO progresso do jogo não está a ser guardado\n",
        "Der opstod en fejl under skrivningen af Sly 2-lagerfilen\n\nData kan være ødelagt\n\nUdviklingen i spillet gemmes ikke\n",
        "Sly 2 -tallennustiedoston kirjoittaminen epäonnistui\n\nTiedot voivat olla vahingoittuneet\n\nEdistymistäsi ei tallenneta\n",
        "Det oppstod en feil under skrivingen av Sly 2-Lagringsfilen\n\nData kan være ødelagt\n\nSpillet blir ikke lagret\n",
        "Ett fel uppstod när Sly 2-sparfilen skulle skrivas\n\nInformationen kan vara förvrängd\n\nDina framsteg sparas inte\n"}},
    {0x21, {
        "\nErasing...\n\nPlease do not close the game\n",
        "\nSuppression en cours...\n\nNe pas fermer le jeu.\n",
        "\nCancellazione in corso...\n\nNon chiudere il gioco!\n",
        "\nLöscht ...\n\nBitte das Spiel nicht beenden.\n",
        "\nBorrando...\n\nNo cierres el juego.\n",
        "\nBezig met wissen...\n\nSluit het spel niet af\n",
        "\nA apagar...\n\nNão feches o jogo\n",
        "\nSletter...\n\nDu må ikke lukke spillet\n",
        "\nPoistetaan...\n\nÄlä sulje peliä\n",
        "\nSletter...\n\nIkke lukk spillet\n",
        "\nRaderar...\n\nAvsluta inte spelet\n"}},
    {0x22, {
        "When the following icon appears,\nyour progress is being saved\n\n&2a&.\n\nWhile this icon is on screen, please\ndo not close the game\n",
        "L'icône suivante apparaît\nlorsque la sauvegarde est en cours.\n\n&2a&.\n\nTant qu'elle est à l'écran,\nne pas fermer le jeu.\n",
        "Quando appare la seguente icona,\nè in corso il salvataggio dei tuoi progressi.\n\n&2a&.\n\nFinché l'icona è visibile,\nnon chiudere il gioco!\n",
        "Wird das folgende Symbol angezeigt,\nwird dein Spielstand gespeichert.\n\n&2a&.\n\nSolange das Symbol angezeigt wird,\nbitte das Spiel nicht beenden.\n",
        "Cuando aparezca el icono siguiente,\nse estarán guardando tus datos.\n\n&2a&.\n\nMientras aparezca este icono en la pantalla,\nno cierres el juego.\n",
        "Als het volgende pictogram verschijnt,\nwordt je voortgang opgeslagen\n\n&2a&.\n\nSluit het spel niet af zolang\ndit pictogram op het scherm staat\n",
        "Quando o seguinte ícone aparece,\no progresso do jogo está a ser guardado\n\n&2a&.\n\nEnquanto este ícone estiver no ecrã,\nnão feches o jogo\n",
        "Når det følgende ikon kommer frem,\ngemmes dine fremskridt\n\n&2a&.\n\nMens dette ikon er på skærmen,\nmå du ikke lukke spillet\n",
        "Kun esille tulee seuraava kuvake,\nedistymistäsi tallennetaan\n\n&2a&.\n\nKun tämä kuvake on ruudulla,\nälä sulje peliä\n",
        "Når du ser dette ikonet,\nblir spillet ditt lagret\n\n&2a&.\n\nIkke lukk spillet\nmens dette ikonet står på skjermen\n",
        "När följande ikon visas,\nså sparas dina framsteg\n\n&2a&.\n\nNär denna ikon syns på skärmen\nbör du inte avsluta spelet\n"}},
    {0x23, {
        "Auto-save has failed\n\nAuto-save has been disabled\nData may be corrupted\n\nUse the save game option to manually save your game and re-enable auto-save\n",
        "L'auto-sauvegarde a échoué.\n\nAuto-sauvegarde désactivée.\nLes données sont peut-être corrompues.\n\nUtiliser l'option Sauvegarder partie pour sauvegarder manuellement et réactiver l'Auto-sauvegarde.\n",
        "L'autosalvataggio è fallito\n\nL'autosalvataggio è stato disattivato\nI dati possono essere danneggiati\n\nUsa l'opzione di salvataggio per salvare manualmente i dati e riattivare l'autosalvataggio\n",
        "Auto-Speichern fehlgeschlagen.\n\nAuto-Speicherung wurde deaktiviert.\nDaten können beschädigt sein.\n\nSpiel mit \"Spiel speichern\"-Option manuell speichern und Auto-Speichern neu aktivieren.\n",
        "El autoguardado ha fallado.\n\nSe ha desactivado el autoguardado.\nLos datos pueden estar dañados.\n\nUsa la opción Guardar partida para guardar manualmente la partida y reactiva el autoguardado.\n",
        "Automatisch opslaan is mislukt\n\nAutomatisch opslaan is uitgeschakeld\nGegevens zijn mogelijk beschadigd\n\nGebruik de optie spel opslaan om het spel handmatig op te slaan en schakel automatisch opslaan opnieuw in\n",
        "A operação para guardar automaticamente falhou.\n\nA opção para guardar automaticamente foi desactivada.\nOs dados poderão estar corrompidos.\n\nUtiliza a opção para guardar o jogo manualmente e volta a activar a gravação automática.\n",
        "Den automatiske lagring mislykkedes\n\nAuto-save er blevet deaktiveret\nData kan være ødelagt\n\nBrug muligheden for at gemme spil til manuelt at gemme spillet og genaktivere auto-save\n",
        "Automaattinen tallennus epäonnistui.\n\nAutomaattinen tallennus on otettu pois käytöstä\nTiedot voivat olla vahingoittuneet\n\nKäytä pelintallennustoimintoa tallentaaksesi pelin käsin ja ota automaattinen tallennus uudelleen käyttöön\n",
        "Auto-lagring mislyktes\n\nAuto-lagring er deaktivert\nData kan være ødelagt\n\nBruk lagrefunksjonen til å lagre spillet manuelt og aktivér auto-lagring igjen\n",
        "Autosparning har misslyckats\n\nAutosparning har avbrutits\nInformationen kan vara förvrängd\n\nAnvänd spara spel-funktionen för att manuellt spara ditt spel och åter aktivera autosparning\n"}},
    {0x24, {
        "The Sly 2 save data is no longer available\n\nAuto-save has been disabled\n\nUse the save game option to manually save your game and re-enable auto-save\n",
        "Les données de sauvegarde de Sly 2 ne sont plus accessibles.\n\nAuto-sauvegarde désactivée.\n\nUtiliser l'option Sauvegarder pour sauvegarder manuellement et réactiver l'auto-sauvegarde.\n",
        "I dati di salvataggio di Sly 2 non sono più disponibili.\n\nL'Autosalvataggio è stato disattivato.\n\nUsa l'opzione Salva per salvare manualmente i progressi e riattivare l'Autosalvataggio.\n",
        "Die Sly 2-Speicherdaten sind nicht mehr verfügbar.\n\nAuto-Speichern wurde deaktiviert.\n\nSpiel mit der \"Speichern ...\"-Option manuell speichern und Auto-Speichern neu aktivieren.\n",
        "Los datos guardados de Sly 2 ya no están disponibles.\n\nSe ha desactivado el autoguardado.\n\nUsa la opción guardar para guardar manualmente la partida y reactivar el autoguardado.\n",
        "De opgeslagen gegevens van Sly 2 zijn niet meer beschikbaar\n\nAutomatisch opslaan is uitgeschakeld\n\nGebruik de optie Spel opslaan om het spel handmatig op te slaan en schakel automatisch opslaan weer in\n",
        "Os dados guardados do Sly 2 já não estão disponíveis\n\nA função que permite guardar o jogo automaticamente foi desactivada\n\nUtiliza a opção Guardar Jogo para guardares manualmente o jogo e voltar a activar esta função\n",
        "Sly 2-lagerdataene er ikke længere tilgængelige\n\nAutosave er blevet deaktiveret\n\nDu kan bruge muligheden i spillet til manuelt at gemme spillet og genaktivere autosave\n",
        "Sly 2 -tallennustiedot eivät ole enää käytettävissä\n\nAutomaattinen tallennus ei ole käytössä\n\nTallenna peli käsin ja ota automaattinen tallennus uudelleen käyttöön\n",
        "Sly 2-lagringsdataene er ikke lenger tilgjengelige\n\nAuto-lagring er ikke lenger mulig\n\nBruk funksjonen Lagre for å lagre spillet manuelt og gjøre auto-lagring mulig igjen\n",
        "Sparinformationen för Sly 2 är inte längre tillgänglig\n\nAutosparning har avbrutits\n\nAnvänd spara spel-funktionen för att manuellt spara ditt spel och återaktivera autosparning\n"}},
    {0x2A, {
        "Some of the Sly 2 save data was corrupt\n\nCorrupted data has been cleared\n",
        "Certaines données du fichier de sauvegarde Sly 2 étaient corrompues.\n\nLes données corrompues ont été effacées.\n",
        "Alcuni dati del file di salvataggio di Sly 2 erano danneggiati.\n\nI dati danneggiati sono stati cancellati.\n",
        "Einige Daten in der Sly 2-Speicherdatei waren beschädigt.\n\nBeschädigte Daten wurden gelöscht.\n",
        "Algunos datos del archivo de datos de Sly 2 estaban dañados.\n\nSe han borrado los datos dañados.\n",
        "Een deel van de gegevens in het opslagbestand van Sly 2 was beschadigd\n\nBeschadigde gegevens zijn gewist\n",
        "Alguns dados do ficheiro do Sly 2 estavam corrompidos\n\nOs dados corrompidos foram apagados\n",
        "Nogle data i Sly 2-lagerfilen var ødelagt\n\nDe ødelagte data er blevet slettet\n",
        "Osa Sly 2 -tallennustiedoston tiedoista oli vahingoittunut\n\nVahingoittuneet tiedot on poistettu\n",
        "Noen data i Sly 2-Lagringsfilen var ødelagt\n\nØdelagte data er slettet\n",
        "En del information i Sly 2-sparfilen var förvrängd\n\nDen förvrängda informationen har raderats\n"}},
    {0x2B, {
        "The game data could not be read.\n\nPlease check the Sly 2 installation.",
        "Impossible de lire les données du jeu.\n\nVérifie l'installation de Sly 2.",
        "Impossibile leggere i dati del gioco.\n\nControlla l'installazione di Sly 2.",
        "Die Spieldaten konnten nicht gelesen werden.\n\nBitte überprüfe die Installation von Sly 2.",
        "No se han podido leer los datos del juego.\n\nComprueba la instalación de Sly 2.",
        "De spelgegevens kunnen niet worden gelezen.\n\nControleer de installatie van Sly 2.",
        "Não foi possível ler os dados do jogo.\n\nVerifica a instalação do Sly 2.",
        "Spillets data kunne ikke læses.\n\nKontrollér installationen af Sly 2.",
        "Pelin tietoja ei voitu lukea.\n\nTarkista Sly 2:n asennus.",
        "Spilldataene kunne ikke leses.\n\nKontroller installasjonen av Sly 2.",
        "Spelets data kunde inte läsas.\n\nKontrollera installationen av Sly 2."}},
    {0x2E, {
        "\nPlease make sure the Sly 2 save data is in the save folder\n",
        "\nVérifie que les données de sauvegarde de Sly 2 se trouvent dans le dossier de sauvegarde.\n",
        "\nAssicurati che i dati di salvataggio di Sly 2 si trovino nella cartella di salvataggio.\n",
        "\nBitte stelle sicher, dass sich die Sly 2-Speicherdaten im Speicherordner befinden.\n",
        "\nAsegúrate de que los datos guardados de Sly 2 estén en la carpeta de partidas guardadas.\n",
        "\nZorg dat de opgeslagen gegevens van Sly 2 in de map voor opgeslagen spellen staan\n",
        "\nVerifica se os dados guardados do Sly 2 estão na pasta de jogos guardados\n",
        "\nSørg for, at Sly 2-lagerdataene ligger i mappen til gemte spil\n",
        "\nVarmista, että Sly 2 -tallennustiedot ovat tallennuskansiossa\n",
        "\nSørg for at Sly 2-lagringsdataene ligger i mappen for lagrede spill\n",
        "\nSe till att sparinformationen för Sly 2 finns i mappen för sparade spel\n"}},
    // (the European languages' headset options name no PS2)
    {0x4F, {"USB Headset: On", nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr}},
    {0x50, {"USB Headset: Off", nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr}},
};

// the Japanese disc's messages (its own ids)
struct PCROWJP
{
    int id;
    const char* sz;
};
[[maybe_unused]] constexpr PCROWJP s_apcrowJp[] = {
    {0x11, "セーブフォルダが見つかりません。\n\nこのゲームのデータをセーブするには\n100KB以上の空き容量が必要です。"},
    {0x12, "セーブフォルダが見つかりません。\n\nこのゲームのデータをセーブするには\n100KB以上の空き容量が必要です。\n続けますか？"},
    {0x13, "セーブフォルダにこのゲームの\nセーブデータがありません。\nセーブデータをセーブフォルダに\n置いてください。\n"},
    {0x14, "このゲームのセーブデータを\n読み込めません。\n\n初期化しますか？"},
    {0x15, "初期化中です。\n\nゲームを終了しないで下さい。"},
    {0x16, "初期化に失敗しました。"},
    {0x17, "このゲームのセーブデータがありません。\n\nこのゲームのデータをセーブするには\n100KB以上の空き容量が必要です。\n\n新しくセーブデータを作成しますか？"},
    {0x18, "セーブデータを作成中です。\n\nゲームを終了しないで下さい。"},
    {0x1A, "ディスクに必要な空き容量がありません。\n\nこのゲームのデータをセーブするには\n100KB以上の空き容量が必要です。"},
    {0x1B, "ディスクに必要な空き容量がありません。\n\nこのゲームのデータをセーブするには\n100KB以上の空き容量が必要です。\n続けますか？"},
    {0x1D, "セーブ中です。\n\nゲームを終了しないで下さい。"},
    {0x24, "データを消しています。\n\nゲームを終了しないで下さい。"},
    {0x25, "このアイコンが\n\n　&2a&.　\n\n出ている時は\nデータがセーブされています。\n\nゲームを終了しないで下さい。"},
    {0x27, "このゲームのセーブデータが\n見つからなくなりました。\n\nオートセーブがキャンセルされました。\n\nポーズメニューから「セーブする」を選ぶと\nまたオートセーブがオンになります。\n"},
    {0x2E, "このゲームのデータを読み込めません"},
    {0x31, "\nこのゲームのセーブデータを\nセーブフォルダに置いてください。\n"},
};
// clang-format on
}  // namespace

const char* SzEpisodeMenuWording(int)
{
    // (Sly 2's DVD-menu renaming: its European translations. Sly 3's USA disc is English only: nothing to rename)
    return nullptr;
}

// Sly 3 (the USA disc: English only, one language in its text): its memory card messages said for a PC, in the spirit of
// Sly 2's rows above (the save folder, the Sly 3 Save File, "Please do not close the game"; the game's own "Sly 3 Save
// File", 115 KB, auto-save and "save game option" kept). Sly 3's text ids (card3.h / menu.cpp).
namespace
{
struct PCROW3
{
    int id;
    const char* sz;
};
// clang-format off
constexpr PCROW3 s_apcrow3[] = {
    {0x1A, "No save folder was found\n\nSly 3 requires 115 KB of free space\n\nPlease check the save folder or you will not be able to save your progress\n"},
    {0x1B, "No save folder was found\n\nSly 3 requires 115 KB of free space\n\nPlease check the save folder or you will not be able to save your progress\nContinue without saving?"},
    {0x1C, "No save folder was found\n\nPlease check that the save folder contains a Sly 3 Save File\n"},
    {0x1D, "The Sly 3 save data could not be read\n\nIf you do not reset it then you will not be able to save your progress\n\nDo you want to reset it?"},
    {0x1E, "\nResetting the Sly 3 save data\n\nPlease do not close the game\n"},
    {0x1F, "An error occurred while resetting the Sly 3 save data\n\nYou will not be able to save your progress\n"},
    {0x20, "No Sly 3 Save File was found\n\nSly 3 requires 115 KB of free disk space\n\nIf you do not create a Sly 3 Save File then you will not be able to save your progress\n\nDo you want to create a Sly 3 Save File?"},
    {0x21, "\nCreating the Sly 3 Save File\n\nPlease do not close the game\n"},
    {0x22, "An error occurred while creating the Sly 3 Save File\n\nYour progress is not being saved\n"},
    {0x23, "There is not enough free disk space for the Sly 3 Save File\n\nSly 3 requires 115 KB of free space\n\nPlease free up some disk space or you will not be able to save your progress\n"},
    {0x24, "There is not enough free disk space for the Sly 3 Save File\n\nSly 3 requires 115 KB of free space\n\nPlease free up some disk space or you will not be able to save your progress\nContinue without saving?"},
    {0x26, "\nSaving...\n\nPlease do not close the game\n"},
    {0x29, "An error occurred while writing to the Sly 3 Save File\n\nData may be corrupted\n\nYour progress is not being saved\n"},
    {0x2E, "\nErasing...\n\nPlease do not close the game\n"},
    {0x2F, "When the following icon appears,\nyour progress is being saved\n\n&2a&.\n\nWhile this icon is on screen, please\ndo not close the game\n"},
    {0x30, "Auto-save has failed\n\nAuto-save has been disabled\nData may be corrupted\n\nUse the save game option to manually save your game and re-enable auto-save\n"},
    {0x31, "The Sly 3 Save File is no longer available\n\nAuto-save has been disabled\n\nUse the save game option to manually save your game and re-enable auto-save\n"},
    {0x37, "Some data in the Sly 3 Save File was corrupt\n\nCorrupted data has been cleared\n"},
    {0x38, "The game data could not be read.\n\nPlease check the Sly 3 installation."},
    {0x3B, "\nNo Sly 3 Save File was found in the save folder\n"},
    {0x3E, "Checking the save folder\u2026"},
    {0x3F, "Checking the save folder\u2026"},
};
// The Korean disc's messages (its words: 저장 파일, 진행사항, 빈 공간) with the save folder in place of the memory card.
constexpr PCROW3 s_apcrow3Kr[] = {
    {0x1A, "저장 폴더를 찾을 수 없습니다\n\n슬라이 쿠퍼 3는 115KB 이상의 빈 공간을 필요로 합니다\n\n저장 폴더를 확인하지 않으면 게임을 저장할 수 없습니다\n"},
    {0x1B, "저장 폴더를 찾을 수 없습니다\n\n슬라이 쿠퍼 3는 115KB 이상의 빈 공간을 필요로 합니다\n\n저장 폴더를 확인하지 않으면 게임을 저장할 수 없습니다\n계속 하시겠습니까?"},
    {0x1C, "저장 폴더를 찾을 수 없습니다\n\n저장 폴더에 슬라이 쿠퍼 3 저장 파일이 있는지 확인하세요\n"},
    {0x1D, "슬라이 쿠퍼 3 저장 데이터를 읽을 수 없습니다\n\n초기화하지 않으면 진행사항을 저장할 수 없습니다\n\n초기화하시겠습니까?"},
    {0x1E, "\n슬라이 쿠퍼 3 저장 데이터를 초기화하고 있습니다\n\n게임을 끄지 마세요\n"},
    {0x1F, "슬라이 쿠퍼 3 저장 데이터를 초기화하지 못했습니다\n\n진행사항을 저장할 수 없습니다\n"},
    {0x20, "슬라이 쿠퍼 3 저장 파일이 없습니다\n\n슬라이 쿠퍼 3는 115KB 이상의 디스크 여유 공간을 필요로 합니다\n\n슬라이 쿠퍼 3 저장 파일을 만들어야만 앞으로의 진행사항을 저장하실 수 있습니다\n\n슬라이 쿠퍼 3 저장 파일을 생성할까요?"},
    {0x21, "\n슬라이 쿠퍼 3 저장 파일을 생성하고 있습니다\n\n게임을 끄지 마세요\n"},
    {0x22, "슬라이 쿠퍼 3 저장 파일을 생성하지 못했습니다\n\n진행사항이 저장되지 않았습니다\n"},
    {0x23, "슬라이 쿠퍼 3 저장 파일을 위한 디스크 여유 공간이 부족합니다\n\n슬라이 쿠퍼 3는 115KB 이상의 여유 공간을 필요로 합니다\n\n디스크 공간을 확보하지 않으면 게임을 저장할 수 없습니다\n"},
    {0x24, "슬라이 쿠퍼 3 저장 파일을 위한 디스크 여유 공간이 부족합니다\n\n슬라이 쿠퍼 3는 115KB 이상의 여유 공간을 필요로 합니다\n\n디스크 공간을 확보하지 않으면 게임을 저장할 수 없습니다\n저장 없이 계속 하시겠습니까?"},
    {0x26, "\n저장중...\n\n게임을 끄지 마세요\n"},
    {0x29, "슬라이 쿠퍼 3 저장을 실패하였습니다\n\n데이터가 파손되었을 가능성이 있습니다\n\n게임 진행 사항이 저장되지 않았습니다\n"},
    {0x2E, "\n삭제중...\n\n게임을 끄지 마세요\n"},
    {0x2F, "다음 아이콘이 나타나면,\n진행사항이 저장되는 중입니다\n\n&2a&.\n\n이 아이콘이 나타난 동안에는\n게임을 끄지 마세요\n"},
    {0x30, "자동 저장에 실패했습니다\n\n자동 저장 기능이 꺼져있습니다\n데이터가 파손되었을 가능성이 있습니다\n\n게임 저장 옵션에서 수동으로 저장을 하면 자동 저장 기능을 사용 할 수 있습니다\n"},
    {0x31, "슬라이 쿠퍼 3 저장 파일을 더 이상 사용할 수 없습니다\n\n자동저장 기능이 중단되었습니다\n\n게임 저장 옵션에서 수동으로 저장을 하면 자동 저장 기능을 사용 할 수 있습니다\n"},
    {0x37, "슬라이 쿠퍼 3 저장 파일의 데이터 일부가 파손되어 있습니다\n\n파손된 데이터를 삭제했습니다\n"},
    {0x38, "게임 데이터를 읽을 수 없습니다.\n\n슬라이 쿠퍼 3 설치를 확인하세요."},
    {0x3B, "\n저장 폴더에 슬라이 쿠퍼 3 저장 파일이 없습니다\n"},
    {0x3E, "저장 폴더 확인중\u2026"},
    {0x3F, "저장 폴더 확인중\u2026"},
};
static_assert(std::size(s_apcrow3Kr) == std::size(s_apcrow3), "the same messages");
// (the question's last line and the check's notice, which Sly 2 does not have)
constexpr const char* s_aszCardContinue[11] = {
    "Continue without saving?", "Continuer sans sauvegarder ?", "Continuare senza salvare?", "Ohne Speichern fortfahren?",
    "¿Continuar sin guardar?", "Doorgaan zonder op te slaan?", "Continuar sem guardar?", "Vil du fortsætte uden at gemme?",
    "Jatketaanko tallentamatta?", "Vil du fortsette uten å lagre?", "Vill du fortsätta utan att spara?"};
constexpr const char* s_aszCardChecking[11] = {
    "Checking the save folder\u2026", "Vérification du dossier de sauvegarde\u2026", "Controllo della cartella di salvataggio\u2026",
    "Der Speicherordner wird überprüft\u2026", "Comprobando la carpeta de partidas guardadas\u2026", "De map voor opgeslagen spellen wordt gecontroleerd\u2026",
    "A verificar a pasta de jogos guardados\u2026", "Kontrollerer mappen til gemte spil\u2026", "Tarkistetaan tallennuskansiota\u2026",
    "Kontrollerer mappen for lagrede spill\u2026", "Kontrollerar mappen för sparade spel\u2026"};
// clang-format on
}  // namespace

const char* SzPcCardWording(int idUsa)
{
    const int language = IlangTable();
    if (language == LANG_Korean)
    {
        for (const PCROW3& row : s_apcrow3Kr)
            if (row.id == idUsa) return row.sz;
        return nullptr;
    }
    if (language == LANG_English)
    {
        for (const PCROW3& row : s_apcrow3)
            if (row.id == idUsa) return row.sz;
        return nullptr;
    }

    // The other languages: Sly 2's wording of the same message with this game's name and size.
    int idShared = -1;
    switch (idUsa)
    {
    case 0x1A: case 0x1B: idShared = 0x11; break;   // no save folder (1B: continue without saving?)
    case 0x1C: case 0x3B: idShared = 0x2E; break;   // no save file in it
    case 0x1D: idShared = 0x12; break;   // unreadable: reset?
    case 0x1E: idShared = 0x13; break;
    case 0x1F: idShared = 0x14; break;
    case 0x20: idShared = 0x15; break;   // create the save file?
    case 0x21: idShared = 0x16; break;
    case 0x22: idShared = 0x17; break;
    case 0x23: case 0x24: idShared = 0x18; break;   // no space (24: continue without saving?)
    case 0x26: idShared = 0x1A; break;   // saving
    case 0x29: idShared = 0x1D; break;
    case 0x2E: idShared = 0x21; break;   // erasing
    case 0x2F: idShared = 0x22; break;   // the auto-save notice
    case 0x30: idShared = 0x23; break;   // auto-save failed
    case 0x31: idShared = 0x24; break;
    case 0x37: idShared = 0x2A; break;
    case 0x38: idShared = 0x2B; break;   // the game data
    case 0x3E: case 0x3F: return s_aszCardChecking[language];
    default: return nullptr;
    }
    static std::map<std::pair<int, int>, std::string> s_mpstr;
    static std::mutex s_mtx;
    std::lock_guard<std::mutex> lock(s_mtx);
    std::string& str = s_mpstr[{language, idUsa}];
    if (str.empty())
    {
        for (const PCROW& row : s_apcrow)
            if (row.idUsa == idShared) str = row.asz[language];
        auto replace = [&](const std::string& from, const std::string& to) {
            for (std::size_t at = 0; (at = str.find(from, at)) != std::string::npos; at += to.size()) str.replace(at, from.size(), to);
        };
        replace("Sly 2", "Sly 3");
        replace("100 KB", "115 KB");
        replace("100KB", "115KB");
        if (idUsa == 0x1B || idUsa == 0x24) str += s_aszCardContinue[language];
    }
    return str.empty() ? nullptr : str.c_str();
}

bool FPcWording() { return !g_pcinput.fAlwaysOriginalPs; }
