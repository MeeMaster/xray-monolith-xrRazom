#pragma once
#include "xrCore/_vector3d.h"          // Fvector
#include "xrCore/_stl_extensions.h"     // xr_string, xr_vector
#include <functional>
#include <unordered_map>
#include <unordered_set>

class CAI_Stalker;
class CInventoryOwner;
class CObject;
class CALifeSimulator;
struct XrrWriter;
struct XrrReader;

// ── Pending-action queue entries ─────────────────────────────────────────────
// All previously private nested types of XrrNetManager. Lifted to namespace
// scope here so external TUs (xrr_rpc_alife.cpp, xrr_rpc_player_sync.cpp)
// that push entries can name them without `XrrNetManager::` qualification.

struct MirrorWeapon {
    xr_string section;
    u16       item_id{ 0 };
    u8        slot{ 0 };
    u8        addon_state{ 0 };  // m_flagsAddOnState bitfield (scope/silencer/GL)
};

struct MirrorTorch {
    xr_string section;
    u16       item_id{ u16(-1) };
    bool      on{ false };
};

// Tracks a single host-driven cosmetic prop attached to a mirror NPC via
// state_mgr_animation's {a="<section>"} directive (guitar_a, harmonica_a,
// vodka, hand_radio).  Attached as a pure-visual script_attachment on the peer
// (no alife entity); removed when host sends the matching {d="<section>"}.
// Single slot per mirror — re-attaching a different section replaces it.
struct MirrorProp {
    xr_string section;
};

struct PendingSlotActivate {
    u16  client_id{ 0 };
    bool spawned{ false };     // the avatar bolt mint has already run for this arm
    u32  deadline_ms{ 0 };
};

// An ALIFE_NPC_WEAPON_CHANGE can outrun the mirror it targets: ALIFE_ONLINE_BULK
// only *queues* the spawn, so neither the registry entry (added in
// drain_pending_mirror_spawns) nor the CObject (online in the setup pass) exists
// for several ticks. Changes dispatched in that window are held here until both
// are ready. Latest wins. No deadline: the change is sent once; the entry is
// dropped by cancel_pending_arm on the offline/release edges instead.
struct PendingWeaponChange {
    u16       id{ 0 };
    u8        slot{ 0 };
    xr_string section;
};

struct PendingTorchSwitch {
    u16  client_id{ 0 };
    bool on{ false };
    u32  deadline_ms{ 0 };
};

// The spawn record for one mirrorable entity — the payload ALIFE_ENTITY_ONLINE
// carries once and ALIFE_ONLINE_BULK carries per entry, and the queue entry the
// peer holds until it can mint the mirror. One struct for both, so the host's
// two senders and the peer's reader cannot drift: writer and reader sit next to
// each other in xrr_mirror_registry.cpp.
struct PendingMirrorSpawn {
    u32       host_id{ 0 };
    xr_string section;
    Fvector   pos{ 0.f, 0.f, 0.f };
    float     yaw{ 0.f };           // body yaw, rotateY convention (same as the AI bulk's AI_YAW)
    u16       gvid{ 0 };
    u32       lvid{ 0 };
    u8        alive{ 0 };
    xr_string weap_sec;
    u8        weap_slot{ 0 };
    xr_string visual;
    xr_string char_name;
    // Raw MonsterSpace enum values, read as-is by the spawn apply. Defaulted to
    // the neutral pose rather than to zero, because zero is eBodyStateCrouch /
    // eMentalStateDanger / eMovementTypeWalk — a record that simply omits them
    // would otherwise mint a crouching, alarmed, walking mirror.
    u8        body_state{ 1 };     // eBodyStateStand
    u8        mental_state{ 1 };   // eMentalStateFree
    u8        movement_type{ 2 };  // eMovementTypeStand
    u8        flags{ 0 };
    u8        planner_state{ 0 };
    u8        invulnerable{ 0 };
    u64       owner_netid{ 0 };     // player dummy netid (planner_state 254 only; 0 for NPCs/monsters)
    xr_string community;            // live community for stalker NPCs ("" elsewhere)
    u8        npc_flags{ 1 };       // initial XrrNpcFlag byte (see xrr_npc_lock.h)

    // write() derives the trailing npc_flags byte from host_id rather than
    // reading the member — see the note beside it. read() fills the member.
    void write(XrrWriter& w) const;
    bool read(XrrReader& rd);       // false when the reader ran dry mid-record
};

