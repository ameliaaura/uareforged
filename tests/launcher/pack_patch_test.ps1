# Tests for the Reforge pack updates on Windows (packaging/windows/launcher/downloads.ps1: Test-LinksJson pack_patches,
# Pack-PatchCheck). The Windows twin of pack_patch_test.sh, on the same packs and signed patches, which that script
# makes (bash tests/launcher/pack_patch_test.sh --fixtures <dir>; the key is the test's own, never the release key).
# Every case is one launcher start in its own powershell.exe (as the app starts); a local server on 127.0.0.1 (the one
# from download_resume_test.ps1) serves the patches, drops connections, sends a damaged file or sends slowly.
# Windows PowerShell 5.1, curl.exe (Windows 10 1803+). No dialog is shown (Ask is a stub), no browser is opened.
#   powershell -NoProfile -ExecutionPolicy Bypass -File pack_patch_test.ps1 -Launcher <folder with downloads.ps1>
#       -Fixtures <dir> [-Old <downloads.ps1 of an earlier release>,...]
# Exit 0 = all passed.
param([string]$Launcher, [string]$Fixtures, [string[]]$Old = @())
Set-StrictMode -Version 2.0
$ErrorActionPreference = 'Stop'
$T = Join-Path ([IO.Path]::GetTempPath()) ('ua-pp-test-' + [guid]::NewGuid().ToString('N').Substring(0, 8))
[void][IO.Directory]::CreateDirectory($T)
$script:PASS = 0; $script:FAIL = 0
function Ok([string]$m) { $script:PASS++; Write-Output "ok   $m" }
function Bad([string]$m, [string]$logFile = '') {
    $script:FAIL++; Write-Output "FAIL $m"
    if ($logFile -and [IO.File]::Exists($logFile)) { Get-Content $logFile | Select-Object -Last 25 | ForEach-Object { Write-Output "     | $_" } }
}
function Sha([string]$f) { $s = [Security.Cryptography.SHA256]::Create(); try { return (([BitConverter]::ToString($s.ComputeHash([IO.File]::ReadAllBytes($f)))) -replace '-', '').ToLowerInvariant() } finally { $s.Dispose() } }
Add-Type -TypeDefinition @'
using System; using System.IO; using System.Runtime.InteropServices; using Microsoft.Win32.SafeHandles;
public static class UaPpFileId {
    // BY_HANDLE_FILE_INFORMATION: each FILETIME is two 32-bit parts (no 8-byte alignment)
    [StructLayout(LayoutKind.Sequential)] struct Info { public uint attr, c1, c2, a1, a2, w1, w2, vol, sizeHi, sizeLo, links, idxHi, idxLo; }
    [DllImport("kernel32.dll", SetLastError = true)] static extern bool GetFileInformationByHandle(SafeFileHandle h, out Info i);
    public static string Id(string p) {
        using (FileStream f = File.Open(p, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete)) {
            Info i; if (!GetFileInformationByHandle(f.SafeFileHandle, out i)) throw new IOException("GetFileInformationByHandle failed: " + Marshal.GetLastWin32Error());
            return i.vol + ":" + i.idxHi + ":" + i.idxLo;
        }
    }
}
'@
# the test server of download_resume_test.ps1 (taken from that file, so there is one copy of it)
$dr = [IO.File]::ReadAllText((Join-Path $PSScriptRoot 'download_resume_test.ps1'))
$m = [regex]::Match($dr, "(?s)Add-Type -TypeDefinition @'\r?\n(.*?)\r?\n'@")
Add-Type -TypeDefinition $m.Groups[1].Value
$S = "$T\srv"; Copy-Item -Recurse (Join-Path $Fixtures 'srv') $S
$port = Get-Random -Minimum 41000 -Maximum 52000
$srv = New-Object UaDlServer($port, $S); $srv.Start()
$U = "http://127.0.0.1:$port"
function Entry([string]$n, [string]$mode = 'ok') { return ([IO.File]::ReadAllText((Join-Path $Fixtures "entries\$n.json")).Trim() -replace 'http://127\.0\.0\.1:65000/ok/', "$U/$mode/") }
$E1 = Entry 'e1'; $E2 = Entry 'e2'

# the app folder: this launcher's downloads.ps1 + downloads.txt with the test's key as update_key_test (a test-hook build)
$HERE = "$T\app"; [void][IO.Directory]::CreateDirectory($HERE)
Copy-Item (Join-Path $Launcher 'downloads.ps1') $HERE
$dtxt = Join-Path $Launcher 'downloads.txt'   # (in a source checkout it lives in packaging/macos)
if (-not [IO.File]::Exists($dtxt)) { $dtxt = Join-Path $PSScriptRoot '..\..\packaging\macos\downloads.txt' }
[IO.File]::WriteAllText("$HERE\downloads.txt", [IO.File]::ReadAllText($dtxt) + "`n" + [IO.File]::ReadAllText((Join-Path $Fixtures 'update_key_test.txt')))

