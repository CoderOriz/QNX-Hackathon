# BUILD.md — QSentinel (QNX behavioral breach tracker)

> ⚠️ AGENT INSTRUCTIONS: Build ONLY what is listed here. Do not add features, do not infer requirements, do not improve on the spec. If something is unclear, output a comment `// UNCLEAR: [question]` and stop. Do not proceed past unclear points. Anything marked `VERIFY:` must be checked against the QNX 8.0 docs or a real run on the target before it is relied on.

## Project Overview
QSentinel is a live security monitor for QNX 8.0. A C program on the QNX target watches every process through `/proc` and applies explainable rules (new process, memory growth, thread spikes, running from a writable path). A second path uses the QNX instrumented kernel (`procnto-smp-instr`) and `tracelogger` to capture kernel events (process creation, security-class events such as PATH_ATTACH, ABLE, PERM_TEST, UNREG_EVENT, and memory-map events). A host-side tool pulls data from the target, parses it, and shows a live alert dashboard. Harmless attack simulators on the target prove each rule fires.

Positioning: behavioral intrusion detection for embedded/automotive-style QNX systems. It is NOT antivirus and does NOT claim malware or AI-attack detection.

Hackathon category: Automotive & Mobility (vehicle-system security monitoring).
Evidence of QNX use (must be named in the submission text): `/proc` devctl interface (DCMD_PROC_INFO, DCMD_PROC_ASINFO, DCMD_PROC_TIDSTATUS), `tracelogger`, `traceprinter`, SAT event classes, `qcc` cross-compile.

## Verified Facts (from the user's own feasibility report, Dec 15 2026)
- Target: QNX 8.0.0 x86_64 running as a VMware VM, instrumented kernel `procnto-smp-instr`, SSH + SFTP working.
- Host: Windows 10, QNX SDP 8.0, `qcc` (GCC 12.2.0), Python 3.14 + paramiko, `traceprinter.exe` in SDP host tools.
- `hello` cross-compiled and run. `pidin` works. A custom C `proctool` read pid, ppid, uid, thread count, RSS, as_used, private memory, cmdline, per-thread state/priority/stack/IP through `/proc/<pid>/ctl`. SFTP download of an 11,821-byte file was byte-exact.
- NOT yet proven: any kernel event actually appearing in a trace. The earlier `tracelogger` test only showed the file header. Trace proof is Task T2-0.

## Research Notes (QNX docs)
- SAT event classes available in 8.0: COMM, CONTROL, INT, KERCALL (enter/exit/int), PROCESS, QUIP, SEC, SYSTEM, THREAD, USER.
- PROCESS class includes PROCCREATE_NAME and PROCDESTROY_NAME (parent pid, pid, name).
- SEC class includes ABLE, ABLE_LOOKUP, PATH_ATTACH (resmgr_attach / pathmgr_link), PERM_LOOKUP, PERM_TEST, UNREG_EVENT.
- SYSTEM class includes MMAP, MUNMAP, MAPNAME (dlopen), SLOG.
- Documented pattern: run `tracelogger` in daemon mode, and use a small program that calls `TraceEvent()` to choose classes/events and start tracing (docs tutorials: all_classes, five_events). Then run `traceprinter -f file.kev`. `traceprinter` runs on QNX, Linux and Windows and checks a license key.
- VERIFY: exact `tracelogger` flags that keep it capturing (`-c`, `-d`, `-n`, `-k`), and whether event class masks must be set by a `TraceEvent()` program before events appear.

## Tech Stack
- Target side: C (C11), compiled with `qcc` from QNX SDP 8.0 for x86_64. No third-party libraries. JSON written by hand-formatted `fprintf`.
- Host side: Python 3 + `paramiko` (already installed on host). Dashboard: one static `index.html` with vanilla JS, served by Python's built-in `http.server` from `qs_host.py`. No npm, no frameworks, no CDN calls.
- Simulators: POSIX `sh` scripts and one small C program (rogue path attach), all for the target.
- License: MIT.

