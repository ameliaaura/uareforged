#include "flyer_recovery.h"
#include "display_layout.h"
#include "display_modes.h"
#ifdef UA_VR_ENABLED
#include "vr/vr.h"
#endif
#include <inttypes.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#if defined(WIN32) && !defined(__WINE__)
#include <io.h>
#include <fcntl.h>
#include <sys/stat.h>
#endif
#if !defined(WIN32) || defined(__WINE__)
#include <unistd.h>
#elif defined(UA_VR_ENABLED)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif
#include "includes.h"
#include "yw_internal.h"
#include "env.h"
#include "yw.h"
#include "yparobo.h"
#include "profile_patch.h"
#include "pad_remap.h"
#include "aituning.h"
#include "skirmish.h"
#include "coop_page.h"
#include "station_turn_game.h"

// The desktop size of the PRIMARY display (display 0) in window units: 0.8.5 and older
// build their mode list from display 0 only, whatever display the game is on, so the
// legacy gfxmode line is chosen from that list. 0x0 when unknown.
static DisplayLayout::Size yw_DesktopUnits()
{
#ifdef __ANDROID__
    return DisplayLayout::Size();
#else
    SDL_DisplayMode d;
    if ( SDL_GetDesktopDisplayMode(0, &d) == 0 )
        return DisplayLayout::Size(d.w, d.h);
    return DisplayLayout::Size();
#endif
}


#ifdef UA_VR_ENABLED
// VR settings as profile lines (input section of user.txt). ";#!" keeps each line a
// comment for builds/originals that do not know the key.
std::vector<std::string> yw_VRProfileLines()
{
    std::vector<std::string> l;
    // VR comfort vignette ("tunnel vision", percent), cockpit shells.
    l.push_back(fmt::sprintf(";#!vr_vignette = %d", VR::ComfortVignettePercent()));
    l.push_back(fmt::sprintf(";#!vr_cockpit = %d", VR::CockpitShellsOn() ? 1 : 0));
    // controls: ground grips 0 drive / 1 brake / 2 off; crosshair 0 green,
    // 1 white, 2 red, 3 yellow, 4 cyan; map board; station snap turn.
    l.push_back(fmt::sprintf(";#!vr_grips = %d", VR::GroundGripMode()));
    l.push_back(fmt::sprintf(";#!vr_crosshair = %d", VR::CrosshairColour()));
    l.push_back(fmt::sprintf(";#!vr_board = %d", VR::MapBoardOn() ? 1 : 0));
    l.push_back(fmt::sprintf(";#!vr_snapturn = %d", VR::StationSnapTurn() ? 1 : 0));
    // cockpit frame 1 open / 0 classic (2 open + rim); display rate 0 auto / 72 / 90 / 120.
    l.push_back(fmt::sprintf(";#!vr_frame = %d", VR::CockpitFrameToProfile(VR::CockpitFrameSetting())));
    l.push_back(fmt::sprintf(";#!vr_hz = %d", VR::DisplayRateSetting()));
    // menu: FPS counter 1 on / 0 off.
    l.push_back(fmt::sprintf(";#!vr_fps = %d", VR::FpsCounterOn() ? 1 : 0));
    // station snap angle (20 / 30 / 45), first-entry controls card 1 on / 0 off,
    // and the VR profile version (yw_VRProfileMigrate).
    l.push_back(fmt::sprintf(";#!vr_snapdeg = %d", VR::StationSnapDeg()));
    l.push_back(fmt::sprintf(";#!vr_card = %d", VR::ControlsCardAuto() ? 1 : 0));
    // VR MODE 0 classic / 1 command deck; extras 0 / 1 or -1 (follows the mode).
    l.push_back(fmt::sprintf(";#!vr_mode = %d", VR::CommandDeck() ? 1 : 0));
    l.push_back(fmt::sprintf(";#!vr_fieldorders = %d", VR::ModeExtraRaw(0)));
    l.push_back(fmt::sprintf(";#!vr_wristsq = %d", VR::ModeExtraRaw(1)));
    l.push_back(fmt::sprintf(";#!vr_sqwheel = %d", VR::ModeExtraRaw(2)));
    l.push_back(fmt::sprintf(";#!vr_mapsize = %d", VR::ModeExtraRaw(3)));
    l.push_back(fmt::sprintf(";#!vr_dirradio = %d", VR::ModeExtraRaw(4))); // directional radio
    l.push_back(fmt::sprintf(";#!vr_quickstation = %d", VR::ModeExtraRaw(5))); //
    l.push_back(fmt::sprintf(";#!vr_panels = %d", VR::PanelsFree() ? 1 : 0)); //
    {
        char pl[32][48];
        const int n = VR::PanelProfileLines(pl, 32); // only once a panel was moved
        for (int i = 0; i < n; i++)
            l.push_back(pl[i]);
    }
    if (VR::TokenTable()) // hidden key, written only when set
        l.push_back(";#!vr_tokentable = 1");
    if (VR::DioramaPoseSet()) // diorama placement, written once the player placed it
    {
        static const char *k[5] = {"x", "y", "z", "yaw", "scale"};
        for (int i = 0; i < 5; i++)
            l.push_back(fmt::sprintf(";#!vr_dio_%s = %d", k[i], VR::DioramaPoseKey(i)));
    }
    l.push_back(fmt::sprintf(";#!vr_cfgver = %d", yw_vrProfileCfgVer));
    return l;
}

// version of the VR settings in the profile being used. A session that never
// loaded a profile has the current one; loading a profile sets it from its
// ";#!vr_cfgver" line (0 when absent: written before).
int yw_vrProfileCfgVer = YW_VR_CFGVER;

// the game (2D) resolution VR sessions use. The 2D canvas is scaled onto the
// fixed-size VR panel, so a larger mode only shrinks every HUD / menu element and
// adds 2D work per frame (lower frame rate, no visible gain, all UI too
// small). VR sessions therefore always play at the default mode.
GFX::GfxMode yw_VRDefaultMode()
{
    for (const GFX::GfxMode &m : GFX::GFXEngine::Instance.GetAvailableModes())
        if ( m.w == GFX::DEFAULT_WIDTH && m.h == GFX::DEFAULT_HEIGHT )
            return m;
    return GFX::GfxMode(Common::Point(GFX::DEFAULT_WIDTH, GFX::DEFAULT_HEIGHT));
}

// the stored game resolution back to the default (profile lines "videomode" and
// ";#!gfxmode"; the windowed flag is kept). Also updates the Options page's pending
// choice so a later OK does not write the old mode back.
void yw_VRResetResolution(NC_STACK_ypaworld *yw)
{
    const GFX::GfxMode m = yw_VRDefaultMode();
    yw->_gfxMode = m;
    yw->_gameDefaultRes = Common::Point(m.w, m.h);
    if ( UserData *usr = yw->_GameShell )
    {
        usr->_gfxMode = m;
        int idx = GFX::GFXEngine::Instance.GetGfxModeIndex(m);
        usr->_gfxModeIndex = idx < 0 ? 0 : idx;
        usr->video_listvw.selectedEntry = usr->_gfxModeIndex;
        usr->game_default_res = (m.w << 12) | m.h;
    }
}

// "RESTORE DEFAULTS" (shell Options VR section and the pause panel's Settings
// page): every VR setting back to the tested defaults (+ the frame
// default OPEN+RIM). The game resolution is reset by the caller.
void yw_VRRestoreDefaults()
{
    VR::SetComfortVignettePercent(50);
    VR::SetCockpitShellsOn(true);
    VR::SetGroundGripMode(VR::GRIP_DRIVE);
    VR::SetCrosshairColour(VR::XHAIR_YELLOW);
    VR::SetMapBoardOn(true);
    VR::SetStationSnapTurn(true);
    VR::SetStationSnapDeg(30);
    VR::SetCockpitFrame(VR::FRAME_OPEN_RIM);
#ifdef UA_VR_NEWLOOK
    VR::SetDisplayRateSetting(90); // the release default: 90 Hz, the New Look's frame budget
#else
    VR::SetDisplayRateSetting(0);
#endif
    VR::SetFpsCounterOn(false);
    VR::SetControlsCardAuto(true);
    VR::ResetModeToDefault(); // VR MODE to the build default, extras follow the mode
    VR::SetPanelsFree(false); // PANELS FIXED. A moved layout is kept (Options Cancel can
                              // undo this); only the RESET PANELS row clears it.
    fprintf(stderr, "UAVR settings: restored defaults\n");
}

