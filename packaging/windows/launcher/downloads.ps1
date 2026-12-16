# UA Reforged - downloads the app can make for the player (dot-sourced by UA-Reforged.ps1, Windows PowerShell 5.1):
#   * "Get the game": the community OpenUA Standalone Package, fetched straight from the Metropolis Dawn
#     community's own server on the player's PC (UA Reforged never hosts, mirrors or ships those files);
#   * the Reforge pack (the new look), checked against SHA-256 sums shipped in the app.
# The Windows twin of packaging/macos/downloads.sh: same addresses, same checks, same notices.
#
# Where from: downloads.txt next to this file (built-in values; the same file as the Mac app's). Before a download
# the app reads a small links.json from the UA Reforged site (links_url) so a broken link can be fixed without a new
# app. That file is only parsed (Test-LinksJson: strict types, https only, an allowlist of hosts); it can never run
# anything. If it is missing or invalid the built-in values are used.
#
# Downloads use curl.exe, which is part of Windows 10 (1803 and newer) and 11.
#
# Failsafe: every link is checked first (a 1 KB ranged GET: must answer 2xx, must not be a web page, must start
# like a zip, must have a sane size). Downloads carry on where they stopped (Dl-Fetch): a dropped connection, a stall
# or a cut-short transfer is retried automatically, a Cancel, a failed try or a restart of the app keeps the partial
# download for the next try, and a file is only used once its size (and SHA-256 where known) match. When the
# connection keeps failing the player gets "Try again" (it carries on); a broken link or a wrong file shows a plain
# notice that names the real cause, with "Get help" (the site's help) or another way on; the app is never left half set up.
#
# First launch is one step ("Download and play", Setup-First): one dialog for the game + the Reforge pack (or "I
# already have the game", a checkbox to skip the pack, "Install on my Quest"), then one progress window for both
# downloads. Every later start shows a small launcher (Play-Menu): the campaign, Play, Install on my Quest, and Get the
# Reforge pack while none is installed. Dialogs never show file paths (a player's path holds their account name);
# launcher.log does.
#
# Testing only: UA_LINKS_URL, UA_GAME_URL, UA_PACK_URL override addresses (UA_LINKS_ALLOW_LOCAL=1 also accepts
# http://127.0.0.1 in links.json); UA_SETUP_AUTO=everything|game-only|folder|folder-only|quest|quit answers the
# first-launch dialog (UA_GAME_AUTO=get = "everything", with the pack unless UA_PACK_AUTO=no; UA_TEST_FOLDER=<dir>
# answers the folder picker); UA_PACK_AUTO=yes|no answers the pack offer; UA_NOTICE_AUTO=help|folder|later answers
# the notices (and opens no browser); UA_PLAY_AUTO=play|quest|pack|quit answers the launcher once (UA_CAMPAIGN skips
# it); UA_PACK_NOUI=1 shows no progress window. UA_DIALOG_SNAP=<folder> saves every dialog and progress window as a
# PNG there and answers each dialog with its default button (opens no browser). UA_TEST_CANCEL_MB=<n> presses Cancel
# once a download passes n MB. UA_LINKS_FILE=<file> reads that file instead of links.json (no request);
# UA_SPACE_AUTO=again|nopack|help|quit answers the disk-space notice before the setup; UA_TEST_FREE_BYTES=<n> pretends
# that much free disk space; UA_NOTICE_AUTO=again presses Try again on a download notice that has it.
# UA_UPDATE_AUTO=update|download|later|skip answers the new-version notice; UA_PACKPATCH_AUTO=update|later|skip
# the Reforge pack update question. UA_RETRY_AUTO=again (or a number n)
# answers "Try again" once (n times), then UA_NOTICE_AUTO answers it; UA_DL_WAITS="<s> ..." (waits between tries) and
# UA_DL_STALL_SECS=<s> (stall time) shorten the download retries. A build with test hooks (UA_TEST_HOOKS=ON)
# also accepts updates signed with the test key (update_key_test in downloads.txt); release builds never carry it.

# ---------------------------------------------------------------- shared helpers (also used by UA-Reforged.ps1)
function Log([string]$msg) {
    try { [IO.File]::AppendAllText($script:LOG, $msg + "`r`n", [Text.Encoding]::UTF8) } catch { }
}

# Alert <text>: an error notice with Get help (the site's help page, which links the Discord community)
function Alert([string]$msg) {
    if ($env:UA_NOTICE_AUTO -or $env:UA_DIALOG_SNAP) { Log "alert (test run: not shown): $msg"; return }
    if ((Ask $msg 'OK' @($script:T_BTN_HELP, 'OK')) -eq $script:T_BTN_HELP) { Open-Help (Support-Url) }
}

function Fail([string]$msg) { Log "stopped: $msg"; Alert $msg; exit 1 }

# ---------------------------------------------------------------- safe file helpers
# A directory junction is removed as a link, never by deleting what it points to (the player's game folder).
function Test-Reparse([string]$p) {
    try { return (([IO.File]::GetAttributes($p) -band [IO.FileAttributes]::ReparsePoint) -ne 0) } catch { return $false }
}

function Remove-Link([string]$p) {
    if (-not (Test-Path -LiteralPath $p)) {
        # a junction whose target is gone still exists as a link
        if (Test-Reparse $p) { [IO.Directory]::Delete($p, $false) }
        return
    }
    if (Test-Reparse $p) {
        if ([IO.Directory]::Exists($p)) { [IO.Directory]::Delete($p, $false) } else { [IO.File]::Delete($p) }
    } elseif ([IO.File]::Exists($p)) {
        [IO.File]::SetAttributes($p, [IO.FileAttributes]::Normal); [IO.File]::Delete($p)
    } else {
        throw "not a link: $p"
    }
}

# Remove-Tree <dir>: delete a folder of ours. Junctions inside it are unlinked, never followed.
function Remove-Tree([string]$p) {
    if (-not $p -or -not ((Test-Path -LiteralPath $p) -or (Test-Reparse $p))) { return }
    if (Test-Reparse $p) { Remove-Link $p; return }
    if ([IO.File]::Exists($p)) { [IO.File]::SetAttributes($p, [IO.FileAttributes]::Normal); [IO.File]::Delete($p); return }
    foreach ($e in [IO.Directory]::GetFileSystemEntries($p)) {
        if (Test-Reparse $e) { Remove-Link $e }
        elseif ([IO.Directory]::Exists($e)) { Remove-Tree $e }
        else { [IO.File]::SetAttributes($e, [IO.FileAttributes]::Normal); [IO.File]::Delete($e) }
    }
    [IO.File]::SetAttributes($p, [IO.FileAttributes]::Directory)
    [IO.Directory]::Delete($p, $false)
}

# hard links (same drive) with a copy as the fallback; in the same compile (Add-Type runs the C# compiler, which costs
# time on every start, so there is one) the job object code that ties curl to the launcher (Curl-Job, further down)
$script:HL = $false; $script:JOB_CODE = $false
$hlDef = @'
[DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
public static extern bool CreateHardLink(string lpFileName, string lpExistingFileName, IntPtr lpSecurityAttributes);
'@
$jobDef = @'
[StructLayout(LayoutKind.Sequential)] struct JobBasic {
    public long PerProcessUserTimeLimit, PerJobUserTimeLimit; public uint LimitFlags;
    public UIntPtr MinimumWorkingSetSize, MaximumWorkingSetSize; public uint ActiveProcessLimit;
    public UIntPtr Affinity; public uint PriorityClass, SchedulingClass;
}
[StructLayout(LayoutKind.Sequential)] struct JobIo { public ulong R, W, O, RB, WB, OB; }
[StructLayout(LayoutKind.Sequential)] struct JobExtended {
    public JobBasic BasicLimits; public JobIo Io;
    public UIntPtr ProcessMemoryLimit, JobMemoryLimit, PeakProcessMemoryUsed, PeakJobMemoryUsed;
}
[DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)] static extern IntPtr CreateJobObject(IntPtr sa, string name);
[DllImport("kernel32.dll", SetLastError = true)] static extern bool SetInformationJobObject(IntPtr job, int cls, ref JobExtended info, uint len);
[DllImport("kernel32.dll", SetLastError = true)] static extern bool AssignProcessToJobObject(IntPtr job, IntPtr process);
[DllImport("kernel32.dll", SetLastError = true)] static extern bool CloseHandle(IntPtr handle);
public static IntPtr CreateCurlJob() {
    IntPtr job = CreateJobObject(IntPtr.Zero, null);
    if (job == IntPtr.Zero) return IntPtr.Zero;
    JobExtended e = new JobExtended(); e.BasicLimits.LimitFlags = 0x2000;   // JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE
    if (!SetInformationJobObject(job, 9, ref e, (uint)Marshal.SizeOf(typeof(JobExtended)))) { CloseHandle(job); return IntPtr.Zero; }   // 9 = extended limits
    return job;
}
public static bool AssignToJob(IntPtr job, IntPtr process) { return AssignProcessToJobObject(job, process); }
'@
try {
    Add-Type -Namespace UaReforged -Name Native -MemberDefinition ($hlDef + $jobDef)
    $script:HL = $true; $script:JOB_CODE = $true
} catch {
    # the job object code is the newer part: without it curl runs as before, and the log says why
    Log "curl: not tied to the launcher (job object code did not compile: $($_.Exception.Message))"
    try { Add-Type -Namespace UaReforged -Name Native -MemberDefinition $hlDef; $script:HL = $true } catch { $script:HL = $false }
}

function New-HardLink([string]$link, [string]$target) {
    if ($script:HL) { return [UaReforged.Native]::CreateHardLink($link, $target, [IntPtr]::Zero) }
    try { [void](New-Item -ItemType HardLink -Path $link -Value $target -ErrorAction Stop); return $true } catch { return $false }
}

# Link-OrCopy <link> <target>: 'link' or 'copy'
function Link-OrCopy([string]$link, [string]$target) {
    if (New-HardLink $link $target) { return 'link' }
    [IO.File]::Copy($target, $link, $true); return 'copy'
}

function New-Junction([string]$link, [string]$target) {
    [void](New-Item -ItemType Junction -Path $link -Value $target -ErrorAction Stop)
}

# Move-Dir <from> <to>: rename a folder on the same drive. Right after unpacking, an antivirus scan can hold new files
# open for a few seconds, so it retries for up to 30 s before giving up.
function Move-Dir([string]$from, [string]$to) {
    for ($i = 0; ; $i++) {
        try { [IO.Directory]::Move($from, $to); return }
        catch {
            if ($i -ge 60) { Log "move: $from -> $to failed: $($_.Exception.Message)"; throw }
            if ($i -eq 0) { Log "move: $from -> $to waiting ($($_.Exception.Message))" }
            for ($k = 0; $k -lt 2; $k++) { if (Get-Command Pump -ErrorAction SilentlyContinue) { Pump }; Start-Sleep -Milliseconds 250 }
        }
    }
}

function Is-GameDir([string]$d) {
    if (-not $d) { return $false }
    return ([IO.Directory]::Exists((Join-Path $d 'DATA')) -and [IO.Directory]::Exists((Join-Path $d 'LEVELS')))
}

# ---------------------------------------------------------------- downloads
$script:DL_CONF = Join-Path $HERE 'downloads.txt'
$script:PACK_DL = Join-Path $SUPPORT 'reforge-pack-download'
$script:GAME_DL = Join-Path $SUPPORT 'game-download'
$script:DL_PARTS = Join-Path $SUPPORT 'partial-downloads'   # downloads in progress (<name>.part + <name>.part.id), kept between tries
$script:GAME_ORIG = Join-Path $SUPPORT 'game-original'
$script:PACK_OFF = Join-Path $SUPPORT 'reforge-pack-offer-off'
$script:DL_UA = 'UA-Reforged (Windows)'
$script:INV = [Globalization.CultureInfo]::InvariantCulture
$script:LINKS_DONE = $false
$script:UI = $null
$script:DL_CANCEL = $false
$script:DL_PROGRESS = $null
$script:DL_DIR = ''
$script:DL_MAXSIZE = $null
$script:DL_NOREDIR = $false
$script:CURL_ERR = ''
$script:SETUP_ON = $false; $script:SETUP_BASE = 0; $script:SETUP_SPAN = 100; $script:SETUP_STEP = ''
$script:PACK_ASKED = $false
$script:LINKS_NET_OK = $false; $script:PB_NEED = [long]0; $script:DL_LOCAL = 0; $script:PC_LOCAL = 0; $script:PL_WRITE = 0; $script:ZIP_HR = 0; $script:ZIP_DENIED = $false; $script:SETUP_DONE = $false; $script:SETUP_PACK = $false
$script:L_GAME_URL = ''; $script:L_GAME_MIN = ''; $script:L_GAME_MAX = ''; $script:L_PACK_URL = ''; $script:L_PACK_PARTS = @()
$script:L_HELP = ''; $script:L_PACK_HELP = ''; $script:L_MESSAGE = ''
$script:PC_SIZE = [long]0; $script:PC_RANGES = 0; $script:PC_WHY = ''; $script:DL_WHY = ''; $script:ST_DETAIL = ''
$script:PC_TAG = ''; $script:PC_NET = 0; $script:DL_NET = 0; $script:DL_BADSUM = 0; $script:DL_AGAIN = ''; $script:PACK_WHY = ''; $script:DL_FILE = ''

function Conf([string]$k) {
    if (-not [IO.File]::Exists($script:DL_CONF)) { return }
    foreach ($line in [IO.File]::ReadAllLines($script:DL_CONF)) {
        $i = $line.IndexOf("`t")
        if ($i -gt 0 -and $line.Substring(0, $i) -eq $k) { $line.Substring($i + 1) }
    }
}
function Conf1([string]$k) { $v = @(Conf $k); if ($v.Count -gt 0) { return [string]$v[0] } return '' }

function Human([double]$b) {
    if ($b -ge 1e9) { return [string]::Format($script:INV, '{0:0.0} GB', $b / 1e9) }
    if ($b -ge 1e6) { return [string]::Format($script:INV, '{0} MB', [math]::Floor($b / 1e6)) }
    return [string]::Format($script:INV, '{0} KB', [math]::Floor(($b + 999) / 1000))
}

