# Deferred-state timer audit (written 2026-08-29)

Every place in xrRazom where state that arrived over the wire is parked in a
queue behind a wall-clock deadline, classified by what the deadline costs when
it expires. Prompted by `751e36739` (the join NPC-inventory queue): a 5 s
deadline stamped across the join freeze dropped 54 of 54 loadouts 18 ms *after*
the mirrors they were addressed to spawned, and since the host sends each
snapshot once, those NPCs fought empty-handed all session.

Scope: every `Device.dwTimeGlobal + ...` / `Device.dwFrame + ...` stamp under
`src/xrGame/xrRazom/` (50 grep hits; a handful are comments or plain duration
stamps, not deadlines), plus every `time_global()` site in
`xrRazom/gamedata/scripts/`.

Amended after code review 2026-08-29: A1's fix changed from "drop the deadline"
to "raise it" (reasons in A1), A3's precondition made unconditional. A1-A3
implemented the same day - unbuilt, awaiting in-game test.

Classification:

- **(a) LOSS** - expiry discards wire state with no resend path. The bug class.
- **(b) DIAGNOSTIC** - the timer only stops retrying/logging; the state is
  re-derivable or re-sent.
- **(c) RATE/SETTLE** - throttles, settle windows, mute windows. Correct as timers.

Six sites are (a). Two are (b). The rest are (c).

## Why the join window breaks short deadlines

Message dispatch is gated: only the join-flow whitelist
(`is_join_flow_candidate`, `net/xrr_net_rpc.cpp:977`) runs at menu time, so
`ALIFE_ONLINE_BULK`, `NPC_EDGE_BATCH` and the container snapshots all land
*after* the world is live. That is exactly where the stalls are.

From the `751e36739` verification run (the GAMMA peer install's
`appdata\logs\xray_riabkov.log`, attributed by its own
`cwd="D:\Games\Anomaly GAMMA Peer\bin"` line) - **single-frame** times in the
join window:

| time | dt |
| --- | --- |
| 01:05:12.354 | **30410 ms** |
| 01:05:15.427 | 3540 ms |
| 01:05:16.296 | 2374 ms |
| 01:05:27.750 | **11335 ms** |
| 01:05:35.818 | 3874 ms |
| 01:05:36.280 | 3114 ms |

`JOIN_PRE_COMPLETE` at 01:05:13.140, first `MirrorSpawn` at 01:05:28.842 - a
15.7 s gap spanned by frames of 2.4 to 11.3 s. **Any deadline under ~12 s
stamped in this window can be crossed by a single frame.** A deferral is only
checked after its target's `net_Find` fails, so what decides the outcome is
whether the object materialised in the same frame the deadline lapsed.

## (a) LOSS

### A1. Item props, 2 s default, on the join snapshot path

`sync/xrr_container_sync.cpp:520` (expiry) - `:1085` (the call site) -
default `2000` at `sync/xrr_container_sync.h:56`

Every join box / corpse / NPC-inventory snapshot funnels through
`xrr_reconcile_set` -> `xrr_spawn_item_with_snapshot` ->
`xrr_defer_item_props(se->ID, snap, local_id)` with the **2 s default**. The
spawn packet bakes condition / ammo / addons / upgrades onto the CSE; the
deferred half carries what the CSE cannot - `remaining_uses`, the live GL
magazine (`m_magazine2`), and the client-side `upgrade_install` + `InitAddons`.

**The expiry branch logs nothing.** The recycled-id branch a few lines below it
does; the deadline branch erases in silence.

Join window: yes, measured. At 01:05:15.461 one box seeded 1402 items
(`reconcile_set: kind=0 id=54787 spawned=1402`), so 1402 entries carried a
deadline of 01:05:17.461 - and the next two frames were 2374 ms and 11335 ms.

This exact failure is already named in the tree at two *other* call sites and
fixed there by raising the deadline - `sync/xrr_world_items.cpp:2007`:

> A join item's add_online is postponed past precache and drained a few per
> frame, while xrr_defer_item_props measures its deadline from the queue call,
> mid-load. The 2 s default would expire on EVERY entry, silently, before its
> object existed.

(`JOIN_ITEM_PROPS_DEADLINE_MS = 120000`; same reasoning in
`player/xrr_pending_restore.cpp:110`.) The `reconcile_set` site never got the
treatment.

Symptom: half-used medkits and food in looted corpses and boxes read as full on
the peer; a mirror's underbarrel GL reads empty; weapon upgrades are absent from
the client object until it reloads.

Fix (amended): **raise the call-site deadline to 120 s and log the expiry** -
the same fix the exemplar itself chose - NOT drop the deadline. Dropping it is
unsafe here, unlike A2/A3, for three reasons:

1. `s_pending_props` is never cleared - no teardown/session reset exists - so a
   never-materialising entry would persist forever, including across a
   disconnect→rejoin into a world where every id has been re-minted.
