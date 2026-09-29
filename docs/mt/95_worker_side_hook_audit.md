# Worker-side xrRazom hook audit (MT defaults ON)

Date: 2026-07-05. Deep dive for doc 94 §A2 + §A3, per the §A1 decision (co-op
runs the MT defaults). Question answered here: **which xrRazom code executes
off the main thread under the MT frame model, what shared state does it touch,
and where are the real races?** All statements verified against the merged
tree on `develop-gamma`.

## 0. The thread contexts that exist per frame

| context | when | xrRazom code that runs there |
|---|---|---|
| **main / FrameMove** | before workers are forked | `XrrNetManager::update` (from `CActor::UpdateCL`): RPC dispatch → Lua, mirror/proxy apply, `on_host_tick` broadcast, crow-set + peer-view rebuild; `ClientReceive` → `net_Spawn`/`net_Destroy` hooks; game-event hit processing |
| **main / render** | seqRender | `xrr_render_nameplates`, `xrr_render_net_health` (CLevel::OnRender) |
| **main / next-frame top** | seqParallelBeforRender | deferred `ProcessDestroyQueue` → client `net_Destroy` hooks (§3) |
| **GameThread worker** | render window | ALL deferred `shedule_Update` ticks (NPCs, mirrors, `CProxyStalker`, `CALifeUpdateManager`) → every xrr gate/send inside them; seqParallel consumers (mtALife ALife tick, mtMap, weapon sounds); seqFrameMT |
| **other workers** | render window | CalculateBonesThread, per-NPC `feel_vision_update` tasks, LuaGC task, PreRender particles |

The load-bearing fact: **main-thread xrRazom work is confined to FrameMove
(plus render-side drawing), workers run only during the render window, and
`secondary_tasks.wait()` joins everything before the next FrameMove.** Every
"safe" verdict below rests on this *temporal separation invariant* — none of
these structures has a lock.

## 1. Client lifecycle hooks — MAIN, verified

The scare from 94 §A2 ("net_Spawn hooks fire on the worker") is **false** for
the client side, and the audit trail matters:

`switch_online` (worker under mtALife) → `server().Process_spawn` →
`SendTo/SendBroadcast` → local loopback `IPureClient::OnMessage`
(`NET_Client.cpp:966`) → **`net_Queue.Create()` — queued**, drained by
`CLevel::ClientReceive()` on main (`Level_network.cpp:57/375`). So
`cl_Process_Spawn` → `CGameObject::net_Spawn` → `xrr_on_object_net_spawn`
(with its `rpc_alife_entity_online` sends, `xrr_destroyed_prune`,
`xrr_mark_box_pending_loot`, world-item/object online registration) all run
**on main**, one queue-drain after the server-side switch. Same for M_EVENT
destroys → `net_Destroy` hooks (artifact/heli/missile). ✅ No action.

What DOES run on the worker during the ALife tick is the **server-side edge**
(§2) and `PerformIDgen` (§3).

## 2. Hooks that execute on the GameThread worker — the audit table

| hook | worker call site | shared state touched | verdict |
|---|---|---|---|
| `xrr_on_world_item_offline`, `xrr_on_alife_npc_offline` | `CALifeSwitchManager::remove_online` (mtALife tick) | `ai_broadcast()` tracking (`prune_entity`) and `phys_broadcast()` maps — the same maps `on_host_tick` iterates on main; sends `rpc_entity_offline` | ⚠ **temporal-only.** Worker (render window) vs main (FrameMove) never overlap today. No lock. Highest-value place for a debug thread/phase assertion. |
| `xrr_on_npc_sound_play` | `CSoundPlayer::play` inside NPC ticks (`sound_player.cpp:249`) | none — send-only (`rpc_custom_sound`) | ✅ transport-safe (§4) |
| `xrr_on_npc_prop_attach`, script-anim sends | stalker animation directives inside stalker ticks | **mints `s_host_to_uid`/`s_uid_to_host`** (see below); `Level().Objects.net_Find` (read); sends | ⚠ uid-map mint — the one hard finding (§5) |
| `xrr_send_peer_npc_hit` (peer-side mirror/corpse hit relay) | main via game-event hits, **but worker** when a scheduled zone/explosive tick applies a direct `Hit()` to a mirror (`base_monster.cpp:480`, `ai_stalker_fire.cpp:284`) | send-only | ✅ transport-safe; note the dual-context nature |
| `xrr_is_mirror_npc` / `xrr_is_player_dummy` / mirror-suppression gates | every mirror/proxy `shedule_Update`, `UpdateCL` engine gate | mirror registry / dummy maps — **read** on worker; **mutated** on main (RPC spawn/release in FrameMove) | ⚠ temporal-only, same invariant |
| `xrr_peer_wants_crow_id`, `xrr_nearest_peer_dist_sq` | `AlwaysTheCrow` / `shedule_Scale` inside `ProcessStep` (worker) | crow set + peer views — rebuilt on main (`XrrNetManager::update` → `xrr_crow_set_rebuild`), read on worker | ⚠ temporal-only (94 §A5 already flags it) |
| `xrr_stat_sched_bubble_hit`, RPC out-stats (`s_rpc_out_stats`) | worker ticks / sends | plain counters, no atomics | ✅-ish: worst case is a lost increment in perf stats. Accept. |
| `CProxyStalker::shedule_Update` | worker (normal-queue scheduled) | reads peer state written by main RPC apply (FrameMove) | ⚠ temporal-only |
| `xrr_probe_frame` / perf zones | main only (single call site) | — | ✅ |

