#include "stdafx.h"
#include "pch_script.h"
#include "xrr_net_manager.h"
#include "xrr_info_filter.h"        // BlockInfoPortion (mod extension hook)
#include "xrr_steam.h"              // xrr_steam_ready (transport==Steam predicate)
#include "../core/xrr_buf.h"
#include "../core/xrr_lua_call.h"   // xrr_str_to_u64
#include "../core/xrr_engine_bridge.h"  // xrr_set_peer_dialog_active
#include "../player/xrr_player_manager.h"
#include "../player/xrr_player_sync.h"
#include "../player/xrr_peer_avatar.h"
#include "Level.h"
#include "Actor.h"
#include "InventoryOwner.h"
#include "../sync/xrr_container_sync.h"
#include "../sync/xrr_possession.h"       // xrr_intent_inflight (4b Cond_Move veto)
#include "../sync/xrr_mcm_sync.h"        // host-authored MCM overlay (Set*/Overlay* bindings)
#include "../sync/xrr_pda_sync.h"
#include "../sync/xrr_npc_lock.h"
#include "../sync/xrr_entity_release.h"  // xrr_release_entity (online-safe teardown)
#include "../sync/xrr_send_to_peer.h"     // xrr_spawn_section_into_actor (arena loadout)
#include "../sync/xrr_chat.h"             // co-op text chat send / input-open flag
#include "../sync/xrr_rename_sync.h"      // mid-session rename request (PLAYER_NAME_CHANGE)
#include "../sync/xrr_relation_sync.h"    // disguise v2: host-side proxy accessors / expose
#include "../sync/xrr_world_items.h"      // xrr_mark_planted_explosive (mine sync)
#include "../sync/xrr_world_seed.h"       // xrr_mark_se_object_dirty (se_save_var wrap)
#include "../sync/xrr_squad_sync.h"       // squad-registry task anchor (Phase 2)
#include "../sync/xrr_news_i18n.h"        // Pack/UnpackI18nText (locale-portable text blobs)
#include "../sync/xrr_wounded.h"          // wounded flags + rescue kUSE intercept
#include "ai_space.h"
#include "level_graph.h"
#include "game_level_cross_table.h"
#include "alife_simulator.h"         // PinShadow: se lookup for shadow anchors
#include "alife_object_registry.h"
#include "xrServer_Objects_ALife.h"
#include <iterator>  // std::advance for unordered_set iteration in send-to enum

void xrr_set_news_sound(LPCSTR sound);

using namespace luabind;

// ─── Shorthand ────────────────────────────────────────────────────────
static XrrNetManager* M() { return XrrNetManager::instance(); }

// ─── XrrNet() — session / connection singleton ────────────────────────
static XrrNetManager* lua_XrrNet() { return M(); }

static bool   lua_IsListening(XrrNetManager* m)  { return m->get_server()->is_socket_open(); }
static bool   lua_IsConnected(XrrNetManager* m)   { return m->get_client()->is_connected(); }
// True only when the Steam SDK transport came up (overlay/friends P2P available).
// Lua uses this to report which transport a started host session is actually on.
static bool   lua_IsSteamMode(XrrNetManager*)     { return xrr_steam_ready(); }

// Locale-portable text blobs for Lua-owned channels (e.g. the task-offer
// preview table inside the quest-list blob): the HOST packs a composed string
// into decompiled xrr_news_i18n parts (hex, marker-prefixed) right after the
// vanilla composition ran — the translation journal is still fresh — and the
// PEER unpacks at display time, rebuilding in its own locale. Unpack passes
// anything without the marker through unchanged, so plain strings stay valid.
static const char* XRR_I18N_PFX = "XRRI18N1:";

static const char* lua_net_pack_i18n_text(XrrNetManager*, pcstr text)
{
    static xr_string out;
    xr_vector<XrrNewsPart> parts;
    XrrNewsI18n::decompile(text ? text : "", parts);
    XrrWriter w;
    XrrNewsI18n::write_parts(w, parts);
    out = XRR_I18N_PFX;
    char hx[3];
    for (const u8 b : w.buf)
    {
        std::snprintf(hx, sizeof(hx), "%02x", b);
        out += hx;
    }
    return out.c_str();
}

