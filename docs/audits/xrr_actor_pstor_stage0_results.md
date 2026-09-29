# Stage 0 results — actor-pstor measurement pass

Companion to `xrr_actor_pstor_ownership.md` §3a. Harness:
`xrRazom/gamedata/scripts/xrr_dbg_pstor.script` (read-only, log-only) — removed from the
deployed set 2026-08-14, preserved as `docs/designs/session/xrr_dbg_pstor_patch.diff`; `git apply` it to
reproduce any measurement below.

**Verdict: G0 FAILS on two criteria** (unchanged by the with-peer runs).
Essentials v1 drops two host-owned key families (§1), and the `save_state`
registry fire is 51–70 ms on GAMMA — an order of magnitude over the budget the
60 s cadence assumed (§5). Criteria 3 (task-ltx) and 4 (peer caps) pass; the
with-peer evidence is §7. Stage 1 does not start until §1 and §5 are resolved.

## Runs captured

| Run | Machines (each identified by its own `steam init context` line) | Save | Level |
| --- | --- | --- | --- |
| A | `D:\Games\Anomaly xrRazom\bin`, solo | long-running | `l05_bar` |
| B | `D:\Anomaly\bin` (GAMMA host, MO2), solo | near new-game start | `l01_escape` |
| C | run-A host + peer `D:\Games\Anomaly xrRazom Peer\bin` | same save as A | `l05_bar` |
| D | run-B host + peer `D:\Games\Anomaly GAMMA Peer\bin` | same save as B | `l01_escape` |

Runs C/D: peer joins, host saves, both quit cleanly (~25–30 s of joined
session). Logs archived out of the truncation window before analysis.
Run B's "after save" dump never fired — the session was quit ~4 s after the save,
before the deferred dump got an actor update. The `save_state` timing (the
measurement that needed the save) landed regardless. Run C/D host inventories
are identical to A/B (same saves); §7 reports only what the peers add.

## Headline numbers

| | Run A (Anomaly, long) | Run B (GAMMA, early) |
| --- | --- | --- |
| pstor keys held | 76 (~4274 B) | 36 (~1717 B) |
| `JOIN_ACTOR_PSTOR` **today** | 74 keys, ~4212 B (~5 chunks) | 35 keys, ~1694 B (~3 chunks) |
| under **essentials v1** | 37 keys, ~2843 B (~4 chunks) | 10 keys, ~805 B (~1 chunk) |
| STOPS / STARTS | 37 / 0 | 25 / 0 |
| task keys: ltx hits / misses | 37 / 0 | 10 / 0 |
| `m_data` | 81 keys, 1 549 920 B | 186 keys, 304 072 B |
| `m_data` non-world remainder | 70 keys, 39 880 B | 175 keys, 32 825 B |
| `save_state` fire | **3 ms** / 72 subscribers | **51 ms** / 180 subscribers |

## 1. Essentials v1 drops two host-owned families — G0 criterion 1 FAILS

Of run A's 37 STOPS entries, **33 are host-owned**, not per-player. Only 3 are
genuinely per-player. Run B is cleaner but still drops 13 of 25 wrongly.

### 1a. `drx_sl_*` — DRX Story Lines quest state (25 keys in A, 5 in B)

Not a mod: DRX Story Lines is integrated into base Anomaly's own scripts, and its
readers are exactly the peer-side class §3 enumerates.

| Key | Reader | Why it must replicate |
| --- | --- | --- |
| `drx_sl_task_giver_<npc_id>` (20 in A) | `dialogs.script:91` precondition | gates whether a giver offers a task at all |
| `drx_sl_current_task_number`, `drx_sl_total_task_number` | `dialogs.script:158` precondition | end-of-storyline gate |
| `drx_sl_current_honcho` | `axr_task_manager.script:283`, `dialogs.script:431`, `xr_effects.script:723/744` | **constructs the task id** `drx_sl_<honcho>_default_task` |
| `drx_sl_current_task`, `drx_sl_start_task` | storyline advance | task-id values |