Not reachable off-main (verified): `xrr_on_alife_save`/`xrr_on_alife_load`
(save/load, main), `xrr_intercept_level_change` (`change_level` runs off the
server-event path in FrameMove, not the scheduled ALife tick — doc 96),
`dispatch_pending`/all inbound RPC → Lua (single call site in
`XrrNetManager::update`, main).

## 3. The destroy-deferral / ID-reuse window (94 §A3, resolved to specifics)

Sequence under MT defaults when ALife switches an object offline:

1. *Worker, frame N (render window):* `remove_online` → xrr offline hooks fire
   (peers told to drop the mirror) → `server().Perform_destroy` (M_EVENT
   queued to local client) → **`PerformIDgen` immediately recycles the CSE
   id** on the server side.
2. *Main, frame N+1 (queue drain):* client receives the destroy event →
   pushed to `destroy_queue`.
3. *Main, frame N+2 (top of frame):* deferred `ProcessDestroyQueue` →
   `net_Destroy` + `net_Relcase` + xrr client-side hooks.

So between (1) and (3) the host has a **recycled server id while the old
client object is still alive**, and peers already processed the offline RPC.
Concrete exposures, checked:

- A new spawn minting the recycled id reaches peers via
  `xrr_on_object_net_spawn` — which **already prunes the destroyed-objects set
  on id reuse** (`xrr_destroyed_prune`, comment block written for exactly this
  class of recycling). ✅ covered for the JOIN_DESTROYED_OBJECTS replay.
- `xrr_mirror_map` / broadcast keyed by host id: the offline RPC (frame N)
  precedes any possible re-mint spawn RPC (client spawn also queues → main,
  ≥ frame N+1), and RPCs are reliable-ordered per connection → peers process
  offline-before-online. ✅ ordering holds through the GNS channel.
- **Residual risk:** any xrRazom code that resolves `Level().Objects.net_Find(id)`
  on main between frames N and N+2 and assumes the found object matches the
  CSE with that id — it may get the *dying* object for a *recycled* id. Audit
  hits: `xrr_on_npc_prop_attach` (benign — stalker-type check), container /
  trade / world-object RPC handlers (they resolve via CSE first — benign).
  Nothing broken found; rule to keep: **when handling an id from the wire,
  resolve CSE and client object independently and tolerate mismatch.**

The **never-recycled uid map** (`xrr_uid_for_host_id`) exists precisely to
decouple wire identity from engine id recycling — which makes its thread
safety (§5) more important, not less.

## 4. The outbound send path — verified transport-safe

`XrrRpcDispatcher::send_reliable/unreliable/broadcast_*` are stateless wrappers:
build local packet → `SteamNetworkingSockets()->SendMessageToConnection()`.
GNS documents its API as thread-safe; no xrRazom mutable state sits in the
path except the stats counters (§2, accepted). The inbound queue
(`m_queue`/`m_deferred`) is `std::mutex`-guarded — already correct for the GNS
poll thread. ✅ Sends may legally originate from worker-context hooks; keep
send wrappers stateless (rule for future RPCs: no lazy map minting inside
`XrrNetManager::send_*` — see §5 for the one existing violation).

## 5. Hard finding: the uid maps are lazily minted with no lock

