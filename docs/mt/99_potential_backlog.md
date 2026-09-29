# Post-MT-merge — POTENTIAL backlog (candidates, not commitments)

Date: 2026-07-05. Collects every action candidate that fell out of the
post-merge investigation (docs 93–98) in one place. **Nothing here is
decided or scheduled** — each item is a proposal with its source doc; pick
per session priorities. Per repo discipline, no code item gets committed
before in-game verification.

## 1. Code fixes (bugs found by the audits)

| # | item | source | size | urgency signal |
|---|---|---|---|---|
| C1 | Particle UAF: store `intrusive_ptr<CParticlesObject>` in `TimedParticle` + wire the never-called `xrr_cleanup_monster_ability_effects()` into `reset_level_state` | 95 §6 | S | real UAF, trigger = ability effect within ~5 s of level change / save load |
| C2 | uid maps (`s_host_to_uid`/`s_uid_to_host`): add `xrSRWLock` or pre-mint on main at entity-online | 95 §5 | S | only non-temporal race found; lazy-mint-on-read makes readers writers |

## 2. Guard / instrumentation candidates (debug-build)

| # | item | source | size |
|---|---|---|---|
| G1 | Owner-thread assertion at `XrrRpcDispatcher::dispatch_pending`/`dispatch_one` and `CScriptEngine::lua()` entry | 95 §7, 80 §4 | S |
| G2 | Thread+phase assertions in `ai_broadcast()` mutation/iteration and mirror-registry mutation entry points | 95 §7 | S |
| G3 | Session-start log line with both sides' `mt_*` + Class-P cvar values (host + peer logs) — makes every future A/B report interpretable | 98 §4 | S |
| G4 | Overdue-ms peak counter in `ProcessStep` (**only if** re-baseline H2 fails — SchedulerLog gives a coarse version for free) | 97 §4 | S, conditional |
| G5 | Retune perf-probe stutter thresholds / phase shares for the post-MT main-thread profile | 97 §3 | M |

## 3. Validation (next sessions)

| # | item | source |
|---|---|---|
| V1 | Join smoke test, MT defaults ON: fresh join, same-level rejoin, cross-level both directions, host save-load (`auth_replace`) | 94 next-actions, 96 §5.5 |
| V2 | Scheduler re-baseline Phases M0–M4 (+ hypotheses H1–H4; M0 becomes the new absolute baseline) | 97 §4 |
| V3 | `scheduler_flush` window check during a peer join (`SchedulerLog 1` — flag must clear after load screen) | 96 §2 |
| V4 | A4 peer-bubble vision check: NPCs far from host acquire/engage the peer proxy at expected ranges | 94 §A4 |
| V5 | Nameplate jitter watch (mt_calc_bones bone race — cosmetic; fallback `mt_calc_bones 0` if reported) | 94 §B2 |

## 4. Deferred / decision-pending

| # | item | source | trigger to activate |
|---|---|---|---|
| D1 | HELLO-time Class-P cvar sync (host broadcasts ballistics cvars, peers apply for session) | 98 §1 | a real damage-fairness complaint |
| D2 | Raise shipped `scheduler_batch_size` default | 97 H1 | ItemsBatch pins at 256 in normal play |
| D3 | Plan 2 Stage D (adaptive bubble) with re-baseline data | 97 H2 | fShedulerLoad pinned at 66 with full bubble |
| D4 | Re-scope plan 6 (peer-authoritative crow) around UpdateCL/main-thread cost only | 97 H3 | H3 confirmed |
| D5 | Clamp `al_switch_distance` to config value during sessions | 98 §2 | if mid-session console tuning causes reports (A4 coupling) |
| D6 | develop-mt reconciliation (merge-strategy Stage 4) | 90 | unchanged, still deferred |

## 5. Process / docs hygiene (per upstream tag merge)

- Re-run the gamedata script check for MT-side Lua utilities (94 §B3).
- Re-run the cvar classification if new MCM panels appear (98 §4).
- Refresh the doc 93 inventory delta + doc 92 conflict map per doc 91 prompts.
- One paragraph in user-facing setup notes: host AI settings apply to the
  session; keep ballistics settings matched (98 §4).
