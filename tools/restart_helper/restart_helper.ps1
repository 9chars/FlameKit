# restart_helper.ps1: FlameKit's restart helper (started by restart_watch.cmd; leave its window open).
#
# Whenever a file restart.request appears in this folder, it does what the file asks, logs every step to restart.log
# and writes the result to restart.done ("ok <text>" or "failed <text>"). The request is one word, nothing else is
# ever run from it:
#   client  close the game client (like Alt+F4) and start it again through Steam
#   server  close the game client, have the server save its world, stop it and start it again, then start the client
#   both    the same as server
#   keygen  make FlameKit's release signing key once (ECDSA P-256) in this Windows user's key store, not exportable:
#           the private key never leaves this PC. Its public key goes to signing\public_key.txt (hex, BCRYPT_ECCPUBLIC_BLOB),
#           which the DLL carries (web_update.hpp) to check updates with
#   sign    sign signing\update.txt with that key (SHA-256, ECDSA P-256): the signature (64 bytes, hex) goes to
#           signing\update.sig, which is published next to the channel's update.txt
#   build   build FlameKit's DLL: ..\flamekit_native\build.cmd, its output in build.log and its result code in build.done
#   buildprobe   the same for ..\flamekit_server_probe (a test mod for the local server)
#           there (the same as build_watch.cmd, which is no longer needed)
#   installold, installnew  (0.15.124, the release packages) a test install into a scratch folder, never the game:
#           installtest\game (a fake dedicated server folder: an empty enshrouded_server.exe, so no save backup is made)
#           gets installtest\old\install.ps1 (the old FlameKit package) or installtest\new\install.ps1 (the new one),
#           -NoDesktopShortcut; the output goes to installtest\old.log or installtest\new.log
#   serverstop   (2026-11-22, owner 20:10 "yes test the fresh map") close the client, save and stop the server, and
#           leave both stopped (for work on the world files while nothing runs)
#   serverstart  start the server, wait until its world is loaded and 5 s more (owner 2026-12-02 12:09: was 30 s), then start the client
#   logs    (2026-11-22, owner 19:35 "yes read the logs") only fetch the production server's logs into
#           ..\production_stable_logs (upload.ps1 -LogsOnly, as the nightly fetch): nothing is uploaded, whatever the
#           outbox holds
#   publicinstall  (2026-12-13, owner 12:53 "can you setup the new production server first?") make the public server's
#           folder (public_server_folder) and copy the game's server files into it from the test server's folder: only
#           the game's own files (enshrouded_server.exe, .kfc, .dat, the Steam DLLs), never a world, log, setting or
#           mod. Run again after a game update to bring the public server's game files up to date (it must be stopped).
#   show    show both servers' console windows (they are also shown at each start), without taking the keyboard
#   firewall  log (read only) Windows Firewall's inbound rules for both servers' exes and their UDP ports, and the network profile
#   status  log whether each server runs and how (window title, responding, memory, CPU time)
#   publicstart, publicstop, publicrestart  start / save and stop / both, the public server only (players on it are
#           dropped when it stops; it saves first, the same way as the test server)
#   stop    stop this helper
# Whenever a file chime.request appears, it plays a chime: Claude is done and waits for the owner.
#
# Stopping the server: Ctrl+C cannot be sent to it reliably from another program, so FlameKit on the server saves the
# world on request (features/server_save.lua: save_now.request -> emf.request_save -> save_now.done). With the game
# client closed (no player connected), the server process is ended only once a save file newer than the request
# exists; without one within 90 s nothing is stopped and the request fails. The game client is never ended by force.
# The places are in restart_paths.txt next to this file (on this PC only; never in the public repository):
#   server_folder = <the local dedicated server's folder>
#   public_server_folder = <the public server's folder> (2026-12-13; optional)
#   client_start_url = steam://connect/127.0.0.1:<the test server's query port>
#   game_app_id = 1203620
#   chime_sound = <a .wav file>          (optional; default C:\Windows\Media\Alarm01.wav, else chimes.wav)
# When this file changes, the helper exits with code 10 and restart_watch.cmd starts it again.
$ErrorActionPreference = 'Stop'
$here = Split-Path -Parent $MyInvocation.MyCommand.Path
Set-Location $here
$self = $MyInvocation.MyCommand.Path
$selfTime = (Get-Item $self).LastWriteTime
$request = Join-Path $here 'restart.request'
$doneFile = Join-Path $here 'restart.done'
$logFile = Join-Path $here 'restart.log'
$chimeRequest = Join-Path $here 'chime.request'

