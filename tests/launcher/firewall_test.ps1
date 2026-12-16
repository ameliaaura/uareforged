# Windows Firewall offer (packaging/windows/launcher/firewall.ps1), with the firewall itself stood in: the launcher's
# variables survive the dot-source, game file paths compare as Windows does, and Firewall-Offer asks only for a Block
# rule, remembers "Don't ask again", and fixes only through the one permission prompt (Fw-Elevate). The real rules are
# only read (check), never changed.
#   powershell -NoProfile -ExecutionPolicy Bypass -File tests/launcher/firewall_test.ps1 -Launcher packaging/windows/launcher
param([string]$Launcher = 'packaging/windows/launcher')
$ErrorActionPreference = 'Stop'
$script:fails = 0; $script:checks = 0
function Check([bool]$ok, [string]$what) { $script:checks++; if (-not $ok) { $script:fails++; Write-Output "FAIL: $what" } }

$script:ENGINE = 'C:\Games\UA Reforged\engine\UA-Reforged-engine.exe'
$Engine2 = 'kept'
$tmp = Join-Path ([IO.Path]::GetTempPath()) ("fwtest-" + [Guid]::NewGuid().ToString('N'))
[void][IO.Directory]::CreateDirectory($tmp)
$script:SUPPORT = $tmp
$script:LOGS = @()
function Log([string]$m) { $script:LOGS += $m }

. (Join-Path $Launcher 'firewall.ps1')
Check ($script:ENGINE -eq 'C:\Games\UA Reforged\engine\UA-Reforged-engine.exe') 'the dot-source leaves $ENGINE alone'
Check ($Engine2 -eq 'kept') 'the dot-source leaves other variables alone'
Check ((Get-Command Firewall-Offer -ErrorAction SilentlyContinue) -ne $null) 'Firewall-Offer is defined'

if ($env:OS -eq 'Windows_NT') {
    Check ((Fw-Path 'C:\GAMES\UA Reforged\engine\ua-reforged-engine.EXE') -eq (Fw-Path $script:ENGINE)) 'paths compare without case'
    Check ((Fw-Path '%SystemDrive%\x\y.exe') -eq (Fw-Path ($env:SystemDrive + '\x\y.exe'))) 'paths with variables compare expanded'
    # reading the real rules needs no rights
    $st = Fw-State (Join-Path $tmp 'no-such-game.exe')
    Check ($st -eq 'none no') "a game file with no rules reads as none ($st)"
}

# the offer, with the rules and the prompt stood in
$script:STATE = 'none no'; $script:ELEVATED = @(); $script:ASKED = 0
function Fw-State([string]$e) { return $script:STATE }
function Fw-Elevate([string]$m, [string]$e) { $script:ELEVATED += "$m|$e"; $script:STATE = 'allowed yes'; return 'done' }
function Ask-Ex { $script:ASKED++; return @{ Button = 'Not now' } }
function Ask { return 'OK' }
Remove-Item Env:UA_FIREWALL_OFF, Env:UA_FIREWALL_AUTO, Env:UA_NOTICE_AUTO, Env:UA_DIALOG_SNAP -ErrorAction SilentlyContinue

Firewall-Offer $script:ENGINE
Check ($script:ASKED -eq 0 -and $script:ELEVATED.Count -eq 0) 'no Block rule: no question, nothing changed'
$script:STATE = 'allowed yes'; Firewall-Offer $script:ENGINE
Check ($script:ASKED -eq 0 -and $script:ELEVATED.Count -eq 0) 'our rule on: no question'
$script:STATE = 'blocked no'; Firewall-Offer $script:ENGINE
Check ($script:ASKED -eq 1 -and $script:ELEVATED.Count -eq 0) 'a Block rule: one question; Not now changes nothing'
$env:UA_NOTICE_AUTO = 'later'; $script:ASKED = 0; Firewall-Offer $script:ENGINE
Check ($script:ASKED -eq 0 -and $script:ELEVATED.Count -eq 0) 'launcher test runs never get the question'
Remove-Item Env:UA_NOTICE_AUTO
$env:UA_FIREWALL_AUTO = 'fix'; Firewall-Offer $script:ENGINE
Check ($script:ELEVATED.Count -eq 1 -and $script:ELEVATED[0] -eq ('add|' + $script:ENGINE)) 'Fix it: one elevated add for exactly this game file'
$script:STATE = 'blocked no'; $env:UA_FIREWALL_AUTO = 'never'; Firewall-Offer $script:ENGINE
Check ((Get-Content (Join-Path $tmp 'firewall-ask.txt')) -eq 'never') "Don't ask again is remembered"
Remove-Item Env:UA_FIREWALL_AUTO; $script:ASKED = 0; Firewall-Offer $script:ENGINE
Check ($script:ASKED -eq 0 -and $script:ELEVATED.Count -eq 1) "after Don't ask again: no question"
Remove-Item (Join-Path $tmp 'firewall-ask.txt'); $env:UA_FIREWALL_OFF = '1'; Firewall-Offer $script:ENGINE
Check ($script:ASKED -eq 0) 'UA_FIREWALL_OFF skips it'
Remove-Item Env:UA_FIREWALL_OFF

# the texts: plain ASCII, the button names in them
$src = [IO.File]::ReadAllText((Join-Path $Launcher 'firewall.ps1'))
Check (-not ($src -match '[^\x09\x0A\x0D\x20-\x7E]')) 'firewall.ps1 is plain ASCII (Windows PowerShell 5.1)'
Check ($src.Contains("'UA Reforged co-op hosting (UDP in)'") -and $src.Contains('$r.Protocol = 17') -and $src.Contains('$r.Profiles = 2 -bor 4')) 'the rule: our name, UDP, Private and Public'

Remove-Item -Recurse -Force $tmp
Write-Output ("firewall_test: {0} checks, {1} failed" -f $script:checks, $script:fails)
if ($script:fails) { exit 1 } else { exit 0 }
