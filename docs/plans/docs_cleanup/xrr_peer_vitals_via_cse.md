# Ledger: docs/designs/avatar/xrr_peer_vitals_via_cse.md

Package P, cluster 1. Target `docs/guides/player_sync.md` ("Health is the owner's", The player's
record). The join mechanism is already in `docs/guides/session_lifecycle.md` (package S, done) and the
blob in `docs/guides/item_sync.md` (package I). `NLC` = `src/xrGame/xrRazom/net/xrr_net_level_change.cpp`;
`CL` = `xrRazom/gamedata/scripts/xrr_net_client.script`.

## 1. Verdict

**FOLD → `player_sync.md` is small; the source is nearly ABSORBED (by `session_lifecycle.md` + `item_sync.md`).**
Built (a2e5bcf33), then reshaped: health no longer rides `LOAD_LEVEL` but `WORLD_CREATE`
(`xrr_level_send_world_create`, `net/xrr_net_send_level.cpp`), the CSE seed is `xrr_seed_join_health`
(`NLC`), not `xrr_override_actor_level`, and the death latch lives on `XrrWorldEntry`, not
`XrrNetManager` (§5). `session_lifecycle.md` "Join" already states the as-built chain ("Health is sent
as stored, 0 included … `xrr_seed_join_health` … `tick_peer_world_entry`") and the sidecar floor (its
Saves section). `item_sync.md` "Vitals ride the same record" covers the blob and links this doc. What
`player_sync.md` lacks: the health-vs-blob split stated as a rule, a pointer to the join seed, and the
two open gaps. `item_sync.md`'s link to this doc must be repointed at close-out (to
`session_lifecycle.md#…` Join, or `player_sync.md`).

## 2. Facts to fold

- **Peer health is not in the condition blob.** It rides `PLAYER_STATE` (`AI_HEALTH`) into
  `PeerPlayerData::health`; the blob (`xrr_collect_condition_blob`, `CL`) carries radiation (`rad:`),
  wounds (`wnd:`), satiety, thirst, sleep and boosters, never `hp:`. **[guide wrong: PEER_CONDITION row
  "Hunger, thirst, sleep"]** — it also carries radiation, wounds and boosters (as `item_sync.md` says).
- **Rejoin health comes from the host, through the actor's CSE.** The host writes `pd->health` unfloored
  into `WORLD_CREATE` (`xrr_level_send_world_create`); the peer reads it (`handle_world_create`,
  `net/xrr_rpc_join.cpp`: `rd.ok` guard, since `r_f32` on an exhausted reader returns 0, which is also
  the death mark; default 1.0) into `xrr_world_entry().set_join_health`; `xrr_seed_join_health` (`NLC`,
  before `SLS_Default`, only after a join relocation, `take_join_relocated`) writes
  `CSE_ALifeCreatureActor::set_health(max(hp, 0.01))`, which `CEntity::net_Spawn` applies after
  `conditions().reinit()` (`entity.cpp`). **[in-guide: no]**; **[in session_lifecycle.md: Join]** —
  `player_sync.md` needs one sentence plus a link.