function Log([string]$text) {
    $line = '{0:yyyy-MM-dd HH:mm:ss} {1}' -f (Get-Date), $text
    Write-Host $line
    Add-Content -Path $logFile -Value $line -Encoding UTF8
}

$cfg = @{}
$cfgFile = Join-Path $here 'restart_paths.txt'
if (Test-Path $cfgFile) {
    foreach ($l in Get-Content $cfgFile) { if ($l -match '^\s*(\w+)\s*=\s*(.+?)\s*$') { $cfg[$matches[1]] = $matches[2] } }
}
$serverDir = $cfg['server_folder']
$appId = if ($cfg['game_app_id']) { $cfg['game_app_id'] } else { '1203620' }
# (owner 2026-11-18 07:56: "that command did work") the client starts through Steam's server connect, which opens the
# game with the test server's session ready to join; restart_paths.txt client_start_url overrides it
$clientUrl = if ($cfg['client_start_url']) { $cfg['client_start_url'] } else { 'steam://connect/127.0.0.1:15637' }
$chimeSound = if ($cfg['chime_sound']) { $cfg['chime_sound'] } elseif (Test-Path (Join-Path $env:WINDIR 'Media\Alarm01.wav')) { Join-Path $env:WINDIR 'Media\Alarm01.wav' } else { Join-Path $env:WINDIR 'Media\chimes.wav' }

# The game's own window: the process also has FlameKit's overlay window (class FlameKitOverlay), which ignores a
# close, so the close goes to the game's largest visible window of another class.
Add-Type @"
using System;
using System.Text;
using System.Runtime.InteropServices;
public static class FkWindows {
    delegate bool EnumProc(IntPtr h, IntPtr l);
    [DllImport("user32.dll")] static extern bool EnumWindows(EnumProc f, IntPtr l);
    [DllImport("user32.dll")] static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
    [DllImport("user32.dll")] static extern bool IsWindowVisible(IntPtr h);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] static extern int GetClassName(IntPtr h, StringBuilder s, int n);
    [DllImport("user32.dll")] static extern bool GetWindowRect(IntPtr h, out RECT r);
    [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h, uint msg, IntPtr w, IntPtr l);
    [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr h, int cmd);
    struct RECT { public int L, T, R, B; }
    public static IntPtr GameWindow(uint pid) {
        IntPtr best = IntPtr.Zero;
        long bestArea = -1;
        EnumWindows((h, l) => {
            uint p;
            GetWindowThreadProcessId(h, out p);
            if (p != pid || !IsWindowVisible(h)) return true;
            var c = new StringBuilder(256);
            GetClassName(h, c, 256);
            if (c.ToString() == "FlameKitOverlay") return true;
            RECT r;
            GetWindowRect(h, out r);
            long area = (long)(r.R - r.L) * (r.B - r.T);
            if (area > bestArea) { bestArea = area; best = h; }
            return true;
        }, IntPtr.Zero);
        return best;
    }
}
"@
# (2026-12-13) a server: its folder and its files. Two run on this PC (the test server and the public one), so each is
# told apart by its process's own path, never by the process name alone.
function Server-Of([string]$dir, [string]$label) {
    if (-not $dir) { return $null }
    return @{
        label = $label; dir = $dir
        exe = Join-Path $dir 'enshrouded_server.exe'
        emfLog = Join-Path $dir 'emf\emf_core.log'
        saveDir = Join-Path $dir 'savegame'
        modDir = Join-Path $dir 'emf\mods\flamekit'
    }
}
$test = Server-Of $serverDir 'server'
$public = Server-Of $cfg['public_server_folder'] 'public server'
$serverExe = if ($test) { $test.exe } else { $null }

