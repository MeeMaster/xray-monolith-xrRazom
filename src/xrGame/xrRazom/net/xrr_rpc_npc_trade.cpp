#include "stdafx.h"
#include "pch_script.h"
#include "../core/xrr_lua_call.h"
#include "xrr_net_rpc.h"
#include "xrr_net_manager.h"
#include "../core/xrr_buf.h"
#include "../sync/xrr_npc_lock.h"
#include "../sync/xrr_pstor_serialize.h"
#include "../sync/xrr_trade_sync.h"
#include "../sync/xrr_container_sync.h"
#include "../sync/xrr_item_snapshot.h"
#include "../sync/xrr_pda_sync.h"
#include "Level.h"
#include "Actor.h"
#include "InventoryOwner.h"
#include "entity_alive.h"
#include "../player/xrr_player_manager.h"

// ── Container sync handlers ──────────────────────────────────────────────────

static void handle_container_request(lua_State* L, XrrReader& rd, HSteamNetConnection sender)
{
    const u16 id   = rd.r_u16();
    const u8  kind = rd.r_u8();
    auto* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_host()) return;

    if (kind == 1)
    {
        lua_pushnumber(L, id);
        xrr_lua_call_safe(L, "xrr_ensure_corpse_loot", 1);
        // Defer: create_release_item spawns items via alife():create()
        // which needs a server update tick to materialize in inventory.
        xrr_schedule_deferred_box_send(sender, id, /*solicited=*/true, /*kind=*/1);
        return;
    }

    // Box (kind==0): treasure is normally pre-generated when the box comes online
    // (eager box loot). Call xrr_ensure_box_loot anyway as an idempotent fallback
    // (no-op once generated). The treasure wire bit itself is derived inside
    // xrr_send_container_contents; here caches-state only picks the send mode:
    // content treasures use a poll-send so a just-generated stash is never
    // serialized empty; empty boxes send immediately.
    auto call_box_predicate = [&](const char* fn_name) -> bool
    {
        bool result = false;
        lua_getglobal(L, fn_name);
        if (lua_isfunction(L, -1))
        {
            lua_pushnumber(L, id);
            if (lua_pcall(L, 1, 1, 0) == 0)
            {
                result = lua_toboolean(L, -1) != 0;
                lua_pop(L, 1);
            }
            else
            {
                Msg("[xrRazom] Lua error in %s: %s", fn_name, lua_tostring(L, -1));
                lua_pop(L, 1);
            }
        }
        else
            lua_pop(L, 1);
        return result;
    };

    call_box_predicate("xrr_ensure_box_loot");                        // idempotent fallback
    const bool is_treasure = call_box_predicate("xrr_is_treasure_box");
    xrr_schedule_deferred_box_send(sender, id, /*solicited=*/true,
                                   /*kind=*/0, /*poll=*/is_treasure);
}

// Peer receives container contents from host, in XRR_BULK_CHUNK_BYTES-bounded
// chunks; wire_kind bit 0x08 marks the final chunk (see
// xrr_send_container_contents). Both kind==0 (box) and kind==1 (corpse) are
// handled entirely in C++.
static void handle_container_contents(lua_State* L, XrrReader& rd)
{
    if (!g_pGameLevel) return;

    const u16 id         = rd.r_u16();
    const u8  raw_kind   = rd.r_u8();
    const u8  kind       = raw_kind & 0x01;
    const bool is_treasure = (raw_kind & 0x02) != 0;
    const bool solicited   = (raw_kind & 0x04) != 0;
    const bool last_chunk  = (raw_kind & 0x08) != 0;
    const u16 item_count = rd.r_u16();

    Msg("[xrRazom] handle_container_contents: id=%u kind=%u items=%u solicited=%d last=%d",
        id, kind, item_count, solicited ? 1 : 0, last_chunk ? 1 : 0);

    const s32 total = xrr_container_contents_chunk(id, /*is_corpse=*/kind == 1,
                                                   last_chunk, item_count, rd);
    if (total < 0) return;   // more chunks pending — reconcile runs on the final one

    // Don't latch an empty box as synced — a content treasure that arrived empty
    // (lost a materialization race) must stay re-requestable on the next open.
    // Corpses (kind==1) keep the original behavior.
    if (solicited && (kind == 1 || total > 0))
        xrr_mark_container_synced(id);

    if (is_treasure && total > 0)
    {
        lua_pushnumber(L, id);
        xrr_lua_call_safe(L, "xrr_on_treasure_box_received", 1);
    }
}

