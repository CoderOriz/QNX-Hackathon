# BUILD_target.md — Devesh (QNX target engineer)

> ⚠️ AGENT INSTRUCTIONS: You are building ONLY the items in this file. Nothing else. Build exactly as specified. Read BUILD.md first; its contracts and DO NOT list apply. Mark any API detail you could not confirm with `// VERIFY:` and test it on the target.

## Your Scope
Everything that compiles with `qcc` or runs on the QNX target: the process monitor, trace configuration, simulators, and the target side of deployment.

## Your Files
- `target/src/procmon.c` — poll loop, learn/monitor modes, poll rules P1–P5, writes `latest.json` and `alerts.jsonl`.
- `target/src/trace_config.c` — selects trace classes/events with `TraceEvent()` and starts tracing (T2).
- `target/src/rogue_attach.c` — registers one harmless path name for a few seconds (simulator S6).
- `target/Makefile` — builds the three programs with `qcc` for x86_64.
- `target/deploy.md` — exact copy/run steps.
- `sim/s1..s6` — simulator scripts.
- `config/rules.json` — thresholds (you own the values; host reads them).

## Your Tasks (ordered by priority)

### Task T0-A: Build and deploy skeleton
- What to build: `Makefile` that compiles `procmon.c` with `qcc` for the installed x86_64 target; a deploy note listing copy via SFTP to `/data/tmp/qs/` and `chmod +x`.
- Files: `target/Makefile`, `target/deploy.md`.
- Inputs: the working `proctool` from the feasibility test as reference for `/proc` devctl usage.
- Outputs: a binary at `/data/tmp/qs/procmon`.
- Acceptance: `procmon --version` prints a version string on the target.

### Task T1-1: Process poller
- What to build: every 1 s, enumerate numeric entries under `/proc`, open `/proc/<pid>/ctl`, read process info (DCMD_PROC_INFO), address-space info (DCMD_PROC_ASINFO), and thread status (DCMD_PROC_TIDSTATUS) exactly as `proctool` did. Fill every field of the process snapshot contract. Write `latest.json.tmp` then rename to `latest.json`.
- Edge behavior: if a process disappears during the read, skip it silently. If `/proc/<pid>/ctl` cannot be opened, skip it and count skipped processes in a top-level integer field `skipped`.
- Inputs: `/proc`. Outputs: `/data/tmp/qs/latest.json`.
- Acceptance: file updates every second; contains `procnto-smp-instr` as pid 1; valid JSON (host teammate confirms by parsing).

### Task T1-2: Learn and monitor modes
- What to build: `procmon --learn 60` records for 60 s the set of (name, cmdline, uid) seen and writes `baseline.json`. `procmon --monitor` loads `baseline.json` and refuses to start (exit code 2, message to stderr) if the file is missing.
- Outputs: `/data/tmp/qs/baseline.json`.
- Acceptance: after a 60 s learn on a quiet system, monitor mode starts with no P1 alerts for 30 s.

### Task T1-3: Poll rules P1–P5
- What to build: implement P1–P5 exactly as in the BUILD.md Rule Catalog, with thresholds read from `rules.json` (if the file is missing, use the defaults written in the catalog). Each trigger appends one alert line to `alerts.jsonl` using the alert contract, `source` = `poll`. Do not repeat the same rule for the same pid more than once per 30 s.
- Acceptance: running simulators S1–S4 (below) produces exactly one alert of the matching rule each.

### Task T1-5: Simulators S1–S4 (harmless)
- S1: starts one uniquely named long `sleep` process that is not in baseline (expects P1).
- S2: starts a process that allocates and touches memory in steps up to about 100 MB then holds it for 20 s (expects P2). Memory is released on exit.
- S3: starts a process that creates 20 idle threads quickly and holds them for 20 s (expects P3).
- S4: copies `sleep` to `/data/tmp/qs/sim/` under a new name and runs it from there (expects P4).
- Each script prints one line saying what it is about to do, and cleans up everything it created on exit.
- Files: `sim/s1_new_process.sh` through `sim/s4_run_from_tmp.sh` (S2/S3 may use a tiny helper compiled from a `sim` source file you add ONLY inside `target/src/` as `memhog.c` and `threadhog.c`; add them to the Makefile).

### Task T2-0: Trace proof (time-box 45 minutes)
- What to build: `trace_config.c` that calls `TraceEvent()` to add the PROCESS class and the SEC class (and SYSTEM MMAP/MAPNAME if easy), sets the emit mode, and starts tracing, following the SAT tutorial pattern (`all_classes`, `five_events`). Run `tracelogger` in daemon mode writing `/data/tmp/qs/trace/trace_<n>.kev`. Pull the file to the host, run `traceprinter.exe -f`, and confirm lines containing `PROCCREATE_NAME` appear after you start a new process.
- `VERIFY:` tracelogger flags, whether `TraceEvent()` must be called from a separate process, and how to restart tracelogger per capture.
- Acceptance: a `traceprinter` output file in `docs/` (sample) showing at least one PROCCREATE_NAME line for a process you launched. If not achieved within 45 minutes, STOP T2 entirely and record "trace path not completed" in `docs/evidence.md`.

### Task T2-2 (target part): Simulators S5, S6
- S5: starts 25 short `sleep 5` processes within 3 s (expects K1).
- S6: runs `rogue_attach` which registers a path such as `/dev/qs_rogue` for 10 s then exits (expects K2). Registration failure must print the error and exit non-zero.
- Acceptance: with tracing active, traceprinter output shows a PATH_ATTACH line for S6 and many PROCCREATE_NAME lines for S5.

### Task T3-2 (target part): Extra simulator S7 (optional)
- Runs a program that dlopen()s a copied shared object from `/data/tmp/qs/sim/` (expects K4). Skip if no suitable `.so` exists without writing new library code.

## Contracts You Must Honor
Process snapshot, alert, config, and working-directory contracts in BUILD.md. Alert lines are one JSON object per line, UTF-8, `\n` terminated, flushed after every write.

## DO NOT
- Do not build anything outside your scope list.
- Do not modify files owned by the host teammate.
- Do not change the shared contract definitions.
- Do not add packages without updating the master BUILD.md first.
- Do not write to any directory except `/data/tmp/qs/`.
- Do not store credentials anywhere.