function Chime {
    try {
        if (Test-Path $chimeSound) {
            $player = New-Object System.Media.SoundPlayer $chimeSound
            $player.PlaySync()
        } else {
            [System.Media.SystemSounds]::Exclamation.Play()
        }
    } catch {
        [System.Media.SystemSounds]::Exclamation.Play()
    }
}

function Newest-Save($srv) {
    if (-not $srv -or -not (Test-Path $srv.saveDir)) { return $null }
    Get-ChildItem -Path $srv.saveDir -File -Recurse -ErrorAction SilentlyContinue | Sort-Object LastWriteTime -Descending | Select-Object -First 1
}

# The running process of server $srv (by its exe's path), or $null.
function Server-Process($srv) {
    $want = [System.IO.Path]::GetFullPath($srv.exe)
    foreach ($p in @(Get-Process -Name 'enshrouded_server' -ErrorAction SilentlyContinue)) {
        $path = $null
        try { $path = $p.Path } catch { }
        if ($path -and ([System.IO.Path]::GetFullPath($path) -ieq $want)) { return $p }
    }
    return $null
}

function Close-Client {
    $p = Get-Process -Name 'enshrouded' -ErrorAction SilentlyContinue | Select-Object -First 1
    if (-not $p) { Log 'client: not running'; return $true }
    Log "client: closing (process $($p.Id)), the same as Alt+F4"
    $win = [FkWindows]::GameWindow([uint32]$p.Id)
    if ($win -eq [IntPtr]::Zero) { Log 'client: FAILED: its window was not found'; return $false }
    [FkWindows]::PostMessage($win, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero) | Out-Null  # WM_CLOSE
    if (-not $p.WaitForExit(90000)) { Log 'client: FAILED: still running after 90 s (left running)'; return $false }
    Log 'client: closed'
    Start-Sleep -Seconds 3  # Steam notes the game ended before it is started again
    return $true
}

function Wait-ForServer {
    Log 'server: waiting 5 s for it to finish coming up before the client starts'
    Start-Sleep -Seconds 5
    return $true
}

function Start-Client {
    # (2026-12-13) twice in a row Steam did not start the game the first time after a server restart, and a second
    # start a moment later worked at once: so after 60 s without the game it is asked once more
    for ($try = 1; $try -le 2; $try++) {
        Log "client: starting through Steam ($clientUrl)$(if ($try -gt 1) { ', again' })"
        Start-Process $clientUrl
        $wait = if ($try -eq 1) { 30 } else { 60 }
        for ($i = 0; $i -lt $wait; $i++) {
            Start-Sleep -Seconds 2
            $p = Get-Process -Name 'enshrouded' -ErrorAction SilentlyContinue | Select-Object -First 1
            if ($p) { Log "client: running (process $($p.Id))"; return $true }
        }
        Log "client: not started after $($wait * 2) s"
    }
    Log 'client: FAILED: the game did not start (asked twice)'
    return $false
}

# (2026-12-13) Shows process $p's console window in its normal size without making it the active window (SW_SHOWNOACTIVATE);
# false while it has no window yet.
function Show-Window($p, [string]$label) {
    try { $p.Refresh() } catch { return $false }
    $h = $p.MainWindowHandle
    if ($h -eq [IntPtr]::Zero) { return $false }
    [FkWindows]::ShowWindow($h, 4) | Out-Null
    Log "${label}: console window shown"
    return $true
}

# (2026-12-13) what a process is doing, for the log: its window title and whether it answers.
function Process-State($p) {
    try {
        $p.Refresh()
        return "window '$($p.MainWindowTitle)', $(if ($p.Responding) { 'responding' } else { 'NOT responding' }), $([int]($p.WorkingSet64 / 1MB)) MB, $([int]$p.TotalProcessorTime.TotalSeconds) s CPU"
    } catch { return 'unknown' }
}

