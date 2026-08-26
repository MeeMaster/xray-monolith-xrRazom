#include "stdafx.h"
#include "pch_script.h"
#include "../core/xrr_lua_call.h"
#include "../core/xrr_engine_bridge.h"
#include "xrr_net_rpc.h"
#include "xrr_net_manager.h"
#include "../core/xrr_buf.h"
#include "ai_space.h"
#include "alife_simulator.h"
#include "alife_time_manager.h"
#include "Actor.h"
#include "ActorCondition.h"
#include "game_news.h"
#include "script_engine.h"
#include "../sync/xrr_news_i18n.h"
#include "../sync/xrr_zone_state_sync.h"
#include "../sync/xrr_mcm_sync.h"
#include "../player/xrr_player_manager.h"
#include <steam/isteamnetworkingsockets.h>

// ── Deferred GAME_NEWS broadcast ─────────────────────────────────────────────
// (moved out of script_game_object_inventory_owner.cpp — engine file keeps one
// bridge call, xrr_queue_game_news). Vanilla Lua calls set_sound_play and
// give_game_news in inconsistent order (send_tip: sound first; send_treasure:
// news first). We queue the broadcast and flush once per tick
// (xrr_tick_pending_news ← XrrNetManager::update) so the sound is always
// attached regardless of order.

static xr_string s_pending_news_sound;
void xrr_set_news_sound(LPCSTR sound) { s_pending_news_sound = sound ? sound : ""; }

struct PendingNewsBroadcast {
    // Caption/text are decompiled into string-table parts at QUEUE time —
    // synchronously with the Lua composition, while the translation journal
    // is fresh (see sync/xrr_news_i18n.h). Peers rebuild in their own locale.
    xr_vector<XrrNewsPart> caption_parts, text_parts;
    xr_string texture;
    u32 delay, show_time;
    u8  type;
};
static xr_vector<PendingNewsBroadcast> s_pending_news;

void xrr_tick_pending_news()
{
    if (s_pending_news.empty()) { s_pending_news_sound.clear(); return; }
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr) { s_pending_news.clear(); s_pending_news_sound.clear(); return; }

    for (auto& n : s_pending_news)
    {
        mgr->rpc_game_news(n.caption_parts, n.text_parts, n.texture.c_str(),
                           n.delay, n.show_time, n.type, s_pending_news_sound.c_str());
        s_pending_news_sound.clear();
    }
    s_pending_news.clear();
}

// ── Campfire toggle seam ─────────────────────────────────────────────────────
// Engine-bridge — called from CZoneCampfire::turn_on_script/turn_off_script,
// the single choke point every campfire toggle funnels through (player
// matches, NPC schemes, smart_terrain mass turn-off, bind_campfire's internal
// state machine). Replaces the old 1s Lua poller in xrr_patch_activatables.
// Peers apply idempotently in OnPlayerInteracted, so the extra copy an
// originating peer gets back (dispatch relay + this seam) is harmless.

void xrr_on_campfire_toggle(u16 campfire_id, bool turned_on)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr)                     return;
    if (!mgr->is_host())          return;
    if (!mgr->has_active_peers()) return;

    mgr->rpc_interact(campfire_id, /*type=*/0, turned_on);
}

// Engine-bridge (_give_news): queue a host→peers GAME_NEWS broadcast.
// No-op on peer / solo / when the MCM news-broadcast toggle is off.
void xrr_queue_game_news(LPCSTR caption, LPCSTR text, LPCSTR texture_name,
                         int delay, int show_time, int type)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_host() || !mgr->is_session_active() || !mgr->news_broadcast())
        return;

    PendingNewsBroadcast nb;
    XrrNewsI18n::decompile(caption, nb.caption_parts);
    XrrNewsI18n::decompile(text,    nb.text_parts);
    nb.texture   = texture_name;
    nb.delay     = static_cast<u32>(delay);
    nb.show_time = static_cast<u32>(show_time);
    nb.type      = static_cast<u8>(type);
    s_pending_news.push_back(std::move(nb));
}