static void handle_container_delta(lua_State* L, XrrReader& rd, HSteamNetConnection sender)
{
    const u8  action  = rd.r_u8();
    const u8  kind    = rd.r_u8();
    const u32 cont_id = rd.r_u32();

    // Action 2 — DETACH_ADDON: peer → host request, never relayed. The host
    // runs the vanilla detach; the result reaches every peer through the
    // container content push, not through this message.
    if (action == 2)
    {
        const u8 typ = rd.r_u8();
        XrrItemSnapshot snap;
        if (!snap.read(rd)) return;
        auto* mgr = XrrNetManager::get();
        if (mgr && mgr->is_host())
            xrr_host_container_detach_addon(L, sender, kind, static_cast<u16>(cont_id), typ, snap);
        return;
    }

    // Action 3 — UNLOAD_WEAPON: peer → host request, never relayed. The host
    // runs the vanilla unload (ammo spawns into the container); the result
    // reaches every peer through the container content push.
    if (action == 3)
    {
        XrrItemSnapshot snap;
        if (!snap.read(rd)) return;
        auto* mgr = XrrNetManager::get();
        if (mgr && mgr->is_host())
            xrr_host_container_unload(sender, kind, static_cast<u16>(cont_id), snap);
        return;
    }

    XrrItemSnapshot snap;
    if (!snap.read(rd)) return;

    // Wave 2 Stage 3: on the HOST a container move is a possession change, so
    // it needs the avatar of the peer whose intent this is. Stage 5b: a PEER
    // reads the taker from the wire instead — the host's relay/fanout appends
    // it (below and in xrr_notify_container_move), so the copy in the
    // container mirror is re-parented into the taker's avatar mirror rather
    // than destroyed (avatar inventories are real now).
    auto* mgr = XrrNetManager::get();
    u16 taker_avatar_id = u16(-1);
    u32 sender_conn     = 0;
    if (mgr && mgr->is_host())
    {
        const u64 netid = mgr->get_player_manager()->netid_by_conn(sender);
        const u32 hid   = netid ? mgr->player_dummy_host_id(netid) : 0;
        if (hid) taker_avatar_id = static_cast<u16>(hid);
        sender_conn = static_cast<u32>(sender);
    }
    else
    {
        u16 wire_taker = rd.r_u16();
        taker_avatar_id = rd.good() ? wire_taker : u16(-1);
    }

    // Host: re-broadcast to all other peers. Host-built: the snapshot's shared
    // id (Stage 3) is host-canonical, and the taker's avatar id rides along
    // (stage 5b) so every other peer re-parents its mirror copy by identity
    // exactly as the host does.
    if (mgr && mgr->is_host())
    {
        XrrWriter w;
        w.w_u8(action);
        w.w_u8(kind);
        w.w_u32(cont_id);
        snap.write(w);
        w.w_u16(taker_avatar_id);
        mgr->send_rpc_all_except(sender, XrrMsgType::CONTAINER_DELTA, w.buf);
    }

    // Translate host-side container ID to local ID on peer
    u32 local_cont = cont_id;
    if (mgr && !mgr->is_host())
    {
        if (kind == 1)
        {
            u16 cid = mgr->mirrors().client_id_including_dead(cont_id);
            if (cid != u16(-1)) local_cont = cid;
        }
        else if (kind == 0)
        {
            u16 sid = XrrPdaSync::stash_local_id(cont_id);
            if (sid != u16(-1)) local_cont = sid;
        }
    }

    xrr_apply_container_delta(action, kind, static_cast<u16>(local_cont), snap,
                              taker_avatar_id, sender_conn, cont_id);

    xrr_schedule_container_refresh(static_cast<u16>(local_cont));
}

