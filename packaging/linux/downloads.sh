# UA Reforged (Linux) - downloads the app can make for the player (sourced by the launcher, bash). A port of
# packaging/macos/downloads.sh; the flow, wording, checks and test switches are the same:
#   * "Get the game": the community OpenUA Standalone Package, fetched straight from the Metropolis Dawn
#     community's own server on the player's computer (UA Reforged never hosts, mirrors or ships those files);
#   * the Reforge pack (the new look), checked against SHA-256 sums shipped in the app.
# Linux differences: the dialogs are ua-dialog (SDL, works with mouse, keyboard and game controller on any desktop);
# the folder picker is zenity or kdialog when the desktop has one; zip files are unpacked with bsdtar, unzip or
# python3 (whichever exists); downloads use the system's curl, else the copy in the package. No "Install on my
# Quest" here (use the Mac or Windows app, or SideQuest).
#
# Where from: usr/share/ua-reforged/downloads.txt (built-in values). At start-up the app reads a small
# links.json from the UA Reforged site (links_url) so a broken link can be fixed without a new app. That file is
# only parsed (links.py: strict types, https only, an allowlist of hosts); it can never run anything. If it is
# missing or invalid the built-in values are used.
#
# Failsafe: every link is checked first (a 1 KB ranged GET: must answer 2xx, must not be a web page, must start
# like a zip, must have a sane size). Downloads carry on where they stopped (dl_fetch): a dropped connection, a stall
# or a cut-short transfer is retried automatically, a Cancel, a failed try or a restart of the app keeps the partial
# download for the next try, and a file is only used once its size (and SHA-256 where known) match. When the
# connection keeps failing the player gets "Try again" (it carries on); a broken link or a wrong file shows a plain
# notice that names the real cause, with "Get help" (the site's help) or another way on; the app is never left half set up.
#
# First launch is one step ("Download and play", setup_first): one dialog for the game + the Reforge pack (or "I already
# have the game", a checkbox to skip the pack), then one progress window for both downloads.
# Every later start shows a small launcher (play_menu): a Play button per campaign, and Get the Reforge
# pack while none is installed. Dialogs never show file paths (a player's path holds their account name); the log does.
#
# Testing only: UA_LINKS_URL, UA_GAME_URL, UA_PACK_URL override addresses (UA_LINKS_ALLOW_LOCAL=1 also accepts
# http://127.0.0.1 in links.json); UA_SETUP_AUTO=everything|game-only|folder|folder-only|quit answers the
# first-launch dialog (UA_GAME_AUTO=get = "everything", with the pack unless UA_PACK_AUTO=no; UA_TEST_FOLDER=<dir>
# answers the folder picker); UA_PACK_AUTO=yes|no answers the pack offer; UA_NOTICE_AUTO=help|folder|later answers
# the notices (and opens no browser); UA_PLAY_AUTO=play|pack|quit answers the launcher once (UA_CAMPAIGN skips
# it); UA_PACK_NOUI=1 shows no progress window; UA_STATS_AUTO=yes|no|dismiss answers the usage stats question.
# UA_SPACE_AUTO=again|nopack|help|quit answers the disk-space notice before the setup; UA_TEST_FREE_BYTES=<n> pretends
# that much free disk space; UA_NOTICE_AUTO=again presses Try again on a download notice that has it.
# UA_LINKS_FILE=<file> reads that file instead of links.json (no request); UA_UPDATE_AUTO=update|download|later|skip|
# whatsnew answers the new-version notice; UA_PACKPATCH_AUTO=update|later|skip the Reforge pack update question.
# UA_RETRY_AUTO=again answers "Try again" once (after that UA_NOTICE_AUTO
# answers it); UA_DL_WAITS="<s> ..." (waits between tries) and UA_DL_STALL_SECS=<s> (stall time) shorten the download
# retries. A build with test hooks (UA_TEST_HOOKS=ON) also accepts updates signed with
# the test key (update_key_test in downloads.txt); release builds never carry that line.

DL_CONF="$SHARE/downloads.txt"
PACK_DL="$SUPPORT/reforge-pack-download"
GAME_DL="$SUPPORT/game-download"
GAME_ORIG="$SUPPORT/game-original"
PACK_OFF="$SUPPORT/reforge-pack-offer-off"
DL_UA="UA-Reforged (Linux)"

SETUP_PROGRESS="$SUPPORT/setup-progress"
SETUP_ON=""        # set while "Download and play" runs: one progress window for every step
PACK_ASKED=""      # the pack was offered (or chosen) this launch: no second offer
FONT="$SHARE/engine/fonts/LiberationSans-Regular.ttf"
DL_PARTS="$SUPPORT/partial-downloads"   # downloads in progress (<name>.part + <name>.part.id), kept between tries

# curl: the system's (it knows the system's certificates), else the self-contained copy in the package with the
# distribution's certificate bundle (Debian/Ubuntu/Arch/SteamOS, Fedora, openSUSE paths)
if command -v curl >/dev/null 2>&1; then CURL="$(command -v curl)"
else
    CURL="$HERE/usr/bin/curl"
    for c in /etc/ssl/certs/ca-certificates.crt /etc/pki/tls/certs/ca-bundle.crt /etc/ssl/ca-bundle.pem /etc/ssl/cert.pem; do
        [ -f "$c" ] && { export CURL_CA_BUNDLE="$c"; break; }
    done
fi
export UA_CURL="$CURL"   # the game sends its usage stats (only when the player said yes) with the same curl
fsize() { stat -c %s "$1" 2>/dev/null || echo 0; }
sha256() { sha256sum "$1" | cut -d' ' -f1; }
# unzip_to <zip> <dir>: whichever unpacker the system has
unzip_to() {
    if command -v bsdtar >/dev/null 2>&1; then bsdtar -xf "$1" -C "$2"
    elif command -v unzip >/dev/null 2>&1; then unzip -q -o "$1" -d "$2"
    elif command -v python3 >/dev/null 2>&1; then python3 -I -m zipfile -e "$1" "$2"
    else echo "no unzip tool (bsdtar, unzip or python3)"; return 1; fi
}

conf() { awk -F'\t' -v k="$1" '$1 == k { sub(/^[^\t]*\t/, ""); print }' "$DL_CONF"; }
human() { awk -v b="$1" 'BEGIN { if (b >= 1e9) printf "%.1f GB", b / 1e9; else if (b >= 1e6) printf "%d MB", b / 1e6; else printf "%d KB", (b + 999) / 1000 }'; }

# ---------------------------------------------------------------- the words of the setup and the notices
# The same words on Mac, Windows and Linux (tests/launcher/launcher_text_test.sh compares the three). %NAME% marks
# are filled in with tsub. One line each, no shell characters inside.
T_FREE_LINE="Free. No CD needed: the app gets the game files for you."
T_SETUP_HEADING="Get Urban Assault and play"
T_SETUP_WHAT="It downloads the original 1998 game with its Metropolis Dawn add-on, and the new look."
T_SETUP_WHAT_GAME="It downloads the original 1998 game with its Metropolis Dawn add-on."
T_SETUP_SIZE="%SIZE% download: about %MIN% minutes in all at 30 Mbit/s, longer on slower connections. It needs %FREE% of free disk space."
T_SETUP_CREDIT="The game files come from the Metropolis Dawn fan community's server: they host them, UA Reforged does not. Urban Assault belongs to Microsoft."
T_SETUP_OWN="Already have the game? Choose its folder instead."
T_SETUP_QUEST="A Meta Quest is plugged in: choose Install on my Quest to put UA Reforged VR on it."
T_SETUP_CHECK="Include the new look (%PACK%). You can switch to 1998 any time."
T_BTN_SETUP="Download and play"
T_BTN_OWN="I already have the game"
T_BTN_QUIT="Quit"
T_BTN_HELP="Get help"
T_BTN_AGAIN="Try again"
T_BTN_NOPACK="Continue without the new look"
T_BTN_FOLDER="Choose a folder instead"
T_SPACE_HEADING="Not enough free disk space"
T_SPACE_ALL="UA Reforged needs about %NEED% of free disk space for this, and this computer has %FREE%. Free some space, then press Try again."
T_SPACE_PACK="There is not enough room for the new look: this needs about %NEED% of free disk space, and this computer has %FREE%. Continue without the new look? You can get it later from the launcher."
T_WRONG="What went wrong:"
T_ERR_LINK_GAME="The game download link isn't working right now (a fan community hosts it). Get help opens the UA Reforged help page with other ways to get it."
T_ERR_DAMAGED_GAME="The game download arrived damaged, so UA Reforged deleted it. Press Try again to download it once more."
T_ERR_LOCAL_GAME="UA Reforged could not save the game files on this computer. Check that the disk is not full, then press Try again."
T_ERR_SPACE_GAME="There is not enough free disk space for the game: it needs about %NEED%, and this computer has %FREE%. Free some space, then press Try again."
T_ERR_LINK_PACK="The Reforge pack download isn't working right now. The game starts with its 1998 look; UA Reforged offers the pack again on a later start."
T_ERR_DAMAGED_PACK="The Reforge pack download arrived damaged, so UA Reforged deleted it. The game starts with its 1998 look; UA Reforged offers the pack again on a later start."
T_ERR_LOCAL_PACK="UA Reforged could not save the Reforge pack on this computer. The game starts with its 1998 look; UA Reforged offers the pack again on a later start."
T_ERR_SPACE_PACK="There is not enough free disk space for the Reforge pack: it needs about %NEED%, and this computer has %FREE%. The game starts with its 1998 look; free some space and UA Reforged offers the pack again on a later start."
T_ERR_BUSY_PACK="Another copy of UA Reforged is running, so the Reforge pack can't be installed right now. The game starts with its 1998 look; UA Reforged offers the pack again on a later start."
T_ERR_UNPACK_GAME="UA Reforged could not unpack the game files on this computer. The download is kept: press Try again, or Get help."
T_ERR_UNPACK_PACK="UA Reforged could not unpack the Reforge pack on this computer. The download is kept; the game starts with its 1998 look and UA Reforged offers the pack again on a later start."
T_ERR_SERVER="The download server is having trouble right now; your internet connection works. Press Try again in a few minutes; it carries on where it stopped."
T_CRASH="The game stopped unexpectedly (code %CODE%). Its log file has the details."
T_RESTART_CAP="UA Reforged asked to restart several times in a row, so it was stopped. Open UA Reforged again to play: your settings are saved."
T_HELP_LINE="Get help opens the UA Reforged help page, which links the Discord community."
# tsub <text> <NAME> <value> [<NAME> <value>...]: the text with each %NAME% filled in
tsub() { local t="$1"; shift; while [ $# -ge 2 ]; do t="${t//%$1%/$2}"; shift 2; done; printf '%s' "$t"; }
# setup_minutes <bytes>: the time at 30 Mbit/s (3.75 MB/s, as the dialog says), plus 2 minutes to unpack and check;
# above 10 minutes it is rounded to 5
setup_minutes() { awk -v b="$1" 'BEGIN { m = int((b / 3750000 + 120 + 59) / 60); if (m > 10) m = int((m + 2) / 5) * 5; print m }'; }
# free_bytes <folder>: free space there (UA_TEST_FREE_BYTES pretends, for tests)
# free_bytes <folder>: free space for that folder (the nearest folder that exists), -1 when it cannot be told (a check
# then never stops the setup); UA_TEST_FREE_BYTES pretends, for tests
free_bytes() {
    [ -n "${UA_TEST_FREE_BYTES:-}" ] && { echo "$UA_TEST_FREE_BYTES"; return; }
    local d="$1" k; while [ -n "$d" ] && [ ! -d "$d" ]; do d="$(dirname "$d")"; done
    k=$(df -Pk "${d:-/}" 2>/dev/null | awk 'NR == 2 { print $4 }')
    case "$k" in ''|*[!0-9]*) echo -1 ;; *) echo "$(( k * 1024 ))" ;; esac
}
# short_of <folder> <bytes>: true when the free space there is known and smaller than that
short_of() { local f; f="$(free_bytes "$1")"; [ "$f" -ge 0 ] && [ "$f" -lt "$2" ]; }
# local_why <folder>: why writing there failed: space (under 100 MB free), perm (a test file cannot be written), other.
# UA_TEST_WRITE_FAIL=space|perm pretends (tests).
local_why() {
    [ -n "${UA_TEST_WRITE_FAIL:-}" ] && { echo "$UA_TEST_WRITE_FAIL"; return; }
    local d="$1"; while [ -n "$d" ] && [ ! -d "$d" ]; do d="$(dirname "$d")"; done
    if short_of "$d" 104857600; then echo space; return; fi
    if ! ( : > "$d/.ua-write-probe" ) 2>/dev/null; then echo perm; return; fi
    rm -f "$d/.ua-write-probe"; echo other
}
# zip_ok <zip>: 0 = the zip reads through (its own checksums), 1 = it is damaged (unzip's format / end-of-file codes, or
# 9 = no zip at all for a readable file, or Python finds a bad entry), 2 = could not tell (no verifier, or it failed for another reason). UA_TEST_ZIPCHECK=none
# pretends no verifier (tests).
zip_ok() {
    [ "${UA_TEST_ZIPCHECK:-}" = none ] && return 2
    if command -v unzip >/dev/null 2>&1; then
        LC_ALL=C unzip -tqq "$1" >/dev/null 2>&1
        case $? in 0) return 0 ;; 2|3|51) return 1 ;; 9) [ -r "$1" ] && [ -s "$1" ] && return 1; return 2 ;; *) return 2 ;; esac
    elif command -v python3 >/dev/null 2>&1; then
        LC_ALL=C python3 -I -c 'import sys, zipfile
try:
    sys.exit(3 if zipfile.ZipFile(sys.argv[1]).testzip() is not None else 0)
except (zipfile.BadZipFile, EOFError):
    sys.exit(3)
except Exception:
    sys.exit(2)' "$1" >/dev/null 2>&1
        case $? in 0) return 0 ;; 3) return 1 ;; *) return 2 ;; esac
    fi
    return 2
}
# unpack_why <unpack folder> <error output> <zip>: why an unpack failed, in UW: space, local (the folder could not be
# written), damaged (only when the zip is positively bad) or unknown (the download is kept). The unpackers run with
# LC_ALL=C, so their messages are the English ones matched here. Checked before the half-unpacked folder is removed.
unpack_why() {
    if [ -n "${UA_TEST_WRITE_FAIL:-}" ]; then UW="$UA_TEST_WRITE_FAIL"; [ "$UW" = perm ] && UW=local; return; fi
    if grep -qiE 'no space left|disk full|not enough space|ENOSPC|quota' "$2" 2>/dev/null; then UW=space
    elif grep -qiE 'permission denied|operation not permitted|read-only file system|EACCES|EROFS' "$2" 2>/dev/null; then UW=local
    else
        case "$(local_why "$1")" in
            space) UW=space ;; perm) UW=local ;;
            *) zip_ok "$3"; case $? in 0) UW=local ;; 1) UW=damaged ;; *) UW=unknown ;; esac ;;
        esac
    fi
}
# the words for a write that failed on this computer (what went wrong)
why_space="there is not enough free disk space (the disk filled up)"
why_perm="UA Reforged's folder could not be written"
why_save="the file could not be saved on this computer"

support_url() { local u; u="$(conf support_url | head -1)"; printf '%s' "${u:-https://uareforged.pages.dev/faq/}"; }

# ask <text> <default button> <button>...: a dialog; prints the button (empty when closed). Text goes in as an
# argument, never into a script, so no text can change what runs.
ask() {
    local t="$1" d="$2" i=0 di=0 b; shift 2
    for b in "$@"; do [ "$b" = "$d" ] && di=$i; i=$((i + 1)); done
    "$DIALOG" ask --font "$FONT" --title "UA Reforged" --text "$t" --default "$di" -- "$@" 2>/dev/null </dev/null | cut -f1
}

# no_paths <text>: what a dialog may show. A player's paths hold their account name (it shows when they stream or share
# a screenshot), so our folders get friendly names and any other path under the home folder is left out.
no_paths() {
    local t="$1" a="UA Reforged's folder" b="the UA Reforged app" c="your home folder"
    t="${t//"$SUPPORT"/$a}"; t="${t//"$HERE"/$b}"; t="${t//"$HOME"/$c}"
    printf '%s' "$t" | sed -E 's#/(home|media|mnt|run|var|tmp)/[^ ,;:)"]*#a file on this computer#g'
}
# dlg <heading> <text> <check label> <check 0|1> <default index> <buttons...>: the larger dialog.
# Prints "<button>\t<check>".
dlg() {
    local h="$1" t="$2" c="$3" cv="$4" d="$5"; shift 5
    "$DIALOG" ask --font "$FONT" --title "UA Reforged" --heading "$h" --text "$t" --check "$c" --checked "$cv" \
        --default "$d" -- "$@" 2>/dev/null </dev/null
}
# open_with_desktop <file, folder or URL>: the desktop's default program (browser, file manager). Without xdg-open
# (no desktop helpers installed) a web address is shown in a box to type into the browser, as the game does.
open_with_desktop() {
    if command -v xdg-open >/dev/null 2>&1; then xdg-open "$1" >/dev/null 2>&1 &
    else
        echo "no xdg-open: $1 not opened"
        case "$1" in
            http://*|https://*) [ -n "${UA_NOTICE_AUTO:-}" ] || ask "The browser could not be opened. Type this address: $1" OK OK >/dev/null ;;
        esac
    fi
}
# show_in_folder <file>: open the folder that holds it (the player sees it; no path in our text)
show_in_folder() { [ -n "${UA_NOTICE_AUTO:-}" ] && { echo "show folder: $1 (test run: not opened)"; return; }; open_with_desktop "$(dirname "$1")"; }

open_help() {
    if [ -n "${UA_NOTICE_AUTO:-}" ]; then echo "help page: $1 (test run: not opened)"; return; fi
    echo "help page: $1"; open_with_desktop "$1"
}

