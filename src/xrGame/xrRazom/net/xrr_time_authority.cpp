// xrRazom — time authority: the change_game_time chokepoint (see
// xrr_engine_bridge.h) + host apply for TIME_ADVANCE_REQUEST.

#include "stdafx.h"
#include "xrr_net_manager.h"
#include "xrr_net_rpc.h"
#include "../core/xrr_engine_bridge.h"
#include "ai_space.h"
#include "alife_simulator.h"
#include "alife_time_manager.h"
#include "level.h"
#include "xrServer.h"
#include "game_sv_single.h"
#include "../../xrEngine/IGame_Persistent.h"
#include "../../xrEngine/Environment.h"

namespace
{
    bool s_time_sync_apply = false;   // peer's authorized apply in progress
    bool s_suppress        = false;   // travel wrap armed: drop the jump, both roles
    u8   s_armed_reason    = 0;       // 0 = disarmed; else forward the next blocked jump

    u32 s_next_block_log_ms = 0;
    u32 s_next_tf_block_log_ms = 0;   // separate: jump + tf blocks overlap during a surge
    constexpr u32 BLOCK_LOG_THROTTLE_MS = 5000;

    // Last accepted (conn, reason) — a double-fired mod hook can't stack jumps.
    constexpr u32 ADVANCE_DEBOUNCE_MS = 4000;
    u32 s_last_adv_conn   = 0;
    u8  s_last_adv_reason = 0;
    u32 s_last_adv_ms     = 0;
}

XrrTimeSyncApplyGuard::XrrTimeSyncApplyGuard() : m_prev(s_time_sync_apply)
{
    s_time_sync_apply = true;
}

XrrTimeSyncApplyGuard::~XrrTimeSyncApplyGuard()
{
    s_time_sync_apply = m_prev;
}

void xrr_time_suppress_arm()    { s_suppress = true; }
void xrr_time_suppress_disarm() { s_suppress = false; }

void xrr_time_advance_arm(u8 reason)  { s_armed_reason = reason; }
void xrr_time_advance_disarm()        { s_armed_reason = 0; }

bool xrr_time_advance_blocked(u32 days, u32 hours, u32 mins)
{
    if (s_time_sync_apply)
        return false;

    if (s_suppress && xrr_session_active())
    {
        Msg("[xrRazom][time] suppressed travel jump (d=%u h=%u m=%u) — travel is time-free in co-op",
            days, hours, mins);
        return true;
    }

    if (!xrr_is_peer_session())
        return false;

    if (s_armed_reason)
    {
        // Forward exactly what the caller computed (post-validation,
        // post-random), clamped to the host's h<=24 cap.
        u32 total_min = days * 1440 + hours * 60 + mins;
        u8  h = (total_min >= 24 * 60) ? 24 : u8(total_min / 60);
        u8  m = (h == 24) ? 0 : u8(total_min % 60);
        Msg("[xrRazom][time] forwarding blocked jump +%u:%02u to host (reason=%u)",
            h, m, s_armed_reason);
        if (XrrNetManager* mgr = XrrNetManager::get())
            mgr->rpc_time_advance_request(h, m, s_armed_reason);
        s_armed_reason = 0;
        return true;
    }

    if (Device.dwTimeGlobal >= s_next_block_log_ms)
    {
        Msg("[xrRazom][time] blocked peer-local change_game_time(d=%u h=%u m=%u) — "
            "world clock is host-owned", days, hours, mins);
        s_next_block_log_ms = Device.dwTimeGlobal + BLOCK_LOG_THROTTLE_MS;
    }
    return true;
}

void xrr_on_engine_time_advanced()
{
    if (!xrr_is_host() || !xrr_has_active_peers())
        return;
    if (XrrNetManager* mgr = XrrNetManager::get())
        mgr->rpc_time_changed();
}

bool xrr_time_factor_blocked(float tf)
{
    if (s_time_sync_apply)
        return false;
    if (!xrr_is_peer_session())
        return false;

    if (Device.dwTimeGlobal >= s_next_tf_block_log_ms)
    {
        Msg("[xrRazom][time] blocked peer-local set_time_factor(%.2f) — "
            "clock rate is host-owned", tf);
        s_next_tf_block_log_ms = Device.dwTimeGlobal + BLOCK_LOG_THROTTLE_MS;
    }
    return true;
}

void xrr_on_engine_time_factor_changed(float prev)
{
    if (!xrr_is_host() || !xrr_has_active_peers())
        return;
    const CALifeSimulator* alife = ai().get_alife();
    if (!alife)
        return;
    if (fsimilar(prev, alife->time_manager().time_factor()))
        return;  // watchdog & restores re-set the same value constantly
    if (XrrNetManager* mgr = XrrNetManager::get())
        mgr->rpc_time_changed();
}

bool xrr_device_time_factor_blocked(float requested)
{
    if (!xrr_session_active())
        return false;
    if (fsimilar(requested, 1.f))
        return false;  // restore-to-normal always allowed
    Msg("[xrRazom][time] engine slow-mo (time_factor %.3f) disabled in co-op", requested);
    return true;
}

bool xrr_time_advance_host_apply(u32 sender_conn, u8 hours, u8 mins, u8 reason)
{
    if (!xrr_is_host())
        return false;
    const bool known_reason =
        reason == XRR_TIME_ADV_FAST_TRAVEL || reason == XRR_TIME_ADV_WAIT_ITEM;
    if (hours > 24 || mins > 59 || !known_reason)
    {
        Msg("![xrRazom][time] TIME_ADVANCE_REQUEST rejected: h=%u m=%u reason=%u",
            hours, mins, reason);
        return false;
    }
    const u32 seconds = u32(hours) * 3600 + u32(mins) * 60;
    if (!seconds)
        return false;
    if (!g_pGameLevel || !ai().get_alife())
        return false;
    game_sv_Single* sv = smart_cast<game_sv_Single*>(Level().Server->game);
    if (!sv)
        return false;

    const u32 now = Device.dwTimeGlobal;
    if (s_last_adv_conn == sender_conn && s_last_adv_reason == reason &&
        now - s_last_adv_ms < ADVANCE_DEBOUNCE_MS)
    {
        Msg("[xrRazom][time] TIME_ADVANCE_REQUEST debounced (conn=%u reason=%u)",
            sender_conn, reason);
        return false;
    }
    s_last_adv_conn   = sender_conn;
    s_last_adv_reason = reason;
    s_last_adv_ms     = now;

    // Same jump vanilla change_game_time performs (level_script.cpp).
    g_pGamePersistent->Environment().ChangeGameTime(float(seconds));
    sv->alife().time_manager().change_game_time(seconds * 1000);
    Msg("[xrRazom][time] peer time advance applied +%u:%02u (reason=%u)", hours, mins, reason);

    xrr_on_engine_time_advanced();
    return true;
}