// ── NPC lock handlers ────────────────────────────────────────────────────────

// Host-authoritative test: may the peer behind `sender` open dialog with the
// NPC identified by host id `npc_host_id`? The only genuine, host-position-
// independent reason a peer cannot talk is that the NPC is dead or an enemy of
// THAT peer (faction war or peer-attributed aggression).
//
// We deliberately do NOT consult CInventoryOwner::IsTalkEnabled(): xr_meet
// drives that flag from the HOST actor's proximity (the default `use` condlist
// is essentially `{=dist_to_actor_le(3)} true, false`), so a perfectly friendly
// NPC reads talk-disabled whenever the host is more than a few metres away —
// which is almost always the case when a *peer* is the one walking up. Using it
// here wrongly refused nearly every peer-side conversation with idle friendlies.
static bool host_can_peer_talk(u32 npc_host_id, HSteamNetConnection sender)
{
    CObject* npc_obj = Level().Objects.net_Find(static_cast<u16>(npc_host_id));
    if (!npc_obj) return false;

    CEntityAlive* npc_ea = smart_cast<CEntityAlive*>(npc_obj);
    if (!npc_ea || !npc_ea->g_Alive())
        return false;

    // Per-peer hostility: resolve the requesting peer's proxy stalker and test
    // the NPC's relation to it. CAI_Stalker::tfGetRelationType routes through
    // RELATION_REGISTRY (community + personal goodwill), so an NPC the peer has
    // angered — or one at war with the peer's faction — reads as enemy here even
    // when it stays friendly to the host. Proxy-missing falls through to allow
    // (talk is only attempted when co-located, so the proxy should be online).
    auto* mgr = XrrNetManager::get();
    if (mgr)
    {
        u64 netid = mgr->get_player_manager()->netid_by_conn(sender);
        u32 proxy_hid = (netid != 0) ? mgr->player_dummy_host_id(netid) : 0;
        if (proxy_hid != 0)
        {
            CObject*      proxy_obj = Level().Objects.net_Find(static_cast<u16>(proxy_hid));
            CEntityAlive* proxy_ea  = smart_cast<CEntityAlive*>(proxy_obj);
            if (proxy_ea && npc_ea->is_relation_enemy(proxy_ea))
                return false;
        }
    }

    return true;
}

// NPC pstor snapshot appended to the lock grant (u16 count + count × [key,
// value]). The peer's mirror never runs binder schemes (AI severed in C++), so
// pstor-based dialog preconditions — wounded_state (wound manager), victim_
// surrender, arbitrary mod save_var flags — are blind there. Snapshotting the
// host's pstor at grant time, before the peer builds its phrase list, covers
// the whole class with one message and no per-tick traffic. Same serializer +
// strip list as JOIN_ACTOR_PSTOR (xrr_join_sync.cpp::actor_pstor).
static void write_npc_pstor_blob(lua_State* L, u32 npc_host_id, XrrWriter& w)
{
    const size_t count_off = w.buf.size();
    w.w_u16(0);
    u16 count = 0;

    lua_getglobal(L, "xrr_get_npc_pstor");
    if (!lua_isfunction(L, -1)) { lua_pop(L, 1); return; }
    lua_pushnumber(L, npc_host_id);
    if (!xrr_lua_pcall(L, 1, 1, "NpcLock: xrr_get_npc_pstor()")) return;
    if (!lua_istable(L, -1)) { lua_pop(L, 1); return; }

    lua_pushnil(L);
    while (lua_next(L, -2) != 0)
    {
        // Strict LUA_TSTRING check (not lua_isstring): lua_tolstring on a
        // numeric key would convert it in place and corrupt lua_next.
        if (lua_type(L, -2) == LUA_TSTRING)
        {
            size_t klen = 0;
            const char* key = lua_tolstring(L, -2, &klen);
            const int vt = lua_type(L, -1);
            if (!pstor_strip_key(key, klen) &&
                vt != LUA_TFUNCTION && vt != LUA_TUSERDATA && vt != LUA_TTHREAD)
            {
                pstor_write_lua_str(w, key, klen);
                pstor_write_value(w, L, -1, 3);
                ++count;
            }
        }
        lua_pop(L, 1);
    }
    lua_pop(L, 1);  // pstor table

    pstor_patch_u16(w.buf, count_off, count);
}

