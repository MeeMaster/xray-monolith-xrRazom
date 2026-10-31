# Mod notes — Dynamic Anomalies Overhaul (DAO): host-only lifecycle, shared flash jump

`234- Dynamic Anomalies Overhaul - Demonized`, enabled. Patch:
`xrRazom/gamedata/scripts/xrr_patch_drx_da.script`. It registers from its own `on_game_start` (no
`xrr_callbacks` entry) and applies only when `drx_da_main.anomalies_hit_functions` exists. Log:
`[xrRazom][drx_da] patch applied: … 9 lifecycle functions are peer NOPs`.

## What the general layers already do

- **Zones reach a peer as rows.** DAO's zones are runtime-minted, parentless, saveable
  `CSE_ALifeCustomZone`s. They ride the cut (`build_cut`), new ones leave as creation rows
  (`xrr_on_alife_object_added` → `xrr_creation_rows_host_tick`), and their on/off state rides
  `ZONE_STATE`: [the cut](../../guides/world_sync_objects.md#what-goes-in),
  [anomaly zones](../../guides/world_sync_objects.md#anomaly-zones).
- **A peer cannot create them.** `xrr_gated_create` (`src/xrGame/alife_simulator_script.cpp`) refuses
  Lua `alife():create` on a peer (`!XRR: alife():<sec> blocked on client`).
- **A peer cannot destroy them.** Every Lua-facing teardown is gated by `host_owns`
  (`sync/xrr_entity_release.cpp`): `alife():release`, `destroy_object`, `_G.alife_release` and
  `safe_release_manager.release`. Mechanism: "The host decides what is the host's" in
  [world_sync_overview.md](../../guides/world_sync_overview.md) and
  [release and destroy](../../engine/alife-objects-ids.md#release-and-destroy).
- **DAO's behaviour queue is inert on a peer.** `register_anomalies_behaviour` rolls
  `time_active` / `time_cooldown` per machine and runs on the peer too, but its `enable_anomaly` /
  `disable_anomaly` reach `CCustomZone::SwitchZoneState`, which returns on a peer. The host's switch
  arrives as `ZONE_STATE`, one RTT plus DAO's 5-per-tick queue slice behind.

## Our patch

### Peer: nine lifecycle functions are no-ops

`PEER_NOP` + `gate_peer_lifecycle` wrap these `drx_da_main` entries to return while
`XrrIsConnected()`. DAO's callbacks are captured at `on_game_start` but call these by name, so the
module-table swap reaches them. A name missing from the mod logs
`![xrRazom][drx_da] <name> is gone from the mod — not gated`.

| `drx_da_main` function | What it would do on a peer |
|---|---|
| `drx_da_update_dynamic_anomalies` | level-entry clean + artefact clean, then spawn |
| `clean_dynamic_anomalies_on_level` | `remove_anomaly_obj` on the level's zones |
| `clean_old_dynamic_anomalies_on_level` | `remove_anomaly_obj` on the pstor-tracked (`drx_da_anom_id_*`) zones |
| `clean_dynamic_anomalies_global` | per level: `clean_artefacts_on_level`, then `sim:release` of the zones on every other level (the current level's are disabled) |
| `force_clean_dynamic_anomalies_global` | the MCM button: `sim:release` on every level |
| `clean_artefacts_on_level` | `safe_release_manager.release` on remembered ids, no parent check |
| `spawn_artefacts_on_level` | spawns, refused by the create gate |
| `update_dynamic_anomalies_on_level_after_surge` | opens with `clean_dynamic_anomalies_global` |
| `remove_anomaly_obj` | `destroy_object` online, `alife():release` offline |

With the ownership gate in place these are noise suppression and table hygiene, not crash prevention:
the gate refuses each release anyway, but loudly, and the peer's DAO tables would drift from what it
was told.

### Flash mine time jump: once, on the host

`anomalies_hit_functions.zone_mine_flash` is replaced. DAO's `actor_on_before_hit` looks it up by the
draftsman's section at call time, and dispatches only with a draftsman.

- No session: the original.
- In a session, `flash_time_travel` rolls 3–8 h and 1–59 min once. A peer (`XrrIsClient()`) sends
  `xrr_use_intent.request{verb="drx_da:flash_time", obj_id=<zone id>, args="h:m"}`
  (`WORLD_USE_INTENT`, fire-and-forget); the host calls `host_apply_flash_time` directly. The local
  actor effects (health restore minus 0.01–0.04, sleep and thirst from the same roll, the fatigue
  light) stay on each machine.
- `host_apply_flash_time(zone_id, h, m)` drops a second jump from the same zone inside
  `FLASH_DEDUPE_MS` (10 s), then runs `level.change_game_time` (the engine sends `TIME_SYNC`,
  [the world clock](../../guides/peer_world_actions.md#the-world-clock)), reselects the weather, sets
  `time_forwarded` on the surge and psi-storm managers and calls `XrrWorld():SendWeatherChanged(true)`.
  Logs `[xrRazom][drx_da] flash_time zone=… applying +h:m` / `… already applied — skipped`.
- The host handler `on_flash_time_intent` accepts `^(%d+):(%d+)$` with `h ≤ 12`, `m ≤ 59`, else logs
  `![xrRazom][drx_da] flash_time from … bad args … — dropped`.

Without the patch a peer's own jump is refused by `xrr_time_advance_blocked`
(`net/xrr_time_authority.cpp`); the patch makes it happen once, for everyone.

### Host: a peer's artefact pickup

DAO forgets an artefact id only in its own `actor_on_item_take` / `npc_on_item_take`, and
`clean_artefacts_on_level` releases every remembered id without a parent check. `on_peer_item_take`,
registered on `xrr_on_peer_item_take` ([takes](../../guides/item_sync.md#takes)), calls
`drx_da_main.actor_on_item_take` and `drx_da_main_artefacts_movement.actor_on_item_take` for an
artefact. DAO's `taken created artefact …` line (DAO `debug_mode`) proves it.

### MCM

`xrr_mcm_authority.script` declares `drx_da` host-authored, with `drx_da/debug_mode`,
`drx_da/save_after_cleanup` and `drx_da/delete_dynamic_anomalies` (a command wearing a checkbox) left
local. Mechanism: `XrrMcm()` in [lua_api.md](../../guides/lua_api.md).

## Hits that never reach DAO's handlers

- **Monsters.** DAO's `anomalies_monster_hit_functions.zone_mine_flash` queues the monster with
  `safe_release_manager.release`. On a peer that is refused for any host-owned id
  (`[xrRazom][srm] refused host-owned …`), so a mirror is never switched offline locally; the host's
  release reaches the peer as the mirror's teardown.
- **Avatars.** DAO dispatches on `actor_on_before_hit` (`db.actor` only) and `monster_on_before_hit`
  (stalkers get only the Rebounder's transient `npc_on_before_hit`); the `CActor`-derived avatar is
  neither, so a host-side flash on an avatar runs no DAO handler. Check this for any mod that keys
  destructive behaviour off a before-hit class dispatch.

## Debugging

DAO's `printf` is gated on its MCM `debug_mode` (a local key): turn it on for a run that needs DAO's
own lines.

## Decisions

- **Ownership, not class, decides a peer-side release**, and the gate wraps the Lua-facing doors, not
  the C++ release the host's applies use. Both are the general rule (world_sync_overview.md).
- **All nine NOPs stay under the gate.** They mutate existence, not zone state; `ZONE_STATE` owns
  none of it.
- **No per-zone behaviour-property sync.** Per-machine clock schedules cannot stay aligned;
  `ZONE_STATE` syncs the outcome.
- **The flash dedupe is per zone id, 10 s.** Losing a legitimate second jump from the same mine inside
  10 s is not worth keeping.
- **The flash jump is its own use-intent verb.** It predates the general `ArmTimeForward` /
  `TIME_ADVANCE_REQUEST` path, so one concept has two mechanisms; the flash path also needs the
  per-zone dedupe the general path lacks. Listed as a code issue.
- **Orphans after a peer's solo continue are accepted.** Zones a peer's save carries are unknown to
  its DAO tables, so its cleanup never removes them. A peer save is not a supported load.
- **NPC-parented releases from a peer are refused.** A companion-inventory mod acting from the peer
  silently does nothing.

## Known gaps

- **Artefact movement drifts.** The host kicks off-path artefacts by script (`move_artefact`:
  `apply_force` + `set_const_force`); nothing drives the peer's body, and `ARTIFACT_POS` only corrects
  errors above 10 cm, by a push or, above 50 cm, a teleport. Cosmetic. Design:
  [xrr_host_driven_motion.md](../../designs/world/xrr_host_driven_motion.md).
- **Rare peer-only anomaly visuals** with players co-located: seen once, not separable from the logs.
- **Flash vs a monster with the peer adjacent:** whether the peer ever runs DAO's monster hit for a
  mirror has been seen host-side only; the `[srm]` refusal holds either way. †
- **A forced DAO clean on the peer** (level re-entry with a populated `updated_anomaly_levels`): no
  zone should disappear peer-side; not run. †
- **An emission artefact refresh after a peer pickup** keeps the item in the peer's inventory: not
  run. †