# ---------------------------------------------------------------- links: built-in values, then the site's links.json
# One read of links.json per start at most. The launcher starts it in the background (links_prefetch) as soon as it
# knows the game folder; the setup, the pack and the new-version notice all use that one read. A start with the game
# and the Reforge pack in place says so with "?start" on the address, which the site does not count as a setup
# (docs/usage-stats.md).
links_src() { printf '%s' "${UA_LINKS_URL:-$(conf links_url | head -1)}"; }
links_curl() { # links_curl <url> <file>: the one request (the same limits as always)
    local proto="=https"; [ -n "${UA_LINKS_ALLOW_LOCAL:-}" ] && proto="=https,http"
    ${LINKS_EXEC:+exec} "$CURL" -fsSL --proto "$proto" --proto-redir "$proto" --max-time 8 --connect-timeout 5 \
        --max-filesize 16384 -A "$DL_UA" -o "$2" "$1" </dev/null 2>/dev/null
}
links_prefetch() {
    [ -n "${LINKS_DONE:-}${LINKS_PRE_SRC:-}" ] && return 0
    [ -f "$DL_CONF" ] || return 0
    [ -n "${UA_LINKS_FILE:-}" ] && return 0   # test runs: a local file, read by links_load
    local src; src="$(links_src)"; [ -n "$src" ] || return 0
    if is_game_dir "$GAME" && [ -d "$PACK/hd-models" ]; then
        case "$src" in *\?*) src="$src&start" ;; *) src="$src?start" ;; esac
    fi
    LINKS_PRE_SRC="$src"
    mkdir -p "$SUPPORT"; rm -f "$SUPPORT/links.json.pre"
    ( LINKS_EXEC=1 links_curl "$src" "$SUPPORT/links.json.pre" ) &   # (exec: the job is curl itself)
    LINKS_PRE_PID=$!
}
links_pre_wait() { # the background read is over (or this waits for it): LINKS_PRE_RC = curl's exit code
    [ -n "${LINKS_PRE_PID:-}" ] || return 0
    wait "$LINKS_PRE_PID" 2>/dev/null; LINKS_PRE_RC=$?; LINKS_PRE_PID=""
}
links_load() {
    L_GAME_URL="$(conf game_url | head -1)"; L_GAME_MIN="$(conf game_min_bytes | head -1)"
    L_GAME_MAX="$(conf game_max_bytes | head -1)"
    L_PACK_URL="$(conf url | head -1)"; L_PACK_PARTS="$(conf part)"
    L_HELP="$(conf help_url | head -1)"; L_PACK_HELP="$(conf pack_help_url | head -1)"; L_MESSAGE=""
    L_LATEST=""; L_LATEST_URL=""; L_UPD_URL=""; L_UPD_MAN=""; L_UPD_SIG=""; L_PATCHES=""
    local src tmp="$SUPPORT/links.json.tmp" out ok=1
    local allow; allow="$(conf allow_host | tr '\n' ' ')"
    local loc=0; [ -n "${UA_LINKS_ALLOW_LOCAL:-}" ] && loc=1
    rm -f "$tmp"
    if [ -n "${UA_LINKS_FILE:-}" ]; then
        src="$UA_LINKS_FILE (test file)"; cp "$UA_LINKS_FILE" "$tmp" 2>/dev/null && ok=0
    elif [ -n "${LINKS_PRE_SRC:-}" ]; then
        src="$LINKS_PRE_SRC"; links_pre_wait
        [ "${LINKS_PRE_RC:-1}" = 0 ] && [ -f "$SUPPORT/links.json.pre" ] && mv -f "$SUPPORT/links.json.pre" "$tmp" && ok=0
        rm -f "$SUPPORT/links.json.pre"
    else
        src="$(links_src)"; [ -n "$src" ] && links_curl "$src" "$tmp" && ok=0
    fi
    if [ $ok = 0 ]; then
        if ! command -v python3 >/dev/null 2>&1; then
            echo "links: $src not checked (python3 is not installed); built-in links used"
        elif out="$(python3 -I "$SHARE/links.py" "$tmp" "$allow" "$loc" linux 2>&1)"; then
            local k v w parts=""
            while IFS="$(printf '\t')" read -r k v w; do
                [ -n "$w" ] && [ "$k" != latest ] && [ "$k" != latest_update ] && v="$v"$'\t'"$w"
                case "$k" in
                    game_url) L_GAME_URL="$v" ;; game_min_bytes) L_GAME_MIN="$v" ;; pack_url) L_PACK_URL="$v" ;;
                    help_url) L_HELP="$v" ;; pack_help_url) L_PACK_HELP="$v" ;; message) L_MESSAGE="$v" ;;
                    part) parts="$parts$v"$'\n' ;;
                    latest) L_LATEST="$v"; L_LATEST_URL="$w" ;;
                    latest_ignored) echo "links: $v (ignored; no new-version notice)" ;;
                    latest_update) L_UPD_URL="$v"; L_UPD_MAN="${w%%$'\t'*}"; L_UPD_SIG="${w#*$'\t'}" ;;
                    latest_update_ignored) echo "links: $v (ignored; no one-click update)" ;;
                    pack_patch) L_PATCHES="$L_PATCHES$v"$'\n' ;;
                    pack_patches_ignored) echo "links: $v (ignored; no pack update)" ;;
                esac
            done <<< "$out"
            [ -n "$parts" ] && L_PACK_PARTS="${parts%$'\n'}"
            L_PATCHES="${L_PATCHES%$'\n'}"
            echo "links: $src accepted"
            [ -z "${UA_LINKS_FILE:-}" ] && LINKS_NET_OK=1   # the internet works (for the notices: whose trouble it is)
        else
            echo "links: $src rejected (${out##*: }); built-in links used"
            stats_error links_json_invalid
        fi
    else
        echo "links: $src not reachable; built-in links used"
    fi
    rm -f "$tmp"
    [ -n "${UA_GAME_URL:-}" ] && L_GAME_URL="$UA_GAME_URL"
    [ -n "${UA_PACK_URL:-}" ] && L_PACK_URL="$UA_PACK_URL"
    case "$L_PACK_URL" in */) ;; *) L_PACK_URL="$L_PACK_URL/" ;; esac
    LINKS_DONE=1
}

# ---------------------------------------------------------------- the new-version notice (every start)
# ver_cmp <a> <b>: prints -1, 0 or 1. Up to four numeric parts, missing parts count as 0 (0.8.4 = 0.8.4.0 < 0.8.4.1 < 0.8.5).
ver_cmp() {
    awk -v a="$1" -v b="$2" 'BEGIN { n = split(a, x, "."); m = split(b, y, "."); r = 0
        for (i = 1; i <= 4; i++) { p = (i <= n) ? x[i] + 0 : 0; q = (i <= m) ? y[i] + 0 : 0
            if (p < q) { r = -1; break } if (p > q) { r = 1; break } }
        print r }'
}
# update_check: before the launcher (or the game). When links.json names a newer Linux version than this app (app_version in
# downloads.txt, written by build-linux.sh), one dialog: Update now / Later / Don't remind me for this version (kept in
# update-skip.txt; a newer version asks again) / What's new (opens the release page, then the dialog comes back). Without
# a one-click update in links.json the first button is Download (opens the release page). Anything missing, late
# (links.json not read within 2 s of this point), invalid or not newer: no dialog, no delay, the game starts.
# Test runs: UA_UPDATE_AUTO=update|download|later|skip|whatsnew answers the dialog (and opens no browser).
UPDATE_SKIP="$SUPPORT/update-skip.txt"
# links_wait_short <who> [nokill]: the background read of links.json gets at most 2 s more from here (a watchdog stops it
# after that); returns 1 when it was too slow (then nothing at start waits for it again: no second request, no delay).
# nokill: waits up to 2 s but leaves a slow read running for the checks after it (returns 2 when it is not in yet).
links_wait_short() {
    [ -n "${LINKS_SLOW:-}" ] && { echo "$1: links.json is slow to answer; skipped"; return 1; }
    if [ "${2:-}" = nokill ] && [ -z "${LINKS_DONE:-}" ] && [ -n "${LINKS_PRE_PID:-}" ]; then
        ( sleep 2 ) & local w=$!   # (a clock that really ends after 2 s; counting short sleeps runs long)
        while kill -0 "$LINKS_PRE_PID" 2>/dev/null && kill -0 "$w" 2>/dev/null; do sleep 0.05; done
        kill "$w" 2>/dev/null; wait "$w" 2>/dev/null
        kill -0 "$LINKS_PRE_PID" 2>/dev/null && { echo "$1: links.json is not in yet; asked again later"; return 2; }
    fi
    if [ -z "${LINKS_DONE:-}" ] && [ -n "${LINKS_PRE_PID:-}" ]; then
        ( sleep 2; kill "$LINKS_PRE_PID" 2>/dev/null ) & local dog=$!
        links_pre_wait
        kill "$dog" 2>/dev/null; wait "$dog" 2>/dev/null
        if [ "${LINKS_PRE_RC:-0}" -gt 128 ]; then
            rm -f "$SUPPORT/links.json.pre"; LINKS_PRE_SRC=""; LINKS_SLOW=1
            echo "$1: links.json is slow to answer; skipped"; return 1
        fi
    fi
    return 0
}
# update_check early: before the launcher, without stopping a slow links.json read; when the answer is not in yet, the
# notice waits for update_check_late (just before the game, where it always was: 2 s more, then stopped).
UPDATE_LATER=""
update_check() {
    local mine; mine="$(conf app_version | head -1)"
    case "$mine" in ''|*[!0-9.]*) echo "update check: this build has no version"; return 0 ;; esac
    if [ "${1:-}" = early ]; then
        links_wait_short "update check" nokill; case $? in 1) return 0 ;; 2) UPDATE_LATER=1; return 0 ;; esac
    else
        links_wait_short "update check" || return 0
    fi
    [ -n "${LINKS_DONE:-}" ] || links_load
    [ -n "${L_LATEST:-}" ] || { echo "update check: no version information"; return 0; }
    if [ "$(ver_cmp "$L_LATEST" "$mine")" != 1 ]; then echo "update check: $mine is up to date (latest $L_LATEST)"; return 0; fi
    local skip; skip="$(head -1 "$UPDATE_SKIP" 2>/dev/null)"
    case "$skip" in ''|*[!0-9.]*) skip="" ;; esac
    if [ -n "$skip" ] && [ "$(ver_cmp "$L_LATEST" "$skip")" != 1 ]; then echo "update check: $L_LATEST is out; not reminding (skipped)"; return 0; fi
    local b="${UA_UPDATE_AUTO:-}" up="Update now" dl="Download" later="Later" never="Don't remind me for this version" news="What's new"
    local first="$up" how="Update now downloads it, checks it and starts the new version."
    [ -n "$L_UPD_URL" ] || { first="$dl"; how="Download opens the download page in your browser."; }
    if [ -n "$b" ]; then
        echo "update check: $L_LATEST is out (this app $mine); test answer $b"
        [ "$b" = whatsnew ] && { echo "update page: $L_LATEST_URL (test run: not opened)"; b=later; }
    else
        while :; do
            b="$(dlg "A new version of UA Reforged ($L_LATEST) is out." "You have version $mine. $how Later starts the game now." "" 0 0 "$first" "$later" "$never" "$news")"
            b="${b%%$'\t'*}"
            echo "update check: $L_LATEST is out (this app $mine); chose [${b:-closed}]"
            [ "$b" = "$news" ] || break
            echo "update page: $L_LATEST_URL"; open_with_desktop "$L_LATEST_URL"
        done
    fi
    case "$b" in
        "$up"|update)
            if [ -n "$L_UPD_URL" ]; then update_apply "$mine"; else update_page; fi ;;
        "$dl"|download) update_page ;;
        "$never"|skip) printf '%s\n' "$L_LATEST" > "$UPDATE_SKIP"; echo "update check: no reminder for $L_LATEST" ;;
    esac
    return 0
}
update_check_late() { [ -n "$UPDATE_LATER" ] || return 0; UPDATE_LATER=""; update_check; }
update_page() {
    if [ -n "${UA_UPDATE_AUTO:-}" ]; then echo "update page: $L_LATEST_URL (test run: not opened)"
    else echo "update page: $L_LATEST_URL"; open_with_desktop "$L_LATEST_URL"; fi
}
# update_fail <what went wrong> [extra sentence]: a short notice, then the download page; the current version starts
update_fail() {
    echo "update: not installed - $1"
    rm -rf "$UPDATE_DL"; dl_ui_close
    local msg="UA Reforged could not update itself: $(no_paths "$1").${2:+ $2}

The download page opens now, so you can get the new version there. Your current version starts as usual."
    echo "notice: $msg" | tr '\n' ' '; echo
    [ -n "${UA_UPDATE_AUTO:-}" ] || ask "$msg" "OK" "OK" >/dev/null
    update_page
    return 1
}

# ---------------------------------------------------------------- one-click update (signed, AppImage only)
# links.json "latest.linux.update" = the AppImage's address, a small manifest (name, version, platform, bytes, sha256)
# and an ECDSA P-256 / SHA-256 signature over that manifest, made at release time with the UA Reforged update key (the
# same key as the Mac and Windows apps). Only its public half is in the app (downloads.txt update_key; a build with test
# hooks also takes update_key_test). The app refuses an update whose signature does not check out with one of those
# keys, whose manifest names another platform or a version that is not newer than this app (no downgrade, no replay of
# an old update), or whose file differs from the manifest in size or SHA-256 (the site alone can never push an update).
# Checked with the system's openssl. Without openssl, from the tar.gz folder, or when the AppImage file or its folder
# may not be changed: a short notice and the download page instead.
UPDATE_DL="$SUPPORT/update-download"
UPDATE_PENDING="$SUPPORT/update-pending.txt"
# update_verify <work dir> <this version>: checks the signature and the manifest; sets U_NAME U_VER U_BYTES U_SHA or
# returns 1 with U_WHY
update_verify() {
    local d="$1" mine="$2" k ok=1 line key val n=0 seen=" "
    U_WHY=""; U_NAME=""; U_VER=""; U_PLAT=""; U_BYTES=""; U_SHA=""
    printf '%s' "$L_UPD_MAN" | openssl base64 -d -A > "$d/manifest" 2>/dev/null
    printf '%s' "$L_UPD_SIG" | openssl base64 -d -A > "$d/manifest.sig" 2>/dev/null
    [ -s "$d/manifest" ] && [ -s "$d/manifest.sig" ] || { U_WHY="the update's signature is missing"; return 1; }
    while IFS= read -r k; do
        [ -n "$k" ] || continue
        { echo '-----BEGIN PUBLIC KEY-----'; printf '%s\n' "$k" | fold -w 64; echo '-----END PUBLIC KEY-----'; } > "$d/key.pem"
        if openssl dgst -sha256 -verify "$d/key.pem" -signature "$d/manifest.sig" "$d/manifest" >/dev/null 2>&1; then ok=0; break; fi
    done < <(conf update_key; conf update_key_test)
    rm -f "$d/key.pem"
    [ $ok = 0 ] || { U_WHY="the update's signature is not valid"; return 1; }
    while IFS= read -r line || [ -n "$line" ]; do
        n=$((n + 1))
        if [ $n = 1 ]; then [ "$line" = "UA Reforged update 1" ] || { U_WHY="the update's manifest is not readable"; return 1; }; continue; fi
        key="${line%%$'\t'*}"; val="${line#*$'\t'}"
        case "$seen" in *" $key "*) U_WHY="the update's manifest is not readable"; return 1 ;; esac
        seen="$seen$key "
        case "$key" in name) U_NAME="$val" ;; version) U_VER="$val" ;; platform) U_PLAT="$val" ;; bytes) U_BYTES="$val" ;; sha256) U_SHA="$val" ;; esac
    done < "$d/manifest"
    if ! [[ "$U_NAME" =~ ^[A-Za-z0-9._-]{1,100}$ && "$U_VER" =~ ^[0-9]{1,6}(\.[0-9]{1,6}){1,3}$ && "$U_BYTES" =~ ^[0-9]{1,11}$ && "$U_SHA" =~ ^[0-9a-f]{64}$ ]]; then
        U_WHY="the update's manifest is not readable"; return 1
    fi
    [ "$U_PLAT" = linux ] || { U_WHY="the update is for another system ($U_PLAT)"; return 1; }
    case "$U_NAME" in *.AppImage) ;; *) U_WHY="the update is not an AppImage"; return 1 ;; esac
    [ "$(ver_cmp "$U_VER" "$mine")" = 1 ] || { U_WHY="the update ($U_VER) is not newer than this version ($mine)"; return 1; }
    [ "$U_VER" = "$L_LATEST" ] || { U_WHY="the update ($U_VER) is not the version the site names ($L_LATEST)"; return 1; }
    [ "${L_UPD_URL##*/}" = "$U_NAME" ] || { U_WHY="the update's address does not match its manifest"; return 1; }
    return 0
}