static void handle_npc_lock(lua_State* L, XrrReader& rd, HSteamNetConnection sender)
{
    u32 npc_host_id = rd.r_u32();
    auto* mgr = XrrNetManager::get();
    if (!mgr) return;

    // Host path: process the lock request.
    if (mgr->is_host())
    {
        // xrRazom: gate the grant on genuine talkability for THIS peer (see
        // host_can_peer_talk). Without this gate the peer talk path is gateless:
        // RunTalkDialog takes the request-sent branch before OfferTalk, and
        // ResumeTalkDialog opens the window with no alive/relation check.
        if (!host_can_peer_talk(npc_host_id, sender))
        {
            XrrWriter wr;
            wr.w_u32(npc_host_id);
            wr.w_u8(2);  // 2 = refused: not talkable / hostile to this peer
            mgr->send_rpc_to_conn(sender, XrrMsgType::NPC_LOCK_RESULT, wr.buf);
            Msg("[xrRazom] handle_npc_lock HOST: talk REFUSED npc_host_id=%u (not talkable / hostile to peer)", npc_host_id);
            return;
        }

        bool granted = xrr_npc_lock_try(npc_host_id, sender);

        Msg("[xrRazom] handle_npc_lock HOST: npc_host_id=%u granted=%s", npc_host_id, granted ? "yes" : "no");

        XrrWriter wr;
        wr.w_u32(npc_host_id);
        wr.w_u8(granted ? 1 : 0);
        if (granted)
            write_npc_pstor_blob(L, npc_host_id, wr);
        mgr->send_rpc_to_conn(sender, XrrMsgType::NPC_LOCK_RESULT, wr.buf);

        if (granted)
        {
            // Mark busy locally (host).
            xrr_npc_busy_add(static_cast<u16>(npc_host_id));

            // Disable talk on host's NPC.
            CObject* obj = Level().Objects.net_Find(static_cast<u16>(npc_host_id));
            if (obj)
            {
                CInventoryOwner* owner = smart_cast<CInventoryOwner*>(obj);
                if (owner)
                {
                    owner->DisableTalk();
                    owner->DisableTrade();
                }
            }

            // Broadcast to OTHER peers so they disable talk on their local copy.
            XrrWriter bcast;
            bcast.w_u32(npc_host_id);
            mgr->send_rpc_all_except(sender, XrrMsgType::NPC_LOCK, bcast.buf);

            // A peer talking to this NPC counts as its "first meet" — vanilla
            // sets after_first_meet only via the host actor's own dialog use
            // (xr_meet.notify_on_use), so without this the xr_meet threat
            // reaction ("lower your weapon") never clears for armed peers.
            lua_pushnumber(L, npc_host_id);
            xrr_lua_call_safe(L, "xrr_on_peer_npc_talk", 1);
        }
        return;
    }

    // Peer path: received broadcast from host — another peer/host locked this NPC.
    // Translate host_id to local_id and mark busy.
    u16 local_id = static_cast<u16>(npc_host_id);
    u16 cid = mgr->mirrors().client_id(npc_host_id);
    if (cid != u16(-1))
        local_id = cid;

    xrr_npc_busy_add(local_id);

    CObject* obj = Level().Objects.net_Find(local_id);
    if (obj)
    {
        CInventoryOwner* owner = smart_cast<CInventoryOwner*>(obj);
        if (owner)
        {
            owner->DisableTalk();
            owner->DisableTrade();
            Msg("[xrRazom] handle_npc_lock PEER: disabled talk on local_id=%u (host_id=%u)", local_id, npc_host_id);
        }
    }
}

