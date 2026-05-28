#pragma once
#include <mutex>
#include <queue>
#include <vector>
// xrr_transport.h pulls in steam_api_common.h + isteamnetworkingsockets.h and
// provides our runtime-dispatching SteamNetworkingSockets() forwarder (the plain
// name is unclaimed by Valve's headers when both STEAMAPI and STANDALONELIB
// macros are defined, which is the xrRazom build mode).
#include "xrr_transport.h"

struct lua_State;

enum class XrrMsgType : u8
{
    // --- session ---
    HELLO              = 0x00,
    LOAD_LEVEL         = 0x13,  // level transition (no UI): reconnect or in-game zone change
    CLIENT_READY       = 0x14,
    SHOW_START         = 0x15,  // initial join only: set target level + show faction UI

    // --- world events ---
    INTERACT           = 0x01,
    SOUND              = 0x04,
    PEER_ANIM          = 0x05,
    EMISSION           = 0x06,
    DESPAWN_REQUEST    = 0x0A,
    TIME_SYNC          = 0x0B,
    WEATHER_SYNC       = 0x0C,

    // --- tasks ---
    TASK_UPDATE        = 0x03,
    TASK_SYNC_WITH     = 0x0D,
    EMISSION_SYNC_WITH = 0x0E,
    FORCED_TASK        = 0x0F,

    // --- join-time bulk ---
    JOIN_TASK_BULK     = 0x10,
    JOIN_MAP_SPOTS     = 0x11,
    JOIN_DIFFICULTY     = 0x12,
    JOIN_ENTITIES_BULK = 0x16,  // inv boxes / corpses the host already looted
    JOIN_ACTOR_PSTOR   = 0x17,  // actor pstor sync (full, strip list applied)
    JOIN_INFO_PORTIONS = 0x18,  // bulk at join + give delta (any↔any) info portion
    ALIFE_ONLINE_BULK  = 0x19,  // snapshot of online stalkers/monsters on host level

    // --- NPC sync ---
    ALIFE_ENTITY_ONLINE     = 0x1A,  // entity went online on host level → create mirror on client
    ENTITY_RELEASED         = 0x1B,  // entity died/released on host → release mirror on client
    PEER_NPC_KILLED         = 0x1C,  // peer → host: peer killed an NPC (host_id), host triggers death
    ALIFE_NPC_STATE_BULK    = 0x1D,  // per-tick delta state for online stalkers/monsters
    ALIFE_NPC_SCRIPT_ANIM   = 0x1E,  // NPC play_cycle / add_animation event
    ALIFE_NPC_WEAPON_CHANGE = 0x1F,  // NPC active weapon section changed
    ALIFE_NPC_INVENTORY     = 0x20,  // full inventory sync for a mirrored NPC
    GRENADE_THROW           = 0x21,  // NPC grenade throw event
    NPC_DIED                = 0x25,  // NPC died — peer ragdolls mirror via Die()
    PEER_NPC_HIT            = 0x26,  // peer → host: peer's actor hit a mirrored NPC
    NPC_HIT_PEER            = 0x27,  // host → peer: mirrored NPC hit the peer's player proxy

    // --- player sync ---
    PLAYER_STATE          = 0x22,  // player position/state delta stream
    PLAYER_EQUIPPED       = 0x23,  // player armor/weapon change event
    PLAYER_GRENADE_THROW  = 0x24,  // player grenade throw event
    PLAYER_DIED           = 0x28,  // local actor died — call Die() on proxy
    PEER_ACTOR_HIT        = 0x29,  // peer → host: peer hit host's player-dummy (PvP/FF)
    PLAYER_ITEM_DROP      = 0x2A,  // player dropped an item on the ground
    PLAYER_ITEM_PICKUP    = 0x2B,  // player picked up an item

    // --- map / PDA spots ---
    MAP_SPOT_DELTA        = 0x2C,  // host → peers: real-time role/faction spot add/remove
    JOIN_FACTION_SPOTS    = 0x2D,  // host → joining peer: bulk friendly-squad faction-spot list

    // --- join-time gate sentinel ---
    JOIN_PRE_COMPLETE     = 0x2E,  // empty: end of Phase A bulk; opens peer's first-update gate

    // --- stash / treasure spots (full mirror→direct→shadow chain) ---
    JOIN_STASH_SPOTS      = 0x2F,  // host → joining peer: bulk treasure spots with shadow meta
    PEER_STASH_DEPLOY     = 0x30,  // peer → host: forward deploy request (backpack, tent, sleepbag); host creates alife item + places spot, host wrapper broadcasts STASH_ADD

