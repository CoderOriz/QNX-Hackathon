# QSentinel — Behavioral Breach Tracker for QNX 8.0

> **Category:** Automotive & Mobility · **QNX:** 8.0.0 · **Target:** x86_64 (VMware VM or QEMU) · **Toolchain:** QNX SDP 8.0, `qcc` (GCC 12.2.0)

A live behavioral intrusion-detection system for QNX Neutrino: a C monitor on
the target polls `/proc` every second, applies explainable rules (new process,
memory growth, thread spikes, execution from writable paths), and streams
alerts over SFTP to a host dashboard. An optional path uses the instrumented
kernel (`procnto-smp-instr`) + `tracelogger` to capture SAT kernel events.
Harmless simulators prove each rule fires. This repo is **source only** — the
QNX SDP and target image are licensed and must be supplied by you.

## What you need

- **Host:** Windows 10/11 64-bit, PowerShell 5.1+ or 7, Git,
  Python 3.10+ with `pip install paramiko`.
- **QNX SDP 8.0** installed on the host (provides `qcc`, `make`,
  `traceprinter.exe`). Source its env once per shell:
  `<SDP-root>\qnxsdp-env.bat` — or just use the automation script, which
  auto-detects the conventional layout (`<SDP>\host\win64\x86_64`,
  `<SDP>\target\qnx`).
- **QNX target:** x86_64 machine/VM running QNX 8.0.0 with `sshd` + SFTP
  on port 22 and a login that can read `/proc` and write `/data/tmp`
  (tested on a VMware VM). No VMware? Use QEMU — see `qemu/README-qemu.md`.
  The instrumented kernel is only required for the trace path.

Environment variables (host side; set the password yourself, never commit it):

| Variable | Required | Meaning |
|---|---|---|
| `QS_TARGET_HOST` | yes | Target IP (`127.0.0.1` with QEMU) |
| `QS_TARGET_PASS` | yes | SSH password (script prompts if unset) |
| `QS_TARGET_USER` | no (`root`) | SSH user |
| `QS_TARGET_PORT` | no (`22`) | SSH port (`2222` with QEMU) |
| `QS_TRACEPRINTER` | no | Path to `traceprinter.exe` (only for `--trace`) |

## Run it

```powershell
git clone <this-repo-url>
cd QNX-Hackathon
python -m pip install paramiko
$env:QS_TARGET_PASS = "<your-target-password>"

# Full pipeline: build -> deploy -> learn -> monitor -> dashboard (:8765)
powershell -ExecutionPolicy Bypass -File .\Run-QSentinel.ps1

# Interactive TUI (ASCII only): build/deploy/learn/monitor/tests/S1-S6/host tools
powershell -ExecutionPolicy Bypass -File .\Run-QSentinel.ps1 -Tui

# Variants
.\Run-QSentinel.ps1 -WithSimulators        # after monitor: fire S1, S4, S2
.\Run-QSentinel.ps1 -HostMode Watch        # terminal alerts instead of dashboard
.\Run-QSentinel.ps1 -BuildOnly             # just rebuild the binaries
.\Run-QSentinel.ps1 -UseQemu -QemuDisk .\qemu\qnx.qcow2
#   ^ QEMU first; on any failure it stops QEMU and falls back to VMware
#     automatically (-NoFallback restores the strict abort)
```

## Manual run (what the script automates)

```powershell
# 1. Build (SDP env sourced)
cd target; make            # -> procmon, trace_config, rogue_attach, memhog, threadhog

# 2. Deploy to /data/tmp/qs/ on the target (SFTP/scp), then chmod +x them

# 3. On the target (SSH, one-time baseline)
mkdir -p /data/tmp/qs/trace /data/tmp/qs/sim
/data/tmp/qs/procmon --learn 60     # writes baseline.json
/data/tmp/qs/procmon --monitor      # writes latest.json + alerts.jsonl every 1 s

# 4. On the host
$env:QS_TARGET_HOST = "192.168.2.128"   # your target's IP
python host/qs_host.py --watch          # terminal alerts
python host/qs_host.py --serve          # dashboard at http://127.0.0.1:8765
python host/qs_host.py --trace          # parse .kev trace files (optional)
```

Offline views: `python host/qs_tui.py --dump` (one frame) or `--demo`
(scripted walkthrough). The TUI needs the SDP env sourced when launched
directly (the `-Tui` script path sets it for you).

## Simulators (run on the target, one per rule)

| Script | Triggers | Severity |
|---|---|---|
| `sim/s1_new_process.sh` | P1 NEW_PROCESS | MEDIUM |
| `sim/s2_mem_growth.sh` | P2 MEM_GROWTH | MEDIUM |
| `sim/s3_thread_spike.sh` | P3 THREAD_SPIKE | MEDIUM |
| `sim/s4_run_from_tmp.sh` | P4 SUSPECT_PATH | HIGH |
| `sim/s5_spawn_burst.sh` | K1 SPAWN_BURST (trace) | HIGH |
| `sim/s6_rogue_path.sh` | K2 ROGUE_PATH (trace) | HIGH |