## Tier List (everything doable, in strict priority order)
Cut line rule: work top to bottom. Whatever is finished and demonstrated by the cut-off time is what gets submitted. Never start a tier until the previous one is demonstrated working on the target.

| Tier | ID | Deliverable | Needs |
|------|----|-------------|-------|
| 0 | T0 | New public repo, MIT license visible, folder skeleton, README stub with QNX version/target/toolchain | none |
| 1 | T1-1 | `procmon` on target: 1 s poll of all processes via `/proc`, writes `latest.json` | verified APIs |
| 1 | T1-2 | Learn mode (writes `baseline.json`) and monitor mode | T1-1 |
| 1 | T1-3 | Rules P1–P5 (see Rule Catalog), alerts to `alerts.jsonl` | T1-2 |
| 1 | T1-4 | Host puller + terminal view of alerts | T1-3 |
| 1 | T1-5 | Attack simulators S1–S4 + proof each rule fires | T1-3 |
| 1 | T1-6 | Demo video, README, Devpost text, submit | T1-5 |
| 2 | T2-0 | Trace proof: capture a trace, run `traceprinter.exe`, see PROCCREATE_NAME lines | tracelogger |
| 2 | T2-1 | Host trace parser → events JSON | T2-0 |
| 2 | T2-2 | Trace rules K1 (spawn burst), K2 (PATH_ATTACH not in allowlist) | T2-1 |
| 3 | T3-1 | Live web dashboard (alerts, process table, risk score) | T1-4 |
| 3 | T3-2 | Rules K3 (UNREG_EVENT), K4 (dlopen/MAPNAME from unusual path), K5 (ABLE/PERM_TEST events if data shows denials) | T2-1 |
| 3 | T3-3 | Per-process risk score with decay, alert correlation (poll + trace for same pid) | T3-1 |
| 4 | T4-1 | Allowlist file + "mark as expected" button writing back to baseline | T3-1 |
| 4 | T4-2 | Export report (alerts as CSV) from dashboard | T3-1 |
| 4 | T4-3 | Codelab/tutorial markdown: "Process and kernel-event monitoring on QNX 8.0" (Best Codelab bonus) | T1 done |
| 4 | T4-4 | Optional later: isolation-forest scoring on host over exported snapshots. NOT in submission unless fully working, labeled experimental | T3-3 |

## Rule Catalog (explainable, each alert states its reason)
Poll rules (target, `procmon`):
- P1 NEW_PROCESS: process name+cmdline not in baseline. Severity MEDIUM.
- P2 MEM_GROWTH: RSS grows more than 50% and more than 5 MB within 10 s. Severity MEDIUM. (Thresholds live in `config/rules.json`.)
- P3 THREAD_SPIKE: thread count grows by 10 or more within 5 s. Severity MEDIUM.
- P4 SUSPECT_PATH: process cmdline starts with `/tmp`, `/data/tmp`, or another path listed as writable in `config/rules.json`. Severity HIGH.
- P5 ROOT_NEW: new process with uid 0 not in baseline. Severity HIGH.
Trace rules (host, from parsed events):
- K1 SPAWN_BURST: 15 or more PROCCREATE_NAME events within 5 s. Severity HIGH.
- K2 ROGUE_PATH: PATH_ATTACH to a path not in `config/allowlist.json`. Severity HIGH.
- K3 UNREG_EVENT: any UNREG_EVENT. Severity LOW.
- K4 ODD_LIBRARY: MAPNAME (dlopen) of a library from a writable path. Severity MEDIUM.
- K5 PERM_DENIED: ABLE/PERM_TEST event whose data shows denial. `VERIFY:` event payload fields before implementing; drop if not clear.

## Shared Contracts (ALL agents must honor these)

### Target working directory
`/data/tmp/qs/` on the QNX target. Subfolders: `trace/`, `sim/`. Nothing is written elsewhere.

