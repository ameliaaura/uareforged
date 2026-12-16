# RESTART NOW on Windows: the launcher's engine loop (Start-EngineLoop in packaging/windows/launcher/downloads.ps1, the
# code UA-Reforged.ps1 runs) with a stub engine (cmd.exe running a small script that exits with the next code of a
# list): a restart then a normal end, the restart cap (6 starts, a notice, a normal end), a crash after a restart,
# the relaunch code in the engine's environment, the same arguments every start, engine.log appended on later starts,
# engine.log current while the engine still runs (a shared reader finds the line before the engine ends, bounded
# wait) and complete after a crash, and the time a heavily logging engine takes with the unbuffered log next to a 4 KB buffered one (printed).
# No dialog is shown (UA_NOTICE_AUTO; the Ask stub records the cap notice).
#   powershell -NoProfile -ExecutionPolicy Bypass -File relaunch_test.ps1 -Launcher <folder with downloads.ps1>
param([string]$Launcher)
$ErrorActionPreference = 'Stop'
$T = Join-Path ([IO.Path]::GetTempPath()) ("ua-relaunch-" + [guid]::NewGuid().ToString('N').Substring(0, 8))
[void][IO.Directory]::CreateDirectory($T)
$script:PASS = 0; $script:FAIL = 0
function Ok($m) { $script:PASS++; Write-Output "ok   $m" }
function Bad($m, $f) { $script:FAIL++; Write-Output "FAIL $m"; if ($f -and (Test-Path $f)) { Get-Content $f | % { "     | $_" } } }

$script:LOG = "$T\launcher.log"; $script:HERE = $T; $script:SUPPORT = $T; $script:ICON = $null
Add-Type -AssemblyName System.Windows.Forms, System.Drawing
. (Join-Path $Launcher 'downloads.ps1')
function Ask([string]$text, [string]$default, [string[]]$buttons) { Add-Content "$T\dialogs.txt" "DIALOG $text"; return 'OK' }

# the stub: one line per start (arguments, relaunch code) into starts.txt, output into the engine log, the next exit code
$stub = "$T\engine.cmd"
Set-Content $stub -Encoding ASCII @'
@echo off
setlocal enabledelayedexpansion
set /a N=0
if exist "%STUBDIR%\n.txt" set /p N=<"%STUBDIR%\n.txt"
set /a N=N+1
>"%STUBDIR%\n.txt" echo !N!
>>"%STUBDIR%\starts.txt" echo start !N! args=[%*] code=%UA_RELAUNCH_CODE%
echo engine output !N!
set C=0
for /f "skip=%N% tokens=* delims=" %%a in ('type "%STUBDIR%\codes.txt"') do if !C!==0 if not defined DONE ( set C=%%a& set DONE=1 )
exit /b !C!
'@

function Run([string]$name, [int[]]$codes, [bool]$auto = $true) {
    $d = "$T\$name"; [void][IO.Directory]::CreateDirectory($d)
    # line 1 is skipped by "skip=N" with N = the start number: put a header line first
    Set-Content "$d\codes.txt" (@('codes') + ($codes | % { "$_" }))
    $env:STUBDIR = $d
    if ($auto) { $env:UA_NOTICE_AUTO = 'later' } else { Remove-Item Env:UA_NOTICE_AUTO -ErrorAction SilentlyContinue }
    $script:LOG = "$d\launcher.log"
    $rc = Start-EngineLoop $env:ComSpec @('/c', $stub, '-env', 'Ghor_env') $d $d
    return @{ rc = $rc; capped = $script:RestartCapped; starts = @(Get-Content "$d\starts.txt" -ErrorAction SilentlyContinue); dir = $d }
}

$r = Run 'restart' @(85, 0)
if ($r.rc -eq 0 -and -not $r.capped -and $r.starts.Count -eq 2 -and ($r.starts | ? { $_ -match 'Ghor_env.*code=85' }).Count -eq 2 -and
    (Select-String -Path "$($r.dir)\engine.log" -Pattern 'engine output' -SimpleMatch).Count -eq 2) { Ok 'restart once, then a normal end (same arguments, relaunch code set, log appended)' }
else { Bad 'restart once' "$($r.dir)\launcher.log" }

