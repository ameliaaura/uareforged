#include "save_safety.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <ctype.h>
#if defined(_WIN32) && !defined(__WINE__)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <io.h>
#include <fcntl.h>
#include <sys/stat.h>
#define SS_WIN 1
#else
#include <unistd.h>
#include <fcntl.h>
#include <sys/stat.h>
#define SS_WIN 0
#endif

namespace SaveSafety
{

const char *StageName(WriteStage s)
{
    switch ( s )
    {
    case WS_OK: return "ok";
    case WS_EMPTY: return "refused: empty save";
    case WS_TARGET_READONLY: return "the file is read-only";
    case WS_TEMP_FAILED: return "could not create a new file in the folder (not writable?)";
    case WS_WRITE: return "writing failed (disk full?)";
    case WS_SYNC: return "flushing to disk failed (disk full?)";
    case WS_RENAME: return "putting the new file in place failed (file in use?)";
    case WS_VERIFY: return "the new file did not read back as written";
    }
    return "?";
}

static int s_fault = TF_NONE;
void SetTestFault(int faults) { s_fault = faults; }
static bool Fault(TestFault f)
{
    if ( !(s_fault & f) )
        return false;
    s_fault &= ~f;
    return true;
}

static bool Exists(const std::string &p)
{
    struct stat st;
    return stat(p.c_str(), &st) == 0;
}

// Replace the file in one step: temp file next to it, checked write + flush + sync,
// rename over it. Any failure removes the temp file and leaves the old file as it was.
WriteResult WriteSaveEx(const std::string &path, const std::string &data)
{
    return WriteSaveEx(path, data, false);
}

WriteResult WriteSaveEx(const std::string &path, const std::string &data, bool privateFile)
{
    return WriteSaveEx(path, data, privateFile, nullptr);
}

#if !SS_WIN
// the process's file creation mask, read once while the program starts (one thread): umask() cannot be read without
// setting it, and a save written off the main thread must not change it while other threads create files
static const mode_t s_startUmask = []() { const mode_t u = umask(0); umask(u); return u; }();
#endif

WriteResult WriteSaveEx(const std::string &path, const std::string &data, bool privateFile,
                        const std::function<bool(const std::string &tmpPath)> &verify)
{
    WriteResult r;
    if ( path.empty() || data.empty() )
    {
        r.stage = WS_EMPTY;
        return r;
    }
    const bool exists = Exists(path);

#if SS_WIN
    (void)privateFile; // Windows: the folder's inherited ACL
    const DWORD attr = GetFileAttributesA(path.c_str());
    if ( exists && attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_READONLY) )
    {
        r.stage = WS_TARGET_READONLY;
        return r;
    }
    const std::string tmp = path + ".tmp" + std::to_string(GetCurrentProcessId()) + "_" + std::to_string(GetTickCount());
    int fd = Fault(TF_TEMP_FAIL) ? (errno = EACCES, -1)
                                 : _open(tmp.c_str(), _O_CREAT | _O_EXCL | _O_WRONLY | _O_BINARY, _S_IREAD | _S_IWRITE);
    if ( fd < 0 )
    {
        r.stage = WS_TEMP_FAILED;
        r.err = errno;
        return r;
    }
    FILE *f = _fdopen(fd, "wb");
    if ( !f )
    {
        r.stage = WS_TEMP_FAILED;
        r.err = errno;
        _close(fd);
        remove(tmp.c_str());
        return r;
    }
#else
    struct stat tst;
    const bool haveMode = stat(path.c_str(), &tst) == 0;
    if ( exists && access(path.c_str(), W_OK) != 0 )
    {
        r.stage = WS_TARGET_READONLY;
        r.err = errno;
        return r;
    }
    std::string tmp = path + ".tmpXXXXXX";
    int fd = Fault(TF_TEMP_FAIL) ? (errno = EACCES, -1) : mkstemp(&tmp[0]);
    if ( fd < 0 )
    {
        r.stage = WS_TEMP_FAILED;
        r.err = errno;
        return r;
    }
    // the old file's permissions, else the usual ones for a new file
    mode_t m;
    if ( privateFile )
        m = 0600; // owner only, whatever the old file or the umask allowed
    else if ( haveMode )
        m = tst.st_mode & 07777;
    else
        m = 0666 & ~s_startUmask;
    fchmod(fd, m);
    FILE *f = fdopen(fd, "wb");
    if ( !f )
    {
        r.stage = WS_TEMP_FAILED;
        r.err = errno;
        close(fd);
        remove(tmp.c_str());
        return r;
    }
#endif

