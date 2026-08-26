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

// Wire message type (1 byte, prepended by XrrRpcDispatcher::send_*).  Values are
// an internal contract between this build's writers and readers only — never
// persisted, never seen by Lua (dispatch routes to named OnXxx callbacks).  They
// were regrouped + renumbered 2026-05-28; a renumbered build cannot interop with
// an older one, which is fine since both installs are always rebuilt together.
enum class XrrMsgType : u8
{
    // --- Session & lifecycle ---
    HELLO                       = 0x00,
    SHOW_START                  = 0x01,  // initial join only: set target level + show faction UI
    LOAD_LEVEL                  = 0x02,  // level transition (no UI): reconnect or in-game zone change
    CLIENT_READY                = 0x03,
    PEER_LEVEL_REQUEST          = 0x04,  // peer → host: peer entered a level changer, request group transition
    SESSION_RESET               = 0x05,  // host → peers: session ending, clean up and disconnect
    PEER_QUICKSAVE_REQUEST      = 0x06,  // peer → host: request quicksave (u64 snetid of the requester)
    PEER_LOAD_LAST_SAVE_REQUEST = 0x07,  // peer → host: request load of most recent save
    HOST_GAME_SAVED             = 0x08,  // host → all peers: game saved notification (string name)

    // --- Join-time bulk & gates ---
    // Numeric order here is cosmetic; wire/dispatch order is set by the join-sync
    // send sequence, not by these values.
    ALIFE_ONLINE_BULK      = 0x09,  // snapshot of online stalkers/monsters on host level
    XRR_RETIRED_0x0A       = 0x0A,  // was JOIN_ENTITIES_BULK — loot-flag census, never read by the peer
    JOIN_ACTOR_PSTOR       = 0x0B,  // actor pstor sync (host-owned essentials allowlist, xrr_pstor_essentials.h)
    JOIN_TASK_BULK         = 0x0C,
    JOIN_MAP_SPOTS         = 0x0D,
    JOIN_FACTION_SPOTS     = 0x0E,  // host → joining peer: bulk friendly-squad faction-spot list
    JOIN_STASH_SPOTS       = 0x0F,  // host → joining peer: bulk treasure spots with shadow meta.
                                    // Hints ride as xrr_news_i18n parts (peer-locale rebuild, proto 45).
    JOIN_INFO_PORTIONS     = 0x10,  // host → joining peer: bulk give of all set info portions (paired with INFO_PORTION_DISABLE)
    JOIN_INTERACTABLES     = 0x11,  // host → joining peer: bulk campfire/door state
    // JOIN_WORLD_ITEMS — host → joining peer: every online free-standing ground
    // item. The ADDITIVE half of the world channel (wave-6 plan §2.4a): it links
    // or spawns, never releases, so it needs no FINAL flag and no terminator and
    // each chunk applies on its own. Reliable, chunked at XRR_BULK_CHUNK_BYTES.
    // Per chunk: u16 count, then per entry XrrItemSnapshot + f32 x,y,z + u32 lvid
    // + u16 gvid (no parent field — free-standing is the message's whole subject;
    // no id field — the snapshot carries item_id). Same slot, new payload since
    // stage 6 commit 3, which retired this channel's own lossier item encoding
    // (merged ammo u16, no remaining_uses, no gl_grenades).
    JOIN_WORLD_ITEMS       = 0x12,
    XRR_RETIRED_0x13       = 0x13,
    JOIN_DESTROYED_OBJECTS = 0x14,  // host → joining peer: bulk of already-destroyed object IDs
    JOIN_PHYS_OBJECTS      = 0x15,  // host → joining peer: displaced physics objects bulk (reliable)
    JOIN_ARTIFACT_PATHS    = 0x16,  // host → joining peer: bulk path/force data for wild artifacts
    JOIN_TORRID_ZONES      = 0x17,  // host → joining peer: torrid zone animator time sync

    // JOIN_EXPLOSIVES_AUTH — snapshot of every explosive barrel / fuelcan / gas
    // balloon ID the host currently has in its alife (online + offline, ID_Parent
    // == 0xffff).  Peer scans its own alife and releases any explosive not in this
    // set so host-destroyed/removed props don't re-online as phantoms from peer's
    // own all.spawn.  Built fresh at every join / level transition, so it survives
    // save/load on either side.
    JOIN_EXPLOSIVES_AUTH   = 0x18,

    JOIN_ACHIEVEMENTS      = 0x19,  // host → joining peer: bulk achievement unlock list (silent apply; paired with ACHIEVEMENT_EARNED)
    JOIN_ROUTES            = 0x1A,  // host → joining peer: opened_routes flag + discovered route pairs (paired with ROUTE_OPENED)
    JOIN_DIFFICULTY        = 0x1B,
    JOIN_PRE_COMPLETE      = 0x1C,  // empty: end of Phase A bulk; opens peer's first-update gate

    // JOIN_BULK_COMPLETE — sent after the full join bulk has been queued to a peer,
    // i.e. after Phase B (sync_join_all) AND the mirror-spawn snapshot (EmitJoinSyncTo
    // in OnClientReady).  Companion to JOIN_PRE_COMPLETE (which only ends Phase A).
    // The peer uses this (plus a drained mirror-spawn queue) as its "world ready"
    // signal to release the level-transition load-screen hold — see
    // XrrNetManager::world_sync_ready / xrr_should_hold_load.  Budget-exempt like
    // the other join sentinels.
    JOIN_BULK_COMPLETE     = 0x1D,  // host → peer: full join bulk delivered

    // --- World / environment ---
    TIME_SYNC              = 0x1E,
    WEATHER_SYNC           = 0x1F,
    EMISSION               = 0x20,
    EMISSION_SYNC_WITH     = 0x21,
    ANOMALY_ZONES_SYNC     = 0x22,  // host → peer(s): anomaly zone layers (state = ZONE_STATE)

    // --- Tasks & quests ---
    TASK_UPDATE            = 0x23,
    TASK_SYNC_WITH         = 0x24,
    FORCED_TASK            = 0x25,
    QUEST_LIST_REQUEST     = 0x26,  // peer → host: request available tasks for locked NPC
    QUEST_LIST_RESPONSE    = 0x27,  // host → peer: available + ongoing task IDs + pstor blob
    QUEST_ACCEPT           = 0x28,  // peer → host: accept a task by ID (+ chosen fetch sec/count)
    QUEST_SKIP             = 0x29,  // peer → host: decline current task offer
    QUEST_REWARD           = 0x2A,  // host → all peers: reward distribution on completion
    // 0x2B RETIRED — was QUEST_FETCH_UPDATE (peer → host fetch-item histogram).
    // The host now reads party fetch counts directly from peer_db via
    // XrrAlife():PartyItemCount(); slot left reserved so later wire values don't
    // shift. Do not reuse without a protocol bump.

    // --- Player sync ---
    PLAYER_STATE           = 0x2C,  // player position/state delta stream
    PLAYER_EQUIPPED        = 0x2D,  // player armor/weapon change event
    PLAYER_DIED            = 0x2E,  // local actor died — call Die() on proxy
    PEER_ACTOR_HIT         = 0x2F,  // peer → host (→ victim peer): peer hit a player avatar (PvP/FF)
    PLAYER_GRENADE_THROW   = 0x30,  // player missile throw; host mints, relays to ALL peers

    // Retired (was PLAYER_GRENADE_LINK): the host used to echo its own id for a
    // peer-thrown missile back to the thrower, which held a predicted local one
    // at a different id. The thrower no longer mints anything — it adopts the
    // host id off the relayed PLAYER_GRENADE_THROW like every other receiver, so
    // there is nothing left to translate. Slot kept in place; nothing is ever
    // renumbered.
    XRR_RETIRED_0x31       = 0x31,

    // Wave 2 Stage 2: both are possession intents addressed by the SHARED id
    // (§2) — the peer sends its own CGameObject::ID(), which is host-reserved by
    // construction for every id class (§1.1). The host moves ONE entity between
    // the world and the peer's avatar; nothing is minted or destroyed on a
    // possession change any more.
    // DROP   payload: f32 x,y,z, u32 lvid, u16 gvid, u32 shared_id,
    //                 XrrItemSnapshot (the §4.5 refresh applied before the move
    //                 becomes visible; also the spawn payload when the id names a
    //                 leased reservation that has to be promoted first).
    // PICKUP payload: str section, f32 x,y,z, u32 shared_id (0 = the peer knows
    //                 identity is not shared for this item → host destroys its
    //                 copy the pre-Stage-2 way; x,y,z then drive the 4 m search).
    // Retired Wave 6 stage 6 (were PLAYER_ITEM_DROP / PLAYER_ITEM_PICKUP):
    // folded into ITEM_INTENT (0x37) as ops DROP / TAKE_GROUND — same payloads,
    // one envelope. Slots kept in place; nothing is ever renumbered.
    XRR_RETIRED_0x32       = 0x32,
    XRR_RETIRED_0x33       = 0x33,
    PLAYER_INVENTORY       = 0x34,  // peer → host: full inventory snapshot (recovery + on-demand)
    REQUEST_INVENTORY      = 0x35,  // host → peers: request immediate PLAYER_INVENTORY
    PLAYER_QUICKSLOTS      = 0x36,  // peer → host: consumable quickslot assignments (on change)

    // ITEM_INTENT (was INV_ITEM_OP; renamed Wave 6 stage 6, §2.2a) — the single
    // peer → host per-item message. One envelope, two op families:
    //
    //   Reports (0-2): statements about the peer's OWN inventory, which is
    //   peer-authoritative — the PeerDb-state half. ADD/REMOVE own the record,
    //   MUTATE is the InvFieldMask twin of ITEM_STATE (same codec, opposite
    //   direction, minus SLOT/PLACE).
    //   Verbs (3+): "do this for me" — actions whose entity half the HOST
    //   performs (Wave 6 fold of the six former intent slots; each op keeps its
    //   retired slot's payload verbatim after the op byte).
    //
    // Wire: u8 op, then op-specific body:
    //   0 ADD           u32 item_id, XrrItemSnapshot, u8 slot, u8 place
    //   1 REMOVE        u32 item_id, u8 reason (XrrInvRemoveReason)
    //   2 MUTATE        u32 item_id, u16 field_mask + fields in InvFieldMask order
    //   3 TAKE_GROUND   (was PLAYER_ITEM_PICKUP) str section, f32 x,y,z, u32 shared_id
    //                   ROUTED since stage-6 commit 4b: sent from the
    //                   SendPickUpEvent seam BEFORE any local take; the
    //                   dest-self ITEM_MOVE is the picker's take.
    //   4 DROP          (was PLAYER_ITEM_DROP) f32 x,y,z, u32 lvid, u16 gvid,
    //                   u32 shared_id, XrrItemSnapshot
    //   5 TAKE          u8 kind, u32 cont_id, u16 count, count × { u16 item_id,
    //                   str section }. ROUTED + frame-coalesced since stage-6
    //                   commit 4b (§4.3): one batch per container per frame,
    //                   shrunk to the two fields the reader ever used — the
    //                   retired CONTAINER_DELTA-0 full-snapshot form is gone.
    //   6 PUT           (was CONTAINER_DELTA 1) u8 kind, u32 cont_id, XrrItemSnapshot
    //   7 DETACH_ADDON  (was CONTAINER_DELTA 2) u8 kind, u32 cont_id, u8 addon_type,
    //                   XrrItemSnapshot
    //   8 UNLOAD        (was CONTAINER_DELTA 3) u8 kind, u32 cont_id, XrrItemSnapshot
    //   9 BUY           (was TRADER_BUY)  u32 npc_host_id, XrrItemSnapshot.
    //                   ROUTED since 4b (covers companion loot too — same op);
    //                   the dest-self ITEM_MOVE is the buyer's confirmation.
    //  10 SELL          (was TRADER_SELL) u32 npc_host_id, XrrItemSnapshot
    //  11 GIVE          (was PEER_GIVE_ITEM) u64 sender_netid, u64 target_netid,
    //                   str sender_nick, XrrItemSnapshot. Direction exception:
    //                   the host RELAYS this op to the recipient peer unchanged
    //                   (routed delivery, not an intent).
    //  12 DISASSEMBLE   (stage-6 commit 4c, §5/B) u8 kind, u32 cont_id,
    //                   u16 item_id, str section, str tool_section. The host
    //                   runs the vanilla per-class disassembly against ITS
    //                   entity with the tool resolved from the sender's
    //                   avatar; vanilla gives parts to the item's PARENT, so
    //                   they land in the container and ride the creation
    //                   facts — no new answer channel. Tool wear, statistic
    //                   and animation are the PEER's local half (its own
    //                   inventory authority; the wear is deliberately
    //                   optimistic — a divergence-class refusal costs one
    //                   tool-use, logged loud).
    //
    // Report keys are SHARED ids (Wave 2 Stage 1) resolved against the sender's
    // avatar inventory; verb keys ride inside their legacy payloads.
    ITEM_INTENT            = 0x37,

    PEER_ANIM              = 0x38,  // peer animation state (item-use / instruments)

    // PEER_PUSH — pusher detects sustained contact with an AFK proxy and sends a
    // horizontal push vector to the target.  Target accepts only if it has been AFK
    // for AFK_THRESHOLD_MS (no movement input + stationary).  Apply path is
    // AddControlVel on the target's actor capsule so walls still block —
    // displacement reaches everyone via the target's next PLAYER_STATE.
    // Routing: peer → host → peer (host consumes if target == my snetid, otherwise
    // relays to target's connection — same pattern as the GIVE intent relay).
    // Payload: u64 target_netid, f32 dx, f32 dz (unit horizontal vector).
    PEER_PUSH              = 0x39,

