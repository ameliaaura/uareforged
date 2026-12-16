# UA Reforged - Windows Firewall and co-op hosting (Windows PowerShell 5.1; plain ASCII).
#
# When a game starts to host and nobody answers the Windows Firewall question (it can be hidden behind the full-screen
# game), Windows adds Block rules for the game file, and friends can never join until they are removed. On a Windows
# account without administrator rights Windows adds Block rules whatever the player chooses. Microsoft recommends that a
# program's installer adds its allow rule before the first start (learn.microsoft.com, "Windows Firewall rules").
#
# What this does, only after the player asked for it and Windows' own permission prompt (UAC) was accepted:
#   add:    one inbound rule "UA Reforged co-op hosting (UDP in)" (group "UA Reforged"): Allow, UDP only, for
#           UA-Reforged-engine.exe of this install only, Private and Public networks (not Domain). An old rule of that
#           name is replaced. Enabled inbound Block rules for exactly this game file (the ones Windows made from an
#           unanswered question) are switched off, not deleted; no other rule is touched.
#   remove: the rule of that name (the uninstaller). Block rules switched off stay as they are.
#   check:  (no rights needed) prints "<state> <ours>": state blocked (an enabled inbound Block rule for this game file),
#           allowed (our rule is on) or none; ours yes|no (our rule exists). "ours" prints only yes|no.
# The installer and the launcher run "check" as the player and "add" / "remove" through Fw-Elevate (one UAC prompt).
#
#   powershell -NoProfile -ExecutionPolicy Bypass -File firewall.ps1 check|ours|add|remove <UA-Reforged-engine.exe>
# No param block: the launcher dot-sources this file for its functions, and nothing here may touch its variables.
$script:FW_SELF = $MyInvocation.MyCommand.Path

$script:FW_RULE = 'UA Reforged co-op hosting (UDP in)'
$script:FW_GROUP = 'UA Reforged'
$script:FW_DESC = 'Lets friends join co-op games you host in UA Reforged. UDP only, for this game file only. Added by UA Reforged with your permission; removed when you uninstall it.'

