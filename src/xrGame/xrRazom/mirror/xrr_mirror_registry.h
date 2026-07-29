#pragma once
#include "xrCore/_vector3d.h"          // Fvector
#include "xrCore/_stl_extensions.h"     // xr_string, xr_vector
#include <functional>
#include <unordered_map>
#include <unordered_set>

class CAI_Stalker;
class CInventoryOwner;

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
    bool spawned{ false };     // a fallback weapon entity has been spawned for this arm
    u32  deadline_ms{ 0 };
};

// An ALIFE_NPC_WEAPON_CHANGE can outrun the mirror it targets: ALIFE_ONLINE_BULK
// only *queues* the spawn, so neither the uid↔client mapping (registered in
// drain_pending_mirror_spawns) nor the CObject (online in the setup pass) exists
// for several ticks. Changes dispatched in that window are keyed on the
// never-recycled sync-uid and held here until both are ready. Latest wins.
struct PendingWeaponChange {
    u32       sync_uid{ 0 };
    u8        slot{ 0 };
    xr_string section;
    u32       deadline_ms{ 0 };
};

struct PendingTorchSwitch {
    u16  client_id{ 0 };
    bool on{ false };
    u32  deadline_ms{ 0 };
};

struct PendingMirrorSpawn {
    u32       host_id{ 0 };
    u32       sync_uid{ 0 };        // never-recycled host identity (see xrr_sync_uid.h); 0 = legacy/none
    xr_string section;
    float     x{ 0.f }, y{ 0.f }, z{ 0.f };
    float     yaw{ 0.f };           // body yaw, rotateY convention (same as the AI bulk's AI_YAW)
    u16       gvid{ 0 };
    u32       lvid{ 0 };
    u8        alive{ 0 };
    xr_string weap_sec;
    u8        weap_slot{ 0 };
    xr_string visual;
    xr_string char_name;
    u8        body_state{ 0 };
    u8        mental_state{ 0 };
    u8        movement_type{ 0 };
    u8        flags{ 0 };
    u8        planner_state{ 0 };
    u8        invulnerable{ 0 };
    u64       owner_netid{ 0 };     // player dummy netid (planner_state 254 only; 0 for NPCs/monsters)
};

struct PendingMirrorSetup {
    u16       client_id{ 0 };
    u8        weap_slot{ 0 };
    xr_string weap_sec;
    xr_string visual;
    u8        body_state{ 0 };
    u8        mental_state{ 0 };
    u8        movement_type{ 0 };
    u8        flags{ 0 };
    u8        planner_state{ 0 };
    u8        invulnerable{ 0 };
    u8        alive{ 1 };           // 0 = corpse-on-join: ragdoll the mirror after setup
    u32       deadline_ms{ 0 };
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
    // The peer-side identity is the never-recycled sync-uid (xrr_sync_uid.h). The
    // legacy host_id maps are kept transitionally for per-tick channels not yet
    // migrated to the uid; they are removed once every channel keys on the uid.
    bool is_mirror(u16 client_id) const;
    void add(u32 sync_uid, u32 host_id, u16 client_id);
    void remove(u32 host_id);            // legacy host-id teardown (Lua / un-migrated callers)
    void remove_by_uid(u32 sync_uid);    // uid-native teardown (ENTITY_RELEASED) — survives host-id recycling
    void move_to_dead(u32 host_id);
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
    u16  client_id(u32 host_id) const;
    u32  host_id(u16 client_id) const;
    u16  client_id_by_uid(u32 sync_uid) const;   // live OR dead — the uid map persists across death
    u32  uid_of_client(u16 client_id) const;     // 0 if none (peer→host outbound, later stages)
    u16  client_id_including_dead(u32 host_id) const;
    u32  host_id_including_dead(u16 client_id) const;
    const std::unordered_set<u16>& client_ids() const { return m_client_ids; }