    // Retired Wave 6 stage 6 (was PEER_GIVE_ITEM, the RMB "Send To" gift):
    // folded into ITEM_INTENT op GIVE — same payload, including the host→
    // recipient relay leg. Slot kept in place; nothing is ever renumbered.
    XRR_RETIRED_0x3A       = 0x3A,

    // --- NPC / alife sync ---
    ALIFE_ENTITY_ONLINE     = 0x3B,  // entity went online on host level → create mirror on client
    ENTITY_RELEASED         = 0x3C,  // entity TRULY released on host (corpse cleanup / scripted despawn / proxy teardown) → tear down mirror. NOT death (NPC_DIED). Offline is ENTITY_OFFLINE (0x8A). See D.1.
    ALIFE_NPC_STATE_BULK    = 0x3D,  // per-tick delta state for online stalkers/monsters
    ALIFE_NPC_SCRIPT_ANIM   = 0x3E,  // NPC play_cycle / add_animation event (sentinel flags 0xFF/0xFE/0xFD reuse it)
    ALIFE_NPC_WEAPON_CHANGE = 0x3F,  // NPC active weapon section changed
    // Retired Wave 6 stage 6 (was ALIFE_NPC_INVENTORY, the join-time full
    // inventory for a mirrored NPC): folded into CONTAINER_SNAPSHOT (0xA8)
    // kind=NPC — same snapshot list, now chunked, id-keyed set reconcile
    // instead of clear+respawn. Slot kept in place; nothing is ever renumbered.
    XRR_RETIRED_0x40        = 0x40,
    GRENADE_THROW           = 0x41,  // NPC grenade throw event
    NPC_DIED                = 0x42,  // NPC died — peer ragdolls mirror via Die()
    PEER_NPC_KILLED         = 0x43,  // peer → host: peer killed an NPC (host_id), host triggers death
    PEER_NPC_HIT            = 0x44,  // peer → host: peer's actor hit a mirrored NPC
    NPC_HIT_PEER            = 0x45,  // host → peer: mirrored NPC hit the peer's player proxy

    // MONSTER_CONTROL_EDGE — one channel for every rising/falling control-state edge
    // on a mutant mirror: host detects the edge (rising edges from the per-tick
    // broadcast in xrr_ai_broadcast.cpp; falling edges from the vanilla control
    // chokepoints via engine-bridge senders), peer replays it on the mirror by
    // driving the matching vanilla CControl* so the engine's own eventAnimationEnd
    // plumbing runs the animation.  See MonsterControlEdge for the action codes and
    // which ones carry an arg byte.
    // Payload: u16 host_id, u8 action (MonsterControlEdge), u8 arg (0 if unused).
    MONSTER_CONTROL_EDGE    = 0x46,

    // STALKER_PLANNER_EDGE — reliable rising-edge signal: stalker's ObjectHandler
    // planner action state_id changed.  Drives the mirror's Layer 2 torso animation
    // override (CStalkerAnimationManager::set_mirror_planner_state) within one RTT
    // of the host transition, instead of within one bulk-broadcast tick.  Supersedes
    // the polled AI_PLANNER_STATE bit on ALIFE_NPC_STATE_BULK (kept reserved for
    // mid-version peers).
    // Payload: u16 host_id, u8 planner_state.
    STALKER_PLANNER_EDGE    = 0x47,

    MONSTER_ABILITY_EFFECT  = 0x48,  // host → peer: monster special attack effect on peer's actor
    SOUND                   = 0x49,  // NPC sound replication

    // --- NPC interaction (lock / trade / relations) ---
    // NPC_LOCK — exclusive claim on one NPC, both directions.
    //   peer → host: u32 npc_host_id, u8 purpose (XrrLockPurpose). The purpose
    //     splits the grant gate — TALK applies the xr_meet `use` condlist, which
    //     is a 3 m proximity test; TRADE only alive + not-hostile, since trading
    //     at range is the point of the mods that open trade without a dialog.
    //   host → peers: u32 npc_host_id only ("someone took this NPC").
    NPC_LOCK              = 0x4A,
    NPC_LOCK_RESULT       = 0x4B,  // host → peer: grant/deny (+ NPC pstor snapshot on grant, proto 36)
    NPC_UNLOCK            = 0x4C,  // peer → host → all: release NPC dialog lock
    // Retired Wave 6 stage 6 (were TRADER_STOCK / TRADER_STOCK_RESP): the
    // request folded into CONTAINER_OPEN (0xA9) kind=NPC, the response into
    // CONTAINER_SNAPSHOT (0xA8) kind=NPC — money + trade cfg ride the final
    // chunk's owner tail. Slots kept in place; nothing is ever renumbered.
    XRR_RETIRED_0x4D      = 0x4D,
    XRR_RETIRED_0x4E      = 0x4E,
    // Retired Wave 6 stage 6 (were TRADER_BUY / TRADER_SELL): folded into
    // ITEM_INTENT ops BUY / SELL — same payloads. Slots kept in place.
    XRR_RETIRED_0x4F      = 0x4F,
    XRR_RETIRED_0x50      = 0x50,
    TRADER_DELTA          = 0x51,  // RETIRED (5d, proto 67) — slot kept for numbering. Trade
                                   // transfers ride ITEM_MOVE (ownership seam, sender-excluded);
                                   // trader money + the live-NPC inventory class stay on the
                                   // stock bulk (CONTAINER_SNAPSHOT kind=NPC since stage 6),
                                   // which NPC_LOCK serializes access to.
    RELATION_SYNC         = 0x52,  // host → peer: community goodwill + rep/rank after cascade

    // --- Map / PDA / notifications ---
    MAP_SPOT_DELTA        = 0x53,  // host → peers: real-time role/sterrain/stash spot add/remove.
                                   // STERRAIN_ADD + STASH_ADD hints ride as xrr_news_i18n parts
                                   // (peer-locale rebuild, proto 45).
    GAME_NEWS             = 0x54,  // host → peers: PDA notification. Caption/text ride as string-table
                                   // parts lists (sync/xrr_news_i18n.h) rebuilt in the peer's locale;
                                   // + texture, delay, showtime, type, sound (proto 44).
    STAT_INCREMENT        = 0x55,  // host → peer(s): increment a game_statistics counter
    RANKING_REQUEST       = 0x56,  // peer → host: request ranking list (carries actor rank)
    RANKING_RESPONSE      = 0x57,  // host → peer: top-N ranking entries (opaque Lua blob)
    PDA_INFO              = 0x58,  // host → all: NPC PDA generated info blob
    PDA_STASH_REVEAL      = 0x59,  // peer → host: stash reveal from a looted NPC PDA
                                   // (box id + spot type + hint; proto 56 — replaced
                                   // the never-wired PDA_ACTION form in the same slot)

    // --- Containers / world items / world objects / interactables ---
    INTERACT              = 0x5A,  // door/campfire/button activate (paired with JOIN_INTERACTABLES)
    // Retired Wave 6 stage 6 (were CONTAINER_REQUEST / CONTAINER_CONTENTS):
    // folded into CONTAINER_OPEN (0xA9) / CONTAINER_SNAPSHOT (0xA8) kinds
    // box+corpse. Slots kept in place; nothing is ever renumbered.
    XRR_RETIRED_0x5B      = 0x5B,
    XRR_RETIRED_0x5C      = 0x5C,
    // Retired Wave 6 stage 6 (was CONTAINER_DELTA, by then peer → host intent
    // only): its four sub-actions folded into ITEM_INTENT ops TAKE / PUT /
    // DETACH_ADDON / UNLOAD (the leading action byte became the op byte, the
    // rest of each payload is verbatim). Slot kept in place.
    XRR_RETIRED_0x5D      = 0x5D,
    // Retired Wave 6 stage 5a (were WORLD_ITEM_SPAWN / WORLD_ITEM_REMOVE): the
    // world-item channel used creation/destruction facts to express parentage
    // transitions — REMOVE had four indistinguishable causes (pickup, destroy,
    // offline, retire), so a host corpse-loot + drop reached peers as
    // REMOVE(N) then SPAWN(N) and destroyed + re-minted a shared identity
    // (measured, plan §7.2.1). Replaced by ITEM_SPAWN / ITEM_MOVE /
    // ITEM_REMOVE (0xA4-0xA6). Slots kept in place; nothing is ever renumbered.
    XRR_RETIRED_0x5E      = 0x5E,
    XRR_RETIRED_0x5F      = 0x5F,

    // Retired Wave 2 Stage 2 (was WORLD_ITEM_LINK_LOCAL): the host used to echo
    // back the id it minted for a peer's drop so the dropper could map
    // host_id ↔ peer_local_id. A drop is a transfer now — the id never changes,
    // so the mapping it carried is the identity mapping and a later
    // WORLD_ITEM_REMOVE resolves through the handler's section-verified identity
    // path instead. Slot kept in place; nothing is ever renumbered.
    XRR_RETIRED_0x60      = 0x60,

    // WORLD_OBJECT_SPAWN / _REMOVE — non-item dynamic visuals (debris, lamps,
    // generic physic props, vehicles — anything CSE_PHSkeleton-derived that isn't a
    // CSE_ALifeItem or CSE_ALifeCreatureAbstract).  Parallel to the WORLD_ITEM
    // channel; shares the id resolver in xrr_mirror_map
    // so physics sync / telekinesis / artifact sync all resolve non-item mirrors
    // transparently.  Runtime-only: this channel has no join half. Its 0x13 bulk
    // was retired once the world seed proved the better owner for everything
    // persistent — the seed carries full CSE state and real level vertices, where
    // the auth bulk minted vertex-less mirrors that outranked it. Debris is what
    // is left here, and a joiner simply does not get debris that predates it.
    // Payload (SPAWN): u32 host_id, str section, str visual,
    //                  f32 px,py,pz, f32 qx,qy,qz,qw, u32 lvid, u16 gvid.
    // Payload (REMOVE): u32 host_id.
    WORLD_OBJECT_SPAWN    = 0x61,  // host → peers: non-item dynamic visual came online
    WORLD_OBJECT_REMOVE   = 0x62,  // host → peers: non-item dynamic visual destroyed/offline

    PEER_STASH_DEPLOY     = 0x63,  // peer → host: forward deploy request (backpack/tent/sleepbag); host creates alife item + spot, broadcasts STASH_ADD
    DESPAWN_REQUEST       = 0x64,

    // --- Physics / destroyable / artifact / telekinesis ---
    PHYS_STATE_BULK       = 0x65,  // host → peer: batched physics correction (unreliable, 10 Hz)
    PHYS_IMPULSE          = 0x66,  // bidirectional: physics impulse event (reliable)
    PEER_DESTROYABLE_HIT  = 0x67,  // peer → host: peer hit a destroyable/explosive/breakable object
    DESTROYABLE_DESTROY   = 0x68,  // host → all: CDestroyablePhysicsObject or CBreakableObject destroyed
    EXPLOSIVE_EXPLODE     = 0x69,  // host → all: CExplosiveItem exploded
    ARTIFACT_POS          = 0x6A,  // host → peer: periodic wild artifact position correction (unreliable, 5 Hz)
    ARTIFACT_REVEAL       = 0x6B,  // bidirectional: detector revealed an artifact
    DETECTOR_BEEP         = 0x6C,  // bidirectional: detector beeped (unreliable)
    TELE_GRAB             = 0x6D,  // host → all: physics object grabbed by telekinesis (reliable)
    TELE_RELEASE          = 0x6E,  // host → all: object released or fired (reliable)

    // --- AI helicopter sync (host-authoritative kinematic mirror) ---
    // A helicopter is a CEntity (not a creature, not a physics prop) that moves
    // kinematically while alive (shell Disable()d, MoveStep writes XFORM directly)
    // and becomes a ragdoll on death.  It's a static all.spawn object, so its alife
    // id is identical on host and peer — these messages key on that shared id
    // directly (no mirror-map translation) except HELI_SPAWN (peer-mint).
    //
    // HELI_STATE (unreliable, host→peers, ~17-20 Hz): per-tick kinematic pose +
    //   combat state.  Payload: u16 count, then per heli
    //     { u16 id, f32 px,py,pz, f32 qx,qy,qz,qw, u8 flags,
    //       [if flags&0x2: f32 enemy_x, enemy_y, enemy_z] }
    //   flags: bit0 = dead, bit1 = has_enemy, bit2 = flaming.  Peer interpolates pose at now-100ms
    //   and, when has_enemy, feeds enemy_pos into the mirror's m_enemy + runs
    //   UpdateWeapons so MGun fire-trail/tracers + rockets are produced by the
    //   heli's own code (local FX + local damage to the peer).
    HELI_STATE            = 0x6F,

    // HELI_LIFECYCLE (reliable, host→peers): authoritative state edge.  Payload:
    //   u16 id, u8 event (1=DEATH, 2=EXPLODE).  DEATH also carries f32 lin_vel{3} +
    //   f32 ang_vel{3} (ragdoll seed — informational; peer keeps using the streamed
    //   transform).  Peer replays the visual death/explosion and suppresses its own
    //   local Die/Explode triggers.
    HELI_LIFECYCLE        = 0x70,

    // PEER_HELI_HIT (reliable, peer→host): peer's actor damaged the helicopter.
    //   Mirrors PEER_DESTROYABLE_HIT.  Host applies Hit to its authoritative heli
    //   (damages it + fires eHelicopterOnHit so its ph_heli brain aggros the peer's
    //   proxy).  Payload: u64 sender_netid, u16 id, f32 power, f32 dir{3}, u16 bone,
    //   u8 hit_type, f32 impulse.
    PEER_HELI_HIT         = 0x71,

