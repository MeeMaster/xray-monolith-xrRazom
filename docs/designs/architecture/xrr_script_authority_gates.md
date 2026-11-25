# Script authority gates: pstor, se data, script kills

Status: decided. §3 (K1) built, not run in-game †; §1 (P2 with its reconcile) and §2 (S3) decided,
not built. **†** marks what was not run in-game.

Track C step 2 of [xrr_network_architecture.md](xrr_network_architecture.md#6-migration) first named
three script gates: a `save_var` wrapper that refuses essential pstor keys on a peer, a `se_save_var`
wrapper that refuses instead of marking dirty, and a gate on a peer's script kill of a mirror. Read
against the code, the first two cannot be built in that form: the host's applies do pass the Lua
functions they would wrap, and the classifiers they named are not "host-owned". The third gate sat
on the wrong entry point, `alife():kill_entity`, which has no caller.

The decision is one gate and two fixes at the source:

| Kind | Decision | Wire |
|---|---|---|
| Essential pstor keys | No gate. The host's apply writes the table from C++ and carries deletes; the snapshot reconciles. Not built | none |
| Script data on a host-owned object | No gate. Every host apply of an item's se data replaces it; a peer's write to a host-owned id is logged. Not built | none |
| A peer's script kill of a host creature or avatar | Gate: refused outright in `CScriptGameObject::Kill` and in the luabind `kill` of `cse_alife_monster_abstract`. Built, not run in-game † | none |

## Decisions

1. **pstor: no refusing `save_var` wrapper; P2** (below). Not built. Rejected: P1, the gate, which
   needs P2's raw apply first and an exemption per kind of writer, and closes only a whole-key write
   the host's next delivery overwrites; P3, P2 plus a divergence line, which stores a copy of every
   essential key on the peer for a check nothing needs yet.
2. **pstor: the reconcile at `SNAPSHOT_END`, built with P2** (P2 step d). Not built. Rejected:
   deferring it, since it is the only path by which a key the host deletes outside a task, such as
   the DRX storyline cursor, leaves a peer that kept its world.
3. **se data: no refusing gate; replace on apply, and log; S3** (below). Not built. Rejected: S1, the
   gate, which takes a mod's record away on a peer without making the mod right; S2, replace without
   the log, which leaves a peer's write to a host-owned id invisible to triage.
4. **Script kill: refuse outright; K1** (below). Built, not run in-game †. Rejected: K2, forwarding
   the kill as a request, a payload change and a protocol bump that serves only a peer player's
   debug kill and an unknown mod's peer-only kill.
5. **The peer's entity path of `PEER_NPC_KILLED` stays** as the report for any local death that is
   not a script kill, beside the crow path, which needs it. Rejected: deleting it, which saves one
   function and leaves an unknown local death unreported.

## 1. Essential pstor keys

### Facts

- `pstor_apply_actor_var` (`sync/xrr_pstor_serialize.cpp`) calls the Lua global `save_var(db.actor,
  key, value)`, and returns before the call when `db.actor` or the value is nil.
  `xrr_pstor_apply_host_value` (`sync/xrr_peer_pstor.cpp`) uses it except when the key is a task id
  and both the wire value and the live value are tables. That branch `lua_rawset`s field by field
  and **does** remove the host fields that were in the previous delivery and are absent from this
  one, so "a host apply never deletes" holds for whole keys, not for task-table fields.
- The host applies that reach `save_var`: the join baseline (`handle_join_actor_pstor`,
  `net/xrr_rpc_join.cpp`), the `TASK_UPDATE` rider (`apply_task_pstor_family`, `net/xrr_rpc_pda.cpp`),
  the `PEER_PSTOR` restore of the peer's own keys (`handle_restore`, `apply_own_overlay`), and one apply
  written in Lua: `deserialize_quest_vars` (`xrr_quest_serialize.script`, from `store_quest_list` in
  `xrr_patch_quests.script`), which stores the scalar offer vars through `utils_data.save_var`.
  `utils_data.script` defines no `save_var`, so the name resolves to `_G.save_var` (`_g.script`).
- **The rider already carries deletes.** `write_task_pstor_family` sends all three suffixes (`""`,
  `_fetch`, `_fetch_count`) every time, an absent key as `PSTOR_NIL`; the apply drops them.
- **The snapshot already has an end.** `xrr_send_actor_snapshot` (`sync/xrr_join_sync.cpp`) sends the
  infos, the NPC infos, the essentials (`XrrJoinSync::actor_pstor`), the restore, then
  `PEER_PSTOR` `XRR_PSTOR_SNAPSHOT_END`. It goes out behind every `LOAD_LEVEL`
  (`net/xrr_net_send_level.cpp`), and the peer holds the group until it replays it ahead of the
  first-update readers (`xrr_net_rpc.cpp`). On the peer, `xrr_peer_pstor_handle` only logs the end.
- The host sends `is_essential(key) && !is_local_task_key(key)` (`actor_pstor`). "Essential"
  (`sync/xrr_pstor_essentials.cpp`) is task-ltx section keys with `""`/`_fetch`/`_fetch_count`, a
  `_target_id` suffix, six literals, `drx_sl_*` and `drx_df_*_relations`. It is a replication filter.
  The peer's up-diff (`collect_capturable`) skips every essential key except a live task's table,
  whose own fields (those not in the host's last delivery) go up.
- No pstor classifier is registered in `net/xrr_net_script.cpp`. No script in the repo's layers
  localizes `save_var`.
- **Peer writers of essential keys** (vanilla read in `deps/` and the unpacked base scripts):
  - `task_manager.task_callback`: `save_var(db.actor, id, nil)` on fail and cancel. On complete the
    reset is skipped, because `OnForcedTaskState` (`xrr_net_client.script`) and `relay_forced_state`
    (`xrr_patch_quests.script`) set `on_complete = nil`, and the reset sits inside the same `if`. The
    peer keeps `pstor[tid]` after the task ends; at the task's next instance the merge keeps the old
    instance's fields as "own".
  - the fail and cancel condlists: `pstor_reset`, `drx_sl_unregister_task_giver`,
    `drx_sl_reset_stored_task` (`xr_effects`);
  - the DRX dialogs and effects that write `drx_sl_task_giver_<id>`, `drx_sl_hostage_giver_*`,
    `drx_sl_npc_stored_task_<id>`, `drx_sl_current_*` (`dialogs`, `axr_task_manager`, `xr_effects`). Three
    gives are routed to the host (`xrr_patch_quest_drx.script`); which of the others run on a peer
    was not traced †;
  - the fetch pick: on the peer `<tid>_fetch` is either the host's offer var stored by
    `deserialize_quest_vars` and adopted by `wrap_fetch_setup`, or the peer's own roll when none was
    seeded. `give_task` reads it for `SendQuestAcceptFetch`;
  - local tasks (`xrr_local_tasks`), and the peer's own fields inside a host task table;
  - `xrr_drx_task_received` (`xrr_patch_quest_drx.script`): `drx_sl_current_honcho`, re-derived from
    the host's task id.
- A per-key gate cannot see an in-place change to a table that `load_var` returned (`tasks_fate`
  sets `var.item_2_id` on the table itself).

### Why the refusing wrapper is the wrong shape

- **The round trip.** Every host apply above passes `save_var`. A wrapper that asks a C++ classifier
  turns each applied key into DLL → Lua → DLL. The apply must stop calling Lua first; once it
  does, it is already the bypass A1 assumed.
- **"Essential" is not "host-owned".** Almost every peer writer is one of three kinds: vanilla
  bookkeeping the host does to its own copy at the same verdict (the fail and cancel resets), the
  host's value re-derived or stored in Lua (`xrr_drx_task_received`, `deserialize_quest_vars`), or
  player-owned state (local tasks, own fields, the peer's own fetch roll). A refusal would make the
  peer's vanilla scripts read back a value they had just written, and each kind would need its own
  exemption.
- **It cannot see the in-place writes**, which are the common shape for task tables.
- The drift that matters is the other way round: **a key the host deletes is never deleted on a
  peer**.

### Options

- **P1, the gate.** A peer-only `save_var` wrapper asks a new C++ predicate (essential, not local, not
  a live task table) and refuses with a budgeted line. It needs P2 step a, so that the host's applies
  stop meeting the wrapper, a bypass for `deserialize_quest_vars` and `xrr_drx_task_received`, and an
  exemption for each kind of writer above. It closes nothing that P2 leaves open except a peer's own
  write of a whole key, which the host's next delivery overwrites anyway.
- **P2, converge at the source** (decided), below.
- **P3, P2 plus a divergence line.** The peer's 5 s report (`report`, `sync/xrr_peer_pstor.cpp`)
  already walks the pstor table. It would also compare each host-sent key against the bytes last
  applied, and log a budgeted line naming the key when they differ. That costs a stored copy of
  every essential key on the peer. Nothing in the tree needs it yet.

### P2: the changes

a. **`pstor_apply_actor_var` writes raw.** It sets the key in the table `xrr_get_actor_pstor()`
   returns (`lua_rawset`), as `push_live_pstor_value` already reads it, instead of calling
   `save_var`. A nil value deletes the key. Its callers are unchanged: `xrr_pstor_apply_host_value`,
   `handle_restore` and `apply_own_overlay`. The restore never sends nil (`handle_restore` skips an entry
   with `len == 0`). It keeps today's refusal while `db.actor` is nil. Before the bind,
   `xrr_get_actor_pstor` returns `game_object[0].pstor_all`, and whether the actor binds that same
   table on a peer was not traced †. `handle_restore` baselines only the keys that were applied, and
   a key written into a table the actor then drops would diff as a delete and erase the host's
   copy. The pre-bind case stays with track F step 2.
b. **A nil task-table key in `xrr_pstor_apply_host_value`** means the host has no fields. The merge
   branch removes the previous delivery's host fields (`host_fields_for`), keeps the peer's own and
   drops the `host_baseline` entry. A nil must not reach the raw delete of step a for a task-id key
   while the live value is a table, or the peer's own fields would go with it.
c. **The completion reset runs on the peer.** The two sites that clear `on_complete` keep vanilla's
   `save_var(db.actor, id, nil)`: either by an explicit `save_var` beside the clear, or by setting
   `on_complete` to an empty condlist, which `pick_section_from_condlist` evaluates to nothing so
   `task_callback`'s reset still runs †. The first is plainer. Recommended: the explicit call.
   Checked first: the host sends the completion's `QUEST_REWARD` and `FORCED_TASK` in an order that
   was not traced, and a relayed reward effect that reads `pstor[tid]` on the peer would read nil
   behind the reset †. Vanilla resets before `give_reward`, so on the host the same effects already
   run against the reset.
d. **The reconcile at `SNAPSHOT_END`.** `handle_join_actor_pstor` records the names it received in a
   per-world set. At `XRR_PSTOR_SNAPSHOT_END`, every key of the live pstor that the host's send
   filter covers (`is_essential && !is_local_task_key`) and the set lacks is deleted. A task-id table
   key gets step b instead. The set is then cleared. A fresh rebuild has little to delete, and the
   step is correct either way. **An empty set reconciles nothing.** `actor_pstor` returns without
   sending when it cannot collect the host's pstor, and `JoinBulkChunker::finish` sends no chunk for
   zero entries, while `SNAPSHOT_END` still goes out. Without the guard, a failed collect would delete
   every essential key on the peer. What is lost is a host that has deleted every essential key,
   which does not occur in a running game.

Not changed: `deserialize_quest_vars`, since no wrapper exists to bypass; `xrr_drx_task_received`,
since it re-derives the host's value and the up-diff never sends it; and the wire.

Closes: the rider's `_fetch` / `_fetch_count` deletes; a repeated task carrying its previous
instance's fields; host-side deletes outside tasks (`pstor_reset`, the storyline clear in
`xr_effects`) reaching a peer that kept its world, at the next `LOAD_LEVEL`. In
[quest_task_sync.md](../../guides/quest_task_sync.md), "a nil value is a no-op … so the rider never
deletes a key" and the `on_complete` row's "the peer keeps `pstor[tid]`" change with it.

Does not close, accepted by C4 and §8 item 6: a peer's write to a host-sent key lasts until the host
next sends it, by the rider for a task's family and by the snapshot for the rest; the same for
in-place writes.

Cost: peer only. A `lua_rawset` replaces a `pcall` per applied key, and the reconcile walks the
table once per snapshot. Nothing runs on the host.

**Scripted test**, `tools/xrr_test/tests/pstor_host_deletes.lua` (beside `pstor_caps` in
`base_pass`), host + peer:
1. The host gives a fetch task. The peer has `<tid>_fetch`.
2. The host deletes `<tid>_fetch` and raises a stage, which sends `TASK_UPDATE`. The peer has no
   `<tid>_fetch`.
3. The peer writes an own field into `pstor[tid]`; the host drops one of its fields and raises a
   stage. The peer keeps the own field and loses the host's.
4. The host completes the task. The peer has no `pstor[tid]`.
5. The host writes a `drx_sl_` key, a transition carries it, the host deletes it, a second
   transition runs (the shape of `level_transition`). The peer has no such key.

By eye: a peer that takes the same repeatable fetch task twice sees the second instance's item in
the task text †.

## 2. Script data on a host-owned object

### Facts

- There is no `SE_DATA` message. An item's se data rides the item-state field `INV_F_SE_DATA`
  (`core/xrr_item_wire.h`); a fixture's rides `WORLD_FIXTURE` sub `XRR_SEED_SE_MUTATE`
  (`sync/xrr_world_seed.cpp`); a row carries its blob into `xrr_host_row_store_blob`
  (`sync/xrr_host_row.cpp`).
- Every C++ apply funnels into `xrr_read_item_se_data` (`sync/xrr_item_se_data.cpp`), which calls the
  Lua `se_save_var`, that is the wrapper, per key. The wrapper (`xrr_patch_se_store.script`) writes
  first (`orig(...)`), then calls `XrrWorld():MarkSeObjectDirty(id)` → `xrr_mark_se_object_dirty`,
  which returns while `ApplyingGuard` holds `s_applying`. Lua cannot see that flag.
- **On a peer the wrapper voices only items.** `xrr_mark_se_object_dirty` puts a fixture into
  `se_dirty` on the host only, so a peer's fixture write marks nothing. An item goes to
  `xrr_enqueue_parts_resync`. `peer_resync_parts` (`net/xrr_item_intent_send.cpp`) sends it for an
  actor-owned item, or for a container-held item when the chain window was open; any other host item
  stays local.
- **Creature se data has no live channel.** `owned_by_another_channel` sends creatures to the mirror
  channel, which carries the row's blob once at spawn. The one live creature key, `looted`, moves by
  its own messages, and the peer writes it in Lua with no scope: `OnMutantLootedEdge`
  (`xrr_net_client.script`), `on_mutant_loot_state` and the undo in the `ui_mutant_loot.start`
  wrap (`xrr_patch_client.script`).
- `host_owns` (`sync/xrr_entity_release.cpp`) is the wrong classifier. It is false for an all.spawn
  fixture (`xrr_is_static_world_seed_se` excludes spawn-id content), which the host does replicate
  (`xrr_is_world_fixture_se`). It is true for a container-held item, whose se write a peer forwards in
  the chain window.
- Other peer writes on host ids: `pda.npc_on_net_spawn` (`last_seen_level`, `last_seen_time`) on every
  mirror spawn; `death_manager.create_release_item` (`death_dropped`), which is not muted on a peer
  (only its spawn helpers are, `xrr_patch_client.script`) †; `ui_mutant_loot` (`looted`, undone by the
  wrap).
- Writes past the wrapper: `alife_storage_manager.get_se_obj_state(se, true)` followed by direct field
  writes (`game_statistics.increment_npc_statistic`, `sim_offline_combat`), and xrRazom's
  `clear_se_object_for_id`. The `alife_storage_manager` clear at unregister was not read †.
- **A fixture apply replaces; an item apply merges.** `drain_pending_mutations` applies through
  `xrr_apply_se_blob_replace`, which clears the data keys first. `apply_se_data_to_cse`
  (`sync/xrr_item_snapshot.cpp`) returns on an empty blob, and `xrr_read_item_se_data` on a zero
  count, so a key the host deletes from an item survives on a peer, and so does a key the peer wrote.

### Why the refusing wrapper is the wrong shape

- **The round trip**, as for pstor: the host's applies call the wrapper.
- **se data is a mod's record of something it did.** The side effect has gates of its own (create,
  release). Refusing the record changes the peer's mod behaviour without making it right. A
  refused `looted = true` offers the loot again on the peer. A kept one hides it there while the
  host offers it. The fix for a mod is its `WORLD_USE_INTENT` verb, found by triage. What the gate
  would add to triage is its log line, and the line does not need a refusal.
- **The correct classifier is narrow.** It is the ids whose se data the host replicates: fixtures
  (`xrr_is_world_fixture_se`) and the items the host voices (`host_voices_item`,
  `xrr_item_rides_world_channel`), minus the chain window's container items. Creatures are out: no
  channel would replace a refused `last_seen_*`, `death_dropped` or `looted`. That also leaves the
  Lua mutant-loot applies needing no exemption.

### Options

- **S1, the gate with that classifier.** `MarkSeObjectDirty` moves before `orig(...)` and returns a
  verdict, so the wrapper still makes one C++ call per write. The C++ applies stop calling Lua: they
  write `se_object[id]` raw, creating the table and its `name` as `se_save_var` does. Mods lose their
  record on a peer.
- **S2, converge at the source.** Every host apply of an item's se data replaces it, as fixtures
  already do.
- **S3, S2 plus the log line** (decided).

### S3: the changes

a. **Replace where the blob is the item's whole state from its owner.** Every blob is a full capture
   (`xrr_write_item_se_data` walks all of `se_object[id]`), so replace is correct wherever the
   sender owns the item at that moment. Per site:

   | Site | Role | Today → S3 |
   |---|---|---|
   | `XrrItemSnapshot::apply_se_data_to_cse` from `xrr_apply_item_refresh` (`sync/xrr_possession.cpp`: three callers there, one script binding in `net/xrr_net_script.cpp`) | both; per caller not traced † | merge → **replace**, each caller checked for whose state its snapshot is |
   | the same, from `xrr_defer_item_props` / `xrr_defer_child_props` (`sync/xrr_container_sync.cpp`) | both: the host's fact on a peer; on the host, a peer's put or its chain-window `CONTAINER_MUTATE` | merge → **replace**: the put item was the peer's, and the chain window is the peer acting for the host |
   | the same, from a peer's `ADD` (`net/xrr_rpc_player_sync.cpp`) | host, the peer's own item | merge → **replace**: the peer owns it |
   | `xrr_host_row_store_blob` (`sync/xrr_host_row.cpp`) | peer, a row's blob | merge → **replace** |
   | the build's sidecar in `xrr_world_rows.cpp` (`apply_mdata` false), then `flush_pending_blobs` | peer, one blob in two passes into a fresh world | merge, unchanged: nothing is there to clear, and the second pass must not clear the first |
   | `xrr_pending_restore.cpp` | peer, its own items into a fresh spawn | merge, unchanged: nothing to clear |
   | `drain_pending_mutations` | peer, a fixture | already replace |

   An empty blob clears only when the state's mask carries `INV_F_SE_DATA`. The snapshot keeps an
   empty blob for an absent field too, so the caller passes the bit; which callers hold the mask was
   not traced †. With replace, a held `SE_DATA` state no longer has to be kept beside a later one
   (the "never replaced" rule in [world_sync_objects.md](../../guides/world_sync_objects.md));
   simplifying that rule is optional. The merge is not a standing decision: item_sync lists it as a
   known gap.
b. **The log line.** On a peer, `xrr_mark_se_object_dirty` logs one budgeted line (`[authority]`,
   the `s_authority_log` budget in `sync/xrr_entity_release.cpp`) naming the id and section when the
   id is a fixture, or an item that is neither actor-owned nor written in the chain window. The
   wrapper already makes this call, so the line costs no new Lua call. Adding the key to the
   call's arguments is optional.

Not changed: the wrapper, `s_applying` (it still keeps an apply from echoing as a resync), the
mutant-loot writes, `pda` and `death_manager`.

Closes: a key the host deletes from a host item surviving on a peer, which includes §8 item 7's
"a re-announced ground item's se data is merged, not replaced"; a peer-written key on a host item
surviving the host's next state. Makes a peer's write to a fixture or host item visible in the log.

Does not close: a peer's write to a fixture or host item lasting until the host's next state for
that id; the writes past the wrapper, which the line does not see either.

Parts are not at risk: a peer rolls parts only for items its own actor holds (the
`item_parts.evaluate_parts` replacement in `xrr_patch_client.script`), and `xrr_mint_parts_on_look`
runs for a peer's look on the host, from `xrr_send_container_ready`, so every host item's parts
arrive in the host's blob. Not traced: whether a `xrr_handle_item_state` call site can carry a
blob older than one the peer already applied for the same id †.

**Scripted test**, `tools/xrr_test/tests/se_data_replace.lua`, host + peer:
1. The host writes keys `a` and `b` on an item in a box. The peer has both.
2. The host deletes `b`. The peer has `a` only.
3. The peer writes `c` on that item outside the chain window. The peer log has the line, and after
   the host's next state the peer has no `c`.
4. The peer writes a key on a fixture. The line is logged, and the host's next mutation replaces the
   fixture's keys.
5. A peer loots a mutant: `looted` is set on both machines, and no line is logged (a creature).

By eye: a GAMMA hideout or lamp mod on a peer behaves as before, and its writes show in the log †.

## 3. A peer's script kill of a host creature or avatar

Built, not run in-game †.

### Facts

- `alife():kill_entity` has no caller in the base scripts or the repo's layers. Its three overloads
  are gated (`xrr_gated_kill_entity`, `alife_simulator_script.cpp`) with
  `xrr_peer_kill_entity_refused` (`sync/xrr_entity_release.cpp`),
  which asks `xrr_is_host_creature_se`, not `host_owns`.
- `game_object:kill(who)` → `CScriptGameObject::Kill` (`script_game_object_use.cpp`) →
  `CEntity::KillEntity`, which sends `GE_DIE`. Without the gate, a mirror dies locally, then
  `peer_on_entity_die` (`sync/xrr_alife_send.cpp`) sends `PEER_NPC_KILLED` `{netid, npc_id}`; an
  avatar dies locally and nothing is sent, since `xrr_on_entity_die` returns for any actor but the
  local one. No log line names the send; only the `[xrRazom][RPC-out]` summary counts it
  (`PEER_NPC_K`), while `xrr_rpc_stats` is on.
- `host_npc_killed` (`net/xrr_rpc_alife.cpp`) returns with no log line for an offline victim
  (`net_Find` is null), a dead one or an invulnerable one, which leaves the peer a corpse that the
  host has alive. It credits the avatar of the netid read from the payload, not `up.sender`, and so
  is one of E2's payload-claimed senders. Forwarding `npc:kill(npc)` would credit that avatar.
- `cse_alife_monster_abstract:kill()` (`CSE_ALifeMonsterAbstract::kill`,
  `xrServer_Objects_ALife_Monsters.cpp`, bound in `..._script4.cpp`) zeroes the record's health and
  unregisters it from its squad record. Without the gate, on a peer this is silent, never reported.
  Whether the host's row restores the health at the creature's next online was not traced †.

### Which callers reach a mirror on a peer

| Caller | On a peer | Why |
|---|---|---|
| `xr_effects.kill_npc` / `kill_squad` in NPC logic (25 base configs, classed by their `[logic]` having no `sr_` or `ph_` active scheme; none read for a trader †) | no | `try_switch_to_another_section` returns false for stalker and monster mirrors (`xrr_patch_client.script`), and a live mirror's binder never ticks |
| `kill_squad` in restrictor logic (`pri_a28_sr_squad_neutral.ltx`) | no | not a machine effect, so `block_is_shared` makes the restrictor host-evaluated (`xrr_patch_restrictor_logic.script`) |
| `xr_effects.spawn_corpse` | no | a `NOP` row in `xrr_patch_client.script`, and `alife_create` is refused |
| `surge_manager` `make_dead`, `kill_objects_at_pos`, `turn_to_zombie`, `explode`; `psi_storm_manager.kill_objects_at_pos` | no | `hold_npc_sweep` (`xrr_patch_weather.script`) mutes the sweep that arms them |
| `xr_wounded` (`self.object:kill`) | no | inside a block comment in `action_wounded:execute` |
| `dialogs.kill_yourself` | no | no dialog in base Anomaly calls it |
| `dialogs_lostzone.kill_darkscape_stalkers` | **yes** † | armed by the module's `actor_on_first_update` on every machine in Darkscape until `killed_darkscape_stalkers`; the host runs the same timer and kills the same NPCs |
| `tasks_defense.npc_on_update` | no | registered only under `DEBUG` |
| `tasks_fate.prepare_dead_squad`, `tasks_recover_item_on_corpse.kill_if_online` | host † | task stage and setup logic; not traced on a peer |
| `warfare_faction_control`, `gamemode_azazel` (`se_mimic:kill()`) | no | on a mimic just created, and `alife_create` is refused |
| `ui_debug_launcher` | yes | the peer player's own debug kill; refused under K1, with its line |
| GAMMA mods | not searched † | |

In base Anomaly, the one world-script kill of a mirror that a peer runs is a script the host runs
identically, and the host's death already reaches the peer as `NPC_DIED`.

### Options

- **K1, refuse outright** (decided, built), below.
- **K2, forward as a request** (rejected). Refuse the local kill and send `PEER_NPC_KILLED` with a
  killer field (the peer's actor, the victim or another mirror), so the host resolves the credit.
  That is a payload change and a protocol bump. It serves the debug kill and an unknown mod's
  peer-only kill. For the Darkscape timer, the host would receive kills it has already made and
  drop them silently.

### K1 as built

- **`game_object:kill`.** `CScriptGameObject::Kill` returns, inside its `!AlreadyDie()` branch, when
  `xrr_peer_script_kill_refused(&object())` holds (`sync/xrr_entity_release.cpp`, declared in
  `bridge/xrr_bridge_world.h`): a peer session, and the object's record is a host creature
  (`xrr_is_host_creature_se`) or an avatar (`xrr_is_player_dummy`). A dead object keeps vanilla's
  "attempt to kill dead object" line.
- **By record, not by class.** `xrr_is_remote_authored` tests the object's class
  (`xrr_is_npc_mirror`), and a peer's own task shadow is of a mirror's class; only the record test
  leaves it out (`s_task_shadows` in `xrr_is_host_creature_se`). A shadow never goes online
  (`xrr_task_shadow_on_added` clears `can_switch_online`), so today the two agree on every object a
  script can reach, and the record test is the one that stays exact. The peer's own actor is neither
  (`xrr_creature_is_mirrored` leaves actors out, and the peer registers no dummy for itself).
- **`se:kill`.** The luabind `kill` of `cse_alife_monster_abstract`
  (`xrServer_Objects_ALife_Monsters_script4.cpp`, inside its `XRGAME_EXPORTS` block) is the thunk
  `xrr_gated_kill`, which asks `xrr_peer_kill_entity_refused(se, "se:kill")`. That predicate takes the
  kind as an argument, and `xrr_gated_kill_entity` passes `alife():kill_entity`. A record that is not
  a host creature's, such as a task shadow, is killed as before. `kill_squad`'s
  `alife_object(id):kill()` on a missing record errors in Lua before the call, as before.
- **The line.** Both log `![xrRazom][authority] <kind> blocked on peer: id=<id> sec=<section>`, with
  `obj:kill` or `se:kill`, under the `s_authority_log` budget (three named per frame, the rest
  counted).
- **What it reads.** The session flag, the a-life registry and the dummy registry, as the switch
  gate does; `obj:kill` adds one `xrr_server_entity` lookup. Script calls, so the main thread.
- **The host's applies bypass nothing.** `handle_npc_died` (peer) and `host_npc_killed` (host) call
  `Die()` directly, as do the avatar's death (`CXrrPeerAvatar::apply_death`) and the dead mirror
  spawn (`xrr_mirror_spawn.cpp`); a join into death sets the actor's health. On the host the
  predicate is false. No xrRazom script calls `kill` on a mirror or an avatar: its two kills
  (`xrr_patch_nta.script`, and `xr_effects.kill_actor` through `xrr_patch_client.script`) are of the
  peer's own actor.
- **`PEER_NPC_KILLED` stays.** `peer_on_crow_die` needs it, since `CAI_Crow::Hit` is not relayed.
  `peer_on_entity_die` remains the report for any local death that is not a script kill, and none is
  known.
- Engine edits: one co-op hook in `CScriptGameObject::Kill`, and one thunk in
  `xrServer_Objects_ALife_Monsters_script4.cpp`. Each includes `bridge/xrr_bridge_world.h`. No wire
  change.
- The `spawn_corpse` `NOP` row restates the create gate. The create gate's commit read it and keeps
  it for now (network design, A4).

Closes: the local-kill window for a script kill, so no peer corpse is left for a creature the host
has alive; the mis-credit of a forwarded self-kill, since nothing is forwarded; the silent offline
record kill.

Does not close: a crow the peer shot (still a report the host may refuse); a peer player's own debug
kill (refused with its line); a GAMMA mod whose peer-only kill is meant to happen, which shows up by
its line.

`mirror_lifecycle` (`base_pass`) keeps the report path under test without a script kill: the peer's
`obj:kill` of a stalker mirror is refused, and a lethal script `hit` on a crow kills it locally the
way a shot does (`CScriptGameObject::Hit` sends `GE_HIT`; `CEntity::Hit` drops the health and calls
`KillEntity` directly; `CAI_Crow::Die` calls `xrr_on_crow_die`), so `peer_on_crow_die` and
`host_npc_killed` still run, and the peer counts one `PEER_NPC_K` †. No scripted test reaches
`peer_on_entity_die`'s send: no local death of a stalker or monster mirror other than a script kill
is known.

**Scripted test**, `tools/xrr_test/tests/script_kill_refused.lua`, after `switch_kill_refused` in
`authority_gates` and `base_pass`, host + peer, save `test_place`:
1. The peer calls `npc:kill(npc)` and `npc:kill(db.actor)` on an online mirror of a stalker the host
   created, and `kill` on the host's avatar. Each logs its `obj:kill` line; the mirror, its record and
   the avatar are alive on the peer, and the stalker and the host's actor are alive on the host.
2. The peer kills its own task shadow (`xrr_net_client.xrr_create_shadow_npc`) with `se:kill`: the
   shadow is dead, and no `se:kill` line names it.
3. The host takes the stalker offline. The peer calls `alife_object(id):kill()` on its offline
   record: the `se:kill` line, the record alive with its health unchanged, and the stalker alive on
   the host. The stalker has no squad, so its squad membership is not tested.
4. The host calls `npc:kill(npc)` on a second stalker. It dies on both machines, and the peer's
   `[xrRazom][RPC-out]` lines after that kill count no `PEER_NPC_K`.

The peer's own actor is not killed here: `player_record` does `db.actor:kill(db.actor)` on a peer.

By eye: Darkscape with the ISG story: the stalkers die once, the peer sees the corpses, and the peer
log shows the refusals and no `PEER_NPC_KILLED` †.

## In the network architecture design

A1's rows for `kill_entity`, essential pstor keys and `se_save_var`, A2's upward facts and its
"Does not close", track C step 2, §6.1 row C, §6.2 "Defensive only" and §8 items 6 and 7 of
[xrr_network_architecture.md](xrr_network_architecture.md) state these decisions and link here for
the shape.