    // --- notifications ---
    GAME_NEWS             = 0x31,  // host → peers: PDA notification (caption, text, texture, delay, showtime, type)

    // --- monster ability effects ---
    MONSTER_ABILITY_EFFECT = 0x32, // host → peer: monster special attack effect on peer's actor

    // --- world state join sync ---
    JOIN_INTERACTABLES    = 0x33, // host → joining peer: bulk campfire/door state
    ANOMALY_ZONES_SYNC    = 0x34, // host → peer(s): anomaly zone layers + dynamic anomaly states

    // --- container sync ---
    CONTAINER_REQUEST     = 0x35, // peer → host: request full box contents on open
    CONTAINER_CONTENTS    = 0x36, // host → peer: full inventory box item list
    CONTAINER_DELTA       = 0x37, // any → host → all: item taken/put from box or corpse

    // --- world item sync ---
    WORLD_ITEM_SPAWN      = 0x38, // host → peers: ground item appeared (drop, spawn, online)
    WORLD_ITEM_REMOVE     = 0x39, // host → peers: ground item disappeared (pickup, destroy, offline)
    JOIN_WORLD_ITEMS      = 0x3A, // host → joining peer: bulk of all online ground items

    // --- NPC interaction lock ---
    NPC_LOCK              = 0x3B, // peer → host: request exclusive dialog with NPC
    NPC_LOCK_RESULT       = 0x3C, // host → peer: grant/deny
    NPC_UNLOCK            = 0x3D, // peer → host → all: release NPC dialog lock

    // --- trader sync ---
    TRADER_STOCK          = 0x3E, // peer → host: request trader inventory
    TRADER_STOCK_RESP     = 0x3F, // host → peer: full NPC inventory snapshot
    TRADER_BUY            = 0x40, // peer → host: peer bought item from NPC
    TRADER_SELL           = 0x41, // peer → host: peer sold item to NPC
    TRADER_DELTA          = 0x42, // host → all: item added/removed from trader

    // --- destroyable / explosive object sync ---
    PEER_DESTROYABLE_HIT  = 0x43, // peer → host: peer hit a destroyable/explosive/breakable object
    DESTROYABLE_DESTROY   = 0x44, // host → all: CDestroyablePhysicsObject or CBreakableObject destroyed
    EXPLOSIVE_EXPLODE     = 0x45, // host → all: CExplosiveItem exploded
    JOIN_DESTROYED_OBJECTS = 0x46, // host → joining peer: bulk of already-destroyed object IDs

    // --- physics object sync ---
    PHYS_STATE_BULK       = 0x47, // host → peer: batched physics correction (unreliable, 10 Hz)
    PHYS_IMPULSE          = 0x48, // bidirectional: physics impulse event (reliable)
    JOIN_PHYS_OBJECTS     = 0x49, // host → joining peer: displaced physics objects bulk (reliable)

    // --- artifact sync ---
    JOIN_ARTIFACT_PATHS   = 0x4A, // host → joining peer: bulk path/force data for wild artifacts
    ARTIFACT_POS          = 0x4B, // host → peer: periodic wild artifact position correction (unreliable, 5 Hz)
    ARTIFACT_REVEAL       = 0x4C, // bidirectional: detector revealed an artifact
    DETECTOR_BEEP         = 0x4D, // bidirectional: detector beeped (unreliable)

    // --- session lifecycle ---
    SESSION_RESET         = 0x4E, // host → peers: session ending, clean up and disconnect

    // --- peer inventory persistence ---
    PLAYER_INVENTORY      = 0x4F, // peer → host: full inventory snapshot (periodic + on-demand)
    REQUEST_INVENTORY     = 0x50, // host → peers: request immediate PLAYER_INVENTORY
    // 0x51 removed (was INVENTORY_RESTORE)
    PLAYER_QUICKSLOTS     = 0x52, // peer → host: consumable quickslot assignments (on change)

    // --- peer-initiated level transition ---
    PEER_LEVEL_REQUEST    = 0x53, // peer → host: peer entered a level changer, request group transition

    // --- peer-delegated save/load ---
    PEER_QUICKSAVE_REQUEST       = 0x54, // peer → host: request quicksave
    PEER_LOAD_LAST_SAVE_REQUEST  = 0x55, // peer → host: request load of most recent save
    HOST_GAME_SAVED              = 0x56, // host → all peers: game saved notification (string name)

    // --- telekinesis sync ---
    TELE_GRAB                    = 0x57, // host → all: physics object grabbed by telekinesis (reliable)
    TELE_RELEASE                 = 0x58, // host → all: object released or fired (reliable)