    // HELI_SPAWN (reliable, host→peer + join-bulk): mint a mirror helicopter for a
    //   host-only (runtime / warfare-simulation) heli that isn't in the peer's
    //   all.spawn.  Carries the SE fields a bare alife->spawn_item won't set
    //   (startup_animation / engine_sound) so net_Spawn doesn't hit PlayCycle("").
    //   Peer mints via spawn_item, adopting the host id (Wave 4: no translation),
    //   and onlines it.  If the peer already has the heli (static all.spawn) it's a
    //   no-op.  Payload: u16 host_id, str section, str visual, str startup_animation,
    //   str engine_sound, f32 px,py,pz, f32 qx,qy,qz,qw, u32 lvid, u16 gvid.
    HELI_SPAWN            = 0x72,

    // HELI_REMOVE (reliable, host→peer): release the mirror helicopter.  Sent when
    //   the host's heli net_Destroys (warfare despawn).  Peer resolves host_id via
    //   its host-keyed state and releases the local mirror.  Payload: u16 host_id.
    HELI_REMOVE           = 0x73,

    // --- Cross-cutting deltas (mid-game; bulk counterparts live in the join section) ---

    // INFO_PORTION_DISABLE — any↔any: actor disabled an info portion; re-broadcast
    // to others.  Disable half of the give/disable pair whose give path + bulk-at-
    // join snapshot is JOIN_INFO_PORTIONS (0x10).
    INFO_PORTION_DISABLE  = 0x74,

    // ACHIEVEMENT_EARNED — any↔any mid-game single unlock delta (count=1).  Peer-
    // originator sends to host; host applies the full reward path (incl. host-only
    // Bucket 3 stash spawn for "tourist") and re-broadcasts to all peers except
    // originator.  Each peer's apply runs the full per-actor reward path (news +
    // rank/rep + Bucket 2 cash / faction unlocks).  Bulk-at-join snapshot is
    // JOIN_ACHIEVEMENTS (0x19).  Payload: u16 count + count × sz-prefixed string.
    ACHIEVEMENT_EARNED    = 0x75,

    // ROUTE_OPENED — any↔any mid-game route-open delta.  Opener sends; host
    // re-broadcasts to all peers except sender; recipients apply via vanilla
    // txr_routes.open_route (shows "New path discovered" notification + sound).
    // Bulk-at-join snapshot is JOIN_ROUTES (0x1A).
    // Payload: u16 count + count × (sz map1, sz map2).
    ROUTE_OPENED          = 0x76,

    // Mines (planted explosives: mine_new / ied_new / ied_rpg_new). Trigger and
    // explosion are host-authoritative; peers replay via EXPLOSIVE_EXPLODE.
    PEER_MINE_PLANT       = 0x77,  // peer → host: forward txr_mines.plant_bomb action
    XRR_RETIRED_0x78      = 0x78,  // was MINE_SYNC (proto 81) — peers no longer run trigger loops

    // Sleep coordination (5m proximity gate + host-authoritative time skip).
    SLEEP_REQUEST         = 0x79,  // peer → host: request a sleep (u8 hours)
    SLEEP_BEGIN           = 0x7A,  // host → peer(s): begin fade-out FX (u8 hours, informational)

    // Intra-level quest/dialog actor teleport (radius-gated party follow).
    // Patched xr_effects.teleport_actor resolves its destination from the patrol
    // path (deterministic on every client) but does NOT move the local actor;
    // instead it routes the move through the host so nearby teammates follow.
    //   PEER_TELEPORT_REQUEST (peer → host): peer reached a teleport effect.  Host
    //     applies to itself if in range, then re-broadcasts TELEPORT_ALL to all
    //     peers (incl. originator) verbatim.
    //   TELEPORT_ALL (host → peers): authoritative move.  Each recipient applies iff
    //     dest level == current level AND dist(actor, origin) <= radius AND not
    //     within the dedup cooldown of the same dest.  Apply path fires Lua
    //     OnTeleportApply.
    // Identical payload for both: f32 dest_x,y,z, f32 heading, u8 has_dir,
    //                             f32 orig_x,y,z, u16 gvid, f32 radius.
    PEER_TELEPORT_REQUEST = 0x7B,  // peer → host: reached a teleport effect
    TELEPORT_ALL          = 0x7C,  // host → peers: authoritative radius-gated move

    // NPC_SHOTS — reliable, host → all peers, per-tick coalesced.  One shell-count
    // delta per host-owned NPC stalker that fired bullets this tick, sourced from the
    // host's per-shell CWeaponMagazined::OnShot chokepoint (see xrr_on_weapon_shot).
    // Replaces the lossy shot_delta sampling that rode the unreliable, view-gated
    // ALIFE_NPC_STATE_BULK (PLAYER_SHOTS bit) — discrete-fire weapons (shotguns,
    // pistols) under-fired because their FLAG_FIRING pulses aliased away at the
    // sample rate and the ammo-delta clamp/cap dropped shells.  Reliable +
    // un-gated = exact counts.  Peer replays via the magazined fire machine
    // (refill + SetQueueSize(N) + kWPN_FIRE), one source of truth.
    // Payload: u16 count, count × { u32 host_id, u8 shells }.
    NPC_SHOTS             = 0x7D,

    // ACTOR_SHOTS — player counterpart to NPC_SHOTS. Reliable, per-tick coalesced
    // shell count for ONE actor (the local player), sourced from the same
    // CWeaponMagazined::OnShot chokepoint (xrr_on_weapon_shot → note_actor_shot).
    // Routing mirrors PLAYER_STATE: peer → host (host relays to the other peers),
    // host → all. Receiver resolves the sender's dummy (resolve_dummy_object)
    // and replays the exact count via the shared fire_mirror_shells — the SAME
    // path mirror NPCs use. Replaces the lossy shot_delta that PLAYER_STATE's
    // PLAYER_SHOTS bit used to carry (one source of truth).
    // Payload: u64 sender_netid, u8 shells.
    ACTOR_SHOTS           = 0x7E,

    // PULSE_ANOMALY — any↔any "The Pulse" sky-thunderbolt strike event (reliable).
    // Vanilla bind_anomaly_field rolls these per-machine around the local actor
    // with independent RNG / weather / 2-min timer and applies them purely locally
    // (particle + script light + sound + a direct actor hit; no alife entity), so
    // co-located players never saw each other's strikes.  Symmetric model: each
    // machine keeps generating its own pulses (xrr_patch_anomalies overrides
    // bind_anomaly_field.pulse_anomaly_update) AND broadcasts the chosen strike
    // position; recipients replay the same particle/light/sound/hit via the shared
    // do_pulse, gated on their own current level + the per-hit distance checks.
    // Originator → host; host re-broadcasts to all peers except sender (same
    // fan-out as ROUTE_OPENED).  Payload: str level_name, f32 x, f32 y, f32 z.
    PULSE_ANOMALY         = 0x7F,

    // PEER_PROGRESS — actor rank + reputation, host-persisted but peer-authored.
    // Rank/rep are a recorded scalar (engine character_rank/reputation), NOT derived
    // from stats on load, and the peer accumulates them entirely on its own actor —
    // kills via its local relation cascade on the mirror NPC, plus local
    // game_statistics sources (tasks_completed, donations, …) the host never sees.
    // So the peer owns the live value; the host only persists it.
    //   peer → host: report current rank/rep. Host stores in PeerDb (save sidecar /
    //     rejoin restore) and mirrors onto the proxy (AI strength).
    //   host → peer: restore rank/rep on (re)spawn from PeerDb onto the recreated
    //     actor. RELATION_SYNC no longer carries rank/rep, so it can't clobber the
    //     live value mid-session.
    // Payload: s32 rank, s32 rep.
    PEER_PROGRESS         = 0x80,

    // PEER_STATS — actor PDA game_statistics counts (killed_monsters, boxes_smashed,
    // level_changes, stashes_found, … + the visited-level set), host-persisted but
    // peer-authored. Like PEER_PROGRESS the peer owns the live value — it self-credits
    // most stats locally (kills on its mirror NPCs, emissions, level changes, …) — but
    // it has no save file of its own, so game_statistics resets on every level
    // transition / rejoin. The host only persists the blob so the peer's Statistics tab
    // survives those resets.
    //   peer → host: report current counts (opaque Lua-serialized string). Host stores
    //     it in PeerDb (save sidecar / rejoin restore).
    //   host → peer: restore the stored blob onto the recreated actor's game_statistics
    //     on (re)spawn — applied by SET, never increment (restoring N kills must not
    //     re-award N× rank/rep).
    // Payload: str blob.  Format is a Lua-private contract (xrr_collect_stats_blob /
    // OnPeerStatsRestore); C++ carries it opaque.
    PEER_STATS            = 0x81,

    // PEER_SCREEN_MSG — host → one peer: show a screen message (actor_menu.set_msg)
    // on that peer alone. The host never sends composed text: it sends a kind plus
    // an opaque argument and the peer composes/translates in its own locale
    // (OnPeerScreenMsg, xrr_net_client).
    //   kind 0 — warfare auto-capture. The capture sim is host-only, so the host
    //            detects peer proximity in the multi-actor process_manual_capture
    //            override (xrr_patch_warfare); arg = the smart's raw name.
    //   kind 1 — the host's own on_before_save_input chain refused this peer's
    //            delegated save (OnPeerQuicksaveRequest); arg unused.
    //   kind 2 — the host refused this peer's PEER_LEVEL_REQUEST because another
    //            player is still loading; arg = that player's nickname.
    // Payload: u8 kind, str arg.
    // New kinds need no proto bump: the peer handler is an if/elseif chain with
    // no else, so an older install ignores a kind it does not know.
    PEER_SCREEN_MSG       = 0x82,

    // PEER_CHARACTER_SELECT — peer → host (pre-game, from the faction/loadout menu).
    // Carries the peer's chosen faction + starting money + the expanded loadout item
    // list (weapons already ammo-expanded peer-side). The host builds/owns the peer's
    // PeerPlayerData from it (single source of truth — the same record reconnect
    // restores), marks has_character, and replies with LOAD_LEVEL (0x02) to drive the
    // engine boot + inventory restore at the host's position. Replaces the old peer-
    // local StartGame path (vanilla on_game_load new-game character setup) for the
    // initial join, so initial-join and reconnect share one LOAD_LEVEL path.
    // Payload: u64 snetid, str faction, u32 money, u16 count,
    //          count × { str section, u16 count }.
    PEER_CHARACTER_SELECT = 0x83,

    // PLAYER_TAG — any↔any co-op ping/tag marker (reliable). A player aims at an
    // NPC/monster or a world spot and presses the kXRR_TAG bind; everyone sees a
    // floating tag icon there (hostile = red, neutral = yellow). One tag per
    // owner (a new PLACE replaces the owner's previous tag everywhere) and one
    // tag per target (PLACE on an entity/spot already tagged by someone else
    // replaces that tag). Re-tagging your own current target removes it (op
    // REMOVE). Expiry runs per-machine from receive time (duration carried in
    // the message, 0 = until replaced). Routing matches PULSE_ANOMALY:
    // originator applies locally then sends to host; host applies and
    // re-broadcasts to all peers except the sender. Entity tags key on the
    // host-space id (peer translates its mirror id before sending; render
    // resolves back via MirrorRegistry). Spot tags carry the level name —
    // recipients on another level drop the message.
    // Payload: u8 op (0=PLACE, 1=REMOVE), u64 owner_netid (0 = host),
    //   PLACE: str owner_nick, u8 kind (0=spot, 1=entity), u8 hostile,
    //          u16 duration_sec, then kind-specific:
    //            entity → u16 host_id
    //            spot   → str level_name, f32 x, f32 y, f32 z.
    PLAYER_TAG            = 0x84,

    // ── Shared PDA encyclopedia (craft recipes / manuals + articles) ──
    // Craft & cooking recipes are gated on encyclopedia NOTES (ui_workshop /
    // item_cooking re-check ui_pda_encyclopedia_tab.is_unlocked_note live on
    // every UI open); articles (mutants/anomalies/items/...) unlock the same
    // way via unlock_article. Both persist only in the host save
    // (m_data.game_statistics.actor_notes/actor_articles → .scoc), so without
    // sync a manual read by one player is neither shared nor restored for a
    // rejoining peer. Routing matches ROUTE_OPENED: the Lua wrapper around
    // unlock_note/unlock_article announces genuine local unlocks; recipients
    // apply via the SAVED originals (never the wrappers — structurally
    // loop-free); host re-broadcasts to all peers except sender.

    // ENCYCLOPEDIA_UNLOCKED — any↔any mid-game unlock delta. Notes show the
    // vanilla PDA-note notification on recipients (rare + meaningful: a
    // teammate read a recipe/letter); articles apply silently (chatty: they
    // fire on every first-time item pickup / mutant loot / anomaly contact).
    // Payload: u16 count + count × (sz section).
    ENCYCLOPEDIA_UNLOCKED = 0x85,

    // JOIN_ENCYCLOPEDIA — host → joining peer: bulk unlocked encyclopedia
    // section list (notes + articles), applied fully silently (paired with
    // ENCYCLOPEDIA_UNLOCKED). Payload: u16 count + count × (sz section).
    JOIN_ENCYCLOPEDIA     = 0x86,

    // DOOR_STATE — any↔any runtime door state change (reliable). Carries the
    // door's active xr_logic section name (e.g. "ph_door@open"), NOT a bool.
    // The peer applies it via xr_logic.switch_to_section (xrr_apply_join_door_state),
    // the SAME path JOIN_INTERACTABLES uses for doors — one source of truth. Syncing
    // the section (vs the old INTERACT bool that called action_door:open_door/
    // close_door raw) keeps st.closed + active_section in step with the host, so the
    // peer's own door binder + on_actor_in_zone transitions don't fight the synced
    // state, and the physics never welds shut out-of-band (the "door stuck until you
    // hit it" bug — a hit fired hit_callback → switch_to_section, the clean reset).
    // Routing matches INTERACT: originator → host; host applies + re-broadcasts to
    // all peers except sender. Payload: u32 obj_id, str section.
    DOOR_STATE            = 0x87,

