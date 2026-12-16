# UA Reforged - Windows launcher (started by "UA Reforged.exe" with Windows PowerShell 5.1, no console window).
#
# The app ships no game data. On first launch the player picks their own Urban Assault folder (the one with DATA
# and LEVELS), or lets the app fetch the community OpenUA Standalone Package. That folder is only read, never
# written.
#
# The engine reads and writes everything relative to its working directory, so the launcher builds one per user:
#
#   %LOCALAPPDATA%\UA Reforged\game\
#
# Writable state (profiles, settings, the engine log ENV\ypa_log.txt) is COPIED there once from the player's folder;
# every read-only data folder is a directory junction back to the player's folder, refreshed on every launch (small
# loose files are hard-linked or copied). The engine's own shaders (res\) come from the install folder, because the
# Reforged renderer needs its versions; fonts\ merges both.
#
# Optional Reforge pack: %LOCALAPPDATA%\UA Reforged\reforge-pack\ (hd-models\, hd-textures\, hd-fmv\, ui\, ground\).
# Without it the game draws the 1998 look. The pack stores files that many levels share once; on first launch (and
# after a pack update) the launcher rebuilds the per-level layout as NTFS hard links (copies where that fails).
# First launch with no game folder: one "Get Urban Assault and play" step (one disk-space check first; then straight
# into the game) fetches the community OpenUA Standalone Package (from
# the Metropolis Dawn community's own server) and the Reforge pack in one go, or uses the player's own folder. Every
# later start shows a small launcher: the campaign, Play, Install on my Quest, and Get the Reforge pack while none is
# installed. All of it lives in downloads.ps1; every address is in downloads.txt (+ the site's links.json).
# Dialogs show no file paths: a player's path holds their account name. launcher.log keeps the paths.
#
# Anonymous usage stats (docs/usage-stats.md): asked once after the setup ("Help make UA Reforged better?"); off
# unless the player says yes; Options in the game changes it. The answer lives in usage-stats.txt next to
# launcher.log; the game (UA_SETTINGS_DIR) does the sending.
#
# Environment (for testing): UA_GAME_DIR=<folder> skips the first-launch setup, UA_CAMPAIGN=base|ghor|taer skips the
# launcher (and, without UA_STATS_AUTO, the stats question), UA_DATA_DIR=<folder> uses that folder instead of
# %LOCALAPPDATA%\UA Reforged, UA_LINKS_FILE=<file> reads that file instead of the site's links.json,
# UA_UPDATE_AUTO=update|download|later|skip answers the new-version notice (Update-Check in downloads.ps1: when
# links.json names a newer Windows version, one dialog before the launcher; Update now downloads the signed installer,
# checks it and hands over to update.ps1, which installs it silently and starts the new version; offline or anything
# odd: no dialog, no wait).
# Arguments go to the engine. "-UaPurge" (used by the uninstaller) removes %LOCALAPPDATA%\UA Reforged safely.
# "-UaQuest" (the Start menu shortcut "Install UA Reforged VR on my Quest") runs only "Install on my Quest" (quest.ps1);
# the first-launch dialog and the launcher have an "Install on my Quest" button, a Meta Quest plugged in at launch is
# offered it by itself, and holding Shift while starting UA Reforged still works.

Set-StrictMode -Version 2.0
$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'

$script:HERE = $PSScriptRoot
$script:INST = Split-Path -Parent $PSScriptRoot
$script:ENGINE = Join-Path $INST 'engine\UA-Reforged-engine.exe'
$script:OWN = Join-Path $INST 'engine'
if ($env:UA_DATA_DIR) { $script:SUPPORT = $env:UA_DATA_DIR } else { $script:SUPPORT = Join-Path $env:LOCALAPPDATA 'UA Reforged' }
$script:RUN = Join-Path $SUPPORT 'game'
$script:PACK = Join-Path $SUPPORT 'reforge-pack'
$script:CONF = Join-Path $SUPPORT 'game-folder.txt'
$script:LOG = Join-Path $SUPPORT 'launcher.log'
$script:LINKED = Join-Path $RUN '.launcher-links.txt'

