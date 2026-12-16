#include <new>
#include <functional>
#include "route_queue.h"
#include "squad_index.h"
#ifdef UA_VR_ENABLED
#include "gfxsettings.h"
#include "vr/vr.h"
#include "vr/vr_radio.h"
#endif
#include "display_fit.h"
#include "locale/format_sig.h"
#include "fps_meter.h"
#include <inttypes.h>
#include <algorithm>
#include <string.h>
#include <math.h>
#include <iterator>
#include <map>
#include "env.h"
#include "includes.h"
#include "yw_internal.h"
#include "yw.h"
#include "yw_net.h"

#include "font.h"

#include "yparobo.h"
#include "ypagun.h"
#include "windp.h"
#include "world/analyzer.h"
#include "input_aim.h"
#include "coop_chat.h"
#include "pad_page.h"
#include "winp.h"
#include "pad_remap.h"
#include "look_switch.h"
#include "newcomer.h"
#include "menu_pointer.h"
#include "fresh_press.h"
#include "pause_menu.h"
#include "gui_place.h"
#include "live_settings.h"
#include "gfxsettings.h"
#include "system/inivals.h"
#include "report_box.h"
#include "teammate_link.h"
#include "pad_script.h"
#include "text_wrap.h"
#include "skirmish.h"
#include "shared_play.h"
#include "coop_tactical.h"
#include "coop_ping.h"
#include "coop_targets.h"
#include "remote_orders.h"
#include "station_flight_game.h"
#include "coop_flow_net.h"
#include "join_run_net.h"
#include "coop_diag.h"
#include "coop_save_net.h"


extern uint32_t bact_id;



////////////////////////////////////////
GuiBase *dword_5BAFAC = NULL;
std::string dword_5BAF98;

////////////////////////////////////////

int dword_5BAF9C;




/////////////Asking//////////////////
GuiList lstvw2;

int dword_5BAFA0;
int dword_5BAFA4;
int dword_5BAFA8;



////////// exit menu/////////
GuiList exit_menu;

// the in-mission menu's rows 9-11 in a shared co-op mission (src/coop_flow_net.h), the same on the desktop and in VR:
// the pause for everyone, return to the lobby, restart; else the 1998 labels
static std::string CoopRowLabel(int id, const std::string &fallback)
{
    if ( !CoopFlowNet::InSharedMission() )
        return fallback;
    switch ( id )
    {
    case 9:  return Locale::Text::Advanced(CoopFlowNet::Held() ? Locale::ADV_FLOW_RESUME_ALL : Locale::ADV_FLOW_PAUSE_ALL);
    case 10: return Locale::Text::Advanced(Locale::ADV_FLOW_RETURN);
    case 11: return Locale::Text::Advanced(Locale::ADV_FLOW_RESTART);
    default: return fallback;
    }
}


int dword_5C8B78;
int dword_5C8B7C;
int dword_5C8B80;
int dword_5C8B84;
int dword_5C8B88;

#ifdef UA_VR_ENABLED
// menu: in a VR session the exit menu is the VR
// pause panel. The VR Menu button toggles it from anywhere (yw case 24); it
// pauses like the original. Two pages, laid out in the same window:
//   main:     Continue / Settings / Show-Hide Controls / Report a Bug / Save / Load / Restart / Exit Mission
// settings: the VR Settings rows + FPS COUNTER (cycle on click, applied
//             live, saved to the profile when the panel closes) / Back
// Button ids stay in the list's 8..15 range: on the main page 8..12 keep their
// original meaning (exit, save, load, restart, continue), 13 = Settings,
// 14 = Controls; on the settings page 8..14 are the rows, 15 = Back.
// VR off: none of this runs (create_exit_menu and the handlers check VR::Active()).
std::string VRControlLabel(int id); // yw.cpp (Settings row captions, ids 1179..1185; + 1176, 1178, 1187)
void sub_451714(TileMap *, CmdStream *cur, const std::string &txt, int a2, uint8_t a4);
void ypaworld_func64__sub7__sub2__sub8(NC_STACK_ypaworld *yw); // open the exit menu
void ypaworld_func64__sub7__sub2__sub9(NC_STACK_ypaworld *yw); // close it
static int s_vrPausePage = 0;       // 0 main, 1 settings, 2 controls
static int s_vrPauseRows = 0;       // rows the window is laid out for (0 = not yet)
static bool s_vrPauseCard = false;  // CONTROLS toggle: card beside the panel
static bool s_vrPauseDirty = false; // a setting changed: save the profile on close
static bool s_vrPauseResDirty = false; // RESTORE DEFAULTS reset the stored resolution
static const int kVRPauseMain[8] = {12, 13, 14, 15, 9, 10, 11, 8}; // 15 = Report a Bug
// a shared co-op host: 16 = the switch "Friends may join a running mission" (src/join_run_net.h)
static const int kVRPauseMainJoin[9] = {12, 13, 14, 15, 16, 9, 10, 11, 8};
// a shared co-op mission: 17 = "Export co-op diagnostics" (src/coop_diag.h), every player; the host also has 16
static const int kVRPauseMainCoop[9] = {12, 13, 14, 15, 17, 9, 10, 11, 8};
static const int kVRPauseMainJoinCoop[10] = {12, 13, 14, 15, 16, 17, 9, 10, 11, 8};
// ... and the host of a shared mission in play: 18 = "Save the game" (src/coop_save_net.h)
static const int kVRPauseMainJoinCoopSave[11] = {12, 13, 14, 15, 16, 17, 18, 9, 10, 11, 8};
static bool s_vrJoinRow = false;    // the main page shows row 16
static bool s_vrCoopRow = false;    // the main page shows row 17
static bool s_vrSaveRow = false;    // the main page shows row 18 (with 16 and 17)
static std::string s_vrBugRef;      // the last report's reference, shown on its row

// the Settings page grouped into
// COMFORT / VIEW / CONTROLS with header rows, the new comfort rows (tunnel vision
// levels, station turn + snap angle), cockpit on/off, the first-entry controls card
// and RESTORE DEFAULTS. Row r has button id 8 + r (headers get no button box).
// a "Mode" group with VR MODE on top, and the CONTROLS
// group (grips, board, card + the Command Deck extras) moved to a second page ("CONTROLS >")
// because 21 rows no longer fit the 720 px panel. Page 1 = settings, page 2 = controls.
enum VRSetRow
{
    VRS_HDR_MODE = 0, VRS_MODE,
    VRS_HDR_COMFORT, VRS_VIGNETTE, VRS_TURN,
    VRS_HDR_VIEW, VRS_FRAME, VRS_COCKPIT, VRS_XHAIR, VRS_HZ, VRS_FPS,
    VRS_HDR_CONTROLS, VRS_GRIPS, VRS_BOARD, VRS_CARD,
    VRS_FIELDORD, VRS_WRISTSQ, VRS_SQWHEEL, VRS_MAPSIZE, VRS_DIRRADIO,
    VRS_QUICKST, VRS_PANELS, VRS_PANELRESET, //
    VRS_MORE, VRS_RESTORE, VRS_BACK, VRS_BACK2,
    VRS_LOOK, // New Look app: LOOK: NEW LOOK / ORIGINAL (graphics preset VR / VR CLASSIC)
    VRS_HDR_PRIVACY, VRS_STATS, // SEND ANONYMOUS USAGE STATS: ON / OFF (docs/usage-stats.md)
    VRS_COUNT
};
static const int kVRPage1[] = {
    VRS_HDR_MODE, VRS_MODE,
#ifdef UA_VR_NEWLOOK
    VRS_LOOK,
#endif
    VRS_HDR_COMFORT, VRS_VIGNETTE, VRS_TURN,
    VRS_HDR_VIEW, VRS_FRAME, VRS_COCKPIT, VRS_XHAIR, VRS_HZ, VRS_FPS,
    VRS_MORE, VRS_RESTORE, VRS_BACK };
static const int kVRPage2[] = {
    VRS_HDR_CONTROLS, VRS_GRIPS, VRS_BOARD, VRS_CARD,
    VRS_FIELDORD, VRS_WRISTSQ, VRS_SQWHEEL, VRS_MAPSIZE, VRS_DIRRADIO,
    VRS_QUICKST, VRS_PANELS, VRS_PANELRESET, VRS_HDR_PRIVACY, VRS_STATS, VRS_BACK2 };
// ids 8 .. 22 (bits fit an int): page 1 with LOOK and page 2 with PRIVACY both have 15 rows
static const int kVRPauseMaxRows = 15;

static int VRPageRows(int page)
{
    if ( page == 0 && s_vrCoopRow )
        return s_vrJoinRow ? (s_vrSaveRow ? (int)(sizeof(kVRPauseMainJoinCoopSave) / sizeof(int)) : (int)(sizeof(kVRPauseMainJoinCoop) / sizeof(int)))
                           : (int)(sizeof(kVRPauseMainCoop) / sizeof(int));
    return page == 2 ? (int)(sizeof(kVRPage2) / sizeof(int)) : page == 1 ? (int)(sizeof(kVRPage1) / sizeof(int))
                     : s_vrJoinRow ? (int)(sizeof(kVRPauseMainJoin) / sizeof(int)) : (int)(sizeof(kVRPauseMain) / sizeof(int));
}

// the VRSetRow shown at position `pos` of settings page `page` (1 or 2)
static int VRPageRow(int page, int pos)
{
    return page == 2 ? kVRPage2[pos] : kVRPage1[pos];
}

static bool VRPauseHeaderRow(int row)
{
    return row == VRS_HDR_MODE || row == VRS_HDR_COMFORT || row == VRS_HDR_VIEW || row == VRS_HDR_CONTROLS ||
           row == VRS_HDR_PRIVACY;
}

static bool VRPause()
{
    return VR::Active();
}

static int VRPauseRowId(int row)
{
    if ( !s_vrPausePage && s_vrCoopRow )
        return s_vrJoinRow ? (s_vrSaveRow ? kVRPauseMainJoinCoopSave[row] : kVRPauseMainJoinCoop[row]) : kVRPauseMainCoop[row];
    return s_vrPausePage ? 8 + row : s_vrJoinRow ? kVRPauseMainJoin[row] : kVRPauseMain[row];
}

static void VRPauseLayout(NC_STACK_ypaworld *yw)
{
    if ( !s_vrPausePage )
    {
        s_vrJoinRow = yw->_isNetGame && JoinRunNet::MenuRowShown(yw);
        s_vrCoopRow = yw->_isNetGame && CoopDiag::MenuRowShown();
        s_vrSaveRow = s_vrJoinRow && s_vrCoopRow && CoopSaveNet::MenuRowShown(yw);
    }
    const int rows = VRPageRows(s_vrPausePage);
    if ( rows == s_vrPauseRows )
        return;
    exit_menu.numEntries = exit_menu.shownEntries = rows;
    exit_menu.minShownEntries = exit_menu.maxShownEntries = rows;
    if ( exit_menu.buttons.size() < (size_t)(8 + kVRPauseMaxRows) )
        exit_menu.buttons.resize(8 + kVRPauseMaxRows);
    for (int i = 8; i < 8 + kVRPauseMaxRows; i++)
        exit_menu.buttons[i] = ButtonBox();
    const int v5 = yw->_fontH + exit_menu.upperVborder + dword_5C8B84;
    for (int r = 0; r < rows; r++)
        if ( !(s_vrPausePage && VRPauseHeaderRow(VRPageRow(s_vrPausePage, r))) )
            exit_menu.buttons[VRPauseRowId(r)] = ButtonBox(dword_5C8B80, r * dword_5C8B7C + v5, dword_5C8B88, yw->_fontH);
    exit_menu.SetRect(yw, -2, -2);
    s_vrPauseRows = rows;
}

static void VRPauseSetPage(NC_STACK_ypaworld *yw, int page)
{
    if ( s_vrPausePage == page )
        return;
    s_vrPausePage = page;
    VRPauseLayout(yw);
    fprintf(stderr, "UAVR pause: page %s\n", page == 2 ? "controls" : page ? "settings" : "main");
}

// Panel closed (Continue, Menu, close box, Exit/Load/Restart): back to the
// main page next time, and save changed settings into the profile.
static void VRPauseClosed(NC_STACK_ypaworld *yw)
{
    if ( s_vrPausePage )
        VRPauseSetPage(yw, 0);
    if ( s_vrPauseDirty && yw->_GameShell )
    {
        // only the VR lines; SDF_ALL would also write live mission state.
        // plus the resolution lines after RESTORE DEFAULTS.
        const bool ok = yw_VRPatchProfile(yw->_GameShell->UserName, s_vrPauseResDirty ? yw : NULL);
        fprintf(stderr, "UAVR pause: settings saved to profile %s (%s)\n", yw->_GameShell->UserName.c_str(), ok ? "ok" : "FAILED");
    }
    s_vrPauseDirty = false;
    s_vrPauseResDirty = false;
}

static std::string VRSettingsRowLabel(int row)
{
    switch ( row )
    {
    case VRS_HDR_MODE:     return "- MODE -";
    case VRS_MODE:         return VRControlLabel(1190);
#ifdef UA_VR_NEWLOOK
    case VRS_LOOK:
    {
        // the choice applies at the next level load (models / textures / skies are loaded with the level)
        const bool nl = GfxSettings::GetPreset() != GfxSettings::PRESET_VRCLASSIC;
        const bool pending = GfxSettings::AppliedPreset() != GfxSettings::PRESET_NONE &&
                             GfxSettings::AppliedPreset() != GfxSettings::GetPreset();
        return std::string(nl ? "LOOK: NEW LOOK" : "LOOK: ORIGINAL") + (pending ? " (NEXT LEVEL)" : "");
    }
#endif
    case VRS_HDR_COMFORT:  return "- COMFORT -";
    case VRS_VIGNETTE:     return VRControlLabel(1176);
    case VRS_TURN:         return VRControlLabel(1182);
    case VRS_HDR_VIEW:     return "- VIEW -";
    case VRS_FRAME:        return VRControlLabel(1183);
    case VRS_COCKPIT:      return VRControlLabel(1178);
    case VRS_XHAIR:        return VRControlLabel(1180);
    case VRS_HZ:           return VRControlLabel(1184);
    case VRS_FPS:          return VRControlLabel(1185);
    case VRS_HDR_CONTROLS: return "- CONTROLS -";
    case VRS_GRIPS:        return VRControlLabel(1179);
    case VRS_BOARD:        return VRControlLabel(1181);
    case VRS_CARD:         return VRControlLabel(1187);
    case VRS_FIELDORD:     return VRControlLabel(1191);
    case VRS_WRISTSQ:      return VRControlLabel(1192);
    case VRS_SQWHEEL:      return VRControlLabel(1193);
    case VRS_MAPSIZE:      return VRControlLabel(1194);
    case VRS_DIRRADIO:     return VRControlLabel(1196);
    case VRS_QUICKST:      return VRControlLabel(1197);
    case VRS_PANELS:       return VRControlLabel(1198);
    case VRS_PANELRESET:   return VRControlLabel(1199);
    case VRS_MORE:         return "CONTROLS, PRIVACY >";
    case VRS_HDR_PRIVACY:  return "- PRIVACY -";
    case VRS_STATS:        return yw_UsageStatsCaption();
    case VRS_RESTORE:      return "RESTORE DEFAULTS";
    case VRS_BACK:         return "Back";
    case VRS_BACK2:        return "< Back";
    default:               return " ";
    }
}

static std::string VRPauseLabel(int id)
{
    if ( s_vrPausePage )
        return VRSettingsRowLabel(VRPageRow(s_vrPausePage, id - 8));
    switch ( id )
    {
    case 8:  return Locale::Text::Common(Locale::CMN_EXITMISN);
    case 9:  return CoopRowLabel(9, Locale::Text::Common(Locale::CMN_SAVE));
    case 10: return CoopRowLabel(10, Locale::Text::Common(Locale::CMN_LOAD));
    case 11: return CoopRowLabel(11, Locale::Text::Common(Locale::CMN_RESTART));
    case 12: return Locale::Text::Common(Locale::CMN_CONTINUE);
    case 13: return "Settings";
    case 14: return s_vrPauseCard ? "Hide Controls" : "Show Controls";
    // the site's feedback form opens in the headset's browser; the reference stays on the row (type it in by
    // hand at uareforged.pages.dev/contribute if the browser didn't come up)
    case 15: return s_vrBugRef.empty() ? "Report a Bug" : "Report a Bug (ref " + s_vrBugRef + ")";
    case 16: return s_vrJoinRow ? JoinRunNet::MenuRowLabel() : " ";
    case 17: return s_vrCoopRow ? CoopDiag::MenuRowLabel() : " ";
    case 18: return s_vrSaveRow ? CoopSaveNet::MenuRowLabel() : " ";
    default: return " ";
    }
}

// Settings page click (button up): cycle the row, applied live.
static void VRPauseSettingClick(NC_STACK_ypaworld *yw, int id)
{
    const int row = VRPageRow(s_vrPausePage, id - 8);
    switch ( row )
    {
    case VRS_MODE:     VR::SetCommandDeck(!VR::CommandDeck()); break;
#ifdef UA_VR_NEWLOOK
    case VRS_LOOK: // New Look (preset VR) <-> Original (preset VR CLASSIC = the original VR look); saved in SAVE/gfx.txt
        GfxSettings::SetPreset(GfxSettings::GetPreset() == GfxSettings::PRESET_VRCLASSIC ? GfxSettings::PRESET_VR
                                                                                         : GfxSettings::PRESET_VRCLASSIC);
        GfxSettings::Save();
        fprintf(stderr, "UAVR settings: LOOK %s (applies at the next level load)\n", GfxSettings::PresetKey(GfxSettings::GetPreset()));
        break;
#endif
    case VRS_FIELDORD: VR::SetFieldOrders(!VR::FieldOrders()); break;
    case VRS_WRISTSQ:  VR::SetWristSquads(!VR::WristSquads()); break;
    case VRS_SQWHEEL:  VR::SetSquadWheel(!VR::SquadWheel()); break;
    case VRS_MAPSIZE:  VR::SetMapWall(!VR::MapWall()); break;
    case VRS_DIRRADIO: VR::SetDirectionalRadio(!VR::DirectionalRadio()); break;
    case VRS_QUICKST:  VR::SetQuickStation(!VR::QuickStation()); break; //
    case VRS_PANELS:   VR::SetPanelsFree(!VR::PanelsFree()); break;     //
    case VRS_PANELRESET: VR::ResetPanels(); break;                      //
    case VRS_MORE:     VRPauseSetPage(yw, 2); return;
    case VRS_STATS: // applied at once; kept in usage-stats.txt, not in the profile
        yw_UsageStatsToggle();
        fprintf(stderr, "UAVR pause: %s\n", yw_UsageStatsCaption().c_str());
        return;
    case VRS_BACK2:    VRPauseSetPage(yw, 1); return;
    case VRS_VIGNETTE: VR::CycleComfortVignette(); break;
    case VRS_TURN:     VR::CycleStationTurn(); break;
    case VRS_FRAME:    VR::SetCockpitFrame((VR::CockpitFrameSetting() + 1) % VR::FRAME_COUNT); break; // 3-way
    case VRS_COCKPIT:  VR::SetCockpitShellsOn(!VR::CockpitShellsOn()); break;
    case VRS_XHAIR:    VR::SetCrosshairColour((VR::CrosshairColour() + 1) % VR::XHAIR_COUNT); break;
    case VRS_HZ:       VR::SetDisplayRateSetting(VR::NextDisplayRateSetting(VR::DisplayRateSetting())); break;
    case VRS_FPS:      VR::SetFpsCounterOn(!VR::FpsCounterOn()); break;
    case VRS_GRIPS:    VR::SetGroundGripMode((VR::GroundGripMode() + 1) % VR::GRIP_COUNT); break;
    case VRS_BOARD:    VR::SetMapBoardOn(!VR::MapBoardOn()); break;
    case VRS_CARD:     VR::SetControlsCardAuto(!VR::ControlsCardAuto()); break;
    case VRS_RESTORE:
        // VR rows + the stored game resolution (VR plays at the default anyway)
        yw_VRRestoreDefaults();
        yw_VRResetResolution(yw);
        s_vrPauseResDirty = true;
        break;
    case VRS_BACK:     VRPauseSetPage(yw, 0); return;
    default: return; // header rows
    }
    s_vrPauseDirty = true;
    fprintf(stderr, "UAVR pause: %s\n", VRSettingsRowLabel(row).c_str());
}

#endif

void sub_451714(TileMap *, CmdStream *cur, const std::string &txt, int a2, uint8_t a4);

// a header row on the VR Settings page, a hint row on the desktop controller page - the same three-line
// geometry as a button row (sub_4DA8DC), the text centred on the window background without a button bar.
static void VRPauseHeaderLine(NC_STACK_ypaworld *yw, CmdStream *cur, const std::string &txt)
{
    for (int part = 0; part < 3; part++)
    {
        if ( part != 1 )
            FontUA::set_yheight(cur, dword_5C8B84);
        FontUA::store_u8(cur, 123);
        FontUA::store_u8(cur, 32);
        FontUA::store_u8(cur, 32);
        if ( part == 1 )
        {
            FontUA::set_txtColor(cur, yw->_iniColors[60].r, yw->_iniColors[60].g, yw->_iniColors[60].b);
            sub_451714(yw->_guiTiles[0], cur, txt, dword_5C8B88, 32);
            FontUA::set_txtColor(cur, yw->_iniColors[68].r, yw->_iniColors[68].g, yw->_iniColors[68].b);
        }
        else
        {
            FontUA::op17(cur, dword_5C8B80 + dword_5C8B88);
            FontUA::store_u8(cur, 32);
        }
        FontUA::store_u8(cur, 32);
        FontUA::store_u8(cur, 32);
        FontUA::store_u8(cur, 125);
        FontUA::next_line(cur);
    }
}

// Desktop in-mission menu (VR off; the VR pause panel above replaces it in a headset).
//   main:       the 1998 rows (ids 8..12: exit, save, load, restart, continue) + 13 CONTROLLER SETTINGS
//               + 14 LOOK: 1998 / REFORGED [F10], 15 COMPARE SCREENSHOT [SHIFT+F10], 16 LOOK HINT: ON/OFF,
//               17 KEEP THIS LOOK (the look switched to becomes the player's LOOK; offers RESTART NOW when the
//               interface must follow) (src/look_switch.h; 14 and 15 close the menu and act at once, off where
//               the look can't switch; 17 off unless the look on screen is not the player's own)
//               + 19 SETTINGS (desktop flat builds: the live settings page below, src/live_settings.h)
//   controller: the Input page's controller settings (ids 8..15, with CONTROLLER BUTTONS =
//               the button page, src/pad_page.h), applied live; when the
//               menu closes they are written into the profile's controller lines only
//               (yw_PatchInputProfile; a full save would also write the live mission).
// In single player the open menu holds the mission (yw_MenuHoldsMission).
void ypaworld_func64__sub7__sub2__sub8(NC_STACK_ypaworld *yw); // open the exit menu
void ypaworld_func64__sub7__sub2__sub9(NC_STACK_ypaworld *yw); // close it
void ypaworld_func64__sub7__sub6__sub3(NC_STACK_ypaworld *yw, int a2, int a4); // its rows' drawing
static int s_dskPage = 0;       // 0 main, 1 controller settings, 2 won mission: replay / stay, 3 settings (live_settings.h)
static int s_dskRows = 0;       // rows the window is laid out for (0 = not yet)
static std::vector<int> s_dskOrder; // the laid-out rows' ids, top to bottom (src/pause_menu.h)
static int s_dskOrderPage = -1;     // the page s_dskOrder belongs to
static uint32_t s_dskOff = 0;       // main page: rows that are off (bit id - 8), left out
static bool s_dskDirty = false; // a setting changed: patch the profile on close
// CONTROLLER: 1998 / MODERN / CUSTOM, the aircraft nose and the tank right stick are the controller
// choices of src/pad_remap.h (also on the CONTROLLER BUTTONS page); the hint rows under BACK are text
// only (the Tank stick layout row, and the aircraft nose while it is on the right stick), as many as
// the wrapped hints need.
enum DskRow { DSK_PRESET, DSK_LAYOUT, DSK_NOSE, DSK_SIDE, DSK_INVTANK, DSK_INVAIR, DSK_JOY, DSK_FF, DSK_HUM, DSK_INVPADX,
              DSK_INVMOUSEY, DSK_INVMOUSEX, DSK_BUTTONS, DSK_BACK, DSK_HINT, DSK_COUNT = DSK_HINT + 4 };
#ifdef __ANDROID__
static const int kDskMainRows = 6; // flat Android: no look switch rows (desktop feature)
#else
static const int kDskMainRows = 11 + UA_LIVE_SETTINGS; // + 18 Send Feedback (src/report_box.h), 19 Settings
#endif
// + REPLAY FROM START (id 8 + kDskMainRows) in a mission started from its won state
static const int kDskMaxRows = DSK_COUNT > kDskMainRows + 1 ? (int)DSK_COUNT : kDskMainRows + 1;
static const int kDskReplayId = 8 + kDskMainRows;
// page 2, the question after landing in a won mission (save_safety.h): a title row, a note and
// the two choices; keyboard (Up/Down, Enter; Esc = stay), controller (D-pad/stick, A;
// B/Start = stay) and mouse
enum WonRow { WON_TITLE, WON_NOTE, WON_REPLAY, WON_STAY, WON_COUNT };
static int s_wonFocus = WON_STAY;
static bool s_wonChosen = false;   // a choice was made on page 2 (closing without one = stay)
// keys / controller / dev aid choices wait here until the point of the frame where the
// 1998 confirm box applies its result (the level state set earlier would be reset)
static int s_wonPending = -1;      // WonRow, or WON_COUNT = the confirmed menu row
static const char *s_wonHow = "";
// page 2 also asks at the end of Training 1 / 2 (Reforged look; Newcomer::LessonGoalMet): a title ("Training 1
// complete."), what comes next, then TRAINING n+1 / CAMPAIGN MAP / STAY AND PRACTISE. Keys and controller as the won
// question (Up / Down, Enter / A; Esc, B / Start = stay); the mouse by the shared pointer rule (src/menu_pointer.h).
// The 1998 look never sees it.
enum TrainRow { TR_TITLE, TR_NOTE, TR_NEXT, TR_MAP, TR_STAY, TR_COUNT };
static bool s_trainQ = false;      // page 2 is the training question (not the won-mission one)
static bool s_trainAskNow = false; // ... to be opened at the next playing frame
static int s_trainLesson = 0;      // 1 / 2
static int s_trainNext = 0;        // the level TRAINING n+1 opens (0: none is open)
static int s_trainPlanned = 0;     // the level that should come next (when not open: named in the note)
static int s_trainPending = -1;    // a TrainRow chosen by keys / controller / dev aid, applied where the won one is
static MenuPointer::State s_trainPtr;
static uint32_t s_trainFrame = 0;   // frames the training question has been up
static FreshPress s_trainFresh;     // only a fresh press after it opened answers it (src/fresh_press.h)
static const int kConfirmReplay = 30; // confirm-box action of the REPLAY FROM START row
static const int kConfirmRestart = 31; // confirm-box action of KEEP THIS LOOK's RESTART NOW TO FINISH?
static const int kConfirmCoopSave = 32; // confirm-box action of the co-op host's SAVE THE GAME (src/coop_save_net.h)

static int DskMainRows(NC_STACK_ypaworld *yw)
{
    return kDskMainRows + ((yw->_offerReplayChoice && !yw->_isNetGame) ? 1 : 0);
}

static bool DesktopMenu()
{
#ifdef UA_VR_ENABLED
    return !VR::Active();
#else
    return true;
#endif
}

// The hint rows the controller page has room for: up to DSK_COUNT - DSK_HINT, fewer when the interface is too short
// for the whole page between its top and bottom bars (480 rows: the page would cover both bars, src/gui_place.h).
static int DskHintRoom(NC_STACK_ypaworld *yw)
{
    const int fit = GuiPlace::RowsThatFit(yw->_screenSize.y, yw->_upScreenBorder, yw->_downScreenBorder,
                                          yw->_fontH + exit_menu.upperVborder + exit_menu.lowerVborder, exit_menu.entryHeight);
    return std::max(0, std::min((int)(DSK_COUNT - DSK_HINT), fit - (int)DSK_HINT));
}

// The controller page's hint rows: the Tank stick layout hint, and the aircraft nose one while the nose
// is on the right stick, wrapped to the rows' width (at most DskHintRoom rows in all).
static std::vector<std::string> DskHintLines(NC_STACK_ypaworld *yw)
{
    static std::string key;
    static std::vector<std::string> lines;
    std::vector<std::string> texts;
    texts.push_back(Locale::Text::Advanced(Locale::ADV_PAD_TANKHINT));
    if ( PadRemap::ActiveSticks().nose == PadRemap::NOSE_RIGHT )
        texts.push_back(Locale::Text::Advanced(Locale::ADV_PAD_NOSEHINT));
    const int room = dword_5C8B88 - 2 * yw->_fontBorderW;
    const int maxRows = DskHintRoom(yw);
    std::string k = std::to_string(room) + "/" + std::to_string(maxRows);
    for (const std::string &t : texts)
        k += "|" + t;
    if ( k == key )
        return lines;
    key = k;
    lines.clear();
    TileMap *font = yw->_guiTiles[0];
    auto measure = [font](const std::string &t) {
        const int w = GFX::Engine.TextWidth(t);
        return (w >= 0 || !font) ? w : font->GetWidth(t);
    };
    if ( maxRows < DSK_COUNT - DSK_HINT )
    {
        // a short page: only hints that fit whole (no cut-off text), the later one first (it is about the choice
        // that made the page longer: the aircraft nose on the right stick), shown in their order
        std::vector<std::vector<std::string>> kept(texts.size());
        int used = 0;
        for (size_t i = texts.size(); i-- > 0;)
        {
            std::vector<std::string> all = TextWrap::WrapLines(texts[i], measure, room, DSK_COUNT - DSK_HINT);
            if ( used + (int)all.size() <= maxRows )
            {
                used += (int)all.size();
                kept[i].swap(all);
            }
        }
        for (const std::vector<std::string> &h : kept)
            lines.insert(lines.end(), h.begin(), h.end());
        return lines;
    }
    for (size_t i = 0; i < texts.size(); i++)
    {
        const int left = maxRows - (int)lines.size() - (int)(texts.size() - 1 - i); // keep a row for each later hint
        if ( left <= 0 )
            break;
        for (const std::string &l : TextWrap::WrapLines(texts[i], measure, room, left))
            if ( (int)lines.size() < maxRows )
                lines.push_back(l);
    }
    return lines;
}

// The rows of the current page, top to bottom: the controller and won-mission pages as they
// were; the main page ("Paused") in PauseMenu's order, rows that are off left out (Quest: 1998 order).
static std::vector<int> DskPageIds(NC_STACK_ypaworld *yw)
{
    std::vector<int> ids;
    if ( s_dskPage == 1 || s_dskPage == 2 || s_dskPage == LiveSettings::PAGE_LIVE )
    {
        const int rows = s_dskPage == 1 ? (int)DSK_HINT + (int)DskHintLines(yw).size()
                       : s_dskPage == 2 ? (s_trainQ ? (int)TR_COUNT : (int)WON_COUNT) : (int)LiveSettings::BuildRows().size();
        for (int r = 0; r < rows; r++)
            ids.push_back(8 + r);
        return ids;
    }
#ifdef __ANDROID__
    const bool classic = true;
#else
    const bool classic = false;
#endif
    return PauseMenu::Order(s_dskOff, kDskMainRows, DskMainRows(yw) > kDskMainRows, kDskReplayId, classic);
}

static bool DskShown(int id)
{
    return std::find(s_dskOrder.begin(), s_dskOrder.end(), id) != s_dskOrder.end();
}

static void DskLayout(NC_STACK_ypaworld *yw)
{
    const std::vector<int> ids = DskPageIds(yw);
    if ( s_dskRows && s_dskOrderPage == s_dskPage && ids == s_dskOrder )
        return;
    const int rows = (int)ids.size();
    exit_menu.numEntries = exit_menu.shownEntries = rows;
    exit_menu.minShownEntries = exit_menu.maxShownEntries = rows;
    if ( exit_menu.buttons.size() < (size_t)(8 + kDskMaxRows) )
        exit_menu.buttons.resize(8 + kDskMaxRows);
    for (int i = 8; i < 8 + kDskMaxRows; i++)
        exit_menu.buttons[i] = ButtonBox();
    const int v5 = yw->_fontH + exit_menu.upperVborder + dword_5C8B84;
    for (int r = 0; r < rows; r++)
        if ( s_dskPage != 1 || ids[r] < 8 + DSK_HINT ) // the controller page's hint rows are text only
            exit_menu.buttons[ids[r]] = ButtonBox(dword_5C8B80, r * dword_5C8B7C + v5, dword_5C8B88, yw->_fontH);
    exit_menu.SetRect(yw, -2, -2);
    s_dskRows = rows;
    s_dskOrder = ids;
    s_dskOrderPage = s_dskPage;
    // the drawing follows the new layout at once (the title, and the rows while the menu is open): the menu can be
    // drawn before its next input step formats it (Esc on the Settings page goes back after that step), and the old
    // drawing can lie partly off the screen
    exit_menu.Formate(yw);
    if ( exit_menu.IsOpen() )
        ypaworld_func64__sub7__sub6__sub3(yw, 0, (int)(s_dskOff << 8));
}

// The rows that are off (bit 0x100 << (id - 8)), as the menu's input step works them out each frame.
static int DskOffBits(NC_STACK_ypaworld *yw)
{
    int a4 = 0;

    if ( !yw->_hasSGMSave )
        a4 = 1024;

    if ( !yw->_hasRSTSave )
        a4 |= 0x800;

    if ( yw->_userUnit->_status == BACT_STATUS_DEAD )
        a4 |= 0x200;

    // a practice replay cannot be saved: its progress is never kept (save_safety.h)
    if ( yw->_practiceReplay )
        a4 |= 0x200;

    if ( yw->_isNetGame )
        a4 |= 0xE00;

    // a shared co-op mission: the pause row for every player, return and restart for the host (src/coop_flow_net.h)
    if ( yw->_isNetGame && CoopFlowNet::PauseAvailable(yw) )
    {
        a4 &= ~0xE00;
        if ( !CoopFlowNet::HostMayTransition(yw) )
            a4 |= 0xC00;
    }

    // a skirmish (skirmish.h) is never saved: Save, Load and Restart are left out, as in a network game; the look switch
    // is off in a skirmish, so its tip row goes too (the switch and compare rows below follow LookSwitch::Available)
    if ( Skirmish::Active() )
        a4 |= 0xE00 | (0x100 << (PauseMenu::ID_TIP - 8));

    // look switch rows (main page 14, 15): off where the look can't switch (multiplayer, no Reforge pack)
    if ( DesktopMenu() && !s_dskPage && (!LookSwitch::Available(yw) || yw->_userUnit->_status == BACT_STATUS_DEAD) )
        a4 |= (0x100 << 6) | (0x100 << 7);
#ifndef __ANDROID__
    // KEEP THIS LOOK (main page 17): only while the look on screen is not the player's own
    if ( DesktopMenu() && !s_dskPage && !LookSwitch::KeepAvailable(yw) )
        a4 |= 0x100 << 9;
#endif
    // a shared co-op host: row 15 (the compare screenshot, off in a network game) is the switch "Friends may join a
    // running mission" (src/join_run_net.h)
    if ( DesktopMenu() && !s_dskPage && yw->_isNetGame && JoinRunNet::MenuRowShown(yw) )
        a4 &= ~(0x100 << 7);
    // a shared co-op mission: row 14 (the look switch, off in a network game) is "Export co-op diagnostics" for every
    // player (src/coop_diag.h)
    if ( DesktopMenu() && !s_dskPage && yw->_isNetGame && CoopDiag::MenuRowShown() )
        a4 &= ~(0x100 << 6);
    // ... and row 17 (keep this look, off in a network game) is the host's "Save the game" (src/coop_save_net.h)
    if ( DesktopMenu() && !s_dskPage && yw->_isNetGame && CoopSaveNet::MenuRowShown(yw) )
        a4 &= ~(0x100 << 9);
    return a4;
}

// Is there a game to load / a restart point for this level (Load and Restart rows), read when the mission pauses.
static void DskReadSaves(NC_STACK_ypaworld *yw)
{
    if ( yw->_GameShell )
    {
        yw->_hasSGMSave = UserData::IsHasSGM(yw->_GameShell->UserName, 0);

        if ( UserData::IsHasRestartForLevel(yw->_GameShell->UserName, yw->_levelInfo.LevelID) )
            yw->_hasRSTSave = true;
        else
            yw->_hasRSTSave = false;
    }
}

// The menu has just opened (Esc, the menu button, a notice, a dev aid): its page laid out and drawn now for the rows'
// current state, as its input step does every frame; the frame it opens on is drawn before that step runs.
static void DskOpened(NC_STACK_ypaworld *yw)
{
    DskReadSaves(yw);
    if ( !s_dskPage )
        s_dskOff = (uint32_t)(DskOffBits(yw) >> 8);
    DskLayout(yw);
    exit_menu.Formate(yw);
    ypaworld_func64__sub7__sub6__sub3(yw, 0, (int)(s_dskOff << 8));
}

static void DskSetPage(NC_STACK_ypaworld *yw, int page)
{
    if ( s_dskPage == page )
        return;
    s_dskPage = page;
    DskLayout(yw);
    if ( page == LiveSettings::PAGE_LIVE )
        NC_STACK_winp::TakePadPresses();   // only presses made on the page count (B = Back)
}

// menu closed (Continue, Esc, close box, Exit/Save/Load/Restart): main page next time,
// changed settings into the profile
static void DskClosed(NC_STACK_ypaworld *yw)
{
    if ( s_dskPage == 2 && !s_wonChosen )
    {
        printf(s_trainQ ? "UA: training %d complete: stay and practise (menu closed)\n" : "UA: won mission: stay on the finished map (menu closed)\n",
               s_trainLesson);
        fflush(stdout);
    }
    s_wonChosen = false;
    s_trainQ = false;
    PadPage::Close(yw); // saves its own changes
    DskSetPage(yw, 0);
    if ( s_dskDirty && yw->_GameShell && !yw->_GameShell->UserName.empty() )
    {
        const bool ok = yw_PatchInputProfile(yw->_GameShell->UserName, yw);
        ypa_log_out("controller settings saved to profile %s: %s\n", yw->_GameShell->UserName.c_str(), ok ? "ok" : "FAILED (the next profile save writes them)");
    }
    s_dskDirty = false;
}

static std::string DskOnOff(const std::string &caption, bool on)
{
    return caption + (on ? ": ON" : ": OFF");
}

// The newer rows: state word and "caption: state" order from the locale (ADV_STATE_FMT,
// first %s = caption, second = state), filled by plain substitution (no printf of text).
static std::string DskState(const std::string &caption, bool on)
{
    std::string f = Locale::Text::Advanced(Locale::ADV_STATE_FMT);
    const std::string st = Locale::Text::Advanced(on ? Locale::ADV_STATE_ON : Locale::ADV_STATE_OFF);
    size_t a = f.find("%s");
    if ( a == std::string::npos )
        return caption + ": " + st;
    f.replace(a, 2, caption);
    size_t b = f.find("%s", a + caption.size());
    if ( b == std::string::npos )
        return f + " " + st;
    f.replace(b, 2, st);
    return f;
}

// The Settings page (src/live_settings.h): row id 8 + its place in LiveSettings::BuildRows().
static int DskLiveRow(int id)
{
    const std::vector<int> rows = LiveSettings::BuildRows();
    const int i = id - 8;
    return (i >= 0 && i < (int)rows.size()) ? rows[i] : -1;
}

static std::string DskLiveLabel(int id)
{
    using namespace LiveSettings;
    switch ( DskLiveRow(id) )
    {
#if UA_BACKGROUND_ROW
    case ROW_BACKGROUND:
    {
        static const Locale::ADV vals[] = {Locale::ADV_BACKGROUND_KEEP, Locale::ADV_BACKGROUND_MUTE, Locale::ADV_BACKGROUND_PAUSE};
        return Caption(Locale::Text::Advanced(Locale::ADV_BACKGROUND),
                       Locale::Text::Advanced(vals[BackgroundMode::Normalize(System::BackgroundSetting())]));
    }
#endif
#if UA_SYNC_ROW
    case ROW_SYNC:   // what is in effect (a request the driver refused shows what stayed); during the benchmark the choice
        return Caption(Locale::Text::Advanced(Locale::ADV_SCREEN_SYNC),
                       Locale::Text::Advanced(ScreenSync::RowOn(GfxSettings::BenchRunning() ? System::VsyncSetting() : GFX::Engine.SyncInEffect())
                                              ? Locale::ADV_STATE_ON : Locale::ADV_STATE_OFF));
#endif
#if UA_FPSLIMIT_ROW
    case ROW_FPSLIMIT:   // a hand-set gfx.maxfps the row does not list shows as its number
        return Caption(Locale::Text::Advanced(Locale::ADV_FPSLIMIT),
                       FpsState(System::FrameLimitSetting(), Locale::Text::Advanced(Locale::ADV_FPSLIMIT_SCREEN),
                                Locale::Text::Advanced(Locale::ADV_FPSLIMIT_UNLIMITED)));
#endif
    case ROW_BACK:
        return Locale::Text::Advanced(Locale::ADV_BACK);
    default:
        return " ";
    }
}

#if UA_SYNC_ROW
bool yw_ApplyScreenSync(int req, const char *who); // yw_func2.cpp, as Options OK applies it
#endif

static void DskSetPage(NC_STACK_ypaworld *yw, int page);

// a click on a Settings page row (button up): the next value, applied and stored at once as Options OK does
static void DskLiveClick(NC_STACK_ypaworld *yw, int id)
{
    using namespace LiveSettings;
    static const char *kWho = "in-mission menu";
    switch ( DskLiveRow(id) )
    {
#if UA_BACKGROUND_ROW
    case ROW_BACKGROUND:
        System::SetBackgroundSetting(BackgroundMode::Next(System::BackgroundSetting()), kWho);
        break;
#endif
#if UA_SYNC_ROW
    case ROW_SYNC:
    {
        // the graphics benchmark runs unsynced and uncapped: the choice is stored and shown, and the benchmark's end
        // applies it (GFXEngine::BenchUncap(false) -> ApplyFramePacing)
        const bool bench = GfxSettings::BenchRunning();
        const int req = SyncClickRequest(bench ? System::VsyncSetting() : GFX::Engine.SyncInEffect(), System::VsyncSetting());
        if ( req >= 0 && bench )
        {
            System::SetVsyncSetting(req, kWho);
            printf("in-mission menu: screen sync stored; it applies when the graphics benchmark ends\n");
        }
        else if ( req >= 0 )
            yw_ApplyScreenSync(req, kWho);
        break;
    }
#endif
#if UA_FPSLIMIT_ROW
    case ROW_FPSLIMIT:
        System::SetFrameLimitSetting(FrameLimit::Next(System::FrameLimitSetting(), System::IniConf::GfxMaxFps.Get<int>()), kWho);
        if ( GfxSettings::BenchRunning() )   // uncapped while it runs; its end applies the stored choice
            printf("in-mission menu: frame rate limit stored; it applies when the graphics benchmark ends\n");
        else
            GFX::Engine.ApplyFrameCap();
        break;
#endif
    case ROW_BACK:
        DskSetPage(yw, LiveSettings::PAGE_MAIN);
        return;
    default:
        return;
    }
    printf("in-mission menu: setting now %s\n", DskLiveLabel(id).c_str());
    fflush(stdout);
}

// Back from the Settings page to the main page (the menu stays open); false when the Settings page is not up.
// how: for the log.
static bool DskEscBack(NC_STACK_ypaworld *yw, const char *how = "the menu key")
{
    if ( !DesktopMenu() || exit_menu.IsClosed() || !LiveSettings::EscGoesBack(s_dskPage) )
        return false;
    DskSetPage(yw, LiveSettings::PAGE_MAIN);
    printf("in-mission menu: Settings page: %s goes back to the menu\n", how);
    fflush(stdout);
    return true;
}

// The Settings page reads its own Back keys, whatever Quit is bound to: Esc (the TV pointer's B arrives as Esc too)
// and the controller's B. The key is used up here, so the Quit binding does not close the menu in the same frame.
static void DskLiveKeys(NC_STACK_ypaworld *yw, TInputState *inpt)
{
    if ( !DesktopMenu() || exit_menu.IsClosed() || s_dskPage != LiveSettings::PAGE_LIVE )
        return;
    const uint32_t presses = NC_STACK_winp::TakePadPresses();
    const bool esc = inpt->KbdLastHit == Input::KC_ESCAPE;
    const bool padB = (presses & (1u << PadRemap::BTN_B)) != 0;
    if ( !esc && !padB )
        return;
    DskEscBack(yw, esc ? "Esc" : "the controller's B");
    inpt->KbdLastHit = Input::KC_NONE;
    inpt->KbdLastDown = Input::KC_NONE;
    inpt->HotKeyID = -1;
}

static std::string DskLabel(NC_STACK_ypaworld *yw, int id)
{
    const uint32_t p = yw->_preferences;
    if ( !s_dskPage && id == kDskReplayId && DskMainRows(yw) > kDskMainRows )
        return Locale::Text::Advanced(Locale::ADV_REPLAYSTART);
    if ( !s_dskPage )
    {
        switch ( id )
        {
        case 8:  return Locale::Text::Common(Locale::CMN_EXITMISN);
        // a shared co-op mission (src/coop_flow_net.h): the pause for everyone (any player), return to the lobby and
        // restart (the host) in the rows a network game leaves off (save, load, restart)
        case 9:  return CoopRowLabel(9, Locale::Text::Common(Locale::CMN_SAVE));
        case 10: return CoopRowLabel(10, Locale::Text::Common(Locale::CMN_LOAD));
        case 11: return CoopRowLabel(11, Locale::Text::Common(Locale::CMN_RESTART));
        case 12: return Locale::Text::Common(Locale::CMN_CONTINUE);
        case 13: return Locale::Text::Advanced(Locale::ADV_CTRLSETTINGS);
        case 14: return yw->_isNetGame && CoopDiag::MenuRowShown() ? CoopDiag::MenuRowLabel() : LookSwitch::MenuLookLabel(yw);
        case 15: return yw->_isNetGame && JoinRunNet::MenuRowShown(yw) ? JoinRunNet::MenuRowLabel() : LookSwitch::MenuCompareLabel(yw);
        case 16: return LookSwitch::MenuHintLabel();
        // a shared co-op host: row 17 (keep this look, off in a network game) is "Save the game" (src/coop_save_net.h)
        case 17: return yw->_isNetGame && CoopSaveNet::MenuRowShown(yw) ? CoopSaveNet::MenuRowLabel() : Locale::Text::Advanced(Locale::ADV_LOOK_KEEP);
        case 18: return ReportBox::MenuLabel(yw);
        case 19: return Locale::Text::Advanced(Locale::ADV_MENU_SETTINGS);
        default: return " ";
        }
    }
    if ( s_dskPage == LiveSettings::PAGE_LIVE )
        return DskLiveLabel(id);
    if ( s_dskPage == 2 && s_trainQ )
    {
        auto name = [](int level) {
            return Locale::Text::Advanced(level == NewcomerLogic::kTraining2 ? Locale::ADV_TR_GO2 : Locale::ADV_TR_GO3);
        };
        switch ( id - 8 )
        {
        case TR_TITLE: return Locale::Text::Advanced(s_trainLesson == 1 ? Locale::ADV_TR_DONE1 : Locale::ADV_TR_DONE2);
        case TR_NOTE:
            if ( s_trainNext && s_trainNext == s_trainPlanned )
                return Locale::Text::Advanced(s_trainPlanned == NewcomerLogic::kTraining2 ? Locale::ADV_TR_NEXT2 : Locale::ADV_TR_NEXT3);
            {
                // the planned lesson is not open: said so, with what comes instead
                std::string t = Locale::Text::Advanced(Locale::ADV_TR_NOT_OPEN);
                const std::string a = name(s_trainPlanned), b = s_trainNext ? name(s_trainNext) : Locale::Text::Advanced(Locale::ADV_TR_MAP);
                size_t at = t.find("%s");
                if ( at != std::string::npos ) { t.replace(at, 2, a); at = t.find("%s", at + a.size()); }
                if ( at != std::string::npos ) t.replace(at, 2, b);
                return t;
            }
        case TR_NEXT:  return s_trainNext ? name(s_trainNext) : std::string(" ");
        case TR_MAP:   return Locale::Text::Advanced(Locale::ADV_TR_MAP);
        case TR_STAY:  return Locale::Text::Advanced(Locale::ADV_TR_STAY);
        default:       return " ";
        }
    }
    if ( s_dskPage == 2 )
    {
        switch ( id - 8 )
        {
        case WON_TITLE:  return Locale::Text::Advanced(Locale::ADV_WONTITLE);
        case WON_NOTE:   return Locale::Text::Advanced(Locale::ADV_WONNOTE);
        case WON_REPLAY: return Locale::Text::Advanced(Locale::ADV_WONREPLAY);
        case WON_STAY:   return Locale::Text::Advanced(Locale::ADV_WONSTAY);
        default:         return " ";
        }
    }
    if ( id - 8 >= DSK_HINT )
    {
        const std::vector<std::string> h = DskHintLines(yw);
        const size_t i = (size_t)(id - 8 - DSK_HINT);
        return i < h.size() ? h[i] : std::string(" ");
    }
    switch ( id - 8 )
    {
    case DSK_PRESET:  return PadPage::PresetLabel();
    case DSK_NOSE:    return PadPage::NoseLabel();
    case DSK_SIDE:    return PadPage::SideLabel();
    case DSK_LAYOUT:  return Locale::Text::Advanced((p & World::PREF_ALTJOYSTICK) ? Locale::ADV_TANKSTICK_AIM : Locale::ADV_TANKSTICK_DRIVE);
    case DSK_INVTANK: return DskOnOff(Locale::Text::Advanced(Locale::ADV_INVERTAIM_TANK), p & World::PREF_INVERTAIM_TANK);
    case DSK_INVAIR:  return DskOnOff(Locale::Text::Advanced(Locale::ADV_INVERTAIM_AIR), p & World::PREF_INVERTAIM_AIR);
    case DSK_JOY:     return DskOnOff(Locale::Text::Advanced(Locale::ADV_PAD_JOY), !(p & World::PREF_JOYDISABLE));
    case DSK_FF:      return DskOnOff(Locale::Text::Advanced(Locale::ADV_PAD_FF), !(p & World::PREF_FFDISABLE));
    case DSK_HUM:     return DskOnOff(Locale::Text::Advanced(Locale::ADV_ENGINERUMBLE), p & World::PREF_ENGINERUMBLE);
    case DSK_INVPADX:   return DskState(Locale::Text::Advanced(Locale::ADV_INVERT_PADX), p & World::PREF_INVERT_PAD_X);
    case DSK_INVMOUSEY: return DskState(Locale::Text::Advanced(Locale::ADV_INVERT_MOUSEY), p & World::PREF_INVERT_MOUSE_Y);
    case DSK_INVMOUSEX: return DskState(Locale::Text::Advanced(Locale::ADV_INVERT_MOUSEX), p & World::PREF_INVERT_MOUSE_X);
    case DSK_BUTTONS: return Locale::Text::Advanced(Locale::ADV_PADBUTTONS);
    case DSK_BACK:    return Locale::Text::Advanced(Locale::ADV_BACK);
    default:          return " ";
    }
}

// controller page click (button up): toggle the row, applied live
static void DskSettingClick(NC_STACK_ypaworld *yw, int id)
{
    uint32_t &p = yw->_preferences;
    switch ( id - 8 )
    {
    case DSK_PRESET:  PadPage::NextPreset("in-mission menu"); break;
    case DSK_NOSE:    PadPage::NextNose("in-mission menu"); break;
    case DSK_SIDE:    PadPage::NextSide("in-mission menu"); break;
    case DSK_LAYOUT:
        p ^= World::PREF_ALTJOYSTICK;
        if ( yw->_GameShell )
            yw->_GameShell->altJoystickEnabled = (p & World::PREF_ALTJOYSTICK) != 0;
        break;
    case DSK_INVTANK: p ^= World::PREF_INVERTAIM_TANK; break;
    case DSK_INVAIR:  p ^= World::PREF_INVERTAIM_AIR; break;
    case DSK_JOY:
        p ^= World::PREF_JOYDISABLE;
        if ( yw->_GameShell )
            yw->_GameShell->joystickEnabled = !(p & World::PREF_JOYDISABLE);
        break;
    case DSK_FF:      p ^= World::PREF_FFDISABLE; break;
    case DSK_INVPADX:   p ^= World::PREF_INVERT_PAD_X; break;
    case DSK_INVMOUSEY: p ^= World::PREF_INVERT_MOUSE_Y; break;
    case DSK_INVMOUSEX: p ^= World::PREF_INVERT_MOUSE_X; break;
    case DSK_HUM:
        p ^= World::PREF_ENGINERUMBLE;
        Input::Engine.SetEngineRumble( (p & World::PREF_ENGINERUMBLE) != 0 );
        break;
    case DSK_BUTTONS:
        PadPage::Open(yw, true);
        return;
    case DSK_BACK:
        DskSetPage(yw, 0);
        return;
    default:
        return;
    }
    s_dskDirty = true;
    ypa_log_out("in-mission controller setting: %s\n", DskLabel(yw, id).c_str());
}

// "Replay from the start" (the question page or the confirmed menu row): the mission is
// rebuilt fresh from the pre-mission state (main.cpp, STATE_RESTART + _replayFreshRequested)
static void WonReplayFresh(NC_STACK_ypaworld *yw, const char *how)
{
    if ( !yw->_offerReplayChoice || yw->_isNetGame )
        return;
    yw->_replayFreshRequested = true;
    yw->_levelInfo.State = TLevelInfo::STATE_RESTART;
    printf("UA: won mission: replay from the start (%s)\n", how);
    fflush(stdout);
}

static void WonOpenQuestion(NC_STACK_ypaworld *yw)
{
    if ( exit_menu.IsClosed() )
        ypaworld_func64__sub7__sub2__sub8(yw);
    s_trainQ = false;
    DskSetPage(yw, 2);
    s_wonFocus = WON_STAY;
    s_wonChosen = false;
    s_wonPending = -1;
    NC_STACK_winp::TakePadPresses();   // only presses made while the question is up count
    printf("UA: won mission: asking replay from the start / stay on the finished map\n");
    fflush(stdout);
}

// the training question's rows that can be chosen (TRAINING n+1 only when a next lesson is open)
static bool TrainChoosable(int row)
{
    return (row == TR_NEXT && s_trainNext) || row == TR_MAP || row == TR_STAY;
}

static void TrainOpenQuestion(NC_STACK_ypaworld *yw)
{
    if ( exit_menu.IsClosed() )
        ypaworld_func64__sub7__sub2__sub8(yw);
    s_trainQ = true;
    s_dskRows = 0;              // laid out again for the training rows even when page 2 was the won question before
    DskSetPage(yw, 2);
    DskLayout(yw);
    s_wonFocus = s_trainNext ? TR_NEXT : TR_MAP;
    s_wonChosen = false;
    s_trainPending = -1;
    MenuPointer::Reset(&s_trainPtr);
    NC_STACK_winp::TakePadPresses();   // only presses made while the question is up count
    s_trainFrame = 0;
    s_trainFresh.Changed(0);
    printf("UA: training %d complete: asking what next (next level %d, planned %d)\n", s_trainLesson, s_trainNext, s_trainPlanned);
    fflush(stdout);
#ifdef UA_TEST_HOOKS
    Newcomer::RequestShotFor("training_done");   // test builds: UA_TIPS_SHOT=1 takes its picture a few frames later
#endif
}

// a choice on the training question: TRAINING n+1 (the mission ends, the campaign map opens the next lesson's
// briefing), CAMPAIGN MAP (the mission ends), STAY AND PRACTISE (the menu closes). Leaving is never a win: the
// campaign's progress stays as it was.
static void TrainChoose(NC_STACK_ypaworld *yw, int row, const char *how)
{
    if ( !TrainChoosable(row) )
        return;
    s_wonChosen = true;
    if ( row == TR_STAY )
    {
        printf("UA: training %d complete: stay and practise (%s)\n", s_trainLesson, how);
        fflush(stdout);
        ypaworld_func64__sub7__sub2__sub9(yw);
        return;
    }
    if ( row == TR_NEXT )
        Newcomer::QueueBriefing(s_trainNext);
    printf("UA: training %d complete: %s (%s)\n", s_trainLesson, row == TR_NEXT ? "next lesson" : "campaign map", how);
    fflush(stdout);
    yw->_levelInfo.State = TLevelInfo::STATE_ABORTED;
    ypaworld_func64__sub7__sub2__sub9(yw);
}

// page 2 of the training question: keys and controller
static void TrainKeys(NC_STACK_ypaworld *yw, TInputState *inpt)
{
    (void)yw;
    const uint32_t presses = NC_STACK_winp::TakePadPresses();
    // only a fresh press made after the question showed answers it: nothing on the frame it opens (those keys were
    // pressed before it was there), never a held key's repeat (a fire key held through the end of the lesson), and
    // not Space (Fire on the keyboard) at all; a held controller button gives no new press
    ++s_trainFrame;
    const bool fresh = s_trainFresh.Takes(s_trainFrame, NC_STACK_winp::LastHitWasRepeat());
    const int key = fresh || inpt->KbdLastHit == Input::KC_ESCAPE ? inpt->KbdLastHit : Input::KC_NONE;
    const uint32_t pressesNow = s_trainFresh.Takes(s_trainFrame, false) ? presses : 0;
    const bool up = key == Input::KC_UP || (pressesNow & ((1u << PadRemap::BTN_DPUP) | (1u << NC_STACK_winp::PAD_STICK_UP)));
    const bool down = key == Input::KC_DOWN || (pressesNow & ((1u << PadRemap::BTN_DPDOWN) | (1u << NC_STACK_winp::PAD_STICK_DOWN)));
    if ( up || down )
    {
        int r = s_wonFocus;
        for (int i = 0; i < TR_COUNT; i++)
        {
            r = down ? (r + 1 > TR_STAY ? TR_NEXT : r + 1) : (r - 1 < TR_NEXT ? TR_STAY : r - 1);
            if ( TrainChoosable(r) )
                break;
        }
        s_wonFocus = r;
    }
    int choose = -1;
    if ( key == Input::KC_RETURN || key == Input::KC_NUMENTER || (pressesNow & (1u << PadRemap::BTN_A)) )
        choose = s_wonFocus;
    else if ( pressesNow & ((1u << PadRemap::BTN_B) | (1u << PadRemap::BTN_START)) )
        choose = TR_STAY;
    if ( inpt->KbdLastHit != Input::KC_NONE && inpt->KbdLastHit != Input::KC_ESCAPE )
    {   // (every key but Esc stops here while the question is up, the ones that do not answer it too)
        inpt->KbdLastHit = Input::KC_NONE;
        inpt->KbdLastDown = Input::KC_NONE;
    }
    if ( choose >= 0 )
    {
        s_trainPending = choose;
        s_wonHow = "key / controller";
    }
}

// Test aid (test builds only): UA_TRAIN_CHOICE=<frames>,<next|map|stay> answers the training question that many mission
// frames after it opened, as the keys would
static void TrainDevAid(NC_STACK_ypaworld *yw)
{
#ifdef UA_TEST_HOOKS
    static int after = -2, frames = 0;
    static std::string what;
    if ( after == -2 )
    {
        after = -1;
        if ( const char *v = getenv("UA_TRAIN_CHOICE") )
        {
            after = atoi(v);
            const char *c = strchr(v, ',');
            what = c ? c + 1 : "stay";
        }
    }
    if ( after < 0 || !s_trainQ || s_dskPage != 2 || !exit_menu.IsOpen() )
    {
        frames = 0;
        return;
    }
    if ( ++frames == after )
    {
        fprintf(stderr, "training: dev aid UA_TRAIN_CHOICE answers '%s'\n", what.c_str());
        s_wonHow = "dev aid";
        s_trainPending = what == "next" ? TR_NEXT : what == "map" ? TR_MAP : TR_STAY;
    }
#endif
    (void)yw;
}

// a new mission (Newcomer::MissionStarted): a training question still waiting to open belonged to the one before
void yw_TrainingAskDrop()
{
    s_trainAskNow = false;
}

bool yw_TrainingDoneAsk(NC_STACK_ypaworld *yw, int lesson, int nextLevel, int plannedLevel)
{
    if ( !DesktopMenu() || !yw || yw->_isNetGame )
        return false;
    s_trainLesson = lesson;
    s_trainNext = nextLevel;
    s_trainPlanned = plannedLevel;
    s_trainAskNow = true;
    return true;
}

// a choice on page 2 (row id 8 + WonRow), applied at once
static void WonChoose(NC_STACK_ypaworld *yw, int row, const char *how)
{
    if ( row == WON_REPLAY )
    {
        s_wonChosen = true;
        WonReplayFresh(yw, how);
        ypaworld_func64__sub7__sub2__sub9(yw);
    }
    else if ( row == WON_STAY )
    {
        s_wonChosen = true;
        printf("UA: won mission: stay on the finished map (%s)\n", how);
        fflush(stdout);
        ypaworld_func64__sub7__sub2__sub9(yw);
    }
}

// page 2 keys and controller (the mouse goes through the menu's own buttons)
static void WonKeys(NC_STACK_ypaworld *yw, TInputState *inpt)
{
    const uint32_t presses = NC_STACK_winp::TakePadPresses();
    const int key = inpt->KbdLastHit;
    if ( key == Input::KC_UP || key == Input::KC_DOWN ||
         (presses & ((1u << PadRemap::BTN_DPUP) | (1u << NC_STACK_winp::PAD_STICK_UP) |
                     (1u << PadRemap::BTN_DPDOWN) | (1u << NC_STACK_winp::PAD_STICK_DOWN))) )
        s_wonFocus = (s_wonFocus == WON_REPLAY) ? WON_STAY : WON_REPLAY;

    int choose = -1;
    if ( key == Input::KC_RETURN || key == Input::KC_NUMENTER || key == Input::KC_SPACE || (presses & (1u << PadRemap::BTN_A)) )
        choose = s_wonFocus;
    else if ( presses & ((1u << PadRemap::BTN_B) | (1u << PadRemap::BTN_START)) )
        choose = WON_STAY;
    if ( key != Input::KC_NONE && key != Input::KC_ESCAPE )
    {
        inpt->KbdLastHit = Input::KC_NONE;
        inpt->KbdLastDown = Input::KC_NONE;
    }
    if ( choose >= 0 )
    {
        s_wonPending = choose;
        s_wonHow = "key / controller";
    }
}

// Dev aid (inert unless set): UA_WON_CHOICE=<frames>,<replay|stay|menu> answers the
// question <frames> mission frames after it opened, as the keys would; "menu" closes it
// (stay), reopens the main page and uses its REPLAY FROM START row (as confirmed) after
// another <frames> frames.
static void WonDevAid(NC_STACK_ypaworld *yw)
{
    static int after = -2, frames = 0, stage = 0;
    static std::string what;
    if ( after == -2 )
    {
        after = -1;
        if ( const char *v = getenv("UA_WON_CHOICE") )
        {
            after = atoi(v);
            const char *c = strchr(v, ',');
            what = c ? c + 1 : "stay";
        }
    }
    if ( after < 0 || !yw->_offerReplayChoice || stage >= 3 )
        return;
    if ( stage == 0 && s_dskPage == 2 && exit_menu.IsOpen() )
    {
        stage = 1;
        frames = 0;
    }
    if ( stage == 0 )
        return;
    frames++;
    if ( stage == 1 && frames == after )
    {
        fprintf(stderr, "won mission: dev aid UA_WON_CHOICE answers '%s'\n", what.c_str());
        s_wonHow = "dev aid";
        if ( what == "replay" )
        {
            s_wonPending = WON_REPLAY;
            stage = 3;
        }
        else
        {
            s_wonPending = WON_STAY;
            stage = (what == "menu") ? 2 : 3;
            frames = 0;
        }
    }
    else if ( stage == 2 && frames == after )
    {
        ypaworld_func64__sub7__sub2__sub8(yw);   // main page: the REPLAY FROM START row shows
    }
    else if ( stage == 2 && frames == 2 * after )
    {
        s_wonPending = WON_COUNT;
        s_wonHow = "menu row, dev aid";
        stage = 3;
    }
}

// Dev aid (desktop; synthetic clicks never reach SDL on macOS, so this is the only way
// to check the menu unattended): UA_MENU_AT=n[,controller][,toggle=R.R...][,close=m]
// opens the in-mission menu at the n-th mission frame, optionally on the controller
// page, toggles the listed controller rows (0 layout, 1 invert tanks, 2 invert aircraft,
// 3 joystick, 4 force feedback, 5 engine vibration, 6 invert pad x, 7 invert mouse y,
// 8 invert mouse x; test builds also p CONTROLLER preset, n aircraft nose, s tank right stick) as clicks would, and closes it at
// frame m (which patches the profile like a real close). ",buttons" also opens the
// CONTROLLER BUTTONS page (as its row would); ",feedback" (test builds only) chooses SEND FEEDBACK 60 frames after
// opening. Test builds only: ",settings" opens the Settings page (as the SETTINGS row would), ",live=bsf" clicks its
// rows in that order (b IN BACKGROUND, s SCREEN SYNC, f FRAME RATE LIMIT) as clicks would, ",shot" saves a
// screenshot of the menu 20 and 80 frames after opening (Esc itself comes as a real key: UA_GAME_INPUT kd:Escape).
// Inert unless set.
static void DskDevAid(NC_STACK_ypaworld *yw)
{
    // UA_RESIZE_AT=<mission frame>:<W>x<H>: resize the (hidden) window during the mission, as
    // a player dragging it does (screen-fit check). Inert unless set.
    {
        static int rzAt = -2, rzW = 0, rzH = 0, rzFrame = 0;
        if ( rzAt == -2 )
        {
            rzAt = -1;
            if ( const char *r = getenv("UA_RESIZE_AT") )
                if ( sscanf(r, "%d:%dx%d", &rzAt, &rzW, &rzH) != 3 )
                    rzAt = -1;
        }
        if ( rzAt > 0 && ++rzFrame == rzAt )
        {
            if ( SDL_Window *w = SDL_GL_GetCurrentWindow() )
                SDL_SetWindowSize(w, rzW, rzH);
            printf("[RESIZE] mission frame %d window -> %dx%d\n", rzFrame, rzW, rzH);
        }
    }
    static int openAt = -2, closeAt = -1, frames = 0;
    static bool page = false, buttons = false, feedback = false;
    static std::string toggles;
#if defined(UA_TEST_HOOKS) && UA_LIVE_SETTINGS
    static bool settings = false, shot = false;
    static std::string live;
#endif
    if ( openAt == -2 )
    {
        openAt = -1;
        if ( const char *v = getenv("UA_MENU_AT") )
        {
            openAt = atoi(v);
            page = strstr(v, "controller") != NULL;
            buttons = strstr(v, "buttons") != NULL;
            feedback = strstr(v, "feedback") != NULL; // ",feedback": the SEND FEEDBACK row 60 frames later
            if ( const char *t = strstr(v, "toggle=") )
                toggles = std::string(t + 7, strcspn(t + 7, ","));
            if ( const char *c = strstr(v, "close=") )
                closeAt = atoi(c + 6);
#if defined(UA_TEST_HOOKS) && UA_LIVE_SETTINGS
            settings = strstr(v, "settings") != NULL;
            shot = strstr(v, "shot") != NULL;
            if ( const char *t = strstr(v, "live=") )
                live = std::string(t + 5, strcspn(t + 5, ","));
#endif
        }
    }
    if ( openAt < 0 )
        return;
    frames++;
    if ( frames == openAt )
    {
        if ( exit_menu.IsClosed() )
            ypaworld_func64__sub7__sub2__sub8(yw);
        if ( page || buttons || !toggles.empty() )
            DskSetPage(yw, 1);
        static const int kDigitRow[9] = { DSK_LAYOUT, DSK_INVTANK, DSK_INVAIR, DSK_JOY, DSK_FF, DSK_HUM, DSK_INVPADX,
                                          DSK_INVMOUSEY, DSK_INVMOUSEX };
        for (size_t i = 0; i < toggles.size(); i++)
        {
            const char t = toggles[i];
            if ( t >= '0' && t <= '8' )
                DskSettingClick(yw, 8 + kDigitRow[t - '0']);
#ifdef UA_TEST_HOOKS
            else if ( t == 'p' || t == 'n' || t == 's' ) // test builds only: the controller choice rows
                DskSettingClick(yw, 8 + (t == 'p' ? DSK_PRESET : (t == 'n' ? DSK_NOSE : DSK_SIDE)));
#endif
        }
        if ( buttons )
            DskSettingClick(yw, 8 + DSK_BUTTONS);
#if defined(UA_TEST_HOOKS) && UA_LIVE_SETTINGS
        if ( settings || !live.empty() )
            DskSetPage(yw, LiveSettings::PAGE_LIVE);
        const std::vector<int> liveRows = LiveSettings::BuildRows();
        for (char t : live)
        {
            const int want = t == 'b' ? LiveSettings::ROW_BACKGROUND : t == 's' ? LiveSettings::ROW_SYNC
                           : t == 'f' ? LiveSettings::ROW_FPSLIMIT : -1;
            for (size_t r = 0; r < liveRows.size(); r++)
                if ( liveRows[r] == want )
                    DskLiveClick(yw, 8 + (int)r);
        }
#endif
        fprintf(stderr, "in-mission menu: dev aid UA_MENU_AT opened it at frame %d (page %s)\n", frames,
                s_dskPage == LiveSettings::PAGE_LIVE ? "settings" : s_dskPage ? "controller" : "main");
    }
#if defined(UA_TEST_HOOKS) && UA_LIVE_SETTINGS
    if ( shot && (frames == openAt + 20 || frames == openAt + 80) && exit_menu.IsOpen() )
        GFX::Engine.SaveScreenshot(s_dskPage == LiveSettings::PAGE_LIVE ? "menu-settings" : "menu-main");
#endif
#ifdef UA_TEST_HOOKS
    if ( feedback && frames == openAt + 50 )
        GFX::Engine.SaveScreenshot("pause-menu"); // the menu with its rows (UA_SHOT_DIR)
    if ( feedback && frames == openAt + 60 && exit_menu.IsOpen() )
    {
        // as a click on the row does (test builds only: no report box without a player in release builds)
        ypaworld_func64__sub7__sub2__sub9(yw);
        ReportBox::Open(yw, "menu");
        fprintf(stderr, "in-mission menu: dev aid UA_MENU_AT chose SEND FEEDBACK at frame %d\n", frames);
    }
#else
    (void)feedback;
#endif
    if ( frames == closeAt && exit_menu.IsOpen() )
    {
        ypaworld_func64__sub7__sub2__sub9(yw);
        fprintf(stderr, "in-mission menu: dev aid UA_MENU_AT closed it at frame %d\n", frames);
    }
}

#ifdef UA_TEST_HOOKS
// Test builds only (the soak aid, src/soak_aid.cpp): 1 opens the in-mission menu on its main page, 2 shows its
// Settings page, 0 closes it as Continue does, 3 only asks. Returns whether the menu is open afterwards.
bool yw_DevMissionMenu(NC_STACK_ypaworld *yw, int what)
{
    if ( what == 3 )
        return exit_menu.IsOpen();
    if ( what == 0 )
    {
        if ( exit_menu.IsOpen() )
            ypaworld_func64__sub7__sub2__sub9(yw);
    }
    else
    {
        if ( exit_menu.IsClosed() )
            ypaworld_func64__sub7__sub2__sub8(yw);
#if UA_LIVE_SETTINGS
        if ( what == 2 && exit_menu.IsOpen() )
            DskSetPage(yw, LiveSettings::PAGE_LIVE);
#endif
    }
    return exit_menu.IsOpen();
}

// the soak aid's look at a mission that stays held: menu, page, the question box over it and which question
std::string yw_DevMenuState(NC_STACK_ypaworld *yw)
{
    return fmt::sprintf("menu=%s page=%d box=%s mode=%d question=%d holds=%d look_holds=%d report_holds=%d",
                        exit_menu.IsOpen() ? "open" : "closed", s_dskPage, lstvw2.IsOpen() ? "open" : "closed",
                        dword_5BAF9C, dword_5C8B78, (int)yw_MenuHoldsMission(yw), (int)LookSwitch::HoldsMission(),
                        (int)ReportBox::HoldsMission());
}
#endif

// Help answered Yes in a mission: the page opens in the browser (yw.cpp, ypaworld_func185, next
// frame) and the player is away from the game, so the mission waits in the pause menu (single
// player, desktop) until they come back and choose Continue.
// a notice under the open in-mission menu (the message log is not drawn while the menu is up):
// "the browser could not be opened" + the address to type; until the menu closes
static std::string s_menuNotice1, s_menuNotice2;

void yw_MenuNotice(NC_STACK_ypaworld *yw, const std::string &l1, const std::string &l2)
{
    s_menuNotice1 = l1;
    s_menuNotice2 = l2;
    if ( DesktopMenu() && !yw->_isNetGame && exit_menu.IsClosed() )
        ypaworld_func64__sub7__sub2__sub8(yw); // single player: shown under the (paused) menu
}

static void HelpPauseMission(NC_STACK_ypaworld *yw)
{
    if ( yw->_isNetGame || !DesktopMenu() )
        return;
    if ( exit_menu.IsClosed() )
        ypaworld_func64__sub7__sub2__sub8(yw);
    printf("help: mission paused while the page is open\n");
}

// Dev aid (inert unless set): UA_HELP_AT=<frame>[,yes] asks the in-mission Help question at that
// mission frame, as the "?" button does; ",yes" answers Yes 60 frames later (as the OK click would).
static void HelpDevAid(NC_STACK_ypaworld *yw)
{
    static int at = -2, frames = 0;
    static bool yes = false;
    if ( at == -2 )
    {
        at = -1;
        if ( const char *v = getenv("UA_HELP_AT") )
        {
            at = atoi(v);
            yes = strstr(v, "yes") != NULL;
        }
    }
    if ( at <= 0 )
        return;
    frames++;
    if ( frames == at )
    {
        yw->sub_449DE8(Locale::Text::Help(Locale::HELP_GAMEPLAY));
        fprintf(stderr, "help: dev aid UA_HELP_AT asked at frame %d\n", frames);
    }
    else if ( yes && frames == at + 60 && dword_5C8B78 == 13 && lstvw2.IsOpen() )
    {
        yw->GuiWinClose( &lstvw2 );
        dword_5BAF9C = 0;
        yw->_helpURL = yw->_helpSavedURL;
        yw->_helpSavedURL.clear();
        HelpPauseMission(yw);
        fprintf(stderr, "help: dev aid UA_HELP_AT answered yes at frame %d\n", frames);
    }
}

// the in-mission menu or one of its questions is open (it has the keys; any game, the network ones included)
bool yw_MissionMenuOpen()
{
    return exit_menu.IsOpen() || (lstvw2.IsOpen() && dword_5BAFAC == &exit_menu);
}

bool yw_MenuHoldsMission(NC_STACK_ypaworld *yw)
{
    if ( !yw || yw->_isNetGame || !DesktopMenu() )
        return false;
    if ( exit_menu.IsOpen() )
        return true;
    if ( LookSwitch::HoldsMission() ) // a compare screenshot: both looks show the same moment
        return true;
    if ( ReportBox::HoldsMission() )  // the Send Feedback box is open (single player)
        return true;
    if ( Teammate::ChatOpen() )        // the ally's chat line is open (only ever in a single-player skirmish)
        return true;
    // its "really exit / save / load / restart?" box
    return dword_5BAF9C == 3 && lstvw2.IsOpen() && dword_5BAFAC == &exit_menu;
}



////////////////////////////////////////


squadMan squadron_manager;


/////////// INFO LOG //////////////

yw_infolog info_log;





//////////// Map //////////////

int dword_516510;
int dword_516514;
int dword_516518;
int dword_51651C;

float flt_5164F4 = 0.0;
float flt_516504 = 0.0;
float flt_51650C = 0.0;

float flt_516524;
float flt_51652C;
float flt_516528;
float flt_516530;

tehMap robo_map;

// The open (not iconified) Map, Squadron and Messages windows, logical pixels: the in-mission message lines
// and the F10 hint keep clear of them.
int yw_OpenHudWindows(DisplayLayout::Box *out, int max)
{
    GuiBase *cand[3] = {&robo_map, &squadron_manager, &info_log};
    int n = 0;
    for (GuiBase *g : cand)
        if ( n < max && g->IsOpen() && !(g->flags & GuiBase::FLAG_ICONIFED) )
            out[n++] = DisplayLayout::Box(g->x, g->y, g->w, g->h);
    return n;
}

// Options > "Show frame rate" (desktop; the VR build has its own FPS COUNTER): read once from display.txt in the
// settings folder (0.8.5 never reads or rewrites that file), set by Options OK.
static int s_showFps = -1;   // -1 = not read yet
static DisplayLayout::Box s_msgLinesBox;   // the in-mission message lines' place, as last drawn (w 0 = none); the cards
                                           // count it only when drawn this frame (s_msgLinesFrame)
static DisplayLayout::Box s_fpsBox;        // the frame rate's place this frame (w 0 = none): the cards, drawn after it, keep clear
// the cards' other obstacles (yw_CardAvoidBoxes), each with the mission 2D frame it was last worked out in: one that was
// not there this frame or the last one does not count (the cards are drawn before some of them each frame)
static uint32_t s_cardFrame = 0;           // counts the mission's 2D frames
static uint32_t s_msgLinesFrame = 0;
static DisplayLayout::Box s_captionBox;    // the destruction caption (blinking: its place counts while it is due)
static uint32_t s_captionFrame = 0;
static DisplayLayout::Box s_tooltipBox;    // the tooltip line(s) above the bottom bar
static uint32_t s_tooltipFrame = 0;

bool yw_ShowFps()
{
    if ( s_showFps < 0 )
        s_showFps = atoi(System::DisplayValue("showfps").c_str()) ? 1 : 0;
    return s_showFps == 1;
}

void yw_SetShowFps(bool on)
{
    s_showFps = on ? 1 : 0;
    if ( System::SetDisplayValue("showfps", on ? "1" : "0") )
        printf("options: show frame rate %s\n", on ? "on" : "off");
    else
        printf("options: show frame rate %s (not saved: the settings folder cannot be written)\n", on ? "on" : "off");
}

// The frame rate in the top-right corner of a mission, under the top (energy) bar; moved clear of an open Map,
// Squadron or Messages window the way the message lines and the F10 tip are (DisplayFit::PlaceBox). Not while a
// look-switch compare screenshot is taken, not in VR, not on the Quest / phone.
static void yw_DrawFps(NC_STACK_ypaworld *yw)
{
#ifdef __ANDROID__
    (void)yw;
#else
    static FpsMeter::Meter meter;
    bool on = yw_ShowFps() && !GFX::Engine.VRMode();
#ifdef UA_VR_ENABLED
    on = on && !VR::Active();
#endif
    s_fpsBox = DisplayLayout::Box();
    if ( !on )
    {
        meter.start = 0;
        meter.shown = -1;
        return;
    }
    meter.Frame(SDL_GetTicks());
    if ( meter.shown < 0 || LookSwitch::HoldsMission() )
        return;
    TileMap *font = yw->_guiTiles[15];
    // the width as drawn: the interface pack's own font when it draws the text, else the 1998 bitmap font
    auto width = [font](const std::string &t) {
        const int tw = GFX::Engine.TextWidth(t);
        return tw >= 0 ? tw : font->GetWidth(t);
    };
    const int gap = yw->_fontH / 2;
    const int w = width("9999 fps") + 4, h = yw->_fontH;
    DisplayLayout::Box spot(yw->_screenSize.x - w - gap, yw->_upScreenBorder + gap, w, h);
    DisplayLayout::Box wins[4];
    int n = yw_OpenHudWindows(wins, 3);
    if ( s_msgLinesBox.w > 0 )
        wins[n++] = s_msgLinesBox;   // the message lines are kept clear of too
    if ( n > 0 )
    {
        const DisplayLayout::Box area(0, yw->_upScreenBorder, yw->_screenSize.x,
                                      yw->_screenSize.y - yw->_downScreenBorder - yw->_upScreenBorder);
        DisplayLayout::Box free;
        if ( !DisplayFit::PlaceBox(spot, area, wins, n, gap, &free) )
            return;   // no clear spot this frame
        spot = free;
    }
    s_fpsBox = spot;
    const std::string txt = FpsMeter::Label(meter.shown);
    CmdStream fb;
    fb.reserve(128);
    FontUA::select_tileset(&fb, 15);
    FontUA::set_xpos(&fb, spot.x + spot.w - width(txt) - 2);   // right-aligned in its box
    FontUA::set_ypos(&fb, spot.y);
    FontUA::set_txtColor(&fb, yw->_iniColors[63].r, yw->_iniColors[63].g, yw->_iniColors[63].b);
    FontUA::FormateClippedText(font, &fb, txt, w, 32);
    FontUA::set_end(&fb);
    GFX::Engine.ProcessDrawSeq(fb);
#endif
}

typedef int (*mapFunc)(NC_STACK_ypaworld *yw, int x, int y);

NC_STACK_ypaworld *dword_5BAA60; // For sort func


///////// up panel ///////////
energPanel up_panel;




///////// down panel /////////
GuiList gui_lstvw;

bzd bzda;

// for the beginner tip cards (src/newcomer.h): read only
int yw_BottomBarMode()
{
    return bzda.field_1D0;
}

bool yw_MapWindowOpen()
{
    return robo_map.IsOpen() && !(robo_map.flags & GuiBase::FLAG_ICONIFED);
}

DisplayLayout::Box yw_LoadFailedBox(NC_STACK_ypaworld *yw); // yw.cpp

void yw_NoteTooltipBox(const DisplayLayout::Box &b)
{
    s_tooltipBox = b;
    s_tooltipFrame = s_cardFrame;
}

// What a card on the playfield (the F10 hint, a beginner tip card) keeps clear of, one list for both, as drawn in THIS
// frame (the cards are drawn after all of them): the open Map / Squadron / Messages windows, the message lines, the
// frame rate, the destruction caption, the tooltip line(s) and the one-line damaged-save notice (the saving-failed
// notice: DisplayFit::PlaceCard keeps below it). Empty boxes are left out. *nWin = how many are windows (first); the
// rest are texts (DisplayFit::LegacyFallback never crosses them).
int yw_CardAvoidBoxes(NC_STACK_ypaworld *yw, DisplayLayout::Box *out, int max, int *nWin)
{
    int n = yw_OpenHudWindows(out, max);
    if ( nWin )
        *nWin = n;
    auto fresh = [](uint32_t f) { return f == s_cardFrame; };
    auto add = [&](const DisplayLayout::Box &b) { if ( n < max && b.w > 0 && b.h > 0 ) out[n++] = b; };
    if ( fresh(s_msgLinesFrame) )
        add(s_msgLinesBox);
    add(s_fpsBox);
    if ( fresh(s_captionFrame) )
        add(s_captionBox);
    if ( fresh(s_tooltipFrame) )
        add(s_tooltipBox);
    add(yw_LoadFailedBox(yw));
    return n;
}

////////////////////////////////////////
////////////////////////////////////////





void NC_STACK_ypaworld::sb_0x4c87fc(const std::string &a2, GuiBase *lstvw)
{
    GuiWinOpen(&lstvw2);
    GuiWinToFront(&lstvw2);

    dword_5BAF98 = a2;
    dword_5BAFAC = lstvw;
    dword_5BAF9C = 3;
    // drawn for this question at once, as its input step does every frame (the frame it opens on comes first)
    lstvw2.Formate(this);
    ypaworld_func64__sub7__sub4__sub0(0);
}

void NC_STACK_ypaworld::OpenRestartBox()
{
    // as the 1998 rows' "really?" boxes: the menu makes way for the question; OK = RESTART NOW, Cancel = LATER
    dword_5C8B78 = kConfirmRestart;
    if ( sub_4C885C() != 3 && exit_menu.IsOpen() )
        GuiWinClose( &exit_menu );
    sb_0x4c87fc( Locale::Text::Advanced(Locale::ADV_RESTART_FINISH), &exit_menu );
    printf("look switch: RESTART NOW TO FINISH? shown\n");
}

void NC_STACK_ypaworld::sub_449DE8(const std::string &a2)
{
    if ( !_isNetGame )
    {
#ifdef __ANDROID__
        // the Quest opens no browser: the 1998 question as before
        sb_0x4c87fc( Locale::Text::Advanced(Locale::ADV_RLYHELP), &exit_menu);
#else
        // one short question (it leaves the game); the 1998 text in a language without the new wording
        sb_0x4c87fc( Locale::Text::Reworded(Locale::ADV_HELP_ASK, Locale::Text::Advanced(Locale::ADV_RLYHELP)), &exit_menu);
#endif

        dword_5C8B78 = 13;

        _helpURL.clear();
        _helpSavedURL = a2;
    }
}


void create_squad_man(NC_STACK_ypaworld *yw)
{
    auto &fnt0 = yw->_guiTiles[0]->map;
    auto &fnt24 = yw->_guiTiles[24]->map;
    auto &fnt28 = yw->_guiTiles[28]->map;

    int f0c32_w = fnt0[32].w;
    int v6 = f0c32_w + fnt0[123].w;

    int v9 = yw->_fontBorderH + yw->_fontH;
    int v10 = yw->_fontBorderH;

    int v8 = f0c32_w + v6 + 5 * fnt24[49].w;
    int v11 = 4 * fnt0[65].w + v8 + fnt28[97].w + f0c32_w + 8;

    GuiList::tInit args;
    args.title = Locale::Text::WinName(Locale::WINNAME_FINDER);
    args.resizeable = true;
    args.numEntries = 0;
    args.shownEntries = 12;
    args.firstShownEntry = 0;
    args.selectedEntry = 0;
    args.maxShownEntries = 24;
    args.minShownEntries = 3;
    args.withIcon = false;
    args.entryHeight = yw->_fontH;
    args.entryWidth = v11;
    args.minEntryWidth = v11;
    args.maxEntryWidth = 32000;
    args.enabled = true;
    args.upperVborder = v10;
    args.lowerVborder = v9;
    args.closeChar = 73;

    if ( squadron_manager.Init(yw, args) )
    {
        squadron_manager.field_2CC = fnt28[65].w;
        squadron_manager.field_2D0 = fnt28[64].w + fnt28[97].w + yw->_fontBorderW;
        squadron_manager.field_2D8 = v8;
        squadron_manager.field_2DC = v6;
        squadron_manager.field_2D4 = fnt28[64].w + squadron_manager.field_2CC + squadron_manager.field_2D0;
    }
}



void sub_4C3A54(NC_STACK_ypaworld *yw)
{
    if ( yw->_userUnit )
    {
        if ( yw->_userUnit == yw->_userRobo || yw->_playerInHSGun )
        {
            bzda.field_1CC = 0x29;

            if ( bzda.field_8E0 )
            {
                bzda.field_1CC = 0x2B;

                if ( yw->_activeCmdrRemapIndex != -1 )
                    bzda.field_1CC = 0x2F;
            }

            if ( bzda.field_8E4 )
                bzda.field_1CC |= 0x10;

            bzda.field_1D4 = 1;
        }
        else
        {
            bzda.field_1D4 = 1;
            bzda.field_1CC = 41;
        }

        if ( yw->_userRobo->_status == BACT_STATUS_DEAD )
            bzda.field_1CC = 0;
    }
    else
    {
        bzda.field_1D4 = 0;
        bzda.field_1CC = 0;
    }

    bzda.field_1D0 &= bzda.field_1CC;
    bzda.field_1D8 &= bzda.field_1D4;

    if ( !bzda.field_1D0 )
        bzda.field_1D0 = bzda.field_1CC & 1;
}

void sb_0x451034__sub8(NC_STACK_ypaworld *yw)
{
    up_panel = energPanel();

    TileMap *f30 = yw->_guiTiles[30];

    up_panel.field_1CC = f30->h;
    up_panel.field_1DC = f30->map[65].w;
    up_panel.flags = 0;
    up_panel.field_1D0 = up_panel.field_1DC + f30->map[84].w;
    up_panel.buttons.resize(4);


    int v8 = yw->_screenSize.x - 4 * (up_panel.field_1DC + f30->map[84].w);

    up_panel.field_1D8 = v8 / 4;
    up_panel.field_1D4 = v8 / 8;
    up_panel.field_1E0 = 2;
    up_panel.field_1E4 = up_panel.field_1D0 - up_panel.field_1DC - 4;

    up_panel.x = 0;
    up_panel.y = 0;
    up_panel.w = yw->_screenSize.x;
    up_panel.h = up_panel.field_1CC;

    for (int i = 0; i < 4; i++)
        up_panel.buttons[i] = ButtonBox(up_panel.field_1D4 + (up_panel.field_1D0 + up_panel.field_1D8) * i,    0,
                                        up_panel.field_1D0,   up_panel.field_1CC);

    up_panel.cmdCommands.reserve(512);

    Input::Engine.AddClickBoxFront(&up_panel);
}


// The map's projection fields (MapProjection writes them into robo_map before drawing). Computed here without
// touching robo_map, so that the map's key (MapSteerKey) uses exactly the arithmetic of the drawing.
struct MapProj { int f1F8, f1FC, f200, f204, f1F0, f1F4; };

static MapProj MapProjFields(NC_STACK_ypaworld *yw)
{
    MapProj p;
    p.f1F8 = robo_map.w - robo_map.field_24C;
    p.f1FC = robo_map.h - robo_map.field_250;
    p.f200 = robo_map.x + robo_map.field_244 - (yw->_screenSize.x / 2);
    p.f204 = robo_map.y + robo_map.field_23C - (yw->_screenSize.y / 2);
    p.f1F0 = robo_map.field_1D8 / robo_map.field_1E0 - (robo_map.w - robo_map.field_24C) / 2;
    p.f1F4 = -(robo_map.field_1DC / robo_map.field_1E4 + (robo_map.h - robo_map.field_250) / 2);
    return p;
}

// a world point (x, z) as the map draws it: its pixel, rounded as drawn (dround)
static Common::Point MapPointFrom(const MapProj &p, vec2d in)
{
    if ( robo_map.field_1E8 & 0x100 )
    {
        float a1a = in.x - robo_map.field_1D8;
        float a2a = in.y - robo_map.field_1DC;

        in.x = robo_map.field_1D8 + robo_map.field_264 * a1a + flt_5164F4 * a2a;
        in.y = robo_map.field_1DC + flt_516504 * a1a + flt_51650C * a2a;
    }

    return Common::Point( p.f200 + dround(in.x / robo_map.field_1E0) - p.f1F0
                        , p.f204 + dround(-in.y / robo_map.field_1E4) - p.f1F4 );
}

#ifdef UA_TEST_HOOKS
// UA_MAP_TRACE (test builds): a hash of the coordinates the map's drawing really draws for what the player steers
// (mouse markers, the player's own units, their view triangles and lines, the drag box), taken at the draw calls
// marked as such: an oracle independent of the map's key
static bool g_mapSteerRec = false;
static int g_mapSteerSite = 0;
static uint64_t g_mapSteerHash = 0;
static void MapSteerNote(int a, int b, int c, int d)
{
    if ( g_mapSteerRec && g_mapSteerSite > 0 )
    {
        const int v[] = {a, b, c, d};
        g_mapSteerHash = UiRegion::Fnv(g_mapSteerHash, v, sizeof(v));
    }
}
#define MAP_STEER_SITE(stmt) do { g_mapSteerSite++; stmt; g_mapSteerSite--; } while (0)
#else
static inline void MapSteerNote(int, int, int, int) {}
#define MAP_STEER_SITE(stmt) do { stmt; } while (0)
#endif

Common::Point sub_4F681C(vec2d in)
{
    MapProj p;
    p.f1F8 = robo_map.field_1F8; p.f1FC = robo_map.field_1FC;
    p.f200 = robo_map.field_200; p.f204 = robo_map.field_204;
    p.f1F0 = robo_map.field_1F0; p.f1F4 = robo_map.field_1F4;
    return MapPointFrom(p, in);
}

void sub_4F68FC(float a3, float a4, float a5, float a6, SDL_Color a7)
{
    GFX::Engine.raster_func217(a7);
    const Common::Point q0 = sub_4F681C({a3, a4}), q1 = sub_4F681C({a5, a6});
    MapSteerNote(q0.x, q0.y, q1.x, q1.y);
    GFX::Engine.raster_func201( Common::Line( q0, q1 )  );
}


void sub_4F6980(CmdStream *cur, float a1, float a2, char a3, int a4, int a5)
{
    Common::Point tmp = sub_4F681C( {a1, a2} );
    MapSteerNote(tmp.x, tmp.y, (uint8_t)a3, a4 * 4096 + a5);

    int v7 = tmp.x - a4 / 2 - robo_map.field_200;
    int v8 = tmp.y - a5 / 2 - robo_map.field_204;
    int v9 = v7 + a4;
    int v10 = v8 + a5;

    if ( v7 < robo_map.field_1F8 && v8 < robo_map.field_1FC && v9 > 0 && v10 > 0 )
    {
        int v11;

        if ( v7 >= 0 )
        {
            v11 = 0;
        }
        else
        {
            v11 = -v7;
            v7 = 0;
        }

        int v33;

        if ( v8 >= 0 )
        {
            v33 = 0;
        }
        else
        {
            v33 = -v8;
            v8 = 0;
        }

        int v34;

        if ( v9 <= robo_map.field_1F8 )
            v34 = 0;
        else
            v34 = robo_map.field_1F8 - v7;

        int v35;

        if ( v10 <= robo_map.field_1FC )
            v35 = 0;
        else
            v35 = robo_map.field_1FC - v8;

        FontUA::set_center_xpos(cur, robo_map.field_200 + v7);
        FontUA::set_center_ypos(cur, robo_map.field_204 + v8);

        if ( v33 )
        {
            FontUA::set_yoff(cur, v33);
        }
        else if ( v35 )
        {
            FontUA::set_yheight(cur, v35);
        }

        if ( v11 )
        {
            FontUA::set_xoff(cur, v11);
        }
        else if ( v34 )
        {
            FontUA::set_xwidth(cur, v34);
        }

        FontUA::store_u8(cur, a3);
    }
}

// A shared-station guest's order lines (src/coop_targets.h): the same lines as below, from the host's targets and routes
// (this machine's copies of the squads never learn an order); a unit target is drawn only while it is here.
static void yw_GuestOrderLines(NC_STACK_ypaworld *yw, NC_STACK_ypabact *bact)
{
    CoopTargets::View v;
    const bool known = CoopTargets::Look(yw, bact, &v);
    if ( bact != yw->_userRobo && bact->_host_station != bact->_parent && bact->_parent )
    {
        if ( known && v.sk == CoopTargets::K_UNIT )
        {
            if ( v.sUnit )
                sub_4F68FC(bact->_position.x, bact->_position.z, v.sx, v.sz, yw->GetColor(10));
        }
        else
            sub_4F68FC(bact->_position.x, bact->_position.z, bact->_parent->_position.x, bact->_parent->_position.z, yw->GetColor(11));
        return;
    }
    if ( !known )
        return;
    if ( v.pendingN > 0 || v.pendingCloses )
    {
        // this guest's route clicks the host has not shown yet: drawn apart (the crosshair colour), from the end of the
        // route the host shows (or the squad) through each click
        // (from where the click's action starts: the end of the shown route, the squad, or the map target first)
        const SDL_Color pc = yw->GetColor(13);
        float fx = bact->_position.x, fz = bact->_position.z;
        if ( v.pendingFrom == CoopTargets::Pending::FROM_POINT )
        {
            sub_4F68FC(fx, fz, v.pendingFromPt[0], v.pendingFromPt[1], pc);
            fx = v.pendingFromPt[0];
            fz = v.pendingFromPt[1];
        }
        else if ( v.pendingFrom == CoopTargets::Pending::FROM_ROUTE_END && v.route && v.count > 0 )
        {
            fx = v.pts[v.count - 1][0];
            fz = v.pts[v.count - 1][1];
        }
        for (int i = 0; i < v.pendingN; i++)
        {
            sub_4F68FC(fx, fz, v.pendingPts[i][0], v.pendingPts[i][1], pc);
            fx = v.pendingPts[i][0];
            fz = v.pendingPts[i][1];
        }
        if ( v.pendingCloses )
            sub_4F68FC(fx, fz, v.pendingFirst[0], v.pendingFirst[1], pc);   // the loop click: back to the route's start
    }
    if ( v.sk == CoopTargets::K_UNIT )
    {
        if ( v.sUnit )
            sub_4F68FC(bact->_position.x, bact->_position.z, v.sx, v.sz, yw->GetColor(10));
        return;
    }
    if ( v.sk == CoopTargets::K_CELL )
    {
        sub_4F68FC(bact->_position.x, bact->_position.z, v.sx, v.sz, yw->GetColor(10));
        return;
    }
    if ( v.pk == CoopTargets::K_CELL || (v.pk == CoopTargets::K_UNIT && v.pUnit) )
        sub_4F68FC(bact->_position.x, bact->_position.z, v.px, v.pz, yw->GetColor(9));
    if ( v.route && v.count > 0 )
    {
        const SDL_Color clr = yw->GetColor(9);
        if ( v.loop )
        {
            for (int i = 1; i < v.count; i++)
                sub_4F68FC(v.pts[i - 1][0], v.pts[i - 1][1], v.pts[i][0], v.pts[i][1], clr);
            sub_4F68FC(v.pts[v.count - 1][0], v.pts[v.count - 1][1], v.pts[0][0], v.pts[0][1], clr);
        }
        else
            for (int i = v.current; i < v.count - 1; i++)
                sub_4F68FC(v.pts[i][0], v.pts[i][1], v.pts[i + 1][0], v.pts[i + 1][1], clr);
    }
}

void sub_4F72E8(NC_STACK_ypaworld *yw, NC_STACK_ypabact *bact)
{
    if ( CoopTargets::g_guest )
    {
        yw_GuestOrderLines(yw, bact);
        return;
    }

    if ( bact != yw->_userRobo && bact->_host_station != bact->_parent && bact->_parent )
    {
        SDL_Color clr;
        NC_STACK_ypabact *bct;

        if ( bact->_secndTtype == BACT_TGT_TYPE_UNIT )
        {
            clr = yw->GetColor(10);
            bct = bact->_secndT.pbact;
        }
        else
        {
            if ( !bact->_parent )
                return;

            clr = yw->GetColor(11);
            bct = bact->_parent;
        }

        sub_4F68FC(bact->_position.x, bact->_position.z, bct->_position.x, bct->_position.z, clr);
        return;
    }

    if ( bact->_secndTtype == BACT_TGT_TYPE_UNIT )
    {
        NC_STACK_ypabact *bct = bact->_secndT.pbact;

        sub_4F68FC(bact->_position.x, bact->_position.z, bct->_position.x, bct->_position.z,  yw->GetColor(10));
        return;
    }

    if ( bact->_secndTtype == BACT_TGT_TYPE_CELL )
    {
        sub_4F68FC(bact->_position.x, bact->_position.z, bact->_sencdTpos.x, bact->_sencdTpos.z, yw->GetColor(10));
    }
    else
    {
        if ( bact->_primTtype == BACT_TGT_TYPE_CELL )
        {
            sub_4F68FC(bact->_position.x, bact->_position.z, bact->_primTpos.x, bact->_primTpos.z, yw->GetColor(9));
        }
        else if ( bact->_primTtype == BACT_TGT_TYPE_UNIT )
        {
            sub_4F68FC(bact->_position.x, bact->_position.z, bact->_primT.pbact->_position.x, bact->_primT.pbact->_position.z, yw->GetColor(9));
        }

        if ( bact->_status_flg & BACT_STFLAG_WAYPOINT )
        {
            if ( bact->_status_flg & BACT_STFLAG_WAYPOINTCCL )
            {
                SDL_Color clr = yw->GetColor(9);

                for (int i = 1; i < bact->_waypoints_count; i++)
                    sub_4F68FC(bact->_waypoints[i - 1].x, bact->_waypoints[i - 1].z, bact->_waypoints[i].x, bact->_waypoints[i].z, clr);

                sub_4F68FC(bact->_waypoints[bact->_waypoints_count - 1].x, bact->_waypoints[bact->_waypoints_count - 1].z, bact->_waypoints[0].x, bact->_waypoints[0].z, clr);
            }
            else if ( bact->_waypoints_count > 0 )
            {
                SDL_Color clr = yw->GetColor(9);

                for (int i = bact->_current_waypoint; i < bact->_waypoints_count - 1; i++)
                    sub_4F68FC(bact->_waypoints[i].x, bact->_waypoints[i].z, bact->_waypoints[i + 1].x, bact->_waypoints[i + 1].z, clr);
            }
        }
    }
}

void  sb_0x4f8f64__sub1__sub0(NC_STACK_ypaworld *yw)
{
    for( NC_STACK_ypabact* &bact : yw->_unitsList )
    {
        if ( bact->_bact_type == BACT_TYPES_ROBO && bact != yw->_userRobo )
        {
            NC_STACK_yparobo *robo = dynamic_cast<NC_STACK_yparobo *>(bact);

            for (int i = 0; i < 8; i++)
            {
                int v10 = 0;

                switch ( i )
                {
                case 0:
                    if ( robo->_roboRadarValue > 0 )
                        v10 = robo->_roboRadarCellID;
                    break;

                case 1:
                    if ( robo->_roboSafetyValue > 0 )
                        v10 = robo->_roboSafetyCellID;
                    break;

                case 2:
                    if ( robo->_roboPowerValue > 0 )
                        v10 = robo->_roboPowerCellID;
                    break;

                case 3:
                    if ( robo->_roboEnemyValue > 0 )
                        v10 = robo->_roboEnemyCellID;
                    break;

                case 4:
                    if ( robo->_roboConqValue > 0 )
                        v10 = robo->_roboConqCellID;
                    break;

                case 5:
                    if ( robo->_roboPositionValue > 0 )
                        v10 = robo->_roboPositionCellID;
                    break;

                case 6:
                    if ( robo->_roboExploreValue > 0 )
                        v10 = robo->_roboExploreCellID;
                    break;

                case 7:
                    if ( robo->_roboDangerValue > 0 )
                        v10 = robo->_roboDangerCellID;
                    break;

                default:
                    break;
                }

                if ( v10 )
                {
                    vec2d secC = World::SectorIDToCenterPos2( {v10 % yw->_mapSize.x, v10 / yw->_mapSize.x} );

                    sub_4F68FC(bact->_position.x, bact->_position.z, secC.x, secC.y, yw->GetColor(i));
                }
            }


            if ( robo->_roboBuildingDuty )
            {
                vec2d secC = World::SectorIDToCenterPos2( {robo->_roboBuildingCellID % yw->_mapSize.x, robo->_roboBuildingCellID / yw->_mapSize.x} );

                if ( (yw->_timeStamp / 300) & 1 )
                    sub_4F68FC(bact->_position.x, bact->_position.z, secC.x, secC.y, yw->GetColor(0));
            }

            if ( robo->_roboVehicleDuty )
            {
                vec2d secC = World::SectorIDToCenterPos2( {robo->_roboVehicleCellID % yw->_mapSize.x, robo->_roboVehicleCellID / yw->_mapSize.x} );

                if ( (yw->_timeStamp / 300) & 1 )
                {
                    sub_4F68FC(bact->_position.x, bact->_position.z, secC.x, secC.y, yw->GetColor(7));
                }
            }
        }
    }
}

void sb_0x4f8f64__sub1(NC_STACK_ypaworld *yw)
{
    if ( robo_map.field_1E8 & 0x100 )
    {
        if ( yw->_userRobo != yw->_userUnit && yw->_userUnit->_parent )
        {
            MAP_STEER_SITE(sub_4F68FC(yw->_userUnit->_position.x, yw->_userUnit->_position.z, yw->_userUnit->_parent->_position.x, yw->_userUnit->_parent->_position.z, yw->GetColor(11)));

            CoopTargets::View tv;
            if ( CoopTargets::g_guest )
            {
                // a shared guest: the host's target of the squad it drives (src/coop_targets.h)
                if ( yw->_userUnit->IsParentMyRobo() && CoopTargets::Look(yw, yw->_userUnit, &tv) &&
                     (tv.pk == CoopTargets::K_CELL || (tv.pk == CoopTargets::K_UNIT && tv.pUnit)) )
                    MAP_STEER_SITE(sub_4F68FC(yw->_userUnit->_position.x, yw->_userUnit->_position.z, tv.px, tv.pz, yw->GetColor(9)));
            }
            else if ( yw->_userUnit->IsParentMyRobo() )
            {
                int v7 = 0;
                float a5, a6;

                if ( yw->_userUnit->_primTtype == BACT_TGT_TYPE_CELL )
                {
                    a5 = yw->_userUnit->_primTpos.x;
                    a6 = yw->_userUnit->_primTpos.z;
                    v7 = 1;
                }
                else if ( yw->_userUnit->_primTtype == BACT_TGT_TYPE_UNIT )
                {
                    a5 = yw->_userUnit->_primT.pbact->_position.x;
                    a6 = yw->_userUnit->_primT.pbact->_position.z;
                    v7 = 1;
                }

                if ( v7 )
                    MAP_STEER_SITE(sub_4F68FC(yw->_userUnit->_position.x, yw->_userUnit->_position.z, a5, a6, yw->GetColor(9)));
            }
        }
    }
    else
    {
        if ( robo_map.field_1EC & 4 )
        {
            for (NC_STACK_ypabact* const comm: yw->_cmdrsRemap)
            {
                if (comm->_status != BACT_STATUS_DEAD)
                    sub_4F72E8(yw, comm);

                for( NC_STACK_ypabact* &kid : comm->_kidList )
                {
                    if ( kid->_status != BACT_STATUS_DEAD )
                        sub_4F72E8(yw, kid);
                }
            }
        }
        else
        {
            NC_STACK_ypabact *tmp = yw->ActiveCmdr();
            if ( tmp )
            {
                if ( tmp->_status != BACT_STATUS_DEAD )
                    sub_4F72E8(yw, tmp);
            }
        }

        if ( yw->_userUnit )
        {
            MAP_STEER_SITE(sub_4F68FC(yw->_userUnit->_position.x, 0.0, yw->_userUnit->_position.x, -yw->_mapLength.y, yw->GetColor(13)));
            MAP_STEER_SITE(sub_4F68FC(0.0, yw->_userUnit->_position.z, yw->_mapLength.x, yw->_userUnit->_position.z, yw->GetColor(13)));
        }

        if ( robo_map.field_1E8 & 0x200 )
        {
            int wh = yw->_screenSize.x / 2;
            int hh = yw->_screenSize.y / 2;

            GFX::Engine.raster_func217( yw->GetColor(12) );
            MAP_STEER_SITE(MapSteerNote(dword_516510 - wh, dword_516514 - hh, dword_516518 - wh, dword_51651C - hh));   // (the drag box as drawn)
            
            GFX::Engine.raster_func201( {dword_516510 - wh,
                                         dword_516514 - hh,
                                         dword_516518 - wh,
                                         dword_516514 - hh} );
            GFX::Engine.raster_func201( {dword_516518 - wh,
                                         dword_516514 - hh,
                                         dword_516518 - wh,
                                         dword_51651C - hh} );
            GFX::Engine.raster_func201( {dword_516518 - wh,
                                         dword_51651C - hh,
                                         dword_516510 - wh,
                                         dword_51651C - hh} );
            GFX::Engine.raster_func201( {dword_516510 - wh,
                                         dword_51651C - hh,
                                         dword_516510 - wh,
                                         dword_516514 - hh} );
        }
    }

    if ( yw->_showDebugMode )
        sb_0x4f8f64__sub1__sub0(yw);
}


void sb_0x4f8f64__sub2__sub0(CmdStream *cur, float a1, float a2, char a3, int a4, int a5)
{
    Common::Point tmp = sub_4F681C( {a1, a2} );

    int v8 = tmp.x - a4 / 2 - robo_map.field_200;
    int v9 = tmp.y - a4 / 2 - robo_map.field_204;
    int v10 = v8 + a4;
    int v11 = v9 + a5;

    if ( v8 < robo_map.field_1F8 && v9 < robo_map.field_1FC && v10 > 0 && v11 > 0 )
    {
        int v31;
        if ( v8 >= 0 )
        {
            v31 = 0;
        }
        else
        {
            v31 = -v8;
            v8 = 0;
        }

        int v12;
        if ( v9 >= 0 )
        {
            v12 = 0;
        }
        else
        {
            v12 = -v9;
            v9 = 0;
        }

        int v30;
        if ( v10 <= robo_map.field_1F8 )
            v30 = 0;
        else
            v30 = robo_map.field_1F8 - v8;

        int v32;
        if ( v11 <= robo_map.field_1FC )
            v32 = a5;
        else
            v32 = robo_map.field_1FC - v9;

        FontUA::set_center_xpos(cur, robo_map.field_200 + v8);
        FontUA::set_center_ypos(cur, robo_map.field_204 + v9);


        if ( v12 )
            FontUA::set_yoff(cur, v12);

        if ( v32 )
            FontUA::set_yheight(cur, v32);

        if ( v31 )
        {
            FontUA::set_xoff(cur, v31);
        }
        else if ( v30 )
        {
            FontUA::set_xwidth(cur, v30);
        }

        FontUA::store_u8(cur, a3);
    }
}


void sb_0x4f8f64__sub2(NC_STACK_ypaworld *yw, CmdStream *cur)
{
    int a4 = 4, v4 = 16; // (switch default: the zoom-0 values)

    switch ( robo_map.field_1EE )
    {
    case 0:
        v4 = 16;
        a4 = 4;
        break;

    case 1:
        v4 = 17;
        a4 = 8;
        break;

    case 2:
        v4 = 18;
        a4 = 16;
        break;

    case 3:
        v4 = 19;
        a4 = 32;
        break;

    case 4:
        v4 = 20;
        a4 = 64;
        break;

    default:
        break;
    }

    if ( a4 >= 8 )
    {
        if ( robo_map.field_1EC & 1 )
        {
            FontUA::select_tileset(cur, v4);

            for ( const auto &ps : yw->_powerStations )
            {
                if ( ps.second.pCell )
                {
                    if ( ps.second.pCell->IsCanSee(yw->_userRobo->_owner) )
                    {
                        if ( ps.second.EffectivePower > 0 )
                        {
                            int v9 = 0;
                            
                            vec2d tmp = World::SectorIDToCenterPos2(ps.second.CellId);

                            if ( ps.second.EffectivePower <= 32)
                                v9 = 0x80;
                            else if ( ps.second.EffectivePower <= 64)
                                v9 = 0x81;
                            else if ( ps.second.EffectivePower <= 96)
                                v9 = 0x82;
                            else if ( ps.second.EffectivePower <= 128)
                                v9 = 0x83;
                            else if ( ps.second.EffectivePower <= 160)
                                v9 = 0x84;
                            else if ( ps.second.EffectivePower <= 192)
                                v9 = 0x85;
                            else if ( ps.second.EffectivePower <= 224)
                                v9 = 0x86;
                            else if ( ps.second.EffectivePower <= 256)
                                v9 = 0x87;

                            sub_4F6980(cur, tmp.x, tmp.y, 0x89, a4, a4);
                            sb_0x4f8f64__sub2__sub0(cur, tmp.x, tmp.y, v9, a4, a4 / 8);
                        }
                    }
                }
            }

            for ( const TMapGem &gem : yw->_techUpgrades )
            {
                cellArea &cell = yw->SectorAt(gem.CellId);
                if ( cell.IsCanSee(yw->_userRobo->_owner) )
                {
                    int v13 = 1;

                    if ( cell.PurposeType == cellArea::PT_TECHUPGRADE )
                    {
                        if ( yw->_timeStamp / 300 & 1 )
                            v13 = 0;
                    }

                    if ( v13 )
                    {
                        vec2d tmp = World::SectorIDToCenterPos2( gem.CellId );
                        sub_4F6980(cur, tmp.x, tmp.y, 0x88, a4, a4);
                    }
                }
            }

            for ( const TMapGate &gate : yw->_levelInfo.Gates )
            {
                if ( gate.PCell->PurposeType == cellArea::PT_GATECLOSED )
                {
                    if ( gate.PCell->IsCanSee(yw->_userRobo->_owner) )
                    {
                        vec2d tmp = World::SectorIDToCenterPos2( gate.CellId );
                        sub_4F6980(cur, tmp.x, tmp.y, 0x93, a4, a4);
                    }

                    for ( const TMapKeySector &ks : gate.KeySectors )
                    {
                        if ( ks.PCell )
                        {
                            if ( ks.PCell->IsCanSee(yw->_userRobo->_owner) )
                            {
                                if ( ks.PCell->owner == yw->_userRobo->_owner || yw->_timeStamp / 300 & 1 )
                                {
                                    vec2d tmp = World::SectorIDToCenterPos2( ks.CellId );
                                    sub_4F6980(cur, tmp.x, tmp.y, 0x8A, a4, a4);
                                }
                            }
                        }
                    }
                }
                else if ( gate.PCell->PurposeType == cellArea::PT_GATEOPENED )
                {
                    if ( gate.PCell->IsCanSee(yw->_userRobo->_owner) )
                    {
                        if ( yw->_timeStamp / 300 & 1 )
                        {
                            vec2d tmp = World::SectorIDToCenterPos2( gate.CellId );
                            sub_4F6980(cur, tmp.x, tmp.y, 0x94, a4, a4);
                        }
                    }
                }
            }

            for (const TMapSuperItem &sitem : yw->_levelInfo.SuperItems)
            {
                int v29 = 0;
                int v61 = 0;

                if ( sitem.Type == TMapSuperItem::TYPE_BOMB )
                {
                    v29 = 0x8E;

                    if ( sitem.State == TMapSuperItem::STATE_INACTIVE )
                        v61 = 0x8B;
                    else if ( sitem.State == TMapSuperItem::STATE_ACTIVE ||
                              sitem.State == TMapSuperItem::STATE_STOPPED )
                        v61 = 0x8C;
                    else if ( sitem.State == TMapSuperItem::STATE_TRIGGED )
                        v61 = 0x8D;
                }
                else if ( sitem.Type == TMapSuperItem::TYPE_WAVE )
                {
                    v29 = 0x92;

                    if ( sitem.State == TMapSuperItem::STATE_INACTIVE )
                        v61 = 0x8F;
                    else if ( sitem.State == TMapSuperItem::STATE_ACTIVE ||
                              sitem.State == TMapSuperItem::STATE_STOPPED )
                        v61 = 0x90;
                    else if ( sitem.State == TMapSuperItem::STATE_TRIGGED )
                        v61 = 0x91;
                }

                if ( v61 )
                {
                    int v34 = 0;

                    if ( sitem.PCell->IsCanSee(yw->_userRobo->_owner) )
                    {
                        if ( sitem.PCell->owner == yw->_userRobo->_owner || yw->_timeStamp / 300 & 1 )
                            v34 = 1;
                    }

                    if ( v34 )
                    {
                        vec2d tmp = World::SectorIDToCenterPos2( sitem.CellId );
                        sub_4F6980(cur, tmp.x, tmp.y, v61, a4, a4);
                    }

                    if ( v29 )
                    {
                        for ( const TMapKeySector &ks : sitem.KeySectors )
                        {
                            if ( ks.PCell )
                            {
                                if ( ks.PCell->IsCanSee(yw->_userRobo->_owner) )
                                {
                                    if ( ks.PCell->owner == yw->_userRobo->_owner || yw->_timeStamp / 500 & 1 )
                                    {
                                        vec2d tmp = World::SectorIDToCenterPos2( ks.CellId );
                                        sub_4F6980(cur, tmp.x, tmp.y, v61, a4, a4);
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
    }
}

// The view triangle the map draws for a unit at zoom > 2 (sub_4F6DFC): its corners (a3,v28), (v16,v15), (v27,v29)
// and whether its base is drawn (the host station's and the occupied unit's, which also follow the player's view
// direction). Shared by the drawing and the map's key (MapSteerKey).
static int MapViewTriangle(NC_STACK_ypaworld *yw, NC_STACK_ypabact *bact, float c[6])
{
    int v31 = 0;
    float v33, v35;

    float v21;
    float v22;
    float v23;
    float v24;
    float v25;

    if ( bact == yw->_userRobo )
    {
        v33 = bact->_viewer_rotation.m02;
        v35 = bact->_viewer_rotation.m22;

        if ( bact == yw->_userUnit )
        {
            v21 = -380.0;
            v22 = 380.0;

            v23 = -300.0;
            v24 = 600.0;
            v25 = -300.0;

            v31 = 1;
        }
        else
        {
            v21 = -85.0;
            v22 = 85.0;

            v23 = 0.0;
            v24 = 700.0;
            v25 = 0.0;
        }
    }
    else if ( bact == yw->_userUnit )
    {
        v33 = yw->_viewerRotation.m02;
        v35 = yw->_viewerRotation.m22;

        v21 = -190.0;
        v22 = 190.0;

        v23 = -200.0;
        v24 = 400.0;
        v25 = -200.0;

        v31 = 1;
    }
    else
    {
        v33 = bact->_rotation.m02;
        v35 = bact->_rotation.m22;

        v21 = -40.0;
        v22 = 40.0;

        v23 = 0.0;
        v24 = 350.0;
        v25 = 0.0;
    }

    float v30 = sqrt(POW2(v33) + POW2(v35));
    float v34, v36;

    if ( v30 <= 0.0 )
    {
        v36 = 1.0;
        v34 = 0.0;
    }
    else
    {
        v34 = v33 / v30;
        v36 = v35 / v30;
    }

    float v14 = -v34;

    float a3 = v36 * v21 + v14 * v23 + bact->_position.x;
    float v28 = v34 * v21 + v36 * v23 + bact->_position.z;
    float v16 = v36 * 0.0 + v14 * v24 + bact->_position.x;
    float v15 = v34 * 0.0 + v36 * v24 + bact->_position.z;

    float v27 = v36 * v22 + v14 * v25 + bact->_position.x;
    float v29 = v34 * v22 + v36 * v25 + bact->_position.z;

    c[0] = a3; c[1] = v28; c[2] = v16; c[3] = v15; c[4] = v27; c[5] = v29;
    return v31;
}

void sub_4F6DFC(NC_STACK_ypaworld *yw, CmdStream *cur, int height, int width, NC_STACK_ypabact *bact, int a6)
{
    if ( bact->_status != BACT_STATUS_DEAD && !bact->IsHiddenFor( yw->GetPlayerOwner() ) )
    {
        int v8;

        if ( a6 )
        {
            if ( bact->_bact_type == BACT_TYPES_MISSLE )
                v8 = bact->_owner + 1;
            else
                v8 = yw->_vhclProtos[bact->_vehicleID].type_icon;
        }
        else
        {
            switch ( bact->_bact_type )
            {
            case BACT_TYPES_BACT:
                v8 = bact->_owner + 9;
                break;

            case BACT_TYPES_ROBO:
                switch ( robo_map.field_1EE )
                {
                case 0:
                case 1:
                    v8 = bact->_owner + 0x30;
                    break;

                case 2:
                    v8 = bact->_owner + 0x28;
                    break;

                case 3:
                    v8 = bact->_owner + 0x20;
                    break;

                case 4:
                default: // (a zoom outside 0..4, e.g. from a damaged profile: as zoom 4, the starting zoom)
                    v8 = bact->_owner + 0x18;
                    break;
                }
                break;

            case BACT_TYPES_MISSLE:
                v8 = bact->_owner + 1;
                break;

            case BACT_TYPES_TANK:
            case BACT_TYPES_CAR:
                v8 = bact->_owner + 0x19;
                break;

            case BACT_TYPES_FLYER:
                v8 = bact->_owner + 0x11;
                break;

            case BACT_TYPES_UFO:
                v8 = bact->_owner + 0x21;
                break;

            case BACT_TYPES_GUN:
                v8 = bact->_owner + 0x29;
                break;

            default:
                v8 = 0x41;
                break;
            }
        }

        if ( bact == yw->_userRobo || bact == yw->_userUnit )
            MAP_STEER_SITE(sub_4F6980(cur, bact->_position.x, bact->_position.z, v8, height, width));
        else
            sub_4F6980(cur, bact->_position.x, bact->_position.z, v8, height, width);

        if ( bact->_bact_type != BACT_TYPES_MISSLE && robo_map.field_1EE > 2 )
        {
            float c[6];
            const int v31 = MapViewTriangle(yw, bact, c);
            const SDL_Color clr = v31 ? yw->GetColor(13) : yw->GetColor(bact->_owner);   // (as before: colour 13 exactly with the base)

            if ( bact == yw->_userRobo || bact == yw->_userUnit )
            {
                MAP_STEER_SITE(sub_4F68FC(c[0], c[1], c[2], c[3], clr));
                MAP_STEER_SITE(sub_4F68FC(c[4], c[5], c[2], c[3], clr));
            }
            else
            {
                sub_4F68FC(c[0], c[1], c[2], c[3], clr);
                sub_4F68FC(c[4], c[5], c[2], c[3], clr);
            }

            if ( v31 )
                MAP_STEER_SITE(sub_4F68FC(c[0], c[1], c[4], c[5], clr)); // Also draw base of view triangle
        }

        if ( bact->_bact_type != BACT_TYPES_MISSLE && bact->_bact_type != BACT_TYPES_ROBO && bact->_owner == yw->_userRobo->_owner )
        {
            if ( robo_map.field_1EC & 4 && robo_map.field_1EE > 2 )
            {
                float v32 = (float)bact->_energy / (float)bact->_energy_max;
                int v19;

                if ( v32 > 0.25 )
                {
                    if ( v32 > 0.5 )
                    {
                        if ( v32 > 0.75 )
                            v19 = 0x83;
                        else
                            v19 = 0x82;
                    }
                    else
                    {
                        v19 = 0x81;
                    }
                }
                else
                {
                    v19 = 0x80;
                }

                sub_4F6980(cur, bact->_position.x, bact->_position.z, v19, height, width);
            }
        }
    }
}

NC_STACK_ypabact * sub_4D3C3C(NC_STACK_ypabact *bact)
{
    if ( !bact )
        return NULL;

    if ( !bact->_parent )
        return NULL;

    if ( bact->_parent != bact->_host_station )
        return bact->_parent;

    return bact;
}

void sub_4F7BE8(NC_STACK_ypaworld *yw, CmdStream *cur, NC_STACK_ypabact *bact, int a2, int a4, int a5, int a6)
{
    if ( bact )
    {
        FontUA::select_tileset(cur, a2);

        sub_4F6980(cur, bact->_position.x, bact->_position.z, a4, a5, a6);

        for( NC_STACK_ypabact* &kid : bact->_kidList )
        {
            if ( kid->_status != BACT_STATUS_DEAD )
                sub_4F6980(cur, kid->_position.x, kid->_position.z, a4, a5, a6);
        }
    }
}

int NC_STACK_ypaworld::sb_0x4f8f64__sub3__sub0(const Common::Point &sector)
{
    int enrg = 0;

    for( NC_STACK_ypabact* &v2 : _cells(sector).unitsList )
    {
        if ( v2->_status != BACT_STATUS_DEAD && v2->_status != BACT_STATUS_BEAM )
        {
            if ( v2->_bact_type != BACT_TYPES_ROBO && v2->_bact_type != BACT_TYPES_MISSLE && v2->_bact_type != BACT_TYPES_GUN )
                enrg += (v2->_energy_max + 99) / 100;
        }
    }

    return enrg;
}

void sb_0x4f8f64__sub3__sub1(NC_STACK_ypaworld *yw, const std::string &labl, int tileset_id, CmdStream *cur, int a4, int a5)
{
    int v8 = yw->_guiTiles[tileset_id]->GetWidth(labl);

    Common::Point tmp = sub_4F681C( World::SectorIDToPos2( {a4, a5} ) );

    int v9 = tmp.x - robo_map.field_200;
    int v10 = tmp.y - robo_map.field_204;

    if ( tmp.x - robo_map.field_200 > 0 && v10 > 0 && tmp.x - robo_map.field_200 + v8 < robo_map.field_1F8 && tmp.y - robo_map.field_204 + yw->_guiTiles[tileset_id]->h < robo_map.field_1FC )
    {
        FontUA::select_tileset(cur, tileset_id);
        FontUA::set_center_xpos(cur, robo_map.field_200 + v9);
        FontUA::set_center_ypos(cur, robo_map.field_204 + v10);

        for ( uint8_t c : labl )
            FontUA::store_s8(cur, c);
    }
}

// a shared station on Flies: its flight's destination (the move marker) with what it does there, the same on every seat
// (the host's motion record, src/station_flight_game.h)
void DrawStationFlight(NC_STACK_ypaworld *yw, CmdStream *cur)
{
    float x = 0.0f, z = 0.0f;
    std::string line;
    if ( !StationFlightGame::MapMark(&x, &z, &line) )
        return;
    const int zoom = robo_map.field_1EE;
    const int tiles = zoom <= 1 ? 59 : zoom == 2 ? 60 : zoom == 3 ? 61 : 28;
    FontUA::select_tileset(cur, tiles);
    sub_4F6980(cur, x, z, 0x88, yw->_guiTiles[tiles]->map[1].w, yw->_guiTiles[tiles]->h);
    const Common::Point p = sub_4F681C(vec2d(x, z));
    const int lx = p.x - robo_map.field_200, ly = p.y - robo_map.field_204;
    if ( lx < 0 || ly < 0 || lx >= robo_map.field_1F8 || ly >= robo_map.field_1FC )
        return;
    const int w = std::min(robo_map.field_1F8 - lx - 4, 260);
    if ( w < 24 )
        return;
    FontUA::select_tileset(cur, 15);
    FontUA::set_center_xpos(cur, (int16_t)(p.x + 6));
    FontUA::set_center_ypos(cur, (int16_t)(p.y + 6));
    FontUA::set_txtColor(cur, 255, 230, 120);
    FontUA::FormateClippedText(yw->_guiTiles[15], cur, line, w, 32);
}

void sb_0x4f8f64__sub3(NC_STACK_ypaworld *yw, CmdStream *cur)
{
    int v111;
    int a5;
    int a4;
    int v114;
    int v110;
    int v7;
    int v99;

    switch ( robo_map.field_1EE )
    {
    case 0:
        v111 = 4;
        v114 = 59;
        v110 = 16;
        a5 = yw->_guiTiles[59]->h;
        a4 = yw->_guiTiles[59]->map[1].w;
        v7 = 23;
        v99 = 19;
        break;

    case 1:
        v114 = 59;
        v111 = 8;
        v110 = 17;
        a5 = yw->_guiTiles[59]->h;
        a4 = yw->_guiTiles[59]->map[1].w;
        v7 = 23;
        v99 = 19;
        break;

    case 2:
        v111 = 16;
        v114 = 60;
        v110 = 18;
        a5 = yw->_guiTiles[60]->h;
        a4 = yw->_guiTiles[60]->map[1].w;
        v7 = 22;
        v99 = 18;
        break;

    case 3:
        v110 = 19;
        v111 = 32;
        v114 = 61;
        a5 = yw->_guiTiles[61]->h;
        a4 = yw->_guiTiles[61]->map[1].w;
        v7 = 21;
        v99 = 17;
        break;

    case 4:
    default: // (a zoom outside 0..4, e.g. from a damaged profile: as zoom 4, the starting zoom)
        v110 = 20;
        v111 = 64;
        v114 = 28;
        a5 = yw->_guiTiles[28]->h;
        a4 = yw->_guiTiles[28]->map[1].w;
        v7 = 20;
        v99 = 16;
        break;
    }


#ifdef UA_TEST_HOOKS
    g_mapSteerSite++;   // (the markers that follow the mouse: steered)
#endif
    switch ( yw->_doAction )
    {
    case World::DOACTION_2:
        if ( !(robo_map.field_1E8 & 0x200) )
        {
            if ( yw->_guiActFlags & 0x20 )
            {
                FontUA::select_tileset(cur, v114);

                sub_4F6980(cur, yw->_bactOnMouse->_position.x, yw->_bactOnMouse->_position.z, 0x86, a4, a5);
            }
            else if ( yw->_guiActFlags & 0x10 && yw->_mouseGrabbed == false)
            {
                if ( Relations::Friendly(yw->_cellOnMouse->owner, yw->_userRobo->_owner) && yw->_cellOnMouse->IsCanSee(yw->_userRobo->_owner) )
                {
                    FontUA::select_tileset(cur, v114);

                    sub_4F6980(cur, yw->_cellMouseIsectPos.x, yw->_cellMouseIsectPos.z, 0x88, a4, a5);
                }
                else
                {
                    FontUA::select_tileset(cur, v110);

                    sub_4F6980(cur, yw->_cellOnMouse->CenterPos.x, yw->_cellOnMouse->CenterPos.z, 66, v111, v111);
                }
            }
        }
        break;

    case World::DOACTION_5:
        FontUA::select_tileset(cur, v114);

        sub_4F6980(cur, yw->_bactOnMouse->_position.x, yw->_bactOnMouse->_position.z, 0x85, a4, a5);
        break;

    case World::DOACTION_6:
        FontUA::select_tileset(cur, v110);

        sub_4F6980(cur, yw->_cellOnMouse->CenterPos.x, yw->_cellOnMouse->CenterPos.z, 65, v111, v111);
        break;

    case World::DOACTION_8:
        if ( !(robo_map.field_1E8 & 0x200) )
        {
            if ( yw->_bactOnMouse )
            {
                if ( yw->_bactOnMouse == yw->_userRobo )
                {
                    int v22 = yw->_guiTiles[1]->h;

                    FontUA::select_tileset(cur, 1);

                    sub_4F6980(cur, yw->_bactOnMouse->_position.x, yw->_bactOnMouse->_position.z, v7, v22, v22);
                }
                else
                {
                    NC_STACK_ypabact *v25 = sub_4D3C3C(yw->_bactOnMouse);

                    if ( v25 )
                    {
                        sub_4F7BE8(yw, cur, v25, v114, 0x85, a4, a5);
                    }

                }
            }
        }
        break;

    case World::DOACTION_10:
        FontUA::select_tileset(cur, v114);

        sub_4F6980(cur, yw->_cellMouseIsectPos.x, yw->_cellMouseIsectPos.z, 0x88, a4, a5);
        break;

    default:
        break;
    }
#ifdef UA_TEST_HOOKS
    g_mapSteerSite--;
#endif

    if ( bzda.field_1D0 & 0x20 )
    {
        FontUA::select_tileset(cur, 1);

        int v44 = yw->_guiTiles[1]->h;

        MAP_STEER_SITE(sub_4F6980(cur, yw->_userRobo->_position.x, yw->_userRobo->_position.z, v99, v44, v44));
    }
    else
    {
        if ( yw->_activeCmdrRemapIndex != -1 )
        {
            NC_STACK_ypabact *v47 = yw->ActiveCmdr();

            if ( v47 )
            {
                sub_4F7BE8(yw, cur, v47, v114, 0x84, a4, a5);

                CoopTargets::View tv;
                if ( CoopTargets::g_guest )
                {
                    // a shared guest: the markers of the host's target and route for that squad (src/coop_targets.h)
                    if ( CoopTargets::Look(yw, v47, &tv) )
                    {
                        if ( tv.pk == CoopTargets::K_CELL && tv.pCell )
                        {
                            if ( !Relations::Friendly(tv.pCell->owner, yw->_userRobo->_owner) )
                            {
                                vec2d tmp = World::SectorIDToCenterPos2( tv.pCell->CellId );
                                FontUA::select_tileset(cur, v110);
                                sub_4F6980(cur, tmp.x, tmp.y, 66, v111, v111);
                            }
                            FontUA::select_tileset(cur, v114);
                            sub_4F6980(cur, tv.px, tv.pz, 0x88, a4, a5);
                        }
                        else if ( tv.pk == CoopTargets::K_UNIT && tv.pUnit )
                        {
                            FontUA::select_tileset(cur, v114);
                            sub_4F6980(cur, tv.px, tv.pz, 0x86, a4, a5);
                        }
                        if ( tv.route && tv.count > 0 )
                            for (int i = tv.loop ? 0 : tv.current; i < tv.count; i++)
                            {
                                FontUA::select_tileset(cur, v114);
                                sub_4F6980(cur, tv.pts[i][0], tv.pts[i][1], 0x88, a4, a5);
                            }
                    }
                }
                else if ( v47->_primTtype == BACT_TGT_TYPE_CELL )
                {
                    if ( !Relations::Friendly(v47->_primT.pcell->owner, yw->_userRobo->_owner) )
                    {
                        vec2d tmp = World::SectorIDToCenterPos2( World::PositionToSectorID(v47->_primTpos) );

                        FontUA::select_tileset(cur, v110);

                        sub_4F6980(cur, tmp.x, tmp.y, 66, v111, v111);

                        FontUA::select_tileset(cur, v114);

                        sub_4F6980(cur, v47->_primTpos.x, v47->_primTpos.z, 0x88, a4, a5);
                    }
                    else
                    {
                        FontUA::select_tileset(cur, v114);

                        sub_4F6980(cur, v47->_primTpos.x, v47->_primTpos.z, 0x88, a4, a5);
                    }
                }
                else if ( v47->_primTtype == BACT_TGT_TYPE_UNIT )
                {
                    FontUA::select_tileset(cur, v114);

                    sub_4F6980(cur, v47->_primT.pbact->_position.x, v47->_primT.pbact->_position.z, 0x86, a4, a5);
                }

                if ( !CoopTargets::g_guest && (v47->_status_flg & BACT_STFLAG_WAYPOINT) )
                {
                    if ( v47->_waypoints_count > 0 )
                    {
                        int v68;

                        if ( v47->_status_flg & BACT_STFLAG_WAYPOINTCCL )
                            v68 = 0;
                        else
                            v68 = v47->_current_waypoint;

                        for (int i = v68; i < v47->_waypoints_count; i++)
                        {
                            FontUA::select_tileset(cur, v114);

                            sub_4F6980(cur, v47->_waypoints[i].x, v47->_waypoints[i].z, 0x88, a4, a5);
                        }
                    }
                }
            }
        }
    }

    if ( yw->_userUnit )
    {
        if ( yw->_timeStamp / 300 & 1 )
        {
            FontUA::select_tileset(cur, v114);

            MAP_STEER_SITE(sub_4F6980(cur, yw->_userUnit->_position.x, yw->_userUnit->_position.z, 0x89, a4, a5));
        }
    }

    if ( yw->_lastMsgSender )
    {
        if ( yw->_timeStamp / 300 & 1 )
        {
            FontUA::select_tileset(cur, v114);

            sub_4F6980(cur, yw->_lastMsgSender->_position.x, yw->_lastMsgSender->_position.z, 0x8A, a4, a5);
        }
    }

    for ( const TMapGate &gate : yw->_levelInfo.Gates )
    {
        if ( gate.PCell->PurposeType == cellArea::PT_GATEOPENED )
        {
            int v81 = yw->sb_0x4f8f64__sub3__sub0(gate.CellId);

            int v85 = 1;

            if ( 2 * yw->_beamEnergyCapacity < 2 * v81 )
            {
                v85 = (yw->_timeStamp / 300) & 1; // FLASHING GATES TITLE
            }

            if ( v85 )
                sb_0x4f8f64__sub3__sub1(yw,  fmt::sprintf("%d / %d", 2 * v81, 2 * yw->_beamEnergyCapacity), 0x1F, cur, gate.CellId.x, gate.CellId.y);
        }
    }
}

void sb_0x4f8f64__sub0(NC_STACK_ypaworld *yw, CmdStream *cur)
{
    FontUA::select_tileset(cur, 10);
    FontUA::set_center_xpos(cur, robo_map.x + robo_map.field_234 + robo_map.field_244 - (yw->_screenSize.x / 2));
    FontUA::set_center_ypos(cur, robo_map.y + robo_map.h - (robo_map.field_230 + robo_map.field_240) - (yw->_screenSize.y / 2));

    if ( robo_map.field_1EC & 1 )
        FontUA::store_u8(cur, 97);
    else
        FontUA::store_u8(cur, 65);

    if ( robo_map.field_1EC & 2 )
        FontUA::store_u8(cur, 98);
    else
        FontUA::store_u8(cur, 66);

    if ( robo_map.field_1EC & 4 )
        FontUA::store_u8(cur, 100);
    else
        FontUA::store_u8(cur, 68);

    if ( robo_map.field_1ED == 1 )
        FontUA::store_u8(cur, 102);
    else
        FontUA::store_u8(cur, 70);

    if ( robo_map.field_1E8 & 0x40 )
        FontUA::store_u8(cur, 106);
    else
        FontUA::store_u8(cur, 74);

    if ( robo_map.field_1E8 & 0x80 )
        FontUA::store_u8(cur, 107);
    else
        FontUA::store_u8(cur, 75);
}

// The map window's projection fields (field_1F0..204, used by drawing AND by map clicks,
// sub_4F681C / the input pass) and its clip. The vehicle radar overwrites these fields with
// its own dimensions each frame; the map restores them every frame it is shown, also when
// its last drawing is reused (gfx.h RegionSlot).
static void MapProjection(NC_STACK_ypaworld *yw)
{
    const MapProj p = MapProjFields(yw);   // (the same fields the map's key projects with: MapSteerKey)
    robo_map.field_1F8 = p.f1F8;
    robo_map.field_1FC = p.f1FC;

    robo_map.field_200 = p.f200;
    robo_map.field_204 = p.f204;

    Common::Rect rect;
    rect.left = robo_map.field_200;
    rect.right = robo_map.w - robo_map.field_24C + robo_map.field_200 - 1;
    rect.top = robo_map.y + robo_map.field_23C - (yw->_screenSize.y / 2);
    rect.bottom = robo_map.h - robo_map.field_250 + rect.top - 1;

    robo_map.field_1F0 = p.f1F0;
    robo_map.field_1F4 = p.f1F4;

    GFX::Engine.raster_func211(rect);
}

void sb_0x4f8f64(NC_STACK_ypaworld *yw)
{
    int v41 = 0;

    int v39 = robo_map.field_1EE + 2;

    int a6 = 0;
    int setid = 59;
    switch ( robo_map.field_1EE )
    {
    case 0:
    case 1:
        setid = 59;
        break;

    case 2:
        setid = 60;
        break;

    case 3:
        setid = 61;
        break;

    case 4:
        a6 = 1;
        setid = 28;
        break;
    }

    int height = yw->_guiTiles[setid]->map[128].w;
    int width = yw->_guiTiles[setid]->h;

    MapProjection(yw);   // picking fields + clip (also on frames that reuse the drawing)

    int v33 = robo_map.field_1F0 >> v39;
    int v38 = robo_map.field_1F4 >> v39;
    int v43 = (robo_map.field_1F8 + robo_map.field_1F0) >> v39;
    int vii = (robo_map.field_1FC + robo_map.field_1F4) >> v39;

    if ( v33 < 1 )
        v33 = 1;

    if ( v38 < 1 )
        v38 = 1;

    if ( v43 >= yw->_mapSize.x )
        v43 = yw->_mapSize.x - 1;

    if ( vii >= yw->_mapSize.y )
        vii = yw->_mapSize.y - 1;

    robo_map.t1_cmdbuf_3.clear();
    
    sb_0x4f8f64__sub2(yw, &robo_map.t1_cmdbuf_3);

    FontUA::select_tileset(&robo_map.t1_cmdbuf_3, setid);

    sb_0x4f8f64__sub1(yw);

    for (int v42 = v38; v42 <= vii; v42++)
    {
        for (int j = v33; j <= v43; j++ )
        {
            if ( v41 < 2048 )
            {
                cellArea &cell = yw->_cells(j, v42);

                if ( robo_map.MapViewMask & cell.view_mask )
                {
                    for ( NC_STACK_ypabact* &bct : cell.unitsList )
                    {
                        if ( bct->_bact_type == BACT_TYPES_ROBO )
                        {
                            FontUA::select_tileset(&robo_map.t1_cmdbuf_3, 1);

                            sub_4F6DFC(yw, &robo_map.t1_cmdbuf_3, yw->_guiTiles[1]->h, yw->_guiTiles[1]->map[24].w, bct, 0);

                            FontUA::select_tileset(&robo_map.t1_cmdbuf_3, setid);

                            v41++;
                        }
                        else if ( bct->_bact_type == BACT_TYPES_GUN )
                        {
                            NC_STACK_ypagun *gn = (NC_STACK_ypagun *)bct;

                            if ( !gn->IsRoboGun() || bct == yw->_userUnit )
                            {
                                sub_4F6DFC(yw, &robo_map.t1_cmdbuf_3, height, width, bct, a6);
                                v41++;
                            }
                        }
                        else
                        {
                            sub_4F6DFC(yw, &robo_map.t1_cmdbuf_3, height, width, bct, a6);
                            v41++;
                        }
                    }

                }
            }
        }
    }

    if ( robo_map.field_1E8 & 0x200 )
    {
        for (int l = v38; l <= vii; l++ )
        {
            for (int m = v33; m <= v43; m++ )
            {
                if ( v41 < 2048 )
                {
                    cellArea &cell = yw->_cells(m, l);

                    if ( robo_map.MapViewMask & cell.view_mask )
                    {
                        for ( NC_STACK_ypabact* &bct : cell.unitsList )
                        {
                            if ( bct->_owner == yw->_userRobo->_owner
                                    && bct->_position.x > flt_516524
                                    && bct->_position.z > flt_516528
                                    && bct->_position.x < flt_51652C
                                    && bct->_position.z < flt_516530 )
                            {
                                if ( bct->_bact_type != BACT_TYPES_MISSLE && bct->_bact_type != BACT_TYPES_ROBO && bct->_bact_type != BACT_TYPES_GUN )
                                {
                                    if ( bct->_status != BACT_STATUS_CREATE && bct->_status != BACT_STATUS_BEAM && bct->_status != BACT_STATUS_DEAD )
                                    {
                                        sub_4F6980(&robo_map.t1_cmdbuf_3, bct->_position.x, bct->_position.z, 0x85, height, width);
                                        v41++;
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
    }
    if ( CoopTactical::g_shown )
        CoopTactical::DrawMap(yw, &robo_map.t1_cmdbuf_3, height, width);   // a shared station: the players (src/coop_tactical.h)
    if ( CoopPing::g_any )
        CoopPing::DrawMap(yw, &robo_map.t1_cmdbuf_3);   // ... and their pings (src/coop_ping.h)
    if ( StationFlightGame::Flies() )
        DrawStationFlight(yw, &robo_map.t1_cmdbuf_3);   // the station's confirmed destination and state, on every seat
    sb_0x4f8f64__sub3(yw, &robo_map.t1_cmdbuf_3);
    sb_0x4f8f64__sub0(yw, &robo_map.t1_cmdbuf_3);
    FontUA::set_end(&robo_map.t1_cmdbuf_3);

    GFX::Engine.ProcessDrawSeq(robo_map.t1_cmdbuf_3);
}

void sub_4C157C(NC_STACK_ypaworld *yw)
{
    float v1 = (robo_map.h - robo_map.field_250) * robo_map.field_1E4;
    float v3 = (robo_map.w - robo_map.field_24C) * robo_map.field_1E0;

    float v6 = (yw->_mapSize.x * World::CVSectorLength);
    int v20 = robo_map.w - robo_map.field_248;

    int v17 = ((robo_map.field_1D8 - v3 * 0.5) * v20) / v6;
    int v19 = v20 * v3 / v6;



    if ( v19 >= robo_map.field_228 )
    {
        if ( v19 > v20 )
            v19 = v20;
    }
    else
    {
        v17 -= (robo_map.field_228 - v19) >> 1;
        v19 = robo_map.field_228;
    }

    if ( v17 < 0 )
        v17 = 0;

    if ( v17 + v19 > v20 )
        v17 = v20 - v19;

    robo_map.field_1CC = v20;
    robo_map.field_1CE = v17;
    robo_map.field_1D0 = v19;




    float v15 = -(robo_map.field_1DC + v1 * 0.5);
    float v14 = (yw->_mapSize.y * World::CVSectorLength);

    v20 = robo_map.h - robo_map.field_250;
    v19 = (v20 * v1 / v14);

    int v18 = ((v20 * v15) / v14);


    if ( v19 >= robo_map.field_228 )
    {
        if ( v19 > v20 )
            v19 = v20;
    }
    else
    {
        v18 -= (robo_map.field_228 - v19) >> 1;
        v19 = robo_map.field_228;
    }

    if ( v18 < 0 )
        v18 = 0;

    if ( v19 + v18 > v20 )
        v18 = v20 - v19;

    robo_map.field_1D2 = v20;
    robo_map.field_1D4 = v18;
    robo_map.field_1D6 = v19;
}

void sub_4C0C00(NC_STACK_ypaworld *yw)
{
    int v20 = robo_map.x - (yw->_screenSize.x / 2);
    int v21 = robo_map.y - (yw->_screenSize.y / 2);
    int v22 = robo_map.w;
    int v23 = robo_map.h;

    robo_map.buttons[0] = ButtonBox(robo_map.w - yw->_fontDefCloseW,     0,
                                    yw->_fontDefCloseW,    yw->_fontH);

    robo_map.buttons[2] = ButtonBox(robo_map.w - 2 * yw->_fontDefCloseW, 0,
                                    yw->_fontDefCloseW,    yw->_fontH);

    robo_map.buttons[1] = ButtonBox(0, 0,
                                    robo_map.buttons[2].x - robo_map.field_238, yw->_fontH);

    robo_map.buttons[9] = ButtonBox(robo_map.buttons[2].x - robo_map.field_238, 0,
                                    robo_map.field_238,       yw->_fontH);

    int v5 = robo_map.field_234 + robo_map.field_244;

    for (int i = 3; i < 9; i++)
    {
        robo_map.buttons[i] = ButtonBox(v5,  v23 - robo_map.field_240 - robo_map.field_230,
                                        robo_map.field_22C,  robo_map.field_230);

        v5 += robo_map.field_22C;
    }

    int v7;

    if ( robo_map.field_1E8 & 0x20 )
        v7 = 's'; //default fon
    else
        v7 = 'q'; //default fon (
    
    robo_map.cmdCommands.clear();

    // a skirmish names the computer ally in the map's title (its units and sectors show in its faction's colour)
    GuiBase::FormateTitle(yw, v20, v21, v22, Skirmish::MapTitle(Locale::Text::WinName(Locale::WINNAME_MAP)), &robo_map.cmdCommands,
                          v7, robo_map.flags);

    FontUA::next_line(&robo_map.cmdCommands);
    FontUA::reset_tileset(&robo_map.cmdCommands, 13);

    FontUA::store_u8(&robo_map.cmdCommands, 65);

    FontUA::next_line(&robo_map.cmdCommands);
    FontUA::reset_tileset(&robo_map.cmdCommands, 12);

    int v13 = v23 - robo_map.field_250 - 1;
    while (v13 > yw->_fontVScrollH)
    {
        FontUA::store_u8(&robo_map.cmdCommands, 65);
        FontUA::next_line(&robo_map.cmdCommands);

        v13 -= yw->_fontVScrollH;
    }

    if ( v13 > 1 )
    {
        FontUA::set_yheight(&robo_map.cmdCommands, v13 - 1);
        FontUA::store_u8(&robo_map.cmdCommands, 65);
        FontUA::next_line(&robo_map.cmdCommands);
    }

    FontUA::reset_tileset(&robo_map.cmdCommands, 13);
    FontUA::store_u8(&robo_map.cmdCommands, 66);
    FontUA::next_line(&robo_map.cmdCommands);

    FontUA::include(&robo_map.cmdCommands, 0);
    FontUA::include(&robo_map.cmdCommands, 1);
    FontUA::include(&robo_map.cmdCommands, 2);
    FontUA::set_end(&robo_map.cmdCommands);
}

void sub_4C0FEC(NC_STACK_ypaworld *yw)
{
    int v1 = robo_map.x - (yw->_screenSize.x / 2);
    int v3 = robo_map.y + robo_map.h - robo_map.field_240 - (yw->_screenSize.y / 2);

    robo_map.buttons[13] = ButtonBox(0, robo_map.h - robo_map.field_240,
                                     robo_map.field_1CE, robo_map.field_240);

    robo_map.buttons[14] = ButtonBox(robo_map.field_1CE, robo_map.h - robo_map.field_240,
                                     robo_map.field_1D0, robo_map.field_240);

    robo_map.buttons[16] = ButtonBox(robo_map.w - robo_map.field_248,  robo_map.h - robo_map.field_240,
                                     robo_map.field_248,  robo_map.field_240);

    robo_map.buttons[15] = ButtonBox(robo_map.field_1D0 + robo_map.field_1CE,   robo_map.h - robo_map.field_240,
                                     robo_map.field_1CC - robo_map.field_1CE - robo_map.field_1D0,   robo_map.field_240);

    robo_map.t1_cmdbuf_2.clear();

    FontUA::select_tileset(&robo_map.t1_cmdbuf_2, 11);
    FontUA::set_center_xpos(&robo_map.t1_cmdbuf_2, v1);
    FontUA::set_center_ypos(&robo_map.t1_cmdbuf_2, v3);

    int v4 = robo_map.field_1CE;

    if ( v4 > 0 )
    {
        FontUA::store_u8(&robo_map.t1_cmdbuf_2, 65);
        if ( v4 > 1 )
        {
            FontUA::op17(&robo_map.t1_cmdbuf_2, v4);
            FontUA::store_u8(&robo_map.t1_cmdbuf_2, 66);
        }
    }

    FontUA::store_u8(&robo_map.t1_cmdbuf_2, 68);

    FontUA::op17(&robo_map.t1_cmdbuf_2, robo_map.field_1D0 + v4 - 1);

    FontUA::store_u8(&robo_map.t1_cmdbuf_2, 69);
    FontUA::store_u8(&robo_map.t1_cmdbuf_2, 70);


    int v11 = v4 + robo_map.field_1D0;
    if ( v11 < robo_map.field_1CC )
    {
        if ( v11 < robo_map.field_1CC - 1 )
        {
            FontUA::op17(&robo_map.t1_cmdbuf_2, robo_map.field_1CC - 1);

            FontUA::store_u8(&robo_map.t1_cmdbuf_2, 66);
        }
        FontUA::store_u8(&robo_map.t1_cmdbuf_2, 67);
    }

    FontUA::store_u8(&robo_map.t1_cmdbuf_2, 71);

    FontUA::set_end(&robo_map.t1_cmdbuf_2);
}

void sub_4C1214(NC_STACK_ypaworld *yw)
{
    int v2 = robo_map.x + robo_map.w - robo_map.field_248 - (yw->_screenSize.x / 2);
    int v3 = robo_map.y + robo_map.field_23C - (yw->_screenSize.y / 2);

    robo_map.buttons[10] = ButtonBox(robo_map.w - robo_map.field_248,    robo_map.field_23C,
                                     robo_map.field_248,   robo_map.field_1D4);

    robo_map.buttons[11] = ButtonBox(robo_map.w - robo_map.field_248,    robo_map.field_1D4 + robo_map.field_23C,
                                     robo_map.field_248,   robo_map.field_1D6);

    robo_map.buttons[12] = ButtonBox(robo_map.w - robo_map.field_248,    robo_map.field_1D6 + robo_map.field_1D4 + robo_map.field_23C,
                                     robo_map.field_248,   robo_map.field_1D2 - robo_map.field_1D4 - robo_map.field_1D6);

    robo_map.t1_cmdbuf_1.clear();

    FontUA::set_center_xpos(&robo_map.t1_cmdbuf_1, v2);
    FontUA::set_center_ypos(&robo_map.t1_cmdbuf_1, v3);


    if ( robo_map.field_1D4 > 0 )
    {
        FontUA::reset_tileset(&robo_map.t1_cmdbuf_1, 13);

        FontUA::store_u8(&robo_map.t1_cmdbuf_1, 67);
        FontUA::next_line(&robo_map.t1_cmdbuf_1);

        FontUA::reset_tileset(&robo_map.t1_cmdbuf_1, 12);

        int v9 = robo_map.field_1D4 - 1;

        while (v9 >= yw->_fontVScrollH )
        {
            FontUA::store_u8(&robo_map.t1_cmdbuf_1, 66);
            FontUA::next_line(&robo_map.t1_cmdbuf_1);

            v9 -= yw->_fontVScrollH;
        }

        if ( v9 > 0 )
        {
            FontUA::set_yheight(&robo_map.t1_cmdbuf_1, v9);
            FontUA::store_u8(&robo_map.t1_cmdbuf_1, 66);
            FontUA::next_line(&robo_map.t1_cmdbuf_1);
        }
    }

    if ( robo_map.field_1D6 > 0 )
    {
        FontUA::reset_tileset(&robo_map.t1_cmdbuf_1, 13);
        FontUA::store_u8(&robo_map.t1_cmdbuf_1, 69);

        FontUA::next_line(&robo_map.t1_cmdbuf_1);

        FontUA::reset_tileset(&robo_map.t1_cmdbuf_1, 12);


        int v14 = robo_map.field_1D6 - 1;

        while ( v14 > yw->_fontVScrollH )
        {
            FontUA::store_u8(&robo_map.t1_cmdbuf_1, 67);
            FontUA::next_line(&robo_map.t1_cmdbuf_1);

            v14 -= yw->_fontVScrollH;
        }

        if ( v14 > 1 )
        {
            FontUA::set_yheight(&robo_map.t1_cmdbuf_1, v14 - 1);
            FontUA::store_u8(&robo_map.t1_cmdbuf_1, 67);
            FontUA::next_line(&robo_map.t1_cmdbuf_1);
        }

        FontUA::reset_tileset(&robo_map.t1_cmdbuf_1, 13);

        FontUA::store_u8(&robo_map.t1_cmdbuf_1, 70);
        FontUA::next_line(&robo_map.t1_cmdbuf_1);
    }

    int v21 = robo_map.field_1D2 - robo_map.field_1D4 - robo_map.field_1D6;

    if ( v21 > 0 )
    {
        FontUA::reset_tileset(&robo_map.t1_cmdbuf_1, 12);

        while ( v21 > yw->_fontVScrollH )
        {
            FontUA::store_u8(&robo_map.t1_cmdbuf_1, 66);
            FontUA::next_line(&robo_map.t1_cmdbuf_1);

            v21 -= yw->_fontVScrollH;
        }

        if ( v21 > 1 )
        {
            FontUA::set_yheight(&robo_map.t1_cmdbuf_1, v21 - 1);

            FontUA::store_u8(&robo_map.t1_cmdbuf_1, 66);
            FontUA::next_line(&robo_map.t1_cmdbuf_1);
        }
        FontUA::reset_tileset(&robo_map.t1_cmdbuf_1, 13);

        FontUA::store_u8(&robo_map.t1_cmdbuf_1, 68);
        FontUA::next_line(&robo_map.t1_cmdbuf_1);
    }
    FontUA::set_end(&robo_map.t1_cmdbuf_1);
}



void sub_4F6114(NC_STACK_ypaworld *yw, int a2, CmdStream *cmdbuf, int a3, int a4, int a5, int a6, int a7, mapFunc ffunc, int xpos, int ypos)
{
    int v33;

    if ( a2 == 4)
        v33 = 2;
    else if ( a2 == 8)
        v33 = 3;
    else if ( a2 == 16 )
        v33 = 4;
    else if ( a2 == 32 )
        v33 = 5;
    else if ( a2 == 64 )
        v33 = 6;
    else
    {
        ypa_log_out("yw_maprnd.c/yw_RMapLego(): wrong size\n");

        FontUA::set_end(cmdbuf);
        return ;
    }

    FontUA::set_center_xpos(cmdbuf, xpos);
    FontUA::set_center_ypos(cmdbuf, ypos);

    int msk = a2 - 1;

    FontUA::reset_tileset(cmdbuf, a7);

    int row = a4;

    while (row < a6)
    {
        int v37 = 0;
        int col = a3;
        int v17 = row >> v33;

        if ( msk & row )
        {
            FontUA::set_yoff(cmdbuf, row & msk);

            row += a2 - (msk & row);
        }
        else
        {
            if ( a6 - row >= a2 )
            {
                row += a2;
            }
            else
            {
                FontUA::set_yheight(cmdbuf, a6 - row);

                row = a6;
            }
        }

        if ( col & msk )
        {
            int v37_4 = msk & col;

            int v21 = ffunc(yw, col >> v33, v17) & 0xFF;

            if ( v21 )
            {
                FontUA::set_xoff(cmdbuf, v37_4);
                FontUA::store_u8(cmdbuf, v21);

                v37 = 0;
            }
            else
            {
                v37 = a2 - v37_4;

                FontUA::add_xpos(cmdbuf, v37);
            }

            col += a2 - v37_4;
        }

        while ( col < a5 - a2 )
        {
            int v24 = ffunc(yw, col >> v33, v17) & 0xFF;

            if ( v24 )
            {
                FontUA::store_u8(cmdbuf, v24);

                v37 = 0;
            }
            else
            {
                if ( v37 <= 0 )
                {
                    v37 = a2;

                    FontUA::add_xpos(cmdbuf, v37);
                }
                else
                {
                    v37 += a2;

                    //pcur -= 2; //HACKY rewrite
                    cmdbuf->pop_back();
                    cmdbuf->pop_back();
                    FontUA::store_s16(cmdbuf, v37);
                }
            }

            col += a2;
        }

        if ( a5 - col > 0 )
        {
            int v28 = ffunc(yw, col >> v33, v17) & 0xFF;
            if ( v28 )
            {
                FontUA::set_xwidth(cmdbuf, a5 - col);
                FontUA::store_u8(cmdbuf, v28);
            }
        }
        FontUA::next_line(cmdbuf);

    }
}



int sub_4F60A4(NC_STACK_ypaworld *yw, int x, int y)
{
    if ( yw->IsSector( {x, y} ) )
    {
        if ( (robo_map.field_1EC & 3) && (robo_map.MapViewMask & yw->_cells(x, y).view_mask) )
            return 0;
        else
            return 9;
    }
    else
        return 9;
}

int sub_4F6048(NC_STACK_ypaworld *yw, int x, int y)
{
    if ( yw->IsSector( {x, y} ) )
    {
        cellArea &v4 = yw->_cells(x, y);

        if ( robo_map.MapViewMask & v4.view_mask )
        {
            if ( !v4.owner )
                return 8;
            else
                return v4.owner;
        }
    }

    return 0;
}

int sub_4F5FE0(NC_STACK_ypaworld *yw, int x, int y)
{
    if ( yw->IsSector( {x, y} ) )
    {
        cellArea &v6 = yw->_cells(x, y);

        if ( robo_map.MapViewMask & v6.view_mask )
            return yw->_secTypeArray[v6.type_id].GUIElementID;
    }

    return 0;
}

int sub_4F5CEC(NC_STACK_ypaworld *yw, int x, int y)
{
    int v9 = x / 4;
    int v8 = x & 3;
    int v7 = y / 4;
    int v27 = y & 3;

    if ( !yw->IsSector( {v9, v7} ) )
        return 0;

    cellArea &v12 = yw->_cells(v9, v7);

    if ( !(robo_map.MapViewMask & v12.view_mask) )
        return 0;

    if ( v8 && v27 )
    {
        if ( v12.SectorType == 1 )
        {
            TLego *v26 = &yw->_legoArray[ yw->GetLegoBld(&v12, 0, 0) ];
            int v25 = (16 * (v27 - 1) + v8 - 1 + v26->GUIElementID) & 0xFF;
            return v25;
        }
        else
        {
            TLego *v26 = &yw->_legoArray[ yw->GetLegoBld(&v12, v8 - 1, 2 - (v27 - 1))  ];
            return v26->GUIElementID;
        }
    }
    else
    {
        if ( v9 < 1 || v7 < 1 )
            return 1;

        int v13 = 0;

        cellArea *v15;
        cellArea *v16;
        cellArea *v17;

        if ( v8 )
        {
            v15 = &v12;
            v16 = &yw->_cells(v9, v7 - 1);
            v17 = &yw->_cells(v9, v7 - 1);
        }
        else if ( v27 )
        {
            v17 = &yw->_cells(v9 - 1, v7);
            v15 = &yw->_cells(v9 - 1, v7);
            v16 = &v12;
        }
        else
        {
            v15 = &yw->_cells(v9 - 1, v7);
            v16 = &yw->_cells(v9, v7 - 1);
            v17 = &yw->_cells(v9 - 1, v7 - 1);
        }


        if ( fabs(v17->height - v16->height) >= 500.0 )
            v13 = 1;

        if ( fabs(v15->height - v12.height) >= 500.0 )
            v13 |= 2;

        if ( fabs(v17->height - v15->height) >= 500.0 )
            v13 |= 4;

        if ( fabs(v16->height - v12.height) >= 500.0 )
            v13 |= 8;

        if ( v13 == 12 )
        {
            if ( v17->height <= v15->height )
                v13 = 0xFD;
            else
                v13 = 0xFC;
        }
        else if ( v13 == 3 )
        {
            if ( v17->height <= v16->height )
                v13 = 0xFF;
            else
                v13 = 0xFE;
        }

        int v22 = (v13 - 16) & 0xFF;
        return (v22 << 8) | v22;
    }
}

void sb_0x4f6650__sub0(NC_STACK_ypaworld *yw, CmdStream *cmdbuf, int xpos, int ypos, int w, int h)
{
    float v7 = robo_map.field_1D8 / robo_map.field_1E0;
    float v8 = -robo_map.field_1DC / robo_map.field_1E4;
    int v9 = v7 - (w / 2);
    int v23 = w + v9;
    int v10 = v8 - (h / 2);
    int v22 = h + v10;

    sub_4F6114(yw, 4 << robo_map.field_1EE, cmdbuf, v9, v10, v23, v22, robo_map.field_1EE + 50, sub_4F60A4, xpos, ypos);

    if ( robo_map.field_1EC & 2 )
        sub_4F6114(yw, 4 << robo_map.field_1EE, cmdbuf, v9, v10, v23, v22, robo_map.field_1EE + 50, sub_4F6048, xpos, ypos);

    if ( robo_map.field_1EC & 1 )
    {
        switch ( robo_map.field_1EE )
        {
        case 0:
            sub_4F6114(yw, 4, cmdbuf, v9, v10, v23, v22, 43, sub_4F5FE0, xpos, ypos);
            break;

        case 1:
            sub_4F6114(yw, 8, cmdbuf, v9, v10, v23, v22, 44, sub_4F5FE0, xpos, ypos);
            break;

        case 2:
            sub_4F6114(yw, 4, cmdbuf, v9 + 2, v10 + 2, v23 + 2, v22 + 2, 42, sub_4F5CEC, xpos, ypos);
            break;

        case 3:
            sub_4F6114(yw, 8, cmdbuf, v9 + 4, v10 + 4, v23 + 4, v22 + 4, 41, sub_4F5CEC, xpos, ypos);
            break;

        case 4:
            sub_4F6114(yw, 16, cmdbuf, v9 + 8, v10 + 8, v23 + 8, v22 + 8, 40, sub_4F5CEC, xpos, ypos);
            break;
        }
    }
}

void sb_0x4f6650(NC_STACK_ypaworld *yw, CmdStream *cmdbuf, int x, int y)
{
    sb_0x4f6650__sub0(yw, cmdbuf, x, y, robo_map.w - robo_map.field_24C, robo_map.h - robo_map.field_250);
    FontUA::set_end(cmdbuf);
}

void sub_4C1814(NC_STACK_ypaworld *yw, int a2, int a3)
{
    float v15 = yw->_mapSize.x * World::CVSectorLength;
    float v12 = yw->_mapSize.y * World::CVSectorLength;

    float v4 = a2 * robo_map.field_1E0;
    float v13 = v4 * 0.5;

    if ( v4 <= v15 )
    {
        if ( robo_map.field_1D8 - v13 >= 0.0 )
        {
            if ( robo_map.field_1D8 + v13 > v15 )
                robo_map.field_1D8 = v15 - v13;
        }
        else
        {
            robo_map.field_1D8 = v13;
        }
    }
    else
    {
        robo_map.field_1D8 = v15 * 0.5;
    }

    float v8 = a3 * robo_map.field_1E4;
    float v14 = v8 * 0.5;

    if ( v8 > v12 )
    {
        robo_map.field_1DC = -v12 * 0.5;
    }
    else
    {
        if ( robo_map.field_1DC + v14 > 0.0 )
        {
            robo_map.field_1DC = -v8 * 0.5;
        }
        else
        {
            if ( robo_map.field_1DC - v14 < -v12 )
                robo_map.field_1DC = -v12 + v14;
        }
    }
}

void MapRoboUpdateMapInt(NC_STACK_ypaworld *yw)
{
    robo_map.buttons[17] = ButtonBox(robo_map.field_244,
                                     robo_map.field_23C,
                                     robo_map.w - robo_map.field_24C,
                                     robo_map.h - robo_map.field_250);

    int v15 = robo_map.x + robo_map.field_244 - (yw->_screenSize.x / 2);
    int v14 = robo_map.y + robo_map.field_23C - (yw->_screenSize.y / 2);

    robo_map.t1_cmdbuf_3.clear();
    sb_0x4f6650(yw, &robo_map.t1_cmdbuf_3, v15, v14);
}

void  sb_0x451034__sub2(NC_STACK_ypaworld *yw)
{
    robo_map.t1_cmdbuf_1.reserve(256);
    robo_map.t1_cmdbuf_2.reserve(256);
    robo_map.t1_cmdbuf_3.reserve(32768);

    robo_map.flags = (GuiBase::FLAG_WITH_HELP | GuiBase::FLAG_CLOSED | GuiBase::FLAG_WITH_CLOSE | GuiBase::FLAG_WITH_DRAGBAR);
    robo_map.field_228 = 8;
    robo_map.field_22C = yw->_guiTiles[10]->map[65].w;
    robo_map.field_230 = yw->_guiTiles[10]->h;
    robo_map.field_234 = 4;
    robo_map.field_238 = yw->_guiTiles[0]->map[113].w;
    robo_map.field_23C = yw->_fontH;
    robo_map.field_240 = yw->_fontHScrollH;
    robo_map.field_244 = yw->_guiTiles[12]->map[65].w;
    robo_map.field_248 = yw->_fontVBScrollW;
    robo_map.field_24C = robo_map.field_248 + robo_map.field_244;
    robo_map.field_250 = robo_map.field_240 + robo_map.field_23C;
    robo_map.field_210 = robo_map.field_248 + 7 * robo_map.field_22C + robo_map.field_244 + 8;
    robo_map.field_212 = robo_map.field_240 + robo_map.field_23C + 96;
    robo_map.field_214 = 32000;
    robo_map.field_216 = 32000;
    robo_map.x = 0;
    robo_map.y = yw->_upScreenBorder;
    robo_map.w = 2 * yw->_screenSize.x / 3;
    robo_map.h = 2 * yw->_screenSize.y / 3;
    robo_map.field_1EE = 4;
    robo_map.field_1EC = 7;
    robo_map.buttons.resize(18);

    robo_map.cmdCommands.reserve(512);
    robo_map.cmdInclude = {&robo_map.t1_cmdbuf_1, &robo_map.t1_cmdbuf_2, &robo_map.t1_cmdbuf_3};

    robo_map.postDraw = sb_0x4f8f64;

    if ( yw->_userRobo )
    {
        robo_map.field_1D8 = yw->_userRobo->_position.x;
        robo_map.field_1DC = yw->_userRobo->_position.z;
    }
    else
    {
        robo_map.field_1DC = -39000.0;
        robo_map.field_1D8 = 39000.0;
    }

    switch ( robo_map.field_1EE )
    {
    case 0:
        robo_map.field_1E4 = 300.0;
        robo_map.field_1E0 = 300.0;
        break;

    case 1:
        robo_map.field_1E4 = 150.0;
        robo_map.field_1E0 = 150.0;
        break;

    case 2:
        robo_map.field_1E4 = 75.0;
        robo_map.field_1E0 = 75.0;
        break;

    case 3:
        robo_map.field_1E4 = 37.5;
        robo_map.field_1E0 = 37.5;
        break;

    case 4:
        robo_map.field_1E4 = 18.75;
        robo_map.field_1E0 = 18.75;
        break;
    }

    robo_map.field_1ED = 0;
    robo_map.field_1E8 = 0;
    robo_map.MapViewMask = cellArea::ViewMask(1);

    robo_map.field_254 = 0.45;
    robo_map.field_258 = 0;
    robo_map.field_25C = 0.95;
    robo_map.field_260 = 0.6;

    robo_map.field_208 = yw->_screenSize.x - robo_map.field_210;
    robo_map.field_20A = yw->_screenSize.y - yw->_downScreenBorder - robo_map.field_212;
    robo_map.field_20C = robo_map.field_210;
    robo_map.field_20E = robo_map.field_212;

    sub_4C157C(yw);
    sub_4C0C00(yw);
    sub_4C0FEC(yw);
    sub_4C1214(yw);
    MapRoboUpdateMapInt(yw);
    sub_4C1814(yw, robo_map.field_1CC - robo_map.field_244, robo_map.field_1D2);
}


// A saved window rectangle that no longer fits the mission canvas (a smaller logical size: Interface size AUTO,
// another resolution) is brought inside it, keeping its size where it can and its open state, instead of being
// dropped (1998 dropped it: the window came back closed at its default place). One that fits is left alone.
// False only when the canvas cannot hold the window's minimum size.
static bool yw_RefitSaved(NC_STACK_ypaworld *yw, int32_t *x, int32_t *y, int32_t *w, int32_t *h, int minW, int minH,
                          const char *what)
{
    const DisplayLayout::Box area(0, yw->_upScreenBorder, yw->_screenSize.x,
                                  yw->_screenSize.y - yw->_downScreenBorder - yw->_upScreenBorder);
    DisplayLayout::Box b(*x, *y, *w, *h);
    const bool fits = b.x >= 0 && b.w > 0 && b.h > 0 && // (a malformed rectangle is never "fitting")
                      b.y >= area.y && b.x + b.w <= area.x + area.w && b.y + b.h <= area.y + area.h; // the 1998 test
    if ( fits )
        return true;
#ifdef __ANDROID__
    return false;  // the Quest keeps the 1998 behaviour: a window that does not fit is dropped
#else
#ifdef UA_VR_ENABLED
    if ( VR::Active() )
        return false;
#endif
    if ( GFX::Engine.VRMode() || b.x < 0 || b.y < 0 || b.w <= 0 || b.h <= 0 )
        return false;  // VR, or a malformed rectangle: dropped as in 1998, never clamped
#endif
    if ( !DisplayFit::ClampBox(&b, area, minW, minH) )
        return false;
    printf("ui: saved %s window %d,%d %dx%d refit to %d,%d %dx%d (canvas %dx%d)\n", what, *x, *y, *w, *h, b.x, b.y, b.w,
           b.h, yw->_screenSize.x, yw->_screenSize.y);
    *x = b.x;
    *y = b.y;
    *w = b.w;
    *h = b.h;
    return true;
}

void sub_4C32A8(NC_STACK_ypaworld *yw, TMFWinStatus *status)
{
    if ( status->Valid )
        status->Valid = yw_RefitSaved(yw, &status->Rect.x, &status->Rect.y, &status->Rect.w, &status->Rect.h,
                                      robo_map.field_210, robo_map.field_212, "map");

    // the map's other rectangle (Data 3..6: x, y, w, h; empty = none, handled by the caller)
    if ( status->Valid && status->Data[5] && status->Data[6] )
        status->Valid = yw_RefitSaved(yw, &status->Data[3], &status->Data[4], &status->Data[5], &status->Data[6],
                                      robo_map.field_210, robo_map.field_212, "map (other size)");
}

void sub_4C1970(NC_STACK_ypaworld *yw, int a2)
{
    if ( a2 == 1 )
        robo_map.field_1EE++;
    else if ( a2 == 2 )
        robo_map.field_1EE--;


    if ( robo_map.field_1EE > 4 )
        robo_map.field_1EE = 4;
    else if ( robo_map.field_1EE < 1 )
        robo_map.field_1EE = 1;

    switch ( robo_map.field_1EE )
    {
    case 0:
        robo_map.field_1E4 = 300.0;
        robo_map.field_1E0 = 300.0;
        break;

    case 1:
        robo_map.field_1E4 = 150.0;
        robo_map.field_1E0 = 150.0;
        break;

    case 2:
        robo_map.field_1E4 = 75.0;
        robo_map.field_1E0 = 75.0;
        break;

    case 3:
        robo_map.field_1E4 = 37.5;
        robo_map.field_1E0 = 37.5;
        break;

    case 4:
        robo_map.field_1E4 = 18.75;
        robo_map.field_1E0 = 18.75;
        break;
    }
}

int sb_0x451034__sub3(NC_STACK_ypaworld *yw)
{
    bzda = bzd();

    int v3 = yw->_screenSize.x - 11 * yw->_iconOrderW;
    bzda.field_8FC = v3 / 4;

    int v5;
    if ( yw->_screenSize.x >= 512 )
        v5 = 7 * yw->_guiTiles[0]->map[87].w;
    else
        v5 = 9 * yw->_guiTiles[0]->map[87].w;

    bzda.field_900 = 2 * v5;
    bzda.field_904 = bzda.field_8FC / 2;
    bzda.field_908 = yw->_iconOrderW + bzda.field_8FC + bzda.field_8FC / 2;
    bzda.field_90C = 2 * yw->_iconOrderW + bzda.field_908 + bzda.field_8FC;
    bzda.field_910 = 5 * yw->_iconOrderW + bzda.field_90C + bzda.field_8FC;
    bzda.field_914 = 1;
    bzda.field_918 = 0;
    bzda.flags = 0;
    bzda.buttons.resize(11);

    bzda.x = 0;
    bzda.y = yw->_screenSize.y - yw->_iconOrderH;
    bzda.w = yw->_screenSize.x;
    bzda.h = yw->_iconOrderH;

    for (int i = 0; i < 11; i++)
        bzda.buttons[i] = ButtonBox();

    bzda.cmdCommands.reserve(1088); 
    bzda.field_1D8 = 0;

    sub_4C3A54(yw);

    bzda.field_8EC = 0;
    bzda.field_8F0 = 0;
    bzda.field_8F4 = 0;
    bzda.field_8F8 = 0;

    if ( bzda.field_1D4 & 1 )
    {
        if ( !(bzda.field_1D8 & 1) )
        {
            bzda.field_1D8 |= 1;
            Input::Engine.AddClickBoxFront(&bzda);
        }
    }

    GuiList::tInit args;
    args.resizeable = false;
    args.numEntries = 8;
    args.shownEntries = 8;
    args.firstShownEntry = 0;
    args.selectedEntry = 0;
    args.maxShownEntries = 16;
    args.withIcon = false;
    args.entryHeight = yw->_fontH;
    args.entryWidth = bzda.field_900;
    args.enabled = true;
    args.vborder = yw->_fontBorderH;
    args.instantInput = true;
    args.keyboardInput = true;

    if ( !gui_lstvw.Init(yw, args) )
        return 0;


    sub_4C32A8(yw, &yw->_roboMapStatus);
    if ( yw->_roboFinderStatus.Valid )
        yw->_roboFinderStatus.Valid = yw_RefitSaved(yw, &yw->_roboFinderStatus.Rect.x, &yw->_roboFinderStatus.Rect.y,
                                                    &yw->_roboFinderStatus.Rect.w, &yw->_roboFinderStatus.Rect.h, 1, 1,
                                                    "squadron");

    sub_4C32A8(yw, &yw->_vhclMapStatus);
    if ( yw->_vhclFinderStatus.Valid )
        yw->_vhclFinderStatus.Valid = yw_RefitSaved(yw, &yw->_vhclFinderStatus.Rect.x, &yw->_vhclFinderStatus.Rect.y,
                                                    &yw->_vhclFinderStatus.Rect.w, &yw->_vhclFinderStatus.Rect.h, 1, 1,
                                                    "squadron (vehicle)");

    if ( !yw->_roboMapStatus.Data[5] || !yw->_roboMapStatus.Data[6] )
        yw->_roboMapStatus.Valid = false;

    if ( !yw->_vhclMapStatus.Data[5] || !yw->_vhclMapStatus.Data[6] )
        yw->_vhclMapStatus.Valid = false;

    // Capture aid (floor captures): UA_CAP_NOWIN=1 starts the level with the
    // map and squadron manager closed, whatever the saved layout says.
    if ( const char *nw = getenv("UA_CAP_NOWIN") )
        if ( nw[0] && strcmp(nw, "0") )
        {
            yw->_roboMapStatus.IsOpen = false;
            yw->_roboFinderStatus.IsOpen = false;
        }

    if ( yw->_roboMapStatus.Valid )
    {
        if ( yw->_roboMapStatus.IsOpen )
        {
            yw->GuiWinOpen(&robo_map);
            yw->GuiWinToFront(&robo_map);
        }
        else
            yw->GuiWinClose(&robo_map);

        robo_map.x = yw->_roboMapStatus.Rect.x;
        robo_map.y = yw->_roboMapStatus.Rect.y;
        robo_map.w = yw->_roboMapStatus.Rect.w;
        robo_map.h = yw->_roboMapStatus.Rect.h;
        robo_map.field_1EC = yw->_roboMapStatus.Data[0];
        robo_map.field_1ED = yw->_roboMapStatus.Data[1];
        robo_map.field_1EE = yw->_roboMapStatus.Data[2];
        robo_map.field_208 = yw->_roboMapStatus.Data[3];
        robo_map.field_20A = yw->_roboMapStatus.Data[4];
        robo_map.field_20C = yw->_roboMapStatus.Data[5];
        robo_map.field_20E = yw->_roboMapStatus.Data[6];

        sub_4C1970(yw, 0);
    }

    // Measurement aid: UA_MAP_RECT=fx,fy,fw,fh[,zoom] opens the host station map with
    // that rect, as fractions of the playfield (zoom 1..4 = the map's own steps).
    // Inert unless set.
    if ( const char *mr = getenv("UA_MAP_RECT") )
    {
        float fx = 0, fy = 0, fw = 0, fh = 0;
        int zoom = -1;
        if ( sscanf(mr, "%f,%f,%f,%f,%d", &fx, &fy, &fw, &fh, &zoom) >= 4 )
        {
            const int top = yw->_upScreenBorder, avail = yw->_screenSize.y - yw->_downScreenBorder - top;
            robo_map.w = std::max((int)robo_map.field_210, std::min(yw->_screenSize.x, (int)(fw * yw->_screenSize.x)));
            robo_map.h = std::max((int)robo_map.field_212, std::min(avail, (int)(fh * avail)));
            robo_map.x = std::min(yw->_screenSize.x - robo_map.w, std::max(0, (int)(fx * yw->_screenSize.x)));
            robo_map.y = top + std::min(avail - robo_map.h, std::max(0, (int)(fy * avail)));
            if ( zoom >= 1 && zoom <= 4 )
                robo_map.field_1EE = zoom;
            sub_4C1970(yw, 0);
            yw->GuiWinOpen(&robo_map);
            yw->GuiWinToFront(&robo_map);
            printf("[MAP_RECT] map %d,%d %dx%d zoom %d (screen %dx%d)\n", robo_map.x, robo_map.y, robo_map.w, robo_map.h,
                   (int)robo_map.field_1EE, yw->_screenSize.x, yw->_screenSize.y);
        }
    }

    if ( yw->_roboFinderStatus.Valid )
    {
        if ( yw->_roboFinderStatus.IsOpen )
        {
            yw->GuiWinOpen(&squadron_manager);
            yw->GuiWinToFront(&squadron_manager);
        }
        else
            yw->GuiWinClose(&squadron_manager);

        squadron_manager.x = yw->_roboFinderStatus.Rect.x;
        squadron_manager.y = yw->_roboFinderStatus.Rect.y;
        squadron_manager.w = yw->_roboFinderStatus.Rect.w;
        squadron_manager.h = yw->_roboFinderStatus.Rect.h;

        squadron_manager.SetRect(yw, -2, -2);
    }

    // Measurement aid: UA_SQUAD_OPEN=1 opens the squadron manager where it is. Inert unless set.
    if ( const char *so = getenv("UA_SQUAD_OPEN") )
        if ( so[0] == '1' )
        {
            yw->GuiWinOpen(&squadron_manager);
            yw->GuiWinToFront(&squadron_manager);
            printf("[SQUAD_OPEN] squadron %d,%d %dx%d (screen %dx%d)\n", squadron_manager.x, squadron_manager.y,
                   squadron_manager.w, squadron_manager.h, yw->_screenSize.x, yw->_screenSize.y);
        }

    return 1;
}

void NC_STACK_ypaworld::FFeedback_Init()
{
    _ffTimeStamp = 0;
    _ffEffectType = -1;
    _ffPeriod = 0;
    _ffMagnitude = 0;
}



void create_info_log(NC_STACK_ypaworld *yw)
{
    info_log = yw_infolog();

    GuiList::tInit args;
    args.title = Locale::Text::WinName(Locale::WINNAME_LOG);
    args.resizeable = true;
    args.numEntries = 1;
    args.shownEntries = 6;
    args.firstShownEntry = 0;
    args.selectedEntry = 0;
    args.maxShownEntries = 24;
    args.minShownEntries = 3;
    args.withIcon = false;
    args.entryHeight = yw->_fontH;
    args.entryWidth = 200;
    args.maxEntryWidth = 32000;
    args.minEntryWidth = 2 * (5 * yw->_guiTiles[0]->map[48].w);
    args.enabled = true;
    args.vborder = yw->_fontBorderH;
    args.closeChar = 74;

    if ( info_log.Init(yw, args) )
    {
        if ( yw->_timeStamp )
        {
            std::string tmp = fmt::sprintf("<%02d:%02d:%02d>", (yw->_timeStamp >> 10) / 60 / 60 % 24, (yw->_timeStamp >> 10) / 60 % 60, (yw->_timeStamp >> 10) % 60);
            // the catalogue's text with the time in place of its "%s"; a player's own text with any other
            // conversion gets the built-in one, and a long text is cut to the message's room
            std::string line;
            if ( !Locale::FormatSig::FillOne(Locale::Text::Common(Locale::CMN_MISNCONT), tmp, &line) )
                Locale::FormatSig::FillOne(Locale::DefaultStrings::Commons[Locale::CMN_MISNCONT], tmp, &line);
            Locale::FormatSig::CopyCut(info_log.msgs[0].txt, sizeof(info_log.msgs[0].txt), line);
        }
        else
        {
            std::string tmp = Locale::Text::Common(Locale::CMN_WELCOME);
            Locale::FormatSig::CopyCut(info_log.msgs[0].txt, sizeof(info_log.msgs[0].txt), tmp);
        }

        info_log.msgs[0].field_4 = yw->_timeStamp + 1;
        info_log.field_255C = 0;
        info_log.field_2560 = yw->_timeStamp;
        info_log.field_2564 = 0;
        info_log.field_250 = 127;
        info_log.field_248 = 6 * yw->_guiTiles[0]->map[48].w + 2 * yw->_guiTiles[0]->map[58].w + 12;
    }
}




void create_exit_menu(NC_STACK_ypaworld *yw)
{
    dword_5C8B7C = (yw->_fontH / 2) + yw->_fontH;
    dword_5C8B84 = yw->_fontH / 4;

    int tmp = yw->_guiTiles[0]->GetWidth("WWWWWWW");

    GuiList::tInit args;
#ifdef __ANDROID__
    args.title = Locale::Text::WinName(Locale::WINNAME_EXIT);
#else
    // "Paused" only where the open menu really holds the mission (single player, desktop menu:
    // yw_MenuHoldsMission); in multiplayer or VR the battle runs on: "Game Menu". 1998 English: "Exit Menu";
    // a language without the new words keeps its 1998 title.
    if ( !yw->_isNetGame && DesktopMenu() )
        args.title = Locale::Text::Reworded(Locale::ADV_PAUSED, Locale::Text::WinName(Locale::WINNAME_EXIT));
    else
        args.title = Locale::Text::Reworded(Locale::ADV_GAME_MENU, Locale::Text::WinName(Locale::WINNAME_EXIT));
    printf("in-mission menu title: %s\n", args.title.c_str());
#endif
    args.resizeable = false;
    args.numEntries = 5;
    args.shownEntries = 5;
    args.firstShownEntry = 0;
    args.selectedEntry = 0;
    args.maxShownEntries = 5;
    args.minShownEntries = 5;
    args.withIcon = false;
    args.entryHeight = dword_5C8B7C;
    args.entryWidth = (2 * tmp + 16);
    args.enabled = true;
    args.vborder = yw->_fontBorderH;
    args.staticItems = true;
    args.closeChar = 85;

    if ( DesktopMenu() )
    {
        // + CONTROLLER SETTINGS and its page (up to kDskMaxRows rows), wide enough for
        // "Invert vertical aim (aircraft): OFF"
        args.numEntries = args.shownEntries = args.maxShownEntries = args.minShownEntries = kDskMaxRows;
        args.entryWidth = 4 * tmp + 16;
        s_dskPage = 0;
        s_dskRows = 0;
        s_dskOrder.clear();
        s_dskOrderPage = -1;
        s_dskOff = 0;
        s_dskDirty = false;
    }

#ifdef UA_VR_ENABLED
    // menu: the VR pause panel needs up to 8 rows (ids 8..15) and room for the
    // longest Settings caption ("COCKPIT FRAME: CLASSIC").
    if ( VRPause() )
    {
        // up to VRS_COUNT rows (grouped Settings page) and wider for its captions
        // ("TUNNEL VISION: VERY LOW 25%").
        args.numEntries = args.shownEntries = args.maxShownEntries = args.minShownEntries = kVRPauseMaxRows;
        args.entryWidth = 4 * tmp + 16;
        s_vrPausePage = 0;
        s_vrPauseRows = 0;
        s_vrPauseDirty = false;
    }
#endif

    if ( exit_menu.Init(yw, args) )
    {
        int v5 = yw->_fontH + exit_menu.upperVborder + dword_5C8B84;

        dword_5C8B80 = 2 * yw->_guiTiles[0]->map[32].w + yw->_fontBorderW;
        dword_5C8B88 = exit_menu.entryWidth - 2 * dword_5C8B80;

        for (int i = 8; i < 13; i++)
        {
            exit_menu.buttons[i] = ButtonBox(dword_5C8B80, (i - 8) * dword_5C8B7C + v5,
                                             dword_5C8B88, yw->_fontH);
        }
    }
#ifdef UA_VR_ENABLED
    if ( VRPause() )
        VRPauseLayout(yw);
#endif
    if ( DesktopMenu() )
        DskLayout(yw);
}


void sb_0x451034__sub5(NC_STACK_ypaworld *yw)
{
    int v2 = yw->_guiTiles[0]->GetWidth("WWWWWWW") * 3.5 + 16;

    GuiList::tInit args;
    args.title = " ";
    args.resizeable = false;
    args.numEntries = 3;
    args.shownEntries = 3;
    args.firstShownEntry = 0;
    args.selectedEntry = 0;
    args.maxShownEntries = 3;
    args.minShownEntries = 3;
    args.withIcon = false;
    args.entryHeight = yw->_fontH;
    args.entryWidth = v2;
    args.enabled = true;
    args.vborder = yw->_fontBorderH;
    args.staticItems = true;
    args.closeChar = 85;
    args.withHelp = false;

    if ( lstvw2.Init(yw, args) )
    {
        int v1 = yw->_fontH + lstvw2.upperVborder + 2 * lstvw2.entryHeight;

        dword_5BAFA8 = 2 * yw->_guiTiles[0]->map[32].w + yw->_fontBorderW;
        dword_5BAFA0 = (lstvw2.entryWidth - 2 * dword_5BAFA8) / 3;

        lstvw2.buttons.resize(10);

        lstvw2.buttons[8] = ButtonBox(dword_5BAFA8, v1, dword_5BAFA0, lstvw2.entryHeight);

        lstvw2.buttons[9] = ButtonBox(  lstvw2.entryWidth - dword_5BAFA8 - dword_5BAFA0,
                                        v1,
                                        dword_5BAFA0,
                                        lstvw2.entryHeight);

        dword_5BAFA4 = lstvw2.buttons[9].x - (dword_5BAFA0 + lstvw2.buttons[8].x);

        dword_5BAF9C = 0;
    }
}


void sb_0x451034__sub9(NC_STACK_ypaworld *yw)
{
    const std::array<std::string, 14> off_51825C
    {
        "wireless/bar.sklt",
        "wireless/compass.sklt",
        "wireless/frame.sklt",
        "wireless/arrow.sklt",
        "wireless/mgvis.sklt",
        "wireless/grenvis1.sklt",
        "wireless/rockvis1.sklt",
        "wireless/missvis1.sklt",
        "wireless/bombvis1.sklt",
        "wireless/grenvis2.sklt",
        "wireless/rockvis2.sklt",
        "wireless/missvis2.sklt",
        "wireless/bombvis2.sklt",
        "wireless/triangle.sklt"
    };

    sklt_wis *wis = &yw->_hud;

    *wis = sklt_wis();

    wis->field_0 = 1;

    Common::Env.SetPrefix("rsrc", "data:");

    for (int i = 0; i < 14; i++)
    {
        wis->sklts[i] = Nucleus::CInit<NC_STACK_sklt>({{NC_STACK_rsrc::RSRC_ATT_NAME, off_51825C.at(i)}});

        if ( wis->sklts[i] )
            wis->sklts_intern[i] = wis->sklts[i]->GetSkelet();
    }

    float CW, CH;
    GFX::Engine.getAspectCorrection(CW, CH, false);

    if ( yw->_screenSize.x >= 512 )
    {
        wis->field_9E = 8;
        wis->field_96 = 28;
        wis->field_92 = (float)yw->_guiTiles[0]->h / ((float)yw->_screenSize.y * CH);
        wis->field_8E = wis->field_92 * 14.0;
        wis->field_9A = 28;
    }
    else
    {
        wis->field_9E = 6;
        wis->field_96 = 18;
        wis->field_92 = (float)yw->_guiTiles[0]->h * 1.5 / ((float)yw->_screenSize.y * CH);
        wis->field_8E = wis->field_92 * 18.0;
        wis->field_9A = 18;
    }

    wis->field_72 = 0;
    wis->field_8A = (float)(yw->_guiTiles[51]->map[1].w * wis->field_9E + wis->field_9A + wis->field_96) / ((float)yw->_screenSize.x * CW);

    wis->field_72 = 1;
}

void sub_4DA874(NC_STACK_ypaworld *yw)
{
    exit_menu.Free();
}

void sub_46E16C(NC_STACK_ypaworld *yw)
{
    info_log.Free();
}

void sub_4C706C(NC_STACK_ypaworld *yw)
{
    squadron_manager.Free();
}

void sub_4C39A4(NC_STACK_ypaworld *yw)
{
    yw->GuiWinClose( &gui_lstvw );

    if ( bzda.field_1D8 & 1 )
    {
        bzda.field_1D8 &= 0xFFFFFFFE;
        Input::Engine.RemClickBox(&bzda);
    }

    gui_lstvw.Free();
}

void sub_4E1D24()
{
    Input::Engine.RemClickBox(&up_panel);
}

void sub_4E2B24(NC_STACK_ypaworld *yw)
{
    for (int i = 0; i < 14; i++)
    {
        if (yw->_hud.sklts[i])
        {
            yw->_hud.sklts[i]->Delete();
            yw->_hud.sklts[i] = NULL;
            yw->_hud.sklts_intern[i] = NULL;
        }
    }
}

void sub_4C8524(NC_STACK_ypaworld *yw)
{
    lstvw2.Free();
}

void NC_STACK_ypaworld::FFeedback_StopAll()
{
    Input::Engine.ForceFeedback(Input::FF_STATE_STOP, Input::FF_TYPE_ALL);
}

int sb_0x451034(NC_STACK_ypaworld *yw)
{
    if ( yw->_guiLoaded )
        return yw->_guiLoaded;

    yw->_guiDragging = false;
    yw->_guiDragElement = NULL;
    yw->_guiDragDefaultMouse = false;
    yw->_mouseCursorHidden = false;
    yw->_prevMousePos = Common::Point();
    yw->_bactPrevClicked = NULL;

    sb_0x451034__sub9(yw);
    sb_0x451034__sub8(yw);
    sb_0x451034__sub2(yw);
    create_squad_man(yw);
    create_info_log(yw);
    create_exit_menu(yw);
    sb_0x451034__sub5(yw);
    sb_0x451034__sub6(yw);

    yw->ypaworld_func139(&robo_map);
    yw->ypaworld_func139(&squadron_manager);
    yw->ypaworld_func139(&info_log);
    yw->ypaworld_func139(&exit_menu);
    yw->ypaworld_func139(&lstvw2);
    yw->ypaworld_func139(&netgame_wnd);

    if ( !sb_0x451034__sub3(yw) )
    {
        yw->ypaworld_func140(&lstvw2);
        yw->ypaworld_func140(&exit_menu);
        yw->ypaworld_func140(&info_log);
        yw->ypaworld_func140(&squadron_manager);
        yw->ypaworld_func140(&robo_map);
        yw->ypaworld_func140(&netgame_wnd);

        sub_4DA874(yw);
        sub_46E16C(yw);
        sub_4C706C(yw);
        return 0;
    }

    yw->_guiLoaded = true;

    if ( yw->_preferences & World::PREF_CDMUSICDISABLE )
    {
        SFXEngine::SFXe.SetMusicTrack(yw->_levelInfo.MusicTrack, yw->_levelInfo.MusicTrackMinDelay, yw->_levelInfo.MusicTrackMaxDelay);
        SFXEngine::SFXe.PlayMusicTrack();
    }

    return 1;
}


static bool WinDrawRetained(GuiBase *g);   // (retained windows, below)

void sb_0x4d7c08__sub0__sub1()
{
    if ( bzda.IsOpen() )
    {
        if ( !WinDrawRetained(&bzda) )
            GFX::Engine.ProcessDrawSeq(bzda.cmdCommands, &bzda.cmdInclude);

        if ( gui_lstvw.IsOpen() && !WinDrawRetained(&gui_lstvw) )
            GFX::Engine.ProcessDrawSeq(gui_lstvw.cmdCommands, &gui_lstvw.cmdInclude);
    }
}


#ifdef UA_VR_ENABLED
// VR: tell the VR module when a mouse-driven
// window is up (laser pointer on: map, squad manager, exit menu, confirm box,
// or the host station, where the flat game is played with the mouse), and draw
// the controls card (first entry into each vehicle class for 8 s, and while
// the exit menu is open).
static void yw_VRPointerAndCard(NC_STACK_ypaworld *yw)
{
    const bool inRobo = yw->_userUnit && yw->_userUnit->_bact_type == BACT_TYPES_ROBO;
    // Whole panel in the host station and for modal boxes; otherwise only while the
    // ray is on an open window, so the trigger still fires when looking past them.
    const int mode = (inRobo || exit_menu.IsOpen() || lstvw2.IsOpen()) ? 1 : 2;
    int rects[24 * 4];
    int n = 0;
    for (GuiBase *w : yw->_guiActive)
    {
        if ( n >= 24 || w == &up_panel || w->IsClosed() )
            continue;
        const ButtonBox &b = (w->flags & GuiBase::FLAG_ICONIFED) ? (const ButtonBox &)w->iconBox : (const ButtonBox &)*w;
        rects[n * 4 + 0] = b.x; rects[n * 4 + 1] = b.y; rects[n * 4 + 2] = b.w; rects[n * 4 + 3] = b.h;
        n++;
    }
    // the bottom tool bar (bzda) and its pop-up list (gui_lstvw) are click boxes,
    // not _guiActive windows, so the pointer used to stay off over them while driving.
    if ( n < 24 && (bzda.field_1D4 & 1) && bzda.IsOpen() )
    {
        rects[n * 4 + 0] = bzda.x; rects[n * 4 + 1] = bzda.y; rects[n * 4 + 2] = bzda.w; rects[n * 4 + 3] = bzda.h;
        n++;
    }
    if ( n < 24 && gui_lstvw.IsOpen() )
    {
        rects[n * 4 + 0] = gui_lstvw.x; rects[n * 4 + 1] = gui_lstvw.y; rects[n * 4 + 2] = gui_lstvw.w; rects[n * 4 + 3] = gui_lstvw.h;
        n++;
    }
    VR::SetUiPointer(mode, rects, n);
    // PANELS FREE: the bottom panel = the tool bar and the tooltip line above it
    if ( bzda.IsOpen() && bzda.y > 0 )
        VR::PanelNoteSplit(bzda.y - 2 * yw->_fontH, yw->_screenSize.y);
    {
        // verification aid: window geometry (2D game coordinates) when it changes.
        static int geoLog = -1;
        if ( geoLog < 0 )
            geoLog = getenv("UA_VR_AIM_LOG") ? 1 : 0;
        static std::string last;
        if ( geoLog )
        {
            std::string g = fmt::sprintf("screen %dx%d bar %d,%d %dx%d vis %d", yw->_screenSize.x, yw->_screenSize.y, bzda.x, bzda.y, bzda.w, bzda.h, bzda.field_1D4 & 1);
            if ( squadron_manager.IsOpen() && squadron_manager.buttons.size() > 9 )
                g += fmt::sprintf(" | squads %d,%d %dx%d row8 %d,%d %dx%d row9 %d,%d entries %d first %d", squadron_manager.x, squadron_manager.y, squadron_manager.w, squadron_manager.h,
                                  squadron_manager.buttons[8].x, squadron_manager.buttons[8].y, squadron_manager.buttons[8].w, squadron_manager.buttons[8].h,
                                  squadron_manager.buttons[9].x, squadron_manager.buttons[9].y, squadron_manager.numEntries, squadron_manager.firstShownEntries)
                     + fmt::sprintf(" cmdr x %d..%d kids from %d step %d", squadron_manager.field_2D0, squadron_manager.field_2D0 + squadron_manager.field_2CC, squadron_manager.field_2D4, squadron_manager.field_2CC);
            if ( exit_menu.IsOpen() )
                g += fmt::sprintf(" | exit menu %d,%d %dx%d", exit_menu.x, exit_menu.y, exit_menu.w, exit_menu.h);
            g += fmt::sprintf(" | map %s | bar buttons", robo_map.IsOpen() ? "open" : "closed");
            for (size_t i = 0; i < bzda.buttons.size(); i++)
                if ( bzda.buttons[i].w > 0 )
                    g += fmt::sprintf(" %d:%d+%d", (int)i, bzda.buttons[i].x, bzda.buttons[i].w);
            if ( g != last )
                fprintf(stderr, "UAVR ui: %s\n", g.c_str());
            last = g;
        }
    }

    // menu dev aid (headset lies unworn during automated Quest runs, so no
    // Menu press): UA_VR_PAUSE_AT=n[,settings][,card][,fps][,bug] opens the pause panel
    // at the n-th HUD frame of the session, optionally on the settings page, with
    // the controls card, and/or the FPS counter on (not saved); bug = presses
    // Report a Bug once. Inert unless set.
    {
        static int pauseAt = -2, hudFrames = 0;
        static bool pSettings = false, pControls = false, pCard = false, pFps = false, pBug = false;
        if ( pauseAt == -2 )
        {
            pauseAt = -1;
            if ( const char *v = getenv("UA_VR_PAUSE_AT") )
            {
                pauseAt = atoi(v);
                pSettings = strstr(v, "settings") != NULL;
                pControls = strstr(v, "controls") != NULL; // second page
                pCard = strstr(v, "card") != NULL;
                pFps = strstr(v, "fps") != NULL;
                pBug = strstr(v, "bug") != NULL;
            }
        }
        if ( pauseAt >= 0 && ++hudFrames == pauseAt )
        {
            if ( exit_menu.IsClosed() )
                ypaworld_func64__sub7__sub2__sub8(yw);
            if ( pSettings || pControls )
                VRPauseSetPage(yw, pControls ? 2 : 1);
            s_vrPauseCard = pCard;
            if ( pFps )
                VR::SetFpsCounterOn(true);
            if ( pBug )
                s_vrBugRef = StatsReportBug();
            fprintf(stderr, "UAVR pause: dev aid UA_VR_PAUSE_AT opened the panel at HUD frame %d\n", hudFrames);
        }
    }

    // menu: FPS counter (Settings "FPS COUNTER"), top-right corner of the panel
    if ( VR::FpsCounterOn() && VR::LastFps() > 0.0f )
    {
        const std::string fps = fmt::sprintf("%.0f FPS", VR::LastFps());
        const int fw = yw->_guiTiles[15]->GetWidth("000 FPS") + 8;
        const int fx = yw->_screenSize.x - fw - 4, fy = yw->_upScreenBorder + 4;
        if ( SDL_Surface *scr = GFX::Engine.Screen() )
        {
            const float sx = (float)scr->w / yw->_screenSize.x, sy = (float)scr->h / yw->_screenSize.y;
            SDL_Rect r = { (int)((fx - 4) * sx), (int)((fy - 2) * sy), (int)((fw + 4) * sx), (int)((yw->_fontH + 4) * sy) };
            SDL_FillRect(scr, &r, SDL_MapRGBA(scr->format, 0, 0, 0, 200));
        }
        CmdStream fb;
        fb.reserve(256);
        FontUA::select_tileset(&fb, 15);
        FontUA::set_xpos(&fb, fx);
        FontUA::set_ypos(&fb, fy);
        FontUA::set_txtColor(&fb, yw->_iniColors[63].r, yw->_iniColors[63].g, yw->_iniColors[63].b);
        FontUA::FormateClippedText(yw->_guiTiles[15], &fb, fps, fw, 32);
        FontUA::set_end(&fb);
        GFX::Engine.ProcessDrawSeq(fb);
    }

    int kind = 0;
    bool timed = VR::ControlsCard(&kind);
    // menu: with the pause panel open the card is the panel's CONTROLS toggle
    // (a show/hide button); the timed first-entry card stays away
    // from the panel unless the toggle is on.
    if ( VR::Active() && exit_menu.IsOpen() )
        timed = false;
    if ( !timed && !(VR::Active() && exit_menu.IsOpen() && s_vrPauseCard) )
        return;

    static const char *common[] = {
        "A: next unit      B (hold): host station",
        "X: map      Y: squad manager      L-stick click: HUD",
        "Menu: pause (settings, controls, exit)",
        "Map & menus: point with right hand,",
        "  R trigger = click,  R grip or B = right click",
    };
    static const char *ground[] = {
        "VR CONTROLS - GROUND VEHICLE",
        "Left stick: drive and turn",
        "Right stick: turn, gun up / down",
        "R trigger: weapon     L trigger: machine gun",
        "R grip: brake",  // replaced per Settings "GRIPS" (VR::CommandCardLine)
    };
    static const char *flyer[] = {
        "VR CONTROLS - FLYING UNIT",
        "Left stick: speed and turn",
        "Right stick: turn, nose up / down",
        "R trigger: weapon     L trigger: machine gun",
        "R grip: climb     L grip: descend",
    };
    static const char *station[] = {
        "VR CONTROLS - HOST STATION",
        "Sticks: move / aim the station gun",
        "R trigger: fire station gun",
        "In the station: point at map, bar and units",
        "A: next station gun / unit",
    };
    const char **head = kind == 1 ? flyer : (kind == 2 ? station : ground);
    static const char *extra = "Double-click a unit (list / map): dive";

    // a confirm box from the exit menu takes the card away (it would cover it)
    if ( lstvw2.IsOpen() && !timed )
        return;

    const int lines = 5 + 5 + 1;
    const int lh = yw->_fontH + 2;
    int w = yw->_screenSize.x * 0.42;
    const int h = lh * (lines + 1);
    int x = (yw->_screenSize.x - w) / 2; // centred: the map / squad windows sit left and right
    int y = yw->_screenSize.y * 0.22;
    // never on top of the exit menu (it would be hard to read). The menu and the
    // full-width card are laid out side by side, centred as a pair: the menu
    // window (a movable game window) is moved left, the card sits to its right.
    // If the pair does not fit (narrow screens): below / above the menu, else
    // the top-left corner.
    if ( exit_menu.IsOpen() )
    {
        const int gap = 16, m = 8;
        const int mw = exit_menu.w, mh = exit_menu.h;
        const int pair = mw + gap + (w + 16);
        if ( pair + 2 * m <= yw->_screenSize.x )
        {
            const int mx = (yw->_screenSize.x - pair) / 2;
            if ( exit_menu.x != mx )
                exit_menu.x = mx; // drawn from x,y by Formate every frame; clicks use the same box
            x = mx + mw + gap + 8;
            y = std::max(m + 6, std::min((int)exit_menu.y, yw->_screenSize.y - h - m));
        }
        else if ( exit_menu.y + mh + gap + h <= yw->_screenSize.y )
            y = exit_menu.y + mh + gap;
        else if ( exit_menu.y - gap - h >= 0 )
            y = exit_menu.y - gap - h;
        else
        {
            x = m + 8;
            y = m + 6;
        }
    }
    if ( getenv("UA_VR_AIM_LOG") )
    {
        static int lx = -1, ly = -1, lw = -1;
        if ( x != lx || y != ly || w != lw )
            fprintf(stderr, "UAVR ui: card %d,%d %dx%d%s\n", x - 8, y - 6, w + 16, h, exit_menu.IsOpen() ? " (exit menu open)" : "");
        lx = x; ly = y; lw = w;
    }

    if ( SDL_Surface *scr = GFX::Engine.Screen() )
    {
        const float sx = (float)scr->w / yw->_screenSize.x, sy = (float)scr->h / yw->_screenSize.y;
        SDL_Rect r = { (int)((x - 8) * sx), (int)((y - 6) * sy), (int)((w + 16) * sx), (int)(h * sy) };
        SDL_FillRect(scr, &r, SDL_MapRGBA(scr->format, 0, 0, 0, 200));
    }

    CmdStream buf;
    buf.reserve(2048);
    FontUA::select_tileset(&buf, 15);
    FontUA::set_xpos(&buf, x);
    FontUA::set_ypos(&buf, y);
    for (int i = 0; i < lines; i++)
    {
        const char *t = VR::CommandCardLine(kind, i, i < 5 ? head[i] : (i < 10 ? common[i - 5] : extra));
        const SDL_Color c = (i == 0) ? yw->_iniColors[63] : yw->_iniColors[60];
        FontUA::set_xpos(&buf, x);
        FontUA::set_txtColor(&buf, c.r, c.g, c.b);
        FontUA::FormateClippedText(yw->_guiTiles[15], &buf, t, w, 32);
        FontUA::next_line(&buf);
    }
    FontUA::set_end(&buf);
    GFX::Engine.ProcessDrawSeq(buf);
}
#endif

// The host station map is drawn into the hi-density UI layer through a retained
// region (gfx.h RegionSlot): drawn at once when anything here changes, else at a
// capped rate. Everything the map's own drawing reads from input or selection is in
// the key; unit movement is what the capped rate covers.
// The window and sector layers alone (what ProcessDrawSeq(cmdCommands) draws).
static uint64_t MapRegionKeyA(NC_STACK_ypaworld *yw)
{
    uint64_t h = UiRegion::kFnvSeed;
    const int geo[] = {robo_map.x, robo_map.y, robo_map.w, robo_map.h, robo_map.field_1EC, robo_map.field_1ED,
                       robo_map.field_1EE, (int)robo_map.field_1E8, yw->_screenSize.x, yw->_screenSize.y,
                       yw->_upScreenBorder, yw->_downScreenBorder};
    h = UiRegion::Fnv(h, geo, sizeof(geo));
    const float view[] = {robo_map.field_1D8, robo_map.field_1DC, robo_map.field_1E0, robo_map.field_1E4};
    h = UiRegion::Fnv(h, view, sizeof(view));
    h = UiRegion::Fnv(h, robo_map.cmdCommands.data(), robo_map.cmdCommands.size());
    for (const CmdStream *inc : robo_map.cmdInclude)
        if ( inc )
            h = UiRegion::Fnv(h, inc->data(), inc->size());
    return h;
}

// Discrete state the map's unit layer shows (sb_0x4f8f64 and its subs), without positions:
// a change here redraws the map at once; ordinary movement stays on the capped rate.
// Which units are drawn (appear / disappear / icon), action and tool modes, orders and
// waypoints of every commander and its units, host station duty lines, power station
// output, gate energy labels.
static uint64_t MapOverlayKey(NC_STACK_ypaworld *yw)
{
    using UiRegion::FnvV;
    uint64_t h = UiRegion::kFnvSeed;
    h = FnvV(h, (int)yw->_doAction);
    h = FnvV(h, bzda.field_1D0);
    h = FnvV(h, yw->_beamEnergyCapacity);
    if ( yw->_cellOnMouse )
    {
        h = FnvV(h, (int)yw->_cellOnMouse->owner);
        h = FnvV(h, (int)(yw->_userRobo && yw->_cellOnMouse->IsCanSee(yw->_userRobo->_owner)));
    }
    const uint8_t me = yw->_userRobo ? yw->_userRobo->_owner : 0;
    for ( const auto &ps : yw->_powerStations )
    {
        h = FnvV(h, ps.first);
        h = FnvV(h, ps.second.EffectivePower);
        h = FnvV(h, (int)(ps.second.pCell && ps.second.pCell->IsCanSee(me)));
    }
    for ( const TMapGate &gate : yw->_levelInfo.Gates )
    {
        h = FnvV(h, (int)(gate.PCell ? gate.PCell->PurposeType : -1));
        if ( gate.PCell && gate.PCell->PurposeType == cellArea::PT_GATEOPENED )
            h = FnvV(h, yw->sb_0x4f8f64__sub3__sub0(gate.CellId));
    }
    // Orders as the map draws them (sb_0x4f8f64__sub1, sub3): targets by identity (a moving
    // target's position is movement, on the capped rate), a cell target's fixed point, the
    // secondary target, waypoint / cycle flags and the waypoints themselves.
    auto orders = [&h](NC_STACK_ypabact *b) {
        h = FnvV(h, b);
        h = FnvV(h, (int)b->_status);
        h = FnvV(h, (int)b->_primTtype);
        h = FnvV(h, (const void *)b->_primT.pbact);
        if ( b->_primTtype == BACT_TGT_TYPE_CELL )
        {
            const int tp[] = {(int)b->_primTpos.x, (int)b->_primTpos.z};
            h = UiRegion::Fnv(h, tp, sizeof(tp));
        }
        h = FnvV(h, (int)b->_secndTtype);
        h = FnvV(h, (const void *)b->_secndT.pbact);
        h = FnvV(h, (int)(b->_status_flg & (BACT_STFLAG_WAYPOINT | BACT_STFLAG_WAYPOINTCCL)));
        const int wc[] = {b->_current_waypoint, b->_waypoints_count};
        h = UiRegion::Fnv(h, wc, sizeof(wc));
        for (int i = 0; i < b->_waypoints_count && i < 32; i++)
        {
            const int wp[] = {(int)b->_waypoints[i].x, (int)b->_waypoints[i].z};
            h = UiRegion::Fnv(h, wp, sizeof(wp));
        }
    };
    for ( NC_STACK_ypabact *c : yw->_cmdrsRemap )
    {
        orders(c);
        for ( NC_STACK_ypabact *k : c->_kidList )
            orders(k);
    }
    if ( yw->_userUnit )
        orders(yw->_userUnit);
    if ( CoopTargets::g_guest )
        h = FnvV(h, CoopTargets::g_drawKey);   // a shared guest draws the host's orders (src/coop_targets.h)
    for ( NC_STACK_ypabact *b : yw->_unitsList )
    {
        if ( b->_bact_type != BACT_TYPES_ROBO || b == yw->_userRobo )
            continue;
        NC_STACK_yparobo *r = dynamic_cast<NC_STACK_yparobo *>(b);
        if ( !r )
            continue;
        const int duty[] = {r->_roboRadarValue > 0 ? r->_roboRadarCellID : -1, r->_roboSafetyValue > 0 ? r->_roboSafetyCellID : -1,
                            r->_roboPowerValue > 0 ? r->_roboPowerCellID : -1, r->_roboEnemyValue > 0 ? r->_roboEnemyCellID : -1,
                            r->_roboConqValue > 0 ? r->_roboConqCellID : -1, r->_roboPositionValue > 0 ? r->_roboPositionCellID : -1,
                            r->_roboExploreValue > 0 ? r->_roboExploreCellID : -1, r->_roboDangerValue > 0 ? r->_roboDangerCellID : -1,
                            r->_roboBuildingDuty ? r->_roboBuildingCellID : -1, r->_roboVehicleDuty ? r->_roboVehicleCellID : -1};
        h = FnvV(h, b);
        h = UiRegion::Fnv(h, duty, sizeof(duty));
    }
    // super items (bomb / wave state markers), the blinking message sender
    for ( const TMapSuperItem &si : yw->_levelInfo.SuperItems )
    {
        const int st[] = {(int)si.Type, (int)si.State};
        h = UiRegion::Fnv(h, st, sizeof(st));
    }
    h = FnvV(h, yw->_lastMsgSender);
    // the units the map draws (the cell range of sb_0x4f8f64): which ones, their icon and health
    // band; summed per unit so the order of the cell lists (units crossing cells) does not matter
    const int v39 = robo_map.field_1EE + 2;
    const int mw = robo_map.w - robo_map.field_24C, mh = robo_map.h - robo_map.field_250;
    const int f1F0 = robo_map.field_1D8 / robo_map.field_1E0 - mw / 2;
    const int f1F4 = -(robo_map.field_1DC / robo_map.field_1E4 + mh / 2);
    const int x0 = std::max(1, f1F0 >> v39), y0 = std::max(1, f1F4 >> v39);
    const int x1 = std::min(yw->_mapSize.x - 1, (mw + f1F0) >> v39), y1 = std::min(yw->_mapSize.y - 1, (mh + f1F4) >> v39);
    const uint8_t viewer = yw->GetPlayerOwner();
    uint64_t units = 0;
    for (int y = y0; y <= y1; y++)
        for (int x = x0; x <= x1; x++)
        {
            cellArea &cell = yw->_cells(x, y);
            if ( !(robo_map.MapViewMask & cell.view_mask) )
                continue;
            for ( NC_STACK_ypabact *b : cell.unitsList )
            {
                const int band = b->_energy_max > 0 ? std::min(3, std::max(0, (int)(4.0f * b->_energy / b->_energy_max - 0.0001f))) : 0;
                const int u[] = {b->_bact_type, (int)b->_owner, (int)b->_vehicleID, (int)(b->_status == BACT_STATUS_DEAD),
                                 (int)b->IsHiddenFor(viewer), band};
                uint64_t uh = UiRegion::FnvV(UiRegion::kFnvSeed, b);
                uh = UiRegion::Fnv(uh, u, sizeof(u));
                units += uh * 0x9E3779B97F4A7C15ULL + (uh >> 29);
            }
        }
    h = FnvV(h, units);
    return h;
}

// What the map draws from the player's input and own units, as the pixels it draws them at (MapPointFrom with the
// projection fields of this frame, MapProjFields; the rounding of the drawing, dround):
//  - the mouse's ground intersection: the move marker (DOACTION_2) and the teleport preview (DOACTION_10);
//  - the occupied unit: its glyph and blink, the crosshair lines through it, its lines to its host station and to
//    its primary target (rotated mode), its view triangle (from the view direction, MapViewTriangle);
//  - the host station: its glyph and its view triangle (its view direction);
//  - the unit under the mouse: its markers follow its position, and its squad's (DOACTION_8);
//  - the left-button drag box: its four corners as drawn, while it is active.
// (the cell under the mouse, its owner/visibility, selection, orders, action flags: MapRegionKey / MapOverlayKey)
static uint64_t MapSteerKey(NC_STACK_ypaworld *yw)
{
    using UiRegion::FnvV;
    uint64_t h = UiRegion::kFnvSeed;
#ifdef UA_TEST_HOOKS
    // test aid UA_MAP_OLDKEY=1 (test builds): the previous key terms (the intersection's floor() bucket, the drag box),
    // the deliberate break the oracle (UA_MAP_TRACE) must catch
    static int oldKey = -1;
    if ( oldKey < 0 ) { const char *v = getenv("UA_MAP_OLDKEY"); oldKey = (v && v[0] == '1') ? 1 : 0; }
    if ( oldKey )
    {
        const int iso[] = {(int)floorf(yw->_cellMouseIsectPos.x / robo_map.field_1E0), (int)floorf(yw->_cellMouseIsectPos.z / robo_map.field_1E4)};
        h = UiRegion::Fnv(h, iso, sizeof(iso));
        if ( robo_map.field_1E8 & 0x200 )
        {
            const int box[] = {dword_516510, dword_516514, dword_516518, dword_51651C};
            h = UiRegion::Fnv(h, box, sizeof(box));
        }
        return h;
    }
#endif
    const MapProj p = MapProjFields(yw);
    auto put = [&](float x, float z) { const Common::Point q = MapPointFrom(p, {x, z}); h = FnvV(h, q.x); h = FnvV(h, q.y); };
    put(yw->_cellMouseIsectPos.x, yw->_cellMouseIsectPos.z);
    if ( NC_STACK_ypabact *u = yw->_userUnit )
    {
        put(u->_position.x, u->_position.z);
        put(u->_position.x, 0.0); put(u->_position.x, -yw->_mapLength.y);
        put(0.0, u->_position.z); put(yw->_mapLength.x, u->_position.z);
        if ( u->_parent )
            put(u->_parent->_position.x, u->_parent->_position.z);
        CoopTargets::View tv;
        if ( CoopTargets::g_guest )
        {
            if ( CoopTargets::Look(yw, u, &tv) && (tv.pk == CoopTargets::K_CELL || (tv.pk == CoopTargets::K_UNIT && tv.pUnit)) )
                put(tv.px, tv.pz);
        }
        else if ( u->_primTtype == BACT_TGT_TYPE_CELL )
            put(u->_primTpos.x, u->_primTpos.z);
        else if ( u->_primTtype == BACT_TGT_TYPE_UNIT && u->_primT.pbact )
            put(u->_primT.pbact->_position.x, u->_primT.pbact->_position.z);
    }
    if ( yw->_userRobo )
        put(yw->_userRobo->_position.x, yw->_userRobo->_position.z);
    if ( yw->_bactOnMouse )
    {
        put(yw->_bactOnMouse->_position.x, yw->_bactOnMouse->_position.z);
        // the squad of the unit under the mouse, highlighted while pointing at it (DOACTION_8: sub_4F7BE8)
        if ( NC_STACK_ypabact *sq = sub_4D3C3C(yw->_bactOnMouse) )
        {
            put(sq->_position.x, sq->_position.z);
            for (NC_STACK_ypabact *kid : sq->_kidList)
                if ( kid->_status != BACT_STATUS_DEAD )
                    put(kid->_position.x, kid->_position.z);
        }
    }
    NC_STACK_ypabact *own[2] = {yw->_userRobo, yw->_userUnit != yw->_userRobo ? yw->_userUnit : nullptr};
    for (NC_STACK_ypabact *b : own)
        if ( b && b->_bact_type != BACT_TYPES_MISSLE )
        {
            float c[6];
            h = FnvV(h, MapViewTriangle(yw, b, c));
            put(c[0], c[1]); put(c[2], c[3]); put(c[4], c[5]);
        }
    h = FnvV(h, robo_map.field_1E8 & 0x200);
    if ( robo_map.field_1E8 & 0x200 )
    {
        const int box[] = {dword_516510, dword_516514, dword_516518, dword_51651C, yw->_screenSize.x / 2, yw->_screenSize.y / 2};
        h = UiRegion::Fnv(h, box, sizeof(box));
    }
    return h;
}

#if defined(UA_TEST_HOOKS) && !defined(__ANDROID__)
// UA_MAP_TRACE=1 with UA_WIN_VERIFY=1 (test builds): the oracle. The steered coordinates of each real map drawing are
// kept (g_mapSteerHash); on a frame that reuses the map, the verifier's fresh drawing (MapVerifyBegin..End, put back
// afterwards) records them again: if they differ, the kept drawing was shown although a steered pixel had moved.
static int s_mapTrace = -1;
static uint64_t s_mapOracleLast = 0;
static bool s_mapOracleValid = false;
static long s_mapOracleSamples = 0, s_mapOracleMiss = 0;
static bool MapTraceOn()
{
    if ( s_mapTrace < 0 ) { const char *v = getenv("UA_MAP_TRACE"); s_mapTrace = (v && v[0] == '1') ? 1 : 0; }
    return s_mapTrace == 1;
}
#endif

static uint64_t MapRegionKey(NC_STACK_ypaworld *yw, uint64_t keyA)
{
    using UiRegion::FnvV;
    uint64_t h = keyA;
    h = FnvV(h, MapOverlayKey(yw));
    // markers that follow the mouse / selection (sb_0x4f8f64__sub2, the drag box)
    h = FnvV(h, yw->_bactOnMouse);
    h = FnvV(h, yw->_cellOnMouse);
    h = FnvV(h, yw->_guiActFlags);
    h = FnvV(h, yw->_mouseGrabbed);
    h = FnvV(h, yw->_userUnit);
    h = FnvV(h, yw->_activeCmdrID);
    h = FnvV(h, yw->_activeCmdrRemapIndex);
    h = FnvV(h, MapSteerKey(yw));   // mouse intersection, own units, view triangles, drag box: as drawn
    if ( CoopTactical::g_on )
        h = FnvV(h, CoopTactical::g_drawKey);   // a shared station: who is shown where (src/coop_tactical.h)
    if ( CoopPing::g_any )
        h = FnvV(h, CoopPing::DrawKey());   // pings on show: where, and their rings' size now (src/coop_ping.h)
    // blink phases used by the map (300 and 500 ms)
    h = FnvV(h, (int)((yw->_timeStamp / 300) & 1));
    h = FnvV(h, (int)((yw->_timeStamp / 500) & 1));
    return h;
}


// Measurement aid: UA_WIN_STATS=1 times the drawing of every in-mission window (its queued
// fills included) and prints the average per frame every 5 s. Inert unless set.
static int WinStatsOn()
{
    static int on = -1;
    if ( on < 0 ) { const char *v = getenv("UA_WIN_STATS"); on = (v && v[0] == '1') ? 1 : 0; }
    return on;
}

static const char *WinStatsName(GuiBase *g)
{
    if ( g == &robo_map ) return "map";
    if ( g == &squadron_manager ) return "finder";
    if ( g == &info_log ) return "log";
    if ( g == &exit_menu ) return "menu";
    if ( g == &gui_lstvw ) return "build";
    if ( g == &bzda ) return "toolbar";
    if ( g == &up_panel ) return "energy";
    return "other";
}

static void WinStatsAdd(const char *name, double ms, bool frameEnd)
{
    static std::map<std::string, std::pair<double, long>> acc;
    static long frames = 0;
    static uint64_t last = 0;
    if ( name )
    {
        acc[name].first += ms;
        acc[name].second++;
    }
    if ( !frameEnd )
        return;
    frames++;
    const uint64_t now = SDL_GetPerformanceCounter();
    if ( !last ) last = now;
    if ( (now - last) * 1000.0 / SDL_GetPerformanceFrequency() < 5000.0 )
        return;
    std::string out = fmt::sprintf("win-stats: %ld frames:", frames);
    for (const auto &a : acc)
        out += fmt::sprintf(" %s %.3f ms/frame (drawn in %ld)", a.first.c_str(), a.second.first / std::max(1L, frames), a.second.second);
    printf("%s\n", out.c_str());
    acc.clear();
    frames = 0;
    last = now;
}

// Retained in-mission windows (gfx.h WinSlot): which windows, and their key. A window's
// picture is fully described by its draw streams (tiles, positions, text, colours), so the
// key is a hash of those streams plus its rect: any change at all (selection, hover,
// scrolling, a number, a new line) gives another key and the window is drawn again in
// that frame. Windows with their own extra drawing (postDraw: the map) are not included.
static int WinRegionId(GuiBase *g)
{
    if ( g->postDraw )
        return -1;
    if ( g == &squadron_manager ) return 0;
    if ( g == &info_log ) return 1;
    if ( g == &exit_menu ) return 2;
    if ( g == &gui_lstvw ) return 3;
    if ( g == &lstvw2 ) return 4;
    if ( g == &bzda ) return 5;
    if ( g == &up_panel ) return 6;
    return -1;
}

static uint64_t WinRegionKey(const GuiBase *g)
{
    uint64_t h = UiRegion::kFnvSeed;
    const int geo[] = {g->x, g->y, g->w, g->h};
    h = UiRegion::Fnv(h, geo, sizeof(geo));
    h = UiRegion::HashBytes(h, g->cmdCommands.data(), g->cmdCommands.size());
    for (const CmdStream *inc : g->cmdInclude)
        h = inc ? UiRegion::HashBytes(h, inc->data(), inc->size()) : UiRegion::FnvV(h, 0);
    return h;
}

// A retained window at its draw slot: drawn now, or its last drawing reused. false = not a
// retained window (or not this frame): the caller draws it as before.
static bool WinDrawRetained(GuiBase *g);

// The map keeps its own reuse: a window over or under an open map is drawn as before.
static bool WinOverMap(const GuiBase *g)
{
    if ( robo_map.IsClosed() || (robo_map.flags & GuiBase::FLAG_ICONIFED) )
        return false;
    return g->x < robo_map.x + robo_map.w && robo_map.x < g->x + g->w && g->y < robo_map.y + robo_map.h && robo_map.y < g->y + g->h;
}

static bool WinDrawRetained(GuiBase *g)
{
    GFX::Engine.WinAbMissionFrame();
    const int wid = GFX::Engine.WinEligible() ? WinRegionId(g) : -1;
    if ( wid < 0 || WinOverMap(g) )
        return false;
    if ( GFX::Engine.WinSlot(wid, g->x, g->y, g->w, g->h, WinRegionKey(g)) )
    {
        GFX::Engine.ProcessDrawSeq(g->cmdCommands, &g->cmdInclude);
        GFX::Engine.WinDrawn(wid);
        while ( GFX::Engine.WinProbeBegin(wid) )   // its probe drawings, when something was drawn under it lately
        {
            GFX::Engine.ProcessDrawSeq(g->cmdCommands, &g->cmdInclude);
            GFX::Engine.WinProbeEnd(wid);
        }
    }
    else if ( GFX::Engine.WinVerifyOn() )
    {
        GFX::Engine.WinVerifyBegin(wid);
        GFX::Engine.ProcessDrawSeq(g->cmdCommands, &g->cmdInclude);
        GFX::Engine.WinVerifyEnd(wid);
    }
    return true;
}

static void sb_0x4d7c08__sub0_draw(NC_STACK_ypaworld *yw);
#if defined(UA_TEST_HOOKS) && !defined(__ANDROID__)
static void WinDevAid(NC_STACK_ypaworld *yw);   // measurement aid UA_WIN_AT (below)

#ifdef UA_TEST_HOOKS
// Test aid (src/coop_flow_engine.cpp UA_TEST_FLOW "row:<id>"): a real mouse click (motion, button down, button up
// through SDL's event queue) on the middle of the in-mission menu's row <id>, as a player's click. False: the menu is
// closed or has no such row.
bool yw_TestClickMenuRow(NC_STACK_ypaworld *yw, int id)
{
    (void)yw;
    if ( exit_menu.IsClosed() || id < 0 || (size_t)id >= exit_menu.buttons.size() || !exit_menu.buttons[id] )
        return false;
    const ButtonBox &b = exit_menu.buttons[id];
    const int rx = exit_menu.x + b.x + b.w / 2, ry = exit_menu.y + b.y + b.h / 2;   // the menu's logical coordinates
    SDL_Window *w = SDL_GL_GetCurrentWindow();
    int ww = 0, wh = 0;
    if ( w )
        SDL_GetWindowSize(w, &ww, &wh);
    const Common::Point drw = System::GetResolution();
    // the window point the engine's own click conversion (window -> drawable -> the interface's logical space) puts
    // nearest to the row's middle
    auto logical = [](int wx, int wy) { return GFX::Engine.ConvertPosTo2DStuff(System::WindowToDrawable(Common::Point(wx, wy))); };
    int x = 0, y = 0, best = 1 << 30;
    for ( int t = 0; t < std::max(ww, 1); t++ )
    {
        const int d = std::abs(logical(t, 0).x - rx);
        if ( d < best ) { best = d; x = t; }
    }
    best = 1 << 30;
    for ( int t = 0; t < std::max(wh, 1); t++ )
    {
        const int d = std::abs(logical(x, t).y - ry);
        if ( d < best ) { best = d; y = t; }
    }
    const Uint32 wid = w ? SDL_GetWindowID(w) : 0;
    SDL_Event e;
    memset(&e, 0, sizeof(e));
    e.type = SDL_MOUSEMOTION;
    e.motion.windowID = wid;
    e.motion.x = x;
    e.motion.y = y;
    SDL_PushEvent(&e);
    for ( int down = 1; down >= 0; down-- )
    {
        memset(&e, 0, sizeof(e));
        e.type = down ? SDL_MOUSEBUTTONDOWN : SDL_MOUSEBUTTONUP;
        e.button.windowID = wid;
        e.button.button = SDL_BUTTON_LEFT;
        e.button.state = down ? SDL_PRESSED : SDL_RELEASED;
        e.button.clicks = 1;
        e.button.x = x;
        e.button.y = y;
        SDL_PushEvent(&e);
    }
    printf("[FLOW-TEST] menu row %d clicked at window %d,%d = interface %d,%d (row middle %d,%d; window %dx%d, picture %dx%d)\n", id,
           x, y, logical(x, y).x, logical(x, y).y, rx, ry, ww, wh, drw.x, drw.y);
    fflush(stdout);
    return true;
}
#endif
#endif

void sb_0x4d7c08__sub0(NC_STACK_ypaworld *yw)
{
#if defined(UA_TEST_HOOKS) && !defined(__ANDROID__)
    WinDevAid(yw);   // every mission frame drawn, also while the Paused menu or a question holds the mission
#endif
    // UA_WIN_AB (measurements): the in-mission 2D drawing's CPU time, queued fills included
    const uint64_t ab0 = GFX::Engine.WinAbOn() ? SDL_GetPerformanceCounter() : 0;
    sb_0x4d7c08__sub0_draw(yw);
    if ( ab0 )
    {
        GFX::Engine.Screen();
        GFX::Engine.WinAbAdd2D(SDL_GetPerformanceCounter() - ab0);
    }
}

static void sb_0x4d7c08__sub0_draw(NC_STACK_ypaworld *yw)
{
    s_cardFrame++;
    // no player unit (the world can still have a camera): no unit HUD (radar, status, compass), the windows still draw
    const bool haveUnit = yw->_userUnit != NULL;
    if ( !haveUnit || yw->_userUnit->_bact_type != BACT_TYPES_MISSLE )
    {
#ifdef UA_VR_ENABLED
        // perf: sub-timers (no-ops unless VR is active), see vr.h HudPart.
        double vrT = VR::HudT0();
#define UA_VR_HUD_LAP(part) do { VR::HudAdd(VR::part, vrT); vrT = VR::HudT0(); } while (0)
#else
#define UA_VR_HUD_LAP(part) do { } while (0)
#endif
        if ( haveUnit )
            sb_0x4d7c08__sub0__sub4(yw);
        UA_VR_HUD_LAP(HUD_RADAR);

        for(GuiBaseList::iterator it = yw->_guiActive.begin(); it != yw->_guiActive.end(); it++)
        {
            GuiBase *lstnode = *it;
            const uint64_t wsT0 = WinStatsOn() ? (GFX::Engine.Screen(), SDL_GetPerformanceCounter()) : 0;
            if ( !(lstnode->flags & 0x20) )
            {
                if ( lstnode->flags & GuiBase::FLAG_ICONIFED )
                {
                    GFX::Engine.ProcessDrawSeq(lstnode->iconString);
                }
                else if ( WinDrawRetained(lstnode) )
                    ;   // a retained window: drawn or reused there
                else
                {
                    const bool isMap = lstnode == &robo_map;
                    int rs = 1;
                    if ( isMap && GFX::Engine.RegionEligible() )
                    {
                        const uint64_t keyA = MapRegionKeyA(yw);
                        rs = GFX::Engine.RegionSlot(robo_map.x, robo_map.y, robo_map.w, robo_map.h, MapRegionKey(yw, keyA), keyA);
#if defined(UA_TEST_HOOKS) && !defined(__ANDROID__)
                        {
                            // UA_MAP_TRACE=1 (test builds): what the map's key holds of the player's steering (MapSteerKey:
                            // the drawn pixels of the mouse markers, own units, view triangles, drag box; the cell and unit
                            // under the mouse, action flags, selection, orders, view, zoom, follow): whenever it changed, the
                            // map must be drawn in that same frame. Counted separately (from the drawn pixels): the mouse
                            // marker crossing a rounding boundary inside one map cell, the own view triangle turning while
                            // the unit stays on its pixel, the drag box's corners moving. The oracle (independent of the
                            // key) is in mapVerify below.
                            static uint64_t last = 0, lastTri = 0;
                            static long changes = 0, reusedOnChange = 0, frames = 0;
                            static long cross = 0, crossKept = 0, turn = 0, turnKept = 0, box = 0, boxKept = 0;
                            static int lastFloor[2] = {0, 0}, lastPix[2] = {0, 0}, lastOwn[2] = {0, 0}, lastBox[4] = {0, 0, 0, 0};
                            static const void *lastCell = nullptr;
                            if ( MapTraceOn() )
                            {
                                using UiRegion::FnvV;
                                uint64_t h = UiRegion::kFnvSeed;
                                h = FnvV(h, MapSteerKey(yw));
                                h = FnvV(h, yw->_cellOnMouse); h = FnvV(h, yw->_bactOnMouse); h = FnvV(h, yw->_guiActFlags);
                                h = FnvV(h, yw->_activeCmdrID); h = FnvV(h, MapOverlayKey(yw));
                                const float v[] = {robo_map.field_1D8, robo_map.field_1DC, robo_map.field_1E0, robo_map.field_1E4};
                                h = UiRegion::Fnv(h, v, sizeof(v));
                                h = FnvV(h, (int)robo_map.field_1EE); h = FnvV(h, (int)robo_map.field_1ED);
                                const MapProj pj = MapProjFields(yw);
                                const Common::Point ip = MapPointFrom(pj, {yw->_cellMouseIsectPos.x, yw->_cellMouseIsectPos.z});
                                const int fl[2] = {(int)floorf(yw->_cellMouseIsectPos.x / robo_map.field_1E0),
                                                   (int)floorf(yw->_cellMouseIsectPos.z / robo_map.field_1E4)};
                                uint64_t tri = UiRegion::kFnvSeed;
                                Common::Point op(0, 0);
                                if ( NC_STACK_ypabact *u = yw->_userUnit )
                                {
                                    float c[6];
                                    tri = FnvV(tri, MapViewTriangle(yw, u, c));
                                    for (int k = 0; k < 3; k++) { const Common::Point q = MapPointFrom(pj, {c[2 * k], c[2 * k + 1]}); tri = FnvV(tri, q.x); tri = FnvV(tri, q.y); }
                                    op = MapPointFrom(pj, {u->_position.x, u->_position.z});
                                }
                                const int bx[4] = {dword_516510, dword_516514, dword_516518, dword_51651C};
                                frames++;
                                if ( frames > 1 )
                                {
                                    if ( h != last )
                                    {
                                        changes++;
                                        if ( rs == 0 )
                                            reusedOnChange++;
                                        if ( changes <= 40 || rs == 0 )
                                            printf("map-trace: map frame %ld: steered state changed -> %s\n", frames, rs == 0 ? "KEPT DRAWING SHOWN (wrong)" : "drawn this frame");
                                    }
                                    if ( yw->_cellOnMouse == lastCell && fl[0] == lastFloor[0] && fl[1] == lastFloor[1] &&
                                         (ip.x != lastPix[0] || ip.y != lastPix[1]) )
                                    {
                                        cross++;   // the old floor bucket held, the drawn marker pixel moved
                                        if ( rs == 0 ) crossKept++;
                                    }
                                    if ( tri != lastTri && op.x == lastOwn[0] && op.y == lastOwn[1] )
                                    {
                                        turn++;   // turning in place: the view triangle moved, the unit did not
                                        if ( rs == 0 ) turnKept++;
                                    }
                                    static int boxLines = 0;
                                    if ( (robo_map.field_1E8 & 0x200) && boxLines < 50 )
                                    {
                                        boxLines++;
                                        printf("map-trace: map frame %ld: drag box %d,%d - %d,%d -> %s\n", frames, bx[0], bx[1], bx[2], bx[3], rs == 0 ? "kept drawing" : "drawn");
                                    }
                                    if ( (robo_map.field_1E8 & 0x200) && memcmp(bx, lastBox, sizeof(bx)) )
                                    {
                                        box++;   // the drag box's corners moved
                                        if ( rs == 0 ) boxKept++;
                                    }
                                }
                                last = h; lastTri = tri; lastCell = yw->_cellOnMouse;
                                lastFloor[0] = fl[0]; lastFloor[1] = fl[1]; lastPix[0] = ip.x; lastPix[1] = ip.y;
                                lastOwn[0] = op.x; lastOwn[1] = op.y; memcpy(lastBox, bx, sizeof(bx));
                                if ( frames % 600 == 0 )
                                {
                                    printf("map-trace: %ld map frames, %ld with a steered change, %ld of them showed the kept drawing\n", frames, changes, reusedOnChange);
                                    printf("map-trace: marker crossed a rounding boundary inside one cell %ld times (kept drawing %ld); turned in place %ld frames (kept %ld); drag box moved %ld frames (kept %ld)\n",
                                           cross, crossKept, turn, turnKept, box, boxKept);
                                    printf("map-oracle: %ld reusing frames checked against a fresh drawing's steered coordinates, %ld where they had moved (wrong)\n",
                                           s_mapOracleSamples, s_mapOracleMiss);
                                }
                            }
                        }
#endif
                    }
                    // UA_WIN_VERIFY=1 (test builds only): a reused map (all of it, or its window/sector layer) against a fresh drawing
                    auto mapVerify = [&]() {
#ifdef UA_TEST_HOOKS
                        if ( GFX::Engine.MapVerifyBegin() )
                        {
#ifndef __ANDROID__
                            const bool oracle = rs == 0 && MapTraceOn() && s_mapOracleValid;
                            if ( oracle ) { g_mapSteerRec = true; g_mapSteerHash = UiRegion::kFnvSeed; }
#endif
                            GFX::Engine.ProcessDrawSeq(lstnode->cmdCommands, &lstnode->cmdInclude);
                            lstnode->postDraw(yw);
                            GFX::Engine.MapVerifyEnd();
#ifndef __ANDROID__
                            if ( oracle )
                            {
                                g_mapSteerRec = false;
                                s_mapOracleSamples++;
                                if ( g_mapSteerHash != s_mapOracleLast && ++s_mapOracleMiss <= 20 )
                                    printf("map-oracle: a reused frame whose fresh drawing draws steered things elsewhere (KEPT DRAWING SHOWN, wrong)\n");
                            }
#endif
                        }
#endif
                    };
                    if ( rs == 0 )
                    {
                        MapProjection(yw);   // the map's last drawing is in place; restore its picking fields
                        mapVerify();
                    }
                    else
                    {
                        // the unit layer (postDraw) clears and rebuilds t1_cmdbuf_3, which the window/sector layer
                        // includes: a probe drawing starts from the stream this drawing started from
                        static CmdStream inc3;
                        bool inc3Ok = false;   // (no memory for the copy: no probe drawings, drawn as before)
                        if ( isMap && GFX::Engine.MapProbeMayFollow() )
                        {
                            try { inc3 = robo_map.t1_cmdbuf_3; inc3Ok = true; }
                            catch ( const std::bad_alloc & ) { CmdStream().swap(inc3); }
                        }
#if defined(UA_TEST_HOOKS) && !defined(__ANDROID__)
                        const bool oracleRec = isMap && MapTraceOn();   // (the steered coordinates of this real drawing)
                        if ( oracleRec ) { g_mapSteerRec = true; g_mapSteerHash = UiRegion::kFnvSeed; }
#endif
                        if ( rs == 1 )
                        {
                            GFX::Engine.ProcessDrawSeq(lstnode->cmdCommands, &lstnode->cmdInclude);
                            if ( isMap )
                                GFX::Engine.RegionLayerDone();
                        }

                        if ( lstnode->postDraw )
                            lstnode->postDraw(yw);
#if defined(UA_TEST_HOOKS) && !defined(__ANDROID__)
                        if ( oracleRec ) { g_mapSteerRec = false; s_mapOracleLast = g_mapSteerHash; s_mapOracleValid = true; }
#endif

                        if ( isMap )
                        {
                            GFX::Engine.RegionDrawn();
                            // its probe drawings, when units' markers were drawn under it lately (gfx.h WinProbeBegin)
                            if ( !inc3Ok )
                                GFX::Engine.WinProbeAbort(GFX::GFXEngine::kMapProbe);
                            while ( GFX::Engine.WinProbeBegin(GFX::GFXEngine::kMapProbe) )
                            {
                                try { robo_map.t1_cmdbuf_3 = inc3; }
                                catch ( const std::bad_alloc & ) { GFX::Engine.WinProbeAbort(GFX::GFXEngine::kMapProbe); }
                                GFX::Engine.ProcessDrawSeq(lstnode->cmdCommands, &lstnode->cmdInclude);
                                lstnode->postDraw(yw);
                                GFX::Engine.WinProbeEnd(GFX::GFXEngine::kMapProbe);
                            }
                            if ( rs == 2 )
                                mapVerify();
                        }
                    }
                }
            }
            if ( wsT0 )
            {
                GFX::Engine.Screen();   // its queued fills
                WinStatsAdd(WinStatsName(lstnode), (SDL_GetPerformanceCounter() - wsT0) * 1000.0 / SDL_GetPerformanceFrequency(), false);
            }
        }
        PadPage::Draw(yw); // CONTROLLER BUTTONS page over the in-mission menu
        if ( !s_menuNotice1.empty() )
        {
            if ( exit_menu.IsOpen() )
                LookSwitch::DrawNoticeBox(yw, s_menuNotice1, s_menuNotice2, exit_menu.y + exit_menu.h + yw->_fontH / 2);
            else
                s_menuNotice1.clear(); // the menu was closed: read, gone (the message log keeps it)
        }
        LookSwitch::DrawBench(yw);                // the first-start benchmark's caption
        yw_DrawFps(yw);                           // Options > Show frame rate (off: one test)
        UA_VR_HUD_LAP(HUD_WINDOWS);

        if ( haveUnit && yw->_userUnit->_status != BACT_STATUS_DEAD )
        {
            sb_0x4d7c08__sub0__sub0(yw);
            sb_0x4d7c08__sub0__sub2(yw);
        }
        UA_VR_HUD_LAP(HUD_MARKERS);
        // Let actual tooltips, menus and chat take priority over the entry hint.
        const bool heliHint = haveUnit && yw->_userUnit->_bact_type == BACT_TYPES_BACT
             && yw->_userUnit->_status != BACT_STATUS_DEAD
             && yw->_timeStamp - yw->_vehicleTakenControlTimestamp < 5000 && !yw->_toolTipId
             && !exit_menu.IsOpen() && !yw_MenuHoldsMission(yw) && !CoopChat::HeldThisFrame()
#ifdef UA_VR_ENABLED
             && !VR::Active()
#endif
             && yw->_GameShell && yw->_GameShell->ModernHelicopterKeys();
        if ( heliHint )
        {
            const auto &keys = Input::Engine.KeyTitle;
            yw->SetShowingTooltipText(fmt::sprintf(Locale::Text::Advanced(Locale::ADV_HELI_KEYS),
                keys.at(Input::KC_W), keys.at(Input::KC_S), keys.at(Input::KC_R), keys.at(Input::KC_F)));
        }
        draw_tooltip(yw, heliHint);
        // the cards last: placed clear of this frame's message lines, frame rate, caption and tooltip (yw_CardAvoidBoxes)
        LookSwitch::Draw(yw, exit_menu.IsOpen() || yw_MenuHoldsMission(yw)); // the look switch hint (first mission starts); not over a menu or its question
        Newcomer::Frame(yw, exit_menu.IsOpen() || yw_MenuHoldsMission(yw) || PadPage::IsOpen() || ReportBox::IsOpen()); // beginner tip cards (training missions; off: one test); held back while Send Feedback is open
        {
            const uint64_t wsT0 = WinStatsOn() ? (GFX::Engine.Screen(), SDL_GetPerformanceCounter()) : 0;
            if ( !WinDrawRetained(&up_panel) )
                GFX::Engine.ProcessDrawSeq(up_panel.cmdCommands, &up_panel.cmdInclude);
            if ( wsT0 )
            {
                GFX::Engine.Screen();
                WinStatsAdd("energy", (SDL_GetPerformanceCounter() - wsT0) * 1000.0 / SDL_GetPerformanceFrequency(), true);
            }
        }
#ifdef UA_VR_ENABLED
        // in a vehicle the tool bar floats over the moving world on the VR panel
        // (and over the dash below it); a dark backing keeps its thin icons readable.
        if ( VR::Active() && haveUnit && yw->_userUnit->_bact_type != BACT_TYPES_ROBO && (bzda.field_1D4 & 1) && bzda.IsOpen() )
        {
            if ( SDL_Surface *scr = GFX::Engine.Screen() )
            {
                const float sx = (float)scr->w / yw->_screenSize.x, sy = (float)scr->h / yw->_screenSize.y;
                SDL_Rect r = { (int)((bzda.x - 4) * sx), (int)((bzda.y - 3) * sy), (int)((bzda.w + 8) * sx), (int)((bzda.h + 6) * sy) };
                SDL_FillRect(scr, &r, SDL_MapRGBA(scr->format, 6, 8, 6, 190));
            }
        }
#endif
        sb_0x4d7c08__sub0__sub1();
        UA_VR_HUD_LAP(HUD_MISC);
#ifdef UA_VR_ENABLED
        yw_VRPointerAndCard(yw);
#endif
        UA_VR_HUD_LAP(HUD_CARD);
#undef UA_VR_HUD_LAP
    }
}


void buy_list_update_sub(NC_STACK_ypaworld *yw, int a2, GuiList *lstvw, CmdStream *cur, char a5, const std::string &a6, int a7)
{
    int v33 = lstvw->entryWidth - 2 * yw->_fontBorderW;

    FontUA::ColumnItem v24[3];

    int v14;
    int v15;
    int v16;
    int v17;

    if ( a2 )
    {
        FontUA::set_txtColor(cur, yw->_iniColors[62].r, yw->_iniColors[62].g, yw->_iniColors[62].b);

        v14 = 9;
        v15 = 98;
        v16 = 99;
        v17 = 100;
    }
    else
    {
        FontUA::set_txtColor(cur, yw->_iniColors[61].r, yw->_iniColors[61].g, yw->_iniColors[61].b);

        v14 = 0;
        v16 = 102;
        v15 = 102;
        v17 = 102;
    }

    int v19 = yw->_guiTiles[v14]->map[48].w;

    v24[0].txt = a5;
    v24[0].fontID = 28;
    v24[0].width = squadron_manager.field_2CC;
    v24[0].prefixChar = 0;
    v24[0].postfixChar = 0;
    v24[0].spaceChar = 64;
    v24[0].flags = 4;

    v24[1].fontID = v14;
    v24[1].spaceChar = v16;
    v24[1].prefixChar = v15;
    v24[1].txt = a6;
    v24[1].flags = 37;
    v24[1].width = v33 - squadron_manager.field_2CC - 5 * v19;
    v24[1].postfixChar = 0;

    v24[2].txt = fmt::sprintf("%d", a7);
    v24[2].fontID = v14;
    v24[2].spaceChar = v16;
    v24[2].postfixChar = v17;
    v24[2].width = 5 * v19;
    v24[2].flags = 42;
    v24[2].prefixChar = 0;

    FontUA::select_tileset(cur, 0);

    FontUA::store_u8(cur, 123);

    FontUA::select_tileset(cur, v14);

    FontUA::op10(cur, squadron_manager.field_2CC);

    FontUA::store_u8(cur, v16);

    FontUA::add_xpos(cur, -squadron_manager.field_2CC);

    FormateColumnItem(yw, cur, 3, v24);

    FontUA::select_tileset(cur, 0);

    FontUA::store_u8(cur, 125);

    FontUA::next_line(cur);
}

float NC_STACK_ypaworld::sub_4498F4()
{
    float v3 = 1.0;

    if ( _isNetGame )
    {
        if ( _levelUnitLimitType == 2 )
        {
            int v1 = _countUnitsPerOwner[_userRobo->_owner] - _levelUnitLimit;
            if ( v1 > 0 )
                v3 = (_levelUnitLimitArg * v1) * 0.01 + 1.0;
        }
    }

    return v3;
}

void gui_update_create_btn__sub0(NC_STACK_ypaworld *yw)
{
    gui_lstvw.itemBlock.clear();
    Input::Engine.RemClickBox(&gui_lstvw);
    Input::Engine.AddClickBoxFront(&gui_lstvw);

    gui_lstvw.numEntries = bzda.field_8E8;
    gui_lstvw.selectedEntry = bzda.field_8F8;

    if ( gui_lstvw.maxShownEntries >= bzda.field_8E8 )
        gui_lstvw.shownEntries = bzda.field_8E8;
    else
        gui_lstvw.shownEntries = gui_lstvw.maxShownEntries;

    if ( gui_lstvw.firstShownEntries + gui_lstvw.shownEntries > gui_lstvw.numEntries )
        gui_lstvw.firstShownEntries = gui_lstvw.numEntries - gui_lstvw.shownEntries;

    gui_lstvw.SetRect(yw, -2, -2);

    gui_lstvw.x = bzda.field_904 + bzda.x;
    gui_lstvw.y = bzda.field_918 + bzda.y - gui_lstvw.h;

    gui_lstvw.ItemsPreLayout(yw, &gui_lstvw.itemBlock, 0, "uvw");

    for (int i = 0; i < gui_lstvw.shownEntries; i++ )
    {
        int v21 = 0;
        int v3 = i + gui_lstvw.firstShownEntries;

        if ( bzda.field_4DC[ v3 ].i == 1 )
        {
            int v5 = bzda.field_4DC[ v3 ].d;

            const World::TVhclProto &proto = yw->_vhclProtos[v5];

            int v17 = dround(yw->sub_4498F4() * 2 * proto.energy / 100.0);

            const std::string v8 = yw->GetVehicleName(proto);

            if ( v3 == gui_lstvw.selectedEntry )
                v21 = 1;

            buy_list_update_sub(yw, v21, &gui_lstvw, &gui_lstvw.itemBlock, proto.type_icon, v8, v17);
        }
        else if ( bzda.field_4DC[ v3 ].i == 2 )
        {
            int v9 = bzda.field_4DC[ v3 ].d;
            const World::TBuildingProto &v10 = yw->_buildProtos[v9];

            int v18 = dround(yw->sub_4498F4() * v10.Energy / 100.0);
            
            std::string v13;
            if ( yw->_isNetGame )
                v13 = yw->GetBuildingName(v10, true);
            else
                v13 = yw->GetBuildingName(v10, false);
                
            if ( v3 == gui_lstvw.selectedEntry )
                v21 = 1;

            buy_list_update_sub(yw, v21, &gui_lstvw, &gui_lstvw.itemBlock, v10.TypeIcon, v13, v18);
        }
    }

    gui_lstvw.ItemsPostLayout(yw, &gui_lstvw.itemBlock, 0, "xyz");

    FontUA::set_end(&gui_lstvw.itemBlock);
}


void gui_update_create_btn(NC_STACK_ypaworld *yw, CmdStream *cur)
{
    if ( yw->_userUnit->_status == BACT_STATUS_DEAD )
    {
        bzda.buttons[0] = ButtonBox(); //create_btn

        FontUA::select_tileset(cur, 23);
        FontUA::store_u8(cur, 67);

        yw->GuiWinClose( &gui_lstvw );
    }
    else
    {
        bzda.buttons[0] = ButtonBox(bzda.field_904, bzda.field_918, yw->_iconOrderW, yw->_iconOrderH);

        if ( !(bzda.field_1CC & 0x16) )
        {
            bzda.buttons[0] = ButtonBox(); //create_btn

            FontUA::select_tileset(cur, 23);
            FontUA::store_u8(cur, 67);
        }
        else
        {
            if ( bzda.field_1D0 & 0x16 )
            {
                if ( gui_lstvw.IsOpen() )
                    gui_update_create_btn__sub0(yw);

                FontUA::select_tileset(cur, 22);
            }
            else
            {
                FontUA::select_tileset(cur, 21);
            }

            int v9 = bzda.field_1D0 & 0x16;

            if (v9 == 0x10)
                FontUA::store_u8(cur, 70);
            else if (v9 == 4)
                FontUA::store_u8(cur, 68);
            else if (v9 == 2)
                FontUA::store_u8(cur, 67);
            else
                FontUA::store_u8(cur, 67);
        }
    }
}

void gui_update_map_squad_btn(NC_STACK_ypaworld *yw, CmdStream *cur)
{
    if ( yw->_userUnit->_status == BACT_STATUS_DEAD )
    {
        FontUA::select_tileset(cur, 23);

        FontUA::store_u8(cur, 72);
        FontUA::store_u8(cur, 73);

        bzda.buttons[2] = ButtonBox(); //map_btn
        bzda.buttons[3] = ButtonBox(); //squad_btn

        yw->GuiWinClose( &robo_map );
        yw->GuiWinClose( &squadron_manager );
        yw->GuiWinClose( &info_log );
    }
    else
    {
        int v8 = bzda.field_908;

        for (int i = 2; i < 4; i++)
        {
            bzda.buttons[i] = ButtonBox(v8, bzda.field_918, yw->_iconOrderW, yw->_iconOrderH);

            v8 += yw->_iconOrderW;
        }

        if ( robo_map.IsClosed() )
            FontUA::select_tileset(cur, 21);
        else
            FontUA::select_tileset(cur, 22);

        FontUA::store_u8(cur, 72);

        if ( squadron_manager.IsClosed() )
            FontUA::select_tileset(cur, 21);
        else
            FontUA::select_tileset(cur, 22);

        FontUA::store_u8(cur, 73);
    }
}

void gui_update_player_panel(NC_STACK_ypaworld *yw, CmdStream *cur)
{
    int v35 = 0;

    if ( yw->_userRobo == yw->_userUnit )
    {
        if ( !yw->_cmdrsRemap.empty() )
            v35 = 0x80;

        if ( bzda.field_8DC )
            v35 |= 0x40;
    }
    else if ( yw->_userUnit->_status == BACT_STATUS_DEAD )
    {
        v35 = 0x90;
    }
    else if ( yw->_playerInHSGun )
    {
        v35 = 0x90;

        if ( bzda.field_8DC > 1 )
            v35 = 0xD0;
    }
    else if ( yw->_userUnit->IsParentMyRobo() )
    {
        v35 = 0x10;

        if ( yw->_userUnit->_bact_type == BACT_TYPES_GUN )
        {
            if ( !yw->_cmdrsRemap.empty() )
                v35 = 0x90;
        }
        else if ( yw->_cmdrsRemap.size() > 1 )
            v35 = 0x90;

        if ( !yw->_userUnit->_kidList.empty() )
            v35 |= 0x40;
    }
    else
    {
        v35 = 0x70;

        if ( yw->_userUnit->_bact_type == BACT_TYPES_GUN )
        {
            if ( !yw->_cmdrsRemap.empty() )
                v35 = 0xF0;
        }
        else if ( yw->_cmdrsRemap.size() > 1 )
            v35 = 0xF0;
    }

    if ( yw->_userRobo->_status == BACT_STATUS_DEAD )
        v35 = 0;

    if ( bzda.field_1CC & 8 )
    {
        bzda.buttons[1] = ButtonBox(bzda.field_90C, bzda.field_918, yw->_iconOrderW, yw->_iconOrderH); //into_vhcl_btn

        if ( bzda.field_1D0 & 8 )
            FontUA::select_tileset(cur, 22);
        else
            FontUA::select_tileset(cur, 21);

        FontUA::store_u8(cur, 69);
    }
    else
    {
        bzda.buttons[1] = ButtonBox();

        FontUA::select_tileset(cur, 23);
        FontUA::store_u8(cur, 69);
    }


    if ( v35 & 0x10 )
    {
        bzda.buttons[4] = ButtonBox(yw->_iconOrderW + bzda.field_90C, bzda.field_918, yw->_iconOrderW, yw->_iconOrderH); //to_host_btn

        if ( bzda.field_91C & 0x10 )
            FontUA::select_tileset(cur, 22);
        else
            FontUA::select_tileset(cur, 21);

        FontUA::store_u8(cur, 81);
    }
    else
    {
        bzda.buttons[4] = ButtonBox(); //to_host_btn

        FontUA::select_tileset(cur, 23);
        FontUA::store_u8(cur, 81);
    }

    if ( v35 & 0x20 )
    {
        bzda.buttons[5] = ButtonBox(bzda.field_90C + 2 * yw->_iconOrderW, bzda.field_918, yw->_iconOrderW, yw->_iconOrderH); //to_leader_btn

        if ( bzda.field_91C & 0x20 )
            FontUA::select_tileset(cur, 22);
        else
            FontUA::select_tileset(cur, 21);

        FontUA::store_u8(cur, 82);
    }
    else
    {
        bzda.buttons[5] = ButtonBox(); // to_leader_btn

        FontUA::select_tileset(cur, 23);
        FontUA::store_u8(cur, 82);
    }

    if ( v35 & 0x40 )
    {
        if ( !bzda.field_8DC || (yw->_userRobo != yw->_userUnit && !yw->_playerInHSGun) )
        {
            bzda.buttons[6] = ButtonBox(bzda.field_90C + 3 * yw->_iconOrderW, bzda.field_918, yw->_iconOrderW, yw->_iconOrderH); //turrets_btn

            if ( bzda.field_91C & 0x40 )
                FontUA::select_tileset(cur, 22);
            else
                FontUA::select_tileset(cur, 21);

            FontUA::store_u8(cur, 83);
        }
        else
        {
            bzda.buttons[6] = ButtonBox(bzda.field_90C + 3 * yw->_iconOrderW, bzda.field_918, yw->_iconOrderW, yw->_iconOrderH); //turrets_btn

            if ( bzda.field_91C & 0x40 )
                FontUA::select_tileset(cur, 22);
            else
                FontUA::select_tileset(cur, 21);

            FontUA::store_u8(cur, 66);
        }
    }
    else
    {
        bzda.buttons[6] = ButtonBox(); // turrets_btn

        FontUA::select_tileset(cur, 23);
        FontUA::store_u8(cur, 83);
    }

    if ( v35 & 0x80 )
    {
        bzda.buttons[7] = ButtonBox(4 * yw->_iconOrderW + bzda.field_90C, bzda.field_918, yw->_iconOrderW, yw->_iconOrderH); //next_squad_btn

        if ( bzda.field_91C & 0x80 )
            FontUA::select_tileset(cur, 22);
        else
            FontUA::select_tileset(cur, 21);

        FontUA::store_u8(cur, 84);
    }
    else
    {
        bzda.buttons[7] = ButtonBox(); //next_squad_btn

        FontUA::select_tileset(cur, 23);
        FontUA::store_u8(cur, 84);
    }
}

void gui_update_tools(NC_STACK_ypaworld *yw, CmdStream *cur)
{
    if ( yw->_userUnit->_status == BACT_STATUS_DEAD )
    {
        bzda.buttons[8] = ButtonBox(); // analyzer_btn

        FontUA::select_tileset(cur, 23);
        FontUA::store_u8(cur, 63);
    }
    else
    {
        bzda.buttons[8] = ButtonBox(bzda.field_910, bzda.field_918, yw->_iconOrderW, yw->_iconOrderH); // analyzer_btn

        if ( bzda.field_91C & 0x100 )
            FontUA::select_tileset(cur, 22);
        else
            FontUA::select_tileset(cur, 21);

        FontUA::store_u8(cur, 63);
    }

    bzda.buttons[9] = ButtonBox(yw->_iconOrderW + bzda.field_910, bzda.field_918, yw->_iconOrderH, yw->_iconOrderW); // help_btn

    if ( bzda.field_91C & 0x200 )
        FontUA::select_tileset(cur, 22);
    else
        FontUA::select_tileset(cur, 21);

    FontUA::store_u8(cur, 76);

    bzda.buttons[10] = ButtonBox(bzda.field_910 + 2 * yw->_iconOrderW,  bzda.field_918,  yw->_iconOrderW,  yw->_iconOrderH); // menu_btn

    if ( bzda.field_91C & 0x400 )
        FontUA::select_tileset(cur, 22);
    else
        FontUA::select_tileset(cur, 21);

    FontUA::store_u8(cur, 85);
}

void sub_449970(NC_STACK_ypaworld *yw, CmdStream *cur, int a4, int a3, const std::string &a5, int a6, int a7)
{
    int v10, v22;

    if ( yw->_screenSize.x >= 512 )
    {
        v22 = a7 - 72;
        v10 = a4 + a7 - 72 + 16;
    }
    else
    {
        v22 = a7 - 56;
        v10 = a4 + a7 - 56 + 8;
    }

    FontUA::select_tileset(cur, 15);

    FontUA::set_xpos(cur, a4);
    FontUA::set_ypos(cur, a3);

    int v14 = yw->_fontH - yw->_guiTiles[51]->h;

    FontUA::ColumnItem arg;
    arg.txt = a5;
    arg.width = v22;
    arg.fontID = 15;
    arg.prefixChar = 0;
    arg.spaceChar = 32;
    arg.postfixChar = 0;
    arg.flags = 40;

    FormateTextAlignedClippedString(yw, cur, &arg);

    FontUA::select_tileset(cur, 51);

    FontUA::set_xpos(cur, v10);
    FontUA::set_ypos(cur, (v14 / 2) + a3);

    for (int i = 0; i < a6; i++)
        FontUA::store_u8(cur, yw->_userRobo->_owner);
}

void ypaworld_func64__sub7__sub2__sub1__sub0(NC_STACK_ypaworld *yw, CmdStream *cur)
{
    if ( bzda.field_1D0 & 6 )
    {
        if ( bzda.field_8EC != -1 && !yw->_playerInHSGun )
        {
            World::TVhclProto *v4 = &yw->_vhclProtos[ bzda.field_2DC[ bzda.field_8EC ] ];
            int a6 = v4->job_fighttank / 2;
            int v26 = v4->job_fightflyer / 2;
            int v25 = v4->job_fighthelicopter / 2;
            int v28 = v4->job_conquer / 2;
            int v5 = v4->job_fightrobo / 2;
            int v29 = v4->job_reconnoitre / 2;

            if ( !a6 )
                a6 = 1;

            if ( !v5 )
                v5 = 1;

            if ( !v26 )
                v26 = 1;

            if ( !v25 )
                v25 = 1;

            if ( !v28 )
                v28 = 1;

            if ( !v29 )
                v29 = 1;

            int v29_4 = 4 * yw->_screenSize.x / 7;
            int v6 = yw->_screenSize.x - v29_4;

            int v30 = -(yw->_downScreenBorder + 7 * yw->_fontH);

            FontUA::set_txtColor(cur, yw->_iniColors[63].r, yw->_iniColors[63].g, yw->_iniColors[63].b);

            sub_449970(yw, cur, v29_4, v30,  Locale::Text::Advanced(Locale::ADV_VSROBO), v5, v6);

            v30 += yw->_fontH;

            sub_449970(yw, cur, v29_4, v30,  Locale::Text::Advanced(Locale::ADV_VSTANK), a6, v6);

            v30 += yw->_fontH;

            sub_449970(yw, cur, v29_4, v30,  Locale::Text::Advanced(Locale::ADV_VSPLANE), v26, v6);

            v30 += yw->_fontH;

            sub_449970(yw, cur, v29_4, v30,  Locale::Text::Advanced(Locale::ADV_VSHELI), v25, v6);

            v30 += yw->_fontH;

            sub_449970(yw, cur, v29_4, v30,  Locale::Text::Advanced(Locale::ADV_CAPTURE), v28, v6);

            v30 += yw->_fontH;

            sub_449970(yw, cur, v29_4, v30,  Locale::Text::Advanced(Locale::ADV_RECON), v29, v6);
        }
    }
}


void ypaworld_func64__sub7__sub2__sub1(NC_STACK_ypaworld *yw)
{
    sub_4C3A54(yw);

    bzda.cmdCommands.clear();

    if ( bzda.field_1D4 & 1 )
    {
        int v20 = bzda.x - (yw->_screenSize.x / 2);
        int v21 = bzda.y - (yw->_screenSize.y / 2);

        if ( !(bzda.field_1D8 & 1) )
        {
            bzda.field_1D8 |= 1;
            Input::Engine.AddClickBoxFront(&bzda);
        }

        Input::Engine.RemClickBox(&bzda);
        Input::Engine.AddClickBoxFront(&bzda);

        FontUA::select_tileset(&bzda.cmdCommands, 21);
        FontUA::set_center_xpos(&bzda.cmdCommands, v20);
        FontUA::set_center_ypos(&bzda.cmdCommands, v21);


        if ( bzda.field_904 > 0 )
            FontUA::add_xpos(&bzda.cmdCommands, bzda.field_904);

        gui_update_create_btn(yw, &bzda.cmdCommands);

        if ( bzda.field_8FC > 0 )
            FontUA::add_xpos(&bzda.cmdCommands, bzda.field_8FC);

        gui_update_map_squad_btn(yw, &bzda.cmdCommands);

        if ( bzda.field_8FC > 0 )
            FontUA::add_xpos(&bzda.cmdCommands, bzda.field_8FC);

        gui_update_player_panel(yw, &bzda.cmdCommands);

        if ( bzda.field_8FC > 0 )
            FontUA::add_xpos(&bzda.cmdCommands, bzda.field_8FC);

        gui_update_tools(yw, &bzda.cmdCommands);

        if ( gui_lstvw.IsOpen() )
            ypaworld_func64__sub7__sub2__sub1__sub0(yw, &bzda.cmdCommands);
    }

    FontUA::set_end(&bzda.cmdCommands);

    if ( gui_lstvw.IsOpen() )
        gui_lstvw.Formate(yw);
}


NC_STACK_ypabact * ypaworld_func64__sub7__sub2__sub6(NC_STACK_ypaworld *yw)
{
    if ( !yw->_prevUnitId )
        return NULL;

    if ( yw->_prevUnitId == yw->_userRobo->_gid )
        return yw->_userRobo;

    for( NC_STACK_ypabact* &comm : yw->_userRobo->_kidList )
    {
        if ( comm->_status != BACT_STATUS_DEAD && comm->_status != BACT_STATUS_CREATE && comm->_status != BACT_STATUS_BEAM )
        {
            if ( yw->_prevUnitId == comm->_gid )
                return comm;

            for( NC_STACK_ypabact* &unit : comm->_kidList )
            {
                if ( unit->_status != BACT_STATUS_DEAD && unit->_status != BACT_STATUS_CREATE && unit->_status != BACT_STATUS_BEAM && yw->_prevUnitId == unit->_gid )
                    return unit;
            }
        }
    }

    return NULL;
}

void ypaworld_func64__sub7__sub2__sub7(NC_STACK_ypaworld *yw)
{
    if ( !yw->_userUnit->_parent || yw->_userUnit->_parent != yw->_userRobo )
    {
        if ( yw->_userUnit->_bact_type != BACT_TYPES_ROBO && yw->_userUnit->_bact_type != BACT_TYPES_MISSLE && yw->_userUnit->_bact_type != BACT_TYPES_GUN )
        {
            // a shared station's guest: "make leader" is a regroup order for the host
            if ( RemoteOrders::GuestRegroup(yw, yw->_userUnit, nullptr, RemoteOrders::RG_PROMOTE) )
                return;
            bact_arg109 v5;
            v5.field_0 = 2;
            v5.field_4 = yw->_userUnit->_parent;

            yw->_userUnit->ReorganizeGroup(&v5);
        }
    }
}

int ypaworld_func64__sub7__sub2__sub3(NC_STACK_ypaworld *yw, TInputState *inpt)
{
    TClickBoxInf *winpt = &inpt->ClickInf;

    switch ( inpt->HotKeyID )
    {
    case 0:
        if ( bzda.field_1CC & 1 )
            bzda.field_1D0 = 1;
        break;

    case 1:
        if ( yw->_userUnit == yw->_userRobo )
        {
            if ( bzda.buttons[6] ) //turrets_btn
            {
                winpt->selected_btnID = 6;
                winpt->selected_btn = &bzda;
                winpt->flag |= TClickBoxInf::FLAG_BTN_UP;
            }
        }
        break;

    case 2:
        if ( bzda.field_1CC & 2 )
        {
            if ( bzda.field_1D0 & 0x16 )
            {
                bzda.field_1D0 = bzda.field_1CC & 1;
            }
            else
            {
                if ( !(bzda.field_1D0 & 2) || gui_lstvw.IsClosed() )
                {
                    yw->GuiWinOpen( &gui_lstvw );
                    gui_lstvw.listFlags |= (GuiList::GLIST_FLAG_IN_SELECT | GuiList::GLIST_FLAG_NO_SCROLL);
                }
                else
                {
                    yw->GuiWinClose( &gui_lstvw );
                }

                if ( bzda.field_8E0 <= bzda.field_8F8 )
                    bzda.field_1D0 = 16;
                else
                    bzda.field_1D0 = 2;

                return 0;
            }
        }
        break;

    case 3:
        if ( bzda.field_1CC & 4 )
        {
            if ( bzda.field_1D0 & 0x16 )
            {
                bzda.field_1D0 = bzda.field_1CC & 1;
            }
            else
            {
                if ( !(bzda.field_1D0 & 4) || gui_lstvw.IsClosed() )
                {
                    yw->GuiWinOpen( &gui_lstvw );
                    gui_lstvw.listFlags |= (GuiList::GLIST_FLAG_IN_SELECT | GuiList::GLIST_FLAG_NO_SCROLL);
                }
                else
                {
                    yw->GuiWinClose( &gui_lstvw );
                }

                bzda.field_1D0 = 4;
                return 0;
            }
        }
        break;

    case 4:
        if ( bzda.field_1CC & 8 )
        {
            winpt->selected_btn = &bzda;
            winpt->selected_btnID = 1;
            winpt->flag |= TClickBoxInf::FLAG_BTN_DOWN;
        }
        break;

    case 7:
        if ( bzda.field_1CC & 0x20 )
        {
            if ( bzda.field_1D0 & 0x20 )
                bzda.field_1D0 = bzda.field_1CC & 1;
            else
                bzda.field_1D0 = 32;
        }
        break;

    case 8:
        if ( yw->_userUnit->_status != BACT_STATUS_DEAD )
        {
            winpt->selected_btnID = 2;
            winpt->selected_btn = &bzda;
            winpt->flag |= TClickBoxInf::FLAG_BTN_DOWN;
        }
        break;

    case 9:
        if ( yw->_userUnit->_status != BACT_STATUS_DEAD )
        {
            winpt->selected_btnID = 3;
            winpt->selected_btn = &bzda;
            winpt->flag |= TClickBoxInf::FLAG_BTN_DOWN;
        }
        break;

    case 20:
        if ( bzda.buttons[7] ) //next_squad_btn
        {
            winpt->selected_btnID = 7;
            winpt->selected_btn = &bzda;
            winpt->flag |= TClickBoxInf::FLAG_BTN_UP;
        }
        break;

    case 21:
        if ( bzda.buttons[4] ) //to_host_btn
        {
            winpt->selected_btnID = 4;
            winpt->selected_btn = &bzda;
            winpt->flag |= TClickBoxInf::FLAG_BTN_UP;
        }
        break;

    case 22:
        if ( bzda.buttons[6] ) //turrets_btn
        {
            winpt->selected_btnID = 6;
            winpt->selected_btn = &bzda;
            winpt->flag |= TClickBoxInf::FLAG_BTN_UP;
        }
        break;

    case 23:
        if ( bzda.buttons[5] ) //to_leader_btn
        {
            winpt->selected_btnID = 5;
            winpt->selected_btn = &bzda;
            winpt->flag |= TClickBoxInf::FLAG_BTN_UP;
        }
        break;

    case 24:
#ifdef UA_VR_ENABLED
        // menu: in VR the Menu button (sent as Esc) toggles the pause panel from
        // anywhere - also in a vehicle, where the original first went back to the
        // host station (bar button 4). Not while a confirm box is up.
        if ( VRPause() )
        {
            if ( exit_menu.IsClosed() )
                ypaworld_func64__sub7__sub2__sub8(yw);
            else
                ypaworld_func64__sub7__sub2__sub9(yw);
            fprintf(stderr, "UAVR pause: menu %s\n", exit_menu.IsOpen() ? "open" : "closed");
            inpt->HotKeyID = -1;
            break;
        }
#endif
        if ( yw->_userRobo->_status == BACT_STATUS_DEAD || bzda.field_1D0 & 1 )
        {
            if ( yw->_userRobo == yw->_userUnit || yw->_userRobo->_status == BACT_STATUS_DEAD )
            {
                if ( bzda.buttons[10] ) //menu_btn
                {
                    winpt->selected_btnID = 10;
                    winpt->selected_btn = &bzda;
                    winpt->flag |= TClickBoxInf::FLAG_BTN_UP;
                }
            }
            else
            {
                winpt->selected_btnID = 4;
                winpt->selected_btn = &bzda;
                winpt->flag |= TClickBoxInf::FLAG_BTN_UP;
                inpt->HotKeyID = -1;
            }
        }
        else
        {
            bzda.field_1D0 = 1;
        }
        break;

    case 25:
        if ( yw->_userUnit != yw->_userRobo )
        {
            if ( yw->_hud.field_0 )
                yw->_hud.field_0 = 0;
            else
                yw->_hud.field_0 = 1;
        }
        break;

    case 27:
        if ( info_log.IsClosed() )
        {
            yw->GuiWinOpen(&info_log);
            yw->GuiWinToFront(&info_log);
        }
        else
            yw->GuiWinClose(&info_log);
        break;

    case 28:
        if ( bzda.field_1D0 == 2 || bzda.field_1D0 == 4 || bzda.field_1D0 == 16 )
        {
            bzda.field_8F8++;
            if ( bzda.field_8F8 >= bzda.field_8E8 )
                bzda.field_8F8 = 0;

            if ( bzda.field_8F8 >= bzda.field_8E0 )
            {
                bzda.field_8F4 = bzda.field_8F8 - bzda.field_8E0;
                bzda.field_1D0 = 16;
                bzda.field_8EC = -1;
            }
            else
            {
                bzda.field_8EC = bzda.field_8F8;
                bzda.field_8F4 = -1;

                if ( !(bzda.field_1D0 & 4) )
                    bzda.field_1D0 = 2;
            }
        }
        return 0;

    case 29:
        if ( bzda.field_1D0 == 2 || bzda.field_1D0 == 4 || bzda.field_1D0 == 16 )
        {
            bzda.field_8F8--;

            if ( bzda.field_8F8 < 0 )
                bzda.field_8F8 = bzda.field_8E8 - 1;

            if ( bzda.field_8F8 >= bzda.field_8E0 )
            {
                bzda.field_8F4 = bzda.field_8F8 - bzda.field_8E0;
                bzda.field_8EC = -1;
                bzda.field_1D0 = 16;
            }
            else
            {
                bzda.field_8EC = bzda.field_8F8;
                bzda.field_8F4 = -1;

                if ( !(bzda.field_1D0 & 4) )
                    bzda.field_1D0 = 2;
            }
        }
        return 0;

    case 38:
    case 39:
    case 40:
    case 41:
    case 42:
        if ( yw->ActiveCmdr() )
        {
            int v16;

            switch ( inpt->HotKeyID )
            {
            case 38:
                v16 = 0;
                break;

            case 39:
                v16 = 25;
                break;

            case 40:
                v16 = 50;
                break;

            case 41:
                v16 = 75;
                break;

            case 42:
                v16 = 100;
                break;
            }

            if ( !RemoteOrders::GuestAggression(yw, yw->ActiveCmdr(), v16) ) // a guest: an order
                yw->ActiveCmdr()->setBACT_aggression(v16);

            if ( yw->_GameShell )
                SFXEngine::SFXe.startSound(&yw->_GameShell->samples1_info, 3);
        }
        break;

    case 43:
        yw->sub_449DE8(Locale::Text::Help(Locale::HELP_GAMEPLAY));
        break;

    case 46:
        if ( yw->_userUnit->_status != BACT_STATUS_DEAD )
        {
            winpt->selected_btnID = 8;
            winpt->selected_btn = &bzda;
            winpt->flag |= TClickBoxInf::FLAG_BTN_UP;
        }
        break;

    default:
        break;
    }

    return 1;
}

NC_STACK_ypabact * NC_STACK_ypaworld::ActiveCmdr() const
{
    return SquadIndex::At(_cmdrsRemap, _activeCmdrRemapIndex);
}

void NC_STACK_ypaworld::ForgetSquadList()
{
    _cmdrsRemap.clear();
    squadron_manager.field_2A8 &= 0xFFFFFFFC; // no drag survives into the next level
    squadron_manager.field_2B4 = -1;
    squadron_manager.field_2BC = NULL;
    squadron_manager.dragSquadCmd = 0;
    squadron_manager.dragGid = 0;
    // the selection starts as in a new game (a loaded mission can reuse a squad's command id)
    _activeCmdrRemapIndex = 0;
    _activeCmdrID = 0;
    _cmdrIdToSelect = -1;
    _activeCmdrKidsCount = 0;
}

NC_STACK_ypabact * NC_STACK_ypaworld::GetDefaultCmdr() const
{
    if ( NC_STACK_ypabact *active = ActiveCmdr() )
        return active;

    if ( !_cmdrsRemap.empty() )
        return _cmdrsRemap.front(); 
    
    return _userRobo;
}

// a shared station: c itself when nobody else drives it, else the first leader after it (wrapping) nobody else drives,
// else the station; c unchanged outside a shared mission (SharedPlay::g_takenCount is 0 there)
static NC_STACK_ypabact *FreeLeaderFrom(const NC_STACK_ypaworld *yw, NC_STACK_ypabact *c)
{
    if ( !SharedPlay::g_takenCount || !c || !SharedPlay::TakenByOther(c) )
        return c;
    size_t at = 0;
    for ( size_t i = 0; i < yw->_cmdrsRemap.size(); i++ )
        if ( yw->_cmdrsRemap[i] == c )
            at = i;
    return SharedPlay::FirstFree(yw->_cmdrsRemap, at, [](NC_STACK_ypabact *u) { return SharedPlay::TakenByOther(u); },
                                 yw->_userRobo);
}

NC_STACK_ypabact * NC_STACK_ypaworld::GetNextCmdrByCmdId(uint32_t cmdrId) const
{
    for (auto it = _cmdrsRemap.begin(); it != _cmdrsRemap.end(); ++it)
    {
        if ( cmdrId == (*it)->_commandID )
        {
            // a shared station: past the leaders another player drives (all of them taken: back to the station)
            if ( SharedPlay::g_takenCount )
            {
                for ( size_t n = 1; n <= _cmdrsRemap.size(); n++ )
                {
                    auto nx = it;
                    for ( size_t k = 0; k < n; k++ )
                        nx = std::next(nx) == _cmdrsRemap.end() ? _cmdrsRemap.begin() : std::next(nx);
                    if ( !SharedPlay::TakenByOther(*nx) )
                        return *nx;
                }
                return _userRobo;
            }
            ++it;
            if (it != _cmdrsRemap.end())
                return *it;

            return _cmdrsRemap.front();
        }
    }
    
    return FreeLeaderFrom(this, GetDefaultCmdr());   // (the squad id no longer found, e.g. after a regroup)
}

NC_STACK_ypabact * NC_STACK_ypaworld::GetNextSquad() const
{
    // a shared station: the default pick when another player drives it is the next free leader
    if ( SharedPlay::g_takenCount && (_userUnit == _userRobo || _playerInHSGun || _userUnit->_bact_type == BACT_TYPES_GUN) )
    {
        NC_STACK_ypabact *d = GetDefaultCmdr();
        return SharedPlay::TakenByOther(d) ? GetNextCmdrByCmdId(d->_commandID) : d;
    }
    if ( _userUnit == _userRobo || _playerInHSGun )
        return GetDefaultCmdr();
    
    if ( _userUnit->_status == BACT_STATUS_DEAD )
    {
        for (NC_STACK_ypabact *comm : _cmdrsRemap)
        {
            if ( _vehicleTakenCommandId == comm->_commandID )
                return FreeLeaderFrom(this, comm);
        }

        return FreeLeaderFrom(this, GetDefaultCmdr());
    }
    
    if ( _userUnit->_bact_type == BACT_TYPES_GUN )
        return FreeLeaderFrom(this, GetDefaultCmdr());

    return GetNextCmdrByCmdId(_vehicleTakenCommandId);
}

void ypaworld_func64__sub7__sub2__sub2(NC_STACK_ypaworld *yw)
{
    if ( yw->_userUnit->_status != BACT_STATUS_DEAD )
    {
        if ( yw->_userUnit == yw->_userRobo )
        {
            yw->_roboMapStatus.Valid = true;
            yw->_roboMapStatus.IsOpen = robo_map.IsOpen();
            yw->_roboMapStatus.Rect.x = robo_map.x;
            yw->_roboMapStatus.Rect.y = robo_map.y;
            yw->_roboMapStatus.Rect.w = robo_map.w;
            yw->_roboMapStatus.Rect.h = robo_map.h;

            yw->_roboMapStatus.Data[0] = robo_map.field_1EC;
            yw->_roboMapStatus.Data[1] = robo_map.field_1ED;
            yw->_roboMapStatus.Data[2] = robo_map.field_1EE;
            yw->_roboMapStatus.Data[3] = robo_map.field_208;
            yw->_roboMapStatus.Data[4] = robo_map.field_20A;
            yw->_roboMapStatus.Data[5] = robo_map.field_20C;
            yw->_roboMapStatus.Data[6] = robo_map.field_20E;

            yw->_roboFinderStatus.Valid = true;
            yw->_roboFinderStatus.IsOpen = squadron_manager.IsOpen();
            yw->_roboFinderStatus.Rect.x = squadron_manager.x;
            yw->_roboFinderStatus.Rect.y = squadron_manager.y;
            yw->_roboFinderStatus.Rect.w = squadron_manager.w;
            yw->_roboFinderStatus.Rect.h = squadron_manager.h;
#ifdef UA_VR_ENABLED
            VR::StationWindowsSaved(yw); // Command Deck auto-closed windows keep their saved state
#endif
        }
        else
        {
            yw->_vhclMapStatus.Valid = true;
            yw->_vhclMapStatus.IsOpen = robo_map.IsOpen();
            yw->_vhclMapStatus.Rect.x = robo_map.x;
            yw->_vhclMapStatus.Rect.y = robo_map.y;
            yw->_vhclMapStatus.Rect.w = robo_map.w;
            yw->_vhclMapStatus.Rect.h = robo_map.h;

            yw->_vhclMapStatus.Data[0] = robo_map.field_1EC;
            yw->_vhclMapStatus.Data[1] = robo_map.field_1ED;
            yw->_vhclMapStatus.Data[2] = robo_map.field_1EE;
            yw->_vhclMapStatus.Data[3] = robo_map.field_208;
            yw->_vhclMapStatus.Data[4] = robo_map.field_20A;
            yw->_vhclMapStatus.Data[5] = robo_map.field_20C;
            yw->_vhclMapStatus.Data[6] = robo_map.field_20E;

            yw->_vhclFinderStatus.Valid = true;
            yw->_vhclFinderStatus.IsOpen = squadron_manager.IsOpen();
            yw->_vhclFinderStatus.Rect.x = squadron_manager.x;
            yw->_vhclFinderStatus.Rect.y = squadron_manager.y;
            yw->_vhclFinderStatus.Rect.w = squadron_manager.w;
            yw->_vhclFinderStatus.Rect.h = squadron_manager.h;
        }
    }
}

// a shared station: the next station gun nobody else is in (past the last free one, the station)
static NC_STACK_ypabact *NextFreeGun(NC_STACK_ypaworld *yw)
{
    NC_STACK_yparobo *robo = dynamic_cast<NC_STACK_yparobo *>(yw->_userRobo);
    for ( int idx = yw->_playerInHSGun ? bzda.field_8F0 + 1 : 0; robo && idx < bzda.field_8DC; idx++ )
    {
        NC_STACK_ypabact *gun = robo->GetGuns().at( bzda.field_1DC[ idx ] ).gun_obj;
        if ( SharedPlay::TakenByOther(gun) )
            continue;
        bzda.field_8F0 = idx;
        yw->_playerInHSGun = true;
        return gun;
    }
    bzda.field_8F0 = 0;
    yw->_playerInHSGun = false;
    return yw->_userRobo;
}

NC_STACK_ypabact * ypaworld_func64__sub7__sub2__sub5(NC_STACK_ypaworld *yw)
{
    if ( bzda.field_8F0 != -1 && SharedPlay::g_takenCount )
        return NextFreeGun(yw);
    if ( bzda.field_8F0 != -1 )
    {
        if ( yw->_playerInHSGun )
        {
            bzda.field_8F0++;

            if ( bzda.field_8F0 >= bzda.field_8DC )
            {
                bzda.field_8F0 = 0;
                yw->_playerInHSGun = false;
                return yw->_userRobo;
            }

            NC_STACK_yparobo *robo = dynamic_cast<NC_STACK_yparobo *>(yw->_userRobo);

            yw->_playerInHSGun = true;

            return robo->GetGuns().at(  bzda.field_1DC[ bzda.field_8F0 ]  ).gun_obj;
        }
        else
        {
            bzda.field_8F0 = 0;

            NC_STACK_yparobo *robo = dynamic_cast<NC_STACK_yparobo *>(yw->_userRobo);

            yw->_playerInHSGun = true;

            return robo->GetGuns().at( bzda.field_1DC[ bzda.field_8F0 ] ).gun_obj;
        }
    }
    return NULL;
}

NC_STACK_ypabact * ypaworld_func64__sub7__sub2__sub4(NC_STACK_ypaworld *yw)
{
    // (a shared station: a unit another player drives is skipped, as one being made; SharedPlay::TakenByOther is false
    // for every unit outside a shared mission)
    if ( yw->_userUnit->IsParentMyRobo() )
    {
        for ( NC_STACK_ypabact* &unit : yw->_userUnit->_kidList )
        {
            if ( unit->_status != BACT_STATUS_CREATE && unit->_status != BACT_STATUS_DEAD && unit->_status != BACT_STATUS_BEAM &&
                 !SharedPlay::TakenByOther(unit) )
            return unit;
        }
    }
    else
    {
        World::RefBactList *lst = yw->_userUnit->_kidRef.PList();
        if (lst)
        {
            for( World::RefBactList::iterator it = std::next(yw->_userUnit->_kidRef.iter(), 1); it != lst->end(); it++) // Start from current unit in this list
            {
               if ( (*it)->_status != BACT_STATUS_CREATE && (*it)->_status != BACT_STATUS_DEAD && (*it)->_status != BACT_STATUS_BEAM &&
                    !SharedPlay::TakenByOther(*it) )
                    return *it;
            }
        }
    }

    if ( yw->_userUnit->_parent != yw->_userUnit->_host_station && yw->_userUnit->_parent &&
         !SharedPlay::TakenByOther(yw->_userUnit->_parent) )
        return yw->_userUnit->_parent;

    return NULL;
}

int sub_4C885C()
{
    if ( dword_5BAF9C == 3 )
    {
        if ( lstvw2.IsClosed() )
            dword_5BAF9C = 2;
    }
    return dword_5BAF9C;
}

void ypaworld_func64__sub7__sub2__sub8(NC_STACK_ypaworld *yw)
{
    if ( sub_4C885C() != 3 )
    {
        yw->GuiWinOpen( &exit_menu );
        exit_menu.Attach(yw->_guiActive);
        if ( DesktopMenu() )
            DskOpened(yw);
    }
}

void ypaworld_func64__sub7__sub2__sub9(NC_STACK_ypaworld *yw)
{
    if ( sub_4C885C() != 3 )
        yw->GuiWinClose( &exit_menu );
}

void NC_STACK_ypaworld::SituationAnalyzer()
{
    yw_arg159 v38;
    v38.txt = World::GameAnalyzer::Analyze(this);
    v38.unit = 0;
    v38.Priority = 100;
    v38.MsgID = 0;

    ypaworld_func159(&v38);
}

void ypaworld_func64__sub7__sub2__sub0()
{
    bzda.field_8E8 = 0;

    for (int i = 0; i < bzda.field_8E0; i++)
    {
        bzda.field_4DC[i].i = 1;
        bzda.field_4DC[i].d = bzda.field_2DC[i];
    }

    bzda.field_8E8 += bzda.field_8E0;

    if ( !(bzda.field_1D0 & 4) )
    {
        for (int i = 0; i < bzda.field_8E4; i++)
        {
            bzda.field_4DC[i + bzda.field_8E0].i = 2;
            bzda.field_4DC[i + bzda.field_8E0].d = bzda.field_3DC[i];
        }

        bzda.field_8E8 += bzda.field_8E4;
    }

    if ( bzda.field_8E8 )
    {
        if ( bzda.field_8E8 == 1 )
        {
            bzda.field_8F8 = 0;
        }
        else if ( bzda.field_8E8 <= bzda.field_8F8 )
        {
            bzda.field_8F8 = bzda.field_8E8 - 1;
        }
    }
    else
    {
        bzda.field_8F8 = -1;
    }
}

void sb_0x4c66f8__sub0(NC_STACK_ypaworld *yw)
{
    if ( yw->_timeStamp - yw->_msgTimestampHSReturn > 35000 )
    {
        yw_arg159 arg159;
        arg159.unit = yw->_userRobo;
        arg159.Priority = 10;
        arg159.MsgID = 39;

        yw->ypaworld_func159(&arg159);
    }

    yw->_msgTimestampHSReturn = yw->_timeStamp;
}

void sb_0x4c66f8(NC_STACK_ypaworld *yw, NC_STACK_ypabact *bact1, NC_STACK_ypabact *bact2)
{
    // a shared station: the guest asks the host for a drive lease (or hands one back); the host cannot take a vehicle a
    // guest drives (src/shared_play.h; inert outside a shared mission)
    if ( bact1 != bact2 && SharedPlay::ViewSwitch(yw, bact1, bact2) )
        return;

    if ( bact1 != bact2 )
    {
        if ( bact1->_status != BACT_STATUS_CREATE && bact1->_status != BACT_STATUS_DEAD && bact1->_status != BACT_STATUS_BEAM )
        {
            yw->_hud.field_76 = yw->_timeStamp;

            bact2->setBACT_viewer(false);
            bact2->setBACT_inputting(false);

            bact1->setBACT_viewer(true);
            bact1->setBACT_inputting(true);

            yw->GuiWinClose( &gui_lstvw );

            if ( bzda.field_1CC & 1 )
            {
                if ( bzda.field_1D0 == 8 )
                    bzda.field_1D0 = 1;
            }

            if ( bact1 == yw->_userRobo )
            {
                yw->_mouseGrabbed = false;
                sb_0x4c66f8__sub0(yw);
            }
            else
            {
                yw_arg159 arg159;
                arg159.unit = yw->_userUnit;
                arg159.Priority = 33;
                arg159.MsgID = 17;

                yw->ypaworld_func159(&arg159);
            }

            yw->_guiDragDefaultMouse = false;
        }
    }
}



void  ypaworld_func64__sub7__sub2(NC_STACK_ypaworld *yw, TInputState *inpt)
{
    TClickBoxInf *winpt = &inpt->ClickInf;

    NC_STACK_ypabact *bact1 = NULL;
    NC_STACK_ypabact *bact2 = yw->_viewerBact;

    bzda.field_91C = 0;

    int a2a = 1;
    if ( bzda.field_1D4 & 1 )
    {
        switch ( inpt->HotKeyID )
        {
            case 31:
            {
                NC_STACK_ypabact *v9 = yw->GetLastMsgSender();

                if ( v9 )
                    bact1 = v9;
            }
            break;

            case 44:
                bact1 = ypaworld_func64__sub7__sub2__sub6(yw);
                break;

            case 45:
                ypaworld_func64__sub7__sub2__sub7(yw);
                break;

            default:
                if ( inpt->HotKeyID >= 0 )
                    a2a = ypaworld_func64__sub7__sub2__sub3(yw, inpt);

                break;
        }

        if ( yw->_userUnit->_status == BACT_STATUS_DEAD )
        {
            if ( yw->_fireBtnDownHappen )
            {
                bact1 = yw->GetNextSquad();
                inpt->Buttons.UnSet(0);
            }
        }

        if ( gui_lstvw.IsOpen() )
        {
            if ( yw->_kbdLastKeyHit == Input::KC_ESCAPE || yw->_kbdLastKeyHit == Input::KC_RETURN )
            {
                yw->GuiWinClose(&gui_lstvw);

                inpt->KbdLastDown = Input::KC_NONE;
                inpt->HotKeyID = -1;
                inpt->KbdLastHit = Input::KC_NONE;
            }
        }

        if ( yw->_userUnit == yw->_userRobo )
        {
            if ( robo_map.field_1E8 & 8 )
                robo_map.field_1E8 &= 0xFFFFFFF7;
        }
        else if ( !(robo_map.field_1E8 & 8) )
        {
            robo_map.field_1E8 |= 8;
        }

        ypaworld_func64__sub7__sub2__sub2(yw);

        if ( winpt->selected_btn == &bzda )
        {
            if ( winpt->selected_btnID != -1 )
            {
                if ( yw->_GameShell )
                {
                    if ( winpt->flag & TClickBoxInf::FLAG_BTN_DOWN )
                        SFXEngine::SFXe.startSound(&yw->_GameShell->samples1_info, 3);
                }
            }

            switch ( winpt->selected_btnID )
            {
            case 0:
                if ( !(winpt->flag & TClickBoxInf::FLAG_BTN_DOWN) )
                {
                    if ( winpt->flag & TClickBoxInf::FLAG_RM_DOWN )
                    {
                        if ( bzda.field_1D0 & 0x16 )
                        {
                            bzda.field_1D0 = bzda.field_1CC & 1;
                            yw->SetShowingTooltipWithHotkey(Locale::TIP_GUI_NEWSQUAD, 2);
                        }
                        else
                        {

                            if ( !(bzda.field_1D0 & 4) || gui_lstvw.IsClosed() )
                            {
                                yw->GuiWinOpen( &gui_lstvw );
                                gui_lstvw.listFlags |= (GuiList::GLIST_FLAG_IN_SELECT | GuiList::GLIST_FLAG_NO_SCROLL);
                            }
                            else
                            {
                                yw->GuiWinClose( &gui_lstvw );
                            }

                            a2a = 0;
                            bzda.field_1D0 = 4;
                        }
                    }
                    else
                        yw->SetShowingTooltipWithHotkey(Locale::TIP_GUI_NEWSQUAD, 2);

                }
                else if ( bzda.field_1D0 & 0x16 )
                {
                    bzda.field_1D0 = bzda.field_1CC & 1;

                    yw->SetShowingTooltipWithHotkey(Locale::TIP_GUI_NEWSQUAD, 2);
                }
                else
                {
                    if ( !(bzda.field_1D0 & 2) || gui_lstvw.IsClosed() )
                    {
                        yw->GuiWinOpen( &gui_lstvw );
                        gui_lstvw.listFlags |= (GuiList::GLIST_FLAG_IN_SELECT | GuiList::GLIST_FLAG_NO_SCROLL);
                    }
                    else
                    {
                        yw->GuiWinClose( &gui_lstvw );
                    }

                    if ( bzda.field_8E0 <= bzda.field_8F8 )
                        bzda.field_1D0 = 16;
                    else
                        bzda.field_1D0 = 2;

                    a2a = 0;
                    yw->SetShowingTooltipWithHotkey(Locale::TIP_GUI_NEWSQUAD, 2);
                }
                break;

            case 1: // Jump into vehicle
                if ( winpt->flag & TClickBoxInf::FLAG_BTN_DOWN )
                {
                    if ( bzda.field_1D0 & 8 )
                        bzda.field_1D0 = bzda.field_1CC & 1;
                    else
                        bzda.field_1D0 = 8;
                }

                yw->SetShowingTooltipWithHotkey(Locale::TIP_GUI_TAKECONTROL, 4);
                break;

            case 2: //MAP
            case 3: //SQUAD
                if ( winpt->flag & TClickBoxInf::FLAG_BTN_DOWN )
                {
                    if ( winpt->selected_btnID == 2 )
                    {
                        if (robo_map.IsClosed())
                        {
                            yw->GuiWinOpen(&robo_map);
                            yw->GuiWinToFront(&robo_map);
                        }
                        else
                            yw->GuiWinClose(&robo_map);
                    }
                    else if ( winpt->selected_btnID == 3 )
                    {
                        if (squadron_manager.IsClosed())
                        {
                            yw->GuiWinOpen(&squadron_manager);
                            yw->GuiWinToFront(&squadron_manager);
                        }
                        else
                            yw->GuiWinClose(&squadron_manager);
                    }
                }

                if ( winpt->selected_btnID == 2 )
                    yw->SetShowingTooltipWithHotkey(Locale::TIP_GUI_MAPWND, 8);
                else if ( winpt->selected_btnID == 3 )
                    yw->SetShowingTooltipWithHotkey(Locale::TIP_GUI_FINDERWND, 9);

                break;

            case 4: //Back to host station
                if ( winpt->flag & (TClickBoxInf::FLAG_BTN_DOWN | TClickBoxInf::FLAG_BTN_HOLD) )
                    bzda.field_91C |= 0x10;

                if ( winpt->flag & TClickBoxInf::FLAG_BTN_UP )
                {
                    bact1 = yw->_userRobo;

                    if ( yw->_playerInHSGun )
                        bzda.field_1D0 = 1;
                }

                yw->SetShowingTooltipWithHotkey(Locale::TIP_GUI_GOTOHS, 21);
                break;

            case 5:
                if ( winpt->flag & (TClickBoxInf::FLAG_BTN_DOWN | TClickBoxInf::FLAG_BTN_HOLD) )
                    bzda.field_91C |= 0x20;

                if ( winpt->flag & TClickBoxInf::FLAG_BTN_UP )
                    bact1 = yw->_userUnit->_parent;

                yw->SetShowingTooltipWithHotkey(Locale::TIP_GUI_GOTOCMDR, 23);
                break;

            case 6: // Cycle through units in squad
                if ( winpt->flag & (TClickBoxInf::FLAG_BTN_DOWN | TClickBoxInf::FLAG_BTN_HOLD) )
                    bzda.field_91C |= 0x40;

                if ( yw->_userRobo == yw->_userUnit || yw->_playerInHSGun )
                {
                    if ( winpt->flag & TClickBoxInf::FLAG_BTN_UP )
                        bact1 = ypaworld_func64__sub7__sub2__sub5(yw);

                    yw->SetShowingTooltipWithHotkey(Locale::TIP_GUI_GOINTOGUNS, 22);
                }
                else
                {
                    if ( winpt->flag & TClickBoxInf::FLAG_BTN_UP )
                        bact1 = ypaworld_func64__sub7__sub2__sub4(yw);

                    yw->SetShowingTooltipWithHotkey(Locale::TIP_GUI_NEXTUNIT, 22);
                }
                break;

            case 7: //Cycle through squad leader
                if ( winpt->flag & (TClickBoxInf::FLAG_BTN_DOWN | TClickBoxInf::FLAG_BTN_HOLD) )
                    bzda.field_91C |= 0x80;

                if ( winpt->flag & TClickBoxInf::FLAG_BTN_UP )
                    bact1 = yw->GetNextSquad();

                yw->SetShowingTooltipWithHotkey(Locale::TIP_GUI_NEXTCMDR, 20);
                break;

            case 8:
                if ( winpt->flag & (TClickBoxInf::FLAG_BTN_DOWN | TClickBoxInf::FLAG_BTN_HOLD) )
                    bzda.field_91C |= 0x100;

                if ( winpt->flag & TClickBoxInf::FLAG_BTN_UP )
                    yw->SituationAnalyzer();

                yw->SetShowingTooltipWithHotkey(Locale::TIP_ANALYZER, 46);
                break;

            case 9:
                if ( winpt->flag & (TClickBoxInf::FLAG_BTN_DOWN | TClickBoxInf::FLAG_BTN_HOLD) )
                    bzda.field_91C |= 0x200;

                if ( winpt->flag & TClickBoxInf::FLAG_BTN_UP )
                {
                    yw->sub_449DE8(Locale::Text::Help(Locale::HELP_GAMEPLAY));
                }

                yw->SetShowingTooltipWithHotkey(Locale::TIP_ONLINEHELP, 43);
                break;

            case 10:
                if ( winpt->flag & (TClickBoxInf::FLAG_BTN_DOWN | TClickBoxInf::FLAG_BTN_HOLD) )
                    bzda.field_91C |= 0x400;

                if ( winpt->flag & TClickBoxInf::FLAG_BTN_UP )
                {
                    if ( exit_menu.IsClosed() )
                        ypaworld_func64__sub7__sub2__sub8(yw);
                    else if ( !DskEscBack(yw) )   // the Settings page: back to the menu, not to the mission
                        ypaworld_func64__sub7__sub2__sub9(yw);
                }

                yw->SetShowingTooltipWithHotkey(Locale::TIP_GUI_PAUSECANCEL, 24);
                break;

            default:
                break;
            }
        }

        if ( bzda.field_1D0 & 0x29 )
            yw->GuiWinClose(&gui_lstvw);

        if ( a2a )
        {
            gui_lstvw.InputHandle(yw, inpt);
            if ( gui_lstvw.IsOpen() )
            {
                if ( bzda.field_1D0 == 2 || bzda.field_1D0 == 4 || bzda.field_1D0 == 16)
                {
                    bzda.field_8F8 = gui_lstvw.selectedEntry;

                    if ( gui_lstvw.selectedEntry >= bzda.field_8E0 )
                    {
                        bzda.field_8F4 = gui_lstvw.selectedEntry - bzda.field_8E0;
                        bzda.field_8EC = -1;
                        bzda.field_1D0 = 16;
                    }
                    else
                    {
                        bzda.field_8F4 = -1;
                        bzda.field_8EC = gui_lstvw.selectedEntry;

                        if ( !(bzda.field_1D0 & 4) )
                            bzda.field_1D0 = 2;
                    }
                }
            }
        }
    }

    if ( bact1 )
    {
        if ( bact1 != bact2 )
            sb_0x4c66f8(yw, bact1, bact2);
    }

    ypaworld_func64__sub7__sub2__sub0();
    ypaworld_func64__sub7__sub2__sub1(yw);
}







void sub_4E1D6C(NC_STACK_ypaworld *yw, CmdStream *cur, int x, int y, uint8_t icon, uint8_t icon2, uint8_t icon3, float a6, float a7, const std::string &a8)
{
    int v26 = (a6 * up_panel.field_1E4);
    int v25 = (a7 * up_panel.field_1E4);

    if ( !v26 && a6 > 0.0 )
        v26 = 1;

    if ( !v25 && a7 > 0.0 )
        v25 = 1;

    FontUA::select_tileset(cur, 30);
    FontUA::set_center_xpos(cur, x);
    FontUA::set_center_ypos(cur, y);

    FontUA::store_u8(cur, icon);

    FontUA::store_u8(cur, 84);

    if ( v26 > 0 || v25 > 0 )
    {
        int v13 = up_panel.field_1E0 + up_panel.field_1DC + x;

        FontUA::set_center_xpos(cur, v13);

        if ( v26 > 0 )
        {
            if ( v26 > 1 )
                FontUA::op11(cur, v26);

            FontUA::store_u8(cur, icon2);
        }

        if ( v25 > v26 )
        {
            if ( v25 > 1 )
                FontUA::op11(cur, v25);

            FontUA::store_u8(cur, icon3);
        }
    }

    if ( !a8.empty() )
    {
        // TV mode: the numbers in white in the interface's text font (the one the tooltips use, about
        // twice as tall as the energy bar's own 5 px figures), at the same place and centred in the 15 px
        // panel (the energy icons' line height), so they can be read across the room. Without that font
        // (none loaded): the game's 10 px on-screen figures. TV mode off: the 1998 font, as always.
        if ( GFX::Engine.TvMode() && GFX::Engine.TextWidth("0") >= 0 )
        {
            FontUA::select_tileset(cur, 30);
            FontUA::set_center_xpos(cur, x + up_panel.field_1DC + 4);
            FontUA::set_ypos(cur, 0);
            FontUA::set_txtColor(cur, 255, 255, 255);
            FontUA::copy_position(cur);
            FontUA::add_txt(cur, up_panel.field_1E4, 1, a8);
            return;
        }
        FontUA::select_tileset(cur, GFX::Engine.TvMode() ? 15 : 31);

        FontUA::set_center_xpos(cur, x + up_panel.field_1DC + 4);
        FontUA::set_ypos(cur, 0);

        cur->insert(cur->end(), a8.begin(), a8.end());

        //pcur += a8.size();
    }
}

void ypaworld_func64__sub7__sub7__sub0__sub0(NC_STACK_ypaworld *yw, CmdStream *cur, int x, int y, int a3, int a4, int a5, int a6, float a7)
{
    int icon = 83;

    if ( a3 == -1 )
        icon = 82;
    else if ( a3 == 0 )
        icon = 83;
    else if ( a3 == 1 )
        icon = 81;

    int v11 = 0;
    switch ( yw->_userRobo->_pSector->owner )
    {
    case 1:
        v11 = 49;
        break;

    case 2:
        v11 = 50;
        break;

    case 3:
        v11 = 51;
        break;

    case 4:
        v11 = 52;
        break;

    case 5:
        v11 = 53;
        break;

    case 6:
        v11 = 54;
        break;

    case 7:
        v11 = 55;
        break;

    default:
        v11 = 0;
        break;
    }

    float a6a, a7a;

    if ( a4 <= 0 )
    {
        a7a = 0.0;
        a6a = 0.0;
    }
    else
    {
        a7a = a4 / 255.0;
        a6a = a7 * a7a;
    }

    std::string a1a;

    if ( a3 >= 0 )
    {
        if ( a5 )
        {
            a1a = fmt::sprintf("+%d   (%d%%)", a5, (int)(a7 * 100.0) );
        }
        else
        {
            a1a = fmt::sprintf("%d", 0);
        }
    }
    else
    {
        a1a = fmt::sprintf("%d", -a5);
    }

    sub_4E1D6C(yw, cur, x, y, icon, v11, 57, a6a, a7a, a1a);
}

void ypaworld_func64__sub7__sub7__sub0__sub1(NC_STACK_ypaworld *yw, CmdStream *cur, int x, int y, char a4, int a5, int a6, int a7)
{
    int v16 = 67;
    if ( a4 & 1 )
    {
        if ( a5 == -1 )
        {
            v16 = 66;
        }
        else if ( a5 == 0 )
        {
            v16 = 67;
        }
        else if ( a5 == 1 )
        {
            v16 = 65;
        }
    }
    else
    {
        v16 = 68;
    }

    float a6a = (float)a6 / (float)a7;
    std::string a1a = fmt::sprintf("%d", a6 / 100);

    int v10;

    if ( a7 / 5 <= a6 )
    {
        v10 = 56;
    }
    else
    {
        v10 = 54;

        if ( yw->_timeStamp / 300 & 1 )
            a1a = "";
    }

    // a shared station just hit: the warning bar for a moment, on every machine (src/coop_tactical.h)
    if ( CoopTactical::g_flashUntil && CoopTactical::StationFlash() )
        v10 = 54;

    sub_4E1D6C(yw, cur, x, y, v16, v10, 0, a6a, 0.0, a1a);
}


void ypaworld_func64__sub7__sub7__sub0__sub2(NC_STACK_ypaworld *yw, CmdStream *cur, int a3, int a2, char a4, int a5, int a6, int a7)
{
    int v18 = 71;
    if ( a4 & 4 )
    {
        if ( a5 == -1 )
            v18 = 70;
        else if ( a5 == 0 )
            v18 = 71;
        else if ( a5 == 1 )
            v18 = 69;
    }
    else
    {
        v18 = 72;
    }

    float v15 = (float)a7;
    int v9 = 57;
    float a7a = 0.0;
    float a6a = (float)a6 / v15;

    if ( bzda.field_1D0 & 0x16 )
    {
        if ( bzda.field_8F8 != -1 )
            a7a = yw->_updateMessage.energy / v15;
    }

    if ( a7a <= a6a )
    {
        float v10 = a6a;
        a6a -= a7a;
        a7a = v10;
    }
    else
    {
        a7a = a6a;
        v9 = 54;
        a6a = 0.0;
    }

    sub_4E1D6C(yw, cur, a3, a2, v18, 56, v9, a6a, a7a,  fmt::sprintf("%d", a6 / 100) );
}

void ypaworld_func64__sub7__sub7__sub0__sub3(NC_STACK_ypaworld *yw, CmdStream *cur, int x, int y, char a4, int a5, int a6, int a7)
{
    int v18 = 79;
    if ( a4 & 8 )
    {
        if ( a5 == -1 )
            v18 = 78;
        else if ( a5 == 0 )
            v18 = 79;
        else if ( a5 == 1 )
            v18 = 77;
    }
    else
    {
        v18 = 80;
    }

    float v15 = (float)a7;
    int v9 = 57;
    float a7a = 0.0;
    float a6a = (float)a6 / v15;

    if ( bzda.field_1D0 & 0x20 )
        a7a = yw->_updateMessage.energy / v15;

    if ( a7a <= a6a )
    {
        float v10 = a6a;
        a6a -= a7a;
        a7a = v10;
    }
    else
    {
        a7a = a6a;
        v9 = 54;
        a6a = 0.0;
    }

    sub_4E1D6C(yw, cur, x, y, v18, 56, v9, a6a, a7a,  fmt::sprintf("%d", a6 / 100) );
}

void ypaworld_func64__sub7__sub7__sub0(NC_STACK_ypaworld *yw)
{
    up_panel.cmdCommands.clear();

    if ( yw->_userRobo->_status != BACT_STATUS_DEAD )
    {
        int v3 = up_panel.x - yw->_screenSize.x / 2;
        int y = up_panel.y - yw->_screenSize.y / 2;
        int v41 = up_panel.field_1D8 + up_panel.field_1D0;

        NC_STACK_yparobo *robo = dynamic_cast<NC_STACK_yparobo *>(yw->_userRobo);

        int a4 = robo->getROBO_fillMode();
        int v29 = robo->getROBO_battVehicle();
        int v28 = robo->getROBO_battBeam();
        int v27 = robo->getROBO_loadFlags();
        int v26 = robo->getROBO_lossFlags();

        int v36 = yw->_userRobo->_energy_max;
        int mainEnergy = yw->_userRobo->_energy;
        int reloadPS = robo->getROBO_absReload();
        // a shared station's guest: the host's last numbered state while it is fresh, and the fill banks its click
        // toggles (src/coop_tactical.h); nothing is written into the station itself
        if ( CoopTactical::g_on )
        {
            a4 = CoopTactical::PanelFill(a4);
            CoopTactical::GaugeView gv;
            if ( CoopTactical::GuestGauges(&gv) )
            {
                v29 = gv.vehiclePool;
                v28 = gv.beamPool;
                v27 = gv.loadFlags;
                v26 = gv.lossFlags;
                v36 = gv.maxEnergy;
                mainEnergy = gv.energy;
                reloadPS = gv.reloadPS;
            }
        }

        yw_arg176 arg176;
        arg176.owner = yw->_userRobo->_pSector->owner;

        yw->ypaworld_func176(&arg176);

        int v32 = yw->_userRobo->_pSector->energy_power;
        int v33 = yw->_userRobo->_pSector->energy_power * arg176.field_4;

        int idx = reloadPS;

        int v11 = 10 * idx / 100;
        int v38 = 10 * ( idx * arg176.field_4 ) / 100;

        int v13, v34, v37, v35;

        if ( yw->_userRobo->_owner == yw->_userRobo->_pSector->owner )
            v13 = v33 != 0;
        else if ( v33 && !Relations::Allied(yw->_userRobo->_owner, yw->_userRobo->_pSector->owner) ) // no drain on an ally's sector
            v13 = -1;
        else
            v13 = 0;

        if ( v27 & 1 )
            v34 = 1;
        else if ( v26 & 1 )
            v34 = -1;
        else
            v34 = 0;

        if ( v27 & 4 )
            v37 = 1;
        else if ( v26 & 4 )
            v37 = -1;
        else
            v37 = 0;

        if ( v27 & 8 )
            v35 = 1;
        else if ( v26 & 8 )
            v35 = -1;
        else
            v35 = 0;

        Input::Engine.RemClickBox(&up_panel);
        Input::Engine.AddClickBoxFront(&up_panel);

        int x = (up_panel.field_1D4 & 0xFFFF) + v3;

        ypaworld_func64__sub7__sub7__sub0__sub0(yw, &up_panel.cmdCommands, x, y, v13, v32, v38, v11, arg176.field_4);

        int v18 = v41 + x;
        ypaworld_func64__sub7__sub7__sub0__sub1(yw, &up_panel.cmdCommands, v18, y, a4, v34, mainEnergy, v36);

        int v20 = v41 + v18;
        ypaworld_func64__sub7__sub7__sub0__sub2(yw, &up_panel.cmdCommands, v20, y, a4, v37, v29, v36);
        ypaworld_func64__sub7__sub7__sub0__sub3(yw, &up_panel.cmdCommands, v41 + v20, y, a4, v35, v28, v36);
    }

    FontUA::set_end(&up_panel.cmdCommands);
}

void ypaworld_func64__sub7__sub7(NC_STACK_ypaworld *yw, TInputState *inpt)
{
    TClickBoxInf *winpt = &inpt->ClickInf;

    if ( winpt->selected_btn == &up_panel )
    {
        if ( yw->_GameShell )
        {
            if ( winpt->selected_btnID != -1 )
            {
                if ( winpt->flag & TClickBoxInf::FLAG_BTN_DOWN )
                    SFXEngine::SFXe.startSound(&yw->_GameShell->samples1_info, 3);
            }
        }

        if ( winpt->flag & TClickBoxInf::FLAG_BTN_UP )
        {
            NC_STACK_yparobo *robo = dynamic_cast<NC_STACK_yparobo *>(yw->_userRobo);

            int a4 = robo->getROBO_fillMode();
            if ( CoopTactical::g_on )
                a4 = CoopTactical::PanelFill(a4);   // a shared guest: the banks its panel shows (src/coop_tactical.h)

            if ( winpt->selected_btnID == 1 )
                a4 ^= 1;
            else if ( winpt->selected_btnID == 2 )
                a4 ^= 4;
            else if ( winpt->selected_btnID == 3 )
                a4 ^= 8;

            // a shared station's guest: the changed bank goes to the host as an order (the panel here shows it at once)
            {
                const int bank = winpt->selected_btnID == 1 ? 1 : winpt->selected_btnID == 2 ? 4 : winpt->selected_btnID == 3 ? 8 : 0;
                if ( bank )
                {
                    RemoteOrders::GuestFill(yw, bank, (a4 & bank) != 0);
                    if ( CoopTactical::g_on )
                        CoopTactical::NoteLocalFill(bank, (a4 & bank) != 0);
                }
            }

            robo->setROBO_fillMode(a4);
        }

        switch ( winpt->selected_btnID )
        {
        case 0:
            yw->SetShowingTooltip(Locale::TIP_ENERGY_RELOAD);
            break;

        case 1:
            yw->SetShowingTooltip(Locale::TIP_ENERGY_MAIN);
            break;

        case 2:
            yw->SetShowingTooltip(Locale::TIP_ENERGY_CREATION);
            break;

        case 3:
            if ( StationFlightGame::Flies() )   // the station flies for free: the bank is only a reserve
                yw->SetShowingTooltipText(Locale::Text::Advanced(Locale::ADV_STN_RESERVE));
            else
                yw->SetShowingTooltip(Locale::TIP_ENERGY_TELEPORT);
            break;

        default:
            break;
        }
    }

    ypaworld_func64__sub7__sub7__sub0(yw);
}


char sub_4C7134(NC_STACK_ypaworld *yw, NC_STACK_ypabact *bact)
{
    uint8_t icon = yw->_vhclProtos[ bact->_vehicleID ].type_icon;

    if ( !icon )
        icon = 65;

    return icon;
}

void sub_4C7950(NC_STACK_ypaworld *yw, CmdStream *cur, int a4, int a3)
{
    if ( a4 > 0 && a3 > 0 )
    {
        if ( a4 + squadron_manager.field_2CC < yw->_screenSize.x )
        {
            if ( a3 + yw->_fontH < yw->_screenSize.y )
            {
                FontUA::select_tileset(cur, 28);

                FontUA::set_center_xpos(cur, a4 - (yw->_screenSize.x / 2));
                FontUA::set_center_ypos(cur, a3 - (yw->_screenSize.y / 2));

                FontUA::store_u8(cur, sub_4C7134(yw, squadron_manager.field_2BC));
            }
        }
    }
}

void ypaworld_func64__sub7__sub3__sub0__sub2(NC_STACK_ypaworld *yw, CmdStream *cur)
{
    FontUA::select_tileset(cur, 0);

    FontUA::store_u8(cur, 123);

    FontUA::op17(cur, squadron_manager.entryWidth - yw->_fontBorderW);

    FontUA::store_u8(cur, 32);
    FontUA::store_u8(cur, 125);

    FontUA::next_line(cur);
}


void sub_4514F0(TileMap *tyle, CmdStream *cur, const std::string &st, int a3, char a5)
{
    int wdth = 0;
    int char_num = 0;
    int neg_wdth = 0;

    for (size_t i = 0; i < st.size() && neg_wdth == 0; i++ )
    {
        uint8_t chr = (uint8_t)st[i];

        wdth += tyle->map[chr].w;

        if ( wdth <= a3 )
            char_num++;
        else
            neg_wdth = tyle->map[chr].w - (wdth - a3);
    }

    for (int i = 0; i < char_num; i++)
        cur->push_back( st[i] );


    if ( neg_wdth <= 0 )
    {
        if ( wdth < a3 )
        {
            int v13 = a3 - wdth;

            while( v13 > 0 )
            {
                if ( v13 <= 255 )
                    FontUA::op10(cur, v13);
                else
                    FontUA::op10(cur, 255);

                v13 -= 255;

                FontUA::store_u8(cur, a5);
            }
        }
    }
    else
    {
        FontUA::set_xwidth(cur, neg_wdth);

        FontUA::store_u8(cur, st[char_num]);
    }
}

void ypaworld_func64__sub7__sub3__sub0__sub1(NC_STACK_ypaworld *yw, NC_STACK_ypabact *bact, CmdStream *cur)
{
    char v13[80];
    if ( bact == yw->_userUnit && yw->_timeStamp / 300 & 1 )
    {
        v13[0] = 33;
    }
    else if ( info_log.field_255C == bact->_gid && yw->_timeStamp - info_log.msgs[info_log.field_24C].field_4 < 10000 && yw->_timeStamp / 300 & 1 )
    {
        v13[0] = 34;
    }
    else
    {
        v13[0] = sub_4C7134(yw, bact);
    }
    v13[1] = 0;

    int v4;

    if ( bzda.field_1D0 & 0x20 )
        v4 = 9;
    else
        v4 = 0;

    FontUA::select_tileset(cur, 0);
    FontUA::store_u8(cur, 123);

    FontUA::select_tileset(cur, v4);
    FontUA::op17(cur, squadron_manager.entryWidth - yw->_fontBorderW);
    FontUA::store_u8(cur, 32);

    FontUA::select_tileset(cur, 0);
    FontUA::store_u8(cur, 125);
    FontUA::add_xpos(cur, -(squadron_manager.entryWidth - 2 * yw->_fontBorderW + 1));

    FontUA::select_tileset(cur, 28);

    sub_4514F0(yw->_guiTiles[28], cur, v13, squadron_manager.entryWidth - 2 * yw->_fontBorderW, 64);
    if ( CoopTactical::g_shown )
        CoopTactical::StationRowMarks(yw, cur);   // a shared station: the other players in it and its guns

    FontUA::next_line(cur);
}

char ypaworld_func64__sub7__sub3__sub0__sub0__sub0(NC_STACK_ypabact *bact)
{
    if ( bact->_status == BACT_STATUS_NORMAL )
    {
        if ( bact->_status_flg & BACT_STFLAG_ESCAPE )
        {
            return 102;
        }
        else if ( CoopTargets::g_guest )
        {
            // a shared guest: fighting / moving as the host has the unit (src/coop_targets.h)
            const int a = CoopTargets::Activity(bact);
            if ( a )
                return a == 2 ? 99 : 98;
        }
        else if ( bact->_secndTtype )
        {
            return 99;
        }
        else if ( bact->_primTtype )
        {
            return 98;
        }
    }
    else if ( bact->_status == BACT_STATUS_IDLE )
    {
        if ( bact->_status_flg & BACT_STFLAG_ESCAPE )
            return 102;
    }

    return 97;
}

void ypaworld_func64__sub7__sub3__sub0__sub0(NC_STACK_ypaworld *yw, NC_STACK_ypabact *bact, CmdStream *cur)
{
    std::string pv;
    
    int v46 = 0;
    NC_STACK_ypabact *v44 = NULL;

    if ( yw->_guiActFlags & 0x20 )
        v44 = yw->_bactOnMouse;

    pv += ypaworld_func64__sub7__sub3__sub0__sub0__sub0(bact);
    pv += '@'; //64

    int ttt = (yw->_timeStamp / 300) & 1;

    if ( bact == yw->_userUnit && ttt )
        pv += '!'; //33
    else if ( yw->_lastMsgSender == bact && ttt )
        pv += '"'; //34
    else
        pv += sub_4C7134(yw, bact);

    pv += '@'; //64

    if ( bact == v44 )
        v46 = squadron_manager.field_2D0;

    int v41 = squadron_manager.field_2D4;

    for ( NC_STACK_ypabact* &kid : bact->_kidList )
    {
        if ( kid->_status != BACT_STATUS_DEAD && kid->_status != BACT_STATUS_CREATE && kid->_status != BACT_STATUS_BEAM )
        {
            if ( kid == yw->_userUnit && ttt )
                pv += '!'; //33
            else if ( kid == yw->_lastMsgSender && ttt )
                pv += '"'; //34
            else
                pv += sub_4C7134(yw, kid); 

            if ( kid == v44 )
                v46 = v41;

            v41 += squadron_manager.field_2CC;

            if ( pv.size() >= 60 )
                break;
        }
    }

    int v22;
    if ( !yw->ActiveCmdr() || bact != yw->ActiveCmdr() || bzda.field_1D0 & 0x20 )
        v22 = 0;
    else
        v22 = 9;

    FontUA::select_tileset(cur, 0);
    FontUA::store_u8(cur, 123);

    FontUA::select_tileset(cur, v22);
    FontUA::op17(cur, squadron_manager.entryWidth - yw->_fontBorderW);
    FontUA::store_u8(cur, 32);

    FontUA::select_tileset(cur, 0);
    FontUA::store_u8(cur, 125);

    FontUA::add_xpos(cur, -(squadron_manager.entryWidth - 2 * yw->_fontBorderW + 1));

    FontUA::select_tileset(cur, 28);

    sub_4514F0(yw->_guiTiles[28], cur, pv, squadron_manager.entryWidth - 2 * yw->_fontBorderW, 64);
    if ( CoopTactical::g_shown )
        CoopTactical::SquadRowMarks(yw, bact, cur);   // a shared station: units another player drives (src/coop_tactical.h)
    if ( v46 )
    {
        if ( squadron_manager.entryWidth - squadron_manager.field_2CC - yw->_fontBorderW > v46 )
        {
            FontUA::add_xpos(cur, -(squadron_manager.entryWidth - 2 * yw->_fontBorderW));
            FontUA::add_xpos(cur, v46);

            float v40 = (float)v44->_energy / (float)v44->_energy_max;

            if ( v40 > 0.25 )
            {
                if ( v40 > 0.5 )
                {
                    if ( v40 > 0.75 )
                        FontUA::store_u8(cur, 131);
                    else
                        FontUA::store_u8(cur, 130);
                }
                else
                {
                    FontUA::store_u8(cur, 129);
                }
            }
            else
            {
                FontUA::store_u8(cur, 128);
            }
        }
    }

    FontUA::next_line(cur);
}

void ypaworld_func64__sub7__sub3__sub0__sub3(NC_STACK_ypaworld *yw, CmdStream *cur)
{
    int v23 = squadron_manager.entryWidth - yw->_fontBorderW;

    if ( !yw->ActiveCmdr() || bzda.field_1D0 & 0x20 )
    {
        FontUA::select_tileset(cur, 0);
        FontUA::store_u8(cur, '{');
    }
    else
    {
        int v5 = yw->ActiveCmdr()->_aggr;
        FontUA::select_tileset(cur, 0);
        FontUA::store_u8(cur, '{');
        FontUA::store_u8(cur, ' ');

        FontUA::select_tileset(cur, 25);
        FontUA::store_u8(cur, 49);

        if (v5 < 25)
            FontUA::select_tileset(cur, 24);

        FontUA::store_u8(cur, 50);

        if (v5 >= 25 && v5 < 50)
            FontUA::select_tileset(cur, 24);

        FontUA::store_u8(cur, 51);

        if (v5 >= 50 && v5 < 75)
            FontUA::select_tileset(cur, 24);

        FontUA::store_u8(cur, 52);

        if (v5 >= 75 && v5 < 100)
            FontUA::select_tileset(cur, 24);

        FontUA::store_u8(cur, 53);

        FontUA::select_tileset(cur, 0);

        FontUA::set_txtColor(cur, yw->_iniColors[60].r, yw->_iniColors[60].g, yw->_iniColors[60].b);

        FontUA::FormateClippedText(yw->_guiTiles[0], cur, fmt::sprintf(" %d", yw->_activeCmdrKidsCount + 1) , 4 * yw->_guiTiles[0]->map[65].w, 32);

        FontUA::store_u8(cur, ' ');

        FontUA::select_tileset(cur, 0);
    }

    FontUA::op17(cur, v23);
    FontUA::store_u8(cur, ' ');
    FontUA::store_u8(cur, '}');

    FontUA::next_line(cur);

    FontUA::reset_tileset(cur, 28);

    FontUA::set_yoff(cur, yw->_guiTiles[28]->h - yw->_fontBorderH);

    FontUA::store_u8(cur, 38);

    FontUA::op17(cur, squadron_manager.entryWidth - yw->_fontBorderW);

    FontUA::store_u8(cur, 47);
    FontUA::store_u8(cur, 61);
}



void ypaworld_func64__sub7__sub3__sub0(NC_STACK_ypaworld *yw, TInputState *inpt)
{
    TClickBoxInf *winpt = &inpt->ClickInf;
    
    squadron_manager.itemBlock.clear();

    squadron_manager.ItemsPreLayout(yw, &squadron_manager.itemBlock, 0, "{ }");

    FontUA::select_tileset(&squadron_manager.itemBlock, 28);

    for (int i = 0; i < squadron_manager.shownEntries; i++)
    {
        NC_STACK_ypabact *v8 = squadron_manager.squads[i];

        if ( v8 )
        {
            if ( v8 == yw->_userRobo )
            {
                ypaworld_func64__sub7__sub3__sub0__sub1(yw, v8, &squadron_manager.itemBlock);
            }
            else
            {
                if ( v8->IsParentMyRobo() )
                    ypaworld_func64__sub7__sub3__sub0__sub0(yw, v8, &squadron_manager.itemBlock);
                else
                    ypaworld_func64__sub7__sub3__sub0__sub2(yw, &squadron_manager.itemBlock);
            }
        }
        else
        {
            ypaworld_func64__sub7__sub3__sub0__sub2(yw, &squadron_manager.itemBlock);
        }
    }

    ypaworld_func64__sub7__sub3__sub0__sub3(yw, &squadron_manager.itemBlock);

    if ( squadron_manager.field_2A8 & 1 )
    {
        if ( squadron_manager.field_2C8 != winpt->move.ScreenPos.x || squadron_manager.field_2CA != winpt->move.ScreenPos.y )
        {
            sub_4C7950(yw, &squadron_manager.itemBlock, squadron_manager.field_2C4, squadron_manager.field_2C6);

            if ( squadron_manager.field_2A8 & 2 )
                sub_4C7950(yw, &squadron_manager.itemBlock, squadron_manager.field_2C4 + squadron_manager.field_2CC / 4, squadron_manager.field_2C6 + (yw->_fontH / 4) );
        }
    }

    FontUA::set_end(&squadron_manager.itemBlock);
}

void sub_4C707C(NC_STACK_ypaworld *yw)
{
    squadron_manager.squads.fill(NULL);

    if ( (size_t)(squadron_manager.firstShownEntries + squadron_manager.shownEntries) >= yw->_cmdrsRemap.size() + 1 )
    {
        squadron_manager.firstShownEntries = yw->_cmdrsRemap.size() + 1 - squadron_manager.shownEntries;

        if ( squadron_manager.firstShownEntries < 0 )
            squadron_manager.firstShownEntries = 0;
    }

    int v5 = squadron_manager.firstShownEntries;
    for (int i = 0; i < (int)yw->_cmdrsRemap.size() + 1; i++ )
    {
        NC_STACK_ypabact *v6;

        if ( i )
            v6 = yw->_cmdrsRemap.at(i - 1);
        else
            v6 = yw->_userRobo;

        if ( i >= v5 && i - v5 < squadron_manager.shownEntries )
            squadron_manager.squads[i - v5] = v6;
    }

    squadron_manager.numEntries = yw->_cmdrsRemap.size() + 1;
}


bool NC_STACK_ypaworld::ypaworld_func64__sub7__sub3__sub2()
{
    // the squad list is rebuilt every frame and its rows shift when a squad is lost: the dragged unit is found again
    // by its squad's command id and its own id; the drag ends when it is gone (squad_index.h)
    NC_STACK_ypabact *u = SquadIndex::ResolveDrag(_cmdrsRemap, squadron_manager.dragSquadCmd, squadron_manager.dragGid,
        [](const NC_STACK_ypabact *b) {
            return b->_status != BACT_STATUS_DEAD && b->_status != BACT_STATUS_CREATE && b->_status != BACT_STATUS_BEAM;
        });
    squadron_manager.field_2BC = u;
    return u != NULL;
}

// a shared station's guest: what the squad list's drag means (the same branches as below), sent to the host as one
// regroup order; nothing changes here until the host's reorganisation arrives
static void GuestSquadDrag(NC_STACK_ypaworld *yw, TClickBoxInf *winpt)
{
    NC_STACK_ypabact *src = squadron_manager.field_2BC;
    if ( !src )
        return;
    const bool whole = (squadron_manager.field_2A8 & 2) != 0;
    const bool leads = src->_host_station == src->_parent;
    if ( winpt->selected_btn != &squadron_manager
            || winpt->selected_btnID < 8
            || squadron_manager.numEntries <= (int32_t)(winpt->selected_btnID - 8 + squadron_manager.firstShownEntries)
            || squadron_manager.squads[ winpt->selected_btnID - 8 ] == 0
            || squadron_manager.squads[ winpt->selected_btnID - 8 ] == yw->_userRobo )
    {
        if ( whole && leads )
            return;   // a whole squad dropped on nothing: no change
        RemoteOrders::GuestRegroup(yw, src, nullptr, whole ? RemoteOrders::RG_SPLIT_TAIL : RemoteOrders::RG_SPLIT_ONE);
        return;
    }
    NC_STACK_ypabact *v6 = squadron_manager.squads[ winpt->selected_btnID - 8 ];
    if ( v6 == (leads ? src : src->_parent) )
        return;   // its own squad
    RemoteOrders::GuestRegroup(yw, src, v6, whole ? RemoteOrders::RG_MERGE_TAIL : RemoteOrders::RG_MERGE_ONE);
}

void ypaworld_func64__sub7__sub3__sub3(NC_STACK_ypaworld *yw, TClickBoxInf *winpt)
{
    if ( RemoteOrders::IsGuest() )   // a shared station's guest: the drag becomes a regroup order for the host
    {
        GuestSquadDrag(yw, winpt);
        return;
    }
    if ( winpt->selected_btn != &squadron_manager
            || winpt->selected_btnID < 8
            || squadron_manager.numEntries <= (int32_t)(winpt->selected_btnID - 8 + squadron_manager.firstShownEntries)
            || squadron_manager.squads[ winpt->selected_btnID - 8 ] == 0
            || squadron_manager.squads[ winpt->selected_btnID - 8 ] == yw->_userRobo )
    {
        if ( squadron_manager.field_2A8 & 2 )
        {
            if ( squadron_manager.field_2BC->_host_station != squadron_manager.field_2BC->_parent )
            {
                NC_STACK_ypabact *v3 = NULL;

                World::RefBactList *kidlist = squadron_manager.field_2BC->_kidRef.PList();
                if (kidlist)
                {
                    World::RefBactList::iterator it = squadron_manager.field_2BC->_kidRef;

                    while(it != kidlist->end())
                    {
                        NC_STACK_ypabact *itbact = *it;
                        it++;

                        bact_arg109 arg109;

                        if ( v3 )
                        {
                            arg109.field_4 = itbact;
                            arg109.field_0 = 4;
                        }
                        else
                        {
                            arg109.field_4 = NULL;
                            arg109.field_0 = 3;

                            v3 = itbact;
                        }
                        v3->ReorganizeGroup(&arg109);
                    }
                }
            }
        }
        else
        {
            bact_arg109 arg109;
            arg109.field_4 = NULL;
            arg109.field_0 = 3;

            squadron_manager.field_2BC->ReorganizeGroup(&arg109);
        }
        yw->_activeCmdrID = squadron_manager.field_2BC->_commandID;
        sub_4C707C(yw);
        yw->sub_4C40AC();
    }
    else
    {
        NC_STACK_ypabact *v6 = squadron_manager.squads[ winpt->selected_btnID - 8 ];
        int v7;
        if ( squadron_manager.field_2BC->IsParentMyRobo() )
            v7 = v6 == squadron_manager.field_2BC;
        else
            v7 = v6 == squadron_manager.field_2BC->_parent;

        if ( !v7 )
        {
            if ( squadron_manager.field_2A8 & 2 )
            {
                if ( squadron_manager.field_2BC->_host_station != squadron_manager.field_2BC->_parent )
                {
                    World::RefBactList *kidlist = squadron_manager.field_2BC->_kidRef.PList();
                    if (kidlist)
                    {
                        World::RefBactList::iterator it = squadron_manager.field_2BC->_kidRef;
                        while ( it != kidlist->end() )
                        {
                            NC_STACK_ypabact *itbact = *it;
                            it++;

                            bact_arg109 arg109;
                            arg109.field_0 = 1;
                            arg109.field_4 = v6;
                            itbact->ReorganizeGroup(&arg109);
                        }
                    }
                }
                else
                {
                    bact_arg109 arg109;
                    arg109.field_0 = 1;
                    arg109.field_4 = v6;
                    squadron_manager.field_2BC->ReorganizeGroup(&arg109);
                }
            }
            else
            {
                // a shared station's host: a leader alone leaves its squad only when its members get a new leader
                if ( RemoteOrders::HostRefusesLeaderMerge(yw, squadron_manager.field_2BC) )
                    return;
                bact_arg109 arg109;
                arg109.field_0 = 4;
                arg109.field_4 = squadron_manager.field_2BC;
                v6->ReorganizeGroup(&arg109);
            }
            yw->_activeCmdrID = v6->_commandID;
            sub_4C707C(yw);
            yw->sub_4C40AC();
        }
    }
}

void NC_STACK_ypaworld::ypaworld_func64__sub7__sub3__sub4(NC_STACK_ypabact *bact)
{
    if ( bact->_status == BACT_STATUS_NORMAL )
    {
        if ( bact->_status_flg & BACT_STFLAG_ESCAPE )
            SetShowingTooltip(Locale::TIP_FINDER_ESCAPE);
        else if ( CoopTargets::g_guest )
        {
            const int a = CoopTargets::Activity(bact);
            if ( a )
                SetShowingTooltip(a == 2 ? Locale::TIP_FINDER_FIGHTING : Locale::TIP_FINDER_MOVE);
        }
        else if ( bact->_secndTtype )
            SetShowingTooltip(Locale::TIP_FINDER_FIGHTING);
        else if ( bact->_primTtype )
            SetShowingTooltip(Locale::TIP_FINDER_MOVE);
    }
    else if (bact->_status == BACT_STATUS_IDLE)
        SetShowingTooltip(Locale::TIP_FINDER_WAITORDER);
}

NC_STACK_ypabact * NC_STACK_ypaworld::sub_4C7B0C(int sqid, int a3)
{
    NC_STACK_ypabact *v3 = squadron_manager.squads[sqid];

    if ( !v3 )
    {
        squadron_manager.field_2B0 = -1;
        squadron_manager.field_2AC = -1;
        return NULL;
    }

    if ( v3 == _userRobo )
    {
        squadron_manager.field_2B0 = -1;
        squadron_manager.field_2AC = -1;
        return _userRobo;
    }

    squadron_manager.field_2B0 = -1;
    squadron_manager.field_2AC = squadron_manager.firstShownEntries + sqid - 1;

    if ( a3 > squadron_manager.field_2D0 && a3 < squadron_manager.field_2D0 + squadron_manager.field_2CC )
        return v3;

    int v5 = a3 - squadron_manager.field_2D4;
    if ( v5 < 0 )
    {
        squadron_manager.field_2B0 = -1;
        squadron_manager.field_2AC = -1;
        return NULL;
    }

    squadron_manager.field_2B0 = v5 / squadron_manager.field_2CC;

    int v6 = squadron_manager.field_2B0;

    for(NC_STACK_ypabact * &bact : v3->_kidList)
    {
        if (bact->_status != BACT_STATUS_DEAD && bact->_status != BACT_STATUS_CREATE && bact->_status != BACT_STATUS_BEAM)
        {
            v6--;
            if (v6 == -1)
            {
                return bact;
            }
        }
    }

    squadron_manager.field_2B0 = -1;
    squadron_manager.field_2AC = -1;
    return NULL;
}

int NC_STACK_ypaworld::ypaworld_func64__sub7__sub3__sub1(TClickBoxInf *winpt)
{
    if ( winpt->selected_btnID < 8 )
        return 0;
    if ( bzda.field_1D0 & 8 )
        return 0;
    if ( (int32_t)(winpt->selected_btnID - 8 + squadron_manager.firstShownEntries) >= squadron_manager.numEntries )
        return 0;

    NC_STACK_ypabact *v5 = sub_4C7B0C(winpt->selected_btnID - 8, winpt->move.BtnPos.x);

    if ( !v5 )
        return 0;

    if ( robo_map.IsOpen() )
    {
        if ( winpt->flag & TClickBoxInf::FLAG_RM_DOWN )
        {
            robo_map.field_1D8 = v5->_position.x;
            robo_map.field_1ED = 0;
            robo_map.field_1DC = v5->_position.z;

            sub_4C1814(this, robo_map.field_1CC - robo_map.field_244, robo_map.field_1D2);
        }
    }

    if ( v5 == _userRobo )
        return 0;

    squadron_manager.field_2B4 = squadron_manager.field_2AC;
    squadron_manager.field_2B8 = squadron_manager.field_2B0;
    squadron_manager.field_2C8 = winpt->move.ScreenPos.x;
    squadron_manager.field_2BC = v5;
    {
        const NC_STACK_ypabact *sq = SquadIndex::At(_cmdrsRemap, squadron_manager.field_2AC);
        squadron_manager.dragSquadCmd = sq ? sq->_commandID : 0;
        squadron_manager.dragGid = v5->_gid;
    }

    if ( v5->IsParentMyRobo() )
    {
        squadron_manager.field_2C0 = -(winpt->move.BtnPos.x - squadron_manager.field_2D0);
    }
    else
    {
        int v11 = winpt->move.BtnPos.x - squadron_manager.field_2D4;
        squadron_manager.field_2C0 = -(v11 % squadron_manager.field_2CC);
    }

    squadron_manager.field_2C2 = -winpt->move.BtnPos.y;
    squadron_manager.field_2CA = winpt->move.ScreenPos.y;
    return 1;
}

void NC_STACK_ypaworld::SquadManager_InputHandle(TInputState *inpt)
{
    if ( squadron_manager.flags & (GuiBase::FLAG_CLOSED | GuiBase::FLAG_ICONIFED) )
    {
        squadron_manager.field_2A8 &= 0xFFFFFFFE;
        squadron_manager.InputHandle(this, inpt);
    }
    else
    {
        TClickBoxInf *winpt = &inpt->ClickInf;
        sub_4C707C(this);

        if ( squadron_manager.field_2A8 & 1 )
        {
            if ( ypaworld_func64__sub7__sub3__sub2() && (winpt->flag & (TClickBoxInf::FLAG_LM_HOLD | TClickBoxInf::FLAG_RM_HOLD)) != (TClickBoxInf::FLAG_LM_HOLD | TClickBoxInf::FLAG_RM_HOLD) )
            {
                if ( winpt->flag & (TClickBoxInf::FLAG_LM_HOLD | TClickBoxInf::FLAG_RM_HOLD) )
                {
                    squadron_manager.field_2C4 = winpt->move.ScreenPos.x + squadron_manager.field_2C0;
                    squadron_manager.field_2C6 = winpt->move.ScreenPos.y + squadron_manager.field_2C2;
                }
                else
                {
                    ypaworld_func64__sub7__sub3__sub3(this, winpt);
                    squadron_manager.field_2A8 &= 0xFFFFFFFC;
                }
            }
            else
            {
                squadron_manager.field_2A8 &= 0xFFFFFFFC;
            }
        }
        else if ( inpt->ClickInf.selected_btn == &squadron_manager )
        {
            if ( inpt->ClickInf.selected_btnID == 7 )
            {
                if ( winpt->flag & TClickBoxInf::FLAG_BTN_UP )
                {
                    sub_449DE8(Locale::Text::Help(Locale::HELP_FINDERWND));
                }
                SetShowingTooltip(Locale::TIP_ONLINEHELP);
            }
            if ( winpt->selected_btnID == 6 && ActiveCmdr() && !(bzda.field_1D0 & 0x20) )
            {
                int v9 = (winpt->move.BtnPos.x - squadron_manager.field_2DC) / _guiTiles[24]->map[49].w;

                if ( v9 >= 0 && v9 <= 4 )
                {
                    if ( winpt->flag & TClickBoxInf::FLAG_BTN_DOWN )
                    {
                        if ( !RemoteOrders::GuestAggression(this, ActiveCmdr(), 25 * v9) ) // a guest: an order
                            ActiveCmdr()->setBACT_aggression(25 * v9);

                        if ( _GameShell )
                            SFXEngine::SFXe.startSound(&_GameShell->samples1_info, 3);
                    }
                }

                switch ( v9 )
                {
                case 0:
                    SetShowingTooltipWithHotkey(Locale::TIP_GUI_AGGR_0, 38);
                    break;

                case 1:
                    SetShowingTooltipWithHotkey(Locale::TIP_GUI_AGGR_1, 39);
                    break;

                case 2:
                    SetShowingTooltipWithHotkey(Locale::TIP_GUI_AGGR_2, 40);
                    break;

                case 3:
                    SetShowingTooltipWithHotkey(Locale::TIP_GUI_AGGR_3, 41);
                    break;

                case 4:
                    SetShowingTooltipWithHotkey(Locale::TIP_GUI_AGGR_4, 42);
                    break;

                default:
                    break;
                }

                if ( winpt->move.BtnPos.x >= squadron_manager.field_2D8 )
                    SetShowingTooltip(Locale::TIP_COUNTINSQUAD);
            }

            if ( winpt->flag & (TClickBoxInf::FLAG_RM_DOWN | TClickBoxInf::FLAG_LM_DOWN) )
            {
                if ( ypaworld_func64__sub7__sub3__sub1(winpt) )
                {
                    squadron_manager.field_2A8 &= 0xFFFFFFFC;
                    squadron_manager.field_2A8 |= 1;

                    if ( winpt->flag & TClickBoxInf::FLAG_RM_DOWN )
                        squadron_manager.field_2A8 |= 3;

                    squadron_manager.field_2C4 = winpt->move.ScreenPos.x + squadron_manager.field_2C0;
                    squadron_manager.field_2C6 = winpt->move.ScreenPos.y + squadron_manager.field_2C2;
                }
            }
            if ( squadron_manager.mouseItem != -1 )
            {
                int v17 = squadron_manager.mouseItem - squadron_manager.firstShownEntries;

                if ( v17 >= 0 && v17 < squadron_manager.maxShownEntries )
                {
                    NC_STACK_ypabact *v18 = squadron_manager.squads[v17];
                    if ( v18 )
                    {
                        if ( winpt->move.BtnPos.x < squadron_manager.field_2D0 )
                            ypaworld_func64__sub7__sub3__sub4(v18);
                    }
                }
            }
        }

        squadron_manager.InputHandle(this, inpt);
        squadron_manager.Formate(this);
        ypaworld_func64__sub7__sub3__sub0(this, inpt);
    }
}


void sub_4C1FBC()
{
    ButtonBox &pMapInter = robo_map.buttons[17];

    int v0 = -(pMapInter.x + robo_map.x + (pMapInter.w / 2));
    int v3 = -(pMapInter.y + robo_map.y + (pMapInter.h / 2));
    flt_516524 = (float)(v0 + dword_516510) * robo_map.field_1E0 + robo_map.field_1D8;
    flt_51652C = (float)(v0 + dword_516518) * robo_map.field_1E0 + robo_map.field_1D8;
    flt_516528 = robo_map.field_1DC - (float)(v3 + dword_516514) * robo_map.field_1E4;
    flt_516530 = robo_map.field_1DC - (float)(v3 + dword_51651C) * robo_map.field_1E4;

    if ( flt_516524 > flt_51652C )
    {
        float v4 = flt_516524;
        flt_516524 = flt_51652C;
        flt_51652C = v4;
    }

    if ( flt_516528 > flt_516530 )
    {
        float v5 = flt_516528;
        flt_516528 = flt_516530;
        flt_516530 = v5;
    }
}

void ypaworld_func64__sub7__sub1__sub0(NC_STACK_ypaworld *yw)
{
    if ( RemoteOrders::GuestRefusesLocal(yw) )   // a squad made from a box selection: not an order a guest can send
        return;
    int v8 = 0;

    int v22 = flt_516524 / World::CVSectorLength;
    int v6 = -flt_516530 / World::CVSectorLength;
    int v24 = flt_51652C / World::CVSectorLength;
    int v23 = -flt_516528 / World::CVSectorLength;

    if ( v22 >= yw->_mapSize.x )
        v22 = yw->_mapSize.x - 1;
    else if ( v22 < 1 )
        v22 = 1;

    if ( v24 >= yw->_mapSize.x )
        v24 = yw->_mapSize.x - 1;
    else if ( v24 < 1 )
        v24 = 1;

    if ( v6 >= yw->_mapSize.y )
        v6 = yw->_mapSize.y - 1;
    else if ( v6 < 1 )
        v6 = 1;

    if ( v23 >= yw->_mapSize.y )
        v23 = yw->_mapSize.y - 1;
    else if ( v23 < 1 )
        v23 = 1;

    NC_STACK_ypabact *v13 = NULL;

    for (int i = v6; i <= v23; i++)
    {
        for (int j = v22; j <= v24; j++)
        {
            cellArea &cll = yw->_cells(j, i);

            if ( robo_map.MapViewMask & cll.view_mask )
            {
                for ( NC_STACK_ypabact* &bct : cll.unitsList )
                {
                    if ( bct->_owner == yw->_userRobo->_owner )
                    {
                        if ( bct->_position.x > flt_516524 && bct->_position.z > flt_516528 && bct->_position.x < flt_51652C && bct->_position.z < flt_516530 )
                        {
                            if ( bct->_bact_type != BACT_TYPES_MISSLE && bct->_bact_type != BACT_TYPES_GUN )
                            {
                                if ( bct->_status != BACT_STATUS_CREATE && bct->_status != BACT_STATUS_BEAM && bct->_status != BACT_STATUS_DEAD )
                                {

                                    if ( v13 )
                                    {
                                        if ( bct->_bact_type != BACT_TYPES_ROBO )
                                        {
                                            bact_arg109 arg109;
                                            arg109.field_4 = bct;
                                            arg109.field_0 = 4;

                                            v13->ReorganizeGroup(&arg109);

                                            v8 = 0;
                                        }
                                    }
                                    else
                                    {
                                        if ( bct->_bact_type == BACT_TYPES_ROBO )
                                        {
                                            if ( bct == yw->_userRobo )
                                                v8 = 1;
                                        }
                                        else
                                        {
                                            v13 = bct;

                                            bact_arg109 arg109;
                                            arg109.field_4 = NULL;
                                            arg109.field_0 = 3;

                                            v13->ReorganizeGroup(&arg109);

                                            v8 = 0;
                                        }
                                    }


                                }
                            }
                        }
                    }
                }
            }

        }
    }

    if ( v8 )
        bzda.field_1D0 = bzda.field_1CC & 0x20;

    if ( v13 )
        yw->_activeCmdrID = v13->_commandID;

    yw->sub_4C40AC();
}

void  RoboMap_InputHandle(NC_STACK_ypaworld *yw, TInputState *inpt)
{
    if ( robo_map.IsClosed() )
    {
        robo_map.field_1E8 &= 0xFFFFFDE8;
    }
    else
    {
        robo_map.MapViewMask = Relations::SightMask( yw->_userRobo->_owner );

        TClickBoxInf *winpt = &inpt->ClickInf;

        if ( yw->_showDebugMode )
            robo_map.MapViewMask = -1;

        switch ( inpt->HotKeyID )
        {
        case 10:
            winpt->selected_btn = &robo_map;
            winpt->selected_btnID = 3;
            winpt->flag |= TClickBoxInf::FLAG_BTN_DOWN;
            break;

        case 11:
            winpt->selected_btn = &robo_map;
            winpt->selected_btnID = 4;
            winpt->flag |= TClickBoxInf::FLAG_BTN_DOWN;
            break;

        case 12:
            winpt->selected_btn = &robo_map;
            winpt->selected_btnID = 5;
            winpt->flag |= TClickBoxInf::FLAG_BTN_DOWN;
            break;

        case 14:
            winpt->selected_btn = &robo_map;
            winpt->selected_btnID = 6;
            winpt->flag |= TClickBoxInf::FLAG_BTN_DOWN;
            break;

        case 16:
            winpt->selected_btn = &robo_map;
            winpt->selected_btnID = 7;
            winpt->flag |= TClickBoxInf::FLAG_BTN_UP;
            break;

        case 17:
            winpt->selected_btn = &robo_map;
            winpt->selected_btnID = 8;
            winpt->flag |= TClickBoxInf::FLAG_BTN_UP;
            break;

        case 18:
            winpt->selected_btn = &robo_map;
            winpt->selected_btnID = 9;
            winpt->flag |= TClickBoxInf::FLAG_BTN_UP;
            break;

        default:
            break;
        }

        if ( robo_map.field_1E8 & 1 )
        {
            if ( winpt->flag & TClickBoxInf::FLAG_LM_HOLD )
            {
                int v15 = winpt->move.ScreenPos.x + robo_map.field_218;
                int v16 = winpt->move.ScreenPos.y + robo_map.field_21A;

                if ( v15 < robo_map.field_210 )
                    v15 = robo_map.field_210;
                else if ( v15 > robo_map.field_214 )
                    v15 = robo_map.field_214;

                if ( v16 < robo_map.field_212 )
                    v16 = robo_map.field_212;
                else if ( v16 > robo_map.field_216 )
                    v16 = robo_map.field_216;

                if ( v15 + robo_map.x >= yw->_screenSize.x )
                    v15 = yw->_screenSize.x - robo_map.x;

                if ( robo_map.y + v16 >= yw->_screenSize.y - yw->_downScreenBorder )
                    v16 = yw->_screenSize.y - yw->_downScreenBorder - robo_map.y;

                robo_map.h = v16;
                robo_map.w = v15;
            }
            else
            {
                robo_map.field_1E8 &= 0xFFFFFFFE;
                yw->_guiDragDefaultMouse = false;
            }
        }
        else if ( robo_map.field_1E8 & 2 )
        {
            if ( winpt->flag & TClickBoxInf::FLAG_LM_HOLD )
            {
                robo_map.field_1ED = 0;
                robo_map.field_1D8 = (yw->_mapSize.x * World::CVSectorLength) / (float)robo_map.field_1CC * (float)(winpt->move.ScreenPos.x - robo_map.field_21C ) + robo_map.field_220;
            }
            else
            {
                robo_map.field_1E8 &= 0xFFFFFFFD;
                yw->_guiDragDefaultMouse = false;
            }
        }
        else if ( robo_map.field_1E8 & 4 )
        {
            if ( winpt->flag & TClickBoxInf::FLAG_LM_HOLD )
            {
                robo_map.field_1ED = 0;
                robo_map.field_1DC = robo_map.field_224 - (yw->_mapSize.y * World::CVSectorLength) / (float)robo_map.field_1D2 * (float)(winpt->move.ScreenPos.y - robo_map.field_21E);
            }
            else
            {
                robo_map.field_1E8 &= 0xFFFFFFFB;
                yw->_guiDragDefaultMouse = false;
            }
        }
        else if ( robo_map.field_1E8 & 0x10 )
        {
            if ( winpt->flag & TClickBoxInf::FLAG_RM_HOLD )
            {
                robo_map.field_1ED = 0;
                robo_map.field_1D8 = robo_map.field_220 + (float)(robo_map.field_21C - winpt->move.ScreenPos.x) * robo_map.field_1E0;
                robo_map.field_1DC = robo_map.field_224 - (float)(robo_map.field_21E - winpt->move.ScreenPos.y) * robo_map.field_1E4;
            }
            else
            {
                int v25 = abs(robo_map.field_21C - winpt->move.ScreenPos.x);
                int v27 = abs(robo_map.field_21E - winpt->move.ScreenPos.y);

                if ( v25 <= 1 && v27 <= 1 )
                {
                    yw->_activeCmdrRemapIndex = -1;
                    yw->_activeCmdrID = 0;

                    if ( bzda.field_1D0 & 0x28 )
                        bzda.field_1D0 = bzda.field_1CC & 1;
                }
                robo_map.field_1E8 &= 0xFFFFFFEF;
                yw->_guiDragDefaultMouse = false;
            }
        }
        else if ( robo_map.field_1E8 & 0x200 )
        {
            dword_516518 = winpt->move.ScreenPos.x;
            dword_51651C = winpt->move.ScreenPos.y;

            sub_4C1FBC();

            if ( !(winpt->flag & TClickBoxInf::FLAG_LM_HOLD) )
            {
                if ( abs(dword_516518 - dword_516510) <= 5 || abs(dword_51651C - dword_516514) <= 5 )
                {
                    robo_map.field_1E8 &= 0xFFFFFDFF;
                    winpt->flag |= TClickBoxInf::FLAG_LM_DOWN;
                }
                else
                {
                    bzda.field_1D0 = 1;
                    robo_map.field_1E8 &= 0xFFFFFDFF;
                    ypaworld_func64__sub7__sub1__sub0(yw);
                }
            }
        }
        else if ( winpt->selected_btn == &robo_map )
        {
            if ( winpt->flag & TClickBoxInf::FLAG_RM_DOWN )
            {
                if ( winpt->selected_btnID == 17 )
                {
                    robo_map.field_220 = robo_map.field_1D8;
                    robo_map.field_21C = winpt->move.ScreenPos.x;
                    robo_map.field_21E = winpt->move.ScreenPos.y;
                    robo_map.field_224 = robo_map.field_1DC;
                    robo_map.field_1E8 |= 0x10;
                    yw->_guiDragDefaultMouse = true;
                }
            }

            if ( winpt->flag & TClickBoxInf::FLAG_LM_DOWN )
            {
                if ( winpt->selected_btnID == 17 )
                {
                    robo_map.field_1E8 |= 0x200;
                    dword_516510 = winpt->move.ScreenPos.x;
                    dword_516514 = winpt->move.ScreenPos.y;
                    dword_516518 = dword_516510;
                    dword_51651C = dword_516514;

                    sub_4C1FBC();

                    winpt->flag &= ~TClickBoxInf::FLAG_LM_DOWN;
                }
            }

            if ( winpt->selected_btnID > 1 && winpt->selected_btnID <= 9 )
            {
                if ( winpt->flag & TClickBoxInf::FLAG_BTN_DOWN )
                {
                    if ( yw->_GameShell )
                        SFXEngine::SFXe.startSound(&yw->_GameShell->samples1_info, 3);
                }
            }

            if ( winpt->flag & TClickBoxInf::FLAG_BTN_DOWN )
            {
                switch ( winpt->selected_btnID )
                {
                case 16:
                    robo_map.field_218 = robo_map.w - winpt->ldw_pos.ScreenPos.x;
                    robo_map.field_21A = robo_map.h - winpt->ldw_pos.ScreenPos.y;

                    robo_map.field_1E8 |= 1;
                    yw->_guiDragDefaultMouse = true;
                    break;

                case 14:
                    robo_map.field_21C = winpt->ldw_pos.ScreenPos.x;
                    robo_map.field_220 = robo_map.field_1D8;
                    robo_map.field_1E8 |= 2;
                    yw->_guiDragDefaultMouse = true;
                    break;

                case 11:
                    robo_map.field_21E = winpt->ldw_pos.ScreenPos.y;
                    robo_map.field_224 = robo_map.field_1DC;
                    robo_map.field_1E8 |= 4;
                    yw->_guiDragDefaultMouse = true;
                    break;

                case 3:
                    if ( robo_map.field_1EC & 1 )
                        robo_map.field_1EC &= 0xFE;
                    else
                        robo_map.field_1EC |= 1;

                    sub_4C1970(yw, 0);
                    break;

                case 4:
                    if ( robo_map.field_1EC & 2 )
                        robo_map.field_1EC &= 0xFD;
                    else
                        robo_map.field_1EC |= 2;

                    sub_4C1970(yw, 0);
                    break;

                case 5:
                    if ( robo_map.field_1EC & 4 )
                        robo_map.field_1EC &= 0xFB;
                    else
                        robo_map.field_1EC |= 4;

                    sub_4C1970(yw, 0);
                    break;

                case 6:
                    robo_map.field_1ED = robo_map.field_1ED != 1;
                    break;

                default:
                    break;
                }
            }

            switch ( winpt->selected_btnID )
            {
            case 13:
                if ( winpt->flag & (TClickBoxInf::FLAG_BTN_DOWN | TClickBoxInf::FLAG_BTN_HOLD) )
                {
                    robo_map.field_220 = robo_map.field_1D8;
                    robo_map.field_1ED = 0;
                    robo_map.field_1D8 = yw->_mapSize.x * World::CVSectorLength / (-1.0 * (float)robo_map.field_1CC) + robo_map.field_1D8;
                }
                break;

            case 15:
                if ( winpt->flag & (TClickBoxInf::FLAG_BTN_DOWN | TClickBoxInf::FLAG_BTN_HOLD) )
                {
                    robo_map.field_220 = robo_map.field_1D8;
                    robo_map.field_1ED = 0;
                    robo_map.field_1D8 = yw->_mapSize.x * World::CVSectorLength / (float)robo_map.field_1CC + robo_map.field_1D8;
                }
                break;

            case 10:
                if ( winpt->flag & (TClickBoxInf::FLAG_BTN_DOWN | TClickBoxInf::FLAG_BTN_HOLD) )
                {
                    robo_map.field_224 = robo_map.field_1DC;
                    robo_map.field_1ED = 0;
                    robo_map.field_1DC = robo_map.field_1DC - yw->_mapSize.y * World::CVSectorLength / (-1.0 * (float)robo_map.field_1D2);
                }
                break;

            case 12:
                if ( winpt->flag & (TClickBoxInf::FLAG_BTN_DOWN | TClickBoxInf::FLAG_BTN_HOLD) )
                {
                    robo_map.field_224 = robo_map.field_1DC;
                    robo_map.field_1ED = 0;
                    robo_map.field_1DC = robo_map.field_1DC - yw->_mapSize.y * World::CVSectorLength / (float)robo_map.field_1D2;
                }
                break;

            case 9:
                if ( winpt->flag & (TClickBoxInf::FLAG_BTN_DOWN | TClickBoxInf::FLAG_BTN_HOLD) )
                    robo_map.field_1E8 |= 0x20;

                if ( winpt->flag & TClickBoxInf::FLAG_BTN_UP )
                {
                    int tmp1, tmp2, tmp3, tmp4;
                    tmp1 = robo_map.field_208;
                    tmp2 = robo_map.field_20A;
                    tmp3 = robo_map.field_20C;
                    tmp4 = robo_map.field_20E;

                    robo_map.field_208 = robo_map.x;
                    robo_map.field_20A = robo_map.y;
                    robo_map.field_20C = robo_map.w;
                    robo_map.field_20E = robo_map.h;

                    robo_map.x = tmp1;
                    robo_map.y = tmp2;
                    robo_map.w = tmp3;
                    robo_map.h = tmp4;
                }
                break;

            case 2:
                if ( winpt->flag & (TClickBoxInf::FLAG_BTN_DOWN | TClickBoxInf::FLAG_BTN_HOLD) )
                    robo_map.flags |= GuiBase::FLAG_HELP_DOWN;

                if ( winpt->flag & TClickBoxInf::FLAG_BTN_UP )
                {
                    robo_map.flags &= ~GuiBase::FLAG_HELP_DOWN;
                    yw->sub_449DE8(Locale::Text::Help(Locale::HELP_MAPWND)); //MAKE ME
                }

                yw->SetShowingTooltip(Locale::TIP_ONLINEHELP);
                break;

            case 7:
                if ( winpt->flag & (TClickBoxInf::FLAG_BTN_DOWN | TClickBoxInf::FLAG_BTN_HOLD) )
                    robo_map.field_1E8 |= 0x40;

                if ( winpt->flag & TClickBoxInf::FLAG_BTN_UP )
                    sub_4C1970(yw, 1);

                break;

            case 8:
                if ( winpt->flag & (TClickBoxInf::FLAG_BTN_DOWN | TClickBoxInf::FLAG_BTN_HOLD) )
                    robo_map.field_1E8 |= 0x80;

                if ( winpt->flag & TClickBoxInf::FLAG_BTN_UP )
                    sub_4C1970(yw, 2);

                break;

            default:
                break;
            }

            switch ( winpt->selected_btnID )
            {
            case 3:
                yw->SetShowingTooltipWithHotkey(Locale::TIP_MAP_DETAIL, 10);
                break;

            case 4:
                yw->SetShowingTooltipWithHotkey(Locale::TIP_MAP_OWNERS, 11);
                break;

            case 5:
                yw->SetShowingTooltipWithHotkey(Locale::TIP_MAP_EINFO, 12);
                break;

            case 6:
                yw->SetShowingTooltipWithHotkey(Locale::TIP_MAP_LOCKVIEWER, 14);
                break;

            case 7:
                yw->SetShowingTooltipWithHotkey(Locale::TIP_MAP_ZOOMIN, 16);
                break;

            case 8:
                yw->SetShowingTooltipWithHotkey(Locale::TIP_MAP_ZOOMOUT, 17);
                break;

            case 9:
                yw->SetShowingTooltipWithHotkey(Locale::TIP_MAP_SIZE, 18);
                break;

            default:
                break;
            }
        }
    }
}

void ypaworld_func64__sub7__sub0__sub0__sub0(NC_STACK_ypaworld *yw, CmdStream *cur, int id)
{
    int v5 = id + info_log.field_254 + info_log.firstShownEntries;

    if ( v5 >= 64 )
        v5 -= 64;
    else if ( v5 < 0 )
        v5 += 64;

    FontUA::store_u8(cur, 123);

    FontUA::FormateClippedText(yw->_guiTiles[0], cur, info_log.msgs[v5].txt, info_log.entryWidth - 2 * yw->_fontBorderW, 32);

    FontUA::store_u8(cur, 125);
    FontUA::next_line(cur);
}

void ypaworld_func64__sub7__sub0__sub0(NC_STACK_ypaworld *yw)
{
    info_log.itemBlock.clear();
    
    info_log.ItemsPreLayout(yw, &info_log.itemBlock, 0, "{ }");

    for (int i = 0; i < info_log.shownEntries; i++ )
        ypaworld_func64__sub7__sub0__sub0__sub0(yw, &info_log.itemBlock, i);

    info_log.ItemsPostLayout(yw, &info_log.itemBlock, 0, "xyz");

    FontUA::set_end(&info_log.itemBlock);
}

void ypaworld_func64__sub7__sub0(NC_STACK_ypaworld *yw, TInputState *inpt)
{
    if ( info_log.flags & (GuiBase::FLAG_CLOSED | GuiBase::FLAG_ICONIFED) )
    {
        info_log.InputHandle(yw, inpt);
    }
    else
    {
        info_log.InputHandle(yw, inpt);
        info_log.Formate(yw);
        ypaworld_func64__sub7__sub0__sub0(yw);
    }
}


GuiBase * ypaworld_func64__sub7__sub6__sub1()
{
    return dword_5BAFAC;
}

void NC_STACK_ypaworld::NetSendExitMsg(uint8_t normExit)
{
    // a shared station's host: the guests' mission end goes first (and is confirmed), else the guest takes the host's
    // leaving for the session's end and never sees how it ended (src/net_shared.h; inert in every other game)
    yw_NetSharedMissionEnd(this);

    uamessage_exit exMsg;
    exMsg.msgID = UAMSG_EXIT;
    exMsg.owner = _GameShell->netPlayerOwner;
    exMsg.norm = normExit;

    NetBroadcastMessage(&exMsg, sizeof(exMsg), true);

    _GameShell->sentAQ = false;
}

void sub_451714(TileMap *, CmdStream *cur, const std::string &txt, int a2, uint8_t a4)
{
    if ( a2 > 0 )
    {
        FontUA::copy_position(cur);

        int v6 = a2;
        while (v6 > 0)
        {
            if ( v6 <= 255 )
                FontUA::op10(cur, v6);
            else
                FontUA::op10(cur, 255);

            FontUA::store_u8(cur, a4);

            v6 -= 255;
        }

        FontUA::add_txt(cur, a2, 4, txt);
    }
}


void sub_4DA8DC(NC_STACK_ypaworld *yw, CmdStream *cur, int a4, int a3, const std::string &a5)
{
    std::string v5 = a5;

    FontUA::set_yheight(cur, dword_5C8B84);

    FontUA::store_u8(cur, 123);
    FontUA::store_u8(cur, 32);
    FontUA::store_u8(cur, 32);

    FontUA::op17(cur, dword_5C8B80 + dword_5C8B88);
    FontUA::store_u8(cur, 32);

    FontUA::store_u8(cur, 32);
    FontUA::store_u8(cur, 32);
    FontUA::store_u8(cur, 125);

    FontUA::next_line(cur);

    FontUA::store_u8(cur, 123);
    FontUA::store_u8(cur, 32);
    FontUA::store_u8(cur, 32);

    int v11;

    if ( a4 )
        v11 = 4;
    else if ( a3 )
        v11 = 8;
    else
        v11 = 3;

    FontUA::select_tileset(cur, v11);
    FontUA::store_u8(cur, 98);

    if ( a4 )
        v5 = " ";

    if ( a3 )
    {
        FontUA::set_flag(cur, 0x10);
    }

    sub_451714(yw->_guiTiles[v11], cur, v5, dword_5C8B88 - 2 * yw->_fontBorderW, 32);

    FontUA::unset_flag(cur, 0x10);

    FontUA::store_u8(cur, 100);

    FontUA::select_tileset(cur, 0);

    FontUA::store_u8(cur, 32);
    FontUA::store_u8(cur, 32);
    FontUA::store_u8(cur, 125);

    FontUA::next_line(cur);

    FontUA::set_yheight(cur, dword_5C8B84);

    FontUA::store_u8(cur, 123);
    FontUA::store_u8(cur, 32);
    FontUA::store_u8(cur, 32);

    FontUA::op17(cur, dword_5C8B80 + dword_5C8B88);
    FontUA::store_u8(cur, 32);

    FontUA::store_u8(cur, 32);
    FontUA::store_u8(cur, 32);
    FontUA::store_u8(cur, 125);

    FontUA::next_line(cur);
}



void ypaworld_func64__sub7__sub6__sub3(NC_STACK_ypaworld *yw, int a2, int a4);

// the controller settings page under the CONTROLLER BUTTONS page: its rows follow a change made there
void yw_DskRefreshUnderPadPage(NC_STACK_ypaworld *yw)
{
    if ( DesktopMenu() && s_dskPage == 1 && exit_menu.IsOpen() )
        ypaworld_func64__sub7__sub6__sub3(yw, 0, 0);
}

void ypaworld_func64__sub7__sub6__sub3(NC_STACK_ypaworld *yw, int a2, int a4)
{
    exit_menu.itemBlock.clear();
    exit_menu.ItemsPreLayout(yw, &exit_menu.itemBlock, 0, "{ }");

    FontUA::set_txtColor(&exit_menu.itemBlock, yw->_iniColors[68].r, yw->_iniColors[68].g, yw->_iniColors[68].b);

#ifdef UA_VR_ENABLED
    if ( VRPause() )
    {
        // menu: rows in the page's order; bit (0x100 << (id - 8)) = disabled / pressed
        for (int r = 0; r < s_vrPauseRows; r++)
        {
            const int id = VRPauseRowId(r);
            const int bit = 0x100 << (id - 8);
            if ( s_vrPausePage && VRPauseHeaderRow(VRPageRow(s_vrPausePage, r)) )
                VRPauseHeaderLine(yw, &exit_menu.itemBlock, VRPauseLabel(id)); // group header
            else
                sub_4DA8DC(yw, &exit_menu.itemBlock, s_vrPausePage ? 0 : (a4 & bit), a2 & bit, VRPauseLabel(id));
        }
        exit_menu.ItemsPostLayout(yw, &exit_menu.itemBlock, 0, "xyz");
        FontUA::set_end(&exit_menu.itemBlock);
        return;
    }
#endif

    if ( DesktopMenu() )
    {
        // rows of the current page in their order; bit (0x100 << (id - 8)) = disabled / pressed
        for (int r = 0; r < s_dskRows && r < (int)s_dskOrder.size(); r++)
        {
            const int id = s_dskOrder[r];
            const int bit = 0x100 << (id - 8);
            if ( s_dskPage == 1 && id - 8 >= DSK_HINT )
                VRPauseHeaderLine(yw, &exit_menu.itemBlock, DskLabel(yw, id)); // a hint row: text, no button
            else
                sub_4DA8DC(yw, &exit_menu.itemBlock, s_dskPage ? 0 : (a4 & bit), a2 & bit, DskLabel(yw, id));
        }
        exit_menu.ItemsPostLayout(yw, &exit_menu.itemBlock, 0, "xyz");
        FontUA::set_end(&exit_menu.itemBlock);
        return;
    }

    sub_4DA8DC(yw, &exit_menu.itemBlock, a4 & 0x100, a2 & 0x100, Locale::Text::Common(Locale::CMN_EXITMISN));
    sub_4DA8DC(yw, &exit_menu.itemBlock, a4 & 0x200, a2 & 0x200, Locale::Text::Common(Locale::CMN_SAVE));
    sub_4DA8DC(yw, &exit_menu.itemBlock, a4 & 0x400, a2 & 0x400, Locale::Text::Common(Locale::CMN_LOAD));
    sub_4DA8DC(yw, &exit_menu.itemBlock, a4 & 0x800, a2 & 0x800, Locale::Text::Common(Locale::CMN_RESTART));
    sub_4DA8DC(yw, &exit_menu.itemBlock, a4 & 0x1000, a2 & 0x1000, Locale::Text::Common(Locale::CMN_CONTINUE));

    exit_menu.ItemsPostLayout(yw, &exit_menu.itemBlock, 0, "xyz");

    FontUA::set_end(&exit_menu.itemBlock);
}


#if defined(UA_TEST_HOOKS) && !defined(__ANDROID__)
// Test aid (test builds only: it can change the mission): UA_WIN_AT=<frame>:<what>[,<frame>:<what>...]
// at the n-th mission frame: finder / log open the Squadron manager / Messages window at its
// saved size, finderbig / logbig open it enlarged (wide, all rows; findercenter: over the
// screen centre), menu opens the Paused menu,
// build opens the vehicle build list, close closes the finder and the log, scroll scrolls the
// finder one row, select selects the next squad in it, confirm opens the Restart Mission question
// over the mission (cancel answers Cancel, confirmok answers OK), menuoff closes the Paused menu, hudoff turns the vehicle HUD off, logcenter centres the Messages
// window, die destroys the vehicle the player sits in (diecap: as its
// blinking caption's on phase starts; closeondeath closes the finder and the log that frame), glyphfail<N> / sheetfail<N> make the next
// N glyph renders / sheet lookups fail, f12 presses F12 through
// SDL, snapb saves the frame on screen (UA_SHOT_DIR), squad<N> gives the host station a new squad
// of N units (vehicle of its first squad), squads<N> gives it N new squads of 2, hover marks a unit
// whose marker lies on the open Squadron manager as under the mouse on every frame (its
// marker and life bar are drawn under the window; hoveroff stops it), mappan moves the open map's view a little every
// frame (as following a moving unit does; mappanoff stops it). Inert unless set.
static void WinDevAid(NC_STACK_ypaworld *yw)
{
    static int init = 0, frames = 0;
    static std::vector<std::pair<int, std::string>> steps;
    if ( !init )
    {
        init = 1;
        if ( const char *v = getenv("UA_WIN_AT") )
            for (const char *c = v; c && *c; )
            {
                int f = 0;
                char what[32] = {0};
                if ( sscanf(c, "%d:%31[a-z0-9]", &f, what) == 2 )
                    steps.push_back({f, what});
                c = strchr(c, ',');
                if ( c ) c++;
            }
    }
    if ( steps.empty() )
        return;   // (called from the mission HUD drawing: mission frames only, paused or not)
    frames++;
    static bool dieOnCaption = false;
    static int snapAfterDeath = 0;
    static bool closeOnDeath = false;
    if ( dieOnCaption && yw->_userUnit && yw->_userUnit != yw->_userRobo && (yw->_timeStamp / 500 & 1) && yw->_timeStamp % 500 < 120 )
    {
        dieOnCaption = false;
        bact_arg84 a;
        a.energy = -(yw->_userUnit->_energy + 100000);
        a.unit = NULL;
        yw->_userUnit->ModifyEnergy(&a);
        printf("[WIN_AT] mission frame %d: vehicle destroyed at the caption's on phase (game time %d ms)\n", frames, (int)yw->_timeStamp);
        snapAfterDeath = 6;
    }
    if ( closeOnDeath && yw->_userUnit && yw->_userUnit->_status == BACT_STATUS_DEAD && (yw->_timeStamp / 500 & 1) )
    {
        // the frame the destruction caption first shows: the windows close in that same frame (before it draws)
        closeOnDeath = false;
        yw->GuiWinClose(&squadron_manager);
        yw->GuiWinClose(&info_log);
        printf("[WIN_AT] mission frame %d: windows closed as the destruction caption shows\n", frames);
    }
    static bool pan = false;
    if ( pan && robo_map.IsOpen() )
    {
        // "mappan": the map's view moves a little every frame, as when it follows a moving unit
        robo_map.field_1D8 += 3.0f;
        sub_4C1814(yw, robo_map.field_1CC - robo_map.field_244, robo_map.field_1D2);
    }
    static bool hover = false;
    if ( hover && yw->_userRobo && squadron_manager.IsOpen() )
    {
        // "hover": as if the mouse rested on a unit whose marker lies on the Squadron
        // Manager: its cursor marker and life bar are drawn under the window every frame (as on a desktop
        // whose mouse rests on a unit beside a big window)
        NC_STACK_ypabact *pick = NULL;
        int seen = 0, px = 0, py = 0;
        auto onWindow = [&](NC_STACK_ypabact *b) {
            const vec3d d = b->_position - yw->_viewerPosition;
            mat3x3 m = yw->_viewerRotation;
            GFX::Engine.matrixAspectCorrection(m, false);
            const float x = m.m00 * d.x + m.m01 * d.y + m.m02 * d.z, y = m.m10 * d.x + m.m11 * d.y + m.m12 * d.z;
            const float z = m.m20 * d.x + m.m21 * d.y + m.m22 * d.z;
            if ( z <= 30.0f )
                return false;
            const int sx = (int)((x / z * 0.5f + 0.5f) * yw->_screenSize.x), sy = (int)((y / z * 0.5f + 0.5f) * yw->_screenSize.y);
            if ( x > -z && x < z && y > -z && y < z )
            {
                seen++;
                px = sx;
                py = sy;
            }
            return sx > squadron_manager.x && sx < squadron_manager.x + squadron_manager.w && sy > squadron_manager.y &&
                   sy < squadron_manager.y + squadron_manager.h;
        };
        std::function<void(NC_STACK_ypabact *)> visit = [&](NC_STACK_ypabact *b) {
            if ( b != yw->_userRobo && b != yw->_userUnit && b->_status != BACT_STATUS_DEAD && b->_bact_type != BACT_TYPES_MISSLE &&
                 onWindow(b) && !pick )
                pick = b;
            for ( NC_STACK_ypabact *k : b->_kidList )
                visit(k);
        };
        for ( NC_STACK_ypabact *r : yw->_unitsList )
            visit(r);
        if ( pick )
        {
            yw->_bactOnMouse = pick;
            yw->_guiActFlags |= 0x20;
        }
        if ( frames % 600 == 0 )
            printf("[WIN_AT] mission frame %d: hover %s (%d units on screen, last at %d,%d)\n", frames,
                   pick ? "on a unit under the window" : "found no unit under the window", seen, px, py);
    }
    if ( snapAfterDeath > 0 )
    {
        // the frames on screen right after (a one-frame leftover shows here)
        snapAfterDeath--;
        GFX::Engine.SaveScreenshot(fmt::sprintf("death-%05d", frames));
    }
    for (const auto &st : steps)
    {
        if ( st.first != frames )
            continue;
        const std::string &w = st.second;
        if ( w == "mappan" || w == "mappanoff" )
        {
            pan = w == "mappan";
            printf("[WIN_AT] mission frame %d: map view %s\n", frames, pan ? "moving every frame" : "still");
            continue;
        }
        if ( w == "hover" || w == "hoveroff" )
        {
            hover = w == "hover";
            printf("[WIN_AT] mission frame %d: %s\n", frames, hover ? "a unit on the Squadron Manager hovered every frame" : "hover off");
            continue;
        }
        GuiList *list = NULL;
        if ( w == "finder" || w == "finderbig" || w == "findercenter" )
            list = &squadron_manager;
        else if ( w == "log" || w == "logbig" )
            list = &info_log;
        if ( list )
        {
            if ( w == "finderbig" || w == "logbig" || w == "findercenter" )
            {
                // enlarged: tall and wide, beside the screen centre (findercenter: over it)
                list->entryWidth = std::min((int)list->maxEntryWidth, yw->_screenSize.x * (w == "findercenter" ? 45 : 40) / 100);
                list->shownEntries = list->maxShownEntries;
                const int avail = yw->_screenSize.y - yw->_upScreenBorder - yw->_downScreenBorder - 2 * yw->_fontH;
                if ( list->entryHeight > 0 )
                    list->shownEntries = std::max((int)list->minShownEntries, std::min((int)list->shownEntries, avail / list->entryHeight));
                list->SetRect(yw, list == &squadron_manager ? yw->_screenSize.x / (w == "findercenter" ? 20 : 40) : yw->_screenSize.x * 11 / 20,
                              yw->_upScreenBorder + yw->_fontH);
            }
            yw->GuiWinOpen(list);
            yw->GuiWinToFront(list);
        }
        else if ( w == "menu" )
        {
            if ( exit_menu.IsClosed() )
                ypaworld_func64__sub7__sub2__sub8(yw);
        }
        else if ( w == "build" )
        {
            if ( gui_lstvw.IsClosed() )
            {
                yw->GuiWinOpen(&gui_lstvw);
                gui_lstvw.listFlags |= (GuiList::GLIST_FLAG_IN_SELECT | GuiList::GLIST_FLAG_NO_SCROLL);
                bzda.field_1D0 = bzda.field_8E0 <= bzda.field_8F8 ? 16 : 2;
            }
        }
        else if ( w == "confirm" )
        {
            // the Paused menu's Restart Mission row: its "really?" box (the in-mission confirm box)
            dword_5C8B78 = 11;
            if ( sub_4C885C() != 3 )
                yw->GuiWinClose(&exit_menu);
            yw->sb_0x4c87fc(Locale::Text::Advanced(Locale::ADV_RLYRESTART), &exit_menu);
        }
        else if ( !w.compare(0, 9, "glyphfail") || !w.compare(0, 9, "sheetfail") )
        {
            // the next N glyph renders / hi-density sheet lookups fail (as a short memory shortage would)
            const int nf = std::max(1, atoi(w.c_str() + 9));
            GFX::Engine.ArmDrawFail(w[0] == 'g' ? nf : 0, w[0] == 's' ? nf : 0);
        }
        else if ( w == "hudoff" )
            yw->_hud.field_0 = 0;   // the vehicle HUD (radar, sight) off, as its key does
        else if ( w == "logcenter" )
        {
            info_log.SetRect(yw, yw->_screenSize.x / 2 - info_log.w / 2, yw->_screenSize.y / 2 - info_log.h / 2);
            yw->GuiWinOpen(&info_log);
            yw->GuiWinToFront(&info_log);
        }
        else if ( w == "diecap" )
            dieOnCaption = true;
        else if ( w == "closeondeath" )
            closeOnDeath = true;   // close the finder and the log the frame the destruction caption shows   // die as the blinking caption's "on" phase starts (below)
        else if ( w == "die" )
        {
            // the vehicle the player sits in is destroyed (its blinking caption shows; the windows close)
            if ( yw->_userUnit && yw->_userUnit != yw->_userRobo )
            {
                bact_arg84 a;
                a.energy = -(yw->_userUnit->_energy + 100000);
                a.unit = NULL;
                yw->_userUnit->ModifyEnergy(&a);
            }
        }
        else if ( w == "f12" )
        {
            // a real F12 press through SDL (Send Feedback's default key)
            SDL_Event e;
            memset(&e, 0, sizeof(e));
            e.type = SDL_KEYDOWN;
            e.key.keysym.scancode = SDL_SCANCODE_F12;
            e.key.keysym.sym = SDLK_F12;
            SDL_PushEvent(&e);
            e.type = SDL_KEYUP;
            SDL_PushEvent(&e);
        }
        else if ( w == "snapb" )
            GFX::Engine.SaveScreenshot(fmt::sprintf("winat-%05d", frames));   // the frame on screen now
        else if ( w == "menuoff" )
        {
            if ( exit_menu.IsOpen() )
                ypaworld_func64__sub7__sub2__sub9(yw);
        }
        else if ( w == "confirmok" )
        {
            if ( lstvw2.IsOpen() )
            {
                yw->GuiWinClose(&lstvw2);   // as its OK button: the question's action (Restart: the mission again)
                dword_5BAF9C = 1;
            }
        }
        else if ( w == "cancel" )
        {
            if ( lstvw2.IsOpen() )
            {
                yw->GuiWinClose(&lstvw2);   // as its Cancel button
                dword_5BAF9C = 2;
            }
        }
        else if ( w == "close" )
        {
            yw->GuiWinClose(&squadron_manager);
            yw->GuiWinClose(&info_log);
        }
        else if ( w == "scroll" )
        {
            if ( squadron_manager.firstShownEntries + squadron_manager.shownEntries < squadron_manager.numEntries )
                squadron_manager.firstShownEntries++;
        }
        else if ( w == "select" )
        {
            NC_STACK_ypabact *next = NULL, *first = NULL;
            bool seen = false;
            for (NC_STACK_ypabact *b : squadron_manager.squads)
            {
                if ( !b || b == yw->_userRobo )
                    continue;
                if ( !first ) first = b;
                if ( seen ) { next = b; break; }
                if ( b->_commandID == yw->_activeCmdrID ) seen = true;
            }
            if ( !next ) next = first;
            if ( next )
                yw->_activeCmdrID = next->_commandID;
        }
        else if ( !w.compare(0, 5, "squad") )
        {
            NC_STACK_yparobo *robo = dynamic_cast<NC_STACK_yparobo *>(yw->_userRobo);
            const bool many = !w.compare(0, 6, "squads");
            const int n = std::max(1, std::min(24, atoi(w.c_str() + (many ? 6 : 5))));
            int vid = -1;
            if ( robo )
                for (NC_STACK_ypabact *k : robo->GetKidList())
                    if ( k && k->_bact_type != BACT_TYPES_GUN ) { vid = k->_vehicleID; break; }
            if ( robo && vid >= 0 )
                for (int i = 0; i < (many ? n : 1); i++)
                {
                    vec3d pos = robo->_position;
                    pos.x += 300.0 * ((i % 5) - 2);
                    pos.z += 300.0 * (i / 5 + 1);
                    robo->MakeSquad(std::vector<int>(many ? 2 : n, vid), pos, true);
                }
        }
        printf("[WIN_AT] mission frame %d: %s (finder %d,%d %dx%d, %d squads; log %d,%d %dx%d; screen %dx%d; host station at %.0f,%.0f)\n",
               frames, w.c_str(), squadron_manager.x, squadron_manager.y, squadron_manager.w, squadron_manager.h,
               (int)squadron_manager.numEntries, info_log.x, info_log.y, info_log.w, info_log.h, yw->_screenSize.x, yw->_screenSize.y,
               yw->_userRobo ? yw->_userRobo->_position.x : 0.0f, yw->_userRobo ? yw->_userRobo->_position.z : 0.0f);
    }
}
#endif


void NC_STACK_ypaworld::ypaworld_func64__sub7__sub6(TInputState *inpt)
{
    if ( DesktopMenu() )
    {
        DskDevAid(this);
        HelpDevAid(this);
        // TV mode's pad pointer while the menu holds the mission, and on the Settings page in a network game too
        // (the menu does not hold the mission there); the won question has its own keys
        NC_STACK_winp::SetPadPointer((yw_MenuHoldsMission(this) || (s_dskPage == LiveSettings::PAGE_LIVE && exit_menu.IsOpen())) &&
                                     s_dskPage != 2);
    }

    // a mission started from its won state: ask once, right away (save_safety.h)
    if ( DesktopMenu() && _askReplayNow && !_isNetGame && _levelInfo.State == TLevelInfo::STATE_PLAYING && sub_4C885C() != 3 )
    {
        _askReplayNow = false;
        WonOpenQuestion(this);
    }
    // the end of a training lesson (Newcomer::LessonGoalMet): at once, as soon as nothing else asks
    if ( DesktopMenu() && s_trainAskNow && !_isNetGame && _levelInfo.State == TLevelInfo::STATE_PLAYING && sub_4C885C() != 3 )
    {
        s_trainAskNow = false;
        TrainOpenQuestion(this);
    }
    if ( DesktopMenu() )
    {
        DskLayout(this); // the REPLAY FROM START row comes and goes with the mission
        WonDevAid(this);
        TrainDevAid(this);
        if ( s_dskPage == 2 && exit_menu.IsOpen() )
        {
            if ( s_trainQ )
                TrainKeys(this, inpt);
            else
                WonKeys(this, inpt);
        }
        DskLiveKeys(this, inpt);
    }

    if ( exit_menu.IsClosed() )
    {
#ifdef UA_VR_ENABLED
        if ( VRPause() && (s_vrPausePage || s_vrPauseDirty) )
            VRPauseClosed(this);
#endif
        if ( DesktopMenu() && (s_dskPage || s_dskDirty) )
            DskClosed(this);
        if ( _levelInfo.State != TLevelInfo::STATE_PLAYING )
        {
            if ( _levelInfo.State == TLevelInfo::STATE_SAVE )
            {
                yw_arg159 v18;
                v18.unit = 0;
                v18.Priority = 10;
                v18.txt = Locale::Text::Feedback(Locale::FEEDBACK_GAMESAVED);
                v18.MsgID = 0;

                ypaworld_func159(&v18);
            }

            _levelInfo.State = TLevelInfo::STATE_PLAYING;
        }
    }
    else
    {
        if ( _levelInfo.State != TLevelInfo::STATE_PAUSED )
        {
            _levelInfo.State = TLevelInfo::STATE_PAUSED;

            DskReadSaves(this);
        }
    }

    if ( ypaworld_func64__sub7__sub6__sub1() == &exit_menu )
    {
        int v7 = sub_4C885C();

        if ( v7 == 1 )
        {
            switch ( dword_5C8B78 )
            {
            case 8:
            {
                // a shared co-op host's Exit Mission is said by its END alone ("ended by the host"; the session goes on,
                // src/coop_flow_net.h): an exit message would read as the host leaving. Versus and a guest as before.
                const bool sharedHost = _isNetGame && CoopFlowNet::HostMayTransition(this);
                _levelInfo.State = TLevelInfo::STATE_ABORTED;

                if ( _isNetGame && !sharedHost )
                    NetSendExitMsg(1);

                break;
            }

            case 9:
                _levelInfo.State = TLevelInfo::STATE_SAVE;
                break;

            case 10:
                if ( _isNetGame && CoopFlowNet::HostMayTransition(this) )
                    CoopFlowNet::HostReturn(this);   // everyone back to the lobby
                else
                    _levelInfo.State = TLevelInfo::STATE_LOAD;
                break;

            case 11:
                if ( _isNetGame && CoopFlowNet::HostMayTransition(this) )
                    CoopFlowNet::HostRestart(this);   // this mission again for every seat
                else
                    _levelInfo.State = TLevelInfo::STATE_RESTART;
                break;

            case 13:
                _helpURL = _helpSavedURL;
                _helpSavedURL.clear();
                HelpPauseMission(this);
                break;

            case kConfirmReplay:
                WonReplayFresh(this, "menu row");
                break;

            case kConfirmRestart:
                // RESTART NOW: the mission is kept and comes back after the new start (look_switch.h)
                LookSwitch::RestartForLook(this);
                break;

            case kConfirmCoopSave:
                // the co-op host's save, taken in this frame (src/coop_save_net.h: nobody waits, the guests are told)
                CoopSaveNet::HostSave(this, "the in-mission menu");
                break;

            default:
                break;
            }

            dword_5BAF9C = 0;
        }
        else if ( v7 == 2 )
        {
            dword_5BAF9C = 0;
        }
    }

    if ( DesktopMenu() && s_trainPending >= 0 )
    {
        const int row = s_trainPending;
        s_trainPending = -1;
        if ( s_trainQ )
            TrainChoose(this, row, s_wonHow);
    }
    if ( DesktopMenu() && s_wonPending >= 0 )
    {
        const int row = s_wonPending;
        s_wonPending = -1;
        if ( row == WON_COUNT )
        {
            if ( exit_menu.IsOpen() )
                ypaworld_func64__sub7__sub2__sub9(this);
            WonReplayFresh(this, s_wonHow);
        }
        else
            WonChoose(this, row, s_wonHow);
    }

    if ( exit_menu.IsClosed() )
    {
        exit_menu.InputHandle(this, inpt);
    }
    else
    {
        TClickBoxInf *winpt = &inpt->ClickInf;

        int a2 = 0;
        int a4 = DskOffBits(this);
        // the main page leaves the rows that are off out (src/pause_menu.h): lay it out again when that changes
        if ( DesktopMenu() && !s_dskPage && (uint32_t)(a4 >> 8) != s_dskOff )
        {
            s_dskOff = (uint32_t)(a4 >> 8);
            DskLayout(this);
        }

        if ( inpt->ClickInf.selected_btn == &exit_menu )
        {
            if ( _GameShell )
            {
                if ( inpt->ClickInf.selected_btnID >= 8 )
                {
                    if ( winpt->flag & TClickBoxInf::FLAG_BTN_DOWN )
                        SFXEngine::SFXe.startSound(&_GameShell->samples1_info, 3);
                }
            }

            int selId = inpt->ClickInf.selected_btnID;
#ifdef UA_VR_ENABLED
            // menu: the settings page's rows and the main page's extra rows
            const int vid = selId;
            if ( VRPause() && vid >= 8 && (s_vrPausePage ? vid < 8 + VRPageRows(s_vrPausePage) : vid <= 18) && (s_vrPausePage || vid >= 13) )
            {
                if ( winpt->flag & (TClickBoxInf::FLAG_BTN_DOWN | TClickBoxInf::FLAG_BTN_HOLD) )
                    a2 |= 0x100 << (vid - 8);
                if ( winpt->flag & TClickBoxInf::FLAG_BTN_UP )
                {
                    if ( s_vrPausePage )
                        VRPauseSettingClick(this, vid);
                    else if ( vid == 13 )
                        VRPauseSetPage(this, 1);
                    else if ( vid == 14 )
                    {
                        s_vrPauseCard = !s_vrPauseCard;
                        fprintf(stderr, "UAVR pause: controls card %s\n", s_vrPauseCard ? "shown" : "hidden");
                    }
                    else if ( vid == 15 )
                        s_vrBugRef = StatsReportBug(); // docs/usage-stats.md, bug_report
                    else if ( vid == 16 && s_vrJoinRow && _isNetGame && JoinRunNet::MenuRowShown(this) )
                        JoinRunNet::MenuRowClicked(this);   // the host's switch; the row shows the new value
                    else if ( vid == 17 && s_vrCoopRow && _isNetGame && CoopDiag::MenuRowShown() )
                        CoopDiag::MenuRowClicked(this);     // the file on this computer; the message line says where
                    else if ( vid == 18 && s_vrSaveRow && _isNetGame && CoopSaveNet::MenuRowShown(this) )
                    {
                        // the host's co-op save: confirmed like the 1998 SAVE row
                        dword_5C8B78 = kConfirmCoopSave;
                        if ( sub_4C885C() != 3 )
                            GuiWinClose( &exit_menu );
                        sb_0x4c87fc( Locale::Text::Advanced(Locale::ADV_RLYSAVE), &exit_menu );
                    }
                }
                selId = -1; // handled: skip the original ids 8..12 below
            }
#endif
            // desktop: the controller page's rows and the main page's CONTROLLER SETTINGS, LOOK rows,
            // REPLAY FROM START; the won-mission question page (titles are not buttons)
            if ( DesktopMenu() && selId >= 8 && DskShown(selId) && (s_dskPage || selId >= 13) )
            {
                const bool off = (!s_dskPage && (a4 & (0x100 << (selId - 8)))) ||
                                 (s_dskPage == 2 && (selId == 8 + WON_TITLE || selId == 8 + WON_NOTE)) ||
                                 (s_dskPage == 2 && s_trainQ);   // the training question: the pointer rule below
                if ( !off && (winpt->flag & (TClickBoxInf::FLAG_BTN_DOWN | TClickBoxInf::FLAG_BTN_HOLD)) )
                    a2 |= 0x100 << (selId - 8);
                if ( !off && (winpt->flag & TClickBoxInf::FLAG_BTN_UP) )
                {
                    if ( s_dskPage == 1 )
                        DskSettingClick(this, selId);
                    else if ( s_dskPage == 2 )
                        WonChoose(this, selId - 8, "mouse");
                    else if ( s_dskPage == LiveSettings::PAGE_LIVE )
                        DskLiveClick(this, selId);
                    else if ( selId == 13 )
                        DskSetPage(this, 1);
                    else if ( selId == PauseMenu::ID_SETTINGS && UA_LIVE_SETTINGS && selId < 8 + kDskMainRows )
                        DskSetPage(this, LiveSettings::PAGE_LIVE);
                    else if ( selId == 16 )
                        LookSwitch::ToggleHint();
                    else if ( selId == 17 && _isNetGame && CoopSaveNet::MenuRowShown(this) )
                    {
                        // the co-op host's SAVE THE GAME: confirmed like the 1998 SAVE row
                        dword_5C8B78 = kConfirmCoopSave;
                        if ( sub_4C885C() != 3 )
                            GuiWinClose( &exit_menu );
                        sb_0x4c87fc( Locale::Text::Advanced(Locale::ADV_RLYSAVE), &exit_menu );
                    }
                    else if ( selId == 17 )
                    {
                        // KEEP THIS LOOK: saved now; the interface follows only after a restart: ask
                        if ( LookSwitch::KeepFromMenu(this) )
                            OpenRestartBox();
                        else
                            ypaworld_func64__sub7__sub2__sub9(this);
                    }
                    else if ( selId == PauseMenu::ID_FEEDBACK && selId < 8 + kDskMainRows )
                    {
                        // SEND FEEDBACK: the menu closes (not in the screenshot), then the box opens
                        ypaworld_func64__sub7__sub2__sub9(this);
                        ReportBox::Open(this, "menu");
                    }
                    else if ( selId == kDskReplayId && DskMainRows(this) > kDskMainRows )
                    {
                        // REPLAY FROM START: confirmed like the 1998 RESTART row
                        dword_5C8B78 = kConfirmReplay;
                        if ( sub_4C885C() != 3 )
                            GuiWinClose( &exit_menu );
                        sb_0x4c87fc( Locale::Text::Advanced(Locale::ADV_RLYREPLAY), &exit_menu );
                    }
                    else if ( selId == 15 && _isNetGame && JoinRunNet::MenuRowShown(this) )
                        JoinRunNet::MenuRowClicked(this);   // the host's switch; the menu stays open and shows the new value
                    else if ( selId == 14 && _isNetGame && CoopDiag::MenuRowShown() )
                    {
                        // the co-op diagnostics file on this computer; the menu closes so the message line saying where shows
                        CoopDiag::MenuRowClicked(this);
                        ypaworld_func64__sub7__sub2__sub9(this);
                    }
                    else
                    {
                        // LOOK / COMPARE SCREENSHOT: close the menu (it must not be in the picture), act next frame
                        LookSwitch::Request(selId == 14 ? LookSwitch::ACT_TOGGLE : LookSwitch::ACT_COMPARE);
                        ypaworld_func64__sub7__sub2__sub9(this);
                    }
                }
                selId = -1; // handled: skip the original ids 8..12 below
            }
            switch ( selId )
            {
            case 7:
                if ( winpt->flag & TClickBoxInf::FLAG_BTN_UP )
                    sub_449DE8(Locale::Text::Help(Locale::HELP_GAMEMENU));

                SetShowingTooltip(Locale::TIP_ONLINEHELP);
                break;

            case 8:
                if ( winpt->flag & (TClickBoxInf::FLAG_BTN_DOWN | TClickBoxInf::FLAG_BTN_HOLD) )
                    a2 |= 0x100;

                if ( winpt->flag & TClickBoxInf::FLAG_BTN_UP )
                {
                    dword_5C8B78 = 8;

                    if ( sub_4C885C() != 3 )
                        GuiWinClose( &exit_menu );

                    sb_0x4c87fc( Locale::Text::Advanced(Locale::ADV_RLYEXIT) , &exit_menu);
                }
                break;

            case 9:
                if ( !(a4 & 0x200) )
                {
                    if ( winpt->flag & (TClickBoxInf::FLAG_BTN_DOWN | TClickBoxInf::FLAG_BTN_HOLD) )
                        a2 |= 0x200;

                    if ( (winpt->flag & TClickBoxInf::FLAG_BTN_UP) && _isNetGame && CoopFlowNet::PauseAvailable(this) )
                    {
                        // the pause for everyone: asked at once (the host decides), the menu closes
                        CoopFlowNet::TogglePause(this);
                        ypaworld_func64__sub7__sub2__sub9(this);
                    }
                    else if ( winpt->flag & TClickBoxInf::FLAG_BTN_UP )
                    {
                        dword_5C8B78 = 9;

                        if ( sub_4C885C() != 3 )
                            GuiWinClose( &exit_menu );

                        sb_0x4c87fc( Locale::Text::Advanced(Locale::ADV_RLYSAVE) , &exit_menu);
                    }
                }
                break;

            case 10:
                if ( !(a4 & 0x400) )
                {
                    if ( winpt->flag & (TClickBoxInf::FLAG_BTN_DOWN | TClickBoxInf::FLAG_BTN_HOLD) )
                        a2 |= 0x400;

                    if ( winpt->flag & TClickBoxInf::FLAG_BTN_UP )
                    {
                        dword_5C8B78 = 10;

                        if ( sub_4C885C() != 3 )
                            GuiWinClose( &exit_menu );

                        sb_0x4c87fc( Locale::Text::Advanced(_isNetGame && CoopFlowNet::HostMayTransition(this) ? Locale::ADV_FLOW_ASK_RETURN
                                                                                                                : Locale::ADV_RLYLOAD), &exit_menu);
                    }
                }
                break;

            case 11:
                if ( !(a4 & 0x800) )
                {
                    if ( winpt->flag & (TClickBoxInf::FLAG_BTN_DOWN | TClickBoxInf::FLAG_BTN_HOLD) )
                        a2 |= 0x800;

                    if ( winpt->flag & TClickBoxInf::FLAG_BTN_UP )
                    {
                        dword_5C8B78 = 11;

                        if ( sub_4C885C() != 3 )
                            GuiWinClose( &exit_menu );

                        // a resumed saved game says that the restart starts the mission fresh and leaves the save as it is
                        sb_0x4c87fc(Locale::Text::Advanced(_isNetGame && CoopFlowNet::HostMayTransition(this)
                                                               ? (CoopSaveNet::ResumedMission() ? Locale::ADV_SAVE_ASK_RESTART : Locale::ADV_FLOW_ASK_RESTART)
                                                               : Locale::ADV_RLYRESTART), &exit_menu);
                    }
                }
                break;

            case 12:
                if ( winpt->flag & (TClickBoxInf::FLAG_BTN_DOWN | TClickBoxInf::FLAG_BTN_HOLD) )
                    a2 |= 0x1000;

                if ( winpt->flag & TClickBoxInf::FLAG_BTN_UP )
                    GuiWinClose( &exit_menu );

                break;

            default:
                break;
            }
        }
        if ( DesktopMenu() && s_dskPage == 2 && s_trainQ )
        {
            // the shared pointer rule (src/menu_pointer.h): moving onto a choice selects it, leaving keeps it, a click
            // acts on release over the row it was pressed on
            // (the choice under each of the frame's three positions: the press and the release each where they
            // happened, a fast click moves between them)
            auto rowAt = [](const Common::Point &p) {
                const int bx = p.x - exit_menu.x, by = p.y - exit_menu.y;
                if ( bx < 0 || by < 0 || bx >= exit_menu.w || by >= exit_menu.h )
                    return -1;
                for ( size_t i = 0; i < exit_menu.buttons.size(); i++ )
                {
                    const ButtonBox &b = exit_menu.buttons[i];
                    if ( bx >= b.x && bx < b.x + b.w && by >= b.y && by < b.y + b.h )
                        return TrainChoosable((int)i - 8) ? (int)i - 8 : -1;
                }
                return -1;
            };
            const MenuPointer::Frame f = MenuPointer::FromButtons(winpt->move.ScreenPos.x, winpt->move.ScreenPos.y,
                rowAt(winpt->move.ScreenPos), (winpt->flag & TClickBoxInf::FLAG_LM_HOLD) != 0,
                (winpt->flag & TClickBoxInf::FLAG_LM_DOWN) != 0, (winpt->flag & TClickBoxInf::FLAG_LM_UP) != 0,
                rowAt(winpt->ldw_pos.ScreenPos), rowAt(winpt->lup_pos.ScreenPos));
            const MenuPointer::Result r = MenuPointer::Step(&s_trainPtr, f);
            if ( r.select >= 0 )
                s_wonFocus = r.select;
            if ( r.activate >= 0 )
                TrainChoose(this, r.activate, "mouse");
        }
        if ( DesktopMenu() && s_dskPage == 2 && exit_menu.IsOpen() )
            a2 |= 0x100 << s_wonFocus; // the row Enter / A would choose
        exit_menu.InputHandle(this, inpt);
        exit_menu.Formate(this);

        ypaworld_func64__sub7__sub6__sub3(this, a2, a4);
    }
}




void sub_4C8534(NC_STACK_ypaworld *yw, CmdStream *cur, const std::string &a2)
{
    FontUA::store_u8(cur, 123);
    FontUA::store_u8(cur, 32);
    FontUA::store_u8(cur, 32);

    sub_451714(yw->_guiTiles[0], cur, a2, lstvw2.entryWidth - 2 * dword_5BAFA8, 32);

    FontUA::store_u8(cur, 32);
    FontUA::store_u8(cur, 32);
    FontUA::store_u8(cur, 125);

    FontUA::next_line(cur);
}

void ypaworld_func64__sub7__sub4__sub0__sub0(NC_STACK_ypaworld *yw, CmdStream *cur, int a3)
{
    FontUA::store_u8(cur, 123);
    FontUA::store_u8(cur, 32);
    FontUA::store_u8(cur, 32);

    int v8;

    if ( a3 & 0x100 )
    {
        FontUA::set_flag(cur, 0x10);
        v8 = 8;
    }
    else
    {
        v8 = 3;
    }

    FontUA::select_tileset(cur, v8);

    FontUA::store_u8(cur, 98);

    // RESTART NOW / LATER; when a translation does not fit the 1998 box's buttons, its own short OK / CANCEL (the
    // question above already says what OK does)
    const int capW = dword_5BAFA0 - 2 * yw->_fontBorderW;
    const bool restartBox = dword_5C8B78 == kConfirmRestart &&
                            yw->_guiTiles[v8]->GetWidth(Locale::Text::Advanced(Locale::ADV_RESTART_NOW)) <= capW &&
                            yw->_guiTiles[v8]->GetWidth(Locale::Text::Advanced(Locale::ADV_RESTART_LATER)) <= capW;
    sub_451714(yw->_guiTiles[v8], cur, restartBox ? Locale::Text::Advanced(Locale::ADV_RESTART_NOW) : Locale::Text::Common(Locale::CMN_OK),
               dword_5BAFA0 - 2 * yw->_fontBorderW, 32);

    FontUA::unset_flag(cur, 0x10);

    FontUA::store_u8(cur, 100);

    FontUA::select_tileset(cur, 0);

    FontUA::op10(cur, dword_5BAFA4);

    FontUA::store_u8(cur, 32);

    if ( a3 & 0x200 )
    {
        FontUA::set_flag(cur, 0x10);
        v8 = 8;
    }
    else
    {
        v8 = 3;
    }

    FontUA::select_tileset(cur, v8);

    FontUA::store_u8(cur, 98);

    sub_451714(yw->_guiTiles[v8], cur, restartBox ? Locale::Text::Advanced(Locale::ADV_RESTART_LATER) : Locale::Text::Common(Locale::CMN_CANCEL),
               dword_5BAFA0 - 2 * yw->_fontBorderW, 32);

    FontUA::unset_flag(cur, 0x10);

    FontUA::store_u8(cur, 100);

    FontUA::select_tileset(cur, 0);

    FontUA::store_u8(cur, 32);
    FontUA::store_u8(cur, 32);

    FontUA::store_u8(cur, 125);

    FontUA::next_line(cur);
}

void NC_STACK_ypaworld::ypaworld_func64__sub7__sub4__sub0(int a2)
{
    lstvw2.itemBlock.clear();
    lstvw2.ItemsPreLayout(this, &lstvw2.itemBlock, 0, "{ }");

    FontUA::set_txtColor(&lstvw2.itemBlock, _iniColors[60].r, _iniColors[60].g, _iniColors[60].b);

    sub_4C8534(this, &lstvw2.itemBlock, dword_5BAF98);
    sub_4C8534(this, &lstvw2.itemBlock, " ");

    FontUA::set_txtColor(&lstvw2.itemBlock, _iniColors[68].r, _iniColors[68].g, _iniColors[68].b);

    ypaworld_func64__sub7__sub4__sub0__sub0(this, &lstvw2.itemBlock, a2);
    lstvw2.ItemsPostLayout(this, &lstvw2.itemBlock, 0, "xyz");

    FontUA::set_end(&lstvw2.itemBlock);
}

void NC_STACK_ypaworld::ypaworld_func64__sub7__sub4(TInputState *inpt)
{
    if ( lstvw2.IsClosed() )
    {
        lstvw2.InputHandle(this, inpt);
    }
    else
    {
        TClickBoxInf *winpt = &inpt->ClickInf;

        int a1_1 = 0;

#ifdef UA_TEST_HOOKS
        // dev aid: UA_RESTART_ANSWER=now|later[:<frames>] answers RESTART NOW TO FINISH? after that many frames (60)
        static int restartAskFrames = 0;
        restartAskFrames = dword_5C8B78 == kConfirmRestart ? restartAskFrames + 1 : 0;
        const char *restartAns = getenv("UA_RESTART_ANSWER");
        if ( restartAns && restartAns[0] && restartAskFrames > 0 &&
             restartAskFrames >= (strchr(restartAns, ':') ? atoi(strchr(restartAns, ':') + 1) : 60) )
        {
            printf("[SEQ] dev aid: in-mission restart box answered %s\n", strncmp(restartAns, "now", 3) ? "later" : "now");
            GuiWinClose( &lstvw2 );
            dword_5BAF9C = strncmp(restartAns, "now", 3) ? 2 : 1;
            restartAskFrames = 0;
        }
        else
#endif
        if ( _kbdLastKeyHit == Input::KC_RETURN )
        {
            GuiWinClose( &lstvw2 );

            dword_5BAF9C = 1;

            inpt->KbdLastHit = Input::KC_NONE;
            inpt->KbdLastDown = Input::KC_NONE;
            inpt->HotKeyID = -1;
        }
        else if ( _kbdLastKeyHit == Input::KC_ESCAPE )
        {
            GuiWinClose( &lstvw2 );

            dword_5BAF9C = 2;

            inpt->KbdLastHit = Input::KC_NONE;
            inpt->KbdLastDown = Input::KC_NONE;
            inpt->HotKeyID = -1;
        }
        else if ( inpt->ClickInf.selected_btn == &lstvw2 )
        {
            if ( _GameShell )
            {
                if ( inpt->ClickInf.selected_btnID >= 8 )
                {
                    if ( winpt->flag & TClickBoxInf::FLAG_BTN_DOWN )
                        SFXEngine::SFXe.startSound(&_GameShell->samples1_info, 3);
                }
            }

            if ( winpt->selected_btnID == 8 )
            {
                if ( winpt->flag & (TClickBoxInf::FLAG_BTN_DOWN | TClickBoxInf::FLAG_BTN_HOLD) )
                    a1_1 = 0x100;

                if ( winpt->flag & TClickBoxInf::FLAG_BTN_UP )
                {
                    GuiWinClose( &lstvw2 );
                    dword_5BAF9C = 1;
                }
            }
            else if ( winpt->selected_btnID == 9 )
            {
                if ( winpt->flag & (TClickBoxInf::FLAG_BTN_DOWN | TClickBoxInf::FLAG_BTN_HOLD) )
                    a1_1 = 0x200;

                if ( winpt->flag & TClickBoxInf::FLAG_BTN_UP )
                {
                    GuiWinClose( &lstvw2 );
                    dword_5BAF9C = 2;
                }
            }
        }

        lstvw2.InputHandle(this, inpt);
        lstvw2.Formate(this);
        ypaworld_func64__sub7__sub4__sub0(a1_1);
    }
}


void NC_STACK_ypaworld::ypaworld_func64__sub7(TInputState *inpt)
{
    TClickBoxInf *winpt = &inpt->ClickInf;

    if ( _userUnit->_bact_type != BACT_TYPES_MISSLE )
    {
        if ( winpt->flag & TClickBoxInf::FLAG_OK )
        {
            for(GuiBaseList::iterator it = _guiActive.begin(); it != _guiActive.end(); it++)
            {
                GuiBase *llst = *it;

                if ( llst->flags & GuiBase::FLAG_WITH_ICON )
                {
                    if ( llst->flags & GuiBase::FLAG_ICONIFED )
                        llst->iconString[2] = 1;
                }

                if ( llst->flags & GuiBase::FLAG_WITH_CLOSE )
                {
                    if ( !( llst->flags & (GuiBase::FLAG_ICONIFED | GuiBase::FLAG_CLOSED) ) )
                        llst->flags &= ~GuiBase::FLAG_CLOSE_DOWN;
                }
            }

            if ( inpt->ClickInf.selected_btn )
            {
                GuiBase *v9 = (GuiBase *)inpt->ClickInf.selected_btn->pobject;
                if ( v9 )
                {
                    if ( v9->flags & 1 )
                    {
                        if ( winpt->flag & (TClickBoxInf::FLAG_BTN_DOWN | TClickBoxInf::FLAG_BTN_HOLD) )
                            v9->iconString[2] = 2;

                        if ( winpt->flag & TClickBoxInf::FLAG_BTN_UP )
                        {
                            v9->flags &= 0xFFFFFFFE;

                            Input::Engine.RemClickBox(&v9->iconBox);
                            Input::Engine.AddClickBoxFront(v9);

                            v9->Attach(_guiActive);
                        }
                    }
                    else
                    {
                        if ( winpt->flag & TClickBoxInf::FLAG_LM_DOWN )
                        {
                            Input::Engine.RemClickBox(v9);
                            Input::Engine.AddClickBoxFront(v9);

                            v9->Attach(_guiActive);
                        }

                        if ( v9->flags & 0x10 )
                        {
                            if ( winpt->selected_btnID == 0)
                            {
                                if ( winpt->flag & (TClickBoxInf::FLAG_BTN_DOWN | TClickBoxInf::FLAG_BTN_HOLD) )
                                    v9->flags |= 0x40;

                                if ( winpt->flag & TClickBoxInf::FLAG_BTN_DOWN )
                                {
                                    if ( _GameShell )
                                        SFXEngine::SFXe.startSound(&_GameShell->samples1_info, 3);
                                }

                                if ( winpt->flag & TClickBoxInf::FLAG_BTN_UP )
                                {
                                    Input::Engine.RemClickBox(v9);

                                    if ( v9->flags & 4 )
                                    {
                                        Input::Engine.AddClickBoxFront(&v9->iconBox);

                                        v9->flags |= 1;
                                    }
                                    else
                                    {
                                        v9->flags |= 0x20;
                                    }

                                    v9->Attach(_guiActive);
                                }
                            }
                        }

                        if ( v9->flags & 8 )
                        {
                            if ( winpt->flag & TClickBoxInf::FLAG_BTN_DOWN )
                            {
                                if ( winpt->selected_btnID == 1 )
                                {
                                    _guiDragDefaultMouse = true;
                                    _guiDragElement = v9;
                                    _guiDragging = true;
                                    _guiDragPos.x = winpt->ldw_pos.BoxPos.x;
                                    _guiDragPos.y = winpt->ldw_pos.BoxPos.y;
                                }
                            }
                        }
                    }
                }
            }

            if ( _guiDragging )
            {
                if ( winpt->flag & TClickBoxInf::FLAG_LM_HOLD )
                {
                    int v13 = winpt->move.ScreenPos.x - _guiDragPos.x;
                    int v15 = winpt->move.ScreenPos.y - _guiDragPos.y;

                    // the bounds GuiList::SetRect keeps (src/gui_place.h): never above or left of the screen
                    GuiPlace::Clamp(_screenSize.x, _screenSize.y, _upScreenBorder, _downScreenBorder,
                                    _guiDragElement->w, _guiDragElement->h, v13, v15);

                    _guiDragElement->y = v15;
                    _guiDragElement->x = v13;

                    int16_t tmp = v13 - (_screenSize.x / 2);
                    _guiDragElement->cmdCommands[5] = (tmp >>  8) & 0xFF ; //HACKY UPDATE!
                    _guiDragElement->cmdCommands[6] = tmp & 0xFF ;

                    tmp = v15 - (_screenSize.y / 2); 
                    _guiDragElement->cmdCommands[9] = (tmp >>  8) & 0xFF ; //HACKY UPDATE!
                    _guiDragElement->cmdCommands[10] = tmp & 0xFF ;
                }
            }

            if ( _guiDragging )
            {
                if ( !(winpt->flag & TClickBoxInf::FLAG_LM_HOLD) )
                {
                    _guiDragDefaultMouse = false;
                    _guiDragging = false;
                }
            }

            if ( _isNetGame )
                ypaworld_func64__sub7__sub5(this, inpt);

            ypaworld_func64__sub7__sub4(inpt);
            ypaworld_func64__sub7__sub6(inpt);
            RoboMap_InputHandle(this, inpt);
            SquadManager_InputHandle(inpt);
            ypaworld_func64__sub7__sub0(this, inpt);
            ypaworld_func64__sub7__sub7(this, inpt);
        }
        ypaworld_func64__sub7__sub2(this, inpt);
    }
}










NC_STACK_ypabact * NC_STACK_ypaworld::GetLastMsgSender()
{
    if ( !info_log.field_255C )
        return NULL;

    for (NC_STACK_ypabact *comm : _cmdrsRemap)
    {
        NC_STACK_ypabact *found = NULL;
        
        if ( info_log.field_255C == comm->_gid )
        {
            found = comm;
        }
        else
        {
            for (NC_STACK_ypabact *bact : comm->_kidList)
            {
                if ( bact->_status != BACT_STATUS_DEAD && 
                     bact->_status != BACT_STATUS_CREATE && 
                     bact->_status != BACT_STATUS_BEAM && 
                     bact->_gid == info_log.field_255C )
                {
                    found = bact;
                    break;
                }
            }
        }

        if (found)
        {
            if ( (_timeStamp - info_log.field_2560) > 10000 )
                return NULL;
            
            return found;
        }
    }

    return NULL;
}

bool sub_4C3E34(NC_STACK_ypabact* const &a1, NC_STACK_ypabact* const &a2)
{
    return (a1->_commandID & 0xFFFFFF) < (a2->_commandID & 0xFFFFFF);
}


void NC_STACK_ypaworld::sub_4C40AC()
{
    _cmdrsRemap.clear();
    _cmdrsRemap.reserve(128);
    if ( _userRobo )
    {
        for ( NC_STACK_ypabact * &bact : _userRobo->GetKidList())
        {
            if (bact->_status != BACT_STATUS_DEAD && bact->_status != BACT_STATUS_BEAM && bact->_bact_type != BACT_TYPES_GUN)
                _cmdrsRemap.push_back(bact);
        }
    }

    std::sort(_cmdrsRemap.begin(), _cmdrsRemap.end(), sub_4C3E34);

    if ( !_cmdrsRemap.empty() )
    {
        bool selected = false;
        if (_cmdrIdToSelect != -1)
        {
            for (size_t i = 0; i < _cmdrsRemap.size(); i++)
            {
                if (_cmdrIdToSelect == (int32_t)_cmdrsRemap[i]->_commandID)
                {
                    _activeCmdrRemapIndex = i;
                    _activeCmdrID = _cmdrIdToSelect;
                    selected = true;
                    break;
                }
            }     
        }
        
        if (!selected)
        {
            if ( _activeCmdrID == 0 )
            {
                // a shared-station guest's New Squad in flight: not the newest existing squad (src/remote_orders.h)
                if ( (bzda.field_1D0 & 6) && !RemoteOrders::GuestHoldsAutoPick() )
                {
                    _activeCmdrID = _cmdrsRemap.back()->_commandID;
                    _activeCmdrRemapIndex = _cmdrsRemap.size() - 1;
                }
            }
            else
            {
                _activeCmdrRemapIndex = -1;

                for (size_t i = 0; i < _cmdrsRemap.size(); i++)
                {
                    if (_activeCmdrID == _cmdrsRemap[i]->_commandID)
                    {
                        _activeCmdrRemapIndex = i;
                        break;
                    }
                }                
            }
        }
    }
    else
    {
        _activeCmdrRemapIndex = -1;
    }
    
    _cmdrIdToSelect = -1;

    // a kept index (no squad id to look up) can point past the end of the rebuilt, shorter list
    _activeCmdrRemapIndex = SquadIndex::Normalize(_activeCmdrRemapIndex, _cmdrsRemap.size());

    if ( _activeCmdrRemapIndex == -1 )
    {
        _activeCmdrKidsCount = 0;
    }
    else
    {
        _activeCmdrKidsCount = 0;
        for ( NC_STACK_ypabact* &bact : ActiveCmdr()->_kidList )
        {
            if (bact->_status != BACT_STATUS_DEAD && bact->_status != BACT_STATUS_BEAM && bact->_bact_type != BACT_TYPES_GUN)
                _activeCmdrKidsCount++;
        }
    }
    _lastMsgSender = GetLastMsgSender();
}

void ypaworld_func64__sub14(NC_STACK_ypaworld *yw)
{
    if ( robo_map.IsOpen() )
    {
        sub_4C157C(yw);
        sub_4C1814(yw, robo_map.field_1CC - robo_map.field_244, robo_map.field_1D2);
        sub_4C0C00(yw);
        sub_4C0FEC(yw);
        sub_4C1214(yw);
        MapRoboUpdateMapInt(yw);
    }
}

void ypaworld_func64__sub8(NC_STACK_ypaworld *yw)
{
    if ( robo_map.IsOpen() )
    {
        if ( !(robo_map.field_1E8 & 0x16) && robo_map.field_1ED == 1 )
        {
            if ( yw->_viewerBact )
            {
                robo_map.field_1D8 = yw->_viewerBact->_position.x;
                robo_map.field_1DC = yw->_viewerBact->_position.z;

                sub_4C1814(yw, robo_map.field_1CC - robo_map.field_244, robo_map.field_1D2);
            }
        }
        robo_map.field_1E8 &= 0xFFFFFF1F;
    }
}



int sub_4C3C88(const void *a1, const void *a2)
{
    uint8_t aa1 = *(const uint8_t *)a1;
    uint8_t aa2 = *(const uint8_t *)a2;

    const World::TVhclProto &v4 = dword_5BAA60->_vhclProtos[aa1];
    const World::TVhclProto &v5 = dword_5BAA60->_vhclProtos[aa2];

    int v7, v8;

    switch ( v4.model_id )
    {
    case BACT_TYPES_BACT:
        v7 = 1;
        break;

    case BACT_TYPES_TANK:
    case BACT_TYPES_CAR:
        v7 = 0;
        break;

    case BACT_TYPES_ROBO:
        v7 = 5;
        break;

    case BACT_TYPES_FLYER:
        v7 = 2;
        break;

    case BACT_TYPES_UFO:
        v7 = 3;
        break;

    case BACT_TYPES_GUN:
        v7 = 4;
        break;

    case BACT_TYPES_MISSLE:
    case BACT_TYPES_ZEPP:
        v7 = 10;
        break;

    default:
        v7 = 0;
        break;
    }

    switch ( v5.model_id )
    {
    case BACT_TYPES_BACT:
        v8 = 1;
        break;

    case BACT_TYPES_TANK:
    case BACT_TYPES_CAR:
        v8 = 0;
        break;

    case BACT_TYPES_ROBO:
        v8 = 5;
        break;

    case BACT_TYPES_FLYER:
        v8 = 2;
        break;

    case BACT_TYPES_UFO:
        v8 = 3;
        break;

    case BACT_TYPES_GUN:
        v8 = 4;
        break;

    case BACT_TYPES_MISSLE:
    case BACT_TYPES_ZEPP:
        v8 = 10;
        break;

    default:
        v8 = 0;
        break;
    }

    if ( v7 < v8 )
        return -1;
    else if ( v7 > v8)
        return 1;
    else if ( v7 == v8 )
    {
        if ( v4.energy > v5.energy )
            return 1;
        else if (v4.energy < v5.energy)
            return -1;
    }

    return 0;
}

void ypaworld_func64__sub16(NC_STACK_ypaworld *yw)
{
    int v6 = 0;

    if ( yw->_userRobo )
        v6 = 1 << yw->_userRobo->_owner;

    int v3 = 0;
    int i = 0;
    for (World::TVhclProto &proto : yw->_vhclProtos)
    {
        if ( v6 & proto.disable_enable_bitmask )
        {
            bzda.field_2DC[v3] = i;
            v3++;
        }
        i++;
    }

    bzda.field_8E0 = v3;

    dword_5BAA60 = yw;

    qsort(bzda.field_2DC, v3, 1, sub_4C3C88);

    if ( !v3 )
    {
        bzda.field_8EC = -1;
    }
    else
    {
        if ( v3 == 1 )
        {
            bzda.field_8EC = 0;
        }
        else if ( v3 <= bzda.field_8EC )
        {
            bzda.field_8EC = v3 - 1;
        }
    }
}

int sub_4C3D6C(const void *a1, const void *a2)
{

    uint8_t aa1 = *(const uint8_t *)a1;
    uint8_t aa2 = *(const uint8_t *)a2;

    World::TBuildingProto *v3 = &dword_5BAA60->_buildProtos[aa1];
    World::TBuildingProto *v4 = &dword_5BAA60->_buildProtos[aa2];

    int v6, v8;

    if ( v3->ModelID == 1 )
        v6 = 0;
    else if ( v3->ModelID == 2 )
        v6 = 2;
    else if ( v3->ModelID == 3 )
        v6 = 1;
    else
        v6 = 10;

    if ( v4->ModelID == 1 )
        v8 = 0;
    else if ( v4->ModelID == 2 )
        v8 = 2;
    else if ( v4->ModelID == 3 )
        v8 = 1;
    else
        v8 = 10;

    if ( v6 >= v8 )
    {
        if ( v6 <= v8 )
        {
            if ( v3->Energy >= v4->Energy )
                return v3->Energy > v4->Energy;
            else
                return -1;
        }
        else
        {
            return 1;
        }
    }
    else
    {
        return -1;
    }
    return 0;
}


void ypaworld_func64__sub17(NC_STACK_ypaworld *yw)
{
    int v6 = 0;

    if ( yw->_userRobo )
        v6 = 1 << yw->_userRobo->_owner;

    int v3 = 0;

    int i = 0;
    for (const World::TBuildingProto &proto : yw->_buildProtos)
    {
        if ( v6 & proto.EnableMask )
        {
            bzda.field_3DC[v3] = i;
            v3++;
        }
        i++;
    }

    bzda.field_8E4 = v3;

    dword_5BAA60 = yw;

    qsort(bzda.field_3DC, v3, 1, sub_4C3D6C);

    if ( !v3 )
    {
        bzda.field_8F4 = -1;
    }
    else
    {
        if ( v3 == 1 )
        {
            bzda.field_8F4 = 0;
        }
        else if ( v3 <= bzda.field_8F4 )
        {
            bzda.field_8F4 = v3 - 1;
        }
    }
}

void ypaworld_func64__sub15(NC_STACK_ypaworld *yw)
{
    NC_STACK_yparobo *robo = dynamic_cast<NC_STACK_yparobo *>(yw->_userRobo);

    int v4 = 0;
    int i = 0;

    for(World::TRoboGun &gun : robo->GetGuns())
    {
        if ( gun.gun_obj )
        {
            bzda.field_1DC[v4] = i;

            if ( gun.gun_obj == yw->_userUnit )
                bzda.field_8F0 = v4;

            v4++;
        }
        i++;
    }

    bzda.field_8DC = v4;

    if ( !v4 )
    {
        bzda.field_8F0 = -1;
    }
    else
    {
        if ( v4 == 1 )
        {
            bzda.field_8F0 = 0;
        }
        else if ( v4 <= bzda.field_8F0 )
        {
            bzda.field_8F0 = v4 - 1;
        }
    }
}

void NC_STACK_ypaworld::VoiceMessagePlayFile(const std::string &flname, NC_STACK_ypabact *unit, int priority)
{
    _voiceMessage.Reset();

    std::string oldRsrc = Common::Env.SetPrefix("rsrc", "data:");

    std::string filename = "sounds/speech/";
    std::string locName = Locale::Text::GetLocaleName();

    if ( !locName.empty() )
        filename += locName + "/";
    else
        filename += "language/";

    filename += flname;

    if ( !uaFileExist("rsrc:" + filename) )
    {
        filename = "sounds/speech/language/";
        filename += flname;
    }

    NC_STACK_wav *v23 = Nucleus::CInit<NC_STACK_wav>( {{NC_STACK_rsrc::RSRC_ATT_NAME, filename}} );

    Common::Env.SetPrefix("rsrc", oldRsrc);

    if ( CoopTactical::g_voiceWatch )
        CoopTactical::NoteVoice(filename, v23 != NULL);   // a shared guest's relayed station message (logged)

    if ( v23 )
    {        
        _voiceMessage.Carrier.Sounds[0].Pitch = 0;
        _voiceMessage.Carrier.Sounds[0].Volume = priority + 500;

        if ( v23 )
            _voiceMessage.Carrier.Sounds[0].PSample = v23->GetSampleData();
        else
            _voiceMessage.Carrier.Sounds[0].PSample = NULL;

        _voiceMessage.Priority = priority;
        _voiceMessage.Sample = v23;
        _voiceMessage.Unit = unit;
#ifdef UA_VR_ENABLED
        VRRadio::VoiceStarted(this, unit); // directional radio
#endif

        VoiceMessageCalcPositionToUnit();

        _voiceMessage.Carrier.Vector = _userUnit->_fly_dir * _userUnit->_fly_dir_length;
        SFXEngine::SFXe.startSound(&_voiceMessage.Carrier, 0);
    }
}
void NC_STACK_ypaworld::VoiceMessagePlayMsg(NC_STACK_ypabact *unit, int priority, int msgID)
{
    if ( _voiceMessage.Priority < 0 || _voiceMessage.Priority < priority )
    {

        struct TMsgVals
        {
            int v1 = 0;
            int type = 0;
            int v3 = 0;
            int v4 = 0;
            int num = 0;
            
            TMsgVals() {};
            
            TMsgVals(int p1, int t, int p2, int p3, int n)
            : v1(p1), type(t), v3(p2), v4(p3), num(n) {};
            
        } msgvals;

        switch ( msgID )
        {
        case 1:
            msgvals = TMsgVals(1, 0, 1, 2, 2);
            break;
        case 5:
            msgvals = TMsgVals(1, 0, 3, 2, 2);
            break;
        case 6:
            msgvals = TMsgVals(1, 0, 2, 3, 1);
            break;
        case 7:
            msgvals = TMsgVals(1, 0, 2, 2, 2);
            break;
        case 8:
            msgvals = TMsgVals(1, 0, 2, 6, 2);
            break;
        case 9:
            msgvals = TMsgVals(1, 0, 2, 5, 1);
            break;
        case 10:
            msgvals = TMsgVals(1, 0, 2, 1, 1);
            break;
        case 11:
            msgvals = TMsgVals(1, 0, 3, 3, 1);
            break;
        case 12:
            msgvals = TMsgVals(2, 1, 2, 6, 2);
            break;
        case 13:
            msgvals = TMsgVals(2, 1, 2, 1, 1);
            break;
        case 14:
            msgvals = TMsgVals(1, 0, 1, 1, 2);
            break;
        case 15:
            msgvals = TMsgVals(1, 0, 1, 3, 2);
            break;
        case 16:
            msgvals = TMsgVals(1, 0, 1, 4, 2);
            break;
        case 17:
            msgvals = TMsgVals(1, 0, 1, 5, 1);
            break;
        case 18:
            msgvals = TMsgVals(1, 0, 2, 4, 1);
            break;
        case 19:
            msgvals = TMsgVals(1, 0, 3, 1, 1);
            break;
        case 22:
            msgvals = TMsgVals(1, 0, 1, 6, 1);
            break;
        case 23:
            msgvals = TMsgVals(2, 1, 1, 1, 1);
            break;
        case 24:
            msgvals = TMsgVals(2, 1, 1, 2, 1);
            break;
        case 25:
            msgvals = TMsgVals(2, 1, 1, 3, 1);
            break;
        case 26:
            msgvals = TMsgVals(2, 1, 1, 4, 1);
            break;
        case 27:
            msgvals = TMsgVals(2, 1, 1, 5, 1);
            break;
        case 28:
            msgvals = TMsgVals(2, 1, 1, 6, 1);
            break;
        case 29:
            msgvals = TMsgVals(2, 1, 1, 7, 1);
            break;
        case 30:
            msgvals = TMsgVals(2, 1, 1, 8, 1);
            break;
        case 31:
            msgvals = TMsgVals(2, 2, 1, 8, 1);
            break;
        case 32:
            msgvals = TMsgVals(2, 3, 1, 8, 1);
            break;
        case 33:
            msgvals = TMsgVals(2, 1, 1, 9, 1);
            break;
        case 34:
            msgvals = TMsgVals(2, 2, 1, 9, 1);
            break;
        case 35:
            msgvals = TMsgVals(2, 3, 1, 9, 1);
            break;
        case 36:
            msgvals = TMsgVals(2, 1, 1, 10, 1);
            break;
        case 37:
            msgvals = TMsgVals(2, 2, 1, 10, 1);
            break;
        case 38:
            msgvals = TMsgVals(2, 3, 1, 10, 1);
            break;
        case 39:
            msgvals = TMsgVals(3, 0, 1, 7, 1);
            break;
        case 40:
            msgvals = TMsgVals(2, 1, 2, 3, 1);
            break;
        case 41:
            msgvals = TMsgVals(2, 1, 2, 4, 2);
            break;
        case 42:
            msgvals = TMsgVals(2, 1, 2, 5, 2);
            break;
        case 43:
            msgvals = TMsgVals(2, 1, 2, 7, 3);
            break;
        case 44:
            msgvals = TMsgVals(2, 1, 2, 8, 2);
            break;
        case 45:
            msgvals = TMsgVals(1, 0, 3, 4, 1);
            if ( !unit )
                return;
            break;
        case 46:
            msgvals = TMsgVals(2, 4, 1, 1, 1);
            break;
        case 47:
            msgvals = TMsgVals(3, 0, 0, 1, 1);
            priority++;
            break;
        case 48:
            msgvals = TMsgVals(3, 0, 0, 2, 2);
            priority += 2;
            break;
        case 49:
            msgvals = TMsgVals(3, 0, 0, 3, 3);
            priority += 3;
            break;
        case 50:
            msgvals = TMsgVals(3, 0, 0, 5, 1);
            priority++;
            break;
        case 51:
            msgvals = TMsgVals(3, 0, 0, 7, 1);
            priority += 3;
            break;
        case 52:
            msgvals = TMsgVals(3, 0, 0, 8, 1);
            priority += 4;
            break;
        case 53:
            msgvals = TMsgVals(3, 0, 0, 9, 1);
            priority += 5;
            break;
        case 54:
            msgvals = TMsgVals(3, 0, 1, 1, 1);
            priority++;
            break;
        case 55:
            msgvals = TMsgVals(3, 0, 1, 2, 1);
            priority += 2;
            break;
        case 56:
            msgvals = TMsgVals(3, 0, 1, 3, 1);
            priority += 3;
            break;
        case 59:
            msgvals = TMsgVals(3, 0, 1, 8, 1);
            priority++;
            break;
        case 60:
            msgvals = TMsgVals(3, 0, 0, 4, 1);
            priority += 4;
            break;
        case 61:
            msgvals = TMsgVals(3, 0, 1, 0, 1);
            priority += 6;
            break;
        case 63:
            msgvals = TMsgVals(3, 0, 3, 0, 1);
            priority += 13;
            break;
        case 64:
            msgvals = TMsgVals(3, 0, 0, 6, 1);
            priority += 2;
            break;
        case 65:
            msgvals = TMsgVals(3, 0, 1, 4, 1);
            priority += 4;
            break;
        case 66:
            msgvals = TMsgVals(3, 0, 1, 6, 1);
            priority += 5;
            break;
        case 67:
            msgvals = TMsgVals(2, 1, 1, 11, 1);
            break;
        case 68:
            msgvals = TMsgVals(2, 2, 1, 8, 1);
            break;
        case 69:
            msgvals = TMsgVals(2, 3, 1, 8, 1);
            break;
        case 70:
            msgvals = TMsgVals(2, 4, 1, 5, 1);
            break;
        case 71:
            msgvals = TMsgVals(2, 4, 1, 8, 1);
            break;
        case 72:
            msgvals = TMsgVals(2, 4, 1, 6, 1);
            break;
        case 73:
            msgvals = TMsgVals(2, 4, 1, 7, 1);
            break;
        case 74:
            msgvals = TMsgVals(2, 4, 1, 9, 1);
            break;
        case 75:
            msgvals = TMsgVals(2, 4, 1, 12, 1);
            break;
        case 76:
            msgvals = TMsgVals(2, 4, 1, 10, 1);
            break;
        case 77:
            msgvals = TMsgVals(2, 4, 1, 11, 1);
            break;
        case 78:
            msgvals = TMsgVals(2, 1, 1, 12, 1);
            break;
        case 79:
            msgvals = TMsgVals(2, 4, 1, 2, 1);
            break;
        case 80:
            msgvals = TMsgVals(2, 1, 1, 13, 1);
            break;
        case 81:
            msgvals = TMsgVals(2, 4, 1, 3, 1);
            break;
        case 82:
            msgvals = TMsgVals(2, 4, 1, 4, 1);
            break;
        case 83:
            msgvals = TMsgVals(2, 5, 1, 2, 1);
            break;
        case 84:
            msgvals = TMsgVals(2, 5, 1, 1, 1);
            break;
        case 85:
            msgvals = TMsgVals(2, 5, 1, 3, 1);
            break;
        case 86:
            msgvals = TMsgVals(2, 5, 1, 4, 1);
            break;
        case 87:
            msgvals = TMsgVals(2, 5, 1, 7, 1);
            break;
        case 88:
            msgvals = TMsgVals(2, 5, 1, 6, 1);
            break;
        case 89:
            msgvals = TMsgVals(2, 5, 1, 8, 1);
            break;
        case 90:
            msgvals = TMsgVals(2, 5, 1, 9, 1);
            break;
        case 91:
            msgvals = TMsgVals(2, 5, 1, 5, 1);
            break;
        case 92:
            msgvals = TMsgVals(2, 5, 1, 10, 1);
            break;
        case 93:
            msgvals = TMsgVals(4, 1, 1, 1, 1);
            break;
        case 94:
            msgvals = TMsgVals(3, 0, 1, 9, 1);
            priority += 2;
            break;
        case 95:
            msgvals = TMsgVals(3, 0, 2, 0, 1);
            priority += 3;
            break;
        case 96:
            msgvals = TMsgVals(3, 0, 2, 1, 1);
            priority += 4;
            break;
        case 97:
            msgvals = TMsgVals(3, 0, 2, 2, 1);
            priority += 5;
            break;
        case 98:
            msgvals = TMsgVals(3, 0, 2, 3, 1);
            priority += 6;
            break;
        case 99:
            msgvals = TMsgVals(3, 0, 2, 4, 1);
            priority += 7;
            break;
        case 100:
            msgvals = TMsgVals(3, 0, 2, 5, 1);
            priority += 8;
            break;
        case 101:
            msgvals = TMsgVals(3, 0, 2, 6, 1);
            priority += 9;
            break;
        case 102:
            msgvals = TMsgVals(3, 0, 2, 7, 1);
            priority += 10;
            break;
        case 103:
            msgvals = TMsgVals(3, 0, 2, 8, 1);
            priority += 11;
            break;
        case 104:
            msgvals = TMsgVals(3, 0, 2, 9, 1);
            priority += 12;
            break;
        
        default:
            break;
        }
        
        if ( msgvals.v1 )
        {
            if ( !unit )
                unit = _userRobo;
            // no unit to speak for and no player Host Station (a level taken down while a saved game is refused
            // half-read): no voice line
            if ( !unit && msgvals.v1 == 1 )
                return;
            
            int vo_type = msgvals.type;

            if ( msgvals.v1 == 1 )
            {
                vo_type = _vhclProtos[unit->_vehicleID].vo_type;

                if ( !vo_type )
                    vo_type = 11;
            }

            int v16 = 1;
            
            if ( msgvals.num > 1 )
                v16 = rand() % msgvals.num + 1;

            VoiceMessagePlayFile(fmt::sprintf("%x%x%x%x%x.wav", msgvals.v1, vo_type, msgvals.v3, msgvals.v4, v16), unit, priority);
        }
    }
}

void sb_0x4d7c08__sub0__sub0(NC_STACK_ypaworld *yw)
{
    Teammate::DrawChat(yw); // the in-mission chat line (src/teammate_link.h): nothing unless it is open

    CmdStream buf;
    buf.reserve(1024);

    if ( yw->_isNetGame )
    {
        if ( yw->_netEvent.EventType )
        {
            uint32_t timeDelay;
            std::string str;
            
            if ( yw->_netEvent.EventType == 1 )
            {
                str = Locale::Text::Advanced(Locale::ADV_VICTORY);
                timeDelay = 40000;
            }
            else if ( yw->_netEvent.EventType > 1 && yw->_netEvent.EventType <= 4 )
            {
                str = fmt::sprintf( Locale::Text::Advanced(Locale::ADV_DEFEATED) , yw->_netEvent.PlayerName);

                timeDelay = 20000;
            }
            else
            {
                timeDelay = 0;
            }

            if ( !str.empty() && yw->_timeStamp - yw->_netEvent.TimeStamp < timeDelay )
            {
                if ( yw->_timeStamp / 300 & 1 )
                {
                    FontUA::select_tileset(&buf, 15);
                    FontUA::set_xpos(&buf, 0);
                    FontUA::set_ypos(&buf, yw->_screenSize.y / 3);

                    FontUA::set_txtColor(&buf, 255, 255, 255);

                    FontUA::FormateCenteredSkipableItem(yw->_guiTiles[15], &buf, str, yw->_screenSize.x);
                }
            }
            else
            {
                yw->_netEvent.EventType = 0;
            }
        }
    }

    s_msgLinesBox = DisplayLayout::Box();   // no lines drawn (yet) this frame
    if ( sb_0x4d7c08__sub0__sub0__sub0(yw) )
        return;

    int v10;

    if ( info_log.field_254 <= info_log.msg_count )
        v10 = info_log.msg_count - info_log.field_254;
    else
        v10 = info_log.msg_count + 64 - info_log.field_254;

    if ( v10 > 10 )
        v10 = 10;

    FontUA::select_tileset(&buf, 15);
    // the lines start under the top bar at x 16 (1998); an open Map / Squadron / Messages window there would
    // have them drawn over its title and contents: they go right of it (or below it) instead. Not in VR (its
    // panel layout is its own).
    int tickX = 16, tickY = up_panel.field_1CC + yw->_fontH / 2;
#ifdef UA_VR_ENABLED
    if ( !VR::Active() && !GFX::Engine.VRMode() )
#else
    if ( !GFX::Engine.VRMode() )
#endif
    {
        DisplayLayout::Box wins[3];
        const int n = yw_OpenHudWindows(wins, 3);
        if ( n > 0 )
        {
            // the lines' real size: the widest of the messages shown and one row each
            int rows = 0, widest = 0;
            for (int k = 0, i = (info_log.msg_count - v10 + 64) % 64; k <= v10; k++, i = (i + 1) % 64)
                if ( info_log.msgs[i].field_8 > 0 )
                {
                    rows++;
                    widest = std::max(widest, (int)yw->_guiTiles[15]->GetWidth(info_log.msgs[i].txt));
                }
            DisplayLayout::Box spot;
            const DisplayLayout::Box area(0, tickY, yw->_screenSize.x, yw->_screenSize.y - yw->_downScreenBorder - tickY);
            // no clear spot: the 1998 place
            if ( rows > 0 && DisplayFit::PlaceBox(DisplayLayout::Box(16, tickY, widest, rows * yw->_fontH), area, wins, n,
                                                  yw->_fontH / 2 + 2, &spot) )
            {
                tickX = spot.x;
                tickY = spot.y;
            }
        }
    }
    if ( yw_ShowFps() || Newcomer::Active() || LookSwitch::HintVisible() )
    {
        // where the lines go this frame, as drawn (the cards, drawn later this frame, keep clear of them; the frame
        // rate, drawn before them, next frame)
        int rows = 0, widest = 0;
        for (int k = 0, i = (info_log.msg_count - v10 + 64) % 64; k <= v10; k++, i = (i + 1) % 64)
            if ( info_log.msgs[i].field_8 > 0 )
            {
                rows++;
                const int tw = GFX::Engine.TextWidth(info_log.msgs[i].txt);
                widest = std::max(widest, tw >= 0 ? tw : (int)yw->_guiTiles[15]->GetWidth(info_log.msgs[i].txt));
            }
        if ( rows > 0 )
        {
            s_msgLinesBox = DisplayLayout::Box(tickX, tickY, widest, rows * yw->_fontH);
            s_msgLinesFrame = s_cardFrame;
        }
    }
    FontUA::set_ypos(&buf, tickY);


    int v11 = (info_log.msg_count - v10) % 64;

    if ( v11 < 0 )
        v11 += 64;

    int v28 = 0;
    int v27 = 0;

    while ( 1 )
    {
        if ( v11 >= 64 )
            v11 = 0;

        inflog_msg *v14 = &info_log.msgs[v11];

        if ( v14->field_8 > 0 )
        {
            if ( !v27 )
            {
                v27 = 1;

                int v15;

                if ( v11 > info_log.msg_count )
                    v15 = info_log.msg_count + 64 - v11;
                else
                    v15 = info_log.msg_count - v11;

                v15 = (v15 + 1) / 2;

                if ( !v15 )
                    v15 = 1;

                v14->field_8 -= yw->_frameTime * v15;
            }

            if ( v14->field_4 )
                v28 = v14->field_4;
            else
                v28 += 200;

            int v18 = yw->_timeStamp - v28;

            int v19;

            if ( v18 < 200 )
            {
                v19 = 100 * v18 / 200;

                if ( v19 < 0 )
                    v19 = 0;
                else if ( v19 > 100 )
                    v19 = 100;
            }
            else
            {
                v19 = 100;
            }

            if ( v19 > 0 )
            {
                FontUA::set_xpos(&buf, tickX);
                FontUA::set_txtColor(&buf, yw->_iniColors[64].r, yw->_iniColors[64].g, yw->_iniColors[64].b);
                // Output ingame messages. From analyzer and other.
                FontUA::TextRelWidthItem(yw->_guiTiles[15], &buf, v14->txt, v19, 4);

                FontUA::next_line(&buf);
            }
        }

        if ( v11 == info_log.msg_count )
            break;

        v11++;
    }

    FontUA::set_end(&buf);

    GFX::Engine.ProcessDrawSeq(buf);
}



void wis_color(NC_STACK_ypaworld *yw, float x1, float y1, float x2, float y2, SDL_Color *out1, SDL_Color *out2)
{
    float v7 = yw->_hud.field_86 * 2.0 + -1.5;

    float v18 = fabs(v7 - x1);
    float v17 = fabs(v7 - x2);

    if ( v18 > 0.5 )
        v18 = 0.5;

    if ( v17 > 0.5 )
        v17 = 0.5;

    float v8 = v18 * 2.0;
    int v9 = (yw->_hud.cl2_g - yw->_hud.cl1_g) * v8 + yw->_hud.cl1_g;
    int v10 = (yw->_hud.cl2_r - yw->_hud.cl1_r) * v8 + yw->_hud.cl1_r;
    int v11 = (yw->_hud.cl2_b - yw->_hud.cl1_b) * v8 + yw->_hud.cl1_b;

    *out1 = GFX::Engine.Color(v10, v9, v11);

    float v12 = 2.0 * v17;
    int v13 = (yw->_hud.cl2_g - yw->_hud.cl1_g) * v12 + yw->_hud.cl1_g;
    int v14 = (yw->_hud.cl2_r - yw->_hud.cl1_r) * v12 + yw->_hud.cl1_r;
    int v15 = (yw->_hud.cl2_b - yw->_hud.cl1_b) * v12 + yw->_hud.cl1_b;
    *out2 = GFX::Engine.Color(v13, v14, v15);
}




void yw_RenderVector2D(NC_STACK_ypaworld *yw, UAskeleton::Data *wire, float posX, float posY, float m00, float m01, float m10, float m11, float scaleX, float scaleY, SDL_Color coloooor, wis_color_func color_func, wis_color_func color_func2, bool aspectCorrection)
{
    float CW = 1.0, CH = 1.0;

    if (aspectCorrection)
        GFX::Engine.getAspectCorrection(CW, CH, false);

    if ( wire )
    {
        GFX::Engine.raster_func217(coloooor);

        for (size_t i = 0; i < wire->POO.size(); i++)
        {
            float tmpx = wire->POO[i].x * 0.001;
            float tmpz = -wire->POO[i].z * 0.001;

            wire->tformedVertex[i].x = (tmpx * m00 + tmpz * m01) * scaleX * CW + posX;
            wire->tformedVertex[i].y = (tmpx * m10 + tmpz * m11) * scaleY * CH + posY;
        }

        for (size_t i = 0; i < wire->polygons.size(); i++)
        {
            UAskeleton::Polygon *poly = &wire->polygons[i];

            if (poly->num_vertices >= 2)
            {
                Common::FLine v29;
                v29.x1 = wire->tformedVertex[ poly->v[0] ].x;
                v29.y1 = wire->tformedVertex[ poly->v[0] ].y;
                v29.x2 = wire->tformedVertex[ poly->v[1] ].x;
                v29.y2 = wire->tformedVertex[ poly->v[1] ].y;

                if ( color_func )
                {
                    SDL_Color v32 = coloooor;
                    SDL_Color v31 = coloooor;

                    color_func(yw,  v29.x1 - posX,   v29.y1 - posY,   v29.x2 - posX,   v29.y2 - posY, &v32, &v31);

                    GFX::Engine.raster_func217(v32);
                }
                else if ( color_func2 )
                {
                    SDL_Color v34 = coloooor;
                    SDL_Color v33 = coloooor;

                    color_func2(yw, v29.x1, v29.y1, v29.x2, v29.y2, &v34, &v33);


                    GFX::Engine.raster_func217(v34);
                }

                GFX::Engine.raster_func200(v29);
            }
        }
    }
}

void yw_RenderInfoVehicleWire(NC_STACK_ypaworld *yw, sklt_wis *wis, World::TVhclProto *vhcl, float a4, float a5, float a6)
{
    SDL_Color color_25 = yw->GetColor(25);
    SDL_Color color_34 = yw->GetColor(34);

    UAskeleton::Data *wairufureimu = NULL;

    wis_color_func func = NULL;

    if ( wis->field_72 )
        func = wis_color;

    if ( vhcl->wireframe )
        wairufureimu = vhcl->wireframe->GetSkelet();

    if ( wairufureimu )
    {
        float v15 = wis->field_92 * 6.0 * 0.8;

        float a9 = 0.1;

        if ( a6 < 1.4 )
            a9 = a6 * 0.1;

        yw->_hud.cl1_r = color_34.r;
        yw->_hud.cl1_g = color_34.g;
        yw->_hud.cl1_b = color_34.b;
        yw->_hud.cl2_r = color_25.r;
        yw->_hud.cl2_b = color_25.b;
        yw->_hud.cl2_g = color_25.g;

        yw_RenderVector2D(yw, wairufureimu, a4, a5, 1.0, 0.0, 0.0, 1.0, a9, v15, color_34, NULL, func, true);
    }
}



void sub_4E4F80(NC_STACK_ypaworld *yw, sklt_wis *wis, CmdStream *cur, float x, float y, int value, int maxval, int valCH, int valBG, const std::string &txt1, const std::string &txt2, int flag = 0)
{
    int wnd_xpos = 0;
    int wnd_xpos2 = 0;
    int wnd_ypos = 0;
    int wnd_ypos2 = 0;

    int wnd_vis = 0;

    if ( robo_map.IsOpen() )
    {
        wnd_xpos = robo_map.x - (yw->_screenSize.x / 2);
        wnd_xpos2 = robo_map.w + wnd_xpos;
        wnd_ypos = robo_map.y - (yw->_screenSize.y / 2);
        wnd_ypos2 = robo_map.h + wnd_ypos;

        wnd_vis = 1;
    }

    int v51 = (yw->_screenSize.x / 2) * x;
    int v50 = (yw->_screenSize.y / 2) * y;

    int v49 = yw->_guiTiles[51]->map[valCH].w * wis->field_9E;


    FontUA::set_txtColor(cur, yw->_iniColors[65].r, yw->_iniColors[65].g, yw->_iniColors[65].b);

    v51 -= (wis->field_9A + wis->field_96 + v49) / 2;

    if ( !txt1.empty() )
    {
        int v19 = (wis->field_96 / 2) + v51;
        int v20 = v50;

        if ( !wnd_vis || v19 <= wnd_xpos || v19 >= wnd_xpos2 || v20 <= wnd_ypos || v20 >= wnd_ypos2 )
        {
            FontUA::select_tileset(cur, 15);

            FontUA::set_center_xpos(cur, v51);
            FontUA::set_center_ypos(cur, v50 - (yw->_fontH / 2));

            FontUA::TextRelWidthItem(yw->_guiTiles[15], cur, txt1, 100, 4);
        }
    }

    FontUA::select_tileset(cur, 51);

    v51 += wis->field_96;

    FontUA::set_center_xpos(cur, v51);
    FontUA::set_center_ypos(cur, v50 - (yw->_guiTiles[51]->h / 2));

    int v29 = v51 + (yw->_guiTiles[51]->map[1].w / 2);
    int v30 = v50 + (yw->_guiTiles[51]->h >> 1);

    for (int i = 1; i <= wis->field_9E; i++)
    {
        int v35 = i * (maxval / wis->field_9E) - (maxval / wis->field_9E) / 2;

        if ( !wnd_vis || v29 <= wnd_xpos || v29 >= wnd_xpos2 || v30 <= wnd_ypos || v30 >= wnd_ypos2 )
        {
            if ( v35 > value )
            {
                if ( (flag & 2) == 0 )
                    FontUA::store_u8(cur, valBG);
                else
                    FontUA::add_xpos(cur, yw->_guiTiles[51]->map[1].w);
            }
            else
            {
                if ( (flag & 1) == 0 )
                    FontUA::store_u8(cur, valCH);
                else
                    FontUA::add_xpos(cur, yw->_guiTiles[51]->map[1].w);
            }
        }

        v29 += yw->_guiTiles[51]->map[1].w;
    }

    v51 += wis->field_9A + v49;

    if ( !txt2.empty() )
    {
        int v37 = v51 - (wis->field_9A / 2);
        int v38 = v50;

        if ( !wnd_vis || v37 <= wnd_xpos || v37 >= wnd_xpos2 || v38 <= wnd_ypos || v38 >= wnd_ypos2 )
        {
            FontUA::select_tileset(cur, 15);

            FontUA::set_center_xpos(cur, v51);
            FontUA::set_center_ypos(cur, v50 - (yw->_fontH / 2));

            FontUA::TextRelWidthItem(yw->_guiTiles[15], cur, txt2, 100, 8);
        }
    }
}

void yw_RenderInfoLifebar(NC_STACK_ypaworld *yw, sklt_wis *wis, CmdStream *cur, NC_STACK_ypabact *bact, World::TVhclProto *vhcl, float xpos, float ypos)
{
    int a6a;
    int v10;

    if ( bact )
    {
        a6a = bact->_energy;
        v10 = bact->_energy_max;
    }
    else
    {
        v10 = vhcl->energy;
        a6a = vhcl->energy;
    }

    sub_4E4F80(yw, wis, cur, xpos, ypos, a6a, v10, 2, 6, Locale::Text::HUD(Locale::HUDSTR_EGY), fmt::sprintf("%d", (a6a + 99) / 100));
}


void yw_RenderInfoShieldbar(NC_STACK_ypaworld *yw, sklt_wis *wis, CmdStream *cur, NC_STACK_ypabact *bact, World::TVhclProto *vhcl, float xpos, float ypos)
{
    int v10;

    if ( bact )
        v10 = bact->_shield;
    else
        v10 = vhcl->shield;

    sub_4E4F80(yw, wis, cur, xpos, ypos, v10, 100, 1, 5, Locale::Text::HUD(Locale::HUDSTR_AMR), fmt::sprintf("%d%%", v10), 2);
}



void yw_RenderInfoVehicleName(NC_STACK_ypaworld *yw, sklt_wis *wis, CmdStream *cur, const std::string &name, float xpos, float ypos)
{
    int v29 = (yw->_screenSize.x / 2) * xpos;
    int v33 = (yw->_screenSize.y / 2) * ypos;

    int v31 = yw->_screenSize.x * wis->field_8A;

    SDL_Color v21 = yw->GetColor(25);
    SDL_Color a11 = yw->GetColor(34);

    wis_color_func a13;

    if ( wis->field_72 )
        a13 = wis_color;
    else
        a13 = NULL;

    int wnd_xpos = 0;
    int wnd_xpos2 = 0;
    int wnd_ypos = 0;
    int wnd_ypos2 = 0;

    int wnd_vis = 0;

    if ( robo_map.IsOpen() )
    {
        wnd_xpos = robo_map.x - (yw->_screenSize.x / 2);
        wnd_xpos2 = robo_map.w + wnd_xpos;
        wnd_ypos = robo_map.y - (yw->_screenSize.y / 2);
        wnd_ypos2 = robo_map.h + wnd_ypos;

        wnd_vis = 1;
    }

    int v30 = v29 - (v31 / 2);
    int v34 = v33 - (yw->_fontH / 2);

    if ( !wnd_vis || v29 <= wnd_xpos || v29 >= wnd_xpos2 || v33 <= wnd_ypos || v33 >= wnd_ypos2 )
    {
        FontUA::select_tileset(cur, 15);

        FontUA::set_center_xpos(cur, v30);
        FontUA::set_center_ypos(cur, v34);

        FontUA::set_txtColor(cur,  yw->_iniColors[65].r,  yw->_iniColors[65].g,  yw->_iniColors[65].b);

        sub_451714(yw->_guiTiles[15], cur, name, v31, 32);
    }

    if ( wis->sklts_intern[2] )
    {
        yw->_hud.cl1_r = a11.r;
        yw->_hud.cl1_g = a11.g;
        yw->_hud.cl1_b = a11.b;
        yw->_hud.cl2_r = v21.r;
        yw->_hud.cl2_b = v21.b;
        yw->_hud.cl2_g = v21.g;

        float a4 = (1.0 / (float)yw->_screenSize.y) * 2.0 + ypos;

        float a10 = wis->field_92 * 1.2;

        yw_RenderVector2D(yw, wis->sklts_intern[2], xpos, a4, 1.0, 0.0, 0.0, 1.0, wis->field_8A, a10, a11, NULL, a13, true);
    }
}


void yw_RenderInfoWeaponWire(NC_STACK_ypaworld *yw, sklt_wis *wis, World::TWeapProto *wpn, float xpos, float ypos)
{
    UAskeleton::Data *wairufureimu = NULL;

    wis_color_func func;

    if ( wis->field_72 )
        func = wis_color;
    else
        func = NULL;

    if ( wpn )
    {
        if ( wpn->wireframe )
            wairufureimu = wpn->wireframe->GetSkelet();

        if ( wairufureimu )
        {
            SDL_Color v9 = yw->GetColor(20);
            SDL_Color v10 = yw->GetColor(29);

            yw->_hud.cl1_r = v10.r;
            yw->_hud.cl1_g = v10.g;
            yw->_hud.cl1_b = v10.b;
            yw->_hud.cl2_r = v9.r;
            yw->_hud.cl2_b = v9.b;
            yw->_hud.cl2_g = v9.g;

            yw_RenderVector2D(yw, wairufureimu, xpos, ypos, 1.0, 0.0, 0.0, 1.0, 0.0415, 0.05, v10, NULL, func, true);
        }
    }
}

void yw_RenderInfoReloadbar(NC_STACK_ypaworld *yw, sklt_wis *wis, CmdStream *cur, NC_STACK_ypabact *bact, World::TWeapProto *wpn, float xpos, float ypos)
{
    if ( wpn )
    {
        int v12;

        if ( bact )
        {

            int v10 = wpn->shot_time_user;

            if ( wpn->salve_shots )
            {
                if ( bact->_salve_counter >= wpn->salve_shots )
                    v10 = wpn->salve_delay;
            }

            v12 = 100 * (bact->_clock - bact->_weapon_time) / v10;

            if ( v12 >= 100 )
                v12 = 100;
        }
        else
            v12 = 100;

        std::string txt2;

        if ( v12 == 100 )
            txt2 = Locale::Text::HUD(Locale::HUDSTR_OK);
        else
            txt2 = fmt::sprintf("%d%%", v12);

        sub_4E4F80(yw, wis, cur, xpos, ypos, v12, 100, 1, 3, Locale::Text::HUD(Locale::HUDSTR_RLD), txt2);
    }
}

void yw_RenderInfoWeaponInf(NC_STACK_ypaworld *yw, sklt_wis *wis, CmdStream *cur, NC_STACK_ypabact *bact, World::TVhclProto *vhcl, World::TWeapProto *weap, float xpos, float ypos)
{
    if ( weap )
    {
        std::string txt2;

        if ( vhcl->num_weapons <= 1 )
            txt2 = fmt::sprintf("%d", weap->energy / 100);
        else
            txt2 = fmt::sprintf("%d x%d", weap->energy / 100, vhcl->num_weapons);

        sub_4E4F80(yw, wis, cur, xpos, ypos, weap->energy, 100, 7, 7, Locale::Text::HUD(Locale::HUDSTR_DMG), txt2, 1 | 2);
    }
}


void yw_RenderHUDInfo(NC_STACK_ypaworld *yw, sklt_wis *wis, CmdStream *cur, float xpos, float ypos, NC_STACK_ypabact *bact, int vhclid, int flag)
{
//  yw->GetColor(25);
//  yw->GetColor(34);
    int v23 = 1;
    int v11 = 1;
    int v22 = 1;
    int v25 = 1;

    if ( flag & 1 )
        v23 = ((yw->_timeStamp / 200) & 1) != 0;

    if ( flag & 2 )
        v11 = ((yw->_timeStamp / 200) & 1) != 0;

    if ( flag & 4 )
        v22 = ((yw->_timeStamp / 200) & 1) != 0;

    if ( flag & 8 )
        v25 = ((yw->_timeStamp / 200) & 1) != 0;

    float a6a;

    if ( flag & 0x10 )
    {
        a6a = (yw->_timeStamp - wis->field_76 - 200) / 180.0;

        if ( a6a <= 0.0 )
            return;
    }
    else
    {
        a6a = 1.0;
    }

    if ( vhclid == -1 )
        vhclid = bact->_vehicleID;

    World::TVhclProto *vhcl = &yw->_vhclProtos[vhclid];


    World::TWeapProto *weap;

    if ( vhcl->weapon == -1 )
        weap = NULL;
    else
        weap = &yw->_weaponProtos.at(vhcl->weapon);

    if ( v25 )
        yw_RenderInfoVehicleWire(yw, wis, vhcl, xpos, ypos, a6a);

    if ( v11 )
        yw_RenderInfoLifebar(yw, wis, cur, bact, vhcl, xpos,   wis->field_92 * 7.0 + ypos  );

    if ( v22 )
        yw_RenderInfoShieldbar(yw, wis, cur, bact, vhcl, xpos,   wis->field_92 * 9.0 + ypos  );

    if ( v25 )
    {
        if ( vhcl->model_id != BACT_TYPES_GUN )
        {
            float v15 = wis->field_92 * 12.0 + ypos;

            yw_RenderInfoVehicleName(yw, wis, cur, yw->GetVehicleName(*vhcl), xpos, v15);
        }
    }

    if ( weap )
    {
        if ( v23 )
        {
            yw_RenderInfoWeaponWire(yw, wis, weap, xpos,   ypos - wis->field_92 * 9.0);

            yw_RenderInfoReloadbar(yw, wis, cur, bact, weap, xpos,  ypos - wis->field_92 * 7.0);

            yw_RenderInfoWeaponInf(yw, wis, cur, bact, vhcl, weap, xpos,  ypos - wis->field_92 * 9.0);
        }
    }
}

void sb_0x4d7c08__sub0__sub0__sub0__sub0(NC_STACK_ypaworld *yw, sklt_wis *wis, CmdStream *cur, float a4, float a5, int bldId, int a7)
{
    //yw->GetColor(25);
    //yw->GetColor(34);

    if ( !(a7 & 0x10) || (yw->_timeStamp - wis->field_76 - 200) / 180.0 > 0.0 )
    {
        if ( yw->_timeStamp / 200 & 1 )
        {
            std::string bldName;
            if ( yw->_isNetGame )
                bldName = yw->GetBuildingName(bldId, true);
            else
                bldName = yw->GetBuildingName(bldId, false);

            yw_RenderInfoVehicleName(yw, wis, cur, bldName, a4, a5);
        }
    }
}

int sb_0x4d7c08__sub0__sub0__sub0(NC_STACK_ypaworld *yw)
{
    //Tech update draw
    GFX::Engine.raster_func210( Common::FRect(-1.0, -1.0, 1.0, 1.0) );

    sklt_wis *wis = &yw->_hud;

    CmdStream buf;
    buf.reserve(1024);

    if ( yw->_upgradeId == -1 || yw->_timeStamp - yw->_upgradeTimeStamp >= 10000 || (!yw->_upgradeVehicleId && !yw->_upgradeWeaponId && !yw->_upgradeBuildId) )
        return 0;

    int a8 = 0;
    int v6 = yw->_upgradeVehicleId;
    int v14 = yw->_upgradeBuildId;

    if ( !v6 && yw->_upgradeWeaponId)
    {
        bool notOk = true;
        int i = 0;
        for (const World::TVhclProto &proto : yw->_vhclProtos)
        {
            if ( proto.weapon == yw->_upgradeWeaponId)
            {
                v6 = i;
                notOk = false;
                break;
            }
            i++;
        }
        
        if (notOk)
            return 0;
    }

    wis->field_86 = 1.0;

    int v10 = yw->_techUpgrades[ yw->_upgradeId ].Type;

    if ( v10 == World::UPGRADE_WEAPON )
        a8 |= 1;
    else if ( v10 == World::UPGRADE_ARMOR )
        a8 |= 4;
    else if ( v10 == World::UPGRADE_VEHICLE )
        a8 |= 8;

    if ( v6 )
        yw_RenderHUDInfo(yw, wis, &buf, 0.0, -0.5, 0, v6, a8);
    else if ( v14 )
        sb_0x4d7c08__sub0__sub0__sub0__sub0(yw, wis, &buf, 0.0, -0.5, v14, a8);

    FontUA::set_end(&buf);

    GFX::Engine.ProcessDrawSeq(buf);

    return 1;
}




void wis_color2(NC_STACK_ypaworld *yw, float x1, float y1, float x2, float y2, SDL_Color *out1, SDL_Color *out2)
{
    float v7 = yw->_hud.field_86 * 6.28;

    float v24 = cos(v7);
    float v22 = sin(v7);

    float v23 = sqrt(POW2(x1) + POW2(y1));
    if ( v23 > 0.0 )
    {
        x1 /= v23;
        y1 /= v23;
    }

    float v21 = sqrt(POW2(x2) + POW2(y2));
    if ( v21 > 0.0 )
    {
        x2 /= v21;
        y2 /= v21;
    }

    float v12 = (v24 * x1 + v22 * y1 + 1.0) * 0.5;
    int v13 = (yw->_hud.cl2_r - yw->_hud.cl1_r) * v12 + yw->_hud.cl1_r;
    int v16 = (yw->_hud.cl2_b - yw->_hud.cl1_b) * v12 + yw->_hud.cl1_b;
    int v15 = (yw->_hud.cl2_g - yw->_hud.cl1_g) * v12 + yw->_hud.cl1_g;
    *out1 = GFX::Engine.Color(v13, v15, v16);

    float v17 = (v24 * x2 + v22 * y2 + 1.0) * 0.5;
    int v18 = (yw->_hud.cl2_g - yw->_hud.cl1_g) * v17 + yw->_hud.cl1_g;
    int v20 = (yw->_hud.cl2_r - yw->_hud.cl1_r) * v17 + yw->_hud.cl1_r;
    int v19 = (yw->_hud.cl2_b - yw->_hud.cl1_b) * v17 + yw->_hud.cl1_b;
    *out2 = GFX::Engine.Color(v20, v18, v19);
}



void yw_RenderHUDCompass(NC_STACK_ypaworld *yw, sklt_wis *wis)
{
    if ( !yw->_userUnit ) // the HUD can outlive the unit it shows
        return;

    float v90 = (yw->_timeStamp - wis->field_76) / 180.0;

    wis_color_func func = NULL;

    if ( wis->field_72 )
        func = wis_color2;

    float xx = yw->_viewerRotation.m02;
    float yy = yw->_viewerRotation.m22;

    float v70 = sqrt( POW2(xx) + POW2(yy) );

    if ( v70 > 0.0 )
    {
        xx /= v70;
        yy /= v70;
    }

    SDL_Color v9 = yw->GetColor(21);
    SDL_Color v73 = yw->GetColor(30);

    // the unit's parent (where the arrow points home) can be gone: no home arrow then
    const NC_STACK_ypabact *home = yw->_userUnit->_parent;
    float tx = home ? home->_position.x - yw->_userUnit->_position.x : 0.0;
    float ty = home ? home->_position.z - yw->_userUnit->_position.z : 0.0;

    float v13 = tx * yy + ty * xx;
    float v15 = tx * -xx + ty * yy;

    float v17 = sqrt( POW2(v13) + POW2(v15) );

    if ( v17 > 30.0 )
    {
        float v20 = v13 * (1.0 / v17);
        float v23 = v15 * (1.0 / v17);

        yw->_hud.cl1_r = v9.r;
        yw->_hud.cl1_g = v9.g;
        yw->_hud.cl1_b = v9.b;
        yw->_hud.cl2_r = v73.r;
        yw->_hud.cl2_b = v73.b;
        yw->_hud.cl2_g = v73.g;

        yw_RenderVector2D(yw, wis->sklts_intern[3], 0.7, 0.3, v23, -v20, v20, v23, 0.25, 0.3, v9, func, 0, true);
    }

    if ( yw->_userUnit->IsParentMyRobo() )
    {
        int v27 = 0;
        CoopTargets::View tv;

        if ( CoopTargets::g_guest )
        {
            // a shared guest: the arrow to the host's target of the squad it drives (src/coop_targets.h)
            if ( CoopTargets::Look(yw, yw->_userUnit, &tv) && (tv.pk == CoopTargets::K_CELL || (tv.pk == CoopTargets::K_UNIT && tv.pUnit)) )
            {
                v27 = 1;
                tx = tv.px - yw->_userUnit->_position.x;
                ty = tv.pz - yw->_userUnit->_position.z;
            }
        }
        else if ( yw->_userUnit->_primTtype == BACT_TGT_TYPE_CELL )
        {
            v27 = 1;
            ty = yw->_userUnit->_primTpos.z - yw->_userUnit->_position.z;
            tx = yw->_userUnit->_primTpos.x - yw->_userUnit->_position.x;
        }
        else if ( yw->_userUnit->_primTtype == BACT_TGT_TYPE_UNIT && yw->_userUnit->_primT.pbact )
        {
            v27 = 1;
            tx = yw->_userUnit->_primT.pbact->_position.x - yw->_userUnit->_position.x;
            ty = yw->_userUnit->_primT.pbact->_position.z - yw->_userUnit->_position.z;
        }

        if ( v27 )
        {
            SDL_Color v31 = yw->GetColor(22);
            SDL_Color v74 = yw->GetColor(31);

            float v88 = tx * yy + ty * xx;
            float a8 = tx * -xx + ty * yy;

            float v36 = sqrt( POW2(v88) + POW2(a8) );

            if ( v36 > 30.0 )
            {
                float v40 = v88 * (1.0 / v36);
                float v42 = a8 * (1.0 / v36);

                yw->_hud.cl1_r = v31.r;
                yw->_hud.cl1_g = v31.g;
                yw->_hud.cl1_b = v31.b;
                yw->_hud.cl2_r = v74.r;
                yw->_hud.cl2_b = v74.b;
                yw->_hud.cl2_g = v74.g;

                yw_RenderVector2D(yw, wis->sklts_intern[3], 0.7, 0.3, v42, -v40, v40, v42, 0.25, 0.3, v31, func, 0, true);
            }
        }
    }

    if ( yw->_guiVisor.field_18 )
    {
        SDL_Color a11 = yw->GetColor(23);
        SDL_Color v50 = yw->GetColor(32);

        float v45 = yw->_guiVisor.field_18->_position.x - yw->_userUnit->_position.x;
        float v46 = yw->_guiVisor.field_18->_position.z - yw->_userUnit->_position.z;

        float v81 = v45 * yy + v46 * xx;
        float v79 = v45 * -xx + v46 * yy;


        float v52 = sqrt( POW2(v81) + POW2(v79) );

        if ( v52 > 30.0 )
        {
            float v55 = v81 * (1.0 / v52);
            float v58 = v79 * (1.0 / v52);

            yw->_hud.cl1_r = a11.r;
            yw->_hud.cl1_g = a11.g;
            yw->_hud.cl1_b = a11.b;
            yw->_hud.cl2_r = v50.r;
            yw->_hud.cl2_b = v50.b;
            yw->_hud.cl2_g = v50.g;

            yw_RenderVector2D(yw, wis->sklts_intern[3], 0.7, 0.3, v58, -v55, v55, v58, 0.25, 0.3, a11, func, 0, true);
        }
    }

    SDL_Color v60 = yw->GetColor(24);
    SDL_Color v75 = yw->GetColor(33);

    float v72 = 0.25;
    float v71 = 0.3;

    if ( v90 < 1.4 )
    {
        v71 = v90 * 0.3;
        v72 = v90 * 0.25;
    }

    yw->_hud.cl1_r = v60.r;
    yw->_hud.cl1_g = v60.g;
    yw->_hud.cl1_b = v60.b;
    yw->_hud.cl2_r = v75.r;
    yw->_hud.cl2_b = v75.b;
    yw->_hud.cl2_g = v75.g;

    yw_RenderVector2D(yw, wis->sklts_intern[1], 0.7, 0.3, yy, -xx, xx, yy, v72, v71, v60, func, 0, true);

    int v64;

    switch ( yw->_userUnit->_pSector->owner )
    {
    case 0:
        v64 = 0;
        break;

    case 1:
        v64 = 1;
        break;

    case 2:
        v64 = 2;
        break;

    case 3:
        v64 = 3;
        break;

    case 4:
        v64 = 4;
        break;

    case 5:
        v64 = 5;
        break;

    case 6:
        v64 = 6;
        break;

    case 7:
        v64 = 7;
        break;

    default:
        v64 = 0;
        break;
    }

    SDL_Color v65 = yw->GetColor(v64);

    yw->_hud.cl1_r = v65.r;
    yw->_hud.cl1_g = v65.g;
    yw->_hud.cl1_b = v65.b;
    yw->_hud.cl2_r = v65.r;
    yw->_hud.cl2_b = v65.b;
    yw->_hud.cl2_g = v65.g;

    yw_RenderVector2D(yw, wis->sklts_intern[2], 0.7, 0.3, yy, -xx, xx, yy, 0.07, 0.08, v65, func, 0, true);
}


void yw_RenderHUDVectorGFX(NC_STACK_ypaworld *yw, CmdStream *cur)
{
    GFX::Engine.raster_func210( Common::FRect(-1.0, -1.0, 1.0, 1.0) );

    Common::Rect v7;

    if ( !robo_map.IsClosed() )
    {
        v7.left = robo_map.x - (yw->_screenSize.x / 2);
        v7.top = robo_map.y - (yw->_screenSize.y / 2);
        v7.right = robo_map.w + v7.left;
        v7.bottom = robo_map.h + v7.top;
    }

    GFX::Engine.raster_func221(v7);

    sklt_wis *wis = &yw->_hud;

    yw_RenderHUDCompass(yw, wis);

    GFX::Engine.raster_func221(Common::Rect());

    yw_RenderHUDTarget(yw, wis);

    GFX::Engine.raster_func221(v7);

    yw_RenderHUDInfo(yw, wis, cur, -0.7, 0.3, yw->_userUnit, -1, 0x10);

    if ( robo_map.IsOpen() )
        GFX::Engine.raster_func221(Common::Rect());
}

void sb_0x4d7c08__sub0__sub4__sub0__sub0(NC_STACK_ypaworld *yw, CmdStream *cur, NC_STACK_ypabact *bact)
{
    if ( yw->_GameShell )
    {
        if ( yw->_isNetGame )
        {
            if ( !yw->_GameShell->netPlayers[bact->_owner].Name.empty() )
            {
                float v5 = bact->_position.x - yw->_viewerPosition.x;
                float v6 = bact->_position.y - yw->_viewerPosition.y;
                float v10 = bact->_position.z - yw->_viewerPosition.z;

                mat3x3 corrected = yw->_viewerRotation;
                GFX::Engine.matrixAspectCorrection(corrected, false);

                float v32 = corrected.m00 * v5 + corrected.m01 * v6 + corrected.m02 * v10;
                float v31 = corrected.m10 * v5 + corrected.m11 * v6 + corrected.m12 * v10;
                float v26 = corrected.m20 * v5 + corrected.m21 * v6 + corrected.m22 * v10;

                if ( v26 > 30.0 && v32 < v26 )
                {
                    if ( v32 > -v26 && v31 < v26 && v31 > -v26 )
                    {
                        int v30 = yw->_guiTiles[15]->h;

                        int v27_4 = ((yw->_screenSize.x / 2) * (v32 / v26 + 1.0));
                        int v15 = (yw->_screenSize.y / 2) * (v31 / v26 + 1.0);

                        int v28 = 96;

                        if ( v27_4 + 96 >= yw->_screenSize.x )
                            v28 = yw->_screenSize.x - v27_4 - 1;

                        if ( v28 > 0 && v27_4 >= 0 )
                        {
                            if ( v28 + v27_4 <  yw->_screenSize.x && v15 >= 0 )
                            {
                                if ( v30 + v15 < yw->_screenSize.y )
                                {
                                    FontUA::select_tileset(cur, 15);
                                    FontUA::set_center_xpos(cur, v27_4 - (yw->_screenSize.x / 2) );
                                    FontUA::set_center_ypos(cur, v15 - (yw->_screenSize.y / 2) );

                                    FontUA::set_txtColor(cur, yw->_iniColors[ bact->_owner ].r, yw->_iniColors[ bact->_owner ].g, yw->_iniColors[ bact->_owner ].b);

                                    FontUA::FormateClippedText(yw->_guiTiles[15], cur,  yw->_GameShell->netPlayers[bact->_owner].Name, v28, 32);
                                }
                            }
                        }
                    }
                }
            }
        }
    }
}

void yw_RenderUnitLifeBar(NC_STACK_ypaworld *yw, CmdStream *cur, NC_STACK_ypabact *bact)
{
    // Render fraction triangles above units

    float v6 = bact->_position.x - yw->_viewerPosition.x;
    float v5 = bact->_position.y - yw->_viewerPosition.y;
    float v9 = bact->_position.z - yw->_viewerPosition.z;

    mat3x3 corrected = yw->_viewerRotation;
    GFX::Engine.matrixAspectCorrection(corrected, false);

    float v44 = corrected.m00 * v6 + corrected.m01 * v5 + corrected.m02 * v9;
    float v46 = corrected.m10 * v6 + corrected.m11 * v5 + corrected.m12 * v9;
    float v37 = corrected.m20 * v6 + corrected.m21 * v5 + corrected.m22 * v9;

    if ( v37 > 30.0 && v44 < v37 )
    {
        if ( v44 > -v37 && v46 < v37 && v46 > -v37 )
        {
            int v11 = 0;
            int v33 = 0;
            int v34 = 0;
            int v36 = 0;
            int v30 = 0;

            if ( robo_map.IsOpen() )
            {
                v30 = 1;
                v11 = robo_map.x;
                v33 = v11 + robo_map.w;
                v36 = robo_map.y;
                v34 = v36 + robo_map.h;
            }

            float v45 = v44 * (1.0 / v37);
            float v47 = v46 * (1.0 / v37);

            int v13;

            if ( yw->_screenSize.x >= 512 )
                v13 = 8;
            else
                v13 = 4;

            int v43 = v13 * yw->_guiTiles[50]->map[0].w;

            int v42 = (yw->_screenSize.x / 2) * (v45 + 1.0);
            int v41 = (yw->_screenSize.y / 2) * (v47 + 1.0);

            if ( !v30 || v42 <= v11 || v42 >= v33 || v41 <= v36 || v41 >= v34 )
            {
                v42 -= v43 / 2;
                v41 -= (yw->_guiTiles[50]->h / 2) + (yw->_screenSize.y / 16);

                if ( v42 >= 0 )
                {
                    if ( v42 + v43 < yw->_screenSize.x && v41 >= 0 )
                    {
                        if ( yw->_guiTiles[50]->h + v41 < yw->_screenSize.y )
                        {
                            FontUA::select_tileset(cur, 50);

                            FontUA::set_center_xpos(cur, v42 - (yw->_screenSize.x / 2) );
                            FontUA::set_center_ypos(cur, v41 - (yw->_screenSize.y / 2) );

                            int v38 = bact->_energy_max / v13;

                            int v27 = v38 / 2; //v38 - (v38 / 2);

                            for (int i = 1; i <= v13; i++)
                            {
                                if ( v27 > bact->_energy )
                                    FontUA::store_u8(cur, 6);
                                else
                                    FontUA::store_u8(cur, 2);

                                v27 += v38;
                            }
                        }
                    }
                }
            }
        }
    }
}


void yw_RenderOverlayCursors(NC_STACK_ypaworld *yw, CmdStream *cur)
{
    // a shared station: each other player's mark and name over the unit it drives (src/coop_tactical.h; nothing
    // outside a shared mission)
    if ( CoopTactical::g_shown )
        CoopTactical::Draw3D(yw, cur);
    if ( CoopPing::g_any )
        CoopPing::Draw3D(yw, cur);   // the players' pings: marker, name, distance, or an arrow at the edge (src/coop_ping.h)
    if ( yw->_preferences & World::PREF_ENEMYINDICATOR )
    {
        int v5 = yw->_userUnit->_cellId.x - 1;
        int v16 = yw->_userUnit->_cellId.x + 1;
        int v17 = yw->_userUnit->_cellId.y - 1;
        int v14 = yw->_userUnit->_cellId.y + 1;

        if ( v5 < 1 )
            v5 = 1;

        if ( v17 < 1 )
            v17 = 1;

        if ( v16 >= yw->_mapSize.x )
            v16 = yw->_mapSize.x - 1;

        if ( v14 >= yw->_mapSize.y )
            v14 = yw->_mapSize.y - 1;

        for (int i = v17; i <= v14; i++ )
        {
            for (int  j = v5; j <= v16; j++ )
            {
                cellArea &v8 = yw->_cells(j, i);

                if ( robo_map.MapViewMask & v8.view_mask )
                {
                    for ( NC_STACK_ypabact* &bct : v8.unitsList )
                    {

                        if ( bct->_bact_type != BACT_TYPES_MISSLE && bct->_bact_type != BACT_TYPES_ROBO )
                        {

                            if ( bct->_status != BACT_STATUS_CREATE && bct->_status != BACT_STATUS_BEAM && bct->_status != BACT_STATUS_DEAD )
                            {
                                if ( bct->_bact_type != BACT_TYPES_GUN )
                                    yw_RenderCursorOverUnit(yw, bct);
                                else
                                {
                                    NC_STACK_ypagun *gun = (NC_STACK_ypagun *)bct;

                                    if ( !gun->IsRoboGun() )
                                        yw_RenderCursorOverUnit(yw, bct);
                                }

                                if ( yw->_isNetGame )
                                {
                                    if ( bct->_status_flg & BACT_STFLAG_ISVIEW )
                                    {
                                        if ( yw->_GameShell )
                                            sb_0x4d7c08__sub0__sub4__sub0__sub0(yw, cur, bct);
                                    }
                                }
                            }

                        }
                    }



                }
            }
        }
    }
}

void sb_0x4d7c08__sub0__sub4(NC_STACK_ypaworld *yw)
{
    CmdStream buf;
    buf.reserve(1024);

    // VR (cockpit): radar, compass, health/weapon info and the target life
    // bar are on the cockpit's dash screens (vr_cockpit.cpp), not the panel.
    bool vrDash = false;
#ifdef UA_VR_ENABLED
    vrDash = VR::CockpitOwnsHud();
#endif

    if ( yw->_userUnit->_status == BACT_STATUS_DEAD )
    {
        std::string msg;

        if ( !(yw->_userRobo->_status_flg & BACT_STFLAG_CLEAN) )
        {
            if ( yw->_userRobo->_status == BACT_STATUS_DEAD )
                msg = Locale::Text::Common(Locale::CMN_HSDESTR);
            else
                msg = Locale::Text::Common(Locale::CMN_UNITDESTR);
        }

        if ( !msg.empty() && (Newcomer::Active() || LookSwitch::HintVisible()) )
        {
            // its place while it is due, lit or not (the cards keep clear of it without following its blink)
            const int tw = GFX::Engine.TextWidth(msg);
            const int w = tw >= 0 ? tw : (int)yw->_guiTiles[15]->GetWidth(msg);
            s_captionBox = DisplayLayout::Box((yw->_screenSize.x - w) / 2, yw->_screenSize.y / 2 - yw->_fontH / 2, w, yw->_fontH);
            s_captionFrame = s_cardFrame;
        }

        if ( !msg.empty() && yw->_timeStamp / 500 & 1 )
        {
            FontUA::select_tileset(&buf, 15);
            FontUA::set_xpos(&buf, 0);
            FontUA::set_center_ypos(&buf, -(yw->_fontH / 2));

            FontUA::set_txtColor(&buf, 255, 255, 255);

            FontUA::FormateCenteredSkipableItem(yw->_guiTiles[15], &buf, msg, yw->_screenSize.x);
        }
#ifdef UA_VR_ENABLED
        // QUICK STATION: steady prompt under the
        // blinking message while the own vehicle lies destroyed; A = back at once.
        float vrLeft = 0;
        if ( !msg.empty() && VR::QuickStationPrompt(&vrLeft) )
        {
            FontUA::select_tileset(&buf, 15);
            FontUA::set_xpos(&buf, 0);
            FontUA::set_center_ypos(&buf, yw->_fontH);
            FontUA::set_txtColor(&buf, 255, 200, 90);
            FontUA::FormateCenteredSkipableItem(yw->_guiTiles[15], &buf, fmt::sprintf("BACK TO STATION? A  (%d)", (int)ceilf(vrLeft)), yw->_screenSize.x);
        }
#endif
    }
    else if ( yw->_userUnit != yw->_userRobo && yw->_hud.field_0 && !vrDash )
    {
        yw_RenderHUDRadare(yw);

        if ( yw->_userUnit->_energy >= yw->_userUnit->_energy_max )
        {
            yw->_hud.field_82 = 3000;
        }
        else
        {
            yw->_hud.field_82 = 3000 * yw->_userUnit->_energy / yw->_userUnit->_energy_max;

            if ( yw->_hud.field_82 < 200 )
                yw->_hud.field_82 = 200;
        }

        yw->_hud.field_86 += (float)yw->_frameTime / (float)yw->_hud.field_82;

        if ( yw->_hud.field_86 >= 1.0 )
            yw->_hud.field_86 = 0;

        yw_RenderHUDVectorGFX(yw, &buf);
    }

    if ( yw->_guiActFlags & 0x20 )
    {
        yw_RenderCursorOverUnit(yw, yw->_bactOnMouse);
        yw_RenderUnitLifeBar(yw, &buf, yw->_bactOnMouse);
    }

    if ( yw->_guiVisor.field_18 && !vrDash )
        yw_RenderUnitLifeBar(yw, &buf, yw->_guiVisor.field_18);

    yw_RenderOverlayCursors(yw, &buf);

    FontUA::set_end(&buf);

    GFX::Engine.ProcessDrawSeq(buf);

    yw->_guiVisor.field_18 = NULL;
}



void sub_4E3B80(NC_STACK_ypaworld *yw, float x1, float y1, float x2, float y2, SDL_Color *out1, SDL_Color *out2)
{
    float v15 = yw->_hud.field_86 * 2.0 - 1.0;

    float v17 = fabs( v15 - sqrt(POW2(x1) + POW2(y1)) );
    float v16 = fabs( v15 - sqrt(POW2(x2) + POW2(y2)) );

    if ( v17 > 1.0)
        v17 = 1.0;
    else if ( v17 < 0.0)
        v17 = 0.0;

    if ( v16 > 1.0)
        v16 = 1.0;
    else if ( v16 < 0.0)
        v16 = 0.0;

    int v9 = (yw->_hud.cl2_g - yw->_hud.cl1_g) * v17 + yw->_hud.cl1_g;
    int v10 = (yw->_hud.cl2_r - yw->_hud.cl1_r) * v17 + yw->_hud.cl1_r;
    int v11 =  (yw->_hud.cl2_b - yw->_hud.cl1_b) * v17 + yw->_hud.cl1_b;
    *out1 = GFX::Engine.Color(v10, v9, v11);

    int v12 = (yw->_hud.cl2_g - yw->_hud.cl1_g) * v16 + yw->_hud.cl1_g;
    int v13 = (yw->_hud.cl2_r - yw->_hud.cl1_r) * v16 + yw->_hud.cl1_r;
    int v14 = (yw->_hud.cl2_b - yw->_hud.cl1_b) * v16 + yw->_hud.cl1_b;
    *out2 = GFX::Engine.Color(v13, v12, v14);
}

void sub_4E3D98(NC_STACK_ypaworld *yw, float x1, float y1, float x2, float y2, SDL_Color *out1, SDL_Color *out2)
{
    int v7 = yw->_timeStamp % 300;
    float v9 = v7 / 30000.0;

    sklt_wis *v8 = &yw->_hud;

    int v10 = (v8->cl2_g - v8->cl1_g) * v9 + v8->cl1_g;
    int v11 = (v8->cl2_r - v8->cl1_r) * v9 + v8->cl1_r;
    int v12 = (v8->cl2_b - v8->cl1_b) * v9 + v8->cl1_b;
    *out1 = GFX::Engine.Color(v11, v10, v12);

    int v13 = (v8->cl2_r - v8->cl1_r) * v9 + v8->cl1_r;
    int v16 = (v8->cl2_b - v8->cl1_b) * v9 + v8->cl1_b;
    int v15 = (v8->cl2_g - v8->cl1_g) * v9 + v8->cl1_g;
    *out2 = GFX::Engine.Color(v13, v15, v16);
}

void yw_RenderHUDTarget(NC_STACK_ypaworld *yw, sklt_wis *wis)
{
    UAskeleton::Data *mg_wure = NULL;
    UAskeleton::Data *hud_wure = NULL;
    UAskeleton::Data *wpn_wure = NULL;
    UAskeleton::Data *wpn_wure2 = NULL;

    float v86 = (yw->_timeStamp - wis->field_76 - 350) / 200.0;

    if ( v86 > 0.0 )
    {
        World::TVhclProto *vhcl;

        if ( yw->_userUnit )
            vhcl = &yw->_vhclProtos[ yw->_userUnit->_vehicleID ];
        else
            vhcl = NULL;

        if ( vhcl->hud_wireframe )
            hud_wure = vhcl->hud_wireframe->GetSkelet();
        else
            hud_wure = NULL;

        if ( vhcl->mg_wireframe )
            mg_wure = vhcl->mg_wireframe->GetSkelet();
        else
            mg_wure = wis->sklts_intern[4];

        if ( vhcl->wpn_wireframe_1 )
            wpn_wure = vhcl->wpn_wireframe_1->GetSkelet();
        else if ( yw->_guiVisor.field_4 == 2)
            wpn_wure = wis->sklts_intern[5];
        else if ( yw->_guiVisor.field_4 == 3 )
            wpn_wure = wis->sklts_intern[6];
        else if ( yw->_guiVisor.field_4 == 4 )
            wpn_wure = wis->sklts_intern[7];

        if ( vhcl->wpn_wireframe_2 )
            wpn_wure2 = vhcl->wpn_wireframe_2->GetSkelet();
        else if ( yw->_guiVisor.field_4 == 2)
            wpn_wure2 = wis->sklts_intern[9];
        else if ( yw->_guiVisor.field_4 == 3 )
            wpn_wure2 = wis->sklts_intern[10];
        else if ( yw->_guiVisor.field_4 == 4 )
            wpn_wure2 = wis->sklts_intern[11];

        if ( yw->_guiVisor.field_18 )
        {
            if ( yw->_guiVisor.field_18 != wis->field_7E )
            {
                wis->field_7E = yw->_guiVisor.field_18;
                wis->field_7A = yw->_timeStamp;
            }
        }
        else
        {
            wis->field_7E = NULL;
        }

        if ( hud_wure )
        {
            SDL_Color v14 = yw->GetColor(34);
            yw_RenderVector2D(yw, hud_wure, 0.0, 0.0, 1.0, 0.0, 0.0, 1.0, 0.99, 0.99, v14, NULL, NULL, true);
        }

        bool flatReticles = true;
#ifdef UA_VR_ENABLED
        flatReticles = !VR::HideFlatCrosshair();
#endif

        if ( yw->_guiVisor.field_0 && flatReticles )
        {
            if ( mg_wure )
            {
                SDL_Color v15 = yw->GetColor(26);
                SDL_Color v16 = yw->GetColor(35);

                float a9 = 0.3;

                if ( v86 < 1.4 )
                    a9 = v86 * 0.3;

                wis_color_func func;

                if ( wis->field_72 )
                    func = sub_4E3B80;
                else
                    func = NULL;

                sklt_wis *v19 = &yw->_hud;

                v19->cl1_r = v16.r;
                v19->cl1_g = v16.g;
                v19->cl1_b = v16.b;
                v19->cl2_r = v15.r;
                v19->cl2_g = v15.g;
                v19->cl2_b = v15.b;

                yw_RenderVector2D(yw, mg_wure, yw->_guiVisor.field_8, yw->_guiVisor.field_C, 1.0, 0.0, 0.0, 1.0, a9, 0.4, v16, func, NULL, true);
            }
        }

        if ( yw->_guiVisor.field_4 && flatReticles )
        {
            float v51[2];
            wis_color_func func;

            SDL_Color a11;
            SDL_Color v27;

            if ( yw->_guiVisor.field_18 )
            {
                for (int i = 0; i < 2; i++)
                {
                    v51[i] = (yw->_timeStamp - wis->field_7A) / 200.0;

                    if ( v51[i] > 1.0 )
                        v51[i] = 1.0;
                }

                a11 = yw->GetColor(27);
                v27 = yw->GetColor(36);

                if ( wis->field_72 )
                    func = sub_4E3D98;
                else
                    func = NULL;
            }
            else
            {
                v51[0] = 0;
                v51[1] = 0;

                v27 = yw->GetColor(28);
                a11 = yw->GetColor(37);

                if ( wis->field_72 )
                    func = sub_4E3B80;
                else
                    func = NULL;
            }

            int v63 = a11.r;
            int v67 = a11.g;
            int v66 = a11.b;
            int v68 = v27.r;
            int v64 = v27.b;
            int v65 = v27.g;

            for (int i = 0; i < 2; i++)
            {
                float v77, v78;

                if ( yw->_guiVisor.field_18 )
                {
                    v77 = (yw->_guiVisor.field_10 - yw->_guiVisor.field_8) * v51[i] + yw->_guiVisor.field_8;
                    v78 = (yw->_guiVisor.field_14 - yw->_guiVisor.field_C) * v51[i] + yw->_guiVisor.field_C;
                }
                else
                {
                    v77 = yw->_guiVisor.field_10;
                    v78 = yw->_guiVisor.field_14;
                }

                float v80 = v51[i] * -0.23 + 0.4;
                float v74 = v51[i] * -0.17 + 0.3;

                if ( v86 < 1.4 )
                    v80 = v80 * v86;

                float v85;

                if ( i & 1 )
                {
                    v85 = v51[i] * 1.571;
                }
                else if ( v51[i] >= 1.0 )
                {
                    v85 = (yw->_timeStamp - wis->field_7A) * 0.001 * 6.282;
                }
                else
                {
                    v85 = v51[i] * -3.141;
                }

                float v35 = sin(v85);
                float v83 = cos(v85);

                UAskeleton::Data *v36;

                if ( i & 1 )
                    v36 = wpn_wure;
                else
                    v36 = wpn_wure2;

                if ( v36 )
                {
                    yw->_hud.cl1_r = v63;
                    yw->_hud.cl1_g = v67;
                    yw->_hud.cl1_b = v66;
                    yw->_hud.cl2_r = v68;
                    yw->_hud.cl2_g = v65;
                    yw->_hud.cl2_b = v64;

                    yw_RenderVector2D(yw, v36, v77, v78, v83, -v35, v35, v83, v74, v80, a11, func, 0, true);
                }
            }
        }
    }
}

void yw_RenderCursorOverUnit(NC_STACK_ypaworld *yw, NC_STACK_ypabact *bact)
{
    float v6 = bact->_position.x - yw->_viewerPosition.x;
    float v4 = bact->_position.y - yw->_viewerPosition.y;
    float v8 = bact->_position.z - yw->_viewerPosition.z;

    mat3x3 corrected = yw->_viewerRotation;
    GFX::Engine.matrixAspectCorrection(corrected, false);

    float a3  = corrected.m00 * v6 + corrected.m01 * v4 + corrected.m02 * v8;
    float v33 = corrected.m10 * v6 + corrected.m11 * v4 + corrected.m12 * v8;
    float v30 = corrected.m20 * v6 + corrected.m21 * v4 + corrected.m22 * v8;

    if ( v30 > 30.0 && a3 < v30 )
    {
        if ( a3 > -v30 && v33 < v30 && v33 > -v30 )
        {
            SDL_Color v11 = yw->GetColor(bact->_owner);
            UAskeleton::Data *v12 = yw->_hud.sklts_intern[13];

            float a3a = a3 / v30;
            float v34 = v33 / v30;

            if ( v12 )
            {
                float a4 = v34 - 0.08;

                if ( bact->IsParentMyRobo() && bact->_owner == yw->_userRobo->_owner )
                {
                    yw_RenderVector2D(yw, v12, a3a, a4, 1.0, 0.0, 0.0, 1.0, 0.015, 0.02, v11, NULL, NULL, true);
                    yw_RenderVector2D(yw, v12, a3a, a4, 1.0, 0.0, 0.0, 1.0, 0.005, 0.00666, v11, NULL, NULL, true);
                }
                else
                {
                    yw_RenderVector2D(yw, v12, a3a, a4, 1.0, 0.0, 0.0, 1.0, 0.0075, 0.01, v11, NULL, NULL, true);
                }
            }
        }
    }
}









void sb_0x4d7c08__sub0__sub4__sub2__sub0(NC_STACK_ypaworld *yw)
{
    // Render units on radare

    CmdStream buf;
    buf.reserve(8192);
    
    FontUA::select_tileset(&buf, 61);

    float v6 = yw->_screenSize.x / 2;
    float v7 = yw->_screenSize.y / 2;

    robo_map.field_1F8 = dround((robo_map.field_25C - robo_map.field_254) * v6);
    robo_map.field_1FC = dround((robo_map.field_260 - robo_map.field_258) * v7);

    robo_map.field_1F0 = dround(robo_map.field_1D8 / robo_map.field_1E0) - (robo_map.field_1F8 / 2);
    robo_map.field_1F4 = -dround(robo_map.field_1DC / robo_map.field_1E4) - (robo_map.field_1FC / 2);

    robo_map.field_200 = dround(v6 * robo_map.field_254);
    robo_map.field_204 = dround(v7 * robo_map.field_258);

    Common::Rect drect;
    drect.left = robo_map.field_200;
    drect.top = robo_map.field_204;
    drect.right = robo_map.field_1F8 + robo_map.field_200 - 1;
    drect.bottom = robo_map.field_1FC + robo_map.field_204 - 1;

    GFX::Engine.raster_func211(drect);

    int v14 = dround(robo_map.field_1F0 * robo_map.field_1E0) / World::CVSectorLength;
    int v29 = dround(robo_map.field_1F4 * robo_map.field_1E4) / World::CVSectorLength;
    int v28 = dround( (robo_map.field_1F8 + robo_map.field_1F0) * robo_map.field_1E0 ) / World::CVSectorLength;
    int v30 = dround( (robo_map.field_1FC + robo_map.field_1F4) * robo_map.field_1E4 ) / World::CVSectorLength;

    if ( v14 < 1 )
        v14 = 1;

    if ( v29 < 1 )
        v29 = 1;

    if ( v28 >= yw->_mapSize.x )
        v28 = yw->_mapSize.x - 1;

    if ( v30 >= yw->_mapSize.y )
        v30 = yw->_mapSize.y - 1;

    int v38 = 0;

    for (int i = v29; i <= v30; i++ )
    {
        for (int j = v14; j <= v28; j++ )
        {
            if ( v38 < 512 ) // Units maximum?
            {
                cellArea &v17 = yw->_cells(j, i);

                if ( robo_map.MapViewMask & v17.view_mask )
                {
                    for( NC_STACK_ypabact* &bact : v17.unitsList )
                    {
                        int v19 = 0;
                        if ( robo_map.IsOpen() )
                        {
                            Common::PointRect r { robo_map.x - (yw->_screenSize.x / 2)
                                                , robo_map.y - (yw->_screenSize.y / 2)
                                                , robo_map.w
                                                , robo_map.h };

                            if ( r.IsIn( sub_4F681C( bact->_position.XZ() ) ) )
                                v19 = 1;
                        }

                        if ( bact->_bact_type == BACT_TYPES_ROBO )
                        {
                            if ( !v19 )
                            {
                                FontUA::select_tileset(&buf, 1);

                                sub_4F6DFC(yw, &buf, yw->_guiTiles[1]->h, yw->_guiTiles[1]->map[24].w, bact, 0);

                                FontUA::select_tileset(&buf, 61);

                                v38++;
                            }
                        }
                        else if ( bact->_bact_type == BACT_TYPES_GUN )
                        {
                            NC_STACK_ypagun *gun = (NC_STACK_ypagun *)bact;

                            if ( (!gun->IsRoboGun() || bact == yw->_userUnit) && !v19 )
                            {
                                sub_4F6DFC(yw, &buf, 7, 7, bact, 0);

                                v38++;
                            }
                        }
                        else if ( !v19 )
                        {
                            sub_4F6DFC(yw, &buf, 7, 7, bact, 0);

                            v38++;
                        }
                    }
                }
            }
        }
    }

    FontUA::set_end(&buf);

    GFX::Engine.ProcessDrawSeq(buf);
}

void yw_RenderHUDRadare(NC_STACK_ypaworld *yw)
{
    float v12 = robo_map.field_1D8;
    float v15 = robo_map.field_1DC;
    float v14 = robo_map.field_1E0;
    float v13 = robo_map.field_1E4;
    int v7 = robo_map.field_1EC;
    int32_t v8 = robo_map.MapViewMask;
    int v9 = robo_map.field_1EE;

    robo_map.field_1EC = 1;
    robo_map.MapViewMask = -1;
    robo_map.field_1E8 |= 0x100;
    robo_map.field_1EE = 3;
    robo_map.field_1D8 = yw->_viewerBact->_position.x;
    robo_map.field_1DC = yw->_viewerBact->_position.z;
    robo_map.field_1E0 = 4800.0 / ((float)(yw->_screenSize.x / 2) * (robo_map.field_25C - robo_map.field_254));
    robo_map.field_1E4 = 4800.0 / ((float)(yw->_screenSize.y / 2) * (robo_map.field_260 - robo_map.field_258));

    float v19 = yw->_viewerRotation.m20;
    float v17 = yw->_viewerRotation.m22;

    float v18, v20;

    float v16 = sqrt( POW2(v17) + POW2(v19));
    if ( v16 <= 0.0 )
    {
        v18 = 1.0;
        v20 = 0.0;
    }
    else
    {
        v20 = v19 / v16;
        v18 = v17 / v16;
    }
    robo_map.field_264 = v18;

    flt_5164F4 = -v20;
    flt_516504 = v20;
    flt_51650C = v18;

    sb_0x4d7c08__sub0__sub4__sub2__sub0(yw);

    robo_map.field_1EC = v7;
    robo_map.field_1EE = v9;
    robo_map.field_1D8 = v12;
    robo_map.MapViewMask = v8;
    robo_map.field_1DC = v15;
    robo_map.field_1E0 = v14;
    robo_map.field_1E8 &= 0xFFFFFEFF;
    robo_map.field_1E4 = v13;
}


struct aab
{
    int a;
    int b;
};

int sub_47F360(const void *a1, const void *a2)
{
    return (((const aab *)a2)->b) - (((const aab *)a1)->b);
}

void sb_0x4d7c08__sub0__sub2__sub1(NC_STACK_ypaworld *yw, CmdStream *cur, const std::array<World::TPlayerStatus, World::CVFractionsCount> &statuses, int a3)
{
    if ( yw->_isNetGame )
    {
        aab v25[8];

        int nums = 0;

        for (int i = 0; i < 8; i++)
        {
            if ( (1 << i) & yw->_levelInfo.OwnerMask )
            {
                v25[nums].a = i;
                v25[nums].b = statuses[i].Score;
                nums++;
            }
        }

        qsort(v25, nums, sizeof(aab), sub_47F360);

        for (int i = 0; i < nums; i++)
        {
            int clrid;
            
            FontUA::ColumnItem a4a[2];

            switch ( v25[i].a )
            {
            case 1:
                a4a[0].txt = Locale::Text::Advanced(Locale::ADV_RESIST);
                clrid = 1;
                break;

            case 2:
                a4a[0].txt = Locale::Text::Advanced(Locale::ADV_SULG);
                clrid = 2;
                break;

            case 3:
                a4a[0].txt = Locale::Text::Advanced(Locale::ADV_MYKO);
                clrid = 3;
                break;

            case 4:
                a4a[0].txt = Locale::Text::Advanced(Locale::ADV_TAER);
                clrid = 4;
                break;

            case 5:
                a4a[0].txt = Locale::Text::Advanced(Locale::ADV_BLKSCT);
                clrid = 5;
                break;

            case 6:
                a4a[0].txt = Locale::Text::Advanced(Locale::ADV_GHOR);
                clrid = 6;
                break;

            default:
                a4a[0].txt = Locale::Text::Advanced(Locale::ADV_NEUTRAL);
                clrid = 7;
                break;
            }

            FontUA::set_txtColor(cur, yw->_iniColors[clrid].r, yw->_iniColors[clrid].g, yw->_iniColors[clrid].b);

            a4a[0].spaceChar = 32;
            a4a[0].prefixChar = 0;
            a4a[0].postfixChar = 0;
            a4a[0].fontID = 15;
            a4a[0].flags = 36;
            a4a[0].width = a3 * 0.5;

            a4a[1].txt = fmt::sprintf("%d", statuses[ v25[i].a ].Score);
            a4a[1].width = a3 * 0.5;
            a4a[1].fontID = 15;
            a4a[1].spaceChar = 32;
            a4a[1].flags = 36;
            a4a[1].prefixChar = 0;
            a4a[1].postfixChar = 0;

            FormateColumnItem(yw, cur, 2, a4a);

            FontUA::next_line(cur);
        }

        FontUA::next_line(cur);
    }
}


void sb_0x4d7c08__sub0__sub2__sub0(NC_STACK_ypaworld *yw, CmdStream *cur, int a3)
{
    if ( yw->_isNetGame )
    {
        if ( yw->_countUnitsPerOwner[ yw->_userRobo->_owner ] <= yw->_levelUnitLimit )
            FontUA::set_txtColor(cur, yw->_iniColors[63].r, yw->_iniColors[63].g, yw->_iniColors[63].b);
        else
            FontUA::set_txtColor(cur, yw->_iniColors[6].r, yw->_iniColors[6].g, yw->_iniColors[6].b);

        FontUA::ColumnItem a4[2];

        a4[0].txt = Locale::Text::Advanced(Locale::ADV_UNITS);
        a4[0].width = a3 * 0.5;
        a4[0].spaceChar = 32;
        a4[0].fontID = 15;
        a4[0].prefixChar = 0;
        a4[0].postfixChar = 0;
        a4[0].flags = 36;

        a4[1].txt = fmt::sprintf("%d / %d", yw->_countUnitsPerOwner[ yw->_userRobo->_owner ], yw->_levelUnitLimit);
        a4[1].width = a3 * 0.5;
        a4[1].fontID = 15;
        a4[1].postfixChar = 0;
        a4[1].spaceChar = 32;
        a4[1].flags = 36;
        a4[1].prefixChar = 0;

        FormateColumnItem(yw, cur, 2, a4);

        FontUA::next_line(cur);
    }
}

void sb_0x4d7c08__sub0__sub2(NC_STACK_ypaworld *yw)
{
    CmdStream buf;
    buf.reserve(1024);

    int v25 = 2 * yw->_screenSize.x / 3;
    int v2 = yw->_screenSize.x - v25;

    FontUA::select_tileset(&buf, 15);
    FontUA::set_xpos(&buf, v25);
    FontUA::set_ypos(&buf, up_panel.field_1CC + (yw->_fontH / 2));

    sb_0x4d7c08__sub0__sub2__sub0(yw, &buf, v2);
    sb_0x4d7c08__sub0__sub2__sub1(yw, &buf, yw->_gameplayStats, v2);

    for (const TMapSuperItem &sitem : yw->_levelInfo.SuperItems)
    {
        if ( sitem.Type != 0 )
        {
            std::string timeStr;
            std::string typeStr = "SUPER ITEM";

            if (sitem.Type == TMapSuperItem::TYPE_BOMB)
                typeStr = Locale::Text::Common(Locale::CMN_BOMBNAME);
            else if ( sitem.Type == TMapSuperItem::TYPE_WAVE )
                typeStr = Locale::Text::Common(Locale::CMN_WAVENAME);

            int v23 = 0;

            if ( sitem.State == TMapSuperItem::STATE_ACTIVE || sitem.State == TMapSuperItem::STATE_STOPPED )
            {
                int v10 = (sitem.CountDown + 1023) / 1024;

                if ( v10 < 0 )
                    v10 = 0;

                timeStr = fmt::sprintf("%s: %02d:%02d", typeStr, v10 / 60 % 60, v10 % 60);

                v23 = 1;
            }
            else if ( sitem.State == TMapSuperItem::STATE_TRIGGED )
            {
                timeStr = fmt::sprintf("%s: %s", typeStr,  Locale::Text::Advanced(Locale::ADV_TRIGGERED) );

                v23 = 1;
            }

            if ( v23 )
            {
                FontUA::set_xpos(&buf, v25);

                FontUA::set_txtColor(&buf, yw->_iniColors[sitem.ActivateOwner].r, yw->_iniColors[sitem.ActivateOwner].g, yw->_iniColors[sitem.ActivateOwner].b);

                FontUA::FormateClippedText(yw->_guiTiles[15], &buf, timeStr.c_str(), yw->_screenSize.x - v25, 32);

                FontUA::next_line(&buf);
            }
        }
    }

    FontUA::set_end(&buf);

    GFX::Engine.ProcessDrawSeq(buf);
}




void ypaworld_func2__sub0__sub1(NC_STACK_ypaworld *yw, NC_STACK_ypabact *bact1, NC_STACK_ypabact *bact2)
{
    if ( bact2->_bact_type == BACT_TYPES_ROBO )
    {
        if ( yw->_roboMapStatus.Valid )
        {
            if ( yw->_roboMapStatus.IsOpen )
            {
                yw->GuiWinOpen( &robo_map );
                yw->GuiWinToFront( &robo_map );
            }
            else
                yw->GuiWinClose( &robo_map );

            robo_map.x = yw->_roboMapStatus.Rect.x;
            robo_map.y = yw->_roboMapStatus.Rect.y;
            robo_map.w = yw->_roboMapStatus.Rect.w;
            robo_map.h = yw->_roboMapStatus.Rect.h;
            robo_map.field_1EC = yw->_roboMapStatus.Data[0];
            robo_map.field_1ED = yw->_roboMapStatus.Data[1];
            robo_map.field_1EE = yw->_roboMapStatus.Data[2];
            robo_map.field_208 = yw->_roboMapStatus.Data[3];
            robo_map.field_20A = yw->_roboMapStatus.Data[4];
            robo_map.field_20C = yw->_roboMapStatus.Data[5];
            robo_map.field_20E = yw->_roboMapStatus.Data[6];

            sub_4C1970(yw, 0);
        }

        if ( yw->_roboFinderStatus.Valid )
        {
            if ( yw->_roboFinderStatus.IsOpen )
            {
                yw->GuiWinOpen( &squadron_manager );
                yw->GuiWinToFront( &squadron_manager );
            }
            else
                yw->GuiWinClose( &squadron_manager );

            squadron_manager.x = yw->_roboFinderStatus.Rect.x;
            squadron_manager.y = yw->_roboFinderStatus.Rect.y;
            squadron_manager.w = yw->_roboFinderStatus.Rect.w;
            squadron_manager.h = yw->_roboFinderStatus.Rect.h;

            squadron_manager.SetRect(yw, -2, -2);
        }
    }
    else if ( bact1->_bact_type == BACT_TYPES_ROBO )
    {
        if ( yw->_vhclMapStatus.Valid )
        {
            if ( yw->_vhclMapStatus.IsOpen )
            {
                yw->GuiWinOpen( &robo_map );
                yw->GuiWinToFront( &robo_map );
            }
            else
                yw->GuiWinClose( &robo_map );

            robo_map.x = yw->_vhclMapStatus.Rect.x;
            robo_map.y = yw->_vhclMapStatus.Rect.y;
            robo_map.w = yw->_vhclMapStatus.Rect.w;
            robo_map.h = yw->_vhclMapStatus.Rect.h;
            robo_map.field_1EC = yw->_vhclMapStatus.Data[0];
            robo_map.field_1ED = yw->_vhclMapStatus.Data[1];
            robo_map.field_1EE = yw->_vhclMapStatus.Data[2];
            robo_map.field_208 = yw->_vhclMapStatus.Data[3];
            robo_map.field_20A = yw->_vhclMapStatus.Data[4];
            robo_map.field_20C = yw->_vhclMapStatus.Data[5];
            robo_map.field_20E = yw->_vhclMapStatus.Data[6];

            sub_4C1970(yw, 0);
        }

        if ( yw->_vhclFinderStatus.Valid )
        {
            if ( yw->_vhclFinderStatus.IsOpen )
            {
                yw->GuiWinOpen( &squadron_manager );
                yw->GuiWinToFront( &squadron_manager );
            }
            else
                yw->GuiWinClose( &squadron_manager );

            squadron_manager.x = yw->_vhclFinderStatus.Rect.x;
            squadron_manager.y = yw->_vhclFinderStatus.Rect.y;
            squadron_manager.w = yw->_vhclFinderStatus.Rect.w;
            squadron_manager.h = yw->_vhclFinderStatus.Rect.h;

            squadron_manager.SetRect(yw, -2, -2);
        }
    }
    else if ( bact1->_status == BACT_STATUS_DEAD )
    {
        if ( yw->_vhclMapStatus.Valid )
        {
            if ( yw->_vhclMapStatus.IsOpen )
            {
                yw->GuiWinOpen( &robo_map );
                yw->GuiWinToFront( &robo_map );
            }
        }

        if ( yw->_vhclFinderStatus.Valid )
        {
            if ( yw->_vhclFinderStatus.IsOpen )
            {
                yw->GuiWinOpen( &squadron_manager );
                yw->GuiWinToFront( &squadron_manager );
            }
        }

        if ( bact2->_bact_type != BACT_TYPES_ROBO )
            yw->_invulnerable = 1;
    }

    if ( bact2->_bact_type != BACT_TYPES_ROBO )
        robo_map.field_1ED = 1;
}










int NC_STACK_ypaworld::yw_MouseFindCreationPoint(TClickBoxInf *winp)
{
    const World::TVhclProto &vhcl = _vhclProtos[bzda.field_2DC[bzda.field_8EC]];

    vec3d v47( (float)(winp->move.ScreenPos.x - (_screenSize.x / 2)) / (float)(_screenSize.x / 2),
               (float)(winp->move.ScreenPos.y - (_screenSize.y / 2)) / (float)(_screenSize.y / 2),
               1.0 );

    v47.normalise();

    float v63 = vhcl.radius * 4.0 + 200.0;

    float v62 = 0.0;

    if ( v63 > 0.0 )
    {
        vec3d v51 = v47 * v63;

        while ( v62 < v63 )
        {
            float v60 = 0.0;

            while ( v60 < C_2PI )
            {

                vec3d v55 = v51 + vec3d(v62 * cos(v60),  v62 * sin(v60),  0.0);

                mat3x3 corrected = _viewerRotation;
                GFX::Engine.matrixAspectCorrection(corrected, true);

                vec3d v37 = corrected.Transpose().Transform(v55);

                ypaworld_arg136 arg149;
                arg149.stPos = _viewerPosition;
                arg149.vect = v37;
                arg149.flags = 0;

                ypaworld_func149(&arg149);

                if ( !arg149.isect )
                {
                    float v48 = v37.length();

                    if ( v48 > 0.0 )
                        v37 /= v48;

                    _mouseVector = v37;
                    _mouseSelDistance = v48;

                    return 1;
                }

                v60 += 0.349;
            }

            v62 += v63 * 0.1;
        }
    }

    return 0;
}

int NC_STACK_ypaworld::sb_0x4d3d44(TClickBoxInf *winp)
{
    if ( _guiActFlags & 8 || bzda.field_8EC == -1 )
        return 4;

    NC_STACK_yparobo *robo = dynamic_cast<NC_STACK_yparobo *>(_userRobo);

    int a4 = robo->getROBO_battVehicle();

    if ( _updateMessage.energy > a4 )
        return 2;


    if ( !yw_MouseFindCreationPoint(winp) )
        return 1;

    if ( _isNetGame && !_levelUnitLimitType && _levelUnitLimit <= _countUnitsPerOwner[_userRobo->_owner] )
        return 3;

    return 0;
}

int NC_STACK_ypaworld::UserActBuildCheck()
{
    if ( !(_guiActFlags & 0x10) || bzda.field_8F4 == -1 )
        return 1; // NO with no tip

    NC_STACK_yparobo *robo = dynamic_cast<NC_STACK_yparobo *>(_userRobo);

    int a4 = robo->getROBO_battVehicle();

    if ( _updateMessage.energy > a4 )
        return 6; // TIP_NOENERGY

    if ( _cellOnMouse->owner && _cellOnMouse->owner != _userRobo->_owner )
        return 2; // TIP_NOTOWN

    Common::Point cellDist = _cellOnMouse->CellId.AbsDistance( _userRobo->_cellId );

    if ( cellDist.IsNull() || StationFlightGame::HullOver(this, _cellOnMouse->CellId.x, _cellOnMouse->CellId.y) )
        return 3; // TIP_BUILD_TOOCLOSE (a station that flies: also a sector its hull reaches into)

    if ( cellDist.x > 1 || cellDist.y > 1 )
        return 4; // TIP_BUILD_TOOFAR

    if ( _cellOnMouse->PurposeType == cellArea::PT_CONSTRUCTING ||
         (!_allowMultiBuildLevel && IsAnyBuildingProcess(_playerOwner)) )
        return 5; // TIP_BUILD_INPROC

    if ( _cellOnMouse->PurposeType == cellArea::PT_TECHUPGRADE || 
         _cellOnMouse->PurposeType == cellArea::PT_GATECLOSED || 
         _cellOnMouse->PurposeType == cellArea::PT_GATEOPENED || 
         _cellOnMouse->PurposeType == cellArea::PT_STOUDSON || 
         (_cellOnMouse->PurposeType == cellArea::PT_TECHDEACTIVE && _isNetGame) )
        return 1; // NO with no tip

    return 0; // Can build
}


int NC_STACK_ypaworld::ypaworld_func64__sub21__sub3()
{
    if ( !(_guiActFlags & 0x10) )
        return 6;

    if ( StationFlightGame::Flies() )
    {
        // a shared mission on Flies: the click flies the station there, free and anywhere in the map; nothing of a
        // sector the side does not see is judged here (src/station_flight.h)
        _updateMessage.energy = 0;
        switch ( StationFlightGame::OrderCheck(this, dynamic_cast<NC_STACK_yparobo *>(_userRobo), _cellMouseIsectPos.x, _cellMouseIsectPos.z) )
        {
        case StationFlight::FLY_OK:
            return 0;
        case StationFlight::FLY_TOO_CLOSE:
            return 4;
        case StationFlight::FLY_STATION:
        case StationFlight::FLY_BUILDING:
            return 5;   // the landing site (a seen sector) is under construction or another side's station is there
        default:
            return 6;   // not normal, or its gate exit has begun
        }
    }

    if ( !_cellOnMouse->IsCanSee(_userRobo->_owner) )
        return 3;

    if ( _cellOnMouse->PurposeType == cellArea::PT_CONSTRUCTING )
        return 6;

    float v5 = _cellMouseIsectPos.x - _userRobo->_position.x;
    float v6 = _cellMouseIsectPos.y - _userRobo->_position.y;
    float v8 = _cellMouseIsectPos.z - _userRobo->_position.z;

    float v15 = sqrt(POW2(v5) + POW2(v6) + POW2(v8));

    if ( v15 < 100.0 )
        return 4;

    int v18 = 0;

    if ( _cellOnMouse->PurposeType != cellArea::PT_GATEOPENED && (_cellOnMouse->PurposeType != cellArea::PT_POWERSTATION || _cellOnMouse->owner != _userRobo->_owner) )
    {
        v18 = (POW2(v15) / 230.4);
    }

    NC_STACK_yparobo *robo = dynamic_cast<NC_STACK_yparobo *>(_userRobo);

    int a4 = robo->getROBO_battBeam();

    _updateMessage.energy = v18;

    if ( v18 > a4 )
        return 1;

    for ( NC_STACK_ypabact* &v11 : _cellOnMouse->unitsList )
    {
        if ( v11->_bact_type == BACT_TYPES_ROBO && v11->_status != BACT_STATUS_DEAD && v11->_owner != _userRobo->_owner )
            return 5;
    }

    float v20 = 100000.0;
    float v19 = -100000.0;

    ypaworld_arg136 arg136;
    arg136.vect.x = 0;
    arg136.vect.y = 50000.0;
    arg136.vect.z = 0;
    arg136.flags = 0;

    for (int j = -3; j <= 3; j++)
    {
        for (int i = -3; i <= 3; i++)
        {
            arg136.stPos.y = -25000.0;
            arg136.stPos.x = _cellMouseIsectPos.x - j * 57.14285714285715;
            arg136.stPos.z = _cellMouseIsectPos.z - i * 57.14285714285715;

            ypaworld_func136(&arg136);

            if ( arg136.isect )
            {
                if ( arg136.isectPos.y < v20 )
                    v20 = arg136.isectPos.y;

                if ( arg136.isectPos.y > v19 )
                    v19 = arg136.isectPos.y;
            }
        }
    }

    if ( abs(v19 - v20) > 800 )
        return 2;

    if ( _cellMouseIsectPos.x < 1500.0 || _cellMouseIsectPos.z > -1500.0 || _cellMouseIsectPos.x > _mapLength.x - 1500.0 || _cellMouseIsectPos.z < 1500.0 - _mapLength.y )
        return 2;

    _cellMouseIsectPos.y = v20 - _userRobo->_height;
    return 0;
}

// Shift-click routes (src/route_queue.h): the 1998 rules, plus Input Settings "Shift adds to route"
// (off by default), with which every click made while Shift is down adds to the squad's route.
int NC_STACK_ypaworld::ypaworld_func64__sub21__sub4(TInputState *arg, int a3)
{
#ifdef __ANDROID__
    const bool appendOn = false; // desktop mouse orders only: the Quest app keeps the 1998 rules (an imported desktop profile too)
#else
    const bool appendOn = (_preferences & World::PREF_ROUTE_APPEND) != 0;
#endif

    if ( !_makingWaypointsMode && arg->Buttons.Is(4) )
    {
        _makingWaypointsMode = true;
        _waypointCount = 0;
        // 1998: the frame that sees Shift go down only notes it; with the option on, a click
        // in that same frame is a Shift-click too (and must never become a plain move order)
        if ( !RouteQueue::ClickOnShiftDown(appendOn) )
            return a3;
    }

    if ( _makingWaypointsMode && !(arg->Buttons.Is(4)) )
    {
        _makingWaypointsMode = false;
        return a3;
    }

    if ( _makingWaypointsMode   &&   a3 == World::DOACTION_2 &&   arg->ClickInf.flag & TClickBoxInf::FLAG_LM_DOWN )
    {
        const NC_STACK_ypabact *cmdr = (_activeCmdrRemapIndex >= 0 && _activeCmdrRemapIndex < (int)_cmdrsRemap.size())
                                       ? _cmdrsRemap[_activeCmdrRemapIndex] : NULL;
        const bool on = appendOn && cmdr;
        // option on: another squad selected while Shift stays down starts its own count and loop point
        if ( on && _waypointCount && cmdr->_commandID != _waypointCmdrId )
            _waypointCount = 0;

        // a shared guest: a refused or undecidable click of this hold starts it over (its count and loop point)
        if ( CoopTargets::g_guest && CoopTargets::TakeHoldReset() )
            _waypointCount = 0;
        RouteQueue::Squad sq;
        CoopTargets::RouteState host;   // a shared guest: the host's state of the squad, with this hold's clicks applied
        if ( cmdr && CoopTargets::g_guest )
        {
            host = CoopTargets::ClickState(cmdr);
            sq.onRoute = host.onRoute;
            sq.loop = host.loop;
            sq.count = host.count;
            sq.cellTarget = host.cellTarget;
            sq.attacking = host.attacking;
        }
        else if ( cmdr )
        {
            sq.onRoute = (cmdr->_status_flg & BACT_STFLAG_WAYPOINT) != 0;
            sq.loop = (cmdr->_status_flg & BACT_STFLAG_WAYPOINTCCL) != 0;
            sq.count = cmdr->_waypoints_count;
            sq.cellTarget = cmdr->_primTtype == BACT_TGT_TYPE_CELL;
            // an attack: a unit target, or the 1998 ground path towards one (the enemy kept in _m_cmdID)
            sq.attacking = cmdr->_primTtype == BACT_TGT_TYPE_UNIT || cmdr->_m_cmdID != 0;
        }
        const bool nearFirst = _waypointCount && (_firstWaypointPosition.XZ() - _cellMouseIsectPos.XZ()).length() < 100.0;
        const RouteQueue::Click c = RouteQueue::Decide(on, _waypointCount, nearFirst, sq);

        if ( on && getenv("UA_ROUTE_LOG") )
        {
            static const char *const names[] = {"new route", "add (1998)", "loop", "after target", "add to route", "route full"};
            printf("route: Shift-click %d -> %s (route %d points, loop %d, map target %d, attacking %d)\n", _waypointCount + 1,
                   names[c], sq.count, sq.loop ? 1 : 0, sq.cellTarget ? 1 : 0, sq.attacking ? 1 : 0);
        }

        if ( c == RouteQueue::CLICK_FULL )
        {
            // keep the route, say why the stop was not added (no order this click)
            RouteFullNotice();
            return World::DOACTION_0;
        }

        if ( !_waypointCount )
        {
            // the loop-closing click goes back to where this route starts
            if ( c == RouteQueue::CLICK_APPEND )
                _firstWaypointPosition = CoopTargets::g_guest ? vec3d(host.first[0], 0.0, host.first[1]) : cmdr->_waypoints[0];
            else if ( c == RouteQueue::CLICK_AFTER )
                _firstWaypointPosition = CoopTargets::g_guest ? vec3d(host.target[0], 0.0, host.target[1]) : cmdr->_primTpos;
            else
                _firstWaypointPosition = _cellMouseIsectPos;
            if ( cmdr )
                _waypointCmdrId = cmdr->_commandID;
        }
        _waypointCount++;

        switch ( c )
        {
        case RouteQueue::CLICK_CYCLE:  return World::DOACTION_WP_CYCLE;
        case RouteQueue::CLICK_ADD:    return World::DOACTION_WP_ADD;
        case RouteQueue::CLICK_AFTER:  return World::DOACTION_WP_AFTER;
        case RouteQueue::CLICK_APPEND: return World::DOACTION_WP_APPEND;
        default:                       return World::DOACTION_WP_BEGIN;
        }
    }

    return a3;
}

// "The route is full (32 stops)." with the error sound: a Shift-click stop that does not fit
void NC_STACK_ypaworld::RouteFullNotice()
{
    yw_arg159 m;
    m.txt = Locale::Text::Advanced(Locale::ADV_ROUTE_FULL);
    m.unit = NULL;
    m.Priority = 100;
    m.MsgID = 0;
    ypaworld_func159(&m);
    if ( _GameShell )
        SFXEngine::SFXe.startSound(&_GameShell->samples1_info, World::SOUND_ID_ERROR);
    printf("route: the route is full, stop not added\n");
}

bool NC_STACK_ypaworld::ypaworld_func64__sub21__sub6(TClickBoxInf *winp)
{
    if ( winp->flag & TClickBoxInf::FLAG_DBL_CLICK
            && _bactPrevClicked
            && Common::ABS(winp->move.ScreenPos.x - _prevMousePos.x) < 4
            && Common::ABS(winp->move.ScreenPos.y - _prevMousePos.y) < 4 )
    {
        _prevMousePos = Common::Point();

        _bactOnMouse = _bactPrevClicked;
        _bactPrevClicked = NULL;

        _guiActFlags |= 0x20;

        return true;
    }
    else
    {
        if ( (winp->flag & TClickBoxInf::FLAG_LM_DOWN)   &&   _guiActFlags & 0x20   &&   _userRobo->_owner == _bactOnMouse->_owner )
        {
            _bactPrevClicked = _bactOnMouse;
            _prevMousePos = winp->move.ScreenPos;
        }
        else if ( winp->flag & TClickBoxInf::FLAG_LM_DOWN )
        {
            if ( !(_guiActFlags & 0x20) )
            {
                _bactPrevClicked = NULL;
                _prevMousePos = Common::Point();
            }
        }
    }
    return false;
}


void NC_STACK_ypaworld::ypaworld_func64__sub21__sub1__sub0(TInputState *arg)
{
    _guiActFlags = 0;

    TClickBoxInf *winp = &arg->ClickInf;

    if ( arg->ClickInf.flag & TClickBoxInf::FLAG_OK )
    {
        if ( winp->selected_btn )
        {
            _guiActFlags |= 4;

            if ( winp->selected_btn == &robo_map )
            {
                if ( winp->selected_btnID == 17 )
                    _guiActFlags |= 8;
            }
            else if ( winp->selected_btn == &squadron_manager )
            {
                if ( winp->selected_btnID >= 8 && (int32_t)(squadron_manager.firstShownEntries + winp->selected_btnID - 8) < squadron_manager.numEntries )
                    _guiActFlags |= 0x40;
            }
        }

        if ( bzda.field_1D0 == 8 )
            _guiActFlags |= 2;
        else if ( bzda.field_1D0 == 1 || bzda.field_1D0 == 2 || bzda.field_1D0 == 4 || bzda.field_1D0 == 16 || bzda.field_1D0 == 32 )
            _guiActFlags |= 0x83;
    }
}

void NC_STACK_ypaworld::yw_MAP_MouseSelect(TClickBoxInf *winp)
{
    int v23 = winp->move.BtnPos.x + robo_map.field_1D8 / robo_map.field_1E0 - (robo_map.field_1F8 / 2);
    int v24 = winp->move.BtnPos.y - (robo_map.field_1DC / robo_map.field_1E4) - (robo_map.field_1FC / 2);

    int v9 = robo_map.field_1EE + 2;

    Common::Point pt( v23 >> v9, v24 >> v9);

    if ( IsGamePlaySector( pt ) )
    {
        cellArea &cell = _cells( pt );

        // a shared co-op mission: a middle click pings the place (src/coop_ping.h); a unit within the 8 map pixels the
        // selection below uses counts as clicked
        if ( (winp->flag & TClickBoxInf::FLAG_MM_DOWN) && CoopPing::On() )
            CoopPing::MapClick(this, (float)v23 * robo_map.field_1E0 + 0.5f, -((float)v24 * robo_map.field_1E4 + 0.75f),
                               8.0f * robo_map.field_1E0);

        if ( _guiActFlags & 1 )
        {
            _cellOnMouse = &cell;
            _guiActFlags |= 0x10;
            _cellMouseIsectPos.x = (float)v23 * robo_map.field_1E0 + 0.5;
            _cellMouseIsectPos.y = cell.height;
            _cellMouseIsectPos.z = -((float)v24 * robo_map.field_1E4 + 0.75);
        }

        if ( _guiActFlags & 2 && !(bzda.field_1D0 & 0x30) && cell.IsCanSee(_userRobo->_owner) )
        {

            int v16 = 0;

            while ( v16 < 2 )
            {
                for( NC_STACK_ypabact* &v17 : cell.unitsList )
                {
                    if ( (v16 != 1 || v17->_owner != _userRobo->_owner) && (v16 || v17->_owner == _userRobo->_owner) )
                    {
                        if ( v17->_status != BACT_STATUS_CREATE && v17->_status != BACT_STATUS_DEAD && v17->_status != BACT_STATUS_BEAM && v17->_bact_type != BACT_TYPES_MISSLE )
                        {
                            int v19 = v17->_position.x / robo_map.field_1E0;
                            int v20 = v17->_position.z / robo_map.field_1E4;

                            if ( abs(v19 - v23) <= 8 && abs(-v20 - v24) <= 8 )
                            {
                                _guiActFlags |= 0x20;

                                _bactOnMouse = v17;
                                _guiActFlags &= ~0x10;

                                v16 = 2;
                                break;
                            }
                        }
                    }
                }

                v16++;
            }
        }
    }
}

void NC_STACK_ypaworld::yw_SMAN_MouseSelect(TClickBoxInf *winp)
{
    if ( _guiActFlags & 2 )
    {
        int v3 = winp->selected_btnID - 8;

        NC_STACK_ypabact *v4 = sub_4C7B0C(v3, winp->move.BtnPos.x);

        if ( v4 )
        {
            if ( v4->_status != BACT_STATUS_CREATE && v4->_status != BACT_STATUS_DEAD && v4->_status != BACT_STATUS_BEAM )
            {
                _bactOnMouse = v4;
                _guiActFlags |= 0x20;
            }
        }
        else
        {
            v4 = squadron_manager.squads[v3];

            if ( v4 )
            {
                if ( v4->_status == BACT_STATUS_CREATE || v4->_status == BACT_STATUS_BEAM || v4->_status == BACT_STATUS_DEAD )
                    v4 = NULL;

                if ( v4 )
                {
                    _bactOnMouse = v4;
                    _guiActFlags |= 0x20;
                }
            }
        }
    }
}

void NC_STACK_ypaworld::ypaworld_func64__sub21__sub1__sub3__sub0(TClickBoxInf *winp)
{
    float v3 = (float)(winp->move.ScreenPos.x - (_screenSize.x / 2)) / (float)(_screenSize.x / 2);
    float v4 = (float)(winp->move.ScreenPos.y - (_screenSize.y / 2)) / (float)(_screenSize.y / 2);

    mat3x3 corrected = _viewerRotation;
    GFX::Engine.matrixAspectCorrection(corrected, true);

    float v16 = corrected.m00 * v3 + corrected.m10 * v4 + corrected.m20;
    float v17 = corrected.m01 * v3 + corrected.m11 * v4 + corrected.m21;
    float v18 = corrected.m02 * v3 + corrected.m12 * v4 + corrected.m22;

    float v14 = sqrt(POW2(v16) + POW2(v17) + POW2(v18));

    _mouseVector.x = v16 / v14;
    _mouseVector.y = v17 / v14;
    _mouseVector.z = v18 / v14;
}

void NC_STACK_ypaworld::yw_3D_MouseSelect(TClickBoxInf *winp)
{
    ypaworld_func64__sub21__sub1__sub3__sub0(winp);

    yw_arg150 arg150;
    arg150.field_24 = NULL;
    arg150.pos = _viewerPosition;
    arg150.field_18 = _mouseVector * _simVizLimit;   // 0.8.5 range for the same settings (draw distance is rendering only)
    arg150.unit = _viewerBact;

    ypaworld_arg136 arg149;
    arg149.stPos = arg150.pos;
    arg149.vect = arg150.field_18;
    arg149.flags = 0;

    ypaworld_func149(&arg149);

    ypaworld_func150(&arg150);

    // (both are set before they are compared when both hits are new; a hit flag set before this call keeps the
    // distance it came with)
    float v27 = _mouseSelDistance, v28 = _mouseSelDistance;

    if ( arg149.isect )
    {
        _guiActFlags |= 0x10;

        _mouseSelDistance = (arg149.isectPos - _viewerPosition).length();

        v27 = _mouseSelDistance;
    }

    if ( arg150.field_24 )
    {
        _guiActFlags |= 0x20;

        _mouseSelDistance = arg150.field_28;

        v28 = _mouseSelDistance;
    }

    if ( (_guiActFlags & 0x30) == 0x30 )
    {
        if ( v27 >= v28 )
        {
            _mouseSelDistance = v28;
            _guiActFlags &= ~0x10;
        }
        else
        {
            _mouseSelDistance = v27;
            _guiActFlags &= ~0x20;
        }
    }

    if ( _guiActFlags & 0x10 )
    {
        Common::Point tmp = World::PositionToSectorID(arg149.isectPos);

        _cellOnMouse = &_cells(tmp);
        _cellMouseIsectPos = arg149.isectPos;
    }

    if ( _guiActFlags & 0x20 )
    {
        int v20 = 0;

        if ( arg150.field_24->_status == BACT_STATUS_CREATE || arg150.field_24->_status == BACT_STATUS_DEAD || arg150.field_24->_status == BACT_STATUS_BEAM || arg150.field_24->_bact_type == BACT_TYPES_MISSLE )
            v20 = 1;

        if ( v20 )
            _guiActFlags &= ~0x20;
        else
            _bactOnMouse = arg150.field_24;
    }
}


void NC_STACK_ypaworld::yw_MouseSelect(TInputState *arg)
{
    ypaworld_func64__sub21__sub1__sub0(arg);

    if ( _guiActFlags & 4 )
    {
        if ( _guiActFlags & 8 )
        {
            yw_MAP_MouseSelect(&arg->ClickInf);
        }
        else if ( _guiActFlags & 0x40 )
        {
            yw_SMAN_MouseSelect(&arg->ClickInf);
        }
    }
    else
    {
        yw_3D_MouseSelect(&arg->ClickInf);
    }
}

void NC_STACK_ypaworld::ypaworld_func64__sub21__sub7()
{
    _updateMessage.energy = 0;

    if ( bzda.field_1D0 == 2 || bzda.field_1D0 == 4 )
    {
        if ( bzda.field_8EC != -1 )
        {
            _updateMessage.energy = dround(sub_4498F4() * (2 * _vhclProtos[bzda.field_2DC[bzda.field_8EC]].energy));
        }
    }
    else if ( bzda.field_1D0 == 16 && bzda.field_8F4 != -1 )
    {
        _updateMessage.energy = dround(sub_4498F4() * _buildProtos[bzda.field_3DC[bzda.field_8F4]].Energy);
    }
}

int sub_4D3C80(NC_STACK_ypaworld *yw)
{
    if ( !yw->_bactOnMouse )
        return 0;

    if ( yw->_bactOnMouse == yw->_userRobo )
        return 0;

    NC_STACK_ypabact *a4 = yw->_bactOnMouse;

    if ( !yw->_bactOnMouse || !yw->_bactOnMouse->_parent )
        return 0;

    if ( yw->_bactOnMouse->_parent != yw->_bactOnMouse->_host_station )
        a4 = yw->_bactOnMouse->_parent;

    if ( !a4 )
        return 0;
    
    yw->_bactOnMouse = a4;
    return 1;
}

void NC_STACK_ypaworld::ypaworld_func64__sub21__sub5(int arg)
{
    switch ( arg )
    {
    case World::DOACTION_8:
        if ( _bactOnMouse->_bact_type != BACT_TYPES_GUN && _bactOnMouse != _userRobo )
        {
            if ( sub_4D3C80(this) )
            {
                _activeCmdrID = _bactOnMouse->_commandID;
                sub_4C40AC();
            }
        }

        if ( _userRobo != _bactOnMouse )
            bzda.field_1D0 = bzda.field_1CC & 1;
        else
            bzda.field_1D0 = bzda.field_1CC & 0x20;
        break;

    case World::DOACTION_2:
        if (ActiveCmdr())
        {
            _updateMessage.user_action = World::DOACTION_2;
            _updateMessage.selectBact = ActiveCmdr();

            if ( _guiActFlags & 0x10 )
            {
                _updateMessage.target_Sect = _cellOnMouse;
                _updateMessage.target_point = _cellMouseIsectPos;
                _updateMessage.target_Bact = NULL;
            }
            else
            {
                _updateMessage.target_Sect = 0;
                _updateMessage.target_Bact = _bactOnMouse;
            }

            bzda.field_1D0 = bzda.field_1CC & 1;
        }
        break;

    case World::DOACTION_WP_BEGIN:
    case World::DOACTION_WP_ADD:
    case World::DOACTION_WP_CYCLE:
    case World::DOACTION_WP_AFTER:
    case World::DOACTION_WP_APPEND:
        if (ActiveCmdr())
        {
            _updateMessage.user_action = arg;
            _updateMessage.selectBact = ActiveCmdr();

            if ( _guiActFlags & 0x30 )
            {
                _updateMessage.target_Sect = _cellOnMouse;
                _updateMessage.target_point = _cellMouseIsectPos;
                _updateMessage.target_Bact = NULL;
            }
        }
        break;

    case World::DOACTION_ADD_UNIT1:
        _updateMessage.user_action = World::DOACTION_ADD_UNIT1;
        _updateMessage.protoID = bzda.field_2DC[bzda.field_8EC];
        _updateMessage.target_point = _mouseVector * _mouseSelDistance + _viewerPosition;

        bzda.field_1D0 = 4;

        _activeCmdrRemapIndex = -1;
        _activeCmdrID = 0;
        break;

    case World::DOACTION_ADD_UNIT2:
        if (ActiveCmdr())
        {
            _updateMessage.user_action = World::DOACTION_ADD_UNIT2;
            _updateMessage.selectBact = ActiveCmdr();

            _updateMessage.protoID = bzda.field_2DC[bzda.field_8EC];
            _updateMessage.target_point = _mouseVector * _mouseSelDistance + _viewerPosition;
        }
        break;

    case World::DOACTION_5:
        sb_0x4c66f8(this, _bactOnMouse, _viewerBact);

        if ( _bactOnMouse->_bact_type != BACT_TYPES_GUN && _bactOnMouse != _userRobo )
        {
            if ( sub_4D3C80(this) )
            {
                _activeCmdrID = _bactOnMouse->_commandID;
                sub_4C40AC();
            }
        }
        break;

    case World::DOACTION_6:
        _updateMessage.user_action = World::DOACTION_6;
        _updateMessage.protoID = bzda.field_3DC[bzda.field_8F4];
        _updateMessage.target_Sect = _cellOnMouse;
        _updateMessage.target_point = _cellMouseIsectPos;
        _updateMessage.target_Bact = NULL;
        bzda.field_1D0 = bzda.field_1CC & 1;
        break;

    case World::DOACTION_10:
        _updateMessage.user_action = World::DOACTION_10;
        _updateMessage.target_Sect = _cellOnMouse;
        _updateMessage.target_point = _cellMouseIsectPos;
        _updateMessage.target_Bact = NULL;
        bzda.field_1D0 = 1;
        break;

    case World::DOACTION_19:
        if ( SharedPlay::ViewRefused(this, _bactOnMouse) )   // a shared station: not into a unit another player drives
            break;
        _viewerBact->setBACT_viewer(false);
        _viewerBact->setBACT_inputting(false);
        _bactOnMouse->setBACT_viewer(true);
        break;

    default:
        return;
    }
}


void NC_STACK_ypaworld::ypaworld_func64__sub21(TInputState *arg)
{
    if ( _userRobo && (arg->ClickInf.flag & TClickBoxInf::FLAG_OK) && _viewerBact )
    {
        yw_MouseSelect(arg);
        ypaworld_func64__sub21__sub7();

        int tooltip = 0;
        int mousePointer = 0;
        int doAction = World::DOACTION_0;

        if ( _mouseGrabbed )
        {
            mousePointer = -1;
        }
        else if ( _guiDragDefaultMouse || ((_guiActFlags & 4) && !(_guiActFlags & 0x48)) )
        {
            mousePointer = 0;
        }
        else if ( robo_map.field_1E8 & 0x200 )
        {
            mousePointer = 2;
        }
        else
        {

            mousePointer = 1;
            doAction = World::DOACTION_0;

            if ( bzda.field_1D0 == 1 )
            {
                if ( !(_guiActFlags & 0x10) )
                {
                    if ( (_guiActFlags & 0x20) )
                    {
                        if ( _userRobo->_owner == _bactOnMouse->_owner )
                        {
                            doAction = World::DOACTION_8;
                            mousePointer = 2;
                            tooltip = Locale::TIP_DO_SELECT;
                        }
                        else if ( _activeCmdrRemapIndex != -1 && !Relations::Allied(_userRobo->_owner, _bactOnMouse->_owner) )
                        {
                            doAction = World::DOACTION_2;
                            mousePointer = 3;
                            tooltip = Locale::TIP_DO_ATKVHCL;
                        }
                    }
                }
                else if ( _activeCmdrRemapIndex != -1 )
                {
                    if ( Relations::Friendly(_userRobo->_owner, _cellOnMouse->owner) && _cellOnMouse->IsCanSee(_userRobo->_owner) )
                    {
                        doAction = World::DOACTION_2;
                        mousePointer = 4;
                        tooltip = Locale::TIP_DO_MOVE;
                    }
                    else
                    {
                        doAction = World::DOACTION_2;
                        tooltip = Locale::TIP_DO_ATKSECTOR;
                        mousePointer = 3;
                    }
                }
            }
            else if ( bzda.field_1D0 == 2 )
            {
                if ( !(_guiActFlags & 8) )
                {
                    if ( (_guiActFlags & 0x20) && _userRobo->_owner == _bactOnMouse->_owner )
                    {
                        doAction = World::DOACTION_8;
                        mousePointer = 2;
                        tooltip = Locale::TIP_DO_SELECT;
                    }
                    else
                    {
                        switch ( sb_0x4d3d44(&arg->ClickInf) )
                        {
                        case 0:
                            doAction = World::DOACTION_ADD_UNIT1;
                            mousePointer = 6;
                            tooltip = Locale::TIP_DO_NEWSQUAD;
                            break;

                        case 1:
                            tooltip = Locale::TIP_ERR_NOROOM;
                            break;

                        case 2:
                            tooltip = Locale::TIP_ERR_NOENERGY;
                            break;

                        case 3:
                            tooltip = Locale::TIP_UNITLIMIT;
                            break;

                        default:
                            break;
                        }
                    }
                }
                else if ( _activeCmdrRemapIndex != -1 )
                {
                    if ( !(_guiActFlags & 0x10) )
                    {
                        if ( _guiActFlags & 0x20 )
                        {
                            if ( _userRobo->_owner == _bactOnMouse->_owner )
                            {
                                doAction = World::DOACTION_8;
                                mousePointer = 2;
                                tooltip = Locale::TIP_DO_SELECT;
                            }
                            else if ( !Relations::Allied(_userRobo->_owner, _bactOnMouse->_owner) ) // an ally's unit: no attack order
                            {
                                doAction = World::DOACTION_2;
                                mousePointer = 3;
                                tooltip = Locale::TIP_DO_ATKVHCL;
                            }
                        }
                    }
                    else if ( Relations::Friendly(_userRobo->_owner, _cellOnMouse->owner) && _cellOnMouse->IsCanSee(_userRobo->_owner) )
                    {
                        doAction = World::DOACTION_2;
                        mousePointer = 4;
                        tooltip = Locale::TIP_DO_MOVE;
                    }
                    else
                    {
                        doAction = World::DOACTION_2;
                        mousePointer = 3;
                        tooltip = Locale::TIP_DO_ATKSECTOR;
                    }
                }
            }
            else if ( bzda.field_1D0 == 4 )
            {
                if ( !(_guiActFlags & 8) )
                {
                    if ( (_guiActFlags & 0x20) && _userRobo->_owner == _bactOnMouse->_owner )
                    {
                        doAction = World::DOACTION_8;
                        mousePointer = 2;
                        tooltip = Locale::TIP_DO_SELECT;
                    }
                    else if ( _activeCmdrRemapIndex != -1 )
                    {
                        switch ( sb_0x4d3d44(&arg->ClickInf) )
                        {
                        case 0:
                            doAction = World::DOACTION_ADD_UNIT2;
                            mousePointer = 7;
                            tooltip = Locale::TIP_DO_ADDSQUAD;
                            break;

                        case 1:
                            tooltip = Locale::TIP_ERR_NOROOM;
                            break;

                        case 2:
                            tooltip = Locale::TIP_ERR_NOENERGY;
                            break;

                        case 3:
                            tooltip = Locale::TIP_UNITLIMIT;
                            break;

                        default:
                            break;
                        }
                    }
                }
                else if ( _activeCmdrRemapIndex != -1 )
                {

                    if ( !(_guiActFlags & 0x10) )
                    {
                        if ( _guiActFlags & 0x20 )
                        {
                            if ( _userRobo->_owner == _bactOnMouse->_owner )
                            {
                                doAction = World::DOACTION_8;
                                mousePointer = 2;
                                tooltip = Locale::TIP_DO_SELECT;
                            }
                            else if ( !Relations::Allied(_userRobo->_owner, _bactOnMouse->_owner) ) // an ally's unit: no attack order
                            {
                                doAction = World::DOACTION_2;
                                mousePointer = 3;
                                tooltip = Locale::TIP_DO_ATKVHCL;
                            }
                        }
                    }
                    else if ( Relations::Friendly(_userRobo->_owner, _cellOnMouse->owner) && _cellOnMouse->IsCanSee(_userRobo->_owner) )
                    {
                        doAction = World::DOACTION_2;
                        mousePointer = 4;
                        tooltip = Locale::TIP_DO_MOVE;
                    }
                    else
                    {
                        doAction = World::DOACTION_2;
                        mousePointer = 3;
                        tooltip = Locale::TIP_DO_ATKSECTOR;
                    }
                }
            }
            else if (bzda.field_1D0 == 8 )
            {
                if ( _guiActFlags & 0x20 )
                {
                    if ( arg->KbdLastDown == Input::KC_F7 && (arg->ClickInf.flag & TClickBoxInf::FLAG_RM_HOLD) )
                    {
                        doAction = World::DOACTION_19;
                        mousePointer = 8;
                    }
                    else if ( _userRobo->_owner == _bactOnMouse->_owner )
                    {
                        doAction = World::DOACTION_5;
                        mousePointer = 8;
                        tooltip = Locale::TIP_DO_CONTROL;
                    }
                }
            }
            else if ( bzda.field_1D0 == 16 )
            {
                if ( _guiActFlags & 0x20 )
                {
                    if ( _userRobo->_owner == _bactOnMouse->_owner )
                    {
                        doAction = World::DOACTION_8;
                        mousePointer = 2;
                        tooltip = Locale::TIP_DO_SELECT;
                    }
                    else if ( !Relations::Allied(_userRobo->_owner, _bactOnMouse->_owner) ) // an ally's unit: no attack order
                    {
                        doAction = World::DOACTION_2;
                        mousePointer = 3;
                        tooltip = Locale::TIP_DO_ATKVHCL;
                    }
                }
                else
                {
                    switch ( UserActBuildCheck() )
                    {
                    case 0:
                        doAction = World::DOACTION_6;
                        mousePointer = 10;
                        tooltip = Locale::TIP_DO_BUILD;
                        break;

                    case 6:
                        tooltip = Locale::TIP_ERR_NOENERGY;
                        break;

                    case 2:
                        tooltip = Locale::TIP_ERR_NOTOWNED;
                        break;

                    case 3:
                        tooltip = Locale::TIP_ERR_BUILD_TOOCLOSE;
                        break;

                    case 4:
                        tooltip = Locale::TIP_ERR_BUILD_TOOFAR;
                        break;

                    case 5:
                        tooltip = Locale::TIP_ERR_BUILD_INPROC;
                        break;

                    default:
                        break;
                    }
                }
            }
            else if ( bzda.field_1D0 == 32 )
            {
                if ( _guiActFlags & 0x20 )
                {
                    if ( _userRobo->_owner == _bactOnMouse->_owner )
                    {
                        doAction = World::DOACTION_8;
                        mousePointer = 2;
                        tooltip = Locale::TIP_DO_SELECT;
                    }
                    else if ( !Relations::Allied(_userRobo->_owner, _bactOnMouse->_owner) ) // an ally's unit: no attack order
                    {
                        doAction = World::DOACTION_2;
                        mousePointer = 3;
                        tooltip = Locale::TIP_DO_ATKVHCL;
                    }
                }
                else
                {
                    const int moveCheck = ypaworld_func64__sub21__sub3();
                    // a shared mission on Flies: a refused flight says its own reason (src/station_flight_game.h)
                    if ( StationFlightGame::Flies() && moveCheck != 0 )
                        SetShowingTooltipText(Locale::Text::Advanced(moveCheck == 4 ? Locale::ADV_STN_WHY_CLOSE
                                                                     : moveCheck == 5 ? Locale::ADV_STN_WHY_SITE
                                                                     : Locale::ADV_CTRL_BUSY));
                    else switch ( moveCheck )
                    {
                    case 0:
                        doAction = World::DOACTION_10;
                        mousePointer = 9;
                        tooltip = Locale::TIP_DO_TELEPORT;
                        break;

                    case 5:
                        tooltip = Locale::TIP_ERR_UNITSINSECTOR;
                        break;

                    case 1:
                        tooltip = Locale::TIP_ERR_NOENERGY;
                        break;

                    case 2:
                        tooltip = Locale::TIP_ERR_SECTORJAGGY;
                        break;

                    case 3:
                        tooltip = Locale::TIP_ERR_LOCUNKNOWN;
                        break;

                    default:
                        break;
                    }
                }
            }

            _doAction = ypaworld_func64__sub21__sub4(arg, doAction);
            int v18 = _doAction;

            if ( ypaworld_func64__sub21__sub6(&arg->ClickInf) )
            {
                v18 = World::DOACTION_5;
                mousePointer = 8;
#ifdef UA_VR_ENABLED
                // VR: the original double-click "take control" (squad manager,
                // map, 3D view) goes through the command layer's fade + dive.
                if ( VR::Active() && _bactOnMouse && (VR::CommandDiveBlocked() || VR::CommandDive(_bactOnMouse->_gid, _bactOnMouse == _userRobo)) ) // blocked = swallowed
                    v18 = World::DOACTION_0;
                else
#endif
                arg->ClickInf.flag |= TClickBoxInf::FLAG_LM_DOWN;
            }

            if ( arg->ClickInf.flag & TClickBoxInf::FLAG_LM_DOWN )
                ypaworld_func64__sub21__sub5(v18);

            if ( (arg->ClickInf.flag & TClickBoxInf::FLAG_LM_HOLD) && v18 != World::DOACTION_0 )
                mousePointer = 0;
        }

        if ( _mouseCursorHidden )
            mousePointer = -1;

        GFX::displ_arg263 v19;

        if ( mousePointer == -1 )
            v19.bitm = NULL;
        else if (_mousePointers[mousePointer])
            v19.bitm = _mousePointers[mousePointer]->GetBitmap();

        switch ( mousePointer )
        {
        case 0:
            v19.pointer_id = 1;
            break;

        case 1:
            v19.pointer_id = 2;
            break;

        case 2:
            v19.pointer_id = 3;
            break;

        case 3:
            v19.pointer_id = 4;
            break;

        case 4:
            v19.pointer_id = 5;
            break;

        case 5:
            v19.pointer_id = 6;
            break;

        case 6:
            v19.pointer_id = 7;
            break;

        case 7:
            v19.pointer_id = 8;
            break;

        case 8:
            v19.pointer_id = 9;
            break;

        case 9:
            v19.pointer_id = 10;
            break;

        case 10:
            v19.pointer_id = 11;
            break;

        default:
            v19.pointer_id = 0;
            break;
        }

        if ( squadron_manager.field_2A8 & 1 )
            v19.pointer_id = 1;

        GFX::Engine.SetCursor(v19.pointer_id, 0);

        if ( tooltip == Locale::TIP_ERR_NOENERGY )
            Newcomer::NoteNoEnergy(this); // beginner tips: the energy card (read only, inert unless tips run)
        if ( tooltip == Locale::TIP_DO_TELEPORT && StationFlightGame::Flies() )
            SetShowingTooltipText(Locale::Text::Advanced(Locale::ADV_STN_FLY_HERE));   // the click flies the station
        else if ( tooltip )
            SetShowingTooltip(tooltip);
    }
}



uint32_t NC_STACK_ypaworld::InputPrefs() const
{
    uint32_t p = _preferences;
#ifdef UA_VR_ENABLED
    // VR: the controller mapping (src/winp.cpp) sends drive on joystick Y for ground units. The alt joystick
    // layout moves Y to gun pitch, and the OpenUA package's default profile has "altjoystick = yes".
    if ( VR::Active() )
        p &= ~(World::PREF_ALTJOYSTICK | World::PREF_JOYDISABLE);
#endif
    return p;
}

static int s_padLastVehicle = -1; // the pad's stick class of the last mission frame (-1 = none yet)
#ifdef UA_TEST_HOOKS
static uint64_t s_padVehicleCalls = 0; // test builds: how often a mission frame chose the pad's stick mapping
#endif

void NC_STACK_ypaworld::ypaworld_func64__sub1(TInputState *inpt)
{
    const uint32_t inPrefs = InputPrefs();

    // what the pad's sticks do follows the vehicle (src/pad_remap.h MapSticks; the 1998 choices map
    // every vehicle the same); VR keeps its own controller mapping. Nothing to do without a game
    // controller (the sticks are only mapped while one is open).
    if ( NC_STACK_winp::PadConnected() )
    {
        const int t = _userUnit ? _userUnit->_bact_type : BACT_TYPES_NOPE;
        int veh = (t == BACT_TYPES_TANK) ? PadRemap::VEH_TANK
                : (t == BACT_TYPES_CAR) ? PadRemap::VEH_CAR
                : (t == BACT_TYPES_ROBO || t == BACT_TYPES_GUN) ? PadRemap::VEH_STATION
                : (t == BACT_TYPES_NOPE || t == BACT_TYPES_MISSLE) ? PadRemap::VEH_OTHER : PadRemap::VEH_AIR;
#ifdef UA_VR_ENABLED
        if ( VR::Active() )
            veh = PadRemap::VEH_OTHER;
#endif
        // the sticks of this frame were mapped for the class before (the SDL poll comes first): after a
        // unit change, a fresh pad or the return from a missile they would be the wrong axes, so this one
        // frame the pad's sticks are neutral. The 1998 choices map every class alike: nothing to do there.
        if ( veh != s_padLastVehicle && PadRemap::ActiveSticks() != PadRemap::Sticks() )
        {
            for (int sl = 12; sl <= 16; sl++)
                inpt->Sliders[sl] = 0.0;
#ifdef UA_TEST_HOOKS
            fprintf(stderr, "pad sticks: vehicle class %d -> %d, sticks neutral for this frame\n", s_padLastVehicle, veh);
#endif
        }
        s_padLastVehicle = veh;
        NC_STACK_winp::SetPadVehicle(veh);
#ifdef UA_TEST_HOOKS
        s_padVehicleCalls++;
#endif
    }
    else
        s_padLastVehicle = -1;

    //Precompute input
    TClickBoxInf *winp = &inpt->ClickInf;

    inpt->Buttons.UnSet(31);

    int v38 = 0;

    if ( _timeStamp - _vehicleTakenControlTimestamp < 500 )
        inpt->Buttons.UnSet(0);

    if ( _timeStamp - _vehicleTakenControlTimestamp > 5000 )
        _invulnerable = 0;

    if ( _shellConfIsParsed )
    {
        if ( inPrefs & World::PREF_JOYDISABLE )
            v38 = 1;
    }

    _fireBtnDownHappen = false;

    if ( inpt->Buttons.Is(0) )
    {
        if ( !_fireBtnIsDown )
            _fireBtnDownHappen = true;

        _fireBtnIsDown = true;
    }
    else
    {
        _fireBtnIsDown = false;
    }

    if ( _userUnit->_status == BACT_STATUS_DEAD )
    {
        _mouseGrabbed = false;
    }
    else if ( winp->flag & TClickBoxInf::FLAG_RM_DOWN )
    {
        if ( _mouseGrabbed
                || winp->selected_btn == &robo_map
                || winp->selected_btn == &bzda
                || winp->selected_btn == &squadron_manager
                || (!(bzda.field_1D0 & 1) && _activeCmdrRemapIndex != -1) )
        {
            if ( _mouseGrabbed )
            {
                _mouseGrabbed = false;
            }
            else
            {
                if ( winp->selected_btn != &robo_map && winp->selected_btn != &bzda && !(bzda.field_1D0 & 1) )
                    bzda.field_1D0 = bzda.field_1CC & 1;
            }
        }
        else
        {
            _mouseGrabbed = true;

            Input::Engine.ResetSlider(10);
            Input::Engine.ResetSlider(11);
        }
    }

    // Only the helicopter uses keyboard speed for pitch and ground aim for
    // lift. Do this before list suppression and pointer/controller input.
    if ( _userUnit->_bact_type == BACT_TYPES_BACT && _GameShell && _GameShell->ModernHelicopterKeys() )
        InputAim::HelicopterKeys(inpt->Sliders[1], inpt->Sliders[2], inpt->Sliders[5]);

    if ( gui_lstvw.IsOpen() )
        inpt->Sliders[1] = 0;

#ifdef UA_VR_ENABLED
    // VR: the "mouse" is the laser pointer. Never capture it for mouse steering: a
    // captured mouse turns a held left button into weapon fire (below) and pointer
    // motion into steering. The right-click that toggles capture is a no-op in VR.
    if ( VR::Active() && _mouseGrabbed )
    {
        _mouseGrabbed = false;
        if ( getenv("UA_VR_AIM_LOG") )
            fprintf(stderr, "UAVR pointer: mouse capture suppressed (right click outside the map / squad windows)\n");
    }
#endif

    if ( _mouseGrabbed ) // If grabbed mouse
    {
        // Piu-piu mazafaka
        winp->selected_btnID = -1;
        winp->flag &= ~(TClickBoxInf::FLAG_BTN_DOWN | TClickBoxInf::FLAG_BTN_HOLD | TClickBoxInf::FLAG_BTN_UP);

        // Mouse inverts (Options > Input, controller settings): off = as before.
        const float mx = InputAim::Axis(inpt->Sliders[10], (inPrefs & World::PREF_INVERT_MOUSE_X) != 0);
        const float my = InputAim::Axis(inpt->Sliders[11], (inPrefs & World::PREF_INVERT_MOUSE_Y) != 0);
        inpt->Sliders[0] += mx;
        inpt->Sliders[1] += my;
        inpt->Sliders[3] += mx;
        inpt->Sliders[5] -= my * 1.5;

        if ( winp->flag & TClickBoxInf::FLAG_LM_HOLD )
            inpt->Buttons.Set(0);

        if ( winp->flag & TClickBoxInf::FLAG_MM_HOLD )
            inpt->Buttons.Set(3);

        SetShowingTooltip(Locale::TIP_MOUSECAPTURED);
    }

    if ( !v38 )
    {
        int v13 = _userUnit->_bact_type == BACT_TYPES_TANK || _userUnit->_bact_type == BACT_TYPES_CAR;
        int v34 = _userUnit->_bact_type == BACT_TYPES_ROBO;

        // Vertical aim from the stick / right stick (input_aim.h): push up = aim up
        // unless the profile inverts it. Tanks and cars use the tank setting, so do
        // station guns and the host station's view; everything that flies uses the
        // aircraft one.
        bool invTank = (inPrefs & World::PREF_INVERTAIM_TANK) != 0;
        bool invPitch = (v34 || _userUnit->_bact_type == BACT_TYPES_GUN) ? invTank
                                                                       : (inPrefs & World::PREF_INVERTAIM_AIR) != 0;
        bool invPadX = (inPrefs & World::PREF_INVERT_PAD_X) != 0;
#ifdef UA_VR_ENABLED
        // VR keeps its own tested controller mapping (the 1998 signs).
        if ( VR::Active() )
        {
            invTank = false;
            invPitch = true;
            invPadX = false;
        }
#endif
        // the pad's R1/L1 (momentary) may drive a tank in the "stick drives" layout
        // while the stick's Y is idle; a joystick's throttle axis never does there.
        const bool padThrottle = Input::Engine.PadThrottleButtons() && !_joyIgnoreZ
                                 && fabs(inpt->Sliders[14]) >= 0.3;

        if ( !_framesElapsed )
        {
            _oldJoyX = inpt->Sliders[12];
            _oldJoyY = inpt->Sliders[13];
            _oldJoyZ = inpt->Sliders[14];
            _oldJoyHatX = inpt->Sliders[15];
            _oldJoyHatY = inpt->Sliders[16];
        }

        int v45 = fabs(_oldJoyX - inpt->Sliders[12]) >= 0.05;
        int v44 = fabs(_oldJoyY - inpt->Sliders[13]) >= 0.05;
        int v46 = fabs(_oldJoyZ - inpt->Sliders[14]) >= 0.05;
        int v43 = fabs(_oldJoyHatX - inpt->Sliders[15]) >= 0.05;
        int v47 = fabs(_oldJoyHatY - inpt->Sliders[16]) >= 0.05;

        if ( v45 || v44 || v46 || v43 || v47)
        {
            _oldJoyX = inpt->Sliders[12];
            _oldJoyY = inpt->Sliders[13];
            _oldJoyZ = inpt->Sliders[14];
            _oldJoyHatX = inpt->Sliders[15];
            _oldJoyHatY = inpt->Sliders[16];
        }

        if ( _joyIgnoreX )
        {
            if ( v45 )
                _joyIgnoreX = 0;
        }
        else
        {
            if ( ( v13 && inpt->Sliders[3] != 0.0 ) || inpt->Sliders[0] != 0.0 )
                _joyIgnoreX = 1;
        }

        if ( _joyIgnoreY )
        {
            if ( v44 || v43 || v47 )
                _joyIgnoreY = 0;
        }
        else
        {
            if ( v13 )
            {
                if ( (inPrefs & World::PREF_ALTJOYSTICK ) && inpt->Sliders[5] != 0.0 )
                    _joyIgnoreY = 1;
                else if ( inpt->Sliders[4] != 0.0 )
                    _joyIgnoreY = 1;
            }
            else if ( inpt->Sliders[1] != 0.0 )
                _joyIgnoreY = 1;
        }

        if ( _joyIgnoreZ )
        {
            if ( v46 || v43 || v47 )
                _joyIgnoreZ = 0;
        }
        else
        {
            if ( v13 )
            {
                if ( (inPrefs & World::PREF_ALTJOYSTICK) && inpt->Sliders[4] != 0.0 )
                    _joyIgnoreZ = 1;
            }
            else if ( !v34 && inpt->Sliders[2] != 0.0 )
                _joyIgnoreZ = 1;
        }

        if ( inpt->ClickInf.flag & TClickBoxInf::FLAG_BTN_DOWN )
        {
            if ( !(v43 || v44 || v45 || v46 || v47) )
            {
                _joyIgnoreY = 1;
                _joyIgnoreX = 1;
            }
        }

        if ( _joyIgnoreX )
            inpt->Sliders[12] = 0;

        if ( _joyIgnoreY )
            inpt->Sliders[13] = 0;

        if ( _joyIgnoreZ )
            inpt->Sliders[14] = 0;

        if ( !_joyIgnoreX )
        {
            if ( v13 )
                inpt->Sliders[3] += InputAim::Axis(inpt->Sliders[12], invPadX);
            else
                inpt->Sliders[0] += InputAim::Axis(inpt->Sliders[12], invPadX);
        }

        if ( !_joyIgnoreY )
        {
            if ( v13 )
            {
                if ( inPrefs & World::PREF_ALTJOYSTICK )
                {
                    if ( inpt->Sliders[16] != 0.0 )
                        inpt->Sliders[5] += InputAim::HatToGun(inpt->Sliders[16], invTank);
                    else
                        inpt->Sliders[5] += InputAim::StickToGun(inpt->Sliders[13], invTank);
                }
                else
                {

                    if ( fabs(inpt->Sliders[13]) < 0.3 )
                    {
                        if ( !padThrottle )
                            inpt->Buttons.Set(3);
                    }
                    else
                        inpt->Sliders[4] += -inpt->Sliders[13];

                    inpt->Buttons.Set(31);
                }
            }
            else
            {
                inpt->Sliders[1] += InputAim::StickToPitch(inpt->Sliders[13], invPitch);
            }
        }

        if ( !_joyIgnoreZ )
        {
            if ( v13 )
            {
                if ( inPrefs & World::PREF_ALTJOYSTICK )
                {
#ifndef __ANDROID__
                    // a stick's absolute throttle lever in charge (src/winp.h): its position = forward speed
                    const float lever = NC_STACK_winp::JoyThrottleLever();
#endif
                    if ( inpt->Sliders[4] != 0.0 )
                    {
                    }
#ifndef __ANDROID__
                    else if ( lever >= 0.0f )
                    {
                        if ( InputAim::LeverBrakes(lever) )
                            inpt->Buttons.Set(3);
                        else
                            inpt->Sliders[4] += lever;
                    }
#endif
                    else if ( fabs(inpt->Sliders[14]) < 0.3 )
                    {
                        inpt->Buttons.Set(3);
                    }
                    else
                        inpt->Sliders[4] += inpt->Sliders[14];

                    inpt->Buttons.Set(31);
                }
                else
                {
                    if ( inpt->Sliders[5] == 0.0 )
                        inpt->Sliders[5] += InputAim::HatToGun(inpt->Sliders[16], invTank);

                    // pad R1/L1: forward / back while the stick's Y is idle (the stick
                    // wins when used; keyboard driving wins over both)
                    if ( padThrottle && inpt->Sliders[4] == 0.0 && (_joyIgnoreY || fabs(inpt->Sliders[13]) < 0.3) )
                    {
                        inpt->Sliders[4] += inpt->Sliders[14];
                        inpt->Buttons.Set(31);
                    }
                }
            }
            else
            {
#ifndef __ANDROID__
                // a stick's absolute throttle lever in charge (src/winp.h) sets the thrust of anything
                // that flies by thrust; on a UFO-type hover craft (vertical boost) its physical middle
                // holds height; a centred throttle axis and the pad change speed as before
                const float lever = NC_STACK_winp::JoyThrottleLever();
                const bool thrustFlyer = _userUnit->_bact_type == BACT_TYPES_BACT || _userUnit->_bact_type == BACT_TYPES_FLYER;
                if ( inpt->Sliders[2] != 0.0 )
                {
                }
                else if ( lever >= 0.0f && thrustFlyer )
                    inpt->Sliders[2] = InputAim::LeverToSpeedRate(lever, _userUnit->_force > 0.0f ? _userUnit->_thraction / _userUnit->_force : 0.0f);
                else if ( lever >= 0.0f && !v34 )
                    inpt->Sliders[2] = NC_STACK_winp::JoyThrottleLeverMid();
                else
#endif
                if ( inpt->Sliders[2] == 0.0 )
                    inpt->Sliders[2] += inpt->Sliders[14];
            }
        }
        if ( inpt->Buttons.Is(16) )
            inpt->Buttons.Set(0);

        if ( inpt->Buttons.Is(17) )
            inpt->Buttons.Set(2);

        if ( inpt->Buttons.Is(18) )
            inpt->Buttons.Set(1);

        if ( inpt->Buttons.Is(19) )
            inpt->Buttons.Set(3);
    }
}


void NC_STACK_ypaworld::GUI_Close()
{
    PadPage::Close(this);
    NC_STACK_winp::SetPadVehicle(PadRemap::VEH_OTHER); // out of the mission: the 1998 stick mapping
    s_padLastVehicle = -1;
#ifdef UA_TEST_HOOKS
    fprintf(stderr, "pad sticks: %llu mission frames chose a stick mapping (controller %s)\n",
            (unsigned long long)s_padVehicleCalls, NC_STACK_winp::PadConnected() ? "connected" : "not connected");
    s_padVehicleCalls = 0;
#endif
    if ( _guiLoaded )
    {
        ypaworld_func140(&lstvw2);
        ypaworld_func140(&exit_menu);
        ypaworld_func140(&info_log);
        ypaworld_func140(&squadron_manager);
        ypaworld_func140(&robo_map);
        ypaworld_func140(&netgame_wnd);

        sub_4DA874(this);
        sub_46E16C(this);
        sub_4C706C(this);
        sub_4C39A4(this);
        sub_4E1D24();
        sub_4E2B24(this);
        sub_4C8524(this);

        FFeedback_StopAll();

        _mouseCursorHidden = false;
        _guiLoaded = false;
    }
}

void NC_STACK_ypaworld::GuiWinToFront(GuiBase *win)
{
    if ( !(win->flags & GuiBase::FLAG_CLOSED) )
    {
        win->Detach();
        win->Attach(_guiActive);
        Input::Engine.RemClickBox(win);
        Input::Engine.AddClickBoxFront(win);
    }
}

void NC_STACK_ypaworld::GuiWinOpen(GuiBase *win)
{
    if ( win->flags & GuiBase::FLAG_CLOSED )
    {
        win->flags &= ~GuiBase::FLAG_CLOSED;
        Input::Engine.AddClickBoxFront(win);
        _guiDragDefaultMouse = false;
    }
}

void NC_STACK_ypaworld::GuiWinClose(GuiBase *win)
{
    if ( !(win->flags & GuiBase::FLAG_CLOSED) )
    {
        win->flags |= GuiBase::FLAG_CLOSED;
        Input::Engine.RemClickBox(win);
        _guiDragDefaultMouse = false;
    }
}

// ---------------------------------------------------------------------------
// Dev aid helpers for src/dev_input.cpp (UA_GAME_INPUT): inert unless that aid runs.
// ---------------------------------------------------------------------------

// Logical screen position (pixels from the top left) of world position x,z on the open map.
Common::Point yw_DevMapPoint(NC_STACK_ypaworld *yw, float x, float z)
{
    const Common::Point p = sub_4F681C( {x, z} );
    return Common::Point(p.x + yw->_screenSize.x / 2, p.y + yw->_screenSize.y / 2);
}

bool yw_DevMapOpen()
{
    return robo_map.IsOpen();
}

// One line: the unit the player sits in, and the selected squad's order and route.
std::string yw_DevStateLine(NC_STACK_ypaworld *yw)
{
    std::string s;
    if ( const NC_STACK_ypabact *u = yw->_userUnit )
        s += fmt::sprintf("unit type %d pos %.1f,%.1f,%.1f speed %.2f dir %.3f,%.3f,%.3f gun %.3f thrust %.1f", u->_bact_type, u->_position.x,
                          u->_position.y, u->_position.z, u->_fly_dir_length, u->_rotation.m20, u->_rotation.m21, u->_rotation.m22,
                          u->_gun_angle_user, u->_thraction);
    s += fmt::sprintf(" | mouse sector-point %.0f,%.0f", yw->_cellMouseIsectPos.x, yw->_cellMouseIsectPos.z);
    const NC_STACK_ypabact *c = (yw->_activeCmdrRemapIndex >= 0 && yw->_activeCmdrRemapIndex < (int)yw->_cmdrsRemap.size())
                                ? yw->_cmdrsRemap[yw->_activeCmdrRemapIndex] : NULL;
    if ( c )
    {
        s += fmt::sprintf(" | squad %u at %.0f,%.0f target %d %.0f,%.0f route %s%s %d/%d:", c->_commandID, c->_position.x, c->_position.z,
                          c->_primTtype, c->_primTpos.x, c->_primTpos.z, (c->_status_flg & BACT_STFLAG_WAYPOINT) ? "on" : "off",
                          (c->_status_flg & BACT_STFLAG_WAYPOINTCCL) ? " loop" : "", c->_current_waypoint, c->_waypoints_count);
        for (int i = 0; i < c->_waypoints_count && i < 32; i++)
            s += fmt::sprintf(" %.0f,%.0f", c->_waypoints[i].x, c->_waypoints[i].z);
        s += fmt::sprintf(" | type %d attack-id %d kids", c->_bact_type, c->_m_cmdID);
        int n = 0;
        for (const NC_STACK_ypabact *k : c->_kidList)
            if ( n++ < 8 )
                s += fmt::sprintf(" %d/%d%s", k->_current_waypoint, k->_waypoints_count, (k->_status_flg & BACT_STFLAG_WAYPOINT) ? "" : "(off)");
    }
    else
        s += " | no squad selected";
    return s;
}

// Select the n-th squad of the player's host station (the order the squad list shows).
bool yw_DevSelectSquad(NC_STACK_ypaworld *yw, int n)
{
    yw->sub_4C40AC();
    if ( n < 0 || n >= (int)yw->_cmdrsRemap.size() )
        return false;
    yw->_cmdrIdToSelect = yw->_cmdrsRemap[n]->_commandID;
    yw->sub_4C40AC();
    return true;
}

// The nearest live enemy unit (not a host station) to the selected squad, for UA_GAME_INPUT "mapclick:enemy"
bool yw_DevNearestEnemy(NC_STACK_ypaworld *yw, float *x, float *z)
{
    const NC_STACK_ypabact *c = (yw->_activeCmdrRemapIndex >= 0 && yw->_activeCmdrRemapIndex < (int)yw->_cmdrsRemap.size())
                                ? yw->_cmdrsRemap[yw->_activeCmdrRemapIndex] : NULL;
    if ( !c || !yw->_userRobo )
        return false;
    float best = -1.0;
    for (NC_STACK_ypabact *robo : yw->_unitsList)
    {
        if ( Relations::Friendly(robo->_owner, yw->_userRobo->_owner) )
            continue;
        for (NC_STACK_ypabact *cm : robo->_kidList)
        {
            std::vector<NC_STACK_ypabact *> all{cm};
            for (NC_STACK_ypabact *k : cm->_kidList)
                all.push_back(k);
            for (NC_STACK_ypabact *u : all)
            {
                if ( u->_status == BACT_STATUS_DEAD || u->_bact_type == BACT_TYPES_GUN )
                    continue;
                const float d = (u->_position.XZ() - c->_position.XZ()).length();
                if ( best < 0 || d < best )
                {
                    best = d;
                    *x = u->_position.x;
                    *z = u->_position.z;
                }
            }
        }
    }
    return best >= 0;
}