// No deadline: the entry waits on net_Find for as long as it takes (a join
// frame can stall for seconds). Bounded instead by invalidation — both despawn
// edges call drop_pending_setup, begin_level_teardown bulk-clears, and
// push_mirror_setup keeps one entry per client_id (newest wins).
// This queue is part of has_pending_spawns(), i.e. the join load-hold
// predicate: a waiting entry keeps the load screen up. Deliberate — the only
// writer is the in-process spawn pipeline (switch_online precedes every push),
// and holding beats handing the player a half-spawned world.
struct PendingMirrorSetup {
    u16       client_id{ 0 };
    u8        weap_slot{ 0 };
    xr_string weap_sec;
    u8        body_state{ 1 };     // eBodyStateStand — see PendingMirrorSpawn
    u8        mental_state{ 1 };   // eMentalStateFree
    u8        movement_type{ 2 };  // eMovementTypeStand
    u8        flags{ 0 };
    u8        planner_state{ 0 };
    u8        invulnerable{ 0 };
    u8        alive{ 1 };           // 0 = corpse-on-join: ragdoll the mirror after setup
    u64       netid{ 0 };           // player dummy netid (planner_state 254 only)
};

// Deferred PLAYER_EQUIPPED for a player dummy whose CObject isn't online yet.
// Keyed by sender netid because the player_dummy mapping (netid→client_id) may
// not exist when PLAYER_EQUIPPED is dispatched (same-tick as ALIFE_ONLINE_BULK).
// Carries the FULL snapshot: after a level transition the spawn-time visual is
// the naked default, so dropping visual/weapon/slot here left the avatar
// unarmored until the sender's next live equip change.
struct DeferredPlayerEquipped {
    xr_string visual;
    xr_string weapon_sec;
    u8        active_slot{ 0 };
    xr_string torch_sec;
    u8        torch_on{ 0 };
    xr_string detector_sec;
    u8        addon_state{ 0 };
    u8        fire_mode{ 0 };
    u8        gl_mode{ 0 };
    u16       weapon_item_id{ u16(-1) };   // stage 5c — 0xFFFF = unknown
    u16       outfit_item_id{ u16(-1) };   // 0xFFFF = slot empty
    u16       helmet_item_id{ u16(-1) };
};

struct PendingPeerGrenade {
    xr_string section;
    Fvector   pos;                  // computed throw origin from mirror stalker
    Fvector   vel;                  // computed throw velocity
    u32       lvid;
    u16       gvid;
    u16       entity_id{ 0 };       // 0 = not spawned yet
    u16       initiator_id{ u16(-1) };  // mirror stalker (proxy/NPC) — gates explosion damage
    u32       host_grenade_id{ 0 };    // host-canonical id, 0 = no mapping (own throw on host)
    u32       deadline_ms{ 0 };
};

// ── MirrorRegistry ──────────────────────────────────────────────────────────
// Peer-side state for mirror NPCs: registration, lookup, weapon/torch/detector
// sub-state, edge-detection caches, and per-tick deferred-action queues.
//
// xrr_is_mirror_npc() (engine bridge) queries is_mirror() to gate AI / sync
// paths in shedule_Update / UpdateCL. Do NOT use Local()/Remote() — those
// gate dormant vanilla MP code that must not run in Anomaly.
//
// Cross-coupling eliminated: drain_pending_mirror_spawns takes an
// inbound_source_netid + on_player_dummy callback — no back-pointer.
class MirrorRegistry
{
public:
    MirrorRegistry() = default;

    // ── Registration / lookup ────────────────────────────────────────────────
    // Wave 5: a mirror wears the host's id (xrr_adopt_host_id), so there is no
    // translation left — only membership. is_mirror answers "live host-owned
    // clone", is_corpse "one that has died and still holds its id".
    bool is_mirror(u16 id) const;
    bool is_corpse(u16 id) const;
    bool is_mirror_or_corpse(u16 id) const { return is_mirror(id) || is_corpse(id); }
    void add(u16 id);
    void remove(u16 id);                 // teardown (live or corpse)
    // Live mirror → known corpse. Not a translation: the id is unchanged, what
    // changes is which set holds it. AI-state deltas stop applying and
    // is_mirror() goes false, while corpse container/loot sync keeps resolving.
    void move_to_dead(u16 id);
    // Phase 1 of level teardown, called while mirror CObjects are still ALIVE
    // (LOAD_LEVEL receipt / host level change): releases weapon/torch/prop alife
    // entities (needs the live level) and drops the deferred-action queues so no
    // new mirrors materialize mid-teardown — but KEEPS every id map. The ids must
    // stay registered until the engine destroys the objects: xrr_is_mirror_npc()
    // gates UpdateCL/shedule_Update, and un-gating a live mirror runs the vanilla
    // brain on an AI that was never driven → freed-memory CTD in net_Stop's
    // remove_objects update pump. Phase 2 = clear(), fired by
    // xrr_on_level_objects_removed() after remove_objects has destroyed them.
    void begin_level_teardown();
    void clear();
    const std::unordered_set<u16>& client_ids() const { return m_client_ids; }
    // Live OR dead mirror → its CObject, else nullptr. The scaffold of every
    // host-driven mirror-edge handler: membership first, so a wire id this peer
    // does not mirror can never reach an unrelated local object of the same id.
    CObject* resolve_obj(u16 id) const;

