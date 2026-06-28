#pragma once

// Thin bridge between vanilla engine code and xrRazom networking.
// Engine files include only this header — they see no xrRazom internals.

// Called from CInventoryOwner::OnReceiveInfo when the actor acquires a new
// info portion (via dialog, task completion, or direct Lua give_info_portion).
// No-op when no active session. Originator-skip semantics: peer→host→other peers.
void xrr_on_actor_info_portion(const char* info_id);

// Called from CInventoryOwner::OnDisableInfo when the actor loses an info
// portion (via dialog <disable_info>, condlist effect, or Lua disable_info_portion).
// Symmetric to xrr_on_actor_info_portion. No-op when no active session.
void xrr_on_actor_info_portion_disabled(const char* info_id);

// Returns true when the given entity id is a peer-mirror NPC spawned by xrRazom.
// Use this instead of Local()/Remote() flags — those gate dormant vanilla MP paths
// and must not be repurposed for xrRazom mirror detection.
bool xrr_is_mirror_npc(u16 id);

// Returns true when the given local entity id is a player-dummy proxy (the
// remote player's avatar). Subset of xrr_is_mirror_npc — use this when behavior
// must apply only to remote-player avatars, not generic NPC mirrors.
bool xrr_is_player_dummy(u16 id);

// True on the host while a Bar-arena monster fight is in its walk-in phase
// (the local actor has bar_arena_spawn_monstr but not yet bar_arena_monstr_ready).
// The arena monster is community-hostile to ALL players (the trace showed
// relActor=1); vanilla relies on the player being unreachable behind the closed
// arena door during walk-in, but the mobile peer proxy gets perceived and chased
// out of the pit, so the monster never reaches its waypoint and the fight never
// starts. The monster enemy gates use this to suppress proxy acquisition for that
// window only; once the fight begins the proxy is a normal enemy again, so both
// players are engaged. False off-host / solo / outside the window. Cheap (<=2
// actor info-portion lookups, only ever reached for a player-dummy target).
bool xrr_arena_walkin_active();

class CAI_Stalker;

// Called from CStalkerAnimationManager::update_impl, between the PEER_ANIM
// (play_script) layer and the stalker global/split body path. For a player-proxy
// (CProxyStalker) it drives the body with the ported CActor::g_SetAnimation
// (legs/torso/head from the synced mstate) and returns true so the stalker body
// selection is skipped. Returns false for every other stalker (NPC mirrors and
// host-owned NPCs keep their normal path unchanged).
bool xrr_proxy_drive_body_anim(CAI_Stalker* stalker);

// Returns true when the friendly-fire / PvP MCM toggle is on. When true, player
// dummies are NOT marked invulnerable to peer-local damage — peer's bullets and
// other local hit sources land on the proxy normally. Real damage propagation
// to the remote actor is TBD.
bool xrr_friendly_fire();

// Returns true when the given entity id is a CTorch we spawned on a player
// proxy via MirrorRegistry::ensure_torch. Used by Lua-binding guards
// (alife release / enable_attachable_item) to protect network-owned torches
// from sr_light's per-tick strip routine.
bool xrr_is_mirror_torch_item(u16 id);


// Called from CMissile::Throw when an NPC's stalker throws a grenade.
// thrower_id is the host stalker's id; grenade_id is the host's m_fake_missile
// id (i.e. the actual flying CGrenade entity). Peers record host_grenade_id ↔
// peer_local_grenade_id in xrr_mirror_map so host-authoritative messages about
// the grenade (PHYS_STATE_BULK, TELE_GRAB) resolve correctly on peer.
// No-op when there are no peers or when the thrower is a mirror NPC.
void xrr_send_grenade_throw(u32 thrower_id, u32 grenade_id, pcstr section);

struct SHit;
// Called from CEntityAlive::Hit when the local actor damages a mirrored NPC on peer side.
// Sends PEER_NPC_HIT (reliable, peer→host) so the host can apply the damage to the
// authoritative NPC and trigger faction goodwill cascade with the peer's proxy as attacker.
// No-op on host, outside an active session, for player-dummy targets, or non-actor attackers.
void xrr_send_peer_npc_hit(u16 target_client_id, const SHit& hit);

// Called from CCustomMonster::Hit before the invulnerability gate when an NPC hits a
// player-dummy proxy on the host. Sends NPC_HIT_PEER (reliable, host→peer) so the peer
// applies the damage to their local actor even though the proxy itself is immune.
// No-op on peer, outside an active session, or when target is not a player dummy.
void xrr_relay_npc_hit_to_peer(u16 target_local_id, const SHit& hit);