static void handle_npc_lock_result(lua_State* L, XrrReader& rd)
{
    u32 npc_host_id = rd.r_u32();
    u8  result      = rd.r_u8();
    auto* mgr = XrrNetManager::get();
    if (!mgr) return;

    Msg("[xrRazom] handle_npc_lock_result PEER: npc_host_id=%u result=%s",
        npc_host_id, (result == 1) ? "GRANTED" : (result == 2) ? "REFUSED" : "BUSY");

    if (result == 1)
    {
        // Install the NPC pstor snapshot appended to the grant (see
        // write_npc_pstor_blob) into the local mirror's storage BEFORE resuming
        // the dialog, so the phrase list is built against the host's state
        // (wounded_state, victim_surrender, mod save_var flags).
        if (rd.good())
        {
            u16 lid = static_cast<u16>(npc_host_id);
            u16 cid = mgr->mirrors().client_id(npc_host_id);
            if (cid != u16(-1))
                lid = cid;

            const XrrPlayerManager* ids = mgr->get_player_manager();
            const u16 count = rd.r_u16();
            u16 applied = 0;
            for (u16 i = 0; rd.good() && i < count; ++i)
            {
                XrrStrView key = rd.r_str();
                pstor_read_value(rd, L, ids);              // pushes value
                lua_getglobal(L, "xrr_install_npc_pstor_var");
                if (lua_isfunction(L, -1))
                {
                    lua_pushnumber(L, lid);
                    lua_pushlstring(L, key.ptr, key.len);
                    lua_pushvalue(L, -4);                  // value copy
                    if (xrr_lua_pcall(L, 3, 0, "xrr_install_npc_pstor_var"))
                        ++applied;
                }
                else
                    lua_pop(L, 1);                         // non-function global
                lua_pop(L, 1);                             // value
            }
            if (count)
                Msg("[xrRazom] NPC_LOCK_RESULT: npc pstor snapshot %u/%u vars -> local_id=%u",
                    applied, count, lid);
        }

        // Lock granted — resume the pending dialog.
        if (g_pGameLevel)
        {
            CActor* actor = smart_cast<CActor*>(Level().CurrentEntity());
            if (actor)
                actor->ResumeTalkDialog();
        }
    }
    else if (result == 2)
    {
        // Refused: the NPC is genuinely not talkable for us (dead, in a
        // scripted/combat state, or hostile to this peer). Just drop the
        // pending request — pressing use does nothing, like any NPC you can't
        // talk to in vanilla. No "busy" tip (that's a different situation).
        xrr_clear_pending_npc_lock();
    }
    else
    {
        xrr_clear_pending_npc_lock();
        // Denied because another player holds the dialog lock — show "NPC busy".
        xrr_lua_call_safe(L, "xrr_on_npc_lock_denied", 0);
    }
}

static void xrr_enable_npc_talk(u32 npc_host_id, XrrNetManager* mgr)
{
    u16 local_id = static_cast<u16>(npc_host_id);
    if (!mgr->is_host())
    {
        u16 cid = mgr->mirrors().client_id(npc_host_id);
        if (cid != u16(-1))
            local_id = cid;
    }

    xrr_npc_busy_remove(local_id);

    CObject* obj = Level().Objects.net_Find(local_id);
    if (obj)
    {
        CInventoryOwner* owner = smart_cast<CInventoryOwner*>(obj);
        if (owner)
        {
            owner->EnableTalk();
            owner->EnableTrade();
            Msg("[xrRazom] NPC_UNLOCK: re-enabled talk on local_id=%u (host_id=%u)", local_id, npc_host_id);
        }
    }
}