    // --- torrid zone (walking anomaly) sync ---
    JOIN_TORRID_ZONES            = 0x59, // host → joining peer: torrid zone animator time sync

    // --- quest sync ---
    QUEST_LIST_REQUEST   = 0x5A, // peer → host: request available tasks for locked NPC
    QUEST_LIST_RESPONSE  = 0x5B, // host → peer: available + ongoing task IDs + pstor blob
    QUEST_ACCEPT         = 0x5C, // peer → host: accept a task by ID
    QUEST_SKIP           = 0x5D, // peer → host: decline current task offer
    QUEST_REWARD         = 0x5E, // host → all peers: reward distribution on completion
    QUEST_FETCH_UPDATE   = 0x5F, // peer → host: fetch-item count changed for a quest

    // --- PDA statistics / rankings / NPC messages ---
    STAT_INCREMENT       = 0x60, // host → peer(s): increment a game_statistics counter
    RANKING_REQUEST      = 0x61, // peer → host: request ranking list (carries actor rank)
    RANKING_RESPONSE     = 0x62, // host → peer: top-N ranking entries (opaque Lua blob)
    PDA_INFO             = 0x63, // host → all: NPC PDA generated info blob
    PDA_ACTION           = 0x64, // peer → host: stash/route/rf reveal request

    // --- Relation sync ---
    RELATION_SYNC        = 0x65, // host → peer: community goodwill + rep/rank after cascade

    // --- Mines sync (planted explosives: mine_new / ied_new / ied_rpg_new) ---
    PEER_MINE_PLANT      = 0x66, // peer → host: forward txr_mines.plant_bomb action
    MINE_SYNC            = 0x67, // host → peer(s): register planted mine in _mines table

    // --- Info-portion disable delta (paired with JOIN_INFO_PORTIONS = 0x18 give path) ---
    INFO_PORTION_DISABLE = 0x68, // any↔any: actor disabled an info portion; re-broadcast to others

    // --- Delta inventory (peer → host: per-item ADD/REMOVE/MUTATE) ---
    // Replaces the PLAYER_INVENTORY snapshot heartbeat for PeerDb upkeep (heartbeat
    // demotes to recovery-only).  Runs alongside PLAYER_ITEM_DROP/PICKUP, which remain
    // the world-item channel (host materializes/destroys the ground item) — this is the
    // separate PeerDb-state channel for the same drop/pickup events.
    // Payload: u8 op (0=ADD, 1=REMOVE, 2=MUTATE), u32 peer_item_id, then op-specific body.
    INV_ITEM_OP          = 0x69, // peer → host: inventory delta keyed by peer_item_id

    // --- Sleep coordination (5m proximity gate + host-authoritative time skip) ---
    SLEEP_REQUEST        = 0x6A, // peer → host: request a sleep (u8 hours)
    SLEEP_BEGIN          = 0x6B, // host → peer(s): begin fade-out FX (u8 hours, informational)

    // --- Explosive props (S_EXPLO / CSE_ALifeItemExplosive) authoritative set ---
    // Snapshot of every explosive barrel / fuelcan / gas balloon ID the host
    // currently has in its alife (online + offline, ID_Parent == 0xffff).
    // Peer scans its own alife and releases any explosive not in this set so
    // host-destroyed and host-removed props don't re-online as phantoms from
    // peer's own all.spawn.  Built fresh at every join / level transition, so
    // it survives save/load on either side.
    JOIN_EXPLOSIVES_AUTH = 0x6C,

    // --- Peer-drop ID handshake ---
    // Host echoes back the host-assigned alife ID for an item the dropper just
    // sent via PLAYER_ITEM_DROP, so the dropper can record host_id ↔ peer_local_id
    // in its world-items tracking maps.  Without this, host-side WORLD_ITEM_REMOVE
    // for the dropper's item can't resolve to the dropper's local entity.
    // Payload: u32 host_id, u32 peer_local_id.
    WORLD_ITEM_LINK_LOCAL = 0x6D,

    // --- Peer-to-peer item gift (RMB "Send To" submenu) ---
    // Source side destroys the item locally then sends this message.  Host
    // either consumes locally (target == 0 || target == own snetid) or
    // forwards unchanged to the target peer's connection.  If the target
    // peer disconnected mid-flight the send_rpc_to call no-ops and the item
    // is lost (matches drop-to-world semantics).
    // Payload: u64 sender_netid (0 = host), u64 target_netid, XrrItemSnapshot.
    PEER_GIVE_ITEM       = 0x6E,

