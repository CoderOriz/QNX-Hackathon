# QSentinel VMware Fallback + TUI Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Make QEMU failure degrade gracefully to the VMware/direct target, and add an interactive ASCII-only TUI that dynamically drives every project component.

**Architecture:** PowerShell keeps its linear pipeline and gains a QEMU try/catch fallback; a new pure-Python TUI owns all interactive orchestration via a shared paramiko helper module and subprocesses for build/host tools. No C or JSON contract changes.

**Tech Stack:** PowerShell 5.1+, Python 3.10+ stdlib + paramiko, ANSI + ASCII chrome only, qcc/make.

**Spec:** `docs/superpowers/specs/2026-12-15-qsentinel-tui-fallback-design.md`

## Global Constraints

- No emojis and no non-ASCII characters in TUI output: verify with a grep of all new files.
- No credentials in files; `QS_TARGET_*` env vars only.
- QNX target has no `pkill`: stop procs via `pidin | grep X | while read pid rest; do kill $pid; done`.
- SSH port: VMware/direct 22; QEMU forward `QS_QEMU_PORT` (default 2222).
- VMware/direct stays default; QEMU is opt-in. `-NoFallback` = strict abort.
- Do not modify `host/qs_host.py`, C sources, or JSON contracts.

## Review Focus

- QEMU partial failure (boot stalls, no SSH banner) must not abort the pipeline or leave a QEMU process running -> Task 1 test: bad disk + timeout still deploys to VMware, process gone.
- TUI switching VMware<->QEMU between host-tool launches must not reuse stale imported config -> Task 3 test: subprocess-per-launch.
- Simulators re-alerting and starving cooldown slots -> Task 3 test: safe-sequence kills each sim.
- Direct `python qs_tui.py` without sourced SDP env must still Build/Trace -> Task 3 test: env-detection helper.
- `QS_TARGET_PASS` unset in direct launch: clear "not configured" state, never a secret prompt -> Task 3 test: config screen state.

---

### Task 1: VMware fallback in Run-QSentinel.ps1

**Files:** Modify `Run-QSentinel.ps1` (param block ~110-137, QEMU block ~326-426, notes ~103).

- [ ] **Step 1: Save VMware endpoint before QEMU block**

Insert right after `try {` (line ~326):
```powershell
$VmTargetHost = $TargetHost
$VmTargetPort = $TargetPort
$UsingVmFallback = $false
```

- [ ] **Step 2: Wrap QEMU bring-up in try/catch with fallback**

Change `if ($UseQemu) { ... }` to `if ($UseQemu) { try { ...existing body... } catch { ... } }`. In catch:
- `Stop-QemuTarget`
- if `$NoFallback` -> `throw`
- ASCII warning (only `+ - | = #` chars), restore `$TargetHost/$TargetPort` from `$Vm*`, restore `QS_TARGET_HOST/QS_TARGET_PORT`, set `$UsingVmFallback = $true`, print continuing message.

- [ ] **Step 3: Add switches**

Add `[switch]$NoFallback` and `[switch]$Tui` to param block. Add docs to comment header. On `-Tui`: set env (`QS_TARGET_*`, `QS_QEMU_ENABLED` if `-UseQemu`), launch `python (Join-Path $HostDir 'qs_tui.py')` via `& python ...`, then `return` (inside the outer try so `Stop-QemuTarget` still runs if PS booted QEMU — in the Tui path PS does NOT boot QEMU, so no QEMU process here). Place the `-Tui` branch after env setup and tool checks, before build.

- [ ] **Step 4: Verify fallback on real target**

Run: `$env:QS_TARGET_PASS='root'; powershell -File .\Run-QSentinel.ps1 -UseQemu -QemuDisk .\qemu\does-not-exist.qcow2 -SkipBuild -HostMode None -LearnSeconds 5`
Expected: ASCII "QEMU target unavailable - falling back to VMware" warning, then `procmon --version` succeeds against 192.168.2.128:22, learn completes, no qemu process remains.
Run strict variant with `-NoFallback`: expect abort with the QEMU error.

- [ ] **Step 5: Verify normal VMware path and build unchanged**

Run `.\Run-QSentinel.ps1 -BuildOnly` -> all binaries built. Commit Task 1.

### Task 2: host/qs_remote.py

**Files:** Create `host/qs_remote.py`.