// Host-side full unlock for one NPC — see xrr_npc_lock.h. The lock-map entry is
// usually already gone (the disconnect path erased it via release_all); the
// release here is idempotent and just guards against other callers.
void xrr_host_force_unlock_npc(u32 npc_host_id)
{
    auto* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_host()) return;

    xrr_npc_lock_release(npc_host_id);
    xrr_enable_npc_talk(npc_host_id, mgr);  // clears busy + EnableTalk/Trade on host copy

    // Tell every remaining peer to re-enable talk on its mirror of this NPC.
    xrr_send_npc_unlock(npc_host_id);  // host → send_rpc_all
    Msg("[xrRazom] xrr_host_force_unlock_npc: NPC %u unlocked after peer drop", npc_host_id);
}

static void handle_npc_unlock(lua_State* /*L*/, XrrReader& rd, HSteamNetConnection sender)
{
    u32 npc_host_id = rd.r_u32();
    auto* mgr = XrrNetManager::get();
    if (!mgr) return;

    if (mgr->is_host())
    {
        xrr_npc_lock_release(npc_host_id);
        xrr_enable_npc_talk(npc_host_id, mgr);

        XrrWriter w;
        w.w_u32(npc_host_id);
        mgr->send_rpc_all_except(sender, XrrMsgType::NPC_UNLOCK, w.buf);
    }
    else
    {
        // Peer received broadcast — re-enable talk on local copy.
        xrr_enable_npc_talk(npc_host_id, mgr);
    }
}

// ── Trader sync handlers ─────────────────────────────────────────────────────

static void handle_trader_stock(lua_State* L, XrrReader& rd, HSteamNetConnection sender)
{
    u32 npc_host_id = rd.r_u32();
    auto* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_host()) return;

    if (!xrr_npc_lock_is_held_by(npc_host_id, sender))
    {
        Msg("![xrRazom] handle_trader_stock: peer does not hold lock for npc=%u", npc_host_id);
        return;
    }

    // Refresh the trader's stock the way vanilla does for the host actor
    // (trade_manager.update → buy_supplies, self-gated on resupply_time).
    // Vanilla's only trigger is host-actor proximity / dialog, so a trader far
    // from the host actor never restocked and its ruck held only the natural
    // loadout ammo — the peer's trade window came up near-empty.
    lua_pushnumber(L, npc_host_id);
    xrr_lua_call_safe(L, "xrr_prepare_trader_stock", 1);

    // If buy_supplies just spawned items they materialize in CInventory a few
    // frames from now — park the response on the restock-diff tick so the
    // peer's first stock is complete (the diff excludes this peer; everyone
    // else still gets TRADER_DELTA).
    if (xrr_host_restock_pending(static_cast<u16>(npc_host_id)))
    {
        xrr_host_defer_stock_send(static_cast<u16>(npc_host_id), sender);
        Msg("[xrRazom] handle_trader_stock: npc=%u restocking, response deferred", npc_host_id);
        return;
    }

    xrr_send_trader_stock(sender, npc_host_id);
}

static void handle_trader_stock_resp(lua_State* /*L*/, XrrReader& rd)
{
    // Chunked: consume the pending-UI flag only once the FINAL chunk has been
    // reconciled (xrr_receive_trader_stock returns true) — clearing it on the
    // first chunk would lose the trade-window open.
    if (xrr_receive_trader_stock(rd, xrr_trade_is_stock_pending()))
        xrr_trade_set_stock_pending(false);
}