static int xrr_hex_nibble(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static const char* lua_net_unpack_i18n_text(XrrNetManager*, pcstr blob)
{
    static xr_string out;
    out = blob ? blob : "";
    const size_t pfx = std::strlen(XRR_I18N_PFX);
    if (out.size() < pfx || 0 != std::strncmp(out.c_str(), XRR_I18N_PFX, pfx))
        return out.c_str();  // not a packed blob — passthrough

    xr_vector<u8> bytes;
    bytes.reserve((out.size() - pfx) / 2);
    for (size_t i = pfx; i + 1 < out.size(); i += 2)
    {
        const int hi = xrr_hex_nibble(out[i]);
        const int lo = xrr_hex_nibble(out[i + 1]);
        if (hi < 0 || lo < 0) return out.c_str();  // corrupt — passthrough
        bytes.push_back(static_cast<u8>((hi << 4) | lo));
    }
    XrrReader rd(bytes.data(), bytes.size());
    xr_vector<XrrNewsPart> parts;
    if (!XrrNewsI18n::read_parts(rd, parts))
        return out.c_str();
    out = XrrNewsI18n::rebuild(parts);
    return out.c_str();
}

// Achievement sync — locally-originated earn.  Lua's
// actor_on_achievement_earned hook (registered in xrr_callbacks.script) calls
// this after vanilla applied its own rewards.  Suppressed inside a remote-apply
// scope by rpc_achievement_earned's m_applying_remote_achievement check.
static void   lua_SendAchievementEarned(XrrNetManager* m, pcstr name)
                                                  { m->rpc_achievement_earned(name); }
static bool   lua_IsApplyingRemoteAchievement(XrrNetManager* m)
                                                  { return m->m_applying_remote_achievement; }

// True while a synced info portion is being applied to the local actor (set by
// the info-portion receive handler's InfoPortionApplyScope). Lets the Lua
// actor_on_info_callback hook tell an info this client ORIGINATED (local dialog/
// action) from one received over the wire — used to attribute restrictor-given
// quest items to the player who triggered them (xrr_patch_quest_story_effects).
static bool   lua_IsApplyingRemoteInfo(XrrNetManager* m)
                                                  { return m->m_applying_remote_info_portion; }

// Route discovery sync — locally-originated open.  xrr_patch_routes.script's
// txr_routes.open_route wrapper calls this after the route was applied locally.
// No reflexive guard: the inbound apply path calls the saved original
// open_route, never the wrapper, so this only fires on genuine local opens.
static void   lua_SendRouteOpened(XrrNetManager* m, pcstr map1, pcstr map2)
                                                  { m->rpc_route_opened(map1, map2); }

// Encyclopedia sync — locally-originated unlock.  xrr_patch_encyclopedia's
// unlock_note/unlock_article wrappers call this after the vanilla original
// returned true (new unlock).  No reflexive guard: the inbound apply path
// calls the saved originals, never the wrappers, so this only fires on
// genuine local unlocks.
static void   lua_SendEncyclopediaUnlocked(XrrNetManager* m, pcstr section)
                                                  { m->rpc_encyclopedia_unlocked(section); }

// Host-authored MCM configuration. The Set*/Remove pair is the host's authoring
// half (xrr_mcm_authority.script walks its own MCM tree and pushes the declared
// keys); Flush ships everything touched since the last call. The McmOverlay*
// accessors are the peer's read half, consumed by the axr_main.config wrap in
// modxml_xrr_mcm_authority.script and by the MCM panel lock. Paths and values
// are plain scalars — no u64 anywhere.
static void   lua_McmAuthoritySetBool  (XrrNetManager*, pcstr path, bool v)
                                                  { XrrMcmSync::set_bool(path, v); }
static void   lua_McmAuthoritySetNumber(XrrNetManager*, pcstr path, double v)
                                                  { XrrMcmSync::set_number(path, v); }
static void   lua_McmAuthoritySetString(XrrNetManager*, pcstr path, pcstr v)
                                                  { XrrMcmSync::set_string(path, v); }
static void   lua_McmAuthorityRemove   (XrrNetManager*, pcstr path)
                                                  { XrrMcmSync::remove(path); }
static void   lua_McmAuthorityFlush    (XrrNetManager*)
                                                  { XrrMcmSync::flush(); }
static int    lua_McmOverlayTag        (XrrNetManager*, pcstr path)
                                                  { return XrrMcmSync::overlay_tag(path); }
static bool   lua_McmOverlayBool       (XrrNetManager*, pcstr path)
                                                  { return XrrMcmSync::overlay_bool(path); }
static double lua_McmOverlayNumber     (XrrNetManager*, pcstr path)
                                                  { return XrrMcmSync::overlay_number(path); }
static pcstr  lua_McmOverlayString     (XrrNetManager*, pcstr path)
                                                  { return XrrMcmSync::overlay_string(path); }

// All luabind bindings that surface a u64 (steam64) to Lua return it as a
// decimal string — lua_Number truncates 64-bit IDs. See xrr_lua_push_u64_str.
// The static buf is safe because luabind copies const char* into a Lua string
// before returning to Lua land (single-threaded VM, no reentrancy).
static const char* lua_GetMySNETID(XrrNetManager* m)
{
    static char buf[32];
    snprintf(buf, sizeof(buf), "%llu", static_cast<unsigned long long>(m->get_my_snetid()));
    return buf;
}

// ─── Facade tags ──────────────────────────────────────────────────────
// Stateless — luabind needs a distinct C++ type per Lua class.
// Methods are free functions whose first param (self) is unused.
struct XrrPlayersFacade {};
struct XrrMirrorsFacade {};
struct XrrAlifeFacade   {};
struct XrrWorldFacade   {};

static XrrPlayersFacade s_players;
static XrrMirrorsFacade s_mirrors;
static XrrAlifeFacade   s_alife;
static XrrWorldFacade   s_world;

static XrrPlayersFacade* lua_XrrPlayers() { return &s_players; }
static XrrMirrorsFacade* lua_XrrMirrors() { return &s_mirrors; }
static XrrAlifeFacade*   lua_XrrAlife()   { return &s_alife; }
static XrrWorldFacade*   lua_XrrWorld()   { return &s_world; }

// ─── XrrPlayers wrappers ──────────────────────────────────────────────
static void lua_players_spawn_proxy(XrrPlayersFacade*, pcstr peer_netid_str, pcstr nickname,
    pcstr visual, pcstr faction, pcstr weapon_section, u8 active_slot,
    float x, float y, float z, u32 lvid, u32 gvid)
{ M()->spawn_peer_proxy(xrr_str_to_u64(peer_netid_str), nickname, visual, faction,
                        weapon_section, active_slot, x, y, z, lvid, gvid); }

static void lua_players_release_proxy(XrrPlayersFacade*, pcstr peer_netid_str)
{ M()->release_peer_proxy(xrr_str_to_u64(peer_netid_str)); }

// Local-id semantics: every Lua call site passes obj:id() (a local id). On
// host, local_id == host_id for proxies so this matches the original
// behaviour; on peer, local_id differs from host_id and only the local-id
// table is populated correctly.
static bool lua_players_is_dummy(XrrPlayersFacade*, u32 local_id)
{ return M()->is_player_dummy_local(static_cast<u16>(local_id)); }

static const char* lua_players_dummy_peer_netid(XrrPlayersFacade*, u32 host_id)
{
    static char buf[32];
    snprintf(buf, sizeof(buf), "%llu",
             static_cast<unsigned long long>(M()->player_dummy_peer_netid(host_id)));
    return buf;
}

static void lua_players_emit_join_sync(XrrPlayersFacade*, pcstr peer_netid_str)
{ M()->emit_join_sync_to(xrr_str_to_u64(peer_netid_str)); }

static bool lua_players_has_peer_data(XrrPlayersFacade*, pcstr nickname)
{ return M()->has_peer_data_lua(nickname); }

static bool lua_players_any_peer_beyond(XrrPlayersFacade*, float radius)
{ return M()->any_peer_proxy_beyond(radius); }

// ── Peer enumeration for the inventory "Send To" Lua menu ─────────────
// XrrPlayerDummyRegistry::host_ids() is an unordered_set so iteration order
// is unstable across rebuilds; for a single Lua "open inventory" the order
// is consistent enough — the script doesn't rely on stable identity, it just
// builds {netid, nickname, cid} tuples for each index 1..count.

static u32 lua_players_peer_count(XrrPlayersFacade*)
{
    return static_cast<u32>(M()->player_dummy_host_ids().size());
}

// Out-of-range sentinel for the accessors below. A registry host_id is a u16
// entity id widened to u32, so 0xFFFFFFFF can never be a live entry.
static constexpr u32 INVALID_HOST_ID = 0xFFFFFFFFu;

static u32 lua_players_peer_host_id_at(XrrPlayersFacade*, u32 idx_1based)
{
    const auto& s = M()->player_dummy_host_ids();
    if (idx_1based == 0 || idx_1based > s.size()) return INVALID_HOST_ID;
    auto it = s.begin();
    std::advance(it, idx_1based - 1);
    return *it;
}

// True when the party-list entry at idx is the session host — see
// XrrNetManager::host_avatar_host_id for how a peer names the host's avatar now
// that stage 3 has retired the id that used to mark it. On the host itself the
// accessor is 0 and no entry matches, so its party list is guests only. Feeds
// the party-HUD leader-star marker.
static bool lua_players_is_peer_host_at(XrrPlayersFacade* f, u32 idx_1based)
{
    const u32 host_avatar = M()->host_avatar_host_id();
    if (host_avatar == 0) return false;
    return lua_players_peer_host_id_at(f, idx_1based) == host_avatar;
}

static const char* lua_players_peer_netid_at(XrrPlayersFacade* f, u32 idx_1based)
{
    static char buf[32];
    const u32 host_id = lua_players_peer_host_id_at(f, idx_1based);
    if (host_id == INVALID_HOST_ID) { buf[0] = '\0'; return buf; }
    snprintf(buf, sizeof(buf), "%llu",
             static_cast<unsigned long long>(M()->player_dummy_peer_netid(host_id)));
    return buf;
}

static u32 lua_players_peer_local_id_at(XrrPlayersFacade* f, u32 idx_1based)
{
    const u32 host_id = lua_players_peer_host_id_at(f, idx_1based);
    if (host_id == INVALID_HOST_ID) return 0;
    const u64 netid = M()->player_dummy_peer_netid(host_id);
    if (netid == 0) return 0;
    const u16 cid = M()->player_dummy_client_id(netid);
    return (cid == u16(-1)) ? 0 : static_cast<u32>(cid);
}

// conn → the peer's proxy local id (host-side). Used by host dialog-delegation
// handlers (xrr_patch_wounded __help_wounded*) to aim NPC relation changes at
// the ACTING peer's proxy instead of the host actor. Returns 0 if unresolved.
static u32 lua_players_peer_local_id_by_conn(XrrPlayersFacade*, u32 conn)
{
    const XrrPlayerManager* pm = M()->get_player_manager();
    const u64 netid = pm ? pm->netid_by_conn(static_cast<HSteamNetConnection>(conn)) : 0;
    if (netid == 0) return 0;
    const u16 cid = M()->player_dummy_client_id(netid);
    return (cid == u16(-1)) ? 0 : static_cast<u32>(cid);
}

// PEER_VAR — per-peer persistent key→value store (xrr_net_rpc.h). Set writes
// the local mirror and, on a connected peer, reports to the host, which
// persists it in PeerDb (sidecar) and hands it back at the next proxy spawn.
// Get reads the local mirror ("" when unset) — no callback, poll on demand.
// Host-side sets stay a session-local scratch (the host's own persistent state
// belongs in the actor pstor, which rides the savegame natively).
static void lua_players_set_peer_var(XrrPlayersFacade*, pcstr key, pcstr value)
{
    if (!key || !key[0] || xr_strlen(key) > 64)
    {
        Msg("![xrRazom][PeerVar] SetPeerVar: bad key");
        return;
    }
    if (value && xr_strlen(value) > 4096)
    {
        Msg("![xrRazom][PeerVar] SetPeerVar('%s'): value over 4096 bytes — refused", key);
        return;
    }
    XrrNetManager* mgr = M();
    mgr->local_peer_var_store(key, value ? value : "");
    if (!mgr->is_host() && mgr->is_session_active())
        mgr->rpc_peer_var_set(key, value ? value : "");
}

static pcstr lua_players_get_peer_var(XrrPlayersFacade*, pcstr key)
{
    return M()->local_peer_var(key);   // luabind copies before the next mutation
}

// Host-side seam over ANY peer's stored vars, keyed by nickname like the other
// PeerDb accessors (GetPeerFaction / HasPeerData). Lets host-side mod logic
// read what a peer stored and stamp host-authoritative per-peer state that
// survives the peer's rejoins. A write to a CONNECTED peer is pushed to its
// mirror immediately; a disconnected peer receives it at its next proxy spawn.
// Last writer wins — the store stays a plain KV, no merge semantics.
static pcstr lua_players_get_peer_var_of(XrrPlayersFacade*, pcstr nickname, pcstr key)
{
    XrrNetManager* mgr = M();
    if (!mgr->is_host() || !nickname || !key || !key[0]) return "";
    const PeerPlayerData* pd = mgr->peer_db().find(nickname);
    if (!pd) return "";
    auto it = pd->vars.find(key);
    return (it != pd->vars.end()) ? it->second.c_str() : "";
}

static bool lua_players_set_peer_var_of(XrrPlayersFacade*, pcstr nickname, pcstr key, pcstr value)
{
    XrrNetManager* mgr = M();
    if (!mgr->is_host())
    {
        Msg("![xrRazom][PeerVar] SetPeerVarOf is host-only");
        return false;
    }
    if (!nickname || !key || !key[0] || xr_strlen(key) > XRR_PEER_VAR_KEY_MAX
        || (value && xr_strlen(value) > XRR_PEER_VAR_VALUE_MAX))
    {
        Msg("![xrRazom][PeerVar] SetPeerVarOf: bad key/value");
        return false;
    }
    PeerPlayerData* pd = mgr->peer_db().find(nickname);
    if (!pd)
    {
        Msg("![xrRazom][PeerVar] SetPeerVarOf: no peer record for '%s'", nickname);
        return false;
    }
    const bool empty = !value || !value[0];
    if (empty)
        pd->vars.erase(key);
    else if (pd->vars.count(key) || pd->vars.size() < XRR_PEER_VAR_COUNT_MAX)
        pd->vars[key] = value;
    else
    {
        Msg("![xrRazom][PeerVar] SetPeerVarOf: %s var cap reached, '%s' dropped",
            nickname, key);
        return false;
    }
    if (pd->connected && pd->netid != 0)
        mgr->rpc_peer_var_push(pd->netid, key, empty ? "" : value);
    return true;
}

// Peer weapon-posture queries for the xr_meet patch (xrr_patch_meet.script).
// Host NPCs evaluating greet / "lower your weapon" reactions against a peer
// dummy need the PEER's synced posture, not the host actor's:
//   safemode  — weapon lowered (B key), synced FLAG_SAFE
//   strapped  — weapon slung on back, synced FLAG_STRAPPED (the dummy keeps the
//               strapped weapon as its active item, so active_item() alone
//               misreports "weapon in hand")
static bool lua_players_proxy_safemode(XrrPlayersFacade*, u32 local_id)
{
    if (!g_pGameLevel) return false;
    CObject* obj = Level().Objects.net_Find(static_cast<u16>(local_id));
    // CActor::is_safemode() covers CXrrPeerAvatar natively (it IS a CActor —
    // the wire write already goes through the same m_bSafemode member).
    auto* actor = smart_cast<CActor*>(obj);
    return actor && actor->is_safemode();
}

static bool lua_players_proxy_strapped(XrrPlayersFacade*, u32 local_id)
{
    if (!g_pGameLevel) return false;
    CObject* obj = Level().Objects.net_Find(static_cast<u16>(local_id));
    auto* avatar = smart_cast<CXrrPeerAvatar*>(obj);
    return avatar && avatar->xrr_weapon_strapped();
}

static void lua_players_send_give_item(XrrPlayersFacade*, pcstr target_netid_str,
                                       u32 item_id)
{
    M()->send_peer_give_item(xrr_str_to_u64(target_netid_str),
                             static_cast<u16>(item_id));
}

static void lua_players_send_gift_section(XrrPlayersFacade*, pcstr target_netid_str,
                                          pcstr section, float condition)
{
    M()->send_gift_section_to_peer(xrr_str_to_u64(target_netid_str),
                                   section ? section : "", condition);
}

// Money transfer ("send money" inventory button). Clamps to the local actor's
// balance, deducts and sends in one step; returns the amount actually sent
// (0 = refused: broke, bad target, no session). Lua pre-clamps the entered
// number to db.actor:money() so the value always fits u32 before luabind
// conversion.
static u32 lua_players_send_money(XrrPlayersFacade*, pcstr target_netid_str, u32 amount)
{
    return M()->send_money_transfer(xrr_str_to_u64(target_netid_str), amount);
}

// Warfare capture proximity (host-side). Returns the nearest player within
// max_dist (horizontal XZ) of (x,z): "" none, "host" the host actor, or a
// decimal netid string for the nearest peer proxy. The warfare auto-capture
// override (xrr_patch_warfare) uses this so a peer standing on an unowned base
// triggers / sustains the capture the same as the host actor does.
static const char* lua_players_nearest_in_range_xz(XrrPlayersFacade*, float x, float z,
                                                   float max_dist)
{
    static char buf[32];
    buf[0] = '\0';
    XrrNetManager* mgr = M();
    if (!mgr || !mgr->is_host() || !g_pGameLevel) return buf;

    const float max_sq = max_dist * max_dist;
    float best_sq    = max_sq;
    bool  found      = false;
    bool  best_host  = false;
    u64   best_netid = 0;
    auto consider = [&](const Fvector& p, bool is_host, u64 netid) {
        const float dx = p.x - x, dz = p.z - z;
        const float d2 = dx * dx + dz * dz;
        if (d2 <= best_sq) { best_sq = d2; found = true; best_host = is_host; best_netid = netid; }
    };

    if (CActor* a = Actor())
        consider(a->Position(), true, 0);

    for (u32 hid : mgr->player_dummy_host_ids())
    {
        CObject* o = Level().Objects.net_Find(static_cast<u16>(hid));
        if (!o) continue;
        consider(o->Position(), false, mgr->player_dummy_peer_netid(hid));
    }

    if (!found) return buf;
    if (best_host) { xr_strcpy(buf, sizeof(buf), "host"); return buf; }
    snprintf(buf, sizeof(buf), "%llu", static_cast<unsigned long long>(best_netid));
    return buf;
}

static void lua_players_send_peer_screen_msg(XrrPlayersFacade*, pcstr netid_str, int kind, pcstr arg)
{
    M()->rpc_peer_screen_msg(xrr_str_to_u64(netid_str), static_cast<u8>(kind), arg);
}

static pcstr lua_players_get_peer_faction(XrrPlayersFacade*, pcstr nickname)
{
    const PeerPlayerData* pd = M()->peer_db().find(nickname);
    return (pd && !pd->faction.empty()) ? pd->faction.c_str() : "";
}

// HUD enumeration — sources data from the local avatar entity, not PeerDb.
// XrrPlayerManager::peers() is host-only (xrr_player_sync.cpp:334-336)
// and PeerDb writes also only happen host-side (xrr_rpc_player_sync.cpp:229),
// so any nickname/health lookup keyed by PeerDb returns empty on peers. The
// avatar entity, by contrast, exists symmetrically on both sides with
// CInventoryOwner::m_game_name populated at spawn. CEntityAlive-level so any
// CXrrPeerAvatar resolves.
static CEntityAlive* resolve_dummy_at_index(XrrPlayersFacade* f, u32 idx_1based)
{
    const u32 host_id = lua_players_peer_host_id_at(f, idx_1based);
    if (host_id == INVALID_HOST_ID || !g_pGameLevel) return nullptr;
    // The avatar wears the host's id on every machine (wave 5).
    return smart_cast<CEntityAlive*>(Level().Objects.net_Find(static_cast<u16>(host_id)));
}

static const char* lua_players_get_peer_nickname_at(XrrPlayersFacade* f, u32 idx_1based)
{
    static char buf[64];
    buf[0] = '\0';
    CEntityAlive* p = resolve_dummy_at_index(f, idx_1based);
    if (!p) return buf;
    CInventoryOwner* inv = smart_cast<CInventoryOwner*>(p);
    if (!inv) return buf;
    LPCSTR name = inv->Name();
    if (name && name[0])
        strncpy_s(buf, sizeof(buf), name, _TRUNCATE);
    return buf;
}

static float lua_players_get_peer_health_at(XrrPlayersFacade* f, u32 idx_1based)
{
    // Avatar health is owner-authoritative on the entity condition (SetfHealth
    // in handle_player_state), so GetfHealth() is the single source of truth.
    CEntityAlive* p = resolve_dummy_at_index(f, idx_1based);
    return (p && p->g_Alive()) ? p->GetfHealth() : 0.f;
}

// Party-HUD "needs rescue" marker (WOUNDED_STATE edges → wounded netid set).
static bool lua_players_is_peer_wounded_at(XrrPlayersFacade* f, u32 idx_1based)
{
    const u32 host_id = lua_players_peer_host_id_at(f, idx_1based);
    if (host_id == INVALID_HOST_ID) return false;
    const u64 netid = M()->player_dummy_netid(host_id);
    return netid != 0 && xrr_wounded_is_netid(netid);
}

// Wounded / rescue input glue (xrr_wounded.script key callbacks).
static bool lua_players_is_local_wounded(XrrPlayersFacade*) { return xrr_wounded_local(); }
static bool lua_players_rescue_key_down(XrrPlayersFacade*)  { return xrr_wounded_rescue_key_down(); }
static void lua_players_rescue_key_up(XrrPlayersFacade*)    { xrr_wounded_rescue_key_up(); }

// Equipped outfit section (dummy-registry armor map, fed by PLAYER_EQUIPPED +
// the host-side PeerDb seed at proxy spawn). "" when unknown — the party HUD
// then falls back to the faction portrait.
static const char* lua_players_get_peer_outfit_at(XrrPlayersFacade* f, u32 idx_1based)
{
    static char buf[64];
    buf[0] = '\0';
    const u32 host_id = lua_players_peer_host_id_at(f, idx_1based);
    if (host_id == INVALID_HOST_ID) return buf;
    const u64 netid = M()->player_dummy_peer_netid(host_id);
    if (netid == 0) return buf;
    xr_string sec = M()->player_dummy_armor(netid);
    if (!sec.empty())
        strncpy_s(buf, sizeof(buf), sec.c_str(), _TRUNCATE);
    return buf;
}

// Bare community for the party-list entry at idx — feeds the faction marker
// colour. Host: PeerDb true faction (same source as GetPeerFaction — PeerDb is
// authoritative there). Peers have no PeerDb; they read the dummy-registry
// community retained from DISGUISE_MIRROR (join seed + live changes), keyed by
// netid so it survives the avatar going offline during a transition.
static const char* lua_players_get_peer_faction_at(XrrPlayersFacade* f, u32 idx_1based)
{
    static char buf[64];
    buf[0] = '\0';
    const u32 host_id = lua_players_peer_host_id_at(f, idx_1based);
    if (host_id == INVALID_HOST_ID) return buf;
    const u64 netid = M()->player_dummy_peer_netid(host_id);
    if (netid == 0) return buf;

    if (M()->is_host())
    {
        const XrrPlayerManager* pm = M()->get_player_manager();
        const xr_string nick = pm ? pm->peer_nickname(netid) : xr_string();
        const PeerPlayerData* pd = nick.empty() ? nullptr : M()->peer_db().find(nick.c_str());
        if (pd && !pd->faction.empty())
            strncpy_s(buf, sizeof(buf), pd->faction.c_str(), _TRUNCATE);
        return buf;
    }

    xr_string comm = M()->player_dummy_community(netid);
    if (!comm.empty())
        strncpy_s(buf, sizeof(buf), comm.c_str(), _TRUNCATE);
    return buf;
}

static void lua_players_send_load_level(XrrPlayersFacade*, pcstr netid_str, pcstr level,
    u32 lvid, u32 gvid, float x, float y, float z, pcstr faction)
{
    u64 id = xrr_str_to_u64(netid_str);
    xr_string nick = M()->get_player_manager()->peer_nickname(id);
    // Non-const: send_load_level re-keys the inventory onto freshly minted
    // shared ids as it writes the bundle (Wave 2 Stage 1).
    PeerPlayerData* pd = nick.empty() ? nullptr : M()->peer_db().find(nick.c_str());
    Msg("[xrRazom] lua_send_load_level: nick=%s pd=%s inv=%u money=%u armor=%s weapon=%s",
        nick.c_str(), pd ? "yes" : "no",
        pd ? (u32)pd->inventory.size() : 0, pd ? pd->money : 0,
        pd ? pd->armor_section.c_str() : "", pd ? pd->weapon_section.c_str() : "");

    if (pd && !pd->last_level.empty() && xr_strcmp(pd->last_level.c_str(), level) == 0
        && pd->last_pos.square_magnitude() > 0.01f)
    {
        u32 saved_lvid = ai().level_graph().vertex_id(pd->last_pos);
        if (ai().level_graph().valid_vertex_id(saved_lvid))
        {
            x = pd->last_pos.x;
            y = pd->last_pos.y;
            z = pd->last_pos.z;
            lvid = saved_lvid;
            gvid = ai().cross_table().vertex(lvid).game_vertex_id();
            Msg("[xrRazom] lua_send_load_level: overriding pos from PeerDb: (%.1f,%.1f,%.1f) lvid=%u gvid=%u",
                x, y, z, lvid, gvid);
        }
        else
        {
            Msg("[xrRazom] lua_send_load_level: saved pos (%.1f,%.1f,%.1f) has no valid vertex — using actor pos",
                pd->last_pos.x, pd->last_pos.y, pd->last_pos.z);
        }
    }

    // Explicit kind rather than the default: this is the returning-peer reconnect
    // (xrr_net_server.script OnPlayerConnected), where the peer has just booted a
    // fresh actor with nothing to reconcile away — so the ADDITIVE transition
    // semantics are correct, and saying so stops the next reader having to
    // re-derive it from the default parameter.
    M()->send_load_level(id, level, lvid, gvid, x, y, z, faction,
                         /*with_seed=*/true, pd,
                         XRR_LOAD_TRANSITION, pd ? pd->health : 1.f);
}

static void lua_players_send_show_start(XrrPlayersFacade*, pcstr netid_str, pcstr level,
    u32 lvid, u32 gvid, float x, float y, float z, u8 game_mode_flags, u8 eco_tier)
{
    M()->send_show_start(xrr_str_to_u64(netid_str), level, lvid, gvid, x, y, z, game_mode_flags, eco_tier);
}

static void lua_players_send_peer_anim(XrrPlayersFacade*, pcstr motion, float duration, pcstr sound)
{ M()->rpc_peer_anim(motion, duration, sound); }

static void lua_players_send_peer_anim_item(XrrPlayersFacade*, pcstr motion, float duration, pcstr sound, pcstr item)
{ M()->rpc_peer_anim_item(motion, duration, sound, item); }

static void lua_players_send_peer_anim_loop_item(XrrPlayersFacade*, pcstr motion, float duration, pcstr sound, pcstr item)
{ M()->rpc_peer_anim_loop_item(motion, duration, sound, item); }

// Peer → host: submit faction + loadout from the new-game menu.
// items_str is the expanded item list "section:count,section:count,..." (the menu
// already ammo-expands weapons). Section names contain no ':' or ',', so the split
// is unambiguous. The host builds the authoritative PeerPlayerData and replies with
// LOAD_LEVEL — see handle_peer_character_select.
static void lua_players_send_character_select(XrrPlayersFacade*, pcstr faction,
                                              u32 money, pcstr items_str)
{
    xr_vector<PeerInventoryItem> items;
    for (const char* p = (items_str ? items_str : ""); *p; )
    {
        const char* comma = strchr(p, ',');
        const char* end   = comma ? comma : (p + xr_strlen(p));
        const char* colon = static_cast<const char*>(memchr(p, ':', end - p));
        if (colon && colon > p)
        {
            PeerInventoryItem it;
            it.section.assign(p, colon - p);
            int cnt = atoi(colon + 1);
            it.count = (cnt > 0) ? static_cast<u16>(cnt) : u16(1);
            items.push_back(std::move(it));
        }
        if (!comma) break;
        p = comma + 1;
    }
    M()->send_character_select(faction ? faction : "stalker", money, items);
}

static void lua_players_send_load_last_save_req(XrrPlayersFacade*)
{ M()->send_peer_load_last_save_request(); }

// Accept-time transition notice from the _G.ChangeLevel wrap (xrr_patch_common):
// host → all peers, peer → host (which relays to the others + fades itself).
static void lua_players_send_transition_pending(XrrPlayersFacade*)
{ M()->notify_transition_pending(); }

static void lua_players_force_send_inventory(XrrPlayersFacade*)
{ xrr_player_inventory_send_now(M()); }

// Mid-session rename. The xrr_player_name applier routes a changed name here
// while a session is active, rather than assigning it — the peer_db identity is
// keyed on the nick, so an unvalidated change would orphan it. Host validates +
// applies locally; peer sends REQUEST. Result fires OnNameChanged /
// OnNameRejected. Bound because it is the documented Lua rename surface
// (docs/lua_api.md); no in-tree script calls it today.
static void lua_net_request_name_change(XrrNetManager*, pcstr name)
{ xrr_request_name_change(name ? name : ""); }

// Wrapper: is_join_complete() is noexcept, which C++17 bakes into the member-
// pointer type — old luabind's deduction won't take it.
static bool lua_net_is_join_complete(XrrNetManager* mgr)
{ return mgr && mgr->is_join_complete(); }

// True while this peer is still assembling the world it just entered: the
// load-screen hold has not released, or the gear bundle is still materialising.
// The actor is live and standing in the level through both, so anything that
// reads its inventory to decide something reads it empty.
static bool lua_net_join_settling(XrrNetManager* mgr)
{ return mgr && (mgr->pending_world_sync() || mgr->has_pending_restore()); }

// Co-op text chat — Lua input box (xrr_chat.script) hands the submitted line
// here; C++ owns the echo, transmission and overlay (no inbound Lua callback).
static void lua_players_send_chat(XrrPlayersFacade*, pcstr text)
{ xrr_chat_send(text ? text : ""); }

static void lua_players_set_chat_input_open(XrrPlayersFacade*, bool open)
{ xrr_chat_set_input_open(open); }

// Disguise — the peer's gameplay_disguise community changed (xrr_patch_disguise
// poller). Reports the bare community to apply now + the disguised flag; C++ relays
// to the host, which re-applies it to the peer's proxy. No-op off a session / on host.
static void lua_players_report_disguise(XrrPlayersFacade*, pcstr community, bool is_disguised)
{ M()->rpc_peer_disguise_report(community ? community : "", is_disguised); }

// PEER_FACTION_CHANGE — peer reports a permanent true-faction change (the host persists
// it as PeerPlayerData::faction). Peer-only; the send no-ops on host / off a session.
static void lua_players_report_faction_change(XrrPlayersFacade*, pcstr community)
{ M()->rpc_peer_faction_change(community ? community : ""); }

// Disguise v2 — actor-owned suspicion inputs (peer→host). The host-side
// evaluator that consumes them is C++ (xrr_disguise_host_tick); its proxy
// accessors and exposure trigger are plain functions, not Lua bindings.
static void lua_players_report_disguise_input(XrrPlayersFacade*, u32 item_factor, u32 spike)
{ M()->rpc_peer_disguise_input(static_cast<u8>(item_factor), static_cast<u8>(spike)); }

// Disguise v2 config push — the C++ evaluator's tuning lives in MCM (ui_options)
// and plugins\disguise.ltx, both Lua-read; xrr_patch_disguise pushes it on the
// first host tick and on option change. SetDisguiseCfg arms the evaluator.
static void lua_players_set_disguise_cfg(XrrPlayersFacade*, float break_point,
                                         float usual_mem, float enemy_mem, float memory_multi)
{ xrr_disguise_set_cfg(break_point, usual_mem, enemy_mem, memory_multi); }

static void lua_players_set_disguise_factors(XrrPlayersFacade*, bool dist_en, float dist_f,
                                             bool stay_en, float stay_f,
                                             bool speed_en, float speed_f)
{ xrr_disguise_set_factors(dist_en, dist_f, stay_en, stay_f, speed_en, speed_f); }

static void lua_players_set_disguise_awareness(XrrPlayersFacade*, float a0, float a1, float a2,
                                               float a3, float a4, float a5)
{ xrr_disguise_set_awareness(a0, a1, a2, a3, a4, a5); }

// Peer reads the host-computed suspicion meter for its proxy (feeds the vanilla bar).
static u32 lua_players_disguise_suspicion(XrrPlayersFacade*)
{ return xrr_peer_disguise_suspicion(); }

// Host broadcasts its OWN disguise community to peers so their local copy of the host
// shows the disguise faction (multi-peer cosmetic; the host's own NPCs are native).
static void lua_players_broadcast_my_disguise(XrrPlayersFacade*, pcstr community)
{ M()->rpc_broadcast_my_disguise(community ? community : ""); }

// ─── XrrMirrors wrappers ──────────────────────────────────────────────
// Wave 5 made a mirror wear the host's id, so the old translation trio
// (ClientId / ClientIdIncludingDead / HostId) had nothing left to translate.
// What their callers actually keyed on is membership — "is this id one of the
// host's clones" — which these two answer without a sentinel to misread.
static bool lua_mirrors_is_mirror(XrrMirrorsFacade*, u32 id)
{ return id <= 0xFFFFu && M()->mirrors().is_mirror(static_cast<u16>(id)); }

static bool lua_mirrors_is_mirror_or_corpse(XrrMirrorsFacade*, u32 id)
{ return id <= 0xFFFFu && M()->mirrors().is_mirror_or_corpse(static_cast<u16>(id)); }

// ─── XrrAlife wrappers ───────────────────────────────────────────────
static void lua_alife_request_despawn(XrrAlifeFacade*, u16 se_id)
{ M()->request_entity_despawn(se_id); }

// Peer-side: resolve a HOST world-item id to this peer's local alife id. Wave 4
// made that identity, so what is left is the PRESENCE half of the old answer:
// 0xFFFF when this peer has no such object, which is what the Lua callers key
// on (xrr_net_client.script, xrr_patch_radio.script both branch on it). Used by
// task target resolution so a quest marker that names a host item id (e.g. the
// "Recover the tracking device" device) anchors on the peer's local copy.
static u16 lua_alife_local_item_by_host(XrrAlifeFacade*, u32 host_id)
{
    if (host_id > 0xFFFF || !g_pGameLevel) return u16(-1);
    const u16 id = static_cast<u16>(host_id);
    if (Level().Objects.net_Find(id)) return id;
    const CALifeSimulator* alife = ai().get_alife();
    if (alife && alife->objects().object(id, true)) return id;
    return u16(-1);
}

// Peer-side: translate a local stash-anchor id (a deployed sleeping-bag / tent
// bed the stash channel materialized) back to its host server id, so the peer
// can forward a pack-up despawn to the host. Stash anchors live in the stash
// channel's own s_tracked map, so identity misses them — they are the last
// creature-or-anchor class the peer still mints locally.
// Returns 0 when the id isn't a tracked stash anchor.
static u32 lua_alife_stash_host_id(XrrAlifeFacade*, u32 local_id)
{ return XrrPdaSync::stash_host_id(static_cast<u16>(local_id)); }

// Peer-side: squad-registry task anchor (Phase 2). host_id = squad srv id or
// its commander's srv id → local anchor (commander mirror or on-demand
// beacon); 0xFFFF when not a registry squad. Stamps a task-reference time so
// render() keeps the beacon alive while a task rides it.
static u16 lua_alife_squad_anchor(XrrAlifeFacade*, u32 host_id)
{ return XrrSquadSync::anchor_for_host_id(host_id); }

// Host-side: is this srv id a tracked squad (or its commander)? Gates the
// task drift re-broadcast — squad targets are tracked via the registry.
static bool lua_alife_host_id_is_squad(XrrAlifeFacade*, u32 host_id)
{ return XrrSquadSync::host_id_is_squad(host_id); }

// Pins a peer-local shadow anchor (xrr_create_shadow_npc): never switches
// online (it's an invisible map-spot anchor, not a real entity) and never
// saves (a shadow baked into a peer quicksave resurrects outside the dedup
// registry as an untracked ghost). Done in C++ on the CSE base because the
// Lua can_switch_online binding is missing on several server-class luabind
// hierarchies (the quest-item shadow for "Recover stolen monolith equipment"
// threw "attempt to call method 'can_switch_online' (a nil value)", aborting
// the whole task handler).
static void lua_alife_pin_shadow(XrrAlifeFacade*, u16 se_id)
{
    if (!ai().get_alife()) return;
    CSE_ALifeDynamicObject* se = ai().alife().objects().object(se_id, true);
    if (!se) return;
    se->can_switch_online(false);
    se->m_flags.set(CSE_ALifeObject::flCanSave, FALSE);
}

// title / descr are the host's resolved task_info[id].current_title/.current_descr —
// Lua nil arrives here as a NULL pcstr (single-overload luabind binding), which
// rpc_get_task coalesces to "".
static void lua_alife_send_get_task(XrrAlifeFacade*, pcstr task, u32 giver_id, u16 stage,
                                    u32 target_id, pcstr title, pcstr descr)
{ M()->rpc_get_task(task, giver_id, stage, target_id, title, descr); }

// Host-side: broadcast the assault-task "Unknown enemy" red spot state
// (TASK_ENEMY_SPOT). Called from the functor after-hook in
// xrr_patch_task_guards.script — edge sends + 5 s keepalive while shown.
static void lua_alife_send_task_enemy_spot(XrrAlifeFacade*, pcstr task_id, bool show, u32 squad_srv_id)
{ M()->rpc_task_enemy_spot(task_id, show, squad_srv_id); }

static void lua_alife_send_forced_task_state(XrrAlifeFacade*, pcstr task_id, u8 state)
{ M()->rpc_forced_task_state(task_id, state); }

// Armed alongside temp_npc_entry in xrr_patch_quests.script, so the vanilla task
// generators' db.actor:is_talking() guard agrees with the GetTalkingNpc shim it
// guards. See xrr_engine_bridge.h.
static void lua_alife_set_peer_dialog_active(XrrAlifeFacade*, bool on)
{ xrr_set_peer_dialog_active(on); }

// Host-side: xrr_patch_meet feeds both per-NPC capability bits on the vanilla
// usability cadence — the peer-talkable verdict (xr_meet use condlist vs the
// nearest peer proxy) and whether the NPC's logic declares a trade profile.
// C++ dedupes and broadcasts flips (NPC_FLAGS).
static void lua_alife_set_npc_flags(XrrAlifeFacade*, u16 npc_id, bool talkable, bool trader)
{ xrr_npc_flags_set(npc_id, talkable, trader); }

// Peer-side: the replicated trader bit, read by the utils_obj.is_trader patch —
// a mirror runs no xr_logic, so vanilla's own test cannot see the trade line.
static bool lua_alife_is_npc_trader(XrrAlifeFacade*, u16 npc_id)
{ return xrr_npc_is_trader(npc_id); }

// Lua bridge (ActorMenu_on_mode_changed): the trade window opened / closed.
// Close releases the interaction lock only when THIS machine took it to open
// trade AND a window actually appeared — a lock held by a dialog outlives the
// trade window nested in it, and one whose window is still in flight outlives
// the player closing some other menu.
static void lua_alife_on_trade_ui_opened(XrrAlifeFacade*)
{ xrr_trade_ui_opened(); }

static void lua_alife_on_trade_ui_closed(XrrAlifeFacade*)
{ xrr_on_trade_ui_closed(); }

static void lua_alife_send_quest_list_request(XrrAlifeFacade*, u32 npc_host_id)
{ M()->rpc_quest_list_request(npc_host_id); }

static void lua_alife_send_quest_list_response(XrrAlifeFacade*, u32 conn, u32 npc_host_id, pcstr blob)
{
    size_t len = blob ? strlen(blob) : 0;
    M()->rpc_quest_list_response(conn, npc_host_id, blob, len);
}

static void lua_alife_send_quest_accept(XrrAlifeFacade*, pcstr task_id, u32 npc_host_id)
{ M()->rpc_quest_accept(task_id, npc_host_id, "", 0); }

// Same as SendQuestAccept but carries the peer's randomly-chosen fetch item so the
// host adopts it instead of re-rolling (shared-journal item agreement).
static void lua_alife_send_quest_accept_fetch(XrrAlifeFacade*, pcstr task_id, u32 npc_host_id,
                                              pcstr fetch_sec, u32 fetch_count)
{ M()->rpc_quest_accept(task_id, npc_host_id, fetch_sec, fetch_count); }

static void lua_alife_send_quest_skip(XrrAlifeFacade*, u32 npc_host_id)
{ M()->rpc_quest_skip(npc_host_id); }

// HOST_FACTION_SET — host commands one peer (by its OnQuestAccept sender conn, a u32
// connection handle) to change its TRUE faction locally. Used by the DRX cf-task
// redirect so the host's own actor stays unchanged. Host-only (rpc no-ops otherwise).
static void lua_alife_send_faction_set(XrrAlifeFacade*, u32 conn, pcstr community)
{ M()->rpc_host_faction_set(conn, community ? community : ""); }

static void lua_alife_send_quest_reward(XrrAlifeFacade*, pcstr task_id, s32 money,
                                        pcstr items_blob, pcstr gw_blob)
{ M()->rpc_quest_reward(task_id, money, items_blob, gw_blob); }

// HOST: Σ of all CONNECTED peers' holdings of `section`, read straight from the
// C++ peer_db. peer_db already mirrors every peer's FULL inventory (unfiltered
// PLAYER_INVENTORY snapshot + ITEM_INTENT take/drop deltas, quest items included),
// so the host counts party fetch items directly instead of the peer pushing a
// duplicate histogram over the (now-retired) QUEST_FETCH_UPDATE channel.
//
// UNIT (stage 8a): uses for a multiuse section, instances otherwise — matching
// vanilla's own unit. Fetch progress is measured by utils_item.get_amount(…, 1)
// (tasks_fetch.script:614), which sums get_remaining_uses() for multiuse, and
// fetch_reward_and_remove consumes in the same unit. Counting instances here
// under-reported every [medical] fetch section — medkits, bandages, stimpack and
// the drugs all carry max_uses = 2 — so a peer's single medkit read 1 against a
// requirement expressed in 2s, and the remainder the host asked the party for was
// in the wrong unit entirely. remaining_uses is 0 on a record that predates the
// item's eatable state; fall back to 1 there rather than dropping the item.
// Returns 0 off the host (peer_db is host-only) and for an empty section.
static u32 lua_alife_party_item_count(XrrAlifeFacade*, pcstr section)
{
    XrrNetManager* m = M();
    if (!section || !section[0] || !m || !m->is_host()) return 0;
    const bool multiuse = xrr_section_is_multiuse(section);
    u32 total = 0;
    for (const auto& kv : m->peer_db())
    {
        const PeerPlayerData& pd = kv.second;
        if (!pd.connected) continue;
        for (const auto& item_kv : pd.inventory)
        {
            if (xr_strcmp(item_kv.second.section.c_str(), section) != 0) continue;
            if (!multiuse) { ++total; continue; }
            const u8 uses = item_kv.second.remaining_uses;
            total += (uses > 0 ? uses : 1);
        }
    }
    return total;
}

// HOST: distribute a turn-in's remaining consume across the party. The host has
// already removed its own share; `count` is what is left to pull from the peers.
// The host destroys its own entities by id (not a section-keyed remote destroy),
// so each removal reaches the owner as ITEM_REMOVE(CONSUME) — no section/id
// mismatch from vanilla's arbitrary pick being made independently per machine.
static void lua_alife_consume_party_items(XrrAlifeFacade*, pcstr section, u16 count)
{
    xrr_consume_party_section(section, count);
}

// HOST: open the quest-consume window, immediately before running a task's
// on_complete effects. Needed because most quest families remove their item by
// id from inside vanilla's own Lua — xrRazom never sees the id, only the moment.
// Self-closing; there is deliberately no close() to leave latched open.
static void lua_alife_arm_quest_consume(XrrAlifeFacade*)
{
    xrr_arm_quest_consume_window();
}

static void lua_alife_send_stat_increment(XrrAlifeFacade*, pcstr netid_str, pcstr key, u8 count, s16 rank, s16 rep)
{ M()->rpc_stat_increment(xrr_str_to_u64(netid_str), key, count, rank, rep); }

static void lua_alife_send_stat_increment_all(XrrAlifeFacade*, pcstr key, u8 count, s16 rank, s16 rep)
{ M()->rpc_stat_increment_all(key, count, rank, rep); }

static void lua_alife_send_ranking_request(XrrAlifeFacade*, u32 actor_rank)
{ M()->rpc_ranking_request(actor_rank); }

static void lua_alife_send_ranking_response(XrrAlifeFacade*, u32 conn, pcstr blob, u32 blob_len)
{ M()->rpc_ranking_response(conn, blob ? blob : "", blob_len); }

static void lua_alife_send_pda_info(XrrAlifeFacade*, pcstr blob, u32 blob_len)
{
    M()->rpc_pda_info(blob ? blob : "", blob_len);
}

static void lua_alife_send_pda_stash_reveal(XrrAlifeFacade*, u32 box_id, pcstr spot_type, pcstr hint)
{ M()->rpc_pda_stash_reveal(box_id, spot_type, hint); }

static void lua_alife_send_rf_bind(XrrAlifeFacade*, pcstr blob, u32 blob_len)
{ M()->rpc_rf_bind(blob ? blob : "", blob_len); }

// ─── XrrWorld wrappers ───────────────────────────────────────────────
static void lua_world_send_interact(XrrWorldFacade*, u16 obj_id, u8 type, bool state)
{ M()->rpc_interact(obj_id, type, state); }

static void lua_world_send_use_intent(XrrWorldFacade*, pcstr verb, u16 obj_id, u8 state, pcstr args)
{ M()->rpc_use_intent(verb ? verb : "", obj_id, state, args ? args : ""); }

static void lua_world_send_door_state(XrrWorldFacade*, u16 obj_id, pcstr section)
{ M()->rpc_door_state(obj_id, section ? section : ""); }

static void lua_world_send_radio_channel_state(XrrWorldFacade*, u32 channel, u32 kind, pcstr name)
{ M()->rpc_radio_channel_state(static_cast<u8>(channel), static_cast<u8>(kind), name ? name : ""); }

static void lua_world_send_emission_psy(XrrWorldFacade*, bool is_psy, bool active,
                                        u32 y, u32 mo, u32 d, u32 h, u32 mi, u32 s)
{ M()->rpc_emission_psy(is_psy, active, y, mo, d, h, mi, s); }

static void lua_world_send_anomaly_zones(XrrWorldFacade*)
{ M()->rpc_anomaly_zones_sync(); }

static void lua_world_send_artifact_paths(XrrWorldFacade*)
{ M()->rpc_artifact_paths_sync(); }

static void lua_world_send_pulse_anomaly(XrrWorldFacade*, pcstr level, float x, float y, float z)
{ M()->rpc_pulse_anomaly(level ? level : "", x, y, z); }

// 4b in-flight guard, UI half: the Cond_Move veto asks before letting the
// player click an item whose routed intent has no answer yet (§4.4 — there is
// no container analogue of the ground feel-deny; this is it).
static bool lua_world_item_intent_pending(XrrWorldFacade*, u32 local_id)
{ return xrr_intent_inflight(static_cast<u16>(local_id)); }

static void lua_world_send_time_changed(XrrWorldFacade*)
{ M()->rpc_time_changed(); }

static void lua_world_send_weather_changed(XrrWorldFacade*, bool changed)
{ M()->rpc_weather_changed(changed); }

static void lua_world_send_hud_timer(XrrWorldFacade*, u8 action, pcstr timer_id,
                                     pcstr string_id, u8 type, u32 value_ms)
{ M()->rpc_hud_timer(action, timer_id ? timer_id : "", string_id ? string_id : "",
                     type, value_ms); }

static void lua_world_send_world_effector(XrrWorldFacade*, u8 kind, pcstr name,
                                          u16 id, u8 loop, float param)
{ M()->rpc_world_effector(kind, name ? name : "", id, loop, param); }

static void lua_world_send_peer_stash_deploy(XrrWorldFacade*, pcstr section,
    float x, float y, float z, u32 lvid, u16 gvid, pcstr hint, pcstr spot_type, pcstr item_section)
{ XrrPdaSync::send_peer_stash_deploy(section, x, y, z, lvid, gvid, hint, spot_type, item_section); }

// ── Mines sync (txr_mines.plant_bomb forwarding) ────────────────────────────
static void lua_world_send_peer_mine_plant(XrrWorldFacade*, pcstr section, u8 mode, u8 delay,
                                           float x, float y, float z, u32 lvid, u16 gvid)
{ M()->rpc_peer_mine_plant(section, mode, delay, x, y, z, lvid, gvid); }

// Host: tag a just-planted mine so its _blow entity syncs through the world-item
// channel (level-static explosives stay excluded). Called before the mine onlines.
static void lua_world_mark_planted_explosive(XrrWorldFacade*, u32 id)
{ xrr_mark_planted_explosive(static_cast<u16>(id)); }

// Both roles: the se_save_var wrap's one call — this id's Lua-side per-object
// store changed. Self-gates off-session; the C++ side routes the write to the
// channel owning the entity's class (items vs world fixtures) and holds the
// coalescing and change gates.
static void lua_world_mark_se_dirty(XrrWorldFacade*, u32 id)
{ xrr_mark_se_object_dirty(static_cast<u16>(id)); }

static void lua_world_broadcast_container(XrrWorldFacade*, u16 id, u8 kind)
{ xrr_broadcast_container_snapshot(id, kind == 1 ? XrrSnapKind::Corpse : XrrSnapKind::Box); }

// Peer → host: solicit authoritative container contents on open. Anomaly's
// ui_inventory opens inventory boxes straight from physic_object_on_use_callback
// — never through CUIGameSP::StartCarBody, where the engine-side request hook
// lives — so the Lua open seam calls in here. Self-gates (session active, not
// host) and debounces via the synced-container TTL.
static void lua_world_request_container(XrrWorldFacade*, u16 id, u8 kind)
{ xrr_request_container_open(id, kind == 1); }

// Peer → host: detach a weapon addon inside a box/corpse (xrr_patch_client
// wrap of utils_item.detach_addon). typ: 0=scope, 1=sil, 2=gl.
static void lua_world_send_container_detach(XrrWorldFacade*, u16 cont_id, u16 wpn_id, u8 typ)
{ xrr_send_container_detach_addon(cont_id, wpn_id, typ); }

// Peer → host: unload a weapon inside a box/corpse (xrr_patch_client wrap of
// ui_inventory Action_Unload). Nothing happens locally (4b); the host's
// authoritative unload states the result as facts.
static void lua_world_send_container_unload(XrrWorldFacade*, u16 cont_id, u16 wpn_id)
{ xrr_send_container_unload(cont_id, wpn_id); }

// Peer → host: disassemble an item inside a box/corpse (4c — xrr_patch_client
// wrap of item_parts.func_disassembly). The peer's local half is tool wear +
// statistic + animation only; parts arrive in the container via facts.
static void lua_world_send_container_disassemble(XrrWorldFacade*, u16 cont_id,
                                                 u16 item_id, pcstr tool_section)
{ xrr_send_container_disassemble(cont_id, item_id, tool_section); }

static void lua_world_send_peer_stash_cleaned(XrrWorldFacade*, u32 host_id)
{ XrrPdaSync::send_peer_stash_remove(host_id, "treasure"); }

// ── Sleep coordination (5m proximity gate + host-authoritative time skip) ──
static void lua_world_send_sleep_request(XrrWorldFacade*, u8 hours)
{ M()->rpc_sleep_request(hours); }

static void lua_world_broadcast_sleep_begin(XrrWorldFacade*, u8 hours)
{ M()->rpc_sleep_begin(hours); }

// ── Time authority (peer action's time cost → shared clock) ──
static void lua_world_send_time_advance_request(XrrWorldFacade*, u8 hours, u8 mins, u8 reason)
{ M()->rpc_time_advance_request(hours, mins, reason); }

static void lua_world_arm_time_suppress(XrrWorldFacade*)
{ xrr_time_suppress_arm(); }

static void lua_world_disarm_time_suppress(XrrWorldFacade*)
{ xrr_time_suppress_disarm(); }

static void lua_world_arm_time_forward(XrrWorldFacade*, u8 reason)
{ xrr_time_advance_arm(reason); }

static void lua_world_disarm_time_forward(XrrWorldFacade*)
{ xrr_time_advance_disarm(); }

// ── Mutant-corpse loot (host-authoritative virtual loot; MUTANT_LOOT) ──
static bool lua_world_send_mutant_loot_request(XrrWorldFacade*, u32 local_corpse_id)
{ return M()->rpc_mutant_loot_request(static_cast<u16>(local_corpse_id)); }

static void lua_world_send_mutant_loot_close(XrrWorldFacade*, u32 local_corpse_id, bool more_loot)
{ M()->rpc_mutant_loot_close(static_cast<u16>(local_corpse_id), more_loot); }

static void lua_world_send_mutant_looted_edge(XrrWorldFacade*, u32 host_corpse_id, bool looted)
{ M()->rpc_mutant_looted_edge(static_cast<u16>(host_corpse_id), looted); }

// ── Teleport sync (intra-level quest/dialog actor teleport) ──
// Patched xr_effects.teleport_actor resolves dest/heading from the patrol path,
// reads origin = current actor pos + gvid, then routes here. The local actor is
// moved only by OnTeleportApply (fired from apply_teleport_filtered).
// "No look path" is encoded as a sentinel heading (>= 9e9) so the luabind arity
// stays at the proven 9 (object + 8) instead of needing a separate bool arg.
static constexpr float XRR_TP_NO_DIR = 9.0e9f;

static void lua_net_send_teleport_all(XrrNetManager* mgr,
    float dx, float dy, float dz, float heading,
    float ox, float oy, float oz, int gvid)
{
    if (!mgr) return;
    const bool has_dir = heading < XRR_TP_NO_DIR;
    Fvector dest;   dest.set(dx, dy, dz);
    Fvector origin; origin.set(ox, oy, oz);
    mgr->send_teleport_all(dest, has_dir ? heading : 0.f, has_dir, origin, (u16)gvid);
}

static void lua_net_send_teleport_request(XrrNetManager* mgr,
    float dx, float dy, float dz, float heading,
    float ox, float oy, float oz, int gvid)
{
    if (!mgr) return;
    const bool has_dir = heading < XRR_TP_NO_DIR;
    Fvector dest;   dest.set(dx, dy, dz);
    Fvector origin; origin.set(ox, oy, oz);
    mgr->send_teleport_request(dest, has_dir ? heading : 0.f, has_dir, origin, (u16)gvid);
}

// Client-side alife-spawn gate (impl in xrr_mirror_registry.cpp, consumed by
// the gated create/register bindings in alife_simulator_script.cpp).
void xrr_set_client_alife_create_gate(bool armed);
void xrr_set_client_alife_create_bypass(bool allow);

static void lua_net_set_client_create_gate(XrrNetManager*, bool armed)
{ xrr_set_client_alife_create_gate(armed); }

static void lua_net_set_client_create_bypass(XrrNetManager*, bool allow)
{ xrr_set_client_alife_create_bypass(allow); }

// Mod extension hook for the info-portion send filter. xrRazom's own names live
// in the built-in table in xrr_info_filter.cpp, not here.
static void lua_net_block_info_portion(XrrNetManager*, pcstr name)
{ xrr::infofilter::block(name); }

// Peer-session ownership gate on the two global teardown verbs. _G.alife_release
// routes an in-session release through xrr_release_entity, so this thunk — not
// alife():release — is the door most script code actually reaches.
static void lua_gated_force_destroy_object(u16 id)
{
    if (xrr_peer_release_blocked(id, "xrr_force_destroy_object")) return;
    xrr_force_destroy_object(id);
}

static void lua_gated_release_entity(u16 id)
{
    if (xrr_peer_release_blocked(id, "xrr_release_entity")) return;
    xrr_release_entity(id);
}

// ═══════════════════════════════════════════════════════════════════════

// Engine-bridge: single luabind registration entry point so
// script_engine_export.cpp needs no xrRazom internals.
void xrr_script_register(lua_State* L)
{
    XrrNetManager::script_register(L);
}

void XrrNetManager::script_register(lua_State* L)
{
    module(L)
    [
        // ── XrrNet() — session / connection ───────────────────────────
        class_<XrrNetManager>("XrrNetType")
            .def("IsHost",                   &XrrNetManager::is_host)
            .def("IsListening",              &lua_IsListening)
            .def("IsConnected",              &lua_IsConnected)
            .def("IsSteamMode",              &lua_IsSteamMode)
            .def("GetNickName",              &XrrNetManager::get_nickname)
            .def("RequestNameChange",        &lua_net_request_name_change)
            .def("IsJoinComplete",           &lua_net_is_join_complete)
            .def("JoinSettling",             &lua_net_join_settling)
            .def("GetMySNETID",              &lua_GetMySNETID)
            .def("StartHost",                &XrrNetManager::start_host)
            .def("StartHostLAN",             &XrrNetManager::start_host_lan)
            .def("StartHostAuto",            &XrrNetManager::start_host_auto)
            .def("Connect",                  &XrrNetManager::connect)
            .def("SetGameLoaded",            &XrrNetManager::set_game_loaded)
            .def("SetNewsBroadcast",         &XrrNetManager::set_news_broadcast)
            .def("PackI18nText",             &lua_net_pack_i18n_text)
            .def("UnpackI18nText",           &lua_net_unpack_i18n_text)
            .def("ResyncDifficulty",         &XrrNetManager::resync_difficulty)
            .def("SendTeleportAll",          &lua_net_send_teleport_all)
            .def("SendTeleportRequest",      &lua_net_send_teleport_request)
            .def("Update",                   &XrrNetManager::tick)
            .def("EndSession",               &XrrNetManager::end_session)
            .def("ConsumePendingAutoRejoin", &XrrNetManager::consume_pending_auto_rejoin)
            .def("ConsumeShowConnecting",    &XrrNetManager::consume_show_connecting)
            .def("SetPendingError",          &XrrNetManager::set_pending_error)
            .def("PendingError",             &XrrNetManager::pending_error)
            .def("ClearPendingError",        &XrrNetManager::clear_pending_error)
            .def("BlockInfoPortion",         &lua_net_block_info_portion)
            .def("SetClientCreateGate",      &lua_net_set_client_create_gate)
            .def("SetClientCreateBypass",    &lua_net_set_client_create_bypass)
            .def("PendingJoinFaction",       &XrrNetManager::pending_join_faction)
            .def("HostEcoTier",              &XrrNetManager::host_eco_tier)
            .def("SendAchievementEarned",       &lua_SendAchievementEarned)
            .def("IsApplyingRemoteAchievement", &lua_IsApplyingRemoteAchievement)
            .def("IsApplyingRemoteInfo",        &lua_IsApplyingRemoteInfo)
            .def("SendRouteOpened",             &lua_SendRouteOpened)
            .def("SendEncyclopediaUnlocked",    &lua_SendEncyclopediaUnlocked)
            .def("SetLocalStatsBlob",           &XrrNetManager::set_local_stats_blob)
            .def("SetLocalConditionBlob",       &XrrNetManager::set_local_condition_blob)
            .def("McmAuthoritySetBool",         &lua_McmAuthoritySetBool)
            .def("McmAuthoritySetNumber",       &lua_McmAuthoritySetNumber)
            .def("McmAuthoritySetString",       &lua_McmAuthoritySetString)
            .def("McmAuthorityRemove",          &lua_McmAuthorityRemove)
            .def("McmAuthorityFlush",           &lua_McmAuthorityFlush)
            .def("McmOverlayTag",               &lua_McmOverlayTag)
            .def("McmOverlayBool",              &lua_McmOverlayBool)
            .def("McmOverlayNumber",            &lua_McmOverlayNumber)
            .def("McmOverlayString",            &lua_McmOverlayString),

        // ── XrrPlayers() — player proxy / peer data / animation ──────
        class_<XrrPlayersFacade>("XrrPlayersType")
            .def("SpawnPeerProxy",               &lua_players_spawn_proxy)
            .def("ReleasePeerProxy",             &lua_players_release_proxy)
            .def("IsPlayerDummy",                &lua_players_is_dummy)
            .def("PlayerDummyPeerNetid",         &lua_players_dummy_peer_netid)
            .def("EmitJoinSyncTo",               &lua_players_emit_join_sync)
            .def("HasPeerData",                  &lua_players_has_peer_data)
            .def("AnyPeerBeyond",                &lua_players_any_peer_beyond)
            .def("GetPeerFaction",               &lua_players_get_peer_faction)
            .def("GetPeerFactionAt",             &lua_players_get_peer_faction_at)
            .def("SendLoadLevel",                &lua_players_send_load_level)
            .def("SendShowStart",                &lua_players_send_show_start)
            .def("SendPeerAnim",                 &lua_players_send_peer_anim)
            .def("SendPeerAnimItem",             &lua_players_send_peer_anim_item)
            .def("SendPeerAnimLoopItem",         &lua_players_send_peer_anim_loop_item)
            .def("SendCharacterSelect",          &lua_players_send_character_select)
            .def("SendPeerLoadLastSaveRequest",  &lua_players_send_load_last_save_req)
            .def("SendTransitionPending",        &lua_players_send_transition_pending)
            .def("ForceSendInventorySnapshot",   &lua_players_force_send_inventory)
            .def("SendChat",                     &lua_players_send_chat)
            .def("SetChatInputOpen",             &lua_players_set_chat_input_open)
            .def("ReportDisguise",               &lua_players_report_disguise)
            .def("ReportFactionChange",          &lua_players_report_faction_change)
            // Disguise v2 — host-authoritative suspicion / exposure (evaluator is C++;
            // Lua reports peer inputs, pushes tuning, and reads the synced meter)
            .def("ReportDisguiseInput",          &lua_players_report_disguise_input)
            .def("DisguiseSuspicion",            &lua_players_disguise_suspicion)
            .def("SetDisguiseCfg",               &lua_players_set_disguise_cfg)
            .def("SetDisguiseFactors",           &lua_players_set_disguise_factors)
            .def("SetDisguiseAwareness",         &lua_players_set_disguise_awareness)
            .def("BroadcastMyDisguise",          &lua_players_broadcast_my_disguise)
            // "Send To" inventory submenu (Tronex UIInventory monkey-patch)
            .def("GetPeerCount",                 &lua_players_peer_count)
            .def("GetPeerNetidAt",               &lua_players_peer_netid_at)
            .def("GetPeerLocalIdAt",             &lua_players_peer_local_id_at)
            .def("GetPeerLocalIdByConn",         &lua_players_peer_local_id_by_conn)
            .def("GetPeerNicknameAt",            &lua_players_get_peer_nickname_at)
            .def("GetPeerHealthAt",              &lua_players_get_peer_health_at)
            .def("IsPeerWoundedAt",              &lua_players_is_peer_wounded_at)
            .def("IsLocalWounded",               &lua_players_is_local_wounded)
            .def("RescueKeyDown",                &lua_players_rescue_key_down)
            .def("RescueKeyUp",                  &lua_players_rescue_key_up)
            .def("GetPeerOutfitAt",              &lua_players_get_peer_outfit_at)
            .def("IsPeerHostAt",                 &lua_players_is_peer_host_at)
            // PEER_VAR persistent per-peer key→value store
            .def("SetPeerVar",                   &lua_players_set_peer_var)
            .def("GetPeerVar",                   &lua_players_get_peer_var)
            .def("SetPeerVarOf",                 &lua_players_set_peer_var_of)
            .def("GetPeerVarOf",                 &lua_players_get_peer_var_of)
            .def("SendGiveItem",                 &lua_players_send_give_item)
            .def("SendGiftSection",              &lua_players_send_gift_section)
            .def("SendMoneyTransfer",            &lua_players_send_money)
            // NPC-reaction (xr_meet) peer posture queries (xrr_patch_meet)
            .def("IsProxySafemode",              &lua_players_proxy_safemode)
            .def("IsProxyWeaponStrapped",        &lua_players_proxy_strapped)
            // Warfare auto-capture (host-side multi-actor proximity + peer tip)
            .def("NearestPlayerInRangeXZ",       &lua_players_nearest_in_range_xz)
            // Host → one peer screen message (kind + opaque arg, composed peer-side)
            .def("SendPeerScreenMsg",            &lua_players_send_peer_screen_msg),

        // ── XrrMirrors() — mirror NPC registry ───────────────────────
        class_<XrrMirrorsFacade>("XrrMirrorsType")
            .def("IsMirror",         &lua_mirrors_is_mirror)
            .def("IsMirrorOrCorpse", &lua_mirrors_is_mirror_or_corpse),

        // ── XrrAlife() — entity lifecycle / ID mapping ───────────────
        class_<XrrAlifeFacade>("XrrAlifeType")
            .def("RequestEntityDespawn",  &lua_alife_request_despawn)
            .def("GetLocalItemIDByHostID", &lua_alife_local_item_by_host)
            .def("StashHostId",           &lua_alife_stash_host_id)
            .def("SquadAnchor",           &lua_alife_squad_anchor)
            .def("HostIdIsSquad",         &lua_alife_host_id_is_squad)
            .def("PinShadow",             &lua_alife_pin_shadow)
            .def("SendGetTask",              &lua_alife_send_get_task)
            .def("SendTaskEnemySpot",        &lua_alife_send_task_enemy_spot)
            .def("SendForcedTaskState",      &lua_alife_send_forced_task_state)
            .def("SetPeerDialogActive",      &lua_alife_set_peer_dialog_active)
            .def("SetNpcFlags",              &lua_alife_set_npc_flags)
            .def("IsNpcTrader",              &lua_alife_is_npc_trader)
            .def("OnTradeUiOpened",          &lua_alife_on_trade_ui_opened)
            .def("OnTradeUiClosed",          &lua_alife_on_trade_ui_closed)
            .def("SendQuestListRequest",     &lua_alife_send_quest_list_request)
            .def("SendQuestListResponse",    &lua_alife_send_quest_list_response)
            .def("SendQuestAccept",          &lua_alife_send_quest_accept)
            .def("SendQuestAcceptFetch",     &lua_alife_send_quest_accept_fetch)
            .def("SendQuestSkip",            &lua_alife_send_quest_skip)
            .def("SendFactionSet",           &lua_alife_send_faction_set)
            .def("SendQuestReward",          &lua_alife_send_quest_reward)
            .def("PartyItemCount",           &lua_alife_party_item_count)
            .def("ConsumePartyItems",        &lua_alife_consume_party_items)
            .def("ArmQuestConsume",          &lua_alife_arm_quest_consume)
            .def("SendStatIncrement",        &lua_alife_send_stat_increment)
            .def("SendStatIncrementAll",     &lua_alife_send_stat_increment_all)
            .def("SendRankingRequest",       &lua_alife_send_ranking_request)
            .def("SendRankingResponse",      &lua_alife_send_ranking_response)
            .def("SendPdaInfo",              &lua_alife_send_pda_info)
            .def("SendPdaStashReveal",       &lua_alife_send_pda_stash_reveal)
            .def("SendRfBind",               &lua_alife_send_rf_bind),

        // ── XrrWorld() — world state sync RPCs ───────────────────────
        class_<XrrWorldFacade>("XrrWorldType")
            .def("SendInteract",             &lua_world_send_interact)
            .def("SendUseIntent",            &lua_world_send_use_intent)
            .def("SendDoorState",            &lua_world_send_door_state)
            .def("SendRadioChannelState",    &lua_world_send_radio_channel_state)
            .def("SendEmissionPsy",          &lua_world_send_emission_psy)
            .def("SendAnomalyZonesSync",     &lua_world_send_anomaly_zones)
            .def("SendArtifactPathsSync",    &lua_world_send_artifact_paths)
            .def("SendPulseAnomaly",         &lua_world_send_pulse_anomaly)
            .def("SendTimeChanged",          &lua_world_send_time_changed)
            .def("SendWeatherChanged",       &lua_world_send_weather_changed)
            .def("SendHudTimer",             &lua_world_send_hud_timer)
            .def("SendWorldEffector",        &lua_world_send_world_effector)
            .def("SendPeerStashDeploy",      &lua_world_send_peer_stash_deploy)
            .def("SendPeerStashCleaned",     &lua_world_send_peer_stash_cleaned)
            .def("BroadcastContainerContents", &lua_world_broadcast_container)
            .def("RequestContainerContents", &lua_world_request_container)
            .def("SendContainerDetach",      &lua_world_send_container_detach)
            .def("SendContainerUnload",      &lua_world_send_container_unload)
            .def("SendContainerDisassemble", &lua_world_send_container_disassemble)
            .def("IsItemIntentPending",      &lua_world_item_intent_pending)
            .def("SendPeerMinePlant",        &lua_world_send_peer_mine_plant)
            .def("MarkPlantedExplosive",     &lua_world_mark_planted_explosive)
            .def("MarkSeObjectDirty",        &lua_world_mark_se_dirty)
            .def("SendSleepRequest",         &lua_world_send_sleep_request)
            .def("BroadcastSleepBegin",      &lua_world_broadcast_sleep_begin)
            .def("SendTimeAdvanceRequest",   &lua_world_send_time_advance_request)
            .def("ArmTimeSuppress",          &lua_world_arm_time_suppress)
            .def("DisarmTimeSuppress",       &lua_world_disarm_time_suppress)
            .def("ArmTimeForward",           &lua_world_arm_time_forward)
            .def("DisarmTimeForward",        &lua_world_disarm_time_forward)
            .def("SendMutantLootRequest",    &lua_world_send_mutant_loot_request)
            .def("SendMutantLootClose",      &lua_world_send_mutant_loot_close)
            .def("SendMutantLootedEdge",     &lua_world_send_mutant_looted_edge),

        // ── Global accessors ─────────────────────────────────────────
        def("XrrNet",     &lua_XrrNet),
        def("XrrPlayers", &lua_XrrPlayers),
        def("XrrMirrors", &lua_XrrMirrors),
        def("XrrAlife",   &lua_XrrAlife),
        def("XrrWorld",   &lua_XrrWorld),
        // Gated by the peer-session ownership rule; xrr_release_direct is the
        // ungated alias for peer-local entities the host never knew about.
        def("xrr_force_destroy_object",       &lua_gated_force_destroy_object),
        def("xrr_release_entity",             &lua_gated_release_entity),
        def("xrr_release_direct",             &xrr_release_entity),
        def("xrr_is_host_owned",              &xrr_is_host_owned_entity),
        def("xrr_set_news_sound",             &xrr_set_news_sound),
        def("xrr_pending_npc_lock_host_id",   &xrr_pending_npc_lock_host_id),
        def("xrr_spawn_actor_item",           &xrr_spawn_section_into_actor)
    ];
}