// PvP companion to xrr_send_peer_npc_hit: when the local (peer-side) actor lands a
// hit on a player-dummy (host as seen from peer), relays PEER_ACTOR_HIT to the host
// so it applies authoritative damage to its own actor. No-op on host, outside an
// active session, when target is not a player dummy, when attacker is not the local
// actor, or when xrr_friendly_fire() is off. No goodwill cascade — PvP doesn't
// touch faction relations.
void xrr_send_peer_actor_hit(u16 target_client_id, const SHit& hit);

// Called from CMissile::Throw when the local actor (player) throws a grenade.
// grenade_id is the local m_fake_missile id — peer→host uses peer-local id,
// host→other-peers uses host's id (host rewrites the field before relay).
// Receiver spawns a mirror grenade attached to the sender's player dummy.
// No-op when no host session is active.
void xrr_send_player_grenade_throw(pcstr section, u32 grenade_id,
                                   float ox, float oy, float oz,
                                   float vx, float vy, float vz);

// Called from CMissile::net_Destroy when a flying missile (grenade) is
// destroyed. Erases the host_id ↔ peer_local_id mapping so a future grenade
// that happens to inherit the same local id isn't misrouted by a stale entry.
// No-op outside an active session.
void xrr_on_missile_destroy(u16 local_id);

// Called from bloodsucker vampire execute when targeting a peer proxy.
// Sends MONSTER_ABILITY_EFFECT ME_VAMPIRE_START/END to the peer.
void xrr_on_vampire_start(u16 target_id, u16 source_id);
void xrr_on_vampire_end(u16 target_id, u16 source_id);

// Host → specific peer: send a poltergeist's per-peer detection factor (0..1) so the
// peer drives its OWN screen tint / radar visibility from its OWN proximity, computed
// authoritatively on the host. source_host_id = the poltergeist; proxy_host_id = the
// peer's avatar proxy. No-op outside an active session / if proxy isn't a player dummy.
void xrr_send_polter_detection(u16 source_host_id, u16 proxy_host_id, float factor);

class CEntityAlive;
// Find the nearest alive player-dummy proxy within max_dist of the given position.
// Returns nullptr if no session or no proxy in range. Used by monster AI to
// redirect ability targeting from Actor to the proxy that's actually nearby.
CEntityAlive* xrr_find_nearest_proxy(const Fvector& pos, float max_dist);

// Returns the squared distance from `pos` to the nearest connected peer's avatar
// (CProxyStalker), or -1.f when there is nothing to add — i.e. on a peer process,
// in single-player, or on a host with no peers. Reads a per-frame cache refreshed
// in XrrNetManager::update (no net_Find / no Lua), so it's cheap to call once per
// scheduled NPC. Used by CCustomMonster::shedule_Scale to extend the engine's
// distance-based AI-think throttle "bubble" around every peer, not just the host
// camera — so NPCs near a remote peer are fully simulated instead of decaying to
// the ~1 Hz far-schedule the broadcast then tries (and fails) to stream smoothly.
float xrr_nearest_peer_dist_sq(const Fvector& pos);

// Per-player a-life online bubble. Given an object's a-life position and the
// distance already computed to the host actor, returns the SMALLER of that and
// the nearest live peer-proxy distance — so the engine's online/offline switch
// keeps an object online when it's near ANY player, not just the host actor.
// Returns host_actor_dist unchanged on a peer / single-player / peerless host,
// so the vanilla switch comparison is byte-for-byte identical when no session is
// active. Thin wrapper over xrr_nearest_peer_dist_sq (per-frame cache; no
// net_Find / no Lua), so it's cheap to call from the scheduled switch check.
float xrr_nearest_actor_distance(const Fvector& obj_pos, float host_actor_dist);

// True when `pos` is inside the per-peer "always-update" crow radius (host-side
// only). An NPC satisfying this is forced to stay an engine "crow" so its
// per-frame UpdateCL — the actual locomotion / animation root-motion integration
// — runs every frame regardless of the host camera frustum. Vanilla only keeps an
// object a full-framerate crow while it's rendered (in the host's view cone) or
// within CROW_RADIUS of the host camera; otherwise UpdateCL drops to the
// distance-scaled schedule rate. That strands a swarm near a remote peer but
// outside the host's view cone at a few Hz of locomotion, so it visibly stutters
// until the host happens to look toward it. This mirrors the CROW_RADIUS proximity
// rule, measured from peers instead of the host camera. False on peer /
// single-player / peerless host (vanilla behaviour preserved).
bool xrr_peer_wants_crow(const Fvector& pos);

// Called from CDestroyablePhysicsObject::Hit / CExplosiveItem::Hit /
// CBreakableObject::Hit when a peer's actor damages a destroyable world object.
// Sends PEER_DESTROYABLE_HIT to host. No-op on host or outside a session.
void xrr_send_peer_destroyable_hit(u16 target_id, const SHit& hit);

