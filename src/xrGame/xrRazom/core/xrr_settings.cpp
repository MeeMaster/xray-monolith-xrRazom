#include "stdafx.h"
#include "xrr_settings.h"
#include "xrr_engine_bridge.h"           // xrr_nameplates_set_show
#include "../net/xrr_net_manager.h"      // set_draw_player_marks, set_nickname
#include "../net/xrr_net_health.h"       // xrr::nethealth::set_show
#include "../sync/xrr_chat.h"            // xrr_chat_set_sound
#include "../sync/xrr_rename_sync.h"     // xrr_request_name_change
#include "../../../xrEngine/xr_ioconsole.h"

// ── The store ─────────────────────────────────────────────────────────────────
// These initialisers are the only defaults xrRazom has. They reproduce the MCM
// defaults they replace, so an install that never had the old options set is
// byte-identical in behaviour.
Flags32  g_xrr_flags = { XRR_SET_HOST_STEAM | XRR_SET_ALLOW_PEER_SAVE_LOAD
                       | XRR_SET_SYNC_TELEPORT | XRR_SET_SHOW_MARKS
                       | XRR_SET_SHOW_NAMES | XRR_SET_SHOW_PLAYERS_HP
                       | XRR_SET_SHOW_NET_HEALTH | XRR_SET_CHAT_ENABLE
                       | XRR_SET_CHAT_SOUND
                       | XRR_SET_PARTY_FAST_TRAVEL };
int      g_xrr_host_lan_port  = 27015;
int      g_xrr_max_players    = 3;
int      g_xrr_teleport_radius = 30;
int      g_xrr_gather_radius  = 10;
int      g_xrr_tag_duration   = 60;
string64 g_xrr_player_name    = "Player";

// ── Appliers ──────────────────────────────────────────────────────────────────
// Only the values something else caches need one; everything else is read
// straight off the variable at the point of use.

namespace {

void apply_map_spots()
{
    // Needs the singleton — it walks the player-dummy registry — so it is inert
    // during the user.ltx replay. The manager's constructor seeds m_show_marks
    // from the variable instead, which is the state this edge-driven setter
    // compares against. set_draw_player_marks also self-guards on g_pGameLevel.
    if (XrrNetManager* mgr = XrrNetManager::get())
        mgr->set_draw_player_marks(xrr_setting(XRR_SET_SHOW_MARKS),
                                   xrr_setting(XRR_SET_SHOW_NAMES));
}

} // namespace

void xrr_settings_on_flag_changed(u32 mask)
{
    switch (mask)
    {
    case XRR_SET_SHOW_MARKS:      apply_map_spots(); break;
    case XRR_SET_SHOW_NAMES:      xrr_nameplates_set_show(xrr_setting(mask)); break;
    case XRR_SET_SHOW_NET_HEALTH: xrr::nethealth::set_show(xrr_setting(mask)); break;
    case XRR_SET_CHAT_SOUND:      xrr_chat_set_sound(xrr_setting(mask)); break;
    case XRR_SET_FRIENDLY_FIRE:
        // FF has no cache — the host reads the variable through
        // xrr_friendly_fire() at the one gate that governs every PvP path. The
        // line is here because a PvP rule flip is worth one log entry per session.
        Msg("[xrRazom] friendly_fire = %s", xrr_setting(mask) ? "on" : "off");
        break;
    case XRR_SET_SKIP_MOD_CHECK:
        Msg("![xrRazom] skip_mod_check = %s (UNSUPPORTED when on: peers with a "
            "different mod set are admitted)", xrr_setting(mask) ? "on" : "off");
        break;
    default: break;   // read at point of use — nothing to push
    }
}

void xrr_settings_apply_all()
{
    xrr_nameplates_set_show(xrr_setting(XRR_SET_SHOW_NAMES));
    xrr::nethealth::set_show(xrr_setting(XRR_SET_SHOW_NET_HEALTH));
    xrr_chat_set_sound(xrr_setting(XRR_SET_CHAT_SOUND));
}

// ── Player name ───────────────────────────────────────────────────────────────

void xrr_settings_persist_player_name(const char* name)
{
    xr_strcpy(g_xrr_player_name, sizeof(g_xrr_player_name), name ? name : "");
    if (Console) Console->Execute("cfg_save");
}

void xrr_settings_on_player_name_changed()
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr) return;   // startup replay — the constructor seeds from the variable

    if (0 == xr_strcmp(g_xrr_player_name, mgr->get_nickname())) return;

    if (!mgr->is_session_active())
    {
        mgr->set_nickname(g_xrr_player_name);   // "" coerces to "Player"
        return;
    }

    // In-session the nickname is the host's peer_db identity key, so it can only
    // change through the host-validated rename. The result comes back through
    // xrr_rename_sync, which writes the accepted name into the variable (or
    // rolls it back on a reject).
    if (!mgr->is_join_complete())
    {
        // Mid-join (Phase A): the host would drop the request. Put the name in
        // use back in the box rather than leave it showing one that never took.
        xrr_settings_persist_player_name(mgr->get_nickname());
        Msg("[xrRazom][rename] request dropped: join not complete");
        return;
    }
    xrr_request_name_change(g_xrr_player_name);
}
