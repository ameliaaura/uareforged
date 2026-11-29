#ifndef APP_RESTART_H_INCLUDED
#define APP_RESTART_H_INCLUDED

// Restart the game for the player (desktop): "RESTART NOW" after a change that only a new start shows (the
// interface pack and style are read once per run: Options > Graphics, the look switch's KEEP THIS LOOK, the
// first-start look choice).
//
// How: the game leaves through its normal quit path (profile saved), then
//   - started by the UA Reforged launcher (it sets UA_RELAUNCH_CODE=<n>): exits with that code; the launcher
//     starts the engine again with the same arguments and environment (Mac, Windows, Linux launchers);
//   - started any other way: starts itself again (same executable, arguments and environment) and exits.
// A mission in progress comes back where it was: it is kept as a look snapshot (ENV/look_resume.*, see
// LookSnapshot::WriteResume) and loaded again by the new start once the player's profile is up.

namespace AppRestart
{
void SaveArgs(int argc, char **argv);   // main(), first thing
void Request(const char *why);          // leave at the next chance and start again
bool Requested();
void Cancel();                          // the restart could not go ahead (the profile was not saved)
// end of main(), after System::Deinit(): the exit code to return (the launcher's relaunch code), or 0 after
// starting the new process itself; only call when Requested()
int Finish();
}

#endif