`axr_task_manager:283` is the sharpest case: the peer builds a task id out of this
value. Drop it and the peer resolves a different task than the host.

Note `drx_sl_task_giver_<npc_id>` embeds an **entity id in the key name** — the
first such case seen. Under the shared id space the name is stable across
machines, so it replicates safely, but §7a currently only reasons about ids in
*values*.

### 1b. `drx_df_*_relations` — faction relations (8 keys in both runs)

Written and read by `game_relations.script:202-213`
(`set_factions_community` / `get_factions_community`), seeded by
`ui_mm_faction_select.script:242` and `warfare.script:68`. This is **world state
persisted in the actor pstor** — host-authoritative, and already replicated
live by the relations matrix sync.

Under the current model, PER-PLAYER means both "stops replicating" *and* "is
captured into the peer's own PeerDb bucket". For world state the second half is
actively wrong: the peer would persist a private fork of the faction matrix and
restore it over the host's at every rejoin.

**This is a model gap, not an extension-table line.** §2 states the rule as *"iff
the host's **quest layer** owns it"* and §11 puts WORLD-class state out of scope —
but `drx_df_*` proves world state does live in the actor pstor. Either ESSENTIALS
broadens to "the host owns it" (quest layer *or* world), or the model gains a
fourth class that syncs down and is never captured. Needs a decision before
Stage 1.

### 1c. Two singles

- `next_clean` (A, value 27) — `release_npc_inventory.script:22/36`, the day
  counter for the periodic NPC-inventory release sweep. Host housekeeping; a peer
  must not run that sweep at all (B4 class). Capturing it per-peer is meaningless
  at best.
- `xrr_drx_wipe_done` (A, `true`) — **ours, and dead**: zero hits across `src/`,
  `gamedata/`, `xrRazom/`, `3rd party mods/`, and the vanilla reference. A removed
  xrRazom feature's residue, still shipping to every joining peer. Two lessons:
  pstor keys are never GC'd, and our own key skipped the `xrr_local_` prefix.

### 1d. What was correctly classified

Run B's `health.*` / `timedhp.*` (12 keys, GAMMA Body Health) land in STOPS
exactly as designed — that is `PEER_PERSISTENCE.md` finding #3, the live limb-HP
clobber, correctly identified. Run A's `toolkit_reward_count` / `_last` likewise.

### 1e. Only one allowlist rule actually fired

All 47 essentials across both runs matched **rule 1 (task-ltx)**. Rules 2
(`*_target_id`), 3 (the named literals) and 4 (extension table) hit **zero** keys
in either save. They are not disproven — those keys simply were not present — but
the measured allowlist rests entirely on one rule, and §3's literal list is so far
unexercised evidence.

## 2. Task-id resolution holds — G0 criterion 3 PASSES

`TASK-LIVE-ONLY` is empty in both runs: 47 ltx hits, 0 misses. Every task-id key
present resolved as an ltx section, including the dynamically generated ones
(`simulation_task_19/23/25/49/88/95/149`) and DRX Story Lines' own task ids
(`drx_sl_jup_a6_freedom_leader_task_3_fetch_count`). §4.2's assumption stands as
written; no amendment needed.

## 3. Id-bearing values — G0 criterion 2, reviewed

41 flagged in A, 6 in B. Hand review:

- **Noise (majority):** `*_fetch_count` keys whose small integer value happens to
  collide with a live low id (`9(anomal_zone)`, `10(breakable_object)`). Not
  references.
- **Tier 1, safe:** ids inside task-id tables — `target_id=19707(sim_default_duty_1)`,
  `squad_id=27373(simulation_chimera)`, `smart_id=1676(smart_terrain)`. Host/world
  entities, stable under the shared id space, host-redelivered every join.
- **New shape:** `drx_sl_task_giver_<id>` — id in the *key*, see §1a.

No peer-item references (§7a tier 2, the destructive class) appeared in either
save. That is a "not observed", not a "does not exist" — neither run had a peer.