    // ── Mirror weapon (peer-side; xrr_mirror_weapon.cpp) ────────────────────
    // force=true tops the magazine to full regardless of current count — used on
    // the host's reload edge so the mirror enters each burst as full as the host.
    // CInventoryOwner: shared by stalker mirrors/proxies AND actor-class avatars.
    void refill_weapon(CInventoryOwner* st, bool force = false);
    // Vanilla-aligned weapon equip: makes `section` the active weapon in `slot`
    // using an item ALREADY in the NPC's inventory, placed there by the
    // NPC-inventory snapshot. Never destroys the previous weapon — switching is a
    // slot change, like a real NPC. slot 0 = holster.
    // item_id: the OWNER's id for the item to activate, 0xFFFF/0 = unknown →
    // bind by section instead. Only PLAYER_EQUIPPED carries it, and it matters
    // there because an avatar mirror holds a real inventory, where two items of
    // one section is ordinary.
    void ensure_weapon(u16 client_id, u8 slot, pcstr section, u8 addon_state = 0,
                       u16 item_id = u16(-1));
    void release_weapon(u16 client_id);

    // Wave 6 §1 duty 4. The verb has moved `item_id` out of a mirror's
    // inventory; if it was that mirror's TRACKED weapon, drop the tracking
    // WITHOUT destroying anything — release_weapon would GE_DESTROY whatever
    // the entry names with no parent check, and reconcile_active_weapon would
    // rebind to any other section-matching item if `section` were left set.
    // The whole entry goes, not just item_id, so the mirror has no desired
    // weapon until the host says otherwise (a later WEAPON_CHANGE /
    // PLAYER_EQUIPPED re-creates the entry).
    // Returns the client id whose entry was dropped, or 0xffff if none matched.
    //
    // KNOWN GAP: matches on the BOUND id only — an entry reconcile_active_weapon
    // hasn't bound yet still sits at item_id 0, so a move of the entity it will
    // eventually pick is invisible here (stage 1 owns that window).
    u16 forget_weapon_item(u16 item_id);

    // Same "drop the tracking, destroy nothing" idea, for the a-life OFFLINE edge.
    // Prop/detector are pure script_attachments that die with the CObject; the
    // torch is a real a-life child that survives the offline, so it is detached
    // but kept. The next AI_TORCH heartbeat re-attaches it.
    void forget_attachments(u16 client_id);

    // Refresh the mirrors=live/tracked snapshot. Walks every registered mirror —
    // call only on a tick that will log.
    void sample_stats() const;

    // Re-assert the desired active weapon from items already in the NPC's inventory.
    // Called after an inventory snapshot repopulates the mirror (clear+respawn) so the
    // active weapon survives. No-op if no weapon is desired yet for this client.
    void rearm(u16 client_id);

    // Heartbeat half of rearm: re-draw from what is ALREADY in the inventory,
    // never queue. AI_FLAGS arrives up to ~60 Hz, and the arm drain drops its
    // entry at the timeout — queueing from here would re-arm, and re-run the
    // avatar bolt mint, every timeout for as long as the mirror lives.
    void reconcile_drawn_weapon(u16 client_id) { reconcile_active_weapon(client_id); }

    // Cancel weapon work queued against a CObject that is going away: GE_DESTROY
    // is async, so the arm drain would read the emptied inventory as "weapon
    // missing" and mint a bolt into a dying avatar. m_weapons stays — it is
    // the desire, and the AI_FLAGS heartbeat re-arms from it.
    void cancel_pending_arm(u16 client_id);

    // Entry point for ALIFE_NPC_WEAPON_CHANGE. Applies immediately when the
    // mirror is registered + online, otherwise defers (see PendingWeaponChange).
    void apply_weapon_change(u16 id, u8 slot, pcstr section);

    // ── Mirror detector (peer-side; xrr_mirror_detector.cpp) ─────────────────
    void ensure_detector(u16 client_id, pcstr section);
    void release_detector(u16 client_id);