# update_apply <this version>: download, check, put the new AppImage in place of this one (atomic rename; the old file
# stays as a hidden backup next to it until the new one has started), start the new one. Any problem: a short notice,
# the download page, and the current version starts (returns 1). On success this launcher exits.
update_apply() {
    local mine="$1" img dir f rc got tmp bak
    echo "update: $mine -> $L_LATEST from $L_UPD_URL (AppImage ${APPIMAGE:-none})"
    if [ -z "${APPIMAGE:-}" ]; then
        update_fail "this copy was unpacked from the tar.gz" "The AppImage edition can update itself; the tar.gz folder is updated by hand."; return 1
    fi
    img="$(readlink -f "$APPIMAGE" 2>/dev/null)"
    if [ -z "$img" ] || [ ! -f "$img" ]; then update_fail "the AppImage is not where UA Reforged expects it"; return 1; fi
    dir="$(dirname "$img")"
    if [ ! -w "$dir" ] || [ ! -w "$img" ] || [ ! -O "$img" ]; then
        update_fail "it may not change the AppImage file or the folder it is in" "Keep the AppImage in a folder of yours (for example your home folder) to enable one-click updates."; return 1
    fi
    command -v openssl >/dev/null 2>&1 || { update_fail "openssl is not installed, so the update's signature cannot be checked"; return 1; }
    rm -rf "$UPDATE_DL"; DL_DIR="$UPDATE_DL"; mkdir -p "$DL_DIR" || { update_fail "its folder could not be created"; return 1; }
    update_verify "$DL_DIR" "$mine" || { update_fail "$U_WHY"; return 1; }
    echo "update: signature and manifest ok ($U_NAME, $U_VER, $U_BYTES bytes)"
    local free_s free_d; free_s=$(df -Pk "$SUPPORT" | awk 'NR == 2 { print $4 }'); free_d=$(df -Pk "$dir" | awk 'NR == 2 { print $4 }')
    if [ "$((${free_s:-0} * 1024))" -lt "$((U_BYTES * 2))" ] || [ "$((${free_d:-0} * 1024))" -lt "$((U_BYTES * 2))" ]; then
        update_fail "there is not enough free disk space"; return 1
    fi
    dl_ui_start "Updating UA Reforged to $U_VER"
    DL_MAGIC=7f454c46 dl_precheck "$L_UPD_URL" 0 0 "$U_BYTES" || { update_fail "$PC_WHY"; return 1; }
    f="$DL_DIR/$U_NAME"; DL_WHAT="Downloading the update"; DL_BASE=0; DL_TOTAL="$U_BYTES"; DL_MAXSIZE="$U_BYTES"
    dl_fetch "$L_UPD_URL" "$f" "$U_BYTES" "$U_SHA"; rc=$?; DL_MAXSIZE=""
    if [ $rc -eq 130 ]; then rm -rf "$UPDATE_DL"; dl_ui_close; echo "update: cancelled; the current version starts"; return 1; fi
    [ $rc -eq 0 ] || { update_fail "$DL_WHY"; return 1; }
    dl_status 91 "Checking the update..."
    got=$(fsize "$f")
    [ "$got" = "$U_BYTES" ] || { update_fail "the downloaded file is not the expected size"; return 1; }
    got="$(sha256 "$f")"
    [ "$got" = "$U_SHA" ] || { update_fail "the downloaded file does not match its signature"; return 1; }
    # an AppImage (type 2): an ELF program with "AI" 2 at byte 8
    local hdr; hdr="$(head -c 11 "$f" | od -An -tx1 | tr -d ' \n')"
    [ "${hdr:0:8}" = 7f454c46 ] && [ "${hdr:16:6}" = 414902 ] || { update_fail "the update is not an AppImage"; return 1; }
    # swap: the new file goes next to this one under a hidden name, then replaces it in one rename; the old file stays
    # as a hidden backup (removed by the new version once it has started)
    dl_status 97 "Putting the new version in place..."
    tmp="$dir/.$(basename "$img").update.$$"; bak="$dir/.$(basename "$img")-$mine.update-backup"
    rm -f "$tmp" "$bak"
    if ! cp "$f" "$tmp" 2>>"$DL_DIR/curl.err" || ! chmod 755 "$tmp"; then rm -f "$tmp"; update_fail "the new version could not be put next to this one"; return 1; fi
    [ "$(sha256 "$tmp")" = "$U_SHA" ] || { rm -f "$tmp"; update_fail "the new version could not be put next to this one"; return 1; }
    if ! ln "$img" "$bak" 2>/dev/null && ! cp -p "$img" "$bak" 2>>"$DL_DIR/curl.err"; then
        rm -f "$tmp" "$bak"; update_fail "the old version could not be kept aside"; return 1
    fi
    if ! mv -f "$tmp" "$img"; then rm -f "$tmp" "$bak"; update_fail "the new version could not be put in place"; return 1; fi
    rm -rf "$UPDATE_DL"
    printf '%s\t%s\t%s\n' "$U_VER" "$img" "$bak" > "$UPDATE_PENDING"
    echo "update: installed $U_VER, old version kept at $bak until the new one starts"
    dl_ui_close
    update_relaunch "$img"
    # the new version removes the pending file (and the backup) as soon as it starts; wait up to 60 s for that
    local i=0 n="${UPDATE_START_WAIT:-120}"
    while [ -f "$UPDATE_PENDING" ] && [ $i -lt "$n" ]; do sleep 0.5; i=$((i + 1)); done
    if [ ! -f "$UPDATE_PENDING" ]; then echo "update: the new version has started; this launcher stops"; exit 0; fi
    # the new version did not start: put the old one back
    rm -f "$UPDATE_PENDING"
    if mv -f "$bak" "$img"; then echo "update: the new version did not start; old version restored"
    else echo "update: the new version did not start and the old one could not be restored (backup at $bak)"; fi
    update_fail "the new version did not start, so the current one was put back"
    return 1
}
# update_relaunch <AppImage>: start the new AppImage on its own (it gets this environment, so test runs keep their UA_*
# settings; the AppImage runtime sets its own APPDIR / APPIMAGE)
update_relaunch() {
    echo "update: starting $1"
    ( cd "$HOME" 2>/dev/null; exec env -u APPDIR -u APPIMAGE -u ARGV0 -u OWD $(command -v setsid) "$1" </dev/null >/dev/null 2>&1 ) &
    disown $! 2>/dev/null
}
# update_finish: at every start. When an update has just put this AppImage in place, tell the old launcher (it waits for
# the pending file to go) and remove the old version's backup.
update_finish() {
    [ -f "$UPDATE_PENDING" ] || return 0
    local v app bak me mine
    IFS=$'\t' read -r v app bak < "$UPDATE_PENDING"
    me="$(readlink -f "${APPIMAGE:-/nonexistent}" 2>/dev/null)"; mine="$(conf app_version | head -1)"
    if [ "$v" = "$mine" ] && [ -n "$me" ] && [ "$app" = "$me" ]; then
        rm -f "$UPDATE_PENDING"
        case "$bak" in "$(dirname "$me")"/.*.update-backup) rm -f "$bak" ;; esac
        echo "update: now running $mine; the old version was removed"
    fi
}

# ---------------------------------------------------------------- progress window + cancel
# The window reads $UI_DIR/status. During "Download and play" (SETUP_ON) one window stays open for every step: each
# step's 0-100 % is mapped into its share of the whole (SETUP_BASE + SETUP_SPAN) and SETUP_STEP is the stage line.
dl_status() {
    local p="$1" t="$2" line
    if [ -n "$SETUP_ON" ]; then
        [ "$t" = done ] && return 0
        p=$(( SETUP_BASE + p * SETUP_SPAN / 100 )); line="$p"$'\t'"$t"$'\t'"$SETUP_STEP"
    else line="$p"$'\t'"$t"; fi
    mkdir -p "$UI_DIR" && printf '%s\n' "$line" > "$UI_DIR/status.tmp" && mv -f "$UI_DIR/status.tmp" "$UI_DIR/status"
}
dl_ui_start() { # dl_ui_start <title>
    if [ -n "$SETUP_ON" ] && [ -n "${UI_PID:-}" ]; then dl_status 0 "Checking the download link..."; return 0; fi
    UI_PID=""; [ -n "$SETUP_ON" ] || UI_DIR="$DL_DIR"; rm -f "$UI_DIR/cancel"; dl_status 0 "Checking the download link..."
    if [ -z "${UA_PACK_NOUI:-}" ]; then
        "$DIALOG" progress --font "$FONT" --title "$1" --dir "$UI_DIR" >/dev/null 2>&1 </dev/null 7>&- 8>&- &
        UI_PID=$!; disown "$UI_PID" 2>/dev/null
    fi
}
# dl_ui_end: a step is over (the setup window stays open for the next step); dl_ui_close: the window goes now
dl_ui_end() { [ -n "$SETUP_ON" ] && return 0; dl_ui_close; }
dl_ui_close() { [ -n "${UI_PID:-}" ] && kill "$UI_PID" 2>/dev/null; UI_PID=""; [ -n "${UI_DIR:-}" ] && rm -f "$UI_DIR/status" "$UI_DIR/cancel"; return 0; }
dl_wait() { # wait for a background job; 130 = the player pressed Cancel
    local pid=$1 rc
    # while it runs, a launcher that is told to stop (SIGTERM, SIGHUP, or Ctrl-C in its terminal: SIGINT; the job
    # itself ignores SIGINT, as every background job of a script does) stops the job too (dl_stop)
    DL_JOB=$pid; trap 'dl_stop TERM' TERM; trap 'dl_stop HUP' HUP; trap 'dl_stop INT' INT
    while kill -0 "$pid" 2>/dev/null; do
        if [ -f "$UI_DIR/cancel" ]; then dl_job_end; return 130; fi
        [ -n "${DL_PROGRESS:-}" ] && "$DL_PROGRESS"
        # a download with a known size never grows past it (also when the server sends no length)
        if [ -n "${DL_MAXSIZE:-}" ] && [ -n "${DL_FILE:-}" ] && [ "$(fsize "$DL_FILE")" -gt "$DL_MAXSIZE" ]; then
            dl_job_end; return 63
        fi
        sleep 0.5
    done
    wait "$pid"; rc=$?
    trap - TERM HUP INT; DL_JOB=""
    return $rc
}
dl_job_end() { # stop the job dl_wait waits for: its children (curl, head, unzip) first, then the job itself
    # (the traps go after the kill, so a second signal in between still stops the job)
    [ -n "${DL_JOB:-}" ] && { pkill -P "$DL_JOB" 2>/dev/null; kill "$DL_JOB" 2>/dev/null; wait "$DL_JOB" 2>/dev/null; }
    trap - TERM HUP INT; DL_JOB=""; return 0
}
# dl_stop <signal>: the launcher was told to stop during a download or an unpack. Without this the launcher went and
# its curl kept writing on its own. Now the job and its children stop first (the partial download stays as it is and
# the next start carries on from it), the progress window and the links.json read go too, and then the launcher ends
# by the same signal.
dl_stop() {
    dl_job_end
    [ -n "${LINKS_PRE_PID:-}" ] && kill "$LINKS_PRE_PID" 2>/dev/null
    dl_ui_close
    echo "download: the launcher was told to stop ($1); the download stopped with it and the partial download stays for next time"
    trap - "$1"; kill -s "$1" $$
}
# dl_redir: curl's redirect arguments. DL_NOREDIR=1 (pack updates): no redirect at all and https only (http only to
# 127.0.0.1 in test runs), so the file comes from the checked address itself; else up to 8 redirects as before.
dl_redir() {
    if [ -n "${DL_NOREDIR:-}" ]; then
        if [ -n "${UA_LINKS_ALLOW_LOCAL:-}" ]; then echo "--max-redirs 0 --proto =https,http"; else echo "--max-redirs 0 --proto =https"; fi
    else echo "-L --max-redirs 8"; fi
}
dl_progress() {
    local have; have=$(fsize "$DL_FILE"); local now=$((DL_BASE + have))
    if [ "${DL_TOTAL:-0}" -gt 0 ]; then dl_status "$((now * 90 / DL_TOTAL))" "$DL_WHAT: $(human $now) of $(human $DL_TOTAL)"
    else dl_status 5 "$DL_WHAT: $(human $now)"; fi
}

# ---------------------------------------------------------------- link check: dl_precheck <url> <min> <max> <exact>
# sets PC_SIZE (0 = unknown), PC_RANGES (1/0), PC_TAG (the server's ETag or Last-Modified: which version of the file);
# on failure returns 1 with PC_WHY in plain words and PC_NET=1 when it was the connection or a passing server problem
dl_precheck() {
    local url="$1" min="${2:-0}" max="${3:-0}" exact="${4:-0}" h="$DL_DIR/check.h" b="$DL_DIR/check.b" w rc code type
    PC_SIZE=0; PC_RANGES=0; PC_TAG=""; PC_WHY=""; PC_NET=0; PC_LOCAL=0; ST_DETAIL=""
    # the link check's own small files: a folder that cannot be written is this computer's trouble, not the connection
    rm -f "$h" 2>/dev/null
    if ! { : > "$h" && : > "$b" && : > "$DL_DIR/check.err"; } 2>/dev/null; then
        case "$(local_why "$DL_DIR")" in space) PC_WHY="$why_space" ;; perm) PC_WHY="$why_perm" ;; *) PC_WHY="$why_save" ;; esac
        PC_LOCAL=1; echo "link check: $url -> $PC_WHY (its small files)"; return 1
    fi
    # at most 1 KB is read, even from a server that ignores the range (curl stops once the reader has its 1 KB: 23)
    "$CURL" -sS $(dl_redir) --max-time 20 --connect-timeout 10 -r 0-1023 -A "$DL_UA" -D "$h" -o - "$url" \
        </dev/null 2>"$DL_DIR/check.err" | head -c 1024 > "$b"
    rc=${PIPESTATUS[0]}
    { [ $rc -eq 23 ] || [ $rc -eq 141 ]; } && [ "$(fsize "$b")" -ge 1024 ] && rc=0
    if [ $rc -eq 23 ] || [ $rc -eq 141 ]; then
        # the first 1 KB could not be written: this computer, not the connection
        case "$(local_why "$DL_DIR")" in space) PC_WHY="$why_space" ;; perm) PC_WHY="$why_perm" ;; *) PC_WHY="$why_save" ;; esac
        PC_LOCAL=1; echo "link check: $url -> $PC_WHY (curl $rc)"; return 1
    fi
    code="$(awk '/^HTTP\//{ c = $2 } END { print c }' "$h" 2>/dev/null | tr -d '\r')"
    type="$(awk '/^HTTP\//{ t = "" } tolower($1) == "content-type:" { t = $2 } END { print t }' "$h" 2>/dev/null | tr -d '\r;' | tr 'A-Z' 'a-z')"
    if [ $rc -ne 0 ]; then
        ST_DETAIL=$rc; PC_NET=1
        case $rc in 6) PC_WHY="the server name could not be found" ;; 7) PC_WHY="the server could not be reached" ;;
            28) PC_WHY="the server did not answer in time" ;; 35|51|60) PC_WHY="the secure connection failed" ;;
            *) PC_WHY="the connection failed (curl $rc)" ;; esac
        echo "link check: $url -> $PC_WHY"; return 1
    fi
    case "$code" in 200|206) ;; *)
        case "$code" in 408|429|5??) PC_NET=1 ;; esac
        ST_DETAIL="$code"; PC_WHY="the server answered HTTP $code instead of the file"; echo "link check: $url -> $PC_WHY"; return 1 ;; esac
    case "$type" in text/html*|application/xhtml*) PC_WHY="the link now leads to a web page, not to the file"; echo "link check: $url -> $PC_WHY ($type)"; return 1 ;; esac
    if [ "$(head -c 4 "$b" | od -An -tx1 | tr -d ' \n')" != "${DL_MAGIC:-504b0304}" ]; then
        PC_WHY="the link does not lead to a ${DL_MAGIC:+program}${DL_MAGIC:-zip} file"; echo "link check: $url -> $PC_WHY"; return 1
    fi
    # the last response's headers (redirects come first)
    local cr cl; cr="$(awk '/^HTTP\//{r=""} tolower($1)=="content-range:"{r=$2" "$3} END{print r}' "$h" | tr -d '\r')"
    cl="$(awk '/^HTTP\//{l=""} tolower($1)=="content-length:"{l=$2} END{print l}' "$h" | tr -d '\r')"
    PC_TAG="$(awk '/^HTTP\//{e="";m=""} tolower($1)=="etag:"{e=$0} tolower($1)=="last-modified:"{m=$0} END{print (e != "" ? e : m)}' "$h" \
        | tr -d '\r' | sed 's/^[^:]*:[ ]*//' | tr -cd 'A-Za-z0-9 ,:/"._+=-' | cut -c1-120)"
    if [ "$code" = 206 ]; then PC_RANGES=1; PC_SIZE="${cr##*/}"; else PC_SIZE="${cl:-0}"; fi
    case "$PC_SIZE" in ''|*[!0-9]*) PC_SIZE=0 ;; esac
    if [ "$PC_SIZE" -gt 0 ]; then
        if [ "$min" -gt 0 ] && [ "$PC_SIZE" -lt "$min" ]; then PC_WHY="the file on the server is far too small ($(human $PC_SIZE))"; fi
        if [ "$max" -gt 0 ] && [ "$PC_SIZE" -gt "$max" ]; then PC_WHY="the file on the server is far too big ($(human $PC_SIZE))"; fi
        if [ "$exact" -gt 0 ] && [ "$PC_SIZE" -ne "$exact" ]; then PC_WHY="the file on the server is not the expected one (size $PC_SIZE, expected $exact)"; fi
        [ -n "$PC_WHY" ] && { echo "link check: $url -> $PC_WHY"; return 1; }
    fi
    echo "link check: $url ok (HTTP $code, ${type:-no type}, size ${PC_SIZE:-?}, ranges $PC_RANGES)"
    return 0
}

