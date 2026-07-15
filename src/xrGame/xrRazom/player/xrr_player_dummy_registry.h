#pragma once
#include "xrCore/_stl_extensions.h"  // xr_string
#include <unordered_map>
#include <unordered_set>

struct ProxySpawnWeapon { u8 slot{ 0 }; xr_string section; };

struct RemovedDummy { u32 host_id{ 0 }; u16 client_id{ u16(-1) }; };

class XrrPlayerDummyRegistry
{
public:
    void    add(u64 peer_netid, u32 host_id, u16 client_id);
    RemovedDummy remove(u64 peer_netid);
    void    clear();

    bool    is_dummy(u32 host_id)    const { return m_host_ids.count(host_id) > 0; }
    bool    is_dummy_local(u16 id)   const { return m_client_ids.count(id) > 0; }
    u16     client_id(u64 netid)     const;
    u32     host_id(u64 netid)       const;
    u64     peer_netid(u32 host_id)  const;
    // Direct host_id → client_id lookup (peer-side mirror-of-remote-peer's-avatar).
    // Returns u16(-1) when not found.  Used by the mirror-side AI_AIM_TARGET
    // resolver to track aim onto another peer's proxy in 3+-player sessions.
    u16     client_id_from_host(u32 host_id) const;
    const std::unordered_set<u32>& host_ids()   const { return m_host_ids; }
    const std::unordered_set<u16>& client_ids() const { return m_client_ids; }
    // Iteration source for any code that needs both the remote snetid and the
    // local proxy stalker id (push detection, etc.) without going through
    // XrrPlayerManager::peers() — that vector is host-only.
    const std::unordered_map<u64, u16>& netid_to_client() const { return m_netid_to_client; }

    void    register_proxy_weapon(u16 proxy_id, u8 slot, pcstr section);
    bool    consume_proxy_weapon(u16 proxy_id, u8& out_slot, xr_string& out_section);

    // UI metadata: the peer's equipped outfit section (PLAYER_EQUIPPED armor
    // field). Keyed by netid so it survives the avatar going offline during
    // transitions/join — feeds the party-HUD portrait (GetPeerOutfitAt).
    void      set_armor(u64 peer_netid, pcstr section) { m_armor[peer_netid] = section ? section : ""; }
    xr_string armor(u64 peer_netid) const;

    // UI metadata: a player's current bare community (DISGUISE_MIRROR join seed +
    // live changes). Peer-side substitute for PeerDb (host-only) — feeds the
    // party-HUD faction colour (GetPeerFactionAt). Same netid keying as armor.
    void      set_community(u64 peer_netid, pcstr bare) { m_community[peer_netid] = bare ? bare : ""; }
    xr_string community(u64 peer_netid) const;

private:
    std::unordered_set<u32>              m_host_ids;
    std::unordered_set<u16>              m_client_ids;
    std::unordered_map<u64, u32>         m_netid_to_host;
    std::unordered_map<u64, u16>         m_netid_to_client;
    std::unordered_map<u32, u16>         m_host_to_client;  // host_id → client_id (mirror-side aim lookup)
    std::unordered_map<u16, ProxySpawnWeapon> m_proxy_weapons;
    std::unordered_map<u64, xr_string>        m_armor;
    std::unordered_map<u64, xr_string>        m_community;
};