void xrr_receive_game_news(LPCSTR caption, LPCSTR text, LPCSTR texture_name,
                           int delay, int show_time, int type, LPCSTR sound)
{
    CActor* act = Actor();
    if (!act) return;
    if (!texture_name || !*texture_name) return;

    GAME_NEWS_DATA nd;
    nd.m_type       = static_cast<GAME_NEWS_DATA::eNewsType>(type);
    nd.news_caption = caption;
    nd.news_text    = text;
    nd.texture_name = texture_name;
    if (show_time != 0)
        nd.show_time = show_time;

    if (delay == 0)
        act->AddGameNews(nd);
    else
        act->AddGameNews_deffered(nd, delay);

    if (sound && *sound)
    {
        luabind::functor<void> fn;
        if (ai().script_engine().functor("xr_sound.set_sound_play", fn))
            fn(act->ID(), sound);
    }
}

// ── World / gameplay message handlers ────────────────────────────────────────

// INTERACT carries campfire (type 0) and button (type 2) bools. Doors moved to the
// dedicated DOOR_STATE message (section-string, applied via switch_to_section).
static void handle_interact(lua_State* L, XrrReader& rd)
{
    u32  obj_id = rd.r_u32();
    u8   t      = rd.r_u8();
    bool state  = rd.r_bool();

    if (t == 2)
    {
        lua_pushnumber(L, 0);
        lua_pushnumber(L, obj_id);
        lua_pushboolean(L, state);
        xrr_lua_call_safe(L, "OnPlayerSwitchButton", 3);
    }
    else
    {
        lua_pushnumber(L, 0);
        lua_pushnumber(L, t);
        lua_pushnumber(L, obj_id);
        lua_pushboolean(L, state);
        xrr_lua_call_safe(L, "OnPlayerInteracted", 4);
    }
}

// WORLD_USE_INTENT — peer → host use-verb envelope, never relayed. The host
// gate is defensive (routing is already peer→host only). Verb resolution — and
// the fixture-online question — belongs to the Lua registry: see
// xrr_use_intent.script and docs/plans/xrr_peer_use_intent_seam.md.
static void handle_use_intent(lua_State* L, XrrReader& rd, HSteamNetConnection sender)
{
    XrrStrView verb   = rd.r_str();
    u32        obj_id = rd.r_u32();
    u8         state  = rd.r_u8();
    XrrStrView args   = rd.r_str();
    if (!rd.good()) return;

    auto* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_host())
    {
        Msg("![xrRazom][use] intent reached a peer — dropped");
        return;
    }

    const u64 netid = mgr->get_player_manager()->netid_by_conn(sender);
    Msg("[xrRazom][use] ← verb=%.*s obj=%u from=%llu",
        (int)verb.len, verb.ptr, obj_id, netid);

    lua_pushlstring(L, verb.ptr, verb.len);
    lua_pushnumber(L, obj_id);
    lua_pushnumber(L, state);
    lua_pushlstring(L, args.ptr, args.len);
    xrr_lua_push_u64_str(L, netid);
    xrr_lua_call_safe(L, "OnWorldUseIntent", 5);
}

// Runtime door state — section-string apply, mirroring the join-time door path.
static void handle_door_state(lua_State* L, XrrReader& rd)
{
    u32        obj_id  = rd.r_u32();
    XrrStrView section = rd.r_str();
    if (!rd.good()) return;

    lua_pushnumber(L, obj_id);
    lua_pushlstring(L, section.ptr, section.len);
    xrr_lua_call_safe(L, "OnPlayerOpenDoorSection", 2);
}

static void handle_radio_channel_state(lua_State* L, XrrReader& rd)
{
    u8         channel = rd.r_u8();
    u8         kind    = rd.r_u8();
    XrrStrView name    = rd.r_str();
    if (!rd.good()) return;

    lua_pushnumber(L, channel);
    lua_pushnumber(L, kind);
    lua_pushlstring(L, name.ptr, name.len);
    xrr_lua_call_safe(L, "OnRadioChannelState", 3);
}

static void handle_sound(lua_State* L, XrrReader& rd)
{
    XrrStrView name  = rd.r_str();
    float      x     = rd.r_f32();
    float      y     = rd.r_f32();
    float      z     = rd.r_f32();
    u32        se_id = rd.r_u32();

    lua_pushlstring(L, name.ptr, name.len);
    lua_createtable(L, 0, 3);
    lua_pushnumber(L, x); lua_setfield(L, -2, "x");
    lua_pushnumber(L, y); lua_setfield(L, -2, "y");
    lua_pushnumber(L, z); lua_setfield(L, -2, "z");
    lua_pushnumber(L, se_id);
    xrr_lua_call_safe(L, "OnPlaySound", 3);
}