    // PLAYER_CHAT — any↔any text chat line (reliable). A player opens the Lua
    // input box (kXRR_CHAT bind), types, and submits; the line shows
    // in the C++ chat overlay (xrr_render_chat) on every machine. Routing
    // matches PLAYER_TAG: originator pushes a local echo + sends; host applies
    // (pushes to its own overlay) and re-broadcasts to all peers except the
    // sender. Global scope — survives level transitions (no level filter),
    // unlike tags. Display history lives in C++ (xrr_chat.cpp ring buffer); the
    // sender identity travels as a nick string (no id translation needed).
    // Payload: u64 sender_netid (0 = host), str nick, str text.
    PLAYER_CHAT           = 0x88,

    // PEER_CONDITION — peer-authored survival-condition blob: engine satiety
    // (hunger) + Lua last_drink (thirst) + last_sleep (sleepiness). Same pattern
    // as PEER_STATS: peer reports its live blob to the host (persisted in PeerDb
    // for re-save), host restores the stored blob onto the recreated actor on
    // (re)spawn. The fresh new-game actor resets these to defaults, so without
    // restore a rejoining peer loses hunger/thirst/sleep. Opaque string; the Lua
    // collector/applier own the format. Payload: str blob.
    PEER_CONDITION        = 0x89,

    // Host → all peers, UNGATED (reaches a peer still mid-rejoin): an a-life
    // creature/crow that a peer may hold a mirror of went OFFLINE on the host —
    // it left every player's bubble OR a save-load / level-transition a-life
    // reconciliation offlined it INSIDE the shared bubble. The peer switches its
    // mirror OFFLINE and pins it there (an AI-gated host-driven visual it can't
    // self-simulate would otherwise strand as a frozen, unkillable orphan) — the
    // CSE, id and loadout are kept, and ALIFE_ENTITY_ONLINE re-onlines it in place.
    // If the mirror's join-snapshot spawn is still queued it is cancelled instead,
    // via queued_spawn_released. Offline counterpart to ENTITY_RELEASED (0x3C),
    // which is the only true teardown. Payload: u32 host_id. Sent from
    // xrr_on_alife_npc_offline → rpc_entity_offline.
    ENTITY_OFFLINE        = 0x8A,

    // PEER_DISGUISE — peer → host: the peer's disguise community changed (vanilla
    // gameplay_disguise swaps the local actor's character_community when a faction
    // outfit is equipped; the equip gate — anybody_see / anybody_remember — runs on
    // the peer against engine-populated mirror perception, so the peer's LOCAL
    // decision is authoritative and trustworthy). The host re-applies the reported
    // community to that peer's PROXY (SetCommunity + ChangeTeam), so the host-run
    // NPCs around the peer — which decide hostility against the proxy, not the peer's
    // own (mirror, AI-suppressed) NPCs — treat the disguised peer correctly.
    //   The carried community is the one to APPLY right now: the disguise faction
    //   while disguised, the true faction when reverting/exposed — so the host just
    //   applies whatever arrives (no separate revert message). Stored host-side as
    //   PeerPlayerData::disguise_faction — a SEPARATE field from the true `faction`
    //   (so a disguise can't bake in as the real one), serialized since sidecar v10
    //   and pushed back at proxy (re)spawn via DISGUISE_RESTORE.
    //   v1 is peer→host→proxy only; the host's own disguise works natively, and
    //   multi-peer mirror cosmetics + peer-side suspicion/exposure are deferred to v2.
    // Payload: u8 is_disguised, str community (bare, e.g. "dolg"; no "actor_" prefix).
    PEER_DISGUISE         = 0x8B,

    // PEER_DISGUISE_INPUT — peer → host (v2): the actor-owned half of the vanilla
    // suspicion formula, reported periodically (~2 Hz) WHILE DISGUISED so the host
    // can evaluate suspicion against the peer's proxy. The host owns the NPC-side
    // half (awareness / distance / stay_time / best_enemy) and derives speed from
    // the proxy's own movement, so only the inputs the host cannot see cross the
    // wire. item_factor is the 100 − weighted-average of vanilla's six examinate_*
    // values (computed peer-side with the peer's own MCM weights); spike is the
    // transient "sudden action" bump (item take/drop = 15, weapon-zoom = 30).
    // Runtime-only on the host (PeerPlayerData::disguise_item_factor / _spike, never
    // serialized). No-op off a session.
    // Payload: u8 item_factor (0..100), u8 spike (0/15/30).
    PEER_DISGUISE_INPUT   = 0x8C,

    // DISGUISE_EXPOSE — host → peer (v2): the host's suspicion evaluator decided an
    // NPC saw through this peer's disguise (highest suspicion > break_point). The
    // host has already reverted the proxy's community to the true faction and applied
    // the host-authoritative faction-matrix relation/goodwill hits; this tells the
    // peer to run the LOCAL half of vanilla expose_actor — revert the actor community
    // (set_comm → drops the disguise), apply the personal reputation hit (peer-owned,
    // PEER_PROGRESS picks it up), and show the exposed banner. is_enem mirrors vanilla
    // (an enemy faction catching you carries no reputation/relation penalty, so
    // rep_hit arrives 0). npc_community is the exposing NPC's bare community (for the
    // banner / future news tip).
    // Payload: u8 is_enem, s32 rep_hit, str npc_community.
    DISGUISE_EXPOSE       = 0x8D,

    // DISGUISE_SUSPICION — host → peer (v2): the host-computed highest suspicion against
    // this peer's proxy (0..100), so the peer's vanilla disguise bar (gameplay_disguise
    // hud_update, the green bar_disguise static) reflects reality. The peer's own
    // highest_suspicion never moves (its mirror NPCs don't run npc_on_update), so the bar
    // would otherwise sit empty. Sent on change while the proxy is disguised (≤ host eval
    // rate); the peer overrides hud_update to read this (peer-in-session only — solo /
    // host keep vanilla, which reads their working local meter). Stored peer-side as a
    // single value (a peer has exactly one proxy: itself).
    // Payload: u8 suspicion (0..100).
    DISGUISE_SUSPICION    = 0x8E,

    // DISGUISE_MIRROR — host → peers (v2 cosmetic): apply player <netid>'s current
    // disguise community onto every OTHER client's local copy of that player, so a
    // disguised teammate shows the disguise faction on everyone's screen — not just on
    // the host (whose NPCs already react via the proxy community swap). Receiver maps
    // netid → its local avatar object (player_dummy_client_id) and applies the community.
    // Carries the community to apply right now (disguise faction, or true faction on
    // revert), like PEER_DISGUISE — the receiver just applies whatever arrives. Sent to
    // all peers except the player it describes (a client never mirrors its own disguise;
    // its own actor community is swapped locally by vanilla). Cosmetic only — the
    // receiver's player mirror has no live AI, so this just drives faction colour /
    // nameplate / crosshair tint. Also sent TARGETED to a joining peer
    // (rpc_disguise_mirror_to, emit_join_sync_to) seeding every present player's current
    // community — the broadcast only fires on change, so a late joiner would otherwise
    // never learn it (white party-HUD marker). Receiver retains it per netid
    // (XrrPlayerDummyRegistry::set_community → GetPeerFactionAt) besides the entity apply.
    // Payload: u64 player_netid, str community (bare).
    DISGUISE_MIRROR       = 0x8F,

    // PEER_FACTION_CHANGE — peer → host: the peer's TRUE faction changed (vanilla
    // set_actor_true_community, fired by a faction-leader task / dialog). Distinct
    // from PEER_DISGUISE: a disguise swaps the live character_community temporarily,
    // while this is a PERMANENT change to vanilla's stored "default" community
    // (gameplay_disguise.default_comm, read peer-side via get_actor_true_community()).
    // The host writes it to the PERSISTED PeerPlayerData::faction (the sidecar already
    // serializes that field, so save/load, level transition and rejoin all carry it),
    // and — when the peer isn't currently disguised — applies it onto the live proxy
    // (SetCommunity + ChangeTeam) and mirrors it to the other peers' local copies, so
    // every client and the host-run NPCs see the new faction immediately. While
    // disguised, only the persisted field updates; the disguise revert/expose path then
    // applies the (now new) true faction.
    // Payload: str community (bare, e.g. "dolg"; no "actor_" prefix).
    PEER_FACTION_CHANGE   = 0x90,

    // HOST_FACTION_SET — host → one peer: command that peer to set its TRUE faction
    // locally. Used for the DRX faction-change task (drx_sl_change_factions): that task
    // is host-delegated, so its on_complete effect runs on the HOST's db.actor and would
    // wrongly change the host. The host instead detects which peer owns the completing
    // cf-task, SUPPRESSES its own change, and sends this so the owning peer changes its
    // own actor community (vanilla gameplay_disguise.update_default). The peer's existing
    // PEER_FACTION_CHANGE poll then reports the result back, so the host persists
    // PeerPlayerData::faction + applies the proxy + mirrors to other peers through the
    // same path a self-initiated change uses — no separate persist here.
    // Payload: str community (bare).
    HOST_FACTION_SET      = 0x91,

    // DISGUISE_RESTORE — host → one peer: seed/arm the peer's disguise state at
    // (re)spawn. Sent from spawn_peer_proxy next to the other per-peer restores,
    // ALWAYS — the disguise community when PeerPlayerData::disguise_faction is
    // set (persisted, sidecar v10), empty when not disguised. A peer rejoin is a
    // fresh new_game (community re-seeded from the TRUE faction, vanilla
    // gameplay_disguise state gone), so without this a disguise never survives a
    // level transition or a host save-load. The peer (OnDisguiseRestore) applies
    // a non-empty community via vanilla gameplay_disguise.set_comm (live community
    // + is_disguised re-derived) and — empty or not — ARMS its PEER_DISGUISE
    // reporter, which stays disarmed until then (same arm-on-restore discipline as
    // PEER_STATS/PEER_CONDITION): the peer's first report can therefore never race
    // ahead with the stale "true faction, undisguised" state and wipe the restored
    // disguise off the proxy.
    // Payload: str community (bare, e.g. "dolg"; empty = not disguised).
    DISGUISE_RESTORE      = 0x92,

    // RF_BIND — host → all peers: the RF-receiver (item_radio "detector_radio")
    // frequency tables. The device itself is a pure client-side sensor — each
    // player scans their own world and mixes white-noise↔signal locally — but the
    // per-SOURCE frequency is assigned host-side (random for the auto-selected
    // stash set built in item_radio.actor_on_first_update; designer-fixed for quest
    // targets via add_target). Without this each peer's item_radio rolls its own
    // RNG, so the SAME physical stash/target reads a different frequency host vs
    // peer. Host-authoritative single source of truth: the host owns RF_stashes /
    // RF_targets, the peer never builds its own (a bulk REPLACE wipes any it rolled).
    // Opaque Lua blob — xrr_patch_radio packs/unpacks and resolves host→local ids
    // via XrrAlife():GetLocalItemIDByHostID (all.spawn stashes are identity; runtime
    // quest targets get a mirror-mapped local id). Leading u8 is_bulk: 1 = REPLACE
    // peer tables (join snapshot, sent from OnClientReady), 0 = append one delta
    // (mid-game add_target / add_stash). The blob also carries a target-removal list:
    // the host diffs its own RF_targets and broadcasts whatever vanished (pickup /
    // turn-in / clear_target) so the peer's target set always mirrors the host's.
    // Payload: opaque blob (see xrr_patch_radio.pack_rf).
    RF_BIND               = 0x93,

    // WORLD_HUD_TIMER — host → all peers (cosmetic): mirror a vanilla sr_timer
    // on-screen countdown onto the peers' HUD. The sr_timer scheme (sr_timer.script)
    // renders its countdown via get_hud():AddCustomStatic only on the machine whose
    // restrictor enters the sr_timer section — that is host-only for any
    // host-authoritative restrictor (e.g. the lostzone_oa heli-decode event,
    // zat_a2_sr_light :: sr_timer@decryption), so the peer never sees the timer even
    // when the peer is the one who tripped the trigger. The host wraps
    // sr_timer.set_scheme (start) / action_timer:deactivate (stop) and broadcasts
    // here; the peer (OnHudTimer) runs a standalone HUD countdown for `value_ms`,
    // purely visual — it drives NO state (completion still arrives via the synced
    // info portion). action 1 = start, 0 = stop. type 0 = inc, 1 = dec.
    // Payload: u8 action, str timer_id, str string_id, u8 type, u32 value_ms.
    WORLD_HUD_TIMER       = 0x94,

    // WORLD_EFFECTOR — host → all peers (cosmetic): mirror a scripted camera /
    // post-process / complex effector, a 2D actor sound, or an actor particle stop.
    // The xr_effects.script condlist effects (run_cam_effector, run_postprocess,
    // play_sound_on_actor, the lab/quest shakes & fades, …) act on the local
    // machine's db.actor / level only — they fire on the machine whose
    // host-authoritative condlist runs them (host-only), so a peer in the same
    // scripted scene sees and hears nothing. The host wraps those xr_effects entry
    // points (xrr_patch_effects) and broadcasts here; the peer (OnWorldEffector)
    // replays the same level.* primitive. Purely visual/audible — drives NO state
    // (quest completion still flows through the synced info portion). Same pattern
    // as WORLD_HUD_TIMER, one layer out. Generic — every wrapped effect is mirrored.
    // kind: 0 stop_cam, 1 cam, 2 pp, 3 remove_pp, 4 complex, 5 remove_complex,
    //       6 sound2d_on_actor, 7 stop_particle, 8 set_pp_effector_factor.
    // The handler (handle_world_effector) is kind-agnostic — it forwards
    // kind/name/id/loop/param to Lua OnWorldEffector, so new kinds are Lua-only.
    // Payload: u8 kind, str name, u16 id, u8 loop, f32 param (fov for cam / factor
    //          for kind 8, else 0).
    WORLD_EFFECTOR        = 0x95,

