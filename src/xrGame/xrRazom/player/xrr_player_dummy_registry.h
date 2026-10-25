#pragma once
#include "xrCore/_stl_extensions.h"
#include <unordered_map>
#include <unordered_set>

struct ProxySpawnWeapon { u8 slot{ 0 }; xr_string section; };

struct RemovedDummy { u32 host_id{ 0 }; u16 client_id{ u16(-1) }; };

// Keyed by sender netid: the netid→client_id mapping may not exist yet. Carries
// the full snapshot, since after a level transition the spawn visual is naked.
struct DeferredPlayerEquipped {
    xr_string visual;
    xr_string weapon_sec;
    u8        active_slot{ 0 };
    u8        lights{ 0 };
    xr_string detector_sec;
    u8        addon_state{ 0 };
    u8        fire_mode{ 0 };
    u8        gl_mode{ 0 };
    u16       weapon_item_id{ u16(-1) };   // 0xFFFF = unknown
    u16       outfit_item_id{ u16(-1) };   // 0xFFFF = slot empty
    u16       helmet_item_id{ u16(-1) };
    u16       torch_item_id{ u16(-1) };
};

class XrrPlayerDummyRegistry
{
    // Private: a dummy's arrival and departure also drive the mirror registry, map
    // marker and wounded set, which only XrrNetManager's register/release do.
    friend class XrrNetManager;
    void    add(u64 peer_netid, u32 host_id, u16 client_id);
    RemovedDummy remove(u64 peer_netid);

public:
    void    clear();

    bool    is_dummy(u32 host_id)    const { return m_host_ids.count(host_id) > 0; }
    bool    is_dummy_local(u16 id)   const { return m_client_ids.count(id) > 0; }
    u16     client_id(u64 netid)     const;
    u32     host_id(u64 netid)       const;
    u64     peer_netid(u32 host_id)  const;
    const std::unordered_set<u32>& host_ids()   const { return m_host_ids; }
    const std::unordered_set<u16>& client_ids() const { return m_client_ids; }
    // Works on both sides, unlike the host-only XrrPlayerManager::peers().
    const std::unordered_map<u64, u16>& netid_to_client() const { return m_netid_to_client; }

    void    register_proxy_weapon(u16 proxy_id, u8 slot, pcstr section);
    bool    consume_proxy_weapon(u16 proxy_id, u8& out_slot, xr_string& out_section);

    // UI metadata, keyed by netid so it survives the avatar going offline.
    void      set_armor(u64 peer_netid, pcstr section) { m_armor[peer_netid] = section ? section : ""; }
    xr_string armor(u64 peer_netid) const;

    void      set_community(u64 peer_netid, pcstr bare) { m_community[peer_netid] = bare ? bare : ""; }
    xr_string community(u64 peer_netid) const;

    // A PLAYER_EQUIPPED that arrived before its avatar; the avatar's setup applies it.
    void defer_player_equipped(u64 sender_netid, pcstr visual, pcstr weapon_sec,
                               u8 active_slot, u8 lights,
                               pcstr detector, u8 addon_state, u8 fire_mode, u8 gl_mode,
                               u16 weapon_item_id, u16 outfit_item_id, u16 helmet_item_id,
                               u16 torch_item_id);
    const DeferredPlayerEquipped* deferred_equipped(u64 netid) const;
    // A newer live-applied PLAYER_EQUIPPED must drop the deferral, or the setup
    // drain later in the same tick replays the older snapshot over it.
    void clear_deferred_equipped(u64 netid) { m_deferred_equipped.erase(netid); }
    // Level teardown: the next level's setup must not replay this one's snapshot.
    void drop_deferred_equipped() { m_deferred_equipped.clear(); }

private:
    std::unordered_set<u32>              m_host_ids;
    std::unordered_set<u16>              m_client_ids;
    // host_id and client_id are the same number (the avatar mirror adopts the
    // host's id); kept apart because the host reads one side, the peer the other.
    std::unordered_map<u64, u32>         m_netid_to_host;
    std::unordered_map<u64, u16>         m_netid_to_client;
    std::unordered_map<u16, ProxySpawnWeapon> m_proxy_weapons;
    std::unordered_map<u64, xr_string>        m_armor;
    std::unordered_map<u64, xr_string>        m_community;
    std::unordered_map<u64, DeferredPlayerEquipped> m_deferred_equipped;
};
