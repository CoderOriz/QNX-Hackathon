# Design: VMware fallback + interactive TUI for QSentinel

- Date: 2026-12-15
- Status: DRAFT (awaiting owner approval)
- Scope: `Run-QSentinel.ps1`, new `host/qs_tui.py`, new `host/qs_remote.py`, docs

## Intent / why

Two asks:

1. **VMware fallback.** The QEMU path was added for portability, but on this
   host QEMU 11.1 fails to boot the QNX 8.0 image (the `qnx_sdp.ifs`
   bootloader stalls). Today any QEMU failure *throws and aborts the whole
   pipeline*. The user wants QEMU failure to degrade gracefully to the
   already-working VMware/direct target so it "shouldn't obstruct anything".
2. **Interactive TUI.** Drive the project's tests and simulations
   *dynamically* from one place instead of a fixed scripted sequence. ASCII
   art allowed, **no emojis anywhere**. Must connect to every component.

## Goals

- When `-UseQemu` fails at any bring-up step, stop QEMU, print a plain-ASCII
  warning, and transparently continue against VMware/direct IP. No abort.
- A keyboard-driven, full-screen ASCII TUI that can, on demand:
  build; deploy; learn; start/stop monitor; run S1–S6 simulators (chosen
  dynamically); run feasibility probes (`uname -a`, process enumeration);
  run smoke checks (`procmon --version`, learn/monitor health); view live
  alerts/snapshot; run `qs_host.py --watch/--serve/--trace`; select target
  (VMware or QEMU with fallback).
- Reuse existing code rather than duplicate logic.

## Non-goals / anti-goals

- No changes to the C target sources or to the JSON data contracts.
- No third-party TUI dependency (no Textual/curses package). Stdlib + the
  already-installed `paramiko` only.
