// The shell's confirm box modes (src/confirm_box.h): one mode per box, and an information box's OK runs nothing
// (the "browser could not be opened" box once shared the resolution question's mode and answered it).
// With source files given, every ShowConfirmDialog / KeysAskWhich call in them is checked too: its mode is one of
// the table's, and every box of the table is shown somewhere (CLOSE_ONLY excepted: the 1998 handler, no box).
//   c++ -std=c++14 -Wall -Isrc tests/confirm_box_test.cpp -o confirm_box_test && ./confirm_box_test src/*.cpp
#include "confirm_box.h"

#include <cstdio>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <string>

using namespace ConfirmBox;

static int g_checks = 0, g_failed = 0;
static void Check(bool ok, const char *what)
{
    g_checks++;
    if ( !ok )
    {
        g_failed++;
        printf("FAIL: %s\n", what);
    }
}

int main(int argc, char **argv)
{
    const int all[] = {LOAD_GAME, START_ALONE, OVERWRITE, CLOSE_ONLY, RES_CHANGE, OVERWRITE_NEW, RESTART, LOOK_CHOICE,
                       RES_FIT, TUNING_FILE, TUNING_INFO, URL_FAILED, KEYS_SWITCH, KEYS_CONFLICT, KEYS_WHICH, KEYS_RESET,
                       NEWCOMER, KEYS_ASK, JOIN_LINK};
    std::set<int> seen;
    for (int m : all)
    {
        Check(m != NONE, "no box uses mode 0 (0 = no box)");
        Check(seen.insert(m).second, "every box has its own mode");
        Check(m >= 1 && m <= 255, "fits confirmMode (uint8_t)");
    }

    // the bug: the browser box's OK must not answer the resolution question
    Check(URL_FAILED != RES_FIT, "browser box and resolution question: different modes");
    Check(Answer(URL_FAILED, true) == ACT_NONE && Answer(URL_FAILED, false) == ACT_NONE, "browser box: OK / Esc run nothing");
    Check(Answer(TUNING_INFO, true) == ACT_NONE, "tuning information box: OK runs nothing");
    Check(InfoOnly(URL_FAILED) && InfoOnly(TUNING_INFO) && InfoOnly(CLOSE_ONLY), "information boxes");
    for (int m : all)
        if ( InfoOnly(m) )
            Check(Answer(m, true) == ACT_NONE && Answer(m, false) == ACT_NONE, "no information box runs an answer");

    // the boxes that ask: each answer is its own
    Check(Answer(RES_FIT, true) == ACT_RESFIT_USE && Answer(RES_FIT, false) == ACT_RESFIT_KEEP, "resolution question");
    Check(Answer(RESTART, true) == ACT_RESTART_NOW && Answer(RESTART, false) == ACT_RESTART_LATER, "restart offer");
    Check(Answer(LOOK_CHOICE, true) == ACT_LOOK_REFORGED && Answer(LOOK_CHOICE, false) == ACT_LOOK_1998, "look choice");
    Check(Answer(TUNING_FILE, true) == ACT_TUNING_TURN_OFF && Answer(TUNING_FILE, false) == ACT_TUNING_KEEP, "tuning file box");
    Check(Answer(NEWCOMER, true) == ACT_NEWCOMER_START && Answer(NEWCOMER, false) == ACT_NEWCOMER_NO &&
          Escape(NEWCOMER) == ACT_NEWCOMER_NO && !InfoOnly(NEWCOMER) && !Keys(NEWCOMER), "newcomer card: START HERE / NO THANKS, Esc = NO THANKS");
    // the keys question on the title: 1998 KEYS (left, Enter) / MODERN (right); Esc = the default, 1998 KEYS
    Check(Answer(KEYS_ASK, true) == ACT_KEYSASK_1998 && Answer(KEYS_ASK, false) == ACT_KEYSASK_MODERN &&
          Escape(KEYS_ASK) == ACT_KEYSASK_1998 && !InfoOnly(KEYS_ASK) && !Keys(KEYS_ASK),
          "keys question: 1998 KEYS / MODERN, Esc = 1998 KEYS");
    // the newcomer card: Esc runs exactly what NO THANKS runs
    Check(Escape(NEWCOMER) == Answer(NEWCOMER, false), "newcomer card: Esc = NO THANKS");
    Check(Answer(JOIN_LINK, true) == ACT_JOINLINK_JOIN && Answer(JOIN_LINK, false) == ACT_JOINLINK_BACK &&
          Escape(JOIN_LINK) == ACT_JOINLINK_BACK && !InfoOnly(JOIN_LINK) && !Keys(JOIN_LINK),
          "join link: JOIN / BACK, Esc = BACK (never a join)");
    // the keys page: left / right / Esc are three different answers, and only the keys boxes give them
    for (int m : {KEYS_SWITCH, KEYS_CONFLICT, KEYS_WHICH, KEYS_RESET})
    {
        Check(Keys(m), "a keys box");
        Check(Answer(m, true) == ACT_KEYS_LEFT && Answer(m, false) == ACT_KEYS_RIGHT && Escape(m) == ACT_KEYS_ESC,
              "keys box: left / right / Esc");
    }
    for (int m : all)
        if ( !Keys(m) )
        {
            Check(Answer(m, true) != ACT_KEYS_LEFT && Answer(m, false) != ACT_KEYS_RIGHT && Escape(m) != ACT_KEYS_ESC,
                  "no other box runs the keys answer");
        }
    Check(!Keys(TUNING_INFO) && !Keys(URL_FAILED) && !Keys(20) && !Keys(25), "Keys() is 21..24 only");
    // Esc: the restart offer = later, the look choice = the default (Reforged), the resolution question = keep,
    // an information box = nothing
    Check(Escape(RESTART) == ACT_RESTART_LATER && Escape(LOOK_CHOICE) == ACT_LOOK_REFORGED &&
          Escape(RES_FIT) == ACT_RESFIT_KEEP && Escape(TUNING_FILE) == ACT_TUNING_KEEP, "Esc answers");
    Check(Escape(URL_FAILED) == ACT_NONE && Escape(TUNING_INFO) == ACT_NONE, "Esc on an information box: nothing");

    std::set<int> acts;
    for (int m : {RESTART, LOOK_CHOICE, RES_FIT, TUNING_FILE, NEWCOMER, KEYS_ASK, JOIN_LINK})
        for (bool ok : {true, false})
            Check(acts.insert(Answer(m, ok)).second, "no two answers of different boxes are the same action");
    // the 1998 boxes keep their own OK code (UserData::GameShellUiHandleInput): nothing more on close
    for (int m : {LOAD_GAME, START_ALONE, OVERWRITE, RES_CHANGE, OVERWRITE_NEW})
        Check(Answer(m, true) == ACT_NONE && !InfoOnly(m), "1998 boxes");

    // every box on the tree: the modes the source really shows
    if ( argc > 1 )
    {
        const std::map<std::string, int> names = {
            {"ConfirmBox::URL_FAILED", URL_FAILED}, {"ConfirmBox::TUNING_INFO", TUNING_INFO},
            {"ConfirmBox::TUNING_FILE", TUNING_FILE}, {"ConfirmBox::KEYS_SWITCH", KEYS_SWITCH},
            {"ConfirmBox::KEYS_CONFLICT", KEYS_CONFLICT}, {"ConfirmBox::KEYS_WHICH", KEYS_WHICH},
            {"ConfirmBox::KEYS_RESET", KEYS_RESET}, {"ConfirmBox::NEWCOMER", NEWCOMER},
            {"ConfirmBox::KEYS_ASK", KEYS_ASK}, {"ConfirmBox::JOIN_LINK", JOIN_LINK}, {"mode", -1}};
        std::set<int> shown;
        int calls = 0;
        for (int a = 1; a < argc; a++)
        {
            std::ifstream f(argv[a]);
            Check(f.is_open(), "source file opens");
            std::stringstream ss;
            ss << f.rdbuf();
            const std::string src = ss.str();
            for (const char *fn : {"ShowConfirmDialog(", "KeysAskWhich("})
                for (size_t at = src.find(fn); at != std::string::npos; at = src.find(fn, at + 1))
                {
                    const size_t b = at + std::string(fn).size();
                    const size_t e = src.find_first_of(",)", b);
                    std::string arg = src.substr(b, e - b);
                    while ( !arg.empty() && (arg[0] == ' ' || arg[0] == '\t') )
                        arg.erase(0, 1);
                    if ( arg.find("int ") == 0 || arg.empty() )
                        continue;   // the declaration / definition
                    calls++;
                    int m = 0;
                    if ( names.count(arg) )
                        m = names.at(arg);
                    else
                        m = atoi(arg.c_str());
                    if ( m == -1 )
                        continue;   // KeysAskWhich's own pass-through
                    bool known = false;
                    for (int k : all)
                        known = known || k == m;
                    if ( !known )
                        printf("unknown confirm mode in %s: %s\n", argv[a], arg.c_str());
                    Check(known, "every box the source shows has a mode of the table");
                    shown.insert(m);
                }
        }
        Check(calls >= 20, "the source's boxes were found");
        for (int m : all)
            if ( m != CLOSE_ONLY )
            {
                if ( !shown.count(m) )
                    printf("mode %d is in the table but no box shows it\n", m);
                Check(shown.count(m) == 1, "every box of the table is shown by the source");
            }
        printf("confirm box: %d calls in the source, %d modes shown\n", calls, (int)shown.size());
    }

    printf("confirm box: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