    // --- Achievement sync (host-authoritative mirror of game_statistics.actor_achievements) ---
    // Pair mirrors JOIN_INFO_PORTIONS (0x18) / INFO_PORTION_DISABLE (0x68):
    // JOIN_ACHIEVEMENTS is the bulk-at-join host→peer snapshot (silent apply,
    // bit-flip only, no news/rank/rewards).  ACHIEVEMENT_EARNED is the mid-game
    // delta — peer-originator sends to host, host applies full reward path
    // (incl. host-only Bucket 3 stash spawn for "tourist") and re-broadcasts
    // to all peers except originator.  Each peer's apply runs the full per-actor
    // reward path (news + rank/rep + Bucket 2 cash / faction unlocks).
    // Payload (both): u16 count + count × sz-prefixed string.
    JOIN_ACHIEVEMENTS    = 0x6F, // host → joining peer: bulk unlock list
    ACHIEVEMENT_EARNED   = 0x70, // any↔any: mid-game single unlock delta (count=1)

    // --- AFK push (peer→peer via host relay) ---
    // Pusher detects sustained contact with an AFK proxy and sends a horizontal
    // push vector to the target.  Target accepts only if it has been AFK for
    // AFK_THRESHOLD_MS (no movement input + stationary).  Apply path is
    // AddControlVel on the target's actor capsule so walls still block —
    // displacement reaches everyone via the target's next PLAYER_STATE.
    // Routing: peer → host → peer (host consumes if target == my snetid,
    // otherwise relays to target's connection — same pattern as PEER_GIVE_ITEM).
    // Payload: u64 target_netid, f32 dx, f32 dz (unit horizontal vector).
    PEER_PUSH            = 0x71,

    // --- World-object sync (non-item dynamic visuals: debris, lamps, generic
    // physic props, vehicles — anything CSE_PHSkeleton-derived that isn't a
    // CSE_ALifeItem or CSE_ALifeCreatureAbstract).  Parallel to the WORLD_ITEM
    // channel; shares the host_id ↔ peer_local_id translation map in
    // xrr_mirror_map.{h,cpp} so physics sync / telekinesis / artifact sync
    // all resolve non-item mirrors transparently. ---
    //
    // Payload (SPAWN): u32 host_id, str section, str visual,
    //                  f32 px, f32 py, f32 pz, f32 qx, f32 qy, f32 qz, f32 qw,
    //                  u32 lvid, u16 gvid.
    // Payload (REMOVE): u32 host_id.
    WORLD_OBJECT_SPAWN   = 0x72, // host → peers: non-item dynamic visual came online
    WORLD_OBJECT_REMOVE  = 0x73, // host → peers: non-item dynamic visual destroyed/offline

    // --- Authoritative reconciliation for non-item world objects ---
    // Chunked: each packet carries (u16 count, count × {u16 id, str section}).
    // count == 0 is the terminator chunk; on receipt peer runs reconciliation:
    //   • peer-local id NOT in host set    → release (covers host-removed all.spawn)
    //   • section mismatch                  → release; mirror with fresh local id
    //   • peer-local id in host set         → record identity link N → N
    //   • host id absent from peer's alife  → spawn mirror, record host_id → local_id
    // Chunking pattern mirrors JOIN_PHYS_OBJECTS.
    JOIN_OBJECTS_AUTH    = 0x74, // host → joining peer: full non-item world-object set

    // --- Grenade-throw ID link (paired with PLAYER_GRENADE_THROW = 0x24) ---
    // After the host spawns its own grenade in response to a peer-thrown
    // PLAYER_GRENADE_THROW, the host echoes the host-assigned alife ID back
    // to the originating peer so it can record host_id ↔ peer_local_id in
    // xrr_mirror_map. Without this, host-authoritative messages about the
    // grenade (PHYS_STATE_BULK, TELE_GRAB, ...) carry the host's id and fail
    // to resolve on the originator. Other peers learn the host id from the
    // relayed PLAYER_GRENADE_THROW directly (no LINK needed).
    // Payload: u32 host_grenade_id, u32 peer_local_grenade_id.
    PLAYER_GRENADE_LINK  = 0x75,

    // --- Mutant jump activation (host → all) ---
    // Reliable rising-edge signal for FLAG_MONSTER_JUMP: peer calls
    // CControlManagerCustom::mirror_jump so vanilla CControlJump runs on the
    // mirror with the host's resolved entry state.  Engine then drives the
    // prepare→glide→ground sequence via its own eventAnimationEnd plumbing.
    // Payload: u16 host_id, u8 entry_state = (cur << 4) | prev (EStateAnimJump).
    // Miss = mirror plays no jump animation that round (acceptable).
    MONSTER_JUMP_BEGIN   = 0x76,