static void handle_emission(lua_State* L, XrrReader& rd)
{
    bool is_psy = rd.r_bool();
    bool active = rd.r_bool();
    // Trailing inited_time anchor (protocol >= 23): Y/M/D/h/mi/s.
    u32 y = 0, mo = 0, d = 0, h = 0, mi = 0, s = 0;
    if (rd.end - rd.p >= 7)
    {
        y = rd.r_u16(); mo = rd.r_u8(); d = rd.r_u8();
        h = rd.r_u8();  mi = rd.r_u8(); s = rd.r_u8();
    }
    // Schedule tail (protocol >= 88): countdown to the *next* emission, sent
    // even at rest. ay == 0 = the host has no schedule; the peer skips the apply.
    u32 delta = 0, ay = 0, amo = 0, ad = 0, ah = 0, ami = 0, as = 0;
    if (rd.end - rd.p >= 11)
    {
        delta = rd.r_u32();
        ay = rd.r_u16(); amo = rd.r_u8(); ad = rd.r_u8();
        ah = rd.r_u8();  ami = rd.r_u8(); as = rd.r_u8();
    }

    lua_pushboolean(L, is_psy);
    lua_pushboolean(L, active);
    lua_pushnumber(L, y);  lua_pushnumber(L, mo); lua_pushnumber(L, d);
    lua_pushnumber(L, h);  lua_pushnumber(L, mi); lua_pushnumber(L, s);
    lua_pushnumber(L, delta);
    lua_pushnumber(L, ay); lua_pushnumber(L, amo); lua_pushnumber(L, ad);
    lua_pushnumber(L, ah); lua_pushnumber(L, ami); lua_pushnumber(L, as);
    xrr_lua_call_safe(L, "OnEmissionPsy", 15);
}

static void handle_despawn_request(lua_State* L, XrrReader& rd)
{
    u32 server_id = rd.r_u32();
    lua_pushnumber(L, server_id);
    xrr_lua_call_safe(L, "OnEntityDespawnRequest", 1);
}

static void handle_time_sync(lua_State* L, XrrReader& rd)
{
    if (rd.end - rd.p >= 12)
    {
        u64   host_time_ms  = rd.r_u64();
        float host_tf       = rd.r_f32();
        // Optional trailing flag set only by the join-phase time_sync (see
        // xrr_join_sync.cpp). The post-sleep broadcast omits it.
        bool  is_join       = (rd.end - rd.p >= 1) ? (rd.r_u8() != 0) : false;
        u64   local_time_ms = ai().get_alife()
            ? ai().alife().time_manager().game_time() : 0;

        // host_time_ms was stamped when the host wrote the message, but both
        // clocks kept running while it sat in the inbound queue — seconds of it
        // during a join bulk. Comparing a stale host stamp against a live local
        // clock under-reads the gap by exactly the host's advance over that
        // wait, and the peer settles that far behind for good. Transit is not
        // measured, so the estimate errs low: the peer can end up slightly
        // behind, never ahead of, the host.
        const u32 queue_wait_ms = xrr_msg_queue_wait_ms();
        const u64 host_now_ms   = host_time_ms +
            static_cast<u64>(double(host_tf) * double(queue_wait_ms));

        const s64 delta_ms = static_cast<s64>(host_now_ms) - static_cast<s64>(local_time_ms);
        if (delta_ms > 0)
            xrr_apply_clock_delta_ms(static_cast<u64>(delta_ms));
        Msg("[xrRazom][time] TIME_SYNC %+.3f game-sec (queue wait %u ms, tf=%.1f, join=%d)",
            double(delta_ms) / 1000.0, queue_wait_ms, host_tf, int(is_join));

        // Lua no longer performs the jump — level.change_game_time cannot carry
        // seconds. It still owns the sleep-drain latches and the time factor.
        lua_pushnumber(L, static_cast<lua_Number>(delta_ms) / 1000.0);
        lua_pushnumber(L, host_tf);
        {
            XrrTimeSyncApplyGuard guard;  // lets OnTimeChanged's set_time_factor pass the chokepoint
            xrr_lua_call_safe(L, "OnTimeChanged", 2);
        }

        // On join the clock just fast-forwarded by the host's elapsed playtime.
        // Rebaseline the local actor's condition clock so the next condition tick
        // computes ~0 game-time delta instead of one giant satiety/health/power step
        // (the "hunger kills the peer on join" bug). Scoped to join only: the
        // post-sleep sync keeps vanilla hunger drain.
        if (is_join)
        {
            if (CActor* actor = Actor())
                actor->conditions().XrrResetConditionTimeBaseline();
        }
    }
    else
    {
        xrr_lua_call_safe(L, "OnTimeChanged", 0);
    }
}