2. The fingerprint guard only fires when the id *resolves* to a different
   section. It cannot drop a never-resolving entry, and a same-section re-mint
   passes it and takes stale props.
3. A pending entry counts as "already present" in every later reconcile of its
   container (`:906`) - matched, snapshot refreshed, no spawn. With a deadline a
   dead entry expires and the next snapshot respawns the item; without one it
   suppresses that item permanently, turning "props lost" into "item never
   appears".

### A2. `PendingMirrorSetup`, 3000 ms

`mirror/xrr_mirror_spawn.cpp:293` (stamp) - `:354` (expiry)

Per mirror this loses: visual, initial body / mental / movement state,
`planner_state`, `invulnerable`, the `alive == 0` corpse-on-join ragdoll (a host
corpse stays standing on the peer), the retained disguise community,
`apply_actor_goodwill`, and for an avatar the whole `DeferredPlayerEquipped` -
which the timeout then *erases* (`:361`). Body/mental/movement are the one
partial exception: the delta stream repairs them at the host's next change of
those bits. Everything else is unrecoverable - `ALIFE_ONLINE_BULK` is one-shot
and the AI bulk is delta-encoded with no keyframe.

The stamp lands after the `dwPrecacheFrame > 0` gate, i.e. inside the stall
window - 3000 ms against a measured 3114 ms frame and an 11335 ms one.
Empirically it has not fired (0 `MirrorSetup timeout` across three GAMMA joins),
but the margin is one bad frame.