    // --- Mutant jump grounding (host → all) ---
    // Reliable signal sent from host's CControlJump::grounding() — the exact
    // moment vanilla decides the jump has hit the ground (via update_frame's
    // is_on_the_ground() ray pick or velocity-bounce event).  Peer calls
    // jc->grounding() to bridge glide→ground.  Replaces ALIFE_NPC_STATE_BULK's
    // FLAG_MONSTER_JUMP_GROUND bit which was unreliable and could be skipped
    // by distance-band throttling (jump phases are sub-second; the unreliable
    // bulk tick frequently missed the rising edge entirely).
    // Payload: u16 host_id.
    MONSTER_JUMP_GROUND  = 0x77,

    // --- Mutant jump termination (host → all) ---
    // Reliable signal sent from host's CControlJump::stop() — fires for every
    // jump termination path, including the ones that bypass grounding()
    // (velocity bounce while airborne, mid-air velocity_bounced + path_end in
    // update_frame, ground motion invalid).  Peer calls jc->stop() so the
    // mirror exits glide cleanly via eventJumpEnd → on_release → eControlAnim
    // capture returns to CControlAnimationBase.  Without this the mirror
    // stays parked in the glide loop until the next activation.
    // Payload: u16 host_id.
    MONSTER_JUMP_END     = 0x78,

    // --- Mutant rotation-jump activation (host → all) ---
    // Reliable rising-edge signal for xrr_action == eControlRotationJump:
    // peer calls CControlManagerCustom::mirror_rotation_jump so vanilla
    // CControlRotationJump runs on the mirror with the correct side + once
    // flags.  Engine drives eStop→eRun stage transition via eventAnimationEnd.
    // Payload: u16 host_id, u8 flags:
    //   bit 0: right_side (1=right, 0=left)
    //   bit 1: eStopAtOnce (single-stage direct stop)
    //   bit 2: eRotateOnce (terminate after eStop, no eRun stage)
    //   bits 3-7: reserved
    MONSTER_ROTATION_JUMP_BEGIN = 0x79,

    // --- Mutant rotation-jump termination (host → all) ---
    // Reliable signal sent from host's CControlRotationJump::notify_end() —
    // single chokepoint replacing the 4 inline eventRotationJumpEnd notifies.
    // Peer calls jc_rot->notify_end() so the mirror exits the rotation cycle
    // cleanly via eventRotationJumpEnd → CControlManagerCustom releases
    // eControlRotationJump → on_release frees capture chain.
    // Payload: u16 host_id.
    MONSTER_ROTATION_JUMP_END = 0x7A,

    // --- Controller psy-hit activation (host → all) ---
    // Reliable rising-edge signal for xrr_action == eComCustom1 (the slot
    // controller's m_psy_hit is registered at): peer calls
    // CControllerPsyHit::mirror_activate so vanilla psy-hit runs on the mirror.
    // Engine drives the 4-stage anim sequence (psy_attack_0..3) internally via
    // eventAnimationEnd; mirror short-circuits skip death_glide_*/hit (those
    // touch Actor()/camera/weapon-block/damage — handled separately by
    // MONSTER_ABILITY_EFFECT 0x32 on the targeted-peer side).
    // Replaces the old MA_CONTROLLER_PSY_0..3 PlayCycle path that got clobbered
    // by next-frame SelectAnimation within ~1 frame because raw PlayCycle
    // didn't update CControlAnimationBase's cur_anim_info state.
    // Payload: u16 host_id.
    MONSTER_PSY_HIT_BEGIN = 0x7B,

    // --- Controller psy-hit termination (host → all) ---
    // Reliable signal sent from host's CControllerPsyHit::deactivate() — the
    // single chokepoint for natural 4-stage completion AND every early-exit
    // path (on_event-overflow, on_death, on_target_relcase,
    // check_conditions_final).  Peer triggers its mirror's deactivate
    // (bm->control().deactivate(eComCustom1)) so the same vanilla cleanup runs
    // and eControlAnimation returns to CControlAnimationBase.
    // Payload: u16 host_id.
    MONSTER_PSY_HIT_END = 0x7C,

    // --- Mutant threaten activation (host → all) ---
    // Reliable rising-edge signal for xrr_action == eControlThreaten:
    // peer calls CControlManagerCustom::mirror_threaten so vanilla
    // CControlThreaten runs on the mirror with the per-monster
    // m_threaten_anim/m_threaten_time (snork: stand_threaten_0,
    // pseudogigant: stand_kick_0).  Engine drives termination via
    // eventAnimationEnd → notify_end().
    // Replaces the old MA_GIGANT_STOMP PlayCycle path which hardcoded
    // "stand_kick_0" for every monster (silently broken for snork).
    // Payload: u16 host_id.
    MONSTER_THREATEN_BEGIN = 0x7D,

