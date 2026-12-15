# QSentinel — Behavioral Breach Tracker for QNX 8.0

> **Hackathon Category:** Automotive & Mobility  
> **QNX Version:** 8.0.0  
> **Target:** x86_64 QNX 8.0 VM on VMware  
> **Toolchain:** QNX SDP 8.0, `qcc` (GCC 12.2.0)

## One-Paragraph Pitch

QSentinel is a live behavioral intrusion detection system for QNX Neutrino RTOS. A lightweight C monitor on the target polls `/proc` every second, applies explainable rules (new process, memory growth, thread spikes, execution from writable paths), and streams alerts over SFTP to a host-side dashboard. An optional second path uses the instrumented kernel (`procnto-smp-instr`) and `tracelogger` to capture SAT kernel events (process creation, PATH_ATTACH, UNREG_EVENT, MAPNAME) for corroborated detection. Harmless simulators prove each rule fires.

## How QSentinel Uses QNX

| QNX Feature | Files / Calls | Purpose |
|-------------|---------------|---------|
| `/proc` devctl | `target/src/procmon.c` — `DCMD_PROC_INFO`, `DCMD_PROC_ASINFO`, `DCMD_PROC_TIDSTATUS` | Process enumeration, memory, threads |
| Instrumented kernel | `procnto-smp-instr` (boot image) | Enables SAT event tracing |
| `tracelogger` | `target/src/trace_config.c` + daemon | Captures kernel event stream to `.kev` |
| `traceprinter` | `host/qs_host.py --trace` + `traceprinter.exe` | Parses trace to JSON events |
| SAT event classes | PROCESS (PROCCREATE_NAME), SEC (PATH_ATTACH, ABLE, PERM_TEST, UNREG_EVENT), SYSTEM (MMAP, MAPNAME) | Kernel-level behavioral signals |
| `qcc` cross-compile | `target/Makefile` | Builds all target binaries for x86_64 |

## Prerequisites — What You Need

This repo contains **source code only**. The QNX toolchain and the QNX
target are **not** in the repo (QNX SDP is licensed and large) — you must
provide both yourself.

### 1. Host machine (where you clone, build, and run the dashboard)

- **Windows 10/11 64-bit** (developed and tested on Windows; the
  automation script is PowerShell 5.1+ / 7).
- **Git** — to clone this repo.
- **Python 3.10+** (tested with 3.14) plus the `paramiko` package:

  ```powershell
  python -m pip install paramiko
  ```

- Network access to the target (same LAN/VPN; TCP port 22 must be reachable).

### 2. QNX Software Development Platform (SDP) 8.0 on the host

Required to build the target binaries — it provides `qcc` (GCC 12.2.0),
`make`, and `traceprinter.exe`.

- Get it from QNX (qnx.com) or your hackathon/QNX kit; the default install
  layout is `<SDP-root>\host\win64\x86_64\` and `<SDP-root>\target\qnx\`.
- Before building, source the SDP environment in a `cmd` prompt:

  ```bat
  <SDP-root>\qnxsdp-env.bat
  ```

  This sets `QNX_TARGET`, `QNX_HOST`, and puts `qcc`/`make` on `PATH`.
  `Run-QSentinel.ps1` auto-detects the conventional layout; if your SDP
  is installed elsewhere, the sourced environment is used as-is.
- If you only use the polling path you can skip `traceprinter` licensing;
  it is needed for `qs_host.py --trace` (kernel-event parsing).

### 3. QNX target (x86_64 board or VM)

- A machine/VM running **QNX SDP 8.0.0, x86_64** (developed/tested on a
  VMware VM; any x86_64 QNX 8.0 target works).
- **Instrumented kernel `procnto-smp-instr`** in the boot image —
  required for the trace path (`tracelogger` + rules K1–K5). The polling
  path (`procmon` via `/proc`) also works on a standard kernel.
- **SSH daemon (`sshd`) running with SFTP enabled**, TCP port 22 open.
- A login account that can read `/proc` and write to `/data/tmp`
  (we use `root`). At runtime everything is written under `/data/tmp/qs/`.

**No VMware/physical target? Use QEMU instead.** Install QEMU on the host
(`winget install -e --id SoftwareFreedomConservancy.QEMU`), provide a bootable QNX 8.0 guest
disk (`.qcow2`, or a `.vmdk` which is auto-converted), and run:

```powershell
.\Run-QSentinel.ps1 -UseQemu -QemuDisk .\qemu\qnx.qcow2
```

The script boots the guest, forwards its SSH to `127.0.0.1:2222`, runs
the identical pipeline, and stops QEMU on exit. The guest image itself
still requires your QNX license and is never committed — see
[`qemu/README-qemu.md`](qemu/README-qemu.md).

### 4. Environment variables (host side)

| Variable | Required | Meaning |
|---|---|---|
| `QS_TARGET_HOST` | yes | Target IP/hostname (e.g. `192.168.2.128`; `127.0.0.1` with `-UseQemu`) |
| `QS_TARGET_PORT` | no (default `22`) | SSH port (`2222` with `-UseQemu`) |
| `QS_TARGET_USER` | no (default `root`) | SSH user on the target |
| `QS_TARGET_PASS` | yes | SSH password — prompted if unset; **never commit it** |
| `QS_TRACEPRINTER` | no | Path to `traceprinter.exe` (auto-found in a conventional SDP install; only for `--trace`) |

### Quick start (automated, recommended)

```powershell
git clone <this-repo-url>
cd <cloned-folder>
python -m pip install paramiko