    // checked write
    const bool shortWrite = Fault(TF_SHORT_WRITE);
    const size_t want = shortWrite ? data.size() / 2 : data.size();
    errno = 0;
    if ( fwrite(data.data(), 1, want, f) != want || shortWrite )
    {
        r.stage = WS_WRITE;
        r.err = shortWrite ? ENOSPC : (errno ? errno : EIO);
        fclose(f);
        remove(tmp.c_str());
        return r;
    }
    // flush + sync + close
    errno = 0;
    bool ok = fflush(f) == 0;
#if SS_WIN
    ok = (_commit(_fileno(f)) == 0) && ok;
#else
    ok = (fsync(fileno(f)) == 0) && ok;
#endif
    const int syncErr = errno;
    ok = (fclose(f) == 0) && ok;
    if ( Fault(TF_SYNC) )
        ok = false;
    if ( !ok )
    {
        r.stage = WS_SYNC;
        r.err = syncErr ? syncErr : (errno ? errno : EIO);
        remove(tmp.c_str());
        return r;
    }
    // the caller's check of the synced file, before anything is replaced
    if ( verify && !verify(tmp) )
    {
        r.stage = WS_VERIFY;
        r.err = EIO;
        remove(tmp.c_str());
        return r;
    }
    // rename over the old file
    bool moved;
    if ( Fault(TF_RENAME) )
    {
        moved = false;
        r.err = EBUSY;
    }
    else
    {
#if SS_WIN
        moved = MoveFileExA(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
        if ( !moved )
            r.err = (int)GetLastError();
#else
        moved = rename(tmp.c_str(), path.c_str()) == 0;
        if ( !moved )
            r.err = errno;
#endif
    }
    if ( !moved )
    {
        r.stage = WS_RENAME;
        remove(tmp.c_str());
        return r;
    }
#if !SS_WIN
    // make the rename itself durable: sync the folder
    const size_t sl = path.find_last_of('/');
    const std::string dir = sl == std::string::npos ? std::string(".") : (sl == 0 ? std::string("/") : path.substr(0, sl));
    int dfd = open(dir.c_str(), O_RDONLY);
    if ( dfd >= 0 )
    {
        fsync(dfd);
        close(dfd);
    }
#endif
    r.stage = WS_OK;
    r.err = 0;
    return r;
}

bool IsSaveFileName(const std::string &name)
{
    if ( name.size() < 5 )
        return false;
    std::string ext = name.substr(name.size() - 4);
    for (char &c : ext)
        c = (char)tolower((unsigned char)c);
    return ext == ".sgm" || ext == ".rst" || ext == ".fin" || ext == ".def";
}

RemoveCheck CheckRemovable(const std::string &diskPath, const std::string &name)
{
    const size_t slash = diskPath.find_last_of(SS_WIN ? "/\\" : "/");
    const std::string own = slash == std::string::npos ? diskPath : diskPath.substr(slash + 1);
    if ( name.empty() || own.size() != name.size() )
        return RC_OTHER_NAME;
    for ( size_t i = 0; i < own.size(); i++ )
        if ( tolower((unsigned char)own[i]) != tolower((unsigned char)name[i]) )
            return RC_OTHER_NAME;
#if SS_WIN
    const DWORD a = GetFileAttributesA(diskPath.c_str());
    if ( a == INVALID_FILE_ATTRIBUTES )
        return RC_MISSING;
    if ( a & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DEVICE) )
        return RC_NOT_FILE;
#else
    struct stat st;
    if ( lstat(diskPath.c_str(), &st) != 0 )
        return RC_MISSING;
    if ( !S_ISREG(st.st_mode) )
        return RC_NOT_FILE;
#endif
    return RC_OK;
}

const char *RemoveCheckName(RemoveCheck c)
{
    switch ( c )
    {
    case RC_OK: return "ok";
    case RC_MISSING: return "not there";
    case RC_NOT_FILE: return "not a plain file";
    case RC_OTHER_NAME: return "another name";
    }
    return "?";
}

bool RemoveThen(const std::function<bool()> &remove, const std::function<void()> &afterRemoved)
{
    if ( !remove() )
        return false;
    if ( afterRemoved )
        afterRemoved();
    return true;
}

DeleteKeyStep DeleteKey(int asked, int level, bool deleteKey, bool repeat, bool otherKey)
{
    if ( deleteKey && repeat )
        return DK_NONE;
    if ( deleteKey && level > 0 )
        return asked == level ? DK_DELETE : DK_ASK;
    if ( asked && (deleteKey || otherKey) )
        return DK_GIVE_UP;
    return DK_NONE;
}