    // --- Mutant threaten termination (host → all) ---
    // Reliable signal sent from host's CControlThreaten::notify_end() —
    // single chokepoint replacing the inline eventThreatenEnd notify at
    // the eventAnimationEnd branch.  Peer calls notify_end() on its
    // mirror so the threaten cycle exits via eventThreatenEnd →
    // CControlManagerCustom releases eControlThreaten → on_release frees
    // capture chain.
    // Payload: u16 host_id.
    MONSTER_THREATEN_END = 0x7E,

    // --- Stalker planner-state transition (host → all) ---
    // Reliable rising-edge signal: stalker's ObjectHandler planner action
    // state_id changed.  Drives the mirror's Layer 2 torso animation override
    // (CStalkerAnimationManager::set_mirror_planner_state) within one RTT of
    // the host transition, instead of within one bulk-broadcast tick (~50–100ms
    // lag).  Supersedes the polled AI_PLANNER_STATE bit on ALIFE_NPC_STATE_BULK
    // (kept reserved for mid-version peers).
    // Payload: u16 host_id, u8 planner_state.
    STALKER_PLANNER_EDGE = 0x7F,

    // --- Intra-level quest/dialog actor teleport (radius-gated party follow) ---
    // Patched xr_effects.teleport_actor resolves its destination from the patrol
    // path (deterministic on every client) but does NOT move the local actor;
    // instead it routes the move through the host so nearby teammates follow.
    //   PEER_TELEPORT_REQUEST (peer → host): peer reached a teleport effect.
    //     Host applies to itself if in range, then re-broadcasts TELEPORT_ALL to
    //     all peers (incl. originator) verbatim.
    //   TELEPORT_ALL (host → peers): authoritative move.  Each recipient applies
    //     iff dest level == current level AND dist(actor, origin) <= radius AND
    //     not within the dedup cooldown of the same dest (absorbs info-portion-
    //     driven re-fires).  Apply path fires Lua OnTeleportApply.
    // Identical payload for both: f32 dest_x,y,z, f32 heading, u8 has_dir,
    //                            f32 orig_x,y,z, u16 gvid, f32 radius.
    PEER_TELEPORT_REQUEST = 0x80, // peer → host: reached a teleport effect
    TELEPORT_ALL          = 0x81, // host → peers: authoritative radius-gated move

    // --- Join-bulk completion sentinel (host → peer, reliable, empty) ───────────
    // Sent after the full join bulk has been queued to a peer — i.e. after Phase B
    // (sync_join_all) AND the mirror-spawn snapshot (EmitJoinSyncTo in OnClientReady).
    // Companion to JOIN_PRE_COMPLETE (0x2E), which only ends Phase A.  The peer uses
    // this (plus a drained mirror-spawn queue) as its "world ready" signal to release
    // the level-transition load-screen hold — see XrrNetManager::world_sync_ready /
    // xrr_should_hold_load.  Budget-exempt like the other join sentinels.
    JOIN_BULK_COMPLETE    = 0x82, // host → peer: full join bulk delivered

    // --- AI helicopter sync (host-authoritative kinematic mirror) ──────────────
    // A helicopter is a CEntity (not a creature, not a physics prop) that moves
    // kinematically while alive (shell Disable()d, MoveStep writes XFORM directly)
    // and becomes a ragdoll on death.  It's a static all.spawn object, so its
    // alife id is identical on host and peer — these messages key on that shared
    // id directly (no mirror-map translation).  The peer suppresses its local
    // ph_heli brain + integrator and renders a streamed transform; it forwards
    // its own hits to the host and replays host-authoritative death/explosion.
    //
    // HELI_STATE (unreliable, host→peers, ~17-20 Hz): per-tick kinematic pose +
    //   combat state.  Payload: u16 count, then per heli
    //     { u16 id, f32 px,py,pz, f32 qx,qy,qz,qw, u8 flags,
    //       [if flags&0x2: f32  enemy_x, enemy_y, enemy_z] }
    //   flags: bit0 = dead, bit1 = has_enemy.  Peer interpolates pose at now-100ms
    //   (snapshot lerp/slerp) and, when has_enemy, feeds enemy_pos into the mirror's
    //   m_enemy + runs UpdateWeapons so MGun fire-trail / tracers + rockets are
    //   produced by the heli's own code (local FX + local damage to the peer).
    HELI_STATE            = 0x83,