    // RETIRED Wave 6 stage 8b — was PARTY_ITEM_CONSUME (host → one peer:
    // "strip `count` of `section` from your inventory"). The decision was always
    // host-authoritative; only the EXECUTION travelled, and the peer carried it
    // out with a raw local destroy against a SECTION, so host and peer could pick
    // different instances of the same item. The host now destroys its own
    // entities by id (xrr_consume_party_section) and the removal reaches the
    // owner as ITEM_REMOVE(CONSUME). Slot kept in place; nothing is renumbered.
    XRR_RETIRED_0x96      = 0x96,

    // CORPSE_POSE — host → peers (unreliable, ~30 Hz, awake-only): per-element
    // ragdoll pose stream for a dead NPC, so corpses rest in the same place on
    // every machine and react to pushes/shots/grenades (which resolve on the
    // host and echo back through this stream). Streamed only while the ragdoll
    // is awake (ODE object active); one final SETTLED frame is sent when it
    // sleeps, then the corpse is dormant (zero traffic) until re-disturbed.
    // The peer replays onto a frozen (set_State enabled=false) mirror shell —
    // the vanilla SaveNetState/RestoreNetState bone-state model — so it is pure
    // host-authoritative playback, never a second simulation. Corpses key on the
    // host's id — the peer's corpse set keeps it through the mirror's death.
    // Peer bullet reactions ride the PEER_NPC_HIT corpse branch (dead target →
    // shove host ragdoll, skip damage/goodwill).
    // Payload: u32 server_ms, u16 corpse_count, then per corpse
    //   { u16 corpse_id, u8 flags (bit0 SETTLED), u8 elem_count,
    //     elem_count × { f32 px,py,pz, q8 qx,qy,qz,qw } }.
    CORPSE_POSE           = 0x97,

    // CORPSE_DRAG — peer → host (reliable): the peer grabbed/released a corpse via
    // the physics-capture drag (LSHIFT+use on a ph_capture_visuals body). The peer's
    // mirror corpse is host-authoritative playback, so it can't drag it locally; it
    // relays the intent and the host makes that peer's PROXY PHCapture/PHRelease the
    // authoritative ragdoll — the proxy then drags it as it follows the peer, and the
    // motion streams back via CORPSE_POSE. Element is the captured bone.
    // action: 1 = grab, 0 = release.
    // Payload: u64 sender_netid, u16 corpse_id, u8 action, u16 element.
    CORPSE_DRAG           = 0x98,

    // --- Squad registry (Map/PDA domain) ---
    // Host-authoritative mirror of every stalker squad (id, faction, commander,
    // graph position) on all peers. Replaces the retired host-perspective
    // faction-spot pipeline (JOIN_FACTION_SPOTS + MAP_SPOT_DELTA FACTION_*).
    // The host scan-diffs its a-life squad set every ~2 s and broadcasts
    // UPSERT/MOVE/REMOVE deltas; each peer renders vanilla-parity squad map
    // spots from its own registry copy. See docs/plans/xrr_squad_registry_sync.md.

    // SQUAD_REGISTRY — host → peers (reliable): squad delta. Leading u8 sub:
    //   sub=1 UPSERT: u16 count × { u32 squad, u32 comm, u8 fac, u16 gvid, f32 x,y,z }
    //   sub=2 MOVE:   u16 count × { u32 squad, u16 gvid, f32 x,y,z }
    //   sub=3 REMOVE: u16 count × { u32 squad }
    SQUAD_REGISTRY        = 0x99,

    // JOIN_SQUAD_REGISTRY — host → joining peer (chunked): full squad snapshot,
    // one [u16 count] × UPSERT-entry chunk per message. Sent once per connected
    // peer; a level-transition re-join gets a delta-only catch-up on
    // SQUAD_REGISTRY instead (the peer's registry survives transitions).
    JOIN_SQUAD_REGISTRY   = 0x9A,

    // --- Player weapon-state edge ---
    // WPN_STATE_EDGE — any↔any (reliable, ordered): one SwitchState edge for the
    // LOCAL player's held item, carrying vanilla's GE_WPN_STATE_CHANGE 5-byte
    // payload. Consolidated replacement for the per-tick AI_WEAPON_STATE
    // reload delta (PLAYER_STATE) and the per-equip gl_mode absolute
    // (PLAYER_EQUIPPED) — both of those retire from the steady-state stream into
    // join-seed absolutes (send_full weapon_state + apply_equipped/deferred-drain
    // gl_mode); live reload/GL-toggle/bore now ride this ONE edge. Allowlist
    // (sender side, CWeapon::SwitchState): eReload, eBore, and the leave-reload
    // eIdle release. eSwitch (GL toggle) relays from CWeaponMagazinedWGrenade::
    // OnStateSwitch's SwitchMode() SUCCESS branch instead — the point where the
    // flip actually happens (SwitchState-time cur==eIdle sampling raced the
    // deferred GE self-echo and dropped post-fire toggles) — with the ammo_type
    // byte repurposed to carry the POST-flip m_bGrenadeMode as an absolute; the
    // receiver converges idempotently (native SwitchMode when idle, silent
    // SetGrenadeLauncherMode fallback when busy). EXCLUDES eFire/eFire2
    // (ACTOR_SHOTS is the per-shell source of truth) and eAim*
    // (xrr_set_zoom_state flag-only) — with ONE exception: the KNIFE's
    // eFire/eFire2 melee swings DO relay (proto 48), because a knife never
    // reaches CShootingObject::FireStart (no OnShot → nothing feeds
    // ACTOR_SHOTS) and light-vs-heavy picks different third-person clips;
    // the avatar replays them through its knife's native machine, damage-less
    // (SendHitAllowed gates non-local actors).
    // CMissile::SwitchState additionally relays the held grenade/bolt's
    // eThrowStart/eThrow edges with sub_state = XRR_WSE_SUB_MISSILE — CMissile
    // and CWeapon extend the same base enum, so the sentinel disambiguates the
    // colliding state values (eThrowStart==eFire, eThrow==eReload); the avatar
    // replays them through its missile's native machine, and the projectile
    // spawn stays on PLAYER_GRENADE_THROW (same ordered lane, sent at the
    // release motion-mark — by then the avatar is already mid-swing). Scope
    // is the PLAYER's held item only — mirror-NPC weapon state stays on
    // ALIFE_NPC_STATE_BULK's AI_WEAPON_STATE (separate writer/reader), untouched.
    // Routing mirrors ACTOR_SHOTS: peer→host (host relays to the other peers via
    // relay_reliable_to_others), host→all. Receiver resolves the sender's avatar
    // (resolve_dummy_object) and applies via OnStateSwitch (CXrrPeerAvatar::
    // apply_weapon_edge) — the SAME receive machinery the reload/gl_mode receive
    // fixes installed; only the trigger moved here. RELIABLE + ORDERED is
    // load-bearing: an edge is loss-intolerant (unlike the old absolute deltas),
    // and it shares PLAYER_EQUIPPED's reliable channel (send_up_or_fanout, default
    // GNS lane) so the equip that draws a weapon can't be overtaken by a state
    // edge for it. Payload: u64 sender_netid, u8 S, u8 sub_state, u8 ammo_type,
    // u8 ammo_elapsed(&0xff), u8 set_next_ammoType_on_reload.
    WPN_STATE_EDGE        = 0x9B,

    // --- Level-transition pending notice ---

    // TRANSITION_PENDING — any↔any (reliable, empty payload): a player accepted a
    // level transition; everyone ELSE fades out + input-locks (Lua
    // OnTransitionPending: sleep_fade.ppe + level.disable_input, 15s real-time
    // timeout backstop) for the window between the accept and their own
    // LOAD_LEVEL reload (anim-travel 3s delay + peer→host hop + the host's
    // blocking cross-level autosave). Sent at accept time from the Lua wraps in
    // xrr_patch_common (_G.ChangeLevel for scripted travel; ui_sr_teleport
    // OnMsgOk for manual map-edge accepts), whenever the host accepts a
    // PEER_LEVEL_REQUEST (fires for EVERY accepted request — a harmless
    // duplicate of the Lua-seam notice for peer travel, receivers early-out on
    // transition_fade_on; the only seam for a peer's silent/engine changers),
    // and from on_host_level_change when no earlier seam latched (host silent
    // changers / change_level_now). Host relays a peer's notice to the other
    // peers (route_any_to_any) and fades itself; the accepter keeps its native
    // treatment and never receives its own notice back.
    TRANSITION_PENDING    = 0x9C,

    // --- Mid-game player rename ---

    // PLAYER_NAME_CHANGE — mid-session display-name change. Nickname is the
    // PRIMARY KEY of a peer's persisted identity (XrrPeerDb is keyed on the
    // lowercase nick — loadout/relations/conditions ride on it), so a rename is
    // host-validated and applied atomically: identity re-key (XrrPeerDb::rename)
    // + routing (XrrPlayerManager::PeerInfo.nickname) + display (live
    // CInventoryOwner::ChangeName + CSE m_character_name refresh) + NOTIFY
    // broadcast. Validation is STRICTER than the HELLO join check: it also
    // rejects offline peer_db entries (renaming into one would absorb someone
    // else's persisted identity); a case-only self-rename (alice → Alice) skips
    // the collision check but still runs the full apply. The host applies its
    // own rename directly (no self-send) and broadcasts NOTIFY with its own
    // netid. See docs/plans/xrr_player_rename.md. Leading sub-action u8
    // (XrrNameChangeSub):
    //   0x00 REQUEST  peer → host : str new_name
    //   0x01 NOTIFY   host → all  : u64 netid, str old_name, str new_name
    //   0x02 REJECT   host → one  : u8 reason (XrrNameChangeReason), str attempted_name
    // All reliable. NOTIFY carries old_name so the "X is now Y" notice never
    // races the display refresh; the renamed player itself applies set_nickname
    // and persists xrr_player_name on its own NOTIFY (is_self).
    PLAYER_NAME_CHANGE    = 0x9D,

    // --- Assault-task enemy squad spot ---

    // TASK_ENEMY_SPOT — host → all peers (reliable): the red "Unknown enemy"
    // map spot vanilla assault/smart-control target functors pin on the enemy
    // squad while it is >50 m from the target smart (tasks_assault.script /
    // tasks_smart_control.script — host-only code paths; the peer functor wrap
    // short-circuits before them). Host edge-detects the spot in the functor
    // after-hook (xrr_patch_task_guards) and keepalives every 5 s while shown;
    // peers resolve the anchor via the task-target chain (mirror → squad
    // registry → shadow — mutant squads are NOT in the squad registry, so the
    // shadow path is the common case) and expire the spot 15 s after the last
    // keepalive (covers missed hides, task end, host quit — no explicit
    // cleanup message needed). Payload: u8 show, str task_id; show==1 adds
    // u32 anchor_id (squad commander srv id via resolve_task_marker_anchor)
    // + shadow meta (write_task_shadow_meta: str section, f32 x/y/z,
    // u32 lvid, u16 gvid).
    TASK_ENEMY_SPOT       = 0x9E,

    // --- Mutant-corpse loot (butchering) ---

    // MUTANT_LOOT — host-authoritative virtual mutant-part loot (see
    // docs/plans/xrr_mutant_loot_sync.md). Mutant loot never exists as items in
    // the corpse: vanilla rolls a per-client table lazily at UI open and spawns
    // straight into the looter. This channel extends vanilla's own open-lock
    // (looted=true at open, written back at close) across the wire so the roll
    // happens ONCE, on the host. All reliable. Leading sub-action u8
    // (XrrMutantLootSub):
    //   0x00 REQUEST peer → host : u16 host_id — take the open-lock, roll if uncached
    //   0x01 STATE   host → one  : u16 host_id, u8 verdict (0 ok / 1 nothing /
    //                              2 decayed / 3 in use), pstor loot table iff ok
    //   0x02 CLOSE   peer → host : u16 host_id, u8 more_loot, pstor remaining table
    //   0x03 LOOTED  host → all  : u16 host_id, u8 looted — flag edge (host player
    //                              or host NPC looted, or a close/disconnect
    //                              cleared a transient deny on the peers)
    // Loot tables ride the generic pstor serializer ({[sec]={count=n}}).
    MUTANT_LOOT           = 0x9F,

    // ── Shared ID space, Wave 1 (docs/plans/xrr_shared_id_space.md §3.3.4/§3.3.5) ──
    // Host-leased ID pool: the peer's genuinely-local session mints draw from a
    // pool of IDs the host fresh-minted from its own generator (both-side-safe
    // by construction). All reliable.
    ID_LEASE_GRANT        = 0xA0,  // host → peer: u16 count + count × u16 leased IDs (REFILLS only since proto 63 — the initial grant rides LOAD_LEVEL, which lands before the peer's world exists)
    ID_LEASE_REFILL       = 0xA1,  // peer → host: u16 wanted — pool ran low, mint another batch
    // Generic-statics release channel (closes the §3.3.5 hole: non-creature,
    // non-destroyable spawn-registry objects released host-side had no channel).
    // Payload: u16 count + count × (u16 id, sz section). count=1 live; bulk at
    // join replay. Peer verifies the section fingerprint before releasing.
    STATIC_RELEASED       = 0xA2,

