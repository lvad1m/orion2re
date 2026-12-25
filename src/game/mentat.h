#pragma once

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

// The mentat: the human's advisor (docs/LocalLLM/mentat.md, stage M1; the author's answers of 28.11.2026: F11 (F9 stays the game's star distances), a summary,
// no rule numbers, off in a network game). It only reads: it never draws from game_random, never changes the game and
// writes nothing to a save. Everything it says comes from what the human knows: the empire's own numbers, the message
// queue the game itself shows the player at the start of the turn, the news the empire may read (news.h Recent_For), the
// detected ships (SHIPSTAK::Is_Ship_Detected_By) and the council's pure predictions. The settings are the "interface"
// group: local, not saved, not synchronized.
//
// Engine functions called (each one read-only, checked while writing this module): MSG_::N_Msgs_For_Player,
// MSG_::First_Msg_For_Player and MSG_::msgs (the queue); news::Recent_For, news::Visible_To, news::Ratings;
// council::Session_Due_Within, Predict_Nominees, Get_Num_Votes, Vote_Score; SHIPSTAK::Is_Ship_Detected_By
// (Best_Detection_At and Ship_Detection_Threshold: scans over the tables); stability::Of, stability::Unrest_Slot;
// crises::Find_Scale, Slots, Weariness_Growth, Extra; ultimatums::State; hostages::State; choices::Count;
// espionage::Points, espionage::State; opinion::Modifier; TECHDATA tables. The panel's own memory (the previous
// summary's figures) lives in this module for the session and is not saved.
namespace mentat {

    // Settings (specs/config/main.json5, group interface).
    enum e_mode : uint8_t {
        MODE_OFF = 0,
        MODE_SUMMARY = 1,
        MODE_ADVICE = 2,  // the summary and the advice (M2)
    };
    enum e_detail : uint8_t {
        DETAIL_BRIEF = 0,
        DETAIL_MEDIUM = 1,
        DETAIL_DETAILED = 2,
    };
    enum e_open : uint8_t {
        OPEN_TURN = 0,      // at the start of every turn
        OPEN_PERIOD = 1,    // every `period` turns
        OPEN_CRITICAL = 2,  // when a critical situation stands
        OPEN_KEY = 3,       // only on F11
    };
    extern uint8_t mode;        // interface mentat
    extern uint8_t detail;      // interface mentat_detail
    extern uint8_t open_when;   // interface mentat_open
    extern int32_t period;      // interface mentat_period
    extern bool alerts;         // interface mentat_alerts
    // interface mentat_font_size: the panel's text height in pixels on the game's 480-line screen; the text grows
    // with the window's height as the game's own text does (debug_overlay.cpp).
    extern uint16_t font_size;

    // Programming choices (tuned by the author's play).
    constexpr int32_t COUNCIL_WARNING_TURNS = 5;    // a council session this close is a critical situation
    constexpr int32_t COUNCIL_FEW_VOTES = 3;        // "a few votes" short of the two thirds, at least
    constexpr int32_t COUNCIL_LOOKAHEAD = 20;       // the summary names a session this close
    constexpr int32_t DEADLINE_TURNS = 3;           // an ultimatum or a prisoner's term this close is critical
    constexpr int32_t BANKRUPTCY_TURNS = 3;         // the treasury runs out this soon at the present income
    constexpr int32_t WEARINESS_TURNS = 3;          // the next stage of war weariness this soon
    constexpr int32_t NEAR_UNITS = 45;              // "near a colony": its star and ships up to this far (map units, a parsec)
    constexpr int32_t NEWS_TURNS = 10;              // the first summary names news this old
    constexpr int32_t OPINION_MIN = 5;              // the detailed level names a neighbour's memory this deep or deeper
    constexpr int32_t MAX_LINES = 6;                // the brief summary
    constexpr int32_t ADVICE_BRIEF = 3;             // advice lines: brief
    constexpr int32_t ADVICE_MEDIUM = 6;            // medium (detailed: all)
    constexpr int32_t FAMINE_DEFICIT = 3;           // a food deficit this deep is a famine to advise on
    constexpr int32_t TRADE_RELATIONS = 20;         // relations from which a trade treaty is worth proposing
    constexpr int32_t RESEARCH_RELATIONS = 40;      // ... a research treaty
    constexpr int32_t ALLIANCE_RELATIONS = 60;      // ... an alliance
    constexpr int32_t PACT_RELATIONS = 10;          // ... a non-aggression pact with an empire you have no treaty with
    // M2b (advice on the actions of the human's Espionage and Diplomacy tabs): programmer's choices.
    constexpr int32_t SECRET_ADVICE_TURNS = 15;     // a held secret with this many turns or fewer left is worth using
    constexpr int32_t MARRIAGE_RELATIONS = 40;      // relations from which a marriage is worth proposing to an empire at peace
    // M2d: "much stronger" / "much weaker" is twice the visible strength; a friend is at SELL_FRIEND_RELATIONS or more.
    constexpr int32_t SELL_FRIEND_RELATIONS = 40;   // the victim of a secret is a friend from this much