$r = Run 'cap' @(85, 85, 85, 85, 85, 85, 85, 85)
if ($r.rc -eq 0 -and $r.capped -and $r.starts.Count -eq 6 -and (Select-String -Path "$($r.dir)\launcher.log" -Pattern 'notice: UA Reforged asked to restart' -SimpleMatch)) { Ok 'the cap: 6 starts, a notice, a normal end' }
else { Bad 'cap' "$($r.dir)\launcher.log" }

$r = Run 'crash' @(85, 3)
if ($r.rc -eq 3 -and -not $r.capped -and $r.starts.Count -eq 2) { Ok 'a crash after a restart reaches the crash notice (code 3)' } else { Bad 'crash' "$($r.dir)\launcher.log" }

$r = Run 'plain' @(0)
if ($r.rc -eq 0 -and $r.starts.Count -eq 1) { Ok 'a normal end: one start' } else { Bad 'plain' "$($r.dir)\launcher.log" }

$r = Run 'capdialog' @(85, 85, 85, 85, 85, 85) $false
if ($r.rc -eq 0 -and (Test-Path "$T\dialogs.txt") -and (Select-String -Path "$T\dialogs.txt" -Pattern 'DIALOG UA Reforged asked to restart' -SimpleMatch)) { Ok 'the cap notice is shown to the player' }
else { Bad 'cap dialog' "$($r.dir)\launcher.log" }

$r = Run 'crashlog' @(3)
if ($r.rc -eq 3 -and (Select-String -Path "$($r.dir)\engine.log" -Pattern 'engine output 1' -SimpleMatch)) { Ok 'engine.log holds the last line before a crash' }
else { Bad 'crash log' "$($r.dir)\launcher.log" }

# live: the engine writes one line, then (still running) opens engine.log with an explicit read/write-shared reader and
# waits up to 5 s for that line to be in the file; live.txt says after how long
$live = "$T\live.cmd"
Set-Content $live -Encoding ASCII @'
@echo off
echo live line one
powershell -NoProfile -Command "$p = Join-Path $env:STUBDIR 'engine.log'; $t = [Diagnostics.Stopwatch]::StartNew(); while ($t.ElapsedMilliseconds -lt 5000) { try { $fs = New-Object IO.FileStream($p, [IO.FileMode]::Open, [IO.FileAccess]::Read, [IO.FileShare]::ReadWrite); $sr = New-Object IO.StreamReader($fs); $x = $sr.ReadToEnd(); $sr.Dispose(); if ($x.Contains('live line one')) { Add-Content (Join-Path $env:STUBDIR 'live.txt') ('seen after ' + $t.ElapsedMilliseconds + ' ms'); exit 0 } } catch { }; Start-Sleep -Milliseconds 50 }"
exit /b 0
'@
function RunStub([string]$name, [string]$stubFile, [int]$buffer) {
    $d = "$T\$name"; [void][IO.Directory]::CreateDirectory($d)
    $env:STUBDIR = $d; $env:UA_NOTICE_AUTO = 'later'; $script:LOG = "$d\launcher.log"
    $script:EngineLogBuffer = $buffer
    $sw = [Diagnostics.Stopwatch]::StartNew()
    $rc = Start-EngineLoop $env:ComSpec @('/c', $stubFile) $d $d
    $sw.Stop()
    $script:EngineLogBuffer = 1
    return @{ rc = $rc; dir = $d; ms = $sw.ElapsedMilliseconds }
}
$r = RunStub 'live' $live 1
if ($r.rc -eq 0 -and (Test-Path "$($r.dir)\live.txt")) { Ok "engine.log is current while the engine runs (the line $(Get-Content "$($r.dir)\live.txt"))" }
else { Bad 'engine.log not current while the engine runs' "$($r.dir)\engine.log" }
$r = RunStub 'live4k' $live 4096
if (-not (Test-Path "$($r.dir)\live.txt")) { Write-Output "note the same check with a 4 KB buffer: the line was not in the file within 5 s (as before)" }
else { Write-Output "note the same check with a 4 KB buffer: the line was in the file" }

