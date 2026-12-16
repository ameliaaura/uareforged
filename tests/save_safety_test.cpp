// Save safety (src/save_safety.h): saves written in one step, the failed-save notice, replaying won missions.
// No SDL, no game data. Writes only inside a temp folder it creates and removes.
//   c++ -std=c++14 -Wall -Isrc tests/save_safety_test.cpp src/save_safety.cpp -o save_safety_test
//   ./save_safety_test [work-dir]          (default: the current folder)
#include "save_safety.h"

#include <cstdio>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#include <sys/stat.h>
#if defined(_WIN32)
#include <windows.h>
#include <direct.h>
#include <io.h>
#else
#include <dirent.h>
#include <unistd.h>
#endif

static int g_checks = 0, g_failed = 0;

static void Check(bool ok, const std::string &what)
{
    g_checks++;
    if ( !ok )
    {
        g_failed++;
        printf("FAIL: %s\n", what.c_str());
    }
}

static std::string ReadAll(const std::string &path, bool *exists = NULL)
{
    FILE *f = fopen(path.c_str(), "rb");
    if ( exists )
        *exists = f != NULL;
    if ( !f )
        return std::string();
    std::string s;
    char buf[4096];
    size_t n;
    while ( (n = fread(buf, 1, sizeof(buf), f)) > 0 )
        s.append(buf, n);
    fclose(f);
    return s;
}

static std::vector<std::string> ListDir(const std::string &dir)
{
    std::vector<std::string> out;
#if defined(_WIN32)
    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA((dir + "\\*").c_str(), &fd);
    if ( h != INVALID_HANDLE_VALUE )
    {
        do
        {
            if ( strcmp(fd.cFileName, ".") && strcmp(fd.cFileName, "..") )
                out.push_back(fd.cFileName);
        } while ( FindNextFileA(h, &fd) );
        FindClose(h);
    }
#else
    DIR *d = opendir(dir.c_str());
    if ( d )
    {
        while ( dirent *e = readdir(d) )
            if ( strcmp(e->d_name, ".") && strcmp(e->d_name, "..") )
                out.push_back(e->d_name);
        closedir(d);
    }
#endif
    return out;
}

static void MakeDir(const std::string &d)
{
#if defined(_WIN32)
    _mkdir(d.c_str());
#else
    mkdir(d.c_str(), 0755);
#endif
}

static void RemoveTree(const std::string &d)
{
    for (const std::string &n : ListDir(d))
    {
        const std::string p = d + "/" + n;
#if defined(_WIN32)
        SetFileAttributesA(p.c_str(), FILE_ATTRIBUTE_NORMAL);
#else
        chmod(p.c_str(), 0644);
#endif
        remove(p.c_str());
    }
#if defined(_WIN32)
    _rmdir(d.c_str());
#else
    rmdir(d.c_str());
#endif
}

static const char *kProfile =
    "new_user\n"
    "    playerstatus = 1_955_388_9468815_1409_36139_23_14\n"
    "    maxroboenergy = 160000\n"
    "end\n";

static bool IsFile(const std::string &p)
{
    bool e = false;
    ReadAll(p, &e);
    return e;
}

