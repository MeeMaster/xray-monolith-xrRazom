# Ledger: docs/audits/xrr_actor_pstor_stage0_results.md

Package S, target `docs/guides/session_lifecycle.md` "Actor pstor and m_data". Prefix `PS` (PS11+;
PS10 is unused).

## 1. Verdict

**HISTORY** (confirmed). It is the raw result of a one-off measurement run (2026-08-13) whose two failures
were resolved by decisions now in code (rule 4 families compiled into `sync/xrr_pstor_essentials.cpp`
`ESSENTIAL_FAMILIES`; no periodic `save_state` fire — `sync/xrr_peer_mdata.cpp` `xrr_peer_mdata_tick`).
The scope's note "size numbers still quoted → guide" holds for one number only (below); move it as a
measured decision input, not as a mechanism fact.

## 2. Facts to fold

Measurements, not code. Only these are worth carrying:
- **`save_state` registry fire cost: 51 ms / 180 subscribers (GAMMA solo, early save), 70 ms / 182 with a
  peer; 3 ms / 72 vanilla solo, 10 ms with a peer** (§5). This is the reason the m_data channel never fires
  on a timer and fires only at boundaries (prime at world-ready, session end, `LOAD_LEVEL`).
  **[missing]** → guide "Decisions" as the measured reason. Mark it as an early-save measurement; the
  mature-save number was never taken.
  Still quoted at: `docs/designs/session/xrr_actor_pstor_ownership.md` (§7, §7c), 
  `docs/designs/peer-authority/xrr_peer_mdata_sweep.md:307`,
  `docs/audits/shipped_host_save_considerations_2026-10-17.md:51`. No code comment quotes a number;
  `sync/xrr_peer_mdata.h` (`xrr_peer_mdata_tick` comment) says only "scales with online-NPC count".
  Still true? Unverifiable from the tree (runtime, depends on the mod set; see PS13 below and §8a of the ownership ledger).
- **Bucket caps hold with large margin:** peer capture preview 37 keys / ~1.4 KB and 25 keys / ~0.9 KB
  against 256 keys / 4 KB per value / 64 KB per bucket (§7.3). The caps are still those values
  (`sync/xrr_peer_pstor.h` `XRR_PEER_PSTOR_*`). **[missing]** — optional, one clause at most; the guide
  only needs the caps.
- **m_data heavy keys are all world-class** (`game_object`, `se_object`, `trade_manager`, …); the non-world
  remainder was 33–40 KB, the visible per-player candidates small (`skills_levels` 722 B) (§4). Supports
  the 64 KB total cap; the per-key m_data cap is now 32 KB (`XRR_PEER_MDATA_VALUE_MAX`, not in the doc).
  No guide fact needed.
- **World m_data tables populate lazily** (`treasure_manager` 7 B at load → 13 KB after a save, §7.5):
  any manifest boundary check must read an after-save state, not a load-time one. **[missing]**, useful as
  a one-line testing note if the guide keeps a test list; otherwise drop.
- **Only task-id keys refresh mid-session** (the `TASK_UPDATE` rider); `drx_sl_*` and other non-task
  essentials reach a peer at join only (§7.5). Verified: `net/xrr_rpc_pda.cpp` `write_task_pstor_family`
  is the only mid-session host→peer pstor writer. **[missing]** (also listed in the ownership ledger).

## 3. Decisions worth keeping

- Rule 4 exists because of §1: `drx_sl_*` (storyline cursor; `axr_task_manager.script` builds a task id
  from `drx_sl_current_honcho`) and `drx_df_*_relations` (faction matrix, world state in the actor pstor)
  must sync down and must never be captured into a peer's bucket. Covered in the ownership ledger §3.
- `drx_sl_task_giver_<npc_id>` carries an entity id in the *key*; safe because it names a host/world NPC
  under the shared id space. Worth one clause beside rule 4. **Not in the guide.**

## 4. Open items / known gaps