    // ── Shared ID space, Wave 2 Stage 0.5 (xrr_track_b_possession.md §1.3) ──
    // Dead-statics reconciliation: STATIC_RELEASED covers releases from the
    // session onward; releases from BEFORE any co-op session had no channel,
    // leaving the peer's fresh world with ghost statics that squat freed host
    // ids (the deterministic adopt-fallback class). Host → peer at join,
    // first Phase B emit: bitset of the host's LIVE spawn-registry ids.
    // Payload: u32 bit_count + ceil(bit_count/8) bitset bytes (bit index =
    // m_tSpawnID). Peer releases every local non-creature spawn-registry
    // object whose spawn id has no bit — spawn-id matching, so the two alife
    // id spaces are never compared. Reliable, ordered before the world
    // sweeps whose adopts need the freed ids.
    STATIC_LIVE_SET       = 0xA3,

    // ── Shared ID space, Wave 6 stage 5a (xrr_wave6_reparent_verb.md §2.2) ──
    // The world-item FACT channel: one host→all statement per possession fact,
    // split by kind. Replaces WORLD_ITEM_SPAWN / WORLD_ITEM_REMOVE (retired in
    // place at 0x5E/0x5F) — a pickup is a MOVE, not a removal, so the peer
    // re-parents its live entity instead of destroying and re-minting the id.
    // All reliable. JOIN_WORLD_ITEMS (0x12) keeps its own slot — it is a bulk,
    // not a fact — but since stage 6 commit 3 it shares this encoding.
    //
    // ITEM_SPAWN — an item appeared free-standing in the world (alife create /
    //   came online / detached to the ground). Payload: u16 id,
    //   XrrItemSnapshot, u16 parent (0xFFFF = world; container parents arrive
    //   with the stage-5b creation seams), f32 x,y,z, u32 lvid, u16 gvid.
    //   The peer keeps the link-or-spawn fork: an id it already holds PARENTED
    //   is verb-moved (xrr_move_item), not re-minted.
    ITEM_SPAWN            = 0xA4,
    // ITEM_MOVE — an existing item changed parent. Emitted from the ownership
    //   seam (host pickups, loots, puts, sells — the §7.2.1 fix). Payload:
    //   u16 id, u16 new_parent (0xFFFF = world), f32 x,y,z, u32 lvid,
    //   u16 gvid. Peer applies through xrr_move_item only — never a second
    //   parent-writing path.
    ITEM_MOVE             = 0xA5,
    // ITEM_REMOVE — an item left the shared world, WITH the cause
    //   (XrrItemRemoveReason). OFFLINE must never free the id on the peer —
    //   that split is the message's whole reason to exist. RETIRE is targeted
    //   (host → the dropper whose drop could not keep its id). Payload:
    //   u16 id, u8 reason.
    ITEM_REMOVE           = 0xA6,

    // ── Shared ID space, Wave 6 stage 5c ──
    // ITEM_STATE — the fields of an existing item changed on the host. The
    //   host→all mirror image of ITEM_INTENT MUTATE (peer→host): same
    //   InvFieldMask, same ascending-bit payload order, opposite direction.
    //   It is the ONLY per-item host→peer mutation message: before it, a
    //   host-side condition / ammo / uses / upgrade change on an item a peer
    //   mirrors reached that peer only when a whole container happened to be
    //   re-sent. Payload: u16 id, u16 mask, values for the set bits.
    //   SLOT / PLACE are never carried — the avatar's visible loadout belongs
    //   to the equip channel (same rule xrr_mutate_avatar_item follows).
    ITEM_STATE            = 0xA7,

    // ── Container set statements, Wave 6 stage 6 ──
    // CONTAINER_SNAPSHOT — host → peer, reliable, chunked at
    //   XRR_BULK_CHUNK_BYTES: the authoritative full contents of ONE
    //   container-like owner. A SET statement, not a fact stream (§2.4 of the
    //   wave-6 plan): its value is the surplus-release pass — "and nothing
    //   else is in here" — and its id-keyed spawn-before-destroy pairing is
    //   what makes wholesale replacement (a trader restock) safe over recycled
    //   ids. Absorbs CONTAINER_CONTENTS (0x5C), TRADER_STOCK_RESP (0x4E) and
    //   ALIFE_NPC_INVENTORY (0x40). The destructive reconcile runs only on the
    //   reassembled COMPLETE set (FINAL flag).
    //   Per chunk: u8 kind (0=box 1=corpse 2=npc), u8 flags (0x01 FINAL,
    //   0x02 SOLICITED, 0x04 CORRECTIVE, 0x08 TREASURE, 0x10 STOCK — npc
    //   ruck-scope trade stock, selects the old TRADER_STOCK_RESP receive
    //   semantics vs the old ALIFE_NPC_INVENTORY always-queue), u32 cont_id,
    //   u16 count, count × XrrItemSnapshot.
    //   Final-chunk tail: u32 money (corpse+npc), str trade cfg path (npc).
    //   kind=npc: cont_id resolves both the mirror and, for a static all.spawn
    //   trader (never mirror-registered), the trader itself — one shared id.
    CONTAINER_SNAPSHOT    = 0xA8,
    // CONTAINER_OPEN — peer → host, reliable: "I am opening this container,
    //   send me its authoritative contents". Kind survives the collapse
    //   because host prep genuinely differs per arm: box loot generation
    //   (poll-send for content treasures), corpse loot generation (deferred
    //   send), NPC_LOCK-gated trader stock prep + restock defer. Absorbs
    //   CONTAINER_REQUEST (0x5B) and TRADER_STOCK (0x4D).
    //   Payload: u8 kind, u32 cont_id (host-side id).
    CONTAINER_OPEN        = 0xA9,

    // --- Wounded / rescue teammate (docs/plans/xrr_wounded_rescue.md) ---

    // WOUNDED_STATE — reliable, leading u8 sub-action (XrrWoundedSub,
    //   sync/xrr_wounded.h). ENTER/EXIT are any-originator edges
    //   (send_up_or_fanout, host relays to the other peers) carrying the
    //   owner's state transitions; RESCUE_REQUEST/RESULT are directed
    //   (rescuer ↔ owner, host forwards on the addressee netid). The host
    //   join-seeds ENTER edges for currently wounded players in sync_join_all.
    WOUNDED_STATE         = 0xAA,

    // --- Handshake diagnostics ---

    // HELLO_MODS_DIFF — host → rejected peer, reliable, sent right before the
    //   mods-mismatch CloseConnection (which uses linger so this flushes
    //   first): the host's full per-file config manifest (u32 count, then per
    //   file: str name, u32 crc — same layout as the manifest inside HELLO).
    //   The peer diffs it against its own manifest and logs the differing /
    //   missing / extra files, so either machine's log names the culprits.
    //   Pure C++ handler, consumed at receive time (pull_inbound_messages /
    //   drain_lost_connection) — never queued, never gated on game-loaded.
    HELLO_MODS_DIFF       = 0xAB,

    // --- Player-to-player money transfer ---

    // MONEY_TRANSFER — reliable. Sender-authoritative: the sender clamps to its
    //   own balance and deducts BEFORE sending; the host credits its own actor
    //   when it is the target, else relays unchanged to the target peer's
    //   connection (PEER_PUSH routing). A target that left the registry gets
    //   the amount sent back as kind=refund on the sender's own connection —
    //   refunds are terminal (credit back + notice, no further hops).
    //   Payload: u8 kind (XrrMoneyTransferKind), u64 sender_netid (0 = host),
    //   u64 target_netid (0 or host snetid = host), str sender_nick, u32 amount.
    MONEY_TRANSFER        = 0xAC,

    // --- Faction-relations matrix sync ---

    // COMMUNITY_RELATIONS — host → peer, reliable. The c2c matrix
    //   (communities_relations) is runtime-mutable — quests / goodwill thresholds
    //   call set_community_relation over a playthrough — and it feeds every
    //   relation evaluation. A joining peer starts from ltx defaults, so its
    //   crosshair math diverges from host behaviour (host-neutral loners showed
    //   red to a merc peer). Leading sub-action byte:
    //     0 = full snapshot: u8 n, then n×n s32 row-major — sent per peer at
    //         proxy spawn, ahead of RELATION_SYNC on the same reliable stream;
    //     1 = single delta: u8 from, u8 to, s32 value — broadcast from the
    //         RELATION_REGISTRY::SetCommunityRelation hook on host-side change.
    COMMUNITY_RELATIONS   = 0xAD,

    // NPC_COMMUNITY_CHANGE — host → peers, reliable. A host-run stalker's
    //   community changed mid-session (CScriptGameObject::SetCharacterCommunity —
    //   agent-rescue join, story faction swaps). Mirror spawns carry the live
    //   community, but an already-spawned mirror would keep the old faction —
    //   the rescued spy stayed enemy-tinted on every peer. Receiver applies the
    //   swap to its live mirror + the mirror CSE (so a distance-offline
    //   re-online keeps it). Paired host-side with a goodwill re-push for the
    //   NPC (the same scripts set_relation toward the actor in the same breath).
    //   Payload: u16 npc_id, str bare_community.
    NPC_COMMUNITY_CHANGE  = 0xAE,

    // PEER_VAR — small peer-authored key→value store, host-persisted (PeerDb +
    //   sidecar v11) and echoed back at proxy (re)spawn, so per-peer Lua state
    //   survives rejoin and the host's save/load. Same shape both directions:
    //   peer → host = set (empty value deletes), host → peer = restore push,
    //   one message per var. Opaque strings — consumers own key + payload
    //   format (first user: the arena gear deposit record, "arena_deposit").
    //   Payload: str key, str value.
    PEER_VAR              = 0xAF,

    // NPC_FLAGS — host → peers, reliable edge. Facts about one NPC that a mirror
    //   cannot derive, because the schemes producing them never run on it. Both
    //   bits are re-evaluated on the vanilla usability cadence
    //   (xrr_patch_meet.script); the current byte also rides the mirror
    //   spawn-entry tail, so this message only carries the flips.
    //     bit 0 XRR_NPC_TALKABLE — the xr_meet `use` condlist, re-evaluated
    //       against the nearest peer proxy. Peers gate the talk HINT with it;
    //       the F-press is not gated (the NPC_LOCK gate decides per peer, so a
    //       nearest-proxy verdict wrong for a second peer costs only a hint).
    //     bit 1 XRR_NPC_TRADER — the NPC's logic section has a `trade` line.
    //       Vanilla's own trader test reads db.storage[id].section_logic, nil on
    //       a mirror — which left peers seeing faction traders as stalkers.
    //   Payload: u32 npc_host_id, u8 flags.
    NPC_FLAGS             = 0xB0,

    // JOIN_WORLD_SEED — host → joining peer, chunked, reliable, sent
    //   immediately BEFORE LOAD_LEVEL on the same stream: every parentless
    //   runtime-minted world fixture the peer's fresh world build cannot
    //   produce (mod-seeded stashes / anomaly zones / cars / level changers —
    //   the client-create gate refuses the seeder scripts). Peer stashes the
    //   chunks and applies them into its own a-life registry at world-create,
    //   right after the id-lease apply.
    //   Chunk: u16 count + count × entry, where the count field doubles as a
    //   marker: 0xFFFF = per-burst reset, 0xFFFE = RUNTIME DELTA — one fixture
    //   the host created mid-session, applied on arrival instead of stashed
    //   (stashed anyway if the peer has no world yet, i.e. mid-join). Sent to
    //   joining peers too, so it bypasses send_rpc_all's is_ready filter.
    //   Entry: { u16 id, u16 spawn_len + Spawn_Write blob,
    //            u16 update_len + UPDATE_Write blob,
    //            u8 has_se_blob [+ u16 len + bytes] }.
    //   The trailing se_object blob carries the Lua-side per-object state
    //   (se_save_var keys) the engine packets cannot see.
    //   spawn_len == 0 marks a BLOB-ONLY entry (update_len 0 too): no entity to
    //   create, just se_object state for an id the peer's own world build
    //   produced — an all.spawn static a mod hung state on. A real entry always
    //   carries an M_SPAWN packet, so the zero is unambiguous.
    //   0xFFFD = se_object MUTATION batch — the same store changing AFTER
    //   creation, which the one-shot blob rider cannot voice. Payload:
    //   u16 count, then count × { u16 id, sz section, blob field }; no CSE
    //   packets. Apply is REPLACE (se_object[id] nil'd first), so a key the
    //   host deleted dies on the peer; has_se_blob == 0 means the host's table
    //   is now empty. Section is the recycled-id fingerprint for the peer's
    //   pending queue. Sharing this slot's reliable ordered stream is the
    //   point: a mutation can never overtake the creation it mutates.
    //   Design: docs/plans/xrr_static_world_seed.md + xrr_runtime_world_seed.md
    //   + xrr_se_object_mutation.md.
    JOIN_WORLD_SEED       = 0xB1,

    // WORLD_USE_INTENT — peer → host, reliable, NEVER relayed. "I used world
    //   object X, run the world-half consequences." One envelope for every
    //   use-verb: the verb is a namespaced string ("hf:workshop_stash",
    //   "modname:verb") resolved against the host-side observer registry in
    //   xrr_use_intent.script — no central verb table; a verb exists once a
    //   patch registers it, and an unknown verb (mod absent host-side) is
    //   dropped loudly naming the verb. The reader resolves the sender
    //   connection → peer netid and hands it to the handler. There is NO
    //   response message — consequences land in replicated state (se_object
    //   mutation voice, online delta, ENTITY_RELEASED, container snapshot)
    //   and the requester polls its own local copy. Whether the fixture must
    //   be online is a per-verb concern, not checked at dispatch.
    //   Design: docs/plans/xrr_peer_use_intent_seam.md.
    //   Payload: str verb, u32 obj_id, u8 state, str args ("" for most
    //   verbs; args encoding is owned by the registering patch).
    WORLD_USE_INTENT      = 0xB2,

