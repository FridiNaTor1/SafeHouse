#pragma once
// The arcade cabinets' shared front end (notes/ALTEREGO.md "The menus"): the original's GameMenu / ChallengeMenu /
// ScoreMenu (C8e1988 and the challenge functions 0x2c3668 / 0x2c33b0 / 0x2c328c / 0x2c316c / 0x2c2e54 that
// System Cracker's C8e18f0 and Alter Ego's C8e1ac8 both call), the FrontEnd LevelParams' <arcade Name=...> list of
// games, the save's records (save.dat: 12 bytes per game at 0x200 + (ArcadeIndex x 24 + slot) x 12), the tokens,
// the "?" blocks, the local leaderboard and the 3D menus (the stage pack's HUD prefabs). One instance per arcade: System
// Cracker, Alter Ego and Spark Runner each have theirs.
#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace game {
namespace arcade {

struct Challenge {
    std::string msg, type, cls;   // Win, Collect (class), Score, Health, Damage, Time, DontCollect
    int bonus = 1000, count = 0, score = 0;
    float time = 0;
};
struct Game {
    std::string job, level, title;   // Minigame_AlterEgoA, AlterEgoA, $STR_EGOTITLE01
    int coins = 0;                   // tokens needed to unlock
    bool locked = true, secret = false;
    std::string prizeMessage, prizePackage, prizeIcon;
    int prizeCoins = 0;
    std::vector<Challenge> challenges;
};
struct Record {
    uint8_t bits = 0;      // challenge i done
    bool opened = false;   // the cell opened ("?" block's prize taken)
    uint32_t coins = 0;    // the coins the cell gives
};
struct ScoreEntry {
    std::string name;
    uint32_t score = 0;
    int rank = 0;      // (ShadowNet's boards: the player's place, and whether the line is the player's own)
    bool me = false;
};

// what a stage's run gives the challenges (the original's per-game challenge state at 0xcf8c60: the counters the
// game mode feeds with FUN_002c95fc / FUN_002c97a8, the "all of them" totals vf5c counts at the stage's start)
struct RunStats {
    bool won = false;
    int score = 0;
    float time = 0, health = 0, maxHealth = 1;
    float timeLeft = -1;                    // Spark Runner: the job timer's time left (its Time challenge: at least `time`)
    std::map<std::string, int> collected;   // class -> count ("Masks", "AlterEgoBit", "PowerLevelComplete" ...)
    std::map<std::string, int> totals;      // class -> how many the stage has (a Collect without count: all)
};

enum class Menu { None, Grid, Challenges, Results, NameEntry, Leaderboard, Prize };
enum class MenuAction { None, Play, Leave, BackToGrid };

class Arcade {
public:
    // name: the FrontEnd LevelParams arcade ("AlterEgo"); tag: the menu prefabs' art for it ("AE", "SC", "SR");
    // board: the leaderboard file; trace: the boot trace prefix
    Arcade(std::string name, std::string tag, std::string trace);
    void Load();   // the games, the save's records, the board

    std::vector<Game> games;
    std::vector<Record> records;
    int arcadeIndex = 0;

    int Tokens() const;
    bool Unlocked(size_t i) const;
    void RefreshUnlocks();
    void SaveStore();
    uint32_t BestScore(const std::string& stage) const;

    // the challenges at the stage's win (C8e1ac8 vf24 at "WinAlterEgo": 0x2c3668 .. 0x2c2e54): the bits, the
    // bonuses, the final score; stored in the record and the save; the trophies
    void Win(int game, const RunStats& run);
    int resultsBits = 0, finalScore = 0, runScore = 0;
    std::vector<int> bonus;
    int resultsLine = 0;      // the results' count-up (FUN_002bf4c0): the challenge line counting, its time
    float resultsLineT = -1;

    // the menus
    Menu menu = Menu::None;
    float menuTime = 0;
    int cursor = 0;   // the grid's
    bool fromCabinet = false;   // the stage was chosen on the cabinet's grid (FrontEnd): ○ on its challenges leaves
    int game = 0;     // the stage being played / its results
    void SetMenu(Menu m);
    bool ShowScores(int stage);
    bool ScoresReady() const;
    MenuAction Update(float dt, uint32_t pressed);
    void Draw(bool cabinetScores = false);   // the menu, its texts and the corner prompts (GUI space)
    void HideMenu();      // the 3D menu off (the stage plays)
    void Reset();         // the level changed: the 3D menu's entities are gone
    void ClearPrompts();
    void Prompts(const char* left1, const char* left2, const char* right1);   // the corner prompts (nullptr: none)
    static std::string ChallengeText(const Challenge& c);   // its message, its number filled in
    // the stage's own ChallengeMenu HUD (Entities.xmb HUDSimple ChallengeMenu: its intro clip, the HUD camera, its texts
    // in InGame.3DElements.ChallengeMenu) with game gi's challenges and done tokens: shown (or kept up to date) each
    // frame the challenges are up. blur: the pause screen's blur and tint behind it (Alter Ego's FUN_002d1f30 and
    // Spark Runner's FUN_002e08a0 call FUN_00332c14 with it; System Cracker's FUN_002beb18 does not). False: the level
    // has no such HUD (the in-scene 3D menu then)
    bool ChallengeHud(int gi, bool blur);
    void ChallengeHudHide();   // FUN_002d230c: the HUD's outro, the blur off

private:
    std::string m_name, m_tag, m_trace;
    std::map<std::string, std::vector<ScoreEntry>> m_boardData;
    std::vector<float> m_resultsProgress;
    static constexpr int InitialCount = 4;
    char m_initials[InitialCount] = {'B', 'E', 'N', ' '};
    std::vector<ScoreEntry> boardRows(const std::string& stage);
    int m_initial = 0, m_rank = -1, m_boardStage = 0;
    bool m_stageScoresBlur = false;
    // The Scores page: the save's own five entries, or one of ShadowNet's boards (game/cloud.h): the original's Global
    // and Friends rankings, and the ranks around the player. Triangle switches, up and down move through the lines.
    enum class Board { Local, Global, Friends, Around, Count } m_board = Board::Local;
    bool m_boardLoading = false;
    uint8_t m_boardInk[3] = {255, 255, 255};   // the lines' authored colour
    int m_boardTop = 0;         // the first line shown
    void boardOpen();
    static std::string boardName(Board b);
    void scoresHud();
    void saveLoad();
    void boardLoad();
    void boardStore();
    bool m_chalBlur = false;   // the ChallengeMenu HUD turned the pause blur on (FUN_002d230c's +0x964)
    int boardRank(const std::string& stage, uint32_t score);
    void boardInsert(const std::string& stage, const std::string& name, uint32_t score);
    void awards();
};

} // namespace arcade
} // namespace game