// Called from CDestroyablePhysicsObject::Destroy / CBreakableObject::Break /
// CHangingLamp::Hit (on the fatal alive→dead transition) on the host.
// Broadcasts DESTROYABLE_DESTROY to all peers and tracks the destroyed ID.
// No-op on peer or outside a session.
void xrr_on_destroyable_destroyed(u16 object_id, const Fvector& hit_dir);

// Called from CExplosive::OnEvent (GE_GRENADE_EXPLODE) on the host for CExplosiveItem.
// Broadcasts EXPLOSIVE_EXPLODE to all peers and tracks the destroyed ID.
// No-op on peer, outside a session, or for non-CExplosiveItem objects (grenades).
void xrr_on_explosive_exploded(u16 object_id, u16 initiator_id,
                               const Fvector& pos, const Fvector& normal);

// Peer-side bridge: force-destroy/break/explode a world object given its CObject*.
// Implemented in the engine-side .cpp files that have full type definitions.
// Returns true if the object was of the expected type and the action was taken.
class CObject;
bool xrr_is_explosive_item(CObject* obj);
bool xrr_force_destroy_object(CObject* obj, const Fvector& hit_dir);
bool xrr_force_break_object(CObject* obj);
bool xrr_force_explode_object(CObject* obj, u16 initiator_id,
                              const Fvector& pos, const Fvector& normal);
bool xrr_hide_explosive_object(CObject* obj);
bool xrr_force_kill_lamp(CObject* obj);   // CHangingLamp → fHealth=0 + TurnOff

class CInventoryItem;

// Called from CActor::OnItemTake when the player picks up any item.
// Sends PLAYER_ITEM_PICKUP to peers so they can release the matching ground object.
// No-op when there are no active peers.
void xrr_on_actor_item_take(CInventoryItem* item);

// Called from CActor::OnItemDrop when the player physically drops an item.
// Not called for pre-destroy removals (consumed items, quest removals).
// Sends PLAYER_ITEM_DROP to peers so they can spawn the item on their ground.
// No-op when there are no active peers.
void xrr_on_actor_item_drop(CInventoryItem* item);

// Called from CWeapon::OnEvent(GE_ADDON_CHANGE) after the weapon's
// m_flagsAddOnState bitfield (scope/silencer/GL) is updated. Safety net
// for hypothetical MP / network-driven addon changes — Anomaly never
// fires GE_ADDON_CHANGE locally in SP, so this is a no-op in practice.
// The actual addon-attach path (CWeaponMagazined::Attach) uses
// xrr_on_weapon_addon_attached below.
void xrr_on_weapon_addon_change(u16 weapon_id, u8 new_state);

// Called from CWeaponMagazined::Attach (and CWeaponMagazinedWGrenade::Attach)
// after a successful addon installation. The engine bitfield (scope/silencer/
// GL) has been set and the consumed addon item has been DestroyObject'd
// from the actor's inventory. Emits two INV_ITEM_OP deltas in one call:
//   - MUTATE(ADDON_STATE) on the weapon → host knows the bit flipped
//   - REMOVE on the consumed item → host drops the now-absorbed addon
// Without this, host's PeerDb keeps the addon as a separate item AND
// the weapon's addon_state stays stale, so post-rejoin restore spawns a
// duplicate weapon + free addon on top of the engine-save state.
// No-op on host or outside an active session.
void xrr_on_weapon_addon_attached(u16 weapon_id, u8 new_addon_state,
                                   u16 consumed_item_id);

// Called from inventory::upgrade::Manager::upgrade_install after a
// successful add_upgrade — but only for fresh installs (loading == false).
// Save loads + XrrItemSnapshot::apply_to call upgrade_install with
// loading == true and must not echo back to host.
// Bridge reads the item's current upgrade list and sends INV_ITEM_OP MUTATE
// with the full vector (idempotent diff applied host-side).
void xrr_on_item_upgrade_installed(u16 item_id);

// Called after CEatableItem::m_iRemainingUses changes — both the engine
// path (CEatableItem::UseBy: player ate / drank / used a medkit) and the
// Lua path (CScriptGameObject::SetRemainingUses: toolkit discharge,
// workshop ingredient consumption). Sends INV_ITEM_OP MUTATE(REMAINING_USES)
// so host's PeerDb tracks consumption immediately instead of waiting on
// the snapshot heartbeat (which masked workshop ghost-toolkit bugs).
// No-op on host or outside an active session.
void xrr_on_remaining_uses_changed(u16 item_id, u8 new_uses);