    // ZONE_STATE — host → peers, reliable. Every machine used to run its own
    //   CCustomZone state machine, so co-located players saw the same anomaly
    //   fire at different times and a mod's zone toggle never left the machine
    //   that ran it. Vanilla MP already solved this: state is GENERATED only
    //   under OnServer() (CustomZone.cpp SwitchZoneState) and ASSIGNED only in
    //   OnStateSwitch, reached through OnEvent(GE_ZONE_STATE_CHANGE) — a client's
    //   own machine keeps running but changes nothing. Both Anomaly machines run
    //   a local server, so xrr_zone_state_is_remote() re-imposes the client half
    //   on a peer and this message carries the stream the vanilla relay carried.
    //   Applied through that same OnEvent door: no Lua in the path.
    //   Carries the whole EZoneState (0..4, CustomZone.h), not an enabled bit —
    //   enabled-ness is derived, and full state makes blowouts coincide instead
    //   of converging a cycle later. section_crc is the recycled-id fingerprint
    //   for the peer's cache of states that arrive before their zone spawns.
    //   Join bulk and runtime delta share one shape (the bulk is JoinBulkChunker's
    //   [count][entries] framing), so one reader parses both. Peers never send it.
    //   Payload: u16 n, then n × { u16 id, u8 state, u32 section_crc }.
    //   Design: docs/plans/xrr_dyn_anomaly_seed_migration.md §12.
    ZONE_STATE            = 0xB3,

    // MCM_AUTHORITY — host → peer, reliable. The HELLO fingerprint proves the
    //   two installs ship the same LTX content; it says nothing about runtime
    //   MCM state, so two machines could run the same mods with different
    //   world-affecting settings (DAO anomaly density is the recorded case) and
    //   silently simulate different worlds. This carries the host's values for
    //   the DECLARED authored set (xrr_mcm_authority.script) so a peer's MCM
    //   reads answer with the host's numbers. It is an overlay, never a write:
    //   the peer's own axr_options.ltx is untouched for the whole session.
    //   Sub-action byte first, so one slot serves the whole domain:
    //     0x00 SNAPSHOT — full replace of the peer overlay (join)
    //     0x01 DELTA    — upsert (host Apply / late declaration)
    //     0x02 REMOVE   — un-declare; the peer reverts those keys to its own
    //   Payload: u8 sub, u16 count, then count × entry, where an entry is
    //   { str path, u8 tag, value } for SNAPSHOT/DELTA and a bare str path for
    //   REMOVE. tag 0 = bool (u8), 1 = number (f64 — MCM values are Lua
    //   doubles and mods compare them literally), 2 = string (str).
    //   The SNAPSHOT rides the HELLO-accept path, BEFORE the Lua
    //   OnPlayerConnected that leads to SHOW_START, and is drained by
    //   dispatch_pending_join (is_join_flow_msg) — so it lands in the peer's
    //   C++ while it is still at the menu, before the join's fresh Lua VM
    //   exists and before any mod's module-load-time read.
    //   Design: docs/plans/xrr_mcm_host_authority.md.
    MCM_AUTHORITY         = 0xB4,

    // PEER_PSTOR — the peer-own-pstor channel (actor-pstor ownership design
    //   §5, docs/plans/xrr_actor_pstor_ownership.md). A peer's own non-essential
    //   save_var(db.actor, …) writes persist host-side in PeerDb (sidecar v12)
    //   and are echoed back in Phase A right after JOIN_ACTOR_PSTOR, so the
    //   peer's per-player state survives rejoin without a savegame. Values are
    //   opaque PSTOR-codec bytes; the host stores, never interprets.
    //   Sub-action byte first, one slot for the whole domain:
    //     0x00 DELTA    peer → host: u16 count × { str key, u16 len, bytes };
    //                   len == 0 deletes the key. 5 s diff reporter + forced
    //                   flush on clean leave / level-transition start.
    //     0x01 RESTORE  host → peer: same framing, full bucket, chunked; a
    //                   count==0 terminator chunk arms the peer's reporter
    //                   (§5.6 — never report before the baseline is seeded).
    //   The same slot carries the stage-2 m_data surrogate (§7) — one opaque
    //   blob, not a key set, so it gets its own framing:
    //     0x02 MDATA    peer → host: u32 len + one depth-8 PSTOR_TABLE, the
    //                   manifest-filtered m_data harvested by firing the
    //                   save_state registry at clean leave / transition start.
    //                   No periodic — that fire costs 51–70 ms and scales with
    //                   online-NPC count (stage-0 results §5).
    //     0x03 MDATA_RESTORE  host → peer: same framing, sent in Phase A even
    //                   when the peer has no blob (len == 0), because landing
    //                   it is what arms the peer's harvest — same role the
    //                   RESTORE terminator plays for the key bucket.
    PEER_PSTOR            = 0xB5,

    // NPC_EDGE_BATCH — host → all peers, reliable (audit item 11). Belongs with
    //   the AI/NPC-sync section above (ALIFE_NPC_STATE_BULK / MONSTER_CONTROL_EDGE /
    //   STALKER_PLANNER_EDGE / ALIFE_NPC_WEAPON_CHANGE) but lives here: every entry
    //   in this enum carries an explicit hex value, so inserting into that section
    //   would force renumbering every later entry — forbidden. Appended at the tail
    //   instead.
    //   Per-tick coalescing wrapper for the three reliable per-NPC edge families:
    //   under load a busy tick could fire dozens of individual MONSTER_CONTROL_EDGE /
    //   STALKER_PLANNER_EDGE / ALIFE_NPC_WEAPON_CHANGE sends, each its own reliable
    //   GNS message; this batches a tick's worth into one send (XrrAiBroadcast::
    //   queue_edge / flush_edges). Sender/reader unwrap it back into the exact same
    //   per-type payloads — no change to those three messages' own wire shape.
    //   Payload: u16 entry_count, then entry_count × { u8 inner_type (raw
    //   XrrMsgType byte, one of the three above), u16 payload_len, payload_len
    //   bytes — the named message's own payload, verbatim, no inner type byte }.
    NPC_EDGE_BATCH        = 0xB6,

    // PEER_PROGRESS_DELTA — host → one peer, reliable. Rank/reputation the
    //   engine cascades granted this peer's PROXY since the last forward:
    //   per-hit ATTACK rep, per-kill KILL rep + rank_kill_points (which lands
    //   on the victim's NEXT update tick — no per-event hook can catch it),
    //   fight-help rep. The peer applies the delta via vanilla
    //   game_statistics.increment_rank/reputation and echoes the new total
    //   back through PEER_PROGRESS, which resets the host baseline.
    //   Belongs with PEER_PROGRESS (0x80) but lives at the tail — explicit hex
    //   values above forbid mid-enum insertion (see NPC_EDGE_BATCH).
    //   Payload: s32 rank_delta, s32 rep_delta.
    PEER_PROGRESS_DELTA   = 0xB7,

    // --- Radio (Zone FM channel clock) ---
    // RADIO_CHANNEL_STATE — host → all peers, reliable. One transition of a
    //   ui_pda_radio_tab channel clock. The PDA tab and the world speakers read
    //   the same index, so steering it syncs both without decoupling them.
    //   Keyed by FILENAME: the HELLO fingerprint covers pSettings, not sound
    //   files, so a peer's listing may differ — an unknown name is ignored.
    //   Payload: u8 channel (1-based), u8 kind (0 = track, 1 = ident/session),
    //            str name (file stem, no extension).
    RADIO_CHANNEL_STATE   = 0xB8,

    // --- Time authority ---
    // TIME_ADVANCE_REQUEST — peer → host, reliable. Forward a peer action's
    //   time cost to the shared clock (the change_game_time chokepoint no-ops
    //   peer-local jumps); host validates + debounces, TIME_SYNC carries the
    //   result back. Belongs with SLEEP_REQUEST (0x79) but lives at the tail.
    //   Payload: u16 minutes, u8 reason (XrrTimeAdvanceReason).
    TIME_ADVANCE_REQUEST  = 0xB9,

    // --- World m_data mirror ---
    // WORLD_MDATA — host → peer(s), reliable. One manifest key of the host's
    //   world m_data (docs/plans/xrr_peer_nearby_stash_reads.md §6). A peer never
    //   saves, so vanilla's load_state never populates its m_data and every
    //   world-registry mod reads an empty table. The host re-encodes one manifest
    //   key per 5 s and ships it only when the bytes changed; a joining peer gets
    //   every key in Phase A. Not a PEER_PSTOR sub-action — that channel is
    //   peer-authored, per-peer and host-persisted, this one is host-authored
    //   world state broadcast to everyone.
    //   Belongs with the World / environment section but lives at the tail:
    //   explicit hex values forbid mid-enum insertion (see NPC_EDGE_BATCH).
    //   Payload: str key, u32 len, len bytes of PSTOR-encoded value.
    //   len == 0 = key absent host-side → the peer nils it.
    WORLD_MDATA           = 0xBA,
};

// Reason byte for TIME_ADVANCE_REQUEST — debounce key + log tag.
enum XrrTimeAdvanceReason : u8
{
    XRR_TIME_ADV_FAST_TRAVEL = 0x01,
    XRR_TIME_ADV_WAIT_ITEM   = 0x02,  // Wait.script books (GAMMA) — xrr_patch_wait
};

// Sanity bound on a forwarded advance, checked on both ends. Generous on
// purpose: a travel mod's own coefficients decide the real cost, so this only
// has to catch a garbage caller, never a legitimately long trip.
constexpr u16 XRR_TIME_ADV_MAX_MIN = 43200;   // 30 days

// Sub-action byte for PEER_PSTOR.
enum XrrPeerPstorSub : u8
{
    XRR_PSTOR_DELTA         = 0x00,
    XRR_PSTOR_RESTORE       = 0x01,
    XRR_PSTOR_MDATA         = 0x02,
    XRR_PSTOR_MDATA_RESTORE = 0x03,
};

// Sub-action byte for MCM_AUTHORITY.
enum XrrMcmAuthoritySub : u8
{
    XRR_MCM_SNAPSHOT = 0x00,
    XRR_MCM_DELTA    = 0x01,
    XRR_MCM_REMOVE   = 0x02,
};

// Value tag inside an MCM_AUTHORITY entry. MCM values are never tables, so the
// three scalar kinds are the whole vocabulary (deliberately smaller than the
// pstor serializer's).
enum XrrMcmValueTag : u8
{
    XRR_MCM_TAG_BOOL   = 0,
    XRR_MCM_TAG_NUMBER = 1,
    XRR_MCM_TAG_STRING = 2,
};

// Reason byte for ITEM_REMOVE.
enum XrrItemRemoveReason : u8
{
    XRR_ITEM_REMOVE_DESTROY = 0,  // entity genuinely destroyed → peer releases its copy
    XRR_ITEM_REMOVE_OFFLINE = 1,  // switched offline by distance → peer keeps entity AND id
    XRR_ITEM_REMOVE_RETIRE  = 2,  // dropper's local copy is a phantom (drop id not preserved)
    // CONSUME (stage 8a) — DESTROY plus the authority to reach an item in the
    // OWNER'S OWN hands, the one holder DESTROY deliberately refuses (duty 7).
    // The host's quest machinery consumes turn-in items wherever they are, and
    // under shared ids "wherever" includes a peer's own inventory. Emitted only
    // for an AVATAR-held item inside the host's self-closing quest-consume
    // window — see xrr_arm_quest_consume_window.
    XRR_ITEM_REMOVE_CONSUME = 3,
};

// ITEM_MOVE destination sentinel (stage 5b): "the destination is YOU". A gift
// recipient cannot resolve its own avatar's host id — avatars are host-side
// entities with no local mirror of oneself — so the host rewrites the
// destination per-recipient, the way vanilla MP flags a spawn
// M_SPAWN_OBJECT_ASPLAYER for exactly one client. The receiving verb maps it
// to the local actor (the deliberate duty-7 carve-out) and sets flCanSave
// TRUE: the peer's own inventory is peer-authoritative and must persist.
// 0xFFFF stays "the world".
static constexpr u16 XRR_ITEM_DEST_SELF = 0xFFFE;

// Parent/destination sentinel (stage 6, §2.2b): "the HOST's actor". `0` is a
// RELATIVE id — it names "this machine's actor" on every machine (AC_ID = 0 by
// engine spawn order) — so a bare 0 on the wire is ambiguous by construction:
// a host naming its own actor and a peer reading its own actor produce the
// same number. It bit twice (the §7.14 gift-to-host swallow, the device_pda
// id collisions). The host substitutes this sentinel wherever it names its own
// actor as a parent or destination; peers resolve it through the dummy
// registry they already have (the host player registers there at host id 0).
// A raw 0 arriving on the wire is now a bug, and readers say so.
static constexpr u16 XRR_PARENT_HOST_ACTOR = 0xFFFD;

// Op byte for ITEM_INTENT (0x37). Ops 0-2 are the peer's reports about its own
// inventory (PeerDb half); 3+ are action verbs whose entity half the host
// performs. Payloads per op are documented at the enum entry.
enum XrrItemIntentOp : u8
{
    XRR_INTENT_ADD          = 0,
    XRR_INTENT_REMOVE       = 1,
    XRR_INTENT_MUTATE       = 2,
    XRR_INTENT_TAKE_GROUND  = 3,   // was PLAYER_ITEM_PICKUP
    XRR_INTENT_DROP         = 4,   // was PLAYER_ITEM_DROP
    XRR_INTENT_TAKE         = 5,   // was CONTAINER_DELTA action 0
    XRR_INTENT_PUT          = 6,   // was CONTAINER_DELTA action 1
    XRR_INTENT_DETACH_ADDON = 7,   // was CONTAINER_DELTA action 2
    XRR_INTENT_UNLOAD       = 8,   // was CONTAINER_DELTA action 3
    XRR_INTENT_BUY          = 9,   // was TRADER_BUY
    XRR_INTENT_SELL         = 10,  // was TRADER_SELL
    XRR_INTENT_GIVE         = 11,  // was PEER_GIVE_ITEM (host relays to recipient)
    XRR_INTENT_DISASSEMBLE  = 12,  // stage-6 commit 4c (§5/B): container-item disassembly
};