// one-shot profile migration (VR settings version bump). Runs after a VR session loaded a
// full profile; profiles written before (no ";#!vr_cfgver", or an older value):
// v1: crosshair YELLOW (profiles stored GREEN only because older builds
//       defaulted to it), cockpit frame OPEN+RIM, game resolution the default.
// Every other setting is kept; the file is patched line by line (yw_VRPatchProfileFile:
// the ;#!vr_* lines plus, for v1, "videomode" / ";#!gfxmode"), so all other lines stay
// byte-identical. VR off (flat play with a VR build): nothing happens.
void yw_VRProfileMigrate(NC_STACK_ypaworld *yw, const std::string &saveFile)
{
    if ( !VR::Active() || yw_vrProfileCfgVer >= YW_VR_CFGVER )
        return;
    const int from = yw_vrProfileCfgVer;
    VR::SetCrosshairColour(VR::XHAIR_YELLOW);
    VR::SetCockpitFrame(VR::FRAME_OPEN_RIM);
    yw_VRResetResolution(yw);
    yw_vrProfileCfgVer = YW_VR_CFGVER;
    const bool ok = yw_VRPatchProfileFile(fmt::sprintf("save:%s", saveFile), yw);
    fprintf(stderr, "UAVR profile: migrated %s from v%d to v%d (crosshair yellow, frame open+rim, resolution %dx%d): %s\n",
            saveFile.c_str(), from, YW_VR_CFGVER, yw->_gfxMode.w, yw->_gfxMode.h, ok ? "saved" : "NOT saved (next save writes it)");
}

bool yw_VRPatchProfile(const std::string &userName, NC_STACK_ypaworld *ywRes)
{
    return yw_VRPatchProfileFile(fmt::sprintf("save:%s/user.txt", userName), ywRes);
}

