#ifndef TITLE_BOXES_H_INCLUDED
#define TITLE_BOXES_H_INCLUDED

// The boxes the title screen puts up by itself, one at a time, in this order (UserData::GameShellUiHandleInput):
//   the restart offer (after Options) > the first-start look choice > (the first-start benchmark runs) >
//   a new player's keys question (src/keys_ask.h) > the resolution question (src/display_fit.h) >
//   "New to Urban Assault?" (src/newcomer.h).
// Never two at once: nothing new while a box is up or while Send Feedback (F12) is open, and Send Feedback does not
// open over a box (FeedbackMayOpen). The attract demo never starts while a box is up (DemoHeld): it rebuilds the
// shell and would leave the box's mode behind with the box gone. The keys question is only waited for when it can
// be due for this profile (keysCandidate): otherwise the resolution question comes as it always did. The keys
// question and the newcomer card are considered once per title visit. Header only (tests/keys_ask_test.cpp).
namespace TitleBoxes
{
enum Box
{
    BOX_NONE = 0,
    BOX_RESTART,        // ShowRestartPrompt
    BOX_LOOK,           // ShowLookChoice
    BOX_KEYS,           // consider the keys question
    BOX_RESFIT,         // ShowResFitPrompt
    BOX_NEWCOMER,       // consider "New to Urban Assault?"
};

struct State
{
    bool boxOpen = false;        // a confirm box is up
    bool onTitle = false;        // the title menu is the page
    int titleFrames = 0;         // frames on the title menu (boxes wait 30 frames)
    bool restartDue = false;     // the restart offer is due (_restartPromptDue)
    bool lookDue = false;        // GfxSettings::LookChoiceDue
    bool benchPending = false;   // GfxSettings::BenchPending: the first-start benchmark has not run yet
    bool appRestart = false;     // AppRestart::Requested: the game is about to start again
    bool keysChecked = false;    // the keys question was considered on this title visit
    bool resFitDue = false;      // _resFitPromptDue
    bool newcomerChecked = false;// the newcomer card was considered on this title visit
    bool feedbackOpen = false;   // Send Feedback (F12) is open
    bool benchStuck = false;     // the benchmark is armed but can never start (the look choice switched off)
    bool keysCandidate = true;   // the keys question can be due for this profile (src/keys_ask.h, before the benchmark)
};

// Send Feedback may open now: in a mission always; on the menu screens only while no confirm box is up
inline bool FeedbackMayOpen(bool inMission, int confirmMode)
{
    return inMission || confirmMode == 0;
}

// the attract demo waits (the idle clock is reset) while a confirm box is up or Send Feedback is open
inline bool DemoHeld(int confirmMode, bool feedbackOpen)
{
    return confirmMode != 0 || feedbackOpen;
}

inline Box Next(const State &s)
{
    if ( s.boxOpen || s.feedbackOpen )
        return BOX_NONE;
    if ( s.restartDue && s.onTitle )
        return BOX_RESTART;
    if ( !s.onTitle || s.titleFrames < 30 )
        return BOX_NONE;
    if ( s.lookDue )
        return BOX_LOOK;
    const bool keysDone = s.keysChecked || !s.keysCandidate;
    if ( !keysDone && !s.appRestart && (!s.benchPending || s.benchStuck) && !s.restartDue )
        return BOX_KEYS;
    if ( keysDone && s.resFitDue && !s.appRestart )
        return BOX_RESFIT;
    if ( !s.newcomerChecked && keysDone && !s.appRestart && !s.benchPending && !s.resFitDue && !s.restartDue )
        return BOX_NEWCOMER;
    return BOX_NONE;
}
}

#endif