# ---------------------------------------------------------------- download: dl_fetch <url> <file> [bytes] [sha256]
# The file grows in DL_PARTS/<name>.part; <name>.part.id says which file it belongs to (size, SHA-256 and the server's
# version tag), so a partial download survives a Cancel, a failed try and a restart of the app, and the next try carries
# on where it stopped (HTTP range request) when the server allows it and the file is still the same version; else it
# starts over. A dropped connection, a stall (under 1 KB/s for 60 s) or a cut-short transfer is retried at once,
# carrying on: up to 5 tries in a row that bring nothing new, with waits of 3, 6, 12 and 24 s between them (one
# connection at a time: polite to the hosts), at most 40 tries in all. A server that ignores the range (200) or refuses
# it (416) is downloaded from the start. The file is used only when its size (and SHA-256, when given) match; a
# complete download with the wrong SHA-256 is fetched once more from the start.
# Returns 0 (the file is at <file>), 130 (cancelled; the partial download stays), or 1 with DL_WHY and DL_NET=1 when
# the connection kept failing (the partial download stays: offer Try again), else DL_NET=0 (DL_BADSUM=1: wrong SHA-256).
dl_part() { printf '%s/%s.part' "$DL_PARTS" "$(basename "$1")"; }
dl_part_id() { printf 'bytes=%s sha256=%s tag=%s' "${1:-0}" "${2:--}" "${PC_TAG:--}"; }
dl_sleep() { # dl_sleep <seconds>: a wait the Cancel button can end (130)
    local i=0; while [ $i -lt $(($1 * 2)) ]; do [ -f "$UI_DIR/cancel" ] && return 130; sleep 0.5; i=$((i + 1)); done; return 0
}
dl_fetch() {
    local url="$1" f="$2" want="${3:-0}" sum="${4:-}" p id have new rc code got tries=0 fails=0 redo=0 wait resume waits
    case "$want" in ''|*[!0-9]*) want=0 ;; esac
    DL_WHY=""; DL_NET=0; DL_BADSUM=0; DL_LOCAL=0
    read -r -a waits <<< "${UA_DL_WAITS:-3 6 12 24}"
    mkdir -p "$DL_PARTS" || { DL_WHY="the download folder could not be created"; return 1; }
    p="$(dl_part "$f")"; id="$(dl_part_id "$want" "$sum")"
    if [ -f "$p" ]; then
        if [ "$want" -gt 0 ] && [ "$PC_RANGES" = 1 ] && [ "$(cat "$p.id" 2>/dev/null)" = "$id" ] && [ "$(fsize "$p")" -le "$want" ]; then
            echo "download: carrying on from $(human "$(fsize "$p")") of $(human "$want") ($(basename "$f"))"
        else
            echo "download: the partial download of $(basename "$f") is for another version of the file or cannot be resumed; starting over"
            rm -f "$p"
        fi
    fi
    if [ "$(cat "$p.id" 2>/dev/null)" != "$id" ] && ! { printf '%s\n' "$id" > "$p.id.tmp" && mv -f "$p.id.tmp" "$p.id"; } 2>/dev/null; then
        rm -f "$p.id.tmp" 2>/dev/null
        # the download folder cannot be written: this computer's trouble, not the connection (nothing retried)
        case "$(local_why "$DL_PARTS")" in space) DL_WHY="$why_space" ;; perm) DL_WHY="$why_perm" ;; *) DL_WHY="$why_save" ;; esac
        DL_LOCAL=1; echo "download: $url -> $DL_WHY"; return 1
    fi
    DL_FILE="$p"; DL_PROGRESS=dl_progress; dl_progress
    while :; do
        have=$(fsize "$p"); resume=()
        if [ "$have" -gt 0 ] && [ "$PC_RANGES" = 1 ]; then resume=(-C -); elif [ "$have" -gt 0 ]; then rm -f "$p"; have=0; fi
        : > "$DL_DIR/http.code"
        if [ "$want" -gt 0 ] && [ "$have" -ge "$want" ]; then rc=0
        elif [ -n "${DL_STREAMCAP:-}" ] && [ "$want" -gt 0 ]; then
            # pack updates: the bytes go through head, which stops at the signed size while they arrive (curl then ends
            # with 23); the status comes from the saved headers
            rm -f "$DL_DIR/fetch.h" "$DL_DIR/fetch.rc"
            ( "$CURL" -f -sS $(dl_redir) --connect-timeout 15 --speed-limit 1024 --speed-time "${UA_DL_STALL_SECS:-60}" -A "$DL_UA" \
                  $( [ "$have" -gt 0 ] && echo "-C $have") -D "$DL_DIR/fetch.h" -o - "$url" </dev/null 2>>"$DL_DIR/curl.err" \
                  | head -c "$((want - have))" >> "$p"; echo "${PIPESTATUS[0]}" > "$DL_DIR/fetch.rc" ) &
            dl_wait $!; rc=$?
            if [ $rc -ne 130 ]; then
                rc="$(cat "$DL_DIR/fetch.rc" 2>/dev/null)"; rc="${rc:-1}"
                awk '/^HTTP\//{ c = $2 } END { print c }' "$DL_DIR/fetch.h" 2>/dev/null | tr -d '\r' > "$DL_DIR/http.code"
                { [ "$rc" = 23 ] || [ "$rc" = 141 ]; } && [ "$(fsize "$p")" -ge "$want" ] && rc=63
            fi
        else
            "$CURL" -f -sS $(dl_redir) --connect-timeout 15 --speed-limit 1024 --speed-time "${UA_DL_STALL_SECS:-60}" \
                ${DL_MAXSIZE:+--max-filesize "$DL_MAXSIZE"} -A "$DL_UA" ${resume[@]+"${resume[@]}"} -w '%{http_code}' -o "$p" "$url" \
                </dev/null >"$DL_DIR/http.code" 2>>"$DL_DIR/curl.err" &
            dl_wait $!; rc=$?
        fi
        if [ $rc -eq 130 ]; then
            DL_PROGRESS=""; echo "download: stopped at $(human "$(fsize "$p")"); the partial download stays for next time"; return 130
        fi
        new=$(fsize "$p"); code="$(tr -cd '0-9' < "$DL_DIR/http.code" 2>/dev/null)"
        # asked to carry on, the server sent the whole file (curl 33) or refused the range (416): start over without ranges
        if [ $rc -eq 33 ] || [ "$code" = 416 ]; then
            echo "download: the server does not carry on downloads (curl $rc, HTTP ${code:-?}); starting over"
            PC_RANGES=0; rm -f "$p"; tries=$((tries + 1)); [ $tries -lt 40 ] && continue
            DL_WHY="the server does not carry on downloads"; DL_PROGRESS=""; return 1
        fi
        [ $rc -eq 0 ] && [ "$want" -gt 0 ] && [ "$new" -lt "$want" ] && rc=18   # closed early without an error
        if [ $rc -eq 0 ]; then
            if [ "$want" -gt 0 ] && [ "$new" -gt "$want" ]; then
                rm -f "$p" "$p.id"; DL_WHY="the downloaded file is bigger than expected"; DL_PROGRESS=""; return 1
            fi
            if [ -n "$sum" ]; then
                [ "${DL_TOTAL:-0}" -gt 0 ] && dl_status "$(( (DL_BASE + new) * 90 / DL_TOTAL ))" "Checking $(basename "$f")..."
                got="$(sha256 "$p")"
                if [ "$got" != "$sum" ]; then
                    rm -f "$p"
                    if [ $redo = 0 ]; then
                        redo=1; echo "download: $(basename "$f") is complete but its SHA-256 does not match; downloading it once more from the start"; continue
                    fi
                    rm -f "$p.id"; DL_BADSUM=1; DL_WHY="a downloaded file is damaged or not the expected file ($(basename "$f"))"; DL_PROGRESS=""; return 1
                fi
            fi
            rm -f "$f"; mv -f "$p" "$f" || { DL_WHY="the downloaded file could not be put in place"; DL_PROGRESS=""; return 1; }
            rm -f "$p.id"; DL_PROGRESS=""; return 0
        fi
        ST_DETAIL=$rc
        # curl could not write the file: the disk, not the connection (the partial download stays, nothing retried)
        if [ $rc -eq 23 ]; then
            case "$(local_why "$(dirname "$p")")" in space) DL_WHY="$why_space" ;; perm) DL_WHY="$why_perm" ;; *) DL_WHY="$why_save" ;; esac
            DL_LOCAL=1; DL_PROGRESS=""; echo "download: $url -> $DL_WHY at $(human "$new")"; return 1
        fi
        case $rc in
            28) DL_WHY="the download stalled (almost no data for ${UA_DL_STALL_SECS:-60} seconds)" ;;
            18|52|55|56|92) DL_WHY="the connection dropped during the download" ;;
            6) DL_WHY="the server name could not be found" ;; 7) DL_WHY="the server could not be reached" ;;
            35|51|60) DL_WHY="the secure connection failed" ;;
            22) DL_WHY="the server stopped serving the file (HTTP ${code:-?})" ;;
            63) rm -f "$p" "$p.id"; DL_WHY="the file on the server is far too big"; DL_PROGRESS=""; return 1 ;;
            *) DL_WHY="the download failed (curl $rc)" ;;
        esac
        tries=$((tries + 1))
        if [ $((new - have)) -ge 65536 ]; then fails=0; else fails=$((fails + 1)); fi
        echo "download: $url -> $DL_WHY at $(human "$new") (try $tries)"
        # "not found", "forbidden" and the like are not the connection: no point asking again (the partial stays)
        if [ $rc -eq 22 ]; then case "$code" in 408|429|5??) ;; *) DL_PROGRESS=""; return 1 ;; esac; fi
        if [ $fails -ge 5 ] || [ $tries -ge 40 ]; then DL_NET=1; DL_PROGRESS=""; return 1; fi
        if [ $fails = 0 ]; then wait="${waits[0]:-3}"; else wait="${waits[$((fails - 1))]:-${waits[${#waits[@]}-1]}}"; fi
        dl_status_keep "carrying on in $wait s..."
        dl_sleep "$wait" || { DL_PROGRESS=""; echo "download: stopped while waiting; the partial download stays for next time"; return 130; }
    done
}
dl_status_keep() { # the progress line with a note after it (the bar stays where it is)
    local have; have=$(fsize "$DL_FILE"); local now=$((DL_BASE + have))
    if [ "${DL_TOTAL:-0}" -gt 0 ]; then dl_status "$((now * 90 / DL_TOTAL))" "$DL_WHAT: $(human $now) of $(human $DL_TOTAL) - it stopped, $1"
    else dl_status 5 "$DL_WHAT: $(human $now) - it stopped, $1"; fi
}

# dl_again <what went wrong> <bytes already here> <bytes in all> [stats code]: the connection kept failing; the partial
# download stays.
# Asks the player; sets DL_AGAIN = again (Try again: carries on), help (Get help) or later (Not now / closed).
# Testing: UA_RETRY_AUTO=again (or a number n) answers Try again once (n times); then UA_NOTICE_AUTO answers (help,
# later; folder = later).
dl_again() {
    local why="$1" have="${2:-0}" total="${3:-0}" b msg
    dl_ui_close
    [ -n "${4:-}" ] && stats_error "$4" "${ST_DETAIL:-}"
    # the server's trouble, not the player's connection: it answered with an error, or it is out of reach while the
    # site's links.json came in fine over the internet this start
    local srv=0
    case "$why" in
        *"answered HTTP "*|*"stopped serving the file"*) srv=1 ;;
        *"could not be found"*|*"could not be reached"*|*"did not answer in time"*) [ -n "${LINKS_NET_OK:-}" ] && srv=1 ;;
    esac
    if [ $srv = 1 ]; then
        msg="$T_ERR_SERVER"
        [ "$have" -gt 0 ] && [ "$total" -gt 0 ] && msg="$msg ($(human "$have") of $(human "$total") are already downloaded.)"
    elif [ "$have" -gt 0 ]; then
        msg="The download keeps stopping. Check your connection and press Try again; it will carry on where it stopped"
        if [ "$total" -gt 0 ]; then msg="$msg ($(human "$have") of $(human "$total") are already downloaded)."; else msg="$msg."; fi
    else
        msg="The download could not get going. Check your connection and press Try again."
    fi
    msg="$msg

$T_WRONG $(no_paths "$why")."
    echo "notice: $msg" | tr '\n' ' '; echo
    if [ "${UA_RETRY_AUTO:-}" = again ] || [ "${UA_RETRY_AUTO:-0}" -gt 0 ] 2>/dev/null; then
        case "${UA_RETRY_AUTO}" in again|1) UA_RETRY_AUTO="" ;; *) UA_RETRY_AUTO=$((UA_RETRY_AUTO - 1)) ;; esac; b="$T_BTN_AGAIN"
    elif [ -n "${UA_NOTICE_AUTO:-}" ]; then b="$UA_NOTICE_AUTO"
    else b="$(ask "$msg" "$T_BTN_AGAIN" "Not now" "$T_BTN_HELP" "$T_BTN_AGAIN")"; fi
    case "$b" in "$T_BTN_AGAIN"|again) DL_AGAIN=again ;; help|"$T_BTN_HELP") DL_AGAIN=help ;; *) DL_AGAIN=later ;; esac
    echo "again: $DL_AGAIN"
}

# ======================================================================== Get the game
# game_valid <dir>: the folder holds the original game's DATA and LEVELS with the key files (any letter case)
game_valid() {
    local d="$1" data levels
    data="$(find "$d" -maxdepth 1 -type d -iname DATA | head -1)"; levels="$(find "$d" -maxdepth 1 -type d -iname LEVELS | head -1)"
    [ -n "$data" ] && [ -n "$levels" ] || return 1
    [ -n "$(find "$data" -maxdepth 1 -type f -iname world.ini | head -1)" ] || return 1
    for s in SET1 SCRIPTS SOUNDS; do [ -n "$(find "$data" -maxdepth 1 -type d -iname $s | head -1)" ] || return 1; done
    local single; single="$(find "$levels" -maxdepth 1 -type d -iname SINGLE | head -1)"
    [ -n "$single" ] && [ "$(find "$single" -type f | head -20 | wc -l)" -ge 10 ]
}

# game_broken <why> [cause]: clean up, say what really went wrong, offer the one useful step. cause = link (the download
# link or the file on the server; the default), damaged (the download does not unpack), local (UA Reforged could not
# write its folder) or space (<need bytes> follows: not enough free disk space).
# Returns 2 (Get help: the help page opened, the launcher stops), 3 (choose a folder instead), 4 (Try again) or
# 1 (Quit / closed: back to the choices).
game_broken() {
    local why="$1" cause="${2:-link}" need="${3:-0}" b="${UA_NOTICE_AUTO:-}" msg url
    # the download stays on trouble with this computer (disk space, a folder that cannot be written): Try again uses it
    case "$cause" in space|local|unpack) rm -rf "$GAME_DL/unpack" ;; *) rm -rf "$GAME_DL" ;; esac
    dl_ui_close
    echo "get the game: broken ($cause) - $why"
    stats_error game_download_failed "${ST_DETAIL:-}"
    case "$cause" in
        damaged) msg="$T_ERR_DAMAGED_GAME" ;;
        local) msg="$T_ERR_LOCAL_GAME" ;;
        unpack) msg="$T_ERR_UNPACK_GAME" ;;
        space) msg="$(tsub "$T_ERR_SPACE_GAME" NEED "$(human "$need")" FREE "$(human "$(free_bytes "$SUPPORT")")")" ;;
        *) msg="$T_ERR_LINK_GAME" ;;
    esac
    msg="$msg

$T_WRONG $(no_paths "$why")."
    echo "notice: $msg" | tr '\n' ' '; echo
    if [ "$cause" = link ]; then
        url="${L_HELP:-https://uareforged.pages.dev/downloads/#nogame-h}"
        [ -n "$b" ] || b="$(ask "$msg" "$T_BTN_HELP" "$T_BTN_FOLDER" "$T_BTN_HELP")"
    else
        url="$(support_url)"
        [ -n "$b" ] || b="$(ask "$msg" "$T_BTN_AGAIN" "$T_BTN_HELP" "$T_BTN_QUIT" "$T_BTN_AGAIN")"
    fi
    case "$b" in
        folder|"$T_BTN_FOLDER") return 3 ;;
        again|"$T_BTN_AGAIN") return 4 ;;
        help|"$T_BTN_HELP") open_help "$url"; return 2 ;;
    esac
    [ "$cause" = link ] && { open_help "$url"; return 2; }   # (as before: closing it still shows the help page)
    return 1
}

# game_get: prints nothing; on success sets GAME. returns 0 ok, 1 cancelled (back to the choices),
# 2 help page opened (stop), 3 choose a folder instead
game_get() {
    [ -n "${LINKS_DONE:-}" ] || links_load
    local url="$L_GAME_URL" min="${L_GAME_MIN:-100000000}" max="${L_GAME_MAX:-5000000000}"
    # "Download and play" is the consent; on its own game_get asks here
    if [ -z "${UA_GAME_AUTO:-}" ] && [ -z "$SETUP_ON" ] && [ -z "${UA_SETUP_AUTO:-}" ]; then
        local note="$T_FREE_LINE

UA Reforged downloads the original 1998 game with its Metropolis Dawn add-on (about $(game_size)) and saves it in its own folder. $T_SETUP_CREDIT"
        [ -n "$L_MESSAGE" ] && note="$note

$L_MESSAGE"
        [ "$(ask "$note" "Download" "Cancel" "Download")" = "Download" ] || return 1
    fi
    DL_DIR="$GAME_DL"; mkdir -p "$DL_DIR" || { game_broken "UA Reforged's folder could not be written" local; return $?; }
    short_of "$SUPPORT" "$(game_need)" && { game_broken "there is not enough free disk space (it needs about $(human "$(game_need)"))" space "$(game_need)"; return $?; }
    local f="$DL_DIR/openua-package.zip" rc
    while :; do
        dl_ui_start "Urban Assault"
        if ! dl_precheck "$url" "$min" "$max" 0; then
            if [ "$PC_NET" != 1 ]; then
                case "$PC_WHY" in "$why_space") game_broken "$PC_WHY" space "$(game_need)" ;; "$why_perm"|"$why_save") game_broken "$PC_WHY" local ;; *) game_broken "$PC_WHY" ;; esac
                return $?
            fi
            DL_WHY="$PC_WHY"
        else
            # a complete download kept from a try that was stopped while unpacking
            if [ "$PC_SIZE" -gt 0 ] && [ "$(fsize "$f")" = "$PC_SIZE" ]; then echo "get the game: the download is already here"; break; fi
            DL_WHAT="Downloading the game"; DL_BASE=0; DL_TOTAL="$PC_SIZE"; DL_MAXSIZE="$max"
            dl_fetch "$url" "$f" "$PC_SIZE"; rc=$?; DL_MAXSIZE=""
            if [ $rc -eq 130 ]; then dl_ui_close; echo "get the game: cancelled (the partial download stays for next time)"; return 1; fi
            [ $rc -eq 0 ] && break
            if [ "$DL_NET" != 1 ]; then
                case "$DL_WHY" in
                    "$why_space") game_broken "$DL_WHY" space "$(game_need)" ;;
                    *"could not be created"*|*"could not be put in place"*|"$why_perm"|"$why_save") game_broken "$DL_WHY" local ;;
                    *) game_broken "$DL_WHY" ;;
                esac
                return $?
            fi
        fi
        # the connection keeps failing: Try again carries on where it stopped
        dl_again "$DL_WHY" "$(fsize "$(dl_part "$f")")" "${PC_SIZE:-0}" game_download_failed
        case "$DL_AGAIN" in
            again) ;;
            help) open_help "${L_HELP:-https://uareforged.pages.dev/downloads/#nogame-h}"; return 2 ;;
            *) echo "get the game: not now (the partial download stays for next time)"; return 1 ;;
        esac
    done
    local got; got=$(fsize "$f")
    [ "$got" -ge "$min" ] || { game_broken "the downloaded file is far too small ($(human $got))"; return $?; }
    dl_status 92 "Unpacking the game..."
    rm -rf "$DL_DIR/unpack"; mkdir -p "$DL_DIR/unpack"
    LC_ALL=C unzip_to "$f" "$DL_DIR/unpack" </dev/null >"$DL_DIR/unpack.err" 2>&1 &
    dl_wait $!; rc=$?
    if [ $rc -eq 130 ]; then rm -rf "$DL_DIR/unpack"; dl_ui_close; echo "get the game: cancelled while unpacking (the download stays)"; return 1; fi
    if [ $rc -ne 0 ]; then
        unpack_why "$DL_DIR/unpack" "$DL_DIR/unpack.err" "$f"
        case "$UW" in
            space) game_broken "$why_space" space "$(game_need)" ;;
            local) game_broken "the game could not be unpacked into UA Reforged's folder" local ;;
            damaged) game_broken "the downloaded file is damaged (it does not unpack)" damaged ;;
            *) game_broken "the game could not be unpacked on this computer" unpack ;;
        esac
        return $?
    fi
    local root="" d
    while IFS= read -r d; do
        d="$(dirname "$d")"; game_valid "$d" && { root="$d"; break; }
    done < <(find "$DL_DIR/unpack" -maxdepth 4 -type d -iname DATA)
    [ -n "$root" ] || { game_broken "the download has no complete DATA and LEVELS folders"; return $?; }
    dl_status 98 "Setting up..."
    local rel="${root#"$DL_DIR/unpack"}"
    rm -rf "$GAME_ORIG"; mv "$DL_DIR/unpack" "$GAME_ORIG" || { game_broken "the game folder could not be created" local; return $?; }
    GAME="$GAME_ORIG$rel"
    dl_status 100 done; [ -n "$SETUP_ON" ] || sleep 1; dl_ui_end; rm -rf "$GAME_DL"
    echo "get the game: installed in $GAME"
    return 0
}