$WRITABLE = @('ENV', 'SAVE', 'Ghorsave', 'Taersave', 'Ghor_env', 'Taer_env', 'NUCLEUS.INI', 'joyconf.txt')
$OWNED = @('res', 'fonts', 'hd-models', 'hd-textures', 'hd-fmv')   # built by the launcher, never linked straight to the player's folder

Add-Type -AssemblyName System.Windows.Forms, System.Drawing
[System.Windows.Forms.Application]::EnableVisualStyles()
$script:ICON = $null
try { $script:ICON = [System.Drawing.Icon]::ExtractAssociatedIcon((Join-Path $INST 'UA Reforged.exe')) } catch { }

# shared helpers (Log, Alert, junction-safe Remove-Tree, hard links) and the downloads
. (Join-Path $HERE 'downloads.ps1')
# "Install on my Quest": UA Reforged VR onto a Meta Quest over USB
. (Join-Path $HERE 'quest.ps1')
# Windows Firewall and co-op hosting: a Block rule for the game file is noticed and can be fixed with one prompt
. (Join-Path $HERE 'firewall.ps1')

# ---------------------------------------------------------------- uninstall: remove our data folder
if ($args.Count -ge 1 -and $args[0] -eq '-UaPurge') {
    if (Test-Path -LiteralPath $SUPPORT) { Remove-Tree $SUPPORT }
    exit 0
}

try { [void][IO.Directory]::CreateDirectory($RUN) } catch { Log "could not create ${RUN}: $_"; Fail "UA Reforged could not create its data folder. Check that your disk is not full." }
Log ("=== {0} launch from {1}" -f (Get-Date -Format 'yyyy-MM-dd HH:mm:ss'), $INST)
# the game file: missing, or Windows Security removed or blocked it -> the restore steps (never a bare failure)
function Engine-Check {
    $why = ''
    if (-not [IO.File]::Exists($ENGINE)) { $why = 'missing' }
    else { try { $fs = [IO.File]::Open($ENGINE, 'Open', 'Read', 'ReadWrite'); $fs.Dispose() } catch { $why = "blocked: $($_.Exception.Message)" } }
    if (-not $why) { return }
    Log "stopped: the game file is $why"
    Log ('notice: ' + (($script:W_ENGINE_TEXT + ' ' + $script:W_ENGINE_STEPS) -replace '\s+', ' '))
    if ($env:UA_NOTICE_AUTO -or $env:UA_DIALOG_SNAP) {
        if ($env:UA_DIALOG_SNAP) { [void](Ask-Ex $script:W_ENGINE_HEADING ($script:W_ENGINE_TEXT + "`r`n`r`n" + $script:W_ENGINE_STEPS) $script:W_BTN_SECURITY @($script:W_BTN_SECURITY, $script:T_BTN_HELP, $script:T_BTN_QUIT) '' $false '' @() 0) }
        exit 1
    }
    while ($true) {
        $b = (Ask-Ex $script:W_ENGINE_HEADING ($script:W_ENGINE_TEXT + "`r`n`r`n" + $script:W_ENGINE_STEPS) $script:W_BTN_SECURITY @($script:W_BTN_SECURITY, $script:T_BTN_HELP, $script:T_BTN_QUIT) '' $false '' @() 0).Button
        if ($b -eq $script:W_BTN_SECURITY) { try { Start-Process 'windowsdefender://threat/' } catch { Log "could not open Windows Security: $_" } }
        elseif ($b -eq $script:T_BTN_HELP) { Open-Help (Support-Url) }
        else { exit 1 }
    }
}
Engine-Check
# just updated by update.ps1: say so in the log
try { Update-Finish } catch { }


# Shift held while starting, or the Start menu shortcut (-UaQuest): "Install on my Quest" this time
$questOnly = ($args -contains '-UaQuest')
$questAsked = (([Windows.Forms.Control]::ModifierKeys -band [Windows.Forms.Keys]::Shift) -ne 0)

$script:GAME = ''
if ($env:UA_GAME_DIR) { $script:GAME = $env:UA_GAME_DIR }
elseif ([IO.File]::Exists($CONF)) { $script:GAME = ([IO.File]::ReadAllText($CONF)).Trim() }