    // HELI_LIFECYCLE (reliable, host→peers): authoritative state edge.
    //   Payload: u16 id, u8 event (1=DEATH, 2=EXPLODE).  DEATH also carries
    //   f32 lin_vel{3} + f32 ang_vel{3} (ragdoll seed — informational; peer keeps
    //   using the streamed transform, seed reserved for a future local-physics
    //   death option).  Peer replays the visual death/explosion and suppresses
    //   its own local Die/Explode triggers.
    HELI_LIFECYCLE        = 0x84,

    // PEER_HELI_HIT (reliable, peer→host): peer's actor damaged the helicopter.
    //   Mirrors PEER_DESTROYABLE_HIT.  Host applies Hit to its authoritative heli
    //   (damages it + fires eHelicopterOnHit so its ph_heli brain aggros the
    //   peer's proxy).  Payload: u64 sender_netid, u16 id, f32 power,
    //   f32 dir{3}, u16 bone, u8 hit_type, f32 impulse.
    PEER_HELI_HIT         = 0x85,

    // HELI_SPAWN (reliable, host→peer + join-bulk): mint a mirror helicopter for a
    //   host-only (runtime / warfare-simulation) heli that isn't in the peer's
    //   all.spawn.  Carries the SE fields a bare alife->spawn_item won't set
    //   (startup_animation / engine_sound) so net_Spawn doesn't hit PlayCycle("").
    //   Peer mints via spawn_item, records host_id → peer_local_id in xrr_mirror_map
    //   (the peer's local id differs from the host id), and onlines it.  If the
    //   peer already has the heli (static all.spawn, identity id) it's a no-op.
    //   Payload: u16 host_id, str section, str visual, str startup_animation,
    //            str engine_sound, f32 px,py,pz, f32 qx,qy,qz,qw, u32 lvid, u16 gvid.
    HELI_SPAWN            = 0x86,

    // HELI_REMOVE (reliable, host→peer): release the mirror helicopter.  Sent when
    //   the host's heli net_Destroys (warfare despawn).  Peer resolves host_id via
    //   the mirror map and releases the local mirror.  Payload: u16 host_id.
    HELI_REMOVE           = 0x87,

    // --- Route discovery sync (level-transition accessibility) ─────────────────
    // Pair mirrors JOIN_ACHIEVEMENTS (0x6F) / ACHIEVEMENT_EARNED (0x70).  The
    // vanilla ui_sr_teleport gate allows a transition only if the global
    // "Accessible zone" flag (alife_storage_manager.get_state().opened_routes) is
    // set OR the specific route has been discovered (mlr pstor "routes_<name>").
    // Neither is synced natively, so a peer hits "Unknown path".
    // JOIN_ROUTES is the bulk-at-join host→peer snapshot: the opened_routes flag
    // plus every currently-discovered route pair (silent apply).  ROUTE_OPENED is
    // the any↔any mid-game delta — opener sends, host re-broadcasts to all peers
    // except sender; recipients apply via vanilla txr_routes.open_route (shows the
    // "New path discovered" notification + sound).
    // JOIN_ROUTES payload : u8 opened + u16 count + count × (sz map1, sz map2).
    // ROUTE_OPENED payload: u16 count + count × (sz map1, sz map2).
    JOIN_ROUTES          = 0x88, // host → joining peer: opened_routes flag + discovered pairs
    ROUTE_OPENED         = 0x89, // any↔any: mid-game route-open delta (count=1)
};

// Field-mask bits for INV_ITEM_OP MUTATE payload.
// Only fields whose bit is set are present in the wire after (op, peer_item_id, mask).
// Mirrored verbatim in XrrPeerDb::on_item_mutate so the bit values are the wire.
enum InvFieldMask : u16
{
    INV_F_CONDITION      = 0x0001,  // f32 — peer-side current condition
    INV_F_COUNT          = 0x0002,  // u16 — CWeaponAmmo box stack
    INV_F_AMMO_ELAPSED   = 0x0004,  // u16 — CWeaponMagazined loaded magazine
    INV_F_ADDON_STATE    = 0x0008,  // u8  — scope/silencer/GL bitfield
    INV_F_SLOT           = 0x0010,  // u8  — inventory slot (0xFF unslotted)
    INV_F_PLACE          = 0x0020,  // u8  — eItemPlace
    INV_F_REMAINING_USES = 0x0040,  // u8  — CEatableItem uses
    INV_F_UPGRADES       = 0x0080,  // u8 cnt + sz-prefixed string[] — full list resend
};