// Called whenever an actor-owned item's condition changes. Two callers:
//   • CScriptGameObject::SetCondition (Lua) — workshop / field repair jumps,
//     utils_item.degrade, any obj:set_condition(v): discrete = true.
//   • CInventoryItem::ChangeCondition — per-shot / per-hit wear: discrete = false.
// Both feed the same per-item 1%-rate-capped condition MUTATE. Only discrete
// writes additionally schedule a deferred se_object (parts) resync to PeerDb —
// item_parts.set_parts_con runs on the same frame as repair's set_condition, so
// the resync is captured one tick later, after the parts table settles. Bridge
// filters to actor-owned items.
void xrr_on_item_condition_set(u16 item_id, float new_condition, bool discrete);

// Called from CALifeSimulatorBase::release for every alife object about
// to be destroyed. Filters to items in the actor's inventory (walking
// the alife parent chain so attached scopes etc. still resolve to the
// actor through their weapon). Sends INV_ITEM_OP REMOVE so host's
// PeerDb drops the item immediately — alife_release bypasses
// CActor::OnItemDrop, so without this workshop ingredient consumption,
// depleted toolkits, degrade-to-zero, and attached scopes leave ghost
// entries until the snapshot heartbeat catches up. Gates Commit 6
// (workshop hack removal).
// No-op on host, outside an active session, or for non-actor items.
void xrr_on_alife_actor_item_release(u16 item_id, u16 parent_id);

// Called from CALifeSimulatorBase::release for every alife object about to be
// destroyed — the TRUE teardown seam (corpse cleanup, scripted despawn /
// release_object, squad-member removal, GE_DESTROY processing), distinct from the
// a-life OFFLINE switch (xrr_on_alife_npc_offline), which keeps the entity. On the
// host this broadcasts ENTITY_RELEASED for CREATURES (stalkers / monsters / crows
// — filtered via se->cast_creature_abstract(), so items / physics / world objects
// are untouched) so each peer GE_DESTROYs the mirror and drops its record, then
// releases the host_id↔uid pair. Takes the CSE_Abstract (not just the id) so the
// creature test works even when the entity is offline (no live CObject to find).
// No-op on peer / outside an active session / for player dummies.
class CSE_Abstract;
void xrr_on_alife_entity_release(CSE_Abstract* se);

// Called from CWeaponMagazined::ReloadMagazine after the magazine fill
// loop + empty-husk check. Emits two INV_ITEM_OP deltas:
//   - MUTATE(AMMO_ELAPSED|AMMO_TYPE) on the weapon — magazine count + loaded
//     ammo type after reload (a reload can switch the type)
//   - MUTATE(COUNT)        on the ammo box — surviving count, if any
// Empty-box drop is handled by the Commit 4 OnItemDrop bridge.
// box_id == 0 means no ammo box was consumed (unlimited / no reload).
void xrr_on_weapon_reload(u16 weapon_id, u16 new_ammo_elapsed, u8 ammo_type,
                          u16 box_id, u16 box_count);

// Called from CWeaponMagazinedWGrenade::LaunchGrenade after the underbarrel round
// is consumed (m_magazine.pop_back + --iAmmoElapsed). The GL fire path bypasses
// CWeaponMagazined::ReloadMagazine, so without this the host's PeerDb keeps the
// stale loaded count and a spent GL "reloads" itself on rejoin. Peer→host only;
// reads the live weapon's canonical GL and emits INV_ITEM_OP MUTATE(GL_GRENADES).
void xrr_on_gl_grenade_change(u16 weapon_id);

// Called from the bottom of CInventory::Slot, CInventory::Belt, and
// CInventory::Ruck after pIItem->m_ItemCurrPlace has been updated.
// Sends INV_ITEM_OP MUTATE(SLOT | PLACE) so host's PeerDb tracks
// equipment moves immediately — PDA into PDA slot, weapon swap between
// slots 1 and 2, artifact onto belt, etc. Without this the post-restore
// equipment layout falls back to wherever items happened to be at the
// last snapshot, which (since the snapshot heartbeat was demoted to
// recovery-only) is the initial join state.
// Bridge filters to actor-owned items via xrr_actor_owned_item.
void xrr_on_actor_item_place_changed(CInventoryItem* item);

class CInventoryOwner;

// Called from CInventoryOwner::OnItemDrop on every inventory detach. On host,
// when a dead stalker's pending-death-drop entry matches the owner, fires the
// corpse-finalize pipeline (create_release_item + actor_on_loot_money +
// xrr_schedule_corpse_broadcast). This replaces the eager-on-eDeath loot
// generation that previously broadcast the corpse snapshot before the active
// weapon had physically left the NPC — the snapshot mismatch was driving the
// peer-side reconcile race that crashed in physics_game.cpp:192.
// Filters: host-only, !just_before_destroy, owner is a non-mirror dead NPC
// already marked pending. No-op otherwise.
void xrr_on_inventory_owner_item_drop(CInventoryOwner* owner,
                                      CInventoryItem* item,
                                      bool just_before_destroy);