`xrr_mirror_registry.cpp:26` — `s_host_to_uid` / `s_uid_to_host` are plain
`std::unordered_map`, minted **lazily on first lookup** by
`xrr_uid_for_host_id`, whose callers span both contexts:

- main: `xrr_ai_broadcast.cpp` (broadcast payloads), mirror registry/apply,
  corpse sync, online bulk, RPC handlers;
- **worker:** `xrr_net_manager_send.cpp:134` (NPC_HIT_PEER attacker uid — hit
  relays can fire from zone ticks), prop-attach/script-anim sends from stalker
  ticks, `xrr_grenade_send` (missile events inside scheduled ticks).

A rehash triggered by a worker-side mint while main iterates (or vice versa)
is heap corruption. Today the temporal invariant prevents overlap; this is
still the single most fragile structure found, because *lazy mint on read*
means even innocent-looking read paths are writers.

**Recommendation (small, do soon):** an `xrSRWLock` around the two maps
(uncontended in practice — cost is negligible), or pre-mint uids on the main
thread at entity-online time so worker paths become pure reads. Either closes
the only non-temporal gap this audit found.

## 6. Particle lifetime audit (doc 94 §B1 — resolved: real bug found)

Audited 2026-07-05. The mechanics under the new model:
`Particles::Details::Destroy(p)` = `p->PSI_destroy()` → sets
`m_NeedDestroy` → `IGame_Persistent::UpdateParticles` erases the
`intrusive_ptr` from `ps_active` → last ref drops → object deleted. Our raw
pointers (`s_timed_particles` in `xrr_rpc_monster_ability.cpp`, entries live
a few seconds) hold **no reference**.

Findings:

1. **`xrr_cleanup_monster_ability_effects()` is dead code — zero callers**
   (grepped whole tree; only the definition and the header declaration
   exist). The function that was supposed to clear `s_timed_particles` /
   waves / vampire state on teardown is never wired in.
2. **Use-after-free window on level unload / game load.** The timed fire
   particles are created with `Create(fire_particle, FALSE)` → autoremove
   off, but `remove_on_game_load` defaults **true**. `CLevel::remove_objects`
   (`Level_network.cpp:109`, fires on disconnect / save load / level change)
   calls `destroy_particles(false)` → drops the `ps_active` refs → objects
   deleted — while `s_timed_particles` still holds raw pointers.
   `xrr_tick_gravi_waves()` keeps ticking from `XrrNetManager::update` if the
   session survives the transition, and calls `PSI_destroy()` on freed memory
   for any entry whose `destroy_time` hadn't passed. Trigger: a burer/gravi/
   poltergeist ability effect fires within ~5 s of a host save-load or level
   change. Small window, real UAF; the hazard class predates the merge (the
   old model also deleted on `destroy_particles`), but the merge's
   refcount-on-erase makes deletion deterministic.
3. The `TRUE`-autoremove creations (prep/death/wave particles) are
   fire-and-forget — never stored — ✅ fine. Vampire/telekinesis peer
   effects have their own cleanup paths that DO run (`ME_VAMPIRE_END`,
   `xrr_tele_cleanup_peer_effects` from telekinesis sync) — ✅ fine.

**Fix (both parts small):** (a) store `intrusive_ptr<CParticlesObject>` in
`TimedParticle` instead of the raw pointer — closes the UAF structurally
(a flagged-but-referenced particle is safe to double-`PSI_destroy`); (b) wire
`xrr_cleanup_monster_ability_effects()` into session teardown / LOAD_LEVEL
(`reset_level_state` is the natural host, matching where mirror state drops).

## 7. Guards to make the invariant checkable (from doc 80 §4, now concrete)

1. Debug owner-thread assertion in `XrrRpcDispatcher::dispatch_pending` /
   `dispatch_one` and at `CScriptEngine::lua()` entry — inbound RPC → Lua must
   never leave main.
2. Debug phase assertion in `ai_broadcast().prune_entity` + `on_host_tick`
   and mirror-registry mutation entry points: record `Device.dwFrame` +
   thread id, assert mutation and iteration never share thread-and-phase.
3. The §5 uid-map fix.
4. The §6 particle-lifetime fix (intrusive_ptr in `TimedParticle` + wire the
   dead cleanup function).

With those three in place, every ⚠ row in §2 degrades from "correct by frame
choreography" to "checked at runtime in debug builds" — which is the posture
A1 requires if we're shipping against MT defaults.