# the site's links.json, read once per start in the background (the setup, the pack, the Quest install and the
# new-version notice all use that one read)
Links-Prefetch ((Is-GameDir $script:GAME) -and [IO.Directory]::Exists((Join-Path $PACK 'hd-models')))
# the pack locks: shared use lock for this whole run, the update lock when no other copy has it; an update cut off
# earlier is finished or undone here
try { Pack-LocksOpen } catch { Log "pack: locks: $_"; $script:PP_UNSAFE = $true }

try {
    # the Start menu shortcut: only "Install on my Quest" (the game folder, if any, is offered for copying)
    if ($questOnly) { Quest-Offer $false $true }
    # no game folder yet: "Set up UA Reforged" (the game + the Reforge pack in one step, or your own folder)
    Setup-First
    $GAME = [IO.Path]::GetFullPath($script:GAME).TrimEnd('\')
    if (-not $env:UA_GAME_DIR) { [IO.File]::WriteAllText($CONF, $GAME + "`r`n") }
    Log "game folder: $GAME"
    # anonymous usage stats: asked once (off unless the player says yes); the game reads the answer from here
    Stats-Ask
    # a Meta Quest plugged in (or Shift held): offer to install UA Reforged VR on it
    Quest-Offer $questAsked $false
    # a newer UA Reforged is out (links.json "latest"): one small notice before the launcher, then the start goes on (a slow
    # links.json is not stopped here: the pack update check uses it, and the notice then comes just before the game)
    try { Update-Check 'early' } catch { Log "update check: $_" }
    # Update now: update.ps1 installs the new version once this launcher has closed, then starts it
    if ($script:UPDATE_HANDED) { Log 'update: handed over to the installer; this launcher stops'; exit 0 }
    # the launcher: campaign, Play, Install on my Quest, Get the Reforge pack (UA_CAMPAIGN or -env skips it). Right after
    # a finished setup the game starts straight away (Urban Assault); every later start shows the launcher.
    # the game's first-start look choice: only for the start straight after this launcher's first setup (UA_FIRST_SETUP=1,
    # this run and its own RESTART NOW starts only)
    Remove-Item Env:UA_FIRST_SETUP -ErrorAction SilentlyContinue
    if ($script:SETUP_DONE) { $env:UA_FIRST_SETUP = '1' }
    $campaign = '' + $env:UA_CAMPAIGN
    if (-not $campaign -and $script:SETUP_DONE -and -not ($args -contains '-env')) {
        $campaign = 'base'; [IO.File]::WriteAllText((Join-Path $SUPPORT 'campaign.txt'), "base`r`n"); Log 'launcher: skipped (first start after the setup)'
    }
    if (-not $campaign -and -not ($args -contains '-env')) { $campaign = Play-Menu }

    # what the last launch linked: removed and made again, so a changed game folder or pack is picked up
    if ([IO.File]::Exists($LINKED)) {
        foreach ($n in [IO.File]::ReadAllLines($LINKED)) {
            if (-not $n) { continue }
            $p = Join-Path $RUN $n
            try { if ((Test-Path -LiteralPath $p) -or (Test-Reparse $p)) { Remove-Link $p } } catch { Log "could not remove the old link ${n}: $_" }
        }
        [IO.File]::Delete($LINKED)
    }
    $made = New-Object System.Collections.Generic.List[string]

    # writable state: copied once from the player's folder
    foreach ($name in $WRITABLE) {
        $dst = Join-Path $RUN $name; $src = Join-Path $GAME $name
        if (-not (Test-Path -LiteralPath $dst) -and (Test-Path -LiteralPath $src)) {
            try {
                Copy-Item -LiteralPath $src -Destination $dst -Recurse -Force
                Get-ChildItem -LiteralPath $dst -Recurse -Force -ErrorAction SilentlyContinue | Where-Object { -not $_.PSIsContainer } |
                    ForEach-Object { if ($_.IsReadOnly) { $_.IsReadOnly = $false } }
                if ([IO.File]::Exists($dst)) { [IO.File]::SetAttributes($dst, [IO.FileAttributes]::Normal) }
            } catch { Log "copy ${name}: $_"; Fail "Could not copy $name from your game folder." }
        }
    }

    # read-only game data: junctions (folders) and hard links or copies (loose files) into the player's folder;
    # never the writable or owned names, never the community package's own Windows programs
    foreach ($e in [IO.Directory]::GetFileSystemEntries($GAME)) {
        $name = [IO.Path]::GetFileName($e)
        if ($name.StartsWith('.')) { continue }
        if ($WRITABLE -contains $name -or $OWNED -contains $name) { continue }
        $dst = Join-Path $RUN $name
        if ($name -ieq 'ai-tuning.txt') {
            # the tuning file is edited from Options (Edit tuning file): copied once and never replaced, so edits stay
            # (a link would be removed and made again at the next start); put aside there ("Use the switch instead"
            # renames it ai-tuning.off.txt), it stays aside
            if (-not (Test-Path -LiteralPath $dst) -and -not [IO.File]::Exists((Join-Path $RUN 'ai-tuning.off.txt'))) {
                try { [IO.File]::Copy($e, $dst); [IO.File]::SetAttributes($dst, [IO.FileAttributes]::Normal) } catch { Log "copy ${name}: $_" }
            }
            continue
        }
        if ((Test-Path -LiteralPath $dst) -or (Test-Reparse $dst)) { continue }   # something the player put there
        if ([IO.Directory]::Exists($e)) {
            New-Junction $dst $e; $made.Add($name)
        } else {
            $ext = [IO.Path]::GetExtension($name).ToLowerInvariant()
            if ($ext -eq '.exe' -or $ext -eq '.dll') { continue }
            [void](Link-OrCopy $dst $e); $made.Add($name)
        }
    }
    # the engine's own shaders (the Reforged renderer needs its versions)
    $res = Join-Path $RUN 'res'
    if ((Test-Path -LiteralPath $res) -and -not (Test-Reparse $res)) { Remove-Tree $res }
    if (Test-Reparse $res) { Remove-Link $res }
    New-Junction $res (Join-Path $OWN 'res'); $made.Add('res')
    # fonts: the engine's free fonts, plus any extra fonts your game folder brings (same names win)
    $fonts = Join-Path $RUN 'fonts'
    if (Test-Reparse $fonts) { Remove-Link $fonts }
    if ([IO.Directory]::Exists($fonts)) { Remove-Tree $fonts }
    [void][IO.Directory]::CreateDirectory($fonts)
    foreach ($fdir in @((Join-Path $OWN 'fonts'), (Join-Path $GAME 'fonts'))) {
        if (-not [IO.Directory]::Exists($fdir)) { continue }
        foreach ($f in [IO.Directory]::GetFiles($fdir)) {
            $d = Join-Path $fonts ([IO.Path]::GetFileName($f))
            if ([IO.File]::Exists($d)) { [IO.File]::Delete($d) }
            [void](Link-OrCopy $d $f)
        }
    }

    # the optional Reforge pack: offer the one-click download when none is installed
    Pack-Offer
    # a small signed update for the installed pack (links.json "pack_patches"): one question, a few MB, swapped in safely
    try { Pack-PatchCheck } catch { Log "pack patch: $_ $($_.InvocationInfo.PositionMessage)"; try { Remove-Tree "$PACK.next"; Remove-Tree "$PACK.tmp" } catch { } }
    # a pack another copy is switching right now, or one that could not be put back: this start runs without it
    if ($script:PP_UNSAFE) { $PACK = Join-Path $SUPPORT 'reforge-pack.unavailable'; $script:PACK = $PACK }
    $lt = Join-Path $PACK 'LINKS.tsv'; $ld = Join-Path $PACK '.links-done'
    if ([IO.File]::Exists($lt) -and (-not [IO.File]::Exists($ld) -or [IO.File]::GetLastWriteTimeUtc($lt) -gt [IO.File]::GetLastWriteTimeUtc($ld)) -and (Pp-UseEx)) {
        Log "reforge pack: rebuilding shared files (LINKS.tsv)"
        if (-not (Install-PackLinks $PACK $false)) { Alert "The Reforge pack is incomplete (see launcher.log). The game starts with what is there." }
        Pp-UseSh
    }
    $fwd = { param($p) $p.Replace('\', '/') }
    $hdm = Join-Path $RUN 'hd-models'
    if (Test-Reparse $hdm) { Remove-Link $hdm }
    if ([IO.Directory]::Exists((Join-Path $PACK 'hd-models'))) {
        if (-not (Test-Path -LiteralPath $hdm)) { New-Junction $hdm (Join-Path $PACK 'hd-models'); $made.Add('hd-models') }
        $env:UA_HDMODELS_DIR = & $fwd $hdm
        if ([IO.Directory]::Exists((Join-Path $PACK 'hd-models\sky'))) { $env:UA_SKY_DIR = & $fwd (Join-Path $PACK 'hd-models\sky') }
        Log "reforge pack: $PACK"
    } else {
        Log "reforge pack: none (1998 models)"
    }
    # pack folders the engine reads from its working directory: the pack's copy wins over the game folder's
    foreach ($name in @('hd-textures', 'hd-fmv')) {
        $dst = Join-Path $RUN $name
        if (Test-Reparse $dst) { Remove-Link $dst }
        if ((Test-Path -LiteralPath $dst)) { continue }
        if ([IO.Directory]::Exists((Join-Path $PACK $name))) { New-Junction $dst (Join-Path $PACK $name); $made.Add($name) }
        elseif ([IO.Directory]::Exists((Join-Path $GAME $name))) { New-Junction $dst (Join-Path $GAME $name); $made.Add($name) }
    }
    if ([IO.Directory]::Exists((Join-Path $PACK 'ui'))) { $env:UA_UI_DIR = (& $fwd (Join-Path $PACK 'ui')) + '/' }
    if ([IO.File]::Exists((Join-Path $PACK 'ground\pack.txt'))) { $env:UA_R2_GROUND_DIR = & $fwd (Join-Path $PACK 'ground') }
    [IO.File]::WriteAllLines($LINKED, $made.ToArray())
} catch {
    Log ("launcher error: {0} at {1}" -f $_, $_.InvocationInfo.PositionMessage)
    $msg = "UA Reforged could not set up its game folder: $(No-Paths $_.Exception.Message)`r`n`r`nThe details are in its log file."
    Log ('notice: ' + ($msg -replace '\s+', ' '))
    if ((-not $env:UA_NOTICE_AUTO -and -not $env:UA_DIALOG_SNAP) -and (Ask $msg 'OK' @('Show log in Explorer', 'OK')) -eq 'Show log in Explorer') { Show-InExplorer $LOG }
    exit 1
}

# from here on only the shared use lock (held while the game runs)
Pack-LocksDone
# the new-version notice, when links.json came in too late for it before the launcher
try { Update-CheckLate } catch { Log "update check: $_" }
if ($script:UPDATE_HANDED) { Log 'update: handed over to the installer; this launcher stops'; exit 0 }

# Windows Firewall blocks the game file (an unanswered question at an earlier host): offer the fix
try { Firewall-Offer $ENGINE } catch { Log "firewall: $_" }

$engineArgs = @($args | Where-Object { $_ -ne '-UaQuest' })
if ($campaign -eq 'ghor') { $engineArgs = @('-env', 'Ghor_env') + $engineArgs }
elseif ($campaign -eq 'taer') { $engineArgs = @('-env', 'Taer_env') + $engineArgs }
if (-not $campaign) { $campaign = 'from arguments' }

# no network side features in this build
Remove-Item Env:UA_RADIO, Env:UA_RADIO_LLM -ErrorAction SilentlyContinue
# anonymous usage stats: the game keeps its answer, install number and queue next to launcher.log
$env:UA_SETTINGS_DIR = $SUPPORT

Log "campaign=$campaign"
# the game; RESTART NOW in it starts it again here (Start-EngineLoop in downloads.ps1: exit code 85, at most 6 starts)
$rc = Start-EngineLoop $ENGINE $engineArgs $RUN $SUPPORT
if ($rc -ne 0) {
    $msg = (Tsub $script:T_CRASH 'CODE' $rc) + ' ' + $script:T_HELP_LINE
    Log "notice: $msg"
    $ylog = Join-Path $RUN 'ENV\ypa_log.txt'
    if ($env:UA_NOTICE_AUTO -or $env:UA_DIALOG_SNAP) { if ($env:UA_NOTICE_AUTO -eq 'help') { Show-InExplorer $ylog } }
    else {
        $b = Ask $msg 'OK' @('Show log in Explorer', $script:T_BTN_HELP, 'OK')
        if ($b -eq 'Show log in Explorer') { Show-InExplorer $ylog } elseif ($b -eq $script:T_BTN_HELP) { Open-Help (Support-Url) }
    }
    exit 1
}
exit 0