class CGameObject;

// Called from CWeaponMagazined::OnShot for every shell a magazined weapon emits
// (the per-shell chokepoint, hit once per ++m_iShotNum in state_Fire). Two paths,
// one source of truth for "a shell was fired":
//   • Local actor (the player): accumulates one shell for the actor-shot flush
//     (XrrNetManager::flush_actor_shots → reliable ACTOR_SHOTS, peer→host→peers /
//     host→all). Runs on host AND peer (each owns its actor).
//   • Host-owned NPC stalker (not the actor, not a peer-proxy avatar/player dummy,
//     not a mirror): accumulates for XrrAiBroadcast::flush_npc_shots → reliable
//     NPC_SHOTS to all peers. Host-only.
// Receivers replay the exact count via fire_mirror_shells. Replaces the lossy
// shot_delta sampling (ALIFE_NPC_STATE_BULK / PLAYER_STATE PLAYER_SHOTS bit).
// No-op outside a session, or for proxies / mirrors / non-stalker non-actor parents.
void xrr_on_weapon_shot(CGameObject* parent);

// Called from CGameObject::net_Spawn after the engine brings the object online.
// On the host, broadcasts ALIFE_ENTITY_ONLINE for stalkers/monsters so peers can
// mirror them. Filters out the actor, peer-proxy stalkers, and proxies with a
// queued initial weapon (those are handled separately).
// No-op on non-host or outside an active session.
void xrr_on_object_net_spawn(CGameObject* obj);

// Called from CInventoryBox::OnEvent when an item is added to a box
// (GE_OWNERSHIP_TAKE / GE_TRADE_BUY). On the host, marks the box for a debounced
// broadcast of its full contents to peers, so runtime item-into-box spawns
// (quest stashes, scripted drops, baked children attaching on box online) reach
// peers without the peer having to open the box and win a materialization race.
// No-op off-host / outside a session / for items already covered by a tracked
// container move (CONTAINER_DELTA).
void xrr_on_box_item_added(u16 box_id, u16 item_id);

// Called from CInventoryBox::OnEvent when an item leaves a box
// (GE_OWNERSHIP_REJECT / GE_TRADE_SELL). On the host, timestamps the box as
// "recently looted" so a pending content-push (xrr_on_box_item_added) defers
// until the box is quiescent — a full-contents broadcast taken mid-take could
// re-spawn an item a peer is in the middle of pulling (CONTAINER_DELTA owns
// takes). No-op off-host / outside a session.
void xrr_on_box_item_removed(u16 box_id);

// Called from CEntityAlive::Die for any dying entity.
// On the host, broadcasts NPC_DIED so peers play death animation + ragdoll
// on the mirror via CEntityAlive::Die. Filters out the actor (handled by its
// own flow). No-op on non-host or outside an active session.
void xrr_on_entity_die(CGameObject* victim);

// Called from CAI_Crow::Die for dying crows (CEntity, not CEntityAlive).
// On host: broadcasts NPC_DIED so peers ragdoll the mirror crow.
// On peer: sends PEER_NPC_KILLED to host if this is a mirror crow.
void xrr_on_crow_die(CGameObject* crow);

// Called from CSoundPlayer::play() after the sound name is resolved and the
// 3D bone position is computed. Broadcasts the NPC sound to all peers so
// mirror entities produce audible voice lines and monster sounds.
// No-op on peer, outside an active session, or when there are no peers.
void xrr_on_npc_sound_play(pcstr sound_name, float x, float y, float z, u16 object_id);

// World item sync hooks — called from server event processing to detect ground
// item state changes. Each hook is a no-op on peer or outside an active session.
void xrr_on_world_item_reject (u16 item_id, u16 parent_id);
void xrr_on_world_item_taken  (u16 item_id);
void xrr_on_world_item_offline(u16 item_id);
void xrr_on_world_item_destroy(u16 item_id);

// Symmetric counterpart to xrr_on_object_net_spawn's online broadcast: the host's
// a-life just switched an NPC / monster / crow OFFLINE (it left every player's
// bubble — see xrr_nearest_actor_distance). Broadcasts ENTITY_RELEASED so each
// peer despawns the mirror instead of leaving it frozen with its state stream
// cut. Player dummies are excluded (proxy teardown owns their lifecycle); items
// go through xrr_on_world_item_offline. No-op on peer / outside an active session.
void xrr_on_alife_npc_offline(u16 id);

// ── AI helicopter sync ──────────────────────────────────────────────────────
// A helicopter (CHelicopter, CEntity) is host-authoritative.  It's a static
// all.spawn object so its alife id is identical on host and peer.  On a peer the
// local helicopter becomes a dumb visual mirror: its transform is streamed from
// the host, its hits are forwarded to the host, and its death/explosion are
// replayed from host-authoritative events.  All hooks are no-ops outside an
// active session.
class CHelicopter;
struct SHit;