function Fw-Path([string]$p) {
    if (-not $p) { return '' }
    try { return [IO.Path]::GetFullPath([Environment]::ExpandEnvironmentVariables($p)).TrimEnd('\').ToLowerInvariant() } catch { return $p.ToLowerInvariant() }
}

# the rules for exactly this program
function Fw-Rules([string]$engine) {
    $want = Fw-Path $engine
    $pol = New-Object -ComObject HNetCfg.FwPolicy2
    $out = @()
    foreach ($r in $pol.Rules) {
        $app = ''
        try { $app = [string]$r.ApplicationName } catch { }
        if ($app -and (Fw-Path $app) -eq $want) { $out += $r }
    }
    return ,$out
}

function Fw-State([string]$engine) {
    $state = 'none'; $ours = 'no'
    foreach ($r in (Fw-Rules $engine)) {
        if ($r.Direction -ne 1) { continue }                                     # 1 = inbound
        if ($r.Action -eq 0 -and $r.Enabled) { $state = 'blocked' }              # 0 = block
        if ($r.Name -eq $script:FW_RULE) { $ours = 'yes'; if ($r.Enabled -and $state -ne 'blocked') { $state = 'allowed' } }
    }
    return "$state $ours"
}

function Fw-Add([string]$engine) {
    if (-not [IO.File]::Exists($engine)) { throw "no game file at $engine" }
    $pol = New-Object -ComObject HNetCfg.FwPolicy2
    foreach ($r in (Fw-Rules $engine)) {
        if ($r.Direction -eq 1 -and $r.Action -eq 0 -and $r.Enabled) { $r.Enabled = $false; Write-Output "switched off: $($r.Name)" }
    }
    Fw-Remove
    $r = New-Object -ComObject HNetCfg.FWRule
    $r.Name = $script:FW_RULE
    $r.Description = $script:FW_DESC
    $r.Grouping = $script:FW_GROUP
    $r.ApplicationName = $engine
    $r.Protocol = 17                # UDP
    $r.Direction = 1                # inbound
    $r.Action = 1                   # allow
    $r.Profiles = 2 -bor 4          # Private, Public
    $r.Enabled = $true
    $pol.Rules.Add($r)
    Write-Output "added: $($script:FW_RULE)"
}

function Fw-Remove {
    $pol = New-Object -ComObject HNetCfg.FwPolicy2
    for ($i = 0; $i -lt 8; $i++) {
        $found = $false
        foreach ($r in $pol.Rules) { if ($r.Name -eq $script:FW_RULE) { $found = $true; break } }
        if (-not $found) { break }
        $pol.Rules.Remove($script:FW_RULE)
    }
}

# run "add" or "remove" with administrator rights: one Windows permission prompt. 'done', 'declined' or 'failed'.
function Fw-Elevate([string]$mode, [string]$engine) {
    $ps = Join-Path $env:SystemRoot 'System32\WindowsPowerShell\v1.0\powershell.exe'
    $a = '-NoLogo -NoProfile -NonInteractive -ExecutionPolicy Bypass -WindowStyle Hidden -File "{0}" {1} "{2}"' -f $script:FW_SELF, $mode, $engine
    try {
        $p = Start-Process -FilePath $ps -ArgumentList $a -Verb RunAs -WindowStyle Hidden -Wait -PassThru
        if ($p.ExitCode -eq 0) { return 'done' } else { return 'failed' }
    } catch {
        # the player said No to the permission prompt (or it could not be shown)
        return 'declined'
    }
}

if ($MyInvocation.InvocationName -ne '.' -and $args.Count -ge 1) {
    $fwMode = [string]$args[0]
    $fwEngine = if ($args.Count -ge 2) { [string]$args[1] } else { '' }
    try {
        switch ($fwMode) {
            'check' { Write-Output (Fw-State $fwEngine); exit 0 }
            'ours' { Write-Output ((Fw-State $fwEngine).Split(' ')[1]); exit 0 }
            'add' { Fw-Add $fwEngine; exit 0 }
            'remove' { Fw-Remove; exit 0 }
            default { Write-Output "unknown mode $fwMode"; exit 2 }
        }
    } catch {
        Write-Output "error: $_"
        exit 1
    }
}

# ---------------------------------------------------------------- the launcher (dot-sourced by UA-Reforged.ps1)
$script:W_FW_HEADING = 'Windows Firewall is blocking co-op hosting'
$script:W_FW_TEXT = 'Windows Firewall blocks UA Reforged, so friends cannot join co-op games you host. This often happens when the Windows question was hidden behind the game. Fix it now? Windows asks for permission once. Only UA Reforged''s own firewall entries change.'
$script:W_FW_DONE = 'Done. Friends can join co-op games you host.'
$script:W_FW_NOT = 'Windows did not change it. To do it yourself: Windows Security > Firewall & network protection > Allow an app through firewall > Change settings, then tick Private and Public for UA-Reforged-engine.'

# Firewall-Offer <game file>: before the game starts, when an enabled Block rule stops friends joining: one question
# (Fix it / Not now / Don't ask again). Tests: UA_FIREWALL_OFF=1 skips it; UA_FIREWALL_AUTO=fix|later|never answers it.
function Firewall-Offer([string]$engine) {
    if ($env:UA_FIREWALL_OFF) { return }
    $mark = Join-Path $script:SUPPORT 'firewall-ask.txt'
    if ([IO.File]::Exists($mark) -and ([IO.File]::ReadAllText($mark)).Trim() -eq 'never') { return }
    $st = 'none'
    try { $st = (Fw-State $engine).Split(' ')[0] } catch { Log "firewall: the rules could not be read: $_"; return }
    Log "firewall: $st"
    if ($st -ne 'blocked') { return }
    $fix = 'Fix it'; $later = 'Not now'; $never = 'Don''t ask again'
    switch ('' + $env:UA_FIREWALL_AUTO) {
        'fix' { $b = $fix } 'later' { $b = $later } 'never' { $b = $never }
        default {
            if ($env:UA_NOTICE_AUTO -or $env:UA_DIALOG_SNAP) { Log 'firewall: test run: not asked'; return }
            $b = (Ask-Ex $script:W_FW_HEADING $script:W_FW_TEXT $fix @($fix, $later, $never) '' $false '' @() 0).Button
        }
    }
    Log "firewall: asked: $b"
    if ($b -eq $never) { [IO.File]::WriteAllText($mark, "never`r`n"); return }
    if ($b -ne $fix) { return }
    $r = Fw-Elevate 'add' $engine
    $st = (Fw-State $engine).Split(' ')[0]
    Log "firewall: fix $r, now $st"
    if ($env:UA_FIREWALL_AUTO) { return }
    if ($st -eq 'allowed') { [void](Ask $script:W_FW_DONE 'OK' @('OK')) }
    elseif ($r -ne 'declined') { [void](Ask $script:W_FW_NOT 'OK' @('OK')) }
}