**Interfaces:** Produces `connect() -> SSHClient`, `run(cmd, ignore=False) -> (rc, out, err)`, `put(local, remote)`, `get(remote, local)`, `wait_ssh(host, port, timeout) -> bool`, `bring_up_qemu(opts: dict) -> (host, port, proc)`, `stop_qemu(proc)`, `fallback_banner(reason)`, `sdp_env()`; all config from `QS_TARGET_*` / `QS_QEMU_*` env.

- [ ] **Step 1: Implement env helpers and SSH primitives**

`connect()` mirrors the PowerShell temp helper (AutoAddPolicy, disabled ssh-rsa/dss, timeouts). `run()` uses `exec_command`, returns `(rc, stdout, stderr)`. `put/get` via `open_sftp()`. `sdp_env()` sets QNX_TARGET/QNX_HOST/PATH/MAKEFLAGS/QS_TRACEPRINTER when conventional SDP layout exists (walk parent of repo for `host/win64/x86_64`).

- [ ] **Step 2: Implement QEMU bring-up + fallback helpers**

`bring_up_qemu(opts)` resolves qemu-system-x86_64/qemu-img, converts .vmdk to `<name>.qemu.qcow2` if stale, starts QEMU with `-machine/-accel/-m/-smp/-drive/-netdev hostfwd/-device/-display none/-serial file`, waits `wait_ssh` (real `SSH-` banner), returns `(127.0.0.1, port, proc)` or raises with a short reason. `stop_qemu(proc)` terminates if alive. `fallback_banner(reason)` returns 7-bit ASCII lines.

- [ ] **Step 3: Verify with import smoke test**

Run: `python -c "import sys; sys.path.insert(0,'host'); import qs_remote; print(qs_remote.fallback_banner('test'))"`
Expected: banner lines, all ASCII. Commit Task 2.

### Task 3: host/qs_tui.py

**Files:** Create `host/qs_tui.py`.

**Interfaces:** Consumes Task 2 functions. Produces CLI `python host/qs_tui.py [--dump] [--demo]`; `--dump` renders one static frame to stdout (for capture), `--demo` runs a scripted non-interactive walkthrough.

- [ ] **Step 1: ASCII render engine + screen model**

Screen buffer as list[str]; `frame(state) -> str` renders banner, status bar, menu, log pane, help line. All chars ASCII. `render()` writes to alternate screen with cursor home (skip when `--dump`/`--demo`). `read_key()` uses `msvcrt` on Windows / `termios`+`select` on POSIX with a 100 ms timeout.

- [ ] **Step 2: Action registry wired to all components**

Actions call: `sdp_env()`+`subprocess.run(['make','clean','all'], cwd=target)` / qcc sim_newproc (Build); `qs_remote.put` over binaries/config/sims (Deploy); `run('procmon --learn N')` (Learn); `run('nohup procmon --monitor ... &')` and kill-by-pidin (Start/Stop monitor); Tests: `uname -a`, `head latest.json`, `procmon --version`, optional hello/proctool from `QS_TESTS_DIR`; Sims: S1-S6 menu with "safe sequence" honoring 35 s cooldown + kill-after-fire, S5/S6 gated on trace_config; Host tools: `subprocess.Popen([python, 'qs_host.py', '--watch'|'--trace'|'--serve'])` with env at spawn, terminate to stop; View: alerts tail/snapshot/config. Long actions in worker threads pushing to a `queue.Queue`; render loop polls queue + keys.

- [ ] **Step 3: Target screen with QEMU fallback**

Config screen reads/writes `QS_TARGET_HOST/USER/PASS/PORT`, `QS_QEMU_*`. Selecting QEMU calls `bring_up_qemu`; on exception prints fallback banner and switches endpoint to VMware. Status bar always shows active mode (VMWARE/QEMU/FALLBACK) and connection state. Quit stops only TUI-owned QEMU.

- [ ] **Step 4: Verify dump/demo + ASCII cleanliness**

Run: `python host/qs_tui.py --dump` -> static frame captured, no emojis/non-ASCII (verify with a Python check over the output: `all(ord(c) < 128 for c in out)`). Run `python host/qs_tui.py --demo` against real target: menu renders, build/deploy/learn/monitor/tests/S1-safe-sequence/host-tool launch each execute without exception, log pane shows outputs. Commit Task 3.

### Task 4: Docs + final verification

**Files:** Modify `README.md`, `qemu/README-qemu.md`.

- [ ] **Step 1: Document TUI and fallback** with commands from the design doc.
- [ ] **Step 2: Full verification sweep** — build, fallback, TUI dump/demo, ASCII check, git status, secret scan.
- [ ] **Step 3: Commit and push** to origin/main (repo contents only).