- No credentials stored in any file; env vars only (`QS_TARGET_*`).
- No emojis. All chrome is 7-bit ASCII (`+ - | # = _ / \`).
- Not a rewrite of `qs_host.py` or `Run-QSentinel.ps1`'s core steps.

## Constraints

- Windows host, PowerShell 5.1+, Python 3.10+, paramiko installed.
- QNX target has no `pkill`: stop processes via `pidin | grep ... | while read pid rest; do kill $pid; done`.
- SSH port: VMware/direct = 22; QEMU user-mode forward = 2222 (configurable).
- `qs_host.py` reads `QS_TARGET_HOST/PORT/USER/PASS` from env.
- The QEMU branch currently *mutates* `$TargetHost/$TargetPort` — the VMware
  endpoint must be saved before that so fallback can restore it.

## Approaches (chosen: A)

- A (chosen): pure-Python single-file TUI driven by ANSI + ASCII, delegating
  remote work to a shared `host/qs_remote.py`, build to `qcc`/`make`, and
  host tools to `qs_host.py`. Zero new deps; works in Windows Terminal.
- B rejected: Textual — adds a dependency and code churn for little gain here.
- C rejected: PowerShell raw-console UI — Windows-only, poor menu UX.

Decisions made by the builder (call out; owner may correct):
- "Tests" = feasibility probes (`uname -a`, process enumeration via
  `latest.json`/`pidin`; optional `hello`/`proctool` from `QS_TESTS_DIR`),
  smoke checks (`--version`, learn, monitor health), and S1–S6 simulators —
  all selectable individually.
- Fallback covers QEMU *bring-up* failures (no QEMU binary/disk, conversion
  failure, early exit, boot timeout, no SSH banner). Once QEMU SSH is up and
  the pipeline has begun, no mid-pipeline failover (would need a redeploy).
  `-NoFallback` keeps strict behavior for CI.
- **Host tools via subprocess, not threads.** `qs_host.py` has no start/stop
  API; its loops are infinite and its `SIGINT` handler cannot be installed in
  a worker thread, and its config is read at import time. The TUI therefore
  launches `python qs_host.py --watch|--serve|--trace` as a subprocess with
  `QS_TARGET_*` set at spawn, and stops it by terminating that process.
  `qs_host.py` itself is not modified — respects "not a rewrite" and allows
  VMware↔QEMU switching between launches.
- **`qs_remote.py` is TUI-only.** The PowerShell script keeps its embedded
  `%TEMP%` helper; the small duplication of connect/run/put/get is accepted
  to honor the no-rewrite boundary for the script's deploy/verify steps.
- **QEMU config + ownership.** New env family `QS_QEMU_*` (DISK, MACHINE,
  ACCEL, DRIVE, NIC, PORT, RAM, CPUS, TIMEOUT, ENABLED) surfaced in a TUI
  config screen. `powershell ... -Tui -UseQemu` sets `QS_QEMU_ENABLED=1` and
  the TUI owns/boots QEMU; a TUI-selected QEMU is likewise TUI-owned. Quit
  stops only TUI-owned QEMU. (`Stop-QemuTarget` still owns the QEMU process
  started by the non-TUI PowerShell path.)
- **Simulator handling.** TUI offers "Run S1–S4 (safe sequence)" that honors
  the 35 s P1/P4 cooldown and kills each sim after it fires (same logic as the
  script), plus individual S1–S6 actions with a cooldown preflight note. S5/S6
  are gated on `trace_config` being active (TUI preflight offers to start it).
- **Direct launch env + password.** `python host/qs_tui.py` replicates the
  minimal SDP env detection (`QNX_TARGET/QNX_HOST/PATH/MAKEFLAGS/QS_TRACEPRINTER`)
  so Build/Trace work; a sourced `qnxsdp-env.bat` is also acceptable. Password
  is env-only: the config screen shows a clear "QS_TARGET_PASS not set" state;
  no in-app secret prompt.

## How it fits together

### 1. `Run-QSentinel.ps1` fallback

- Save `$VmTargetHost = $TargetHost`, `$VmTargetPort = $TargetPort` before the
  QEMU block.
- Wrap the QEMU bring-up in `try { ... } catch { ... }`. In `catch`:
  - `Stop-QemuTarget`;
  - if `-NoFallback`, rethrow;
  - else print ASCII warning block, restore `$TargetHost/$TargetPort` and
    `QS_TARGET_HOST/QS_TARGET_PORT` to the saved VMware values, set a
    `$UsingVmFallback` flag, and continue to the deploy step.
- The QEMU block's own `throw`s already land in this catch; no behavior
  change when QEMU succeeds.

### 2. `host/qs_remote.py` (shared helpers)

Small stdlib+paramiko module used by the TUI (and usable by the PowerShell
helper concept): `connect()`, `run(cmd)`, `put(local, remote)`,
`get(remote, local)`, `wait_ssh_banner(host, port, timeout)`,
`bring_up_qemu(opts)` -> endpoint + handles failure, `stop_qemu()`,
`qemu_fallback_warning()`. All config from `QS_TARGET_*` env.

### 3. `host/qs_tui.py` (the TUI)

- Full-screen alternate-screen app; ASCII banner; status bar (target mode,
  connection, monitor state); menu pane; scrolling log pane; keybinding help.
- Non-blocking keyboard polling (`msvcrt` on Windows, `termios` on POSIX);
  worker threads for long actions push output to a thread-safe queue; the
  render loop polls keys + queue at ~10 Hz. No emoji, no Unicode box-drawing.
- Menu tree (dynamic — any item runnable at any time):
  - `Target`: select VMware / QEMU; connect/status; (QEMU failure auto-falls
    back and shows it in the status bar).
  - `Build`: `make clean all` + `qcc sim_newproc` in `target/`.
  - `Deploy`: binaries + `rules.json`/`allowlist.json` + `sim/*.sh`.
  - `Learn` (seconds prompt) / `Start monitor` / `Stop monitor`.
  - `Tests`: `uname -a`; process enumeration (`latest.json` summary,
    `pidin`); `procmon --version`; optional `hello`/`proctool` from
    `QS_TESTS_DIR`.
  - `Simulators`: checklist of S1–S6 with descriptions; run any selection;
    `Stop sims`; tail `alerts.jsonl` live.
  - `Host tools`: launch `qs_host.py --watch|--trace|--serve` as a subprocess
    (env set at spawn), stop by terminating it; dashboard URL message.
  - `View`: latest snapshot summary, alerts tail, config summary.
  - `Quit`: stop monitor? No — leave target as-is; stop QEMU if we started it.
- Launch paths: `powershell -File Run-QSentinel.ps1 -Tui` (sets SDP env first)
  or `python host/qs_tui.py` directly.

## Files to add/change

- modify `Run-QSentinel.ps1`: save VMware endpoint, QEMU try/catch fallback,
  `-NoFallback`, `-Tui` switch to launch `qs_tui.py` (and set
  `QS_QEMU_ENABLED=1` when combined with `-UseQemu`).
- add `host/qs_remote.py`, `host/qs_tui.py`.
- update `README.md`, `qemu/README-qemu.md` with TUI + fallback docs.

## Verification

- Build (existing `-BuildOnly`) still passes.
- Fallback: run with a deliberately bad QEMU disk/timeout; confirm ASCII
  warning and successful VMware deploy/learn/monitor. Confirm `-NoFallback`
  still aborts.
- TUI on real target: every menu action runs and returns; simulators produce
  P1–P4 alerts; watch/serve/trace work; QEMU selection falls back cleanly.
- Grep all new files for non-ASCII / emoji before committing.
