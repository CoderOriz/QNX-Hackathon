# INTEGRATION.md — Merge Rules & Interface Contracts

> Read this before merging any branch.

## Time Plan (IST; deadline is 12:30 am IST on Dec 16 = 2:00 pm ET Dec 15, confirm on the Devpost countdown)
| By (IST) | Milestone |
|----------|-----------|
| 6:30 pm | T0 done; T1-1 and T1-2 running on target |
| 8:00 pm | T1-3 rules and T1-4 host view working with S1–S4 |
| 8:30 pm | HARD STOP for new features unless T2-0 is already proven |
| 9:30 pm | Video recorded and uploaded to YouTube |
| 10:30 pm | Devpost form submitted (buffer 2 hours) |
Anything not demonstrated by 8:30 pm is left out of the README and the video.

## Integration Order
1. T0 repo skeleton (host teammate) so Devesh can push.
2. T1-1/T1-2 target poller (Devesh), because everything else reads `latest.json`.
3. T1-4 host puller (teammate) against the real file, not a mock.
4. T1-3 rules and T1-5 simulators (Devesh).
5. T1-6 submission package. After this, the project is submittable.
6. T2-0 trace proof (Devesh, 45 min box) → T2-1/T2-2 (teammate parses, Devesh simulators S5/S6).
7. T3, T4 only if the earlier step is demonstrated.

## Interface Contracts
- Target → host: files only, under `/data/tmp/qs/`: `latest.json` (rewritten each second), `alerts.jsonl` (append-only), `trace/*.kev` (new files). Transport: SFTP over SSH, pull every 2 s.
- Host → target: none. The host only reads from the target; config is copied to the target by Devesh via the deploy steps.
- Alert and event field names are fixed by BUILD.md. If either side needs a new field, add it to BUILD.md first and tell the other person.

## Merge Rules
- Branches: `target/<task-id>` (Devesh), `host/<task-id>` (teammate). Merge to `main` by the owner of the folder only.
- Before merging: run on the real target and paste the actual output into the PR description or `docs/evidence.md`.
- Commit often; the submission repo must contain everything needed to rebuild.

## What Each Agent Must NOT Touch
| File/Module | Owner | Others must not modify |
|-------------|-------|------------------------|
| `target/`, `sim/`, `config/rules.json` | Devesh | yes |
| `host/`, `README.md`, `docs/`, `demo/`, `LICENSE`, `config/allowlist.json` | Teammate | yes |
| `BUILD*.md`, `INTEGRATION.md` | Devesh | yes |

## Demo Path (under 3 minutes)
1. (0:00) Title and one sentence: behavioral breach tracker on QNX 8.0. Show `uname -a` on the target. [target]
2. (0:20) Start `procmon --monitor`; dashboard/terminal shows live processes and zero alerts. [target + host]
3. (0:40) Run S1: NEW_PROCESS alert appears. [sim + host]
4. (1:00) Run S2/S3: memory and thread spike alerts. [sim + host]
5. (1:25) Run S4: HIGH alert for execution from a writable path. [sim + host]
6. (1:50) If T2 works: run S5/S6, show spawn burst and rogue path alerts with `traceprinter` evidence. [trace + host]
7. (2:30) One slide: how it uses QNX (/proc devctl, instrumented kernel, SAT classes), limitations, what's next. [host]

## Known Integration Risks
| Risk | Mitigation |
|------|------------|
| Trace events do not appear (earlier test showed only a header) | T2-0 is a 45-minute box; on failure ship T1 only and state it honestly |
| Dashboard not ready | Terminal view from T1-4 is a valid demo |
| `latest.json` read mid-write | Target writes temp file then renames |
| Teammate lacks QNX access | Host work only needs SFTP/SSH to the target and the SDK's `traceprinter.exe` |
| Credentials leak into repo | Env vars only; `.gitignore` host/out; teammate reviews diff before every push |
| Overclaiming | README limitations section is mandatory; banned phrases listed in BUILD.md |
| Deadline timezone mistake | Check Devpost countdown now; aim to submit by 10:30 pm IST |

## Submission Checklist
- [ ] New public repo, MIT license visible in About
- [ ] Repo shows it builds/runs on QNX 8.0 (Makefile, qcc steps, sample output)
- [ ] README: QNX version, target, toolchain, build and run steps
- [ ] Text description naming QNX evidence files/functions
- [ ] Video under 3 minutes, public on YouTube, no copyrighted music
- [ ] One category selected: Automotive & Mobility
- [ ] Codelab URL entered if T4-3 exists
- [ ] Team members all 18+, one Representative submits