# Saves and stops server $srv (default: the test server). The test server only stops with the game client closed (the
# owner's game is on it); the public server's players are dropped.
function Stop-Server($srv = $test) {
    $L = $srv.label
    $p = Server-Process $srv
    if (-not $p) { Log "${L}: not running"; return $true }
    if ($srv.label -eq $test.label -and (Get-Process -Name 'enshrouded' -ErrorAction SilentlyContinue)) { Log "${L}: FAILED: the game client still runs (left the server running)"; return $false }
    # (2026-12-13) a server whose world never loaded (its emf_core.log, new at each start, has no "world loaded") has
    # nothing to save: it is ended at once (the public server hung once at its second start, before its world)
    if (-not ((Test-Path $srv.emfLog) -and (Select-String -Path $srv.emfLog -Pattern 'world loaded' -SimpleMatch -Quiet))) {
        Log "${L}: its world never loaded (nothing to save); ending the server process $($p.Id)"
        Stop-Process -Id $p.Id -Force
        if (-not $p.WaitForExit(30000)) { Log "${L}: FAILED: still running 30 s after it was ended"; return $false }
        Log "${L}: stopped"
        return $true
    }
    $number = [string][DateTimeOffset]::Now.ToUnixTimeSeconds()
    $asked = Get-Date
    $before = Newest-Save $srv
    Log "${L}: asking FlameKit on the server to save the world (request $number); newest save before: $(if ($before) { '{0} {1:HH:mm:ss}' -f $before.Name, $before.LastWriteTime } else { 'none found' })"
    Set-Content -Path (Join-Path $srv.modDir 'save_now.request') -Value $number -Encoding ASCII -NoNewline
    $answered = $false
    for ($i = 0; $i -lt 45; $i++) {
        Start-Sleep -Seconds 2
        $doneNow = Join-Path $srv.modDir 'save_now.done'
        if (-not $answered -and (Test-Path $doneNow) -and ((Get-Content $doneNow -Raw) -as [string]).Trim() -eq $number) {
            $answered = $true
            Log "${L}: FlameKit on the server asked the game to save"
        }
        $now = Newest-Save $srv
        if ($now -and $now.LastWriteTime -gt $asked) {
            Log ("${L}: world saved ({0} {1:HH:mm:ss}); ending the server process" -f $now.Name, $now.LastWriteTime)
            Start-Sleep -Seconds 2  # the save files are closed
            Stop-Process -Id $p.Id -Force
            if (-not $p.WaitForExit(30000)) { Log "${L}: FAILED: still running 30 s after it was ended"; return $false }
            Log "${L}: stopped"
            return $true
        }
    }
    Log "${L}: FAILED: no new save within 90 s ($(if ($answered) { 'FlameKit answered' } else { 'FlameKit did not answer: is FlameKit on it?' })); the server was left running"
    return $false
}

# Starts server $srv (default: the test server) and waits for "world loaded" in its emf_core.log.
function Start-Server($srv = $test) {
    $L = $srv.label
    if (-not $srv -or -not (Test-Path $srv.exe)) { Log "${L}: FAILED: enshrouded_server.exe not found (restart_paths.txt)"; return $false }
    if (Server-Process $srv) { Log "${L}: FAILED: already running"; return $false }
    $started = Get-Date
    # (2026-12-13, owner 14:54 "make the dedicated server windows physically visible on my screen so I can see the console
    # running") it starts minimized (so it does not take the keyboard from the game) and its console window is then
    # shown without being made the active window
    Log "${L}: starting (its console window is shown, the game keeps the keyboard)"
    $proc = Start-Process -FilePath $srv.exe -WorkingDirectory $srv.dir -WindowStyle Minimized -PassThru
    $shown = $false
    for ($i = 0; $i -lt 150; $i++) {
        Start-Sleep -Seconds 2
        if ($proc.HasExited) { Log "${L}: FAILED: the server process ended by itself before its world loaded (exit code $($proc.ExitCode))"; return $false }
        if (-not $shown) { $shown = Show-Window $proc $L }
        if ((Test-Path $srv.emfLog) -and (Get-Item $srv.emfLog).LastWriteTime -gt $started) {
            if (Select-String -Path $srv.emfLog -Pattern 'world loaded' -SimpleMatch -Quiet) { Log "${L}: world loaded"; return $true }
        }
    }
    Log "${L}: FAILED: no ""world loaded"" in emf_core.log within 5 minutes (process $($proc.Id) left running: $(Process-State $proc))"
    return $false
}

