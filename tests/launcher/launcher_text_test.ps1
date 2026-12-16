# Tests for the Windows launcher's first-start setup and notices (packaging/windows/launcher): the twin of
# launcher_text_test.sh. Windows PowerShell 5.1. No network (a local server on 127.0.0.1), no browser, no window on screen
# (Ask / Ask-Ex are stubs, or UA_DIALOG_SNAP draws the dialogs into PNG files).
#  - every launcher script parses;
#  - the time estimate, the one disk-space check before any download, each notice naming its real cause with Get help,
#    the server's trouble told apart from the player's connection;
#  - the whole launcher (UA-Reforged.ps1, engine = a small Windows program that exits at once): a missing or blocked
#    game file shows the Windows Security restore steps; a fresh start goes setup -> game with no launcher click; the
#    next start shows the new-version notice before the launcher; an existing install is never asked to set up again.
#   powershell -NoProfile -ExecutionPolicy Bypass -File launcher_text_test.ps1 -Launcher <folder> [-Snap <folder>]
# Exit 0 = all passed.
param([string]$Launcher, [string]$Snap = '')
Set-StrictMode -Version 2.0
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Windows.Forms, System.Drawing, System.IO.Compression, System.IO.Compression.FileSystem
$Launcher = (Resolve-Path $Launcher).Path
# downloads.txt: next to the scripts in a build, packaging/macos/downloads.txt in the source tree
$DLTXT = Join-Path $Launcher 'downloads.txt'
if (-not [IO.File]::Exists($DLTXT)) { $DLTXT = (Resolve-Path (Join-Path $Launcher '..\..\macos\downloads.txt')).Path }
$T = Join-Path ([IO.Path]::GetTempPath()) ('ua-text-test-' + [guid]::NewGuid().ToString('N').Substring(0, 8))
[void][IO.Directory]::CreateDirectory($T)
$script:PASS = 0; $script:FAIL = 0
function Ok([string]$m) { $script:PASS++; Write-Output "ok   $m" }
function Bad([string]$m, [string]$text = '') { $script:FAIL++; Write-Output "FAIL $m"; if ($text) { $text -split "`r?`n" | Select-Object -Last 30 | ForEach-Object { Write-Output "     | $_" } } }

# ---------------------------------------------------------------- every launcher script parses
# Parse and stage the same scripts, including dependencies loaded before the launcher opens its log.
$launcherScripts = @('UA-Reforged.ps1', 'downloads.ps1', 'quest.ps1', 'update.ps1', 'firewall.ps1')
foreach ($f in $launcherScripts) {
    $errs = $null; [void][System.Management.Automation.PSParser]::Tokenize([IO.File]::ReadAllText((Join-Path $Launcher $f)), [ref]$errs)
    if (@($errs).Count -eq 0) { Ok "$f parses" } else { Bad "$f does not parse" (($errs | ForEach-Object { "$($_.Token.StartLine): $($_.Message)" }) -join "`n") }
}

# ---------------------------------------------------------------- the logic, with stub dialogs
$script:HERE = "$T\app"; [void][IO.Directory]::CreateDirectory($HERE)
Copy-Item (Join-Path $Launcher 'downloads.ps1') $HERE
Copy-Item $DLTXT $HERE
$script:SUPPORT = "$T\sup"; $script:LOG = "$T\sup\launcher.log"; $script:INST = $T; $script:ICON = $null
$script:PACK = "$T\sup\reforge-pack"
[void][IO.Directory]::CreateDirectory($SUPPORT)
. (Join-Path $HERE 'downloads.ps1')
$script:ASK = ''
function Ask([string]$text, [string]$default, [string[]]$buttons) {
    Log ("NOTICE [{0}] buttons [{1}] default [{2}]" -f ($text -replace "`r?`n", ' '), ($buttons -join '|'), $default); return $script:ASK
}
$script:DLG = @()
function Ask-Ex([string]$heading, [string]$text, [string]$default, [string[]]$buttons, [string]$checkText, [bool]$checkOn, [string]$menuLabel, [string[]]$menuItems, [int]$menuSel) {
    Log ("DIALOG [{0}] [{1}] check [{2}] buttons [{3}] default [{4}]" -f $heading, ($text -replace "`r?`n", ' '), $checkText, ($buttons -join '|'), $default)
    $b = if ($script:DLG.Count -gt 0) { $script:DLG[0] } else { '' }
    if ($script:DLG.Count -gt 1) { $script:DLG = $script:DLG[1..($script:DLG.Count - 1)] } else { $script:DLG = @() }
    return @{ Button = $b; Check = $true; Index = 0 }
}
function Open-Help([string]$url) { Log "HELP $url" }
function Q-UsbSeen { return $false }
function Stats-Error { }
function Fresh { [IO.File]::WriteAllText($script:LOG, '') }
function L { return [IO.File]::ReadAllText($script:LOG) }
function Has([string]$s) { return (L).Contains($s) }
$env:UA_LINKS_FILE = "$T\links.json"; [IO.File]::WriteAllText("$T\links.json", '{"help_url": "https://uareforged.pages.dev/downloads/#nogame-h"}')
Links-Load

if ((Setup-Minutes 445036699) -eq 4 -and (Setup-Minutes 2058715977) -eq 10) { Ok 'time estimate at 30 Mbit/s: 445 MB about 4 min, 2.1 GB about 10 min' } else { Bad "time estimate: $(Setup-Minutes 445036699) / $(Setup-Minutes 2058715977)" }
$n = "$(Setup-Need 'get' $true) $(Setup-Need 'get' $false) $(Setup-Need 'folder' $true)"
if ($n -eq '5193302258 1500000000 4518302258') { Ok 'disk need: game + pack 5.2 GB, game 1.5 GB, pack alone 4.5 GB' } else { Bad "disk need: $n" }

