# Contradictions M_MG1 — modding_guide.md §1–§5 vs code

Format: doc says / code does — anchor — confidence.

1. **§5.2 rule "not keyed by item id" and §5.7 rule "never also list in the per-player manifest"**
   - Doc: "this blob applies last, at join, and would beat the live per-item channel" / "That blob
     applies last, at join, and would overwrite what the item's own channel just delivered".
   - Code: the per-player blob applies once, at world creation, before the actor comes online:
     `CLevel::xrr_net_start_world` (`Level_start.cpp`) → `xrr_inject_peer_gear` →
     `XrrPendingRestore::inject_at_world_create` (`player/xrr_pending_restore.cpp`) spawns the gear,
     reads each item's se blob with riders applied (`xrr_read_item_se_data`, `apply_mdata` default
     true), then `apply_mdata()` → `xrr_peer_mdata_apply` assigns each key whole
     (`xrr_peer_mdata.script`, `m[key] = decode_value(v)`). It is first relative to every other item
     channel, last only relative to the gear riders it overwrites; afterwards the 5 s sweep makes it a
     second writer.
   - Confidence: high.

2. **§5.2 "The restore runs … before the peer's gear is placed"**
   - Doc: before the gear is placed.
   - Code: the gear entities already exist (offline actor children) when the restore runs; the restore
     precedes `Server->SLS_Default()`, i.e. the actor and gear coming online
     (`inject_at_world_create`, `Level_start.cpp`).
   - Confidence: high (wording-level).

3. **§5.6 "xrRazom reads the manifest once per session, when the first peer joins"**
   - Code: `ensure_armed` (`sync/xrr_world_mdata.cpp`) on the first of `xrr_world_mdata_tick` (host
     with peers), `xrr_world_mdata_touch` (host with peers), `xrr_world_mdata_send_join`; reset at
     session end (`xrr_world_mdata_reset`, `XrrNetManager` session teardown).
   - Confidence: high. Effect for mod authors ("load-time insert is early enough") is unchanged.

4. **§5.4 "Keys in that namespace (`xrr_local_`) never cross the wire in either direction"**
   - Code: `pstor_strip_key` (`sync/xrr_pstor_serialize.cpp`) is the only prefix test and serves only
     the NPC dialog-lock snapshot (`net/xrr_rpc_npc_trade.cpp`). `snapshot_capturable`
     (`sync/xrr_peer_pstor.cpp`) captures a peer's `xrr_local_` key like any other: to PeerDb every
     5 s, back at rejoin `RESTORE`.
   - Confidence: high. Also stated by session_lifecycle.md and quest_task_sync.md; `lua_api.md`
     Peer Vars section repeats the wrong claim.

5. **§5.1 "stores those values per player in a sidecar file next to the host's save"**
   - Code: peer `report` every 5 s → host PeerDb in memory; sidecar written only at a host save
     (`xrr_on_alife_save`, session_lifecycle.md "PeerDb reaches disk only in the sidecar, at a host save").
   - Confidence: high (imprecise rather than false).

6. **§5.1 "A key over the limit stops updating — the host keeps its last value that fit — with a line
   in the peer's log"**
   - Code: true for the 4 KB value cap only; a key past the 256-count or 64 B key-length cap is dropped
     from the capture and diffs as a DELETE (`snapshot_capturable`, `report`). The log line is a
     count, not the key name.
   - Confidence: medium (count-cap branch read; no runtime test).

7. **§5.2 "a peer fires `save_state` only at level change and session end"**
   - Code: also once when the channel arms after join (`xrr_peer_mdata_fire_if_ready` →
     `xrr_peer_mdata_prime`), and once per session from `xrr_item_mdata` `prime` when an item key is
     declared.
   - Confidence: high.

8. **§5.2 "up to 8 levels of nesting"**
   - Code: per-player value encoded at depth 7 (`MDATA_VALUE_DEPTH`, `sync/xrr_peer_mdata.cpp`); the
     script's 8 counts `m_data`. World (`VALUE_DEPTH = 8`) and item values keep 8.
   - Confidence: medium (counting convention).

9. **§5.7 "An item sitting in a container the host has open is the one gap"**
   - Code: `poll` (`xrr_item_mdata.script`) covers only the local actor's inventory; item_sync.md's
     known gap is a host edit to an item in a box a **peer** has open.
   - Confidence: medium.

10. **§4.2 "More `XrrAvatarAwareCall` users … `xrr_patch_paw.script`"**
    - Code: `xrr_patch_paw.script` never calls it (switches PAW off in a session, `switch_off_in_session`).
    - Confidence: high.

11. **§4.4 table, release row and ammo row scope**
    - Doc: release refused "on an item inside a box, corpse or NPC, on a mirror NPC or avatar";
      ammo write ignored "on an ammo box in a shared box or a corpse".
    - Code: both go through `host_owns` (`sync/xrr_entity_release.cpp`): anything parented to
      something other than the local actor, plus parentless world-seed fixtures, world rows, host
      creatures, squads, avatars. Ammo refusal also logs (`xrr_script_ammo_write_refused`).
    - Confidence: high.

12. **§4.4 table, unload row**
    - Doc implies every host-owned weapon unload is sent to the host.
    - Code: a live NPC's weapon is refused without a send (`xrr_route_weapon_unload`, comment "a live
      NPC's weapon is refused"), though it still logs "UNLOAD intent".
    - Confidence: high.

13. **§5.2 "fires your mod's `load_state` against it"** (edge)
    - Code: an empty blob (first join, or nothing stored) skips `apply_blob`, so no `load_state` and no
      `xrr_item_mdata_ensure_tables` (`xrr_peer_mdata_apply` in `sync/xrr_peer_mdata.cpp`).
    - Confidence: high; impact low (vanilla new-game parity).

14. **Code comment vs code**: `alife_simulator_script.cpp` comment above `xrr_gated_create` says every
    create/create_ammo/register is refused on a peer; the wrappers exempt `id_parent == 0`.
    - Confidence: high; cosmetic.

15. **session_lifecycle.md "an over-cap key keeps its previous baseline instead of reading as a delete"**
    vs `snapshot_capturable` count/key-length branches (see 6) — sibling-doc contradiction surfaced by
    this check.
    - Confidence: medium.
