# Actor-pstor ownership: host essentials down, peer's own pstor into PeerDb

**Status: implemented — Stages 0–3 shipped and merged (PR #25).** The per-stage "uncommitted"
and "gate pending" notes in the table below are as built at the time; the residuals still open are
in "Open after Stage 2" (§7b) and §7c's verification. How it works now:
[session_lifecycle.md](../../guides/session_lifecycle.md#actor-pstor-and-m_data). Stage 0 ran 2026-08-13
(4 runs, solo + with-peer, Anomaly + GAMMA) → `xrr_actor_pstor_stage0_results.md`;
its two G0 failures are resolved by decisions folded into this doc: ESSENTIALS
broadened to host-owned (§2, was quest-layer-only) with `drx_sl_*` / `drx_df_*_relations`
added as an allowlist rule (§4.3), and Stage 2's periodic save cadence
dropped for leave/transition-only (§7). Evidence base: `docs/gamma/PEER_PERSISTENCE.md`
(141 mods classified: 71 PER_PLAYER + 12 MIXED). Companion designs: the co-op save gate
(peer save UX, out of scope here), peer vitals via CSE (limb-HP cross-reference).

## Stages

| Stage | Scope | Sections | Gates | Status |
| --- | --- | --- | --- | --- |
| 0 | Measurement pass: pstor/m_data dump harness, classifier prototype, `save_state` fire cost | §3a; `xrr_actor_pstor_stage0_results.md` | G0 | **DONE 2026-08-13** — both failures resolved by decisions folded into this doc |
| 1a | Essentials classifier in C++ (`sync/xrr_pstor_essentials.h/cpp`) swapped into the join snapshot; `write_task_pstor_var` unchanged | §4 | G1, G1b, G5 | **implemented 2026-08-13** — uncommitted; gates pending in-game. Shipped with a Lua extension table; **removed 2026-08-14**, its two families compiled in as rule 4 (§4.3) |
| 1b | Peer-own-pstor channel: PeerDb bucket, sidecar v12, `PEER_PSTOR` wire slot (0xB5), 5 s capture diff, Phase A restore, arm-on-restore | §5, §8 | G2, G3, G5 | **implemented 2026-08-13** (`44f912384`); **G2 PASSED in-game** (limb damage survived two rejoins, counts 12/12/12) |
| 1c | Task-id merge-apply (field-wise merge + provenance baseline + lifecycle GC + own-only task capture) at all three apply sites | §6 | G4 | **implemented 2026-08-13** (`d13db4c32`) — gate pending |
| 2 | m_data surrogate: manifest, `load_state` fire at world-ready, `save_state` harvest on leave/transition only | §7, §7b | G6, G7, G8 | **implemented 2026-08-13; G6 PASSED in-game 2026-08-14** (3rd run — both delivery defects fixed first). Uncommitted. Deviations + defect history in §7b |
| 3 | Reliable m_data sync: fire-free periodic on the pstor reporter tick — rotation-amortized live-read (one key/tick, per-key byte caches, **no registry fire**), first-session arm fire, capture stamp, loud boundary skip | §7c | G9–G12 | **implemented + first gate run 2026-08-14**: chain 8/8 sends stored, **G10 PASSED** (200 s idle silence, 5–51 µs encodes), XP correct on rejoin. G9/G11/G12 still unexercised. Zero wire changes. Deviation + run detail in §7c |

Each stage lands as its own clean commit(s); a later stage never starts while the previous
one's gates are unverified in-game.

## 1. Problem

The actor pstor (`db.storage[actor_id].pstor`, written by the global `save_var`, `_g.script:2568`)
replicates host→peer **wholesale**:

- Join snapshot: `XrrJoinSync::actor_pstor` (`xrr_join_sync.cpp:85`) ships every key that survives
  `pstor_strip_key`, applied peer-side by `handle_join_actor_pstor` (`xrr_rpc_join.cpp:156`) as a
  blind per-key `save_var(db.actor, key, value)`.
- Per-task refresh: `write_task_pstor_var` (`xrr_net_manager_send.cpp:291`) ships the host's
  `pstor[task_id]` entry on **every** `TASK_UPDATE`, applied by `apply_task_pstor_var`
  (`xrr_rpc_pda.cpp:18`) as a whole-value replace.

Wholesale replication is right for shared quest state (peer dialogs/functors/schemes read host
pstor — §3) and wrong for everything else: a peer's own `save_var(db.actor, ...)` writes are
overwritten at rejoin and at every task refresh, and since a peer never saves/loads a file,
whatever survives the session dies with it. Two live failure classes from the sweep:

1. **Task-id clobber (correctness bug, not just save-loss).** Quest scripts key pstor by task id;
   a peer's own mid-quest write under `pstor[task_id]` is silently replaced by the next
   `TASK_UPDATE` rider (`PEER_PERSISTENCE.md` cross-mod finding #1 — Tasks QoL, Tosox caches).
2. **Live per-player clobber.** GAMMA Body Health writes `health.head/…/timedhp.*` on `db.actor`
   continuously; the join snapshot stomps the peer's limb state with the host's (finding #3).
   Same class: `surge_immuned`, drug timers, `toolkit_reward_count`.

The current filter — `pstor_strip_key` (`xrr_pstor_serialize.cpp:26`): `xrr_local_` prefix + a
hand-grown denylist of vanilla per-actor keys — classifies by accumulating exceptions. 577 mods
make that unwinnable; the denylist is the symptom this design removes.

## 2. Ownership model

One namespace, three owner classes. The rule, stated once:

> **A pstor key replicates host→peer iff the host owns it (ESSENTIALS) — its quest/dialog
> layer or host-authoritative world state that happens to live in the actor pstor.
> Every other key is PER-PLAYER: each machine's own value stands, and a peer's own values
> persist host-side in PeerDb.**

The original draft said "quest layer owns it"; Stage 0 (results §1b) found world state
persisted in the actor pstor (`drx_df_*_relations`, the faction matrix), which must sync
down and must never be captured into a peer's bucket. That is exactly what ESSENTIALS
non-task keys already do (§5.3 excludes them from capture), so the class broadens rather
than a fourth class appearing. Non-task essentials deliver at join only — mid-session
staleness of e.g. the `drx_sl_*` storyline cursor is pre-existing behaviour this design
neither fixes nor worsens (results §7.5).

| Class | Owner | Host→peer sync | Peer persistence | Examples |
| --- | --- | --- | --- | --- |
| ESSENTIALS | the host: quest/dialog layer, or world state in the actor pstor | join snapshot + task-give rider | n/a (re-delivered every join) | `pstor[task_id]`, `*_target_id`, `task_target_anomaly*`, `drx_sl_*`, `drx_df_*_relations` |
| PER-PLAYER | each machine, about its own actor | **stops** (the change) | peer bucket in PeerDb (new) | `health.*`, `surge_immuned`, `toolkit_reward_count`, all 83 mods' keys |
| MACHINE-LOCAL | debug / scratch | never | host: savegame via `xrr_local_`; peer: bucket like any per-player key | `debug_*`, `force_all_talk` |

This flips the filter from a denylist (enumerate what must NOT sync — unbounded) to an
**allowlist** (enumerate what MUST sync — bounded, owned by a known code surface). The failure
modes are asymmetric and decide the direction: a too-tight allowlist breaks a quest *visibly*
(empty task name, dead dialog branch — diagnosable, fixed by adding one pattern); a too-loose
denylist clobbers peer state *silently* (the class we keep re-discovering). §3 bounds the
allowlist with evidence; §4.4 adds the safety valve for what the audit missed.

## 3. Consumer audit — what a peer actually reads from host pstor

Sweep: `load_var(db.actor, …)` over vanilla (`D:\Playground\anomaly_unpacked\scripts`), repo-root
`gamedata/`, `3rd party mods/`, `xrRazom/gamedata/scripts/`, cross-checked against the GAMMA rows
in `PEER_PERSISTENCE.md`. Readers that run on a peer (dialog preconditions, task title/description
functors, PDA render, its own quest patches):

| Key / pattern | Reader (peer-side) | Verdict |
| --- | --- | --- |
| `<task_id>` (dynamic) | `task_functor` name/descr functors, `task_status_functor`, `dialogs.script:755`, `xrr_patch_quests` (×8), `xrr_quest_reward`, `tasks_stash`, GAMMA `tasks_*` | **ESSENTIALS** — host-authored task params (target ids, giver comm, reward fields). This is why `write_task_pstor_var` exists. Dual-writer caveat → §6 |
| `<task_id>_fetch`, `<task_id>_fetch_count` | `dialogs.script:755`, `xrr_patch_quests:469/703/798/822`, `xrr_quest_serialize:27` | **ESSENTIALS** — fetch-task item/count chosen at give |
| `*_target_id` (~25 literal keys: `mar_smart_terrain_doc_2_target_id`, `zat_b103_merc_smart_target_id`, `esc_m_trader_task_1_target_id`, …) | `task_functor:19-252`, `task_functor:304` (generic `var_name`) | **ESSENTIALS** — story-task NPC/smart targets rolled host-side |
| `task_target_anomaly`, `_level`, `_analyzed` | `task_functor:337/432`, `xr_conditions:229-246` | **ESSENTIALS** — anomaly-measure task target |
| `warfare_escort_task_smart` | `task_functor`, `axr_companions` | **ESSENTIALS** — escort target (host-run quest) |
| `drx_sl_*` (storyline cursor: `current_honcho`, `current_task`, `start_task`, `task_giver_<npc_id>`, task counters) | `dialogs.script:91/158/431`, `axr_task_manager.script:283` (**constructs a task id** from `current_honcho`), `xr_effects.script:723/744` | **ESSENTIALS** — DRX Story Lines is base Anomaly's own quest layer; missed by the static sweep, found by Stage 0 (results §1a). `task_giver_<npc_id>` embeds an entity id in the *key* — stable under the shared id space (§7a) |
| `drx_df_*_relations` (8 keys) | `game_relations.script:202-213`, seeded by `ui_mm_faction_select.script:242`, `warfare.script:68` | **ESSENTIALS** — the faction matrix persisted in actor pstor: world state, host-authoritative; the case that broadened §2's rule (results §1b) |
| `base_defense_level` | `xr_conditions:3294` | **ESSENTIALS** — active base-defense location |
| `zat_b30_days_cnt` | `xr_conditions` (story counter) | **ESSENTIALS** (named single) |
| `surge_immuned` | `surge_manager` (×12), `xr_conditions:3279` | **PER-PLAYER** — emission immunity from the actor's own drug use. *Replicates today; stopping it is a deliberate behaviour change* (matches `PEER_PERSISTENCE.md` mod-265 row) |
| `drug_*_expiration` | `surge_manager` | PER-PLAYER — already stripped today; unchanged |
| `yan_ecolog_semenov_task_1_tissue_need/_count`, `p[1].."_count"` (`xr_conditions:3246`) | dialog preconditions | **PER-PLAYER** — the actor's own collection progress (mod-231 row). Not in the allowlist; if a specific counter proves host-owned, it becomes a rule-4 family (§4.3) |
| `health.*`, `timedhp.*`, `toolkit_reward_count/_last`, `companion_N`, sleep/thirst, all §PER_PLAYER mod keys | each machine's own gameplay | **PER-PLAYER** — replicating today (except the stripped few) = the live clobber. Stops |
| `heli_enemy_flag`, `grw_in_water`, `itm_sleepbag_id`, `s_kill_count`, `force_all_talk`, `debug_*`, `*_owner_net_id` | — | PER-PLAYER / local — already stripped; the allowlist subsumes the strip list (§8.1) |

Generic dialog-effect pstor writes (`xr_effects.pstor_set`, `remove_quest_item`,
`prepare_reward_*` — all `load_var(db.actor, p[1])` where `p[1]` is a task id) run **host-side**
under the DRX dialog delegation, so their values reach peers through the task-id rider, not
through arbitrary-key replication.

**Essentials set v1** (the allowlist):

1. `<task_id>` where the key names a task both machines can resolve (§4.2), plus its
   `_fetch` / `_fetch_count` derivatives;
2. suffix pattern `*_target_id`;
3. literals: `task_target_anomaly`, `task_target_anomaly_level`, `task_target_anomaly_analyzed`,
   `warfare_escort_task_smart`, `base_defense_level`, `zat_b30_days_cnt`;
4. the host-owned families Stage 0 found missing: prefix `drx_sl_` and prefix+suffix
   `drx_df_*_relations` (§4.3 — data in a Lua extension table until 2026-08-14, compiled in
   since).

Stage 0 measured this set against live saves (results §1e): every observed essential
matched rule 1; rules 2–3 hit zero keys in either save — unexercised, not disproven.

## 3a. Stage 0 — measure what actually rides the pstor (before anything changes)

Staging: see the **Stages** table at the top of the doc. Stage 1 does not start until
Stage 0's exit criteria pass.

> **The harness is no longer deployed.** `xrr_dbg_pstor.script` was removed 2026-08-14 once
> Stage 0 closed — it hand-mirrored the C++ classifier (a second source of truth that had to be
> re-synced by hand at every rule change) and, being `ENABLED` by default, wrapped
> `axr_main.make_callback` and walked all of `m_data` after every host save in shipped builds.
> It is preserved verbatim as `docs/designs/session/xrr_dbg_pstor_patch.diff` — `git apply` it to bring the
> probe back for a measurement run, exactly as `docs/attachment_tuner_patch.diff` works. Do not
> re-implement it from scratch. Everything below describes it as it was, and still applies.
>
> **Stage 0 RAN 2026-08-13** — harness `xrr_dbg_pstor.script`, 4 runs (solo + with-peer,
> Anomaly + GAMMA), full inventories and analysis in `xrr_actor_pstor_stage0_results.md`.
> G0 outcome per criterion: (1) essentials completeness FAILED → resolved by the §2
> broadening + §4.3 seed entries; (2) id-bearing review: no peer-item references observed,
> one new id-in-key class → §7a; (3) task-ltx lookup PASSED on all four machines, including
> classifier parity host↔peer; (4) peer caps PASSED (~1.4 KB worst case vs 64 KB);
> (5) `save_state` fire FAILED (51–70 ms on GAMMA, scales with online-NPC binder count) →
> resolved by dropping the periodic cadence, §7; (6) inventory archived. Still open,
> non-gating: mature-GAMMA upper bound and long-session peer own-writes (results §6).

The §3 audit is static — it enumerates *readers*. What a live GAMMA pstor actually *carries* is
runtime mod behaviour (577 mods writing at their own trigger points), and the essentials set must
be validated against that reality, not against grep. This is also the deferred audit's original
instruction ("log a JOIN_ACTOR_PSTOR key dump in a live session"), and it is genuinely runtime —
instrumentation is the right tool here, not more reading.

**Harness** — log-only, zero behaviour change, Lua-first (prototype the classifier in Lua;
Stage 1 promotes it to C++):

- A dump routine behind the `xrr_dbg_pstor` toggle walks `xrr_get_actor_pstor()` and logs one
  line per key: name, Lua type, table field count, approximate serialized size, and the
  **prototype classifier's verdict** (v1 patterns + the task-ltx lookup):
  `[xrRazom][PstorDump] key='%s' type=%s fields=%u ~%uB verdict=ESSENTIAL|PER-PLAYER (rule)`
  plus a summary line:
  `[xrRazom][PstorDump] n=%u total≈%uB | essential=%u per-player=%u | task-ltx hits=%u misses=%u`.
- Fired at `actor_on_first_update`, again at each save (host), and once whenever
  `xrr_dbg_pstor` flips on — the on-flip fire is the peer's mid-session run point, since a peer
  never saves. No session predicate needed — pstor content is a
  machine-local property and the dump is read-only — but the toggle keeps it out of normal runs.
- A second measurement rides the same toggle: one full `save_state` registry fire into a scratch
  table (discarded), logging elapsed ms, callback count, and manifest-key bytes:
  `[xrRazom][MDataDump] fired %u callbacks in %ums, %u top-level keys, manifest≈%uB`.
  This is the evidence for Stage 2's 60 s save cadence (§7) — the cadence stands only if the
  fire is cheap.

**Run points:**

1. **GAMMA host, early game** — a fresh or few-hours GAMMA start. The point of this run: even an
   early pstor already carries mod keys, and this is the population `JOIN_ACTOR_PSTOR` would ship
   to a peer joining a young campaign.
2. **GAMMA host, the long-running save** — the mature population; upper bound on snapshot size
   and on allowlist misses.
3. **GAMMA peer, mid-session** — same dump on the peer previews the Stage 1 *capture set* (its
   non-essential keys) and sizes it against the proposed caps (256 keys / 4 KB / 64 KB).

Log discipline: the engine truncates the log on every launch and only flushes fully on clean
exit — archive each run's log before the next launch.

**Exit criteria (gate G0):**

- Every key a §3 reader needs is classified ESSENTIAL by the prototype — zero quest-layer keys in
  the dropped set (reviewed by hand against the dump).
- The hand review also flags id-bearing candidates — values that look like entity ids
  (favorites-class mods, §7a) — and each gets a remap / session-scoped verdict before Stage 1
  echoes it.
- The task-ltx lookup (§4.2) recognizes the live GAMMA task-id keys — **including DRX-generated
  dynamic tasks**, which are the open risk in the "task ids are ltx sections" assumption. A miss
  here amends §4.2 (e.g. fall back to "key present in the replicated task registry") before
  Stage 1.
- Peer capture set fits the caps, or the caps are revised with numbers.
- The `save_state` registry fire is cheap enough for a 60 s cadence (single-digit ms on the GAMMA
  registry), or the Stage 2 cadence is revised with numbers (leave/transition-only + a coarser
  periodic is the fallback).
- The measured key inventory (classified) is archived into this doc or a companion results file;
  essentials v1 is confirmed or amended from it.

## 4. Host→peer stream under the allowlist

### 4.1 What changes

- `XrrJoinSync::actor_pstor` filters with `pstor_is_essential(key)` instead of
  `!pstor_strip_key(key)`. New log form so a wrongly-dropped essential is diagnosable:
  `SyncJoinActorPstor: %u essentials (%u dropped by ownership filter) (%u chunks) → peer %llu`.
- `write_task_pstor_var` keeps emitting on task give/update (task-id keys are essentials);
  the *apply* side changes to a merge (§6).
- Nothing else in the emission path moves. `handle_join_actor_pstor` keeps its shape (per-key
  `save_var`), keeps `JoinActorPstor: applied %u/%u entries`.

### 4.2 Resolving "is this key a task id" on both machines

The classifier must be identical host- and peer-side (the peer needs it to *exclude* the
non-task essentials from its own capture and to recognize task-id keys for the own-only
baseline rule — §5.3; task-id keys are essentials yet still captured). Task ids are ltx sections in the task database
(`task_manager.ltx` + `tm_*.ltx` includes), which both machines must already share for tasks to
resolve at all — so an `ini_sys section_exist(key)`-class lookup against the task ltx set answers
identically on host and peer, with no wire traffic. Peer-local tasks
(`xrr_local_tasks`, `xrr_join_sync.cpp:122`) are excluded on the host side exactly as the task
join bulk already excludes them. Implementation detail for later: cache the section-set once per
session; the classifier is called per key per snapshot.

**Correction (2026-08-14).** This section claimed the HELLO config fingerprint guarantees the
shared task database. It does not: the fingerprint and its file manifest are both built from
`pSettings` — the merged `system.ltx` tree (`xrr_net_handshake.cpp:43`/`:102`) — and
`misc\task\task_manager.ltx` is not `#include`d there, so it is outside both. Nothing enforces
task-ltx parity across machines; the classifier rests on the two installs deploying the same
gamedata, as the extension table did before it was removed. Not worth a wire change on its own —
a task-ltx divergence breaks tasks long before it breaks this classifier — but the guarantee
should not be cited as if it existed.

**Gap closed (2026-08-14).** HELLO now carries `XrrPstorEssentials::sections_crc()` — a CRC32
over the merged task-ltx section names — right after the config fingerprint
(`xrr_net_handshake.cpp`, proto 77). A mismatch closes the connection with the same
`ui_xrr_mods_mismatch` reason as a config mismatch, since a diverging task database is a mod
mismatch from the player's perspective; host-side logging keeps the two cases distinguishable.

### 4.3 Rule 4: the host-owned families — and the extension table that was removed

Originally `xrr_pstor_essentials.script`: a declarative table of extra literal / prefix /
suffix patterns, read once into the C++ classifier at session start, so a mod whose
host-authored quest key falls outside v1 gets **one data line**, not a patch file. It
shipped seeded with Stage 0's two missed families (`drx_sl_`, `drx_df_*_relations`) "so the
mechanism is exercised from day one rather than waiting for the first unsupported mod".

**Both halves are gone as of 2026-08-14** — the seeds moved into C++ and the table went
with them, because they were its only users. Built and verified in-game the same day, on a run
that exercised **rule 4 and nothing else**: all 12 host pstor keys were drx (4 `drx_sl_*`,
8 `drx_df_*_relations`), each classified `r=family` by the harness on both machines, shipped as
`12 essentials (0 dropped)` and applied `12/12` peer-side with values intact. `STOPS=0 STARTS=0`
against the old filter. The mirror image of stage-0 §1e, where rule 1 was the only rule to
fire — so rules 1–3 are still unexercised *since the refactor*, and a long-save run would cover
both halves in one pass.

*The seeds are not mod keys.* `drx_sl_*` is written by `axr_task_manager.script`
(234/238/283) and `drx_df_*_relations` by `game_relations.script:202/204` +
`ui_mm_faction_select.script:242` — all base Anomaly 1.5.3 (`anomaly_unpacked\scripts`,
base game only per CLAUDE.md). "DRX" is the author prefix on code that shipped *into* the
base game. They are now rule 4, `ESSENTIAL_FAMILIES` in `xrr_pstor_essentials.cpp`,
alongside rule 3's literals. Three reasons the Lua layer was wrong for them:

1. Base-game quest sync must not depend on a deployed script file — a missing, renamed or
   throwing table silently stops DRX storyline and faction-relation replication. The live
   failure was worse than that: `ensure_ready` set `s_ready = true` even when called with a
   null VM, so a single early call would cache an empty family set for the whole session.
   Compiled rules cannot fail either way.
2. It is not an edge case: 13 of 36 keys on the GAMMA run, 33 of 70 essentials on the long
   Anomaly save (stage-0 appendix A) — roughly half the channel rode the mod mechanism.
3. It destroyed the table's signal. The table is the "which mods have we supported" ledger;
   seeded with base-game families it read as though drx were a mod.

*And the emptied table has no user.* The invariant to restore was "built-in rules = base
game, extension table = mods", which leaves the table legitimately empty — so the question
became which mod it is empty *for*, and the research answers zero. `PEER_PERSISTENCE.md`
(141 mods read at source) and `SUPPORT_STATUS.md` between them name no mod with a host-owned
pstor key outside rules 1–3: every candidate resolves to a task-ltx id (Quests Rebalance's
`tasks_dominance`, Tasks QoL's task cache), to the named literals (Warfare A-Life's escort /
anomaly-analysis targets, Anomaly 1.5.2 fixes) or to `*_target_id`. That is structural, not
luck — a mod writing to the *actor* pstor is almost always writing per-player state, which is
the 71-mod PER_PLAYER column, the opposite class. Stage 0 measured the same shape: all 47
essentials matched rule 1 (results §1e).

Keeping a mechanism ahead of its first user costs the ~45 lines of Lua-reading machinery, a
deployed file, and a classification input outside the handshake's reach (§4.2). When a mod
does need a key, the choice is one more `ESSENTIAL_FAMILIES` line or reinstating a data table
over `family_matches` — both small, and by then the decision has a real case behind it.

### 4.4 Safety valve for what the audit missed

Shrinking the stream without visibility is how quests silently break, so the drop is loud:
the join emission logs the dropped-key *count* always, and the full dropped-key list under the
`xrr_pstor_dump_dropped` console cvar (0/1, registered beside `xrr_rpc_stats` /
`xrr_perf_probe`). A broken quest then reads as "key X was dropped" in the host log instead of
a silent empty functor on the peer. It was a Lua field on the extension table until that table
was removed (§4.3); as a cvar it needs no VM and survives that removal.

## 5. The peer-own-pstor channel

### 5.1 Storage: a dedicated PeerDb field, not bigger PEER_VAR

Rejected: raising PEER_VAR caps. PEER_VAR (`0xAF`) is a string→string KV with per-message
restore pushes and consumer-owned serialization — every mod key routed through it needs its own
encode/decode shim, which is exactly the per-mod-patch treadmill this design exists to end. It
also can't carry typed Lua values, and widening its caps (32 × 4 KB) turns a deliberate
small-record store into an unbounded one. PEER_VAR stays as-is for its existing users.

Instead, `PeerPlayerData` gains:

```cpp
// Peer-authored actor-pstor bucket: every non-essential pstor key the peer's own
// scripts wrote, serialized per-key with the PSTOR_* codec. Host stores bytes
// opaquely and echoes them back at rejoin; the peer owns the content.
std::map<xr_string, xr_vector<u8>> pstor;      // key → PSTOR-codec value bytes
xr_vector<u8> mdata_blob;                      // stage 2 (§7): manifest-filtered m_data
```

- **Codec:** the existing `PSTOR_*` serializer (`xrr_pstor_serialize.cpp`) — one source of truth
  with the join path. `pstor_write_value`'s depth cap is caller-supplied; the bucket uses
  depth 3 like the join path (pstor writers today fit it), the m_data path uses depth 8 (§7).
  Functions/userdata are dropped by the codec — matches the sweep's serialization caveats
  (finding #5: `utils_slht` function refs are unbridgeable by design).
- **Caps** (host-enforced in the handler, mirrored peer-side at capture): key ≤ 64 bytes,
  serialized value ≤ 4 KB, ≤ 256 keys, whole bucket ≤ 64 KB. Overflow drops the key **loudly**
  (`![xrRazom][PeerPstor] %s: key '%s' over cap — dropped`) — per the PeerDb cap rationale at
  `xrr_peer_data.h:130`, a misbehaving peer must not bloat the host sidecar.

### 5.2 Sidecar: v12

`XRR_PEERS_VERSION` 11 → 12 (`xrr_peer_db.cpp:287`). The bucket (+ `mdata_blob`) is appended as
the **last** per-peer fields, so v9–v11 records read as a strict prefix and load with empty
buckets — the exact migration pattern the version comment block documents. Format:
`u16 count × { stringZ key, u16 len, bytes }`, then `u32 mdata_len + bytes`.

### 5.3 Capture: periodic C++ diff of the pstor table — not a `save_var` wrap

Rejected: wrapping the global `save_var` on the peer (write-through deltas). Three reasons:
(a) not all writers go through it — mods also write `st.pstor[k] = v` directly and via wrapper
modules (`utils_obj.save_var` in the Body Health family), so a wrap misses exactly the per-tick
writers we most need; (b) per-tick writers (limb HP "on every change") would turn write-through
into wire spam, forcing a coalescing layer anyway; (c) heavy sync logic belongs C++-side.

Also rejected: making the table itself reactive — swapping `st.pstor` for a `__newindex` proxy.
A proxy only intercepts writes when the backing table stays empty, and LuaJIT is Lua 5.1: no
`__pairs`, so `pairs(st.pstor)` over the proxy yields nothing — every mod that iterates the
pstor breaks. There is no transparent write hook on a plain Lua table; a periodic diff is not a
compromise but the only capture that sees all three writer shapes.

Chosen: the peer's `XrrNetManager::update` snapshots `db.storage[actor].pstor` through the
existing `xrr_get_actor_pstor` (`xrr_core.script:228`) every **5 s**, serializes every
non-essential key with the codec, and diffs the bytes against the last-reported map. Changed keys
and deletions go to the host as deltas. Forced flush on clean leave (before the disconnect) and
at the start of a level transition; a crash loses ≤ 5 s — the same durability class every other
peer-authored blob (stats, condition) already has, since PeerDb only reaches disk at the host's
next save anyway.

Capture rule: **everything except non-task essentials keys** (§3 rules 2–4). Task-id keys are
classified essential (rule 1) yet still captured — but **own-only fields, not the whole table**
(dual-writer, §6): after a rider merge, host-delivered fields are indistinguishable from own
writes in the live table, so capturing the whole table would let stale host data masquerade as
peer-owned (resurrected at the next rejoin's restore-merge, immune to host deletion, never
GC'd). Two rules close that class:

- **Provenance baseline.** The peer retains the last-applied host value per task-id key (the
  merge-apply sites receive it anyway, §6) and captures only fields *absent from* that
  baseline — own-only by construction. A peer overwrite of a host-named field needs no capture:
  the host wins on redelivery regardless.
- **Lifecycle GC.** At capture, a task-id key absent from the live task list is skipped, and an
  existing bucket entry for it is deleted (the len==0 DELETE); the host prunes the same way
  against its task registry when emitting RESTORE. Orphan entries from finished tasks never
  accumulate toward the 256-key cap.

`xrr_local_*` keys are captured too — on a peer there is no savegame
for them to ride, so the bucket is their home (this is what collapses the arena bridge, §8.2).

### 5.4 Wire: one new slot, sub-action byte — `PEER_PSTOR = 0xB5`

Reuse-before-mint: PEER_VAR's `(str, str)` payload has no sub-action byte and can't carry typed
values without breaking its existing shape, and no other message is in the "peer-authored
persistent state" domain with a compatible shape — so one new slot for the whole domain,
sub-action byte first so it never needs a second:

```
PEER_PSTOR = 0xB5   // appended at enum end after MCM_AUTHORITY (0xB4)
  u8 sub:
    0x00 DELTA    peer → host: u16 count × { str key, u16 len, PSTOR bytes }.
                  len == 0 marks a DELETE of that key.
    0x01 RESTORE  host → peer: same framing, full bucket, chunked at
                  XRR_BULK_CHUNK_BYTES; final chunk flagged (or an empty
                  terminator chunk) so the peer knows when to arm (§5.6).
    0x02 MDATA          peer → host: u32 len + bytes (stage 2, §7)
    0x03 MDATA_RESTORE  host → peer: u32 len + bytes (stage 2)
```

`0xB5` is the next-free slot **as of this design's writing** — re-read `xrr_net_rpc.h` at
implementation time; it moves. Symmetry — three of the four files: enum entry (end of enum),
writer in `xrr_net_manager_send.cpp`, reader in `xrr_net_rpc.cpp` `dispatch_one`. The fourth,
the Lua handler, is deliberately absent for subs 0/1 — the C++ reader applies via the same
`save_var` call shape `handle_join_actor_pstor`
uses (extract a shared apply helper). Subs 2/3 get a thin Lua entry (§7 — the callbacks live in
Lua's registry). No `u64` crosses luabind anywhere in this design. No HELLO change → no
`XRR_PROTOCOL_VERSION` bump.

### 5.5 Restore placement: Phase A, right after the essentials

The bucket restore must land **before** the peer's first-update gate opens — mods read their
state early — and **after** `JOIN_ACTOR_PSTOR`, so the disjoint-key precedence (§6) is enforced
by stream order alone. Both conditions are met by emitting it from `sync_join_all`
(`xrr_player_manager.cpp:81`), where the host already has conn + netid and can resolve the
PeerDb record by nickname:

```
Phase A:  JOIN_INFO_PORTIONS
          JOIN_TASK_BULK          (task pstor riders, merge-apply §6)
          JOIN_ACTOR_PSTOR        (essentials only now)
          PEER_PSTOR / RESTORE    (NEW — peer's own bucket)
          role_markers
          JOIN_PRE_COMPLETE       (first-update gate opens)
```

Because only join-flow messages drain before the level is live
(`engine_menu_time_dispatch_is_join_flow_only`), `PEER_PSTOR` **must be added to
`is_join_flow_msg`** (`xrr_net_rpc.cpp:846`) or the restore silently queues past first-update.
Menu-time dispatch safety matches `JOIN_ACTOR_PSTOR`'s: the apply no-ops key-by-key until
`db.actor` exists, and Phase A only ever arrives after the peer's `CLIENT_READY`, i.e. with a
live actor. The proxy-spawn push site (`xrr_peer_proxy.cpp:687`, where PEER_VAR restores) is
deliberately NOT used — it fires after Phase B has begun, too late for first-update readers,
and one restore site is enough.

### 5.6 Arm-on-restore

Same discipline as PEER_STATS / PEER_CONDITION / DISGUISE_RESTORE: the peer's 5 s reporter stays
**disarmed** until the RESTORE finishes applying, and the diff baseline is seeded from the
restored bucket. Without this, a fresh VM's first snapshot would diff against nothing and report
the recreated actor's near-empty pstor — deleting the peer's own PeerDb keys, the exact
self-clobber the arm rule exists to prevent. The host always sends RESTORE, even for an empty
bucket, so the reporter always arms. (With own-only task capture, §5.3, the first tick after arm
diffs clean: the captured own fields equal the restored bucket entry by construction.)

## 6. The task-id split: merge-apply

`pstor[task_id]` has two legitimate writers: the host's quest layer authors the params at give
(targets, giver community, reward fields — what the peer's functors render), and the machine's
own quest scripts add tracking fields while playing. Today's whole-value replace is what turns
the second writer into a victim.

**Rule: table values under essentials keys apply as a field-wise merge — host fields overwrite
same-named fields, peer-only fields survive. Scalar values replace.** Applied identically at all
three apply sites: join snapshot, `TASK_UPDATE` rider, and the own-bucket RESTORE (own bucket
merges *over* the already-applied host value: host-named fields win, own-only fields overlay).

Why merge and not first-delivery-only apply (rejected): the rider re-sends on every task stage
update precisely because the host can legitimately re-roll params mid-task; applying only at give
would strand the peer on stale targets. Merge keeps host params fresh *and* keeps the peer's own
fields alive — one rule covers the mid-session clobber (finding #1) and the rejoin restore.

The provenance baseline (§5.3) also gives the merge a delete rule a bare field-wise overlay
lacks: a field present in the *previous* baseline but absent from the incoming host value is
host-owned and host-deleted — the apply removes it from the local table. Without this, a
host-dropped param survives on the peer for the rest of the session, indistinguishable from an
own field.

Precedence summary:

| Key class | Join restore | Mid-session | Captured into bucket |
| --- | --- | --- | --- |
| Essentials, non-task (`*_target_id`, literals) | host applies | host-only writer | no |
| `pstor[task_id]` (dual-writer) | host applies, then own bucket merges own-only fields over | rider merge: host fields win, own fields survive | yes |
| Per-player (everything else) | own bucket applies; host never ships | local only | yes |

Residual, stated honestly: with baseline + GC in place the only remaining loss is the
*same-named* case — a per-player field the host re-rolls under the same name; the host wins. For
shared tasks that is the correct answer (the host's roll IS the task). `PEER_PERSISTENCE.md`
finding #11 (`tasks_assault` possibly already host-shared) gets settled by the in-game gate G4,
not guessed here.

## 7. Scope call: the m_data surrogate — IN scope, as Stage 2

Most of the 83 mods persist via `save_state`/`load_state` (`m_data`), not pstor. Without a
surrogate, this design fixes the clobber but leaves the majority of the save-loss table
untouched, and each of those mods would need a per-mod PeerVar patch — the outcome the task
brief forbids. So Stage 2 is in scope:

- **Load:** once per join, after `JOIN_BULK_COMPLETE` + mirror-queue drain (the existing
  world-ready point), the peer deserializes `mdata_blob` into a surrogate table containing
  **only manifest keys** and fires every registered `load_state` callback against it (via the
  real `axr_main` registry — the callbacks are registered function values, per
  `engine_script_callback_registry`). Non-manifest keys read as absent → callbacks set their
  defaults, exactly today's behaviour.
  *Fire-point residual — **closed**, see §7e.* The world-ready fire was too late for any mod
  that consumes `m_data` before or during the first update; the blob now rides the gear
  bundle and is applied ahead of the gear on both of its paths.
- **Save: on clean leave + at level-transition start only — no periodic.** Fire all registered
  `save_state` callbacks into a scratch table, keep only manifest keys, serialize (PSTOR codec,
  depth 8), report via `PEER_PSTOR sub 0x02`. Host stores the blob opaquely; ≤ 64 KB, oversize
  dropped loudly. The originally proposed 60 s cadence died on Stage 0's measurement: the
  registry fire is 51–70 ms on GAMMA (results §5), dominated by per-NPC binder subscribers, so
  the cost scales with online-NPC count and a mature populated save is strictly worse — an
  unmeasurable upper bound is no basis for a periodic hitch. Leave/transition-only means a peer
  crash loses m_data since the last transition; today it loses everything every session, so v1
  is still a strict improvement. A coarse periodic may be added later, sized against a real
  mature-save measurement, if crash-loss proves painful in practice.
- **The manifest** (`xrr_peer_mdata.script`): declarative list of top-level m_data keys
  classified PER_PLAYER, seeded from `PEER_PERSISTENCE.md`'s PER_PLAYER rows + the named keys of
  the MIXED rows (top-level granularity suffices for every row in the sweep). Adding a mod =
  one manifest line. This is data-driven classification, not a per-mod patch: the mechanism
  (surrogate fire + blob + restore) is written once. `sub_filter` narrows a key whose table
  mixes both classes — Experience Framework packs the player's XP, skills, traits, XP tasks and
  potion buff into the same key as every NPC's level — so only the named sub-keys travel and
  `apply` merges them into the live key instead of replacing it, leaving the half the peer
  rebuilds locally intact. A mixed key is declared by `register(key, subs)` from that mod's own
  `xrr_patch_*` file, keeping its sub-list with the rest of its handling.

**Boundary (must not violate):** keys absent from the manifest keep today's behaviour — empty
every session — which is *correct* for the 29 WORLD mods; the surrogate must never persist a
world table (warfare state, treasure caches, squad sim) on a peer. The manifest's default is
therefore exclusion. Two named exclusions even from future manifest additions: the companion
roster class (finding #2 — needs its own design pass, interacts with host-side companion
authority) and `meat_spoiling.expiration_table` (finding #10 — objective item property; the
architecturally correct fix is host-authoritative, not per-peer persistence).

## 7b. Stage 2 as built — three deviations from §7

Implementation: `xrr_peer_mdata.script` (manifest + both fires), `PEER_PSTOR`
subs `0x02 MDATA` / `0x03 MDATA_RESTORE`, the peer half in `xrr_peer_pstor.cpp`.
§7 stands except where noted here.

**1. Both fires run against the real `m_data`, not a manifest-only surrogate.**
§7 specified firing `load_state` against a table containing only manifest keys.
Reading the mods says that cannot work in general: a callback is free to ignore
its argument and read `alife_storage_manager.get_state()` itself, and Soulslike
Gamemode does exactly that — `save_state(data)` and `load_state(data)` both open
with `local data = get_soulslike_state()`, shadowing the parameter. A scratch
table harvests nothing from that class and a surrogate restores nothing to it.
So the collect fires `save_state` into the live `m_data` (which is precisely
what `CALifeStorageManager_before_save` does) and reads the manifest keys back
out of it; the apply overlays the restored manifest keys onto the live `m_data`
*first*, then fires `load_state` against it. The manifest still bounds what
leaves the peer — G7 is unaffected — it is the table identity that changed, not
the filter. It also removes the two-tables-for-one-fire split §7 would have
created.

The §7 fire-point residual is unchanged, and so is G8.

**§7's "callbacks set their defaults" premise is false, and it crashed the peer
(first gate run).** §7 assumed a non-manifest key reading as absent is harmless
because the callback falls back to a default. Many callbacks do not: they assign
straight through — `tb_relations = m_data.tb_relations`
(`TB_RF_Receiver_Packages.script:1450`), one of ~48 unconditional
`x = m_data.y` sites inside `load_state` across the pack (~25 mods). On a peer,
whose `m_data` is a skeleton no save ever populated, that does not restore a
default; it **nils the live table the mod is holding**. The RF-receiver mod's
`checkrelationchange` then indexed nil from a `CPHCommander` scripted condition
→ `lua_pcall_failed`, fatal. The correlation was exact: the fire only runs when
a blob exists, and the crash appeared in the first session that had one.

The fix is ordering, not a guard: **`xrr_peer_mdata_apply` fires `save_state`
into the live `m_data` before overlaying the manifest keys and firing
`load_state`.** That restores the invariant vanilla actually provides — load
always runs against an `m_data` that save just filled — so every non-manifest
mod round-trips its own live state (write, read back, identity) instead of being
nulled, and only manifest keys are replaced with the host's copy. Structural,
covers all ~48 sites, no per-mod knowledge. Cost is one extra registry fire per
join (~51–70 ms, one-time; the same fire already paid at leave).

Residual: a mod registered for `load_state` but **not** `save_state`, that also
assigns unconditionally, is still exposed — nothing populates its key. Not
observed; noted so the next crash of this shape is recognised immediately.

**2. `on_before_load_state` / `on_after_load_state` are deliberately not
fired — and they are not the CTime conversion.** They are GAME_VERSION
save-migration passes over the module's own `m_data`, whole bodies gated on
`prev_version and prev_version ~= new_version`; the "after" one releases and
re-creates alife objects (`npc_pda`, `item_parts_state`). A same-version blob
makes both no-ops at best and destructive at worst. CTime survives a real save
through marshal's `__persist` metamethod (`_G.script:564`), which the PSTOR
codec has no equivalent of — it drops userdata silently. The manifest walk
therefore encodes CTime itself, to the same seven components `__persist` uses,
and rebuilds it on apply via `utils_data.CTime_to_table` / `_from_table`. In
practice the GAMMA mods flatten their own CTime before storing it (74 uses of
those helpers across 30 files), but raw CTime in `m_data` does occur —
`m_data.SurgeManager.last_surge_time` falls back to a bare `game.get_game_time()`
— so the walk closes the class rather than trusting the convention.

**Delivery defect — the peer's close discarded the harvest (fixed).** Second
gate run: the peer harvested 1071 / 1404 / 1285 / 1336 / 1282 B across five
leaves and the host recorded **one** store; every restore echoed 1040 B, a blob
from an earlier run. `end_session` logged `client_connected=1`, so the link was
up and the send was issued — but the peer's close was
`CloseConnection(c, 0, nullptr, false)` (`XrrClient::disconnect`), and
`bEnableLinger=false` discards queued reliable data. The harvest is queued on
the main thread microseconds before that call, so survival depended on whether
the poll thread's `RunCallbacks` happened to run in between — hence "sometimes".
Fix: `disconnect(bool linger = false)`, called with `true` from `end_session`,
matching what the host's own close has always done there.

This is a **pre-existing latent defect, not a Stage 2 regression** — the pstor
leave-flush has always been lossy the same way and got away with it because its
5 s tick had usually already delivered the data (visible in the same run: two
`report(tick)` lines land host-side within 3 ms, the leave-flush lands never).
Stage 2 is simply the first thing that depends on a last-moment send.

**Third run — chain verified end to end (G6 passes).** Harvest sizes now track
restore sizes instead of echoing a constant: `save: 1432 B (session end)` →
`mdata stored 1432 B` (20 ms) → `restore → Peer: 1432 B` → `load: applied 11
keys`; then across a transition `save: 1472 B (level change)` → `mdata stored
1472 B` → `level transition — keeping live entries` → `restore → Peer: 1472 B` →
`load: applied 12 keys`. Zero `FATAL ERROR` / `lua_pcall_failed`, and the
`MDataDump` shows `tb_relations` intact as a 12-field 885 B table 32 ms *after*
the load fire — the ordering fix holds. (The three remaining nil-index script
errors — `faction_stocks`, `magazine_binder`, `better_stats_bars_mcm` — are
GAMMA load-order noise present before any of this work.)

Two residuals, neither blocking:

- **11 vs 12 keys.** The first restore applied 11 manifest keys, later ones 12 —
  a key was simply `nil` at the first harvest and present after. Expected (the
  collect skips absent keys); `xrr_peer_mdata.dump_keys` names which.
- **The transition blob reaches disk only at the next host save.** The sidecar
  race still happens — the blob lands ~15 ms *after* the autosave is written —
  it now survives in memory because the reload is skipped, not because it made
  the file. So the autosave written during a transition does not contain it, and
  a host that quits without saving afterwards loses it. Inherent to PeerDb
  (sidecar written only at save creation) and equally true of the pstor bucket,
  but Stage 2 makes it load-bearing. Closing it means re-writing the sidecar
  once the post-transition reports have landed.

### Open after Stage 2

Persistence gaps (designed away as §7c, stage 3 — the fire-free periodic):

1. **Quit and crash lose everything since the last boundary.** → **§7c.**
   As-written this overstated: the confirmed menu quits *do* reach `end_session`
   (the `xrr_menu.script` wraps call the synchronous `EndSession` binding,
   `xrr_net_script.cpp:1172`). The remaining surface — Alt-F4, console and
   script-driven `quit`, typed `disconnect`, crash — is bounded to one rotation
   (~60 s) by the periodic; Alt-F4 fidelity beyond that is a user-severity non-goal.
2. **The transition sidecar is one harvest stale.** The blob lands ~15 ms after
   the autosave writes the `.xrr_peers` file, so it survives in memory (the
   reload is skipped) but never enters *that* file. Loading that autosave later
   restores pre-transition m_data. → **§7c**: subsumed — the sidecar written at
   any save now carries the rotating blob, each key ≤ one rotation old.

Verification gaps:

3. **G7 unexercised** — needs `run_string xrr_peer_mdata.dump_keys = true` and a
   collected-key list captured from an after-save dump, not a load-time one
   (world tables populate lazily, stage-0 results §7.5).
4. ~~**G8 unexercised** — no manifest mod that reads `m_data` at first update has
   been deliberately tested against the world-ready fire point.~~ **G8 answered
   in play, and it failed:** Doom-like weapon inspection re-played its animation
   on every join and every host save reload. The blob now rides the gear bundle,
   applied ahead of the gear — §7e.

Coverage and hygiene:

5. **A mod registered for `load_state` but not `save_state`**, assigning
   unconditionally, is still exposed — the save-first ordering cannot populate
   its key. Not observed.
6. **12 manifest keys against ~83 PER_PLAYER mods.** The mechanism is finished;
   the rest is data entry, one verified source read per key. **Re-swept in §7d**
   — the residual is smaller than "83 minus 12" suggests: a large share of the
   survey's PER_PLAYER rows are dead writers, already covered by another sync,
   or unreachable at the surrogate's fire point.
7. ~~**Parked (§4.3):** move the extension table's `drx_sl_` / `drx_df_*_relations`
   seed entries into C++ — they are base Anomaly keys, not mod keys.~~ **Done
   2026-08-14**, and the emptied table was removed with them — see §4.3.

**Failure mode worth naming: a lost harvest plus a working restore is not
"no persistence", it is a rollback.** With delivery broken, each rejoin
re-applied the stale blob over live state — a peer's skill raised 5 % → 7 %
came back as 5 %, and the next harvest then stored the rolled-back value,
destroying the progress permanently. Any future delivery gap does the same, so
harvest failures must stay loud.

**Transition defect — the sidecar reload discarded the harvest (fixed).** On a
host-initiated level change the host writes its autosave sidecar *before* the
peer's harvest can arrive, then reloads PeerDb from that same file at the new
level, discarding the in-memory copy the blob landed in. Host log: sidecar
`Saved 2 peers` at `00:42:18.302` → `mdata stored 1021 B` at `00:42:18.320`
(18 ms too late) → `Loaded 2 peers` from that autosave at `00:42:27.933` →
`restore → Peer: 0 B` at `00:42:47.993`. The peer cannot win this race: it only
begins harvesting when `LOAD_LEVEL` reaches it, which is *after* the host has
committed to saving.

Fix: `on_host_level_change` arms a one-shot (`s_peerdb_keep_live_on_next_load`,
file-static in `xrr_net_level_change.cpp` — no `XrrNetManager` member, so no
stale-obj hazard) that the next `on_alife_load` consumes to skip the
clear-and-reload. A transition is not a save load: the world is continuous and
the sidecar it would re-read was written from *this* PeerDb moments earlier, so
the live map is a superset of the file and the reload is a no-op by intent. The
one-shot is armed nowhere else, so a deliberate save load still replaces PeerDb
wholesale, and it is armed only when the host has peers, so solo is untouched.

Not mdata-specific — the pstor bucket's leave-flush raced the same write and
only survived because its 5 s tick had usually already landed the data. Both now
survive a transition.

**3. The harvest arms at the fire, not at receipt, and a zero-length restore
still arms it.** A peer that leaves after Phase A but before world-ready would
otherwise report its un-restored `m_data` and erase the host's stored copy —
the same hazard §5.6 disarms the pstor reporter for. And a `len == 0` RESTORE
is not "nothing happened": it is a first-time peer, whose session is exactly
what the harvest exists to capture, so it sets the pending flag like any other.

**Manifest v1** (12 keys, each verified against the owning mod's source):
`skills_levels`, `drink`, `sleep`, `inspected_weapons`, `psy_table`, `head_tbl`,
`disguise_state`, `visited_campfires`, `rax_favorite_itms`, `rax_junk_itms`,
`snk_bas_nvg_flag`, `bolt_slot`. **Superseded by v2 — see §7d**, which drops
`bolt_slot` and adds six.

Every entry is a plain key string. §7a's annotation is **not** implemented:
`soulslike` was going to be its first and only user (persisted minus its
`created_stashes` / `hidden_stashes`, keyed by `box:id()`), and with that key
gone there is no second user to justify the mechanism. It goes in when a key
actually needs it.

Excluded by decision, not by classification: **`soulslike`** — Soulslike
Gamemode is not a support target for the foreseeable future.

`visited_campfires` was briefly considered for host authorship instead. It
stays in the manifest: the set lives in `m_data`, not the pstor, so there is no
host→peer channel it could ride — delivering it from the host means building
one from scratch, while the surrogate already carries it for free. Worth
revisiting only if the *shared* semantic (campfires the host discovered showing
up for the peer) turns out to be wanted; per-peer persistence is a different
thing from that.

Four more were read and excluded as §7a id-bearing, each with the shape named so
a later remap annotation has somewhere to start: `lastHelmetId` (a bare
`lastHelmet:id()`), `item_uses_data` (keyed by item id), `carried_mags` (keyed
by magazine item id), and `zoomed_out_scope_draw_saved_magnifications` (keyed by
`obj:name()`, which embeds the id). `haru_qaw` travels whole through
`xrr_patch_haru_quick_action_wheel`, which drops each id-bound wheel entry at
load_state unless its id still names an actor-held item of the recorded section.

## 7c. Reliable m_data sync — the fire-free periodic

> **Superseded by `docs/designs/peer-authority/xrr_peer_mdata_sweep.md` (2026-09-12).** The key rotation
> this section designed — one manifest key re-encoded per 5 s tick, a change re-shipping
> the whole blob — gave each key a staleness of `manifest_count × 5 s`, which is what lost
> a spent skill point across a host save/reload. It is replaced by a full sweep of every
> manifest key per tick, encoded in C++ off the live table and shipped as per-key deltas
> under the same `PEER_PSTOR` sub `0x02`. The rest of §7 stands: §7, §7b, §7d and §7e —
> the manifest, the boundary fires, the world-create apply and the gear-bundle ride — are
> untouched. Read this section for the history of the trade, not for the mechanism.

**Status: IMPLEMENTED 2026-08-14 — uncommitted, G9–G12 pending in-game.**
Designed and reworked the same day on user direction; the as-built deviation is recorded
under *As built* at the end of this section.
The first draft closed §7b's two gaps as point fixes (a `CLevel::net_Stop` session
seam for quit coverage; a one-shot transition sidecar rewrite). User call: neither is
the right shape. Alt-F4 fidelity is explicitly **not a target** (user-severity, their
own call to make), and both gaps dissolve if the m_data channel is simply made
*continuously reliable* — the structural fix, with performance as a first-class
constraint. So §7c is now one stage: **give m_data the reliability model the pstor
bucket already ships and G2-verified** — a diff-gated periodic on the same reporter
tick, the same arm discipline, the same boundary flushes. One model for both
channels; every loss window (menu quit, console/script quit, Alt-F4, peer crash, the
transition sidecar race) collapses to a bounded refresh window — one key-rotation
period, ≈ one minute at today's manifest — without an engine-file edit and without
touching sidecar write timing. The engine is single-threaded and all of this is
main-thread by necessity, so the per-tick CPU cost is bounded *by construction*
(rotation amortization, below), not by an assumption that the manifest stays small.

Zero wire changes: no new `XrrMsgType`, no new sub-action, no payload or sidecar
format change — sub `0x02` is reused byte-for-byte.

### The record, corrected

§7b's open item 1 overstates the gap. The two confirmed menu quits *do* reach
`end_session` today: `xrr_menu.script` wraps `OnMessageQuitGame` / `OnMessageQuitWin`
(since `aa2a56d50`, re-registered per instance against the callback-registry
value-capture trap) and calls `EndSession`, which binds **synchronously** to
`XrrNetManager::end_session` (`xrr_net_script.cpp:1172`) — so `end_session` has three
triggers, not two: the two pending-drain sites plus the Lua binding. The uncovered
surface is everything that never passes a wrapped message box:

- **Alt-F4 / window close** — `WM_CLOSE` defers `KERNEL:disconnect` + `KERNEL:quit`
  (`Device_wndproc.cpp:53`); no xrRazom code runs anywhere on that path.
- **Console `quit`** — `CCC_Quit` defers the same two events (`xr_ioc_cmd.cpp:68`);
  this includes every *script-driven* quit (`xr_effects.script:3835` in vanilla, plus
  whatever any of 577 GAMMA mods binds to a "quit to desktop" button).
- **Console `disconnect` typed by hand** — `CCC_Disconnect` (`xr_ioc_cmd.cpp:433`);
  today this abandons the session without teardown at all.
- **Process crash** — out of reach of any in-process seam; the periodic narrows it,
  nothing eliminates it.

One soft spot on the *covered* paths, noted for the record: harvest-then-`quit`
delivery (harvest queued, linger close, flush window = level unload + app teardown)
has never been verified in-game. Under the periodic it stops mattering: if the final
boundary send is lost, the host already holds a blob at most one tick older — the
failure degrades to the crash case instead of to a session-sized rollback.

### Stage 3 — the mechanism

Today a peer's m_data reaches the host only at boundaries — on a long session with no
transitions, a crash or an unwrapped quit rolls it back to join-time. §7's promise
("a coarse periodic may be added later, sized against a real mature-save
measurement") assumed the periodic had to fire the registry. It does not.

Two leads were read out of the peer install's mod sources and verified:

- **Table aliasing — adopted.** Most manifest mods do `m_data.X = X` where `X` is the
  module's live table, mutated in place thereafter — verified for the G6 key:
  `haru_skills.script:434` (`m_data.skills_levels = skills_levels`) and `:438`
  (re-point on load), with in-place mutation at `:369`. From the first `save_state`
  fire onward, `m_data` *holds the live object* — reading it needs no fire at all.
  The counter-example is real but harmless: `grok_doom_weapons_inspect.script:74`
  re-points its module local (`inspected_weapons = {}`) during `load_state` pruning,
  orphaning `m_data`'s copy — that key reads stale-at-last-boundary-fire, which is
  exactly what a boundary-only harvest ships today. Copy-class keys are never *worse*
  under a live read, so no per-key annotation is needed and none is added.
- **Direct `save_state` call by module name — rejected.** It cannot cover the class
  (4 of the 11 manifest modules use `local function save_state`, unreachable by name);
  it violates the side-effect rule (repeatedly firing handlers that act on the world —
  tolerable once at a boundary, not on a timer); and the module-name → key table it
  requires is per-mod knowledge in the mechanism, the outcome this design forbids.

**Mechanism — rotation-amortized live read.** No `SendScriptCallback` anywhere.
State: a per-key byte cache (`key → PSTOR value bytes`) and a rotation index. Per
reporter tick (same arm discipline as the pstor reporter):

1. Visit **one** manifest key — `alife_storage_manager.get_state()[key]` — and encode
   just its value (same CTime walk, same depth 8) via the existing codec.
2. `memcmp` against that key's cache entry. Unchanged → done; the tick cost was one
   key's encode. Changed → update the cache, assemble the whole blob from the caches
   (a memcpy concatenation — no re-encoding of the other 11 keys — plus the
   `__xrr_meta` stamp appended at assembly time only), send sub `0x02`. *(Superseded:
   the stamp is gone — the store time is a `u64` beside the `WORLD_CREATE` block, see
   `xrr_peer_mdata_sweep.md` §4.4.)*
3. Advance the index.

Boundary events keep today's full harvest (registry fire + all keys) and re-seed
every cache entry, so the rotation always resumes from a coherent snapshot; the join
restore seeds the caches the same way. The stamp never enters the per-key caches, so
the timestamp-defeats-the-diff trap is designed out rather than warned about — but it
returns instantly if an implementer "simplifies" to stamping before diffing, so:
**diff on pre-stamp bytes, always**.

Per-key freshness under rotation is `manifest_count × tick` — ≈ 60 s at 12 keys on
the 5 s tick. That is the knob: the rotation trades freshness against per-tick CPU
linearly, and G10's numbers decide whether it can tighten (visit 2–3 keys per tick)
or must coarsen. Even the loose end of the knob beats boundary-only by hours.

**Standing-rule call-out — this routes around the fire, and here is why the measured
quantity does not apply**: the 51–70 ms is the cost of `SendScriptCallback` across
~180 registered `save_state` closures, dominated by per-NPC binder subscribers — cost
scales with online-NPC count. None of that executes here. The periodic is a pure table
walk over 12 manifest keys (~1.4 KB measured at Stage 0), the same class of work as
the pstor snapshot the identical 5 s tick already performs over the whole actor pstor.
No handler fires, so the side-effect rule is satisfied trivially, and the mature-save
measurement the rule demands gates a *fire* — nothing here fires, at any cadence.

**First-session gap, closed as part of stage 3**: a first-time peer (`len == 0`
restore) arms the harvest without any fire (`xrr_peer_mdata_fire_if_ready`), so its
`m_data` stays an unpopulated skeleton and neither aliasing nor the live read see
anything until the first boundary. Stage 3 extends the world-ready arm to fire
`save_state` once in
*both* branches — restoring peers already pay this exact fire inside `apply`
(`xrr_peer_mdata.script:167`); a first-timer now pays the same once-at-join cost,
which populates `m_data` and establishes aliasing at the earliest possible point.

Freshness after stage 3: aliasing keys crash-fresh to within one rotation (~60 s
today, tunable); copy-class keys frozen at the last boundary fire — the
today-baseline. Crash loss drops from "since last boundary" (hours) to "since this
key's last rotation slot" (a minute) for the keys that matter most (XP, thirst, psy,
disguise).

### Performance — single-threaded CPU is the budget

The engine is single-threaded, and every part of this must run on the main thread —
the Lua state is untouchable from any other thread (the established `mt_Thread` race
class), so "offload it" is not an option and the design has to bound main-thread work
structurally instead:

- **Per-tick worst case is O(largest single key), not O(manifest).** That is what the
  rotation buys: the manifest can grow from 12 keys toward the ~83-mod horizon and the
  per-tick cost does not grow with it — only the refresh window does (the knob). A
  full-manifest walk every tick would have been simpler code, but its per-tick cost
  scales with total manifest data, which is exactly the kind of creeping main-thread
  load a single-threaded engine cannot shrug off. The costs that would actually hurt
  are structurally absent: no `SendScriptCallback` (51–70 ms, scales with online-NPC
  count), no Lua-side implementation (the walk is C++ via `lua_next`, allocates
  nothing on the Lua heap — zero GC pressure), no re-encode of unchanged keys at
  assembly (memcpy of cached bytes).
- **The comparator already on this tick**: the pstor reporter serializes the *entire
  capturable actor pstor* every 5 s (`snapshot_capturable`) — shipped, G2-verified,
  no observed frame cost on GAMMA. One manifest key's encode is a fraction of that
  established, accepted work. Expectation is still not evidence: G10 logs the per-key
  encode µs and the largest-key outlier, and the gate passes on numbers.
- **Escape hatches, in order**: coarsen the rotation (skip ticks); and a pathological
  single key is caught loudly by the existing 64 KB blob cap rather than silently
  eating the frame budget forever.
- **Wire (the cheap axis).** A send happens only when the visited key's bytes changed
  — with rotation, `drink`/`sleep`-style continuous decay produces roughly one ~1.4 KB
  reliable send per rotation (~1/min per peer), noise next to the per-tick
  `ALIFE_NPC_STATE_BULK` stream. An idle peer goes fully silent.
- **Host, per received blob**: a length check plus a vector move — no deserialization
  (the host never reads the bytes). Sidecar write timing untouched: disk I/O stays at
  save creation only.
- **Boundary fires unchanged**: join apply, leave, transition — 51–70 ms each,
  mature-save bound still unmeasured, once per boundary, exactly where Stage 2 put
  them. Stage 3 adds no new fire sites; the only new recurring cost is the per-key
  encode above.

### What this subsumes — and the residuals, stated honestly

With the host holding a blob no key of which is older than one rotation (~60 s
today):

- **Quit, every flavour** — menu (already covered by the `EndSession` wraps, kept
  as-is), console, script-driven, Alt-F4 — worst case loses one rotation of
  aliasing-key state. Alt-F4 fidelity is explicitly accepted at that level (user
  call: user-severity, not a design target). No engine seam needed.
- **Peer crash** — same one-rotation bound. This was the real prize: hours of XP loss
  becomes a minute.
- **The transition sidecar race (§7b residual 2)** — the autosave's sidecar now
  carries the rotating blob, each key ≤ one rotation old, instead of a blob one
  *harvest boundary* old. Loading that autosave restores near-transition state. The
  exact-instant boundary blob still lands ~15 ms after the file is written and
  reaches disk at the next save — accepted; the point fix that closed those last
  milliseconds was dropped as not worth its machinery (below).
- **Host crash / quit-without-save** — unchanged bound, and deliberately so: PeerDb
  reaches disk only at save creation, so peer durability equals world durability by
  construction. A sidecar fresher than its save would restore peer state from a
  future the world rolled back past — task keys for dead tasks, ids the rebuilt
  generator reassigned: the §7a dangling-id class, fed from a file. Every host save
  now embalms peer state at one-rotation freshness, which is as good as this bound
  can get.
- **Copy-class keys** (`inspected_weapons` today) stay boundary-fresh only — a live
  read cannot see state the mod only writes inside its `save_state`. Known, harmless,
  and not worth a mechanism.

### Dropped point fixes, recorded so they don't come back

The first draft of this section designed two more stages; both were dropped in the
same-day rework and should not be re-proposed without new evidence:

- **A session seam at `CLevel::net_Stop`** (end_session from the engine's disconnect
  choke point, guarded by `Engine.Event.Peek("KERNEL:start")` + the auto-rejoin
  flag). Sound — every level teardown funnels through `eDisconnect`
  (`x_ray.cpp:1485`) and the reload flows all queue `KERNEL:start` behind the
  disconnect — but its entire value was exit-boundary fidelity, and the periodic
  bounds exit loss to one rotation (copy-class keys stay boundary-fresh either way).
  Not worth an engine-file edit plus reload-flow guards. If exact-at-exit fidelity
  ever matters, this is the design to revive.
- **The transition sidecar rewrite** (arm at autosave-during-transition beside
  `s_peerdb_keep_live_on_next_load`, one rewrite at its `on_alife_load` consumption).
  Subsumed: it bought back ~15 ms of staleness the periodic already shrinks to a
  tick.

### Diagnosability — the capture stamp and the loud skip

§7b's delivery defects each cost a full in-game run because a stale blob is
indistinguishable from a fresh one of coincidentally similar size, and a lost harvest
plus a working restore is a *rollback*, not merely lost persistence. Two cheap
counters:

- **The in-blob capture stamp** *(superseded: replaced by a `u64` store time beside the
  `WORLD_CREATE` block, `xrr_peer_mdata_sweep.md` §4.4; a pre-v14 sidecar blob still
  carries the key and the split skips it)*. `collect` appends one reserved key **after** the
  manifest filter — `__xrr_meta = { at = <game seconds>, reason = <"session end" |
  "level change" | "tick"> }` (the harvest call's existing `reason` string) — and
  `apply` pops it before the overlay (it is not in the manifest, so the overlay loop
  can never write it into `m_data`) and logs
  `applied %u keys (captured '%s', game-age %us)`. A rollback then reads as
  "captured 43 min ago" in the very first log examined. The key is xrRazom's own, not
  a mod key; G7's collected-key dump will name it, and the gate's pass condition
  excludes it explicitly. In-blob means no wire, sidecar, or protocol change. Note
  the periodic log discipline differs from the boundary one: a per-tick send logs at
  the same terse level as the pstor reporter's `report(tick)` line, not louder.
- **The not-armed skip becomes visible.** `xrr_peer_mdata_send` currently returns
  silently when disarmed (`xrr_peer_pstor.cpp:728`). At a *boundary* call that
  silence is the §7b rollback lesson waiting to repeat — it becomes one line,
  `[PeerMData] save skipped (%s): not armed`. The periodic path stays silent when
  disarmed (pre-restore ticks are the normal case, not a defect).

### As built

The mechanism landed as designed — rotation over `xrr_peer_mdata_manifest()`, per-key
byte caches, blob assembled by concatenation, stamp only at assembly, zero wire changes,
no `SendScriptCallback` on any periodic path. New Lua entry points (`live_key`,
`manifest`, `prime`, `stamp`); the rotation itself is `xrr_peer_mdata_tick` in
`xrr_peer_pstor.cpp`, called from the same polls block as `xrr_peer_pstor_tick`.

**One deviation — the rotation encodes at PSTOR depth 7, not 8.** `pstor_write_value`
spends one recursion level on the enclosing table, so the full-blob encode
(`MDATA_DEPTH = 8` over the collect table) leaves each key's *value* at depth 7. A
rotation encoding single values at 8 would serialise a deeply-nested key to different
bytes than the boundary path did, and every such key would re-send once per rotation
forever. `MDATA_VALUE_DEPTH = MDATA_DEPTH - 1` keeps the two paths byte-comparable —
which is the whole premise of the `memcmp` diff.

Two robustness points added while implementing, neither a design change:

- The boundary re-seed commits the split **whole or not at all**. A half-parsed split
  would leave a truncated cache, and the next rotation send would ship a blob missing
  keys — the host stores what it is sent, so that is silent data loss. On a parse
  failure the previous cache is kept and the failure is loud.
- The rotation is seeded on **every** arm path, including the apply's error branches.
  An unseeded cache leaves `s_mdata_keys` empty, the tick self-gates off, and the
  channel silently reverts to boundary-only — the exact class of silence this section
  exists to remove.

`xrr_peer_mdata_prime`'s absence is logged too: without it a first-time peer's `m_data`
stays a skeleton and G9 fails with no other tell.

### Verification

**First gate run 2026-08-14 (GAMMA, host `D:\Anomaly` + peer, both exes 11:38:43).**
Join → ~3 min of play earning Skill XP → ~3 min standing still → clean rejoin → quit.
Zero `FATAL` / `lua_pcall_failed` on either machine; no over-cap, no split failure, no
missing-global tag.

- **Chain end to end: 8 sends, 8 stores, 7–19 ms.** Six rotation sends
  (1172 → 1273 B) plus two boundary harvests; every one matched by
  `[PeerPstor] Peer: mdata stored %u B`, sizes tracking exactly. The rejoin restore
  echoed the session-end blob (1261 B), not a stale one. XP correct in-game after the
  rejoin (user-confirmed).
- **G10 idle silence — PASS, decisively.** Last send `12:02:25.513`, next event
  `12:05:45.258`: **200 s, ~40 tick opportunities, 3⅓ rotations, zero sends.** The
  field-order worry (two `encode_value` calls on an unchanged source producing
  differently-ordered fresh tables → always-send) did not materialise.
- **G10 numbers — PASS.** Per-key encode 5 / 5 / 16 / 21 / 24 / 51 µs, three orders of
  magnitude under the 1 ms bar. Outstanding: the `dump_timing` per-rotation max, which
  is the only way to see the largest *unchanged* key.
- **No join burst — the seed works.** Armed `11:59:27.531`, first send `12:00:25.402`:
  one full rotation of silence. `skills_levels` is manifest slot 1, visited immediately
  at arm and emitting nothing; the send came on its second visit. Rotation period exact
  — `skills_levels` at `12:00:25.402` / `12:01:25.436` / `12:02:25.513`.
- **Stamp works.** `blob captured 'session end', game-age 140s`. The *first* join has no
  capture line, because that blob (1040 B) predates the stamp — the documented
  stale-blob tell, working on its first outing.
- **G9 not exercised** — the rejoin was clean, so the restore came from the session-end
  boundary blob, not a tick blob. Its precondition is proven (had the process died at
  12:05, the host held the 12:02:25 blob); the gate still needs an actual process kill.
  G11, G12 and G7 likewise unexercised this run.

**New finding — a boundary harvest can be *poorer* than the rotation's cache.** The last
rotation blob was 1273 B / 12 keys; the session-end collect produced 1261 B / 11
(`applied 11 keys`, `rotation armed: 11/12`). Backing out the stamp — the `session end`
reason string is 7 B longer than `tick` — the missing entry is exactly **19 B**, i.e.
`1 + 2 + 14` for a 14-character key name plus a 2-byte boolean; `disguise_state` is the
only manifest key that fits. So a mod nils its own key *inside* `save_state`, and the
boundary fire — which the rotation deliberately never performs — demoted the stored
blob below what the rotation had already delivered. Both paths are individually correct
and the §7b "11 vs 12 keys" residual is the same class seen from the other side, but the
asymmetry is new and only visible now. A `dump_keys` run names the key in one line.

Gates G9–G12, defined in the §10 table. Before any gate run: compare
`bin\AnomalyDX11AVX.exe` timestamps across installs (the stale-peer trap). Note a
stale install is *silently tolerant* here — the stamp lives inside the blob, so an old
exe applies everything and simply never logs a capture age; an "applied N keys" line
with no `captured` clause is the stale-build tell.

## 7d. Manifest v2 — the PEER_PERSISTENCE.md re-sweep

The mod families `PEER_PERSISTENCE.md` lists as PER_PLAYER / MIXED but Stage 2 left
uncovered were re-read at source — ~100 top-level keys across seven families, every
proposal then put through a pass whose brief was to *disqualify* it. 34 proposals, 13
survived, 6 shipped. Manifest is now **17 keys**: v1's 12, minus `bolt_slot`, plus six.

**Removed: `bolt_slot`** (user call). `itms_manager.script` registers `save_state` only,
and its consumer is `alife_create_item(bolt_slot, db.actor)` inside
`actor_on_first_update` — which runs *before* the surrogate applies, so the restore never
landed. Not merely inert: were the fire point ever moved earlier (G8), the key becomes an
item-duplication loop re-spawning a bolt at a peer-minted alife id on every join. Its
sibling `bolts` was rejected on the same finding.

**Added (6).** Each verified against the owning mod's source, and each rejected sibling
recorded so the exclusion is legible in the manifest comments:

| Key | Mod | Why it is safe |
| --- | --- | --- |
| `snk_saved_hud_fov`, `snk_saved_gl_fov` | Adjustable Scope View / 3DSS | keyed by weapon **section**; `parent` is `parent_section` from system.ltx, a string on both branches |
| `RF_freq` | RF Receiver family | lone scalar; the rest of the RF chain is spawn bookkeeping (below) |
| `gameplay_peace_zone`, `gameplay_duty_outpost_storage_data` | Rostok / Duty Expansion | one boolean each, read only against the local actor; consumers run in live play, not at first update |
| `perk_based_artefacts_cooldowns` | Artefacts Reinvention | closed set of five hardcoded names → threshold, campaign-absolute timebase, self-clearing |

**The §7 fire-point residual is a filter, not a caveat — this is what it costs.** The apply
is gated on `game_live` (`xrr_net_manager.cpp`), which is raised by `SetGameLoaded(true)`
inside xrRazom's *own* `actor_on_first_update` handler (`xrr_callbacks.script`), so the
overlay is strictly later than the whole first-update chain. Any mod that reads `m_data`
there cannot be served by the manifest at all. That rejected four otherwise-clean keys:
`bolts`, `npe`, `disguise_can_communicate`, and `drx_da_opened_articles`. The last is the
shape to remember — its `load_state` is commented out of the registry, so the restore can
never land while `save_state` still fires at every harvest and overwrites the host's stored
copy with the current session's subset: a manifest key that *destroys* data rather than
failing to restore it. **Screen new keys for a first-update read before anything else.**

**Rejected because another xrRazom channel already covers it.** `known_recipe` — reading a
recipe fires `actor_on_interaction` → `unlock_note`, and `XrrEncyclopediaSync` already makes
that team-shared *and* host-persisted; the mod's own comment calls `known_recipe` a "backup
cache" and its consumer checks the encyclopedia first. `RF_package_patch` — MCM's
`store_in_save` does not move the value out of `axr_options.ltx`, it mirrors it *into* the
save; the live store stays the per-machine file, which already survives on a peer, so the
key would restore nothing and could write a boundary-stale copy over a mid-session change.
**Check the existing sync surface before adding a key.**

**Rejected as rule 6 (not top-level).** The PDA encyclopedia rows (mods 131 / 287) write
`m_data.game_statistics.actor_articles` / `.actor_notes`. `game_statistics` is a vanilla
top-level key whose sibling `actor_artefacts` alone runs 6–36 KB late campaign, so the
manifest cannot name it. Moot in practice — `XrrEncyclopediaSync` covers the same state.

**Rejected as world / spawn state.** The whole `tb_*` RF-package chain: `tb_relations` is a
per-faction high-water mark of "a package has already been spawned for you", `tb_package_queue`
is a backlog of pending `alife_create` calls, and `tb_target_item` is a peer-minted se_object
id used destructively. Persisting them makes peer-side world spawning durable. Also
`slht_reward_table` (a one-shot roll for a *shared* quest, gated on a bidirectionally-replicated
info portion) and `disguise_previous_relation` (restored stale, it drives
`game_relations.save_relation(..., nil)`, deleting `drx_df_*_relations` pstor entries).

**`PEER_PERSISTENCE.md` over-counts PER_PLAYER.** Verified dead in the profile we build
against: all seven Fair Autocomplete keys, `idtable` / `nametable`, `ftl_next_travel` (mod
disabled in `modlist.txt`), `cb_note_given` (broken on both the write and the read side),
`saved_lasers` (shadowed by the id-keyed variant). The survey counted mods, not live writers.

**`disguise_state` shipping alone is now correct by evidence, not oversight.** Of its four
siblings, `previous_relation` and `can_communicate` are rejected above;
`disguise_npcs_memory` is id-keyed per NPC and unbounded; `disguise_highest_suspicion`
survived verification but was declined — a restored value above the break point fires
`expose_actor` within seconds of join, writing the faction matrix and reputation, for a
number the mod zeroes at every level change anyway.

**Held, not rejected: three iTheon feat keys** — `brain_game_task_data`,
`gambling_with_life_task_data`, `vengence_amplified_task_data`. Per-player completion
evidence for per-player tasks (`succeeded` is credited on `killer:id() == AC_ID`, so the host
can never set it for a peer), evaluated peer-side because `xrr_patch_task_guards` host-gates
only seven named `task_status_functor` entries and these are not among them. Blocked on one
unverified in-game fact: whether a peer killing a **mirror** monster gets
`monster_on_death_callback` locally with `killer:id() == AC_ID`. If not, all three are inert.

**Cost.** 12 → 17 keys stretches per-key rotation freshness from 60 s to **85 s** (one key
per 5 s tick) and the blob from ~1.3 KB toward ~2 KB, re-shipped whole on any change. Within
the design's stated knob. If it needs tightening as the manifest grows, visiting `ceil(N/12)`
keys per tick holds the window near 60 s for ~150 µs worst case against measured 5–51 µs
single-key encodes — a mechanism change, deliberately not taken here.

## 7e. The blob rides the gear bundle, applied ahead of the gear

**What failed.** Doom-like weapon inspection (`grok_doom_weapons_inspect`) keeps
`inspected_weapons` — section → seen — and answers `actor_item_to_slot`: an
unseen section arms a timer, and `actor_on_update` plays the inspect animation
800 ms later. The engine raises that callback for **every slotted item as it
spawns** (`CInventory::Take` → `Slot` → `OnItemSlot`), and again when the
deferred equip re-slots. The peer's blob was applied at world-ready, seconds
*after* — on one measured GAMMA join, `restore … stashed` at `T+0` and
`load: applied 14 keys` at `T+19s`, with the binder's first update at `T+1s` in
between. So the mod inspected the weapon in hand on every join and every host
save reload, stored that "seen" mark, and the restore that followed changed
nothing. The world-ready fire is later than **every** reader — first-update
consumers *and* spawn-time callbacks — and "before the first update" is not the
bar either: the gear is in its slots before that frame runs.

**The invariant that holds: the blob is a field of the gear bundle.** A first
attempt shipped it as its own `PEER_PSTOR` sub-action ahead of `LOAD_LEVEL`,
stashed peer-side and applied at `net_start2`. Review found that every lifecycle
edge the gear bundle already handles — the `boot_in_flight` deferral of
`LOAD_LEVEL`, the DETACH's timeline drop, the per-`LOAD_LEVEL` clear, the `!pd`
branch that skips the bundle — was one the separate message either missed or
mis-ordered against, and that the gear has **two** consumption paths where the
stash had one. The fix is to stop having a second mechanism:

- **Wire.** `WORLD_CREATE` carries the blob as `u32 len` + bytes, ahead of the
  gear block (money, the item list) and always present — `len 0` for a first
  session or a cross-level transition, which carries no gear. A DETACH carries
  no `WORLD_CREATE`; its bundle follows from the host's alife-load seam. (Proto
  96 put the blob inside `LOAD_LEVEL`'s gear block, 98 moved the bundle to
  `WORLD_CREATE`, 100 made the blob unconditional: its delivery is what arms
  the harvest, and a peer with no gear never got one.) The `MDATA_RESTORE`
  sub-action, its handler, the hold exemption and the stash are gone; the
  peer→host `MDATA` report is unchanged.
- **Owner.** `XrrPendingRestore` holds the blob beside the inventory:
  `set_mdata` from `handle_world_create`, cleared by `clear()` — which
  `reset_level_state` runs on every `LOAD_LEVEL` kind and `end_session` runs at
  teardown. Whatever happens to the bundle (deferred, replayed, dropped, never
  sent) happens to the blob.
- **One seam, no fallback.** `inject_at_world_create()` applies it first,
  before its own early returns. A first live-frame fallback in `tick()` existed
  for a bundle arriving in a live world; the boot hold below made that
  unreachable and it was removed.
- **The detached save-load now waits for its bundle.** Tested 2026-09-09: with
  the peer booting the instant the DETACH lands, its world was built before the
  host had even sent the bundle (peer `net_start2` 05:42.96, host send
  05:43.53, peer dispatch 05:48.75 — first tick after the load). An apply at
  the first-update gate flip was tried and is not enough: haru_skills bakes
  `skills_stats` from `skills_levels` once, in `on_game_load`, which
  `bind_stalker_ext.actor_on_net_spawn` fires during the load — no seam on
  that path precedes it. A menu-side wait (holding `consume_pending_auto_rejoin`)
  was tried next and crashed: an in-session peer idling at the menu ticks
  `update()` every frame, and `XrrSquadSync::render` called `Actor()` ahead of
  its `g_pGameLevel` guard (fixed). The hold that stands is the engine's own:
  `CLevel::net_Start` queues `xrr_net_start_hold` as a loading event, and
  the pump (`device.cpp:427`) re-runs a step that returns false with the load
  screen up — `net_start_client6` waits for the server the same way. Inside the
  pump nothing else ticks, so the hold pulls the wire itself
  (`XrrNetManager::pump_join_flow`: inbound pull + join-flow dispatch). Since
  the staged split of 2026-09-09 it sits *after* `net_start2`'s connect and
  before `xrr_net_start_world` (the override, the injection, `SLS_Default`),
  so the spawn-registry load runs under the wait and the game VM is the live
  one; `LOAD_LEVEL` is the destination alone, and the hold waits for
  `WORLD_CREATE` (faction, health, lease, static set, bundle) plus the held
  `SNAPSHOT_END` of the actor-state group that follows it. `arm_await_bundle`
  on the DETACH, 120 s ceiling on `Device.TimerAsync()` (dwTimeGlobal is frozen
  in the pump; the ceiling spans the host's whole save load, which on GAMMA
  runs past 30 s). **A wait that cannot end with the bundle aborts** — host
  connection gone, a `SESSION_RESET` dispatched from the pump (the host's
  `!pd` branch now sends one), or the ceiling — by failing the load the way a
  refused connection does (`CLevel::xrr_net_start_hold` sets
  `net_start_result_total = FALSE`; `net_start6` returns to the menu). The peer
  never boots a world without its gear, so the mid-boot absorb branch (lease +
  seed inline, static set dropped) and the live-world m_data apply are gone.

**No harvest-first at this seam.** §7b's `save_state` ahead of the overlay
protected a non-manifest mod's live state from its own straight-through
`load_state`. At world-create there is no actor for those bodies to read
(`itms_manager` reads `db.actor:item_in_slot(6)`; `axr_main.make_callback` does
not pcall, so one raise aborts the chain) — the apply fires `load_state` alone,
and the prime runs at world-ready after it.

**Stated honestly, not as vanilla parity:** vanilla fires *no* `load_state` on a
peer at all — a peer boots a new game and `CALifeStorageManager_load` returns
on the missing `.scoc`. The world-create fire is therefore net-new on this path,
and a non-manifest mod whose `load_state` assigns straight through reads `nil`
where it used to read its harvested default (`TB_Coordinate_Based_Safe_Zones`'s
`cubesplaced`/`iconsplaced`: `false` → `nil`, truth-tested, benign). That is the
shape every mod already meets when installed into an existing save, and the
alternative — a `save_state` fire with no actor — is a lost blob.

**Arming.** `s_mdata_applied` latches only a *successful* apply (an empty blob
counts: a first session is what the harvest exists to capture). The channel is
armed by `xrr_peer_mdata_fire_if_ready` at world-ready, after the `save_state`
prime the rotation needs. A failed apply never arms, so the boundary harvest logs
`not armed` and the host keeps its copy — the pre-existing arm-before-apply
erase is closed with it.

**Residual, unchanged:** the prime runs after the overlay. A manifest mod whose
`load_state` never ran (registered after `on_game_start`) would have its default
written back. Every current manifest owner registers in `on_game_start` and
aliases (`m_data.k = k`), so none hits it; the hazard class is the one the
`live_key` comment already names.

## 7a. Id-bearing values — the rekeying trap

Some mod keys embed entity ids in their values (favorites lists, "my container" refs,
last-used-item caches). A second shape, found by Stage 0 (results §1a): an id in the **key
name** — `drx_sl_task_giver_<npc_id>`. Key-name ids observed so far reference host/world
NPCs, which the host's savegame preserves and the shared id space gives the peer verbatim,
so they replicate safely as ordinary essentials (tier 1 below); a key naming a *peer item's*
id would fall under tier 2–3 like any value-borne reference. For values:

1. **Host/world entities: stable.** The host's savegame preserves its ids and the shared id
   space gives the peer the same ones — safe to echo.
2. **The peer's own items: opportunistically preserved, never guaranteed.** The rejoin restore
   probes the stored id first and rebuilds the item at it when free
   (`xrr_pending_restore.cpp:245` → `xrr_adopt_host_id`); leased ids (`ID_LEASE_GRANT`) are for
   *new* peer-minted entities, not the restore. The probe mostly holds across a rejoin into a
   continuous host session — but after a host save-load the rebuilt id generator (the
   `vfFreeID` hazard class) can occupy those numbers during world build, and adoption fails.
3. **Adoption failure: the trap.** The item respawns *identity-less* at a fresh id (loud
   peer-log line, divergence alarm at 32/entry) while the echoed reference keeps the old
   number — now dangling, or pointing at a **different live object** — the
   `engine_deferred_id_keyed_queues` class. Benign for a favorites highlight; destructive for a
   mod that mutates or releases by stored id. **Classification must therefore treat peer-item
   references as unstable, full stop** — tier 2's "mostly holds" is an observation, not a
   contract an `id_bearing` key may rely on.

No generic fix exists — an id inside an opaque value is just a number; only per-mod knowledge
identifies the field. So the treatment is a **classification annotation**, on the existing
data surfaces: an extension-table (§4.3) or manifest (§7) entry may declare a key `id_bearing`
with the field path, and the fix is one of two:

- **Remap:** the restore already computes old→new for exactly the failed-adoption entries
  (`want` vs spawned id); an annotated field gets rewritten through that table.
- **Session-scoped:** drop the key at capture — the mod reinitializes cleanly instead of acting
  on the wrong object. Default for the destructive class, and for any id-bearing key not worth
  a remap annotation.

A known id-bearing key must never be blind-restored. Unknown ones are a Stage 0 concern: the
hand review of the dump (G0) flags values that look like entity ids before Stage 1 echoes them.

## 8. Migration

### 8.1 `pstor_strip_key`

The actor-pstor join path stops calling it — the allowlist subsumes every entry (a stripped key
is by construction not an essential). The function itself **stays** for its other caller, the
NPC-pstor snapshot at dialog-lock grant (`xrr_rpc_npc_trade.cpp:291`) — different owner, out of
scope, shared serializer only. Its actor-specific comment block gets trimmed to the NPC context
when the join path stops using it.

### 8.2 The arena bridge

`xrr_patch_common.script` ~520–620 currently branches: `XrrIsConnected()` → PeerVar
(`arena_deposit`), else `xrr_local_arena_deposit` pstor. Under the general channel the peer's
`save_var(db.actor, "xrr_local_arena_deposit", csv)` is captured into the bucket and restored at
rejoin — so the branch collapses to the plain pstor write on both machines. Migration order:
ship the channel, verify gate G3, then delete the PeerVar branch (and its `arena_deposit`
PeerDb entries simply age out — empty-value delete on the next write). PEER_VAR itself remains
for non-pstor consumers.

### 8.3 Behaviour changes to flag in testing

Keys that replicated yesterday and stop under the allowlist: `surge_immuned`,
`health.*`/`timedhp.*` (GAMMA), `toolkit_reward_count/_last`, tissue counters, and the long tail
of mod caches. Each is a per-player key whose host value was wrong on the peer — stopping is the
fix — but G-gates below make the two riskiest (surge immunity, limb HP) explicit.

## 9. Join-sequence diagram (restore ordering, full)

```
 peer                                   host
 ────                                   ────
 CLIENT_READY ──────────────────────▶
                                        id-lease grant
                                        ┌ Phase A ──────────────────────────┐
 (join-flow drain,                      │ JOIN_INFO_PORTIONS                │
  level loading,                        │ JOIN_TASK_BULK   (riders: merge)  │
  db.actor live)                        │ JOIN_ACTOR_PSTOR (essentials)     │
                                        │ PEER_PSTOR RESTORE (own bucket)   │ ◀ NEW
                                        │ role markers                      │
                                        │ JOIN_PRE_COMPLETE                 │
                                        └───────────────────────────────────┘
 first-update gate opens                Phase B bulks …
 (pstor fully populated:                OnClientReady → spawn_peer_proxy →
  essentials + own bucket)                PEER_VAR pushes, stats/condition/
                                          progress/disguise restores
                                        JOIN_BULK_COMPLETE
 world ready ──▶ Stage 2: save_state prime (rotation aliasing) + arm mdata harvest
 arm pstor reporter (baseline = restored bucket); 5 s delta loop begins
```

All of Phase A rides one reliable ordered stream, so "essentials before own bucket before
first-update" is a wire property, not a timing hope.

The m_data blob is not in this picture: it is a field of the `WORLD_CREATE` gear bundle, and
`XrrPendingRestore` applies it ahead of the gear — at world-create when the bundle beat
`net_start2` (every boot, since the boot hold) — one full level load before
anything above. §7e.

## 10. Verification gates (2-machine, per repo discipline)

Gate **G0** is the Stage 0 measurement pass — **complete 2026-08-13** (per-criterion outcomes
in the §3a status block; full analysis in `xrr_actor_pstor_stage0_results.md`); the essentials
set is amended accordingly and the gates below are unblocked. GAMMA gates need `-SkipFlatten` — the
flatten robocopies host `appdata\` onto the peer and false-passes replication tests
(`gamma_flatten_clobbers_peer_appdata`).

| # | Gate | Pass condition | Log lines to watch |
| --- | --- | --- | --- |
| G1 | **Essentials**: peer accepts a dynamic task (taskboard or dialog) | task renders name/target on the peer's PDA immediately | host `SyncJoinActorPstor: %u essentials (%u dropped by ownership filter)`; peer `JoinActorPstor: applied %u/%u`; peer `[PeerPstor] task '%s' merged: %u host fields, %u own kept` (new) |
| G1b | **Amended essentials (drx families)**: peer opens the current DRX storyline honcho's dialog | the giver offers the same storyline task as on the host (the peer builds the task id from `drx_sl_current_honcho`, `axr_task_manager.script:283`) | peer-side dump (harness toggle) shows `drx_sl_*` / `drx_df_*_relations` present post-join; host `SyncJoinActorPstor` dropped count excludes them |
| G2 | **Per-player survives rejoin**: on the peer, damage limb HP (GAMMA Body Health) or set a distinct `surge_immuned`, disconnect, rejoin | value returns as the peer's own, not the host's | peer `[PeerPstor] report: %u keys, %u deleted (%u B)` before leave; host `[PeerPstor] %s: stored %u keys`; peer `[PeerPstor] restore: applied %u keys` (all new) |
| G3 | **Arena deposit round-trip** (regression): deposit at the Bar arena as a peer, fight, disconnect mid-event, rejoin, finish | gear returns exactly once, no dupes | `[PeerVar]` traces until §8.2 lands, then the G2 lines for key `xrr_local_arena_deposit` |
| G4 | **Mid-session clobber killed**: peer mid-way through a Tasks-QoL-class task writes its own `pstor[task_id]` field; host advances the task (TASK_UPDATE fires) | peer's own field survives, host params still update | peer merge line from G1; absence of the old whole-replace symptom (task target snapping to host's) |
| G5 | **Host solo byte-identical**: run the host solo (no session) through save/load | no `[PeerPstor]` line ever appears; savegame pstor identical to pre-change | absence of all new lines; everything gates on session-active predicates |
| G6 | **Stage 2 canonical**: Skill System XP (`m_data.skills_levels`) earned as a peer survives disconnect + rejoin | XP intact on rejoin | peer `[PeerMData] save: %u B (session end)`; host `[PeerPstor] %s: mdata stored %u B`; peer next join `[PeerMData] load: applied %u keys (%u B)` — **after** `JOIN_BULK_COMPLETE`, not during Phase A |
| G7 | **Stage 2 boundary**: a WORLD key (e.g. `treasure_manager.caches`) never appears in the peer blob | key absent from the collected key list | `run_string xrr_peer_mdata.dump_keys = true` → peer `[PeerMData] collected: …` at each harvest |
| G8 | **Stage 2 fire point**: a manifest mod that reads `m_data` at first update (init-once flag class, §7 residual) across disconnect + rejoin | no double-init / no default-value action before the surrogate fires — else the fire point moves to Phase A and this gate re-runs | `[PeerMData] load: applied …` timestamp vs the mod's own first-update log line |
| G9 | **§7c crash rescue (the periodic's reason to exist)**: peer earns XP, waits ≥ one full rotation (≈ 60 s at 12 keys), peer process is killed (Task Manager, not menu); peer relaunches and rejoins | XP restored at the pre-crash value (aliasing key, `skills_levels`) — loss ≤ one rotation | peer periodic `[PeerMData] save: %u B (tick)` before the kill; host `mdata stored`; rejoin `load: applied … (captured 'tick', game-age …)`; G7 dump lists `__xrr_meta` and **nothing else** beyond the manifest — *superseded: the apply line now reads `stored N s of game time ago` and no stamp key exists* |
| G10 | **§7c performance on numbers**: a GAMMA session with the per-key timing log enabled; record encode µs per key (incl. the largest key) and the send cadence/sizes | per-key encode ≪ 1 ms with no visible frame cost (record the mature-save number when one exists, and the largest-key outlier by name); sends only when the visited key's bytes changed — an idle-at-menu peer goes silent (diff on **pre-stamp** bytes, or this gate fails as an always-send) | peer `[PeerMData] tick: '%s' %uus, %u B%s` (new, terse); gaps in the send log while the peer idles |
| G11 | **§7c transition autosave freshness**: play ≥ 2 rotations on the source level, transition, kill the host (no further saves), relaunch, load the transition autosave; peer joins | peer m_data is within one rotation of the transition (XP earned ≥ 60 s before the transition present; the last-rotation sliver may be missing — that is the accepted bound) | on the reloaded save, peer `load: applied …` with a `tick` stamp aged ≈ the transition time, not a boundary-old one |
| G12 | **Solo byte-identical** (extends G5 to §7c): solo play, save/load, quit | no §7c line ever appears; everything gates on the session-active + armed predicates | absence of all `[PeerMData]` tick/walk lines in a solo log |

## 11. Out of scope (unchanged from the brief)

Implementation and commits; MCM/axr_options (host-authored settings overlay owns options); the
NPC pstor dialog-lock snapshot (shared serializer noted in §8.1, otherwise untouched); the co-op
save gate / peer local save files (the peer stays saveless — persistence is PeerDb); WORLD-class
state from `PEER_PERSISTENCE.md` (host-authoritative, not persistence); the companion-roster
class and meat spoiling (named deferrals, §7).