    // The mentat is on: the setting is not off and the game is not a network game (the network game is open: off).
    bool Available();

    // A line of text: a key of data/base/texts (mentat.*) and its named values, in the game's bytes (CP866 in a Russian
    // game, as the game's own names are). Utf8 converts the values and fills the UTF-8 text for the panel; Game gives the
    // game's bytes for the alert in the game's own font.
    struct s_text {
        std::string key;
        // texts::t_args, spelled out: this header is a config bind header and must build on its own
        // (the oracle baseline copies it without texts.h).
        std::vector<std::pair<std::string, std::string>> args;
        // M2c: the new mechanic this line belongs to ("namespace.name" of mechanics.json5), or empty. The panel shows a "?"
        // after such a line when the mechanic is on; it opens the Help tab at it. Only a key: it changes no text.
        std::string mechanic;
    };
    std::string Utf8(const s_text& text);
    std::string Game(const s_text& text);
    // A colony's planet as the colonies screen and the turn summary name it ("Sol III"): a star can hold several colonies.
    std::string Planet_Name(int32_t planet);
    // A star's name as the game writes it; "?" out of the table.
    std::string Star_Name(int32_t star);
    // The lines that count the choices waiting for `player`'s answer (the summary's, the advice's and its reason) are
    // of the turn's start, and the human answers within the turn: the panel shows them through this, with the count
    // of now. False: none waits any more, the line is not shown. Any other line comes back as it is.
    bool Live_Text(int16_t player, const s_text& line, s_text* out);

    // M2c, the Help tab (mentat_help.cpp): the new mechanics that are on in this game, read through the config runtime by
    // their names, grouped by the launcher's categories (tools/launcher/mechanics.json5), in the launcher's order.
    // The texts are data/base/texts mechanics.<namespace>.<name>.title / .body and mechanics.category.<category>.
    struct s_help_group {
        std::string category;
        std::vector<std::string> mechanics;  // "namespace.name"
    };
    std::vector<std::string> All_Mechanics();
    std::string Mechanic_Category(const std::string& mechanic);  // empty when unknown
    bool Mechanic_Enabled(const std::string& mechanic);          // false when off or unknown
    std::vector<s_help_group> Enabled_Mechanics();               // only the groups that have a mechanic on
    int32_t Enabled_Mechanic_Count();
    // The mechanic a text key (an alert, a summary line, an advice and its reason) belongs to; empty when none.
    std::string Mechanic_For_Key(const std::string& text_key);
    // The search box: the query occurs in the title, case-blind for Latin and Cyrillic (UTF-8); an empty query matches all.
    bool Title_Matches(const std::string& title, const std::string& query);