### Data model: process snapshot (`/data/tmp/qs/latest.json`, rewritten every 1 s via write to `latest.json.tmp` then `rename`)
Top-level object: `ts` (ISO-8601 UTC string), `host` (string), `procs` (array). Each proc: `pid` (int), `ppid` (int), `uid` (int), `name` (string), `cmdline` (string), `nthreads` (int), `rss` (int bytes), `as_used` (int bytes), `priv_mem` (int bytes), `start_time` (int, as read from procfs), `threads` (array of `{tid, state, prio, stksize}`).

### Data model: alert (one JSON object per line in `/data/tmp/qs/alerts.jsonl`, append-only; host also writes trace alerts to `host/out/alerts_trace.jsonl`)
`ts` (ISO-8601 UTC), `id` (string, `<ts>-<rule_id>-<pid>`), `source` (`poll` or `trace`), `rule_id` (string, e.g. `P4`), `severity` (`LOW|MEDIUM|HIGH`), `pid` (int or null), `name` (string), `detail` (one human sentence saying exactly why), `evidence` (object of raw numbers/strings that triggered it).

### Data model: trace event (host-parsed, `host/out/events.jsonl`)
`ts_ticks` (string, as printed), `cpu` (int), `class` (string), `event` (string), `fields` (object of raw params as printed), `raw` (original traceprinter line).

### Config files (repo `config/`, copied to target `/data/tmp/qs/` by deploy step)
- `rules.json`: thresholds and writable-path list for P1–P5, K1–K5, enabled flags.
- `allowlist.json`: allowed attached paths for K2.
- `baseline.json`: produced by learn mode only. Never hand-edited by agents.

### Environment variables (host only)
`QS_TARGET_HOST`, `QS_TARGET_USER`, `QS_TARGET_PASS`. Set by the user in their shell. Never written to any file in the repo. Never printed.

### File Structure (root)
```
qsentinel/
  LICENSE                      MIT
  README.md                    owner: host teammate
  config/
    rules.json
    allowlist.json
  target/
    Makefile                   qcc build for procmon, trace_config, rogue_attach
    src/procmon.c
    src/trace_config.c         TraceEvent() class/event setup
    src/rogue_attach.c         harmless path-attach simulator
    deploy.md                  how to copy and run on target
  sim/
    s1_new_process.sh
    s2_mem_growth.sh
    s3_thread_spike.sh
    s4_run_from_tmp.sh
    s5_spawn_burst.sh
    s6_rogue_path.sh           calls rogue_attach
  host/
    qs_host.py                 pull, parse, rules K*, serve dashboard
    dashboard/index.html
    out/                       generated, gitignored
  docs/
    architecture.md
    codelab.md                 T4-3
    evidence.md                maps claims to files/functions/output
  demo/
    script.md                  video shot list
```

## Team Overview
| Teammate | Role | Owns | Integrates With |
|----------|------|------|-----------------|
| Devesh | Target engineer (QNX side) | `target/`, `sim/`, `config/rules.json` thresholds, target deploy | Host teammate via files in `/data/tmp/qs/` |
| Teammate (one person) | Host engineer + docs/video | `host/`, `README.md`, `docs/`, `demo/`, `LICENSE`, repo setup | Devesh via SFTP pull of the contract files |

## DO NOT Section (applies to all agents)
- Do not add any feature not listed in this document.
- Do not change shared contract definitions.
- Do not rename files or folders.
- Do not install packages not listed in the tech stack.
- Do not use your own judgment to "improve" the code.
- Do not write malware, exploits, or anything that damages the target. Simulators only create harmless processes, memory, threads, a path registration, and files under `/data/tmp/qs/`.
- Do not put passwords, IPs, or keys in any repo file.
- Do not claim in any text that QSentinel detects malware, viruses, or AI attacks.
- Do not mark a task done without running it on the real QNX target and capturing output.
