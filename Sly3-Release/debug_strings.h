#pragma once

#include "region.h"
#include "porttext.h"
#include <string>
#include <string_view>

// Language columns follow region.h, as in porttext.cpp. Names and user content
// already in the game's encoding pass through without another UTF-8 conversion.
namespace debugstrings {
inline constexpr const char* phrases[][13] = {
    {"Field kit", "Boîte à outils", "Strumenti", "Werkzeuge", "Herramientas", "Gereedschap", "Ferramentas", "Værktøjer", "Työkalut", "Verktøy", "Verktyg", "ツール", "도구"},
    {"Maps", "Cartes", "Mappe", "Karten", "Mapas", "Kaarten", "Mapas", "Kort", "Kartat", "Kart", "Kartor", "マップ", "지도"},
    {"Characters", "Personnages", "Personaggi", "Figuren", "Personajes", "Personages", "Personagens", "Figurer", "Hahmot", "Figurer", "Figurer", "キャラクター", "캐릭터"},
    {"Vehicles", "Véhicules", "Veicoli", "Fahrzeuge", "Vehículos", "Voertuigen", "Veículos", "Køretøjer", "Ajoneuvot", "Kjøretøy", "Fordon", "乗り物", "탈것"},
    {"Cross bomb / Circle hook","Croix bombe / Cercle grappin","Croce bomba / Cerchio gancio","Kreuz Bombe / Kreis Haken","Cruz bomba / Círculo gancho","Kruis bom / Cirkel haak","Cruz bomba / Círculo gancho","Kryds bombe / Cirkel krog","Risti pommi / Ympyrä koukku","Kryss bombe / Sirkel krok","Kryss bomb / Cirkel krok","× 爆弾 / ○ フック","× 폭탄 / ○ 갈고리"},
    {"R1 fire","R1 tirer","R1 spara","R1 feuern","R1 disparar","R1 schieten","R1 disparar","R1 skyd","R1 ammu","R1 skyt","R1 skjut","R1 発射","R1 발사"},
    {"Bosses", "Boss", "Boss", "Endgegner", "Jefes", "Eindbazen", "Chefes", "Bosser", "Pomot", "Sjefer", "Bossar", "ボス", "보스"},
    {"Guards", "Gardes", "Guardie", "Wachen", "Guardias", "Bewakers", "Guardas", "Vagter", "Vartijat", "Vakter", "Vakter", "見張り", "경비병"},
    {"Props", "Accessoires", "Oggetti", "Gegenstände", "Objetos", "Voorwerpen", "Objetos", "Genstande", "Esineet", "Gjenstander", "Föremål", "小道具", "소품"},
    {"Jobs", "Missions", "Missioni", "Aufträge", "Misiones", "Missies", "Missões", "Missioner", "Tehtävät", "Oppdrag", "Uppdrag", "ミッション", "임무"},
    {"Player", "Joueur", "Giocatore", "Spieler", "Jugador", "Speler", "Jogador", "Spiller", "Pelaaja", "Spiller", "Spelare", "プレイヤー", "플레이어"},
    {"Time and light", "Temps et lumière", "Tempo e luce", "Zeit und Licht", "Tiempo y luz", "Tijd en licht", "Tempo e luz", "Tid og lys", "Aika ja valo", "Tid og lys", "Tid och ljus", "時間と光", "시간과 빛"},
    {"Free Camera", "Caméra libre", "Telecamera libera", "Freie Kamera", "Cámara libre", "Vrije camera", "Câmara livre", "Frit kamera", "Vapaa kamera", "Fritt kamera", "Fri kamera", "フリーカメラ", "자유 카메라"},
    {"Display", "Affichage", "Schermo", "Anzeige", "Pantalla", "Beeld", "Ecrã", "Visning", "Näyttö", "Skjerm", "Skärm", "画面", "화면"},
    {"Cheat Codes", "Codes de triche", "Trucchi", "Cheats", "Trucos", "Cheatcodes", "Códigos", "Snydekoder", "Huijauskoodit", "Juksekoder", "Fuskkoder", "チートコード", "치트 코드"},
    {"Teleport", "Téléportation", "Teletrasporto", "Teleport", "Teletransporte", "Teleporteren", "Teletransporte", "Teleportér", "Siirry", "Teleporter", "Teleportera", "テレポート", "순간 이동"},
    {"Noclip", "Traverser les murs", "Attraversa muri", "Durch Wände", "Atravesar muros", "Door muren", "Atravessar paredes", "Gennem vægge", "Seinien läpi", "Gjennom vegger", "Genom väggar", "壁抜け", "벽 통과"},
    {"World info", "Infos du monde", "Info mondo", "Weltinfo", "Datos del mundo", "Wereldinfo", "Dados do mundo", "Verdensinfo", "Maailman tiedot", "Verdensinfo", "Världsinfo", "ワールド情報", "세계 정보"},
    {"Reset World", "Recharger la carte", "Ricarica mappa", "Karte neu laden", "Recargar mapa", "Kaart herladen", "Recarregar mapa", "Genindlæs kort", "Lataa kartta uudelleen", "Last kart på nytt", "Ladda om karta", "マップ再読込", "지도 다시 불러오기"},
    {"Close", "Fermer", "Chiudi", "Schließen", "Cerrar", "Sluiten", "Fechar", "Luk", "Sulje", "Lukk", "Stäng", "閉じる", "닫기"},
    {"Select", "Choisir", "Seleziona", "Wählen", "Elegir", "Kiezen", "Escolher", "Vælg", "Valitse", "Velg", "Välj", "決定", "선택"},
    {"Back", "Retour", "Indietro", "Zurück", "Volver", "Terug", "Voltar", "Tilbage", "Takaisin", "Tilbake", "Tillbaka", "戻る", "뒤로"},
    {"Adjust", "Régler", "Regola", "Ändern", "Ajustar", "Aanpassen", "Ajustar", "Justér", "Säädä", "Juster", "Justera", "調整", "조정"},
    {"Rotate", "Tourner", "Ruota", "Drehen", "Girar", "Draaien", "Rodar", "Drej", "Kierrä", "Roter", "Rotera", "回転", "회전"},
    {"Page", "Page", "Pagina", "Seite", "Página", "Pagina", "Página", "Side", "Sivu", "Side", "Sida", "ページ", "페이지"},
    {"Save", "Sauvegarder", "Salva", "Speichern", "Guardar", "Opslaan", "Guardar", "Gem", "Tallenna", "Lagre", "Spara", "セーブ", "저장"},
    {"Active", "Actif", "Attivo", "Aktiv", "Activo", "Actief", "Ativo", "Aktiv", "Käytössä", "Aktiv", "Aktiv", "有効", "사용 중"},
    {"Paused", "En pause", "In pausa", "Pausiert", "En pausa", "Gepauzeerd", "Em pausa", "På pause", "Tauolla", "Pauset", "Pausad", "一時停止", "일시 정지"},
    {"Ready", "Prêt", "Pronto", "Bereit", "Listo", "Klaar", "Pronto", "Klar", "Valmis", "Klar", "Klar", "準備完了", "준비 완료"},
    {"Load", "Charger", "Carica", "Laden", "Cargar", "Laden", "Carregar", "Indlæs", "Lataa", "Last inn", "Ladda", "ロード", "불러오기"},
    {"Current", "Actuel", "Attuale", "Aktuell", "Actual", "Huidig", "Atual", "Aktuel", "Nykyinen", "Nåværende", "Aktuell", "現在", "현재"},
    {"Loading", "Chargement", "Caricamento", "Lädt", "Cargando", "Bezig met laden", "A carregar", "Indlæser", "Ladataan", "Laster", "Laddar", "ロード中", "불러오는 중"},
    {"Not available", "Indisponible", "Non disponibile", "Nicht verfügbar", "No disponible", "Niet beschikbaar", "Indisponível", "Ikke tilgængelig", "Ei käytettävissä", "Ikke tilgjengelig", "Ej tillgänglig", "使用不可", "사용 불가"},
    {"Return to player", "Reprendre son personnage", "Torna al personaggio", "Zurück zur Figur", "Volver al personaje", "Terug naar je personage", "Voltar à personagem", "Tilbage til figur", "Palaa hahmoon", "Tilbake til figuren", "Tillbaka till figur", "操作を戻す", "캐릭터로 복귀"},
    {"Cancel switch", "Annuler le changement", "Annulla cambio", "Wechsel abbrechen", "Cancelar cambio", "Wissel annuleren", "Cancelar troca", "Annuller skift", "Peru vaihto", "Avbryt bytte", "Avbryt byte", "変更を取り消す", "교체 취소"},
    {"Brightness", "Luminosité", "Luminosità", "Helligkeit", "Brillo", "Helderheid", "Brilho", "Lysstyrke", "Kirkkaus", "Lysstyrke", "Ljusstyrka", "明るさ", "밝기"},
    {"Freeze time", "Figer le temps", "Ferma il tempo", "Zeit anhalten", "Detener tiempo", "Tijd stilzetten", "Parar o tempo", "Stop tiden", "Pysäytä aika", "Stopp tiden", "Stoppa tiden", "時間停止", "시간 정지"},
    {"Reset", "Réinitialiser", "Ripristina", "Zurücksetzen", "Restablecer", "Herstellen", "Repor", "Nulstil", "Palauta", "Tilbakestill", "Återställ", "リセット", "초기화"},
    {"Speed", "Vitesse", "Velocità", "Tempo", "Velocidad", "Snelheid", "Velocidade", "Hastighed", "Nopeus", "Hastighet", "Hastighet", "速度", "속도"},
    {"Defeat nearby enemies", "Éliminer les ennemis proches", "Elimina nemici vicini", "Gegner im Umkreis besiegen", "Eliminar enemigos cercanos", "Vijanden in de buurt uitschakelen", "Eliminar inimigos próximos", "Fjern fjender i nærheden", "Voita lähellä olevat viholliset", "Slå ut fiender i nærheten", "Besegra fiender i närheten", "周囲の敵を倒す", "주변 적 처치"},
    {"Defeated", "Éliminés", "Eliminati", "Besiegt", "Eliminados", "Uitgeschakeld", "Eliminados", "Besejret", "Voitettu", "Beseiret", "Besegrade", "撃破", "처치"},
    {"Nearby patrols", "Patrouilles proches", "Pattuglie vicine", "Patrouillen in der Nähe", "Patrullas cercanas", "Patrouilles in de buurt", "Patrulhas próximas", "Patruljer i nærheden", "Läheiset partiot", "Patruljer i nærheten", "Patruller i närheten", "周囲の巡回兵", "주변 순찰대"},
    {"Radius", "Rayon", "Raggio", "Radius", "Radio", "Straal", "Raio", "Radius", "Säde", "Radius", "Radie", "半径", "반경"},
    {"Pause spawning", "Suspendre les renforts", "Sospendi rinforzi", "Nachschub pausieren", "Pausar refuerzos", "Nieuwe bewakers pauzeren", "Pausar reforços", "Sæt forstærkninger på pause", "Keskeytä lisäjoukot", "Stans forsterkninger", "Pausa förstärkningar", "出現を停止", "등장 중지"},
    {"Resume spawning", "Rétablir les renforts", "Riattiva rinforzi", "Nachschub fortsetzen", "Reanudar refuerzos", "Nieuwe bewakers hervatten", "Retomar reforços", "Genoptag forstærkninger", "Jatka lisäjoukkoja", "Gjenoppta forsterkninger", "Återuppta förstärkningar", "出現を再開", "등장 재개"},
    {"Ambient patrols", "Patrouilles ordinaires", "Pattuglie normali", "Normale Patrouillen", "Patrullas normales", "Gewone patrouilles", "Patrulhas normais", "Normale patruljer", "Tavalliset partiot", "Vanlige patruljer", "Vanliga patruller", "通常の巡回兵", "일반 순찰대"},
    {"Spawn guard", "Ajouter un garde", "Aggiungi guardia", "Wache platzieren", "Crear guardia", "Bewaker plaatsen", "Adicionar guarda", "Placér vagt", "Lisää vartija", "Plasser vakt", "Placera vakt", "見張りを配置", "경비병 배치"},
    {"Spawn and control", "Créer et piloter", "Crea e guida", "Platzieren und steuern", "Crear y pilotar", "Plaatsen en besturen", "Criar e pilotar", "Placér og styr", "Luo ja ohjaa", "Plasser og styr", "Placera och styr", "配置して操作", "배치 후 조종"},
    {"Move", "Déplacer", "Sposta", "Bewegen", "Mover", "Verplaatsen", "Mover", "Flyt", "Siirrä", "Flytt", "Flytta", "移動", "이동"},
    {"Height", "Hauteur", "Altezza", "Höhe", "Altura", "Hoogte", "Altura", "Højde", "Korkeus", "Høyde", "Höjd", "高さ", "높이"},
    {"Place", "Placer", "Posiziona", "Platzieren", "Colocar", "Plaatsen", "Colocar", "Placér", "Aseta", "Plasser", "Placera", "配置", "배치"},
    {"Cancel", "Annuler", "Annulla", "Abbrechen", "Cancelar", "Annuleren", "Cancelar", "Annuller", "Peruuta", "Avbryt", "Avbryt", "キャンセル", "취소"},
    {"Placed props", "Objets placés", "Oggetti posizionati", "Platzierte Objekte", "Objetos colocados", "Geplaatste voorwerpen", "Objetos colocados", "Placerede genstande", "Asetetut esineet", "Plasserte ting", "Placerade föremål", "配置済みの物", "배치된 소품"},
    {"Place in front", "Placer devant soi", "Posiziona davanti", "Davor platzieren", "Colocar delante", "Voor je plaatsen", "Colocar em frente", "Placér foran", "Aseta eteen", "Plasser foran", "Placera framför dig", "前方に配置", "앞에 배치"},
    {"Clear placed props", "Retirer les accessoires", "Rimuovi oggetti creati", "Platzierte Dinge entfernen", "Quitar objetos creados", "Geplaatste voorwerpen wissen", "Remover objetos criados", "Fjern placerede ting", "Poista lisätyt esineet", "Fjern plasserte ting", "Ta bort placerade föremål", "配置した物を消去", "배치한 소품 제거"},
    {"Spawned", "Ajouté", "Creato", "Platziert", "Creado", "Geplaatst", "Criado", "Placeret", "Lisätty", "Plassert", "Placerad", "配置完了", "배치 완료"},
    {"Removed", "Retiré", "Rimosso", "Entfernt", "Eliminado", "Verwijderd", "Removido", "Fjernet", "Poistettu", "Fjernet", "Borttagen", "削除済み", "제거됨"},
    {"No room", "Espace insuffisant", "Spazio insufficiente", "Kein Platz", "Sin espacio", "Geen plaats", "Sem espaço", "Ingen plads", "Ei tilaa", "Ikke plass", "Ingen plats", "空きなし", "공간 부족"},
    {"Nearby water required", "Approchez-vous de l'eau", "Avvicinati all'acqua", "Wasser in der Nähe nötig", "Acércate al agua", "Ga dichter bij water staan", "Aproxima-te da água", "Gå tættere på vandet", "Siirry veden lähelle", "Gå nærmere vannet", "Gå närmare vattnet", "水辺に近づく", "물가로 이동"},
    {"Preview", "Aperçu", "Anteprima", "Vorschau", "Vista previa", "Voorbeeld", "Pré-visualização", "Eksempel", "Esikatselu", "Forhåndsvisning", "Förhandsvisning", "プレビュー", "미리 보기"},
    {"World", "Monde", "Mondo", "Welt", "Mundo", "Wereld", "Mundo", "Verden", "Maailma", "Verden", "Värld", "ワールド", "세계"},
    {"Episode", "Épisode", "Episodio", "Episode", "Episodio", "Aflevering", "Episódio", "Afsnit", "Jakso", "Episode", "Avsnitt", "エピソード", "에피소드"},
    {"Position", "Position", "Posizione", "Position", "Posición", "Positie", "Posição", "Position", "Sijainti", "Posisjon", "Position", "位置", "위치"},
    {"Job", "Mission", "Missione", "Auftrag", "Misión", "Missie", "Missão", "Mission", "Tehtävä", "Oppdrag", "Uppdrag", "ミッション", "임무"},
    {"Checkpoint", "Point de contrôle", "Punto di controllo", "Kontrollpunkt", "Punto de control", "Controlepunt", "Ponto de controlo", "Kontrolpunkt", "Tarkistuspiste", "Kontrollpunkt", "Kontrollpunkt", "チェックポイント", "체크포인트"},
    {"Language", "Langue", "Lingua", "Sprache", "Idioma", "Taal", "Idioma", "Sprog", "Kieli", "Språk", "Språk", "言語", "언어"},
    {"Active task", "Objectif actuel", "Obiettivo attuale", "Aktuelles Ziel", "Objetivo actual", "Huidig doel", "Objetivo atual", "Aktuelt mål", "Nykyinen tavoite", "Aktivt mål", "Aktuellt mål", "現在の目標", "현재 목표"},
    {"Skip Current Job", "Passer la mission", "Salta missione", "Auftrag überspringen", "Saltar misión", "Missie overslaan", "Saltar missão", "Spring mission over", "Ohita tehtävä", "Hopp over oppdrag", "Hoppa över uppdrag", "ミッションをスキップ", "임무 건너뛰기"},
    {"Start a Job", "Lancer une mission", "Avvia missione", "Auftrag starten", "Iniciar misión", "Missie starten", "Iniciar missão", "Start mission", "Aloita tehtävä", "Start oppdrag", "Starta uppdrag", "ミッション開始", "임무 시작"},
    {"Restart Current Job", "Recommencer la mission", "Ricomincia missione", "Auftrag neu starten", "Reiniciar misión", "Missie herstarten", "Reiniciar missão", "Genstart mission", "Aloita tehtävä uudelleen", "Start på nytt", "Starta om uppdrag", "ミッションやり直し", "임무 다시 시작"},
    {"All Episodes", "Tous les épisodes", "Tutti gli episodi", "Alle Episoden", "Todos los episodios", "Alle afleveringen", "Todos os episódios", "Alle afsnit", "Kaikki jaksot", "Alle episoder", "Alla avsnitt", "全エピソード", "모든 에피소드"},
    {"Other Missions", "Autres missions", "Altre missioni", "Weitere Aufträge", "Otras misiones", "Andere missies", "Outras missões", "Andre missioner", "Muut tehtävät", "Andre oppdrag", "Andra uppdrag", "他のミッション", "기타 임무"},
    {"Gravity", "Gravité", "Gravità", "Schwerkraft", "Gravedad", "Zwaartekracht", "Gravidade", "Tyngdekraft", "Painovoima", "Tyngdekraft", "Tyngdkraft", "重力", "중력"},
    {"Character Scale", "Taille du personnage", "Scala personaggio", "Figurengröße", "Tamaño del personaje", "Grootte personage", "Tamanho da personagem", "Figurstørrelse", "Hahmon koko", "Figurstørrelse", "Figurstorlek", "キャラの大きさ", "캐릭터 크기"},
    {"Refill Health and Power", "Rétablir vie et énergie", "Ricarica vita ed energia", "Leben und Kraft auffüllen", "Rellenar salud y energía", "Leven en kracht aanvullen", "Repor vida e energia", "Fyld liv og energi", "Täytä terveys ja voimat", "Fyll liv og kraft", "Fyll hälsa och kraft", "体力と力を回復", "체력과 힘 회복"},
    {"Infinite Health and Power", "Vie et énergie infinies", "Vita ed energia infinite", "Unendlich Leben und Kraft", "Salud y energía infinitas", "Onbeperkt leven en kracht", "Vida e energia infinitas", "Uendeligt liv og energi", "Rajaton terveys ja voimat", "Uendelig liv og kraft", "Obegränsad hälsa och kraft", "体力と力が無限", "체력과 힘 무한"},
    {"Hide HUD", "Masquer l'interface", "Nascondi HUD", "HUD ausblenden", "Ocultar interfaz", "HUD verbergen", "Ocultar interface", "Skjul HUD", "Piilota HUD", "Skjul HUD", "Dölj HUD", "表示を隠す", "화면 정보 숨김"},
    {"Save Game Now", "Sauvegarder", "Salva partita", "Spiel speichern", "Guardar partida", "Spel opslaan", "Guardar jogo", "Gem spil", "Tallenna peli", "Lagre spill", "Spara spel", "ゲームを保存", "게임 저장"},
    {"Unlock everything", "Tout débloquer", "Sblocca tutto", "Alles freischalten", "Desbloquear todo", "Alles vrijspelen", "Desbloquear tudo", "Lås alt op", "Avaa kaikki", "Lås opp alt", "Lås upp allt", "全て解除", "모두 잠금 해제"},
    {"Safe house", "Planque", "Rifugio", "Versteck", "Guarida", "Schuilplaats", "Esconderijo", "Skjulested", "Piilopaikka", "Skjulested", "Gömställe", "隠れ家", "은신처"},
    {"None", "Aucun", "Nessuno", "Keine", "Ninguno", "Geen", "Nenhum", "Ingen", "Ei mitään", "Ingen", "Ingen", "なし", "없음"},
    {"Outline", "Silhouette", "Sagoma", "Silhouette", "Silueta", "Silhouet", "Silhueta", "Silhuet", "Siluetti", "Silhuett", "Silhuett", "輪郭", "윤곽"},
    {"Player restored", "Personnage rétabli", "Personaggio ripristinato", "Figur wiederhergestellt", "Personaje restaurado", "Personage hersteld", "Personagem restaurada", "Figur gendannet", "Hahmo palautettu", "Figur gjenopprettet", "Figur återställd", "操作を戻しました", "캐릭터 복귀 완료"},
    {"Resume the original character", "Reprendre le personnage initial", "Riprendi il personaggio iniziale", "Ursprüngliche Figur spielen", "Recuperar el personaje original", "Speel weer als je vorige personage", "Retomar personagem original", "Brug oprindelig figur", "Palaa alkuperäiseen hahmoon", "Gå tilbake til opprinnelig figur", "Återgå till ursprunglig figur", "元のキャラに戻る", "원래 캐릭터로 복귀"},
    {"Controller slots full", "Aucune place libre", "Nessun posto libero", "Keine freien Plätze", "Sin plazas libres", "Geen vrij besturingsslot", "Sem vagas", "Ingen ledige pladser", "Ei vapaita paikkoja", "Ingen ledige plasser", "Inga lediga platser", "空きなし", "빈 자리 없음"},
    {"Resume single-player gameplay", "Reprendre le jeu solo", "Riprendi la partita singola", "Einzelspieler fortsetzen", "Volver a un jugador", "Hervat het spel in je eentje", "Retomar o modo individual", "Fortsæt alene", "Jatka yksinpeliä", "Fortsett alene", "Fortsätt ensam", "一人プレイに戻る", "싱글 플레이로 복귀"},
    {"Character unavailable", "Personnage indisponible", "Personaggio non disponibile", "Figur nicht verfügbar", "Personaje no disponible", "Personage niet beschikbaar", "Personagem indisponível", "Figur utilgængelig", "Hahmo ei käytettävissä", "Figur utilgjengelig", "Figur ej tillgänglig", "キャラ使用不可", "캐릭터 사용 불가"},
    {"Freeze camera", "Figer la caméra", "Blocca telecamera", "Kamera fixieren", "Fijar cámara", "Camera vastzetten", "Fixar câmara", "Lås kamera", "Lukitse kamera", "Lås kamera", "Lås kamera", "カメラ固定", "카메라 고정"},
    {"Fixed", "Fixe", "Fissa", "Fest", "Fija", "Vast", "Fixa", "Fast", "Kiinteä", "Fast", "Fast", "固定", "고정"},
    {"Follow", "Suivre", "Segui", "Folgen", "Seguir", "Volgen", "Seguir", "Følg", "Seuraa", "Følg", "Följ", "追跡", "추적"},
    {"No checkpoints", "Aucun point de contrôle", "Nessun punto di controllo", "Keine Kontrollpunkte", "Sin puntos de control", "Geen controlepunten", "Sem pontos de controlo", "Ingen kontrolpunkter", "Ei tarkistuspisteitä", "Ingen kontrollpunkter", "Inga kontrollpunkter", "チェックポイントなし", "체크포인트 없음"},
#include "debug_nouns.inc"
};
inline std::string translate(const std::string& raw)
{
    if (raw.empty()) return {};
    if (raw == "On" || raw == "Off") return StrPort(raw == "On" ? PTX_On : PTX_Off);
    int column = LangText();
    if (column < 0 || column > LANG_Korean || column == LANG_Japanese ||
        (column == LANG_Korean && !FKoreanTextShown())) column = LANG_English;
    std::string_view key(raw);
    if (key == "Unavailable") key = "Not available";
    if (key == "Return to your character first") key = "Return to player";
    if (key == "(current)") key = "Current";
    if (key == "none") key = "None";
    if (key.size() > 3 && key.substr(key.size()-3) == "...") key.remove_suffix(3);
    for (const auto& words : phrases)
        if (key == words[0]) return StrToGameText(words[column]);
    return raw;
}
}