    // The critical situations (docs/LocalLLM/mentat.md section 3). One alert of each kind at most: the worst instance.
    enum e_alert : uint8_t {
        ALERT_WAR = 0,            // a war began with you this turn
        ALERT_FLEET = 1,          // a detected enemy fleet near your colony, stronger than your ships there
        ALERT_COUNCIL_LOSE = 2,   // a council session soon and the rival nominee is expected to be elected
        ALERT_COUNCIL_SHORT = 3,  // a council session soon and you, a nominee, fall a few votes short of the two thirds
        ALERT_UNREST = 4,         // a colony at rebellion or secession risk
        ALERT_SPY = 5,            // your spy was caught this turn
        ALERT_ULTIMATUM = 6,      // an ultimatum's deadline within DEADLINE_TURNS
        ALERT_PRISONER = 7,       // your leader is held as a prisoner and the holder's term runs out within DEADLINE_TURNS
        ALERT_BANKRUPTCY = 8,     // the treasury runs out within BANKRUPTCY_TURNS
        ALERT_WEARINESS = 9,      // the next stage of war weariness within WEARINESS_TURNS
        ALERT_CRISIS = 10,        // a crisis check of yours is due next turn
        ALERT_ANTARANS = 11,      // an Antaran ship detected near your colony
        ALERT_BEASTS = 12,        // a ship of yours swallowed by a predator, or harvesters newly at a colony star of yours
        ALERT_COUNT = 13,
    };

    struct s_alert {
        uint8_t kind = ALERT_COUNT;
        s_text text;  // the situation, a line
        s_text why;   // the numbers behind it; the panel shows them under the line at every level
        int32_t star = -1;  // ALERT_FLEET: the colony's star, and the strength of the hostile ships there
        int32_t theirs = 0;
    };
    // The player's warships that could help at `star`, in the strength the fleet alert counts by: in orbit elsewhere, and on their way there.
    struct s_fleet_help {
        int32_t free = 0;
        int32_t coming = 0;
    };
    s_fleet_help Fleet_Help(int16_t player, int32_t star);

    // Whether `kind` stands for `player` now; fills `out` when it does. Pure over the game state.
    // The council alerts rest on other empires' reckoning (Vote_Score) and stand only at DETAIL_DETAILED.
    bool Check(e_alert kind, int16_t player, s_alert* out, uint8_t level = DETAIL_DETAILED);
    // Every kind that stands, in the order of e_alert.
    std::vector<s_alert> Find_Alerts(int16_t player, uint8_t level = DETAIL_DETAILED);