// Called at the end of CHelicopter::net_Spawn.  Registers the heli so the host
// broadcaster can find it; on a peer session marks it as a mirror (suppresses
// local sim).  On a peer mirror, also turns the engine sound on (the suppressed
// ph_heli scheme never calls TurnEngineSound(true)).
void xrr_on_heli_spawn(CHelicopter* heli);

// Called from CHelicopter::net_Destroy.  Unregisters the heli.
void xrr_on_heli_destroy(u16 id);

// Returns true when the given heli id is a peer-side mirror (host-authoritative).
// Engine gates (UpdateCL / shedule_Update / Hit / DieHelicopter / ExplodeHelicopter)
// branch on this.  False on host and outside a peer session.
bool xrr_is_mirror_heli(u16 id);

// Peer mirror UpdateCL: fetch the current interpolated pose + the host's combat
// state (whether it has an attack target and where).  The mirror feeds the target
// into its own m_enemy and runs UpdateWeapons so MGun fire-trail / tracers and
// rockets are produced by the heli's own code (local FX + local damage to the
// peer player — same model as mirror NPCs firing their real weapons).
// Returns false until a snapshot has arrived (caller keeps the last XFORM).
// Fmatrix/Fvector are globally available (xrCore math) wherever this header is
// included — same as the Fvector params above.
bool xrr_heli_get_mirror_state(u16 id, Fmatrix& out_xform,
                               bool& out_has_enemy, Fvector& out_enemy_pos,
                               bool& out_flaming);

// Peer mirror UpdateCL: consume a pending host-authoritative lifecycle event for
// this heli, if any.  Returns 0 = none, 1 = death, 2 = explode.  One-shot (the
// pending intent is cleared on read).  The engine drives the actual death/explode
// from inside CHelicopter (visual death + bypass-guarded ExplodeHelicopter).
u8 xrr_heli_consume_lifecycle(u16 id);

// Peer mirror Hit: forward the hit to the host so it damages the authoritative
// heli.  Self-gates to hits whose attacker is the local actor; other hit sources
// on the mirror are dropped by the caller.  No-op on host / outside a session.
void xrr_send_peer_heli_hit(u16 id, const SHit& hit);

// Host: broadcast HELI_LIFECYCLE death / explode for a heli the host owns.
// No-op on peer or outside a session.
void xrr_on_heli_death(CHelicopter* heli, const Fvector& lin_vel, const Fvector& ang_vel);
void xrr_on_heli_explode(CHelicopter* heli);

// Returns true when this machine is the session host (or no session is active).
// False when this machine is a connected peer.
bool xrr_is_host();

// Shared MONSTER_CONTROL_EDGE sender (host-only).  All mutant control-edge
// broadcasts go through this — the engine-bridge END/GROUND senders below
// delegate to it, and xrr_ai_broadcast.cpp calls it directly for the rising
// edges.  `action` is a MonsterControlEdge code (see xrr_net_rpc.h); `arg`
// carries the jump entry-state / rotation-jump flags and is 0 otherwise.
void xrr_send_monster_control_edge(u16 host_id, u8 action, u8 arg = 0);

// Mutant jump grounding broadcast — host-only.  Called from
// CControlJump::grounding() so peers receive a reliable signal at the exact
// moment vanilla detects ground contact (via ray pick or velocity bounce),
// bypassing ALIFE_NPC_STATE_BULK's distance-throttled unreliable bit which
// frequently misses sub-second ground windows.
void xrr_send_monster_jump_ground(u16 host_id);

// Mutant jump termination broadcast — host-only.  Called from
// CControlJump::stop() so peers can release the mirror's eControlJump capture
// for every termination path (including the ones that bypass grounding —
// velocity bounce while airborne, ground motion invalid, ePrepareSkip with
// no glide).  Without this the mirror parks in the glide loop indefinitely.
void xrr_send_monster_jump_end(u16 host_id);

// Mutant rotation-jump termination broadcast — host-only.  Called from
// CControlRotationJump::notify_end() (single chokepoint replacing the 4
// inline eventRotationJumpEnd notify sites).  Peer calls jc_rot->notify_end()
// so its mirror exits the rotation cycle via the same engine event chain.
void xrr_send_monster_rotation_jump_end(u16 host_id);

// Controller psy-hit termination broadcast — host-only.  Called from
// CControllerPsyHit::deactivate() (single chokepoint for both natural 4-stage
// completion AND every early-exit path: on_event-overflow, on_death,
// on_target_relcase, check_conditions_final).  Peer's END handler triggers
// the mirror's deactivate via the same chain so its 4-stage anim sequence
// exits cleanly and eControlAnimation returns to CControlAnimationBase.
void xrr_send_monster_psy_hit_end(u16 host_id);