// Apply + debounce + broadcast live in xrr_time_authority.cpp; the Lua call
// sets the time_forwarded latches and lets per-reason patches react
// (e.g. xrr_patch_wait's party-wide fade).
static void handle_time_advance_request(lua_State* L, XrrReader& rd, HSteamNetConnection sender)
{
    const u16 minutes = rd.r_u16();
    const u8  reason  = rd.r_u8();
    if (!rd.good()) return;

    auto* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_host())
    {
        Msg("![xrRazom][time] TIME_ADVANCE_REQUEST reached a peer — dropped");
        return;
    }
    if (!xrr_time_advance_host_apply(u32(sender), minutes, reason))
        return;

    lua_pushinteger(L, minutes);
    lua_pushinteger(L, reason);
    xrr_lua_call_safe(L, "OnTimeAdvanced", 2);
}

static void handle_weather_sync(lua_State* L, XrrReader& rd)
{
    bool changed = rd.r_bool();
    lua_pushboolean(L, changed);
    if (rd.end - rd.p >= 2)
    {
        XrrStrView name = rd.r_str();
        lua_pushlstring(L, name.ptr, name.len);
        xrr_lua_call_safe(L, "OnWeatherChanged", 2);
    }
    else
    {
        xrr_lua_call_safe(L, "OnWeatherChanged", 1);
    }
}

static void handle_emission_sync_with(lua_State* L, XrrReader& rd)
{
    u64  netid   = rd.r_u64();
    bool is_psy  = rd.r_bool();
    bool active  = rd.r_bool();
    // Trailing inited_time anchor (protocol >= 23): Y/M/D/h/mi/s.
    u32 y = 0, mo = 0, d = 0, h = 0, mi = 0, s = 0;
    if (rd.end - rd.p >= 7)
    {
        y = rd.r_u16(); mo = rd.r_u8(); d = rd.r_u8();
        h = rd.r_u8();  mi = rd.r_u8(); s = rd.r_u8();
    }
    // Schedule tail (protocol >= 88) — the join seed for the next emission's
    // countdown. ay == 0 = the host has no schedule; the peer skips the apply.
    u32 delta = 0, ay = 0, amo = 0, ad = 0, ah = 0, ami = 0, as = 0;
    if (rd.end - rd.p >= 11)
    {
        delta = rd.r_u32();
        ay = rd.r_u16(); amo = rd.r_u8(); ad = rd.r_u8();
        ah = rd.r_u8();  ami = rd.r_u8(); as = rd.r_u8();
    }

    xrr_lua_push_u64_str(L, netid);   // steam64 → string (precision)
    lua_pushboolean(L, is_psy);
    lua_pushboolean(L, active);
    lua_pushnumber(L, y);  lua_pushnumber(L, mo); lua_pushnumber(L, d);
    lua_pushnumber(L, h);  lua_pushnumber(L, mi); lua_pushnumber(L, s);
    lua_pushnumber(L, delta);
    lua_pushnumber(L, ay); lua_pushnumber(L, amo); lua_pushnumber(L, ad);
    lua_pushnumber(L, ah); lua_pushnumber(L, ami); lua_pushnumber(L, as);
    xrr_lua_call_safe(L, "OnEmissionPsyTarget", 16);
}

static void handle_game_news(XrrReader& rd)
{
    xr_vector<XrrNewsPart> caption_parts, text_parts;
    if (!XrrNewsI18n::read_parts(rd, caption_parts)) return;
    if (!XrrNewsI18n::read_parts(rd, text_parts))    return;
    XrrStrView texture   = rd.r_str();
    u32        delay     = rd.r_u32();
    u32        show_time = rd.r_u32();
    u8         type      = rd.r_u8();
    XrrStrView sound     = rd.good() ? rd.r_str() : XrrStrView{};
    if (!rd.good()) return;

    // Rebuild in THIS machine's locale; unmatched parts carry the
    // host-rendered text, so the worst case equals the old literal payload.
    const xr_string s_caption = XrrNewsI18n::rebuild(caption_parts);
    const xr_string s_text    = XrrNewsI18n::rebuild(text_parts);
    xr_string s_texture(texture.ptr, texture.len);
    xr_string s_sound  (sound.ptr,   sound.len);

    xrr_receive_game_news(s_caption.c_str(), s_text.c_str(), s_texture.c_str(),
                          static_cast<int>(delay), static_cast<int>(show_time),
                          static_cast<int>(type), s_sound.c_str());
}

