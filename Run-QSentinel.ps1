<#
.SYNOPSIS
    QSentinel - one-command build, deploy, learn, monitor and dashboard.       

.DESCRIPTION
    Automates every step that was previously run by hand in PowerShell:

      1. Sets the QNX SDP environment (QNX_TARGET, QNX_HOST, PATH, QS_*)
      2. Builds the target binaries with qcc/make (procmon, trace_config,
         rogue_attach, memhog, threadhog, sim_newproc)
      3. Deploys binaries + config/rules.json + sim/*.sh to
         /data/tmp/qs/ on the QNX target over SFTP (Paramiko)
      4. Verifies the deployment:  /data/tmp/qs/procmon --version
      5. Learns a baseline:        procmon --learn <seconds>
      6. Starts the monitor:       nohup procmon --monitor (background)
      7. Optional: trace_config and/or the S1-S4 simulators
      8. Runs the host tool:       qs_host.py --serve / --watch / --trace

    The target password is NEVER stored in this file. It is taken from
    the QS_TARGET_PASS environment variable, or you are prompted once.

.PARAMETER TargetHost
    QNX target IP/host. Default: $env:QS_TARGET_HOST, else 192.168.2.128.

.PARAMETER TargetUser
    SSH user on the target. Default: $env:QS_TARGET_USER, else "root".

.PARAMETER TargetPass
    SSH password. Default: $env:QS_TARGET_PASS, else you are prompted.

.PARAMETER LearnSeconds
    Duration of baseline learning on the target. Default: 10.

.PARAMETER HostMode
    What the host tool does at the end: Serve (dashboard, default),
    Watch (terminal alerts), Trace (parse .kev files) or None.

.PARAMETER SkipBuild
    Reuse the binaries already built in QNX-Hackathon\target.

.PARAMETER SkipDeploy
    Do not copy anything to the target (assumes a previous deploy).

.PARAMETER SkipLearn
    Reuse the baseline.json already on the target.

.PARAMETER BuildOnly
    Build only, then exit. No target connection is made.

.PARAMETER WithTrace
    Also run trace_config on the target after starting the monitor.

.PARAMETER WithSimulators
    After the monitor is up, trigger simulators S1-S4 (detached on the
    target) so P1/P2/P3/P4 alerts fire, then print alerts.jsonl.

.PARAMETER TargetPort
    SSH port on the target. Default: $env:QS_TARGET_PORT, else 22.
    (VMware/direct target = 22; QEMU user-mode forwarding = -QemuPort.)

.PARAMETER UseQemu
    Boot a QEMU-emulated QNX target instead of connecting to a
    VMware/physical target. QEMU is started with user-mode networking
    forwarding guest port 22 to 127.0.0.1:-QemuPort, the script waits
    for SSH, runs the normal pipeline against it, and stops QEMU when
    the script exits. Requires -QemuDisk and QEMU installed on the host
    (e.g. `winget install -e --id SoftwareFreedomConservancy.QEMU`). See qemu/README-qemu.md.

.PARAMETER QemuDisk
    Path to the QNX guest disk: a .qcow2 image, or a .vmdk (converted to
    .qemu.qcow2 next to it via qemu-img on first use). Never committed.

.PARAMETER NoFallback
    Strict mode: if QEMU bring-up fails, abort instead of falling back to
    the VMware/direct target.

.PARAMETER Tui
    Launch the interactive ASCII-only TUI (host/qs_tui.py) instead of the
    linear pipeline. Combine with -UseQemu to have the TUI try QEMU first.

.EXAMPLE
    .\Run-QSentinel.ps1 -UseQemu -QemuDisk .\qemu\qnx.qcow2

    VMware path is the default (no switch): build -> deploy to
    $TargetHost:22 -> learn -> monitor -> dashboard.

.EXAMPLE
    powershell -ExecutionPolicy Bypass -File .\Run-QSentinel.ps1

    Full run: build -> deploy -> learn (10 s) -> monitor -> dashboard
    at http://127.0.0.1:8765

.EXAMPLE
    .\Run-QSentinel.ps1 -HostMode Watch -WithSimulators

    Same, but prints alerts in the terminal instead of the dashboard
    and fires simulators S1-S4.

.EXAMPLE
    .\Run-QSentinel.ps1 -BuildOnly

    Just rebuild the target binaries.

.EXAMPLE
    $env:QS_TARGET_HOST="<target-ip>"; $env:QS_TARGET_USER="root"; $env:QS_TARGET_PASS="<your-target-password>"
    .\Run-QSentinel.ps1 -SkipBuild -SkipLearn -HostMode None

    No prompt (password from env), reuse build + baseline, and stop
    after starting the monitor instead of launching the dashboard.

.NOTES
    Stop the dashboard/watch with Ctrl+C. To stop the on-target monitor
    (QNX target has no pkill):
        ssh root@<target> "pidin | grep procmon | while read pid rest; do kill \$pid; done"
#>
#Requires -Version 5.1
[CmdletBinding()]
param(
    [string]$TargetHost = $(if ($env:QS_TARGET_HOST) { $env:QS_TARGET_HOST } else { "192.168.2.128" }),
    [string]$TargetUser = $(if ($env:QS_TARGET_USER) { $env:QS_TARGET_USER } else { "root" }),
    [string]$TargetPass = $env:QS_TARGET_PASS,
    [int]$TargetPort = $(if ($env:QS_TARGET_PORT) { [int]$env:QS_TARGET_PORT } else { 22 }),
    [int]$LearnSeconds = 10,
    [ValidateSet("Serve", "Watch", "Trace", "None")]
    [string]$HostMode = "Serve",
    [switch]$SkipBuild,
    [switch]$SkipDeploy,
    [switch]$SkipLearn,
    [switch]$BuildOnly,
    [switch]$WithTrace,
    [switch]$WithSimulators,
    [switch]$UseQemu,
    [string]$QemuDisk = "",
    [ValidateSet("ide", "virtio")]
    [string]$QemuDrive = "ide",
    [ValidateSet("e1000", "virtio-net-pci", "vmxnet3")]
    [string]$QemuNic = "e1000",
    [int]$QemuMemoryMB = 2048,
    [int]$QemuCpus = 2,
    [int]$QemuPort = 2222,
    [int]$QemuBootTimeoutSec = 240,
    [ValidateSet("tcg", "whpx")]
    [string]$QemuAccel = "tcg",
    [string]$QemuMachine = "pc-i440fx-8.2",
    [switch]$NoFallback,
    [switch]$Tui
)

$ErrorActionPreference = "Stop"

# ---------------------------------------------------------------- paths
# Works from BOTH layouts:
#   a) script in the SDP root, project in .\QNX-Hackathon\ (original dev setup)
#   b) script inside a fresh clone of this repo (on GitHub) - project is
#      the script's own folder, SDP is wherever it was installed/sourced.
if (Test-Path (Join-Path $PSScriptRoot "QNX-Hackathon\target")) {
    $SdpRoot     = $PSScriptRoot
    $ProjectRoot = Join-Path $SdpRoot "QNX-Hackathon"
} else {
    $ProjectRoot = $PSScriptRoot
    $SdpRoot     = Split-Path $PSScriptRoot -Parent
}
$TargetBuildDir= Join-Path $ProjectRoot "target"
$ConfigDir     = Join-Path $ProjectRoot "config"
$SimDir        = Join-Path $ProjectRoot "sim"
$HostDir       = Join-Path $ProjectRoot "host"
$QnxHost       = Join-Path $SdpRoot "host\win64\x86_64"
$QnxTarget     = Join-Path $SdpRoot "target\qnx"
$TracePrinter  = Join-Path $QnxHost "usr\bin\traceprinter.exe"
$RemoteDir     = "/data/tmp/qs"
$Binaries      = @("procmon", "trace_config", "rogue_attach", "memhog", "threadhog")

function Step([string]$Title) {
    Write-Host ""
    Write-Host "=== $Title ===" -ForegroundColor Cyan
}

function Resolve-TargetPass {
    if (-not $TargetPass) {
        $secure = Read-Host -Prompt "Target password for $TargetUser@$TargetHost (input hidden)" -AsSecureString
        $TargetPass = [System.Net.NetworkCredential]::new("", $secure).Password
    }
    # Host tool + remote helper read the password from the environment.
    $env:QS_TARGET_PASS = $TargetPass
}

$script:QemuProcess = $null
function Stop-QemuTarget {
    if ($script:QemuProcess -and -not $script:QemuProcess.HasExited) {
        Write-Host "Stopping QEMU target (PID $($script:QemuProcess.Id))..."
        Stop-Process -Id $script:QemuProcess.Id -Force -ErrorAction SilentlyContinue
    }
    $script:QemuProcess = $null
}

# ------------------------------------------------- 1. SDP environment
Step "1/8  QNX SDP environment"
# Only point the env at the conventional SDP layout when it actually
# exists there; otherwise keep whatever the sourced SDP env provided.
if (Test-Path $QnxTarget) {
    $env:QNX_TARGET = $QnxTarget.Replace('\', '/')
    $env:MAKEFLAGS  = "-I$($env:QNX_TARGET)/usr/include"
}
if (Test-Path $QnxHost) {
    $env:QNX_HOST = $QnxHost.Replace('\', '/')
    $env:PATH     = "$QnxHost\usr\bin;$SdpRoot\host\common\bin;$env:PATH"
}
$env:QS_TARGET_HOST = $TargetHost
$env:QS_TARGET_PORT = "$TargetPort"
$env:QS_TARGET_USER = $TargetUser
if ($env:QS_TARGET_PASS) { $TargetPass = $env:QS_TARGET_PASS }
if (Test-Path $TracePrinter) { $env:QS_TRACEPRINTER = $TracePrinter }
Write-Host "QNX_TARGET = $env:QNX_TARGET"
Write-Host "QNX_HOST   = $env:QNX_HOST"
Write-Host "Target     = $TargetUser@${TargetHost}:$TargetPort$(if ($UseQemu) { '  (QEMU, started below)' })"
Write-Host "Project    = $ProjectRoot"

foreach ($tool in @("qcc", "make")) {
    if (-not (Get-Command $tool -ErrorAction SilentlyContinue)) {
        throw "$tool not found. Source the QNX SDP 8.0 environment first (run qnxsdp-env.bat from your SDP install in cmd), or add <SDP>\host\win64\x86_64\usr\bin to PATH."
    }
}
if (-not (Get-Command python -ErrorAction SilentlyContinue)) {
    throw "python not found in PATH (needed for the Paramiko deploy helper and qs_host.py)."
}
python -c "import paramiko" 2>$null
if ($LASTEXITCODE -ne 0) { throw "Python package 'paramiko' is not installed: pip install paramiko" }

# Interactive TUI: hands control to host/qs_tui.py. The TUI owns any QEMU
# process it starts; this PowerShell path does not boot QEMU in TUI mode.
if ($Tui) {
    if ($UseQemu) { $env:QS_QEMU_ENABLED = "1" }
    Step "Launching interactive QSentinel TUI (ASCII, no emojis)"
    & python (Join-Path $HostDir "qs_tui.py")
    if ($LASTEXITCODE -ne 0) { throw "qs_tui.py exited with code $LASTEXITCODE" }
    return
}

# ------------------------------------------- remote helper (Paramiko)
# Written to %TEMP% at runtime; reads QS_TARGET_* from the environment,
# so no host, user or password is ever stored in this script or in the repo.
$HelperDir  = Join-Path ([IO.Path]::GetTempPath()) "qsentinel-run"
New-Item -ItemType Directory -Force -Path $HelperDir | Out-Null
$HelperPy   = Join-Path $HelperDir "qs_remote.py"
$HelperCode = @'
import os, sys, paramiko
import socket

def connect():
    passwd = os.environ["QS_TARGET_PASS"]
    user = os.environ.get("QS_TARGET_USER", "root")
    host = os.environ["QS_TARGET_HOST"]
    port = int(os.environ.get("QS_TARGET_PORT", "22"))
    
    def kbdint_handler(title, instructions, prompt_list):
        return [passwd for _ in prompt_list]
    
    # Create socket and transport directly to control auth
    sock = socket.create_connection((host, port), timeout=15)
    transport = paramiko.Transport(sock)
    transport.set_keepalive(30)
    transport.start_client()
    
    # Try password auth first
    try:
        transport.auth_password(user, passwd)
    except paramiko.ssh_exception.BadAuthenticationType:
        # Password not allowed, try keyboard-interactive
        transport.auth_interactive(user, kbdint_handler)
    except paramiko.ssh_exception.AuthenticationException:
        # Wrong password, try keyboard-interactive as fallback
        transport.auth_interactive(user, kbdint_handler)
    
    # Wrap in SSHClient for convenience
    c = paramiko.SSHClient()
    c._transport = transport
    return c

mode = sys.argv[1]
if mode == "run":
    client = connect()
    try:
        _in, out, err = client.exec_command(sys.argv[2], timeout=None, get_pty=False)
        text_out = out.read().decode(errors="replace")
        text_err = err.read().decode(errors="replace")
        rc = out.channel.recv_exit_status()
        sys.stdout.write(text_out)
        sys.stderr.write(text_err)
        sys.exit(rc if rc >= 0 else 1)
    finally:
        client.close()
elif mode == "put":
    client = connect()
    try:
        sftp = client.open_sftp()
        sftp.put(sys.argv[2], sys.argv[3])
        print("PUT %s -> %s" % (sys.argv[2], sys.argv[3]))
        sftp.close()
    finally:
        client.close()
elif mode == "get":
    client = connect()
    try:
        sftp = client.open_sftp()
        sftp.get(sys.argv[2], sys.argv[3])
        print("GET %s -> %s" % (sys.argv[2], sys.argv[3]))
        sftp.close()
    finally:
        client.close()
else:
    sys.exit("unknown mode: " + mode)
'@
Set-Content -Path $HelperPy -Value $HelperCode -Encoding ASCII

function Invoke-Target {
    param([Parameter(Mandatory=$true)][string]$Command,
          [switch]$IgnoreExitCode)
    & python $HelperPy run $Command
    if (($LASTEXITCODE -ne 0) -and -not $IgnoreExitCode) {
        throw "Remote command failed (exit $LASTEXITCODE): $Command"
    }
}
function Send-ToTarget {
    param([Parameter(Mandatory=$true)][string]$LocalPath,
          [Parameter(Mandatory=$true)][string]$RemotePath)
    & python $HelperPy put $LocalPath $RemotePath
    if ($LASTEXITCODE -ne 0) { throw "SFTP upload failed: $LocalPath -> $RemotePath" }
}

# ------------------------------------------------------- 2. build
if ($SkipBuild) {
    Step "2/8  Build (skipped with -SkipBuild)"
} else {
    Step "2/8  Build target binaries (qcc)"
    Push-Location $TargetBuildDir
    try {
        & make clean
        if ($LASTEXITCODE -ne 0) { throw "make clean failed" }
        & make all
        if ($LASTEXITCODE -ne 0) { throw "make all failed" }
        # S1 helper (not in the Makefile): argv[0]-renaming simulator launcher
        if (Test-Path (Join-Path $TargetBuildDir "src\sim_newproc.c")) {
            & qcc -Wall -Wextra -O2 -std=c11 -D_POSIX_C_SOURCE=200809L -o sim_newproc src/sim_newproc.c
            if ($LASTEXITCODE -ne 0) { throw "qcc sim_newproc failed" }
            $Binaries += "sim_newproc"
        }
    } finally { Pop-Location }
    foreach ($b in $Binaries) {
        $bin = Join-Path $TargetBuildDir $b
        if (-not (Test-Path $bin)) { throw "Expected binary missing after build: $bin" }
        Write-Host "built: $bin"
    }
}

if ($BuildOnly) {
    Step "BuildOnly requested - done"
    Write-Host "Binaries are in $TargetBuildDir"
    return
}

# ------------------------------------------------------- QEMU target (optional)
# Everything from here to EOF runs inside try/finally so a QEMU guest is
# always stopped on exit (normal end, -HostMode None's `return`, errors).
# Without -UseQemu this is exactly the original VMware/direct-IP flow:
# connect to $TargetHost:$TargetPort (default 22).
try {
# Save the VMware/direct endpoint before the QEMU block mutates it, so a
# failed QEMU boot can fall back cleanly (no obstruction to the pipeline).
$VmTargetHost = $TargetHost
$VmTargetPort = $TargetPort
$UsingVmFallback = $false

if ($UseQemu) {
 try {
    Step "QEMU target (booting emulated QNX guest)"
    $QemuExe = (Get-Command qemu-system-x86_64 -ErrorAction SilentlyContinue).Source
    if (-not $QemuExe) {
        foreach ($candidate in @("C:\Program Files\qemu\qemu-system-x86_64.exe", "$env:LOCALAPPDATA\Programs\QEMU\qemu-system-x86_64.exe")) {
            if (Test-Path $candidate) { $QemuExe = $candidate; break }
        }
    }
    if (-not $QemuExe) {
        throw "qemu-system-x86_64 not found. Install QEMU first: winget install -e --id SoftwareFreedomConservancy.QEMU (see qemu/README-qemu.md)."
    }
    if (-not $QemuDisk) {
        throw "-UseQemu requires -QemuDisk <path to a .qcow2 (or .vmdk) QNX guest disk>. See qemu/README-qemu.md."
    }
    $QemuDisk = (Resolve-Path $QemuDisk).Path
    $EffectiveDisk = $QemuDisk
    $DiskExt = [IO.Path]::GetExtension($QemuDisk).ToLowerInvariant()
    if ($DiskExt -eq ".vmdk") {
        # Convert once (cached next to the source, reconverted if source is newer)
        $EffectiveDisk = [IO.Path]::ChangeExtension($QemuDisk, "qemu.qcow2")
        $needsConvert = -not (Test-Path $EffectiveDisk) -or ((Get-Item $QemuDisk).LastWriteTime -gt (Get-Item $EffectiveDisk).LastWriteTime)
        if ($needsConvert) {
            $QemuImg = (Get-Command qemu-img -ErrorAction SilentlyContinue).Source
            if (-not $QemuImg) {
                $sibling = Join-Path (Split-Path $QemuExe -Parent) "qemu-img.exe"
                if (Test-Path $sibling) { $QemuImg = $sibling }
            }
            if (-not $QemuImg) { throw "qemu-img not found (needed to convert .vmdk -> .qcow2). It ships with QEMU, next to qemu-system-x86_64.exe." }
            Write-Host "Converting $QemuDisk -> $EffectiveDisk (qemu-img, one-off)..."
            & $QemuImg convert -O qcow2 $QemuDisk $EffectiveDisk
            if ($LASTEXITCODE -ne 0) { throw "qemu-img convert failed (exit $LASTEXITCODE)" }
        } else {
            Write-Host "Reusing converted disk: $EffectiveDisk"
        }
    } elseif ($DiskExt -ne ".qcow2") {
        throw "-QemuDisk must be a .qcow2 or .vmdk image (got '$QemuDisk'). Convert with: qemu-img convert -O qcow2 <src> <dst.qcow2>"
    }

    # Guest SSH (port 22 inside the guest) is forwarded to 127.0.0.1:$QemuPort.
    $TargetHost = "127.0.0.1"
    $TargetPort = $QemuPort
    $env:QS_TARGET_HOST = $TargetHost
    $env:QS_TARGET_PORT = "$TargetPort"

    $SerialLog = Join-Path $HelperDir "qemu-serial.log"
    $DriveSpec = "file=$EffectiveDisk,format=qcow2,if=$QemuDrive"
    if ($DriveSpec -match '\s') { $DriveSpec = '"' + $DriveSpec + '"' }
    $SerialSpec = "file:$SerialLog"
    if ($SerialSpec -match '\s') { $SerialSpec = '"' + $SerialSpec + '"' }
    $NicSpec = switch ($QemuNic) {
        "e1000"          { "e1000,netdev=net0" }
        "virtio-net-pci" { "virtio-net-pci,netdev=net0" }
        # vmxnet3: matches images built for VMware (io-sock -d vmx) - QEMU emulates it
        "vmxnet3"        { "vmxnet3,netdev=net0" }
    }
    $QemuArgs = @("-machine", $QemuMachine,
                 "-accel", "$QemuAccel", "-m", "$QemuMemoryMB", "-smp", "$QemuCpus",
                 "-drive", $DriveSpec,
                 "-netdev", "user,id=net0,hostfwd=tcp::${QemuPort}-:22",
                 "-device", $NicSpec,
                 "-display", "none", "-serial", $SerialSpec)
    Write-Host "Starting: $QemuExe $($QemuArgs -join ' ')"
    $QemuErrLog = Join-Path $HelperDir "qemu-stderr.log"
    $script:QemuProcess = Start-Process -FilePath $QemuExe -ArgumentList $QemuArgs -PassThru -NoNewWindow -RedirectStandardError $QemuErrLog -RedirectStandardOutput (Join-Path $HelperDir "qemu-stdout.log")
    Write-Host "QEMU PID $($script:QemuProcess.Id); serial log: $SerialLog; stderr log: $QemuErrLog"

    # NOTE: a bare TCP connect succeeds immediately (QEMU user-net listens
    # before the guest boots), so readiness = receiving a real SSH banner.
    Write-Host "Waiting up to ${QemuBootTimeoutSec}s for guest SSH banner on 127.0.0.1:$QemuPort..."
    $ready = $false
    $deadline = (Get-Date).AddSeconds($QemuBootTimeoutSec)
    while (-not $ready -and (Get-Date) -lt $deadline) {
        if ($script:QemuProcess.HasExited) {
            $errTail = (Get-Content $QemuErrLog -Tail 5 -ErrorAction SilentlyContinue) -join ' '
            throw "QEMU exited early (code $($script:QemuProcess.ExitCode)). Serial log: $SerialLog; stderr: $errTail"
        }
        $tcp = $null
        try {
            $tcp = [System.Net.Sockets.TcpClient]::new()
            $tcp.Connect("127.0.0.1", $QemuPort)
            $tcp.ReceiveTimeout = 3000
            $stream = $tcp.GetStream()
            $buf = New-Object byte[] 64
            $n = $stream.Read($buf, 0, $buf.Length)
            if ($n -gt 0) {
                $banner = [Text.Encoding]::ASCII.GetString($buf, 0, $n)
                if ($banner.StartsWith("SSH-")) { $ready = $true }
            }
            if (-not $ready) { Start-Sleep -Seconds 2 }
        } catch {
            Start-Sleep -Seconds 2
        } finally {
            if ($tcp) { $tcp.Close() }
        }
    }
    if (-not $ready) {
        throw "SSH on 127.0.0.1:$QemuPort not ready within ${QemuBootTimeoutSec}s. Check the serial log above - the guest image may lack the storage/NIC driver for drive='$QemuDrive' nic='$QemuNic' (try -QemuDrive virtio -QemuNic virtio-net-pci, or vice versa)."
    }
    Write-Host "QEMU guest SSH is up (127.0.0.1:$QemuPort -> guest :22)."
 } catch {
    Stop-QemuTarget
    if ($NoFallback) { throw }
    # Plain ASCII warning: QEMU must never obstruct the working pipeline.
    Write-Host ""
    Write-Host "+--------------------------------------------------------------+" -ForegroundColor Yellow
    Write-Host "| QEMU target unavailable - falling back to VMware/direct.     |" -ForegroundColor Yellow
    Write-Host "| reason: $(($_.Exception.Message -replace '[^\x20-\x7E]', ' ').Substring(0, [Math]::Min(50, ($_.Exception.Message -replace '[^\x20-\x7E]', ' ').Length)))" -ForegroundColor Yellow
    Write-Host "+--------------------------------------------------------------+" -ForegroundColor Yellow
    $TargetHost = $VmTargetHost
    $TargetPort = $VmTargetPort
    $env:QS_TARGET_HOST = $TargetHost
    $env:QS_TARGET_PORT = "$TargetPort"
    $UsingVmFallback = $true
    Write-Host "Continuing against $TargetUser@${TargetHost}:$TargetPort"
 }
}

# ------------------------------------------------------- 3. deploy
Resolve-TargetPass
if ($SkipDeploy) {
    Step "3/8  Deploy (skipped with -SkipDeploy)"
} else {
    Step "3/8  Deploy to $TargetUser@$TargetHost`:$RemoteDir"
    # A running procmon cannot be overwritten (text busy) - stop it first.
    # (The QNX target has no pkill; kill by pid from pidin output.)
    Invoke-Target 'pidin | grep procmon | while read pid rest; do kill $pid 2>/dev/null; done; sleep 1; echo OLD_PROCMON_STOPPED' -IgnoreExitCode
    # Kill leftover simulators from previous runs (sleep 300 / memhog):
    # they would pollute the baseline and hog the P1/P4 cooldown slots.
    Invoke-Target 'pidin | grep sim_s | while read pid rest; do kill $pid 2>/dev/null; done; pidin | grep memhog | while read pid rest; do kill $pid 2>/dev/null; done; echo OLD_SIMS_STOPPED' -IgnoreExitCode
    Invoke-Target "mkdir -p $RemoteDir/trace $RemoteDir/sim"

    foreach ($b in $Binaries) {
        $local = Join-Path $TargetBuildDir $b
        if (Test-Path $local) { Send-ToTarget $local "$RemoteDir/$b" }
        else { Write-Warning "Not built, skipping: $b" }
    }
    foreach ($cfg in @("rules.json", "allowlist.json")) {
        $local = Join-Path $ConfigDir $cfg
        if (Test-Path $local) { Send-ToTarget $local "$RemoteDir/$cfg" }
        else { Write-Warning "Config not found, skipping: $local" }
    }
    foreach ($sh in (Get-ChildItem (Join-Path $SimDir "*.sh"))) {
        Send-ToTarget $sh.FullName "$RemoteDir/sim/$($sh.Name)"
    }
    Invoke-Target "chmod +x $RemoteDir/procmon $RemoteDir/trace_config $RemoteDir/rogue_attach $RemoteDir/memhog $RemoteDir/threadhog $RemoteDir/sim_newproc $RemoteDir/sim/*.sh 2>/dev/null; echo DEPLOY_OK" -IgnoreExitCode
}

# ------------------------------------------------------- 4. verify
Step "4/8  Verify on target"
Invoke-Target "$RemoteDir/procmon --version"

# ------------------------------------------------------- 5. learn
if ($SkipLearn) {
    Step "5/8  Learn baseline (skipped with -SkipLearn)"
} else {
    Step "5/8  Learn baseline ($LearnSeconds s)"
    Invoke-Target "$RemoteDir/procmon --learn $LearnSeconds"
}

# ------------------------------------------------------- 6. monitor
Step "6/8  Start procmon --monitor (background on target)"
# Stop any old monitor first (no pkill on QNX - kill by pid via pidin).
Invoke-Target 'pidin | grep procmon | while read pid rest; do kill $pid 2>/dev/null; done; sleep 1; nohup /data/tmp/qs/procmon --monitor > /tmp/procmon.log 2>&1 & echo MONITOR_PID=$!'
Start-Sleep -Seconds 3
Write-Host "--- /tmp/procmon.log ---"
Invoke-Target "cat /tmp/procmon.log; echo ---; /proc/boot/pidin | grep procmon; echo ---; head -5 $RemoteDir/latest.json" -IgnoreExitCode
Write-Host "(If latest.json above is stale, the monitor crashed - see docs/evidence.md.)"

if ($WithTrace) {
    Step "6b   Start trace_config (kernel trace setup)"
    Invoke-Target "$RemoteDir/trace_config" -IgnoreExitCode
}

# ------------------------------------------------------- 7. simulators
if ($WithSimulators) {
    Step "7/8  Fire simulators S1, S4, S2 (detached on target)"
    # Rules P1/P4 have a 30 s cooldown (config/rules.json): back-to-back
    # simulators would suppress each other's alerts. Space them out.
    # S1: sleep from a unique dir -> P1 NEW_PROCESS.
    # S4: sleep from /data/tmp/qs/sim/... -> P4 SUSPECT_PATH.
    # S2: memhog allocates in steps          -> P2 MEM_GROWTH.
    $simWait = 35
    Write-Host "Waiting ${simWait}s for the monitor's own P1/P4 cooldown to expire..."
    Start-Sleep -Seconds $simWait
    Invoke-Target "$RemoteDir/sim/s1_new_process.sh > /tmp/sim_s1.log 2>&1 & echo S1_STARTED" -IgnoreExitCode
    Start-Sleep -Seconds 4
    # Stop S1 now: a still-running simulator re-alerts on every cooldown
    # expiry and would starve the next simulator's alerts.
    Invoke-Target 'pidin | grep sim_s1 | while read pid rest; do kill $pid 2>/dev/null; done; echo S1_STOPPED' -IgnoreExitCode
    Write-Host "Waiting ${simWait}s (P1/P4 cooldown) before S4..."
    Start-Sleep -Seconds $simWait
    Invoke-Target "$RemoteDir/sim/s4_run_from_tmp.sh > /tmp/sim_s4.log 2>&1 & echo S4_STARTED" -IgnoreExitCode
    Start-Sleep -Seconds 4
    Invoke-Target 'pidin | grep sim_s4 | while read pid rest; do kill $pid 2>/dev/null; done; echo S4_STOPPED' -IgnoreExitCode
    Write-Host "Waiting ${simWait}s (P4 cooldown) before S2..."
    Start-Sleep -Seconds $simWait
    Invoke-Target "$RemoteDir/memhog --max-mb 100 --step-mb 10 --hold-sec 20 > /tmp/sim_s2.log 2>&1 & echo S2_STARTED" -IgnoreExitCode
    Start-Sleep -Seconds 8
    Write-Host "--- $RemoteDir/alerts.jsonl (tail) ---"
    Invoke-Target "tail -20 $RemoteDir/alerts.jsonl" -IgnoreExitCode
    Write-Host "--- simulator logs (on target: /tmp/sim_s1.log /tmp/sim_s4.log /tmp/sim_s2.log) ---"
} else {
    Step "7/8  Simulators (skipped - pass -WithSimulators to fire S1/S2/S4)"
}

# ------------------------------------------------------- 8. host tool
if ($HostMode -eq "None") {
    Step "8/8  Host tool (skipped with -HostMode None)"
    Write-Host "Monitor is running on the target. Next, by hand:"
    Write-Host "  python $HostDir\qs_host.py --serve     # dashboard http://127.0.0.1:8765"
    Write-Host "  python $HostDir\qs_host.py --watch     # terminal alerts"
    return
}

Step "8/8  Host tool: qs_host.py $(switch ($HostMode) { 'Serve' {'--serve'} 'Watch' {'--watch'} 'Trace' {'--trace'} })  (Ctrl+C to stop)"
if ($HostMode -eq "Serve") { Write-Host "Dashboard: http://127.0.0.1:8765" }
Push-Location $HostDir
try {
    switch ($HostMode) {
        "Serve" { python qs_host.py --serve }
        "Watch" { python qs_host.py --watch }
        "Trace" { python qs_host.py --trace }
    }
    if ($LASTEXITCODE -ne 0) { throw "qs_host.py exited with code $LASTEXITCODE" }
} finally { Pop-Location }
} finally {
    Stop-QemuTarget
}