# a pack folder as an installed pack is: the files + LINKS.tsv paths as hard links of their target
function Pack([string]$from, [string]$dst) {
    if (Test-Path $dst) { cmd /c "rmdir /s /q `"$dst`"" | Out-Null }
    Copy-Item -Recurse (Join-Path $Fixtures $from) $dst
    foreach ($l in [IO.File]::ReadAllLines("$dst\LINKS.tsv")) {
        if ($l.StartsWith('#') -or -not $l) { continue }
        $c = $l.Split("`t"); $lp = Join-Path $dst $c[0].Replace('/', '\'); $tp = Join-Path $dst $c[1].Replace('/', '\')
        [IO.File]::Delete($lp); cmd /c "mklink /h `"$lp`" `"$tp`"" | Out-Null
    }
}
# Same <pack dir> <fixture>: every MANIFEST file right, shared files hard links of their target, no extra or left-over files
function Same([string]$d, [string]$fx) {
    $p = Join-Path $Fixtures $fx; $bad = @(); $want = @{}
    foreach ($l in @([IO.File]::ReadAllLines("$p\MANIFEST.tsv") | Select-Object -Skip 1)) {
        $c = $l.Split("`t"); $want[$c[0]] = 1; $f = Join-Path $d $c[0].Replace('/', '\')
        if (-not [IO.File]::Exists($f) -or (Sha $f) -ne $c[2]) { $bad += $c[0]; continue }
        if ($c[5].StartsWith('link:') -and $script:SHARED -and [UaPpFileId]::Id($f) -ne [UaPpFileId]::Id((Join-Path $d $c[5].Substring(5).Replace('/', '\')))) { $bad += "$($c[0]) (not shared)" }
    }
    foreach ($f in [IO.Directory]::GetFiles($d, '*', 'AllDirectories')) {
        $r = $f.Substring($d.Length + 1).Replace('\', '/')
        if ($r.Contains('/') -and -not $want.ContainsKey($r)) { $bad += "$r (extra)" }
        if ($r.StartsWith('.') -and $r -ne '.links-done') { $bad += "$r (left over)" }
    }
    foreach ($n in @('MANIFEST.tsv', 'LINKS.tsv', 'README.md', 'PACK-VERSION')) { if ((Sha (Join-Path $d $n)) -ne (Sha (Join-Path $p $n))) { $bad += $n } }
    if ($bad.Count -gt 0) { Write-Host ("     | differs: " + ($bad -join ', ')) }
    return ($bad.Count -eq 0)
}
$script:SHARED = $true   # Same also checks that shared files are hard links (off for the copy cases)
function P([string]$c) { return "$T\sup-$c\reforge-pack" }
function Links([string]$c, [string[]]$entries) { [IO.File]::WriteAllText("$T\links-$c.json", '{"message": "", "pack_patches": [' + ($entries -join ',') + ']}') }
function LogHas([string]$c, [string]$re) { return ([IO.File]::Exists("$T\$c.log") -and [IO.File]::ReadAllText("$T\$c.log") -match $re) }
function Count([string]$re) { return @($srv.Log.ToArray() | Where-Object { $_ -match $re }).Count }
# Run <case> <fixture or ''> [env]: one launcher start (Pack-PatchCheck) in its own powershell.exe; the support folder is
# kept between runs of one case (a restart). $wait = $false: returns the process (for the kill test).
function Run([string]$c, [string]$from = '', [hashtable]$envs = @{}, [bool]$wait = $true) {
    $sup = "$T\sup-$c"; [void][IO.Directory]::CreateDirectory($sup)
    if ($from) { Pack $from "$sup\reforge-pack" }
    $kid = "$T\kid-$c.ps1"
    [IO.File]::WriteAllText($kid, @"
`$ErrorActionPreference = 'Continue'
Add-Type -AssemblyName System.Windows.Forms, System.Drawing
`$script:HERE = '$HERE'; `$script:SUPPORT = '$sup'; `$script:LOG = '$T\$c.log'; `$script:INST = '$T'; `$script:ICON = `$null
`$script:PACK = '$sup\reforge-pack'; `$PACK = `$script:PACK; `$SUPPORT = `$script:SUPPORT
. '$HERE\downloads.ps1'
function Ask([string]`$text, [string]`$default, [string[]]`$buttons) { Log ("ASK [{0}]" -f (`$text -replace "``r?``n", ' ')); return '' }
function Start-Process { Log "BROWSER `$args" }
function Stats-Error { }
try { Pack-LocksOpen; Pack-PatchCheck; Pack-LocksDone } catch { Log "ERROR `$_ `$(`$_.InvocationInfo.PositionMessage)" }
`$left = (@('reforge-pack.next', 'reforge-pack.prev', 'reforge-pack.tmp', 'reforge-pack.switch') | Where-Object { Test-Path (Join-Path `$SUPPORT `$_) }) -join ' '
Log ("RESULT pack=" + (Pack-Version) + " unsafe=" + [int]`$script:PP_UNSAFE + " left=" + `$left)
"@)
    $old = @{}
    $all = @{ UA_PACK_NOUI = '1'; UA_DL_WAITS = '0 0 0 0'; UA_DL_STALL_SECS = '3'; UA_LINKS_ALLOW_LOCAL = '1'; UA_LINKS_FILE = "$T\links-$c.json"; UA_PACKPATCH_AUTO = 'update' }
    foreach ($k in $envs.Keys) { $all[$k] = $envs[$k] }
    foreach ($k in $all.Keys) { $old[$k] = [Environment]::GetEnvironmentVariable($k); [Environment]::SetEnvironmentVariable($k, $all[$k]) }
    try {
        $pr = Microsoft.PowerShell.Management\Start-Process powershell.exe -ArgumentList @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', $kid) -WindowStyle Hidden -PassThru
        if (-not $wait) { return $pr }
        $pr.WaitForExit(); return $pr.ExitCode
    } finally { foreach ($k in $old.Keys) { [Environment]::SetEnvironmentVariable($k, $old[$k]) } }
}

try {
$Z1 = 'UA-Reforged-pack-patch-0.8.0-to-0.8.1.zip'
function Clean([string]$c) { $l = @(Get-Content "$T\$c.log" | Where-Object { $_ -match 'RESULT' } | Select-Object -Last 1); return ($l.Count -eq 1 -and $l[0] -match 'left=\s*$') }
function Last([string]$c) { return (@(Get-Content "$T\$c.log" | Where-Object { $_ -match 'RESULT' }) | Select-Object -Last 1) }
# 1. installed 0.8.0 -> 0.8.1: built beside the live pack, every file checked, switched
Links 'match' @($E1); [void](Run 'match' 'p080')
if ((Same (P 'match') 'p081') -and ((Last 'match') -match 'pack=0\.8\.1 unsafe=0') -and (Clean 'match') -and (LogHas 'match' 'installed \(0\.8\.1 \(2026-11-01\)\)')) {
    Ok '0.8.0 -> 0.8.1: new pack built beside the live one, every file checked, switched; shared files are hard links; no work folders left' } else { Bad '0.8.0 -> 0.8.1' "$T\match.log" }
$n0 = Count "ok $Z1"; [void](Run 'match')
if ((LogHas 'match' 'pack 0\.8\.1 is up to date') -and (Count "ok $Z1") -eq $n0) { Ok 'next start: pack 0.8.1 is up to date, no request' } else { Bad 'next start' "$T\match.log" }
# 2. matched by the installed MANIFEST.tsv
Links 'nomatch' @($E1); Pack 'p090' (P 'nomatch'); [IO.File]::WriteAllText("$(P 'nomatch')\PACK-VERSION", "0.8.0 (2026-11-00)`n"); [void](Run 'nomatch')
Links 'label' @($E1); Pack 'p080' (P 'label'); [IO.File]::WriteAllText("$(P 'label')\PACK-VERSION", "0.7.9 (2026-10-01)`n"); [void](Run 'label')
if ((LogHas 'nomatch' 'is up to date') -and -not (LogHas 'nomatch' 'test answer') -and (Same (P 'label') 'p081')) { Ok 'another pack labelled 0.8.0: nothing offered; a 0.8.0 pack labelled 0.7.9: recognised and updated' } else { Bad 'no match / wrong label' "$T\label.log" }
Links 'idem' @($E1); Pack 'p081' (P 'idem'); [IO.File]::WriteAllText("$(P 'idem')\PACK-VERSION", "0.8.0 (2026-11-00)`n"); $n0 = Count "ok $Z1"; [void](Run 'idem')
if ((LogHas 'idem' 'label corrected') -and (LogHas 'idem' 'RESULT pack=0\.8\.1') -and (Count "ok $Z1") -eq $n0) { Ok 'pack already 0.8.1 inside but labelled 0.8.0: recognised, label corrected, no download' } else { Bad 'relabel' "$T\idem.log" }
Links 'newer' @($E1); Pack 'p082' (P 'newer'); [IO.File]::WriteAllText("$(P 'newer')\PACK-VERSION", "0.8.0 (2026-11-00)`n"); $n0 = Count "ok $Z1"; [void](Run 'newer')
if ((LogHas 'newer' 'is up to date') -and (Count "ok $Z1") -eq $n0) { Ok 'a newer pack labelled 0.8.0: the old patch is not offered' } else { Bad 'newer pack' "$T\newer.log" }
# 3. chain
Links 'chain' @($E2, $E1); [void](Run 'chain' 'p080')
if ((Same (P 'chain') 'p082') -and ([regex]::Matches([IO.File]::ReadAllText("$T\chain.log"), 'test answer').Count -eq 1) -and (Clean 'chain')) { Ok 'chain 0.8.0 -> 0.8.1 -> 0.8.2 in one start, one question' } else { Bad 'chain' "$T\chain.log" }
# 4. refused before anything is built
Links 'badsha' @(($E1 -replace '"sha256": "[0-9a-f]{4}', '"sha256": "0000')); $n0 = $srv.Log.Count; [void](Run 'badsha' 'p080')
if ((Same (P 'badsha') 'p080') -and (LogHas 'badsha' 'refused - the pack update does not match its signed manifest') -and $srv.Log.Count -eq $n0) { Ok 'sha256 in links.json not the signed one: refused, no download' } else { Bad 'bad sha' "$T\badsha.log" }
Links 'badsig' @((Entry 'e1-other')); [void](Run 'badsig' 'p080')
if ((Same (P 'badsig') 'p080') -and (LogHas 'badsig' "refused - the pack update's signature is not valid")) { Ok 'signed with an unknown key: refused' } else { Bad 'bad signature' "$T\badsig.log" }
Links 'tamper' @((Entry 'e1' 'bad')); [void](Run 'tamper' 'p080')
if ((Same (P 'tamper') 'p080') -and (LogHas 'tamper' 'not installed - a downloaded file is damaged') -and (Clean 'tamper')) { Ok 'damaged download: refused after one more try' } else { Bad 'tamper' "$T\tamper.log" }
# 5. drops; killed launcher carries on
Links 'drop' @((Entry 'e9' 'drop')); [void](Run 'drop' 'p080')
$n = Count '^drop UA-Reforged-pack-patch-0\.8\.0-to-0\.9\.0\.zip range=[1-9]'
if ((Same (P 'drop') 'p090') -and $n -ge 3) { Ok "drops every 30 %: carried on $n times, installed 0.9.0" } else { Bad "drop ($n)" "$T\drop.log" }
Links 'cut' @((Entry 'e9' 'slow')); $pr = Run 'cut' 'p080' @{} $false
$part = "$T\sup-cut\partial-downloads\UA-Reforged-pack-patch-0.8.0-to-0.9.0.zip.part"
for ($i = 0; $i -lt 200 -and -not ([IO.File]::Exists($part) -and (New-Object IO.FileInfo($part)).Length -gt 300000); $i++) { Start-Sleep -Milliseconds 100 }
Microsoft.PowerShell.Management\Stop-Process -Id $pr.Id -Force
Get-CimInstance Win32_Process -Filter "Name = 'curl.exe'" | Where-Object { $_.CommandLine -like "*$U/slow/*" } | ForEach-Object { Microsoft.PowerShell.Management\Stop-Process -Id $_.ProcessId -Force }
Start-Sleep -Milliseconds 500
$have = if ([IO.File]::Exists($part)) { (New-Object IO.FileInfo($part)).Length } else { 0 }
$untouched = Same (P 'cut') 'p080'
Links 'cut' @((Entry 'e9' 'ok')); [void](Run 'cut')
$st = @($srv.Log.ToArray() | Where-Object { $_ -match '^ok UA-Reforged-pack-patch-0\.8\.0-to-0\.9\.0\.zip range=([1-9]\d*) ' } | ForEach-Object { [long]$Matches[1] })
if ($untouched -and $have -gt 0 -and $st -contains $have -and (Same (P 'cut') 'p090')) { Ok "killed at $have bytes: pack untouched, next start carried on from that byte and installed" } else { Bad "cut + resume ($have; $($st -join ' '))" "$T\cut.log" }
# 6. killed at every point of build, check and switch
$cbad = ''; $n = 0
foreach ($pt in @('download', 'copy', 'clone', 'apply', 'verify', 'marker', 'prev', 'switch', 'switched', 'cleanup')) {
    Remove-Item -Recurse -Force "$T\sup-crash", "$T\crash.log" -ErrorAction SilentlyContinue
    Links 'crash' @($E1); $rc = Run 'crash' 'p080' @{ UA_PACKPATCH_CRASH = $pt }
    if (-not (LogHas 'crash' "test crash at $pt") -or $rc -ne 9) { $cbad += " ${pt}:nocrash"; continue }
    $n++
    [void](Run 'crash' '' @{ UA_PACKPATCH_AUTO = 'later' })
    $want = if ($pt -in @('prev', 'switch', 'switched', 'cleanup')) { 'p081' } else { 'p080' }
    if (-not ((Same (P 'crash') $want) -and ((Last 'crash') -match 'unsafe=0 left=\s*$'))) { $cbad += " $pt" }
}
if (-not $cbad -and $n -eq 10) { Ok 'killed at each of 10 points (download ... cleanup): next start has exactly 0.8.0 (before the switch) or 0.8.1 (from the first rename on), no leftovers' } else { Bad "crash points:$cbad (n=$n)" "$T\crash.log" }
Links 'crash2' @($E1); [void](Run 'crash2' 'p080' @{ UA_PACKPATCH_CRASH = 'prev' }); Remove-Item -Force -ErrorAction SilentlyContinue "$T\sup-crash2\reforge-pack.switch"; [void](Run 'crash2' '' @{ UA_PACKPATCH_AUTO = 'later' })
if ((Same (P 'crash2') 'p080') -and (LogHas 'crash2' 'previous pack was put back') -and (Clean 'crash2')) { Ok 'killed between the renames with no checked mark: the previous pack goes back' } else { Bad 'put back' "$T\crash2.log" }
# 7. locks (open files held by this test process, as another launcher would)
function Hold([string]$f, [string]$m) { if ($m -eq 'sh') { return New-Object IO.FileStream($f, 'OpenOrCreate', 'Read', 'Read') } return New-Object IO.FileStream($f, 'OpenOrCreate', 'ReadWrite', 'None') }
Links 'lk1' @($E1); Pack 'p080' (P 'lk1'); $h = Hold "$T\sup-lk1\reforge-pack.use.lock" 'sh'
try { [void](Run 'lk1') } finally { $h.Dispose() }
if ((Same (P 'lk1') 'p080') -and (LogHas 'lk1' 'another copy of UA Reforged is running; not now') -and (Clean 'lk1')) { Ok 'another copy is playing: new pack built and checked, not switched, deleted; live pack untouched' } else { Bad 'playing copy' "$T\lk1.log" }
Links 'lk2' @($E1); Pack 'p080' (P 'lk2'); $h = Hold "$T\sup-lk2\reforge-pack.update.lock" 'ex'; $n0 = Count "ok $Z1"
try { [void](Run 'lk2') } finally { $h.Dispose() }
if ((Same (P 'lk2') 'p080') -and (LogHas 'lk2' 'holds the pack; no update this start') -and (Count "ok $Z1") -eq $n0 -and ((Last 'lk2') -match 'unsafe=0')) { Ok 'another copy holds the update lock: no update, no request, pack used' } else { Bad 'update lock busy' "$T\lk2.log" }
Links 'lk3' @($E1); Pack 'p080' (P 'lk3'); $h = Hold "$T\sup-lk3\reforge-pack.use.lock" 'ex'
try { [void](Run 'lk3') } finally { $h.Dispose() }
if ((LogHas 'lk3' 'switching the pack; not used this start') -and ((Last 'lk3') -match 'unsafe=1') -and (Same (P 'lk3') 'p080')) { Ok 'another copy is switching the pack: this start does not use it, changes nothing' } else { Bad 'switch in progress' "$T\lk3.log" }
Links 'lk4' @($E1); [void](Run 'lk4' 'p080' @{ UA_PACKPATCH_CRASH = 'prev' }); $h = Hold "$T\sup-lk4\reforge-pack.use.lock" 'sh'
try { [void](Run 'lk4' '' @{ UA_PACKPATCH_AUTO = 'later' }) } finally { $h.Dispose() }
$n1 = LogHas 'lk4' 'finished once no other copy'; [void](Run 'lk4' '' @{ UA_PACKPATCH_AUTO = 'later' })
if ($n1 -and (Same (P 'lk4') 'p081') -and (Clean 'lk4')) { Ok 'an unfinished switch is only repaired when no other copy runs; then finished' } else { Bad 'repair waits for players' "$T\lk4.log" }
# 8. the installed pack checked file by file
Links 'mod' @($E1); Pack 'p080' (P 'mod'); [IO.File]::WriteAllText("$(P 'mod')\hd-models\keep.png", 'modded'); [void](Run 'mod')
if ((LogHas 'mod' "not installed - the installed pack's files are not the ones this update starts from") -and ([IO.File]::ReadAllText("$(P 'mod')\hd-models\keep.png") -eq 'modded') -and (Clean 'mod')) { Ok 'an unchanged file differs: nothing switched, new folder deleted, live pack untouched' } else { Bad 'modded unchanged file' "$T\mod.log" }
Remove-Item "$T\mod.log"; [void](Run 'mod')
if ((LogHas 'mod' 'did not check out on this computer before; not offered again') -and -not (LogHas 'mod' 'test answer')) { Ok '...and that version is not offered again' } else { Bad 'not offered again' "$T\mod.log" }
Links 'modc' @($E1); Pack 'p080' (P 'modc'); [IO.File]::WriteAllText("$(P 'modc')\hd-models\sub\deep.obj", 'modded'); [void](Run 'modc')
if (Same (P 'modc') 'p081') { Ok 'a changed file the patch replaces anyway: the result is exactly 0.8.1' } else { Bad 'modded changed file' "$T\modc.log" }
# 9. topology, case-only rename
foreach ($mode in @('hard', 'copy')) {
    $c = "topo-$mode"; Links $c @((Entry 'e3')); Pack 'p080' (P $c); $Q = P $c
    if ($mode -eq 'copy') { foreach ($l in [IO.File]::ReadAllLines("$Q\LINKS.tsv")) { if ($l.StartsWith('#')) { continue }; $x = $l.Split("`t"); $lp = Join-Path $Q $x[0].Replace('/', '\'); [IO.File]::Delete($lp); [IO.File]::Copy((Join-Path $Q $x[1].Replace('/', '\')), $lp) } }
    [void](Run $c)
    if ((Same $Q 'p083') -and (Clean $c)) { Ok "canonical file moved, alias retargeted (installed with $mode links): result exactly 0.8.3" } else { Bad "topology ($mode)" "$T\$c.log" }
}
Links 'case' @((Entry 'e4')); [void](Run 'case' 'p080')
if ((Same (P 'case') 'p08c') -and @([IO.Directory]::GetFiles("$(P 'case')\hd-models") | ForEach-Object { [IO.Path]::GetFileName($_) }) -ccontains 'Keep.png') { Ok 'case-only rename (keep.png -> Keep.png): result exactly 0.8.4' } else { Bad 'case-only rename' "$T\case.log" }
# 10. containment
$ev = ''
foreach ($v in 5, 6, 7, 8) { $c = "evil$v"; Links $c @((Entry "evil$v")); [void](Run $c 'p080'); if (-not ((Same (P $c) 'p080') -and -not (Test-Path "$T\sup-$c\escape.txt") -and (LogHas $c 'not installed - the pack update') -and (Clean $c))) { $ev += " $v" } }
if (-not $ev) { Ok 'signed patches with a ../ step, a link member, a member outside files/, a device name: refused before anything is built' } else { Bad "containment:$ev" "$T\evil8.log" }
Links 'junc' @($E1); Pack 'p080' (P 'junc'); [void][IO.Directory]::CreateDirectory("$T\outside"); Move-Item "$(P 'junc')\hd-models\sub" "$T\outside\sub"
cmd /c "mklink /j `"$(P 'junc')\hd-models\sub`" `"$T\outside\sub`"" | Out-Null; [void](Run 'junc')
if ((LogHas 'junc' 'a pack folder is a junction or link; no updates') -and ([IO.File]::ReadAllText("$T\outside\sub\deep.obj").Trim() -eq 'deep v1')) { Ok 'a pack folder that is a junction: no update, nothing touched' } else { Bad 'junction' "$T\junc.log" }
cmd /c "rmdir `"$(P 'junc')\hd-models\sub`"" | Out-Null
Links 'proot' @($E1); Pack 'p080' "$T\elsewhere-pack"; [void][IO.Directory]::CreateDirectory("$T\sup-proot"); cmd /c "mklink /j `"$(P 'proot')`" `"$T\elsewhere-pack`"" | Out-Null; [void](Run 'proot')
if ((LogHas 'proot' 'a pack folder is a junction or link') -and (Same "$T\elsewhere-pack" 'p080')) { Ok 'the pack folder itself is a junction: no update' } else { Bad 'pack root junction' "$T\proot.log" }
cmd /c "rmdir `"$(P 'proot')`"" | Out-Null
# 11. limits, redirect, read-only
Links 'huge' @((Entry 'e1' 'huge')); [void](Run 'huge' 'p080')
if ((Same (P 'huge') 'p080') -and (LogHas 'huge' 'not installed - the file on the server is far too big')) { Ok 'server sends 20 MB more without a length: the download stopped at the signed size, refused' } else { Bad 'oversized stream' "$T\huge.log" }
Links 'redir' @((Entry 'e1' 'redir')); [void](Run 'redir' 'p080')
if ((Same (P 'redir') 'p080') -and (LogHas 'redir' 'the server answered HTTP 302 instead of the file') -and (@($srv.Log.ToArray())[-1] -like 'redir *')) { Ok 'redirect (to http): not followed, refused' } else { Bad 'redirect' "$T\redir.log" }
$me = [Security.Principal.WindowsIdentity]::GetCurrent().Name
Links 'ro' @($E1); Pack 'p080' (P 'ro'); [void](Run 'ro' '' @{ UA_PACKPATCH_AUTO = 'later' }); Remove-Item "$T\ro.log"; $n0 = $srv.Log.Count
icacls "$T\sup-ro" /deny "${me}:(AD,WD)" | Out-Null
[void](Run 'ro')
icacls "$T\sup-ro" /remove:d $me | Out-Null
if ((Same (P 'ro') 'p080') -and $srv.Log.Count -eq $n0 -and -not (LogHas 'ro' 'test answer')) { Ok "the pack's folder is read-only: nothing downloaded, no question" } else { Bad 'read-only' "$T\ro.log" }
# 12. answers
Links 'ans' @($E1); [void](Run 'ans' 'p080' @{ UA_PACKPATCH_AUTO = 'later' }); [void](Run 'ans' '' @{ UA_PACKPATCH_AUTO = 'skip' }); [void](Run 'ans' '' @{ UA_PACKPATCH_AUTO = 'update' })
if ((Same (P 'ans') 'p080') -and (LogHas 'ans' 'pack patch: later') -and (LogHas 'ans' 'not asking again for 0\.8\.1') -and (LogHas 'ans' 'is out; not asking \(skipped\)')) {
    Links 'ans' @($E2, $E1); [void](Run 'ans'); if (Same (P 'ans') 'p082') { Ok "Later asks again; Don't ask again stays quiet for 0.8.1; 0.8.2 asks again" } else { Bad 'answers: newer' "$T\ans.log" }
} else { Bad 'answers' "$T\ans.log" }
# 15. Test-LinksJson shapes (in this process)
$script:HERE = $HERE; $script:SUPPORT = "$T\sup-v"; $script:LOG = "$T\v.log"; $script:INST = $T; $script:ICON = $null
[void][IO.Directory]::CreateDirectory($script:SUPPORT); $SUPPORT = $script:SUPPORT; $PACK = "$SUPPORT\reforge-pack"
Add-Type -AssemblyName System.Windows.Forms, System.Drawing
. "$HERE\downloads.ps1"
$allow = @(Conf 'allow_host')
$bad = @('"x"', '[]', '[1]', '[{"from":"0.8"}]', "[$($E1 -replace '"to": "0.8.1"', '"to": "a"')]", "[$($E1 -replace 'http://127.0.0.1:\d+/ok/', 'https://evil.example/')]",
         "[$($E1 -replace '/ok/UA-Reforged-pack-patch-0.8.0-to-0.8.1.zip', '/ok/other.zip')]", "[$($E1 -replace '"bytes": \d+', '"bytes": -1')]",
         "[$($E1 -replace '"sig": "', '"sig": "!')]", "[$($E1 -replace 'http://127.0.0.1:\d+/', 'http://127.0.0.1/')]", "[$($E1 -replace '"bytes": \d+', '"bytes": 1e309')]", "[$($E1 -replace '"bytes": \d+', ('"bytes": 1' + ('0' * 300)))]")
$mal = 0
foreach ($x in $bad) {
    [IO.File]::WriteAllText("$T\mal.json", '{"help_url": "https://uareforged.pages.dev/x", "pack_patches": ' + $x + '}')
    $o = @(Test-LinksJson "$T\mal.json" $allow $true)
    if (@($o | Where-Object { $_ -like 'pack_patches_ignored*' }).Count -eq 1 -and @($o | Where-Object { $_ -like 'help_url*' }).Count -eq 1 -and @($o | Where-Object { $_ -like "pack_patch`t*" }).Count -eq 0) { $mal++ } else { Write-Output "     | $x -> $($o -join ' / ')" }
}
if ($mal -eq $bad.Count) { Ok "$mal malformed pack_patches: only the field dropped, the rest accepted" } else { Bad "malformed ($mal of $($bad.Count))" }
$rel = $E1 -replace 'http://127.0.0.1:\d+/ok/', 'https://pub-9574664f67b04217aa2ca93f509638ad.r2.dev/pack/'
[IO.File]::WriteAllText("$T\rel.json", '{"pack_patches": [' + $rel + ']}')
$o = @(Test-LinksJson "$T\rel.json" $allow $false)
if (@($o | Where-Object { $_ -like "pack_patch`t0.8.0`t0.8.1`tUA-Reforged-pack-patch-0.8.0-to-0.8.1.zip`thttps://pub-9574664f67b04217aa2ca93f509638ad.r2.dev/pack/*" }).Count -eq 1) { Ok 'release host url accepted (no local http)' } else { Bad "release url: $($o -join ' / ')" }
$o = @(Test-LinksJson "$T\links-match.json" $allow $false)
if (@($o | Where-Object { $_ -like 'pack_patches_ignored*' }).Count -eq 1) { Ok '127.0.0.1 only with the test switch' } else { Bad "local url without switch: $($o -join ' / ')" }

# 16. released validators: the same lines with and without pack_patches
$base = '{"pack_url": "https://pub-9574664f67b04217aa2ca93f509638ad.r2.dev/pack/", "help_url": "https://uareforged.pages.dev/downloads/#nogame-h", "quest_parts": [1], "latest": {"windows": {"version": "0.8.6", "url": "https://uareforged.pages.dev/downloads/"}}'
[IO.File]::WriteAllText("$T\v-plain.json", $base + '}')
[IO.File]::WriteAllText("$T\v-good.json", $base + ', "pack_patches": [' + $rel + ']}')
[IO.File]::WriteAllText("$T\v-junk.json", $base + ', "pack_patches": "junk"}')
[IO.File]::WriteAllText("$T\v-odd.json", $base + ', "pack_patches": [{"from": 1, "future": {"a": [1, 2]}}, null]}')
$Old = @($Old | ForEach-Object { $_ -split ',' } | ForEach-Object { $_.Trim().TrimEnd(';') } | Where-Object { $_ })
foreach ($o in $Old) {
    try { $src = [IO.File]::ReadAllText($o) } catch { Bad "old validator ${o}: not readable"; continue }
    $mm = [regex]::Match($src, '(?s)function Test-LinksJson.*?\r?\n}\r?\n')
    if (-not $mm.Success) { Bad "old validator ${o}: Test-LinksJson not found"; continue }
    Invoke-Expression ($mm.Value -replace 'function Test-LinksJson', 'function Test-LinksJsonOld')
    $a = (Test-LinksJsonOld "$T\v-plain.json" $allow $false) -join "`n"; $same = 0
    foreach ($f in @('good', 'junk', 'odd')) { try { if (((Test-LinksJsonOld "$T\v-$f.json" $allow $false) -join "`n") -eq $a -and $a) { $same++ } } catch { Write-Output "     | $o rejects v-$f.json: $_" } }
    if ($same -eq 3) { Ok "released $([IO.Path]::GetFileName($o)): accepts links.json with pack_patches (good, junk, odd), identical lines" } else { Bad "released $o output changed ($same of 3)" }
}
# 17. how long checking a whole pack takes here: files of the real pack's stored sizes (UA_TIME_SIZES: one size per
# line), hashed with the launcher's own Get-Sha256
if ($env:UA_TIME_SIZES -and [IO.File]::Exists($env:UA_TIME_SIZES)) {
    $td = "$T\timing"; [void][IO.Directory]::CreateDirectory($td); $rnd = New-Object Random 3; $blk = New-Object byte[] (4MB); $rnd.NextBytes($blk); $nf = 0; $nb = [long]0
    foreach ($sz in [IO.File]::ReadAllLines($env:UA_TIME_SIZES)) {
        if (-not $sz) { continue }; $left = [long]$sz; $fs = [IO.File]::Create("$td\f$nf.bin")
        while ($left -gt 0) { $k = [int][Math]::Min($left, $blk.Length); $fs.Write($blk, 0, $k); $left -= $k }; $fs.Dispose(); $nf++; $nb += [long]$sz
    }
    $sw = [Diagnostics.Stopwatch]::StartNew()
    foreach ($fp in [IO.Directory]::GetFiles($td)) { [void](Get-Sha256 $fp) }
    Write-Output ("time: checking {0} files, {1:N0} MB (the real pack's stored files) took {2:N1} s" -f $nf, ($nb / 1MB), $sw.Elapsed.TotalSeconds)
    Remove-Item -Recurse -Force $td
}
} finally {
    $srv.Stop()
    Start-Sleep -Milliseconds 300
    cmd /c "rmdir /s /q `"$T`"" | Out-Null
}
Write-Output "pack patch tests (windows): $($script:PASS) passed, $($script:FAIL) failed"
exit [int]($script:FAIL -ne 0)