    // ── Mirror torch (peer-side; xrr_mirror_torch.cpp) ───────────────────────
    void ensure_torch(u16 client_id, pcstr section, bool on);
    void release_torch(u16 client_id);
    bool is_torch_item(u16 id) const;
    // Teardown-only half of release_torch: the CAttachableItem::enable(false)
    // detach WITHOUT the GE_DESTROY. The torch's only teardown obligation is
    // leaving its parent's m_attached_objects empty (release-build
    // R_ASSERT(attached_objects().empty()) in CAttachmentOwner::net_Destroy);
    // its destroy belongs to the engine's level teardown, not the gameplay
    // event path. Does NOT erase m_torches — begin_level_teardown bulk-clears.
    void detach_torch_attachment(u16 client_id);

    // ── Mirror prop (peer-side; xrr_mirror_prop.cpp) ─────────────────────────
    // Cosmetic prop attached to a mirror NPC during a state_mgr_animation
    // sequence (guitar, harmonica, vodka, radio).  Attached as a pure-visual
    // script_attachment (not a real alife item) the first time the host sends
    // an attach for this mirror; removed on detach.  Single tracked slot per
    // mirror.
    void ensure_prop(u16 client_id, pcstr section, bool attached);
    void release_prop(u16 client_id);

    // ── Mirror→actor relation (peer-side; xrr_mirror_registry.cpp) ───────────
    // The host pushes its authoritative npc→proxy personal goodwill via RELATION_SYNC;
    // applied here as mirror→actor so the crosshair (HUDRecon GetRelationType) is
    // correct over an NPC the peer provoked. Cached because a RELATION_SYNC — notably
    // the spawn-time one at join/rejoin — can arrive before the mirror's CObject is
    // online (ALIFE_ONLINE_BULK only queues the spawn). Same hold-until-ready pattern
    // as PendingWeaponChange.
    void set_actor_goodwill(u16 id, s32 goodwill);   // cache + apply if mirror online
    void apply_actor_goodwill(u16 client_id);        // replay cached gw on mirror online

    // ── Per-tick drains (called from XrrNetManager::update) ──────────────────
    void drain_pending_slot_activations();
    void drain_pending_weapon_changes();
    void drain_pending_torch_switches();
    void drain_pending_grenades();
    using PlayerDummyCallback = std::function<void(u64 netid, u32 host_id, u16 client_id)>;
    void drain_pending_mirror_spawns(u64 inbound_source_netid, const PlayerDummyCallback& on_player_dummy);
    void drain_pending_mirror_setups();

    // ── Edge-detection caches (mutated in-place by xrr_mirror_apply.cpp) ─────
    std::unordered_map<u16, u8>& last_flags()        { return m_last_flags; }
    std::unordered_map<u16, u8>& last_body_state()   { return m_last_body_state; }
    std::unordered_map<u16, u8>& last_mental_state() { return m_last_mental_state; }

    // True while mirror spawn/setup work is still queued — i.e. ALIFE_ONLINE_BULK
    // entries received but not yet drained into live CObjects. Used by
    // XrrNetManager::world_sync_ready to hold the level-transition load screen
    // until the host's snapshot has actually spawned its NPCs on this peer.
    bool has_pending_spawns() const { return !m_pending_spawns.empty() || !m_pending_setups.empty(); }

    // ── External enqueue (RPC handlers push here on receive) ─────────────────
    void enqueue_spawn  (PendingMirrorSpawn  e) { m_pending_spawns.push_back(std::move(e)); }
    void enqueue_grenade(PendingPeerGrenade  e) { m_pending_grenades.push_back(std::move(e)); }

    // Death/release that arrived before the mirror's queued spawn drained. Both
    // act on the QUEUE ITSELF rather than leaving a note for the drain to match:
    // dead flips the queued entry to alive=0 (it comes up as a corpse instead of
    // a live NPC running in place), released erases it outright.
    //
    // This is what replaces the never-recycled key. Spawn and death/release ride
    // one ordered reliable stream, so every entry these can legitimately affect
    // is ALREADY queued when they run — an id that is not in the queue names
    // nothing this peer is waiting for, and there is no note left behind to
    // mis-flag a future entity that inherits the id. Player dummies are exempt:
    // their lifecycle is PLAYER_DIED / proxy teardown, never NPC_DIED / a-life
    // release.
    void queued_spawn_died    (u32 host_id);
    void queued_spawn_released(u32 host_id, bool drop_avatars);

    // Death / release that landed while the mirror's spawn was registered but its
    // CObject hadn't come online yet (PendingMirrorSetup still waiting on
    // net_Find). mark_pending_setup_dead flips the queued setup to alive=0 so it
    // ragdolls the instant it comes online (instead of appearing alive and
    // running in place); drop_pending_setup cancels the setup outright (release).
    void mark_pending_setup_dead(u16 client_id);
    void drop_pending_setup     (u16 client_id);

