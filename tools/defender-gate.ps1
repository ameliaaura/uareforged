# UA Reforged - Microsoft Defender release gate, run on a Windows 10/11 PC (usually started by tools/defender-gate.sh).
#
#   powershell -NoProfile -ExecutionPolicy Bypass -File defender-gate.ps1 -Work <run folder> [-NoUpdate]
#
# <run folder> is the folder tools/defender-gate-prepare.py made on the build machine (copied here unchanged):
# manifest.tsv, in\ (the Setup.exe and the zip), x\zip\ (the zip's files), x\setup\ (the installer's own files).
# Nothing is unpacked, installed or run on this PC, and nothing outside the run folder is written or deleted; the
# gate deletes nothing at all. The only Defender change is a signature update. Needs an elevated PowerShell
# (MpCmdRun's cloud check needs administrator rights).
# Steps:
#  1. Defender: versions, signature update, real-time + cloud protection + block at first sight on, cloud reachable.
#  2. Manifest: one 'mode release' row, the two inputs, member/payload rows; every path checked (relative, no '..',
#     no drive letters or device names, printable ASCII); every listed file must exist at that literal path with the
#     listed SHA-256, and no other file may be in the run folder.
#  3. Every listed file gets a Mark of the Web (Zone.Identifier ZoneId=3, as a browser download gets), so block at
#     first sight treats it as a file from the internet.
#  4. Every listed file is scanned on its own (MpCmdRun -Scan -ScanType 3 -File <path> -DisableRemediation); the
#     verdict must name that exact path. Installer files identical to a zip file share that file's verdict.
#  5. Defender's detection history must have no record under this run folder.
# The last output line is "GATE-RESULT: PASS|FAIL|ERROR run=<folder name> exit=<0|1|2>", also written to
# <run>\gate.result. Exit 0 = PASS, 1 = FAIL (Defender flagged something), 2 = ERROR (check not complete).
param([Parameter(Mandatory = $true)][string]$Work, [switch]$NoUpdate)
$ErrorActionPreference = 'Stop'
$script:det = 0; $script:err = 0
function Say($s) { [Console]::Out.WriteLine([string]$s); [Console]::Out.Flush() }
function Det($s) { $script:det++; Say "DETECTED: $s" }
function Err($s) { $script:err++; Say "ERROR: $s" }
trap { Err "script error at line $($_.InvocationInfo.ScriptLineNumber): $($_.Exception.Message)"; Finish }

$RUN = $null
function Read-DefenderHistory {
    if ($null -eq $RUN) { return }
    try {
        $n = 0
        foreach ($d in @(Get-MpThreatDetection -ErrorAction Stop)) {
            $res = ($d.Resources -join ';')
            if ($res.IndexOf($RUN, [StringComparison]::OrdinalIgnoreCase) -ge 0) {
                $n++; $name = (Get-MpThreat -ThreatID $d.ThreatID -ErrorAction SilentlyContinue).ThreatName
                Det "Defender record: $name $($d.InitialDetectionTime.ToString('yyyy-MM-dd HH:mm:ss')) $res"
            }
        }
        Say "defender records under this run folder: $n"
    } catch { Err "Defender history query failed: $($_.Exception.Message)" }
}
$script:finishing = $false
function Finish {
    if (-not $script:finishing) { $script:finishing = $true; Read-DefenderHistory }
    if ($script:det -gt 0) { $v = 'FAIL'; $code = 1 } elseif ($script:err -gt 0) { $v = 'ERROR'; $code = 2 } else { $v = 'PASS'; $code = 0 }
    Say "summary: $($script:det) detection(s), $($script:err) error(s); run folder left as it is: $RUN"
    $leaf = if ($RUN) { Split-Path -Leaf $RUN } else { '?' }
    $line = "GATE-RESULT: $v run=$leaf exit=$code"
    if ($RUN) {
        try {
            [IO.File]::WriteAllText((Join-Path $RUN 'gate.result.tmp'), $line)
            Move-Item -LiteralPath (Join-Path $RUN 'gate.result.tmp') -Destination (Join-Path $RUN 'gate.result') -Force -ErrorAction Stop
        } catch { Say "ERROR: could not write gate.result: $($_.Exception.Message)"; $code = 2; $line = "GATE-RESULT: ERROR run=$leaf exit=2" }
    }
    Say $line
    exit $code
}