# heavy logging: 3000 lines as fast as cmd writes them, unbuffered vs a 4 KB buffer (printed, not judged: CI timing)
$heavy = "$T\heavy.cmd"
Set-Content $heavy -Encoding ASCII @'
@echo off
for /l %%i in (1,1,3000) do echo heavy log line %%i with some words to make it about as long as a game log line
exit /b 0
'@
$a = RunStub 'heavy1' $heavy 1
$b = RunStub 'heavy4k' $heavy 4096
$na = @(Get-Content "$($a.dir)\engine.log").Count; $nb = @(Get-Content "$($b.dir)\engine.log").Count
if ($na -eq 3000 -and $nb -eq 3000) { Ok "heavy logging: every line in engine.log (unbuffered $($a.ms) ms, 4 KB buffer $($b.ms) ms)" }
else { Bad "heavy logging: $na / $nb of 3000 lines" "$($a.dir)\launcher.log" }

$main = [IO.File]::ReadAllText((Join-Path $Launcher 'UA-Reforged.ps1'))
if ($main -match "Remove-Item Env:UA_FIRST_SETUP" -and $main -match "if \(\`$script:SETUP_DONE\) \{ \`$env:UA_FIRST_SETUP = '1' \}" -and
    $main.IndexOf("`$env:UA_FIRST_SETUP = '1'") -lt $main.IndexOf('Start-EngineLoop $ENGINE')) { Ok 'UA_FIRST_SETUP=1 only after the first setup, before the game starts' }
else { Bad 'UA_FIRST_SETUP not set as expected' }
if ($main -match 'Start-EngineLoop \$ENGINE \$engineArgs \$RUN \$SUPPORT') { Ok 'UA-Reforged.ps1 runs the engine through Start-EngineLoop' } else { Bad 'UA-Reforged.ps1 does not call Start-EngineLoop' }

# the log cap: 3000 lines with a 20 KB cap; engine.log keeps at most the cap and one line that says so, the engine runs
# to its end (exit code 7 reaches the launcher)
$capStub = "$T\cap.cmd"
Set-Content $capStub -Encoding ASCII @'
@echo off
for /l %%i in (1,1,3000) do echo engine line %%i with some words to make it about as long as a game log line
exit /b 7
'@
$script:EngineLogCap = 20000
$r = RunStub 'logcap' $capStub 1
$script:EngineLogCap = 64MB
$sz = (Get-Item "$($r.dir)\engine.log").Length
$marks = @(Select-String -Path "$($r.dir)\engine.log" -Pattern 'this log reached its size limit' -SimpleMatch).Count
if ($r.rc -eq 7 -and $sz -le 20000 -and $marks -eq 1) {
    Ok "the game's output stops at the log cap ($sz bytes for a 20000-byte cap, the line that says so once and inside it), the game runs to its end" }
else { Bad "log cap ($sz bytes, $marks lines that say so)" "$($r.dir)\launcher.log" }

# a later start of the same launch that finds engine.log at its cap adds nothing (not the line again either)
$full = "$T\full"
New-Item -ItemType Directory -Force $full | Out-Null
$fs = New-Object IO.FileStream("$full\engine.log", [IO.FileMode]::Create)
$note = [Text.Encoding]::ASCII.GetBytes("x" * 19900 + "`r`n[the game's output stops here: this log reached its size limit]`r`n")
$fs.Write($note, 0, $note.Length)
$src = New-Object IO.MemoryStream(,[Text.Encoding]::ASCII.GetBytes(("more output`r`n" * 100)))
[void][UaLogCap2]::Copy($src, $fs, [long]20000).Wait(5000)
$len = $fs.Length; $fs.Dispose()
if ($len -eq $note.Length) { Ok 'a later start finds the log at its cap: nothing more, not the line again' }
else { Bad "a later start added $($len - $note.Length) bytes to a full log" }
# the read that crosses the cap writes the line (also when it is the last read)
$fs = New-Object IO.FileStream("$full\last.log", [IO.FileMode]::Create)
$src = New-Object IO.MemoryStream(,[Text.Encoding]::ASCII.GetBytes("y" * 30000))
[void][UaLogCap2]::Copy($src, $fs, [long]20000).Wait(5000)
$len = $fs.Length; $fs.Dispose()
$text = [IO.File]::ReadAllText("$full\last.log")
if ($len -eq 20000 -and $text.EndsWith("this log reached its size limit]`r`n")) { Ok 'one read past the cap: the log ends at the cap with the line that says so' }
else { Bad "one read past the cap: $len bytes" }

Remove-Item -Recurse -Force $T -ErrorAction SilentlyContinue
Write-Output "relaunch_test: $($script:PASS) passed, $($script:FAIL) failed"
if ($script:FAIL) { exit 1 }