    // Store PLAYER_EQUIPPED state for a player dummy whose CObject/mapping isn't
    // ready yet. Keyed by sender netid; consumed in drain_pending_mirror_setups.
    void defer_player_equipped(u64 sender_netid, pcstr visual, pcstr weapon_sec,
                               u8 active_slot, pcstr torch_sec, u8 torch_on,
                               pcstr detector, u8 addon_state, u8 fire_mode, u8 gl_mode,
                               u16 weapon_item_id, u16 outfit_item_id, u16 helmet_item_id);
    const DeferredPlayerEquipped* take_deferred_equipped(u64 netid);
    // Drop a stale deferral once a newer PLAYER_EQUIPPED live-applies — without
    // this, the setup drain running later in the same tick replays the OLDER
    // deferred snapshot on top of the live one.
    void clear_deferred_equipped(u64 netid) { m_deferred_equipped.erase(netid); }

private:
    // Teardown body for remove() — destroys mirror children, releases
    // weapon/torch/prop, and drops every per-mirror entry for this client.
    void remove_client(u16 client_id);

    // Deferred CObject work for a mirror just onlined, fresh or re-onlined. Also
    // what keeps has_pending_spawns() true, so the load shroud waits for it.
    void push_mirror_setup(const PendingMirrorSpawn& entry, u16 cid, u64 inbound_netid);

    // Online edge for a mirror whose CSE we still hold. Spawning fresh is not an
    // option: the kept CSE owns this id, so the adopt probe would refuse it and
    // mint an identity-less mirror the host can never name again.
    void reonline_mirror(const PendingMirrorSpawn& entry, CALifeSimulator* a, u64 inbound_netid);

    // Enqueue a WEAPON_CHANGE whose mirror isn't ready (unregistered or offline);
    // replayed by drain_pending_weapon_changes. Collapses to latest-per-mirror.
    void defer_weapon_change(u16 id, u8 slot, pcstr section);

    // Find the desired weapon (m_weapons[client_id]) already in the NPC's inventory and
    // make it the active item in its slot. Returns false if it isn't present yet (caller
    // waits for the host's inventory snapshot). No spawning, no destroying.
    bool reconcile_active_weapon(u16 client_id);
    void spawn_weapon_entity(u16 client_id);
    // True when the desired weapon is ALREADY in this owner's inventory, i.e. the
    // arm is waiting on activation (several ticks) rather than on the item — a
    // mint while the item is held is a literal duplicate. Id-keyed via
    // find_desired_item (bound item_id first, section only to bind/re-bind).
    bool owner_already_holds_desired(u16 client_id) const;
    // Queue/refresh a pending arm for this client (collapses duplicates).
    void queue_arm(u16 client_id);

    std::unordered_set<u16>              m_client_ids;
    // Mirrors that have died. They keep their id (a corpse is a live entity),
    // so this is a plain set — it exists to say "no longer a live mirror, still
    // ours" for the corpse loot / container channels.
    std::unordered_set<u16>              m_corpse_ids;

    // Edge-detection caches (live mutation from xrr_mirror_apply.cpp via accessors)
    std::unordered_map<u16, u8>          m_last_flags;
    std::unordered_map<u16, u8>          m_last_body_state;
    std::unordered_map<u16, u8>          m_last_mental_state;

    // Per-mirror sub-state
    std::unordered_map<u16, MirrorWeapon> m_weapons;
    std::unordered_map<u16, xr_string>    m_detector_sections;
    std::unordered_map<u16, MirrorTorch>  m_torches;
    std::unordered_map<u16, MirrorProp>   m_props;
    // mirror → its goodwill toward the local actor (host-authoritative, from
    // RELATION_SYNC). Held even before the mirror is online; replayed on setup.
    std::unordered_map<u16, s32>          m_actor_goodwill;

    // Deferred-action queues
    xr_vector<PendingSlotActivate>  m_pending_slot_activations;
    xr_vector<PendingWeaponChange>  m_pending_weapon_changes;
    xr_vector<PendingTorchSwitch>   m_pending_torch_switches;
    xr_vector<PendingMirrorSpawn>   m_pending_spawns;
    xr_vector<PendingMirrorSetup>   m_pending_setups;
    xr_vector<PendingPeerGrenade>   m_pending_grenades;

    // PLAYER_EQUIPPED that arrived before the player dummy was fully set up.
    std::unordered_map<u64, DeferredPlayerEquipped> m_deferred_equipped;
};
