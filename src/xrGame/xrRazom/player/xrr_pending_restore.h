#pragma once
#include "xrr_peer_data.h"            // PeerInventoryItem
#include "xrCore/_stl_extensions.h"    // xr_string, xr_vector

struct XrrPlayerSyncState;

struct PendingSlotAssignment { xr_string section; u8 slot; u8 place; };

// The peer's LOAD_LEVEL gear bundle between its arrival and the world it is
// for. Every bundle precedes a boot (a fresh join's is queued before it, a
// detached rejoin's is what xrr_boot_hold waits for), so the gear is spawned
// once, at world-create; the first live frames only apply what needs the live
// actor — money, quickslots, the slot/belt placement.
class XrrPendingRestore
{
public:
    void set(xr_vector<PeerInventoryItem>&& inv, u32 money, u8 slot = 0);
    void set_quickslots(const xr_string slots[4]);
    // The peer's m_data blob, a field of the same bundle. Applied at
    // world-create ahead of the gear, which raises item_to_slot as it spawns.
    // Empty is still a delivery (first session). `at` is the host game time of
    // the newest store behind the bytes, 0 when unknown.
    void set_mdata(xr_vector<u8>&& blob, u64 at);
    void clear();

    bool has_pending() const;

    // Per-frame tick, game-live only: money + quickslots once the actor is
    // alive, then the deferred equip pass. sync_state.inv_force_send is set
    // when the holster window ends so the next inventory tick rekeys host's
    // PeerDb with the peer-side ids.
    void tick(XrrPlayerSyncState& sync_state);

    // Spawns the bundle as OFFLINE server children of the actor while the world
    // is still being built (CLevel::net_start2, before SLS_Default), so the
    // actor comes online already carrying its gear through the engine's own
    // add_online path — the same mechanism that gives an NPC its configured
    // loadout. Consumes the bundle: nothing re-spawns an entry into the live
    // actor afterwards.
    void inject_at_world_create();

private:
    void apply_mdata();
    void apply_money_and_quickslots();
    void try_deferred_equip(XrrPlayerSyncState& sync_state);
    void apply_quickslots();

    xr_vector<PeerInventoryItem> m_inventory;
    u32       m_money{ 0 };
    xr_vector<u8> m_mdata;
    u64       m_mdata_at{ 0 };
    bool      m_mdata_pending{ false };

    u8        m_equip_slot{ 0 };
    int       m_equip_frames{ 0 };
    int       m_settle_frames{ 0 };   // frames spent waiting for the engine's auto-activation to clear
    int       m_holster_frames{ 0 };

    xr_vector<PendingSlotAssignment> m_slot_assignments;
    xr_string m_quickslots[4];
    bool      m_has_quickslots{ false };
};