- **Death survives a rejoin.** `handle_player_died` (host arm, `net/xrr_rpc_player_sync.cpp`) sets
  `pd->health = 0` before the avatar lookup; a seeded 0 sets `join_died`, the actor spawns at 0.01, and
  `XrrNetManager::tick_peer_world_entry` sets health 0 once the world is live, `pending_world_sync` is
  clear and `xrr_player_sync_state().last_alive` is true, so the engine's own `Die()` runs.
  `XrrWorldEntry::reset` clears the latch. **[in-guide: Health is the owner's]** for the PeerDb zero;
  the rest **[in session_lifecycle.md: Join]**.
- **Radiation stays in the blob because no spawn path applies it:** `CActor::net_Import`'s
  `SetfRadiation` is the dormant MP client path (`Actor_Network.cpp`, `OnClient()`); `net_Spawn` never
  reads `fRadiation`. Wounds, satiety, thirst, sleep and boosters have no engine channel either. The blob
  restore (`OnPeerConditionRestore`, `CL`) re-applies at 1 s and 3 s (`CreateTimeEvent`, `apply_vitals`)
  for the same `reinit()` race. **[missing]** (as a decision, §3).
- Sidecar floor: `XrrPeerDb::save` writes `max(pd.health, 0.01)` (`player/xrr_peer_db.cpp`).
  **[in session_lifecycle.md: Saves]**; noted in the S ledger.

## 3. Decisions worth keeping

- **Health uses the engine's seam (the CSE field `CEntity::net_Spawn` applies after `reinit()`); the
  blob keeps only fields with no engine seam.** The asymmetry is deliberate. **[missing]** in
  `player_sync.md` Decisions.
- **Never hand world-create a dead actor.** A `<= 0` CSE spawn hung the peer on the load screen, and
  `m_level_death_time` makes `AlreadyDie()` true so `Die()` never runs; spawn alive at 0.01 and kill at
  world-live. **[in session_lifecycle.md: Join]** (mechanism); the reason is in the `NLC` comment; worth
  one Decisions line in `player_sync.md` or leave to S.
- **The kill waits for `last_alive`:** `PLAYER_DIED` is an edge off `last_alive` (inits false), so
  killing before the peer reported itself alive once would send nothing and freeze the stream.
  **[missing]** (the guard is in code, `tick_peer_world_entry`; reason only in the code comment).
- **The 0.01 floor lives only at the sidecar write**, so a saved 0 cannot loop `load_last_save` into a
  dead peer. **[in session_lifecycle.md: Saves]**.

## 4. Open items / known gaps

| Item | Code confirms open? | In-game status claimed | Home |
|---|---|---|---|
| Save + load after a peer death returns the peer alive at 1 %, not dead (cost of the sidecar floor); fix needs a persisted `died` flag apart from health, and a design for the escape from death | yes: `XrrPeerDb::save` floors, no died flag in `PeerPlayerData` | "OPEN, user-deferred" | `player_sync.md` known gaps (or `session_lifecycle.md`, whichever the S/P writers agree; it is not in either yet) |
| Blob has no disconnect flush: the last 0–5 s of satiety/thirst/sleep/radiation/wounds is lost on quit-and-rejoin. `xrr_condition_report_flush` runs only on `on_level_changing` (`xrr_callbacks.script`); `send_final_peer_reports` flushes pstor and m_data, not the blob | yes | — | `player_sync.md` known gaps (or `item_sync.md`) |
| Bleed-out on rejoin: a peer that left near death returns at its low health with wounds at full size and dies in seconds | not re-checked (follows from the restore) | observed in a 2026-07-30 run | known gaps, one line |
| Pointer-keyed reporter arm/disarm | **covered**: guide "A reporter stays disarmed until its restore lands" | — | drop |
| Brief alive-at-1 % frame between world-live and the kill | yes (by design) | "watch in the gate", no report | drop unless the user saw it (§6) |

## 5. Contradictions (prefix PA, continued)

All settled from code; doc stale, code (and `session_lifecycle.md`) right.
- **PA14 carrier.** Doc §4.1–4.2: health is a `f32` after `kind` on `LOAD_LEVEL`, read in
  `handle_load_level`, passed through `set_pending_join`. Code: it rides `WORLD_CREATE`
  (`xrr_level_send_world_create` writes `w.w_f32(health)`; `net/xrr_pending_join.h` comment "health
  arrives later, with WORLD_CREATE, in XrrWorldEntry"), stored by `xrr_world_entry().set_join_health`.
- **PA15 seed site.** Doc §4.3: `xrr_override_actor_level` calls `set_health(pending_join_health())`.
  Code: `xrr_seed_join_health` (`NLC`, declared in `xrr_engine_bridge.h`), gated on
  `take_join_relocated`.
- **PA16 latch.** Doc §4.6: `XrrNetManager::m_join_died`, cleared in `end_session`, kill in `update()`
  on `game_live && !m_pending_world_sync`. Code: `XrrWorldEntry::m_join_died`, cleared in
  `XrrWorldEntry::reset`; kill in `XrrNetManager::tick_peer_world_entry`, which also requires
  `xrr_player_sync_state().last_alive`.
- **PA17 wire/compat.** Doc §6: "`LOAD_LEVEL` gains a `f32` … bump owed at publish." Moot (the field moved
  to `WORLD_CREATE`); proto is read at `xrr_net_handshake.cpp`. Drop, along with the hex `0x89`.
- Internal: §1 "`pd->health` has zero read consumers" — true before the change only.

## 6. In-game test status (verbatim-ish)

- Status: "COMMITTED `a2e5bcf33`, user-tested — rejoin at damaged HP ✅, death does not resurrect ✅."
- Gate 4: "Passed 2026-07-30: seeded `hp=0.547` against `quicksave_3`'s stored `0.547`."
- Gates 3 (host F5/F9 keeps peer HP), 4b (rejoin dead: normal load, then ordinary death and working death
  screen, no hang), 4c (save while peer dead → `load_last_save` returns alive at 1 %, no loop), 5 (no
  `hp:` in a fresh sidecar), 6 (solo unchanged): no recorded result.
- Not re-run after the move to `WORLD_CREATE` / `xrr_seed_join_health` as far as the doc records.
- Questions for the user:
  1. Since health moved to `WORLD_CREATE`, does a peer who quits at half health and rejoins come back at
     half health?
  2. Does a peer who died and rejoins without loading finish the load and then die with the normal death
     screen (no load-screen hang)?
  3. After a host save taken while a peer is dead, does that peer's `load_last_save` bring it back alive
     at 1 % without a death loop?
  4. Have you seen the one frame of the peer standing at 1 % before the join-dead kill?

## 7. Drop list

- §1 problem narrative, §2 vanilla comparison table (`psNET_ClientUpdate`, `health_bits`), the code
  sketches, §4.4–4.5 edit list and `[cond-diag]` removal, §6 wire/compat, §7 gates (kept only as §6
  questions), the "first attempt" story beyond the decision, "Status + lessons" header text.
- All line-number anchors (`xrr_player_sync.cpp:331`, `xrr_peer_db.cpp:98/350/505`,
  `xrr_net_level_change.cpp:109`, `xrr_net_script.cpp:501`, …) and `0x89`.
- The `feedback-no-bump-unpublished-branch` memory reference.

## 8. Code findings

(a) Wrong code comments:
- `net/xrr_msg_table.h`, `PEER_CONDITION` row: "hunger/thirst/sleep: peer-authored, host-persisted" —
  the blob also carries radiation, wounds and boosters; correct text: "condition blob (satiety, thirst,
  sleep, boosters, radiation, wounds): peer-authored, host-persisted".
- No doc-path citations in `xrr_seed_join_health`, `tick_peer_world_entry`, `handle_player_died`, the
  `WORLD_CREATE` writer or `OnPeerConditionRestore`.

(b) Suspected defects:
- Blob not flushed at disconnect (§4 row 2): `send_final_peer_reports` flushes pstor and m_data but not
  `xrr_condition_report_flush`. Sure (read); low impact (slow-decaying values), but wounds and radiation
  lose up to 5 s.
- Death across save + load (§4 row 1) — known, user-deferred; not a new finding.

## 9. Stale claims in other docs

- `docs/guides/item_sync.md` "Vitals ride the same record" links this doc — repoint at phase 3
  (package I's text is otherwise right).
- `docs/README.md` row "Restore peer health through the actor CSE" — goes with the README rewrite.
- `docs/guides/player_sync.md` `PEER_CONDITION` row (own package; §2).