// Wave 2 Stage 4: the avatar of the peer whose trade intent this is. A trade is
// a possession change now, so the host needs somewhere to move its entity to —
// same resolve handle_container_delta does for a container take. u16(-1) when
// the peer's avatar has not materialised yet: the intent is still honoured, it
// just degrades to the pre-Stage-4 destroy / spawn.
static u16 sender_avatar_id(XrrNetManager* mgr, HSteamNetConnection sender)
{
    if (!mgr || !mgr->is_host()) return u16(-1);
    const u64 netid = mgr->get_player_manager()->netid_by_conn(sender);
    const u32 hid   = netid ? mgr->player_dummy_host_id(netid) : 0;
    return hid ? static_cast<u16>(hid) : u16(-1);
}

static void handle_trader_buy(lua_State* /*L*/, XrrReader& rd, HSteamNetConnection sender)
{
    u32 npc_host_id = rd.r_u32();
    XrrItemSnapshot snap;
    if (!snap.read(rd)) return;

    // PeerDb tracking: trader transactions fire CActor::OnItemTake on the peer,
    // so xrr_on_actor_item_take emits INV_ITEM_OP ADD with full state.  No
    // direct PeerDb call here — the section-keyed on_trader_buy/sell were
    // retired with the delta-arch rewire.
    xrr_host_process_buy(npc_host_id, snap, sender,
                         sender_avatar_id(XrrNetManager::get(), sender));
}

static void handle_trader_sell(lua_State* /*L*/, XrrReader& rd, HSteamNetConnection sender)
{
    u32 npc_host_id = rd.r_u32();
    XrrItemSnapshot snap;
    if (!snap.read(rd)) return;

    // PeerDb tracking: see handle_trader_buy comment above.
    xrr_host_process_sell(npc_host_id, snap, sender,
                          sender_avatar_id(XrrNetManager::get(), sender));
}

static void handle_trader_delta(lua_State* /*L*/, XrrReader& rd)
{
    u32 npc_host_id = rd.r_u32();
    u8  action      = rd.r_u8();
    XrrItemSnapshot snap;
    if (!snap.read(rd)) return;
    u32 new_money   = rd.r_u32();
    if (!rd.good()) return;
    // Stage 5b: the avatar the removed item moved into (0xFFFF = none — sells,
    // restock corrections; those converge via other channels).
    u16 taker = rd.r_u16();
    if (!rd.good()) taker = u16(-1);

    xrr_apply_trader_delta(npc_host_id, action, snap, new_money, taker);
}