# (2026-12-13) The public server's game files from the test server's folder (see publicinstall at the top). Only the
# game's own files at the top of the folder; nothing else is copied, nothing in the public folder is removed.
function Public-Install {
    if (-not $public) { Log 'publicinstall: FAILED: no public_server_folder in restart_paths.txt'; return $false }
    if (Server-Process $public) { Log 'publicinstall: FAILED: the public server is running (stop it first)'; return $false }
    if (-not (Test-Path $test.exe)) { Log 'publicinstall: FAILED: the test server''s files are not there'; return $false }
    if (-not (Test-Path $public.dir)) { New-Item -ItemType Directory -Path $public.dir | Out-Null; Log "publicinstall: made $($public.dir)" }
    $n = 0
    foreach ($f in Get-ChildItem -Path $test.dir -File) {
        $x = $f.Extension.ToLowerInvariant()
        $game = ($f.Name -ieq 'enshrouded_server.exe') -or ($f.Name -like 'enshrouded_server.kfc*') -or ($f.Name -like 'enshrouded_server_*.dat') -or
                ($f.Name -ieq 'steam_appid.txt') -or ($f.Name -ieq 'enshrouded_server_readme.txt') -or
                ($x -eq '.dll' -and $f.Name -notlike 'dinput8*')
        if (-not $game) { continue }
        $to = Join-Path $public.dir $f.Name
        if ((Test-Path $to) -and (Get-Item $to).Length -eq $f.Length -and (Get-Item $to).LastWriteTime -eq $f.LastWriteTime) { continue }
        Copy-Item -Path $f.FullName -Destination $to -Force
        $n++
    }
    Log "publicinstall: $n game file(s) copied into $($public.dir)"
    return $true
}

function Build([string]$folder = 'flamekit_native') {
    # (2026-11-17) 'buildprobe' builds ..\flamekit_server_probe (a test mod for the local server) the same way
    $dir = Join-Path (Split-Path -Parent $here) $folder
    if (-not (Test-Path (Join-Path $dir 'build.cmd'))) { Log "build: FAILED: build.cmd not found in $dir"; return $false }
    $doneB = Join-Path $dir 'build.done'
    if (Test-Path $doneB) { Remove-Item $doneB }
    Log "build: building $folder"
    # Not Start-Process -Wait: that also waits for the compiler's helper (mspdbsrv.exe), which stays running for minutes
    $p = Start-Process -FilePath 'cmd.exe' -ArgumentList '/c', 'call build.cmd > build.log 2>&1' -WorkingDirectory $dir -WindowStyle Hidden -PassThru
    if (-not $p.WaitForExit(600000)) { Log 'build: FAILED: not done after 10 minutes'; return $false }
    Set-Content -Path $doneB -Value $p.ExitCode -Encoding ASCII
    Log "build: $(if ($p.ExitCode -eq 0) { 'OK' } else { "FAILED with code $($p.ExitCode) (see build.log)" })"
    return $p.ExitCode -eq 0
}

$keyName = 'FlameKit release signing'
$signDir = Join-Path $here 'signing'

