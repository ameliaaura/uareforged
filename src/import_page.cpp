// "IMPORT SAVES" on the Save/Load page (import_page.h).
#include "import_page.h"

#include <SDL2/SDL.h>
#include <cstdlib>
#include <string>
#include <vector>

#include "includes.h"
#include "yw.h"
#include "yw_internal.h"
#include "font.h"
#include "lstvw.h"
#include "button.h"
#include "env.h"
#include "utils.h"
#include "game_clock.h"
#include "save_import.h"
#include "save_safety.h"
#include "folder_pick.h"
#ifdef UA_VR_ENABLED
#include "vr/vr.h"
#endif
#include "system/fsmgr.h"
#include "fmtlib/printf.h"

void sub_4C41DC(NC_STACK_ypaworld *yw, GuiList *lstvw, CmdStream *out, const std::string &txt);

namespace ImportPage
{
namespace
{
struct Row
{
    SaveImport::Found found;
    bool marked = false;
    std::string importedAs;     // set once copied in
};

bool s_open = false;
std::string s_path;             // the folder (typed, pasted, picked or dropped)
size_t s_cursor = 0;
std::vector<Row> s_rows;
int s_sel = 0;                  // highlighted row
std::string s_status;           // the third caption line
bool s_looked = false;          // s_rows belong to s_path

std::string Adv(int id)
{
    return Locale::Text::Advanced(id);
}

// the campaign the game runs now: its save folder ("save", "Ghorsave", "Taersave" in assign.txt)
SaveImport::Campaign CurrentCampaign()
{
    std::string p = Common::Env.GetPrefix("save");
    while ( !p.empty() && (p.back() == '/' || p.back() == '\\') )
        p.pop_back();
    const size_t s = p.find_last_of("/\\:");
    return SaveImport::CampaignOfSaveFolder(s == std::string::npos ? p : p.substr(s + 1));
}

// the save folder on disk ("" when it is not there)
std::string SaveFolderOnDisk()
{
    std::string v = correctSeparatorAndExt(Common::Env.ApplyPrefix("save:x"));
    const size_t s = v.find_last_of("/\\");
    if ( s == std::string::npos )
        return "";
    v.erase(s);
    FSMgr::iNode *n = FSMgr::iDir::findNode(v);
    if ( !n || n->getType() != FSMgr::iNode::NTYPE_DIR )
        return "";
    return n->getPath();
}

std::string SaveFolderVirtual()
{
    std::string v = correctSeparatorAndExt(Common::Env.ApplyPrefix("save:x"));
    const size_t s = v.find_last_of("/\\");
    return s == std::string::npos ? std::string() : v.substr(0, s);
}

// a typed or pasted folder: quotes, a file:// address and a leading ~ are understood
std::string CleanPath(std::string p)
{
    while ( !p.empty() && (p.back() == '\n' || p.back() == '\r' || p.back() == ' ' || p.back() == '\t') )
        p.pop_back();
    while ( !p.empty() && (p[0] == ' ' || p[0] == '\t') )
        p.erase(0, 1);
    if ( p.size() >= 2 && ((p[0] == '"' && p.back() == '"') || (p[0] == '\'' && p.back() == '\'')) )
        p = p.substr(1, p.size() - 2);
    if ( p.compare(0, 7, "file://") == 0 )
    {
        std::string d;
        for (size_t i = 7; i < p.size(); i++)
        {
            if ( p[i] == '%' && i + 2 < p.size() && isxdigit((unsigned char)p[i + 1]) && isxdigit((unsigned char)p[i + 2]) )
            {
                d += (char)strtol(p.substr(i + 1, 2).c_str(), NULL, 16);
                i += 2;
            }
            else
                d += p[i];
        }
        p = d;
    }
    if ( !p.empty() && p[0] == '~' )
        if ( const char *h = getenv("HOME") )
            p = std::string(h) + p.substr(1);
    return p;
}

std::vector<std::string> ExtraRoots(const std::string &path)
{
    std::vector<std::string> r;
#ifdef _WIN32
    // the 1998 game installed under Program Files wrote its saves to the VirtualStore copy of its folder
    if ( const char *la = getenv("LOCALAPPDATA") )
    {
        const std::string vs = SaveImport::VirtualStoreFor(path, la);
        if ( !vs.empty() )
            r.push_back(vs);
    }
#else
    (void)path;
#endif
    return r;
}

bool Importable(const Row &r)
{
    return r.found.problem == SaveImport::P_NONE && r.importedAs.empty();
}

int MarkedCount()
{
    int n = 0;
    for (const Row &r : s_rows)
        if ( r.marked && Importable(r) )
            n++;
    return n;
}

std::string RowStatus(const Row &r)
{
    switch ( r.found.problem )
    {
    case SaveImport::P_NO_USER_FILE:
    case SaveImport::P_DAMAGED:
        return Adv(Locale::ADV_IMPORT_DAMAGED);
    case SaveImport::P_OTHER_CAMPAIGN:
        // the campaign as the launcher names it (Metropolis Dawn: Ghorkov / Taerkasten)
        return fmt::sprintf(Adv(Locale::ADV_IMPORT_CAMPAIGN),
                            r.found.campaign == SaveImport::CAMPAIGN_GHOR ? "Ghorkov" :
                            r.found.campaign == SaveImport::CAMPAIGN_TAER ? "Taerkasten" : "Urban Assault");
    default:
        break;
    }
    if ( !r.found.leftOut.empty() )
        return Adv(Locale::ADV_IMPORT_LEFTOUT);
    return "";
}

void Look(UserData *u)
{
    s_path = CleanPath(s_path);
    s_cursor = s_path.size();
    s_rows.clear();
    s_sel = 0;
    s_looked = true;
    const std::vector<SaveImport::Found> found = SaveImport::Find(s_path, CurrentCampaign(), ExtraRoots(s_path));
    printf("import: looked in a folder: %d profile(s)\n", (int)found.size());
    for (const SaveImport::Found &f : found)
    {
        Row r;
        r.found = f;
        r.marked = f.problem == SaveImport::P_NONE;
        s_rows.push_back(r);
        printf("import:   %s: %s, %d won, play time %u, %d file(s), %d left out%s%s\n", f.name.c_str(),
               f.problem == SaveImport::P_NONE ? "importable" :
               (f.problem == SaveImport::P_OTHER_CAMPAIGN ? "other campaign" : ("refused (" + f.user.why + ")").c_str()),
               f.user.won, f.user.playTicks, (int)f.files.size(), (int)f.leftOut.size(),
               f.missionSave ? ", mission save" : "", f.user.progress ? ", progress" : "");
    }
    s_status = fmt::sprintf(Adv(Locale::ADV_IMPORT_FOUND), (int)found.size());
    if ( SaveImport::LastFindCut() )
        printf("import: the look stopped at its work limit (a very big folder): the list may be incomplete\n");
    u->disk_listvw.selectedEntry = 0;
    u->disk_listvw.firstShownEntries = 0;
}

// copy the marked profiles in; returns how many came in
int ImportMarked(UserData *u)
{
    const std::string saveDir = SaveFolderOnDisk();
    if ( saveDir.empty() )
    {
        printf("import: the save folder is not there\n");
        SaveSafety::SetLastFailStage(SaveSafety::WS_TEMP_FAILED);
        SaveSafety::NoteFailure("import", SDL_GetTicks());
        return 0;
    }
    SaveImport::CleanWorkFolders(saveDir);
    std::vector<std::string> taken;
    for (const ProfilesNode &p : u->profiles)
        taken.push_back(p.name);

    int n = 0;
    std::string done;
    for (Row &r : s_rows)
    {
        if ( !r.marked || !Importable(r) )
            continue;
        const SaveImport::Result res = SaveImport::Import(r.found, saveDir, taken);
        if ( !res.ok )
        {
            printf("import: %s not imported: %s (error %d)\n", r.found.name.c_str(), res.why.c_str(), res.err);
            // the failed-save notice (disk full / not writable / in use), as for any save
            SaveSafety::SetLastFailStage(res.stage);
            SaveSafety::NoteFailure("import " + r.found.name, SDL_GetTicks());
            break;
        }
        r.importedAs = res.newName;
        r.marked = false;
        taken.push_back(res.newName);
        n++;
        for (const std::string &lo : res.leftOut)
        {
            r.found.leftOut.push_back(lo);  // changed or damaged since the look: left out at the copy
            printf("import: %s: %s left out at the copy (changed since the look)\n", r.found.name.c_str(), lo.c_str());
        }
        // the game's own file tree and the profile list learn the new folder (only listed when the tree has it:
        // a row the game cannot open would fail to load)
        if ( !FSMgr::iDir::attachDiskDir(SaveFolderVirtual(), res.newName) )
        {
            printf("import: %s copied, but the file tree did not take it (it shows after a restart)\n", res.newName.c_str());
            continue;
        }
        u->profiles.emplace_back();
        ProfilesNode &p = u->profiles.back();
        p.name = res.newName;
        p.fraction = 1;
        p.totalElapsedTime = (int)r.found.user.playTicks;
        u->disk_listvw.numEntries++;
        printf("import: %s imported as %s (%d file(s)%s)\n", r.found.name.c_str(), res.newName.c_str(), (int)r.found.files.size(),
               r.found.leftOut.empty() ? "" : fmt::sprintf(", %d damaged left out", (int)r.found.leftOut.size()).c_str());
        if ( !done.empty() )
            done += ", ";
        done += res.newName == r.found.name ? res.newName : r.found.name + " > " + res.newName;
    }
    if ( n )
        s_status = fmt::sprintf(Adv(Locale::ADV_IMPORT_DONE), done);
    return n;
}

void SetEnabled(UserData *u, int id, bool on)
{
    NC_STACK_button::button_66arg a;
    a.field_4 = 0;
    a.butID = id;
    if ( on )
        u->disk_button->Enable(&a);
    else
        u->disk_button->Disable(&a);
}

std::string Shown(const std::string &s)
{
    return s.empty() ? std::string(" ") : s;
}

// the folder in the name field, its end kept in view, with the cursor
std::string FieldText(UserData *u)
{
    std::string t = s_path;
    t.insert(std::min(s_cursor, t.size()), 1, '_');
    const int maxChars = std::max(16, (int)(u->disk_listvw.entryWidth / std::max(1, (int)u->p_YW->_fontH * 3 / 5)));
    if ( (int)t.size() > maxChars )
    {
        size_t start = t.size() - maxChars + 3;
        if ( s_cursor < start )
            start = s_cursor;
        t = "..." + t.substr(start, maxChars - 3);
    }
    return t;
}

void RestorePage(UserData *u)
{
    u->disk_button->SetText(1108, Locale::Text::Dialogs(Locale::DLG_P_TITLE));
    u->disk_button->SetText(1109, Locale::Text::Dialogs(Locale::DLG_P_TXT2));
    u->disk_button->SetText(1110, Locale::Text::Dialogs(Locale::DLG_P_TXT3));
    u->disk_button->SetText(1111, Locale::Text::Dialogs(Locale::DLG_P_TXT4));
    u->disk_button->SetText(1105, Locale::Text::Common(Locale::CMN_OK));
    u->disk_button->SetText(kButtonId, Adv(Locale::ADV_IMPORT_SAVES));
}
}

bool Offered()
{
#if defined(__ANDROID__)
    return false;
#elif defined(UA_VR_ENABLED)
    return !VR::Active();
#else
    return true;
#endif
}

bool IsOpen()
{
    return s_open;
}

void Open(UserData *u, bool withPicker)
{
    if ( !Offered() )
        return;
    s_open = true;
    s_rows.clear();
    s_looked = false;
    std::string stale;
    FolderPick::TakeDropped(&stale);   // a drop on another screen is not for this page
    s_cursor = s_path.size();
    s_status = " ";
    u->diskScreenMode = 0;
    u->disk_listvw.selectedEntry = 0;
    u->disk_listvw.firstShownEntries = 0;
    printf("import: page opened (folder window %s)\n", FolderPick::Available() ? "available" : "not available");
    if ( withPicker && FolderPick::Available() )
        FolderPick::Start(Adv(Locale::ADV_IMPORT_TXT1));
}

void Close(UserData *u)
{
    if ( !s_open )
        return;
    s_open = false;
    RestorePage(u);
    // back on the usual list: select the profile in use, as the page does on open
    int i = 0;
    u->diskListActiveElement = 0;
    for (const ProfilesNode &p : u->profiles)
    {
        i++;
        if ( !StriCmp(p.name, u->UserName) )
            u->diskListActiveElement = i;
    }
    u->userNameDir = u->UserName;
    u->userNameDirCursor = u->userNameDir.size();
    u->disk_listvw.numEntries = u->profiles.size();
    if ( u->diskListActiveElement )
        u->disk_listvw.PosOnSelected(u->diskListActiveElement - 1);
    printf("import: page closed\n");
}

void Process(UserData *u, int code)
{
    if ( !s_open )
        return;
    TInputState *in = u->Input;

    // answers from the folder window and folders dropped on the window
    std::string picked;
    if ( FolderPick::Poll(&picked) && !picked.empty() )
    {
        s_path = picked;
        printf("import: folder chosen in the folder window\n");
        Look(u);
    }
    if ( FolderPick::TakeDropped(&picked) && !picked.empty() )
    {
        s_path = picked;
        printf("import: folder dropped on the window\n");
        Look(u);
    }

    // buttons
    if ( code == kButtonCode )
    {
        if ( !FolderPick::Start(Adv(Locale::ADV_IMPORT_TXT1)) )
            printf("import: no folder window here (type or drop a folder)\n");
    }
    else if ( code == 1164 && s_looked )    // OK = IMPORT (only the rows of the folder in the field)
        ImportMarked(u);
    else if ( code == 1165 )      // CANCEL
    {
        Close(u);
        return;
    }
    else if ( code == 1250 )
        u->p_YW->_helpURL = Locale::Text::Help(Locale::HELP_SAVEGAME);

    // keys: the folder field takes the typing; Enter looks there; Up / Down pick a row, Tab marks it
    if ( in && !FolderPick::Busy() )
    {
        const bool chord = (SDL_GetModState() & (KMOD_CTRL | KMOD_GUI)) != 0;
        if ( in->KbdLastHit == Input::KC_V && chord )
        {
            if ( char *c = SDL_GetClipboardText() )
            {
                const std::string clip = CleanPath(c);
                SDL_free(c);
                if ( !clip.empty() && clip.find('\n') == std::string::npos && clip.size() < 2048 )
                {
                    s_path.insert(std::min(s_cursor, s_path.size()), clip);
                    s_cursor = std::min(s_cursor, s_path.size()) + clip.size();
                    s_looked = false;
                }
            }
        }
        else if ( in->KbdLastHit == Input::KC_ESCAPE )
        {
            Close(u);
            return;
        }
        else if ( in->KbdLastHit == Input::KC_RETURN )
        {
            if ( !s_path.empty() )
                Look(u);
        }
        else if ( in->KbdLastHit == Input::KC_BACKSPACE )
        {
            if ( s_cursor > 0 && s_cursor <= s_path.size() )
            {
                s_path.erase(--s_cursor, 1);
                s_looked = false;
            }
        }
        else if ( in->KbdLastHit == Input::KC_DELETE )
        {
            if ( s_cursor < s_path.size() )
            {
                s_path.erase(s_cursor, 1);
                s_looked = false;
            }
        }
        else if ( in->KbdLastHit == Input::KC_LEFT )
        {
            if ( s_cursor > 0 )
                s_cursor--;
        }
        else if ( in->KbdLastHit == Input::KC_RIGHT )
        {
            if ( s_cursor < s_path.size() )
                s_cursor++;
        }
        else if ( in->KbdLastHit == Input::KC_HOME )
            s_cursor = 0;
        else if ( in->KbdLastHit == Input::KC_END )
            s_cursor = s_path.size();
        else if ( in->KbdLastHit == Input::KC_TAB )
        {
            if ( s_sel >= 0 && s_sel < (int)s_rows.size() && Importable(s_rows[s_sel]) )
                s_rows[s_sel].marked = !s_rows[s_sel].marked;
        }
        // typed text comes one byte a frame, apart from the key of that frame (as the name field reads it)
        if ( in->chr >= ' ' && !chord && s_path.size() < 2048 )
        {
            s_path.insert(std::min(s_cursor, s_path.size()), 1, (char)in->chr);
            s_cursor = std::min(s_cursor, s_path.size() - 1) + 1;
            s_looked = false;
        }
    }

    // the list: a click marks or unmarks the row; Up / Down move (GuiList)
    u->disk_listvw.numEntries = s_rows.size();
    u->disk_listvw.InputHandle(u->p_YW, in);
    if ( !s_rows.empty() )
    {
        int sel = u->disk_listvw.selectedEntry;
        if ( sel < 0 )
            sel = 0;
        if ( sel >= (int)s_rows.size() )
            sel = s_rows.size() - 1;
        s_sel = sel;
        if ( (u->disk_listvw.listFlags & GuiList::GLIST_FLAG_SEL_DONE) && Importable(s_rows[s_sel]) )
        {
            s_rows[s_sel].marked = !s_rows[s_sel].marked;
            printf("import: %s %s\n", s_rows[s_sel].found.name.c_str(), s_rows[s_sel].marked ? "marked" : "unmarked");
        }
    }
    u->disk_listvw.Formate(u->p_YW);

    // the page's captions and buttons (after the Save/Load page's own update of this frame)
    const std::string rowNote = (s_sel >= 0 && s_sel < (int)s_rows.size()) ? RowStatus(s_rows[s_sel]) : std::string();
    u->disk_button->SetText(1108, Adv(Locale::ADV_IMPORT_SAVES));
    u->disk_button->SetText(1109, Adv(Locale::ADV_IMPORT_TXT1));
    u->disk_button->SetText(1110, Adv(Locale::ADV_IMPORT_TXT2));
    u->disk_button->SetText(1111, Shown(rowNote.empty() ? s_status : rowNote));
    u->disk_button->SetText(1105, Adv(Locale::ADV_IMPORT_DO));
    u->disk_button->SetText(kButtonId, Adv(Locale::ADV_IMPORT_CHOOSE));
    u->disk_button->SetText(1100, FieldText(u));
    SetEnabled(u, 1101, false);
    SetEnabled(u, 1102, false);
    SetEnabled(u, 1103, false);
    SetEnabled(u, 1104, false);
    SetEnabled(u, 1100, true);      // the folder stays readable (a disabled caption is not drawn)
    SetEnabled(u, kButtonId, FolderPick::Available() && !FolderPick::Busy());
    SetEnabled(u, 1105, s_looked && MarkedCount() > 0);    // rows of a folder no longer in the field: not imported
}

bool DrawList(NC_STACK_ypaworld *yw, UserData *u)
{
    if ( !s_open )
        return false;
    GuiList &lv = u->disk_listvw;
    lv.itemBlock.clear();
    lv.SetRect(yw, -2, -2);
    lv.ItemsPreLayout(yw, &lv.itemBlock, 0, "uvw");

    int i = 0;
    for (const Row &r : s_rows)
    {
        if ( i >= lv.firstShownEntries && i < lv.shownEntries + lv.firstShownEntries )
        {
            const bool sel = i == s_sel;
            const uint8_t font = sel ? 9 : 0, space = sel ? 99 : 102, pre = sel ? 98 : 102, post = sel ? 100 : 102;
            const int w = lv.entryWidth - 2 * yw->_fontBorderW;
            FontUA::ColumnItem c[4];
            const char *mark = !r.importedAs.empty() ? "= " : (r.found.problem != SaveImport::P_NONE ? "- " : (r.marked ? "+ " : "  "));
            c[0].txt = mark + (r.importedAs.empty() ? r.found.name : r.importedAs);
            c[0].width = w * 0.42;
            c[0].flags = 37;
            c[0].prefixChar = pre;
            c[1].txt = fmt::sprintf(Adv(Locale::ADV_IMPORT_WON), r.found.user.won);
            c[1].width = w * 0.16;
            c[1].flags = 0x20 | 8;          // right-aligned (FontUA: 1 prefix, 2 postfix, 4 left, 8 right)
            const uint32_t secs = GameClock::DisplaySeconds(r.found.user.playTicks, 1000);
            c[2].txt = fmt::sprintf("%02d:%02d:%02d", secs / 3600, secs % 3600 / 60, secs % 60);
            c[2].width = w * 0.20;
            c[2].flags = 0x20 | 8;
            c[3].txt = SaveImport::DateText(r.found.date);
            c[3].width = w - c[0].width - c[1].width - c[2].width;
            c[3].flags = 0x20 | 8 | 2;      // the row's end piece
            c[3].postfixChar = post;
            for (FontUA::ColumnItem &x : c)
            {
                x.fontID = font;
                x.spaceChar = space;
            }

            FontUA::select_tileset(&lv.itemBlock, 0);
            FontUA::store_u8(&lv.itemBlock, 123);
            const int col = !r.importedAs.empty() ? 2 : (sel ? 62 : 61);
            FontUA::set_txtColor(&lv.itemBlock, yw->_iniColors[col].r, yw->_iniColors[col].g, yw->_iniColors[col].b);
            FormateColumnItem(yw, &lv.itemBlock, 4, c);
            FontUA::select_tileset(&lv.itemBlock, 0);
            FontUA::store_u8(&lv.itemBlock, 125);
            FontUA::next_line(&lv.itemBlock);
        }
        i++;
    }
    if ( i <= 10 )
    {
        lv.shownEntries = i;
        for (int k = 0; k < 10 - i; k++)
            sub_4C41DC(yw, &lv, &lv.itemBlock, " ");
    }
    lv.numEntries = i;
    lv.ItemsPostLayout(yw, &lv.itemBlock, 0, "xyz");
    FontUA::set_end(&lv.itemBlock);
    GFX::Engine.ProcessDrawSeq(lv.cmdCommands, &lv.cmdInclude);
    return true;
}

void DevImport(UserData *u, const std::string &folder)
{
    const bool wasOpen = s_open;
    s_open = true;
    s_path = folder;
    Look(u);
    const int n = ImportMarked(u);
    printf("import: dev import done: %d imported\n", n);
    for (const Row &r : s_rows)
        printf("import:   result %s -> %s\n", r.found.name.c_str(), r.importedAs.empty() ? "(not imported)" : r.importedAs.c_str());
    s_open = wasOpen;
    if ( !wasOpen )
    {
        u->disk_listvw.numEntries = u->profiles.size();
        s_rows.clear();
    }
}

void DevShow(UserData *u, const std::string &folder)
{
    Open(u);
    if ( !s_open )
        return;
    s_path = folder;
    Look(u);
}
}