    // Advice on what the human can do now (docs/LocalLLM/mentat.md, M2). Each line: what to do, on which screen, and why in
    // words (no rule numbers). `estimate` marks advice that rests on another empire's hidden state (its memory of you, the
    // council votes it may hold): it appears only at DETAIL_DETAILED and says it is the mentat's estimate.
    enum e_advice : uint8_t {
        ADVICE_DEFEND = 0,         // a detected enemy fleet near your colony: bring ships there
        ADVICE_UNREST = 1,         // rebels or unrest in a colony
        ADVICE_PEACE = 2,          // a war going badly: make peace
        ADVICE_CHOICES = 3,        // decisions waiting
        ADVICE_FAMINE = 4,         // a food deficit
        ADVICE_BANKRUPT = 5,       // the treasury runs out
        ADVICE_SPY_SEND = 6,       // no spies in the empire the advisor would watch
        ADVICE_SPY_STEAL = 7,      // set your spies there to steal technology
        ADVICE_SPY_SABOTAGE = 8,   // ... to sabotage
        ADVICE_COUNTER_AGENT = 9,  // a spy was caught: guard a colony
        ADVICE_RESIDENT = 10,      // settle a resident at the empire your spies work in
        ADVICE_PACT = 11,          // propose a non-aggression pact
        ADVICE_TRADE = 12,         // propose a trade treaty
        ADVICE_RESEARCH_TREATY = 13,  // propose a research treaty
        ADVICE_ALLIANCE = 14,      // propose an alliance
        ADVICE_OPINION = 15,       // a neighbour holds a grudge: mend it (estimate)
        ADVICE_WAR = 16,           // a war worth starting (estimate)
        ADVICE_FOCUS = 17,         // unused since 25.12.2026: the research is the computer's choice (mentat_turn.h)
        ADVICE_COLONIZE = 18,      // build a colony ship, a Colony Base or an outpost ship
        // M2b: the actions of the human's tabs (events human_actions); each only when the act is available now.
        ADVICE_NET_SABOTAGE = 19,  // spend network points near their cap: sabotage an empire at war with you
        ADVICE_NET_UNREST = 20,    // ... unrest in your rival
        ADVICE_NET_DATA = 21,      // ... data on the empire the advisor would fight
        ADVICE_COUNTER_HEIGHTEN = 22,  // heightened counterintelligence: spies caught or an operation hit you
        ADVICE_COUNTER_NORMAL = 23,    // back to the normal mode: it costs income and nothing threatens
        ADVICE_SMEAR = 24,         // a smear campaign on a rival or enemy before the council
        ADVICE_SECRET_PUBLIC = 25,     // a held secret about your rival: make it public
        ADVICE_SECRET_BLACKMAIL = 26,  // a held secret about an enemy: blackmail for tribute
        ADVICE_SECRET_STALE = 27,      // a held secret about to go stale: use it
        ADVICE_RIVAL = 28,         // declare the advisor's main rival your rival
        ADVICE_DEFENCE_PACT = 29,  // propose a defence pact against a strong empire (detailed: an estimate that it accepts)
        ADVICE_GUARANTEE = 30,     // guarantee a weak neighbour of a threat
        ADVICE_EMBARGO_JOIN = 31,  // join an embargo on an empire with a bad name you trade nothing with
        ADVICE_PROTECTION = 32,    // ask a stronger empire for protection when much weaker than a threat (detailed: estimate)
        ADVICE_PIRATES = 33,       // hire pirates against an enemy at war with you (detailed: estimate it has something to take)
        ADVICE_MARRY = 34,         // propose a marriage to a friendly empire at peace (detailed: estimate)
        // M4: the economy of the human's colonies and research (mentat_economy.cpp).
        // 35-41 are the computer's turn in words (mentat_turn.cpp).
        ADVICE_ECON_FOOD = 35,         // the empire starves: more farmers, or freighters
        ADVICE_ECON_JOBS = 36,         // colonists to other work
        ADVICE_ECON_IDLE = 37,         // an empty build queue, or a colony with nothing worth building
        ADVICE_ECON_BUILD = 38,        // what a colony should build next
        ADVICE_ECON_WARSHIP = 39,      // a warship or a transport
        ADVICE_ECON_BLOCKED = 40,      // trade goods at the head of a queue keep what is behind them from being built
        ADVICE_ECON_BUY = 41,          // buy the head of a queue (the treasury reserve is kept)
        ADVICE_ECON_NO_RESEARCH = 42,  // no research field set
        ADVICE_ECON_RESEARCH = 43,     // change a research that takes far too long
        ADVICE_ECON_FOCUS = 44,        // unused since 25.12.2026
        ADVICE_ECON_EXPAND = 45,       // settling ships idle in orbit with a place to go
        // M2d: the acts the first tabs' advice left out (events human_actions); each only when the act is available now.
        ADVICE_CLAUSE = 46,          // a secret clause with a friend against a strong common threat (detailed: estimate)
        ADVICE_PACT_END = 47,        // end a defence pact that drags you into a war you cannot win, or with a partner now hostile
        ADVICE_GUARANTEE_END = 48,   // end a guarantee on the same grounds
        ADVICE_EMBARGO = 49,         // declare an embargo on a rival or enemy with a bad name and no treaty to lose
        ADVICE_EMBARGO_LEAVE = 50,   // leave an embargo that keeps you from a treaty with a strong friend
        ADVICE_VASSAL_FREE = 51,     // break away from an overlord you have grown to match
        ADVICE_DIVORCE = 52,         // the spouse is at war with you or betrayed you
        ADVICE_RIVAL_DROP = 53,      // drop a rival that is now much weaker, or that you are at peace and treaties with
        ADVICE_PIRATES_ARM = 54,     // arm pirates at the star of an enemy's colony near yours
        ADVICE_SECRET_SELL = 55,     // sell a held secret to the victim, your friend (detailed: estimate it can pay)
        // Beasts (mentat.md section 11): the harvesters and the predator of events beasts.
        ADVICE_HARVESTERS = 56,    // harvesters at a colony star of yours: bring ships there
        ADVICE_RESCUE = 57,        // a ship of yours is swallowed: move it away or bring a second one
        ADVICE_SWARM_BACK = 58,    // the base's counter-strike is due at a colony star of yours
        ADVICE_ECON_EXPLORE = 59,  // in peace, ships idle in orbit while an unexplored star lies in reach
        ADVICE_COUNT = 60,
    };
    // What a line tells the player to do, besides its words (docs/LocalLLM/mentat.md 12, F3): the bench's follower carries
    // it out (mentat_pilot.h), the panel does not show it. A line with no order is a word of caution or a step the follower
    // leaves to the computer (ships' moves, diplomacy, spies).
    enum e_order : uint8_t {
        ORDER_NONE = 0,
        ORDER_BUILD = 1,        // colony: product at the end of the queue
        ORDER_BUILD_FIRST = 2,  // colony: product at the head of the queue
        ORDER_BUILD_AFTER = 3,  // colony: product right behind the head
        ORDER_UNBLOCK = 4,      // colony: trade goods and housing out of the queue
        ORDER_BUY = 5,          // colony: the head of the queue, for `count` BC
        ORDER_FARMERS = 6,      // colony: `count` colonists to the farms
        ORDER_WORKERS = 7,      // colony: `count` farmers to the factories
        ORDER_RESEARCH = 8,     // field `target`, its application `product`
        ORDER_HIRE = 9,         // leader, for `count` BC
        ORDER_REJECT = 10,      // leader who offers service: to the pool
        ORDER_GOVERN = 11,      // leader to the star `target`
        ORDER_CAPTAIN = 12,     // leader to the ship `target`
        ORDER_TAX = 13,         // the tax to `count` percent
        ORDER_JOBS = 14,         // colony: `count` colonists from the work `product` to the work `target` (POP::PROF_*)
        ORDER_REFIT = 15,       // colony: the ship `product` to the player's design `target`, at the head of the queue
        ORDER_FLEET = 16,       // the ship `product` to the star `target`
        ORDER_COUNT = 17,
    };
    struct s_order {
        uint8_t kind = ORDER_NONE;
        int32_t colony = -1;
        int32_t product = -1;
        int32_t count = 0;
        int32_t leader = -1;
        int32_t target = -1;
        bool operator==(const s_order&) const = default;
    };
    struct s_advice {
        uint8_t kind = ADVICE_COUNT;
        uint8_t urgency = 0;  // 0 first: threats; then decisions and the economy, spies, diplomacy, growth
        bool estimate = false;
        s_text text;          // what to do and where (the screen is named in the line)
        s_text why;           // the reason in words
        std::vector<s_order> orders;  // the same step, to be carried out
    };
    // Builds the advice of `player` at `detail`: most urgent first, at most ADVICE_BRIEF / ADVICE_MEDIUM lines (all at
    // detailed). Read-only: the human's own view is built with AIPOWER::read_only_strength set, so no ship design is
    // refreshed; no draw from game_random; nothing in the game or the advisor's tables changes. It does not look at the
    // mentat's mode (Build_Summary does).
    void Build_Advice(int16_t player, uint8_t detail, std::vector<s_advice>* out);

