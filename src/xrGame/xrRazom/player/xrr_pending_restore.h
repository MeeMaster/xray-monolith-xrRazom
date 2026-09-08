#pragma once
#include "xrr_peer_data.h"            // PeerInventoryItem
#include "xrCore/_stl_extensions.h"    // xr_string, xr_vector

struct XrrPlayerSyncState;

struct PendingSlotAssignment { xr_string section; u8 slot; u8 place; };

class XrrPendingRestore
{
public:
    void set(xr_vector<PeerInventoryItem>&& inv, u32 money,
             u8 slot = 0, bool authoritative = false);
    void set_quickslots(const xr_string slots[4]);
    // The peer's m_data blob, a field of the same bundle. Applied ahead of the
    // gear (which raises item_to_slot as it spawns): at world-create, else on
    // the first live frame before try_restore. Empty is still a delivery
    // (first session).
    void set_mdata(xr_vector<u8>&& blob);
    // Consumes the blob if one is pending. live_world: an actor exists and mods
    // have run, so save_state is harvested ahead of the overlay.
    void apply_mdata(bool live_world);
    void clear();

    bool has_pending() const;

    // Per-frame tick: runs restore + deferred equip when ready.
    // sync_state.inv_force_send is set when the holster window ends so the
    // next inventory tick rekeys host's PeerDb with the new peer-side IDs.
    void tick(XrrPlayerSyncState& sync_state);

    // Spawns the bundle as OFFLINE server children of the actor while the world
    // is still being built (CLevel::net_start2, before SLS_Default), so the
    // actor comes online already carrying its gear through the engine's own
    // add_online path — the same mechanism that gives an NPC its configured
    // loadout — instead of materialising items into a live actor a frame after
    // first update. Only reachable when the host's LOAD_LEVEL bundle arrived
    // before the peer booted its world; otherwise nothing is injected and
    // try_restore runs the post-online path with the same adopted ids instead.
    void inject_at_world_create();

private:
    void try_apply_mdata();
    void try_restore();
    void try_deferred_equip(XrrPlayerSyncState& sync_state);
    void apply_quickslots();

    xr_vector<PeerInventoryItem> m_inventory;
    u32       m_money{ 0 };
    xr_vector<u8> m_mdata;
    bool      m_mdata_pending{ false };

    u8        m_equip_slot{ 0 };
    int       m_equip_frames{ 0 };
    int       m_settle_frames{ 0 };   // frames spent waiting for the engine's auto-activation to clear
    int       m_holster_frames{ 0 };

    xr_vector<PendingSlotAssignment> m_slot_assignments;
    xr_string m_quickslots[4];
    bool      m_has_quickslots{ false };

    // Items inject_at_world_create already materialised. try_restore then finds
    // them live and spawns nothing — but the restore still HAPPENED, so it must
    // not take the "all entries already present → no-op" exit that would skip
    // money, quickslots and the equip pass.
    u32       m_injected{ 0 };

    // Save-load only (set by the LOAD_LEVEL authoritative-replace flag): the
    // bundle is the loaded save's COMPLETE inventory, so try_restore additionally
    // removes any live item the bundle didn't account for — stale gear the peer
    // dragged in from the session it loaded out of. False = additive reconcile.
    bool      m_authoritative{ false };
};