$env:UA_TEST_FREE_BYTES = '9000000000'; Fresh
if ((Setup-Space 'get' $true) -and $script:SETUP_PACK -and -not (Has 'DIALOG')) { Ok 'disk space: enough -> no question' } else { Bad 'disk space ok' (L) }
$env:UA_TEST_FREE_BYTES = '3000000000'; Fresh; $script:DLG = @('Continue without the new look')
$r = Setup-Space 'get' $true
if ($r -and -not $script:SETUP_PACK -and (Has 'DIALOG [Not enough free disk space] [There is not enough room for the new look: this needs about 5.2 GB of free disk space, and this computer has 3.0 GB.') -and (Has 'buttons [Continue without the new look|Try again|Get help|Quit]')) {
    Ok 'disk space: room for the game only -> Continue without the new look'
} else { Bad 'disk space: game only' (L) }
$env:UA_TEST_FREE_BYTES = '1000000000'; $env:UA_SPACE_AUTO = 'again'; Fresh
$r = Setup-Space 'get' $false
if (-not $r -and ([regex]::Matches((L), 'not enough disk space \(1\.0 GB free, 1\.5 GB needed\)')).Count -eq 2) { Ok 'disk space: no room even for the game -> Try again checks again, Quit stops' } else { Bad 'disk space: none' (L) }
$env:UA_SPACE_AUTO = ''; Fresh; $script:DLG = @('Get help', 'Quit')
$r = Setup-Space 'get' $false
if (-not $r -and (Has 'HELP https://uareforged.pages.dev/faq/') -and ([regex]::Matches((L), 'DIALOG \[Not enough')).Count -eq 2) { Ok 'disk space: Get help opens the FAQ and asks again' } else { Bad 'disk space: Get help' (L) }

$env:UA_NOTICE_AUTO = ''
Fresh; $script:ASK = 'Get help'
$r = Game-Broken 'the server answered HTTP 404 instead of the file'
if ($r -eq 2 -and (Has "The game download link isn't working right now (a fan community hosts it).") -and (Has 'HELP https://uareforged.pages.dev/downloads/#nogame-h') -and (Has 'buttons [Choose a folder instead|Get help] default [Get help]')) { Ok 'game notice, link: blames the link, Get help -> other ways' } else { Bad 'game notice: link' (L) }
Fresh; $script:ASK = 'Try again'
$r = Game-Broken 'there is not enough free disk space (it needs about 1.5 GB)' 'space' 1500000000
if ($r -eq 4 -and (Has 'There is not enough free disk space for the game: it needs about 1.5 GB, and this computer has 1.0 GB.') -and -not (Has "isn't working") -and (Has 'buttons [Quit|Get help|Try again] default [Try again]')) { Ok 'game notice, disk full: says so, Try again' } else { Bad 'game notice: space' (L) }
Fresh; $script:ASK = 'Get help'
$r = Game-Broken 'the downloaded file is damaged (it does not unpack)' 'damaged'
if ($r -eq 2 -and (Has 'The game download arrived damaged') -and (Has 'HELP https://uareforged.pages.dev/faq/')) { Ok 'game notice, damaged: says so, Get help -> the FAQ' } else { Bad 'game notice: damaged' (L) }
$script:ASK = 'Get help'; $script:PB_NEED = [long]4518302258
$ok = $true
foreach ($c in @(@('there is not enough free disk space (it needs about 4.5 GB)', 'There is not enough free disk space for the Reforge pack: it needs about 4.5 GB, and this computer has 1.0 GB.'),
                 @('a downloaded file is damaged or not the expected file (part1.zip)', 'The Reforge pack download arrived damaged'),
                 @('the server answered HTTP 404 instead of the file', "The Reforge pack download isn't working right now."),
                 @('another copy of UA Reforged is running', 'Another copy of UA Reforged is running'))) {
    Fresh; $r = Pack-Broken $c[0]
    if ($r -ne 1 -or -not (Has $c[1])) { $ok = $false; Bad "pack notice: $($c[0])" (L) }
}
if ($ok) { Ok 'pack notices: disk full / damaged / link / another copy each said as it is; the game still starts' }
$ok = $true
foreach ($c in @(@('the server answered HTTP 503 instead of the file', $false, 'your internet connection works'), @('the connection dropped during the download', $false, 'Check your connection'),
                 @('the server could not be reached', $false, 'Check your connection'), @('the server could not be reached', $true, 'your internet connection works'))) {
    Fresh; $script:LINKS_NET_OK = $c[1]; $script:ASK = 'Get help'; Dl-Again $c[0] 0 0
    if (-not (Has $c[2]) -or $script:DL_AGAIN -ne 'help' -or -not (Has 'buttons [Not now|Get help|Try again]')) { $ok = $false; Bad "connection notice: $($c[0])" (L) }
}
$script:LINKS_NET_OK = $false
if ($ok) { Ok "connection notice: the server's trouble told apart from no internet; Get help" }
Remove-Item Env:UA_TEST_FREE_BYTES, Env:UA_SPACE_AUTO, Env:UA_NOTICE_AUTO -ErrorAction SilentlyContinue