# Windows command-line quoting for one argument (CommandLineToArgvW rules)
function Quote-Arg([string]$a) {
    if ($a.Length -gt 0 -and $a -notmatch '[\s"]') { return $a }
    $sb = New-Object Text.StringBuilder; [void]$sb.Append('"'); $bs = 0
    foreach ($c in $a.ToCharArray()) {
        if ($c -eq '\') { $bs++; continue }
        if ($c -eq '"') { [void]$sb.Append('\', 2 * $bs + 1); $bs = 0; [void]$sb.Append('"'); continue }
        if ($bs) { [void]$sb.Append('\', $bs); $bs = 0 }
        [void]$sb.Append($c)
    }
    if ($bs) { [void]$sb.Append('\', 2 * $bs) }
    [void]$sb.Append('"'); return $sb.ToString()
}

# ---------------------------------------------------------------- the words of the setup and the notices
# The same words on Mac, Windows and Linux (tests/launcher/launcher_text_test.sh compares the three). %NAME% marks
# are filled in with Tsub. One line each.
$script:T_FREE_LINE = 'Free. No CD needed: the app gets the game files for you.'
$script:T_SETUP_HEADING = 'Get Urban Assault and play'
$script:T_SETUP_WHAT = 'It downloads the original 1998 game with its Metropolis Dawn add-on, and the new look.'
$script:T_SETUP_WHAT_GAME = 'It downloads the original 1998 game with its Metropolis Dawn add-on.'
$script:T_SETUP_SIZE = '%SIZE% download: about %MIN% minutes in all at 30 Mbit/s, longer on slower connections. It needs %FREE% of free disk space.'
$script:T_SETUP_CREDIT = 'The game files come from the Metropolis Dawn fan community''s server: they host them, UA Reforged does not. Urban Assault belongs to Microsoft.'
$script:T_SETUP_OWN = 'Already have the game? Choose its folder instead.'
$script:T_SETUP_QUEST = 'A Meta Quest is plugged in: choose Install on my Quest to put UA Reforged VR on it.'
$script:T_SETUP_CHECK = 'Include the new look (%PACK%). You can switch to 1998 any time.'
$script:T_BTN_SETUP = 'Download and play'
$script:T_BTN_OWN = 'I already have the game'
$script:T_BTN_QUIT = 'Quit'
$script:T_BTN_HELP = 'Get help'
$script:T_BTN_AGAIN = 'Try again'
$script:T_BTN_NOPACK = 'Continue without the new look'
$script:T_BTN_FOLDER = 'Choose a folder instead'
$script:T_SPACE_HEADING = 'Not enough free disk space'
$script:T_SPACE_ALL = 'UA Reforged needs about %NEED% of free disk space for this, and this computer has %FREE%. Free some space, then press Try again.'
$script:T_SPACE_PACK = 'There is not enough room for the new look: this needs about %NEED% of free disk space, and this computer has %FREE%. Continue without the new look? You can get it later from the launcher.'
$script:T_WRONG = 'What went wrong:'
$script:T_ERR_LINK_GAME = 'The game download link isn''t working right now (a fan community hosts it). Get help opens the UA Reforged help page with other ways to get it.'
$script:T_ERR_DAMAGED_GAME = 'The game download arrived damaged, so UA Reforged deleted it. Press Try again to download it once more.'
$script:T_ERR_LOCAL_GAME = 'UA Reforged could not save the game files on this computer. Check that the disk is not full, then press Try again.'
$script:T_ERR_SPACE_GAME = 'There is not enough free disk space for the game: it needs about %NEED%, and this computer has %FREE%. Free some space, then press Try again.'
$script:T_ERR_LINK_PACK = 'The Reforge pack download isn''t working right now. The game starts with its 1998 look; UA Reforged offers the pack again on a later start.'
$script:T_ERR_DAMAGED_PACK = 'The Reforge pack download arrived damaged, so UA Reforged deleted it. The game starts with its 1998 look; UA Reforged offers the pack again on a later start.'
$script:T_ERR_LOCAL_PACK = 'UA Reforged could not save the Reforge pack on this computer. The game starts with its 1998 look; UA Reforged offers the pack again on a later start.'
$script:T_ERR_SPACE_PACK = 'There is not enough free disk space for the Reforge pack: it needs about %NEED%, and this computer has %FREE%. The game starts with its 1998 look; free some space and UA Reforged offers the pack again on a later start.'
$script:T_ERR_BUSY_PACK = 'Another copy of UA Reforged is running, so the Reforge pack can''t be installed right now. The game starts with its 1998 look; UA Reforged offers the pack again on a later start.'
$script:T_ERR_UNPACK_GAME = 'UA Reforged could not unpack the game files on this computer. The download is kept: press Try again, or Get help.'
$script:T_ERR_UNPACK_PACK = 'UA Reforged could not unpack the Reforge pack on this computer. The download is kept; the game starts with its 1998 look and UA Reforged offers the pack again on a later start.'
$script:T_ERR_SERVER = 'The download server is having trouble right now; your internet connection works. Press Try again in a few minutes; it carries on where it stopped.'
$script:T_CRASH = 'The game stopped unexpectedly (code %CODE%). Its log file has the details.'
$script:T_RESTART_CAP = 'UA Reforged asked to restart several times in a row, so it was stopped. Open UA Reforged again to play: your settings are saved.'
$script:T_HELP_LINE = 'Get help opens the UA Reforged help page, which links the Discord community.'
# Windows only: the game file is missing or Windows Security blocked it (Engine-Check)
$script:W_ENGINE_HEADING = 'UA Reforged can''t start its game file'
$script:W_ENGINE_TEXT = 'The game file (UA-Reforged-engine.exe) is missing, or Windows blocked it. Windows Security has flagged UA Reforged''s game file by mistake before (it is not signed) and removed it.'
$script:W_ENGINE_STEPS = "To get it back:`r`n1. Open Windows Security > Virus & threat protection > Protection updates > Check for updates.`r`n2. Open Protection history, choose the entry for UA-Reforged-engine.exe, then Actions > Restore.`r`n3. Start UA Reforged again.`r`n`r`nOr install UA Reforged again."
$script:W_BTN_SECURITY = 'Open Windows Security'
# Tsub <text> <NAME> <value> [<NAME> <value>...]: the text with each %NAME% filled in
function Tsub([string]$t) { for ($i = 0; $i + 1 -lt $args.Count; $i += 2) { $t = $t.Replace('%' + $args[$i] + '%', [string]$args[$i + 1]) }; return $t }
# Setup-Minutes <bytes>: the time at 30 Mbit/s (3.75 MB/s, as the dialog says), plus 2 minutes to unpack and check;
# above 10 minutes it is rounded to 5
function Setup-Minutes([long]$b) { $m = [math]::Floor(($b / 3750000 + 120 + 59) / 60); if ($m -gt 10) { $m = [math]::Floor(($m + 2) / 5) * 5 }; return [long]$m }
function Support-Url { $u = Conf1 'support_url'; if ($u) { return $u } return 'https://uareforged.pages.dev/faq/' }
function Join-Lines { return ($args -join "`r`n`r`n") }

# ---------------------------------------------------------------- dialogs
$script:SNAP_N = 0
$script:AskNoFocus = $false   # Stats-Ask: no button has the focus (nothing pre-selected)
$script:AskLinkText = ''      # Stats-Ask: this part of the text is a link to $script:AskLinkUrl (opens the browser,
$script:AskLinkUrl = ''       # does not answer or close the dialog)
function Snap-Form($form, [string]$what) {
    try {
        $script:SNAP_N++
        $bmp = New-Object Drawing.Bitmap($form.Width, $form.Height)
        $form.DrawToBitmap($bmp, (New-Object Drawing.Rectangle(0, 0, $form.Width, $form.Height)))
        $bmp.Save((Join-Path $env:UA_DIALOG_SNAP ('{0:D2}-{1}.png' -f $script:SNAP_N, $what)), [Drawing.Imaging.ImageFormat]::Png)
        $bmp.Dispose()
    } catch { Log "snap: $_" }
}

# Ask <text> <default button> <buttons>: a dialog; returns the button (empty when closed).
function Ask([string]$text, [string]$default, [string[]]$buttons) {
    return (Ask-Ex '' $text $default $buttons '' $false '' @() 0).Button
}

# Ask-Ex <heading> <text> <default> <buttons> <checkbox label> <checkbox on> <menu label> <menu items> <menu index>:
# the dialog with an optional bold heading, checkbox and drop-down. Returns @{ Button; Check; Index }.
function Ask-Ex([string]$heading, [string]$text, [string]$default, [string[]]$buttons, [string]$checkText, [bool]$checkOn,
                [string]$menuLabel, [string[]]$menuItems, [int]$menuSel) {
    $f = New-Object Windows.Forms.Form
    $f.Text = 'UA Reforged'; $f.FormBorderStyle = 'FixedDialog'; $f.MaximizeBox = $false; $f.MinimizeBox = $false
    $f.StartPosition = 'CenterScreen'; $f.TopMost = $true; $f.AutoSize = $true; $f.AutoSizeMode = 'GrowAndShrink'
    $f.Font = New-Object Drawing.Font('Segoe UI', 9.5); $f.KeyPreview = $true
    if ($script:ICON) { $f.Icon = $script:ICON }
    $tbl = New-Object Windows.Forms.TableLayoutPanel
    $tbl.AutoSize = $true; $tbl.AutoSizeMode = 'GrowAndShrink'; $tbl.ColumnCount = 1; $tbl.RowCount = 5
    $tbl.Padding = New-Object Windows.Forms.Padding(16, 16, 16, 12)
    $row = 0
    if ($heading) {
        $h = New-Object Windows.Forms.Label; $h.Text = $heading; $h.AutoSize = $true
        $h.Font = New-Object Drawing.Font('Segoe UI', 11, [Drawing.FontStyle]::Bold); $h.Margin = New-Object Windows.Forms.Padding(0, 0, 0, 10)
        [void]$tbl.Controls.Add($h, 0, $row); $row++
    }
    $li = if ($script:AskLinkText -and $script:AskLinkUrl) { $text.IndexOf($script:AskLinkText) } else { -1 }
    if ($li -ge 0) {
        $lbl = New-Object Windows.Forms.LinkLabel
        $lbl.Text = $text
        $lbl.LinkArea = New-Object Windows.Forms.LinkArea($li, $script:AskLinkText.Length)
        $lbl.Add_LinkClicked({ $this.FindForm().TopMost = $false; Open-Help $script:AskLinkUrl })
    } else {
        $lbl = New-Object Windows.Forms.Label
        $lbl.Text = $text
    }
    $lbl.AutoSize = $true; $lbl.MaximumSize = New-Object Drawing.Size(520, 0)
    $lbl.Margin = New-Object Windows.Forms.Padding(0, 0, 0, 16)
    [void]$tbl.Controls.Add($lbl, 0, $row); $row++
    $script:AskCombo = $null; $script:AskCheck = $null
    if ($menuLabel -and $menuItems.Count -gt 0) {
        $mr = New-Object Windows.Forms.FlowLayoutPanel; $mr.AutoSize = $true; $mr.WrapContents = $false; $mr.Margin = New-Object Windows.Forms.Padding(0, 0, 0, 12)
        $ml = New-Object Windows.Forms.Label; $ml.Text = $menuLabel; $ml.AutoSize = $true; $ml.Margin = New-Object Windows.Forms.Padding(0, 6, 8, 0)
        $cb = New-Object Windows.Forms.ComboBox; $cb.DropDownStyle = 'DropDownList'; $cb.Width = 260
        foreach ($m in $menuItems) { [void]$cb.Items.Add($m) }
        $cb.SelectedIndex = [math]::Min([math]::Max(0, $menuSel), $menuItems.Count - 1)
        [void]$mr.Controls.Add($ml); [void]$mr.Controls.Add($cb)
        [void]$tbl.Controls.Add($mr, 0, $row); $row++
        $script:AskCombo = $cb
    }
    if ($checkText) {
        $ck = New-Object Windows.Forms.CheckBox; $ck.Text = $checkText; $ck.AutoSize = $true; $ck.Checked = $checkOn
        $ck.Margin = New-Object Windows.Forms.Padding(0, 0, 0, 14)
        [void]$tbl.Controls.Add($ck, 0, $row); $row++
        $script:AskCheck = $ck
    }
    $flow = New-Object Windows.Forms.FlowLayoutPanel
    $flow.AutoSize = $true; $flow.AutoSizeMode = 'GrowAndShrink'; $flow.FlowDirection = 'LeftToRight'; $flow.WrapContents = $false
    $flow.Anchor = 'Right'; $flow.Margin = New-Object Windows.Forms.Padding(0)
    $script:AskResult = ''
    $script:AskDefault = $null
    foreach ($t in $buttons) {
        $b = New-Object Windows.Forms.Button
        $b.Text = $t; $b.Tag = $t; $b.AutoSize = $true; $b.MinimumSize = New-Object Drawing.Size(96, 30)
        $b.Margin = New-Object Windows.Forms.Padding(8, 0, 0, 0)
        $b.Add_Click({ $script:AskResult = [string]$this.Tag; $this.FindForm().Close() })
        [void]$flow.Controls.Add($b)
        if ($t -eq $default) { $f.AcceptButton = $b; $script:AskDefault = $b }
    }
    $f.Add_KeyDown({ if ($_.KeyCode -eq 'Escape') { $script:AskResult = ''; $this.Close() } })
    $f.Add_Shown({ $this.Activate(); if ($script:AskDefault) { [void]$script:AskDefault.Focus() } elseif ($script:AskNoFocus) { $this.ActiveControl = $null } })
    [void]$tbl.Controls.Add($flow, 0, $row)
    [void]$f.Controls.Add($tbl)
    if ($env:UA_DIALOG_SNAP) {
        # testing: the dialog is laid out and drawn into a PNG, never shown; the default button answers it
        $null = $f.Handle; $f.PerformLayout(); $f.Size = $f.PreferredSize
        Snap-Form $f 'dialog'; $script:AskResult = $default
    } else {
        [void]$f.ShowDialog()
    }
    $res = @{ Button = $script:AskResult; Check = [bool]($script:AskCheck -and $script:AskCheck.Checked); Index = $(if ($script:AskCombo) { [int]$script:AskCombo.SelectedIndex } else { 0 }) }
    $f.Dispose()
    return $res
}

# No-Paths <text>: what a dialog may show. A player's paths hold their account name (it shows when they stream or share
# a screenshot), so our folders get friendly names and any other path is left out.
function No-Paths([string]$t) {
    if (-not $t) { return $t }
    foreach ($pair in @(@($SUPPORT, "UA Reforged's folder"), @($script:INST, 'the UA Reforged program folder'), @($env:USERPROFILE, 'your user folder'))) {
        if ($pair[0]) { $t = $t.Replace($pair[0], $pair[1]) }
    }
    return ($t -replace '[A-Za-z]:\\[^ ,;:)"'']*', 'a file on this PC')
}

# Show-InExplorer <file or folder>: open an Explorer window with it selected (the player sees it; no path in our text)
function Show-InExplorer([string]$p) {
    if ($env:UA_NOTICE_AUTO -or $env:UA_DIALOG_SNAP) { Log "show in Explorer: $p (test run: not opened)"; return }
    try { Start-Process -FilePath (Join-Path $env:SystemRoot 'explorer.exe') -ArgumentList ('/select,"{0}"' -f $p) } catch { Log "could not open Explorer: $_" }
}

function Open-Help([string]$url) {
    if ($env:UA_NOTICE_AUTO -or $env:UA_DIALOG_SNAP) { Log "help page: $url (test run: not opened)"; return }
    Log "help page: $url"
    try { Start-Process $url } catch { Log "could not open the browser: $_" }
}

# ---------------------------------------------------------------- links: built-in values, then the site's links.json
# Test-LinksJson <file> <allowed hosts> <allow local http>: the Windows twin of packaging/macos/links.js.
# Returns "key<TAB>value" lines; throws (the reason) on any problem, and then the WHOLE file is ignored.
# Limit-JsonNumbers <json text>: every number outside strings whose exponent would leave the double range becomes 1e300
function Limit-JsonNumbers([string]$t) {
    $sb = New-Object Text.StringBuilder; $i = 0; $inStr = $false
    while ($i -lt $t.Length) {
        $ch = $t[$i]
        if ($inStr) {
            [void]$sb.Append($ch)
            if ($ch -eq '\') { if ($i + 1 -lt $t.Length) { [void]$sb.Append($t[$i + 1]) }; $i += 2; continue }
            if ($ch -eq '"') { $inStr = $false }
            $i++; continue
        }
        if ($ch -eq '"') { $inStr = $true; [void]$sb.Append($ch); $i++; continue }
        if ($ch -eq '-' -or ($ch -ge '0' -and $ch -le '9')) {
            $m = [regex]::Match($t.Substring($i), '^-?(0|[1-9][0-9]*)(\.[0-9]+)?([eE][+-]?[0-9]+)?')
            $num = $m.Value; $ok = $true
            if ($m.Groups[3].Success) { $d = 0.0; $ok = [double]::TryParse($num, [Globalization.NumberStyles]::Float, [Globalization.CultureInfo]::InvariantCulture, [ref]$d) -and -not [double]::IsInfinity($d) }
            if ($num.Length -gt 0) { [void]$sb.Append($(if ($ok) { $num } else { '1e300' })); $i += $num.Length; continue }
        }
        [void]$sb.Append($ch); $i++
    }
    return $sb.ToString()
}
function Test-LinksJson([string]$path, [string[]]$hosts, [bool]$local, [string]$plat = 'windows') {
    $bytes = [IO.File]::ReadAllBytes($path)
    if ($bytes.Length -gt 16384) { throw 'missing or too big' }
    try { $text = (New-Object Text.UTF8Encoding($false, $true)).GetString($bytes) } catch { throw 'not UTF-8 text' }
    $text = $text.TrimStart([char]0xFEFF)
    try { $j = ConvertFrom-Json -InputObject $text -ErrorAction Stop }
    catch {
        # Windows PowerShell 5.1 cannot read a number beyond the double range (1e309, valid JSON): such numbers are out of
        # every allowed range anyway, so they are read as 1e300 (and then refused like any other number out of range)
        $t2 = Limit-JsonNumbers $text
        try { $j = ConvertFrom-Json -InputObject $t2 -ErrorAction Stop } catch { throw 'not valid JSON' }
    }
    if ($null -eq $j -or $j -isnot [Management.Automation.PSCustomObject]) { throw 'not a JSON object' }
    $props = @{}
    foreach ($p in $j.PSObject.Properties) { $props[$p.Name] = $p.Value }
    function IsInt($n) { return ($n -is [int] -or $n -is [long] -or $n -is [decimal] -or $n -is [double]) -and ([double]$n % 1 -eq 0) }
    $checkUrl = {
        param($k)
        $u = $props[$k]
        if ($u -isnot [string] -or $u.Length -gt 512 -or $u -match '[\s\x00-\x1f\x7f"''`\\]') { throw "${k}: not a plain URL" }
        $m = [regex]::Match($u, '^(https|http)://([A-Za-z0-9.-]+)(:[0-9]{1,5})?(/[^#?]*)?(\?[^#]*)?(#[A-Za-z0-9_-]*)?$')
        if (-not $m.Success) { throw "${k}: not an http(s) URL" }
        $h = $m.Groups[2].Value.ToLowerInvariant()
        if ($m.Groups[1].Value -ceq 'http') {
            if (-not ($local -and ($h -eq '127.0.0.1' -or $h -eq 'localhost'))) { throw "${k}: https only" }
            return $u
        }
        if ($m.Groups[3].Success) { throw "${k}: no port numbers" }
        $ok = $false
        foreach ($a in $hosts) { $a = $a.ToLowerInvariant(); if ($h -eq $a -or $h.EndsWith('.' + $a)) { $ok = $true } }
        if (-not $ok) { throw "${k}: host $h is not on the allowlist" }
        return $u
    }
    $out = New-Object System.Collections.Generic.List[string]
    foreach ($k in @('game_url', 'pack_url', 'help_url', 'pack_help_url', 'quest_apk_url', 'quest_help_url')) {
        if ($props.ContainsKey($k)) { $out.Add("$k`t" + (& $checkUrl $k)) }
    }
    if ($props.ContainsKey('game_min_bytes')) {
        $n = $props['game_min_bytes']
        if (-not (IsInt $n) -or [double]$n -lt 1e6 -or [double]$n -gt 1e10) { throw 'game_min_bytes: not a whole number of bytes (1 MB..10 GB)' }
        $out.Add("game_min_bytes`t" + ([long]$n).ToString($script:INV))
    }
    if ($props.ContainsKey('message')) {
        $msg = $props['message']
        if ($msg -isnot [string] -or $msg.Length -gt 300 -or $msg -match '[\x00-\x1f\x7f]') { throw 'message: plain text of at most 300 characters' }
        if ($msg) { $out.Add("message`t$msg") }
    }
    if ($props.ContainsKey('pack_parts')) {
        $pp = $props['pack_parts']
        if ($pp -isnot [array] -or $pp.Count -lt 1 -or $pp.Count -gt 8) { throw 'pack_parts: a list of 1 to 8 parts' }
        for ($i = 0; $i -lt $pp.Count; $i++) {
            $x = $pp[$i]
            if ($null -eq $x -or $x -isnot [Management.Automation.PSCustomObject]) { throw "pack_parts[$i]: not an object" }
            $nm = $x.PSObject.Properties['name']; $by = $x.PSObject.Properties['bytes']; $sh = $x.PSObject.Properties['sha256']
            if (-not $nm -or $nm.Value -isnot [string] -or $nm.Value -cnotmatch '^[A-Za-z0-9._-]{1,80}\.zip$' -or $nm.Value.Contains('..')) { throw "pack_parts[$i].name" }
            if (-not $by -or -not (IsInt $by.Value) -or [double]$by.Value -lt 1 -or [double]$by.Value -gt 1e10) { throw "pack_parts[$i].bytes" }
            if (-not $sh -or $sh.Value -isnot [string] -or $sh.Value -cnotmatch '^[0-9a-f]{64}$') { throw "pack_parts[$i].sha256" }
            $out.Add("part`t" + $nm.Value + "`t" + ([long]$by.Value).ToString($script:INV) + "`t" + $sh.Value)
        }
    }
    $isSha = { param($v) ($v -is [string]) -and ($v -cmatch '^[0-9a-f]{64}$') }
    $isBytes = { param($v) (IsInt $v) -and [double]$v -ge 1 -and [double]$v -le 1e10 }
    if ($props.ContainsKey('quest_apk')) {
        $x = $props['quest_apk']
        if ($null -eq $x -or $x -isnot [Management.Automation.PSCustomObject]) { throw 'quest_apk: not an object' }
        $g = @{}; foreach ($q in $x.PSObject.Properties) { $g[$q.Name] = $q.Value }
        if ($g['name'] -isnot [string] -or $g['name'] -cnotmatch '^[A-Za-z0-9._-]{1,80}\.apk$' -or $g['name'].Contains('..')) { throw 'quest_apk.name' }
        if (-not (& $isBytes $g['bytes'])) { throw 'quest_apk.bytes' }
        if (-not (& $isSha $g['sha256'])) { throw 'quest_apk.sha256' }
        if (-not (IsInt $g['version_code']) -or [double]$g['version_code'] -lt 1 -or [double]$g['version_code'] -gt 2100000000) { throw 'quest_apk.version_code' }
        if ($g['version'] -isnot [string] -or $g['version'] -cnotmatch '^[0-9A-Za-z.+-]{1,32}$') { throw 'quest_apk.version' }
        $out.Add("quest_apk`t" + $g['name'] + "`t" + ([long]$g['bytes']).ToString($script:INV) + "`t" + $g['sha256'] + "`t" + ([long]$g['version_code']).ToString($script:INV) + "`t" + $g['version'])
    }
    foreach ($k in @('adb_mac', 'adb_win')) {
        if (-not $props.ContainsKey($k)) { continue }
        $x = $props[$k]
        if ($null -eq $x -or $x -isnot [Management.Automation.PSCustomObject]) { throw "${k}: not an object" }
        $g = @{}; foreach ($q in $x.PSObject.Properties) { $g[$q.Name] = $q.Value }
        $props["$k.url"] = $g['url']
        $u = & $checkUrl "$k.url"
        if ($u -notmatch '\.zip$') { throw "$k.url: not a zip" }
        if (-not (& $isBytes $g['bytes'])) { throw "$k.bytes" }
        if (-not (& $isSha $g['sha256'])) { throw "$k.sha256" }
        $out.Add("$k`t$u`t" + ([long]$g['bytes']).ToString($script:INV) + "`t" + $g['sha256'])
    }
    # latest: the newest version per platform, for the new-version notice at start-up (as links.js):
    #   "latest": {"windows": {"version": "0.8.5", "url": "https://github.com/ameliaaura/uareforged/releases/tag/v0.8.5"}, ...}
    # Checked on its own: a problem here drops only this field (one "latest_ignored" line with the reason); the links
    # above still count. Apps before 0.8.5 skip the key (they read only the keys they know).
    if ($props.ContainsKey('latest')) {
        $why = ''; $lv = $props['latest']
        if ($null -eq $lv -or $lv -isnot [Management.Automation.PSCustomObject]) { $why = 'latest: not an object' }
        else {
            $e = $lv.PSObject.Properties | Where-Object { $_.Name -ceq $plat } | Select-Object -First 1
            if ($e) {
                $e = $e.Value
                if ($null -eq $e -or $e -isnot [Management.Automation.PSCustomObject]) { $why = "latest.${plat}: not an object" }
                else {
                    $ev = $e.PSObject.Properties['version']; $eu = $e.PSObject.Properties['url']
                    if (-not $ev -or $ev.Value -isnot [string] -or $ev.Value -cnotmatch '^[0-9]{1,6}(\.[0-9]{1,6}){1,3}\z') { $why = "latest.$plat.version" }
                    elseif (-not $eu -or -not (Test-ReleaseUrl $eu.Value)) { $why = "latest.$plat.url" }
                    else {
                        $out.Add("latest`t" + $ev.Value + "`t" + $eu.Value)
                        # update (0.8.5 and later): the signed one-click update for this platform. Only its shape is
                        # checked here; Update-Verify checks the signature, the manifest and the file. A bad one drops
                        # only the update.
                        $up = $e.PSObject.Properties['update']
                        if ($up) {
                            $uw = Test-UpdateShape $up.Value $local
                            if ($uw) { $out.Add("latest_update_ignored`tlatest.$plat.update$uw") }
                            else { $out.Add("latest_update`t" + $up.Value.url + "`t" + $up.Value.manifest + "`t" + $up.Value.sig) }
                        }
                    }
                }
            }
        }
        if ($why) { $out.Add("latest_ignored`t$why") }
    }
    # pack_patches (0.8.6 and later): small signed updates of an installed Reforge pack (as links.js patchesWhy). Only the
    # shape is checked here (Pack-PatchCheck checks the signature, the manifest and the file). A problem drops only this
    # field (one "pack_patches_ignored" line); apps before 0.8.6 skip the key (they read only the keys they know).
    if ($props.ContainsKey('pack_patches')) {
        $pw = Test-PatchesShape $props['pack_patches'] $hosts $local
        if ($pw) { $out.Add("pack_patches_ignored`t$pw") }
        else {
            foreach ($x in $props['pack_patches']) {
                $out.Add("pack_patch`t$($x.from)`t$($x.to)`t$($x.name)`t$($x.url)`t" + ([long]$x.bytes).ToString($script:INV) + "`t$($x.sha256)`t$($x.manifest)`t$($x.sig)")
            }
        }
    }
    return $out.ToArray()
}

# Test-PatchesShape <pack_patches> <hosts> <allow local>: a list of 1 to 8 entries {from, to, name, url, bytes, sha256,
# manifest, sig}; '' when the shape is fine, else the reason (as links.js patchesWhy)
function Test-PatchesShape($p, [string[]]$hosts, [bool]$local) {
    if ($p -isnot [array] -or $p.Count -lt 1 -or $p.Count -gt 8) { return 'pack_patches: a list of 1 to 8 entries' }
    for ($i = 0; $i -lt $p.Count; $i++) {
        $x = $p[$i]; $k = "pack_patches[$i]"
        if ($null -eq $x -or $x -isnot [Management.Automation.PSCustomObject]) { return "${k}: not an object" }
        $g = @{}; foreach ($q in $x.PSObject.Properties) { $g[$q.Name] = $q.Value }
        if (-not (Is-Version $g['from'])) { return "$k.from" }
        if (-not (Is-Version $g['to'])) { return "$k.to" }
        $nm = $g['name']
        if ($nm -isnot [string] -or $nm -cnotmatch '^[A-Za-z0-9._-]{1,100}\.zip\z' -or $nm.Contains('..')) { return "$k.name" }
        $u = $g['url']
        if ($u -isnot [string] -or $u.Length -gt 512) { return "$k.url" }
        $m = [regex]::Match($u, '^(https|http)://([A-Za-z0-9.-]+)(:[0-9]{1,5})?((/[A-Za-z0-9._~-]+)+)\z')
        if (-not $m.Success -or $m.Groups[4].Value -match '/\.{1,2}(/|$)' -or -not $m.Groups[4].Value.EndsWith('/' + $nm, [StringComparison]::Ordinal)) { return "$k.url" }
        $h = $m.Groups[2].Value.ToLowerInvariant()
        if ($m.Groups[1].Value -ceq 'http') { if (-not ($local -and $h -eq '127.0.0.1' -and $m.Groups[3].Success)) { return "$k.url" } }
        else {
            $ok = $false
            foreach ($a in $hosts) { $a = $a.ToLowerInvariant(); if ($h -eq $a -or $h.EndsWith('.' + $a)) { $ok = $true } }
            if ($m.Groups[3].Success -or -not $ok) { return "$k.url" }
        }
        $b = $g['bytes']
        if (-not (($b -is [int] -or $b -is [long] -or $b -is [decimal] -or $b -is [double]) -and ([double]$b % 1 -eq 0)) -or [double]$b -lt 1 -or [double]$b -gt 1e10) { return "$k.bytes" }
        if ($g['sha256'] -isnot [string] -or $g['sha256'] -cnotmatch '^[0-9a-f]{64}\z') { return "$k.sha256" }
        if ($g['manifest'] -isnot [string] -or $g['manifest'] -cnotmatch '^[A-Za-z0-9+/]{20,1024}={0,2}\z') { return "$k.manifest" }
        if ($g['sig'] -isnot [string] -or $g['sig'] -cnotmatch '^[A-Za-z0-9+/]{20,200}={0,2}\z') { return "$k.sig" }
    }
    return ''
}

# Test-UpdateShape <update> <allow local>: "update": {"url": "<file>", "manifest": "<base64>", "sig": "<base64>"} (as
# links.js updateWhy): the file on the release page (or http://127.0.0.1 in test runs). '' when the shape is fine.
function Test-UpdateShape($u, [bool]$local) {
    if ($null -eq $u -or $u -isnot [Management.Automation.PSCustomObject]) { return ': not an object' }
    $g = @{}; foreach ($q in $u.PSObject.Properties) { $g[$q.Name] = $q.Value }
    $url = $g['url']
    $ok = (Test-ReleaseUrl $url) -and ($url -cmatch '/[A-Za-z0-9._-]+\.(zip|exe)\z')
    if (-not $ok -and $local -and $url -is [string]) { $ok = $url -cmatch '^http://127\.0\.0\.1:[0-9]{1,5}(/[A-Za-z0-9._~-]+)+\.(zip|exe)\z' }
    if (-not $ok) { return '.url' }
    if ($g['manifest'] -isnot [string] -or $g['manifest'] -cnotmatch '^[A-Za-z0-9+/]{20,1024}={0,2}\z') { return '.manifest' }
    if ($g['sig'] -isnot [string] -or $g['sig'] -cnotmatch '^[A-Za-z0-9+/]{20,200}={0,2}\z') { return '.sig' }
    return ''
}

# Test-ReleaseUrl <url>: the release page the notice opens: https on github.com/ameliaaura/uareforged or
# uareforged.pages.dev only, plain path characters, no "." or ".." segments, no query, no port (as links.js).
function Test-ReleaseUrl($u) {
    if ($u -isnot [string] -or $u.Length -gt 300) { return $false }
    $m = [regex]::Match($u, '^https://(github\.com/ameliaaura/uareforged|uareforged\.pages\.dev)((/[A-Za-z0-9._~-]*)*)(#[A-Za-z0-9_-]*)?\z')
    if (-not $m.Success) { return $false }
    return ($m.Groups[2].Value -notmatch '/\.{1,2}(/|$)')
}

# One read of links.json per start at most. The launcher starts it in the background (Links-Prefetch) as soon as it
# knows the game folder; the setup, the pack, the Quest install and the new-version notice all use that one read.
# A start with the game and the Reforge pack in place used to read nothing; it now reads links.json too (for the
# notice) and says so with "?start" on the address, which the site does not count as a setup (docs/usage-stats.md).
$script:LINKS_PRE = $null; $script:LINKS_PRE_SRC = ''
$script:L_LATEST = ''; $script:L_LATEST_URL = ''; $script:L_UPD_URL = ''; $script:L_UPD_MAN = ''; $script:L_UPD_SIG = ''
$script:L_PATCHES = @(); $script:LINKS_SLOW = $false
function Links-Src { if ($env:UA_LINKS_URL) { return [string]$env:UA_LINKS_URL } return (Conf1 'links_url') }
function Links-CurlArgs([string]$src, [string]$file) {
    $proto = if ($env:UA_LINKS_ALLOW_LOCAL) { '=https,http' } else { '=https' }
    return @('-fsSL', '--proto', $proto, '--proto-redir', $proto, '--max-time', '8', '--connect-timeout', '5',
             '--max-filesize', '16384', '-A', $script:DL_UA, '-o', $file, $src)
}
function Links-Prefetch([bool]$startOnly) {
    if ($script:LINKS_DONE -or $script:LINKS_PRE -or $env:UA_LINKS_FILE) { return }
    if (-not [IO.File]::Exists($script:DL_CONF) -or -not [IO.File]::Exists($script:CURL)) { return }
    $src = Links-Src
    if (-not $src) { return }
    if ($startOnly) { if ($src.Contains('?')) { $src += '&start' } else { $src += '?start' } }
    $pre = Join-Path $SUPPORT 'links.json.pre'
    try {
        if ([IO.File]::Exists($pre)) { [IO.File]::Delete($pre) }
        $script:LINKS_PRE = Start-Curl (Links-CurlArgs $src $pre) $false
        $script:LINKS_PRE_SRC = $src
    } catch { Log "links: could not start the read: $_"; $script:LINKS_PRE = $null }
}

function Links-Load {
    $script:L_GAME_URL = Conf1 'game_url'; $script:L_GAME_MIN = Conf1 'game_min_bytes'; $script:L_GAME_MAX = Conf1 'game_max_bytes'
    $script:L_PACK_URL = Conf1 'url'; $script:L_PACK_PARTS = @(Conf 'part')
    $script:L_HELP = Conf1 'help_url'; $script:L_PACK_HELP = Conf1 'pack_help_url'; $script:L_MESSAGE = ''
    $script:L_QUEST_APK_URL = ''; $script:L_QUEST_APK = ''; $script:L_QUEST_HELP = ''; $script:L_ADB_WIN = ''
    $script:L_LATEST = ''; $script:L_LATEST_URL = ''; $script:L_UPD_URL = ''; $script:L_UPD_MAN = ''; $script:L_UPD_SIG = ''
    $script:L_PATCHES = @()
    $src = Links-Src
    $tmp = Join-Path $SUPPORT 'links.json.tmp'
    $allow = @(Conf 'allow_host')
    $loc = [bool]$env:UA_LINKS_ALLOW_LOCAL
    if ([IO.File]::Exists($tmp)) { [IO.File]::Delete($tmp) }
    $rc = 1
    if ($env:UA_LINKS_FILE) {
        $src = "$env:UA_LINKS_FILE (test file)"
        try { [IO.File]::Copy($env:UA_LINKS_FILE, $tmp, $true); $rc = 0 } catch { $rc = 1 }
    } elseif ($script:LINKS_PRE) {
        # the read started at launch (Links-Prefetch)
        $src = $script:LINKS_PRE_SRC
        while (-not $script:LINKS_PRE.HasExited) { Pump; Start-Sleep -Milliseconds 50 }
        $script:LINKS_PRE.WaitForExit(); $rc = $script:LINKS_PRE.ExitCode; $script:LINKS_PRE = $null
        $pre = Join-Path $SUPPORT 'links.json.pre'
        if ($rc -eq 0 -and [IO.File]::Exists($pre)) { [IO.File]::Copy($pre, $tmp, $true) } else { $rc = 1 }
        if ([IO.File]::Exists($pre)) { [IO.File]::Delete($pre) }
    } elseif ($src) {
        $rc = Run-Curl (Links-CurlArgs $src $tmp) $null
    }
    if ($rc -eq 0 -and [IO.File]::Exists($tmp)) {
        try {
            $lines = Test-LinksJson $tmp $allow $loc 'windows'
            $parts = New-Object System.Collections.Generic.List[string]
            foreach ($l in $lines) {
                $i = $l.IndexOf("`t"); $k = $l.Substring(0, $i); $v = $l.Substring($i + 1)
                switch ($k) {
                    'game_url' { $script:L_GAME_URL = $v } 'game_min_bytes' { $script:L_GAME_MIN = $v } 'pack_url' { $script:L_PACK_URL = $v }
                    'help_url' { $script:L_HELP = $v } 'pack_help_url' { $script:L_PACK_HELP = $v } 'message' { $script:L_MESSAGE = $v }
                    'part' { $parts.Add($v) }
                    'quest_apk_url' { $script:L_QUEST_APK_URL = $v } 'quest_apk' { $script:L_QUEST_APK = $v }
                    'quest_help_url' { $script:L_QUEST_HELP = $v } 'adb_win' { $script:L_ADB_WIN = $v }
                    'latest' { $j = $v.IndexOf("`t"); $script:L_LATEST = $v.Substring(0, $j); $script:L_LATEST_URL = $v.Substring($j + 1) }
                    'latest_ignored' { Log "links: $v (ignored; no new-version notice)" }
                    'latest_update' { $f3 = $v.Split("`t"); $script:L_UPD_URL = $f3[0]; $script:L_UPD_MAN = $f3[1]; $script:L_UPD_SIG = $f3[2] }
                    'latest_update_ignored' { Log "links: $v (ignored; no one-click update)" }
                    'pack_patch' { $script:L_PATCHES += $v }
                    'pack_patches_ignored' { Log "links: $v (ignored; no pack update)" }
                }
            }
            if ($parts.Count -gt 0) { $script:L_PACK_PARTS = $parts.ToArray() }
            Log "links: $src accepted"
            if (-not $env:UA_LINKS_FILE) { $script:LINKS_NET_OK = $true }   # the internet works (for the notices: whose trouble it is)
        } catch {
            Log "links: $src rejected ($($_.Exception.Message)); built-in links used"
            Stats-Error 'links_json_invalid' ''
        }
    } elseif ($src) {
        Log "links: $src not reachable; built-in links used"
    }
    if ([IO.File]::Exists($tmp)) { [IO.File]::Delete($tmp) }
    if ($script:CURL_ERR -and [IO.File]::Exists($script:CURL_ERR)) { [IO.File]::Delete($script:CURL_ERR) }
    if ($env:UA_GAME_URL) { $script:L_GAME_URL = $env:UA_GAME_URL }
    if ($env:UA_PACK_URL) { $script:L_PACK_URL = $env:UA_PACK_URL }
    if ($script:L_PACK_URL -and -not $script:L_PACK_URL.EndsWith('/')) { $script:L_PACK_URL += '/' }
    $script:LINKS_DONE = $true
}

# ---------------------------------------------------------------- the new-version notice (every start)
# Compare-Version <a> <b>: -1, 0 or 1. Up to four numeric parts, missing parts count as 0 (0.8.4 = 0.8.4.0 < 0.8.4.1 < 0.8.5).
function Compare-Version([string]$a, [string]$b) {
    $x = $a.Split('.'); $y = $b.Split('.')
    for ($i = 0; $i -lt 4; $i++) {
        $p = [long]0; $q = [long]0
        if ($i -lt $x.Count) { $p = [long]::Parse($x[$i], $script:INV) }
        if ($i -lt $y.Count) { $q = [long]::Parse($y[$i], $script:INV) }
        if ($p -lt $q) { return -1 }
        if ($p -gt $q) { return 1 }
    }
    return 0
}
function Is-Version([string]$v) { return ($v -cmatch '^[0-9]{1,6}(\.[0-9]{1,6}){1,3}\z') }

# Update-Check: just before the game starts. When links.json names a newer Windows version than this app (app_version
# in downloads.txt, written by build-windows.sh), one dialog: Update now / Later / Don't remind me for this version (kept
# in update-skip.txt; a newer version asks again), with a "What's new" link (opens the release page, the dialog stays).
# Without a one-click update in links.json, or in a copy unpacked from the zip (no Uninstall.exe: it cannot update
# itself), the first button is Download (opens the release page); the zip copy says so and points to the installer,
# which updates with one click from then on. Anything missing, late
# (links.json not read within 2 s of this point), invalid or not newer: no dialog, no delay, the game starts.
# Test runs: UA_UPDATE_AUTO=update|download|later|skip answers the dialog (and opens no browser).
# Links-WaitShort <who>: the background read of links.json gets at most 2 s more from here (then it is stopped); $false
# when it was too slow (then nothing at start waits for it again: no second request, no delay)
# $noKill: waits up to 2 s but leaves a slow read running for the checks after it (sets UPDATE_LATER, returns $false)
function Links-WaitShort([string]$who, [bool]$noKill = $false) {
    if ($script:LINKS_SLOW) { Log "${who}: links.json is slow to answer; skipped"; return $false }
    if (-not $script:LINKS_DONE -and $script:LINKS_PRE) {
        $t0 = [DateTime]::UtcNow
        while (-not $script:LINKS_PRE.HasExited -and ([DateTime]::UtcNow - $t0).TotalMilliseconds -lt 2000) { Start-Sleep -Milliseconds 50 }
        if ($noKill -and -not $script:LINKS_PRE.HasExited) {
            $script:UPDATE_LATER = $true; Log "${who}: links.json is not in yet; asked again later"; return $false
        }
        if (-not $script:LINKS_PRE.HasExited) {
            try { $script:LINKS_PRE.Kill() } catch { }
            $script:LINKS_PRE = $null; $script:LINKS_SLOW = $true
            Log "${who}: links.json is slow to answer; skipped"; return $false
        }
    }
    return $true
}
# Update-Check early: before the launcher, without stopping a slow links.json read; when the answer is not in yet, the
# notice waits for Update-CheckLate (just before the game, where it always was: 2 s more, then stopped)
$script:UPDATE_LATER = $false
function Update-CheckLate { if (-not $script:UPDATE_LATER) { return }; $script:UPDATE_LATER = $false; Update-Check }
function Update-Check([string]$when = '') {
    $mine = Conf1 'app_version'
    if (-not (Is-Version $mine)) { Log 'update check: this build has no version'; return }
    if (-not (Links-WaitShort 'update check' ($when -eq 'early'))) { return }
    if (-not $script:LINKS_DONE) { Links-Load }
    if (-not $script:L_LATEST) { Log 'update check: no version information'; return }
    if ((Compare-Version $script:L_LATEST $mine) -le 0) { Log "update check: $mine is up to date (latest $($script:L_LATEST))"; return }
    $skipFile = Join-Path $SUPPORT 'update-skip.txt'
    $skip = ''
    try { if ([IO.File]::Exists($skipFile)) { $skip = ([IO.File]::ReadAllLines($skipFile) | Select-Object -First 1) } } catch { }
    if ($skip) { $skip = $skip.Trim() }
    if ((Is-Version $skip) -and (Compare-Version $script:L_LATEST $skip) -le 0) { Log "update check: $($script:L_LATEST) is out; not reminding (skipped)"; return }
    # update.ps1 just failed to install this version (it started this launcher again): not offered again this start
    $failFile = Join-Path $SUPPORT 'update-failed.txt'
    if ([IO.File]::Exists($failFile)) {
        $fv = ''; try { $fv = ([IO.File]::ReadAllText($failFile)).Trim(); [IO.File]::Delete($failFile) } catch { }
        if ($fv -eq $script:L_LATEST) { Log "update check: the update to $fv did not install just now; not asking again this start"; return }
    }
    $up = 'Update now'; $dl = 'Download'; $later = 'Later'; $never = "Don't remind me for this version"
    $first = $up; $how = 'Update now downloads it, checks it and starts the new version.'
    $zipCopy = -not [IO.File]::Exists((Join-Path $script:INST 'Uninstall.exe'))
    if ($zipCopy) {
        $first = $dl
        $how = 'This copy was unpacked from the zip, so it cannot update itself. Download opens the download page in your browser: get the installer once, and from then on updates take one click.'
    } elseif (-not $script:L_UPD_URL) { $first = $dl; $how = 'Download opens the download page in your browser.' }
    $b = '' + $env:UA_UPDATE_AUTO
    if ($b) {
        Log "update check: $($script:L_LATEST) is out (this app $mine); test answer $b"
    } else {
        $news = "What's new in $($script:L_LATEST)"
        $script:AskLinkText = $news; $script:AskLinkUrl = $script:L_LATEST_URL
        try {
            $b = (Ask-Ex "A new version of UA Reforged ($($script:L_LATEST)) is out." ("You have version $mine. $how Later starts the game now.`r`n`r`n$news") $first @($never, $later, $first) '' $false '' @() 0).Button
        } finally { $script:AskLinkText = ''; $script:AskLinkUrl = '' }
        Log "update check: $($script:L_LATEST) is out (this app $mine); chose [$(if ($b) { $b } else { 'closed' })]"
    }
    if ($b -eq $up -or $b -eq 'update') {
        if ($script:L_UPD_URL -and -not $zipCopy) { [void](Update-Apply $mine) } else { Update-Page }
    } elseif ($b -eq $dl -or $b -eq 'download') {
        Update-Page
    } elseif ($b -eq $never -or $b -eq 'skip') {
        try { [IO.File]::WriteAllText($skipFile, $script:L_LATEST + "`r`n"); Log "update check: no reminder for $($script:L_LATEST)" } catch { Log "update check: could not save the answer: $_" }
    }
}
function Update-Page {
    if ($env:UA_UPDATE_AUTO -or $env:UA_DIALOG_SNAP) { Log "update page: $($script:L_LATEST_URL) (test run: not opened)" }
    else { Log "update page: $($script:L_LATEST_URL)"; try { Start-Process $script:L_LATEST_URL } catch { Log "could not open the browser: $_" } }
}
# Update-Fail <what went wrong> [extra sentence]: a short notice, then the download page; the current version starts
function Update-Fail([string]$why, [string]$extra = '') {
    Log "update: not installed - $why"
    Dl-UiClose
    try { if ([IO.Directory]::Exists($script:UPDATE_DL)) { Remove-Tree $script:UPDATE_DL } } catch { }
    $msg = "UA Reforged could not update itself: $(No-Paths $why)." + $(if ($extra) { " $extra" } else { '' }) + "`r`n`r`nThe download page opens now, so you can get the new version there. Your current version starts as usual."
    Log ('notice: ' + ($msg -replace '\s+', ' '))
    if (-not $env:UA_UPDATE_AUTO -and -not $env:UA_DIALOG_SNAP) { [void](Ask $msg 'OK' @('OK')) }
    Update-Page
    return $false
}

# ---------------------------------------------------------------- one-click update (signed)
# links.json "latest.windows.update" = the installer's address, a small manifest (name, version, platform, bytes, sha256)
# and an ECDSA P-256 / SHA-256 signature over that manifest, made at release time with the UA Reforged update key. Only
# its public half is in the app (downloads.txt update_key; a build with test hooks also takes update_key_test). The app
# refuses an update whose signature does not check out with one of those keys, whose manifest names another platform or
# a version that is not newer than this app (no downgrade, no replay of an old update), or whose file differs from the
# manifest in size or SHA-256 (the site alone can never push an update). Checked with .NET's ECDsaCng (Windows 10/11).
$script:UPDATE_DL = Join-Path $SUPPORT 'update-download'
$script:UPDATE_HANDED = $false
# Test-UpdateSig <manifest bytes> <DER signature bytes> <base64 public key (DER SubjectPublicKeyInfo, P-256)>
function Test-UpdateSig([byte[]]$data, [byte[]]$der, [string]$keyB64) {
    $spki = [Convert]::FromBase64String($keyB64)
    if ($spki.Length -ne 91 -or $spki[26] -ne 4) { return $false }
    # signature: DER SEQUENCE { INTEGER r, INTEGER s } -> r||s, 32 bytes each
    if ($der.Length -lt 8 -or $der[0] -ne 0x30 -or $der[1] -ne ($der.Length - 2)) { return $false }
    $raw = New-Object byte[] 64; $pos = 2
    for ($n = 0; $n -lt 2; $n++) {
        if ($pos + 2 -gt $der.Length -or $der[$pos] -ne 2) { return $false }
        $len = [int]$der[$pos + 1]; $pos += 2
        if ($len -lt 1 -or $len -gt 33 -or $pos + $len -gt $der.Length) { return $false }
        $start = $pos; $cnt = $len
        while ($cnt -gt 32) { if ($der[$start] -ne 0) { return $false }; $start++; $cnt-- }
        [Array]::Copy($der, $start, $raw, $n * 32 + (32 - $cnt), $cnt)
        $pos += $len
    }
    if ($pos -ne $der.Length) { return $false }
    # public key blob: "ECS1", 32, X, Y
    $blob = New-Object byte[] 72
    [Array]::Copy([byte[]](0x45, 0x43, 0x53, 0x31, 0x20, 0, 0, 0), 0, $blob, 0, 8)
    [Array]::Copy($spki, 27, $blob, 8, 64)
    $key = $null; $ec = $null
    try {
        $key = [Security.Cryptography.CngKey]::Import($blob, [Security.Cryptography.CngKeyBlobFormat]::EccPublicBlob)
        $ec = New-Object Security.Cryptography.ECDsaCng($key)
        $ec.HashAlgorithm = [Security.Cryptography.CngAlgorithm]::Sha256
        return [bool]$ec.VerifyData($data, $raw)
    } catch { return $false } finally { if ($ec) { $ec.Dispose() }; if ($key) { $key.Dispose() } }
}
# Update-Verify <this version>: checks the signature and the manifest; sets $script:U (Name Version Bytes Sha) or
# returns $false with $script:U_WHY
function Update-Verify([string]$mine) {
    $script:U = $null; $script:U_WHY = ''
    try { $man = [Convert]::FromBase64String($script:L_UPD_MAN); $sig = [Convert]::FromBase64String($script:L_UPD_SIG) } catch { $script:U_WHY = "the update's signature is not valid"; return $false }
    $ok = $false
    foreach ($k in @(@(Conf 'update_key') + @(Conf 'update_key_test'))) {
        if ($k -and (Test-UpdateSig $man $sig $k.Trim())) { $ok = $true; break }
    }
    if (-not $ok) { $script:U_WHY = "the update's signature is not valid"; return $false }
    $bad = "the update's manifest is not readable"
    try { $text = (New-Object Text.UTF8Encoding($false, $true)).GetString($man) } catch { $script:U_WHY = $bad; return $false }
    $lines = $text.Split("`n")
    if ($lines[0] -cne 'UA Reforged update 1') { $script:U_WHY = $bad; return $false }
    $g = @{}
    for ($i = 1; $i -lt $lines.Count; $i++) {
        if (-not $lines[$i]) { continue }
        $t = $lines[$i].IndexOf("`t"); if ($t -lt 1) { $script:U_WHY = $bad; return $false }
        $k = $lines[$i].Substring(0, $t)
        if ($g.ContainsKey($k)) { $script:U_WHY = $bad; return $false }
        $g[$k] = $lines[$i].Substring($t + 1)
    }
    if ($g['name'] -cnotmatch '^[A-Za-z0-9._-]{1,100}\z' -or -not (Is-Version $g['version']) -or $g['bytes'] -cnotmatch '^[0-9]{1,11}\z' -or $g['sha256'] -cnotmatch '^[0-9a-f]{64}\z') { $script:U_WHY = $bad; return $false }
    if ($g['platform'] -cne 'windows') { $script:U_WHY = "the update is for another system ($($g['platform']))"; return $false }
    if (-not $g['name'].EndsWith('.exe')) { $script:U_WHY = 'the update is not a Windows installer'; return $false }
    if ((Compare-Version $g['version'] $mine) -le 0) { $script:U_WHY = "the update ($($g['version'])) is not newer than this version ($mine)"; return $false }
    if ($g['version'] -cne $script:L_LATEST) { $script:U_WHY = "the update ($($g['version'])) is not the version the site names ($($script:L_LATEST))"; return $false }
    if ($script:L_UPD_URL.Substring($script:L_UPD_URL.LastIndexOf('/') + 1) -cne $g['name']) { $script:U_WHY = "the update's address does not match its manifest"; return $false }
    $script:U = @{ Name = $g['name']; Version = $g['version']; Bytes = [long]$g['bytes']; Sha = $g['sha256'] }
    return $true
}

# Update-Apply <this version>: download, check, then hand over to update.ps1 (it waits for this launcher to close, runs
# the installer silently into this folder, and starts the new version). Any problem: a short notice, the download page,
# and the current version starts ($false). On success this launcher exits.
function Update-Apply([string]$mine) {
    $script:UPDATE_DL = Join-Path $SUPPORT 'update-download'
    Log "update: $mine -> $($script:L_LATEST) from $($script:L_UPD_URL) (installed in $($script:INST))"
    if (-not [IO.File]::Exists((Join-Path $script:INST 'Uninstall.exe'))) {
        return (Update-Fail 'this copy was unpacked from the zip, not installed' 'Download the new zip, or install UA Reforged with the installer to get one-click updates.')
    }
    $probe = Join-Path $script:INST ('.update-probe-' + $PID)
    try { [IO.File]::WriteAllText($probe, 'x'); [IO.File]::Delete($probe) } catch { return (Update-Fail 'it may not change its own program folder') }
    try { if ([IO.Directory]::Exists($script:UPDATE_DL)) { Remove-Tree $script:UPDATE_DL }; [void][IO.Directory]::CreateDirectory($script:UPDATE_DL) } catch { return (Update-Fail 'its folder could not be created') }
    $script:DL_DIR = $script:UPDATE_DL
    if (-not (Update-Verify $mine)) { return (Update-Fail $script:U_WHY) }
    $u = $script:U
    Log "update: signature and manifest ok ($($u.Name), $($u.Version), $($u.Bytes) bytes)"
    if (Short-Of $SUPPORT ($u.Bytes * 4)) { return (Update-Fail 'there is not enough free disk space') }
    Dl-UiStart "Updating UA Reforged to $($u.Version)"
    if (-not (Dl-Precheck $script:L_UPD_URL 0 0 $u.Bytes $false '4D-5A')) { return (Update-Fail $script:PC_WHY) }
    $f = Join-Path $script:UPDATE_DL $u.Name
    $script:DL_WHAT = 'Downloading the update'; $script:DL_BASE = 0; $script:DL_TOTAL = $u.Bytes; $script:DL_MAXSIZE = $u.Bytes
    $rc = Dl-Fetch $script:L_UPD_URL $f $u.Bytes $u.Sha; $script:DL_MAXSIZE = $null
    if ($rc -eq 130) { Dl-UiClose; try { Remove-Tree $script:UPDATE_DL } catch { }; Log 'update: cancelled; the current version starts'; return $false }
    if ($rc -ne 0) { return (Update-Fail $script:DL_WHY) }
    Dl-Status 92 'Checking the update...'
    if ((File-Size $f) -ne $u.Bytes) { return (Update-Fail 'the downloaded file is not the expected size') }
    $got = Get-Sha256 $f
    if ($got -cne $u.Sha) { return (Update-Fail 'the downloaded file does not match its signature') }
    # downloaded by curl.exe, so Windows has no "from the internet" mark on it; remove one if anything added it
    try { Remove-Item -LiteralPath $f -Stream 'Zone.Identifier' -ErrorAction SilentlyContinue } catch { }
    Dl-Status 97 'Installing the update...'
    # update.ps1 runs from the download folder (the installer replaces the launcher folder)
    $runner = Join-Path $script:UPDATE_DL 'update.ps1'
    try { [IO.File]::Copy((Join-Path $HERE 'update.ps1'), $runner, $true) } catch { return (Update-Fail 'the update helper is missing') }
    $stub = 0
    try { $stub = [int](Get-CimInstance Win32_Process -Filter "ProcessId=$PID" -ErrorAction Stop).ParentProcessId } catch { }
    $ps = Join-Path $env:SystemRoot 'System32\WindowsPowerShell\v1.0\powershell.exe'
    $a = @('-NoLogo', '-NoProfile', '-NonInteractive', '-Sta', '-ExecutionPolicy', 'Bypass', '-WindowStyle', 'Hidden', '-File', $runner,
           '-Setup', $f, '-Inst', $script:INST, '-Version', $u.Version, '-Page', $script:L_LATEST_URL, '-Support', $SUPPORT, '-WaitPids', "$PID,$stub")
    $psi = New-Object System.Diagnostics.ProcessStartInfo
    $psi.FileName = $ps; $psi.Arguments = (($a | ForEach-Object { Quote-Arg ([string]$_) }) -join ' ')
    $psi.UseShellExecute = $false; $psi.CreateNoWindow = $true; $psi.WorkingDirectory = $SUPPORT   # not the download folder: it is removed afterwards
    try { [void][System.Diagnostics.Process]::Start($psi) } catch { return (Update-Fail 'the installer could not be started') }
    Log "update: verified $($u.Name); the installer runs once this launcher has closed"
    Dl-UiClose
    $script:UPDATE_HANDED = $true   # UA-Reforged.ps1 stops here (the game is not started by this launcher)
    return $true
}
# Update-Finish: at every start. Logs when update.ps1 has just installed this version.
function Update-Finish {
    $f = Join-Path $SUPPORT 'update-installed.txt'
    if (-not [IO.File]::Exists($f)) { return }
    try { $v = ([IO.File]::ReadAllText($f)).Trim(); [IO.File]::Delete($f) } catch { return }
    if ($v -eq (Conf1 'app_version')) { Log "update: now running $v" } else { Log "update: expected $v, this is $(Conf1 'app_version')" }
}

# ---------------------------------------------------------------- curl.exe (Windows 10 1803+ / 11)
$script:CURL = Join-Path $env:SystemRoot 'System32\curl.exe'
$script:CURL_EXTRA = $null
function Curl-Extra {
    if ($null -ne $script:CURL_EXTRA) { return $script:CURL_EXTRA }
    $script:CURL_EXTRA = @()
    try {
        # Schannel: an unreachable certificate revocation server must not fail the download (curl 7.70+)
        $v = & $script:CURL -V 2>$null | Select-Object -First 1
        if ($v -match '^curl (\d+)\.(\d+)') {
            if ([int]$Matches[1] -gt 7 -or ([int]$Matches[1] -eq 7 -and [int]$Matches[2] -ge 70)) { $script:CURL_EXTRA = @('--ssl-revoke-best-effort') }
        }
    } catch { }
    return $script:CURL_EXTRA
}

# Every curl.exe goes into one job object that Windows ends together with this launcher (kill on job close): when the
# launcher stops in any way (closed, ended in Task Manager, the system shutting down) curl stops too, so nothing writes
# on to a partial download after it; the partial download stays and the next start carries on from it. (Windows never
# stops child processes on its own.) Only curl goes in: the game and the update installer are not touched.
# Curl-Job makes the job on the first curl start (its code is compiled with the hard links code, above). If it cannot
# be made, curl runs as before and the log says so.
$script:CURL_JOB = [IntPtr]::Zero; $script:CURL_JOB_TRIED = $false
function Curl-Job {
    if ($script:CURL_JOB_TRIED -or -not $script:JOB_CODE) { return $script:CURL_JOB }
    $script:CURL_JOB_TRIED = $true
    try {
        $script:CURL_JOB = [UaReforged.Native]::CreateCurlJob()
        if ($script:CURL_JOB -eq [IntPtr]::Zero) { Log 'curl: not tied to the launcher (the job object could not be made)' }
    } catch {
        $script:CURL_JOB = [IntPtr]::Zero
        Log "curl: not tied to the launcher (job object failed: $($_.Exception.Message))"
    }
    return $script:CURL_JOB
}

# Start-Curl <args>: starts curl.exe hidden; its error text goes to $DL_DIR\curl.last (or the support folder)
function Start-Curl([string[]]$a, [bool]$capture) {
    $errDir = if ($script:DL_DIR) { $script:DL_DIR } else { $SUPPORT }
    $script:CURL_ERR = Join-Path $errDir 'curl.last'
    $all = @(Curl-Extra) + @('--stderr', $script:CURL_ERR) + $a
    $psi = New-Object System.Diagnostics.ProcessStartInfo
    $psi.FileName = $script:CURL
    $psi.Arguments = (($all | ForEach-Object { Quote-Arg ([string]$_) }) -join ' ')
    $psi.UseShellExecute = $false; $psi.CreateNoWindow = $true
    $psi.RedirectStandardOutput = $capture
    $p = [System.Diagnostics.Process]::Start($psi)
    $job = Curl-Job
    if ($job -ne [IntPtr]::Zero) {
        try { if (-not [UaReforged.Native]::AssignToJob($job, $p.Handle)) { Log 'curl: not tied to the launcher (job object refused)' } } catch { }
    }
    return $p
}

# Run-Curl <args> <[ref] stdout or $null>: runs to the end (the window keeps answering); returns the exit code
# Run-Curl <args> <output ref> [file, cap]: with a cap, curl is stopped once <file> passes <cap> bytes (then 0 when the
# file holds at least 1 KB: the link check only needs the start of the file)
function Run-Curl([string[]]$a, $outRef, [string]$capFile = '', [long]$cap = 0) {
    if (-not [IO.File]::Exists($script:CURL)) { return 2 }
    $p = Start-Curl $a ($null -ne $outRef)
    $task = $null
    if ($null -ne $outRef) { $task = $p.StandardOutput.ReadToEndAsync() }
    while (-not $p.HasExited) {
        if ($cap -gt 0 -and (File-Size $capFile) -gt $cap) {
            try { $p.Kill() } catch { }; $p.WaitForExit()
            if ($null -ne $outRef) { try { $outRef.Value = $task.Result } catch { } }
            return 0
        }
        Pump; Start-Sleep -Milliseconds $(if ($cap -gt 0) { 10 } else { 100 })
    }
    $p.WaitForExit()
    if ($null -ne $outRef) { $outRef.Value = $task.Result }
    return $p.ExitCode
}

function Curl-LastError {
    try { $l = @([IO.File]::ReadAllLines($script:CURL_ERR) | Where-Object { $_ }); if ($l.Count) { return ($l[-1] -replace '^curl: \(\d+\) ', '') } } catch { }
    return ''
}

# ---------------------------------------------------------------- progress window + cancel
function Pump { if ($script:UI) { [Windows.Forms.Application]::DoEvents() } }

# During "Download and play" (SETUP_ON) one window stays open for every step: each step's 0-100 % is mapped into its
# share of the whole (SETUP_BASE + SETUP_SPAN) and SETUP_STEP is the stage line.
function Dl-Status([int]$pct, [string]$text) {
    if ($script:SETUP_ON) {
        if ($text -eq 'done') { return }
        $pct = $script:SETUP_BASE + [int]($pct * $script:SETUP_SPAN / 100)
    }
    $script:DL_TEXT = $text; $script:DL_PCT = $pct
    if ($script:UI) {
        $script:UI_BAR.Value = [math]::Max(0, [math]::Min(100, $pct))
        $script:UI_TEXT.Text = $text
        $script:UI_STAGE.Text = $(if ($script:SETUP_ON) { $script:SETUP_STEP } else { '' })
        Pump
        if ($env:UA_DIALOG_SNAP -and $text -like 'Downloading*' -and -not $script:UI_SNAPPED) { $script:UI_SNAPPED = $true; Snap-Form $script:UI 'progress' }
    }
}

function Dl-UiStart([string]$title) {
    $script:DL_CANCEL = $false
    if ($script:SETUP_ON -and $script:UI) { Dl-Status 0 'Checking the download link...'; return }
    $script:UI = $null; $script:UI_SNAPPED = $false
    if (-not $env:UA_PACK_NOUI) {
        $f = New-Object Windows.Forms.Form
        $f.Text = 'UA Reforged'; $f.FormBorderStyle = 'FixedDialog'; $f.MaximizeBox = $false; $f.MinimizeBox = $true
        $f.StartPosition = 'CenterScreen'; $f.ClientSize = New-Object Drawing.Size(460, 172)
        $f.Font = New-Object Drawing.Font('Segoe UI', 9.5)
        if ($script:ICON) { $f.Icon = $script:ICON }
        $t = New-Object Windows.Forms.Label; $t.Text = $title; $t.AutoSize = $false
        $t.SetBounds(16, 14, 428, 22); $t.Font = New-Object Drawing.Font('Segoe UI', 10, [Drawing.FontStyle]::Bold)
        $g = New-Object Windows.Forms.Label; $g.AutoSize = $false; $g.SetBounds(16, 40, 428, 20); $g.ForeColor = [Drawing.SystemColors]::GrayText
        $s = New-Object Windows.Forms.Label; $s.AutoSize = $false; $s.SetBounds(16, 62, 428, 22)
        $bar = New-Object Windows.Forms.ProgressBar; $bar.SetBounds(16, 90, 428, 20); $bar.Minimum = 0; $bar.Maximum = 100
        $c = New-Object Windows.Forms.Button; $c.Text = 'Cancel'; $c.SetBounds(348, 126, 96, 30)
        $c.Add_Click({ $script:DL_CANCEL = $true; $script:UI_TEXT.Text = 'Stopping...' })
        $f.Add_FormClosing({ param($s2, $e2) if (-not $script:UI_CLOSING) { $e2.Cancel = $true; $script:DL_CANCEL = $true } })
        $f.Controls.AddRange(@($t, $g, $s, $bar, $c))
        $f.CancelButton = $c
        $script:UI_TEXT = $s; $script:UI_STAGE = $g; $script:UI_BAR = $bar; $script:UI_CLOSING = $false
        $script:UI = $f
        # testing (UA_DIALOG_SNAP): drawn into a PNG mid-download, never shown
        if ($env:UA_DIALOG_SNAP) { $null = $f.Handle } else { $f.Show(); $f.Activate() }
    }
    Dl-Status 0 'Checking the download link...'
}

# Dl-UiEnd: a step is over (the setup window stays open for the next step); Dl-UiClose: the window goes now
function Dl-UiEnd { if (-not $script:SETUP_ON) { Dl-UiClose } }
function Dl-UiClose {
    if ($script:UI) { $script:UI_CLOSING = $true; $script:UI.Close(); $script:UI.Dispose(); $script:UI = $null }
}

# Dl-Wait <process>: wait for a background job; 130 = the player pressed Cancel
# Dl-Redir: curl's redirect arguments. $script:DL_NOREDIR (pack updates): no redirect at all and https only (http only to
# 127.0.0.1 in test runs), so the file comes from the checked address itself; else up to 8 redirects as before.
function Dl-Redir {
    if ($script:DL_NOREDIR) { return @('--max-redirs', '0', '--proto', $(if ($env:UA_LINKS_ALLOW_LOCAL) { '=https,http' } else { '=https' })) }
    return @('-L', '--max-redirs', '8')
}
function Dl-Wait($p) {
    while (-not $p.HasExited) {
        if ($script:DL_CANCEL) { try { $p.Kill() } catch { }; $p.WaitForExit(); return 130 }
        if ($script:DL_PROGRESS) { & $script:DL_PROGRESS }
        # a download with a known size never grows past it (also when the server sends no length)
        if ($script:DL_MAXSIZE -and $script:DL_FILE -and (File-Size $script:DL_FILE) -gt $script:DL_MAXSIZE) { try { $p.Kill() } catch { }; $p.WaitForExit(); return 63 }
        Pump; Start-Sleep -Milliseconds 250
    }
    $p.WaitForExit()
    return $p.ExitCode
}

function File-Size([string]$f) { if ([IO.File]::Exists($f)) { return (New-Object IO.FileInfo($f)).Length } return [long]0 }

function Dl-Progress {
    $now = $script:DL_BASE + (File-Size $script:DL_FILE)
    # testing only: UA_TEST_CANCEL_MB=<n> presses Cancel once this download step has passed n MB
    if ($env:UA_TEST_CANCEL_MB -and $now -ge [long]$env:UA_TEST_CANCEL_MB * 1000000) { $script:DL_CANCEL = $true }
    if ($script:DL_TOTAL -gt 0) { Dl-Status ([int]($now * 90 / $script:DL_TOTAL)) ("{0}: {1} of {2}" -f $script:DL_WHAT, (Human $now), (Human $script:DL_TOTAL)) }
    else { Dl-Status 5 ("{0}: {1}" -f $script:DL_WHAT, (Human $now)) }
}

# ---------------------------------------------------------------- link check: Dl-Precheck <url> <min> <max> <exact>
# sets PC_SIZE (0 = unknown), PC_RANGES (1/0), PC_TAG (the server's ETag or Last-Modified: which version of the file);
# on failure returns $false with PC_WHY in plain words and PC_NET = 1 when it was the connection or a passing server problem
function Dl-Precheck([string]$url, [long]$min = 0, [long]$max = 0, [long]$exact = 0, [bool]$quiet = $false, [string]$want = '50-4B-03-04') {
    $h = Join-Path $script:DL_DIR 'check.h'; $b = Join-Path $script:DL_DIR 'check.b'
    $script:PC_SIZE = [long]0; $script:PC_RANGES = 0; $script:PC_TAG = ''; $script:PC_WHY = ''; $script:PC_NET = 0; $script:ST_DETAIL = ''; $script:PC_LOCAL = 0
    # the link check's own small files: a folder that cannot be written is this computer's trouble, not the connection
    try { foreach ($x in @($h, $b)) { if ([IO.File]::Exists($x)) { [IO.File]::Delete($x) } }; [IO.File]::WriteAllText($h, ''); [IO.File]::WriteAllText($b, '') }
    catch {
        $script:PC_WHY = switch (Local-Why $script:DL_DIR) { 'space' { $script:WHY_SPACE } 'perm' { $script:WHY_PERM } default { $script:WHY_SAVE } }
        $script:PC_LOCAL = 1; Log "link check: $url -> $($script:PC_WHY) (its small files: $($_.Exception.Message))"; return $false
    }
    if (-not [IO.File]::Exists($script:CURL)) {
        $script:PC_WHY = 'this version of Windows has no curl.exe (Windows 10 version 1803 or newer is needed)'
        Log "link check: $url -> $($script:PC_WHY)"; return $false
    }
    $w = ''
    # at most 64 KB is kept, even from a server that ignores the range (curl is stopped once the file passes that)
    $rc = Run-Curl (@('-sS') + (Dl-Redir) + @('--max-time', '20', '--connect-timeout', '10', '-r', '0-1023', '-A', $script:DL_UA,
                     '-D', $h, '-o', $b, '-w', '%{http_code}\t%{content_type}', $url)) ([ref]$w) $b 65536
    $i = $w.IndexOf("`t")
    if ($i -ge 0) { $code = $w.Substring(0, $i); $type = $w.Substring($i + 1).ToLowerInvariant() } else { $code = $w; $type = '' }
    if (-not $code -and [IO.File]::Exists($h)) {
        # curl was stopped at the cap before it could print the status: take it from the saved headers (the last response)
        foreach ($line in [IO.File]::ReadAllLines($h)) {
            if ($line -match '^HTTP/\S+\s+(\d{3})') { $code = $Matches[1]; $type = '' }
            elseif ($line -match '^(?i)content-type:\s*([^;\s]*)') { $type = $Matches[1].ToLowerInvariant() }
        }
    }
    if ($rc -eq 23) {
        # curl could not write the first 1 KB: this computer, not the connection
        $script:PC_WHY = switch (Local-Why $script:DL_DIR) { 'space' { $script:WHY_SPACE } 'perm' { $script:WHY_PERM } default { $script:WHY_SAVE } }
        $script:PC_LOCAL = 1; Log "link check: $url -> $($script:PC_WHY) (curl 23)"; return $false
    }
    if ($rc -ne 0) {
        $script:ST_DETAIL = "$rc"; $script:PC_NET = 1
        switch ($rc) {
            6 { $script:PC_WHY = 'the server name could not be found' }
            7 { $script:PC_WHY = 'the server could not be reached' }
            28 { $script:PC_WHY = 'the server did not answer in time' }
            { $_ -in 35, 51, 60 } { $script:PC_WHY = 'the secure connection failed' }
            default { $script:PC_WHY = "the connection failed (curl $rc)" }
        }
        Log "link check: $url -> $($script:PC_WHY)"; return $false
    }
    if ($code -ne '200' -and $code -ne '206') {
        if ($code -match '^(408|429|5\d\d)$') { $script:PC_NET = 1 }
        $script:ST_DETAIL = "$code"; $script:PC_WHY = "the server answered HTTP $code instead of the file"; Log "link check: $url -> $($script:PC_WHY)"; return $false
    }
    if ($type -like 'text/html*' -or $type -like 'application/xhtml*') { $script:PC_WHY = 'the link now leads to a web page, not to the file'; Log "link check: $url -> $($script:PC_WHY) ($type)"; return $false }
    $magic = ''
    $wn = [int](($want.Length + 1) / 3)
    try { $fs = [IO.File]::OpenRead($b); $buf = New-Object byte[] $wn; $n = $fs.Read($buf, 0, $wn); $fs.Dispose(); if ($n -eq $wn) { $magic = [BitConverter]::ToString($buf) } } catch { }
    if ($magic -ne $want) { $script:PC_WHY = $(if ($want -eq '50-4B-03-04') { 'the link does not lead to a zip file' } else { 'the link does not lead to the expected file' }); Log "link check: $url -> $($script:PC_WHY)"; return $false }
    # the last response's headers (redirects come first)
    $cr = ''; $cl = ''; $et = ''; $lm = ''
    if ([IO.File]::Exists($h)) {
        foreach ($line in [IO.File]::ReadAllLines($h)) {
            if ($line -match '^HTTP/') { $cr = ''; $cl = ''; $et = ''; $lm = '' }
            elseif ($line -match '^(?i)content-range:\s*(.*)$') { $cr = $Matches[1].Trim() }
            elseif ($line -match '^(?i)content-length:\s*(.*)$') { $cl = $Matches[1].Trim() }
            elseif ($line -match '^(?i)etag:\s*(.*)$') { $et = $Matches[1].Trim() }
            elseif ($line -match '^(?i)last-modified:\s*(.*)$') { $lm = $Matches[1].Trim() }
        }
    }
    $tg = if ($et) { $et } else { $lm }
    $tg = $tg -replace '[^A-Za-z0-9 ,:/"._+=-]', ''; if ($tg.Length -gt 120) { $tg = $tg.Substring(0, 120) }
    $script:PC_TAG = $tg
    $sz = if ($code -eq '206') { $script:PC_RANGES = 1; ($cr -split '/')[-1] } else { $cl }
    $parsed = [long]0
    if ([long]::TryParse($sz, [ref]$parsed)) { $script:PC_SIZE = $parsed } else { $script:PC_SIZE = [long]0 }
    if ($script:PC_SIZE -gt 0) {
        if ($min -gt 0 -and $script:PC_SIZE -lt $min) { $script:PC_WHY = "the file on the server is far too small ($(Human $script:PC_SIZE))" }
        if ($max -gt 0 -and $script:PC_SIZE -gt $max) { $script:PC_WHY = "the file on the server is far too big ($(Human $script:PC_SIZE))" }
        if ($exact -gt 0 -and $script:PC_SIZE -ne $exact) { $script:PC_WHY = "the file on the server is not the expected one (size $($script:PC_SIZE), expected $exact)" }
        if ($script:PC_WHY) { Log "link check: $url -> $($script:PC_WHY)"; return $false }
    }
    if (-not $quiet) { Log "link check: $url ok (HTTP $code, $(if ($type) { $type } else { 'no type' }), size $($script:PC_SIZE), ranges $($script:PC_RANGES))" }
    return $true
}

# ---------------------------------------------------------------- download: Dl-Fetch <url> <file> [bytes] [sha256]
# The file grows in DL_PARTS\<name>.part; <name>.part.id says which file it belongs to (size, SHA-256 and the server's
# version tag), so a partial download survives a Cancel, a failed try and a restart of the app, and the next try carries
# on where it stopped (HTTP range request) when the server allows it and the file is still the same version; else it
# starts over. A dropped connection, a stall (under 1 KB/s for 60 s) or a cut-short transfer is retried at once,
# carrying on: up to 5 tries in a row that bring nothing new, with waits of 3, 6, 12 and 24 s between them (one
# connection at a time: polite to the hosts), at most 40 tries in all. A server that ignores the range (200) or refuses
# it (416) is downloaded from the start. The file is used only when its size (and SHA-256, when given) match; a
# complete download with the wrong SHA-256 is fetched once more from the start.
# Returns 0 (the file is at <file>), 130 (cancelled; the partial download stays), or 1 with DL_WHY and DL_NET = 1 when
# the connection kept failing (the partial download stays: offer Try again), else DL_NET = 0 (DL_BADSUM = 1: wrong SHA-256).
function Dl-Part([string]$f) { return (Join-Path $script:DL_PARTS ([IO.Path]::GetFileName($f) + '.part')) }
function Dl-PartId([long]$bytes, [string]$sum) {
    $t = if ($script:PC_TAG) { $script:PC_TAG } else { '-' }; $h = if ($sum) { $sum } else { '-' }
    return "bytes=$bytes sha256=$h tag=$t"
}
function Del-File([string]$f) { if ([IO.File]::Exists($f)) { [IO.File]::Delete($f) } }
function Dl-Sleep([int]$secs) { # a wait the Cancel button can end ($false)
    for ($k = 0; $k -lt $secs * 4; $k++) { if ($script:DL_CANCEL) { return $false }; Pump; Start-Sleep -Milliseconds 250 }
    return (-not $script:DL_CANCEL)
}
# Dl-Stream <curl process> <file> <cap>: copies curl's output to the end of <file>, never more than <cap> bytes (63 when
# the server sends more), 130 on Cancel, else curl's exit code
# (any failure opening, writing, flushing or closing the file: curl is stopped and reaped, and it returns 23 = this
# computer's trouble, so the caller's normal failure path runs and closes its window)
function Dl-Stream($proc, [string]$file, [long]$cap) {
    $out = $null
    try {
        $out = New-Object IO.FileStream($file, [IO.FileMode]::Append, [IO.FileAccess]::Write, [IO.FileShare]::Read)
        $in = $proc.StandardOutput.BaseStream; $buf = New-Object byte[] 65536; $tot = [long]0
        $task = $in.ReadAsync($buf, 0, $buf.Length)
        while ($true) {
            if ($task.Wait(250)) {
                $n = $task.Result
                if ($n -le 0) { break }
                try {
                    if ($tot + $n -gt $cap) { $out.Write($buf, 0, [int]($cap - $tot)); try { $proc.Kill() } catch { }; $proc.WaitForExit(); return 63 }
                    $out.Write($buf, 0, $n); $tot += $n
                } catch { Log "download: writing failed: $($_.Exception.Message)"; try { $proc.Kill() } catch { }; $proc.WaitForExit(); return 23 }
                $task = $in.ReadAsync($buf, 0, $buf.Length)
            }
            if ($script:DL_CANCEL) { try { $proc.Kill() } catch { }; $proc.WaitForExit(); return 130 }
            $out.Flush(); if ($script:DL_PROGRESS) { & $script:DL_PROGRESS }
            Pump
        }
        $out.Dispose(); $out = $null
    } catch {
        Log "download: the file could not be written: $($_.Exception.Message)"
        try { $proc.Kill() } catch { }; try { $proc.WaitForExit() } catch { }
        if ($out) { try { $out.Dispose() } catch { } }
        return 23
    } finally { if ($out) { try { $out.Dispose() } catch { } } }
    $proc.WaitForExit()
    return $proc.ExitCode
}
function Dl-Fetch([string]$url, [string]$f, [long]$want = 0, [string]$sum = '') {
    $script:DL_WHY = ''; $script:DL_NET = 0; $script:DL_BADSUM = 0; $script:DL_LOCAL = 0
    $errAll = Join-Path $script:DL_DIR 'curl.err'
    $waits = @(3, 6, 12, 24); if ($env:UA_DL_WAITS) { $waits = @($env:UA_DL_WAITS -split '\s+' | Where-Object { $_ } | ForEach-Object { [int]$_ }) }
    $stall = if ($env:UA_DL_STALL_SECS) { [string][int]$env:UA_DL_STALL_SECS } else { '60' }
    $name = [IO.Path]::GetFileName($f)
    try { [void][IO.Directory]::CreateDirectory($script:DL_PARTS) } catch { $script:DL_WHY = 'the download folder could not be created'; return 1 }
    $p = Dl-Part $f; $id = Dl-PartId $want $sum
    if ([IO.File]::Exists($p)) {
        $old = ''; try { $old = [IO.File]::ReadAllText("$p.id").Trim() } catch { }
        if ($want -gt 0 -and $script:PC_RANGES -eq 1 -and $old -eq $id -and (File-Size $p) -le $want) {
            Log "download: carrying on from $(Human (File-Size $p)) of $(Human $want) ($name)"
        } else {
            Log "download: the partial download of $name is for another version of the file or cannot be resumed; starting over"
            Del-File $p
        }
    }
    try {
        $cur = ''; try { $cur = [IO.File]::ReadAllText("$p.id").Trim() } catch { }
        if ($cur -ne $id) { [IO.File]::WriteAllText("$p.id.tmp", $id + "`n"); Del-File "$p.id"; [IO.File]::Move("$p.id.tmp", "$p.id") }
    } catch {
        try { Del-File "$p.id.tmp" } catch { }
        # the download folder cannot be written: this computer's trouble, not the connection (nothing retried)
        $script:DL_WHY = switch (Local-Why $script:DL_PARTS) { 'space' { $script:WHY_SPACE } 'perm' { $script:WHY_PERM } default { $script:WHY_SAVE } }
        $script:DL_LOCAL = 1; Log "download: $url -> $($script:DL_WHY) ($($_.Exception.Message))"; return 1
    }
    $script:DL_FILE = $p; $script:DL_PROGRESS = { Dl-Progress }; Dl-Progress
    $tries = 0; $fails = 0; $redo = $false
    while ($true) {
        $have = File-Size $p; $resume = @()
        if ($have -gt 0 -and $script:PC_RANGES -eq 1) { $resume = @('-C', '-') } elseif ($have -gt 0) { Del-File $p; $have = [long]0 }
        $code = ''
        if ($want -gt 0 -and $have -ge $want) { $rc = 0 }
        elseif ($script:DL_STREAMCAP -and $want -gt 0) {
            # pack updates: curl writes to this launcher, which writes the file and stops at the signed size while the
            # bytes arrive; the status comes from the saved headers
            $hf = Join-Path $script:DL_DIR 'fetch.h'; Del-File $hf
            $a = @('-f', '-sS') + (Dl-Redir) + @('--connect-timeout', '15', '--speed-limit', '1024', '--speed-time', $stall, '-A', $script:DL_UA, '-D', $hf)
            if ($have -gt 0) { $a += @('-C', [string]$have) }
            $proc = Start-Curl ($a + @('-o', '-', $url)) $true
            $rc = Dl-Stream $proc $p ($want - $have)
            if ([IO.File]::Exists($hf)) { foreach ($line in [IO.File]::ReadAllLines($hf)) { if ($line -match '^HTTP/\S+\s+(\d{3})') { $code = $Matches[1] } } }
            try { if ([IO.File]::Exists($script:CURL_ERR)) { [IO.File]::AppendAllText($errAll, [IO.File]::ReadAllText($script:CURL_ERR)) } } catch { }
        }
        else {
            $a = @('-f', '-sS') + (Dl-Redir) + @('--connect-timeout', '15', '--speed-limit', '1024', '--speed-time', $stall)
            if ($script:DL_MAXSIZE) { $a += @('--max-filesize', [string]$script:DL_MAXSIZE) }
            $a += @('-A', $script:DL_UA) + $resume + @('-w', '%{http_code}', '-o', $p, $url)
            $proc = Start-Curl $a $true
            $task = $proc.StandardOutput.ReadToEndAsync()
            $rc = Dl-Wait $proc
            try { $code = ($task.Result -replace '[^0-9]', '') } catch { }
            try { if ([IO.File]::Exists($script:CURL_ERR)) { [IO.File]::AppendAllText($errAll, [IO.File]::ReadAllText($script:CURL_ERR)) } } catch { }
        }
        if ($rc -eq 130) { $script:DL_PROGRESS = $null; Log "download: stopped at $(Human (File-Size $p)); the partial download stays for next time"; return 130 }
        $new = File-Size $p
        # asked to carry on, the server sent the whole file (curl 33) or refused the range (416): start over without ranges
        if ($rc -eq 33 -or $code -eq '416') {
            Log "download: the server does not carry on downloads (curl $rc, HTTP $code); starting over"
            $script:PC_RANGES = 0; Del-File $p; $tries++
            if ($tries -lt 40) { continue }
            $script:DL_WHY = 'the server does not carry on downloads'; $script:DL_PROGRESS = $null; return 1
        }
        if ($rc -eq 0 -and $want -gt 0 -and $new -lt $want) { $rc = 18 }   # closed early without an error
        if ($rc -eq 0) {
            if ($want -gt 0 -and $new -gt $want) { Del-File $p; Del-File "$p.id"; $script:DL_WHY = 'the downloaded file is bigger than expected'; $script:DL_PROGRESS = $null; return 1 }
            if ($sum) {
                $script:DL_PROGRESS = $null
                if ($script:DL_TOTAL -gt 0) { Dl-Status ([int](($script:DL_BASE + $new) * 90 / $script:DL_TOTAL)) "Checking $name..." }
                $got = Get-Sha256 $p
                if ($script:DL_CANCEL) { Log "download: stopped while checking; the download stays for next time"; return 130 }
                if ($got -ne $sum.ToLowerInvariant()) {
                    Del-File $p
                    if (-not $redo) { $redo = $true; Log "download: $name is complete but its SHA-256 does not match; downloading it once more from the start"; $script:DL_PROGRESS = { Dl-Progress }; continue }
                    Del-File "$p.id"; $script:DL_BADSUM = 1; $script:DL_WHY = "a downloaded file is damaged or not the expected file ($name)"; return 1
                }
            }
            try { Del-File $f; [IO.File]::Move($p, $f) } catch { $script:DL_WHY = 'the downloaded file could not be put in place'; $script:DL_PROGRESS = $null; return 1 }
            Del-File "$p.id"; $script:DL_PROGRESS = $null; return 0
        }
        $script:ST_DETAIL = "$rc"
        # curl could not write the file: the disk, not the connection (the partial download stays, nothing retried)
        if ($rc -eq 23) {
            $script:DL_WHY = switch (Local-Why ([IO.Path]::GetDirectoryName($p))) { 'space' { $script:WHY_SPACE } 'perm' { $script:WHY_PERM } default { $script:WHY_SAVE } }
            $script:DL_LOCAL = 1; $script:DL_PROGRESS = $null; Log "download: $url -> $($script:DL_WHY) at $(Human $new)"; return 1
        }
        switch ($rc) {
            28 { $script:DL_WHY = "the download stalled (almost no data for $stall seconds)" }
            { $_ -in 18, 52, 55, 56, 92 } { $script:DL_WHY = 'the connection dropped during the download' }
            6 { $script:DL_WHY = 'the server name could not be found' }
            7 { $script:DL_WHY = 'the server could not be reached' }
            { $_ -in 35, 51, 60 } { $script:DL_WHY = 'the secure connection failed' }
            22 { $script:DL_WHY = "the server stopped serving the file (HTTP $code)" }
            63 { $script:DL_WHY = 'the file on the server is far too big' }
            default { $script:DL_WHY = "the download failed (curl $rc)" }
        }
        if ($rc -eq 63) { Del-File $p; Del-File "$p.id"; $script:DL_PROGRESS = $null; return 1 }
        $tries++
        if ($new - $have -ge 65536) { $fails = 0 } else { $fails++ }
        Log "download: $url -> $($script:DL_WHY) at $(Human $new) (try $tries)"
        # "not found", "forbidden" and the like are not the connection: no point asking again (the partial stays)
        if ($rc -eq 22 -and $code -notmatch '^(408|429|5\d\d)$') { $script:DL_PROGRESS = $null; return 1 }
        if ($fails -ge 5 -or $tries -ge 40) { $script:DL_NET = 1; $script:DL_PROGRESS = $null; return 1 }
        $w = if ($fails -eq 0) { $waits[0] } elseif ($fails - 1 -lt $waits.Count) { $waits[$fails - 1] } else { $waits[-1] }
        $now = $script:DL_BASE + $new
        if ($script:DL_TOTAL -gt 0) { Dl-Status ([int]($now * 90 / $script:DL_TOTAL)) ("{0}: {1} of {2} - it stopped, carrying on in {3} s..." -f $script:DL_WHAT, (Human $now), (Human $script:DL_TOTAL), $w) }
        else { Dl-Status 5 ("{0}: {1} - it stopped, carrying on in {2} s..." -f $script:DL_WHAT, (Human $now), $w) }
        if (-not (Dl-Sleep $w)) { $script:DL_PROGRESS = $null; Log 'download: stopped while waiting; the partial download stays for next time'; return 130 }
    }
}

# Dl-Again <what went wrong> <bytes already here> <bytes in all> [stats code]: the connection kept failing; the partial
# download stays. Asks the player; sets DL_AGAIN = again (Try again: carries on), help (Get help) or later
# (Not now / closed). Testing: UA_RETRY_AUTO=again (or a number n) answers Try again once (n times); then
# UA_NOTICE_AUTO answers (help, later; folder = later).
function Dl-Again([string]$why, [long]$have, [long]$total, [string]$code = '') {
    Dl-UiClose
    if ($code) { Stats-Error $code $script:ST_DETAIL }
    # the server's trouble, not the player's connection: it answered with an error, or it is out of reach while the
    # site's links.json came in fine over the internet this start
    $srv = ($why -like '*answered HTTP *' -or $why -like '*stopped serving the file*') -or
           ($script:LINKS_NET_OK -and ($why -like '*could not be found*' -or $why -like '*could not be reached*' -or $why -like '*did not answer in time*'))
    if ($srv) {
        $msg = $script:T_ERR_SERVER
        if ($have -gt 0 -and $total -gt 0) { $msg += " ($(Human $have) of $(Human $total) are already downloaded.)" }
    } elseif ($have -gt 0) {
        $msg = 'The download keeps stopping. Check your connection and press Try again; it will carry on where it stopped'
        if ($total -gt 0) { $msg += " ($(Human $have) of $(Human $total) are already downloaded)." } else { $msg += '.' }
    } else { $msg = 'The download could not get going. Check your connection and press Try again.' }
    $msg += "`r`n`r`n$($script:T_WRONG) $(No-Paths $why)."
    Log ('notice: ' + ($msg -replace '\s+', ' '))
    $n = 0
    if ($env:UA_RETRY_AUTO -eq 'again') { $n = 1 } elseif ($env:UA_RETRY_AUTO -match '^\d+$') { $n = [int]$env:UA_RETRY_AUTO }
    if ($n -gt 0) { $env:UA_RETRY_AUTO = $(if ($n -gt 1) { [string]($n - 1) } else { '' }); $b = $script:T_BTN_AGAIN }
    elseif ($env:UA_NOTICE_AUTO) { $b = '' + $env:UA_NOTICE_AUTO }
    else { $b = Ask $msg $script:T_BTN_AGAIN @('Not now', $script:T_BTN_HELP, $script:T_BTN_AGAIN) }
    $script:DL_AGAIN = switch ($b) { { $_ -in $script:T_BTN_AGAIN, 'again' } { 'again' } { $_ -in 'help', $script:T_BTN_HELP } { 'help' } default { 'later' } }
    Log "again: $($script:DL_AGAIN)"
}

# ---------------------------------------------------------------- SHA-256 + unzip (the window keeps answering)
function Get-Sha256([string]$f) {
    $sha = [Security.Cryptography.SHA256]::Create(); $fs = [IO.File]::OpenRead($f)
    try {
        $buf = New-Object byte[] (4MB)
        while (($n = $fs.Read($buf, 0, $buf.Length)) -gt 0) {
            [void]$sha.TransformBlock($buf, 0, $n, $null, 0)
            if ($script:DL_CANCEL) { return '' }
            Pump
        }
        [void]$sha.TransformFinalBlock($buf, 0, 0)
        return (([BitConverter]::ToString($sha.Hash)) -replace '-', '').ToLowerInvariant()
    } finally { $fs.Dispose(); $sha.Dispose() }
}

Add-Type -AssemblyName System.IO.Compression, System.IO.Compression.FileSystem
# Expand-Zip <zip> <dest>: 0 ok, 130 cancelled, 1 damaged (or a name that would land outside <dest>)
function Expand-Zip([string]$zip, [string]$dest) {
    $script:ZIP_HR = 0; $script:ZIP_DENIED = $false
    try {
        [void][IO.Directory]::CreateDirectory($dest)
        $root = [IO.Path]::GetFullPath($dest).TrimEnd('\') + '\'
        $z = [IO.Compression.ZipFile]::OpenRead($zip)
        try {
            $buf = New-Object byte[] (1MB); $count = 0
            foreach ($e in $z.Entries) {
                $name = $e.FullName.Replace('/', '\')
                if (-not $name) { continue }
                $target = [IO.Path]::GetFullPath([IO.Path]::Combine($root, $name))
                if (-not $target.StartsWith($root, [StringComparison]::OrdinalIgnoreCase)) { throw "unsafe name in the zip: $($e.FullName)" }
                if ($name.EndsWith('\')) { [void][IO.Directory]::CreateDirectory($target); continue }
                [void][IO.Directory]::CreateDirectory([IO.Path]::GetDirectoryName($target))
                $in = $e.Open(); $out = [IO.File]::Create($target)
                try {
                    $chunk = 0
                    while (($n = $in.Read($buf, 0, $buf.Length)) -gt 0) {
                        $out.Write($buf, 0, $n)
                        if ((++$chunk % 32) -eq 0) { Pump; if ($script:DL_CANCEL) { return 130 } }
                    }
                } finally { $out.Dispose(); $in.Dispose() }
                if ((++$count % 20) -eq 0) { Pump; if ($script:DL_CANCEL) { return 130 } }
            }
        } finally { $z.Dispose() }
        return 0
    } catch {
        $ex = $_.Exception; while ($ex.InnerException -and -not ($ex -is [IO.IOException]) -and -not ($ex -is [UnauthorizedAccessException])) { $ex = $ex.InnerException }
        $script:ZIP_HR = $ex.HResult; $script:ZIP_DENIED = ($ex -is [UnauthorizedAccessException])
        Log "unzip: $zip -> $($_.Exception.Message) (0x$('{0:X8}' -f $ex.HResult))"
        return 1
    }
}

# ---------------------------------------------------------------- Reforge pack: shared files (the Windows install-links.sh)
# Install-PackLinks <pack> <verify>: makes every LINKS.tsv path a hard link of its stored file (a copy where hard links
# are not possible, e.g. some external drives). With verify, also checks the SHA-256 of every linked file.
function Install-PackLinks([string]$pack, [bool]$verify) {
    $list = Join-Path $pack 'LINKS.tsv'
    if (-not [IO.File]::Exists($list)) { Log 'links: LINKS.tsv not found'; return $false }
    $made = 0; $had = 0; $cp = 0; $bad = 0; $sums = @{}; $i = 0; $script:PL_WRITE = 0
    foreach ($line in [IO.File]::ReadAllLines($list)) {
        if (-not $line -or $line.StartsWith('#')) { continue }
        $c = $line.Split("`t")
        if ($c.Count -lt 3 -or $c[0].Contains('..') -or $c[1].Contains('..') -or $c[0].StartsWith('/') -or $c[1].StartsWith('/') -or $c[0].Contains(':') -or $c[1].Contains(':')) {
            Log "links: bad line: $line"; $bad++; continue
        }
        $link = [IO.Path]::Combine($pack, $c[0].Replace('/', '\')); $target = [IO.Path]::Combine($pack, $c[1].Replace('/', '\')); $sum = $c[2].ToLowerInvariant()
        if (-not [IO.File]::Exists($target)) { Log "links: missing in the pack: $($c[1])"; $bad++; continue }
        $how = 'had'
        if ([IO.File]::Exists($link)) { $had++ }
        else {
            try { [void][IO.Directory]::CreateDirectory([IO.Path]::GetDirectoryName($link)); $how = Link-OrCopy $link $target }
            catch { Log "links: could not create $($c[0]): $($_.Exception.Message)"; $bad++; $script:PL_WRITE++; continue }
            if ($how -eq 'link') { $made++ } else { $cp++ }
        }
        if ($verify) {
            # a hard link IS the stored file: hash each stored file once; a copy (or a file that was already there) is hashed itself
            $key = if ($how -eq 'link') { $target } else { $link }
            if (-not $sums.ContainsKey($key)) { $sums[$key] = Get-Sha256 $key }
            if ($script:DL_CANCEL) { return $false }
            if ($sums[$key] -ne $sum) { Log "links: checksum mismatch: $($c[0])"; $bad++ }
        }
        if ((++$i % 200) -eq 0) { Pump }
    }
    Log "links: $made made, $had already there, 0 as symbolic links, $cp copied, $bad problems"
    if ($bad -eq 0) {
        try { [IO.File]::WriteAllText((Join-Path $pack '.links-done'), (Get-Date -Format 'yyyy-MM-dd HH:mm:ss') + "`r`n") }
        catch { Log "links: .links-done could not be written: $($_.Exception.Message)"; $script:PL_WRITE++; return $false }
    }
    return ($bad -eq 0)
}

# ======================================================================== Get the game
# Game-Valid <dir>: the folder holds the original game's DATA and LEVELS with the key files
function Game-Valid([string]$d) {
    $data = Join-Path $d 'DATA'; $levels = Join-Path $d 'LEVELS'
    if (-not [IO.Directory]::Exists($data) -or -not [IO.Directory]::Exists($levels)) { return $false }
    if (-not [IO.File]::Exists((Join-Path $data 'world.ini'))) { return $false }
    foreach ($s in @('SET1', 'SCRIPTS', 'SOUNDS')) { if (-not [IO.Directory]::Exists((Join-Path $data $s))) { return $false } }
    $single = Join-Path $levels 'SINGLE'
    if (-not [IO.Directory]::Exists($single)) { return $false }
    $n = 0
    foreach ($x in [IO.Directory]::EnumerateFiles($single, '*', 'AllDirectories')) { if ((++$n) -ge 10) { break } }
    return ($n -ge 10)
}

# Free-Bytes <folder>: free space for that very folder (the nearest one that exists; GetDiskFreeSpaceEx follows mounted
# volumes and junctions, unlike the drive letter's root), -1 when it cannot be told (a check then never stops anything)
function Free-Bytes([string]$p) {
    if ($env:UA_TEST_FREE_BYTES) { return [long]$env:UA_TEST_FREE_BYTES }   # tests: pretend this much free space
    try {
        if (-not ('UaDiskSpace' -as [type])) {
            Add-Type -TypeDefinition 'using System; using System.Runtime.InteropServices; public static class UaDiskSpace { [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)] public static extern bool GetDiskFreeSpaceEx(string dir, out ulong avail, out ulong total, out ulong free); }'
        }
        $d = [IO.Path]::GetFullPath($p)
        while ($d -and -not [IO.Directory]::Exists($d)) { $d = [IO.Path]::GetDirectoryName($d) }
        if (-not $d) { Log "free space: no folder for $p"; return [long]-1 }
        if (-not $d.EndsWith('\')) { $d += '\' }
        $a = [uint64]0; $t = [uint64]0; $f = [uint64]0
        if ([UaDiskSpace]::GetDiskFreeSpaceEx($d, [ref]$a, [ref]$t, [ref]$f)) { return [long]$a }
        Log "free space: unknown for $d (error $([Runtime.InteropServices.Marshal]::GetLastWin32Error()))"; return [long]-1
    } catch { Log "free space: unknown ($($_.Exception.Message))"; return [long]-1 }
}
# Short-Of <folder> <bytes>: the free space there is known and smaller than that
function Short-Of([string]$p, [long]$need) { $f = Free-Bytes $p; return ($f -ge 0 -and $f -lt $need) }
# Local-Why <folder>: why writing there failed: space (under 100 MB free), perm (a test file cannot be written), other.
# UA_TEST_WRITE_FAIL=space|perm pretends (tests).
function Local-Why([string]$p) {
    if ($env:UA_TEST_WRITE_FAIL) { return [string]$env:UA_TEST_WRITE_FAIL }
    $d = $p; while ($d -and -not [IO.Directory]::Exists($d)) { $d = [IO.Path]::GetDirectoryName($d) }
    if (Short-Of $d 104857600) { return 'space' }
    try { $t = Join-Path $d '.ua-write-probe'; [IO.File]::WriteAllText($t, 'x'); [IO.File]::Delete($t) } catch { return 'perm' }
    return 'other'
}
# Zip-Ok <zip>: every entry of the zip reads through without an error
# Zip-Ok <zip>: 'ok' = every entry reads through, 'bad' = the zip itself is damaged (InvalidDataException), 'unknown' =
# could not tell (the file could not be read: locked, no permission...)
function Zip-Ok([string]$zip) {
    try {
        $z = [IO.Compression.ZipFile]::OpenRead($zip); $buf = New-Object byte[] (1MB)
        try { foreach ($e in $z.Entries) { $in = $e.Open(); try { while ($in.Read($buf, 0, $buf.Length) -gt 0) { } } finally { $in.Dispose() } } } finally { $z.Dispose() }
        return 'ok'
    } catch {
        $ex = $_.Exception; while ($ex.InnerException) { if ($ex -is [IO.InvalidDataException]) { break }; $ex = $ex.InnerException }
        if ($ex -is [IO.InvalidDataException]) { return 'bad' }
        Log "zip check: $zip -> $($_.Exception.Message)"; return 'unknown'
    }
}
# Unpack-Why <unpack folder> <zip>: why Expand-Zip failed: space, local (the folder could not be written) or damaged
function Unpack-Why([string]$dir, [string]$zip) {
    if ($env:UA_TEST_WRITE_FAIL) { if ($env:UA_TEST_WRITE_FAIL -eq 'perm') { return 'local' } return [string]$env:UA_TEST_WRITE_FAIL }
    $hr = $script:ZIP_HR
    if ($hr -eq -2147024784 -or $hr -eq -2147024857) { return 'space' }      # ERROR_DISK_FULL, ERROR_HANDLE_DISK_FULL
    if ($hr -eq -2147024891 -or $hr -eq -2147024864 -or $script:ZIP_DENIED) { return 'local' }   # access denied, sharing violation
    switch (Local-Why $dir) { 'space' { return 'space' } 'perm' { return 'local' } }
    switch (Zip-Ok $zip) { 'ok' { return 'local' } 'bad' { return 'damaged' } }
    return 'unknown'   # (the download is kept)
}
$script:WHY_SPACE = 'there is not enough free disk space (the disk filled up)'
$script:WHY_PERM = 'UA Reforged''s folder could not be written'
$script:WHY_SAVE = 'the file could not be saved on this computer'

# Game-Broken <why> [cause] [need]: clean up, say what really went wrong, offer the one useful step. cause = link (the
# download link or the file on the server; the default), damaged (the download does not unpack), local (UA Reforged
# could not write its folder) or space (need = the bytes it needed). Returns 2 (Get help: the help page opened, the
# launcher stops), 3 (choose a folder instead), 4 (Try again) or 1 (Quit / closed: back to the choices).
function Game-Broken([string]$why, [string]$cause = 'link', [long]$need = 0) {
    # the download stays on trouble with this computer (disk space, a folder that cannot be written): Try again uses it
    try { if ($cause -eq 'space' -or $cause -eq 'local' -or $cause -eq 'unpack') { Remove-Tree (Join-Path $script:GAME_DL 'unpack') } else { Remove-Tree $script:GAME_DL } } catch { Log "cleanup: $_" }
    Dl-UiClose
    Log "get the game: broken ($cause) - $why"
    Stats-Error 'game_download_failed' $script:ST_DETAIL
    $b = '' + $env:UA_NOTICE_AUTO
    $msg = switch ($cause) {
        'damaged' { $script:T_ERR_DAMAGED_GAME }
        'local' { $script:T_ERR_LOCAL_GAME }
        'unpack' { $script:T_ERR_UNPACK_GAME }
        'space' { Tsub $script:T_ERR_SPACE_GAME 'NEED' (Human $need) 'FREE' (Human (Free-Bytes $SUPPORT)) }
        default { $script:T_ERR_LINK_GAME }
    }
    $msg += "`r`n`r`n$($script:T_WRONG) $(No-Paths $why)."
    Log ('notice: ' + ($msg -replace '\s+', ' '))
    if ($cause -eq 'link') {
        $u = if ($script:L_HELP) { $script:L_HELP } else { 'https://uareforged.pages.dev/downloads/#nogame-h' }
        if (-not $b) { $b = Ask $msg $script:T_BTN_HELP @($script:T_BTN_FOLDER, $script:T_BTN_HELP) }
    } else {
        $u = Support-Url
        if (-not $b) { $b = Ask $msg $script:T_BTN_AGAIN @($script:T_BTN_QUIT, $script:T_BTN_HELP, $script:T_BTN_AGAIN) }
    }
    if ($b -eq 'folder' -or $b -eq $script:T_BTN_FOLDER) { return 3 }
    if ($b -eq 'again' -or $b -eq $script:T_BTN_AGAIN) { return 4 }
    if ($b -eq 'help' -or $b -eq $script:T_BTN_HELP -or $cause -eq 'link') { Open-Help $u; return 2 }   # (link: closing it still shows the help page, as before)
    return 1
}

# Game-Get: on success sets GAME. returns 0 ok, 1 cancelled (back to the choices), 2 help page opened (stop),
# 3 choose a folder instead
function Game-Get {
    if (-not $script:LINKS_DONE) { Links-Load }
    $url = $script:L_GAME_URL
    $min = [long]100000000; $max = [long]5000000000
    if ($script:L_GAME_MIN) { $min = [long]$script:L_GAME_MIN }
    if ($script:L_GAME_MAX) { $max = [long]$script:L_GAME_MAX }
    # "Download and play" is the consent; on its own Game-Get asks here
    if (-not $env:UA_GAME_AUTO -and -not $script:SETUP_ON -and -not $env:UA_SETUP_AUTO) {
        $note = "$($script:T_FREE_LINE)`r`n`r`nUA Reforged downloads the original 1998 game with its Metropolis Dawn add-on (about $(Human (Game-Bytes))) and saves it in its own folder. $($script:T_SETUP_CREDIT)"
        if ($script:L_MESSAGE) { $note += "`r`n`r`n" + $script:L_MESSAGE }
        if ((Ask $note 'Download' @('Cancel', 'Download')) -ne 'Download') { return 1 }
    }
    $script:DL_DIR = $script:GAME_DL
    try { [void][IO.Directory]::CreateDirectory($script:DL_DIR) } catch { return (Game-Broken "UA Reforged's folder could not be written" 'local') }
    if (Short-Of $SUPPORT (Game-Need)) { return (Game-Broken "there is not enough free disk space (it needs about $(Human (Game-Need)))" 'space' (Game-Need)) }
    $f = Join-Path $script:DL_DIR 'openua-package.zip'
    while ($true) {
        Dl-UiStart 'Urban Assault'
        if (-not (Dl-Precheck $url $min $max 0)) {
            if ($script:PC_NET -ne 1) {
                if ($script:PC_WHY -eq $script:WHY_SPACE) { return (Game-Broken $script:PC_WHY 'space' (Game-Need)) }
                if ($script:PC_WHY -eq $script:WHY_PERM -or $script:PC_WHY -eq $script:WHY_SAVE) { return (Game-Broken $script:PC_WHY 'local') }
                return (Game-Broken $script:PC_WHY)
            }
            $script:DL_WHY = $script:PC_WHY
        } else {
            # a complete download kept from a try that was stopped while unpacking
            if ($script:PC_SIZE -gt 0 -and (File-Size $f) -eq $script:PC_SIZE) { Log 'get the game: the download is already here'; break }
            $script:DL_WHAT = 'Downloading the game'; $script:DL_BASE = [long]0; $script:DL_TOTAL = $script:PC_SIZE; $script:DL_MAXSIZE = $max
            $rc = Dl-Fetch $url $f $script:PC_SIZE; $script:DL_MAXSIZE = $null
            if ($rc -eq 130) { Dl-UiClose; Log 'get the game: cancelled (the partial download stays for next time)'; return 1 }
            if ($rc -eq 0) { break }
            if ($script:DL_NET -ne 1) {
                if ($script:DL_WHY -eq $script:WHY_SPACE) { return (Game-Broken $script:DL_WHY 'space' (Game-Need)) }
                if ($script:DL_WHY -like '*could not be created*' -or $script:DL_WHY -like '*could not be put in place*' -or $script:DL_WHY -eq $script:WHY_PERM -or $script:DL_WHY -eq $script:WHY_SAVE) { return (Game-Broken $script:DL_WHY 'local') }
                return (Game-Broken $script:DL_WHY)
            }
        }
        # the connection keeps failing: Try again carries on where it stopped
        Dl-Again $script:DL_WHY (File-Size (Dl-Part $f)) $script:PC_SIZE 'game_download_failed'
        if ($script:DL_AGAIN -eq 'help') { Open-Help $(if ($script:L_HELP) { $script:L_HELP } else { 'https://uareforged.pages.dev/downloads/#nogame-h' }); return 2 }
        if ($script:DL_AGAIN -ne 'again') { Log 'get the game: not now (the partial download stays for next time)'; return 1 }
    }
    $got = File-Size $f
    if ($got -lt $min) { return (Game-Broken "the downloaded file is far too small ($(Human $got))") }
    Dl-Status 92 'Unpacking the game...'
    $unpack = Join-Path $script:DL_DIR 'unpack'
    Remove-Tree $unpack
    $rc = Expand-Zip $f $unpack
    if ($rc -eq 130) { Remove-Tree $unpack; Dl-UiClose; Log 'get the game: cancelled while unpacking (the download stays)'; return 1 }
    if ($rc -ne 0) {
        switch (Unpack-Why $unpack $f) {
            'space' { return (Game-Broken $script:WHY_SPACE 'space' (Game-Need)) }
            'local' { return (Game-Broken "the game could not be unpacked into UA Reforged's folder" 'local') }
            'damaged' { return (Game-Broken 'the downloaded file is damaged (it does not unpack)' 'damaged') }
            default { return (Game-Broken 'the game could not be unpacked on this computer' 'unpack') }
        }
    }
    $root = ''
    $cands = @($unpack) + @(Get-ChildItem -LiteralPath $unpack -Directory -Recurse -Depth 3 -ErrorAction SilentlyContinue | ForEach-Object { $_.FullName })
    foreach ($d in $cands) { if (Game-Valid $d) { $root = $d; break } }
    if (-not $root) { return (Game-Broken 'the download has no complete DATA and LEVELS folders') }
    Dl-Status 98 'Setting up...'
    $rel = $root.Substring($unpack.Length)
    try {
        Remove-Tree $script:GAME_ORIG
        Move-Dir $unpack $script:GAME_ORIG
    } catch { Log "get the game: $($_.Exception.Message)"; return (Game-Broken 'the game folder could not be created' 'local') }
    $script:GAME = $script:GAME_ORIG + $rel
    Dl-Status 100 'done'; if (-not $script:SETUP_ON) { Start-Sleep -Milliseconds 500 }; Dl-UiEnd; Remove-Tree $script:GAME_DL
    Log "get the game: installed in $($script:GAME)"
    return 0
}

# ======================================================================== Reforge pack
# Pack-Broken <why> [code] [detail]: say what really went wrong (from the why: disk space, a damaged download, a folder
# that could not be written, another copy running, else the link), offer Get help; the game always starts (1998 look).
# $code / $detail: for the usage stats. PB_NEED = the bytes a disk-space problem needed.
function Pack-Broken([string]$why, [string]$code = 'pack_download_failed', [string]$detail = $script:ST_DETAIL) {
    $cause = 'link'
    if ($why -like '*not enough free disk space*') { $cause = 'space' }
    elseif ($why -like '*damaged*' -or $why -like '*does not unpack*' -or $why -like '*not a Reforge pack*' -or $why -like '*did not check out*') { $cause = 'damaged' }
    elseif ($why -like '*could not be created*' -or $why -like '*could not be replaced*' -or $why -like '*could not be put in place*' -or $why -like '*could not be written*' -or $why -like '*could not be saved*') { $cause = 'local' }
    elseif ($why -like '*another copy*') { $cause = 'busy' }
    elseif ($why -like '*could not be unpacked on this computer*') { $cause = 'unpack' }
    if ($cause -eq 'space' -and -not $script:PB_NEED) { try { $script:PB_NEED = Pack-Need } catch { } }
    # the downloaded parts stay unless they are the trouble (damaged, or the link / the file on the server changed)
    try { if ($cause -eq 'damaged' -or $cause -eq 'link') { Remove-Tree $script:PACK_DL } else { Remove-Tree (Join-Path $script:PACK_DL 'unpack') } } catch { Log "cleanup: $_" }
    Dl-UiClose
    Log "reforge pack: broken ($cause) - $why"
    Stats-Error $code $detail
    $b = '' + $env:UA_NOTICE_AUTO
    $u = Support-Url
    $msg = switch ($cause) {
        'space' { Tsub $script:T_ERR_SPACE_PACK 'NEED' (Human ([long]$script:PB_NEED)) 'FREE' (Human (Free-Bytes $SUPPORT)) }
        'damaged' { $script:T_ERR_DAMAGED_PACK }
        'local' { $script:T_ERR_LOCAL_PACK }
        'unpack' { $script:T_ERR_UNPACK_PACK }
        'busy' { $script:T_ERR_BUSY_PACK }
        default { $script:T_ERR_LINK_PACK }
    }
    if ($cause -eq 'link') { $u = if ($script:L_PACK_HELP) { $script:L_PACK_HELP } else { 'https://uareforged.pages.dev/downloads/#install-h' } }
    $msg += "`r`n`r`n$($script:T_WRONG) $(No-Paths $why)."
    Log ('notice: ' + ($msg -replace '\s+', ' '))
    if (-not $b) { $b = Ask $msg $script:T_BTN_HELP @('Try again later', $script:T_BTN_HELP) }
    if ($b -eq 'help' -or $b -eq $script:T_BTN_HELP) { Open-Help $u }
    return 1
}

function Pack-Parts {
    foreach ($l in $script:L_PACK_PARTS) {
        $c = $l.Split("`t")
        if ($c.Count -ge 3) { [pscustomobject]@{ Name = $c[0]; Bytes = [long]$c[1]; Sum = $c[2].ToLowerInvariant() } }
    }
}
function Pack-Total { $t = [long]0; foreach ($p in @(Pack-Parts)) { $t += $p.Bytes }; return $t }
# Pack-Reusable: bytes of the pack already here that the next download really uses: checked parts, the partial download
# of a part made for this very file (size + SHA-256), and an older app's stopped part (it is carried on)
function Pack-Reusable {
    $t = [long]0
    foreach ($p in @(Pack-Parts)) {
        $f = Join-Path $script:PACK_DL $p.Name
        if ([IO.File]::Exists($f + '.ok') -and [IO.File]::Exists($f)) { $t += $p.Bytes; continue }
        $pp = Dl-Part $f; $id = ''; try { $id = [IO.File]::ReadAllText("$pp.id").Trim() } catch { }
        if ([IO.File]::Exists($pp) -and $id.StartsWith("bytes=$($p.Bytes) sha256=$($p.Sum) ")) { $s = File-Size $pp; if ($s -le $p.Bytes) { $t += $s } }
        elseif ([IO.File]::Exists($f) -and -not [IO.File]::Exists($f + '.ok')) { $s = File-Size $f; if ($s -le $p.Bytes) { $t += $s } }
    }
    return $t
}
# Pack-Need: the free space the pack still needs to download and install (2.8 x its download, less what is reusable);
# the setup's check and the pack download use this same figure
function Pack-Need { $n = [long]((Pack-Total) * 2.8) - (Pack-Reusable); if ($n -lt 0) { $n = [long]0 }; return $n }
# Game-Need: the free space the game download needs (the zip and the unpacked game; less when the zip is here already)
function Game-Need { $z = Join-Path $script:GAME_DL 'openua-package.zip'; if ((File-Size $z) -gt 100000000) { return [long]1100000000 }; return [long]1500000000 }

# Pack-Fail <why> <1 = the connection>: the connection kept failing -> 75 (Pack-Get offers Try again; the parts stay),
# else the notice (Pack-Broken)
function Pack-Fail([string]$why, [int]$net) { if ($net -eq 1) { $script:PACK_WHY = $why; Dl-UiClose; return 75 }; return (Pack-Broken $why) }
function Pack-Have { # bytes of the pack already here: checked parts + partial downloads (also an older version's partial part)
    $t = [long]0
    foreach ($p in @(Pack-Parts)) {
        $f = Join-Path $script:PACK_DL $p.Name
        if ([IO.File]::Exists($f + '.ok') -and [IO.File]::Exists($f)) { $t += $p.Bytes } else { $t += (File-Size (Dl-Part $f)) + (File-Size $f) }
    }
    return $t
}

# Pack-Label: the downloaded pack's own version: the version in its part names (links.json can serve a newer pack than
# this app knows), else the built-in label
function Pack-Label {
    $b = Conf1 'version'; $n = ''
    $first = @(Pack-Parts) | Select-Object -First 1
    if ($first) { $n = $first.Name }
    $m = [regex]::Match($n, '^UA-Reforged-pack-([0-9]{1,6}(\.[0-9]{1,6}){1,3})-[0-9]+of[0-9]+\.zip\z')
    if ($m.Success -and $b.Split(' ')[0] -ne $m.Groups[1].Value) { return $m.Groups[1].Value }
    return $b
}
function Pack-Download {
    $total = Pack-Total; $done = [long]0; $script:ST_DETAIL = ''; $part = 0
    $script:DL_DIR = $script:PACK_DL
    try { [void][IO.Directory]::CreateDirectory($script:DL_DIR) } catch { return 1 }
    $need = Pack-Need
    if (Short-Of $SUPPORT $need) { $script:PB_NEED = $need; return (Pack-Broken "there is not enough free disk space (it needs about $(Human $need))") }
    Dl-UiStart 'Reforge pack'
    $parts = @(Pack-Parts)
    # 1. check every link first, then download + check every part (a checked part is not fetched again)
    foreach ($p in $parts) {
        if ([IO.File]::Exists((Join-Path $script:DL_DIR ($p.Name + '.ok')))) { continue }
        if (-not (Dl-Precheck ($script:L_PACK_URL + $p.Name) 0 0 $p.Bytes)) { return (Pack-Fail $script:PC_WHY $script:PC_NET) }
        if ($script:DL_CANCEL) { Dl-UiClose; return 130 }
    }
    foreach ($p in $parts) {
        $f = Join-Path $script:DL_DIR $p.Name; $part++
        if ([IO.File]::Exists($f + '.ok') -and [IO.File]::Exists($f)) { $done += $p.Bytes; continue }
        Log "reforge pack: downloading $($script:L_PACK_URL)$($p.Name)"
        if (-not (Dl-Precheck ($script:L_PACK_URL + $p.Name) 0 0 $p.Bytes $true)) { return (Pack-Fail $script:PC_WHY $script:PC_NET) }
        # a part an older version of the app stopped (it kept it in this folder) carries on from here
        $pp = Dl-Part $f
        if ([IO.File]::Exists($f) -and -not [IO.File]::Exists($pp) -and (File-Size $f) -le $p.Bytes) {
            try { [void][IO.Directory]::CreateDirectory($script:DL_PARTS); [IO.File]::Move($f, $pp); [IO.File]::WriteAllText("$pp.id", (Dl-PartId $p.Bytes $p.Sum) + "`n") } catch { }
        }
        Del-File $f; Del-File ($f + '.ok')
        $script:DL_WHAT = 'Downloading the Reforge pack'; $script:DL_BASE = $done; $script:DL_TOTAL = $total
        $rc = Dl-Fetch ($script:L_PACK_URL + $p.Name) $f $p.Bytes $p.Sum
        if ($rc -eq 130) { Dl-UiClose; return 130 }
        if ($rc -ne 0) {
            if ($script:DL_BADSUM -eq 1) { return (Pack-Broken $script:DL_WHY 'pack_checksum_mismatch' "$part") }
            if ($script:DL_WHY -eq $script:WHY_SPACE) { $script:PB_NEED = Pack-Need }
            return (Pack-Fail $script:DL_WHY $script:DL_NET)
        }
        try { [IO.File]::WriteAllText($f + '.ok', '') } catch {
            # (the part itself is checked and stays; only its mark could not be written)
            Log "reforge pack: could not mark $($p.Name) as checked: $($_.Exception.Message)"
            if ((Local-Why $script:DL_DIR) -eq 'space') { return (Pack-Broken $script:WHY_SPACE) }
            return (Pack-Broken $script:WHY_PERM)
        }
        $done += $p.Bytes
    }
    # 2. unpack next to the download, rebuild the shared files and check them, then move into place
    Dl-Status 91 'Unpacking...'
    $unpack = Join-Path $script:DL_DIR 'unpack'
    Remove-Tree $unpack
    foreach ($p in $parts) {
        $rc = Expand-Zip (Join-Path $script:DL_DIR $p.Name) $unpack
        if ($rc -eq 130) { Remove-Tree $unpack; Dl-UiClose; return 130 }
        if ($rc -ne 0) {
            switch (Unpack-Why $unpack (Join-Path $script:DL_DIR $p.Name)) {
                'space' { Remove-Tree $unpack; $script:PB_NEED = Pack-Need; return (Pack-Broken $script:WHY_SPACE) }
                'local' { return (Pack-Broken "$($script:WHY_PERM) (while unpacking the pack)") }
                'damaged' { return (Pack-Broken "a downloaded part does not unpack ($($p.Name))") }
                default { return (Pack-Broken 'the pack could not be unpacked on this computer') }
            }
        }
    }
    $new = Join-Path $unpack 'reforge-pack'
    if (-not [IO.File]::Exists((Join-Path $new 'install-links.sh'))) { return (Pack-Broken 'the download is not a Reforge pack') }
    Dl-Status 95 'Setting up the pack (about a minute)...'
    $ok = Install-PackLinks $new $true
    if ($script:DL_CANCEL) { Remove-Tree $unpack; Dl-UiClose; return 130 }
    if (-not $ok) {
        # a link or copy that could not be written is the disk, not the pack: the download stays; only a file that is
        # wrong or missing deletes it
        if ($script:PL_WRITE -gt 0) {
            if ((Local-Why $new) -eq 'space') { return (Pack-Broken $script:WHY_SPACE) }
            return (Pack-Broken "$($script:WHY_PERM) (while setting up the pack)")
        }
        return (Pack-Broken "the pack's files did not check out")
    }
    if (-not [IO.File]::Exists((Join-Path $new 'PACK-VERSION'))) { [IO.File]::WriteAllText((Join-Path $new 'PACK-VERSION'), (Pack-Label) + "`n") }
    if (-not (Pp-UseEx)) { return (Pack-Broken 'another copy of UA Reforged is running') }
    try {
        if ((Test-Path -LiteralPath $PACK)) { Remove-Tree "$PACK.old"; Move-Dir $PACK "$PACK.old" }
    } catch { Pp-UseSh; return (Pack-Broken 'the old pack folder could not be replaced') }
    try { Move-Dir $new $PACK } catch { Pp-UseSh; return (Pack-Broken 'the pack folder could not be created') }
    Remove-Tree "$PACK.old"; Pp-UseSh
    Dl-Status 100 'done'; if (-not $script:SETUP_ON) { Start-Sleep -Milliseconds 500 }; Dl-UiEnd; Remove-Tree $script:PACK_DL
    Log ("reforge pack: installed " + ([IO.File]::ReadAllText((Join-Path $PACK 'PACK-VERSION'))).Trim())
    return 0
}

# Offer the pack when none is installed. Never fatal: every failure starts the game with the 1998 look.
function Pack-Offer {
    if ([IO.Directory]::Exists((Join-Path $PACK 'hd-models'))) { return }
    if (-not $script:PP_WRITER) { return }   # another copy holds the pack (or it is being switched): no offer this start
    if ($script:PACK_ASKED) { return }
    if (-not [IO.File]::Exists($script:DL_CONF)) { return }
    if ([IO.File]::Exists($script:PACK_OFF) -and -not $env:UA_PACK_AUTO) { return }
    if (-not $script:LINKS_DONE) { Links-Load }
    if (-not $script:L_PACK_URL -or $script:L_PACK_URL -like '*PACK-URL-NOT-SET*') { Log 'reforge pack: none installed; this build has no download address'; return }
    $total = Pack-Total; $have = Pack-Have
    $answer = '' + $env:UA_PACK_AUTO
    if (-not $answer) {
        $verb = 'Download'
        if ($have -gt 0) {
            $msg = "The Reforge pack download stopped at $(Human $have) of $(Human $total). Resume it now?"; $verb = 'Resume download'
        } else {
            $msg = "Download the Reforge pack ($(Human $total))? It adds the new look: remastered units, buildings and skies, HD textures, restored videos and sharp menus. Without it the game keeps its 1998 look."
        }
        $msg += "`r`n`r`nIt is saved in UA Reforged's own folder ($(Human (Pack-DiskBytes)) once installed). Your Urban Assault folder is not changed."
        $r = Ask $msg $verb @("Don't ask again", 'Not now', $verb)
        if ($r -eq "Don't ask again") { [IO.File]::WriteAllText($script:PACK_OFF, ''); Log 'reforge pack: offer turned off'; return }
        if ($r -eq $verb) { $answer = 'yes' } else { $answer = 'no' }
    }
    if ($answer -ne 'yes') { Log 'reforge pack: not now'; return }
    [void](Pack-Get)
}

# Pack-Get: download + install now (the offer, the launcher's "Get the Reforge pack", or "Download and play")
function Pack-Get {
    $script:PACK_ASKED = $true
    if (-not $script:PP_WRITER) {
        Log 'reforge pack: another copy of UA Reforged holds the pack; not now'
        if (-not "$env:UA_PACK_AUTO$env:UA_SETUP_AUTO$env:UA_PLAY_AUTO$env:UA_GAME_AUTO") { [void](Ask 'Another copy of UA Reforged is running, so the Reforge pack can''t be installed right now. Close it and start UA Reforged again.' 'OK' @('OK')) }
        return 1
    }
    if ([IO.File]::Exists($script:PACK_OFF)) { [IO.File]::Delete($script:PACK_OFF) }
    while ($true) {
        # the pack is optional: whatever goes wrong in it (also an error nobody planned for) ends in its notice and the game
        # starts with the 1998 look; the downloaded parts stay
        try { $rc = Pack-Download } catch {
            Log "reforge pack: $($_.Exception.Message) at $($_.InvocationInfo.PositionMessage)"
            $rc = Pack-Broken 'the pack could not be unpacked on this computer'
        }
        if ($rc -ne 75) { break }
        # the connection keeps failing: Try again carries on where it stopped
        Dl-Again $script:PACK_WHY (Pack-Have) (Pack-Total) 'pack_download_failed'; $rc = 1
        if ($script:DL_AGAIN -eq 'again') { continue }
        if ($script:DL_AGAIN -eq 'help') { Open-Help $(if ($script:L_PACK_HELP) { $script:L_PACK_HELP } else { 'https://uareforged.pages.dev/downloads/#install-h' }) }
        Log 'reforge pack: not now (the partial download stays for next time)'; break
    }
    if ($rc -eq 130) {
        Log 'reforge pack: download cancelled (the parts stay for a resume)'
        if (-not "$env:UA_PACK_AUTO$env:UA_SETUP_AUTO$env:UA_PLAY_AUTO$env:UA_GAME_AUTO") { [void](Ask 'Download stopped. The game starts with the 1998 look; next time UA Reforged offers to resume the download.' 'OK' @('OK')) }
    } elseif ($rc -ne 0) {
        Log 'reforge pack: not installed (1998 look)'
    }
    return $rc
}

# ======================================================================== Reforge pack updates (small signed patches)
# The Windows twin of the pack updates in packaging/macos/downloads.sh (same rules, same messages). The live pack is
# never changed: the new version is built in reforge-pack.next (unchanged files hard-linked from the live pack, a copy
# where the drive has no hard links; changed files from the patch), the WHOLE new folder is checked against the signed
# target (its MANIFEST.tsv must have the signed SHA-256; every file the size and SHA-256 that MANIFEST.tsv or PATCH.tsv
# gives; no file more or less), then two write-through renames switch it in (reforge-pack -> .prev, .next ->
# reforge-pack) with a small flushed marker before and after. Recovery at start: no reforge-pack -> the checked .next or
# else .prev goes back; reforge-pack + .prev -> .prev deleted; a stale .next deleted.
# Locks (open files; Windows releases them when the launcher ends, also after a crash): reforge-pack.use.lock open shared
# for the whole run; reforge-pack.update.lock open exclusively by one launcher for repair, full install, link repair and
# updates. Changing reforge-pack itself needs the use lock exclusively (no other copy plays). A busy lock skips that work.
# Test runs: UA_PACKPATCH_AUTO=update|later|skip; UA_PACKPATCH_CRASH=download|copy|clone|apply|verify|marker|prev|switch|
# switched|cleanup (fault tests).
$script:PP_USE_FS = $null; $script:PP_USE = ''; $script:PP_UPD_FS = $null; $script:PP_WRITER = $false; $script:PP_UNSAFE = $false
$script:PP_WHY = ''; $script:PP_BASE = ''; $script:PP_TARGET = ''; $script:PP_CHAIN = @(); $script:PP_TO = ''; $script:PP_TOTAL = [long]0
$script:PP_KNOWN = ''; $script:PP_DL = ''; $script:DL_STREAMCAP = $false
try {
    Add-Type -TypeDefinition @'
using System; using System.IO; using System.Runtime.InteropServices; using Microsoft.Win32.SafeHandles;
namespace UaReforged {
public static class PpNative {
    [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)] public static extern bool MoveFileEx(string from, string to, int flags);
    [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)] public static extern bool GetDiskFreeSpaceEx(string dir, out ulong avail, out ulong total, out ulong free);
    [StructLayout(LayoutKind.Sequential)] struct Info { public uint attr, c1, c2, a1, a2, w1, w2, vol, sizeHi, sizeLo, links, idxHi, idxLo; }
    [DllImport("kernel32.dll", SetLastError = true)] static extern bool GetFileInformationByHandle(SafeFileHandle h, out Info i);
    public static string FileId(string p) {
        try { using (FileStream f = File.Open(p, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete)) {
            Info i; if (!GetFileInformationByHandle(f.SafeFileHandle, out i)) return ""; return i.vol + ":" + i.idxHi + ":" + i.idxLo; } } catch { return ""; }
    }
}
}
'@
} catch { }
function Pp-Path([string]$base, [string]$rel) { return [IO.Path]::Combine($base, $rel.Replace('/', '\')) }
function Pp-IsSha([string]$s) { return ($s -cmatch '^[0-9a-f]{64}\z') }
# Pp-NameOk <path>: letters, digits, . _ -; no "."/".." part, no hidden part, no part ending in "."; no device names
function Pp-NameOk([string]$p) {
    if ($p.Length -gt 240 -or $p -cnotmatch '^[A-Za-z0-9_-][A-Za-z0-9._-]*(/[A-Za-z0-9_-][A-Za-z0-9._-]*)*\z') { return $false }
    foreach ($part in $p.Split('/')) {
        if ($part.EndsWith('.')) { return $false }
        if ($part.Split('.')[0] -match '^(con|prn|aux|nul|com[1-9]|lpt[1-9])\z') { return $false }
    }
    return $true
}
function Pp-Free([string]$dir) {
    $a = [uint64]0; $t = [uint64]0; $f = [uint64]0
    try { if ([UaReforged.PpNative]::GetDiskFreeSpaceEx($dir, [ref]$a, [ref]$t, [ref]$f)) { return [long]$a } } catch { }
    return [long]0
}
function Pp-Move([string]$from, [string]$to) {
    for ($i = 0; $i -lt 20; $i++) {
        try { if ([UaReforged.PpNative]::MoveFileEx($from, $to, 8)) { return $true } } catch { return $false }
        Pump; Start-Sleep -Milliseconds 250
    }
    Log "pack patch: move $from -> $to failed"; return $false
}
function Pp-Write([string]$f, [string]$text) {
    try {
        $b = (New-Object Text.UTF8Encoding($false)).GetBytes($text)
        $fs = New-Object IO.FileStream("$f.tmp", [IO.FileMode]::Create, [IO.FileAccess]::Write, [IO.FileShare]::None)
        try { $fs.Write($b, 0, $b.Length); $fs.Flush($true) } finally { $fs.Dispose() }
        if ((File-Size "$f.tmp") -ne $b.Length) { return $false }
        if ([IO.File]::Exists($f)) { [IO.File]::Delete($f) }
        return (Pp-Move "$f.tmp" $f)
    } catch { return $false }
}
function Pp-Crash([string]$pt) { if ($env:UA_PACKPATCH_CRASH -eq $pt) { Log "pack patch: test crash at $pt"; [Environment]::Exit(9) } }
function Pack-Version {
    $v = ''
    try { $v = ([IO.File]::ReadAllLines((Join-Path $PACK 'PACK-VERSION')) | Select-Object -First 1) } catch { return '' }
    if (-not $v) { return '' }
    $v = $v.Trim().Split(' ')[0]
    if (Is-Version $v) { return $v } return ''
}
# ---- locks
function Pp-OpenUse([bool]$ex) {
    $f = "$PACK.use.lock"
    if ($ex) { return New-Object IO.FileStream($f, [IO.FileMode]::OpenOrCreate, [IO.FileAccess]::ReadWrite, [IO.FileShare]::None) }
    return New-Object IO.FileStream($f, [IO.FileMode]::OpenOrCreate, [IO.FileAccess]::Read, [IO.FileShare]::Read)
}
function Pack-LocksOpen {
    if (-not [IO.Directory]::Exists($SUPPORT)) { return }
    for ($i = 0; $i -lt 25 -and -not $script:PP_USE_FS; $i++) { try { $script:PP_USE_FS = Pp-OpenUse $false; $script:PP_USE = 'sh' } catch { Start-Sleep -Milliseconds 200 } }
    if (-not $script:PP_USE_FS) { $script:PP_UNSAFE = $true; Log 'pack: another copy of UA Reforged is switching the pack; not used this start'; return }
    try { $script:PP_UPD_FS = New-Object IO.FileStream("$PACK.update.lock", [IO.FileMode]::OpenOrCreate, [IO.FileAccess]::ReadWrite, [IO.FileShare]::None); $script:PP_WRITER = $true }
    catch { Log 'pack: another copy of UA Reforged is updating or repairing the pack; no pack changes this start' }
    if ($script:PP_WRITER) { Pack-Recover }
}
function Pp-UseEx {
    if ($script:PP_USE -eq 'ex') { return $true }
    if (-not $script:PP_WRITER) { return $false }
    $script:PP_USE_FS.Dispose()
    try { $script:PP_USE_FS = Pp-OpenUse $true; $script:PP_USE = 'ex'; return $true }
    catch { $script:PP_USE_FS = Pp-OpenUse $false; $script:PP_USE = 'sh'; return $false }
}
function Pp-UseSh { if ($script:PP_USE -eq 'ex') { $script:PP_USE_FS.Dispose(); $script:PP_USE_FS = Pp-OpenUse $false; $script:PP_USE = 'sh' } }
function Pack-LocksDone {
    try { Pp-UseSh } catch { }
    if ($script:PP_UPD_FS) { $script:PP_UPD_FS.Dispose(); $script:PP_UPD_FS = $null; $script:PP_WRITER = $false }
}
# no junction or link: the support folder, the pack and its work folders, and no linked folder inside the pack
function Pp-NoLinks {
    foreach ($p in @($SUPPORT, $PACK, "$PACK.next", "$PACK.prev", "$PACK.tmp")) { if (Test-Reparse $p) { return $false } }
    if ([IO.Directory]::Exists($PACK)) {
        foreach ($d in [IO.Directory]::GetDirectories($PACK, '*', 'AllDirectories')) { if (Test-Reparse $d) { return $false } }
    }
    return $true
}
function Pack-Recover {
    $next = "$PACK.next"; $prev = "$PACK.prev"; $tmp = "$PACK.tmp"; $sw = "$PACK.switch"
    if (-not ((Test-Path -LiteralPath $next) -or (Test-Path -LiteralPath $prev) -or (Test-Path -LiteralPath $sw) -or (Test-Path -LiteralPath $tmp) -or (Test-Reparse $next) -or (Test-Reparse $prev))) { return }
    if (-not (Pp-NoLinks)) { $script:PP_UNSAFE = $true; Log 'pack: a pack folder is a junction or link; not touched, not used'; return }
    if (-not (Pp-UseEx)) {
        if (-not [IO.Directory]::Exists($PACK)) { $script:PP_UNSAFE = $true }
        Log 'pack: an unfinished pack update; finished once no other copy of UA Reforged runs'; return
    }
    $st = ''; try { $st = ([IO.File]::ReadAllLines($sw) | Select-Object -First 1) } catch { }
    if (-not [IO.Directory]::Exists($PACK)) {
        if (($st -eq 'verified' -or $st -eq 'switched') -and [IO.Directory]::Exists($next) -and (Pp-Move $next $PACK)) { Log 'pack: the checked new pack was put in place (an update was cut off during the switch)' }
        elseif ([IO.Directory]::Exists($prev) -and (Pp-Move $prev $PACK)) { Log 'pack: the previous pack was put back (an update was cut off during the switch)' }
    }
    if ([IO.Directory]::Exists($PACK) -and [IO.File]::Exists((Join-Path $PACK 'MANIFEST.tsv'))) {
        try { Remove-Tree $prev; Remove-Tree $next; Remove-Tree $tmp; Del-File $sw; Del-File "$sw.tmp"; Log 'pack: leftovers of an earlier update removed' } catch { Log "pack: cleanup: $_" }
    } else { $script:PP_UNSAFE = $true; Log 'pack: no complete pack to put in place' }
    Pp-UseSh
}
# ---- the signed manifest (decoded once into memory; the checked bytes are the parsed bytes)
function Pp-Verify($e) {
    $script:PP_WHY = ''; $script:PP_BASE = ''; $script:PP_TARGET = ''
    try { $man = [Convert]::FromBase64String($e.Man); $sig = [Convert]::FromBase64String($e.Sig) } catch { $script:PP_WHY = "the pack update's signature is not valid"; return $false }
    $ok = $false
    foreach ($k in @(@(Conf 'update_key') + @(Conf 'update_key_test'))) { if ($k -and (Test-UpdateSig $man $sig $k.Trim())) { $ok = $true; break } }
    if (-not $ok) { $script:PP_WHY = "the pack update's signature is not valid"; return $false }
    $bad = "the pack update's manifest is not readable"
    try { $text = (New-Object Text.UTF8Encoding($false, $true)).GetString($man) } catch { $script:PP_WHY = $bad; return $false }
    $lines = $text.Split("`n")
    if ($lines[0] -cne 'UA Reforged pack patch 3') { $script:PP_WHY = $bad; return $false }
    $g = @{}
    for ($i = 1; $i -lt $lines.Count; $i++) {
        if (-not $lines[$i]) { continue }
        $t = $lines[$i].IndexOf("`t"); if ($t -lt 1) { $script:PP_WHY = $bad; return $false }
        $k = $lines[$i].Substring(0, $t)
        if ($g.ContainsKey($k)) { $script:PP_WHY = $bad; return $false }
        $g[$k] = $lines[$i].Substring($t + 1)
    }
    if ($g['name'] -cne $e.Name -or $g['from'] -cne $e.From -or $g['to'] -cne $e.To -or $g['bytes'] -cne [string]$e.Bytes -or $g['sha256'] -cne $e.Sha) { $script:PP_WHY = 'the pack update does not match its signed manifest'; return $false }
    if (-not (Pp-IsSha $g['base_manifest']) -or -not (Pp-IsSha $g['target_manifest'])) { $script:PP_WHY = $bad; return $false }
    if ((Compare-Version $e.To $e.From) -le 0) { $script:PP_WHY = 'the pack update goes back to an older version'; return $false }
    if ($e.Url.Substring($e.Url.LastIndexOf('/') + 1) -cne $e.Name) { $script:PP_WHY = "the pack update's address does not match its manifest"; return $false }
    $script:PP_BASE = $g['base_manifest']; $script:PP_TARGET = $g['target_manifest']
    return $true
}
function Pp-Plan([string]$cur) {
    $script:PP_CHAIN = @(); $script:PP_TO = ''; $script:PP_TOTAL = [long]0; $script:PP_KNOWN = ''
    $failed = ''; try { $failed = ([IO.File]::ReadAllLines((Join-Path $SUPPORT 'pack-patch-failed.txt')) | Select-Object -First 1).Trim() } catch { }
    for ($step = 0; $step -lt 8; $step++) {
        $found = $null
        foreach ($l in $script:L_PATCHES) {
            $c = $l.Split("`t"); if ($c.Count -lt 8) { continue }
            $e = [pscustomobject]@{ From = $c[0]; To = $c[1]; Name = $c[2]; Url = $c[3]; Bytes = [long]::Parse($c[4], $script:INV); Sha = $c[5]; Man = $c[6]; Sig = $c[7]; Base = ''; Target = '' }
            if (-not (Pp-Verify $e)) { Log "pack patch: $($e.From) -> $($e.To) refused - $($script:PP_WHY)"; continue }
            $e.Base = $script:PP_BASE; $e.Target = $script:PP_TARGET
            if ($step -eq 0 -and $e.Target -eq $cur) { $script:PP_KNOWN = $e.To }
            if ($e.To -eq $failed) { Log "pack patch: $($e.To) did not check out on this computer before; not offered again"; continue }
            if (-not $found -and $e.Base -eq $cur) { $found = $e }
        }
        if (-not $found) { break }
        $script:PP_CHAIN += $found; $script:PP_TO = $found.To; $script:PP_TOTAL += $found.Bytes; $cur = $found.Target
    }
    return ($script:PP_CHAIN.Count -gt 0)
}
# ---- one step: 0 done, 130 cancelled, 75 connection (partial stays), 1 refused/failed (live pack untouched), 3 another
# copy plays (not now), 4 the installed pack does not check out (that version not offered again)
function Pp-ApplyOne($e) {
    $script:PP_WHY = ''; $script:DL_DIR = $script:PP_DL
    $next = "$PACK.next"; $prev = "$PACK.prev"; $tmp = "$PACK.tmp"; $sw = "$PACK.switch"
    $unread = 'the pack update is not readable'
    # (the work folders are removed here, and once more after the zip is closed: an open file cannot be deleted)
    $script:PP_CLEAN = $false
    $fail = { param($why, $rc = 1) $script:PP_CLEAN = $true; try { Remove-Tree $next } catch { }; try { Remove-Tree $tmp } catch { }; $script:PP_WHY = $why; return $rc }
    try { [void][IO.Directory]::CreateDirectory($script:DL_DIR) } catch { $script:PP_WHY = 'its download folder could not be created'; return 1 }
    if ((Pp-Free $SUPPORT) -lt ($e.Bytes * 2 + 1048576)) { $script:PP_WHY = 'there is not enough free disk space'; return 1 }
    if (-not (Pp-NoLinks)) { $script:PP_WHY = 'a pack folder is a junction or link'; return 1 }
    # 1. the download: from its address only, never past its signed size
    $script:DL_NOREDIR = $true; $script:DL_STREAMCAP = $true
    try {
        if (-not (Dl-Precheck $e.Url 0 0 $e.Bytes)) { $script:PP_WHY = $script:PC_WHY; if ($script:PC_NET -eq 1) { return 75 }; return 1 }
        $f = Join-Path $script:DL_DIR $e.Name
        $script:DL_WHAT = 'Downloading the pack update'; $script:DL_BASE = 0; $script:DL_TOTAL = $e.Bytes; $script:DL_MAXSIZE = $e.Bytes
        $rc = Dl-Fetch $e.Url $f $e.Bytes $e.Sha
    } finally { $script:DL_NOREDIR = $false; $script:DL_STREAMCAP = $false; $script:DL_MAXSIZE = $null }
    if ($rc -eq 130) { return 130 }
    if ($rc -ne 0) { $script:PP_WHY = $script:DL_WHY; if ($script:DL_NET -eq 1) { return 75 }; return 1 }
    Pp-Crash 'download'
    # 2. a private copy, opened once: hashed and read through that same handle
    Dl-Status 91 'Checking the pack update...'
    try { Remove-Tree $tmp; Remove-Tree $next } catch { }
    if ((Test-Path -LiteralPath $tmp) -or (Test-Path -LiteralPath $next)) { $script:PP_WHY = 'old work folders could not be removed'; return 1 }
    try { [void][IO.Directory]::CreateDirectory($tmp); [IO.File]::Copy($f, "$tmp\patch.zip") } catch { return (& $fail 'the pack update could not be copied (is the disk full?)') }
    $zs = $null; $zip = $null
    try {
        $zs = New-Object IO.FileStream("$tmp\patch.zip", [IO.FileMode]::Open, [IO.FileAccess]::Read, [IO.FileShare]::Read)
        $sha = [Security.Cryptography.SHA256]::Create(); $h = (([BitConverter]::ToString($sha.ComputeHash($zs))) -replace '-', '').ToLowerInvariant(); $sha.Dispose()
        if ($zs.Length -ne $e.Bytes -or $h -ne $e.Sha) { return (& $fail 'the downloaded file does not match its signature') }
        Del-File $f
        Pp-Crash 'copy'
        [void]$zs.Seek(0, 'Begin')
        $zip = New-Object IO.Compression.ZipArchive($zs, [IO.Compression.ZipArchiveMode]::Read, $true)
        # 3. the zip: only PATCH.tsv and regular files under files/, nothing twice (letter case ignored)
        $ents = @{}; $files = 0
        foreach ($z in $zip.Entries) {
            $n = $z.FullName; $mode = ($z.ExternalAttributes -shr 16) -band 0xF000; $low = $n.ToLowerInvariant()
            if ($ents.ContainsKey($low)) { return (& $fail $unread) }
            if ($mode -eq 0xA000) { return (& $fail 'the pack update holds a link or an odd entry') }
            if ($n.EndsWith('/')) {
                $x = $n.Substring(0, $n.Length - 1)
                if ($n -ne 'files/' -and -not ($x.StartsWith('files/') -and (Pp-NameOk $x.Substring(6)))) { return (& $fail $unread) }
                $ents[$low] = $z; continue
            }
            if ($mode -ne 0 -and $mode -ne 0x8000) { return (& $fail 'the pack update holds a link or an odd entry') }
            if ($n -cne 'PATCH.tsv' -and -not ($n.StartsWith('files/') -and (Pp-NameOk $n.Substring(6)))) { return (& $fail $unread) }
            $ents[$low] = $z; $files++
        }
        # Pp-ReadCapped <entry> <cap>: the decompressed bytes, at most <cap> (else $null)
        $readCapped = { param($z, $cap) $ms = New-Object IO.MemoryStream; $in = $z.Open(); $buf = New-Object byte[] 65536
            try { while (($r = $in.Read($buf, 0, $buf.Length)) -gt 0) { if ($ms.Length + $r -gt $cap) { return $null }; $ms.Write($buf, 0, $r) } } finally { $in.Dispose() }
            return , $ms.ToArray() }
        $pe = $ents['patch.tsv']
        if (-not $pe -or $pe.FullName -cne 'PATCH.tsv') { return (& $fail $unread) }
        $pb = & $readCapped $pe 8388608
        if ($null -eq $pb) { return (& $fail $unread) }
        try { $ptext = (New-Object Text.UTF8Encoding($false, $true)).GetString($pb) } catch { return (& $fail $unread) }
        $lines = $ptext.Split("`n")
        if ($lines[0] -cne 'UA Reforged pack patch 3') { return (& $fail $unread) }
        # 4. PATCH.tsv
        $meta = @{}; $tops = New-Object System.Collections.Generic.List[object]; $puts = New-Object System.Collections.Generic.List[object]
        $seenT = @{}; $seenP = @{}; $putb = [long]0
        for ($i = 1; $i -lt $lines.Count; $i++) {
            if (-not $lines[$i]) { continue }
            $c = $lines[$i].Split("`t")
            if ($c[0] -cin @('from', 'to', 'version', 'base_manifest', 'target_manifest')) {
                if ($meta.ContainsKey($c[0]) -or $c.Count -ne 2) { return (& $fail $unread) }
                $meta[$c[0]] = $c[1]; continue
            }
            if (($c[0] -cne 'top' -and $c[0] -cne 'put') -or $c.Count -ne 4 -or -not (Pp-NameOk $c[1]) -or $c[1] -ceq 'PACK-VERSION' -or $c[2] -cnotmatch '^[0-9]{1,11}\z' -or -not (Pp-IsSha $c[3])) { return (& $fail $unread) }
            $low = $c[1].ToLowerInvariant()
            if ($c[0] -ceq 'top') {
                if ($c[1].Contains('/') -or $seenT.ContainsKey($low)) { return (& $fail $unread) }
                $seenT[$low] = 1; $tops.Add($c)
            } else {
                if ($seenP.ContainsKey($low)) { return (& $fail 'the pack update names a file twice') }
                $ze = $ents[('files/' + $c[1]).ToLowerInvariant()]
                if (-not $ze -or $ze.FullName -cne ('files/' + $c[1]) -or $ze.Length -ne [long]$c[2]) { return (& $fail "a file in the pack update is missing or the wrong size ($($c[1]))") }
                $seenP[$low] = 1; $puts.Add($c); $putb += [long]$c[2]
            }
        }
        if ($meta.Count -ne 5 -or $meta['from'] -cne $e.From -or $meta['to'] -cne $e.To -or $meta['base_manifest'] -cne $e.Base -or $meta['target_manifest'] -cne $e.Target) { return (& $fail 'the pack update is for another pack') }
        if ($meta['version'] -cnotmatch ('^' + [regex]::Escape($e.To) + '( \([0-9]{4}-[0-9]{2}-[0-9]{2}\))?\z')) { return (& $fail 'the pack update is for another pack') }
        $label = $meta['version']
        if ($files -ne $puts.Count + 1 -or -not $seenP.ContainsKey('manifest.tsv')) { return (& $fail 'the pack update holds files it does not use') }
        # 5. the new MANIFEST.tsv must be the signed target; it lists every file of the new pack
        $mb = & $readCapped $ents['files/manifest.tsv'] 67108864
        if ($null -eq $mb) { return (& $fail $unread) }
        $sha = [Security.Cryptography.SHA256]::Create(); $mh = (([BitConverter]::ToString($sha.ComputeHash($mb))) -replace '-', '').ToLowerInvariant(); $sha.Dispose()
        if ($mh -ne $e.Target) { return (& $fail 'the new MANIFEST.tsv does not match the signed pack') }
        $mlines = (New-Object Text.UTF8Encoding($false)).GetString($mb).Split("`n")
        $hd = $mlines[0].TrimEnd("`r").Split("`t"); $ci = @{}; for ($i = 0; $i -lt $hd.Count; $i++) { $ci[$hd[$i]] = $i }
        $rows = New-Object System.Collections.Generic.List[object]; $seen = @{}
        foreach ($t in $tops) { $seen[$t[1].ToLowerInvariant()] = 1 }
        for ($i = 1; $i -lt $mlines.Count; $i++) {
            $l = $mlines[$i].TrimEnd("`r"); if (-not $l) { continue }
            $c = $l.Split("`t"); $p = $c[$ci['path']]; $st = $c[$ci['stored']]
            $kind = if ($st -ceq 'file') { 'file' } elseif ($st.StartsWith('link:')) { 'link' } else { 'bad' }
            if (-not (Pp-NameOk $p) -or -not $p.Contains('/') -or $c[$ci['bytes']] -cnotmatch '^[0-9]+\z' -or -not (Pp-IsSha $c[$ci['sha256']]) -or $kind -eq 'bad' -or $seen.ContainsKey($p.ToLowerInvariant())) { return (& $fail 'the new MANIFEST.tsv names a file twice or a file no system can hold') }
            $seen[$p.ToLowerInvariant()] = 1
            $rows.Add([pscustomobject]@{ Path = $p; Bytes = [long]$c[$ci['bytes']]; Sha = $c[$ci['sha256']]; Kind = $kind; Target = $(if ($kind -eq 'link') { $st.Substring(5) } else { '' }) })
        }
        $byPath = @{}; foreach ($r in $rows) { $byPath[$r.Path] = $r }
        foreach ($r in $rows) { if ($r.Kind -eq 'link' -and (-not $byPath.ContainsKey($r.Target) -or $byPath[$r.Target].Kind -ne 'file')) { return (& $fail 'the new MANIFEST.tsv names a file twice or a file no system can hold') } }
        # 6. space and hard links
        try { [void][IO.Directory]::CreateDirectory($next) } catch { return (& $fail "the pack's folder cannot be changed") }
        $hl = $false; try { $hl = New-HardLink "$next\.probe" (Join-Path $PACK 'MANIFEST.tsv'); Del-File "$next\.probe" } catch { }
        $need = $putb + 8388608
        if (-not $hl) { foreach ($r in $rows) { if ($r.Kind -eq 'file') { $need += $r.Bytes } } }
        if ((Pp-Free $SUPPORT) -lt $need) { return (& $fail "there is not enough free disk space for the new pack ($(Human $need) needed)") }
        # 7. build: clone (hard links), drop what the new pack does not have, write the changed files as new files
        Dl-Status 92 'Preparing the new pack...'
        $packFull = [IO.Path]::GetFullPath($PACK).TrimEnd('\')
        $want = New-Object 'System.Collections.Generic.HashSet[string]' ([StringComparer]::Ordinal)
        foreach ($r in $rows) { [void]$want.Add($r.Path) }; foreach ($t in $tops) { [void]$want.Add($t[1]) }
        $k = 0
        foreach ($s in [IO.Directory]::GetFiles($packFull, '*', 'AllDirectories')) {
            $rel = $s.Substring($packFull.Length + 1).Replace('\', '/')
            if (-not $want.Contains($rel) -or (Test-Reparse $s)) { continue }
            $d = Pp-Path $next $rel
            try { [void][IO.Directory]::CreateDirectory([IO.Path]::GetDirectoryName($d)); [void](Link-OrCopy $d $s) } catch { return (& $fail 'the new pack could not be prepared (is the disk full?)') }
            if ((++$k % 500) -eq 0) { Pump }
        }
        Pp-Crash 'clone'
        Dl-Status 93 'Unpacking the pack update...'
        $buf = New-Object byte[] (1MB)
        foreach ($c in $puts) {
            $d = Pp-Path $next $c[1]; $limit = [long]$c[2]
            try {
                if ([IO.File]::Exists($d)) { [IO.File]::Delete($d) }
                [void][IO.Directory]::CreateDirectory([IO.Path]::GetDirectoryName($d))
                $in = $ents[('files/' + $c[1]).ToLowerInvariant()].Open(); $out = New-Object IO.FileStream($d, [IO.FileMode]::CreateNew, [IO.FileAccess]::Write)
                try { $tot = [long]0; while (($r = $in.Read($buf, 0, $buf.Length)) -gt 0) { $tot += $r; if ($tot -gt $limit) { throw 'too big' }; $out.Write($buf, 0, $r) }; $out.Flush($true) } finally { $out.Dispose(); $in.Dispose() }
            } catch { return (& $fail 'the pack update does not unpack (a damaged file, or the disk is full)') }
        }
    } finally {
        if ($zip) { $zip.Dispose() }; if ($zs) { $zs.Dispose() }
        if ($script:PP_CLEAN) { try { Remove-Tree $next } catch { }; try { Remove-Tree $tmp } catch { } }
    }
    Pp-Crash 'apply'
    foreach ($r in $rows) {
        if ($r.Kind -ne 'link') { continue }
        $lp = Pp-Path $next $r.Path; $tp = Pp-Path $next $r.Target
        $li = if ([IO.File]::Exists($lp)) { [UaReforged.PpNative]::FileId($lp) } else { '' }
        if ($li -and $li -eq [UaReforged.PpNative]::FileId($tp)) { continue }
        try { Del-File $lp; [void][IO.Directory]::CreateDirectory([IO.Path]::GetDirectoryName($lp)); [void](Link-OrCopy $lp $tp) } catch { return (& $fail 'the new pack could not be prepared') }
    }
    if (-not (Pp-Write "$next\PACK-VERSION" ($label + "`n"))) { return (& $fail 'the new pack could not be prepared') }
    # 8. the whole new folder checked: every file by SHA-256 (a shared file that is the same file as its stored file is
    # checked with it), no file more, none missing, no junctions or links
    Dl-Status 95 'Checking every file of the new pack...'
    $bad = ''
    $expect = @{}
    foreach ($r in $rows) { if ($r.Kind -eq 'file') { $expect[$r.Path] = $r.Sha } }
    foreach ($t in $tops) { $expect[$t[1]] = $t[3] }
    $sha = [Security.Cryptography.SHA256]::Create(); $expect['PACK-VERSION'] = (([BitConverter]::ToString($sha.ComputeHash((New-Object Text.UTF8Encoding($false)).GetBytes($label + "`n")))) -replace '-', '').ToLowerInvariant(); $sha.Dispose()
    foreach ($r in $rows) {
        if ($r.Kind -ne 'link') { continue }
        $lp = Pp-Path $next $r.Path; $li = [UaReforged.PpNative]::FileId($lp)
        if (-not $li -or $li -ne [UaReforged.PpNative]::FileId((Pp-Path $next $r.Target))) { $expect[$r.Path] = $byPath[$r.Target].Sha }
    }
    $k = 0
    foreach ($p in @($expect.Keys)) {
        $fp = Pp-Path $next $p
        if (-not [IO.File]::Exists($fp) -or (Test-Reparse $fp) -or (Get-Sha256 $fp) -ne $expect[$p]) { $bad = $p; break }
        if ((++$k % 50) -eq 0) { Pump }
        if ($script:DL_CANCEL) { return (& $fail 'cancelled' 130) }
    }
    if (-not $bad) {
        $nextFull = [IO.Path]::GetFullPath($next).TrimEnd('\'); $all = @{}
        foreach ($s in [IO.Directory]::GetFiles($nextFull, '*', 'AllDirectories')) { $all[$s.Substring($nextFull.Length + 1).Replace('\', '/')] = 1 }
        foreach ($d in [IO.Directory]::GetDirectories($nextFull, '*', 'AllDirectories')) { if (Test-Reparse $d) { $bad = 'a junction' } }
        foreach ($p in $all.Keys) { if (-not ($want.Contains($p) -or $p -ceq 'PACK-VERSION')) { $bad = $p } }
        foreach ($p in $want) { if (-not $all.ContainsKey($p)) { $bad = $p } }
    }
    if ($bad) {
        try { [IO.File]::WriteAllText((Join-Path $SUPPORT 'pack-patch-failed.txt'), $e.To + "`r`n") } catch { }
        return (& $fail "the installed pack's files are not the ones this update starts from ($bad)" 4)
    }
    Pp-Crash 'verify'
    # 9. the switch (no other copy plays): flushed marker, two write-through renames, flushed marker
    if (-not (Pp-UseEx)) { return (& $fail 'another copy of UA Reforged is running' 3) }
    if (-not (Pp-Write $sw ("verified`n$($e.To)`t$($e.Target)`n"))) { Pp-UseSh; return (& $fail "the pack's folder cannot be changed") }
    Pp-Crash 'marker'
    if (-not (Pp-Move $PACK $prev)) { Del-File $sw; Pp-UseSh; return (& $fail 'the pack could not be moved aside') }
    Pp-Crash 'prev'
    if (-not (Pp-Move $next $PACK)) { [void](Pp-Move $prev $PACK); Del-File $sw; Pp-UseSh; return (& $fail 'the new pack could not be put in place') }
    Pp-Crash 'switch'
    if (-not (Pp-Write $sw ("switched`n$($e.To)`t$($e.Target)`n"))) { Log 'pack patch: the switch mark could not be updated (the next start finishes it)' }
    Pp-Crash 'switched'
    if ($env:UA_PACKPATCH_CRASH -eq 'cleanup') { $i = 0; foreach ($s in [IO.Directory]::GetFiles("$prev\hd-models")) { if ((++$i % 2) -eq 1) { [IO.File]::Delete($s) } }; Pp-Crash 'cleanup' }
    try { Remove-Tree $prev; Remove-Tree $tmp; Del-File $sw } catch { Log "pack patch: cleanup: $_ (the next start finishes it)" }
    Pp-UseSh
    try { [IO.File]::WriteAllText((Join-Path $PACK '.links-done'), (Get-Date -Format 'yyyy-MM-dd HH:mm:ss') + "`r`n") } catch { }
    Log "pack patch: $($e.From) -> $($e.To) installed ($label)"
    return 0
}
function Pack-PatchCheck {
    if (-not [IO.Directory]::Exists((Join-Path $PACK 'hd-models'))) { return }
    if (-not [IO.File]::Exists($script:DL_CONF)) { return }
    $script:PP_DL = Join-Path $SUPPORT 'pack-patch-download'
    if (-not $script:PP_WRITER) { Log 'pack patch: another copy of UA Reforged holds the pack; no update this start'; return }
    if (-not (Pp-NoLinks)) { Log 'pack patch: a pack folder is a junction or link; no updates'; return }
    $cur = ''; try { $cur = Get-Sha256 (Join-Path $PACK 'MANIFEST.tsv') } catch { }
    if (-not (Pp-IsSha $cur)) { Log 'pack patch: the installed pack has no MANIFEST.tsv'; return }
    if (-not (Links-WaitShort 'pack patch')) { return }
    if (-not $script:LINKS_DONE) { Links-Load }
    if ($script:L_PATCHES.Count -eq 0) { Log "pack patch: none offered (pack $(Pack-Version))"; return }
    if (-not (Pp-Plan $cur)) {
        $was = Pack-Version
        if ($script:PP_KNOWN -and $was -ne $script:PP_KNOWN -and (Pp-UseEx)) {
            if (Pp-Write (Join-Path $PACK 'PACK-VERSION') ($script:PP_KNOWN + "`n")) { Log "pack patch: the installed pack is $($script:PP_KNOWN) (its label said $(if ($was) { $was } else { 'nothing' })); label corrected" }
            Pp-UseSh
        }
        Log "pack patch: pack $(Pack-Version) is up to date"; return
    }
    $skipFile = Join-Path $SUPPORT 'pack-patch-skip.txt'; $skip = ''
    try { if ([IO.File]::Exists($skipFile)) { $skip = ([IO.File]::ReadAllLines($skipFile) | Select-Object -First 1).Trim() } } catch { }
    if ($skip -and $skip -eq $script:PP_TO) { Log "pack patch: $(Pack-Version) -> $($script:PP_TO) is out; not asking (skipped)"; return }
    $next = "$PACK.next"
    try { [void][IO.Directory]::CreateDirectory($next); [IO.File]::WriteAllText((Join-Path $next 'probe'), ''); Remove-Tree $next }
    catch { try { Remove-Tree $next } catch { }; Log "pack patch: $($script:PP_TO) is out, but the pack's folder cannot be changed; skipped"; return }
    $yes = 'Update the pack'; $later = 'Later'; $never = "Don't ask again for this update"
    $b = '' + $env:UA_PACKPATCH_AUTO
    if ($b) { Log "pack patch: $(Pack-Version) -> $($script:PP_TO) ($($script:PP_TOTAL) bytes) is out; test answer $b" }
    else {
        $b = Ask ("A small update for the Reforge pack is ready (version $($script:PP_TO), $(Human $script:PP_TOTAL)).`r`n`r`n" +
                  'It downloads only the changed files, then checks every file of the new pack (about a minute) before it replaces the current one. Later asks again on the next start.') $yes @($never, $later, $yes)
        Log "pack patch: $(Pack-Version) -> $($script:PP_TO) ($($script:PP_TOTAL) bytes) is out; chose [$(if ($b) { $b } else { 'closed' })]"
    }
    if ($b -eq $never -or $b -eq 'skip') { try { [IO.File]::WriteAllText($skipFile, $script:PP_TO + "`r`n") } catch { }; Log "pack patch: not asking again for $($script:PP_TO)"; return }
    if (-not ($b -eq $yes -or $b -eq 'update')) { Log 'pack patch: later'; return }
    $script:DL_DIR = $script:PP_DL; try { [void][IO.Directory]::CreateDirectory($script:DL_DIR) } catch { }
    Dl-UiStart 'Reforge pack update'
    foreach ($e in $script:PP_CHAIN) {
        $t0 = [DateTime]::UtcNow
        while ($true) {
            $rc = Pp-ApplyOne $e
            if ($rc -ne 75) { break }
            Dl-Again $script:PP_WHY (File-Size (Dl-Part (Join-Path $script:PP_DL $e.Name))) $e.Bytes ''
            if ($script:DL_AGAIN -eq 'help') { Open-Help $(if ($script:L_PACK_HELP) { $script:L_PACK_HELP } else { 'https://uareforged.pages.dev/downloads/#install-h' }) }
            if ($script:DL_AGAIN -ne 'again') { break }
            Dl-UiStart 'Reforge pack update'
        }
        if ($rc -eq 0) { Log ("pack patch: step took {0:N0} s" -f ([DateTime]::UtcNow - $t0).TotalSeconds); continue }
        if ($rc -eq 130) { Dl-UiClose; Log "pack patch: cancelled (the partial download stays; pack $(Pack-Version) kept)"; return }
        if ($rc -eq 75) { Log "pack patch: not now (the partial download stays; pack $(Pack-Version) kept)"; return }
        if ($rc -eq 3) { Dl-UiClose; Log "pack patch: $($script:PP_WHY); not now (pack $(Pack-Version) kept)"; return }
        Pp-Fail $script:PP_WHY; return
    }
    Dl-Status 100 'done'; Dl-UiClose
    Del-File $skipFile; Del-File (Join-Path $SUPPORT 'pack-patch-failed.txt'); try { Remove-Tree $script:PP_DL } catch { }
    Log "pack patch: the pack is now $(Pack-Version)"
}
function Pp-Fail([string]$why) {
    Log "pack patch: not installed - $why (pack $(Pack-Version) kept)"
    try { Remove-Tree $script:PP_DL } catch { }; Dl-UiClose
    $msg = "The Reforge pack update did not install: $(No-Paths $why).`r`n`r`nYour pack keeps version $(Pack-Version) and the game starts as usual."
    Log ('notice: ' + ($msg -replace '\s+', ' '))
    if (-not "$env:UA_PACKPATCH_AUTO$env:UA_NOTICE_AUTO$env:UA_DIALOG_SNAP") { if ((Ask $msg 'OK' @($script:T_BTN_HELP, 'OK')) -eq $script:T_BTN_HELP) { Open-Help (Support-Url) } }
}
# ======================================================================== Download and play (first launch)
# Sizes for the dialogs come from downloads.txt (docs/SIZES.md is the table they come from).
function Game-Bytes { $b = Conf1 'game_bytes'; if ($b) { return [long]$b } return [long]445000000 }
function Pack-DiskBytes { $b = Conf1 'pack_disk_bytes'; if ($b) { return [long]$b } return [long]2400000000 }
function Pack-Ready { # the pack can be downloaded: this build (or links.json) has an address for it
    if (-not [IO.File]::Exists($script:DL_CONF)) { return $false }
    if (-not $script:LINKS_DONE) { Links-Load }
    if (-not $script:L_PACK_URL -or $script:L_PACK_URL -like '*PACK-URL-NOT-SET*') { return $false }
    return (@($script:L_PACK_PARTS).Count -gt 0)
}
function Test-Answers { return [bool]("$env:UA_SETUP_AUTO$env:UA_GAME_AUTO") }

# Setup-First: the first launch with no game folder. One dialog, "Get Urban Assault and play": what it downloads, the
# total size, a rough time and the free disk space it needs, a ticked checkbox for the new look (the Reforge pack), and
# Download and play / I already have the game / Quit. "Install on my Quest..." is there when a Meta Quest is plugged in
# or Shift / the Start menu shortcut asked for it; otherwise a quiet "Meta Quest..." opens the same install flow, which
# looks for the headset again and has the help page (the launcher and the Start menu shortcut offer it too).
# Then one disk-space check for everything (Setup-Space) and one progress window for every download.
# Sets GAME and SETUP_DONE (the launcher then starts the game straight away this once), or exits the launcher cleanly
# (nothing half set up: the next start asks again).
function Setup-First {
    if (Is-GameDir $script:GAME) { return }
    if (-not $script:LINKS_DONE) { Links-Load }
    $canPack = (Pack-Ready) -and -not [IO.Directory]::Exists((Join-Path $PACK 'hd-models'))
    $again = ''
    while (-not (Is-GameDir $script:GAME)) {
        $pick = '' + $env:UA_SETUP_AUTO; $withPack = $true
        if (-not $pick -and $env:UA_GAME_AUTO) {
            if ($env:UA_GAME_AUTO -eq 'get' -or $env:UA_GAME_AUTO -eq 'Get the game') { $pick = if ($env:UA_PACK_AUTO -eq 'no') { 'game-only' } else { 'everything' } } else { $pick = 'quit' }
        }
        if ($again) {
            $pick = $again; $withPack = $script:SETUP_PACK; $again = ''; Log 'setup: trying again'
        } elseif ($pick) {
            if ($pick -eq 'game-only' -or $pick -eq 'folder-only') { $withPack = $false }
            Log "setup: test answer $pick"
        } else {
            $check = ''; $what = $script:T_SETUP_WHAT_GAME
            $dl = Game-Bytes
            if ($canPack) {
                $dl += Pack-Total; $what = $script:T_SETUP_WHAT
                $check = Tsub $script:T_SETUP_CHECK 'PACK' (Human (Pack-Total))
            }
            $text = Join-Lines "$($script:T_FREE_LINE) $what" `
                (Tsub $script:T_SETUP_SIZE 'SIZE' (Human $dl) 'MIN' (Setup-Minutes $dl) 'FREE' (Human (Setup-Need 'get' $canPack))) `
                $script:T_SETUP_OWN $script:T_SETUP_CREDIT
            if ($script:L_MESSAGE) { $text += "`r`n`r`n" + $script:L_MESSAGE }
            $btns = @($script:T_BTN_SETUP, $script:T_BTN_OWN)
            $usb = [bool](Q-UsbSeen)
            $quest = $usb -or ((Get-Variable -Name questAsked -Scope Script -ValueOnly -ErrorAction SilentlyContinue) -eq $true)
            if ($quest) {
                $btns += 'Install on my Quest...'
                if ($usb) { $text += "`r`n`r`n" + $script:T_SETUP_QUEST }
            } else {
                # the quiet way to the Quest install when no headset is seen yet (plugged in later, or USB missed it):
                # the install flow explains the steps, looks for the headset again (Try again) and has the help page
                $btns += 'Meta Quest...'
            }
            $btns += $script:T_BTN_QUIT
            $r = Ask-Ex $script:T_SETUP_HEADING $text $script:T_BTN_SETUP $btns $check $true '' @() 0
            $withPack = $r.Check
            Log "setup: chose [$(if ($r.Button) { $r.Button } else { 'closed' })], pack $([int]$withPack), quest button $([int]$quest)"
            if ($r.Button -eq $script:T_BTN_SETUP) { $pick = 'everything' }
            elseif ($r.Button -eq $script:T_BTN_OWN) { $pick = 'folder' }
            elseif ($r.Button -eq 'Install on my Quest...' -or $r.Button -eq 'Meta Quest...') { $pick = 'quest' }
            else { $pick = 'quit' }
        }
        if (-not $canPack) { $withPack = $false }
        switch ($pick) {
            { $_ -eq 'everything' -or $_ -eq 'game-only' } {
                if (-not (Setup-Space 'get' $withPack)) { Log 'stopped at the disk-space notice'; exit 0 }
                $withPack = $script:SETUP_PACK
                $rc = Setup-Run 'get' $withPack
                if ($rc -eq 1 -and (Test-Answers)) { exit 0 }
                if ($rc -eq 2) { Log 'stopped: help page opened, nothing set up'; exit 0 }
                if ($rc -eq 3) {
                    if (Game-Pick) {
                        # (as with "I already have the game": Quit at the disk-space notice stops, the game does not start)
                        if (-not (Setup-Space 'folder' $withPack)) { Log 'stopped at the disk-space notice'; exit 0 }
                        [void](Setup-Run 'folder' $script:SETUP_PACK)
                    } elseif (Test-Answers) { exit 0 }
                }
                if ($rc -eq 4) { $again = 'everything'; if ((Test-Answers) -or $env:UA_DIALOG_SNAP) { $env:UA_NOTICE_AUTO = 'later' } }   # (a test run tries once more, then stops)
                break
            }
            { $_ -eq 'folder' -or $_ -eq 'folder-only' } {
                if (Game-Pick) {
                    if (-not (Setup-Space 'folder' $withPack)) { Log 'stopped at the disk-space notice'; exit 0 }
                    [void](Setup-Run 'folder' $script:SETUP_PACK)
                } elseif ($env:UA_SETUP_AUTO) { exit 0 }
                break
            }
            'quest' {
                $rc = Quest-Install
                if ($rc -eq 2) { Log 'stopped after the Quest install'; exit 0 }
                if ($env:UA_SETUP_AUTO) { Log 'stopped after the Quest install (test run)'; exit 0 }
                break
            }
            default { Log 'stopped at the first-launch choice'; exit 0 }
        }
    }
    $script:SETUP_DONE = $true
}
function Game-Choose { Setup-First }   # (the older name)

# Setup-Need get|folder <pack>: the free disk space the whole setup needs, in bytes: the game while it unpacks (1.5 GB),
# the pack while it installs (2.8 x its download, less what is already downloaded) on top of the unpacked game.
function Setup-Need([string]$kind, [bool]$withPack) {
    $p = [long]0
    if ($withPack) { $p = Pack-Need }
    if ($kind -ne 'get') { return $p }
    $gd = [long]675000000; $c = Conf1 'game_disk_bytes'; if ($c) { $gd = [long]$c }
    $g = Game-Need
    if ($p -gt 0 -and ($gd + $p) -gt $g) { $g = $gd + $p }
    return $g
}
# Setup-Space get|folder <pack>: the one disk-space check before anything downloads. Sets SETUP_PACK ($false when the
# player continues without the new look). Returns $false when the player quits. Not enough room for both, but for the
# game: Continue without the new look / Try again / Get help / Quit. Not enough even for the game: Try again / Get help /
# Quit. Test runs: UA_SPACE_AUTO=again|nopack|help|quit answers it (again: once, then quit); UA_TEST_FREE_BYTES pretends.
function Setup-Space([string]$kind, [bool]$withPack) {
    $script:SETUP_PACK = $withPack
    while ($true) {
        $need = Setup-Need $kind $script:SETUP_PACK; $free = Free-Bytes $SUPPORT
        if ($free -lt 0) { Log "setup: free disk space unknown; not checked ($(Human $need) needed)"; return $true }
        if ($free -ge $need) { Log "setup: disk space ok ($(Human $free) free, $(Human $need) needed)"; return $true }
        Log "setup: not enough disk space ($(Human $free) free, $(Human $need) needed)"
        $solo = $script:SETUP_PACK -and ($free -ge (Setup-Need $kind $false))
        if ($solo) {
            $msg = Tsub $script:T_SPACE_PACK 'NEED' (Human $need) 'FREE' (Human $free)
            $btns = @($script:T_BTN_NOPACK, $script:T_BTN_AGAIN, $script:T_BTN_HELP, $script:T_BTN_QUIT); $def = $script:T_BTN_NOPACK
        } else {
            $msg = Tsub $script:T_SPACE_ALL 'NEED' (Human $need) 'FREE' (Human $free)
            $btns = @($script:T_BTN_AGAIN, $script:T_BTN_HELP, $script:T_BTN_QUIT); $def = $script:T_BTN_AGAIN
        }
        Log "notice: $msg"
        $b = '' + $env:UA_SPACE_AUTO
        if ($b) {
            Log "setup: disk space: test answer $b"; if ($b -eq 'again') { $env:UA_SPACE_AUTO = 'quit' }
        } else {
            $b = (Ask-Ex $script:T_SPACE_HEADING $msg $def $btns '' $false '' @() 0).Button
            Log "setup: disk space: chose [$(if ($b) { $b } else { 'closed' })]"
        }
        if ($b -eq $script:T_BTN_NOPACK -or $b -eq 'nopack') { if ($solo) { $script:SETUP_PACK = $false; return $true } }
        elseif ($b -eq $script:T_BTN_AGAIN -or $b -eq 'again') { }
        elseif ($b -eq $script:T_BTN_HELP -or $b -eq 'help') { Open-Help (Support-Url) }
        else { return $false }
    }
}

# Setup-Run get|folder <pack>: the downloads in one progress window with the overall progress and the current step.
# Returns like Game-Get (0 ok, 1 cancelled, 2 help page opened, 3 choose a folder instead, 4 try again). The pack never
# stops the game: on a problem it shows its own notice and the game starts with the 1998 look.
function Setup-Run([string]$kind, [bool]$withPack) {
    $gb = [long]0; $pb = [long]0; $steps = 0; $n = 0
    if ($kind -eq 'get') { $gb = Game-Bytes }
    if ($withPack) { $pb = Pack-Total }
    if (-not $withPack -and -not [IO.Directory]::Exists((Join-Path $PACK 'hd-models')) -and (Pack-Ready)) {
        [IO.File]::WriteAllText($script:PACK_OFF, ''); $script:PACK_ASKED = $true; Log 'setup: Reforge pack skipped (the launcher offers it)'
    }
    if ($gb -gt 0) { $steps++ }; if ($pb -gt 0) { $steps++ }
    if ($steps -eq 0) { return 0 }
    $total = $gb + $pb
    $script:SETUP_ON = $true; $script:SETUP_BASE = 0; $script:SETUP_SPAN = 100; $script:SETUP_STEP = ''
    Dl-UiStart 'Setting up UA Reforged'
    if ($gb -gt 0) {
        $n++; $script:SETUP_STEP = "Step $n of ${steps}: the game ($(Human $gb))"; $script:SETUP_BASE = 0; $script:SETUP_SPAN = [int]($gb * 100 / $total)
        Log "setup: $($script:SETUP_STEP)"
        $rc = Game-Get
        if ($rc -ne 0) { $script:SETUP_ON = $false; Dl-UiClose; return $rc }
    }
    if ($pb -gt 0) {
        $n++; $script:SETUP_STEP = "Step $n of ${steps}: the new look ($(Human $pb))"; $script:SETUP_BASE = [int]($gb * 100 / $total); $script:SETUP_SPAN = 100 - $script:SETUP_BASE
        Log "setup: $($script:SETUP_STEP)"
        [void](Pack-Get)
    }
    $script:SETUP_ON = $false; Dl-UiClose
    Log 'setup: done'
    return 0
}

# ======================================================================== the launcher (every start)
# Play-Menu: the campaign (when the game has Metropolis Dawn; the last choice is remembered), Play, Install on my
# Quest, and Get the Reforge pack while none is installed (Resume after a stopped download). The launcher is the pack
# offer, so Pack-Offer asks nothing more this launch. Returns base|ghor|taer, or exits (Quit).
function Play-Menu {
    $script:PACK_ASKED = $true
    $md = [IO.Directory]::Exists((Join-Path $script:GAME 'Ghor_env')) -or [IO.Directory]::Exists((Join-Path $RUN 'Ghor_env'))
    $items = @(); $label = ''
    if ($md) { $label = 'Campaign:'; $items = @('Urban Assault', 'Metropolis Dawn: Ghorkov', 'Metropolis Dawn: Taerkasten') }
    $sel = 0; $cf = Join-Path $SUPPORT 'campaign.txt'
    if ([IO.File]::Exists($cf)) { switch (([IO.File]::ReadAllText($cf)).Trim()) { 'ghor' { $sel = 1 } 'taer' { $sel = 2 } } }
    $auto = '' + $env:UA_PLAY_AUTO
    while ($true) {
        $canPack = -not [IO.Directory]::Exists((Join-Path $PACK 'hd-models')) -and (Pack-Ready)
        $have = [long]0; $pbtn = 'Get the Reforge pack...'
        if ($canPack) {
            $have = Pack-Have
            if ($have -gt 0) { $pbtn = 'Resume the Reforge pack...' }
        }
        $idx = $sel
        if ($auto) {
            $b = $auto; Log "launcher: test answer $b"; $auto = 'play'   # a test run answers once, then plays
        } else {
            $text = if ($md) { 'Ready to play. Metropolis Dawn is the expansion, with two more campaigns.' } else { 'Ready to play.' }
            if ($canPack -and $have -gt 0) { $text += "`r`n`r`nThe Reforge pack download stopped at $(Human $have) of $(Human (Pack-Total)). Resume it to get the new look; until then the game has its 1998 look." }
            elseif ($canPack) { $text += "`r`n`r`nThe Reforge pack is not installed, so the game has its 1998 look. Get the Reforge pack adds the new look ($(Human (Pack-Total)) download)." }
            $btns = @('Play', 'Install on my Quest...'); if ($canPack) { $btns += $pbtn }; $btns += 'Quit'
            $r = Ask-Ex 'UA Reforged' $text 'Play' $btns '' $false $label $items $sel
            $b = $r.Button; $idx = $r.Index
            Log "launcher: chose [$(if ($b) { $b } else { 'closed' })]"
        }
        if ($b -eq 'Play' -or $b -eq 'play') { break }
        elseif ($b -eq 'Install on my Quest...' -or $b -eq 'quest') { if ((Quest-Install) -eq 2) { Log 'stopped after the Quest install'; exit 0 } }
        elseif ($b -eq 'Get the Reforge pack...' -or $b -eq 'Resume the Reforge pack...' -or $b -eq 'pack') { [void](Pack-Get) }
        else { Log 'stopped at the launcher'; exit 0 }
        $sel = $idx
    }
    $c = 'base'
    if ($md) { if ($idx -eq 1) { $c = 'ghor' } elseif ($idx -eq 2) { $c = 'taer' } }
    [IO.File]::WriteAllText($cf, $c + "`r`n")
    return $c
}

function Game-Pick {
    if ($env:UA_TEST_FOLDER) {
        $g = $env:UA_TEST_FOLDER.TrimEnd('\'); Log 'folder picker (test run): a folder was chosen'
    } else {
        if ($env:UA_NOTICE_AUTO) { Log 'folder picker (test run: skipped)'; exit 0 }
        $dlg = New-Object Windows.Forms.FolderBrowserDialog
        $dlg.Description = 'Choose your Urban Assault folder (it contains DATA and LEVELS). UA Reforged only reads it.'
        $dlg.ShowNewFolderButton = $false
        $owner = New-Object Windows.Forms.Form; $owner.TopMost = $true; $owner.ShowInTaskbar = $false
        $r = $dlg.ShowDialog($owner); $owner.Dispose()
        if ($r -ne [Windows.Forms.DialogResult]::OK) { return $false }
        $g = $dlg.SelectedPath.TrimEnd('\')
    }
    if (Is-GameDir $g) { $script:GAME = $g; return $true }
    if ($env:UA_TEST_FOLDER) { Log 'folder picker (test run): not a game folder'; return $false }
    Stats-Error 'game_folder_invalid' ''
    [void](Ask 'That folder has no DATA and LEVELS folders. Pick the folder of your Urban Assault install.' 'OK' @('OK'))
    return $false
}

# ======================================================================== anonymous usage stats (docs/usage-stats.md)
# Stats-Ask: the question, once (when usage-stats.txt doesn't exist yet). Nothing is pre-selected: no button has the
# focus and Enter presses nothing; Esc or closing the window = No. The privacy address in the text is a link: it opens
# the privacy page in the browser and leaves the question open. Only the answer is written here; the game makes
# the random install number and does all the sending. Test runs: UA_STATS_AUTO=yes|no|dismiss answers it;
# UA_CAMPAIGN without UA_STATS_AUTO skips it; UA_DIALOG_SNAP saves the dialog as a PNG and answers it as dismissed.
$script:STATS_YES = 'Yes, happy to help'
$script:STATS_NO = 'No thanks'
function Stats-Ask {
    $f = Join-Path $SUPPORT 'usage-stats.txt'
    if ([IO.File]::Exists($f)) { return }
    $b = '' + $env:UA_STATS_AUTO
    if ($b) { Log "usage stats: test answer $b" }
    elseif ($env:UA_CAMPAIGN) { Log 'usage stats: not asked (test run)'; return }
    else {
        $text = "Share anonymous stats and crash reports, and we'll use them to fix bugs and keep the game running smoothly. " +
                "Nothing personal is ever sent, and you can change your mind anytime in Options." +
                "`r`n`r`nWant the details? uareforged.pages.dev/privacy"
        $script:AskNoFocus = $true
        $script:AskLinkText = 'uareforged.pages.dev/privacy'; $script:AskLinkUrl = 'https://uareforged.pages.dev/privacy/#usage-stats'
        try { $b = (Ask-Ex 'Help make UA Reforged better?' $text '' @($script:STATS_YES, $script:STATS_NO) '' $false '' @() 0).Button }
        finally { $script:AskNoFocus = $false; $script:AskLinkText = ''; $script:AskLinkUrl = '' }
        if ($env:UA_DIALOG_SNAP) { $b = '' }
    }
    $ans = if ($b -eq $script:STATS_YES -or $b -eq 'yes') { 'yes' } else { 'no' }
    [IO.File]::WriteAllText($f + '.tmp', "# UA Reforged: anonymous usage stats (Options > Send anonymous usage stats)`nanswer = $ans`n")
    Move-Item -LiteralPath ($f + '.tmp') -Destination $f -Force
    Log "usage stats: answer $ans ($(if ($b) { $b } else { 'dismissed' }))"
}

# Stats-Error <code> <number or ''>: a problem the game reports at its next start, only while the player has said yes.
# One line per problem (a code from the fixed list, a number), nothing else; the game keeps at most 20 events.
function Stats-Error([string]$code, [string]$detail) {
    $f = Join-Path $SUPPORT 'usage-stats.txt'
    try {
        if (-not [IO.File]::Exists($f) -or -not (@([IO.File]::ReadAllLines($f)) -contains 'answer = yes')) { return }
        $line = "event=error`tcode=$code"
        if ($detail -match '^[0-9]{1,9}$') { $line += "`tdetail=$detail" }
        [IO.File]::AppendAllText((Join-Path $SUPPORT 'usage-stats-queue.txt'), $line + "`n")
        Log "usage stats: $code kept for the game"
    } catch { Log "usage stats: $_" }
}

# ---- the game itself, and RESTART NOW ------------------------------------------------------------------------------
# Start-EngineLoop <engine> <arguments> <working folder> <log folder>: starts the engine (its output into
# engine.log / engine-err.log in the log folder) and starts it again while it exits with 85 (RESTART NOW in the
# game: a change only a new start shows), same arguments and environment, at most 6 starts in a row (later starts
# append to the logs). Returns the last exit code; 85 at the cap counts as a normal end, after telling the player
# (UA_NOTICE_AUTO: logged only). $script:RestartCapped = $true when the cap stopped a restart.
# The log files are written without a buffer of their own ($script:EngineLogBuffer = 1 byte: every piece the engine
# writes goes to the file at once, so engine.log is current while the game runs; a 4 KB buffer held back up to 4 KB).
# The engine writes its output unbuffered on Windows (main.cpp), so what reaches the pipe before a crash is in the file.
$script:EngineLogBuffer = 1
# The logs are capped: engine.log and engine-err.log each take at most $script:EngineLogCap bytes over all the starts
# of one launch (later starts append); past it one line says so and the rest of the game's output is read and dropped
# (the game never waits on a full pipe). Network input must never be able to fill the disk through the game's output.
# The line that says so counts against the cap (room is kept for it), it is written by the read that crosses the cap
# (also when that is the game's last), and once per log: a later start that finds the log at its cap writes nothing.
$script:EngineLogCap = 64MB
if (-not ('UaLogCap2' -as [type])) {
    Add-Type -TypeDefinition @'
using System;
using System.IO;
using System.Threading.Tasks;
public static class UaLogCap2 {
    public static Task Copy(Stream src, Stream dst, long cap) {
        byte[] note = System.Text.Encoding.ASCII.GetBytes("\r\n[the game's output stops here: this log reached its size limit]\r\n");
        long left = cap - note.Length - dst.Length;
        bool told = left < 0;   // (an earlier start of this launch reached the cap: its line is there)
        return Task.Run(() => {
            byte[] buf = new byte[65536];
            int n;
            while ((n = src.Read(buf, 0, buf.Length)) > 0) {
                if (told)
                    continue;
                int take = (int)Math.Min((long)n, left);
                if (take > 0) {
                    dst.Write(buf, 0, take);
                    left -= take;
                }
                if (take < n) {
                    dst.Write(note, 0, note.Length);
                    told = true;
                }
                dst.Flush();
            }
        });
    }
}
'@
}
function Start-EngineLoop([string]$engine, [string[]]$engineArgs, [string]$workDir, [string]$logDir) {
    $env:UA_RELAUNCH_CODE = '85'
    $script:RestartCapped = $false
    $starts = 0
    while ($true) {
        $starts++
        $psi = New-Object System.Diagnostics.ProcessStartInfo
        $psi.FileName = $engine
        $psi.Arguments = (($engineArgs | ForEach-Object { Quote-Arg ([string]$_) }) -join ' ')
        $psi.WorkingDirectory = $workDir
        $psi.UseShellExecute = $false
        $psi.RedirectStandardOutput = $true
        $psi.RedirectStandardError = $true
        $p = [System.Diagnostics.Process]::Start($psi)
        # (shared for reading, so the logs can be opened while the game runs)
        $mode = if ($starts -eq 1) { [IO.FileMode]::Create } else { [IO.FileMode]::Append }
        $elog = New-Object IO.FileStream((Join-Path $logDir 'engine.log'), $mode, [IO.FileAccess]::Write, [IO.FileShare]::ReadWrite, $script:EngineLogBuffer)
        $eerr = New-Object IO.FileStream((Join-Path $logDir 'engine-err.log'), $mode, [IO.FileAccess]::Write, [IO.FileShare]::ReadWrite, $script:EngineLogBuffer)
        $t1 = [UaLogCap2]::Copy($p.StandardOutput.BaseStream, $elog, [long]$script:EngineLogCap)
        $t2 = [UaLogCap2]::Copy($p.StandardError.BaseStream, $eerr, [long]$script:EngineLogCap)
        $p.WaitForExit()
        try { [void]$t1.Wait(5000); [void]$t2.Wait(5000) } catch { }
        $elog.Dispose(); $eerr.Dispose()
        $rc = $p.ExitCode
        Log "engine exit $rc"
        if ($rc -eq 85 -and $starts -lt 6) { Log 'restart: starting the game again'; continue }
        if ($rc -eq 85) {
            $rc = 0
            $script:RestartCapped = $true
            Log "notice: $script:T_RESTART_CAP"
            if (-not ($env:UA_NOTICE_AUTO -or $env:UA_DIALOG_SNAP)) { [void](Ask $script:T_RESTART_CAP 'OK' @('OK')) }
        }
        return $rc
    }
}