    // "Recommend" (docs/LocalLLM/mentat.md section 10, the author's answers of 06.12.2026): the next step in every area,
    // worked out when the human presses the button in the Mentat tab (summary and advice modes). Every area has a line: the
    // best step, or "nothing urgent" with the reason. Brief and medium: one line an area; detailed: up to RECOMMEND_LINES.
    // The buildings area (R2) has a line a colony: up to RECOMMEND_BUILD_LINES below detailed, all at detailed.
    // Read-only, as the advice is (the same view, AIPOWER::read_only_strength set, no draw, nothing written).
    enum e_area : uint8_t {
        AREA_THREATS = 0,
        AREA_BUILD = 1,      // the colonies' build queues
        AREA_SHIPS = 2,      // which ships to build
        AREA_RESEARCH = 3,   // the field to research next
        AREA_TREATIES = 4,   // trade and research treaties first, then the other acts of diplomacy
        AREA_SPIES = 5,      // spies abroad and counter-spies at home
        AREA_LEADERS = 6,    // stage R3
        AREA_COUNT = 7,
    };
    constexpr int32_t RESEARCH_SOON_TURNS = 2;  // the current field ends this soon or sooner: choosing the next one is urgent
    constexpr int32_t RECOMMEND_LINES = 3;      // the most lines of an area at the detailed level
    constexpr int32_t RECOMMEND_BUILD_LINES = 5;  // the buildings area below detailed: the most urgent colonies (all at detailed)
    struct s_recommendation {
        uint8_t area = AREA_COUNT;
        bool none = false;      // no step to take: the line says why, or how the area stands
        bool urgent = false;    // the step is due now (the research field ends this turn or the next)
        bool estimate = false;  // rests on another empire's hidden state (detailed only)
        s_text text;
        s_text why;             // the reason in words; an empty key when there is none
        std::vector<s_order> orders;  // the same step, to be carried out
    };
    struct s_recommendations {
        int32_t stardate = -1;
        int16_t player = -1;
        uint8_t detail = DETAIL_BRIEF;
        std::vector<s_recommendation> lines;  // in the order of e_area, the best first within an area
    };
    void Build_Recommendations(int16_t player, uint8_t detail, s_recommendations* out);