static void TestReplaceFile(const std::string &work)
{
    using namespace SaveSafety;
    const std::string dir = work + "/save_safety_test_dir";
    RemoveTree(dir);
    MakeDir(dir);
    const std::string user = dir + "/user.txt";

    // a new file, then replacing a good one
    Check(WriteSaveEx(user, kProfile).stage == WS_OK, "new file written");
    Check(ReadAll(user) == kProfile, "new file content");
    const std::string newer = std::string(kProfile) + "new_input\n    joystick = yes\nend\n";
    Check(WriteSaveEx(user, newer).stage == WS_OK, "existing file replaced");
    Check(ReadAll(user) == newer, "replaced content");
    Check(ListDir(dir).size() == 1, "no temp file left after a good save");

    // every failure leaves the old file exactly as it was and no temp file behind
    Check(WriteSaveEx(user, "").stage == WS_EMPTY, "empty save refused");
    Check(ReadAll(user) == newer, "empty save: old profile kept");
    SetTestFault(TF_TEMP_FAIL);
    WriteResult r = WriteSaveEx(user, kProfile);
    Check(r.stage == WS_TEMP_FAILED && r.err != 0, "temp file cannot be created: WS_TEMP_FAILED with an error code");
    Check(ReadAll(user) == newer && ListDir(dir).size() == 1, "temp failure: old profile kept (no other way to write)");
    SetTestFault(TF_SHORT_WRITE);
    r = WriteSaveEx(user, kProfile);
    Check(r.stage == WS_WRITE && r.err == ENOSPC, "short write (disk full): WS_WRITE, ENOSPC");
    Check(ReadAll(user) == newer && ListDir(dir).size() == 1, "short write: old profile intact, temp removed");
    SetTestFault(TF_SYNC);
    Check(WriteSaveEx(user, kProfile).stage == WS_SYNC, "flush/sync failure: WS_SYNC");
    Check(ReadAll(user) == newer && ListDir(dir).size() == 1, "sync failure: old profile intact, temp removed");
    SetTestFault(TF_RENAME);
    Check(WriteSaveEx(user, kProfile).stage == WS_RENAME, "rename failure (file in use): WS_RENAME");
    Check(ReadAll(user) == newer && ListDir(dir).size() == 1, "rename failure: old profile intact, temp removed");
    SetTestFault(TF_NONE);
    Check(WriteSaveEx(dir + "/missing/user.txt", kProfile).stage == WS_TEMP_FAILED, "missing folder: WS_TEMP_FAILED");

    // the caller's check of the synced temp file runs before the old file is replaced
    std::string seen;
    r = WriteSaveEx(user, kProfile, false, [&](const std::string &tmp) { seen = ReadAll(tmp); return false; });
    Check(r.stage == WS_VERIFY, "check of the temp file fails: WS_VERIFY");
    Check(seen == kProfile, "the check saw the synced temp file's bytes");
    Check(ReadAll(user) == newer && ListDir(dir).size() == 1, "check failure: old file intact, temp removed");
    r = WriteSaveEx(user, kProfile, false, [&](const std::string &tmp) { return ReadAll(tmp) == kProfile; });
    Check(r.stage == WS_OK && ReadAll(user) == kProfile, "check passes: the new file is in place");
    Check(WriteSaveEx(user, newer).stage == WS_OK, "back to the newer content");

#if defined(_WIN32)
    // a read-only profile file is left alone
    SetFileAttributesA(user.c_str(), FILE_ATTRIBUTE_READONLY);
    Check(WriteSaveEx(user, kProfile).stage == WS_TARGET_READONLY, "read-only file: refused");
    Check(ReadAll(user) == newer && ListDir(dir).size() == 1, "read-only file: old profile kept, no temp");
    SetFileAttributesA(user.c_str(), FILE_ATTRIBUTE_NORMAL);
    // the Read-only attribute on the folder itself does not stop new files
    SetFileAttributesA(dir.c_str(), FILE_ATTRIBUTE_READONLY | FILE_ATTRIBUTE_DIRECTORY);
    Check(WriteSaveEx(user, kProfile).stage == WS_OK && ReadAll(user) == kProfile, "read-only folder attribute: saved");
    SetFileAttributesA(dir.c_str(), FILE_ATTRIBUTE_DIRECTORY);
    // a file another program holds open without delete sharing: the rename fails, file kept
    HANDLE h = CreateFileA(user.c_str(), GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    r = WriteSaveEx(user, newer);
    Check(r.stage == WS_RENAME && r.err != 0, "file held open by another program: WS_RENAME with GetLastError");
    if ( h != INVALID_HANDLE_VALUE )
        CloseHandle(h);
    Check(ReadAll(user) == kProfile && ListDir(dir).size() == 1, "held open: old profile kept, no temp");
#else
    if ( geteuid() != 0 )
    {
        chmod(user.c_str(), 0444);
        Check(WriteSaveEx(user, kProfile).stage == WS_TARGET_READONLY, "read-only file: refused");
        Check(ReadAll(user) == newer, "read-only file: old profile kept");
        chmod(user.c_str(), 0644);
        // a read-only folder whose files are writable: no in-place way, the save fails
        chmod(dir.c_str(), 0555);
        r = WriteSaveEx(user, kProfile);
        Check(r.stage == WS_TEMP_FAILED && r.err == EACCES, "read-only folder: refused (WS_TEMP_FAILED, EACCES)");
        Check(ReadAll(user) == newer && ListDir(dir).size() == 1, "read-only folder: file untouched, no temp");
        Check(!IsFile(dir + "/1.rst"), "read-only folder: no new file");
        chmod(dir.c_str(), 0755);
    }
    else
        printf("note: running as root, permission checks skipped\n");
    chmod(user.c_str(), 0640);
    WriteSaveEx(user, kProfile);
    struct stat st;
    Check(stat(user.c_str(), &st) == 0 && (st.st_mode & 0777) == 0640, "file permissions kept");
    chmod(user.c_str(), 0644);
#endif

    // a large save (a big level's .sgm is a few hundred KB)
    std::string big;
    for (int i = 0; i < 20000; i++)
        big += "    vhcl = 12_345_678_901_234\n";
    Check(WriteSave(dir + "/0.sgm", big), "large save written");
    Check(ReadAll(dir + "/0.sgm") == big, "large save content");

    // leftover temp files are not save files (Save As skips them)
    Check(IsSaveFileName("0.sgm") && IsSaveFileName("12.RST") && IsSaveFileName("3.fin") && IsSaveFileName("tod.def"), "save names");
    Check(!IsSaveFileName("0.sgm.tmpAb12Cd") && !IsSaveFileName("user.txt") && !IsSaveFileName(".sgm"), "temp leftovers are not save files");

    RemoveTree(dir);
}

static void TestSplitLines()
{
    using SaveSafety::SplitLines;
    Check(SplitLines("").empty(), "split: empty");
    std::list<std::string> l = SplitLines("a\nb\n");
    Check(l.size() == 2 && l.front() == "a\n" && l.back() == "b\n", "split: lines keep their newline");
    l = SplitLines("a\r\nb");
    Check(l.size() == 2 && l.front() == "a\r\n" && l.back() == "b", "split: CRLF kept, last line without newline");
    l = SplitLines("\n\n");
    Check(l.size() == 2, "split: blank lines kept");
    std::string joined;
    for (const std::string &s : SplitLines(kProfile))
        joined += s;
    Check(joined == kProfile, "split: joins back to the same text");
}

static void TestTextMode()
{
    using SaveSafety::TextModeBytes;
    Check(TextModeBytes("a\nb\n", false) == "a\nb\n", "text mode: unchanged on Mac/Linux");
    Check(TextModeBytes("a\nb\n", true) == "a\r\nb\r\n", "text mode: CRLF on Windows (as fopen \"w\" wrote)");
    Check(TextModeBytes("no newline", true) == "no newline", "text mode: no newline");
}

static void TestNotice()
{
    SaveSafety::ResetNotice();
    Check(!SaveSafety::NoticeActive(5000), "notice: off before any failure");
    SaveSafety::NoteFailure("user.txt", 1000);
    Check(SaveSafety::FailureCount() == 1, "notice: failure counted");
    Check(SaveSafety::NoticeActive(1000), "notice: on right after a failure");
    Check(SaveSafety::NoticeActive(1000 + SaveSafety::kNoticeMs - 1), "notice: still on just before it ends");
    Check(!SaveSafety::NoticeActive(1000 + SaveSafety::kNoticeMs), "notice: off after kNoticeMs");
    SaveSafety::NoteFailure("0.sgm", 0xFFFFF000u);
    Check(SaveSafety::NoticeActive(0x00000100u), "notice: survives the ms counter wrapping");
    SaveSafety::NoteFailure("x", 0);
    Check(SaveSafety::NoticeActive(5), "notice: a failure at tick 0 still shows");
    using namespace SaveSafety;
    Check(ReasonFor(WS_WRITE, ENOSPC) == REASON_DISK_FULL && ReasonFor(WS_SYNC, EIO) == REASON_DISK_FULL, "notice: write/sync failure = disk full");
    Check(ReasonFor(WS_RENAME, 0) == REASON_IN_USE, "notice: rename failure = file in use");
    Check(ReasonFor(WS_TEMP_FAILED, EACCES) == REASON_NOT_WRITABLE && ReasonFor(WS_TARGET_READONLY, 0) == REASON_NOT_WRITABLE, "notice: permission = not writable");
    Check(ReasonFor(WS_WRITE, EACCES) == REASON_NOT_WRITABLE, "notice: a write refused for permission = not writable");
    ArmQuitRetry(5000);
    Check(QuitRetryPending(5000 + kNoticeMs - 1) && !QuitRetryPending(5000 + kNoticeMs), "quit: a second Quit within the notice leaves");
    SaveSafety::ResetNotice();
}

static void TestReplay()
{
    using namespace SaveSafety;
    Check(ReplayModeFrom(NULL) == REPLAY_ASK, "replay: default is ask");
    Check(ReplayModeFrom("") == REPLAY_ASK, "replay: empty is ask");
    Check(ReplayModeFrom("fresh") == REPLAY_FRESH, "replay: 'fresh'");
    Check(ReplayModeFrom("1998") == REPLAY_1998, "replay: '1998' = old behaviour");
    Check(TestRunReplayMode(NULL, NULL, NULL) == REPLAY_ASK, "replay: a player is asked");
    Check(TestRunReplayMode("", "", "") == REPLAY_ASK, "replay: empty settings: asked");
    Check(TestRunReplayMode(NULL, "2", NULL) == REPLAY_1998, "replay: autostart run without an answer: 1998");
    Check(TestRunReplayMode(NULL, "2,20", "200,replay") == REPLAY_ASK, "replay: autostart run that answers: asked");
    Check(TestRunReplayMode("fresh", "2", NULL) == REPLAY_FRESH, "replay: UA_REPLAY_WON wins over autostart");
    Check(TestRunReplayMode("1998", NULL, NULL) == REPLAY_1998, "replay: UA_REPLAY_WON=1998");
    for (int m = 0; m < 3; m++)
        for (int c = 0; c < 2; c++)
            for (int f = 0; f < 2; f++)
            {
                const bool load = m != REPLAY_FRESH && c && f;
                char what[112];
                snprintf(what, sizeof(what), "replay: mode %d completed %d fin %d -> %s", m, c, f, load ? "finished map (1998)" : "built fresh");
                Check(LoadWonState(c != 0, f != 0, (ReplayMode)m) == load, what);
                snprintf(what, sizeof(what), "replay: mode %d completed %d fin %d -> question %s", m, c, f, (load && m == REPLAY_ASK) ? "asked" : "not asked");
                Check(OfferReplayChoice(load, (ReplayMode)m) == (load && m == REPLAY_ASK), what);
            }
    Check(IsPracticeReplay(true, true) && !IsPracticeReplay(false, true) && !IsPracticeReplay(true, false),
          "practice = a won mission built fresh by choice (not a first play, not the finished map)");
}

// Campaign progress (tech upgrades, beam energy, score / play time) across one mission
// under the end-of-mission rules (main.cpp, DeleteLevel, yw_calcPlayerScore, .fin write).
struct Progress
{
    int tech = 0, beam = 0, score = 0;
    bool operator==(const Progress &o) const { return tech == o.tech && beam == o.beam && score == o.score; }
};
struct Campaign
{
    Progress memory, disk;   // the game's state and the profile on disk
    int finWrites = 0;
};
static void PlayMission(Campaign &c, bool practice, bool won, int techGain, int beamGain, int scoreGain)
{
    using namespace SaveSafety;
    const Progress before = c.memory;          // the pre-mission snapshot
    c.memory.tech += techGain;                 // collected during the mission
    c.memory.beam += beamGain;                 // host station destroyed
    const MissionEnd e = EndRules(practice, won, !won, false);
    if ( e.writeWonState )
        c.finWrites++;
    if ( e.saveProfile )
        c.disk = c.memory;                     // the win's profile save (DeleteLevel)
    if ( e.restorePreMission )
        c.memory = before;                     // main.cpp: the snapshot back
    if ( e.countScore && won )
        c.memory.score += scoreGain;           // debriefing (yw_calcPlayerScore)
}

static void TestPracticeReplay()
{
    using namespace SaveSafety;
    Campaign c;
    c.memory = c.disk = Progress();
    c.memory.tech = c.disk.tech = 5; c.memory.beam = c.disk.beam = 1100; c.memory.score = c.disk.score = 300;

    // first, real win: everything counts (1998)
    PlayMission(c, false, true, 2, 100, 50);
    Check(c.memory.tech == 7 && c.memory.beam == 1200 && c.memory.score == 350, "real win: tech, beam energy, score added");
    Check(c.disk.tech == 7 && c.disk.beam == 1200 && c.finWrites == 1, "real win: profile and won state written");
    c.disk.score = c.memory.score;             // the next profile save carries the score
    const Progress afterWin = c.memory, diskAfterWin = c.disk;

    // practice replay won: the same rewards earned again, none kept
    PlayMission(c, true, true, 2, 100, 50);
    Check(c.memory == afterWin, "practice replay won: campaign progress back to before it");
    Check(c.disk == diskAfterWin, "practice replay won: profile on disk untouched");
    Check(c.finWrites == 1, "practice replay won: won end state of the real win kept");

    // practice replay lost / left: nothing kept either
    PlayMission(c, true, false, 1, 100, 50);
    Check(c.memory == afterWin && c.disk == diskAfterWin, "practice replay lost: campaign progress back to before it");

    // a practice replay also never removes progress
    PlayMission(c, true, true, -3, 0, 0);
    Check(c.memory == afterWin, "practice replay: progress never goes down either");

    // the 1998 rules for normal missions are unchanged
    MissionEnd e = EndRules(false, false, true, false);
    Check(e.restorePreMission && !e.saveProfile && e.countScore, "normal mission lost: back to before it (1998)");
    e = EndRules(false, true, false, true);
    Check(e.restorePreMission && e.saveProfile, "network game: restore flag honoured (1998)");
    e = EndRules(true, true, false, false);
    Check(e.restorePreMission && !e.saveProfile && !e.writeWonState && !e.countScore, "practice win: restore, no profile write, no .fin, no score");
}

// The older-save marker (sgisold.txt) goes only once the new mission save is on disk
// (SaveGame); a failed save keeps it, and the marker's own creation failure is shown.
static void TestOldSaveMarker(const std::string &work)
{
    using namespace SaveSafety;
    const std::string dir = work + "/save_safety_marker";
    RemoveTree(dir);
    MakeDir(dir);
    const std::string sgm = dir + "/0.sgm", marker = dir + "/sgisold.txt";
    WriteSave(sgm, "old mission save\n");
    WriteSave(marker, "x");
    // the engine's order: commit, then remove the marker
    SetTestFault(TF_RENAME);
    const bool committed = WriteSave(sgm, "new mission save\n");
    if ( committed )
        remove(marker.c_str());
    Check(!committed && IsFile(marker) && ReadAll(sgm) == "old mission save\n", "failed mission save: marker kept, old save kept");
    SetTestFault(TF_NONE);
    if ( WriteSave(sgm, "new mission save\n") )
        remove(marker.c_str());
    Check(!IsFile(marker) && ReadAll(sgm) == "new mission save\n", "committed mission save: marker removed");
    RemoveTree(dir);
}

// A saved game's building map (SaveBuildingMapParser): a building number must exist only where the loader places
// it, on a cell with an owner. Levels 44 and 54 have 255 on their unowned border in the 1998 data, and every save
// of them carries it: with the old rule (any number of 128 or more refused) none of their saves could be loaded.
static void TestBuildingCells()
{
    using namespace SaveSafety;
    const int kCount = 128;   // the game's building table
    Check(BuildingCellOk(255, 0, true, kCount), "building map: 255 on an unowned border cell is accepted");
    Check(!BuildingCellOk(255, 0, false, kCount) && !BuildingCellOk(128, 0, false, kCount),
          "building map: no such building on an unowned cell inside the map is refused (it could be captured and saved)");
    Check(!BuildingCellOk(255, 2, true, kCount), "building map: no such building on an owned border cell is refused");
    Check(BuildingCellOk(0, 0, false, kCount) && BuildingCellOk(0, 5, false, kCount) && BuildingCellOk(0, 0, true, kCount),
          "building map: no building is accepted");
    Check(BuildingCellOk(127, 3, false, kCount) && BuildingCellOk(1, 7, false, kCount) && BuildingCellOk(5, 0, false, kCount),
          "building map: an existing building is accepted");
    Check(!BuildingCellOk(128, 3, false, kCount) && !BuildingCellOk(255, 1, false, kCount), "building map: no such building on an owned cell is refused");
    Check(!BuildingCellOk(-1, 0, true, kCount) && !BuildingCellOk(-1, 2, false, kCount), "building map: a negative number is refused");

    // level 54 as the 1998 data has it (48 x 3: 255 on the border, the corridor in the middle row) with the owner map
    // of a saved game of it: every cell is accepted
    const char *blg[3] = {
        "ff ff ff ff ff ff ff ff ff ff ff ff ff ff ff ff ff ff ff ff ff ff ff ff ff ff ff ff ff ff ff ff ff ff ff ff ff ff ff ff ff ff ff ff ff ff ff ff",
        "ff 00 00 00 00 01 00 00 00 41 00 00 00 00 01 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 01 00 00 00 00 00 00 00 00 00 00 00 00 01 19 ff",
        "ff ff ff ff ff ff ff ff ff ff ff ff ff ff ff ff ff ff ff ff ff ff ff ff ff ff ff ff ff ff ff ff ff ff ff ff ff ff ff ff ff ff ff ff ff ff ff ff" };
    const char *own[3] = {
        "00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00",
        "00 01 01 01 07 07 02 02 02 02 02 02 02 02 02 02 02 02 02 02 02 02 02 02 02 02 02 02 02 02 02 02 02 02 02 02 02 02 02 02 02 02 02 02 02 02 02 00",
        "00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00" };
    int cells = 0, ok = 0, border255 = 0;
    for (int y = 0; y < 3; y++)
        for (int x = 0; x < 48; x++)
        {
            const int b = (int)strtol(blg[y] + x * 3, NULL, 16), o = (int)strtol(own[y] + x * 3, NULL, 16);
            cells++;
            ok += BuildingCellOk(b, o, x == 0 || y == 0 || x == 47 || y == 2, kCount);
            border255 += b == 255;
        }
    Check(cells == 144 && border255 == 98 && ok == cells, "building map: every cell of a level 54 save is accepted");
}

// deleting one co-op save: only the plain file of exactly that name; folders, links and other names never
// what depends on a deleted save happens only after it was deleted, and not at all when the delete fails
static void TestRemoveThen()
{
    using namespace SaveSafety;
    std::vector<std::string> seq;
    bool chosen = true;
    const bool failed = RemoveThen([&]() { seq.push_back("remove"); return false; },
                                   [&]() { seq.push_back("after"); chosen = false; });
    Check(!failed, "a failed delete reports failure");
    Check(seq.size() == 1 && seq[0] == "remove", "a failed delete: nothing after it runs");
    Check(chosen, "a failed delete: the save stays chosen");
    seq.clear();
    const bool ok = RemoveThen([&]() { seq.push_back("remove"); return true; },
                               [&]() { seq.push_back("after"); chosen = false; });
    Check(ok, "a good delete reports success");
    Check(seq.size() == 2 && seq[0] == "remove" && seq[1] == "after", "a good delete: un-chosen after the file is gone");
    Check(!chosen, "a good delete: the save is no longer chosen");
    Check(RemoveThen([]() { return true; }, nullptr), "nothing to do after a delete is fine");
}

// a held delete key: the first press and its auto-repeats only ask; a second separate press deletes
static void TestDeleteKey()
{
    using namespace SaveSafety;
    int asked = 0;
    auto feed = [&](bool del, bool rep, bool other) {
        const DeleteKeyStep st = DeleteKey(asked, 7, del, rep, other);
        if ( st == DK_ASK )
            asked = 7;
        else if ( st == DK_DELETE || st == DK_GIVE_UP )
            asked = 0;
        return st;
    };
    Check(feed(true, false, false) == DK_ASK, "held key: the first press asks");
    bool deleted = false, gaveUp = false;
    for ( int i = 0; i < 40; i++ )
    {
        const DeleteKeyStep st = feed(true, true, false);
        deleted |= st == DK_DELETE;
        gaveUp |= st == DK_GIVE_UP;
    }
    Check(!deleted, "held key: its repeats never delete");
    Check(!gaveUp && asked == 7, "held key: its repeats do not give up the question");
    Check(feed(false, false, false) == DK_NONE && asked == 7, "no key: the question stays");
    Check(feed(true, false, false) == DK_DELETE, "a second separate press deletes");
    Check(asked == 0, "after the delete nothing is asked");
    Check(feed(true, true, false) == DK_NONE, "a repeat with nothing asked does nothing");
    Check(feed(true, false, false) == DK_ASK && feed(false, false, true) == DK_GIVE_UP && asked == 0,
          "another key gives up the question");
    Check(DeleteKey(7, 9, true, false, false) == DK_ASK, "a press on another save asks about that one");
    Check(DeleteKey(7, 0, true, false, false) == DK_GIVE_UP, "the delete key on a row that cannot be deleted gives up");
    Check(DeleteKey(0, 0, true, false, true) == DK_NONE, "nothing asked, nothing to delete: nothing happens");
}

static void TestRemovable(const std::string &work)
{
    using namespace SaveSafety;
    const std::string dir = work + "/ss_remove_test";
#if defined(_WIN32)
    _mkdir(dir.c_str());
    _mkdir((dir + "/coop_7.sgm").c_str());
#else
    mkdir(dir.c_str(), 0700);
    mkdir((dir + "/coop_7.sgm").c_str(), 0700);
#endif
    const char *files[] = {"coop_5.sgm", "coop_50.sgm", "0.sgm", "coop_5.sgm.tmp1234", "user.txt", "Coop_6.SGM"};
    for ( const char *f : files )
    {
        FILE *h = fopen((dir + "/" + f).c_str(), "wb");
        if ( h )
        {
            fputs("x", h);
            fclose(h);
        }
    }
    Check(CheckRemovable(dir + "/coop_5.sgm", "coop_5.sgm") == RC_OK, "remove check: the save of that name: ok");
    Check(CheckRemovable(dir + "/Coop_6.SGM", "coop_6.sgm") == RC_OK, "remove check: letter case aside");
    Check(CheckRemovable(dir + "/coop_50.sgm", "coop_5.sgm") == RC_OTHER_NAME, "remove check: another save's name: never");
    Check(CheckRemovable(dir + "/coop_5.sgm.tmp1234", "coop_5.sgm") == RC_OTHER_NAME, "remove check: a temp file beside it: never");
    Check(CheckRemovable(dir + "/0.sgm", "coop_5.sgm") == RC_OTHER_NAME, "remove check: the single-player save: never");
    Check(CheckRemovable(dir, "coop_5.sgm") == RC_OTHER_NAME, "remove check: the folder itself: never");
    Check(CheckRemovable(dir + "/coop_5.sgm", "") == RC_OTHER_NAME, "remove check: no name: never");
    Check(CheckRemovable(dir + "/coop_7.sgm", "coop_7.sgm") == RC_NOT_FILE, "remove check: a folder of that name: never");
    Check(CheckRemovable(dir + "/coop_9.sgm", "coop_9.sgm") == RC_MISSING, "remove check: nothing there");
#if !defined(_WIN32)
    // a link of that name (to a file elsewhere): never, so nothing outside the folder can be reached through it
    Check(symlink((dir + "/user.txt").c_str(), (dir + "/coop_8.sgm").c_str()) == 0, "remove check: a link made");
    Check(CheckRemovable(dir + "/coop_8.sgm", "coop_8.sgm") == RC_NOT_FILE, "remove check: a link of that name: never");
    remove((dir + "/coop_8.sgm").c_str());
#endif
    for ( const char *f : files )
        remove((dir + "/" + f).c_str());
#if defined(_WIN32)
    _rmdir((dir + "/coop_7.sgm").c_str());
    _rmdir(dir.c_str());
#else
    rmdir((dir + "/coop_7.sgm").c_str());
    rmdir(dir.c_str());
#endif
}

int main(int argc, char **argv)
{
    const std::string work = argc > 1 ? argv[1] : ".";
    TestReplaceFile(work);
    TestSplitLines();
    TestTextMode();
    TestNotice();
    TestReplay();
    TestPracticeReplay();
    TestBuildingCells();
    TestOldSaveMarker(work);
    TestRemovable(work);
    TestDeleteKey();
    TestRemoveThen();
    printf("save_safety: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