# ---------------------------------------------------------------- the whole launcher
# a local server for the fake game package and pack (ok mode only)
Add-Type -TypeDefinition @'
using System; using System.IO; using System.Net; using System.Net.Sockets; using System.Text; using System.Threading;
public class UaTextServer {
    TcpListener l; string dir;
    public UaTextServer(string d) { l = new TcpListener(IPAddress.Loopback, 0); dir = d; }
    public int Start() { l.Start(); Thread t = new Thread(Loop); t.IsBackground = true; t.Start(); return ((IPEndPoint)l.LocalEndpoint).Port; }
    void Loop() { for (;;) { TcpClient c; try { c = l.AcceptTcpClient(); } catch { return; } ThreadPool.QueueUserWorkItem(delegate { Serve(c); }); } }
    void Head(NetworkStream s, string h) { byte[] b = Encoding.ASCII.GetBytes(h + "\r\n"); s.Write(b, 0, b.Length); }
    void Serve(TcpClient c) {
        try {
            NetworkStream s = c.GetStream(); StringBuilder sb = new StringBuilder(); byte[] one = new byte[1];
            while (!sb.ToString().EndsWith("\r\n\r\n") && s.Read(one, 0, 1) == 1) sb.Append((char)one[0]);
            string req = sb.ToString(); string path = req.Split(' ')[1].Split('?')[0]; string rng = "";
            foreach (string line in req.Split(new string[] { "\r\n" }, StringSplitOptions.None)) if (line.StartsWith("Range:", StringComparison.OrdinalIgnoreCase)) rng = line.Substring(6).Trim();
            if (path.StartsWith("/slow")) { Thread.Sleep(1000 * int.Parse(path.Substring(5, path.IndexOf('/', 1) - 5))); }
            string f = Path.Combine(dir, Path.GetFileName(path));
            if (!File.Exists(f)) { Head(s, "HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\nConnection: close\r\n"); c.Close(); return; }
            byte[] d = File.ReadAllBytes(f); long a = 0, z = d.Length - 1;
            if (rng.StartsWith("bytes=")) { string[] p = rng.Substring(6).Split('-'); a = long.Parse(p[0]); if (p[1] != "") z = Math.Min(z, long.Parse(p[1])); }
            string tag = "\"" + d.Length.ToString("x") + "\"";
            if (rng != "") Head(s, "HTTP/1.1 206 Partial Content\r\nContent-Type: application/zip\r\nETag: " + tag + "\r\nContent-Range: bytes " + a + "-" + z + "/" + d.Length + "\r\nContent-Length: " + (z - a + 1) + "\r\nConnection: close\r\n");
            else Head(s, "HTTP/1.1 200 OK\r\nContent-Type: application/zip\r\nETag: " + tag + "\r\nAccept-Ranges: bytes\r\nContent-Length: " + d.Length + "\r\nConnection: close\r\n");
            s.Write(d, (int)a, (int)(z - a + 1)); s.Flush(); c.Close();
        } catch { try { c.Close(); } catch { } }
    }
}
'@
$srvDir = "$T\srv"; [void][IO.Directory]::CreateDirectory($srvDir)
function Zip-Dir([string]$dir, [string]$zip) { [IO.Compression.ZipFile]::CreateFromDirectory($dir, $zip, 'Optimal', $true) }
$g = "$T\mk\Urban Assault"
foreach ($d in @('DATA\SET1', 'DATA\SCRIPTS', 'DATA\SOUNDS', 'LEVELS\SINGLE')) { [void][IO.Directory]::CreateDirectory("$g\$d") }
[IO.File]::WriteAllText("$g\DATA\world.ini", 'x'); for ($i = 1; $i -le 12; $i++) { [IO.File]::WriteAllText("$g\LEVELS\SINGLE\L$i.LDF", "$i") }
$fill = New-Object byte[] 1200000; (New-Object Random 3).NextBytes($fill); [IO.File]::WriteAllBytes("$g\DATA\filler.bin", $fill)
Zip-Dir $g "$srvDir\game.zip"
$p = "$T\mkp\reforge-pack"; [void][IO.Directory]::CreateDirectory("$p\hd-models")
[IO.File]::WriteAllText("$p\hd-models\a.txt", 'm'); [IO.File]::WriteAllText("$p\install-links.sh", "#!/bin/sh`nexit 0`n")
$sa = (([BitConverter]::ToString(([Security.Cryptography.SHA256]::Create()).ComputeHash([IO.File]::ReadAllBytes("$p\hd-models\a.txt")))) -replace '-', '').ToLowerInvariant()
[IO.File]::WriteAllText("$p\LINKS.tsv", "hd-models/b.txt`thd-models/a.txt`t$sa`n")
$pz = "$srvDir\UA-Reforged-pack-0.8.0-1of1.zip"; Zip-Dir $p $pz
$pb = (New-Object IO.FileInfo($pz)).Length
$ps = (([BitConverter]::ToString(([Security.Cryptography.SHA256]::Create()).ComputeHash([IO.File]::ReadAllBytes($pz)))) -replace '-', '').ToLowerInvariant()
$srv = New-Object UaTextServer($srvDir); $port = $srv.Start()