// Mutant threaten/stomp termination broadcast — host-only.  Called from
// CControlThreaten::notify_end() (single chokepoint replacing the inline
// eventThreatenEnd notify at the eventAnimationEnd branch).  Peer calls
// notify_end() on its mirror's CControlThreaten so the threaten cycle
// exits via the same engine event chain (eventThreatenEnd → release →
// on_release).
void xrr_send_monster_threaten_end(u16 host_id);

// Physics sync hooks — replicate impulse events bidirectionally and mark
// explosion blast areas for physics tracking. No-op outside an active session.
void xrr_on_phys_impulse(u16 target_id, const Fvector& hit_pos,
                         const Fvector& dir, float impulse, u16 bone_id);
void xrr_mark_phys_explosion(const Fvector& center, float radius);

// Returns true when the given item has been frozen (made immovable) by xrRazom
// physics sync. Frozen items must not receive physics impulses.
bool xrr_is_item_frozen(u16 id);

// Returns true when the given NPC (by local id) is interaction-locked by xrRazom
// (another player is talking/trading with it).
bool xrr_npc_is_busy(u16 local_id);

// ── NPC talk/trade lock bridge ──────────────────────────────────────────────

enum XrrTalkResult { XRR_TALK_PROCEED, XRR_TALK_BLOCKED, XRR_TALK_REQUEST_SENT };

// Peer: request NPC lock from host. Returns XRR_TALK_REQUEST_SENT if a request
// was sent (caller should defer the dialog), XRR_TALK_BLOCKED if already waiting,
// XRR_TALK_PROCEED if not in a peer session.
XrrTalkResult xrr_talk_peer_request(u16 npc_local_id);

// Host: returns true if the NPC is locked by a peer (caller should block dialog).
bool xrr_talk_host_is_locked(u16 npc_local_id);

// Host: lock the NPC for the host actor and broadcast NPC_LOCK to all peers.
void xrr_talk_host_lock(u16 npc_local_id);

// Peer: release the pending NPC lock (e.g. NPC died before dialog opened).
void xrr_talk_release_pending();

// Returns true when this machine is a connected peer (not host, not solo).
bool xrr_is_peer_session();

// True when an xrRazom session is currently active (host or peer).
// Used by engine code to gate xrRazom-specific behavior overrides.
bool xrr_session_active();

// Peer-side a-life invariant: on a connected peer every creature's online/offline
// lifecycle is host-authoritative, so the peer's OWN native creatures (and squad
// groups) must NEVER autonomously switch online — the host streams the mirrors it
// wants visible. Returns true ONLY on a peer, for an id that is neither a known
// host-driven mirror nor a player-dummy proxy; the caller (the alife switch-online
// path) then fails the transition and keeps the entity offline. Returns false on
// host / solo (vanilla path byte-for-byte unchanged), and for mirrors/proxies
// (which are manually onlined + pinned can_switch_online(false), so they never
// reach the autonomous path anyway — this is defence-in-depth). The caller is
// responsible for restricting the check to creature CSEs (cast_creature_abstract)
// and for excluding the local actor; this predicate does not see the CSE type.
bool xrr_peer_blocks_online(u16 id);

// Peer-side level-transition load-screen hold. Returns true while the peer is
// mid host-directed transition and the host's full join bulk (incl. mirror NPC
// spawns) has not yet arrived/applied. Called every frame from
// CGamePersistent::game_loaded(); while true the engine must NOT surface the
// "Press Any Key to Continue" prompt — the load-screen image stays up and the
// world keeps simulating behind it so the bulk applies. Self-disarms (and returns
// false) the moment the bulk is ready. No-op (false) for host / solo / initial
// join. See XrrNetManager::world_sync_ready.
bool xrr_should_hold_load();

// Called from Level_network_messages.cpp before M_LOAD_GAME / M_RELOAD_GAME
// processing begins. Notifies connected peers via LOAD_LEVEL or disconnects
// them via SESSION_RESET if the target save has no data for that peer.
void xrr_on_host_save_load(const char* save_name);

// Broadcast HOST_GAME_SAVED to all peers (called from CCC_ALifeSave after save).
void xrr_broadcast_game_saved(const char* save_name);

// Peer-side: send PEER_LOAD_LAST_SAVE_REQUEST to host (called from CCC_LoadLastSave).
void xrr_send_peer_load_last_save_request();

// Telekinesis sync hooks — called from burer/poltergeist telekinesis code.
// No-op when not hosting or no peers connected.
void xrr_tele_on_activate  (u16 monster_id, u16 object_id, u8 monster_type, float target_height);
void xrr_tele_on_fire_t    (u16 monster_id, u16 object_id,
                             float tx, float ty, float tz, float fire_time);