## 4. m_data sizing — the 64 KB cap holds

The heavy keys are all WORLD-class, i.e. exactly what §7's manifest must exclude:
`game_object` (637 KB in A), `se_object` (535/96 KB), `trade_manager`,
`world_itm_on/num`, `dyn_anomalies`, `RF_stashes`, `workshop`.

Strip those and the **entire** remainder is 39.9 KB (A) / 32.8 KB (B) — and the
manifest is a subset of the remainder, since much of it is still world state
(`tb_relations`, `artefacts_spawned_time`, `weather_manager`, `jobs_guide`,
`smr_*`, `disguise_npcs_memory`). Visible PER_PLAYER candidates in B are small:
`skills_levels` 722 B (the G6 canonical gate), `drink` / `sleep` 157 B each,
`soulslike`, `inspected_weapons`. The 64 KB blob cap has a large margin.

## 5. `save_state` fire cost — G0 criterion 5 FAILS

**51 ms across 180 subscribers on GAMMA solo, 70 ms across 182 with a peer
connected (run D)**, versus 3 ms solo / 10 ms with-peer across 72 on vanilla
Anomaly. The criterion was single-digit ms.

Worse than the raw number: the subscriber list is dominated by `bind_stalker` /
`bind_monster` / `bind_trader` registering `self`, so the cost scales with **online
NPC count**, not manifest size. Run B measured this on `l01_escape` early game —
a mature GAMMA save in a populated area is the upper bound, and it is above 51 ms.
The surrogate pays for ~180 callbacks to harvest maybe ten manifest keys, and the
registry gives no way to invoke a subset (callbacks are anonymous function values).

The 60 s cadence is not viable. §7's own fallback — leave / transition-only plus a
coarser periodic — is the remaining option, and "coarser" needs to be sized against
the mature-save number, not this one.

## 6. Still open

- **Mature GAMMA save** (§3a run point 2) — runs B/D are early-game. The mod-key
  upper bound, and the true `save_state` fire cost, are both still unmeasured
  (and no long-running GAMMA save will exist for some time). Run A/C is a long
  save but on vanilla Anomaly, so it bounds vanilla keys only. Consequence: the
  Stage 2 cadence decision cannot wait for the upper bound — it must be
  conservative (leave/transition-only) rather than sized against a number.
- **Long-session peer own-writes** — the §7 peers lived ~30 s and wrote nothing
  of their own; the steady-state own-write population (GAMMA Body Health's 12
  limb keys, skill/thirst timers, …) is bounded by the same mods that write
  host-side, so the caps verdict (§7.3) stands, but the actual set has not been
  observed. Any future play session with the toggle on + a manual
  `run_string xrr_pstor_dump()` before leaving closes this — nice-to-have, not
  gating.

## 7. Runs C & D — the with-peer pairs

### 7.1 The peer's pstor is exactly the join snapshot

Both peers dumped at first update holding **precisely the delivered key set and
nothing else**: run C peer n=74 (`JoinActorPstor: applied 74/74` in 5 chunks,
host `SyncJoinActorPstor: 74 entries (5 chunks)`), run D peer n=35
(`applied 35/35`, 2 chunks). The two host keys stripped today
(`drug_psy_blockade_expiration`, `s_kill_count` in C) were correctly absent on
the peer. Apply completed before the dump fired in both runs (C: apply at log
line 3388–3392, dump at 3515; D: apply 1.4 s before the dump) — the dump
observes post-join state, as intended.

**The finding-#3 clobber, caught live (D):** the GAMMA peer's
`health.*` / `timedhp.*` values are byte-identical to the host's
(head/torso=11, limbs=5, timedhp=0) — a freshly spawned peer actor wearing the
host's limb-damage state, delivered 1.4 s earlier by the join snapshot.

### 7.2 Classifier parity host↔peer — §4.2's requirement, now runtime-confirmed