# ======================================================================== Reforge pack
# pack_broken <why> [code [number]]: say what really went wrong (from the why: disk space, a damaged download, a folder
# that could not be written, another copy running, else the link), offer Get help; the game always starts (1998 look).
# [code [number]] for the stats. PB_NEED = the bytes a disk-space problem needed.
pack_broken() {
    local why="$1" b="${UA_NOTICE_AUTO:-}" msg url cause
    case "$why" in
        *"not enough free disk space"*) cause=space ;;
        *damaged*|*"does not unpack"*|*"not a Reforge pack"*|*"did not check out"*) cause=damaged ;;
        *"could not be created"*|*"could not be replaced"*|*"could not be put in place"*|*"could not be written"*|*"could not be saved"*) cause=local ;;
        *"could not be unpacked on this computer"*) cause=unpack ;;
        *"another copy"*) cause=busy ;;
        *) cause=link ;;
    esac
    # the downloaded parts stay unless they are the trouble (damaged, or the link / the file on the server changed)
    case "$cause" in damaged|link) rm -rf "$PACK_DL" ;; *) rm -rf "$PACK_DL/unpack" ;; esac
    [ "$cause" = space ] && [ -z "${PB_NEED:-}" ] && PB_NEED="$(pack_need)"
    dl_ui_close
    echo "reforge pack: broken ($cause) - $why"
    stats_error "${2:-pack_download_failed}" "${3:-${ST_DETAIL:-}}"
    url="$(support_url)"
    case "$cause" in
        space) msg="$(tsub "$T_ERR_SPACE_PACK" NEED "$(human "${PB_NEED:-0}")" FREE "$(human "$(free_bytes "$SUPPORT")")")" ;;
        damaged) msg="$T_ERR_DAMAGED_PACK" ;;
        local) msg="$T_ERR_LOCAL_PACK" ;;
        unpack) msg="$T_ERR_UNPACK_PACK" ;;
        busy) msg="$T_ERR_BUSY_PACK" ;;
        *) msg="$T_ERR_LINK_PACK"; url="${L_PACK_HELP:-https://uareforged.pages.dev/downloads/#install-h}" ;;
    esac
    msg="$msg

$T_WRONG $(no_paths "$why")."
    echo "notice: $msg" | tr '\n' ' '; echo
    [ -n "$b" ] || b="$(ask "$msg" "$T_BTN_HELP" "Try again later" "$T_BTN_HELP")"
    case "$b" in help|"$T_BTN_HELP") open_help "$url" ;; esac
    return 1
}

pack_total() { local t=0 n b s; while IFS="$(printf '\t')" read -r n b s; do t=$((t + b)); done <<< "$L_PACK_PARTS"; echo $t; }
# pack_reusable: bytes of the pack already here that the next download really uses: checked parts, the partial download
# of a part made for this very file (size + SHA-256), and an older app's stopped part (it is carried on)
pack_reusable() {
    local t=0 name bytes sum p s
    while IFS="$(printf '\t')" read -r name bytes sum; do
        [ -n "$name" ] || continue
        if [ -f "$PACK_DL/$name.ok" ] && [ -f "$PACK_DL/$name" ]; then t=$((t + bytes)); continue; fi
        p="$(dl_part "$PACK_DL/$name")"
        if [ -f "$p" ] && case "$(cat "$p.id" 2>/dev/null)" in "bytes=$bytes sha256=$sum "*) true ;; *) false ;; esac; then
            s=$(fsize "$p"); [ "$s" -le "$bytes" ] && t=$((t + s))
        elif [ -f "$PACK_DL/$name" ] && [ ! -f "$PACK_DL/$name.ok" ]; then
            s=$(fsize "$PACK_DL/$name"); [ "$s" -le "$bytes" ] && t=$((t + s))
        fi
    done <<< "$L_PACK_PARTS"
    echo $t
}
# pack_need: the free space the pack still needs to download and install (2.8 x its download, less what is reusable);
# the setup's check and the pack download use this same figure
pack_need() { local n=$(( $(pack_total) * 28 / 10 - $(pack_reusable) )); [ $n -lt 0 ] && n=0; echo $n; }
# game_need: the free space the game download needs (the zip and the unpacked game; less when the zip is here already)
game_need() { local z="$SUPPORT/game-download/openua-package.zip"; [ -f "$z" ] && [ "$(fsize "$z")" -gt 100000000 ] && { echo 1100000000; return; }; echo 1500000000; }

# pack_fail <why> <1 = the connection>: the connection kept failing -> 75 (pack_get offers Try again; the parts stay),
# else the notice (pack_broken)
pack_fail() { if [ "${2:-0}" = 1 ]; then PACK_WHY="$1"; dl_ui_close; return 75; fi; pack_broken "$1"; }
pack_have() { # bytes of the pack already here: checked parts + partial downloads (also an older version's partial part)
    local t=0 name bytes sum
    while IFS="$(printf '\t')" read -r name bytes sum; do
        [ -n "$name" ] || continue
        if [ -f "$PACK_DL/$name.ok" ] && [ -f "$PACK_DL/$name" ]; then t=$((t + bytes))
        else t=$((t + $(fsize "$(dl_part "$PACK_DL/$name")") + $(fsize "$PACK_DL/$name"))); fi
    done <<< "$L_PACK_PARTS"
    echo "$t"
}

# pack_label: the downloaded pack's own version: the version in its part names (links.json can serve a newer pack than
# this app knows), else the built-in label
pack_label() {
    local n b; n="$(printf '%s\n' "$L_PACK_PARTS" | head -1 | cut -f1)"; b="$(conf version | head -1)"
    if [[ "$n" =~ ^UA-Reforged-pack-([0-9]{1,6}(\.[0-9]{1,6}){1,3})-[0-9]+of[0-9]+\.zip$ ]] && [ "${b%% *}" != "${BASH_REMATCH[1]}" ]; then
        echo "${BASH_REMATCH[1]}"
    else echo "$b"; fi
}
pack_download() {
    local total done_b=0 name bytes sum f p rc part=0
    total=$(pack_total); ST_DETAIL=""
    DL_DIR="$PACK_DL"; mkdir -p "$DL_DIR" || return 1
    local need; need="$(pack_need)"
    if short_of "$SUPPORT" "$need"; then
        PB_NEED=$need; pack_broken "there is not enough free disk space (it needs about $(human "$need"))"; return 1
    fi
    dl_ui_start "Reforge pack"
    # 1. check every link first, then download every part (checked by size + SHA-256; a checked part is not fetched again)
    while IFS="$(printf '\t')" read -r name bytes sum; do
        [ -f "$DL_DIR/$name.ok" ] && continue
        dl_precheck "$L_PACK_URL$name" 0 0 "$bytes" || { pack_fail "$PC_WHY" "$PC_NET"; return $?; }
    done <<< "$L_PACK_PARTS"
    while IFS="$(printf '\t')" read -r name bytes sum; do
        f="$DL_DIR/$name"; part=$((part + 1))
        if [ -f "$f.ok" ] && [ -f "$f" ]; then done_b=$((done_b + bytes)); continue; fi
        echo "reforge pack: downloading $L_PACK_URL$name"
        dl_precheck "$L_PACK_URL$name" 0 0 "$bytes" >/dev/null || { pack_fail "$PC_WHY" "$PC_NET"; return $?; }
        # a part an older version of the app stopped (it kept it in this folder) carries on from here
        p="$(dl_part "$f")"
        if [ -f "$f" ] && [ ! -f "$p" ] && [ "$(fsize "$f")" -le "$bytes" ] && mkdir -p "$DL_PARTS"; then
            mv "$f" "$p" && dl_part_id "$bytes" "$sum" > "$p.id"
        fi
        rm -f "$f" "$f.ok"
        DL_WHAT="Downloading the Reforge pack"; DL_BASE=$done_b; DL_TOTAL=$total
        dl_fetch "$L_PACK_URL$name" "$f" "$bytes" "$sum"; rc=$?
        [ $rc -eq 130 ] && { dl_ui_close; return 130; }
        if [ $rc -ne 0 ]; then
            [ "$DL_BADSUM" = 1 ] && { pack_broken "$DL_WHY" pack_checksum_mismatch $part; return 1; }
            [ "$DL_WHY" = "$why_space" ] && PB_NEED="$(pack_need)"
            pack_fail "$DL_WHY" "$DL_NET"; return $?
        fi
        if ! { : > "$f.ok"; } 2>/dev/null; then
            # (the part itself is checked and stays; only its mark could not be written)
            case "$(local_why "$DL_DIR")" in space) pack_broken "$why_space" ;; *) pack_broken "$why_perm" ;; esac
            return 1
        fi
        done_b=$((done_b + bytes))
    done <<< "$L_PACK_PARTS"
    # 2. unpack next to the download, rebuild the shared files and check them, then move into place
    dl_status 91 "Unpacking..."
    rm -rf "$DL_DIR/unpack"; mkdir -p "$DL_DIR/unpack"
    while IFS="$(printf '\t')" read -r name bytes sum; do
        LC_ALL=C unzip_to "$DL_DIR/$name" "$DL_DIR/unpack" </dev/null >"$DL_DIR/unpack.err" 2>&1 &
        dl_wait $!; rc=$?
        [ $rc -eq 130 ] && { rm -rf "$DL_DIR/unpack"; dl_ui_close; return 130; }
        if [ $rc -ne 0 ]; then
            unpack_why "$DL_DIR/unpack" "$DL_DIR/unpack.err" "$DL_DIR/$name"
            case "$UW" in
                space) rm -rf "$DL_DIR/unpack"; PB_NEED="$(pack_need)"; pack_broken "$why_space" ;;
                local) pack_broken "$why_perm (while unpacking the pack)" ;;
                damaged) pack_broken "a downloaded part does not unpack ($name)" ;;
                *) pack_broken "the pack could not be unpacked on this computer" ;;
            esac
            return 1
        fi
    done <<< "$L_PACK_PARTS"
    local new="$DL_DIR/unpack/reforge-pack"
    [ -f "$new/install-links.sh" ] || { pack_broken "the download is not a Reforge pack"; return 1; }
    dl_status 95 "Setting up the pack (about a minute)..."
    LC_ALL=C PATH="$SHIM:$PATH" /bin/sh "$new/install-links.sh" --verify </dev/null 2>"$DL_DIR/links.err" &
    dl_wait $!; rc=$?
    [ $rc -eq 130 ] && { rm -rf "$DL_DIR/unpack"; dl_ui_close; return 130; }
    if [ $rc -ne 0 ]; then
        # install-links.sh says "could not create" when it cannot write a link or copy (the disk, not the pack) and
        # "checksum mismatch" / "missing in the pack" when a file is wrong; only that deletes the download
        if grep -qiE 'could not create|no space left|disk quota|permission denied|read-only file system|cannot create' "$DL_DIR/links.err" 2>/dev/null; then
            case "$(local_why "$new")" in space) pack_broken "$why_space" ;; *) pack_broken "$why_perm (while setting up the pack)" ;; esac
        elif grep -qE 'checksum mismatch|missing in the pack|LINKS.tsv not found' "$DL_DIR/links.err" 2>/dev/null; then
            pack_broken "the pack's files did not check out"
        else
            pack_broken "the pack could not be unpacked on this computer"
        fi
        return 1
    fi
    [ -f "$new/PACK-VERSION" ] || pack_label > "$new/PACK-VERSION"
    pp_use_ex || { pack_broken "another copy of UA Reforged is running"; return 1; }
    if [ -e "$PACK" ]; then rm -rf "$PACK.old"; mv "$PACK" "$PACK.old" || { pp_use_sh; pack_broken "the old pack folder could not be replaced"; return 1; }; fi
    mv "$new" "$PACK" || { pp_use_sh; pack_broken "the pack folder could not be created"; return 1; }
    rm -rf "$PACK.old"; pp_use_sh
    dl_status 100 done; [ -n "$SETUP_ON" ] || sleep 1; dl_ui_end; rm -rf "$PACK_DL"
    echo "reforge pack: installed $(cat "$PACK/PACK-VERSION" 2>/dev/null)"
    return 0
}

# Offer the pack when none is installed. Never fatal: every failure starts the game with the 1998 look.
pack_offer() {
    [ -d "$PACK/hd-models" ] && return 0
    [ -n "$PP_WRITER" ] || return 0   # another copy holds the pack (or it is being switched): no offer this start
    [ -n "$PACK_ASKED" ] && return 0
    [ -f "$DL_CONF" ] || return 0
    [ -f "$PACK_OFF" ] && [ -z "${UA_PACK_AUTO:-}" ] && return 0
    [ -n "${LINKS_DONE:-}" ] || links_load
    case "$L_PACK_URL" in ''|*PACK-URL-NOT-SET*) echo "reforge pack: none installed; this build has no download address"; return 0 ;; esac
    local total have=0 name bytes sum
    total=$(pack_total)
    have=$(pack_have)
    local answer="${UA_PACK_AUTO:-}"
    if [ -z "$answer" ]; then
        local msg verb="Download"
        if [ "$have" -gt 0 ]; then
            msg="The Reforge pack download stopped at $(human $have) of $(human $total). Resume it now?"; verb="Resume download"
        else
            msg="Download the Reforge pack ($(human $total))? It adds the new look: remastered units, buildings and skies, HD textures, restored videos and sharp menus. Without it the game keeps its 1998 look."
        fi
        msg="$msg

It is saved in UA Reforged's own folder ($(pack_disk) once installed). Your Urban Assault folder is not changed."
        case "$(ask "$msg" "$verb" "Don't ask again" "Not now" "$verb")" in
            "Don't ask again") : > "$PACK_OFF"; echo "reforge pack: offer turned off"; return 0 ;;
            "$verb") answer=yes ;;
            *) answer=no ;;
        esac
    fi
    [ "$answer" = yes ] || { echo "reforge pack: not now"; return 0; }
    pack_get; return 0
}
# pack_get: download + install now (the offer, the launcher's "Get the Reforge pack", or "Download and play")
pack_get() {
    PACK_ASKED=1
    if [ -z "$PP_WRITER" ]; then
        echo "reforge pack: another copy of UA Reforged holds the pack; not now"
        [ -n "${UA_PACK_AUTO:-}${UA_SETUP_AUTO:-}${UA_PLAY_AUTO:-}${UA_GAME_AUTO:-}" ] || ask "Another copy of UA Reforged is running, so the Reforge pack can't be installed right now. Close it and start UA Reforged again." "OK" "OK" >/dev/null
        return 1
    fi
    rm -f "$PACK_OFF"
    local rc
    while :; do
        pack_download; rc=$?
        [ $rc -eq 75 ] || break
        # the connection keeps failing: Try again carries on where it stopped
        dl_again "$PACK_WHY" "$(pack_have)" "$(pack_total)" pack_download_failed; rc=1
        case "$DL_AGAIN" in
            again) continue ;;
            help) open_help "${L_PACK_HELP:-https://uareforged.pages.dev/downloads/#install-h}" ;;
        esac
        echo "reforge pack: not now (the partial download stays for next time)"; break
    done
    case $rc in
        0) ;;
        130) echo "reforge pack: download cancelled (the parts stay for a resume)"
             [ -z "${UA_PACK_AUTO:-}${UA_SETUP_AUTO:-}${UA_PLAY_AUTO:-}${UA_GAME_AUTO:-}" ] && ask "Download stopped. The game starts with the 1998 look; next time UA Reforged offers to resume the download." "OK" "OK" >/dev/null ;;
        *) echo "reforge pack: not installed (1998 look)" ;;
    esac
    return $rc
}