## Directory structure

```
QNX-Hackathon/
|-- Run-QSentinel.ps1            # one-command pipeline + TUI launcher
|-- README.md  LICENSE  .gitignore
|-- config/
|   |-- rules.json               # P1-P5 / K1-K5 thresholds + writable paths
|   `-- allowlist.json           # paths allowed to register (K2)
|-- target/                      # QNX-side C sources (built with qcc)
|   |-- Makefile                 # procmon, trace_config, rogue_attach, memhog, threadhog
|   |-- deploy.md
|   `-- src/  procmon.c  trace_config.c  rogue_attach.c  memhog.c  threadhog.c  sim_newproc.c
|-- sim/                         # s1_new_process.sh .. s6_rogue_path.sh
|-- host/
|   |-- qs_tui.py                # interactive ASCII TUI (all components)
|   |-- qs_remote.py             # shared paramiko/QEMU helpers for the TUI
|   |-- qs_host.py               # SFTP puller: --watch / --trace / --serve
|   |-- dashboard/index.html     # dashboard page (served on :8765)
|   `-- out/                     # generated: latest.json, alerts, events (gitignored)
|-- qemu/
|   `-- README-qemu.md           # QEMU target setup, options, known limitation
|-- docs/                        # architecture.md, codelab.md, evidence.md, superpowers/
|-- demo/script.md               # <3 min demo video shot list
`-- BUILD.md BUILD_host.md BUILD_target.md INTEGRATION.md QNX_TESTS_PLAN.md
```

## Architecture

```mermaid
flowchart TD
    subgraph TARGET["QNX 8.0 target - VMware or QEMU"]
        KERNEL["QNX kernel / /proc devctl<br/>DCMD_PROC_INFO / ASINFO / TIDSTATUS"]
        PM["procmon (C, qcc)<br/>polls every 1 s - rules P1-P5"]
        TC["trace_config + tracelogger daemon<br/>instrumented kernel - SAT events"]
        SIM["Simulators S1-S6<br/>memhog / threadhog / rogue_attach"]
        FILES["/data/tmp/qs/<br/>latest.json - baseline.json - alerts.jsonl - trace/*.kev"]
        KERNEL --> PM
        SIM --> KERNEL
        PM --> FILES
        TC --> FILES
    end
    subgraph HOST["Windows host"]
        PS["Run-QSentinel.ps1<br/>env - build - deploy - learn - monitor"]
        TUI["qs_tui.py (interactive ASCII TUI)<br/>tests - sims - monitor - host tools"]
        HH["qs_host.py<br/>--watch / --serve :8765 / --trace"]
        TP["traceprinter.exe"]
        DASH["Dashboard http://127.0.0.1:8765"]
    end
    PS -->|"SSH/SFTP (QEMU: 127.0.0.1:2222, auto-fallback to VMware)"| PM
    TUI -->|"paramiko + subprocesses"| PS
    TUI --> HH
    FILES -->|"SFTP pull every 2 s"| HH
    TP --> HH
    HH --> DASH
```

Data contracts: snapshot = `latest.json` (rewritten every 1 s via tmp+rename);
alert = one JSON object per line in `alerts.jsonl` (`source: poll|trace`);
trace events land in `host/out/events.jsonl`. Thresholds live in
`config/rules.json`; see `docs/architecture.md` for details.

How QNX is used: `/proc` devctl in `procmon.c`; `procnto-smp-instr` +
`tracelogger`/`TraceEvent()` SAT classes PROCESS/SEC/SYSTEM for K1–K2;
`traceprinter` on the host; `qcc` cross-compile via `target/Makefile`.

## Troubleshooting

- `qcc`/`make` not found → source `qnxsdp-env.bat` (see "What you need").
- SFTP `Failure` on deploy → an old `procmon` is running on the target;
  the script/TUI stops it first (QNX has no `pkill`).
- Connection refused → wrong target IP, `sshd` down, or port 22 blocked.
- QEMU image stalls at `QNX Boot Loader: qnx_sdp.ifs ..` → known
  QEMU 11.1 + QNX 8.0 boot-loader incompatibility; the VMware fallback
  takes over automatically (details in `qemu/README-qemu.md`).

## Limitations

Rule-based only — not antivirus or ML/AI-attack detection. Trace path
depends on the instrumented kernel and `traceprinter`; dashboard is a
minimal static page (no auth/persistence). Simulators are harmless proofs.

## License

MIT — see [LICENSE](LICENSE).