    // ── Mirror weapon (peer-side; xrr_mirror_weapon.cpp) ────────────────────
    // force=true tops the magazine to full regardless of current count — used on
    // the host's reload edge so the mirror enters each burst as full as the host.
    // CInventoryOwner: shared by stalker mirrors/proxies AND actor-class avatars.
    void refill_weapon(CInventoryOwner* st, bool force = false);
    // Vanilla-aligned weapon equip: makes `section` the active weapon in `slot` using an
    // item ALREADY in the NPC's inventory (placed by the ALIFE_NPC_INVENTORY snapshot, or
    // a fallback spawn for runtime NPCs that get no snapshot). Never destroys the previous
    // weapon — switching is a slot change, like a real NPC. slot 0 = holster.
    // item_id (stage 5c): the OWNER's id for the item to activate, 0xFFFF/0 =
    // unknown → section binding as before. PLAYER_EQUIPPED carries it now; the
    // NPC channels (WEAPON_CHANGE, the join drain) do not and keep the old
    // behaviour. It matters because a 5b avatar mirror holds a real inventory,
    // where two items of one section is ordinary.
    void ensure_weapon(u16 client_id, u8 slot, pcstr section, u8 addon_state = 0,
                       u16 item_id = u16(-1));
    void release_weapon(u16 client_id);

    // Wave 6 §1 duty 4. The verb has moved `item_id` out of a mirror's
    // inventory; if it was that mirror's TRACKED weapon, drop the tracking —
    // WITHOUT destroying anything (which is the whole difference from
    // release_weapon). Both consumers of m_weapons are hazards once the tracked
    // entity is no longer the mirror's: release_weapon GE_DESTROYs whatever the
    // entry names with NO parent check (proven live — "release_weapon:
    // client_id=149 item_id=37732" destroyed a shared gear entity), and
    // reconcile_active_weapon REBINDS the tracked id to any section-matching
    // item it finds. The whole entry goes, not just item_id: leaving `section`
    // set is precisely what lets the rebind pick a different copy, and the
    // mirror genuinely has no desired weapon until the host says otherwise
    // (a later WEAPON_CHANGE / PLAYER_EQUIPPED re-creates the entry).
    // Returns the client id whose entry was dropped, or 0xffff if none matched.
    //
    // KNOWN GAP, deliberately not closed in stage 0: this matches on the BOUND
    // id only. An entry reconcile_active_weapon has not bound yet still sits at
    // item_id 0, so a move of the entity it will eventually pick is invisible
    // here and the rebind can still find another section-matching copy. Stage 1
    // owns that window (its caller knows the section); widening the match to
    // section here would erase live bindings the verb never touched.
    u16 forget_weapon_item(u16 item_id);

    // Re-assert the desired active weapon from items already in the NPC's inventory.
    // Called after an inventory snapshot repopulates the mirror (clear+respawn) so the
    // active weapon survives. No-op if no weapon is desired yet for this client.
    void rearm(u16 client_id);

    // Sync-uid-keyed entry point for ALIFE_NPC_WEAPON_CHANGE. Applies immediately
    // when the mirror is mapped + online, otherwise defers (see PendingWeaponChange).
    void apply_weapon_change(u32 sync_uid, u8 slot, pcstr section);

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
    // correct over an NPC the peer provoked. Cached by never-recycled sync-uid because
    // a RELATION_SYNC — notably the spawn-time one at join/rejoin — can arrive before
    // the mirror's CObject is online (ALIFE_ONLINE_BULK only queues the spawn). Same
    // hold-until-ready pattern as PendingWeaponChange.
    void set_actor_goodwill(u32 sync_uid, s32 goodwill);  // cache + apply if mirror online
    void apply_actor_goodwill(u16 client_id);             // replay cached gw on mirror online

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

    // Death/release that arrived before the mirror's queued spawn drained, keyed
    // by the never-recycled sync-uid. note_pending_dead → the spawn comes up as a
    // corpse (not a live NPC running in place); note_pending_released → the spawn
    // is dropped entirely. Honoured in drain_pending_mirror_spawns (release wins
    // over death). No timed expiry: the uid never recycles, so a lingering note
    // can't mis-flag an unrelated future entity (that was the old 5 s TTL's job);
    // the sets are cleared on level transition.
    void note_pending_dead    (u32 sync_uid);
    void note_pending_released(u32 sync_uid);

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
                               u16 weapon_item_id = u16(-1));
    const DeferredPlayerEquipped* take_deferred_equipped(u64 netid);
    // Drop a stale deferral once a newer PLAYER_EQUIPPED live-applies — without
    // this, the setup drain running later in the same tick replays the OLDER
    // deferred snapshot on top of the live one.
    void clear_deferred_equipped(u64 netid) { m_deferred_equipped.erase(netid); }

