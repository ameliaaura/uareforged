#ifndef UA_COOP_MANIFEST_NET_H
#define UA_COOP_MANIFEST_NET_H

// The engine side of the co-op campaign manifest (src/coop_manifest.h): this computer's campaign folders, the host's
// manifest built from its campaign state and sent to every guest, a guest's receiving, checking and use of it.
//
// Control kinds (src/coop_control.h; registered once, checked before any handler runs):
//   CK_MANIFEST_OPEN  40  host -> guest  20 bytes      a manifest (CoopManifest::Open); lobby, a seat being checked or
//                                                      joining a running mission (its join needs the host's campaign
//                                                      before its data check)
//   CK_MANIFEST_PART  41  host -> guest  9..1032 bytes u32 id, u16 piece, u16 bytes, then the piece
//   CK_MANIFEST_ACK   42  guest -> host  12 bytes      CoopManifest::Ack: held, refused, or the campaign is not here
//   CK_MANIFEST_SITOUT 58 host -> guest  24 bytes      u32 manifest id, u32 revision (nonzero), u8 seat mask (bits
//                                                      1..3), u8[3] 0, u32 generation of seats 1..3 (nonzero for a seat
//                                                      in the mask, 0 otherwise): the seats that sit out that manifest
//                                                      (they cannot play it); any phase. Display only: a guest shows a
//                                                      row as sitting out (and leaves it out of the enemy forces' player
//                                                      count) only while it holds that manifest and its roster has that
//                                                      seat with that generation; no liveness credit. An older game
//                                                      drops it as an unknown kind and shows what it did before.
// The host sends the current manifest to every guest seat that does not hold it, again every kResendMs until it does
// (or says it cannot play it). A guest takes only a whole, checked manifest that is newer than the last it was told
// of; it says READY and sends its data check only while it holds the newest and is in its campaign.

#include <cstdint>
#include <string>
#include <vector>

#include "coop_manifest.h"

class NC_STACK_ypaworld;
struct TMapBuddy;

