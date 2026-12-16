#ifndef UA_COOP_SAVE_NET_H
#define UA_COOP_SAVE_NET_H

// The engine side of a saved co-op game (the rules: src/coop_save.h). Only in a shared-station co-op session, and only
// on its host: solo, Skirmish and versus never reach any of it, and nothing here writes a guest's file.
//
// SAVE. The host's in-mission menu has "Save the game" while a shared mission is in play. The save is taken in the
// host's own frame, between two simulation steps (the host is the only authority over the world, so its state at that
// moment is whole; nobody waits and no hold is needed): the 1998 mission save of the host's world with the co-op header
// in front, into save:<profile>/coop_<level>.sgm of the host's campaign (written in one step, src/save_safety.h; the
// older save of that mission stays when the write fails). Every guest is told "The host saved the game" (control kind
// 51, below); the host sees the usual "Game saved" line.
//
// RESUME. In the co-op lobby the host's row "Saved game" lists the host's saves of the session's campaign (mission and
// date; a save that cannot be resumed says why). Choosing one makes it the lobby's mission and takes its difficulty,
// friendly fire and station movement (fixed while it is chosen); the host's manifest names it, so every guest sees it
// and its READY is given for it. The host's START (the briefing row) then starts it: the host alone builds the mission
// from the save, and every guest of the lobby enters the running mission as a friend joining it does
// (src/join_run_net.h): it builds the mission from its own files, the host holds the world while it takes the state
// and sends it, the guest applies it whole and enters play. No save file leaves the host. A guest that was not READY
// is not started; a friend may join later as always.
//
// What the join's mission state did not carry for a resumed mission, and is added here: the technology taken before
// the save (the 1998 save keeps it as used tech buildings; the join's journal of taken technology is seeded from them,
// so a guest's tables get the same upgrades), the unit numbering (the 1998 loader leaves its counter at the highest
// number with its owner byte; it is put back under the owner byte, and a station gun whose number another unit has is
// numbered again), and the station's flight leg (flown on from the save's position).
//
// Control kind (src/coop_control.h numbering):
//   CK_SAVE_NOTE 51  host -> guest  8 bytes  u8 what, u8[3] 0, u32 the mission time (ms) of the save: 1 the host saved
//                                            the game (a mission: the line), 2 this mission is resumed from the host's
//                                            save (a resume's joiner, at its loaded receipt: its debriefing says its
//                                            tally counts from the resume), 3 the host's saved game could not be loaded
//                                            (the lobby: the line)

#include <cstdint>
#include <string>
#include <vector>

#include "coop_save.h"
#include "net_seats.h"

class NC_STACK_ypaworld;
struct yw_arg161;