# ---------------------------------------------------------------- flows: resume, late links.json, disk / folder trouble
function Mk-Part([string]$f, [int]$seed) { $z = [IO.Compression.ZipFile]::Open($f, 'Create'); $e = $z.CreateEntry("reforge-pack/hd-models/x$seed"); $w = $e.Open(); $b = New-Object byte[] 300000; (New-Object Random $seed).NextBytes($b); $w.Write($b, 0, $b.Length); $w.Dispose(); $z.Dispose() }
function Sha-Of([string]$f) { return (([BitConverter]::ToString(([Security.Cryptography.SHA256]::Create()).ComputeHash([IO.File]::ReadAllBytes($f)))) -replace '-', '').ToLowerInvariant() }
$P1 = "$srvDir\UA-Reforged-pack-0.8.0-1of2.zip"; $P2 = "$srvDir\UA-Reforged-pack-0.8.0-2of2.zip"; Mk-Part $P1 1; Mk-Part $P2 2
$B1 = (New-Object IO.FileInfo($P1)).Length; $B2 = (New-Object IO.FileInfo($P2)).Length
[IO.File]::WriteAllText("$T\links-pack.json", '{"pack_url": "http://127.0.0.1:' + $port + '/ok/", "pack_parts": [{"name": "UA-Reforged-pack-0.8.0-1of2.zip", "bytes": ' + $B1 + ', "sha256": "' + (Sha-Of $P1) + '"}, {"name": "UA-Reforged-pack-0.8.0-2of2.zip", "bytes": ' + $B2 + ', "sha256": "' + (Sha-Of $P2) + '"}]}')
function Reset-Sup { foreach ($d in @($script:PACK_DL, $script:DL_PARTS, $script:GAME_DL)) { if ([IO.Directory]::Exists($d)) { Remove-Tree $d } }; $script:LINKS_DONE = $false; Fresh }
function Seed {
    [void][IO.Directory]::CreateDirectory($script:PACK_DL); [void][IO.Directory]::CreateDirectory($script:DL_PARTS)
    Copy-Item $P1 $script:PACK_DL; [IO.File]::WriteAllText("$($script:PACK_DL)\UA-Reforged-pack-0.8.0-1of2.zip.ok", '')
    $b = [IO.File]::ReadAllBytes($P2); [IO.File]::WriteAllBytes("$($script:DL_PARTS)\UA-Reforged-pack-0.8.0-2of2.zip.part", $b[0..149999])
    # (the id the test server's ETag gives: "<size in hex>")
    [IO.File]::WriteAllText("$($script:DL_PARTS)\UA-Reforged-pack-0.8.0-2of2.zip.part.id", "bytes=$B2 sha256=$(Sha-Of $P2) tag=`"$('{0:x}' -f $B2)`"`n")
}
$env:UA_LINKS_FILE = "$T\links-pack.json"; $env:UA_LINKS_ALLOW_LOCAL = '1'; $env:UA_PACK_NOUI = '1'; $env:UA_NOTICE_AUTO = 'later'
$REUSE = $B1 + 150000; $NEED = [long](($B1 + $B2) * 2.8) - $REUSE
Reset-Sup; Links-Load; Seed
$env:UA_TEST_FREE_BYTES = [string]($NEED + 1000)
$n1 = Setup-Need 'folder' $true; $n2 = Pack-Need; $sp = Setup-Space 'folder' $true; $rc = Pack-Download
$l = L
if ($n1 -eq $NEED -and $n2 -eq $NEED -and $sp -and -not $l.Contains('not enough free disk space') -and $l.Contains('carrying on from') -and -not $l.Contains('downloading http://127.0.0.1:' + $port + '/ok/UA-Reforged-pack-0.8.0-1of2.zip')) {
    Ok 'resume: the setup check and the pack download use the same remaining space (checked part + partial counted); the download carries on'
} else { Bad "resume (need $NEED, setup $n1, pack $n2, space $sp, rc $rc)" $l }
Reset-Sup; Links-Load; Seed
$env:UA_TEST_FREE_BYTES = [string]($NEED - 1000)
$rc = Pack-Download; $l = L
if ($l.Contains('broken (space)') -and [IO.File]::Exists("$($script:PACK_DL)\UA-Reforged-pack-0.8.0-1of2.zip.ok") -and [IO.File]::Exists("$($script:DL_PARTS)\UA-Reforged-pack-0.8.0-2of2.zip.part")) {
    Ok 'pack, not enough space: the space notice; the checked part and the partial download are kept'
} else { Bad 'pack space failure keeps parts' $l }
Remove-Item Env:UA_TEST_FREE_BYTES
# curl cannot write (the partial-downloads folder denies writing): this computer's trouble, not the connection
function Deny-Write([string]$d, [bool]$on) {
    $acl = [IO.Directory]::GetAccessControl($d)
    $r = New-Object Security.AccessControl.FileSystemAccessRule([Security.Principal.WindowsIdentity]::GetCurrent().User, 'CreateFiles,WriteData,AppendData', 'ContainerInherit,ObjectInherit', 'None', 'Deny')
    if ($on) { $acl.AddAccessRule($r) } else { [void]$acl.RemoveAccessRule($r) }
    [IO.Directory]::SetAccessControl($d, $acl)
}
Reset-Sup; Links-Load; [void][IO.Directory]::CreateDirectory($script:DL_PARTS); Deny-Write $script:DL_PARTS $true; $env:UA_DL_WAITS = '0 0 0 0'
try { $rc = Pack-Download } finally { Deny-Write $script:DL_PARTS $false; Remove-Item Env:UA_DL_WAITS }
$l = L
if ($l.Contains('broken (local)') -and -not $l.Contains('again:') -and -not $l.Contains('(try 2)') -and -not $l.Contains("isn't working")) { Ok "download that cannot be written: this computer's trouble (not the connection), no retries" } else { Bad 'curl write failure' $l }
# unpack into a folder that denies writing: local; a bad zip: damaged
$ud = "$T\unp"; [void][IO.Directory]::CreateDirectory($ud); Deny-Write $ud $true
try { $rc = Expand-Zip $P1 $ud; $w = Unpack-Why $ud $P1 } finally { Deny-Write $ud $false }
$bad = "$T\bad.zip"; $bb = New-Object byte[] 2000; (New-Object Random 5).NextBytes($bb); [IO.File]::WriteAllBytes($bad, $bb)
$rc2 = Expand-Zip $bad "$T\unp2"; $w2 = Unpack-Why "$T\unp2" $bad
$env:UA_TEST_WRITE_FAIL = 'space'; $w3 = Unpack-Why "$T\unp2" $bad; Remove-Item Env:UA_TEST_WRITE_FAIL
if ($rc -ne 0 -and $w -eq 'local' -and $rc2 -ne 0 -and $w2 -eq 'damaged' -and $w3 -eq 'space') { Ok 'unpack: a folder that cannot be written is local; a truly bad zip is damaged; a full disk is space' } else { Bad "unpack causes: $rc/$w, $rc2/$w2, $w3" (L) }
Reset-Sup; [void][IO.Directory]::CreateDirectory($script:GAME_DL); $gz = "$($script:GAME_DL)\openua-package.zip"; [IO.File]::WriteAllText($gz, 'z')
[void](Game-Broken 'x' 'space' 1500000000); $k1 = [IO.File]::Exists($gz); [void](Game-Broken 'x' 'local'); $k2 = [IO.File]::Exists($gz); [void](Game-Broken 'x' 'damaged'); $k3 = [IO.File]::Exists($gz)
if ($k1 -and $k2 -and -not $k3) { Ok 'game: the download is kept on disk-space / folder trouble, removed only when it is damaged' } else { Bad "game download kept: $k1 $k2 $k3" }
# free space of the folder itself (GetDiskFreeSpaceEx; a folder that does not exist yet = its nearest parent)
$f1 = Free-Bytes "$T\no\such\folder"; $f2 = Free-Bytes $T
if ($f1 -gt 0 -and [math]::Abs($f1 - $f2) -lt 50MB) { Ok "free space for the folder itself: $(Human $f2)" } else { Bad "free space: $f1 / $f2" }
${function:Free-Bytes-Real} = ${function:Free-Bytes}; function Free-Bytes { return [long]-1 }
Fresh; $r = Setup-Space 'get' $true
if ($r -and (Has 'free disk space unknown; not checked')) { Ok 'free space unknown: the setup is not stopped' } else { Bad 'unknown free space' (L) }
${function:Free-Bytes} = ${function:Free-Bytes-Real}
# ---------------------------------------------------------------- rarer local failures
$env:UA_LINKS_FILE = "$T\links-pack.json"; $script:PP_WRITER = $true   # (this test holds the pack, as a launcher would)
# the link check cannot write its small files: local (not the connection)
Reset-Sup; Links-Load; $script:DL_DIR = "$T\pcl"; [void][IO.Directory]::CreateDirectory($script:DL_DIR); Deny-Write $script:DL_DIR $true
try { $r = Dl-Precheck "http://127.0.0.1:$port/ok/UA-Reforged-pack-0.8.0-1of2.zip" 0 0 0 } finally { Deny-Write $script:DL_DIR $false }
if (-not $r -and $script:PC_LOCAL -eq 1 -and $script:PC_NET -eq 0 -and $script:PC_WHY -eq $script:WHY_PERM) { Ok "link check that cannot write its small files: this computer's trouble, not the connection" } else { Bad "link check temporary files ($r, local $($script:PC_LOCAL), net $($script:PC_NET), $($script:PC_WHY))" (L) }
# a checked part whose mark cannot be written (a folder stands in its place): local, the part stays, nothing escapes
Reset-Sup; Links-Load; [void][IO.Directory]::CreateDirectory("$($script:PACK_DL)\UA-Reforged-pack-0.8.0-1of2.zip.ok")
$rc = 'threw'; try { $rc = Pack-Get } catch { $rc = "threw: $($_.Exception.Message)" }
$l = L
if ($rc -eq 1 -and $l.Contains('broken (local)') -and [IO.File]::Exists("$($script:PACK_DL)\UA-Reforged-pack-0.8.0-1of2.zip")) { Ok 'pack part checked but its mark cannot be written: local notice, the part stays, the launcher goes on' } else { Bad "pack .ok write ($rc)" $l }
# pack setup that cannot make a link folder (a file stands where the folder goes): local, the part stays
$pk = "$T\mkp2\reforge-pack"; [void][IO.Directory]::CreateDirectory("$pk\hd-models"); [IO.File]::WriteAllText("$pk\hd-models\a.txt", 'm'); [IO.File]::WriteAllText("$pk\install-links.sh", "#!/bin/sh`n")
[IO.File]::WriteAllText("$pk\sub", 'a file where a folder goes'); [IO.File]::WriteAllText("$pk\LINKS.tsv", "sub/b.txt`thd-models/a.txt`t$(Sha-Of "$pk\hd-models\a.txt")`n")
$P3 = "$srvDir\UA-Reforged-pack-0.8.2-1of1.zip"; Zip-Dir $pk $P3
[IO.File]::WriteAllText("$T\links-lnw.json", '{"pack_url": "http://127.0.0.1:' + $port + '/ok/", "pack_parts": [{"name": "UA-Reforged-pack-0.8.2-1of1.zip", "bytes": ' + (New-Object IO.FileInfo($P3)).Length + ', "sha256": "' + (Sha-Of $P3) + '"}]}')
$env:UA_LINKS_FILE = "$T\links-lnw.json"; Reset-Sup; Links-Load
$rc = 'threw'; try { $rc = Pack-Get } catch { $rc = "threw: $($_.Exception.Message)" }
$l = L
if ($rc -eq 1 -and $l.Contains('broken (local)') -and -not $l.Contains('did not check out') -and [IO.File]::Exists("$($script:PACK_DL)\UA-Reforged-pack-0.8.2-1of1.zip")) { Ok 'pack setup that cannot write a link folder: local notice, the checked part stays (the game starts, 1998 look)' } else { Bad "pack setup write failure ($rc)" $l }
# an error nobody planned for inside the pack flow: the pack notice, the launcher goes on
${function:Pack-Download-Real} = ${function:Pack-Download}; function Pack-Download { throw 'test: something unexpected' }
Fresh; $rc = 'threw'; try { $rc = Pack-Get } catch { $rc = "threw: $($_.Exception.Message)" }
${function:Pack-Download} = ${function:Pack-Download-Real}
if ($rc -eq 1 -and (Has 'test: something unexpected') -and (Has 'broken (unpack)')) { Ok 'an unexpected error in the pack flow ends in the pack notice; the launcher goes on' } else { Bad "pack flow guard ($rc)" (L) }
# the patch download stream: the partial file cannot be opened (locked) -> 23, curl stopped and reaped, local
$env:UA_LINKS_FILE = "$T\links-pack.json"; Reset-Sup; Links-Load
$script:DL_DIR = "$T\sc"; [void][IO.Directory]::CreateDirectory($script:DL_DIR); [void][IO.Directory]::CreateDirectory($script:DL_PARTS)
# (a folder where the partial file goes: the stream cannot open it)
$pp = "$($script:DL_PARTS)\UA-Reforged-pack-0.8.0-1of2.zip.part"; [void][IO.Directory]::CreateDirectory($pp)
$script:DL_STREAMCAP = $true
try { [void](Dl-Precheck "http://127.0.0.1:$port/ok/UA-Reforged-pack-0.8.0-1of2.zip" 0 0 $B1); $rc = Dl-Fetch "http://127.0.0.1:$port/ok/UA-Reforged-pack-0.8.0-1of2.zip" "$($script:DL_DIR)\UA-Reforged-pack-0.8.0-1of2.zip" $B1 (Sha-Of $P1) }
finally { $script:DL_STREAMCAP = $false; Remove-Tree $pp }
$curls = @(Get-CimInstance Win32_Process -Filter "Name = 'curl.exe'" | Where-Object { $_.CommandLine -and $_.CommandLine.Contains("127.0.0.1:$port") })
if ($rc -eq 1 -and $script:DL_LOCAL -eq 1 -and $curls.Count -eq 0 -and (Has 'the file could not be written')) { Ok 'pack update stream: a file that cannot be opened -> curl stopped and reaped, this computer''s trouble, the normal failure path' } else { Bad "stream guard (rc $rc, local $($script:DL_LOCAL), curls $($curls.Count))" (L) }
# a zip that cannot be read (locked) is not called damaged: unknown, kept
$z = "$T\lockedzip.zip"; Copy-Item $P1 $z; $hold = [IO.File]::Open($z, 'Open', 'ReadWrite', 'None')
$script:ZIP_HR = 0; $script:ZIP_DENIED = $false
try { $zc = Zip-Ok $z; $uw = Unpack-Why "$T\unp3" $z } finally { $hold.Dispose() }
$zb = Zip-Ok "$T\bad.zip"
if ($zc -eq 'unknown' -and $uw -eq 'unknown' -and $zb -eq 'bad') { Ok 'zip check: a zip that cannot be read is unknown (kept), only a positively bad zip is damaged' } else { Bad "zip check: $zc / $uw / $zb" }
Remove-Item Env:UA_LINKS_FILE -ErrorAction SilentlyContinue

# links.json late (3 s): the early notice leaves the read running; the pack update check gets it; the notice comes late
Remove-Item Env:UA_LINKS_FILE -ErrorAction SilentlyContinue
[IO.File]::WriteAllText("$srvDir\links.json", '{"latest": {"windows": {"version": "0.8.7", "url": "https://uareforged.pages.dev/downloads/"}}}')
[IO.File]::AppendAllText($script:DL_CONF, "app_version`t0.8.6`n")
$env:UA_LINKS_URL = "http://127.0.0.1:$port/slow3/links.json"; $env:UA_UPDATE_AUTO = 'later'
Fresh; $script:LINKS_DONE = $false; $script:LINKS_PRE = $null; $script:LINKS_SLOW = $false; $script:UPDATE_LATER = $false
Links-Prefetch $false; $t0 = [DateTime]::UtcNow
Update-Check 'early'; $early = ([DateTime]::UtcNow - $t0).TotalSeconds; $alive = ($script:LINKS_PRE -and -not $script:LINKS_PRE.HasExited)
Start-Sleep -Milliseconds 1500
$got = Links-WaitShort 'pack patch'; if (-not $script:LINKS_DONE) { Links-Load }
Update-CheckLate
$l = L
if ($alive -and $early -lt 2.6 -and $got -and $l.Contains('links.json is not in yet; asked again later') -and $l.Contains('update check: 0.8.7 is out (this app 0.8.6)') -and -not $l.Contains('slow to answer')) {
    Ok ("links.json late: the early notice waited {0:N1} s and left the read running; the pack check got it; the notice came late" -f $early)
} else { Bad "late links.json (alive $alive, early $early s, got $got)" $l }
Remove-Item Env:UA_LINKS_URL, Env:UA_UPDATE_AUTO
$txt = [IO.File]::ReadAllText($script:DL_CONF) -replace '(?m)^app_version\t.*\r?\n', ''; [IO.File]::WriteAllText($script:DL_CONF, $txt)
Remove-Item Env:UA_LINKS_ALLOW_LOCAL, Env:UA_PACK_NOUI, Env:UA_NOTICE_AUTO -ErrorAction SilentlyContinue

# the setup dialog and the folder fallback, in their own process (Setup-First ends the launcher on Quit)
function Child([string]$name, [string]$code, $envs) {
    $sup = "$T\sup-$name"; [void][IO.Directory]::CreateDirectory($sup)
    $head = @"
`$ErrorActionPreference = 'Stop'; Add-Type -AssemblyName System.Windows.Forms, System.Drawing, System.IO.Compression, System.IO.Compression.FileSystem
`$script:HERE = '$T\app'; `$script:SUPPORT = '$sup'; `$script:LOG = '$sup\launcher.log'; `$script:INST = '$T'; `$script:ICON = `$null; `$script:PACK = '$sup\reforge-pack'
. '$T\app\downloads.ps1'
function Ask([string]`$text, [string]`$default, [string[]]`$buttons) { Log ('NOTICE [' + (`$text -replace '\s+', ' ') + '] buttons [' + (`$buttons -join '|') + ']'); return '' }
function Ask-Ex { Log ('DIALOG [' + `$args[0] + '] buttons [' + (`$args[3] -join '|') + ']'); return @{ Button = [string]`$env:DLG_ANSWER; Check = `$true; Index = 0 } }
function Open-Help([string]`$url) { Log "HELP `$url" }
function Q-UsbSeen { return `$false }
function Stats-Error { }
"@
    [IO.File]::WriteAllText("$T\child-$name.ps1", $head + $code)
    $psi = New-Object System.Diagnostics.ProcessStartInfo
    $psi.FileName = Join-Path $env:SystemRoot 'System32\WindowsPowerShell\v1.0\powershell.exe'
    $psi.Arguments = "-NoProfile -NonInteractive -ExecutionPolicy Bypass -File `"$T\child-$name.ps1`""
    $psi.UseShellExecute = $false; $psi.CreateNoWindow = $true
    $psi.EnvironmentVariables['UA_LINKS_FILE'] = "$T\links.json"
    foreach ($k in $envs.Keys) { $psi.EnvironmentVariables[$k] = [string]$envs[$k] }
    $pr = [System.Diagnostics.Process]::Start($psi); [void]$pr.WaitForExit(120000)
    if ([IO.File]::Exists("$sup\launcher.log")) { return [IO.File]::ReadAllText("$sup\launcher.log") } return ''
}
$l = Child 'dialog' 'Setup-First; Log "SETUP_DONE=$($script:SETUP_DONE)"' @{ DLG_ANSWER = 'Quit' }
if ($l.Contains('DIALOG [Get Urban Assault and play] buttons [Download and play|I already have the game|Meta Quest...|Quit]') -and $l.Contains('stopped at the first-launch choice')) { Ok 'setup dialog: Download and play, the quiet Meta Quest... route, Quit' } else { Bad 'setup dialog buttons' $l }
[void][IO.Directory]::CreateDirectory("$T\fakegame\DATA"); [void][IO.Directory]::CreateDirectory("$T\fakegame\LEVELS")
$fb = @'
function Setup-Run([string]$k, [bool]$w) { if ($k -eq 'get') { Log 'SETUP_RUN get: the link is broken, Choose a folder instead'; return 3 }; Log "SETUP_RUN $k"; return 0 }
function Game-Pick { $script:GAME = 'FAKEGAME'; Log 'PICKED'; return $true }
${function:Setup-Space-Real} = ${function:Setup-Space}
function Setup-Space([string]$kind, [bool]$withPack) { if ($kind -eq 'get') { $script:SETUP_PACK = $withPack; Log 'SPACE get ok'; return $true }; return (Setup-Space-Real $kind $withPack) }
Setup-First; Log "SETUP_DONE=$($script:SETUP_DONE)"
'@
$l = Child 'fbquit' ($fb.Replace('FAKEGAME', "$T\fakegame")) @{ UA_SETUP_AUTO = 'everything'; UA_TEST_FREE_BYTES = '1000'; UA_SPACE_AUTO = 'quit' }
if ($l.Contains('SPACE get ok') -and $l.Contains('PICKED') -and $l.Contains('stopped at the disk-space notice') -and -not $l.Contains('SETUP_DONE=True') -and -not $l.Contains('SETUP_RUN folder')) {
    Ok 'broken link -> Choose a folder -> Quit at the disk-space notice: stops, no game'
} else { Bad 'folder fallback Quit' $l }

# an install folder: the launcher scripts, this build's version, and an engine that exits at once
function New-Inst([string]$name, [bool]$engine) {
    $i = "$T\$name"; [void][IO.Directory]::CreateDirectory("$i\launcher"); [void][IO.Directory]::CreateDirectory("$i\engine\res"); [void][IO.Directory]::CreateDirectory("$i\engine\fonts")
    foreach ($f in $launcherScripts) { Copy-Item (Join-Path $Launcher $f) "$i\launcher\" }
    $txt = [IO.File]::ReadAllText($DLTXT) -replace '(?m)^app_version\t.*\r?\n', ''
    [IO.File]::WriteAllText("$i\launcher\downloads.txt", $txt + "app_version`t0.8.6`n")
    if ($engine) { Copy-Item (Join-Path $env:SystemRoot 'System32\whoami.exe') "$i\engine\UA-Reforged-engine.exe" }
    return $i
}
# Run-Launcher <inst> <data dir> <links json> <env hashtable>: UA-Reforged.ps1 in its own process; returns the exit code
function Run-Launcher([string]$inst, [string]$data, [string]$links, $envs) {
    [IO.File]::WriteAllText("$T\links-run.json", $links)
    $psi = New-Object System.Diagnostics.ProcessStartInfo
    $psi.FileName = Join-Path $env:SystemRoot 'System32\WindowsPowerShell\v1.0\powershell.exe'
    $psi.Arguments = "-NoProfile -NonInteractive -ExecutionPolicy Bypass -File `"$inst\launcher\UA-Reforged.ps1`""
    $psi.UseShellExecute = $false; $psi.CreateNoWindow = $true
    foreach ($k in @('UA_DATA_DIR', 'UA_LINKS_FILE', 'UA_LINKS_ALLOW_LOCAL', 'UA_PACK_NOUI', 'UA_QUEST_USB', 'UA_NOTICE_AUTO', 'UA_UPDATE_AUTO', 'UA_STATS_AUTO', 'UA_DIALOG_SNAP', 'UA_SETUP_AUTO', 'UA_PLAY_AUTO')) { [void]$psi.EnvironmentVariables.Remove($k) }
    $psi.EnvironmentVariables['UA_DATA_DIR'] = $data; $psi.EnvironmentVariables['UA_LINKS_FILE'] = "$T\links-run.json"
    $psi.EnvironmentVariables['UA_LINKS_ALLOW_LOCAL'] = '1'; $psi.EnvironmentVariables['UA_PACK_NOUI'] = '1'; $psi.EnvironmentVariables['UA_QUEST_USB'] = '0'
    foreach ($k in $envs.Keys) { $psi.EnvironmentVariables[$k] = [string]$envs[$k] }
    # The separate firewall_test.ps1 exercises the offer with a stand-in.
    $psi.EnvironmentVariables['UA_FIREWALL_OFF'] = '1'
    $pr = [System.Diagnostics.Process]::Start($psi)
    if (-not $pr.WaitForExit(180000)) { try { $pr.Kill() } catch { }; return 999 }
    return $pr.ExitCode
}
function LogOf([string]$data) { $f = "$data\launcher.log"; if ([IO.File]::Exists($f)) { return [IO.File]::ReadAllText($f) } return '' }

# 1. the game file is missing: the Windows Security restore steps, not a bare failure
$i1 = New-Inst 'inst-noengine' $false
$rc = Run-Launcher $i1 "$T\data1" '{}' @{ UA_NOTICE_AUTO = 'later' }
$l = LogOf "$T\data1"
if ($rc -eq 1 -and $l.Contains('the game file is missing') -and $l.Contains('Protection history') -and $l.Contains('Actions > Restore')) { Ok 'game file missing: the launcher shows the Windows Security restore steps' } else { Bad "game file missing (exit $rc)" $l }
# 2. the game file is there but cannot be read (as when Windows Security holds it): the same steps
$i2 = New-Inst 'inst-blocked' $true
$hold = [IO.File]::Open("$i2\engine\UA-Reforged-engine.exe", 'Open', 'ReadWrite', 'None')
try { $rc = Run-Launcher $i2 "$T\data2" '{}' @{ UA_NOTICE_AUTO = 'later' } } finally { $hold.Dispose() }
$l = LogOf "$T\data2"
if ($rc -eq 1 -and $l.Contains('the game file is blocked') -and $l.Contains('Protection history')) { Ok 'game file blocked: the same restore steps' } else { Bad "game file blocked (exit $rc)" $l }

# 3. a fresh start: Download and play (the snap answers the default), game + pack, stats, straight into the game
$i3 = New-Inst 'inst' $true
$links = '{"game_url": "http://127.0.0.1:' + $port + '/ok/game.zip", "game_min_bytes": 1000000, "pack_url": "http://127.0.0.1:' + $port + '/ok/", "pack_parts": [{"name": "UA-Reforged-pack-0.8.0-1of1.zip", "bytes": ' + $pb + ', "sha256": "' + $ps + '"}]'
$snap1 = if ($Snap) { "$Snap\1-fresh" } else { "$T\snap1" }; [void][IO.Directory]::CreateDirectory($snap1)
$rc = Run-Launcher $i3 "$T\data3" ($links + '}') @{ UA_DIALOG_SNAP = $snap1; UA_NOTICE_AUTO = 'later' }
$l = LogOf "$T\data3"
if ($rc -eq 0 -and $l.Contains('setup: chose [Download and play], pack 1, quest button 0') -and $l.Contains('setup: disk space ok') -and $l.Contains('get the game: installed') -and
    $l.Contains('reforge pack: installed') -and $l.Contains('launcher: skipped (first start after the setup)') -and -not $l.Contains('launcher: chose') -and $l.Contains('engine exit 0')) {
    Ok 'fresh start: one setup dialog, both downloads, then straight into the game (no launcher click)'
} else { Bad "fresh start (exit $rc)" $l }
if (@(Get-ChildItem $snap1 -Filter *.png).Count -ge 1) { Ok "fresh start: the setup dialog drawn ($(@(Get-ChildItem $snap1 -Filter *.png).Count) PNG)" } else { Bad 'fresh start: no dialog PNG' }
# 4. the next start: the new-version notice before the launcher, then the launcher (Play)
$snap2 = if ($Snap) { "$Snap\2-second" } else { "$T\snap2" }; [void][IO.Directory]::CreateDirectory($snap2)
[IO.File]::WriteAllText("$T\data3\launcher.log", '')
$rc = Run-Launcher $i3 "$T\data3" ($links + ', "latest": {"windows": {"version": "0.8.7", "url": "https://uareforged.pages.dev/downloads/"}}}') @{ UA_DIALOG_SNAP = $snap2; UA_UPDATE_AUTO = 'later'; UA_NOTICE_AUTO = 'later' }
$l = LogOf "$T\data3"
$u = $l.IndexOf('update check: 0.8.7 is out'); $c = $l.IndexOf('launcher: chose [Play]')
if ($rc -eq 0 -and $u -ge 0 -and $c -gt $u -and -not $l.Contains('setup: chose') -and $l.Contains('engine exit 0')) { Ok 'second start: no setup question, the new-version notice before the launcher, then Play' } else { Bad "second start (exit $rc)" $l }
# 5. an existing install (a game folder and a 0.8.5 stats answer, as an update leaves them): never asked to set up again
[void][IO.Directory]::CreateDirectory("$T\data5"); [IO.File]::WriteAllText("$T\data5\game-folder.txt", (Get-Content "$T\data3\game-folder.txt" -Raw))
[IO.File]::WriteAllText("$T\data5\usage-stats.txt", "answer = no`n")
$rc = Run-Launcher $i3 "$T\data5" ($links + '}') @{ UA_PLAY_AUTO = 'play'; UA_NOTICE_AUTO = 'later'; UA_PACK_AUTO = 'no' }
$l = LogOf "$T\data5"
if ($rc -eq 0 -and -not $l.Contains('setup:') -and $l.Contains('launcher: test answer play') -and -not $l.Contains('usage stats: answer')) { Ok 'existing install: no setup and no stats question again; the launcher as before' } else { Bad "existing install (exit $rc)" $l }

$srv = $null
try { Remove-Item -LiteralPath $T -Recurse -Force } catch { }
Write-Output "launcher_text_test (windows): $($script:PASS) passed, $($script:FAIL) failed"
if ($script:FAIL -gt 0) { exit 1 }
exit 0