namespace CoopManifestNet
{

enum Kind : uint8_t { CK_MANIFEST_OPEN = 40, CK_MANIFEST_PART = 41, CK_MANIFEST_ACK = 42, CK_MANIFEST_SITOUT = 58 };
constexpr uint32_t kResendMs = 600;
constexpr uint16_t kSitOutBytes = 24;
constexpr uint8_t kSitOutSeats = 0x0E;           // seats 1..3
constexpr uint32_t kSitOutRepeatMs = 5000;

void RegisterKinds();
void Reset();                                   // a new session (or none): nothing of the last one's manifests

// ---- this computer's campaign folders -------------------------------------------------------------------------
int StartCampaign();                            // the campaign this game started with (its "-env" folder); CAMP_UNKNOWN for another
int Campaign();                                 // the campaign the live game state belongs to now
bool Foreign();                                 // the live state is another campaign's than the one this game started with
// a file of this game's own profile folder ("save:<profile>/<name>" resolved with the folders this game started with),
// the same path whatever campaign's folders are live now
std::string StartProfileFile(const std::string &profile, const std::string &name);
bool Installed(int c);                          // its settings folder (assign.txt, world.ini, levels.def) is here
uint32_t ContentId(int c);                      // the identity of its settings (0: not installed)
const char *CampaignName(int c);                // "Resistance", "Ghorkov", "Taerkasten" (localized)
// the folders of campaign c: assigns, start script, world.ini, levels and texts; the definition tables and the campaign
// state are the caller's (src/coop_page.cpp). False when c is not installed (nothing changed).
bool SwitchFolders(NC_STACK_ypaworld *yw, int c);
// the folders as they were before the last switch, exactly (every prefix): a switch that could not be completed
bool UndoSwitch(NC_STACK_ypaworld *yw);
// after a switch that returned false: 0 it changed nothing, 1 it changed the folders and world and put them back,
// 2 putting them back failed too (the live state is not sound: no start, no profile write)
int LastSwitchLeft();
// the folders this game started with, exactly, whatever state the campaign is in (leaving the session, quitting)
bool RestoreStartFolders(NC_STACK_ypaworld *yw);
// the save folder campaign c's assign.txt names ("save" for the Resistance without one)
std::string SaveFolder(int c);
// which campaigns are open to this commander (read only: each campaign's own profile of `user`, the live state for
// the current one)
uint8_t OpenCampaigns(NC_STACK_ypaworld *yw, const std::string &user);
// a profile of `user` in campaign c's save folder: its text (false: none)
bool ProfileText(int c, const std::string &user, std::string *text);

// ---- the host --------------------------------------------------------------------------------------------------
// every lobby frame; `sound`: the live state is the campaign state (no briefing's or mission's rules in it): only then is
// a new manifest built from it
// true when the current manifest changed (a new one, or none any more): every guest's READY goes with the old one
bool HostFrame(NC_STACK_ypaworld *yw, bool sound, uint8_t unlocked);
uint32_t HostCurrent();
CoopDifficulty::Options HostCurrentOptions();   // the session options of the published manifest (HostCurrent() != 0)
uint8_t HostCurrentStation();                   // ... its Host Station movement (src/station_flight.h)
uint8_t HostCurrentTurning();                   // ... its Host Station turning (src/station_turn.h)
CoopSave::Offer HostCurrentOffer();             // ... the saved game it offers for a resume (none: a fresh start)
// the campaign's rules digest and data identity as this computer's manifest would carry them now (a saved co-op game is
// written and checked with them: src/coop_save.h)
uint32_t RulesNow(NC_STACK_ypaworld *yw);
uint32_t ContentNow();
#ifdef UA_TEST_HOOKS
int TestResendPlaying(NC_STACK_ypaworld *yw);   // test aid: the current manifest again to every playing guest (how many)
#endif
bool SeatHolds(int seat);                       // the seat acknowledged the current manifest as held
bool SeatSitsOut(int seat, int *reason = nullptr);
// both: the lobby shows this seat as sitting out the host's campaign (the host: SeatSitsOut; a guest: its own seat when
// it cannot play the held manifest, another seat when the host said so, CK_MANIFEST_SITOUT)
bool SitsOutShown(int seat);
// the seat holds the current manifest and its HELD carried exactly this data check of this mission
bool SeatHeldCheck(int seat, int level, uint32_t check);   // it reported the current manifest's campaign as not playable here
// the host's sends since the session began: manifests built, OPENs and pieces sent (the test line)
std::string HostCounts();

// ---- a guest ---------------------------------------------------------------------------------------------------
bool GuestCurrent();                            // holds the newest manifest, checked, and plays in its campaign now
int GuestWantsCampaign();                       // holds the newest, playable here, of another campaign: that one; else -1
int GuestMissing();                             // holds the newest but cannot play it: its reason (MR_*); 0 none
uint32_t GuestHeldId();
bool GuestNewerAnnounced();                     // a newer manifest than the held one was announced and is not held yet
const CoopManifest::Manifest &GuestHeld();
void GuestSwitched(NC_STACK_ypaworld *yw);
void GuestCannotSwitch(NC_STACK_ypaworld *yw);  // the page could not take the manifest's campaign here: say so (it sits out)      // the page moved this computer into the manifest's campaign: say held
// at the start of a shared mission, after the campaign state was put back: the host's technology, station limits,
// contact flags and level states in the live tables (put back after the mission with the rest of the campaign state)
void GuestApplyForMission(NC_STACK_ypaworld *yw);
std::vector<TMapBuddy> GuestBuddies();          // the host's carried units, for the mission's build
// what a guest's own state and the held manifest have in common (a short text for the test line)
std::string GuestCompare(NC_STACK_ypaworld *yw);

// both: the identity this computer has for its current campaign, mixed into the shared data check (src/yw_net.cpp)
uint32_t DataIdentity();
// a guest's data check asked for before it held the host's campaign: not sent, noted (src/yw_net.cpp SendCRC); taken
// (and sent) once it holds it
bool GuestDataCheckWaits();
bool TakeCrcWaiting();
// the definition tables and station limits as one number and counts (the same on every machine of a mission); the
// session's settings (difficulty, station movement, the saved game offered) are not part of it. Only logged.
std::string TablesDigest(NC_STACK_ypaworld *yw);

} // namespace CoopManifestNet

#endif
