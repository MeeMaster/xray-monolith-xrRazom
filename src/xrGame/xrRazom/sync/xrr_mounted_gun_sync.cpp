#include "stdafx.h"
#include "xrr_mounted_gun_sync.h"
#include "../net/xrr_net_manager.h"
#include "../net/xrr_net_rpc.h"
#include "../core/xrr_buf.h"
#include "../core/xrr_engine_bridge.h"
#include "Level.h"
#include "Actor.h"
#include "Car.h"
#include "CarWeapon.h"
#include <algorithm>

static constexpr u32 EMIT_PERIOD_MS  = 100;
static constexpr u32 FIRE_TIMEOUT_MS = 1000;
static constexpr u8  FLAG_FIRING     = 0x1;

static xr_vector<u16> s_guns;

// Peer: id → time of the last snapshot that had the gun firing.
static xr_hash_map<u16, u32> s_firing;

static u32 s_emit_accum = 0;

static void cease_fire(u16 id)
{
    if (!g_pGameLevel) return;
    if (CCar* car = smart_cast<CCar*>(Level().Objects.net_Find(id)))
        car->Action(CCarWeapon::eWpnFire, 0);
}

// Engine bridge

void xrr_on_car_weapon_spawn(u16 id)
{
    s_guns.push_back(id);
}

void xrr_on_car_weapon_destroy(u16 id)
{
    s_guns.erase(std::remove(s_guns.begin(), s_guns.end(), id), s_guns.end());
    s_firing.erase(id);
}

bool xrr_local_actor_mans(CHolderCustom* holder)
{
    if (!g_pGameLevel || !holder) return false;
    CActor* actor = smart_cast<CActor*>(Level().CurrentEntity());
    return actor && actor->Holder() == holder;
}

// Network

void xrr_mounted_gun_host_tick(u32 dt_ms, XrrNetManager* mgr)
{
    if (!mgr || !mgr->is_host() || !mgr->has_active_peers()) return;

    s_emit_accum += dt_ms;
    if (s_emit_accum < EMIT_PERIOD_MS) return;
    s_emit_accum %= EMIT_PERIOD_MS;

    if (!g_pGameLevel || s_guns.empty()) return;

    XrrWriter w;
    w.w_u8(0);  // count placeholder
    u8 count = 0;

    for (u16 id : s_guns)
    {
        CCar* car = smart_cast<CCar*>(Level().Objects.net_Find(id));
        bool  firing;
        float heading, pitch;
        if (!car || !car->xrr_weapon_state(firing, heading, pitch)) continue;

        w.w_u16(id);
        w.w_u8(firing ? FLAG_FIRING : 0);
        w.w_f32(heading);
        w.w_f32(pitch);
        if (++count == 0xFF) break;
    }

    if (count == 0) return;
    w.buf[0] = count;
    mgr->send_rpc_all_unreliable(XrrMsgType::MOUNTED_GUN_STATE, w.buf);
}

void xrr_handle_mounted_gun_state(XrrReader& rd)
{
    const u8 count = rd.r_u8();
    if (!rd.good() || !g_pGameLevel) return;

    // A snapshot that sat in the queue through a level load would start a burst
    // the host finished seconds ago.
    if (xrr_msg_queue_wait_ms() > FIRE_TIMEOUT_MS) return;

    const u32 now = Device.dwTimeGlobal;
    for (u8 i = 0; i < count; ++i)
    {
        const u16   id      = rd.r_u16();
        const bool  firing  = (rd.r_u8() & FLAG_FIRING) != 0;
        const float heading = rd.r_f32();
        const float pitch   = rd.r_f32();
        if (!rd.good()) return;

        CCar* car = smart_cast<CCar*>(Level().Objects.net_Find(id));
        if (!car) continue;
        if (xrr_local_actor_mans(car))
        {
            // The replay hands the gun over: one stop, then the trigger is the player's.
            if (s_firing.erase(id)) car->Action(CCarWeapon::eWpnFire, 0);
            continue;
        }

        car->Action(CCarWeapon::eWpnActivate, 1);
        car->SetParam(CCarWeapon::eWpnDesiredDir, Fvector2().set(heading, pitch));
        car->Action(CCarWeapon::eWpnFire, firing ? 1 : 0);

        if (firing) s_firing[id] = now;
        else        s_firing.erase(id);
    }
}

// The gun stays active, so its barrel finishes turning to the last direction given.
void xrr_mounted_gun_peer_tick()
{
    const u32 now = Device.dwTimeGlobal;
    for (auto it = s_firing.begin(); it != s_firing.end();)
    {
        if (now - it->second <= FIRE_TIMEOUT_MS) { ++it; continue; }
        cease_fire(it->first);
        it = s_firing.erase(it);
    }
}

void xrr_mounted_gun_sync_reset()
{
    for (auto& kv : s_firing)
        cease_fire(kv.first);
    s_firing.clear();
    s_emit_accum = 0;
}