# ======================================================================== Reforge pack updates (small signed patches)
# links.json "pack_patches" lists small updates of an installed pack, each from one pack version to the next: a zip with
# only the files that changed (files/<path>) and PATCH.tsv, plus a manifest signed with the UA Reforged update key (the
# same key and check as the one-click update; its first line keeps the two kinds apart) that names the zip's size +
# SHA-256 and the SHA-256 of the MANIFEST.tsv of the pack it starts from and of the pack it makes.
#
# The live pack is never changed. The new version is built next to it in reforge-pack.next (every unchanged file a hard
# link of the live one, a copy where the disk has no hard links; every changed file from the patch), then the WHOLE new
# folder is checked against the signed target: its MANIFEST.tsv must have the signed SHA-256, and every file must have
# the size and SHA-256 that MANIFEST.tsv (or PATCH.tsv, for the top-level files) gives, with no file more or less. Only
# then two renames switch it in: reforge-pack -> reforge-pack.prev, reforge-pack.next -> reforge-pack, with a small
# flushed marker (reforge-pack.switch) before and after. If an unchanged file of the installed pack does not check out,
# nothing is switched, the new folder is deleted and that version is not offered again.
# Recovery at start (idempotent): no reforge-pack -> the checked .next (marker says so) or else .prev goes back in place;
# reforge-pack + .prev -> .prev is deleted; a stale .next is deleted.
# Locks (released by the system when the launcher ends, also after a crash): reforge-pack.use.lock is held shared by
# every launcher for its whole run (the game inherits it); reforge-pack.update.lock is taken by one launcher at a time
# for repair, full install, link repair and updates. Changing reforge-pack itself (the switch, a repair) needs the use
# lock exclusively, so it never happens while another copy plays; a busy lock skips that work for this start.
# Test runs: UA_PACKPATCH_AUTO=update|later|skip answers the question; UA_PACKPATCH_CRASH=download|copy|clone|apply|
# verify|marker|prev|switch|switched|cleanup stops the launcher at that point (fault tests).
PP_DL="$SUPPORT/pack-patch-download"
PP_SKIP="$SUPPORT/pack-patch-skip.txt"
PP_FAILED="$SUPPORT/pack-patch-failed.txt"
PACK_NEXT="$PACK.next"; PACK_PREV="$PACK.prev"; PACK_TMP="$PACK.tmp"; PACK_SW="$PACK.switch"
PP_USE_LOCK="$PACK.use.lock"; PP_UPDATE_LOCK="$PACK.update.lock"
PP_WRITER=""; PP_USE=""; PP_UNSAFE=""
PP_OSSL=openssl
pp_sha_in() { sha256sum | cut -d' ' -f1; }
# pp_sync <path>...: those files and folders flushed to the disk (fsync, coreutils 8.24+), not the whole system
pp_sync() { [ $# -gt 0 ] || return 0; sync -- "$@" 2>/dev/null; }
pp_sync_tree() { sync -f "$1" 2>/dev/null; }   # the file system that holds the new pack (syncfs)
# 0 = done, 1 = busy (another process holds it), 2 = this disk cannot lock (or no flock)
pp_flock() {
    command -v flock >/dev/null 2>&1 || return 2
    local rc; case "$2" in sh) flock -n -E 75 -s "$1" ;; ex) flock -n -E 75 -x "$1" ;; un) flock -u "$1" ;; esac 2>/dev/null; rc=$?
    case $rc in 0) return 0 ;; 75) return 1 ;; *) return 2 ;; esac
}
pp_clone() { # every file a hard link (a copy where that fails); links and linked folders are not followed
    python3 -I -c 'import os, shutil, sys
src, dst = sys.argv[1], sys.argv[2]
for root, dirs, files in os.walk(src):
    rel = os.path.relpath(root, src); d = dst if rel == "." else os.path.join(dst, rel)
    os.makedirs(d, exist_ok=True)
    for n in files:
        s = os.path.join(root, n)
        if os.path.islink(s): continue
        try: os.link(s, os.path.join(d, n))
        except OSError: shutil.copyfile(s, os.path.join(d, n))' "$1" "$2"
}
pp_hashes() { tr '\n' '\0' | xargs -0 sha256sum 2>/dev/null | awk '{ h = $1; sub(/^[^ ]+  /, ""); print $0 "\t" h }'; }
pp_inodes() { tr '\n' '\0' | xargs -0 stat -c "%i$(printf '\t')%n" 2>/dev/null; }
# pp_zip_list <zip>: "kind<TAB>size<TAB>name" per entry (kind - file, d folder, l link, x anything odd)
pp_zip_list() {
    python3 -I -c 'import stat, sys, zipfile
for i in zipfile.ZipFile(sys.argv[1]).infolist():
    m = i.external_attr >> 16
    k = "l" if stat.S_ISLNK(m) else ("d" if i.is_dir() else ("-" if (m == 0 or stat.S_ISREG(m)) else "x"))
    if any(c in i.filename for c in "\t\n\r"): k = "x"
    print("%s\t%d\t%s" % (k, i.file_size, i.filename))' "$1"
}
pp_zip_cat() { python3 -I -c 'import shutil, sys, zipfile; shutil.copyfileobj(zipfile.ZipFile(sys.argv[1]).open(sys.argv[2]), sys.stdout.buffer, 65536)' "$1" "$2"; }
pp_free() { local k; k=$(df -Pk "$1" 2>/dev/null | awk 'NR == 2 { print $4 }'); echo "$(( ${k:-0} * 1024 ))"; }
# pp_links_to_redo <dir>: of the "link<TAB>target" lines on stdin, those whose link is missing or not the same file as
# its target (stat in one go)
pp_links_to_redo() {
    local dir="$1" in; in="$(cat)"; [ -n "$in" ] || return 0
    { printf '%s\n' "$in" | cut -f1; printf '%s\n' "$in" | cut -f2; } | sort -u | (cd "$dir" && pp_inodes) > "$PACK_TMP/inodes"
    printf '%s\n' "$in" | awk -F'\t' 'NR == FNR { ino[$2] = $1; next } { if (!($1 in ino) || !($2 in ino) || ino[$1] != ino[$2]) print }' "$PACK_TMP/inodes" -
}
pack_version() {
    local v; v="$(head -1 "$PACK/PACK-VERSION" 2>/dev/null)"; v="${v%% *}"
    [[ "$v" =~ ^[0-9]{1,6}(\.[0-9]{1,6}){1,3}$ ]] && printf '%s' "$v"
    return 0
}
pp_is_sha() { [[ "$1" =~ ^[0-9a-f]{64}$ ]]; }
# pp_name_ok <path>: a plain relative path every system stores the same way: letters, digits, . _ -, no "."/".." part,
# no hidden part, no part ending in "." (Windows drops it), no Windows device name (CON, PRN, AUX, NUL, COM1-9, LPT1-9,
# with any extension), at most 240 characters
pp_name_ok() {
    [ ${#1} -le 240 ] && [[ "$1" =~ ^[A-Za-z0-9_-][A-Za-z0-9._-]*(/[A-Za-z0-9_-][A-Za-z0-9._-]*)*$ ]] || return 1
    printf '%s\n' "$1" | tr '/' '\n' | awk '{ b = tolower($0); sub(/\..*/, "", b) } /\.$/ || b ~ /^(con|prn|aux|nul|com[1-9]|lpt[1-9])$/ { bad = 1 } END { exit bad }'
}
# ---- locks (flock on two lock files; the system releases them when the launcher and the game have ended)
pack_locks_open() {
    [ -d "$SUPPORT" ] || return 0
    exec 7>>"$PP_USE_LOCK" 8>>"$PP_UPDATE_LOCK" 2>/dev/null || { echo "pack: no lock files; no pack changes this start"; return 0; }
    local i=0 rc
    while :; do
        pp_flock 7 sh; rc=$?
        [ $rc = 0 ] && { PP_USE=sh; break; }
        if [ $rc = 2 ]; then PP_USE=none; PP_WRITER=1; echo "pack: this disk cannot lock files; one copy of UA Reforged at a time, please"; pack_recover; return 0; fi
        i=$((i + 1)); [ $i -ge 25 ] && break; sleep 0.2
    done
    if [ -z "$PP_USE" ]; then PP_UNSAFE=1; echo "pack: another copy of UA Reforged is switching the pack; not used this start"; return 0; fi
    pp_flock 8 ex && PP_WRITER=1
    [ -n "$PP_WRITER" ] || echo "pack: another copy of UA Reforged is updating or repairing the pack; no pack changes this start"
    [ -n "$PP_WRITER" ] && pack_recover
    return 0
}
pp_use_ex() { # the use lock exclusively (no other copy plays); else back to shared and 1
    [ "$PP_USE" = ex ] || [ "$PP_USE" = none ] && return 0
    [ -n "$PP_WRITER" ] || return 1
    pp_flock 7 un; if pp_flock 7 ex; then PP_USE=ex; return 0; fi
    pp_flock 7 sh; PP_USE=sh; return 1
}
pp_use_sh() { [ "$PP_USE" = ex ] && pp_flock 7 sh && PP_USE=sh; return 0; }
pack_locks_done() { # before the game: keep only the shared use lock (the game inherits it)
    pp_use_sh
    if [ -n "$PP_WRITER" ]; then pp_flock 8 un; exec 8>&- 2>/dev/null; PP_WRITER=""; fi
    return 0
}
pp_no_links() { # the pack folders are no symbolic links (the pack and its work folders, and no linked folder inside it)
    local p
    for p in "$SUPPORT" "$PACK" "$PACK_NEXT" "$PACK_PREV" "$PACK_TMP"; do [ -L "$p" ] && return 1; done
    if [ -d "$PACK" ]; then
        while IFS= read -r p; do [ -d "$p" ] && return 1; done < <(find "$PACK" -type l 2>/dev/null)
    fi
    return 0
}
# pp_write <file> <text>: written, flushed, renamed into place, folder flushed; 1 on any failure
pp_write() {
    printf '%s' "$2" > "$1.tmp" && [ "$(fsize "$1.tmp")" = "${#2}" ] && pp_sync "$1.tmp" && mv -f "$1.tmp" "$1" && pp_sync "$1" "$(dirname "$1")"
}
pp_crash() { [ "${UA_PACKPATCH_CRASH:-}" = "$1" ] && { echo "pack patch: test crash at $1"; kill -9 $$; }; return 0; }
# pack_recover: at start, by the launcher that holds the update lock. Finishes or undoes a switch, deletes leftovers.
pack_recover() {
    [ -e "$PACK_NEXT" ] || [ -e "$PACK_PREV" ] || [ -e "$PACK_SW" ] || [ -e "$PACK_TMP" ] || [ -L "$PACK_NEXT" ] || [ -L "$PACK_PREV" ] || return 0
    if ! pp_no_links; then PP_UNSAFE=1; echo "pack: a pack folder is a symbolic link; not touched, not used"; return 0; fi
    if ! pp_use_ex; then
        [ -d "$PACK" ] || PP_UNSAFE=1
        echo "pack: an unfinished pack update; finished once no other copy of UA Reforged runs"; return 0
    fi
    local st; st="$(head -1 "$PACK_SW" 2>/dev/null)"
    if [ ! -e "$PACK" ]; then
        if { [ "$st" = verified ] || [ "$st" = switched ]; } && [ -d "$PACK_NEXT" ] && mv "$PACK_NEXT" "$PACK"; then
            echo "pack: the checked new pack was put in place (an update was cut off during the switch)"
        elif [ -d "$PACK_PREV" ] && mv "$PACK_PREV" "$PACK"; then
            echo "pack: the previous pack was put back (an update was cut off during the switch)"
        fi
        pp_sync "$SUPPORT"
    fi
    if [ -d "$PACK" ] && [ -f "$PACK/MANIFEST.tsv" ]; then
        rm -rf "$PACK_PREV" "$PACK_NEXT" "$PACK_TMP" && rm -f "$PACK_SW" "$PACK_SW.tmp"
        echo "pack: leftovers of an earlier update removed"
    else
        PP_UNSAFE=1; echo "pack: no complete pack to put in place"
    fi
    pp_use_sh
}
# ---- the signed manifest (checked from memory: the bytes that are checked are the bytes that are read)
# pp_verify <from> <to> <name> <url> <bytes> <sha256> <manifest b64> <sig b64>: PP_BASE / PP_TARGET or 1 with PP_WHY
pp_verify() {
    local from="$1" to="$2" name="$3" url="$4" bytes="$5" sum="$6" man="$7" sig="$8" k ok=1 line key val n=0 seen=" " d
    local m_name="" m_from="" m_to="" m_bytes="" m_sha=""
    PP_WHY=""; PP_BASE=""; PP_TARGET=""
    d="$(mktemp -d "${TMPDIR:-/tmp}/ua-pp.XXXXXX")" || { PP_WHY="no temporary folder"; return 1; }
    printf '%s' "$sig" | $PP_OSSL base64 -d -A > "$d/sig" 2>/dev/null
    while IFS= read -r k; do
        [ -n "$k" ] || continue
        { echo '-----BEGIN PUBLIC KEY-----'; printf '%s\n' "$k" | fold -w 64; echo '-----END PUBLIC KEY-----'; } > "$d/key.pem"
        if printf '%s' "$man" | $PP_OSSL base64 -d -A 2>/dev/null | $PP_OSSL dgst -sha256 -verify "$d/key.pem" -signature "$d/sig" >/dev/null 2>&1; then ok=0; break; fi
    done < <(conf update_key; conf update_key_test)
    rm -rf "$d"
    [ $ok = 0 ] || { PP_WHY="the pack update's signature is not valid"; return 1; }
    while IFS= read -r line || [ -n "$line" ]; do
        n=$((n + 1))
        if [ $n = 1 ]; then [ "$line" = "UA Reforged pack patch 3" ] || { PP_WHY="the pack update's manifest is not readable"; return 1; }; continue; fi
        key="${line%%$'\t'*}"; val="${line#*$'\t'}"
        case "$seen" in *" $key "*) PP_WHY="the pack update's manifest is not readable"; return 1 ;; esac
        seen="$seen$key "
        case "$key" in name) m_name="$val" ;; from) m_from="$val" ;; to) m_to="$val" ;; bytes) m_bytes="$val" ;; sha256) m_sha="$val" ;;
            base_manifest) PP_BASE="$val" ;; target_manifest) PP_TARGET="$val" ;; esac
    done < <(printf '%s' "$man" | $PP_OSSL base64 -d -A 2>/dev/null)
    if [ "$m_name" != "$name" ] || [ "$m_from" != "$from" ] || [ "$m_to" != "$to" ] || [ "$m_bytes" != "$bytes" ] || [ "$m_sha" != "$sum" ]; then
        PP_WHY="the pack update does not match its signed manifest"; return 1
    fi
    pp_is_sha "$PP_BASE" && pp_is_sha "$PP_TARGET" || { PP_WHY="the pack update's manifest is not readable"; return 1; }
    [ "$(ver_cmp "$to" "$from")" = 1 ] || { PP_WHY="the pack update goes back to an older version"; return 1; }
    [ "${url##*/}" = "$name" ] || { PP_WHY="the pack update's address does not match its manifest"; return 1; }
    return 0
}
# pp_plan <installed MANIFEST.tsv SHA-256>: the chain of checked steps from it (PP_CHAIN lines "from to name url bytes sha
# base target"), PP_TO, PP_TOTAL; PP_KNOWN = the version whose target is the installed pack
pp_plan() {
    local cur="$1" step from to name url bytes sum man sig found failed
    failed="$(head -1 "$PP_FAILED" 2>/dev/null)"
    PP_CHAIN=""; PP_TO=""; PP_TOTAL=0; PP_KNOWN=""
    for step in 1 2 3 4 5 6 7 8; do
        found=""
        while IFS=$'\t' read -r from to name url bytes sum man sig; do
            [ -n "$from" ] || continue
            pp_verify "$from" "$to" "$name" "$url" "$bytes" "$sum" "$man" "$sig" || { echo "pack patch: $from -> $to refused - $PP_WHY"; continue; }
            [ $step = 1 ] && [ "$PP_TARGET" = "$cur" ] && PP_KNOWN="$to"
            [ "$to" = "$failed" ] && { echo "pack patch: $to did not check out on this computer before; not offered again"; continue; }
            if [ "$PP_BASE" = "$cur" ] && [ -z "$found" ]; then found="$from"$'\t'"$to"$'\t'"$name"$'\t'"$url"$'\t'"$bytes"$'\t'"$sum"$'\t'"$PP_BASE"$'\t'"$PP_TARGET"; fi
        done <<< "$L_PATCHES"
        [ -n "$found" ] || break
        PP_CHAIN="$PP_CHAIN$found"$'\n'; IFS=$'\t' read -r from to name url bytes sum man sig <<< "$found"
        PP_TO="$to"; PP_TOTAL=$((PP_TOTAL + bytes)); cur="$sig"
    done
    PP_CHAIN="${PP_CHAIN%$'\n'}"
    [ -n "$PP_CHAIN" ]
}
# ---- one step: 0 done, 130 cancelled, 75 the connection kept failing (the partial download stays), 1 refused or failed
# (PP_WHY; the live pack untouched), 3 another copy plays (not now), 4 the installed pack does not check out (not offered
# again)
pp_abort() { rm -rf "$PACK_NEXT" "$PACK_TMP"; PP_WHY="$1"; return "${2:-1}"; }
pp_apply_one() {
    local from="$1" to="$2" name="$3" url="$4" bytes="$5" sum="$6" base="$7" target="$8" f rc z P label="" n=0
    PP_WHY=""; DL_DIR="$PP_DL"; mkdir -p "$DL_DIR" || { PP_WHY="its download folder could not be created"; return 1; }
    [ "$(pp_free "$SUPPORT")" -lt "$((bytes * 2 + 1048576))" ] && { PP_WHY="there is not enough free disk space"; return 1; }
    pp_no_links || { PP_WHY="a pack folder is a symbolic link"; return 1; }
    # 1. the download: from its address only (no redirects, https), never past its signed size
    DL_NOREDIR=1; DL_STREAMCAP=1
    dl_precheck "$url" 0 0 "$bytes"; rc=$?
    if [ $rc -ne 0 ]; then DL_NOREDIR=""; DL_STREAMCAP=""; PP_WHY="$PC_WHY"; [ "$PC_NET" = 1 ] && return 75; return 1; fi
    f="$DL_DIR/$name"; DL_WHAT="Downloading the pack update"; DL_BASE=0; DL_TOTAL="$bytes"; DL_MAXSIZE="$bytes"
    dl_fetch "$url" "$f" "$bytes" "$sum"; rc=$?; DL_MAXSIZE=""; DL_NOREDIR=""; DL_STREAMCAP=""
    [ $rc -eq 130 ] && return 130
    if [ $rc -ne 0 ]; then PP_WHY="$DL_WHY"; [ "$DL_NET" = 1 ] && return 75; return 1; fi
    pp_crash download
    # 2. a private copy (a folder only this user can open); everything below reads this copy, checked here
    dl_status 91 "Checking the pack update..."
    rm -rf "$PACK_TMP" "$PACK_NEXT"; [ -e "$PACK_TMP" ] || [ -e "$PACK_NEXT" ] && { PP_WHY="old work folders could not be removed"; return 1; }
    (umask 077; mkdir "$PACK_TMP") && cp "$f" "$PACK_TMP/patch.zip" || pp_abort "the pack update could not be copied (is the disk full?)" || return
    z="$PACK_TMP/patch.zip"
    [ "$(fsize "$z")" = "$bytes" ] && [ "$(sha256 "$z")" = "$sum" ] || pp_abort "the downloaded file does not match its signature" || return
    rm -f "$f"
    pp_crash copy
    # 3. the zip: only PATCH.tsv and regular files under files/, nothing twice (letter case ignored), exact sizes
    local list; list="$(pp_zip_list "$z" 2>/dev/null)" || pp_abort "the pack update is not readable" || return
    [ -z "$(printf '%s\n' "$list" | awk -F'\t' '{ print tolower($3) }' | sort | uniq -d | head -1)" ] || pp_abort "the pack update is not readable" || return
    local k b a
    while IFS=$'\t' read -r k b a; do
        [ -n "$k$a" ] || continue
        case "$k" in
            d) local x="${a#files/}"; x="${x%/}"; [ "$a" = files/ ] || { [[ "$a" == files/*/ ]] && pp_name_ok "$x"; } || pp_abort "the pack update is not readable" || return ;;
            -) { [ "$a" = PATCH.tsv ] || { [[ "$a" == files/* ]] && pp_name_ok "${a#files/}"; }; } && [[ "$b" =~ ^[0-9]{1,11}$ ]] || pp_abort "the pack update is not readable" || return ;;
            *) pp_abort "the pack update holds a link or an odd entry"; return ;;
        esac
    done <<< "$list"
    P="$(pp_zip_cat "$z" PATCH.tsv 2>/dev/null | head -c 8388609)"
    [ ${#P} -le 8388608 ] && [ "${P%%$'\n'*}" = "UA Reforged pack patch 3" ] || pp_abort "the pack update is not readable" || return
    # 4. PATCH.tsv: one each of the version lines; "top" = every top-level file of the new pack, "put" = every file in
    # the zip; names portable and each once (letter case ignored)
    local meta=" " op c d e tops="" puts="" low seenp=" " seent=" " np=0 putb=0
    while IFS=$'\t' read -r op a b c d; do
        n=$((n + 1)); [ $n = 1 ] && continue
        [ -n "$op$a" ] || continue
        case "$op" in
            from|to|version|base_manifest|target_manifest)
                case "$meta" in *" $op "*) pp_abort "the pack update is not readable"; return ;; esac
                meta="$meta$op "; [ -z "$b" ] || { pp_abort "the pack update is not readable"; return; }
                case "$op" in
                    from) [ "$a" = "$from" ] ;; to) [ "$a" = "$to" ] ;; base_manifest) [ "$a" = "$base" ] ;; target_manifest) [ "$a" = "$target" ] ;;
                    version) [[ "$a" =~ ^[0-9.]+(\ \([0-9]{4}-[0-9]{2}-[0-9]{2}\))?$ ]] && [ "${a%% *}" = "$to" ] && label="$a" ;;
                esac || { pp_abort "the pack update is for another pack"; return; } ;;
            top|put)
                pp_name_ok "$a" && [[ "$b" =~ ^[0-9]{1,11}$ ]] && pp_is_sha "$c" && [ -z "$d" ] && [ "$a" != PACK-VERSION ] || { pp_abort "the pack update is not readable"; return; }
                low="$(printf '%s' "$a" | tr 'A-Z' 'a-z')"
                if [ "$op" = top ]; then
                    [[ "$a" != */* ]] || { pp_abort "the pack update is not readable"; return; }
                    case "$seent" in *" $low "*) pp_abort "the pack update names a file twice"; return ;; esac; seent="$seent$low "
                    tops="$tops$a"$'\t'"$b"$'\t'"$c"$'\n'
                else
                    case "$seenp" in *" $low "*) pp_abort "the pack update names a file twice"; return ;; esac; seenp="$seenp$low "
                    printf '%s\n' "$list" | awk -F'\t' -v n="files/$a" -v s="$b" '$1 == "-" && $3 == n && $2 == s { f = 1 } END { exit !f }' \
                        || { pp_abort "a file in the pack update is missing or the wrong size ($a)"; return; }
                    puts="$puts$a"$'\t'"$b"$'\t'"$c"$'\n'; np=$((np + 1)); putb=$((putb + b))
                fi ;;
            *) pp_abort "the pack update is not readable"; return ;;
        esac
    done <<< "$P"
    [ "$meta" = " from to version base_manifest target_manifest " ] || { pp_abort "the pack update is not readable"; return; }
    [ "$(printf '%s\n' "$list" | awk -F'\t' '$1 == "-"' | wc -l | tr -d ' ')" = "$((np + 1))" ] || { pp_abort "the pack update holds files it does not use"; return; }
    printf '%s' "$puts" | awk -F'\t' '$1 == "MANIFEST.tsv"' | grep -q . || { pp_abort "the pack update is not readable"; return; }
    # 5. the new MANIFEST.tsv (from the patch) must be the signed target; it lists every file of the new pack
    pp_zip_cat "$z" files/MANIFEST.tsv 2>/dev/null | head -c 67108865 > "$PACK_TMP/MANIFEST.tsv"
    [ "$(sha256 "$PACK_TMP/MANIFEST.tsv")" = "$target" ] || { pp_abort "the new MANIFEST.tsv does not match the signed pack"; return; }
    # rows: path bytes sha kind target; every name portable, each once (letter case ignored), links point at stored files
    awk -F'\t' 'NR == 1 { for (i = 1; i <= NF; i++) c[$i] = i; next }
        { st = $(c["stored"]); k = (st == "file") ? "file" : (substr(st, 1, 5) == "link:" ? "link" : "bad"); t = (k == "link") ? substr(st, 6) : "-"
          printf "%s\t%s\t%s\t%s\t%s\n", $(c["path"]), $(c["bytes"]), $(c["sha256"]), k, t }' "$PACK_TMP/MANIFEST.tsv" > "$PACK_TMP/rows" || { pp_abort "the new MANIFEST.tsv is not readable"; return; }
    printf '%s' "$tops" > "$PACK_TMP/tops"
    # (plain POSIX awk: no {n} repeats in its patterns, the mawk that Ubuntu and Debian ship does not know them)
    if ! awk -F'\t' -v topsf="$PACK_TMP/tops" '
        function okname(p,   n, i, a, b) { if (length(p) > 240 || p !~ /^[A-Za-z0-9_-][A-Za-z0-9._-]*(\/[A-Za-z0-9_-][A-Za-z0-9._-]*)*$/) return 0
            n = split(p, a, "/"); for (i = 1; i <= n; i++) { b = tolower(a[i]); if (a[i] ~ /\.$/) return 0; sub(/\..*/, "", b); if (b ~ /^(con|prn|aux|nul|com[1-9]|lpt[1-9])$/) return 0 } return 1 }
        BEGIN { while ((getline l < topsf) > 0) if (l != "") { split(l, f, "\t"); seen[tolower(f[1])] = 1 } }
        { if (!okname($1) || $1 !~ /\// || $2 !~ /^[0-9]+$/ || length($3) != 64 || $3 ~ /[^0-9a-f]/ || $4 == "bad") exit 1
          if (tolower($1) in seen) exit 1; seen[tolower($1)] = 1; kind[$1] = $4; tgt[$1] = $5 }
        END { for (p in kind) if (kind[p] == "link" && kind[tgt[p]] != "file") exit 1 }' "$PACK_TMP/rows"; then
        pp_abort "the new MANIFEST.tsv names a file twice or a file no system can hold"; return
    fi
    # 6. space and hard links: with hard links only the changed files take space, else the whole pack
    rm -rf "$PACK_NEXT"; mkdir "$PACK_NEXT" || { pp_abort "the pack's folder cannot be changed"; return; }
    local hl=0 need; ln "$PACK/MANIFEST.tsv" "$PACK_NEXT/.probe" 2>/dev/null && hl=1; rm -f "$PACK_NEXT/.probe"
    if [ $hl = 1 ]; then need=$((putb + 8388608)); else need=$(( $(awk -F'\t' '$4 == "file" { s += $2 } END { printf "%.0f", s }' "$PACK_TMP/rows") + putb + 8388608 )); fi
    [ "$(pp_free "$SUPPORT")" -lt "$need" ] && { pp_abort "there is not enough free disk space for the new pack ($(human "$need") needed)"; return; }
    # 7. build: the live pack cloned (hard links), files the new pack does not have removed, the changed files written
    # as new files (never into a link of a live file)
    dl_status 92 "Preparing the new pack..."
    pp_clone "$PACK" "$PACK_NEXT" || { pp_abort "the new pack could not be prepared (is the disk full?)"; return; }
    pp_crash clone
    (cd "$PACK_NEXT" && find . \( -type f -o -type l \) | sed 's#^\./##' | sort) > "$PACK_TMP/have"
    { cut -f1 "$PACK_TMP/rows"; printf '%s' "$tops" | cut -f1; } | grep . | sort > "$PACK_TMP/want"
    while IFS= read -r a; do rm -f "$PACK_NEXT/$a" || { pp_abort "the new pack could not be prepared"; return; }; done < <(comm -23 "$PACK_TMP/have" "$PACK_TMP/want")
    find "$PACK_NEXT" -type l -exec rm -f {} + 2>/dev/null
    dl_status 93 "Unpacking the pack update..."
    while IFS=$'\t' read -r a b c; do
        [ -n "$a" ] || continue
        rm -f "$PACK_NEXT/$a"; mkdir -p "$PACK_NEXT/$(dirname "$a")" || { pp_abort "the new pack could not be prepared"; return; }
        pp_zip_cat "$z" "files/$a" 2>/dev/null | head -c $((b + 1)) > "$PACK_NEXT/$a"
        [ "$(fsize "$PACK_NEXT/$a")" = "$b" ] && [ "$(sha256 "$PACK_NEXT/$a")" = "$c" ] || { pp_abort "the pack update does not unpack (a damaged file, or the disk is full)"; return; }
    done <<< "$puts"
    pp_crash apply
    # shared files: a hard link of their stored file (a copy where the disk has none)
    local lp lt
    while IFS=$'\t' read -r lp lt; do
        rm -f "$PACK_NEXT/$lp"; mkdir -p "$PACK_NEXT/$(dirname "$lp")"
        ln "$PACK_NEXT/$lt" "$PACK_NEXT/$lp" 2>/dev/null || cp "$PACK_NEXT/$lt" "$PACK_NEXT/$lp" || { pp_abort "the new pack could not be prepared"; return; }
    done < <(awk -F'\t' '$4 == "link" { print $1 "\t" $5 }' "$PACK_TMP/rows" | pp_links_to_redo "$PACK_NEXT")
    printf '%s\n' "$label" > "$PACK_NEXT/PACK-VERSION" || { pp_abort "the new pack could not be prepared"; return; }
    # 8. the whole new folder checked: every file once by SHA-256 (a shared file that is the same file as its stored file
    # counts as checked with it), no file more, none missing, no links
    dl_status 95 "Checking every file of the new pack..."
    { awk -F'\t' '$4 == "file" { print $1 "\t" $3 }' "$PACK_TMP/rows"; printf '%s' "$tops" | awk -F'\t' 'NF { print $1 "\t" $3 }'
      printf 'PACK-VERSION\t%s\n' "$(printf '%s\n' "$label" | pp_sha_in)"
      awk -F'\t' '$4 == "link" { print $1 "\t" $5 }' "$PACK_TMP/rows" | pp_links_to_redo "$PACK_NEXT" | while IFS=$'\t' read -r lp lt; do
          printf '%s\t%s\n' "$lp" "$(awk -F'\t' -v t="$lt" '$1 == t { print $3; exit }' "$PACK_TMP/rows")"; done
    } | sort > "$PACK_TMP/expect"
    cut -f1 "$PACK_TMP/expect" | (cd "$PACK_NEXT" && pp_hashes) | sort > "$PACK_TMP/got"
    (cd "$PACK_NEXT" && find . \( -type f -o -type l \) | sed 's#^\./##' | sort) > "$PACK_TMP/have"
    { cut -f1 "$PACK_TMP/rows"; printf '%s' "$tops" | cut -f1; echo PACK-VERSION; } | grep . | sort > "$PACK_TMP/want"
    if ! cmp -s "$PACK_TMP/expect" "$PACK_TMP/got" || ! cmp -s "$PACK_TMP/have" "$PACK_TMP/want" || [ -n "$(find "$PACK_NEXT" -type l | head -1)" ]; then
        local why; why="$(comm -3 "$PACK_TMP/expect" "$PACK_TMP/got" | head -1 | cut -f1 | tr -d '\t')"
        [ -n "$why" ] || why="$(comm -3 "$PACK_TMP/have" "$PACK_TMP/want" | head -1 | tr -d '\t')"
        printf '%s\n' "$to" > "$PP_FAILED"
        pp_abort "the installed pack's files are not the ones this update starts from (${why:-a file})" 4; return
    fi
    pp_crash verify
    # 9. the switch: only when no other copy plays (use lock exclusive); flushed marker, two renames, flushed marker
    pp_use_ex || { pp_abort "another copy of UA Reforged is running" 3; return; }
    pp_sync_tree "$PACK_NEXT" || { pp_use_sh; pp_abort "the new pack could not be written to the disk"; return; }
    pp_write "$PACK_SW" "verified"$'\n'"$to"$'\t'"$target"$'\n' || { pp_use_sh; pp_abort "the pack's folder cannot be changed"; return; }
    pp_crash marker
    if ! mv "$PACK" "$PACK_PREV"; then rm -f "$PACK_SW"; pp_use_sh; pp_abort "the pack could not be moved aside"; return; fi
    pp_crash prev
    if ! mv "$PACK_NEXT" "$PACK"; then
        mv "$PACK_PREV" "$PACK"; rm -f "$PACK_SW"; pp_sync "$SUPPORT"; pp_use_sh; pp_abort "the new pack could not be put in place"; return
    fi
    pp_crash switch
    pp_write "$PACK_SW" "switched"$'\n'"$to"$'\t'"$target"$'\n' || echo "pack patch: the switch mark could not be updated (the next start finishes it)"
    pp_crash switched
    [ "${UA_PACKPATCH_CRASH:-}" = cleanup ] && { find "$PACK_PREV/hd-models" -type f 2>/dev/null | awk 'NR % 2' | xargs rm -f 2>/dev/null; pp_crash cleanup; }
    rm -rf "$PACK_PREV" "$PACK_TMP" && rm -f "$PACK_SW"
    pp_use_sh
    date > "$PACK/.links-done" 2>/dev/null
    echo "pack patch: $from -> $to installed ($label)"
    return 0
}
# pack_patch_check: at start (the update lock is held). Offers the chain of patches from the installed pack (matched by
# its MANIFEST.tsv), applies it on yes. Never fatal: any problem leaves the live pack as it was and the game starts.
pack_patch_check() {
    [ -d "$PACK/hd-models" ] || return 0
    [ -f "$DL_CONF" ] || return 0
    [ -n "$PP_WRITER" ] || { echo "pack patch: another copy of UA Reforged holds the pack; no update this start"; return 0; }
    pp_no_links || { echo "pack patch: a pack folder is a symbolic link; no updates"; return 0; }
    local cur; cur="$(sha256 "$PACK/MANIFEST.tsv" 2>/dev/null)"
    pp_is_sha "$cur" || { echo "pack patch: the installed pack has no MANIFEST.tsv"; return 0; }
    links_wait_short "pack patch" || return 0
    [ -n "${LINKS_DONE:-}" ] || links_load
    [ -n "$L_PATCHES" ] || { echo "pack patch: none offered (pack $(pack_version))"; return 0; }
    if ! pp_plan "$cur"; then
        local was; was="$(pack_version)"
        if [ -n "$PP_KNOWN" ] && [ "$was" != "$PP_KNOWN" ] && pp_use_ex; then
            pp_write "$PACK/PACK-VERSION" "$PP_KNOWN"$'\n' && echo "pack patch: the installed pack is $PP_KNOWN (its label said ${was:-nothing}); label corrected"
            pp_use_sh
        fi
        echo "pack patch: pack $(pack_version) is up to date"; return 0
    fi
    local skip; skip="$(head -1 "$PP_SKIP" 2>/dev/null)"
    if [ "$skip" = "$PP_TO" ]; then echo "pack patch: $(pack_version) -> $PP_TO is out; not asking (skipped)"; return 0; fi
    # the folder that holds the pack must be ours to change (a copy on a read-only disk is left alone)
    if ! mkdir "$PACK_NEXT" 2>/dev/null || ! touch "$PACK_NEXT/probe" 2>/dev/null; then
        rm -rf "$PACK_NEXT" 2>/dev/null; echo "pack patch: $PP_TO is out, but the pack's folder cannot be changed; skipped"; return 0
    fi
    rm -rf "$PACK_NEXT"
    local b="${UA_PACKPATCH_AUTO:-}" yes="Update the pack" later="Later" never="Don't ask again for this update"
    if [ -n "$b" ]; then echo "pack patch: $(pack_version) -> $PP_TO ($PP_TOTAL bytes) is out; test answer $b"
    else
        b="$(ask "A small update for the Reforge pack is ready (version $PP_TO, $(human "$PP_TOTAL")).

It downloads only the changed files, then checks every file of the new pack (about a minute) before it replaces the current one. Later asks again on the next start." "$yes" "$never" "$later" "$yes")"
        echo "pack patch: $(pack_version) -> $PP_TO ($PP_TOTAL bytes) is out; chose [${b:-closed}]"
    fi
    case "$b" in
        "$yes"|update) ;;
        "$never"|skip) printf '%s\n' "$PP_TO" > "$PP_SKIP"; echo "pack patch: not asking again for $PP_TO"; return 0 ;;
        *) echo "pack patch: later"; return 0 ;;
    esac
    local from to name url bytes sum base target rc t0
    DL_DIR="$PP_DL"; mkdir -p "$DL_DIR" 2>/dev/null
    dl_ui_start "Reforge pack update"
    while IFS=$'\t' read -r from to name url bytes sum base target; do
        while :; do
            t0=$(date +%s)
            pp_apply_one "$from" "$to" "$name" "$url" "$bytes" "$sum" "$base" "$target"; rc=$?
            [ $rc -eq 75 ] || break
            dl_again "$PP_WHY" "$(fsize "$(dl_part "$PP_DL/$name")")" "$bytes"
            [ "$DL_AGAIN" = help ] && open_help "${L_PACK_HELP:-https://uareforged.pages.dev/downloads/#install-h}"
            [ "$DL_AGAIN" = again ] || break
            dl_ui_start "Reforge pack update"
        done
        [ $rc -eq 0 ] && echo "pack patch: step took $(( $(date +%s) - t0 )) s"
        case $rc in
            0) ;;
            130) dl_ui_close; rm -rf "$PACK_NEXT" "$PACK_TMP"; echo "pack patch: cancelled (the partial download stays; pack $(pack_version) kept)"; return 0 ;;
            75) echo "pack patch: not now (the partial download stays; pack $(pack_version) kept)"; return 0 ;;
            3) dl_ui_close; echo "pack patch: $PP_WHY; not now (pack $(pack_version) kept)"; return 0 ;;
            *) pp_fail "$PP_WHY"; return 0 ;;
        esac
    done <<< "$PP_CHAIN"
    dl_status 100 done; dl_ui_close
    rm -f "$PP_SKIP" "$PP_FAILED"; rm -rf "$PP_DL"
    echo "pack patch: the pack is now $(pack_version)"
    return 0
}
pp_fail() {
    echo "pack patch: not installed - $1 (pack $(pack_version) kept)"
    rm -rf "$PP_DL"; dl_ui_close
    local msg="The Reforge pack update did not install: $(no_paths "$1").

Your pack keeps version $(pack_version) and the game starts as usual."
    echo "notice: $msg" | tr '\n' ' '; echo
    [ -n "${UA_PACKPATCH_AUTO:-}${UA_NOTICE_AUTO:-}" ] || { [ "$(ask "$msg" "OK" "$T_BTN_HELP" "OK")" = "$T_BTN_HELP" ] && open_help "$(support_url)"; }
    return 1
}
# ======================================================================== Download and play (first launch)
# Sizes for the dialogs come from downloads.txt (docs/SIZES.md is the table they come from).
game_size() { local b; b="$(conf game_bytes | head -1)"; human "${b:-445000000}"; }
pack_disk() { local b; b="$(conf pack_disk_bytes | head -1)"; human "${b:-2400000000}"; }
pack_ready() { # the pack can be downloaded: this build (or links.json) has an address for it
    [ -f "$DL_CONF" ] || return 1
    [ -n "${LINKS_DONE:-}" ] || links_load
    case "$L_PACK_URL" in ''|*PACK-URL-NOT-SET*) return 1 ;; esac
    [ -n "$L_PACK_PARTS" ]
}