// Kind byte for MONEY_TRANSFER.
enum XrrMoneyTransferKind : u8
{
    XRR_MONEY_SEND   = 0x00,  // sender → host (→ target)
    XRR_MONEY_REFUND = 0x01,  // host → original sender: target unreachable, credit back
};

// Sub-action byte for PLAYER_NAME_CHANGE.
enum XrrNameChangeSub : u8
{
    XRR_NAME_REQUEST = 0x00,  // peer → host
    XRR_NAME_NOTIFY  = 0x01,  // host → all
    XRR_NAME_REJECT  = 0x02,  // host → requester
};

// LOAD_LEVEL's role byte, written straight after `faction` and always present
// (the inventory block that follows is optional). Widened from a plain
// authoritative-replace bool at proto 62 so a save load can say which of its TWO
// LOAD_LEVELs this is: the reader used to have to infer that from "auth was set
// but no bundle followed", which is exactly the kind of guess a message should
// not require.
enum XrrLoadKind : u8
{
    // Ordinary transition. Bundle present only on a same-level change; the
    // peer's restore is ADDITIVE (it keeps what the engine carried over).
    XRR_LOAD_TRANSITION = 0,

    // Save load, carrying the gear bundle. Authoritative: the bundle IS the
    // loaded save's complete inventory, so the peer drops anything not in it.
    // Also routes the peer to its fresh-rejoin path (handle_load_level's
    // fresh_rejoin) rather than an engine ChangeLevel.
    XRR_LOAD_SAVE_LOAD = 1,

    // Save load, first of two: "leave your world now, the bundle follows".
    // Carries no inventory block. It exists because the bundle cannot be minted
    // until the host's target world is loaded (its ids come from that world's
    // generator), and waiting for that left the peer playing a world the host
    // had already discarded for the length of its own load. Same fresh-rejoin
    // routing as SAVE_LOAD; the bundle arrives on a following SAVE_LOAD while
    // the peer is already rebuilding.
    XRR_LOAD_SAVE_LOAD_DETACH = 2,
};

// Read a LOAD_LEVEL's XrrLoadKind without consuming the message. `raw` is the
// whole frame including the leading XrrMsgType byte. False when the payload
// ends before the kind field. Needed by the peer's boot-in-flight defer, which
// has to route the message before any handler parses it.
bool xrr_peek_load_level_kind(const xr_vector<u8>& raw, u8& out_kind);

// REJECT reason codes (cross into Lua as plain numbers — keep in step with the
// REJECT_REASON_STR table in xrr_net_client.script).
enum XrrNameChangeReason : u8
{
    XRR_NAME_TAKEN_ACTIVE  = 0,  // an active peer already uses the name
    XRR_NAME_TAKEN_HOST    = 1,  // the host uses the name
    XRR_NAME_TAKEN_OFFLINE = 2,  // an offline peer_db entry owns the name
    XRR_NAME_INVALID       = 3,  // empty after sanitize
    XRR_NAME_OK            = 0xFF,  // internal: validation passed (never on the wire)
};

// Sub-action byte for MUTANT_LOOT.
enum XrrMutantLootSub : u8
{
    XRR_MLOOT_REQUEST = 0x00,  // peer → host
    XRR_MLOOT_STATE   = 0x01,  // host → requesting peer
    XRR_MLOOT_CLOSE   = 0x02,  // peer → host
    XRR_MLOOT_LOOTED  = 0x03,  // host → all peers
};

// Reason byte on ITEM_INTENT REMOVE (Wave 2 Stage 1, §1.5). Telemetry +
// settlement input: the host's decision to destroy the avatar-held entity is
// taken from the entity's PARENT (still this peer's avatar → destroy), not
// from this byte — a channel that already re-homed the entity (Stage 2-4
// transfers) leaves it parented elsewhere, so the same test stops destroying
// with no edit. The byte names WHY the peer's copy went away.
enum XrrInvRemoveReason : u8
{
    XRR_INV_RM_CONSUMED    = 0,  // eatable husk / addon absorbed into a weapon
    XRR_INV_RM_DEPLETED    = 1,  // emptied ammo box, degraded-to-zero, alife release
    XRR_INV_RM_TRANSFERRED = 2,  // moved to another owner (drop / container / trade / gift)
};

// Field-mask bits for ITEM_INTENT MUTATE payload.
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
    INV_F_AMMO_TYPE      = 0x0100,  // u8  — CWeapon::m_ammoType (loaded ammo index)
    INV_F_SE_DATA        = 0x0200,  // flag-gated se_object blob (parts/…); deferred
                                    // resync after a discrete condition write — see
                                    // xrr_tick_pending_parts_resync. Read LAST.
    INV_F_GL_GRENADES    = 0x0400,  // u8  — underbarrel GL packed byte (type<<6 | count).
                                    // Read immediately after AMMO_TYPE and BEFORE the
                                    // variable-length SE_DATA blob, despite the higher
                                    // bit value — no message ever combines GL + SE_DATA.
};

// Action codes for MONSTER_CONTROL_EDGE (the `action` byte).  Only JUMP_BEGIN,
// ROT_JUMP_BEGIN and FAKE_DEATH_BEGIN carry a meaningful `arg`; the rest send arg=0.
enum MonsterControlEdge : u8
{
    MCE_JUMP_BEGIN       = 0,  // arg = entry_state (cur<<4)|prev (EStateAnimJump)
    MCE_JUMP_GROUND      = 1,  // arg unused
    MCE_JUMP_END         = 2,  // arg unused
    MCE_ROT_JUMP_BEGIN   = 3,  // arg = flags: bit0 right, bit1 eStopAtOnce, bit2 eRotateOnce
    MCE_ROT_JUMP_END     = 4,  // arg unused
    MCE_PSY_HIT_BEGIN    = 5,  // arg unused
    MCE_PSY_HIT_END      = 6,  // arg unused
    MCE_THREATEN_BEGIN   = 7,  // arg unused
    MCE_THREATEN_END     = 8,  // arg unused
    MCE_FAKE_DEATH_BEGIN = 9,  // arg = zombie anim_triple_death variant index (0..3)
    MCE_FAKE_DEATH_END   = 10, // arg unused
};

// Delta-mask bits for ALIFE_NPC_STATE_BULK entries.
// Only fields whose bit is set are present in the wire payload after (host_id, mask).
enum AiStateMask : u16
{
    AI_POS          = 0x0001,  // position changed > threshold
    AI_YAW          = 0x0002,  // body (model) yaw changed
    AI_AIM          = 0x0004,  // torso yaw or pitch changed
    AI_HEALTH       = 0x0008,  // health changed
    AI_FLAGS        = 0x0010,  // body_state_flags / active_slot / velocity_tier changed.
                               // PLAYER_STATE extends this slice with a trailing u32 mstate
                               // (full actor Moving() bitfield) consumed by the proxy's ported
                               // g_SetAnimation body driver. NPC bulk's AI_FLAGS slice is
                               // unchanged (3 bytes) — separate writer/reader.
    AI_TORCH         = 0x0020, // stalker-only: NPC head-torch on/off (u8 0/1). Reuses the
                               // freed AI_DEAD bit. NPCs have no default torch — sr_light
                               // CREATES device_torch on them at night, so the join inventory
                               // snapshot can't carry it; this delta channel does. Peer drives
                               // MirrorRegistry::ensure_torch/release_torch (Slot + enable(true)
                               // + Switch) so the dynamic-light cone is bone-positioned.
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
    PLAYER_SHOTS     = 0x1000, // RETIRED 2026-05-29 — kept reserved (do not reuse the bit).
                               // Was the sampled shots-fired delta on PLAYER_STATE / NPC bulk.
                               // ALL bullet fire (player + NPC) now uses the reliable per-shell
                               // ACTOR_SHOTS / NPC_SHOTS commands. Neither stream sets this bit.
    PLAYER_VEL       = 0x2000, // player-specific: peer's commanded acceleration (NET_SavedAccel,
                               // Fvector f32×3 — wire field name kept for legacy; semantic is accel)
    PLAYER_PHYS      = 0x4000, // player-specific: SPHNetState slice for the predicted-state
                               // pipeline — linear_vel (f32×3) + quaternion (f32×4).  Consumed
                               // by CXrrPeerAvatar::apply_player_state's net_update_A (CActorMP's
                               // native NET_A/CrPr pipeline), which sources SPHNetState.position
                               // from AI_POS and collapses previous_position onto it.
    AI_AIM_TARGET    = 0x8000, // stalker-only: u16 host_id of CSightAction target object
                               // (sentinel 0xFFFF = clear).  Sent on edge only (target
                               // changed or cleared).  Peer overrides head yaw/pitch
                               // per frame via sight().SetPointLookAngles against the
                               // target's live position.  Body yaw stays under wire-angle
                               // control; only head/aim is overridden.
};

// AI_AIM_TARGET sentinel: the aim target is the RECEIVING peer's own avatar.
// A peer has no local object for its own proxy (the join bulk skips it — no
// mirror of yourself — and it is never in the local dummy registry), so the raw
// proxy host id is unresolvable exactly when an NPC aims at that peer, and the
// mirror fell back to bulk-rate wire angles instead of per-frame tracking
// (doc-100 §9.3.1a). The host substitutes this value per receiver in the bulk
// writer; xrr_resolve_aim_target maps it to the local Actor(). Older peers that
// don't know the sentinel fail resolve and keep the previous wire-angle
// fallback, so the change is degradation-safe. 0xFFFF stays "no object target".
constexpr u16 XRR_AIM_TARGET_SELF = 0xFFFE;

struct XrrRawMessage
{
    HSteamNetConnection     sender;
    xr_vector<u8>           data;
    u32                     recv_ms = 0;    // GetTickCount() at enqueue (poll thread)
};

// Real milliseconds the message currently being dispatched spent waiting in the
// inbound queue. Main-thread only, meaningful inside a handler; 0 for a
// synthesised dispatch that never sat in the queue (HELLO). Lets a handler
// carrying an absolute host-side timestamp credit the sender's clock for the
// wait instead of applying a value that went stale in the backlog.
u32 xrr_msg_queue_wait_ms();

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
    // Drop every queued (and budget-deferred) message of one type. Used to
    // discard level-scoped requests (PEER_LEVEL_REQUEST) that a host transition
    // made stale but that survived the load in the inbound queue.
    void purge_type(XrrMsgType type);
    u32  queue_size() const { std::lock_guard<std::mutex> lk(m_mutex); return (u32)m_queue.size() + (u32)m_deferred.size(); }

    // Called from dispatch_pending — exposed for XrrNetManager to call directly for HELLO
    void dispatch_one(lua_State* L, HSteamNetConnection sender, const xr_vector<u8>& raw,
                      u32 recv_ms = 0);

    // Outbound helpers — called from XrrNetManager RPC methods.
    // The reliable pair returns whether GNS accepted the message. A failed
    // reliable send is a DROP, not a retry, so an edge-triggered sender (one
    // that records "peers have this now" and then stays quiet) must be able to
    // re-arm instead of trusting its own bookkeeping. Callers that have nothing
    // to re-arm ignore the result, as they always have.
    static bool send_reliable(HSteamNetConnection conn, XrrMsgType type,
                              const xr_vector<u8>& payload);
    // Unreliable single-connection send — per-peer counterpart to send_reliable,
    // used by the per-peer AI bulk broadcast.
    static void send_unreliable(HSteamNetConnection conn, XrrMsgType type,
                                const xr_vector<u8>& payload);
    // False if ANY recipient's send failed — a partial fanout is a failure for
    // re-arming purposes, and re-sending to a peer that already got it is a
    // no-op for every idempotent channel.
    static bool broadcast_reliable(const xr_vector<HSteamNetConnection>& peers,
                                   XrrMsgType type, const xr_vector<u8>& payload);
    static void broadcast_unreliable(const xr_vector<HSteamNetConnection>& peers,
                                     XrrMsgType type, const xr_vector<u8>& payload);

private:
    // Shared body of send_reliable and the broadcast fan-out: the invalid-conn
    // check, the stats record, the send, and the drop-never-retry failure log.
    // Takes the framed packet so the fan-out still builds it once.
    static bool send_reliable_pkt(HSteamNetConnection conn, XrrMsgType type,
                                  const xr_vector<u8>& pkt, u32 payload_bytes);

    mutable std::mutex          m_mutex;
    std::queue<XrrRawMessage>   m_queue;
    // Guarded by m_mutex. Armed by enqueue() when a join-flow-candidate type
    // lands; lets dispatch_pending_join early-out in steady state instead of
    // re-splicing the whole queue every frame (plan 81 W8).
    bool                        m_join_flow_pending{ false };

    // Guarded by m_mutex. A world-gated candidate (STATIC_LIVE_SET) is parked
    // in m_queue waiting for ai().get_alife(). Kept separate from
    // m_join_flow_pending so the parked message re-arms only a cheap world
    // check per frame, not the full swap-and-resplice, during the peer's
    // world-build window (plan 83 item 4).
    bool                        m_world_gated_pending{ false };

    // Messages deferred from previous frame's budget-limited dispatch.
    xr_vector<XrrRawMessage>    m_deferred;
};