function Release-Key([bool]$create) {
    if ([System.Security.Cryptography.CngKey]::Exists($keyName)) { return [System.Security.Cryptography.CngKey]::Open($keyName) }
    if (-not $create) { return $null }
    $p = New-Object System.Security.Cryptography.CngKeyCreationParameters
    $p.ExportPolicy = [System.Security.Cryptography.CngExportPolicies]::None
    $p.KeyUsage = [System.Security.Cryptography.CngKeyUsages]::Signing
    Log 'keygen: making the release signing key (ECDSA P-256, in this user''s key store, not exportable)'
    return [System.Security.Cryptography.CngKey]::Create([System.Security.Cryptography.CngAlgorithm]::ECDsaP256, $keyName, $p)
}

function Keygen {
    $k = Release-Key $true
    if (-not (Test-Path $signDir)) { New-Item -ItemType Directory -Path $signDir | Out-Null }
    $blob = $k.Export([System.Security.Cryptography.CngKeyBlobFormat]::EccPublicBlob)
    Set-Content -Path (Join-Path $signDir 'public_key.txt') -Value (($blob | ForEach-Object { $_.ToString('x2') }) -join '') -Encoding ASCII -NoNewline
    Log "keygen: public key written to signing\public_key.txt ($($blob.Length) bytes)"
    return $true
}

function Sign {
    $k = Release-Key $false
    if (-not $k) { Log 'sign: FAILED: there is no release signing key yet (request keygen first)'; return $false }
    $file = Join-Path $signDir 'update.txt'
    if (-not (Test-Path $file)) { Log 'sign: FAILED: signing\update.txt is missing'; return $false }
    $ecdsa = New-Object System.Security.Cryptography.ECDsaCng($k)
    $ecdsa.HashAlgorithm = [System.Security.Cryptography.CngAlgorithm]::Sha256
    $sig = $ecdsa.SignData([System.IO.File]::ReadAllBytes($file))
    Set-Content -Path (Join-Path $signDir 'update.sig') -Value (($sig | ForEach-Object { $_.ToString('x2') }) -join '') -Encoding ASCII -NoNewline
    Log "sign: signing\update.txt signed ($($sig.Length) bytes)"
    return $true
}

function Install-Test([string]$which) {
    $t = Join-Path $here 'installtest'
    $game = Join-Path $t 'game'
    $script = Join-Path $t "$which\install.ps1"
    if (-not (Test-Path (Join-Path $game 'enshrouded_server.exe'))) { Log "install${which}: FAILED: installtest\game\enshrouded_server.exe is missing"; return $false }
    if (-not (Test-Path $script)) { Log "install${which}: FAILED: installtest\$which\install.ps1 is missing"; return $false }
    $out = Join-Path $t "$which.log"
    Log "install${which}: installtest\$which\install.ps1 into installtest\game"
    & powershell -NoProfile -ExecutionPolicy Bypass -File $script -Game $game -NoDesktopShortcut *> $out
    $code = $LASTEXITCODE
    Log "install${which}: exit code $code (installtest\$which.log)"
    return $code -eq 0
}

# (owner, 2026-11-15: "I'm going to give you direct access to upload to the production FTP folder") 'upload' runs the
# FTP tool's own upload.ps1 (<work folder>\release\FlameKit FTP tool): it uploads the outbox to the production server's
# FlameKit folder, mod.json last, and fetches the server's logs into outbox\server_log. The password stays encrypted in
# that folder (DPAPI, this Windows user): this helper only starts the script and logs what it prints, never the password.
function Upload([switch]$List, [switch]$LogsOnly) {
    $tool = Join-Path (Split-Path -Parent $here) 'release\FlameKit FTP tool\upload.ps1'
    if (-not (Test-Path $tool)) { Log "upload: FAILED: $tool not found"; return $false }
    Log 'upload: starting the FTP tool'
    $args2 = @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', $tool)
    if ($List) { $args2 += '-List' }
    if ($LogsOnly) { $args2 += '-LogsOnly' }
    $out = & powershell @args2 2>&1
    $code = $LASTEXITCODE
    foreach ($line in $out) { Log "upload: $line" }
    if ($code -ne 0) { Log "upload: FAILED (exit code $code)"; return $false }
    return $true
}

