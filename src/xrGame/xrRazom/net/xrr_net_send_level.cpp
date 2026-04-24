#include "stdafx.h"
#include "pch_script.h"
#include "xrr_net_manager.h"
#include "../core/xrr_buf.h"
#include <steam/isteamnetworkingsockets.h>

// ── Level transition RPCs ─────────────────────────────────────────────────────
// Host → peer: tell client which level to load and spawn position.
// These are sent during the join handshake (Phase 4).

void XrrNetManager::send_load_level(u64 peer_netid, pcstr level_name,
                                    u32 lvid, u32 gvid,
                                    float x, float y, float z)
{
    XrrWriter w;
    w.w_str(level_name);
    w.w_u32(lvid);
    w.w_u32(gvid);
    w.w_f32(x);
    w.w_f32(y);
    w.w_f32(z);
    send_rpc_to(peer_netid, XrrMsgType::LOAD_LEVEL, w.buf);
    Msg("[xrRazom] Sent LOAD_LEVEL to peer %llu: level=%s", peer_netid, level_name);
}

void XrrNetManager::send_show_start(u64 peer_netid, pcstr level_name,
                                    u32 lvid, u32 gvid,
                                    float x, float y, float z)
{
    XrrWriter w;
    w.w_str(level_name);
    w.w_u32(lvid);
    w.w_u32(gvid);
    w.w_f32(x);
    w.w_f32(y);
    w.w_f32(z);
    send_rpc_to(peer_netid, XrrMsgType::SHOW_START, w.buf);
    Msg("[xrRazom] Sent SHOW_START to peer %llu: level=%s", peer_netid, level_name);
}

void XrrNetManager::send_client_ready(pcstr visual, pcstr faction,
                                      float x, float y, float z, u32 lvid, u16 gvid)
{
    if (!m_client.is_connected()) return;
    XrrWriter w;
    w.w_u64(get_my_snetid());
    w.w_str(visual  ? visual  : "");
    w.w_str(faction ? faction : "");
    w.w_f32(x); w.w_f32(y); w.w_f32(z);
    w.w_u32(lvid);
    w.w_u16(gvid);
    m_rpc.send_reliable(m_client.connection(), XrrMsgType::CLIENT_READY, w.buf);
    Msg("[xrRazom] ClientReady sent: visual=%s faction=%s pos=(%.1f,%.1f,%.1f) lvid=%u gvid=%u",
        visual, faction, x, y, z, lvid, gvid);
}