# setup_first: the first launch with no game folder. One dialog, "Get Urban Assault and play": what it downloads, the
# total size, a rough time and the free disk space it needs, a ticked checkbox for the new look (the Reforge pack), and
# Download and play / I already have the game / Quit (the dialogs work with a game controller). Then one disk-space check
# for everything (setup_space) and one progress window for every download.
# Sets GAME and SETUP_DONE (the launcher then starts the game straight away this once), or exits the launcher cleanly
# (nothing half set up: the next start asks again).
SETUP_DONE=""
setup_first() {
    is_game_dir "$GAME" && return 0
    [ -n "${LINKS_DONE:-}" ] || links_load
    local can_pack=0 withpack pick r text check again="" rc
    pack_ready && [ ! -d "$PACK/hd-models" ] && can_pack=1
    while ! is_game_dir "$GAME"; do
        pick="${UA_SETUP_AUTO:-}"; withpack=1
        if [ -z "$pick" ] && [ -n "${UA_GAME_AUTO:-}" ]; then
            case "$UA_GAME_AUTO" in get|"Get the game") pick=everything; [ "${UA_PACK_AUTO:-}" = no ] && pick=game-only ;; *) pick=quit ;; esac
        fi
        if [ -n "$again" ]; then
            pick="$again"; withpack="$SETUP_PACK"; again=""; echo "setup: trying again"
        elif [ -n "$pick" ]; then
            case "$pick" in game-only|folder-only) withpack=0 ;; esac
            echo "setup: test answer $pick"
        else
            check=""; text="$T_SETUP_WHAT_GAME"; local dl gb pb
            gb="$(conf game_bytes | head -1)"; gb="${gb:-445000000}"; pb=0
            if [ $can_pack = 1 ]; then
                pb=$(pack_total); text="$T_SETUP_WHAT"
                check="$(tsub "$T_SETUP_CHECK" PACK "$(human "$pb")")"
            fi
            dl=$((gb + pb))
            text="$T_FREE_LINE $text