namespace CoopSaveNet
{

constexpr uint8_t CK_SAVE_NOTE = 51;
constexpr uint16_t kNoteBytes = 8;
enum Note : uint8_t { NOTE_SAVED = 1, NOTE_RESUMED = 2, NOTE_LOAD_FAILED = 3 };

void RegisterKinds();
void SessionEnd();                              // the co-op session is over (or none): nothing chosen any more
void Shutdown();                                // the game quits: a save being written is finished first

// ---- saving (the host, in a shared mission) ------------------------------------------------------------------------
bool MenuRowShown(NC_STACK_ypaworld *yw);       // the in-mission menu's "Save the game" row (the host of a mission in play)
std::string MenuRowLabel();
// the host's save: asked now, its bytes taken at the next network frame, written, synced and read back off the frame;
// the line says "saved" (and the guests are told) only once it read back whole; false: refused now (the line says why)
bool HostSave(NC_STACK_ypaworld *yw, const char *how);
// SaveGame (src/yw.cpp) gives a co-op save's 1998 body here instead of writing it
bool Wrapping();
void Capture(const std::string &body);
std::string Wrap(const std::string &body);
// every network frame (src/yw_net.cpp): the save asked for, the write's result, the resume's hold
void Frame(NC_STACK_ypaworld *yw);

// ---- the lobby (the host) ------------------------------------------------------------------------------------------
std::vector<CoopSave::Entry> HostList(NC_STACK_ypaworld *yw);   // the host's saves of the current campaign (sorted)
// the host chose a save of the list (level 0: none, a fresh start again); false: refused (`why` the line to show)
// (*readyTakenBack: the save's options already asked every guest for READY again)
bool HostChoose(NC_STACK_ypaworld *yw, int level, std::string *why, bool *readyTakenBack = nullptr);
bool HostChosen();                              // a save is chosen: the next start resumes it
int HostChosenLevel();
const CoopSave::Header &HostChosenHeader();
CoopSave::Offer HostOffer();                    // what the host's manifest carries (none: a fresh start)
void HostDrop(const char *why);                 // the choice is given up (the mission changed, the campaign changed ...)
// the host deletes its save of mission `level` (1-255: only that one file, coop_<level>.sgm in its profile folder, and
// only a plain file of that name); a chosen save of it is given up first. false: nothing deleted (`why` the line to show)
bool HostDelete(NC_STACK_ypaworld *yw, int level, std::string *why);
// the reason text of a verdict, in this computer's language
std::string VerdictText(int verdict);
// "<mission> - <date>" for the lobby
std::string EntryText(NC_STACK_ypaworld *yw, int level, uint32_t date);
std::string DateText(uint32_t date);

// ---- starting a resume (the host) ---------------------------------------------------------------------------------
// GO with a save chosen: the save checked again (before anything is taken down); true when the start may go on, else
// `why` says why it may not
bool HostCheckAgain(NC_STACK_ypaworld *yw, std::string *why);
// the start: the guests that resume with the host (their seats join the running mission once it is in play)
void HostStartResume(NC_STACK_ypaworld *yw, const std::vector<int> &seats);
void HostStartUndone(NC_STACK_ypaworld *yw);   // ... that start was held after all (a guest's data): back as before
bool HostStartsAlone();                         // the start being made is a resume: no start message to the guests
// the shared loader (src/yw_net.cpp): the host builds the mission from the save (true: built; false: the level is down)
bool HostLoadsSave();
bool HostLoad(NC_STACK_ypaworld *yw, yw_arg161 *arg);
void HostAfterLoad(NC_STACK_ypaworld *yw);      // ... the owner byte on every unit: guns, numbering, targets, constructions,
                                                // protected sectors and power put right (the co-op records)
void HostAfterCounters(NC_STACK_ypaworld *yw);  // ... the start cleared the totals: the save's faction totals back
// a mission the host starts alone, fresh (a restart of one it played alone): the start goes on without guests
void HostAloneFresh();
bool AloneStarting();                           // the host's start goes on alone (a resume, or a fresh start alone)
void HostTellLoadFailed(NC_STACK_ypaworld *yw); // every guest: the saved game could not be loaded (they stay in the lobby)
void NoteResumed(NC_STACK_ypaworld *yw, const NetSeats::Binding &b);   // a resume's joiner: this mission is resumed
bool ResumeStarting();                          // the host's mission was built from the save and waits to enter play
bool LoadFailed();                              // the last resume's load failed (the session stays; everyone to the lobby)
void ClearLoadFailed();
// the mission is in play on the host: the resume's guests are taken in, the flight flown on
void HostMissionStarted(NC_STACK_ypaworld *yw);
void MissionStopped(NC_STACK_ypaworld *yw);
bool ResumedMission();                          // the running mission was resumed from a save (the host)
bool ResumedShown();                            // ... on any seat, until the next start (the debriefing's tally heading)
void GuestStartAccepted();                      // a guest: a new start (the last mission's "resumed" goes)
std::string PanelLine(NC_STACK_ypaworld *yw);   // the shared map's line about the offered saved game ("" none)

// ---- a guest -------------------------------------------------------------------------------------------------------
// the saved game the host's manifest offers (none: a fresh start)
CoopSave::Offer GuestOffer();

// ---- single player ---------------------------------------------------------------------------------------------------
// a single-player load of `path`: false when it is a co-op save (refused; the caller says so with RefusedSingleText)
bool SingleMayLoad(const std::string &path);
std::string RefusedSingleText();

#ifdef UA_TEST_HOOKS
void TestFrame(NC_STACK_ypaworld *yw);           // UA_TEST_SAVE (src/coop_save_engine.cpp)
void TestStep(NC_STACK_ypaworld *yw);            // UA_TEST_RESUME_WEAK: the world's simulation step
#endif

} // namespace CoopSaveNet

#endif
