# Ledger: W1 G1 memory notes, V rows, U row, proposed code issues

Package W1, group G1. Memory dir: `C:\Users\riabk\.claude\projects\D--Playground-prison-xray-monolith-xrRazom\memory\`.
Paths are relative to `src/xrGame/xrRazom/` unless they start with `src/` or `xrRazom/`.

## 1. Memory: `project-world-connect-spawn.md`

**Facts checked.**
- "Merged as PR 97 (46beba366)", stages 1–7c and P2 tested: matches the plan's record; not re-checked in
  git here.
- **Open → "Rarer PR 97 review findings"**, each against the tree:
  - 64 KB se-blob `u16` length: open (`xrr_write_se_blob_field`, `sync/xrr_item_se_data.cpp`, writes
    `u16(blob.size())` then the whole blob; `walk_stream` then fails the cut). In the objects guide's
    known gaps. Also affects a creation-row entry (`read_rows` → `xrr_host_row_read` misparses →
    "entry … malformed — the rest of the message dropped"): add that half to the gap.
  - `refresh_from_rows` weapon binding, `CLAIM_WAITS` fallback to `create_mirror_cse`: creature side
    (`mirror/xrr_mirror_spawn.cpp`) → W2.
  - Stash forget on squatter eviction: open (`xrr_on_alife_entity_release` calls
    `XrrPdaSync::forget_stash_object` before the host gate, so a peer squatter release erases a parked
    spot). In the guide's known gaps.
  - Offline door `LOGIC_SECTION`, pins not in the cut, 128-root pre-cut cap: open; all three in the
    guide's known gaps.
- **Open → P2 residuals** (class-B park, G1, S6): open, in the guide's known gaps.
- **Open → P3** (task-text log, no rate limit): open (`xrr_patch_task_guards.script`,
  `printf("![xrRazom][quest] %s functor threw for %s: %s")`, unbudgeted). Proposed code_issues row §4.
- **Open → follow-ups**:
  - "remaining `xrr_release_in_flight` users moved to `xrr_client_slots_clear`": **stale**. Cleanup C3 did
    it; `xrr_release_in_flight` keeps one caller by design (`xrr_release_squatter`,
    `sync/xrr_entity_release.cpp`).
  - "the mirror weapon as a slot switch": **stale**. C4 found it already is one and rejected the
    refactor; the addon fix shipped (`XRR_ADDONS_UNSTATED`).
  - `PLAYER_STATE: no avatar` noise: still logged unbudgeted (`resolve_dummy_object`,
    `net/xrr_rpc_player_sync.cpp`, `… no avatar for peer=…`). Player domain; stays in memory.
- **Durable facts**:
  - "Only the DRX dialogs record a squad as task giver": not in any guide; squad-lookup domain → W2
    (`world_sync_creatures.md` squads) or Q. Until placed, memory holds it.
  - "Online/offline edges are hard to see in-game: test through log lines and `xrr_goto`": in
    `world_sync_overview.md` Debugging and `world_sync_creatures.md` logs. Drop from memory.
  - "Peer-side debris kept out of the save with `flNotSave`, not `flCanSave`": true
    (`spawn_world_object`, `sync/xrr_world_objects.cpp`, sets both; physics classes read `flNotSave`);
    in `docs/engine/alife-objects-ids.md` Saving and the objects guide. Drop from memory.

**Proposed note after the fold** (exact text, body):

> Shipped as PR 97 (46beba366, 2026-10-22). How it works: `docs/guides/world_sync_overview.md` (model,
> rules, decisions) with `world_sync_objects.md` and `world_sync_creatures.md`; open gaps are in their
> "Known gaps".
>
> **Only memory holds**
> - The `no avatar for peer=…` line (`resolve_dummy_object`) floods while the join bulk applies; not
>   budgeted.
> - Only the DRX dialogs record a squad as task giver; `npc_give_task` records the NPC, so the squad
>   lookup matters only for DRX squad members (Lukash's bodyguards). *(Drop once W2 places it.)*

Description line: `"World connect-spawn (PR 97, 46beba366); how it works is in the world-sync guides; memory keeps two leftovers"`.

## 2. Memory: `bug_host_static_objects_destroyed.md`

**Facts checked.**
- The heal exists: `xrRazom/gamedata/scripts/xrr_patch_logic_heal.script`; the door-state apply's guard
  is `xrr_patch_activatables.try_apply_door_state`. Behaviour not re-traced (not W1's code).
- The trap's doc home, `docs/engine/lua-script-env.md` "Vanilla script state traps", exists but holds
  no `xr_logic` "nil" entry yet (the section has task objects, timer sections and
  `reset_all_relations`). Package E's.
- **Open → release-path backlog**, against today's tree:
  - `OnEntityDespawnRequest` (`xrRazom/gamedata/scripts/xrr_net_server.script`, host): refuses
    creatures and avatars, otherwise releases whatever id a peer names. `DESPAWN_REQUEST` carries a
    bare `u32` id, no section (`xrr_world_request_entity_despawn`, `net/xrr_rpc_world.cpp`). Callers on
    the peer: `alife_release` inside the peer-chain window, `alife_release_client`, the tent/bag
    pack-up (`xrr_core.script`, `xrr_patch_common.script`). **Partly still open**: no section check, so
    a stale id can release a successor at a recycled id; and nothing limits it to objects the peer
    could touch. Proposed code_issues row §4.
  - "The pickup direct path releasing whatever id a peer names": not traced (item-take path, package
    I's domain). Stays unverified.
- Nothing in this note is world-sync guide material. It is W1's only because it names host static
  objects.

**Proposed note after E folds the trap** (exact text, body):

> The vanilla `xr_logic` "nil" save poison and its heal are in `docs/engine/lua-script-env.md`
> ("Vanilla script state traps").
>
> **Open:** the pickup direct path may release whatever id a peer names — not re-audited since the
> shared-id rework; check before acting. (The despawn request moved to `code_issues_to_revalidate.md`.)

**Proposed paragraph for E** (for `lua-script-env.md` "Vanilla script state traps"; E checks it against
`V:xr_logic.script` before writing):

> **Vanilla: a save before a binder's first update poisons its logic.** Restrictor, physic-object, heli,
> car and smart-terrain binders initialise `xr_logic` on their first update, up to ~6 s after the
> actor's. A save in that window stores `active_section = ""` and `section_logic = ""`; on load
> `xr_logic.load_obj` turns `""` into the string `"nil"`, `initialize_obj` never re-derives, and the
> object stays logic-less. One more load-save cycle makes it read `section_logic = "logic"`,
> `active_section = ""`, the same bytes as a finished one-shot. xrRazom: a peer's save request makes the
> host save seconds after a load, so co-op hits it; `xrr_patch_logic_heal.script` heals both forms (the
> second only when the logic ini has no reachable whole-word `nil`) and carries the loaded state through
> a pre-init `save_obj`.

## 3. The settle rows

### U row: do creation rows have a level filter?

**CONFIRMED: no level filter, by design.** `xrr_on_alife_object_added` (`sync/xrr_creation_rows.cpp`,
called from `CALifeSimulatorBase::register_object(…, true)` in `src/xrGame/alife_simulator_base2.cpp`)
records `{id, section}` for every new entity, host only, peers present. The drain's `skip_reason` tests
creature, player-held, offline-creature root, `xrr_world_rows_skips_root`, `redundant()`, `can_save()`,
withheld section and the suppression ledger — no level. On the peer, `apply_entry` registers a
parentless row offline wherever it lies. So off-level creations reach every world-subscribed peer.
This is the model, not a gap: the peer holds the host's whole non-creature registry on every level
(`world_sync_overview.md` The model). U's "off-level gap" wording is withdrawn. Fold as a one-line rule
in the objects guide's creation-rows Host section ("no level test: an object created on another level
reaches the peer and waits there offline").

### V row (a): a joiner never receives the host's car-wreck debris

**CONFIRMED** (already a guide known gap; widen its wording).
- A car explosion (`CCar::CarExplode`, `src/xrGame/Car.cpp`) calls `CPHDestroyable::Destroy(ID(),
  "physic_destroyable_object")` when the car has a `destroyed` section (`CanDestroy`). On the host that
  spawns one piece per destroyed visual through `GenSpawnReplace` (`src/xrGame/PHDestroyable.cpp`), each
  with `source_id` = the car.
- Those pieces are break debris (`xrr_is_break_spawn_debris`: a `CSE_PHSkeleton` with `source_id != −1`).
  The cut drops them (`filter_root`), creation rows skip them ("other channel"), and
  `WORLD_OBJECT_SPAWN` goes out only from the host's client `net_Spawn` (`xrr_on_object_net_spawn` →
  `xrr_on_world_object_online`), i.e. the host's online edge, which is past by the time a peer joins.
- The hull gives the joiner nothing either: the host releases it once its pieces have notified
  (`CPHDestroyable` `CanRemoveObject` → `DestroyObject`), so there is no hull left to cut. (`Destroy`'s
  `phs->SetNotNeedSave()` does not reach a car: `obj->PHSkeleton()` resolves to
  `CPhysicsShellHolder::PHSkeleton`, which returns null, because `CCar` does not override it. A cut in the
  short window before the release would carry the hull with its saved state.)
- Two ways a piece still reaches a joiner: the piece goes offline and back online on the host (a fresh
  online edge, `WORLD_OBJECT_SPAWN` to every world-reachable peer); or the host saves, which clears
  `source_id` (`CSE_PHSkeleton::load`, `src/xrServerEntities/xrServer_Objects.cpp`) — a permanent piece
  (no autoremove, so no `flNotSave`) then rides the next cut as an ordinary physics object. Timed pieces
  carry `flNotSave` after that save and never ride a cut.
- A car without a `destroyed` section is not destroyed: its hull stays, rides the cut, and
  `JOIN_DESTROYED_OBJECTS` restores `b_exploded` (as the guide says).
- **Guide text**: "A joiner sees no debris, and no hull, from a break or car explosion that happened
  since the host's last save (a timed piece never); no hull and no wreck of a heli that exploded before
  it." Cosmetic; vanilla MP behaves the same. The code_issues row can close as "by design, in
  `world_sync_objects.md` known gaps".

### V row (b): broken-off car parts (split copies)

**PARTLY.** The physics split path is `CPHSkeleton::PHSplit` → `SpawnCopy` (host only;
`src/xrGame/PHSkeleton.cpp`), whose copy is a `ph_skeleton_object` with `flSpawnCopy` and
`source_id` = the source. Its host client `net_Spawn` sends `WORLD_OBJECT_SPAWN` with `source_id` and
the source's pending split bone (`write_object_fields`, `sync/xrr_world_objects.cpp`); the peer forces
the same break with `xrr_split_at` and spawns the copy into it (`spawn_world_object`).
1. *"A joiner never receives an unsaved split copy (an all.spawn source arrives with the part still
   attached)."* **First half CONFIRMED, second half mostly WITHDRAWN.** The copy is break debris until
   the host's next save, so neither the cut nor creation rows carry it. But the source's row is
   refreshed when the source is online on the host (`refresh_for_row` → `net_Save` →
   `CPHSkeleton::SaveNetState`, which writes the visible-bones mask and root), so the joiner's source
   arrives **with the part missing** and no part on the ground. The part shows still attached only when
   the host's source was offline at the cut and the host has not saved since the split (its CSE holds
   the pre-split bones). After a host save a permanent copy rides the cut like any physics object.
2. *"A split copy is dropped when its source isn't live yet."* **CONFIRMED.** `spawn_world_object` claims
   the id, then skips when `net_Find(source_id)` is null or `xrr_split_at` fails (`WorldObject split copy
   … skipped: source … has no part at bone …`); nothing parks or retries it. Typical case: the peer is far
   from the break, so its own row copy of the source is offline. The peer's source then comes online
   later from its row, still whole, until the host's copy has a new online edge. The claim that ran first
   leaves nothing wrong behind: it only evicted a squatter or withdrew a lease-pool id, both correct for a
   host-minted id (`xrr_claim_host_id`, `xrr_adopt_host_id`, `sync/xrr_mirror_map.cpp`).
3. *"A ghost copy remains when the source is gone."* **PARTLY — mechanism traced, not observed.** The peer's
   copy CSE keeps `flSpawnCopy` and `source_id` (set in `spawn_world_object`) until the peer's next
   `ClientSave`; the client clears them only on its temporary spawn CSE (`CPHSkeleton::Spawn`,
   `CLevel::cl_Process_Spawn` destroys the temp). If the peer's own a-life switches the copy offline and
   back online before a peer save (the peer walked away while the host stayed near, so no
   `WORLD_OBJECT_REMOVE` came), `CPHSkeleton::Spawn` runs the copy branch again: with the source gone, the
   xrRazom early return (`if (!source && xrr_peer_in_session()) return true;`); with it present,
   `UnsplitSingle` finds no parked shell ("hack" return). Either way the copy gets no physics shell, and
   `CPhysicsSkeletonObject::net_Spawn` (base `CPhysicsShellHolder`, null-guarded shell test) still makes
   it visible with the whole source visual. That is a ghost, not a crash. Through `WORLD_OBJECT_SPAWN` itself the source is checked first, so that path cannot make one
   (except a source destroyed between the check and the next frame's client spawn). Proposed code_issues
   row §4; ask the user whether a frozen duplicate of a broken object has been seen on a peer.

## 4. Proposed code_issues rows (`code_issues_to_revalidate.md`; Found by = W1)

| Issue | Where | Status | Found by |
|---|---|---|---|
| A peer-side split copy re-onlined by the peer's own a-life before a peer save spawns as a ghost: its CSE still has `flSpawnCopy`, so `CPHSkeleton::Spawn` takes the copy branch, finds no source (early return) or no parked shell (`UnsplitSingle` hack), and the object is drawn with the whole source visual and no shell | `sync/xrr_world_objects.cpp` `spawn_world_object` (sets `flSpawnCopy` on the peer's CSE); `src/xrGame/PHSkeleton.cpp` `CPHSkeleton::Spawn`; `src/xrGame/PhysicsSkeletonObject.cpp` `net_Spawn` | traced in code, not observed; ask the user | W1 |
| `DESPAWN_REQUEST` carries a bare id: the host releases any non-creature, non-avatar id a peer names, with no section check (a stale id releases a successor at a recycled id) | `net/xrr_rpc_world.cpp` `xrr_world_request_entity_despawn` / `handle_despawn_request`; `xrRazom/gamedata/scripts/xrr_net_server.script` `OnEntityDespawnRequest` | design question; partly hardened (creatures, avatars refused) | W1 (from `bug_host_static_objects_destroyed` memory) |
| The task text-functor failure line is not rate-limited: 2,665 lines on one peer in a 3.5 h session | `xrRazom/gamedata/scripts/xrr_patch_task_guards.script`, the `title`/`descr` wrapper (`functor threw for …`) | open, log noise only | W1 (plan 7b-3 P3) |
| V (a) car-wreck debris row | — | close: by design, guide known gap (see §3) | W1 |
| V (b) split-copy row | — | replace by the ghost row above; halves 1–2 are by design, guide known gap | W1 |

## 5. Guide-wrong list

All placed in `xrr_world_connect_spawn_plan.md` §4 (GW1–GW6) and indexed in
`contradictions_W1_G1.md`.