void xrr_tele_on_deactivate(u16 monster_id);

class CBaseMonster;

// Force-clear m_override_animation on a mirror NPC, bypassing the
// xrr_mirror_anim guard in CControlAnimationBase::clear_override_animation.
// The guard is load-bearing for ability stickiness (Burer shield etc.) so
// we don't relax it globally — this is a focused bypass used by the mirror
// locomotion apply path, which only runs when no ability override is active.
void xrr_force_clear_override_animation(CBaseMonster* bm);

// Called from CScriptGameObject::enable_attachable_item — Lua hits this when
// state_mgr_animation's {a="<section>"} / {d="<section>"} directive fires
// (campfire stalker plays guitar/harmonica, drinks vodka, raises binoculars).
// On host: broadcasts ALIFE_NPC_SCRIPT_ANIM with prop_attach/detach sentinel
// flags so peer's mirror NPC attaches/detaches the same cosmetic visual to its
// hand bone.  Filters: host-only, owner is a stalker NPC (not actor, not
// mirror), valid section.
void xrr_on_npc_prop_attach(u16 owner_id, pcstr section, bool attached);

// Resolve a host_id (peer's authoritative entity id) to the local CObject
// that mirrors / represents it on this machine.  Tries (in order):
//   1. NPC mirror registry (CAI_Stalker / CBaseMonster mirrors)
//   2. Player dummy registry (CProxyStalker — the remote player's avatar)
//   3. Identity fallback (Level().Objects.net_Find(host_id))
// Returns nullptr if none resolves.  Used by the mirror-side per-frame aim
// override (CAI_Stalker::UpdateCL) to convert AI_AIM_TARGET host ids into
// live local objects for SetPointLookAngles tracking.
class CObject;
CObject* xrr_resolve_aim_target(u16 host_id);

// ── Player-proxy nameplate render ───────────────────────────────────────────
//
// Draw nameplates over all live CProxyStalker peers (icon + nickname +
// distance). Called from CLevel::OnRender immediately after Game().OnRender()
// — the slot is post-physics and pre-RT-swap so the head-bone projection
// matches the same Device.mFullTransform the world was drawn with. Moving
// the call site earlier (before inherited::OnRender) would desync the
// projection from the rendered mesh. No-op when no proxies are live or
// the MCM toggle _G.ShowNames is off.
void xrr_render_nameplates();

// Clear the head-bone-id cache. Called from XrrNetManager::end_session so
// the cache doesn't carry stale entries across session boundaries.
void xrr_nameplates_reset();

// Draw the local connection-health warning (top-center text, severity-colored,
// blinking at the top tier). Same CLevel::OnRender slot as the nameplates.
// No-op when the session is healthy or inactive. State is produced at ~1 Hz by
// xrr::nethealth::evaluate (main tick) and read here through atomics.
void xrr_render_net_health();

// Push the MCM toggle into the render-side atomic. Called from Lua (MCM
// script) on module load and on each settings change. NEVER read Lua from
// inside xrr_render_nameplates — OnRender runs concurrently with the alife
// secondary thread, so direct lua_getglobal from the render path is a race
// on the global lua_State that corrupts unrelated Lua callbacks.
void xrr_nameplates_set_show(bool on);

// ── Co-op ping/tag (PLAYER_TAG; xrr_tag_sync.cpp / xrr_tag_render.cpp) ───────
//
// kXRR_TAG bind pressed (CActor::IR_OnKeyboardPress).  Resolves the crosshair
// target, toggles/places the local tag and broadcasts it.  No-op outside an
// active xrRazom session, so the vanilla key path is unchanged (the action is
// unbound by default anyway).
void xrr_tag_keypress();

// Draw all live tags (icon + tagger nick + distance).  Called from
// CHUDManager::RenderUI next to HitMarker.Render() — CUIStaticItem quads need
// the UI render phase (UIRender geometry + ScreenFrustum), unlike the
// font-only nameplates which can queue from CLevel::OnRender.
void xrr_render_tags();

// ── Co-op text chat (PLAYER_CHAT; xrr_chat.cpp / xrr_chat_render.cpp) ────────
//
// Draw the bottom-left chat overlay (sender nick + message; recent lines fade
// when the input box is closed).  Font-only, queued from CHUDManager::RenderUI
// next to xrr_render_tags.  No-op outside an active xrRazom session.
void xrr_render_chat();

// kXRR_CHAT bind pressed (CActor::IR_OnKeyboardPress).  Opens/closes the Lua
// chat input box (the box itself owns Enter/Esc once shown).  No-op outside an
// active session, so the vanilla key path is unchanged (unbound by default).
void xrr_chat_toggle_input();