# Full pipeline: build -> deploy -> learn -> monitor -> dashboard
powershell -ExecutionPolicy Bypass -File .\Run-QSentinel.ps1

# Handy variants:
.\Run-QSentinel.ps1 -WithSimulators     # also fire simulators S1/S4/S2
.\Run-QSentinel.ps1 -HostMode Watch     # terminal alerts instead of dashboard
.\Run-QSentinel.ps1 -BuildOnly          # just rebuild the binaries
```

The dashboard binds to **http://127.0.0.1:8765** (localhost only).
Ports used overall: **22** (SSH/SFTP to target), **8765** (dashboard).

Common first-run failures:

- `qcc`/`make` not found → you didn't source `qnxsdp-env.bat` (see §2).
- SFTP `Failure` while deploying → an old `procmon` is still running on
  the target and can't be overwritten; the script stops it first
  (the QNX target has no `pkill` — it kills by PID from `pidin`).
- Connection refused → target IP wrong, `sshd` down, or port 22 blocked.

## Build

```powershell
# On Windows host, with the QNX SDP 8.0 environment sourced (see Prerequisites §2)
# (or simply: .\Run-QSentinel.ps1 -BuildOnly)
cd target
make
# Output: procmon, trace_config, rogue_attach, memhog, threadhog in target/
# (Run-QSentinel.ps1 additionally builds sim_newproc)
```

## Run (Target)

```bash
# On QNX target (SSH)
mkdir -p /data/tmp/qs/trace /data/tmp/qs/sim
# Copy binaries and config to /data/tmp/qs/
chmod +x /data/tmp/qs/procmon

# Learn baseline (60s)
/data/tmp/qs/procmon --learn 60

# Monitor mode
/data/tmp/qs/procmon --monitor
```

## Run (Host)

```powershell
# On Windows host (PowerShell) — replace with YOUR target's values; never commit QS_TARGET_PASS
$env:QS_TARGET_HOST = "192.168.2.128"   # example only: your QNX target's IP
$env:QS_TARGET_USER = "root"
$env:QS_TARGET_PASS = "<your-target-password>"
$env:QS_TRACEPRINTER = "<SDP-root>\host\win64\x86_64\usr\bin\traceprinter.exe"  # optional, --trace only

# Terminal view
python host/qs_host.py --watch

# Dashboard
python host/qs_host.py --serve
# Open http://127.0.0.1:8765
```

## Interactive TUI (recommended for demos)

A full-screen ASCII-only control surface (no emojis) drives every part of
the project, and falls back to VMware automatically if QEMU fails:

```powershell
# TUI sets up the SDP environment itself, then shows the menu
powershell -ExecutionPolicy Bypass -File .\Run-QSentinel.ps1 -Tui

# Try QEMU first; on failure it prints an ASCII warning and uses VMware
powershell -File .\Run-QSentinel.ps1 -Tui -UseQemu -QemuDisk .\qemu\qnx.qcow2

# Direct launch (needs QNX SDP env sourced and QS_TARGET_* exported)
python host\qs_tui.py
python host\qs_tui.py --dump    # one static frame to stdout
python host\qs_tui.py --demo    # scripted walkthrough of screens
```

Menu: target/config; build; deploy; learn; start/stop monitor; tests
(kernel identity, process enumeration, version smoke check, optional
`hello`/`proctool`); simulators S1-S6 with a cooldown-aware "safe sequence";
host tools (`--watch`, `--trace`, `--serve`); view alerts/snapshot; quit.
`QS_TARGET_PASS` is env-only (never stored, never prompted inside the TUI).
See `docs/superpowers/specs/2026-12-15-qsentinel-tui-fallback-design.md`.

## QEMU fallback

The linear pipeline also falls back cleanly: any QEMU bring-up failure
(no QEMU/disk, conversion error, boot timeout, no SSH banner) stops QEMU,
prints an ASCII warning, and continues against the VMware/direct target.
Add `-NoFallback` to keep the strict abort behavior for CI.

## Simulators (on target)

| Script | Rule Triggered | Severity |
|--------|----------------|----------|
| `sim/s1_new_process.sh` | P1 NEW_PROCESS | MEDIUM |
| `sim/s2_mem_growth.sh` | P2 MEM_GROWTH | MEDIUM |
| `sim/s3_thread_spike.sh` | P3 THREAD_SPIKE | MEDIUM |
| `sim/s4_run_from_tmp.sh` | P4 SUSPECT_PATH | HIGH |
| `sim/s5_spawn_burst.sh` | K1 SPAWN_BURST | HIGH |
| `sim/s6_rogue_path.sh` | K2 ROGUE_PATH | HIGH |

## Limitations

- Rule-based only; not antivirus, not ML-trained, not AI-attack detection.
- Trace path depends on instrumented kernel and working `tracelogger`/`traceprinter`.
- Dashboard is a minimal static page; no persistence, no auth.
- Simulators are harmless proofs-of-concept only.

## License

MIT — see [LICENSE](LICENSE).# QNX-Hackathon