Fix, exemplar-shaped: drop the deadline. Both despawn edges already call
`drop_pending_setup(id)` (`net/xrr_rpc_alife.cpp:84` and `:129`), so the
invalidation is sound, and the queue is bulk-cleared by `begin_level_teardown`
on every transition - no growth path. **Precondition:** `push_mirror_setup`
must dedupe one-per-`client_id`, newest wins - `xrr_rpc_alife.cpp:124`
currently leans on the 3 s window for exactly that ("push_mirror_setup does
not dedupe, so a re-online inside that window would replay pre-offline state").
The timeout's other job - erasing a stranded avatar `DeferredPlayerEquipped` -
moves to `drop_pending_setup`, which is the deterministic version of the same
cleanup.

One coupling the audit missed: this queue feeds `has_pending_spawns()`, the
join load-hold predicate, and the hold has no timeout of its own - so the 3 s
deadline was incidentally its release valve, and without it a
never-materialising setup holds the load screen instead of degrading to a
broken NPC. Accepted deliberately: the only writer is the in-process spawn
pipeline (`switch_online` precedes every push, never the wire), the hold
already trusts `JOIN_BULK_COMPLETE` with no watchdog, and the shroud exists
precisely so a half-spawned world is never handed to the player.

### A3. `PendingWeaponChange`, 15000 ms

`mirror/xrr_mirror_weapon.cpp:511`

`ALIFE_NPC_WEAPON_CHANGE` is an edge, coalesced into `NPC_EDGE_BATCH`
(`ai/xrr_ai_broadcast.cpp:582`) and sent once. The deferral holds its own
`section` / `slot` payload and never writes `m_weapons`, so on expiry the desire
is gone: the mirror keeps whatever the spawn bulk gave it until the host's next
weapon change for that NPC. Not re-derivable.

**Soundness caveat - this is the one structure with a real id-recycling hole.**
`xrr_offline_mirror` calls `cancel_pending_arm(id)` (which erases both weapon
queues), but `xrr_teardown_mirror` (ENTITY_RELEASED) does not, and
`remove_client` (`mirror/xrr_mirror_registry.cpp:108-117`) does not touch them
either. Today the 15 s deadline reaps the orphan; `drain_pending_weapon_changes`
gates on `resolve_obj`, so a surviving entry would fire only once the id is
re-registered as a mirror - i.e. precisely the recycle case. Removing the
deadline requires adding `cancel_pending_arm(id)` to `xrr_teardown_mirror`
first - and it must be **unconditional** (beside `drop_npc_inventory`, not
inside the `is_mirror_or_corpse` branch): a change can be queued for an id
whose mirror is still only *queued*, and teardown then takes the
`queued_spawn_released` branch. `remove_client` gets it too, covering the
other `remove()` callers. With that, the ordered-reliable-stream argument
(release always precedes a re-mint) closes the recycle hole; the queue already
dedupes latest-per-id and is teardown-cleared, so growth stays bounded by NPC
count. That asymmetry is worth closing on its own merits.

Exposure is also slightly worse than the deadline suggests: 15 s is *below*
the measured 15.7 s world-live → first-`MirrorSpawn` gap, so an edge arriving
early in an ordinary GAMMA join window can expire.

### A4. Parented `ITEM_SPAWN`, 60000 ms

`sync/xrr_world_items.cpp:403`, `PARENTED_SPAWN_TTL_MS`

An item spawned into an NPC/container mirror that never resolves; the item
simply does not exist on the peer. Loud log. 60 s clears the measured join
window comfortably - a peer level transition is the residual risk.

### A5. `s_pending_materialize`, 15000 ms

`sync/xrr_possession.cpp:1798`

Host side. On expiry the peer's avatar carries no real inventory for the rest of
the session ("peer keeps a cosmetic avatar"). Distinct from the rest of the
class: the source (`PeerDb`) survives, so the fix is a **retry**, not a queue
redesign. Loud.

### A6. PDA role spot, 30000 ms

`sync/xrr_pda_role.cpp:154`

A `MAP_SPOT_DELTA` role marker for a mirror that never onlines is dropped. Same
shape as the exemplar, but loud and cosmetic - a missing PDA icon.

### A7. `PendingPeerGrenade` phase 2, 500 ms - the shortest deadline in the tree

`mirror/xrr_mirror_spawn.cpp:677` (stamp) - `:689` (expiry)

The entity is spawned but `peer_activate_throw` never runs, so the bolt or
grenade sits motionless at the throw origin. `add_online(..., true)` forces the
CObject so it normally resolves next frame - but 500 ms is one stalled frame.
Loud; damage stays host-authoritative either way.

This deadline should be raised (a few seconds), never removed: if the host's
grenade is released before the peer's CObject resolves, a deadline-less entry
outlives the entity and a recycled missile id could get `peer_activate_throw`
fired at it.

## (b) DIAGNOSTIC

- **Arm timeout, 6000 ms** - `mirror/xrr_mirror_weapon.cpp:417`. `m_weapons`
  survives, and the ~60 Hz `AI_FLAGS` heartbeat calls `reconcile_drawn_weapon`
  -> `reconcile_active_weapon` every tick without re-queueing. The post-fix log
  shows 3 timeouts, all `in_inv=1 act_slot=0` (item present, activation
  lagging), all recovered. Also self-cleaning on release:
  `reconcile_active_weapon` returns `true` when `m_weapons` has no entry
  (`:134`). Correct as-is.
- **Torch switch, 6000 ms** - `mirror/xrr_mirror_torch.cpp:227`. `m_torches`
  survives; the next `AI_TORCH` heartbeat re-issues `ensure_torch`, and the
  drain drops the entry cleanly when the torch is gone. Correct.

## (c) RATE/SETTLE

`SETTLE_MS` (npc inventory), `GEAR_INFLIGHT_MS`, `BOX_SPAWN_DELAY_MS` /
`CORPSE_SEND_DELAY_MS` / `BOX_POLL_DEADLINE_MS`, `NPC_SNAPSHOT_SETTLE_MS` +
`NPC_SNAPSHOT_DEADLINE_MS`, `CONTAINER_SYNC_TTL_MS`, `TRADE_SUPPRESS_TTL_MS`,
`RESTOCK_RESYNC_DELAY_MS`, `TRADE_UI_GRACE_MS`, `TRADE_OPEN_TIMEOUT_MS`
(opens-anyway settle cap, loud), the artifact remote-reveal 6 s
window, `XRR_TRANSITION_SETTLE_MS`, `s_host_menu_block_until`,
`XRR_INTENT_INFLIGHT_TTL_MS`, `SUPPRESS_TTL_MS` / `CONSUME_WINDOW_MS`,
`XRR_RESCUE_REPLY_TIMEOUT_MS`, the avatar and torso animation windows,
`AVATAR_DROP_WAIT_FRAMES`, `XRR_CREATION_PARENT_WAIT_FRAMES`.

Lua: every `time_global()` site is a throttle, a mute window, or a retry backoff
whose state survives - `PENDING_TTL_MS` 120 s in `xrr_patch_anomalies` (loud),
`create_block_until` 10 s backoff and `ENEMY_SPOT_TTL` in `xrr_net_client` (the
host keepalive re-sends), `TASK_RESTORE_SILENCE_MS`, `dis_suppress_until`, the
MCM and difficulty `FLUSH_DELAY_MS`, the glowstick 2 s force-apply. **No Lua
equivalent of the exemplar bug.**

## Recommended order

1. **A1** - raise the reconcile-site deadline to 120 s + log the expiry; the
   fix precedent is already in the repo, and it silently touches every join.
2. **A2** - needs the `push_mirror_setup` dedupe first, then the deadline goes.
3. **A3** - close the `xrr_teardown_mirror` / `cancel_pending_arm` asymmetry
   first (unconditionally - worth doing regardless), then the deadline goes.
4. A7, A5, A4, A6 - low, in that order. A5's fix is a retry (the `PeerDb`
   source survives); A7 keeps its deadline (see above).

1-3 implemented 2026-08-29; 4 not started.