static void handle_hud_timer(lua_State* L, XrrReader& rd)
{
    u8         action    = rd.r_u8();
    XrrStrView timer_id  = rd.r_str();
    XrrStrView string_id = rd.r_str();
    u8         type      = rd.r_u8();
    u32        value_ms  = rd.r_u32();
    if (!rd.good()) return;

    lua_pushnumber(L, action);
    lua_pushlstring(L, timer_id.ptr, timer_id.len);
    lua_pushlstring(L, string_id.ptr, string_id.len);
    lua_pushnumber(L, type);
    lua_pushnumber(L, value_ms);
    xrr_lua_call_safe(L, "OnHudTimer", 5);
}

static void handle_world_effector(lua_State* L, XrrReader& rd)
{
    u8         kind  = rd.r_u8();
    XrrStrView name  = rd.r_str();
    u16        id    = rd.r_u16();
    u8         loop  = rd.r_u8();
    float      param = rd.r_f32();
    if (!rd.good()) return;

    lua_pushnumber(L, kind);
    lua_pushlstring(L, name.ptr, name.len);
    lua_pushnumber(L, id);
    lua_pushnumber(L, loop);
    lua_pushnumber(L, param);
    xrr_lua_call_safe(L, "OnWorldEffector", 5);
}

static void handle_peer_screen_msg(lua_State* L, XrrReader& rd)
{
    const u8 kind = rd.r_u8();
    XrrStrView arg = rd.r_str();
    if (!L) return;
    lua_pushnumber(L, kind);
    lua_pushlstring(L, arg.ptr, arg.len);
    xrr_lua_call_safe(L, "OnPeerScreenMsg", 2);
}

static void handle_anomaly_zones_sync(lua_State* L, XrrReader& rd)
{
    const u16 zone_count = rd.r_u16();
    for (u16 i = 0; i < zone_count; ++i)
    {
        const u16 zone_id  = rd.r_u16();
        const u8  layer    = rd.r_u8();
        if (!rd.good()) break;

        lua_pushnumber(L, zone_id);
        lua_pushnumber(L, layer);
        xrr_lua_call_safe(L, "OnAnomalyZoneLayer", 2);
    }
}

// ── Pulse anomaly ("The Pulse") ──────────────────────────────────────────────

// Replay a remote sky-thunderbolt strike, then (on host) re-broadcast it to the
// other peers — the any↔any fan-out shared with ROUTE_OPENED.  The Lua handler
// gates on the recipient's current level + per-hit distance, so an off-level or
// distant peer simply ignores it.
static void handle_pulse_anomaly(lua_State* L, XrrReader& rd, HSteamNetConnection sender)
{
    XrrStrView level = rd.r_str();
    float x = rd.r_f32();
    float y = rd.r_f32();
    float z = rd.r_f32();
    if (!rd.good()) return;

    lua_pushlstring(L, level.ptr, level.len);
    lua_pushnumber(L, x);
    lua_pushnumber(L, y);
    lua_pushnumber(L, z);
    xrr_lua_call_safe(L, "OnPulseAnomaly", 4);

    auto* mgr = XrrNetManager::get();
    if (mgr && mgr->is_host() && sender != k_HSteamNetConnection_Invalid)
    {
        xr_string lvl(level.ptr, level.len);
        mgr->rpc_pulse_anomaly(lvl.c_str(), x, y, z, sender);
    }
}

// ── Mines sync ───────────────────────────────────────────────────────────────

