#pragma once
#include "xrr_peer_data.h"
#include <unordered_map>

// Host-side in-memory database of peer player state.
// Survives disconnect + level transition; wiped only on end_session().
// Keyed by lowercase nickname — name is the stable identity across reconnects.
class XrrPeerDb
{
public:
    PeerPlayerData*       find(pcstr nickname);
    const PeerPlayerData* find(pcstr nickname) const;
    bool                  has(pcstr nickname) const;

    // Create or return existing entry.  Sets connected=true, updates netid.
    PeerPlayerData&       ensure(pcstr nickname, u64 netid);

    // Mark disconnected (connected=false, proxy_host_id=0).  Does NOT erase.
    void                  mark_disconnected(pcstr nickname);

    // ── Write-through from RPC handlers ────────────────────────────────────
    void capture_player_state(pcstr nickname, u16 mask,
                              const Fvector& pos, float yaw, float aim_yaw,
                              float health, float radiation);

    void capture_player_equipped(pcstr nickname,
                                 pcstr visual, pcstr armor, pcstr helmet,
                                 pcstr detector, pcstr torch, pcstr weapon,
                                 u8 slot, u8 addon, s8 fire_mode, u8 gl_mode,
                                 u32 money);

    // ── Quickslots ─────────────────────────────────────────────────────────
    void capture_quickslots(pcstr nickname, const xr_string slots[4]);

    // ── Inventory ──────────────────────────────────────────────────────────
    // Full snapshot (first-join or reconciliation rekey).  Wipes the existing
    // map and re-inserts the supplied items, keyed by item.peer_item_id.
    void store_inventory(pcstr nickname, u32 money,
                         const xr_vector<PeerInventoryItem>& items);

    // Delta API (INV_ITEM_OP 0x69 — wired up in Commit 3+).
    void on_item_add   (pcstr nickname, u32 peer_item_id,
                        const PeerInventoryItem& item);
    void on_item_remove(pcstr nickname, u32 peer_item_id);
    void on_item_mutate(pcstr nickname, u32 peer_item_id,
                        u16 field_mask, const PeerInventoryItem& diff);

    // Legacy section-keyed handlers — kept functional during the transition,
    // removed in Commit 4 once INV_ITEM_OP replaces PLAYER_ITEM_DROP/PICKUP.
    void on_item_dropped  (pcstr nickname, pcstr section);
    void on_item_picked_up(pcstr nickname, pcstr section, float condition);
    void on_trader_buy    (pcstr nickname, pcstr section, float condition);
    void on_trader_sell   (pcstr nickname, pcstr section);

    // ── Lifecycle ──────────────────────────────────────────────────────────
    void clear();  // end_session wipe

    // Iteration (for level-change broadcast, etc.)
    using Map = std::unordered_map<xr_string, PeerPlayerData>;
    Map::iterator       begin()       { return m_db.begin(); }
    Map::iterator       end()         { return m_db.end(); }
    Map::const_iterator begin() const { return m_db.begin(); }
    Map::const_iterator end()   const { return m_db.end(); }
    bool                empty() const { return m_db.empty(); }

    // ── Persistence (Phase 2) ──────────────────────────────────────────────
    void save(pcstr save_name) const;
    void load(pcstr save_name);

    static xr_string to_lower(const xr_string& s);

private:
    bool has_any_character() const;
    Map m_db;
};