std::string TextModeBytes(const std::string &text, bool windows)
{
    if ( !windows )
        return text;
    std::string out;
    out.reserve(text.size() + text.size() / 16);
    for (char c : text)
    {
        if ( c == '\n' )
            out += '\r';
        out += c;
    }
    return out;
}

std::list<std::string> SplitLines(const std::string &text)
{
    std::list<std::string> out;
    size_t at = 0;
    while ( at < text.size() )
    {
        size_t nl = text.find('\n', at);
        if ( nl == std::string::npos )
        {
            out.push_back(text.substr(at));
            break;
        }
        out.push_back(text.substr(at, nl - at + 1));
        at = nl + 1;
    }
    return out;
}

static uint32_t s_lastFailMs = 0;
static int s_failCount = 0;

void NoteFailure(const std::string &what, uint32_t nowMs)
{
    (void)what;
    s_failCount++;
    s_lastFailMs = nowMs ? nowMs : 1;
}

bool NoticeActive(uint32_t nowMs)
{
    return s_failCount > 0 && (uint32_t)(nowMs - s_lastFailMs) < kNoticeMs;
}

int FailureCount()
{
    return s_failCount;
}

static int s_lastStage = -1;
void SetLastFailStage(int stage) { s_lastStage = stage; }
int LastFailStage() { return s_lastStage; }
NoticeReason ReasonFor(int stage, int err)
{
    if ( stage == WS_WRITE || stage == WS_SYNC )
        return (err == EACCES || err == EPERM) ? REASON_NOT_WRITABLE : REASON_DISK_FULL;
    if ( stage == WS_RENAME )
        return REASON_IN_USE;
    return REASON_NOT_WRITABLE;
}

static uint32_t s_quitArmedMs = 0;
void ArmQuitRetry(uint32_t nowMs) { s_quitArmedMs = nowMs ? nowMs : 1; }
bool QuitRetryPending(uint32_t nowMs) { return s_quitArmedMs && (uint32_t)(nowMs - s_quitArmedMs) < kNoticeMs; }

void ResetNotice()
{
    s_quitArmedMs = 0;
    s_failCount = 0;
    s_lastFailMs = 0;
}

ReplayMode ReplayModeFrom(const char *env)
{
    if ( env && strcmp(env, "1998") == 0 )
        return REPLAY_1998;
    if ( env && strcmp(env, "fresh") == 0 )
        return REPLAY_FRESH;
    return REPLAY_ASK;
}

ReplayMode TestRunReplayMode(const char *replayWon, const char *autostartLevel, const char *wonChoice)
{
    // An unattended autostart test run (dev aid UA_AUTOSTART_LEVEL) has nobody to answer the question, and its
    // forced end never comes while the question is open: it plays a won mission as 1998 did, unless the run
    // answers the question itself (UA_WON_CHOICE) or names a mode (UA_REPLAY_WON).
    if ( replayWon && replayWon[0] )
        return ReplayModeFrom(replayWon);
    if ( autostartLevel && autostartLevel[0] && !(wonChoice && wonChoice[0]) )
        return REPLAY_1998;
    return REPLAY_ASK;
}

ReplayMode CurrentReplayMode()
{
    static const ReplayMode m = TestRunReplayMode(getenv("UA_REPLAY_WON"), getenv("UA_AUTOSTART_LEVEL"), getenv("UA_WON_CHOICE"));
    return m;
}

bool LoadWonState(bool levelCompleted, bool finExists, ReplayMode mode)
{
    return mode != REPLAY_FRESH && levelCompleted && finExists;
}

bool OfferReplayChoice(bool wonStateLoaded, ReplayMode mode)
{
    return wonStateLoaded && mode == REPLAY_ASK;
}

bool BuildingCellOk(int building, int owner, bool onBorder, int buildingCount)
{
    if ( building < 0 )
        return false;
    if ( building < buildingCount )
        return true;
    return onBorder && owner == 0;
}

bool IsPracticeReplay(bool levelCompleted, bool builtFreshByChoice)
{
    return levelCompleted && builtFreshByChoice;
}

MissionEnd EndRules(bool practice, bool won, bool aborted, bool restoreFlag)
{
    MissionEnd e;
    // 1998: an aborted / lost mission (or a network game) goes back to the pre-mission state
    e.restorePreMission = practice || aborted || restoreFlag;
    e.saveProfile = won && !practice;
    e.writeWonState = won && !practice;
    e.countScore = !practice;
    return e;
}

}