    // The summary of the turn (built once at the start of the human's turn).
    struct s_section {
        std::string title_key;  // mentat.section.*
        std::vector<s_text> lines;
    };
    struct s_summary {
        int32_t stardate = -1;
        int16_t player = -1;
        uint8_t detail = DETAIL_BRIEF;
        std::vector<s_section> sections;  // the summary of the turn: one section (brief) or one per field (medium, detailed)
        std::vector<s_alert> alerts;      // the threats
        std::vector<s_text> why;          // detailed only: the reasons behind the threats and the opinions
        std::vector<s_advice> advice;  // the advice (mode advice only), most urgent first, cut to the level's count
    };
    // Builds the summary of `player` at `detail`; reads only, and does not touch the memory.
    void Build_Summary(int16_t player, uint8_t detail, s_summary* out);

    // A foreign armed ship (a monster's too) the player detects near one of its colonies, as the summary's army line
    // counts them. Reads only.
    bool Warships_Near_Colonies(int16_t player);

    // The memory kept between turns (the figures of the previous summary): treasury, relations, the ranking.
    // Not saved; a load starts it again. Clear forgets it.
    void Clear();

    // The start of the human's turn (report.cpp Display_Report_Aux, once per stardate and player): builds the summary
    // and decides whether the panel opens by itself and whether the game-style alert is shown.
    void Turn_Start(int16_t player);

    // The latest summary, nullptr when none was built (mentat off, a network game) or it is of an earlier turn.
    const s_summary* Current();
    // The panel opens, comes back from its bar or its screen changes: this turn's summary worked out again from the game
    // as it is now (the human has acted since Turn_Start), still compared with the last turn. Nothing when the summary
    // is not of this turn. Reads only.
    void Refresh();
    // The panel asks: a request to open itself came with the last Turn_Start (and is taken by this call).
    bool Take_Open_Request();
    // New lines since the panel was last open (the count of the collapsed bar "Ментат: N new").
    int32_t New_Count();
    void Mark_Seen();

    // The game-style alert in the chain of the turn's reports (report.cpp, after the choice window): non-zero while
    // there is one to show (the setting is on, the panel is closed and will not open itself, a critical situation stands,
    // it has not been shown this turn); with `show_ui` it shows a message box with one or two lines and "F11" and
    // marks it shown.
    int8_t Alert_Step(int16_t player, bool show_ui);
    // The text of that alert in the game's bytes.
    std::string Alert_Text(const s_summary& summary);

} // namespace mentat