function Finish([bool]$ok, [string]$text) {
    Set-Content -Path $doneFile -Value ("{0} {1}" -f $(if ($ok) { 'ok' } else { 'failed' }), $text) -Encoding UTF8
    Log "done: $(if ($ok) { 'ok' } else { 'FAILED' }): $text"
}

Log "restart helper started; server folder: $(if ($serverDir) { if (Test-Path $serverExe) { 'found' } else { 'enshrouded_server.exe NOT found' } } else { 'not set' }); public server folder: $(if ($public) { if (Test-Path $public.exe) { 'found' } else { 'no server files yet' } } else { 'not set' }); game app id $appId; chime: $(if (Test-Path $chimeSound) { Split-Path $chimeSound -Leaf } else { 'Windows exclamation sound' })"
# (owner, 2026-11-15) every night at 3:55 (this PC's time; G-Portal restarts the production server at about 4:10, and
# emf_core.log starts anew then) the production logs are fetched, nothing uploaded. Needs this PC on and this window open.
$nightlyDone = ''
while ($true) {
    $now = Get-Date
    if ($now.Hour -eq 3 -and $now.Minute -ge 55 -and $nightlyDone -ne $now.ToString('yyyy-MM-dd')) {
        $nightlyDone = $now.ToString('yyyy-MM-dd')
        Log 'nightly: fetching the production logs before the server restart'
        try { $null = Upload -LogsOnly } catch { Log "nightly: error: $($_.Exception.Message)" }
    }
    if (Test-Path $chimeRequest) {
        Remove-Item $chimeRequest
        Log 'chime: Claude waits for you'
        Chime
    }
    if (Test-Path $request) {
        $what = ((Get-Content $request -Raw) -as [string]).Trim().ToLowerInvariant()
        Remove-Item $request
        if (Test-Path $doneFile) { Remove-Item $doneFile }
        Log "request: $what"
        try {
            switch ($what) {
                'client' { $ok = (Close-Client) -and (Start-Client); Finish $ok 'client restart' }
                { $_ -eq 'server' -or $_ -eq 'both' } {
                    # (owner 2026-11-18 09:23/09:25) the client loads faster now than the server comes up: wait 30 s after
                    # "world loaded" before starting the client
                    $ok = (Close-Client) -and (Stop-Server) -and (Start-Server) -and (Wait-ForServer) -and (Start-Client)
                    Finish $ok 'client and server restart'
                }
                'build' { $ok = Build; Finish $ok 'build' }
                'buildprobe' { $ok = Build 'flamekit_server_probe'; Finish $ok 'buildprobe' }
                'keygen' { $ok = Keygen; Finish $ok 'keygen' }
                'sign' { $ok = Sign; Finish $ok 'sign' }
                'installold' { $ok = Install-Test 'old'; Finish $ok 'installold' }
                'installnew' { $ok = Install-Test 'new'; Finish $ok 'installnew' }
                'upload' { $ok = Upload; Finish $ok 'upload' }
                'ftplist' { $ok = Upload -List; Finish $ok 'ftplist' }
                'logs' { $ok = Upload -LogsOnly; Finish $ok 'logs' }
                'serverstop' { $ok = (Close-Client) -and (Stop-Server); Finish $ok 'client and server stopped' }
                'serverstart' { $ok = (Start-Server) -and (Wait-ForServer) -and (Start-Client); Finish $ok 'server and client started' }
                'show' {
                    $any = $false
                    foreach ($srv in @($test, $public)) { if ($srv) { $p = Server-Process $srv; if ($p) { if (Show-Window $p $srv.label) { $any = $true } else { Log "$($srv.label): no console window found" } } } }
                    Finish $any 'show'
                }
                'firewall' {
                    # (2026-12-13, owner 15:11 "not sure it's working") read only: Windows Firewall's inbound rules for each
                    # server's exe (and for its ports), enabled or not, allow or block, which profiles
                    foreach ($srv in @($test, $public)) {
                        if (-not $srv) { continue }
                        $exe = [System.IO.Path]::GetFullPath($srv.exe)
                        $n = 0
                        foreach ($f in @(Get-NetFirewallApplicationFilter -ErrorAction SilentlyContinue | Where-Object { $_.Program -and ([Environment]::ExpandEnvironmentVariables($_.Program) -ieq $exe) })) {
                            foreach ($r in @($f | Get-NetFirewallRule -ErrorAction SilentlyContinue)) {
                                $pf = $r | Get-NetFirewallPortFilter -ErrorAction SilentlyContinue
                                Log "firewall: $($srv.label): rule '$($r.DisplayName)' $($r.Direction) $($r.Action) enabled $($r.Enabled) profiles $($r.Profile) protocol $($pf.Protocol) ports $($pf.LocalPort)"
                                $n++
                            }
                        }
                        if ($n -eq 0) { Log "firewall: $($srv.label): NO rule names $exe" }
                    }
                    foreach ($pf in @(Get-NetFirewallPortFilter -Protocol UDP -ErrorAction SilentlyContinue | Where-Object { $_.LocalPort -match '^(15636|15637|15646|15647)' })) {
                        $r = $pf | Get-NetFirewallRule -ErrorAction SilentlyContinue
                        Log "firewall: port rule '$($r.DisplayName)' $($r.Direction) $($r.Action) enabled $($r.Enabled) profiles $($r.Profile) UDP $($pf.LocalPort)"
                    }
                    foreach ($f in @(Get-NetFirewallApplicationFilter -ErrorAction SilentlyContinue | Where-Object { $_.Program -match 'enshrouded' })) {
                        foreach ($r in @($f | Get-NetFirewallRule -ErrorAction SilentlyContinue)) { Log "firewall: a rule for '$($f.Program)': '$($r.DisplayName)' $($r.Direction) $($r.Action) enabled $($r.Enabled) profiles $($r.Profile)" }
                    }
                    foreach ($fp in @(Get-NetFirewallProfile -ErrorAction SilentlyContinue)) { Log "firewall: profile $($fp.Name): on $($fp.Enabled), inbound by default $($fp.DefaultInboundAction)" }
                    $prof = (Get-NetConnectionProfile -ErrorAction SilentlyContinue | ForEach-Object { "$($_.InterfaceAlias)=$($_.NetworkCategory)" }) -join ', '
                    Log "firewall: network profile(s): $prof"
                    Finish $true 'firewall'
                }
                'status' {
                    foreach ($srv in @($test, $public)) { if ($srv) { $p = Server-Process $srv; Log "status: $($srv.label): $(if ($p) { "running, process $($p.Id), $(Process-State $p)" } else { 'not running' })" } }
                    Finish $true 'status'
                }
                'publicinstall' { $ok = Public-Install; Finish $ok 'public server files installed' }
                'publicstart' { $ok = $public -and (Start-Server $public); Finish $ok 'public server started' }
                'publicstop' { $ok = $public -and (Stop-Server $public); Finish $ok 'public server stopped' }
                'publicrestart' { $ok = $public -and (Stop-Server $public) -and (Start-Server $public); Finish $ok 'public server restarted' }
                'stop' { Finish $true 'helper stopped'; exit 0 }
                default { Finish $false "unknown request '$what' (only client, server, both, build, buildprobe, keygen, sign, installold, installnew, upload, ftplist, logs, serverstop, serverstart, show, status, firewall, publicinstall, publicstart, publicstop, publicrestart, stop)" }
            }
        } catch {
            Finish $false "error: $($_.Exception.Message)"
        }
    }
    if ((Get-Item $self).LastWriteTime -ne $selfTime) { Log 'restart helper: its script changed: starting again'; exit 10 }
    Start-Sleep -Seconds 2
}
