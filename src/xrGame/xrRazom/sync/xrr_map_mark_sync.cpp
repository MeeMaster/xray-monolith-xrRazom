#include "stdafx.h"
#include "pch_script.h"

#include "xrr_map_mark_sync.h"

#include "../core/xrr_buf.h"
#include "../core/xrr_engine_bridge.h"
#include "../net/xrr_net_manager.h"
#include "../player/xrr_player_manager.h"

#include "map_marks.h"

namespace {

// The owner is written by the host only; a peer's request carries 0 there.
void write_mark(XrrWriter& w, const SMapMark& m)
{
    w.w_u32(m.id);
    w.w_str(m.level.c_str());
    w.w_vec3(m.pos);
    w.w_u8(m.icon);
    w.w_str(m.text.c_str());
    w.w_u64(m.owner);
    w.w_u32(m.argb);
}

bool read_mark(XrrReader& rd, SMapMark& m)
{
    m.id = rd.r_u32();
    const XrrStrView level = rd.r_str();
    m.pos = rd.r_vec3();
    m.icon = rd.r_u8();
    const XrrStrView text = rd.r_str();
    m.owner = rd.r_u64();
    m.argb = rd.r_u32();
    if (!rd.good())
        return false;
    m.level = xr_string(level.ptr, level.len).c_str();
    m.text.assign(text.ptr, text.len);
    return true;
}

XrrWriter op_writer(XrrMapMarkOp op)
{
    XrrWriter w;
    w.w_u8(u8(op));
    return w;
}

void host_handle_request(XrrMapMarkOp op, const SMapMark& m, HSteamNetConnection sender)
{
    XrrNetManager* mgr = XrrNetManager::get();
    const u64 from = mgr->get_player_manager()->netid_by_conn(sender);
    if (!from)
    {
        Msg("![xrRazom][MapMark] dropped: request from an unknown connection");
        return;
    }

    // The owner is whoever placed the mark; an edit keeps it.
    CMapMarkManager& marks = MapMarks();
    if (op == XrrMapMarkOp::REMOVE)
        marks.remove(m.id);
    else if (m.id == 0)
        marks.add(m.level, m.pos, m.icon, m.text.c_str(), m.argb, from);
    else
        marks.change(m.id, m.icon, m.text.c_str(), m.argb);
}

} // namespace

void xrr_map_mark_send_upsert(XrrNetManager* mgr, const SMapMark& m)
{
    XrrWriter w = op_writer(XrrMapMarkOp::UPSERT);
    write_mark(w, m);
    mgr->send_rpc_all(XrrMsgType::MAP_MARK, w.buf);
}

void xrr_map_mark_send_remove(XrrNetManager* mgr, u32 id)
{
    XrrWriter w = op_writer(XrrMapMarkOp::REMOVE);
    w.w_u32(id);
    mgr->send_rpc_all(XrrMsgType::MAP_MARK, w.buf);
}

void xrr_map_mark_send_snapshot(XrrNetManager* mgr, HSteamNetConnection conn)
{
    const CMapMarkManager& marks = MapMarks();
    XrrWriter w = op_writer(XrrMapMarkOp::SNAPSHOT);
    w.w_u32(marks.next_id());
    w.w_u16(u16(marks.marks().size()));
    for (const auto& it : marks.marks())
        write_mark(w, it.second);
    mgr->send_rpc_to_conn(conn, XrrMsgType::MAP_MARK, w.buf);
}

void xrr_map_mark_send_request(XrrNetManager* mgr, const SMapMark& m, bool remove)
{
    XrrWriter w = op_writer(remove ? XrrMapMarkOp::REMOVE : XrrMapMarkOp::UPSERT);
    if (remove)
        w.w_u32(m.id);
    else
    {
        SMapMark req = m;
        req.owner = 0;
        write_mark(w, req);
    }
    mgr->send_to_host_reliable(XrrMsgType::MAP_MARK, w.buf);
}

void xrr_map_mark_receive(XrrReader& rd, HSteamNetConnection sender)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr)
        return;

    const XrrMapMarkOp op = XrrMapMarkOp(rd.r_u8());
    SMapMark m;
    switch (op)
    {
    case XrrMapMarkOp::UPSERT:
        if (!read_mark(rd, m))
            return;
        break;
    case XrrMapMarkOp::REMOVE:
        m.id = rd.r_u32();
        if (!rd.good())
            return;
        break;
    case XrrMapMarkOp::SNAPSHOT:
    {
        if (mgr->is_host())
            return;
        const u32 next_id = rd.r_u32();
        const u16 count = rd.r_u16();
        if (!rd.good() || count > CMapMarkManager::max_marks)
        {
            Msg("![xrRazom][MapMark] SNAPSHOT dropped: count %u", u32(count));
            return;
        }
        xr_vector<SMapMark> board(count);
        for (SMapMark& b : board)
            if (!read_mark(rd, b))
            {
                Msg("![xrRazom][MapMark] SNAPSHOT dropped: malformed record");
                return;
            }
        MapMarks().apply_snapshot(next_id, board);
        return;
    }
    default:
        Msg("![xrRazom][MapMark] unknown op %u", u32(op));
        return;
    }

    if (mgr->is_host())
        host_handle_request(op, m, sender);
    else if (op == XrrMapMarkOp::REMOVE)
        MapMarks().apply_remove(m.id);
    else
        MapMarks().apply_upsert(m);
}

bool xrr_map_mark_forward(const SMapMark& m, bool remove)
{
    XrrNetManager* mgr = XrrNetManager::get();
    // Before the join completes the peer is still in its own world, whose board is its own.
    if (!mgr || mgr->is_host() || !mgr->is_session_active() || !mgr->is_join_complete())
        return false;
    xrr_map_mark_send_request(mgr, m, remove);
    return true;
}

void xrr_on_map_mark_applied(const SMapMark& m, bool removed)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_host() || !mgr->is_session_active())
        return;
    if (removed)
        xrr_map_mark_send_remove(mgr, m.id);
    else
        xrr_map_mark_send_upsert(mgr, m);
}