The peer-side prototype produced **byte-identical STOPS lists** and identical
counts to its host in both runs (C: STOPS=37, ltx 37/0; D: STOPS=25, ltx 10/0;
STARTS=0 and TASK-LIVE-ONLY empty on all four machines). The task-ltx lookup
answers the same on a peer as on its host — the property Stage 1's shared
classifier depends on.

One diagnostic asymmetry, noise-level: the peer resolves fewer `id?=`
candidates than the host (C: 34 vs 41; D: 5 vs 7) because the peer's alife
population at first update is smaller. The id-candidate probe is hand-review
tooling only; no design impact.

### 7.3 Peer capture-set sizing — G0 criterion 4 PASSES

The capture-set preview (the peer's non-essential keys) is 37 keys / ~1.4 KB
(C) and 25 keys / ~0.9 KB (D) against caps of 256 keys / 4 KB per value /
64 KB per bucket. Two caveats, both shrinking the real number: these keys are
host-delivered (under Stage 1 they never arrive), and the peers' own writes in
~30 s were zero. The steady-state own-write set is bounded by the same
per-player mod writers measured host-side — same order of magnitude. The caps
stand as designed.

### 7.4 Peer m_data is a near-empty local skeleton

C peer: 13 keys / 28.4 KB; D peer: 21 keys / 24.2 KB — dominated by a local
`se_object` (22–26 KB, WORLD-class, manifest-excluded). Non-world remainder is
~2 KB. This confirms §7-of-the-design's premise ("today a peer's `m_data` is
empty all session") and previews a Stage 2 blob well under the 64 KB cap.

### 7.5 Incidental findings

- **World m_data tables populate lazily.** `treasure_manager` grew 7 B (empty
  stub at load) → 13 052 B / 1182 caches (D host) and → 8 744 B / 707 caches
  (C host) between the first-update and after-save dumps. Manifest boundary
  checks (gate G7) must run against an after-save dump, not a load-time one.
- **Harness cosmetic bug:** the dump header's `connected=` prints
  `XrrIsConnected()`, a peer-only predicate — host headers read
  `connected=false` even with a peer attached. Host-side context needs
  `XrrIsHosted()`. Fix before the harness is reused for Stage 1 gates.
- **Chunk estimate validated:** predicted ~5 / ~3 chunks, actual sends 5 / 2 —
  the sizing model is accurate enough for cap decisions.
- **Mid-session staleness of non-task keys (pre-existing, unchanged):** only
  task-id keys refresh mid-session (the `TASK_UPDATE` rider); everything else —
  including the §1a `drx_sl_*` storyline cursor — reaches the peer at join
  only. A storyline advance mid-session does not update the peer's copy today,
  and the allowlist design neither fixes nor worsens that. Noted so §1's
  "must replicate" is read as "must replicate at join", not as a new
  mid-session stream.

## Appendix A — run B (GAMMA) full classified inventory, 36 keys

```
ESS  (10, all rule task-ltx)
  simulation_task_49          table f=7 ~204B  {target_id=19707,item_1_sec='quest_package_6',target_comm='dolg',...}
  esc_m_trader_task_2         table f=5 ~196B  {target_id=28105,target_comm='bandit',lvl_target='k01_darkscape',...}
  simulation_task_149         table f=4  ~90B  {scripted=false,squad_id=27373,is_enemy=true,smart_id=1676}
  esc_2_12_stalker_fanat_task_2_fetch  string  ~56B 'af_dummy_battery'
  simulation_task_88_fetch    string     ~54B  'mutant_part_chimera_kogot'
  esc_m_trader_task_3_fetch   string     ~42B  'bandit_patch'
  esc_m_trader_task_3_fetch_count  number ~42B 9
  simulation_task_88_fetch_count   number ~41B 3
  simulation_task_95_fetch_count   number ~41B 3
  simulation_task_95_fetch    string     ~39B  'hide_flesh'

PER — misclassified, host-owned (13)
  drx_sl_current_task         string ~64B 'drx_sl_jup_a6_freedom_leader_meet_task_1'
  drx_sl_start_task           string ~54B 'drx_sl_esc_m_trader_start_game_1'
  drx_sl_current_honcho       string ~47B 'jup_a6_freedom_leader'
  drx_sl_current_task_number  number ~37B 2
  drx_sl_total_task_number    number ~35B 9
  drx_df_actor_killer_actor_isg_relations   number ~50B -4000
  drx_df_actor_isg_actor_killer_relations   number ~50B -4000
  drx_df_actor_killer_isg_relations         number ~44B -4000
  drx_df_killer_actor_isg_relations         number ~44B -4000
  drx_df_actor_isg_killer_relations         number ~44B -4000
  drx_df_isg_actor_killer_relations         number ~44B -4000
  drx_df_isg_killer_relations               number ~38B -4000
  drx_df_killer_isg_relations               number ~38B -4000

PER — correct (13)
  health.head/torso/leftarm/rightarm/leftleg/rightleg      number  5  (6 keys, ~22-26B)
  timedhp.head/torso/leftarm/rightarm/leftleg/rightleg     number  0  (6 keys, ~23-27B)
  s_kill_count                                             number  0  (already STRIP today)
```

## Appendix B — run A (Anomaly) essentials, 37 keys, all rule task-ltx

`bar_dolg_general_petrenko_stalker_task_4_fetch_count`, `bar_dolg_leader_task_1_fetch_count`,
`bar_dolg_leader_task_4`, `bar_visitors_barman_stalker_trader_task_1_fetch_count`,
`bar_visitors_barman_stalker_trader_task_2`, `bar_visitors_barman_stalker_trader_task_4_fetch_count`,
`bar_visitors_barman_stalker_trader_task_5`, `baraholka_trader_night_task_1_fetch_count`,
`drx_sl_jup_a6_freedom_leader_task_3_fetch`, `drx_sl_jup_a6_freedom_leader_task_3_fetch_count`,
`drx_sl_mar_smart_terrain_base_stalker_leader_marsh_task_3_fetch_count`, `esc_m_trader_task_2`,
`esc_m_trader_task_3_fetch_count`, `esc_smart_terrain_5_7_loner_mechanic_stalker_task_1_fetch`,
`hunter_gar_trader_task_2_fetch_count`, `jup_b220_trapper_task_1`, `jup_b220_trapper_task_2`,
`jup_b220_trapper_task_3_fetch_count`, `jup_b220_trapper_task_4_fetch`,
`jup_b220_trapper_task_4_fetch_count`, `jup_b6_scientist_tech_task_2_fetch_count`,
`lttz_ll_medical_supplies_fetch_count`, `mar_base_stalker_barmen_task_3_fetch_count`,
`mar_smart_terrain_base_doctor_task_1_fetch_count`, `mar_smart_terrain_base_doctor_task_2_fetch_count`,
`mar_smart_terrain_base_doctor_task_3_fetch_count`,
`mil_smart_terrain_7_10_freedom_trader_stalker_task_1_fetch_count`,
`mil_smart_terrain_7_10_freedom_trader_stalker_task_4_fetch_count`,
`mil_smart_terrain_7_7_freedom_leader_stalker_task_5_fetch_count`,
`mil_smart_terrain_7_7_freedom_leader_stalker_task_6_fetch_count`, `simulation_task_19_fetch_count`,
`simulation_task_23_fetch_count`, `simulation_task_25_fetch_count`, `snitch_top_10_task`,
`yan_stalker_sakharov_task_1_fetch_count`, `yan_stalker_sakharov_task_2_fetch_count`,
`zat_a2_stalker_barmen_task_2_fetch_count`

Run A's PER set: the 25 `drx_sl_*` and 8 `drx_df_*` of §1a/§1b, plus `next_clean`,
`toolkit_reward_count`, `toolkit_reward_last`, `xrr_drx_wipe_done`,
`drug_psy_blockade_expiration` (already STRIP), `s_kill_count` (already STRIP).