// Peer → host: forward plant_bomb action. Host's Lua handler alife_creates the
// _blow entity and registers it in txr_mines._mines (trigger runs host-only).
static void handle_peer_mine_plant(lua_State* L, XrrReader& rd)
{
    XrrStrView section = rd.r_str();
    u8         mode    = rd.r_u8();
    u8         delay   = rd.r_u8();
    float      x       = rd.r_f32();
    float      y       = rd.r_f32();
    float      z       = rd.r_f32();
    u32        lvid    = rd.r_u32();
    u16        gvid    = rd.r_u16();
    lua_pushlstring(L, section.ptr, section.len);
    lua_pushnumber(L, mode);
    lua_pushnumber(L, delay);
    lua_pushnumber(L, x);
    lua_pushnumber(L, y);
    lua_pushnumber(L, z);
    lua_pushnumber(L, lvid);
    lua_pushnumber(L, gvid);
    xrr_lua_call_safe(L, "OnPeerMinePlant", 8);
}

// Host → peer: end this peer's session. Reasons: 0 = host ended/quit,
// 1 = host loaded a save that doesn't contain this peer.
//
// Order matters: clear level mirrors first, then surface the message to Lua
// (so the user-facing dialog populates while alife is still valid), then
// schedule the GNS teardown for the next tick. Running end_session() inline
// would leave the rest of this dispatch batch operating on half-torn state.
static void handle_session_reset(lua_State* L, XrrReader& rd)
{
    const u8 reason = rd.good() ? rd.r_u8() : 0;
    Msg("[xrRazom] SESSION_RESET received — reason=%u", reason);

    auto* mgr = XrrNetManager::get();
    if (!mgr) return;

    mgr->reset_level_state();

    if (L)
    {
        lua_pushnumber(L, reason);
        xrr_lua_call_safe(L, "OnSessionReset", 1);
    }

    if (!mgr->is_host())
        mgr->request_session_reset();
}

// ── Dispatcher ───────────────────────────────────────────────────────────────

bool xrr_dispatch_world_msg(lua_State* L, XrrMsgType type, XrrReader& rd,
                            HSteamNetConnection sender, const xr_vector<u8>& raw)
{
    switch (type)
    {
    case XrrMsgType::INTERACT:
        handle_interact(L, rd);
        {
            auto* mgr = XrrNetManager::get();
            if (mgr && mgr->is_host())
                mgr->relay_raw_reliable_except(sender, raw);
        }
        return true;
    case XrrMsgType::DOOR_STATE:
        handle_door_state(L, rd);
        {
            auto* mgr = XrrNetManager::get();
            if (mgr && mgr->is_host())
                mgr->relay_raw_reliable_except(sender, raw);
        }
        return true;
    case XrrMsgType::WORLD_USE_INTENT:  handle_use_intent(L, rd, sender); return true;
    case XrrMsgType::SOUND:             handle_sound(L, rd); return true;
    case XrrMsgType::RADIO_CHANNEL_STATE: handle_radio_channel_state(L, rd); return true;
    case XrrMsgType::EMISSION:          handle_emission(L, rd); return true;
    case XrrMsgType::DESPAWN_REQUEST:   handle_despawn_request(L, rd); return true;
    case XrrMsgType::TIME_SYNC:         handle_time_sync(L, rd); return true;
    case XrrMsgType::TIME_ADVANCE_REQUEST: handle_time_advance_request(L, rd, sender); return true;
    case XrrMsgType::WEATHER_SYNC:      handle_weather_sync(L, rd); return true;
    case XrrMsgType::EMISSION_SYNC_WITH: handle_emission_sync_with(L, rd); return true;
    case XrrMsgType::GAME_NEWS:         handle_game_news(rd); return true;
    case XrrMsgType::WORLD_HUD_TIMER:   handle_hud_timer(L, rd); return true;
    case XrrMsgType::WORLD_EFFECTOR:    handle_world_effector(L, rd); return true;
    case XrrMsgType::PEER_SCREEN_MSG:   handle_peer_screen_msg(L, rd); return true;
    case XrrMsgType::ANOMALY_ZONES_SYNC: handle_anomaly_zones_sync(L, rd); return true;
    case XrrMsgType::ZONE_STATE:         XrrZoneStateSync::handle(rd); return true;
    case XrrMsgType::MCM_AUTHORITY:      XrrMcmSync::handle(L, rd); return true;
    case XrrMsgType::PULSE_ANOMALY:      handle_pulse_anomaly(L, rd, sender); return true;
    case XrrMsgType::PEER_MINE_PLANT:    handle_peer_mine_plant(L, rd); return true;
    case XrrMsgType::SESSION_RESET:      handle_session_reset(L, rd); return true;
    default:
        return false;
    }
}