// the in-mission pause panel must not write live mission state
// (SaveSettings SDF_ALL would persist unfinished campaign data). Rewrite only the
// ";#!vr_*" lines of the existing profile; every other line stays byte-identical.
// Missing keys are inserted after the last VR line. No VR line at all (or an
// unreadable profile) -> nothing is written; the next normal profile save has them.
// ywRes != NULL also rewrites the stored game resolution lines ("videomode",
// ";#!gfxmode") from ywRes; they are only replaced, never added.
bool yw_VRPatchProfileFile(const std::string &path, NC_STACK_ypaworld *ywRes)
{
    FSMgr::iNode *node = FSMgr::iDir::findNode(correctSeparatorAndExt(Common::Env.ApplyPrefix(path)));
    if ( !node || node->getType() != FSMgr::iNode::NTYPE_FILE )
        return false;
    const std::string disk = node->getPath();
    // read the whole profile with explicit error / EOF checks; a short or
    // failed read aborts (never write back a truncated profile).
    std::string text;
    {
        FILE *in = fopen(disk.c_str(), "rb");
        if ( !in )
            return false;
        char buf[16384];
        size_t n;
        while ( (n = fread(buf, 1, sizeof(buf), in)) > 0 )
            text.append(buf, n);
        const bool readOk = !ferror(in) && feof(in);
        fclose(in);
        if ( !readOk || text.empty() )
            return false;
    }
    std::vector<std::string> lines;
    for (size_t at = 0; at < text.size();)
    {
        size_t e = text.find('\n', at);
        e = (e == std::string::npos) ? text.size() : e + 1;
        lines.push_back(text.substr(at, e - at));
        at = e;
    }
    auto keyOf = [](const std::string &l) -> std::string {
        size_t a = l.find(";#!vr_");
        if ( a == std::string::npos || l.find_first_not_of(" \t") != a )
            return std::string();
        size_t e = l.find_first_of(" \t=", a);
        return l.substr(a, e == std::string::npos ? std::string::npos : e - a);
    };
    auto trimmed = [](const std::string &l) -> std::string {
        size_t a = l.find_first_not_of(" \t");
        size_t e = l.find_last_not_of(" \t\r\n");
        return (a == std::string::npos || e == std::string::npos) ? std::string() : l.substr(a, e - a + 1);
    };
    // p6: a line whose value is unchanged is kept verbatim (formatting,
    // comments); only changed values are rewritten. Value = text after '=' without
    // blanks.
    auto valueOf = [](const std::string &l) -> std::string {
        std::string v;
        size_t eq = l.find('=');
        if ( eq == std::string::npos )
            return v;
        // p6: an inline "; comment" after the value is not part of it
        for (size_t i = eq + 1; i < l.size() && l[i] != ';'; i++)
            if ( l[i] != ' ' && l[i] != '\t' && l[i] != '\r' && l[i] != '\n' )
                v += l[i];
        return v;
    };
    auto rewrite = [&](std::string &l, const std::string &repl) {
        if ( valueOf(l) == valueOf(repl) )
            return;
        size_t a = l.find_first_not_of(" \t");
        if ( a == std::string::npos )
            a = 0;
        std::string eol;
        while ( !l.empty() && (l.back() == '\n' || l.back() == '\r') )
        {
            eol.insert(eol.begin(), l.back());
            l.pop_back();
        }
        l = l.substr(0, a) + repl + eol;
    };
    const std::vector<std::string> fresh = yw_VRProfileLines();
    std::vector<bool> used(fresh.size(), false);
    int last = -1;
    for (size_t i = 0; i < lines.size(); i++)
    {
        const std::string k = keyOf(lines[i]);
        if ( k.empty() )
            continue;
        last = (int)i;
        for (size_t f = 0; f < fresh.size(); f++)
            if ( keyOf(fresh[f]) == k )
            {
                rewrite(lines[i], fresh[f]);
                used[f] = true;
            }
    }
    // the resolution lines (video section): changed values rewritten in place,
    // missing ones added at the end of the video section (after the VR lines below).
    std::vector<std::string> resAdd;
    if ( ywRes )
    {
        auto firstWord = [](const std::string &l) -> std::string {
            size_t a = l.find_first_not_of(" \t");
            if ( a == std::string::npos )
                return std::string();
            size_t e = l.find_first_of(" \t=\r\n", a);
            return l.substr(a, e == std::string::npos ? std::string::npos : e - a);
        };
        const bool win = ywRes->_GameShell && ywRes->_GameShell->IsWindowedFlag();
        const std::string vm = fmt::sprintf("videomode = %d", DisplayLayout::LegacyVideomode(
            DisplayLayout::Size(ywRes->_gameDefaultRes.x, ywRes->_gameDefaultRes.y), yw_DesktopUnits()));
        char legacy[96], exact[96];
        DisplayLayout::ModeLines(DisplayLayout::Size(ywRes->_gfxMode.w, ywRes->_gfxMode.h), win, yw_DesktopUnits(),
                                 legacy, exact, sizeof(legacy));
        const std::string gm = legacy;
        const std::string gm2 = exact;
        bool haveVm = false, haveGm = false, haveGm2 = false;
        for (std::string &l : lines)
        {
            const std::string w = firstWord(l);
            if ( !StriCmp(w, "videomode") )
            {
                rewrite(l, vm);
                haveVm = true;
            }
            else if ( !StriCmp(w, ";#!gfxmode") )
            {
                rewrite(l, gm);
                haveGm = true;
            }
            else if ( !StriCmp(w, ";#!gfxmode2") )
            {
                rewrite(l, gm2);
                haveGm2 = true;
            }
        }
        if ( !haveVm )
            resAdd.push_back("    " + vm + "\n");
        if ( !haveGm )
            resAdd.push_back("    " + gm + "\n");
        if ( !haveGm2 )
            resAdd.push_back("    " + gm2 + "\n");
    }
    // a profile without any VR line yet (written by a flat build): insert them
    // at the end of the input section (before its "end").
    // p6: section delimiters as the script parser sees them - first word,
    // case-insensitive, an inline "; comment" ignored, comment lines never count.
    auto firstTok = [&](const std::string &l) -> std::string {
        const std::string t = trimmed(l);
        if ( t.empty() || t[0] == ';' )
            return std::string();
        size_t e = t.find_first_of(" \t;");
        return t.substr(0, e == std::string::npos ? std::string::npos : e);
    };
    auto sectionEnd = [&](const char *section) -> int {
        for (size_t i = 0; i < lines.size(); i++)
            if ( !StriCmp(firstTok(lines[i]), section) )
                for (size_t j = i + 1; j < lines.size(); j++)
                    if ( !StriCmp(firstTok(lines[j]), "end") )
                        return (int)j;
        return -1;
    };
    if ( last < 0 )
    {
        const int e = sectionEnd("new_input");
        if ( e < 1 )
            return false;
        last = e - 1;
        // the line before "end" must end with a newline for the inserted lines
        if ( !lines[last].empty() && lines[last].back() != '\n' && lines[last].back() != '\r' )
            lines[last] += '\n';
    }
    std::vector<std::string> add;
    for (size_t f = 0; f < fresh.size(); f++)
        if ( !used[f] )
            add.push_back("    " + fresh[f] + "\n");
    lines.insert(lines.begin() + last + 1, add.begin(), add.end());
    if ( !resAdd.empty() )
    {
        const int e = sectionEnd("new_video");
        if ( e < 1 )
            return false; // p6: no place for them - write nothing
        if ( !lines[e - 1].empty() && lines[e - 1].back() != '\n' && lines[e - 1].back() != '\r' )
            lines[e - 1] += '\n';
        lines.insert(lines.begin() + e, resAdd.begin(), resAdd.end());
    }
    std::string out;
    // keep non-VR bytes exact - only add a newline between lines, never
    // after an unterminated final line.
    for (size_t i = 0; i < lines.size(); i++)
    {
        const std::string &l = lines[i];
        out += l;
        if ( i + 1 < lines.size() && (l.empty() || (l.back() != '\n' && l.back() != '\r')) )
            out += '\n';
    }
    // never truncate the live profile. Write a sibling temp file on disk,
    // check write + flush + fsync + close, then rename() it over user.txt (atomic on
    // POSIX; MoveFileEx REPLACE_EXISTING on Windows). On any failure the old profile
    // stays untouched and the temp file is removed.
    // the temp file is uniquely named and created exclusively, so it can
    // never alias user.txt or another writer's temp file.
#if defined(WIN32) && !defined(__WINE__)
    const std::string tmp = disk + ".vrtmp" + std::to_string(GetCurrentProcessId()) + "_" + std::to_string(GetTickCount());
    int fd = _open(tmp.c_str(), _O_CREAT | _O_EXCL | _O_WRONLY | _O_BINARY, _S_IREAD | _S_IWRITE);
    if ( fd < 0 )
        return false;
    FILE *f = _fdopen(fd, "wb");
    if ( !f )
    {
        _close(fd);
        remove(tmp.c_str());
        return false;
    }
#else
    std::string tmp = disk + ".vrtmpXXXXXX";
    int fd = mkstemp(&tmp[0]);
    if ( fd < 0 )
        return false;
    FILE *f = fdopen(fd, "wb");
    if ( !f )
    {
        close(fd);
        remove(tmp.c_str());
        return false;
    }
#endif
    bool ok = fwrite(out.data(), 1, out.size(), f) == out.size();
    ok = (fflush(f) == 0) && ok;
#if !defined(WIN32) || defined(__WINE__)
    ok = (fsync(fileno(f)) == 0) && ok;
#else
    ok = (_commit(_fileno(f)) == 0) && ok;
#endif
    ok = (fclose(f) == 0) && ok;
#if defined(WIN32) && !defined(__WINE__)
    ok = ok && MoveFileExA(tmp.c_str(), disk.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
#else
    ok = ok && rename(tmp.c_str(), disk.c_str()) == 0;
#endif
    if ( !ok )
        remove(tmp.c_str());
    return ok;
}
#endif

// The controller lines of the input section, as yw_write_input writes them.
std::vector<std::string> yw_InputProfileLines(NC_STACK_ypaworld *yw)
{
    const uint32_t p = yw->_preferences;
    const bool alt = yw->_GameShell ? yw->_GameShell->altJoystickEnabled : (p & World::PREF_ALTJOYSTICK) != 0;
    std::vector<std::string> l;
    l.push_back(std::string("joystick = ") + ((p & World::PREF_JOYDISABLE) ? "no" : "yes"));
    l.push_back(std::string("altjoystick = ") + (alt ? "yes" : "no"));
    l.push_back(std::string("invertaim_tank = ") + ((p & World::PREF_INVERTAIM_TANK) ? "yes" : "no"));
    l.push_back(std::string("invertaim_air = ") + ((p & World::PREF_INVERTAIM_AIR) ? "yes" : "no"));
    l.push_back(std::string("invert_pad_x = ") + ((p & World::PREF_INVERT_PAD_X) ? "yes" : "no"));
    l.push_back(std::string("invert_mouse_y = ") + ((p & World::PREF_INVERT_MOUSE_Y) ? "yes" : "no"));
    l.push_back(std::string("invert_mouse_x = ") + ((p & World::PREF_INVERT_MOUSE_X) ? "yes" : "no"));
    l.push_back(std::string("forcefeedback = ") + ((p & World::PREF_FFDISABLE) ? "no" : "yes"));
    l.push_back(std::string("enginerumble = ") + ((p & World::PREF_ENGINERUMBLE) ? "yes" : "no"));
    // game controller buttons: one line per binding that differs from the default
    for (const std::string &b : PadRemap::ProfileLines(PadRemap::Active()))
        l.push_back(b);
    // the stick choices, and a CUSTOM button set kept aside
    for (const std::string &b : PadRemap::SetupProfileLines(PadRemap::ActiveSticks(), PadRemap::ActiveKept()))
        l.push_back(b);
    return l;
}

// In-mission settings change: a full profile save (SDF_ALL) would also write live
// mission state, so only the controller lines of user.txt are patched. The file is
// read whole (a failed or short read writes nothing) and replaced atomically through
// a sibling temp file; on any failure the old profile stays as it was.
bool yw_PatchInputProfileFile(const std::string &path, NC_STACK_ypaworld *yw)
{
    FSMgr::iNode *node = FSMgr::iDir::findNode(correctSeparatorAndExt(Common::Env.ApplyPrefix(path)));
    if ( !node || node->getType() != FSMgr::iNode::NTYPE_FILE )
        return false;
    const std::string disk = node->getPath();
    std::string text;
    {
        FILE *in = fopen(disk.c_str(), "rb");
        if ( !in )
            return false;
        char buf[16384];
        size_t n;
        while ( (n = fread(buf, 1, sizeof(buf), in)) > 0 )
            text.append(buf, n);
        const bool readOk = !ferror(in) && feof(in);
        fclose(in);
        if ( !readOk || text.empty() )
            return false;
    }
    const std::string before = text;
    // padbtn_ lines back at their default are removed (absent = default), padcustom lines when no
    // CUSTOM set is kept aside
    if ( !ProfilePatch::PatchInputSection(text, yw_InputProfileLines(yw),
                                          std::vector<std::string>{PadRemap::kKeyPrefix, PadRemap::kCustomPrefix}) )
        return false;
    if ( text == before )
        return true;
    return ProfilePatch::WriteFileAtomic(disk, text);
}

bool yw_PatchInputProfile(const std::string &userName, NC_STACK_ypaworld *yw)
{
    return yw_PatchInputProfileFile(fmt::sprintf("save:%s/user.txt", userName), yw);
}

std::string yw_ShellResCaption(const GFX::GfxMode &m)
{
#ifdef UA_VR_ENABLED
    // VR sessions always play at the default mode (yw_VRDefaultMode); the row is
    // locked there and says so. The stored choice is kept for flat play.
    if ( VR::Active() )
    {
        const GFX::GfxMode d = yw_VRDefaultMode();
        return (m.w == d.w && m.h == d.h) ? d.name + " (VR)" : m.name + " (VR: " + d.name + ")";
    }
#endif
    return yw_ModeRowText(m);
}

// A resolution as the list and the Options row write it: "3456 x 2234 (native)" for the
// screen's real pixel size.
std::string yw_ModeRowText(const GFX::GfxMode &m)
{
    return m.native ? m.name + " " + Locale::Text::Advanced(Locale::ADV_RES_NATIVE) : m.name;
}

int yw_write_callSign(NC_STACK_ypaworld *yw, const char *filename, const char *callsign)
{
    UserData *usr = yw->_GameShell;

    if ( !usr )
        return 0;

    if ( usr->UserName.empty() )
        return 0;

    return uaReplaceFile( fmt::sprintf("save:%s/%s", usr->UserName, filename), callsign ) ? 1 : 0;
}

int yw_write_user(FSMgr::FileHandle *fil, UserData *usr)
{
    NC_STACK_ypaworld *yw = usr->p_YW;

    // a skirmish being started or played never writes the callsign file (the profile and the pre-mission copy written on
    // its way in carry the in-memory callsign, which can be the loader's "Unnamed" for a saved one; skirmish.h)
    // nor does a co-op session (its callsign is the session's, the profile's own stays; src/coop_page.h) or the co-op
    // page's copy of the campaign state
    if ( usr->netPlayerName[0] >= ' ' && !Skirmish::KeepsCallsignFile() && !CoopPage::KeepsCallsignFile() )
        yw_write_callSign(yw, "callsign.def", usr->netPlayerName.c_str());

    fil->printf("new_user\n");

    for (int i = 0; i < 8; i++)
    {
        fil->printf("    playerstatus = %d_%d_%d_%d_%d_%d_%d_%d\n",
                i,
                yw->_playersStats[i].DestroyedUnits,
                yw->_playersStats[i].DestroyedByUser,
                yw->_playersStats[i].ElapsedTime,
                yw->_playersStats[i].SectorsTaked,
                yw->_playersStats[i].Score,
                yw->_playersStats[i].Power,
                yw->_playersStats[i].Upgrades);
    }

    fil->printf("    maxroboenergy = %d\n", usr->p_YW->_maxRoboEnergy);
    fil->printf("    maxreloadconst = %d\n", usr->p_YW->_maxReloadConst);
    fil->printf("    numbuddies    = %d\n", 128);
    fil->printf("    beamenergy    = %d\n", usr->p_YW->_beamEnergyCapacity);

    std::string jodie = "    jodiefoster   = ";

    for (int i = 0; i < 8; i++)
    {
        jodie += fmt::sprintf("%d", usr->p_YW->_levelInfo.JodieFoster[i]);

        if ( i < 7 )
            jodie += "_";
    }
    
    fil->printf(jodie);

    fil->printf("      ; the contact flags\n");
    fil->printf("end\n\n");

    return 1;
}

int yw_write_input(FSMgr::FileHandle *fil, UserData *usr)
{
    fil->printf("new_input\n");

    if ( usr->p_YW->_preferences & World::PREF_JOYDISABLE )
        fil->printf("    joystick = no\n");
    else
        fil->printf("    joystick = yes\n");

    if ( usr->altJoystickEnabled )
        fil->printf("    altjoystick = yes\n");
    else
        fil->printf("    altjoystick = no\n");

    fil->printf("    invertaim_tank = %s\n", (usr->p_YW->_preferences & World::PREF_INVERTAIM_TANK) ? "yes" : "no");
    fil->printf("    invertaim_air = %s\n", (usr->p_YW->_preferences & World::PREF_INVERTAIM_AIR) ? "yes" : "no");
    fil->printf("    invert_pad_x = %s\n", (usr->p_YW->_preferences & World::PREF_INVERT_PAD_X) ? "yes" : "no");
    fil->printf("    invert_mouse_y = %s\n", (usr->p_YW->_preferences & World::PREF_INVERT_MOUSE_Y) ? "yes" : "no");
    fil->printf("    invert_mouse_x = %s\n", (usr->p_YW->_preferences & World::PREF_INVERT_MOUSE_X) ? "yes" : "no");

    // ";#!": the 1998 game reads it as a comment, 0.8.5 skips it as an unknown key
    fil->printf("    ;#!routequeue = %s\n", (usr->p_YW->_preferences & World::PREF_ROUTE_APPEND) ? "yes" : "no");

    if ( usr->p_YW->_preferences & World::PREF_FFDISABLE )
        fil->printf("    forcefeedback = no\n");
    else
        fil->printf("    forcefeedback = yes\n");

    if ( usr->p_YW->_preferences & World::PREF_ENGINERUMBLE )
        fil->printf("    enginerumble = yes\n");
    else
        fil->printf("    enginerumble = no\n");

    if ( usr->p_YW->_preferences & World::PREF_MOVIEHD )
        fil->printf("    moviehd = yes\n");
    else
        fil->printf("    moviehd = no\n");

    // "moviefill" now names a file variant rather than a scale mode (yes = the
    // pre-cropped hd-fmv film, no = the uncropped 4:3 spare). The key is kept
    // so profiles written before the change still load and still mean "on".
    if ( usr->p_YW->_preferences & World::PREF_MOVIEFILL )
        fil->printf("    moviefill = yes\n");
    else
        fil->printf("    moviefill = no\n");

    if ( usr->p_YW->_preferences & World::PREF_WALLSIG )
        fil->printf("    signatures = yes\n");
    else
        fil->printf("    signatures = no\n");

    // Options "Enemy commanders" (src/aituning.h); versions before 0.8.6 skip the line
    fil->printf("    enemy_commander = %s\n", AITune::ChoiceKey(AITune::Choice()));

    // Recovery of stuck computer-flown aircraft (src/flyer_recovery.h); versions before 0.9.3 skip the line
    fil->printf("    flyer_recovery = %s\n", FlyerRecovery::Key(FlyerRecovery::Choice()));

    // the co-op display choices (src/coop_prefs.h); versions that do not know a line skip it
    fil->printf("    coop_awards = %s\n", CoopPrefs::OnOff(CoopPrefs::Current().awards));
    fil->printf("    hide_invite_codes = %s\n", CoopPrefs::OnOff(CoopPrefs::Current().hideCodes));
    fil->printf("    player_colours = %s\n", CoopPrefs::ColoursKey(CoopPrefs::Current().seatColours));
    fil->printf("    coop_host_difficulty = %s\n", CoopPrefs::LevelKey(CoopPrefs::Current().hostLevel));
    fil->printf("    coop_host_more_players_stronger_enemy = %s\n", CoopPrefs::OnOff(CoopPrefs::Current().hostScaling));
    fil->printf("    show_pings = %s\n", CoopPrefs::OnOff(CoopPrefs::Current().pings));
    // single player station turning (src/station_turn_game.h); older versions skip the line
    fil->printf("    station_turning = %s\n", StationTurnGame::g_solo ? "on" : "off");

#ifdef UA_VR_ENABLED
    for (const std::string &l : yw_VRProfileLines())
        fil->printf("    %s\n", l.c_str());
#endif

    // game controller buttons that differ from the default, the stick choices (src/pad_remap.h)
    for (const std::string &l : PadRemap::ProfileLines(PadRemap::Active()))
        fil->printf("    %s\n", l.c_str());
    for (const std::string &l : PadRemap::SetupProfileLines(PadRemap::ActiveSticks(), PadRemap::ActiveKept()))
        fil->printf("    %s\n", l.c_str());

    for (size_t i = 1; i < usr->InputConfig.size(); i++)
    {
        if ( usr->InputConfig[i].Type == World::INPUT_BIND_TYPE_BUTTON )
        {
            fil->printf("    input.button[%d] = ", usr->InputConfig[i].KeyID);
            fil->printf("$");

            if ( usr->InputConfig[i].PKeyCode )
                fil->printf(Input::Engine.KeyNamesTable.at(usr->InputConfig[i].PKeyCode).Name.c_str());
            else
                fil->printf("nop");
        }
        else if ( usr->InputConfig[i].Type == World::INPUT_BIND_TYPE_SLIDER )
        {
            fil->printf("    input.slider[%d] = ", usr->InputConfig[i].KeyID);

            fil->printf("~#");
            fil->printf("$");

            if ( usr->InputConfig[i].NKeyCode != Input::KC_NONE )
            {
                fil->printf(Input::Engine.KeyNamesTable.at(usr->InputConfig[i].NKeyCode).Name.c_str());
            }
            else
            {
                ypa_log_out("Slider(neg) %s is not declared!\n", usr->InputConfigTitle[i].c_str());
                ypa_log_out("Use space-key for it\n");

                fil->printf("space");
            }

            fil->printf("_#");
            fil->printf("$");

            if ( usr->InputConfig[i].PKeyCode != Input::KC_NONE )
            {
                fil->printf(Input::Engine.KeyNamesTable.at(usr->InputConfig[i].PKeyCode).Name.c_str());
            }
            else
            {
                ypa_log_out("Slider(pos) %s is not declared!\n", usr->InputConfigTitle[i].c_str());
                ypa_log_out("Use space-key for it\n");

                fil->printf("space");
            }
        }
        else if ( usr->InputConfig[i].Type == World::INPUT_BIND_TYPE_HOTKEY )
        {
            fil->printf("    input.hotkey[%d] = ", usr->InputConfig[i].KeyID);

            if ( usr->InputConfig[i].PKeyCode != Input::KC_NONE )
                fil->printf(Input::Engine.KeyNamesTable.at(usr->InputConfig[i].PKeyCode).Name.c_str());
            else
                fil->printf("nop");
        }
        else
            continue;

        fil->printf("         ; ");
        fil->printf(usr->InputConfigTitle[i]);
        fil->printf("\n");
    }

    fil->printf("end\n\n");

    return 1;
}

int yw_write_sound(FSMgr::FileHandle *fil, UserData *usr)
{
    fil->printf("new_sound\n");
    fil->printf("    volume = %d\n", usr->soundVolume);
    fil->printf("    cdvolume = %d\n", usr->musicVolume);

    if ( usr->soundFlags & World::SF_INVERTLR )
        fil->printf("    invertlr = yes\n");
    else
        fil->printf("    invertlr = no\n");

    if ( usr->soundFlags & World::SF_CDSOUND )
        fil->printf("    cdsound = yes\n");
    else
        fil->printf("    cdsound = no\n");

    fil->printf("end\n\n");

    return 1;
}

int yw_write_video(FSMgr::FileHandle *fil, UserData *usr)
{
    {
        // the native choice (display_modes.h NativeClearOnSave): one that did not apply at this start (another
        // screen) or is not this profile's resolution (another profile, a fallback) is cleared here; one that is
        // dormant only because the MONITOR row opened the game on another display is kept
        Common::Point ns;
        int nd = -1;
        if ( System::NativeChoice(&ns, &nd) &&
             DisplayModes::NativeClearOnSave(true, System::NativeSetThisSession(), System::NativeApplied(),
                                             DisplayModes::Size(ns.x, ns.y),
                                             DisplayModes::Size(usr->p_YW->_gfxMode.w, usr->p_YW->_gfxMode.h),
                                             System::NativeDormant()) )
        {
            if ( !System::NativeApplied() )
                printf("display: the native choice %dx%d (display %d) is not this profile's (another screen at start, or "
                       "chosen for another profile): cleared\n", ns.x, ns.y, nd);
            else
                printf("display: the native choice %dx%d (display %d) is not this profile's %dx%d: cleared\n", ns.x, ns.y, nd,
                       usr->p_YW->_gfxMode.w, usr->p_YW->_gfxMode.h);
            System::SetNativeChoice(Common::Point(), -1);
        }
    }
    fil->printf("new_video\n");
    // 12 bits per side: a size wider than 4095 (5K) is written as the legacy size older builds would use
    fil->printf("    videomode = %d\n", DisplayLayout::LegacyVideomode(DisplayLayout::Size(usr->p_YW->_gameDefaultRes.x,
                                                                                usr->p_YW->_gameDefaultRes.y), yw_DesktopUnits()));

    if ( usr->GFXFlags & World::GFX_FLAG_FARVIEW )
        fil->printf("    farview = yes\n");
    else
        fil->printf("    farview = no\n");

    if ( usr->GFXFlags & World::GFX_FLAG_16BITTEXTURE )
        fil->printf("    16bittexture = yes\n");
    else
        fil->printf("    16bittexture = no\n");

    if ( usr->GFXFlags & World::GFX_FLAG_DRAWPRIMITIVES )
        fil->printf("    drawprimitive = yes\n");
    else
        fil->printf("    drawprimitive = no\n");

    if ( usr->GFXFlags & World::GFX_FLAG_SKYRENDER )
        fil->printf("    heaven = yes\n");
    else
        fil->printf("    heaven = no\n");

    if ( usr->GFXFlags & World::GFX_FLAG_SOFTMOUSE )
        fil->printf("    softmouse = yes\n");
    else
        fil->printf("    softmouse = no\n");

    if ( usr->enemyIndicator )
        fil->printf("    enemyindicator = yes\n");
    else
        fil->printf("    enemyindicator = no\n");

    fil->printf("    fxnumber = %d\n", usr->fxnumber);
    
    // ";#!gfxmode" = a size 0.8.5 and older know (they drop an unknown one AND its
    // windowed flag), ";#!gfxmode2" = the exact size (older builds skip the key).
    {
        char legacy[96], exact[96];
        DisplayLayout::ModeLines(DisplayLayout::Size(usr->p_YW->_gfxMode.w, usr->p_YW->_gfxMode.h), usr->IsWindowedFlag(),
                                 yw_DesktopUnits(), legacy, exact, sizeof(legacy));
        fil->printf("    %s\n", legacy);
        fil->printf("    %s\n", exact);
    }

    // Screen fit (src/display_layout.h); absent = Aspect AUTO (Stretch on the Quest / phone) / Interface size AUTO.
    fil->printf("    ;#!aspect = %s\n", DisplayLayout::AspectKey(GFX::Engine.PlayerAspect()));
    fil->printf("    ;#!uisize = %s\n", DisplayLayout::UiSizeKey(GFX::Engine.PlayerUiSize()));
    // TV mode (src/display_layout.h): written only when on; absent = off (older builds skip the key)
    if ( GFX::Engine.PlayerTvMode() )
        fil->printf("    ;#!tvmode = %s\n", DisplayLayout::TvModeKey(true));
    // the start-up resolution question was answered (or a size chosen): never asked again
    if ( usr->_resFitAsked )
        fil->printf("    ;#!resfit = 1\n");
    
    fil->printf("end\n\n");

    return 1;
}

int yw_write_level_status(FSMgr::FileHandle *fil, NC_STACK_ypaworld *yw, int lvlid)
{
    //sprintf(buf, "\nbegin_levelstatus %ld\n", lvlid);
    fil->printf("\nbegin_levelstatus %d\n", lvlid);

    //sprintf(buf, "    status = %ld\n", yw->LevelNet->mapInfos[lvlid].field_0);
    fil->printf("    status = %d\n", yw->_globalMapRegions.MapRegions[lvlid].Status);

    fil->printf("end\n\n");

    return 1;
}

int yw_write_levels_statuses(FSMgr::FileHandle *fil, NC_STACK_ypaworld *yw)
{
    for (size_t i = 0; i < yw->_globalMapRegions.MapRegions.size(); i++)
    {
        if ( yw->_globalMapRegions.MapRegions[ i ].Status != TMapRegionInfo::STATUS_NONE )
        {
            if ( !yw_write_level_status(fil, yw, i))
                return 0;
        }
    }
    return 1;
}

int yw_write_buddies(FSMgr::FileHandle *fil, NC_STACK_ypaworld *yw)
{
    for (const TMapBuddy &buddy : yw->_levelInfo.Buddies )
    {
        fil->printf("\nbegin_buddy\n");

        //sprintf(buf, "    commandid = %ld\n", yw->field_2d90->buddies[buddy_id].commandid);
        fil->printf("    commandid = %d\n", buddy.CommandID);

        fil->printf("    type      = %d\n", buddy.Type);

        //sprintf(buf, "    energy    = %ld\n", yw->field_2d90->buddies[buddy_id].energy);
        fil->printf("    energy    = %d\n", buddy.Energy);

        fil->printf("end\n\n");
    }

    return 1;
}

int yw_write_status(TMFWinStatus *status, const char *field, FSMgr::FileHandle *file)
{
    file->printf("    %s = %d_%d_%d_%d_%d_%d_%d_%d_%d_%d_%d_%d_%d_%d\n",
            field,
            (status->Valid ? 1 : 0),
            (status->IsOpen ? 1 : 0),
            status->Rect.x,
            status->Rect.y,
            status->Rect.w,
            status->Rect.h,
            status->Data[0],
            status->Data[1],
            status->Data[2],
            status->Data[3],
            status->Data[4],
            status->Data[5],
            status->Data[6],
            status->Data[7]);

    return 1;
}

int yw_write_shell(FSMgr::FileHandle *fil, UserData *usr)
{
    NC_STACK_ypaworld *yw = usr->p_YW;

    fil->printf("new_shell\n");

    if ( usr->default_lang_dll )
        fil->printf("    language = %s\n", usr->default_lang_dll->c_str());

    if ( yw->_shellConfIsParsed )
    {
        fil->printf("    finder = na_0_0_0_0\n");
        fil->printf("    log    = na_0_0_0_0\n");
        fil->printf("    energy = na_0_0_0_0\n");
        fil->printf("    message = na_0_0_0_0\n");
        fil->printf("    map    = na_0_0_0_0_0_0\n");

        yw_write_status(&yw->_roboMapStatus, "robo_map_status", fil);
        yw_write_status(&yw->_roboFinderStatus, "robo_finder_status", fil);
        yw_write_status(&yw->_vhclMapStatus, "vhcl_map_status", fil);
        yw_write_status(&yw->_vhclFinderStatus, "vhcl_finder_status", fil);
    }

    fil->printf("end\n\n");

    return 1;
}

int yw_write_item_modifers(NC_STACK_ypaworld *yw, FSMgr::FileHandle *fil)
{
    int i = 0;
    for (const World::TVhclProto &proto : yw->_vhclProtos)
    {
        if ( proto.model_id != BACT_TYPES_NOPE )
        {
            fil->printf("modify_vehicle %d\n", i);

            for (int j = 1; j < 8; j++)
            {
                if ( proto.disable_enable_bitmask & (1 << j) )
                    fil->printf("    enable         = %d\n", j);
                else
                    fil->printf("    disable        = %d\n", j);
            }

            fil->printf("    shield         = %d\n", proto.shield);
            fil->printf("    energy         = %d\n", proto.energy);
            fil->printf("    num_weapons    = %d\n", proto.num_weapons);
            fil->printf("    weapon         = %d\n", proto.weapon);
            fil->printf("    radar          = %d\n", proto.radar);
            fil->printf("    fire_x         = %4.2f\n", proto.fire_x);
            fil->printf("    fire_y         = %4.2f\n", proto.fire_y);
            fil->printf("    fire_z         = %4.2f\n", proto.fire_z);
            if (proto.hidden)
                fil->printf("    ;#!hidden      = %s\n", (proto.hidden ? "yes" : "no") );
            if (proto.unhideRadar > 0)
                fil->printf("    ;#!unhide_radar      = %d\n", proto.unhideRadar);
            fil->printf("end\n\n");
        }
        i++;
    }

    i = 0;
    for (const World::TWeapProto &proto : yw->_weaponProtos)
    {
        if ( proto.unitID )
        {
            fil->printf("modify_weapon %d\n", i);

            for (int j = 1; j < 8; j++)
            {
                if ( proto.enable_mask & (1 << j) )
                    fil->printf("    enable         = %d\n", j);
                else
                    fil->printf("    disable        = %d\n", j);
            }

            fil->printf("    shot_time      = %d\n", proto.shot_time);
            fil->printf("    shot_time_user = %d\n", proto.shot_time_user);
            fil->printf("    energy         = %d\n", proto.energy);
            fil->printf("end\n\n");
        }
        
        i++;
    }

    i = 0;
    for (const World::TBuildingProto &proto : yw->_buildProtos )
    {
        if ( proto.TypeIcon )
        {
            fil->printf("modify_building %d\n", i);

            for (int j = 1; j < 8; j++)
            {
                if ( proto.EnableMask & (1 << j) )
                    fil->printf("    enable         = %d\n", j);
                else
                    fil->printf("    disable        = %d\n", j);
            }

            fil->printf("end\n\n");
        }
        i++;
    }

    return 1;
}

int yw_write_levelnum(NC_STACK_ypaworld *yw, FSMgr::FileHandle *fil)
{
    fil->printf("\nbegin_levelnum\n");
    fil->printf("    levelnum = %d\n", yw->_levelInfo.LevelID);
    fil->printf("end\n");

    return 1;
}

void yw_write_map(NC_STACK_ypaworld *yw, const Common::PlaneBytes &map, const std::string &padding, FSMgr::FileHandle *fil)
{
    if ( !padding.empty() )
        fil->printf(padding.c_str());

    fil->printf("%d %d\n", map.Width(), map.Height());

    for (uint32_t y = 0; y < map.Height(); y++)
    {
        if ( !padding.empty() )
            fil->printf(padding.c_str());

        const uint8_t * v6 = map.Line(y);
        
        for (uint32_t x = 0; x < map.Width(); x++ )
        {
            fil->printf("%02x ", *v6);
            v6++;
        }

        fil->printf("\n");
    }
}

void yw_write_ownermap(NC_STACK_ypaworld *yw, FSMgr::FileHandle *fil)
{
    Common::PlaneBytes ownermap = Common::PlaneBytes(yw->_mapSize);

    if ( ownermap.IsOk() )
    {
        for (int y = 0; y < yw->_mapSize.y; y++)
        {
            for (int x = 0; x < yw->_mapSize.x; x++)
                ownermap(x, y) = yw->_cells(x, y).owner;
        }

        fil->printf("\nbegin_ownermap\n");
        yw_write_map(yw, ownermap, "        ", fil);
        fil->printf("end\n");
    }
}

void yw_write_buildmap(NC_STACK_ypaworld *yw, FSMgr::FileHandle *fil)
{
    fil->printf("\nbegin_buildingmap\n");
    yw_write_map(yw, yw->_lvlBuildingsMap, "        ", fil);
    fil->printf("end\n");
}

void yw_write_energymap(NC_STACK_ypaworld *yw, FSMgr::FileHandle *fil)
{
    Common::PlaneBytes energymap = Common::PlaneBytes(yw->_mapSize.x * 3, yw->_mapSize.y * 3);

    if ( energymap.IsOk() )
    {
        for (size_t i = 0; i < yw->_cells.size(); ++i)
        {
            cellArea &cell = yw->_cells.At(i);

            for(size_t j = 0; j < 9; j++)
                energymap( i * 9  + j ) = cell.buildings_health.At(j / 3, j % 3);
        }

        fil->printf("\nbegin_energymap\n");
        yw_write_map(yw, energymap, "        ", fil);
        fil->printf("end\n");
    }
    else
    {
        ypa_log_out("game save error: Unable to create bmo for saving owner\n");
    }
}

int yw_write_bact(NC_STACK_ypabact *bct, FSMgr::FileHandle *fil)
{
    if ( bct->getBACT_viewer() )
        fil->printf("    viewer         = yes\n");
    else
        fil->printf("    viewer         = no\n");
    
    if ( bct->getBACT_inputting() )
        fil->printf("    user           = yes\n");
    else
        fil->printf("    user           = no\n");

    if ( bct->getBACT_bactCollisions() )
        fil->printf("    collision      = yes\n");
    else
        fil->printf("    collision      = no\n");

    fil->printf("    energy         = %d\n", bct->_energy);
    fil->printf("    speed          = %6.5f_%6.5f_%6.5f_%6.5f\n", bct->_fly_dir.x, bct->_fly_dir.y, bct->_fly_dir.z, bct->_fly_dir_length);

    fil->printf(
        "    matrix         = %6.5f_%6.5f_%6.5f_%6.5f_%6.5f_%6.5f_%6.5f_%6.5f_%6.5f\n",
        bct->_rotation.m00,
        bct->_rotation.m01,
        bct->_rotation.m02,
        bct->_rotation.m10,
        bct->_rotation.m11,
        bct->_rotation.m12,
        bct->_rotation.m20,
        bct->_rotation.m21,
        bct->_rotation.m22);

    if ( bct->_bact_type == BACT_TYPES_ROBO )
    {
        NC_STACK_yparobo *roboo = dynamic_cast<NC_STACK_yparobo *>(bct);
        fil->printf(
            "    pos            = %2.2f_%2.2f_%2.2f\n",
            bct->_position.x,
            roboo->_roboYPos,
            bct->_position.z);
    }
    else
        fil->printf(
            "    pos            = %2.2f_%2.2f_%2.2f\n",
            bct->_position.x,
            bct->_position.y,
            bct->_position.z);

    fil->printf("    force          = %2.2f\n", bct->_thraction);
    fil->printf("    gunangle       = %5.4f\n", bct->_gun_angle_user);
    fil->printf("    commandID      = %d\n", (bct->_commandID & 0xFFFFFF));
    fil->printf("    aggression     = %d\n", bct->_aggr);
    fil->printf("    mainstate      = %d\n", bct->_status);
    fil->printf("    extrastate     = %d\n", bct->_status_flg);
    fil->printf("    ident          = %d\n", bct->_gid);
    fil->printf("    killerowner    = %d\n", bct->_killer_owner);

    if ( bct->_primTtype == BACT_TGT_TYPE_UNIT )
        fil->printf("    primary        = %d_%d_%2.2f_%2.2f_%d\n", bct->_primTtype, bct->_primT.pbact->_gid, bct->_primTpos.x, bct->_primTpos.z, bct->_primT_cmdID);
    else
        fil->printf("    primary        = %d_0_%2.2f_%2.2f_%d\n", bct->_primTtype, bct->_primTpos.x, bct->_primTpos.z, bct->_primT_cmdID);

    for (int i = 0; i < bct->_waypoints_count; i++)
        fil->printf("    waypoint       = %d_%2.2f_%2.2f\n", i, bct->_waypoints[i].x, bct->_waypoints[i].z);

    fil->printf("    num_wp         = %d\n", bct->_waypoints_count);
    fil->printf("    count_wp       = %d\n", bct->_current_waypoint);

    return 1;
}

bool NC_STACK_ypaworld::yw_write_robo(NC_STACK_yparobo *robo, FSMgr::FileHandle *fil)
{
    fil->printf("\nbegin_robo %d\n", robo->_vehicleID);

    const char *isuser = "no";

    if (robo == _userRobo)
        isuser = "yes";

    fil->printf("    is_user_robo   = %s\n", isuser);

    if ( !yw_write_bact(robo, fil) )
        return false;

    fil->printf("    owner          = %d\n", robo->_owner);
    fil->printf("    robostate      = %d\n", robo->_roboState & 0xC00F );
    fil->printf("    dockenergy     = %d\n", robo->_roboDockEnerg);
    fil->printf("    dockcount      = %d\n", robo->_roboDockCnt);
    fil->printf("    dockuser       = %d\n", robo->_roboDockUser);
    fil->printf("    docktime       = %d\n", robo->_roboDockTime);
    fil->printf("    docktargetpos  = %2.2f_%2.2f\n", robo->_roboDockTargetPos.x, robo->_roboDockTargetPos.z);
    fil->printf("    docktargetID   = %d\n", robo->_roboDockTargetCommandID);
    fil->printf("    docktargettype = %d\n", robo->_roboDockTargetType);
    fil->printf("    dockaggr       = %d\n", robo->_roboDockAggr);
    fil->printf("    battvehicle    = %d\n", robo->_roboEnergyLife);
    fil->printf("    battbeam       = %d\n", robo->_roboEnergyMove);
    fil->printf("    fillmodus      = %d\n", robo->_roboFillMode);
    fil->printf("    maximum        = %d\n", robo->_energy_max);
    fil->printf("    buildspare     = %d\n", robo->_roboBuildSpare);
    fil->printf("    vhoriz         = %7.5f\n", robo->_viewer_horiz_angle);
    fil->printf("    vvert          = %7.5f\n", robo->_viewer_vert_angle);
    fil->printf("    con_budget     = %d\n", robo->_roboEpConquer);
    fil->printf("    def_budget     = %d\n", robo->_roboEpDefense);
    fil->printf("    rec_budget     = %d\n", robo->_roboEpRecon);
    fil->printf("    rob_budget     = %d\n", robo->_roboEpRobo);
    fil->printf("    rad_budget     = %d\n", robo->_roboEpRadar);
    fil->printf("    pow_budget     = %d\n", robo->_roboEpPower);
    fil->printf("    saf_budget     = %d\n", robo->_roboEpSafety);
    fil->printf("    cpl_budget     = %d\n", robo->_roboEpChangePlace);
    fil->printf("    saf_delay     = %d\n", robo->_roboSafetyDelay);
    fil->printf("    pow_delay     = %d\n", robo->_roboPowerDelay);
    fil->printf("    rad_delay     = %d\n", robo->_roboRadarDelay);
    fil->printf("    cpl_delay     = %d\n", robo->_roboPositionDelay);
    fil->printf("    def_delay     = %d\n", robo->_roboEnemyDelay);
    fil->printf("    con_delay     = %d\n", robo->_roboConqDelay);
    fil->printf("    rec_delay     = %d\n", robo->_roboExploreDelay);
    fil->printf("    rob_delay     = %d\n", robo->_roboDangerDelay);
    fil->printf("    reload_const  = %d\n", robo->_reload_const);
    fil->printf("end\n\n");
    return true;
}

int yw_write_gun(NC_STACK_ypabact *bct, FSMgr::FileHandle *fil)
{
    if ( bct->_bact_type == BACT_TYPES_GUN )
    {
        NC_STACK_ypagun *guno = (NC_STACK_ypagun *)bct;

        fil->printf("    gunbasis = %7.6f_%7.6f_%7.6f\n",
                    guno->_gunBasis.x,
                    guno->_gunBasis.y,
                    guno->_gunBasis.z);
    }
    return 1;
}

int yw_write_commander(NC_STACK_ypabact *bct, FSMgr::FileHandle *fil)
{
    fil->printf("\nbegin_commander %d\n", bct->_vehicleID);

    if ( !yw_write_bact(bct, fil) )
        return 0;

    if ( !yw_write_gun(bct, fil) )
        return 0;

    fil->printf("end\n\n");

    return 1;
}

int yw_write_slave(NC_STACK_ypabact *bct, FSMgr::FileHandle *fil)
{
    fil->printf("\nbegin_slave %d\n", bct->_vehicleID);

    if ( !yw_write_bact(bct, fil) )
        return 0;

    if ( !yw_write_gun(bct, fil) )
        return 0;

    fil->printf("end\n\n");

    return 1;
}

int yw_write_extraviewer(NC_STACK_ypabact *bct, FSMgr::FileHandle *fil)
{
    if ( bct->_bact_type == BACT_TYPES_GUN )
    {
        int v7 = -1;
        
        fil->printf("\nbegin_extraviewer\n");

        int i = 0;
        for (World::TRoboGun &gun : bct->_host_station->_roboGuns)
        {
            if ( gun.gun_obj == bct )
            {
                v7 = i;
                break;
            }
            
            i++;
        }

        if ( v7 >= 0 )
        {
            fil->printf("    kind = robogun\n");
            fil->printf("    number = %d\n", v7);
            fil->printf("end\n\n");
            return 1;
        }

        ypa_log_out("Error: Gun not found in yrd!\n");
    }
    return 0;
}

bool NC_STACK_ypaworld::yw_write_units(FSMgr::FileHandle *fil)
{
    for ( World::RefBactList::reverse_iterator staIt = _unitsList.rbegin(); staIt != _unitsList.rend(); staIt++ )
    {
        NC_STACK_ypabact *station = *staIt;
        
        if ( station->_status != BACT_STATUS_DEAD )
        {
            if ( !yw_write_robo((NC_STACK_yparobo *)station, fil) )
                return false;

            for ( World::RefBactList::reverse_iterator comIt = station->_kidList.rbegin(); comIt != station->_kidList.rend(); comIt++ )
            {
                NC_STACK_ypabact *commander = *comIt;
                bool a4 = false;

                if ( commander->_bact_type == BACT_TYPES_GUN )
                {
                    NC_STACK_ypagun *gun = dynamic_cast<NC_STACK_ypagun *>( commander );
                    a4 = gun->IsRoboGun();
                }

                if ( !a4 )
                {
                    if ( !yw_write_commander(commander, fil) )
                        return false;
                }
                else
                {
                    if ( commander->getBACT_viewer() )
                    {
                        if ( !yw_write_extraviewer(commander, fil) )
                            return false;
                    }
                }
                
                for ( World::RefBactList::reverse_iterator slvIt = commander->_kidList.rbegin(); slvIt != commander->_kidList.rend(); slvIt++ )
                {
                    NC_STACK_ypabact *slave = *slvIt;
                    bool v9 = false;
                    if ( slave->_bact_type == BACT_TYPES_GUN )
                    {
                        NC_STACK_ypagun *gun = dynamic_cast<NC_STACK_ypagun *>( slave );
                        v9 = gun->IsRoboGun();
                    }

                    if ( !v9 )
                    {
                        if ( !yw_write_slave(slave, fil) )
                            return false;
                    }
                    else if ( slave->getBACT_viewer() )
                    {
                        if ( !yw_write_extraviewer(slave, fil) )
                            return false;
                    }
                }
            }
        }
    }

    return true;
}

int yw_write_wunderinfo(NC_STACK_ypaworld *yw, FSMgr::FileHandle *fil)
{
    fil->printf("\nbegin_wunderinfo\n");

    size_t i = 0;
    for ( const TMapGem &gem : yw->_techUpgrades )
    {
        if ( yw->GetSector(gem.CellId)->PurposeType != cellArea::PT_TECHUPGRADE )
            fil->printf("    disablegem %d\n", i);

        i++;
    }

    fil->printf("end\n\n");
    return 1;
}

int yw_write_kwfactor(NC_STACK_ypaworld *yw, FSMgr::FileHandle *fil)
{
    fil->printf("\nbegin_kwfactor\n");

    for (const auto &kw : yw->_powerStations)
    {
        if ( kw.second.pCell )
            fil->printf("    kw = %d_%d_%d\n", kw.second.CellId.x, kw.second.CellId.y, kw.second.EffectivePower);
    }
    
    fil->printf("end\n\n");
    return 1;
}

int yw_write_globals(NC_STACK_ypaworld *yw, FSMgr::FileHandle *fil)
{
    fil->printf("\nbegin_globals\n");
    fil->printf("    time = %d\n", yw->_timeStamp);
    fil->printf("end\n\n");
    return 1;
}

int yw_write_superbomb(NC_STACK_ypaworld *yw, FSMgr::FileHandle *fil)
{
    int i = 0;
    for ( const TMapSuperItem &sitem : yw->_levelInfo.SuperItems)
    {
        fil->printf("\nbegin_superbomb\n");
        fil->printf("    num               = %d\n", i);
        fil->printf("    status            = %d\n", sitem.State);
        fil->printf("    active_timestamp  = %d\n", sitem.ActiveTime);
        fil->printf("    trigger_timestamp = %d\n", sitem.TriggerTime);
        fil->printf("    activated_by      = %d\n", sitem.ActivateOwner);
        fil->printf("    countdown         = %d\n", sitem.CountDown);
        fil->printf("    last_ten_sec      = %d\n", sitem.LastTenSec);
        fil->printf("    last_sec          = %d\n", sitem.LastSec);
        fil->printf("    radius            = %d\n", sitem.CurrentRadius);
        fil->printf("    last_radius       = %d\n", sitem.LastRadius);
        fil->printf("end\n");
        
        i++;
    }

    return 1;
}

int yw_write_histbuffer(const std::vector<uint8_t> &buff, FSMgr::FileHandle *fil)
{
    fil->printf("    history_buffer = \n");
    fil->printf("    64 64\n");

    size_t k = 0;
    for (int i = 0; i < 64; i++)
    {
        fil->printf("    ");

        for (int j = 0; j < 64; j++)
        {
            fil->printf("%02x ", buff[k]);
            k++;
        }

        fil->printf("\n");
    }

    fil->printf("\n");
    return 1;
}

int yw_write_history(NC_STACK_ypaworld *yw, FSMgr::FileHandle *fil)
{
    fil->printf(";------------------------------------------------------------\n");
    fil->printf("; History Buffers\n");
    fil->printf(";------------------------------------------------------------\n");
    fil->printf("begin_history\n");

    std::vector<uint8_t> buf;
    const size_t BuffSize = 64 * 64;

    World::History::Instance HistDecoders;

    auto reader = yw->_history.GetReader();

    bool run = true;
    while ( run && !reader.Eof() )
    {
        World::History::Record *decoder = HistDecoders[ reader.ReadU8() ];

        if (decoder)
        {
            if ( buf.size() + 1 + decoder->dataSize > BuffSize ) // Write buffer
            {
                if (BuffSize - buf.size() > 0)
                    Common::Append(&buf, std::vector<uint8_t>(BuffSize - buf.size(), 0));

                yw_write_histbuffer(buf, fil);

                buf.clear();
            }

            buf.push_back(decoder->type);
            Common::Append(&buf, reader.Read(decoder->dataSize));
        }
        else
        {
            run = false;
        }
    }

    if (buf.size())
    {
        if (BuffSize - buf.size() > 0)
            Common::Append(&buf, std::vector<uint8_t>(BuffSize - buf.size(), 0));

        yw_write_histbuffer(buf, fil);
    }

    fil->printf("end");

    return 1;
}

int yw_write_masks(NC_STACK_ypaworld *yw, FSMgr::FileHandle *fil)
{
    fil->printf("\nbegin_masks\n");
    fil->printf("    ownermask = %d\n", yw->_levelInfo.OwnerMask);
    fil->printf("    usermask  = %d\n", yw->_levelInfo.UserMask);
    fil->printf("end\n");
    return 1;
}