| Item | Code confirms open? | In-game status claimed by source | Home |
|---|---|---|---|
| Mature GAMMA save: pstor key upper bound and true `save_state` fire cost unmeasured (§6) | n/a (measurement) | unmeasured | memory open item (or guide known gaps: "fire cost measured on an early save only") |
| Long-session peer own-write set never observed (§6) | n/a | not observed | drop (caps verdict stands; harness gone) |
| `xrr_drx_wipe_done` (§1c): dead xrRazom key in long saves, no writer or reader | yes: zero hits in `src/`, `xrRazom/`, `gamedata/` | — | drop: under the allowlist it is per-player, never sent; harmless residue in old saves |
| `next_clean` (§1c): `release_npc_inventory.script` day counter, host housekeeping | under the allowlist it is per-player: a peer's copy is captured into its bucket | — | drop, or one row in package G's B4 notes if a peer runs that sweep (not checked here) |
| Harness cosmetic bug (`connected=` printed `XrrIsConnected()` on the host) (§7.5) | moot, harness not in tree | — | drop |

## 5. Contradictions

- **PS11 "today" numbers.** §Headline / §7.1: `JOIN_ACTOR_PSTOR` "today" ships 74 / 35 keys under the old
  denylist. That is the pre-Stage-1 code (`pstor_strip_key` on the actor path); the code now ships
  essentials only (`sync/xrr_join_sync.cpp` `XrrJoinSync::actor_pstor`). Not a code contradiction — the
  doc describes code that is gone. The log line it quotes, `SyncJoinActorPstor: 74 entries`, is now
  `SyncJoinActorPstor: N essentials (M dropped by ownership filter)`.
- **PS12 rule 4 = "extension table".** §1e: rule 4 is the extension table. Code: rule 4 is the compiled
  `ESSENTIAL_FAMILIES`; the table was removed. Doc stale.
- **PS13 per-NPC binders.** §5: the subscriber list "is dominated by `bind_stalker` / `bind_monster` /
  `bind_trader` registering `self`". In vanilla `bind_stalker.script` is the actor binder and
  `bind_monster.script` registers no `save_state` (checked in the unpacked base scripts). Whether GAMMA's
  overrides register per-NPC binders cannot be told from the tree. Cannot tell whether doc or reading is
  wrong; the measured 51–70 ms stands as a number either way.

## 6. In-game test status (claims, verbatim-ish)

- "Verdict: G0 FAILS on two criteria" (criteria 1 essentials completeness, 5 `save_state` fire); "Criteria
  3 (task-ltx) and 4 (peer caps) pass".
- §2: task-id resolution "PASSES" — 47 ltx hits, 0 misses on all runs, including DRX dynamic tasks.
- §7.2: classifier parity host↔peer "runtime-confirmed" (runs C, D).
- §7.1: finding-#3 clobber (host limb HP on the peer) "caught live (D)" — under the old filter.
- Runs A–D: four 2026-08-13 sessions, ~25–30 s joined each; run B's after-save dump "never fired".
- §6: mature GAMMA save and long-session peer own-writes "still unmeasured / not observed".

## 7. Drop list

Everything except the four measurements in §2: run table, headline table, §1a–§1d key-by-key analysis,
§3 id-candidate review, §4 sizing breakdown, §5 narrative, §6, §7.1–§7.5 detail, both appendices (key
inventories of two specific saves), the harness reproduction note (the `.diff` has its own ledger).

## 8. Code findings

(a) None (the doc names no code comment). (b) None found.

## 9. Stale claims in other docs

- `docs/audits/shipped_host_save_considerations_2026-10-17.md:51`: "`save_state` alone takes 51–70 ms on
  GAMMA" — the measured number from this audit, early save; fine as a citation, but it should say it is an
  early-save measurement (mature saves are higher by the audit's own reasoning). Owner: whichever package
  takes that audit.
- `docs/README.md:183` row for this file — goes when the file is deleted (phase 3).
