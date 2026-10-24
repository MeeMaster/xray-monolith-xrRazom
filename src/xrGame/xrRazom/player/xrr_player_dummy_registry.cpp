#include "stdafx.h"
#include "pch_script.h"
#include "xrr_player_dummy_registry.h"

void XrrPlayerDummyRegistry::add(u64 peer_netid, u32 host_id, u16 client_id)
{
    // Re-registering a netid onto a new id must not orphan the previous one in the
    // sets — is_dummy/is_dummy_local and GetPeerCount answer from those.
    auto it_h = m_netid_to_host.find(peer_netid);
    if (it_h != m_netid_to_host.end() && it_h->second != host_id)
        m_host_ids.erase(it_h->second);
    auto it_c = m_netid_to_client.find(peer_netid);
    if (it_c != m_netid_to_client.end() && it_c->second != client_id)
        m_client_ids.erase(it_c->second);

    m_host_ids.insert(host_id);
    m_client_ids.insert(client_id);
    m_netid_to_host[peer_netid]   = host_id;
    m_netid_to_client[peer_netid] = client_id;
}

RemovedDummy XrrPlayerDummyRegistry::remove(u64 peer_netid)
{
    RemovedDummy r;
    auto it_h = m_netid_to_host.find(peer_netid);
    if (it_h != m_netid_to_host.end())
    {
        r.host_id = it_h->second;
        m_host_ids.erase(r.host_id);
        m_netid_to_host.erase(it_h);
    }
    auto it_c = m_netid_to_client.find(peer_netid);
    if (it_c != m_netid_to_client.end())
    {
        r.client_id = it_c->second;
        m_client_ids.erase(r.client_id);
        m_netid_to_client.erase(it_c);
    }
    m_armor.erase(peer_netid);
    m_community.erase(peer_netid);
    return r;
}

void XrrPlayerDummyRegistry::clear()
{
    m_host_ids.clear();
    m_client_ids.clear();
    m_netid_to_host.clear();
    m_netid_to_client.clear();
    m_proxy_weapons.clear();
    m_armor.clear();
    m_community.clear();
    m_deferred_equipped.clear();
}

void XrrPlayerDummyRegistry::defer_player_equipped(u64 sender_netid, pcstr visual, pcstr weapon_sec,
                                                   u8 active_slot, u8 lights,
                                                   pcstr detector, u8 addon_state, u8 fire_mode, u8 gl_mode,
                                                   u16 weapon_item_id, u16 outfit_item_id,
                                                   u16 helmet_item_id, u16 torch_item_id)
{
    DeferredPlayerEquipped d;
    d.visual         = visual ? visual : "";
    d.weapon_sec     = weapon_sec ? weapon_sec : "";
    d.active_slot    = active_slot;
    d.lights         = lights;
    d.detector_sec   = detector ? detector : "";
    d.addon_state    = addon_state;
    d.fire_mode      = fire_mode;
    d.gl_mode        = gl_mode;
    d.weapon_item_id = weapon_item_id;
    d.outfit_item_id = outfit_item_id;
    d.helmet_item_id = helmet_item_id;
    d.torch_item_id  = torch_item_id;
    m_deferred_equipped[sender_netid] = std::move(d);
    Msg("[xrRazom][Client] defer_player_equipped: netid=%llu visual=%s weapon=%s torch=%u lights=%u",
        sender_netid, visual ? visual : "", weapon_sec ? weapon_sec : "",
        (unsigned)torch_item_id, (unsigned)lights);
}

const DeferredPlayerEquipped* XrrPlayerDummyRegistry::deferred_equipped(u64 netid) const
{
    auto it = m_deferred_equipped.find(netid);
    return it != m_deferred_equipped.end() ? &it->second : nullptr;
}

xr_string XrrPlayerDummyRegistry::armor(u64 peer_netid) const
{
    auto it = m_armor.find(peer_netid);
    return (it != m_armor.end()) ? it->second : xr_string();
}

xr_string XrrPlayerDummyRegistry::community(u64 peer_netid) const
{
    auto it = m_community.find(peer_netid);
    return (it != m_community.end()) ? it->second : xr_string();
}

u16 XrrPlayerDummyRegistry::client_id(u64 netid) const
{
    auto it = m_netid_to_client.find(netid);
    return (it != m_netid_to_client.end()) ? it->second : u16(-1);
}

u32 XrrPlayerDummyRegistry::host_id(u64 netid) const
{
    auto it = m_netid_to_host.find(netid);
    return (it != m_netid_to_host.end()) ? it->second : 0;
}

u64 XrrPlayerDummyRegistry::peer_netid(u32 host_id) const
{
    for (const auto& kv : m_netid_to_host)
        if (kv.second == host_id) return kv.first;
    return 0;
}

void XrrPlayerDummyRegistry::register_proxy_weapon(u16 proxy_id, u8 slot, pcstr section)
{
    if (!section || slot == 0) return;
    m_proxy_weapons[proxy_id] = { slot, xr_string(section) };
}

bool XrrPlayerDummyRegistry::consume_proxy_weapon(u16 proxy_id, u8& out_slot, xr_string& out_section)
{
    auto it = m_proxy_weapons.find(proxy_id);
    if (it == m_proxy_weapons.end()) return false;
    out_slot    = it->second.slot;
    out_section = it->second.section;
    m_proxy_weapons.erase(it);
    return true;
}
