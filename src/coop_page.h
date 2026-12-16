#ifndef COOP_PAGE_H_INCLUDED
#define COOP_PAGE_H_INCLUDED

#include <cstdint>
#include <string>

class NC_STACK_ypaworld;
struct TInputState;

// CO-OP CAMPAIGN (title screen): two to four players on their own computers play one campaign mission together on one
// shared station (src/net_shared.h: the host simulates, the guests show the host's world). Rules as data in
// src/coop_campaign.h. A 1998-style list panel like the SKIRMISH page's, over the title menu:
//   menu    CALLSIGN (typed), HOST A MISSION, JOIN A MISSION, BACK
//   host    MISSION: one of the missions the host's own campaign has open; OPEN THE SESSION, BACK
//   join    HOST ADDRESS (typed), CONNECT, BACK (the address as the network game's join takes it; the same version
//           only, the join's own data check and refusal lines)
//   lobby   the mission (the host changes it here; a new mission needs a new READY), every player by seat (the host's
//           seat registry, src/net_seats.h; on a guest the host's roster) and whether each guest is ready; the host's
//           SHOW BRIEFING (once every guest is ready and its mission data is checked), a guest's READY, LEAVE
// SHOW BRIEFING opens the mission's briefing on every computer (the campaign's own briefing screen) and freezes the set
// of guests it was shown to; the host's GO starts the mission for exactly that set (the shared session's start and
// ready handshake); a guest's briefing waits for it.
// After the mission both see the debriefing, then the lobby again with the result: the host may choose the next
// mission (after a win the one it opened), the guest's game joins the host's new session by itself. A won mission
// saves the host's campaign as a single-player win does and marks it "played together" in the host's profile; the
// guest's campaign is never changed; a lost or left mission saves nothing. A guest that leaves or drops: the host
// plays on alone and its result counts. The host leaving: the guest is told and goes back to the title.
// Up to four players (seat 0 the host, seats 1-3 guests); one drive lease at a time. Only the host saves in the middle
// of a mission (into its own profile), and resumes that save from this lobby with any one to four players
// (src/coop_save_net.h). Desktop only (not the Quest or VR).
// A profile is never written from a co-op session's live state: see BaseTake / BaseRestore in src/coop_page.cpp.
// Test builds: UA_COOP_SHOT=<frame>:<name>[,...] saves a screenshot (UA_SHOT_DIR) at that menu frame, on any menu
// screen (briefing and debriefing included), counted from the first menu frame; UA_COOP_KEYS (src/coop_page.cpp).
namespace CoopPage
{
void Open(NC_STACK_ypaworld *yw);       // the title's CO-OP CAMPAIGN button
void Close(NC_STACK_ypaworld *yw);      // the page closes; a session it had is left
bool IsOpen();
// An editable description made only from known menu strings. Never include player input.
std::string JoinFeedback(NC_STACK_ypaworld *yw);

namespace Versus
{
bool Available();
bool Active();
bool Busy();
bool Select(NC_STACK_ypaworld *yw, bool host);
void Join(NC_STACK_ypaworld *yw, const std::string &input);
void Copy();
void Stop();
std::string Shown(const std::string &value);
std::string Title();
std::string Hint();
std::string Detail();
}
void Handle(NC_STACK_ypaworld *yw, TInputState *inpt); // takes all input while open
void Draw(NC_STACK_ypaworld *yw);
// every menu frame, after the network messages were read (any screen): the session watched, the briefing opened or
// closed, the start, the way back after a mission
void Frame(NC_STACK_ypaworld *yw);

// a co-op session on this computer (lobby, briefing or mission)
bool IsHost();
bool IsGuest();

// the campaign's briefing screen shows a co-op mission's briefing
bool InBriefing();
bool GuestBriefing();                    // ... on the guest: its GO waits for the host
// the host opened (closed) briefing `id`, for lobby selection `selRev`; `serial` rises with each open and close
void BriefingFromHost(NC_STACK_ypaworld *yw, bool open, int id, uint32_t selRev, uint32_t serial);
void BriefingGo(NC_STACK_ypaworld *yw);  // GO in a co-op briefing (the briefing was freed): the host starts
void BriefingCancelled(NC_STACK_ypaworld *yw); // BACK in a co-op briefing (the briefing was freed)

// mission
// the host: a READY came from connection `conn` (its seat's ready and briefing acknowledgement; the name is for the log)
void NoteReady(NC_STACK_ypaworld *yw, uint64_t conn, const std::string &sender, int rdy, const uint8_t *rp);
// the host: a guest's CK_READY (src/coop_control.h): READY and briefing acknowledgement with their revisions
// and the campaign manifest the guest held when it said so (a positive one for any other manifest than the host's
// current one counts for nothing)
void NoteReadyRev(NC_STACK_ypaworld *yw, int seat, bool rdy, int briefId, int briefLevel, uint32_t selRev, uint32_t readyRev,
                  uint32_t manifestId);
// the host's start was cancelled before the mission began (no guest finished loading): the lobby says why
void StartCancelled(NC_STACK_ypaworld *yw, const std::string &reason);
bool AcceptsLevelChange();               // a mission change from the host is taken now (a guest: only in the lobby)
void MissionFrame(NC_STACK_ypaworld *yw); // every mission frame: the host's shared station destroyed = lost
void AfterProcess(NC_STACK_ypaworld *yw); // after each mission frame: that loss ends the mission (also from the menu)
bool KeepsRestartFile();                 // a co-op host's gate win leaves the player's own restart file alone
void ProfileLoaded(NC_STACK_ypaworld *yw, const std::string &userName); // a profile was loaded through the profile page
void MissionEnded(NC_STACK_ypaworld *yw); // the mission ends (before it is taken down): its outcome
void AfterTeardown(NC_STACK_ypaworld *yw); // the mission was taken down, the menus not open yet: the host's win saved
                                          // once (score included), else the campaign state put back
void AfterMission(NC_STACK_ypaworld *yw); // the menus are back after a co-op mission
void HostResumeBuilt(NC_STACK_ypaworld *yw); // a resume's saved game is built: GO's exclusions, before the roster goes on
void LoadFailed(NC_STACK_ypaworld *yw);  // the start could not build the mission here: the session ends, the page says so
void Shutdown(NC_STACK_ypaworld *yw);    // the game quits (any way): the session left and the campaign state put back
                                          // before the profile is saved
// the profile files may be written now (not while the live campaign state holds a co-op mission's rules, nor after a
// put-back failed)
bool ProfileWriteAllowed(const std::string &fileName);
bool KeepsCallsignFile();                // the callsign file is not written (a session's callsign is not the profile's)
bool KeepsTipOfDay();                    // a co-op session leaves the profile's tip of the day where it was
bool OwnsRestore();                      // a co-op mission ends: the page puts the campaign state back, not settings.tmp
// the digest of the campaign state this game plays co-op from (the copy taken for the session, again after a won mission;
// 0: none): a saved co-op game is resumed only from the very campaign state its mission was started from (src/coop_save.h)
uint32_t CampaignDigest();
bool HostCommitsWin();                   // the host's mission ends won: the page saves it (not the mission's teardown)
bool HostWonNow(NC_STACK_ypaworld *yw);  // ... (the definitions it won with are kept)
bool HostCountsScore();                  // the host's won mission's score is being added (once)
void DrawOverlay(NC_STACK_ypaworld *yw); // the guest's waiting line in its briefing
// the co-op part of the mission data check: the files the shared loader reads beside the level file (ok false: one
// of them cannot be read here)
uint32_t MissionDataSum(NC_STACK_ypaworld *yw, const std::string &levelFile, bool *ok);
// the shared campaign map (src/coop_map.h) works through the page, which stays the session's owner:
void HidePanel(NC_STACK_ypaworld *yw);   // the lobby page's panel away (the map's screen replaces it)
void ShowPanel(NC_STACK_ypaworld *yw);   // the lobby page again (the title screen is already up)
bool InLobbyStage();                     // the session is in its lobby (no briefing, mission or debriefing)
int LobbyMission();                      // the lobby's mission (the host: its choice; a guest: the host's)
bool MissionOffered(int region);         // the host: the mission list offers this region
bool MapChoose(NC_STACK_ypaworld *yw, int region); // the host chose a mission on the map (as in the mission list;
                                                   // false: refused, e.g. while a start is under way)
void MapStep(NC_STACK_ypaworld *yw, int dir);      // ... the previous / next one of the list (Left / Right)
void MapBriefing(NC_STACK_ypaworld *yw); // the host's SHOW BRIEFING from the map
void MapReady(NC_STACK_ypaworld *yw);    // a guest's READY from the map (refused while the map's mission is not the
                                         // checked lobby selection)
void MapBack(NC_STACK_ypaworld *yw);     // Back on the shared map (keyboard, button, controller)
void MapDifficulty(NC_STACK_ypaworld *yw, int dir, const char *how); // the host's difficulty on the shared map (Up / Down, the
                                                     // controller's X, a click on its line): as the lobby row
void MapScaling(NC_STACK_ypaworld *yw, const char *how);   // ... "More players, stronger enemy" (a click on its line)
// the host on the shared map: direct friendly fire changed as on the lobby's row (the controller's right shoulder
// button or a click on its line; no letter key: the map's chat line takes typing; src/coop_combat.h)
void MapFriendlyFire(NC_STACK_ypaworld *yw, const char *how);
// the host on the shared map: the Host Station's movement changed as on the lobby's row (Home / End, the controller's left
// shoulder button or a click on its line; src/station_flight_game.h)
void MapStation(NC_STACK_ypaworld *yw, const char *how);
void MapTurning(NC_STACK_ypaworld *yw, const char *how);   // the host: the station's turning, the other one
void MapCampaign(NC_STACK_ypaworld *yw); // the host's campaign key on the shared map (Tab, the controller's Y): the next
                                         // open campaign, for everybody (src/coop_manifest_net.h)
std::string CampaignLine();
// the game quits (Quit, the window closed) from a guest's co-op session, after Shutdown: the profile is not saved on
// the way out (its file, the start-up profile pointer and the callsign stay as they were)
bool SkipsQuitSave();
// the host: a seat acknowledged the current manifest: a READY of it held back for want of it counts now (the same selection)
void SeatHoldsNow(int seat);
// the host: a won co-op mission is about to write its won state (the beam into the gate): that campaign's profile
// folder is made first when it is not there yet (a new commander of another campaign than the start one)
void PrepareWinFolder(NC_STACK_ypaworld *yw);
// ... and whether that won state was written (a win whose won state is not on disk is not saved)
void NoteWonState(NC_STACK_ypaworld *yw, bool ok);              // "Campaign: <name>" for the shared map's panel ("" outside a session)
bool HostCancelStart(NC_STACK_ypaworld *yw); // the host's Back while a start waits (GO wait, briefing opening): it is
                                         // cancelled, the guests' briefings close and they are told (true: done)
bool BriefingDeferred();                 // a guest: a briefing open / close waits for the video to stop
int BriefingGuestsLeft();                // the host: the guests of the briefing shown still here
void AfterMovie(NC_STACK_ypaworld *yw);  // the briefing's video player has returned: what waited for it is done now
const std::string &MessageLine(bool *error); // the page's message line (empty: none)
void Note(const std::string &text, bool error); // a line on the page's message line
// a host's lobby option changed (src/coop_combat.h): every guest's READY is asked again (a new selection revision)
void HostReadyInvalidate(NC_STACK_ypaworld *yw);
// a guest took a changed lobby option of the host's: its own READY is taken back
void GuestOptionChanged(NC_STACK_ypaworld *yw);
#ifdef UA_TEST_HOOKS
void ShotAid(NC_STACK_ypaworld *yw);
#endif
}

#endif