$(tsub "$T_SETUP_SIZE" SIZE "$(human "$dl")" MIN "$(setup_minutes "$dl")" FREE "$(human "$(setup_need get "$can_pack")")")

$T_SETUP_OWN

$T_SETUP_CREDIT"
            [ -n "$L_MESSAGE" ] && text="$text

$L_MESSAGE"
            # the quiet way to UA Reforged VR: a Quest is set up from the Mac or Windows app, or with SideQuest
            local btns=("$T_BTN_SETUP" "$T_BTN_OWN" "Meta Quest…" "$T_BTN_QUIT")
            r="$(dlg "$T_SETUP_HEADING" "$text" "$check" 1 0 "${btns[@]}")"
            IFS=$'\t' read -r pick withpack _ <<< "$r"
            echo "setup: chose [${pick:-closed}], pack ${withpack:-0}"
            case "$pick" in "$T_BTN_SETUP") pick=everything ;; "$T_BTN_OWN") pick=folder ;; "Meta Quest…") pick=quest ;; *) pick=quit ;; esac
        fi
        [ $can_pack = 1 ] || withpack=0
        case "$pick" in
            everything|game-only)
                setup_space get "$withpack" || { echo "stopped at the disk-space notice"; exit 0; }
                withpack="$SETUP_PACK"
                setup_run get "$withpack"; rc=$?
                case $rc in
                    0) ;;
                    1) [ -n "${UA_SETUP_AUTO:-}${UA_GAME_AUTO:-}" ] && exit 0 ;;
                    2) echo "stopped: help page opened, nothing set up"; exit 0 ;;
                    3) if game_pick; then
                           # (as with "I already have the game": Quit at the disk-space notice stops, the game does not start)
                           setup_space folder "$withpack" || { echo "stopped at the disk-space notice"; exit 0; }
                           setup_run folder "$SETUP_PACK"
                       elif [ -n "${UA_SETUP_AUTO:-}${UA_GAME_AUTO:-}" ]; then exit 0; fi ;;
                    4) again=everything; [ -n "${UA_SETUP_AUTO:-}${UA_GAME_AUTO:-}" ] && UA_NOTICE_AUTO=later ;;   # (a test run tries once more, then stops)
                esac ;;
            folder|folder-only)
                if game_pick; then
                    setup_space folder "$withpack" || { echo "stopped at the disk-space notice"; exit 0; }
                    setup_run folder "$SETUP_PACK"
                elif [ -n "${UA_SETUP_AUTO:-}" ]; then exit 0; fi ;;
            quest)
                if [ "$(ask "UA Reforged VR, the Meta Quest app, is installed from the Mac or Windows app (Install on my Quest), or with SideQuest. Linux has no Quest install of its own. The help page shows how." "Open the Quest help page" "Back" "Open the Quest help page")" = "Open the Quest help page" ]; then
                    open_help "https://uareforged.pages.dev/downloads/#quest-h"
                fi
                [ -n "${UA_SETUP_AUTO:-}" ] && { echo "stopped after the Quest help (test run)"; exit 0; } ;;
            *) echo "stopped at the first-launch choice"; exit 0 ;;
        esac
    done
    SETUP_DONE=1
}
game_choose() { setup_first; }   # (the older name)

# setup_need get|folder <pack 0|1>: the free disk space the whole setup needs, in bytes: the game while it unpacks
# (1.5 GB), the pack while it installs (2.8 x its download, less what is already downloaded) on top of the unpacked game.
setup_need() {
    local g=0 p=0 gd
    gd="$(conf game_disk_bytes | head -1)"; gd="${gd:-675000000}"
    [ "$2" = 1 ] && p="$(pack_need)"
    [ "$1" = get ] || { echo $p; return; }
    g="$(game_need)"; [ $p -gt 0 ] && [ $((gd + p)) -gt $g ] && g=$((gd + p))
    echo $g
}
# setup_space get|folder <pack 0|1>: the one disk-space check before anything downloads. Sets SETUP_PACK (0 when the
# player continues without the new look). Returns 1 when the player quits. Not enough room for both, but for the game:
# Continue without the new look / Try again / Get help / Quit. Not enough even for the game: Try again / Get help / Quit.
# Test runs: UA_SPACE_AUTO=again|nopack|help|quit answers it (again: once, then quit); UA_TEST_FREE_BYTES pretends.
setup_space() {
    local kind="$1" need free solo b
    SETUP_PACK="$2"
    while :; do
        need="$(setup_need "$kind" "$SETUP_PACK")"; free="$(free_bytes "$SUPPORT")"
        [ "$free" -lt 0 ] && { echo "setup: free disk space unknown; not checked ($(human "$need") needed)"; return 0; }
        [ "$free" -ge "$need" ] && { echo "setup: disk space ok ($(human "$free") free, $(human "$need") needed)"; return 0; }
        echo "setup: not enough disk space ($(human "$free") free, $(human "$need") needed)"
        solo=0; [ "$SETUP_PACK" = 1 ] && [ "$free" -ge "$(setup_need "$kind" 0)" ] && solo=1
        local msg btns=()
        if [ $solo = 1 ]; then
            msg="$(tsub "$T_SPACE_PACK" NEED "$(human "$need")" FREE "$(human "$free")")"; btns=("$T_BTN_NOPACK" "$T_BTN_AGAIN" "$T_BTN_HELP" "$T_BTN_QUIT")
        else
            msg="$(tsub "$T_SPACE_ALL" NEED "$(human "$need")" FREE "$(human "$free")")"; btns=("$T_BTN_AGAIN" "$T_BTN_HELP" "$T_BTN_QUIT")
        fi
        echo "notice: $msg"
        b="${UA_SPACE_AUTO:-}"
        if [ -n "$b" ]; then
            echo "setup: disk space: test answer $b"; [ "$b" = again ] && UA_SPACE_AUTO=quit
        else
            b="$(dlg "$T_SPACE_HEADING" "$msg" "" 0 0 "${btns[@]}")"; b="${b%%$'\t'*}"
            echo "setup: disk space: chose [${b:-closed}]"
        fi
        case "$b" in
            "$T_BTN_NOPACK"|nopack) [ $solo = 1 ] && { SETUP_PACK=0; return 0; } ;;
            "$T_BTN_AGAIN"|again) ;;
            "$T_BTN_HELP"|help) open_help "$(support_url)" ;;
            *) return 1 ;;
        esac
    done
}

# setup_run get|folder <pack 0|1>: the downloads in one progress window with the overall progress and the current
# step. Returns like game_get (0 ok, 1 cancelled, 2 help page opened, 3 choose a folder instead, 4 try again). The pack
# never stops the game: on a problem it shows its own notice and the game starts with the 1998 look.
setup_run() {
    local kind="$1" withpack="$2" gb=0 pb=0 steps=0 n=0 rc total
    [ "$kind" = get ] && { gb="$(conf game_bytes | head -1)"; gb="${gb:-445000000}"; }
    [ "$withpack" = 1 ] && pb=$(pack_total)
    if [ "$withpack" != 1 ] && [ ! -d "$PACK/hd-models" ] && pack_ready; then
        : > "$PACK_OFF"; PACK_ASKED=1; echo "setup: Reforge pack skipped (the launcher offers it)"
    fi
    [ "$gb" -gt 0 ] && steps=$((steps + 1)); [ "$pb" -gt 0 ] && steps=$((steps + 1))
    [ $steps -gt 0 ] || return 0
    total=$((gb + pb))
    SETUP_ON=1; UI_DIR="$SETUP_PROGRESS"; UI_PID=""; rm -rf "$UI_DIR"; mkdir -p "$UI_DIR"
    SETUP_BASE=0; SETUP_SPAN=100; SETUP_STEP=""
    dl_ui_start "Setting up UA Reforged"
    if [ "$gb" -gt 0 ]; then
        n=$((n + 1)); SETUP_STEP="Step $n of $steps: the game ($(human "$gb"))"; SETUP_BASE=0; SETUP_SPAN=$(( gb * 100 / total ))
        echo "setup: $SETUP_STEP"
        game_get; rc=$?
        if [ $rc -ne 0 ]; then SETUP_ON=""; dl_ui_close; rm -rf "$SETUP_PROGRESS"; return $rc; fi
    fi
    if [ "$pb" -gt 0 ]; then
        n=$((n + 1)); SETUP_STEP="Step $n of $steps: the new look ($(human "$pb"))"; SETUP_BASE=$(( gb * 100 / total )); SETUP_SPAN=$(( 100 - SETUP_BASE ))
        echo "setup: $SETUP_STEP"
        pack_get
    fi
    SETUP_ON=""; dl_ui_close; rm -rf "$SETUP_PROGRESS"
    echo "setup: done"
    return 0
}

# ======================================================================== the launcher (every start)
# play_menu: one Play button per campaign (when the game has Metropolis Dawn; the last choice is the default button),
# and Get the Reforge pack while none is installed (Resume after a stopped download). Buttons rather than a list,
# so it works with a game controller on a TV. The launcher is the pack offer, so pack_offer asks nothing more this
# launch. Sets campaign=base|ghor|taer, or exits (Quit).
play_menu() {
    local sel=0 r b md=0 can_pack text have pb name bytes sum pbtn
    PACK_ASKED=1
    if [ -d "$GAME/Ghor_env" ] || [ -d "$RUN/Ghor_env" ]; then md=1; fi
    case "$(cat "$SUPPORT/campaign.txt" 2>/dev/null)" in ghor) sel=1 ;; taer) sel=2 ;; esac
    [ $md = 1 ] || sel=0
    while :; do
        can_pack=0; [ ! -d "$PACK/hd-models" ] && pack_ready && can_pack=1
        have=0; pbtn="Get the Reforge pack"
        if [ $can_pack = 1 ]; then
            have=$(pack_have)
            [ "$have" -gt 0 ] && pbtn="Resume the Reforge pack"
        fi
        b="${UA_PLAY_AUTO:-}"
        if [ -n "$b" ]; then
            echo "launcher: test answer $b"; UA_PLAY_AUTO=play   # a test run answers once, then plays
        else
            text="Ready to play."
            [ $md = 1 ] && text="Ready to play. Metropolis Dawn is the expansion, with two more campaigns."
            pb="$(human "$(pack_total)")"
            if [ $can_pack = 1 ] && [ "$have" -gt 0 ]; then text="$text

The Reforge pack download stopped at $(human "$have") of $pb. Resume it to get the new look; until then the game has its 1998 look."
            elif [ $can_pack = 1 ]; then text="$text

The Reforge pack is not installed, so the game has its 1998 look. Get the Reforge pack adds the new look ($pb download)."
            fi
            local btns=("Play")
            [ $md = 1 ] && btns=("Play Urban Assault" "Play Metropolis Dawn: Ghorkov" "Play Metropolis Dawn: Taerkasten")
            [ $can_pack = 1 ] && btns+=("$pbtn"); btns+=("Quit")
            r="$(dlg "UA Reforged" "$text" "" 0 "$sel" "${btns[@]}")"
            b="${r%%$'\t'*}"
            echo "launcher: chose [${b:-closed}]"
        fi
        case "$b" in
            Play|play) break ;;
            "Play Urban Assault") sel=0; break ;;
            "Play Metropolis Dawn: Ghorkov") sel=1; break ;;
            "Play Metropolis Dawn: Taerkasten") sel=2; break ;;
            "Get the Reforge pack"|"Resume the Reforge pack"|pack) pack_get ;;
            *) echo "stopped at the launcher"; exit 0 ;;
        esac
    done
    campaign=base
    if [ $md = 1 ]; then case "$sel" in 1) campaign=ghor ;; 2) campaign=taer ;; esac; fi
    printf '%s\n' "$campaign" > "$SUPPORT/campaign.txt"
}

game_pick() {
    local g
    if [ -n "${UA_TEST_FOLDER:-}" ]; then
        g="$UA_TEST_FOLDER"; echo "folder picker (test run): a folder was chosen"
    else
        [ -n "${UA_NOTICE_AUTO:-}" ] && { echo "folder picker (test run: skipped)"; exit 0; }
        local prompt="Choose your Urban Assault folder (it contains DATA and LEVELS). UA Reforged only reads it."
        if command -v zenity >/dev/null 2>&1; then
            g="$(zenity --file-selection --directory --title="$prompt" 2>/dev/null)" || return 1
        elif command -v kdialog >/dev/null 2>&1; then
            g="$(kdialog --title "$prompt" --getexistingdirectory "$HOME" 2>/dev/null)" || return 1
        else
            # no folder picker on this desktop: the game folder can be named on the command line instead
            echo "folder picker: neither zenity nor kdialog is installed"
            ask "This desktop has no folder picker (zenity or kdialog). Start UA Reforged once from a terminal with your game folder:

UA-Reforged.AppImage --game-dir <your Urban Assault folder>

(the folder that contains DATA and LEVELS). Or choose Download and play to download the game." "OK" "OK" >/dev/null
            return 1
        fi
    fi
    g="${g%/}"
    if is_game_dir "$g"; then GAME="$g"; return 0; fi
    [ -n "${UA_TEST_FOLDER:-}" ] && { echo "folder picker (test run): not a game folder"; return 1; }
    stats_error game_folder_invalid
    ask "That folder has no DATA and LEVELS folders. Pick the folder of your Urban Assault install." "OK" "OK" >/dev/null
    return 1
}

# ======================================================================== anonymous usage stats (docs/usage-stats.md)
# stats_ask: the question, once (when usage-stats.txt doesn't exist yet). The focus starts on "No thanks" (Return,
# Esc or closing = No; a controller's A on the focused button), so only a deliberate choice says yes. Only the answer is written here; the game makes the random install number and does
# all the sending. Test runs: UA_STATS_AUTO=yes|no|dismiss answers it; UA_CAMPAIGN without UA_STATS_AUTO skips it.
STATS_HEADING="Help make UA Reforged better?"
STATS_TEXT="Share anonymous stats and crash reports, and we'll use them to fix bugs and keep the game running smoothly. Nothing personal is ever sent, and you can change your mind anytime in Options.

Want the details? uareforged.pages.dev/privacy"
STATS_YES="Yes, happy to help"
STATS_NO="No thanks"
stats_ask() {
    local f="$SUPPORT/usage-stats.txt" b ans=no
    [ -f "$f" ] && return 0
    b="${UA_STATS_AUTO:-}"
    if [ -n "$b" ]; then
        echo "usage stats: test answer $b"
    elif [ -n "${UA_CAMPAIGN:-}" ]; then
        echo "usage stats: not asked (test run)"; return 0
    else
        b="$("$DIALOG" ask --font "$FONT" --title "UA Reforged" --heading "$STATS_HEADING" --text "$STATS_TEXT" \
             --default 1 -- "$STATS_YES" "$STATS_NO" 2>/dev/null </dev/null | cut -f1)"
    fi
    case "$b" in "$STATS_YES"|yes) ans=yes ;; esac
    printf '# UA Reforged: anonymous usage stats (Options > Send anonymous usage stats)\nanswer = %s\n' "$ans" > "$f.tmp" && mv -f "$f.tmp" "$f"
    echo "usage stats: answer $ans (${b:-dismissed})"
}

# stats_error <code> [number]: a problem the game reports at its next start, only while the player has said yes.
# One line per problem (a code from the fixed list, a number), nothing else; the game keeps at most 20 events.
stats_error() {
    grep -qx 'answer = yes' "$SUPPORT/usage-stats.txt" 2>/dev/null || return 0
    local d=""
    case "${2:-}" in ''|*[!0-9]*) ;; *) d="$(printf '\tdetail=%s' "$2")" ;; esac
    printf 'event=error\tcode=%s%s\n' "$1" "$d" >> "$SUPPORT/usage-stats-queue.txt"
    echo "usage stats: $1 kept for the game"
}

# ---- the game itself, and RESTART NOW ------------------------------------------------------------------------------
# engine_run_loop [engine arguments...]: starts "$ENGINE" and starts it again while it exits with 85 (RESTART NOW in
# the game: a change only a new start shows), with the same arguments and environment, at most 6 starts in a row.
# Sets rc (the last exit code; 85 at the cap counts as a normal end) and RESTART_CAPPED=1 when the cap stopped a
# restart, after telling the player (UA_NOTICE_AUTO: logged only).
# The game's output goes through log_cap: launcher.log ($LOG) takes at most UA_LOG_CAP bytes (64 MB) in all; past it
# one line says so and the rest of the game's output is read and dropped (the game never waits on a full pipe), so
# network input can never fill the disk through the game's output. The cap is sticky (after the first line that does
# not fit nothing more is written, not even a shorter line), the line that says so counts against the cap (room is kept
# for it and for the launcher's own few lines between starts), and it is written once per log: a later start of the
# same launch that finds it there writes nothing. launcher.sh moves a launcher.log past half the cap to
# launcher.old.log at each launch, so every launch has at least half the cap for itself.
UA_LOG_MARK="[the game's output stops here: this log reached its size limit]"
UA_LOG_RESERVE=512   # (the line above and the launcher's lines between starts: "engine exit", "restart: ...")
log_cap() {
    LC_ALL=C awk -v left="$1" -v told="${2:-0}" -v mark="$UA_LOG_MARK" '
        told == 1 { next }
        { n = length($0) + 1; if (left >= n) { print; fflush(); left -= n } else { print mark; fflush(); told = 1 } }'
}
engine_run_loop() {
    export UA_RELAUNCH_CODE=85
    local starts=0 logsz told
    RESTART_CAPPED=0
    while :; do
        starts=$((starts + 1))
        logsz=0; told=0
        if [ -n "${LOG:-}" ] && [ -f "$LOG" ]; then
            logsz=$(wc -c < "$LOG" | tr -d ' ')
            grep -qF "$UA_LOG_MARK" "$LOG" && told=1   # (an earlier start of this launch reached the cap)
        fi
        "$ENGINE" "$@" 2>&1 | log_cap $(( ${UA_LOG_CAP:-67108864} - logsz - UA_LOG_RESERVE )) $told
        rc=${PIPESTATUS[0]}
        echo "engine exit $rc"
        if [ $rc -eq 85 ] && [ $starts -lt 6 ]; then echo "restart: starting the game again"; continue; fi
        if [ $rc -eq 85 ]; then
            rc=0
            RESTART_CAPPED=1
            echo "notice: $T_RESTART_CAP"
            [ -n "${UA_NOTICE_AUTO:-}" ] || ask "$T_RESTART_CAP" "OK" "OK" >/dev/null
        fi
        break
    done
}
