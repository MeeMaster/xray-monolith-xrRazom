#include "stdafx.h"
#include "pch_script.h"
#include "../core/xrr_lua_call.h"
#include "xrr_net_rpc.h"
#include "xrr_net_manager.h"
#include "../core/xrr_buf.h"
#include "../sync/xrr_mirror_apply.h"

// ── ALife / NPC mirror handlers ───────────────────────────────────────────────

static void read_mirror_spawn_entry(XrrReader& rd, XrrNetManager::PendingMirrorSpawn& e)
{
    e.host_id = rd.r_u32();
    XrrStrView sec = rd.r_str();  e.section.assign(sec.ptr, sec.len);
    e.x = rd.r_f32(); e.y = rd.r_f32(); e.z = rd.r_f32();
    e.gvid = rd.r_u16();
    e.lvid = rd.r_u32();
    e.alive = rd.r_u8();
    XrrStrView weap = rd.r_str();  e.weap_sec.assign(weap.ptr, weap.len);
    e.weap_slot = rd.r_u8();
    XrrStrView vis = rd.r_str();   e.visual.assign(vis.ptr, vis.len);
    XrrStrView chr = rd.r_str();   e.char_name.assign(chr.ptr, chr.len);
    e.body_state    = rd.r_u8();
    e.mental_state  = rd.r_u8();
    e.movement_type = rd.r_u8();
    e.flags         = rd.r_u8();
    e.planner_state = rd.r_u8();
}

static void skip_mirror_spawn_entry(XrrReader& rd)
{
    rd.r_u32(); rd.r_str();
    rd.r_f32(); rd.r_f32(); rd.r_f32();
    rd.r_u16(); rd.r_u32(); rd.r_u8();
    rd.r_str(); rd.r_u8();
    rd.r_str(); rd.r_str();
    rd.r_u8(); rd.r_u8(); rd.r_u8(); rd.r_u8(); rd.r_u8();
}

bool xrr_dispatch_alife_msg(lua_State* L, XrrMsgType type, XrrReader& rd)
{
    switch (type)
    {
    case XrrMsgType::ALIFE_ONLINE_BULK:
    {
        u16 count = rd.r_u16();
        if (auto* mgr = XrrNetManager::get())
        {
            for (u16 i = 0; i < count; ++i)
            {
                XrrNetManager::PendingMirrorSpawn entry;
                read_mirror_spawn_entry(rd, entry);
                mgr->m_pending_mirror_spawns.push_back(std::move(entry));
            }
        }
        else
        {
            for (u16 i = 0; i < count; ++i)
                skip_mirror_spawn_entry(rd);
        }
        return true;
    }
    case XrrMsgType::ALIFE_ENTITY_ONLINE:
    {
        if (auto* mgr = XrrNetManager::get())
        {
            XrrNetManager::PendingMirrorSpawn entry;
            read_mirror_spawn_entry(rd, entry);
            mgr->m_pending_mirror_spawns.push_back(std::move(entry));
        }
        else
        {
            skip_mirror_spawn_entry(rd);
        }
        return true;
    }
    case XrrMsgType::ENTITY_RELEASED:
    {
        u32 host_id = rd.r_u32();
        lua_pushnumber(L, host_id);
        xrr_lua_call_safe(L, "OnEntityReleased", 1);
        return true;
    }
    case XrrMsgType::ALIFE_NPC_WEAPON_CHANGE:
    {
        u32        host_id = rd.r_u32();
        XrrStrView sec     = rd.r_str();
        u8         slot    = rd.r_u8();
        if (auto* mgr = XrrNetManager::get())
        {
            u16 client_id = mgr->mirror_client_id(host_id);
            if (client_id != u16(-1))
                mgr->ensure_mirror_weapon(client_id, slot, xr_string(sec.ptr, sec.len).c_str());
        }
        return true;
    }
    case XrrMsgType::ALIFE_NPC_INVENTORY:
    {
        u32        host_id    = rd.r_u32();
        u16        client_id  = rd.r_u16();
        XrrStrView items_data = rd.r_str();
        lua_pushnumber(L, host_id);
        lua_pushnumber(L, client_id);
        lua_pushlstring(L, items_data.ptr, items_data.len);
        xrr_lua_call_safe(L, "OnNpcInventory", 3);
        return true;
    }
    case XrrMsgType::GRENADE_THROW:
    {
        u32        host_id = rd.r_u32();
        XrrStrView section = rd.r_str();
        float      px = rd.r_f32(), py = rd.r_f32(), pz = rd.r_f32();
        float      vx = rd.r_f32(), vy = rd.r_f32(), vz = rd.r_f32();
        Msg("[xrRazom] GRENADE_THROW received: host_id=%u section=%.*s pos=(%.2f,%.2f,%.2f) vel=(%.2f,%.2f,%.2f)",
            host_id, (int)section.len, section.ptr, px, py, pz, vx, vy, vz);
        // TODO: Spawn grenade with physics shell in C++ (not via Lua/alife:create)
        return true;
    }
    case XrrMsgType::PEER_NPC_KILLED:
    {
        u32 host_id = rd.r_u32();
        lua_pushnumber(L, host_id);
        xrr_lua_call_safe(L, "OnPeerNpcKilled", 1);
        return true;
    }
    case XrrMsgType::ALIFE_NPC_STATE_BULK:
        xrr_apply_npc_state_bulk(L, rd);
        return true;
    case XrrMsgType::ALIFE_NPC_SCRIPT_ANIM:
        xrr_apply_npc_script_anim(rd);
        return true;
    default:
        return false;
    }
}