# ---- path rules (the same as tools/defender-gate-prepare.py)
$RESERVED = @('CON', 'PRN', 'AUX', 'NUL', 'CONIN$', 'CONOUT$') + (1..9 | ForEach-Object { "COM$_"; "LPT$_" })
function PathOk([string]$p) {
    if ([string]::IsNullOrEmpty($p) -or $p.Length -gt 250) { return $false }
    foreach ($c in $p.ToCharArray()) { if ([int]$c -lt 0x20 -or [int]$c -gt 0x7E -or '\:*?"<>|'.IndexOf($c) -ge 0) { return $false } }
    if ($p.StartsWith('/')) { return $false }
    foreach ($part in $p.Split('/')) {
        if ($part -eq '' -or $part -eq '.' -or $part -eq '..' -or $part.EndsWith('.') -or $part.EndsWith(' ')) { return $false }
        if ($RESERVED -contains $part.Split('.')[0].ToUpperInvariant()) { return $false }
    }
    return $true
}
function Full([string]$rel) {   # literal full path of a manifest path, which must stay inside the run folder
    $f = [IO.Path]::GetFullPath([IO.Path]::Combine($RUN, $rel.Replace('/', '\')))
    if (-not $f.StartsWith($RUN + '\', [StringComparison]::OrdinalIgnoreCase)) { throw "path leaves the run folder: $rel" }
    return $f
}
function Sha([string]$f) { return (Get-FileHash -LiteralPath $f -Algorithm SHA256 -ErrorAction Stop).Hash.ToLowerInvariant() }

# ---- 0. run folder
if (-not (Test-Path -LiteralPath $Work -PathType Container)) { Err "no run folder: $Work"; Finish }
$RUN = [IO.Path]::GetFullPath($Work).TrimEnd('\')
if ((Get-Item -LiteralPath $RUN -Force).Attributes -band [IO.FileAttributes]::ReparsePoint) { Err 'the run folder is a link'; Finish }
if (Test-Path -LiteralPath (Join-Path $RUN 'gate.result')) { $RUN = $null; Err 'this run folder was already checked (gate.result exists): use a fresh one'; Finish }
Say "run folder: $RUN"
$admin = ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)
if (-not $admin) { Err 'run from an elevated PowerShell (administrator)'; Finish }
$plat = (Get-ItemProperty -LiteralPath 'HKLM:\SOFTWARE\Microsoft\Windows Defender' -ErrorAction SilentlyContinue).InstallLocation
$mp = if ($plat -and (Test-Path -LiteralPath (Join-Path $plat 'MpCmdRun.exe'))) { Join-Path $plat 'MpCmdRun.exe' } else { Join-Path $env:ProgramFiles 'Windows Defender\MpCmdRun.exe' }
if (-not (Test-Path -LiteralPath $mp)) { Err 'no MpCmdRun.exe'; Finish }
Say "MpCmdRun: $mp"
function Invoke-MpCmd([string[]]$a) {   # MpCmdRun started directly (no shell, no variable expansion); returns @(exit, output)
    $psi = New-Object Diagnostics.ProcessStartInfo
    $psi.FileName = $mp; $psi.UseShellExecute = $false; $psi.RedirectStandardOutput = $true; $psi.RedirectStandardError = $true; $psi.CreateNoWindow = $true
    $psi.Arguments = ($a | ForEach-Object { if ($_ -match '\s') { '"' + $_ + '"' } else { $_ } }) -join ' '
    $p = [Diagnostics.Process]::Start($psi)
    $o = $p.StandardOutput.ReadToEndAsync(); $e = $p.StandardError.ReadToEnd(); $p.WaitForExit()
    return @($p.ExitCode, ($o.Result + $e))
}

# ---- 1. Defender
function Versions($tag) {
    $script:st = Get-MpComputerStatus; $script:pr = Get-MpPreference
    Say ("defender {0}: product {1} engine {2} antivirus signatures {3} ({4}) | real-time {5} antivirus {6} | cloud MAPS {7} samples {8} block-at-first-seen {9} IOAV {10} cloud-block-level {11} cloud-timeout {12}" -f $tag,
        $st.AMProductVersion, $st.AMEngineVersion, $st.AntivirusSignatureVersion, $st.AntivirusSignatureLastUpdated.ToString('yyyy-MM-dd HH:mm'),
        $st.RealTimeProtectionEnabled, $st.AntivirusEnabled, $pr.MAPSReporting, $pr.SubmitSamplesConsent, (-not $pr.DisableBlockAtFirstSeen), (-not $pr.DisableIOAVProtection), $pr.CloudBlockLevel, $pr.CloudExtendedTimeout)
}
Versions 'before'
if (-not $NoUpdate) {
    try { Update-MpSignature -ErrorAction Stop; Say 'signature update: ok' } catch { Err "signature update failed: $($_.Exception.Message)" }
    Versions 'after'
}
if (-not $st.RealTimeProtectionEnabled -or -not $st.AntivirusEnabled) { Err 'real-time protection / antivirus is off' }
if ($pr.MAPSReporting -eq 0) { Err 'cloud-delivered protection (MAPS) is off' }
if ($pr.SubmitSamplesConsent -notin @(1, 3)) { Err "automatic sample submission is $($pr.SubmitSamplesConsent): block at first sight needs 1 or 3" }
if ($pr.DisableBlockAtFirstSeen) { Err 'block at first sight is off' }
if ($pr.DisableIOAVProtection) { Err 'scanning of downloaded files (IOAV) is off' }
$r = Invoke-MpCmd @('-ValidateMapsConnection')
$last = @(($r[1] -split "`r?`n") | Where-Object { $_.Trim() }) | Select-Object -Last 1
if ($r[0] -eq 0) { Say "cloud connection: ok ($last)" } else { Err "cloud connection check failed (exit $($r[0])): $last" }
if ($script:err) { Say 'stopping: Defender is not in the state the gate relies on'; Finish }

# ---- 2. manifest
$mf = Join-Path $RUN 'manifest.tsv'
if (-not (Test-Path -LiteralPath $mf -PathType Leaf)) { Err 'no manifest.tsv'; Finish }
$rows = [IO.File]::ReadAllLines($mf, [Text.Encoding]::ASCII)
$modes = 0; $inputs = @(); $files = @{}; $payload = @()   # $files: lower-case rel path -> @{ Rel; Sha; Kind; Full }
function AddFile($rel, $sha, $kind) {
    if (-not (PathOk $rel)) { throw "bad $kind path: $rel" }
    if ($sha -notmatch '^[0-9a-f]{64}$') { throw "bad SHA-256 for $rel" }
    $k = $rel.ToLowerInvariant()
    if ($files.ContainsKey($k)) { throw "listed twice: $rel" }
    $files[$k] = @{ Rel = $rel; Sha = $sha; Kind = $kind; Full = (Full $rel) }
}
try {
    foreach ($row in $rows) {
        if ($row -eq '' -or $row.StartsWith('#')) { continue }
        $c = $row.Split("`t")
        switch ($c[0]) {
            'mode' { if ($c.Count -ne 2 -or $c[1] -ne 'release') { throw "bad mode row: $row" }; $modes++ }
            'input' { if ($c.Count -ne 3 -or $c[1] -notmatch '^in/[A-Za-z0-9._-]+$') { throw "bad input row: $row" }; AddFile $c[1] $c[2] 'input'; $inputs += $c[1] }
            'member' { if ($c.Count -ne 3 -or -not $c[1].StartsWith('x/zip/UA Reforged/')) { throw "bad member row: $row" }; AddFile $c[1] $c[2] 'member' }
            'payload' {
                if ($c.Count -ne 4 -or -not (PathOk $c[1]) -or $c[2] -notmatch '^[0-9a-f]{64}$' -or -not (PathOk $c[3]) -or -not ($c[3].StartsWith('x/zip/') -or $c[3].StartsWith('x/setup/'))) { throw "bad payload row: $row" }
                if ($c[3].StartsWith('x/setup/')) { AddFile $c[3] $c[2] 'installer' }
                $payload += , @($c[1], $c[2], $c[3])
            }
            default { throw "unknown manifest row: $row" }
        }
    }
    if ($modes -ne 1) { throw "need exactly one 'mode release' row" }
    $setups = @($inputs | Where-Object { $_ -match '^in/[^/]*Setup[^/]*\.exe$' }); $zips = @($inputs | Where-Object { $_ -match '^in/[^/]*\.zip$' })
    if ($inputs.Count -ne 2 -or $setups.Count -ne 1 -or $zips.Count -ne 1) { throw 'a release check needs exactly the Setup.exe and the zip' }
    if (@($files.Values | Where-Object { $_.Kind -eq 'member' }).Count -eq 0 -or $payload.Count -eq 0) { throw 'the manifest lists no zip members or no installer files' }
    foreach ($pl in $payload) {   # every installer file points at a listed file with the same SHA-256
        $t = $files[$pl[2].ToLowerInvariant()]
        if ($null -eq $t -or $t.Sha -ne $pl[1]) { throw "installer file $($pl[0]) does not match a listed file ($($pl[2]))" }
    }
} catch { Err "manifest: $($_.Exception.Message)"; Finish }
Say "manifest: 2 inputs, $(@($files.Values | Where-Object { $_.Kind -eq 'member' }).Count) zip members, $($payload.Count) installer files ($(@($files.Values | Where-Object { $_.Kind -eq 'installer' }).Count) installer-only)"

# every listed file exists at its literal path with its SHA-256; nothing else is in the run folder
$ok = $true
foreach ($e in $files.Values) {
    try {
        $it = Get-Item -LiteralPath $e.Full -Force -ErrorAction Stop
        if ($it.PSIsContainer -or ($it.Attributes -band [IO.FileAttributes]::ReparsePoint)) { throw 'not a plain file' }
        $h = Sha $e.Full
        if ($h -ne $e.Sha) { throw "SHA-256 $h, expected $($e.Sha)" }
    } catch { Err "listed file $($e.Rel): $($_.Exception.Message)"; $ok = $false }
}
$allowed = @('manifest.tsv', 'defender-gate.ps1')
try {
    foreach ($it in (Get-ChildItem -LiteralPath $RUN -Recurse -Force -ErrorAction Stop)) {
        $rel = $it.FullName.Substring($RUN.Length + 1).Replace('\', '/')
        if ($it.Attributes -band [IO.FileAttributes]::ReparsePoint) { Err "link in the run folder: $rel"; $ok = $false; continue }
        if ($it.PSIsContainer -or ($allowed -contains $rel)) { continue }
        if (-not $files.ContainsKey($rel.ToLowerInvariant())) { Err "unexpected file: $rel"; $ok = $false }
    }
} catch { Err "listing the run folder failed: $($_.Exception.Message)"; $ok = $false }
if (-not $ok) { Say 'stopping: the files on this PC are not the files of the manifest'; Finish }
Say "inventory ok: $($files.Count) listed files present with their SHA-256, nothing else in the run folder"

# ---- 3. Mark of the Web
$URL = 'https://github.com/ameliaaura/uareforged/releases/download/candidate'
foreach ($e in $files.Values) {
    try {
        Set-Content -LiteralPath $e.Full -Stream Zone.Identifier -Value "[ZoneTransfer]`r`nZoneId=3`r`nReferrerUrl=$URL/`r`nHostUrl=$URL/$([IO.Path]::GetFileName($e.Full))" -ErrorAction Stop
        if (-not (@(Get-Content -LiteralPath $e.Full -Stream Zone.Identifier -ErrorAction Stop) -contains 'ZoneId=3')) { throw 'not readable' }
    } catch { Err "mark of the web on $($e.Rel): $($_.Exception.Message)" }
}
if ($script:err) { Finish }
Say "mark of the web: ZoneId=3 on $($files.Count) files"
Start-Sleep 10   # give real-time protection time to act on the marked files

# ---- 4. scan every listed file by its literal path, inputs first
$order = @($files.Values | Sort-Object @{ e = { if ($_.Kind -eq 'input') { 0 } else { 1 } } }, @{ e = { $_.Rel } })
$verdict = @{}
foreach ($e in $order) {
    if (-not (Test-Path -LiteralPath $e.Full -PathType Leaf)) { Err "gone before its scan (removed by Defender?): $($e.Rel)"; $verdict[$e.Rel] = 'error'; continue }
    $r = Invoke-MpCmd @('-Scan', '-ScanType', '3', '-File', $e.Full, '-DisableRemediation')
    $o = [string]$r[1]
    $named = $o.IndexOf($e.Full, [StringComparison]::OrdinalIgnoreCase) -ge 0
    if ($r[0] -eq 0 -and $o -match 'found no threats' -and $named) { $verdict[$e.Rel] = 'clean'; Say "clean: $($e.Rel)" }
    elseif ($o -match 'Threat information|found [1-9]\d* threats') {
        $verdict[$e.Rel] = 'threat'
        Det "$($e.Rel) sha256 $($e.Sha) :: $((($o -split "`r?`n") | Where-Object { $_ -match 'Threat|Resources|found' } | ForEach-Object { $_.Trim() }) -join ' | ')"
    } else {
        $verdict[$e.Rel] = 'error'
        Err "scan of $($e.Rel) gave no verdict for that path (exit $($r[0])): $((($o -split "`r?`n") | Where-Object { $_.Trim() } | Select-Object -Last 2) -join ' | ')"
    }
}
$missing = @($files.Values | Where-Object { -not $verdict.ContainsKey($_.Rel) })
if ($missing.Count) { Err "files without a scan verdict: $(($missing | ForEach-Object { $_.Rel }) -join ', ')" }
$notClean = @($verdict.Values | Where-Object { $_ -ne 'clean' }).Count
Say "scanned: $($verdict.Count) of $($files.Count) listed files, $notClean not clean"
$pbad = @($payload | Where-Object { $verdict[$files[$_[2].ToLowerInvariant()].Rel] -ne 'clean' }).Count
Say "installer files: $($payload.Count) ($($payload.Count - $pbad) with a clean verdict for their bytes)"
if ($pbad) { Err "$pbad installer file(s) without a clean verdict" }
Finish