private:
    // Shared teardown body for remove()/remove_by_uid() — destroys mirror children,
    // releases weapon/torch/prop, and erases every map entry (uid, host, dead) for
    // this client. Keyed on the peer-local client id so both id spaces route here.
    void remove_client(u16 client_id);

    // Enqueue a WEAPON_CHANGE whose mirror isn't ready (unmapped or offline);
    // replayed by drain_pending_weapon_changes. Collapses to latest-per-uid.
    void defer_weapon_change(u32 sync_uid, u8 slot, pcstr section);

    // Find the desired weapon (m_weapons[client_id]) already in the NPC's inventory and
    // make it the active item in its slot. Returns false if it isn't present yet (caller
    // waits for the snapshot, or fallback-spawns). No spawning, no destroying.
    bool reconcile_active_weapon(u16 client_id);
    // Fallback only: spawn the desired weapon into the NPC's inventory (runtime NPCs that
    // receive no ALIFE_NPC_INVENTORY snapshot). reconcile_active_weapon activates it once
    // it comes online.
    void spawn_weapon_entity(u16 client_id);
    // True when the desired weapon is ALREADY in this owner's inventory, i.e. the
    // arm is waiting on activation (several ticks) rather than on the item. Gates
    // the fallback mint for EVERY mirror class (Wave 6 stage 3 — renamed from
    // avatar_already_holds_desired): a mint while the item is held is a literal
    // duplicate. Id-keyed via find_desired_item (bound item_id first, section
    // only to bind/re-bind).
    bool owner_already_holds_desired(u16 client_id) const;
    // Queue/refresh a pending arm for this client (collapses duplicates).
    void queue_arm(u16 client_id);

    std::unordered_set<u16>              m_client_ids;
    // Primary identity: never-recycled sync-uid ↔ peer-local client id. Persists
    // across death (a corpse keeps its uid mapping); erased only on true teardown.
    std::unordered_map<u32, u16>         m_uid_to_client;
    std::unordered_map<u16, u32>         m_client_to_uid;
    // Legacy host-id maps — transitional, for per-tick channels not yet on the uid.
    std::unordered_map<u32, u16>         m_host_to_client;
    std::unordered_map<u16, u32>         m_client_to_host;

    std::unordered_map<u32, u16>         m_dead_host_to_client;

    // Edge-detection caches (live mutation from xrr_mirror_apply.cpp via accessors)
    std::unordered_map<u16, u8>          m_last_flags;
    std::unordered_map<u16, u8>          m_last_body_state;
    std::unordered_map<u16, u8>          m_last_mental_state;

    // Per-mirror sub-state
    std::unordered_map<u16, MirrorWeapon> m_weapons;
    std::unordered_map<u16, xr_string>    m_detector_sections;
    std::unordered_map<u16, MirrorTorch>  m_torches;
    std::unordered_map<u16, MirrorProp>   m_props;
    // sync-uid → mirror's goodwill toward the local actor (host-authoritative,
    // from RELATION_SYNC). Held even before the mirror is online; replayed on setup.
    std::unordered_map<u32, s32>          m_actor_goodwill;

    // Deferred-action queues
    xr_vector<PendingSlotActivate>  m_pending_slot_activations;
    xr_vector<PendingWeaponChange>  m_pending_weapon_changes;
    xr_vector<PendingTorchSwitch>   m_pending_torch_switches;
    xr_vector<PendingMirrorSpawn>   m_pending_spawns;
    xr_vector<PendingMirrorSetup>   m_pending_setups;
    xr_vector<PendingPeerGrenade>   m_pending_grenades;

    // Never-recycled sync-uids of NPCs that died / were released before their
    // queued mirror spawn drained. Consumed on spawn-drain, cleared on level
    // transition — no timed expiry (the uid never recycles; see note_pending_*).
    std::unordered_set<u32>         m_pending_dead;
    std::unordered_set<u32>         m_pending_released;

    // PLAYER_EQUIPPED that arrived before the player dummy was fully set up.
    std::unordered_map<u64, DeferredPlayerEquipped> m_deferred_equipped;
};