// Delta-mask bits for ALIFE_NPC_STATE_BULK entries.
// Only fields whose bit is set are present in the wire payload after (host_id, mask).
enum AiStateMask : u16
{
    AI_POS          = 0x0001,  // position changed > threshold
    AI_YAW          = 0x0002,  // body (model) yaw changed
    AI_AIM          = 0x0004,  // torso yaw or pitch changed
    AI_HEALTH       = 0x0008,  // health changed
    AI_FLAGS        = 0x0010,  // body_state_flags / active_slot / velocity_tier changed
    // AI_DEAD = 0x0020 — REMOVED: was a "alive→dead transition" hint, but the receiver
    //                    never read it (death is handled via ENTITY_RELEASED / NPC_DIED).
    // AI_ANIM = 0x0040 — REMOVED: MotionID is engine-instance-local, not portable to peer.
    //                    Crashes with _Xrange when played on separately-loaded skeleton.
    //                    Semantic-key approach used instead (AI_PLANNER_STATE).
    AI_PLANNER_STATE = 0x0080, // DEPRECATED — superseded by reliable STALKER_PLANNER_EDGE.
                               // Bit kept reserved so mid-version peers' bulk payloads
                               // decode cleanly.
    AI_WEAPON_STATE  = 0x0100, // weapon state machine (eReload, eFire, etc.) + reload substate
    PLAYER_RADIATION = 0x0200, // player-specific: radiation level (f32)
    PLAYER_LEAN      = 0x0400, // player-specific: torso roll (Q/E peek lean) — f32 radians
    AI_INVULN        = 0x0800, // NPC invulnerability flag (u8 0/1) — mirrors engine invulnerable()
    PLAYER_SHOTS     = 0x1000, // u8 shots-fired delta (ammo-elapsed decrement) — player proxy
                               // (PLAYER_STATE) and NPC mirror bulk (ALIFE_NPC_STATE_BULK) both use it
    PLAYER_VEL       = 0x2000, // player-specific: peer's commanded acceleration (NET_SavedAccel,
                               // Fvector f32×3 — wire field name kept for legacy; semantic is accel)
    PLAYER_PHYS      = 0x4000, // player-specific: full SPHNetState slice for the predicted-state
                               // pipeline — previous_position (f32×3) + linear_vel (f32×3) +
                               // quaternion (f32×4).  Consumed by CRemotePhysSync.
    AI_AIM_TARGET    = 0x8000, // stalker-only: u16 host_id of CSightAction target object
                               // (sentinel 0xFFFF = clear).  Sent on edge only (target
                               // changed or cleared).  Peer overrides head yaw/pitch
                               // per frame via sight().SetPointLookAngles against the
                               // target's live position.  Body yaw stays under wire-angle
                               // control; only head/aim is overridden.
};

struct XrrRawMessage
{
    HSteamNetConnection     sender;
    xr_vector<u8>           data;
};

// Thread-safe inbound message queue.
// enqueue() is called from the GNS poll thread.
// dispatch_pending() is called from the main game tick — dispatches to Lua callbacks.
class XrrRpcDispatcher
{
public:
    void enqueue(HSteamNetConnection sender, const void* data, u32 size);
    void dispatch_pending(lua_State* L);
    // Drain only join-flow messages (SHOW_START, LOAD_LEVEL, SESSION_RESET)
    // from the queue, re-queuing everything else.  Called before the
    // game-loaded gate so the peer can join from the main menu.
    void dispatch_pending_join(lua_State* L);
    void flush();
    u32  queue_size() const { std::lock_guard<std::mutex> lk(m_mutex); return (u32)m_queue.size() + (u32)m_deferred.size(); }

    // Called from dispatch_pending — exposed for XrrNetManager to call directly for HELLO
    void dispatch_one(lua_State* L, HSteamNetConnection sender, const xr_vector<u8>& raw);

    // Outbound helpers — called from XrrNetManager RPC methods
    static void send_reliable(HSteamNetConnection conn, XrrMsgType type,
                              const xr_vector<u8>& payload);
    static void broadcast_reliable(const xr_vector<HSteamNetConnection>& peers,
                                   XrrMsgType type, const xr_vector<u8>& payload);
    static void broadcast_unreliable(const xr_vector<HSteamNetConnection>& peers,
                                     XrrMsgType type, const xr_vector<u8>& payload);

private:
    mutable std::mutex          m_mutex;
    std::queue<XrrRawMessage>   m_queue;

    // Messages deferred from previous frame's budget-limited dispatch.
    xr_vector<XrrRawMessage>    m_deferred;
};