// ── MUTANT_LOOT — host-authoritative mutant-corpse loot ──────────────────────
// Wire spec in xrr_net_rpc.h. Host logic lives in Lua (xrr_net_server.script:
// OnMutantLootRequest/OnMutantLootClose — it drives vanilla ui_mutant_loot
// state); peer logic in xrr_net_client/xrr_patch_client. This handler only
// marshals ids (host↔local mapping, same policy as container sync) and the
// pstor loot-table blob.
static void handle_mutant_loot(lua_State* L, XrrReader& rd, HSteamNetConnection sender)
{
    const u8 sub = rd.r_u8();
    auto* mgr = XrrNetManager::get();
    if (!mgr) return;

    switch (sub)
    {
    case XRR_MLOOT_REQUEST:   // host: take lock + roll, reply STATE to sender
    {
        if (!mgr->is_host()) return;
        const u16 host_id = rd.r_u16();
        const u64 netid   = mgr->get_player_manager()->netid_by_conn(sender);

        lua_getglobal(L, "OnMutantLootRequest");
        if (!lua_isfunction(L, -1)) { lua_pop(L, 1); return; }
        lua_pushnumber(L, host_id);
        xrr_lua_push_u64_str(L, netid);
        if (lua_pcall(L, 2, 2, 0) != 0)
        {
            Msg("[xrRazom] Lua error in OnMutantLootRequest: %s", lua_tostring(L, -1));
            lua_pop(L, 1);
            return;
        }
        // stack: verdict (number), loot table (or nil)
        const u8 verdict = static_cast<u8>(lua_tonumber(L, -2));
        XrrWriter w;
        w.w_u8(XRR_MLOOT_STATE);
        w.w_u16(host_id);
        w.w_u8(verdict);
        if (verdict == 0)
            pstor_write_value(w, L, -1, 3);
        lua_pop(L, 2);
        mgr->send_rpc_to_conn(sender, XrrMsgType::MUTANT_LOOT, w.buf);
        return;
    }
    case XRR_MLOOT_STATE:     // peer: verdict + table for our pending open
    {
        if (mgr->is_host()) return;
        const u16 host_id = rd.r_u16();
        const u8  verdict = rd.r_u8();
        const u16 local_id = mgr->mirrors().client_id_including_dead(host_id);
        if (local_id == u16(-1))
        {
            Msg("![xrRazom] MUTANT_LOOT state: no local mirror for host_id=%u", host_id);
            return;
        }
        lua_pushnumber(L, local_id);
        lua_pushnumber(L, verdict);
        int nargs = 2;
        if (verdict == 0)
        {
            pstor_read_value(rd, L);
            ++nargs;
        }
        xrr_lua_call_safe(L, "OnMutantLootState", nargs);
        return;
    }
    case XRR_MLOOT_CLOSE:     // host: write remaining table back, release lock
    {
        if (!mgr->is_host()) return;
        const u16 host_id = rd.r_u16();
        const u8  more    = rd.r_u8();
        const u64 netid   = mgr->get_player_manager()->netid_by_conn(sender);
        lua_pushnumber(L, host_id);
        lua_pushboolean(L, more != 0);
        pstor_read_value(rd, L);   // remaining loot table (or nil)
        xrr_lua_push_u64_str(L, netid);
        xrr_lua_call_safe(L, "OnMutantLootClose", 4);
        return;
    }
    case XRR_MLOOT_LOOTED:    // peer: mirror the host's looted-flag edge
    {
        if (mgr->is_host()) return;
        const u16 host_id = rd.r_u16();
        const u8  looted  = rd.r_u8();
        const u16 local_id = mgr->mirrors().client_id_including_dead(host_id);
        if (local_id == u16(-1)) return;   // corpse not mirrored here (e.g. released)
        lua_pushnumber(L, local_id);
        lua_pushboolean(L, looted != 0);
        xrr_lua_call_safe(L, "OnMutantLootedEdge", 2);
        return;
    }
    default:
        Msg("![xrRazom] MUTANT_LOOT: unknown sub-action %u", sub);
        return;
    }
}

// ── Dispatcher ───────────────────────────────────────────────────────────────

bool xrr_dispatch_npc_trade_msg(lua_State* L, XrrMsgType type, XrrReader& rd,
                                HSteamNetConnection sender)
{
    switch (type)
    {
    case XrrMsgType::MUTANT_LOOT:        handle_mutant_loot(L, rd, sender); return true;
    case XrrMsgType::CONTAINER_REQUEST:  handle_container_request(L, rd, sender); return true;
    case XrrMsgType::CONTAINER_CONTENTS: handle_container_contents(L, rd); return true;
    case XrrMsgType::CONTAINER_DELTA:    handle_container_delta(L, rd, sender); return true;
    case XrrMsgType::NPC_LOCK:           handle_npc_lock(L, rd, sender); return true;
    case XrrMsgType::NPC_LOCK_RESULT:    handle_npc_lock_result(L, rd); return true;
    case XrrMsgType::NPC_UNLOCK:         handle_npc_unlock(L, rd, sender); return true;
    case XrrMsgType::TRADER_STOCK:       handle_trader_stock(L, rd, sender); return true;
    case XrrMsgType::TRADER_STOCK_RESP:  handle_trader_stock_resp(L, rd); return true;
    case XrrMsgType::TRADER_BUY:         handle_trader_buy(L, rd, sender); return true;
    case XrrMsgType::TRADER_SELL:        handle_trader_sell(L, rd, sender); return true;
    case XrrMsgType::TRADER_DELTA:       handle_trader_delta(L, rd); return true;
    default: return false;
    }
}
