#include "stdafx.h"
#include "pch_script.h"
#include "xrr_mcm_sync.h"
#include "../net/xrr_net_manager.h"
#include "../net/xrr_net_rpc.h"
#include "../core/xrr_buf.h"
#include "../core/xrr_lua_call.h"
#include "Level.h"                  // g_pGameLevel — "is there a world to notify?"
#include <cstdio>

namespace
{

struct McmValue
{
    u8        tag = XRR_MCM_TAG_STRING;
    bool      b   = false;
    double    n   = 0.0;
    xr_string s;
};

// Host: the values this machine authors. Peer: the overlay it received. One
// struct, two roles — a machine is only ever one of the two at a time.
xr_map<xr_string, McmValue> s_map;

// Host only: keys touched since the last flush().
xr_set<xr_string> s_pending_upsert;
xr_set<xr_string> s_pending_remove;

// Lua's own number → string form (LUAI_NUMFFORMAT), so a host-side number read
// as a string matches what MCM would have stored via tostring().
xr_string number_to_string(double v)
{
    char buf[40];
    std::snprintf(buf, sizeof(buf), "%.14g", v);
    return xr_string(buf);
}

const McmValue* find(pcstr path)
{
    if (!path || !*path) return nullptr;
    auto it = s_map.find(xr_string(path));
    return it == s_map.end() ? nullptr : &it->second;
}

void mark_upsert(pcstr path)
{
    s_pending_upsert.insert(xr_string(path));
    s_pending_remove.erase(xr_string(path));
}

// The host re-pushes its whole authored set on every world entry (on_game_start
// runs per level load), so without a compare every level transition would ship a
// full DELTA and make each peer re-run every affected mod's settings re-init for
// nothing. Only a real change is worth a message.
//
// Tested against find(), never against operator[]'s default-constructed entry:
// that default is a tag-STRING empty string, which would alias a genuinely new
// key whose value happens to be "" and swallow its DELTA.
bool unchanged(pcstr path, const McmValue& v)
{
    const McmValue* e = find(path);
    if (!e || e->tag != v.tag) return false;
    switch (v.tag)
    {
    case XRR_MCM_TAG_BOOL:   return e->b == v.b;
    case XRR_MCM_TAG_NUMBER: return e->n == v.n;
    default:                 return e->s == v.s;
    }
}

void store(pcstr path, const McmValue& v)
{
    if (unchanged(path, v)) return;
    s_map[xr_string(path)] = v;
    mark_upsert(path);
}

void write_entry(XrrWriter& w, const xr_string& path, const McmValue& v)
{
    w.w_str(path.c_str());
    w.w_u8(v.tag);
    switch (v.tag)
    {
    case XRR_MCM_TAG_BOOL:   w.w_bool(v.b); break;
    case XRR_MCM_TAG_NUMBER: w.w_f64(v.n);  break;
    default:                 w.w_str(v.s.c_str()); break;
    }
}

// Returns false on a malformed entry — the caller stops parsing, since a short
// read leaves the stream unaligned for everything after it.
bool read_entry(XrrReader& rd, xr_string& path, McmValue& v)
{
    v = McmValue();   // callers reuse one value across the loop
    const XrrStrView p = rd.r_str();
    if (!rd.good()) return false;
    path.assign(p.ptr, p.len);

    v.tag = rd.r_u8();
    switch (v.tag)
    {
    case XRR_MCM_TAG_BOOL:   v.b = rd.r_bool(); break;
    case XRR_MCM_TAG_NUMBER: v.n = rd.r_f64();  break;
    case XRR_MCM_TAG_STRING:
    {
        const XrrStrView s = rd.r_str();
        if (!rd.good()) return false;
        v.s.assign(s.ptr, s.len);
        break;
    }
    default:
        Msg("![xrRazom] mcm overlay: unknown value tag %u for '%s'", u32(v.tag), path.c_str());
        return false;
    }
    return rd.good();
}

// Hand the changed paths to Lua so mods that cached a value re-read it through
// the callbacks they already listen to. Gated on the peer's join gate, not just
// on a world existing: a delta can land at any point during the world build
// (join-flow messages drain throughout it), and firing mod settings callbacks
// mid-Phase-A is the thing that gate exists to prevent. The map is already
// correct by then — only the re-read waits.
void notify(lua_State* L, const xr_vector<xr_string>& paths)
{
    if (!L || paths.empty() || !g_pGameLevel) return;
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_game_loaded()) return;

    xr_string csv;
    for (const auto& p : paths)
    {
        if (!csv.empty()) csv += ",";
        csv += p;
    }
    lua_pushstring(L, csv.c_str());
    xrr_lua_call_safe(L, "OnMcmAuthorityDelta", 1);
}

}   // namespace

// ── Host: authoring ──────────────────────────────────────────────────────────

void XrrMcmSync::set_bool(pcstr path, bool v)
{
    if (!path || !*path) return;
    McmValue e;
    e.tag = XRR_MCM_TAG_BOOL;
    e.b   = v;
    store(path, e);
}

void XrrMcmSync::set_number(pcstr path, double v)
{
    if (!path || !*path) return;
    McmValue e;
    e.tag = XRR_MCM_TAG_NUMBER;
    e.n   = v;
    store(path, e);
}

void XrrMcmSync::set_string(pcstr path, pcstr v)
{
    if (!path || !*path) return;
    McmValue e;
    e.tag = XRR_MCM_TAG_STRING;
    e.s   = v ? v : "";
    store(path, e);
}

void XrrMcmSync::remove(pcstr path)
{
    if (!path || !*path) return;
    const xr_string key(path);
    s_map.erase(key);
    s_pending_upsert.erase(key);
    s_pending_remove.insert(key);
}

void XrrMcmSync::flush()
{
    XrrNetManager* mgr = XrrNetManager::get();
    const bool sendable = mgr && mgr->is_host() && mgr->is_session_active();

    if (sendable && !s_pending_upsert.empty())
    {
        XrrWriter w;
        w.w_u8(XRR_MCM_DELTA);
        w.w_u16(u16(s_pending_upsert.size()));
        for (const auto& path : s_pending_upsert)
        {
            auto it = s_map.find(path);
            if (it != s_map.end()) write_entry(w, it->first, it->second);
        }
        // incl_joining, not send_rpc_all: a peer only becomes "ready" after its
        // 15-60 s world build, and a host Apply during that window is exactly
        // the divergence this message exists to prevent. The peer-side handler
        // tolerates arriving with no world — it fills a map, and the re-read
        // callbacks wait for the join gate.
        mgr->send_rpc_all_incl_joining(XrrMsgType::MCM_AUTHORITY, w.buf);
        Msg("[xrRazom] mcm authority: delta %u keys → peers", (u32)s_pending_upsert.size());
    }

    if (sendable && !s_pending_remove.empty())
    {
        XrrWriter w;
        w.w_u8(XRR_MCM_REMOVE);
        w.w_u16(u16(s_pending_remove.size()));
        for (const auto& path : s_pending_remove)
            w.w_str(path.c_str());
        // incl_joining, not send_rpc_all: a peer only becomes "ready" after its
        // 15-60 s world build, and a host Apply during that window is exactly
        // the divergence this message exists to prevent. The peer-side handler
        // tolerates arriving with no world — it fills a map, and the re-read
        // callbacks wait for the join gate.
        mgr->send_rpc_all_incl_joining(XrrMsgType::MCM_AUTHORITY, w.buf);
        Msg("[xrRazom] mcm authority: remove %u keys → peers", (u32)s_pending_remove.size());
    }

    // Cleared either way: with no session there is nobody the pending set is
    // pending FOR — a peer that joins later reads the map itself, not this.
    s_pending_upsert.clear();
    s_pending_remove.clear();
}

void XrrMcmSync::send_snapshot(HSteamNetConnection conn, u64 netid)
{
    XrrWriter w;
    w.w_u8(XRR_MCM_SNAPSHOT);
    w.w_u16(u16(s_map.size()));
    for (const auto& kv : s_map)
        write_entry(w, kv.first, kv.second);

    XrrRpcDispatcher::send_reliable(conn, XrrMsgType::MCM_AUTHORITY, w.buf);
    Msg("[xrRazom] mcm authority: snapshot %u keys → peer %llu", (u32)s_map.size(), netid);
}

// ── Peer: inbound ────────────────────────────────────────────────────────────

void XrrMcmSync::handle(lua_State* L, XrrReader& rd)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (mgr && mgr->is_host())
    {
        Msg("![xrRazom] mcm overlay: MCM_AUTHORITY reached a host — dropped");
        return;
    }

    const u8 sub = rd.r_u8();
    const u16 n  = rd.r_u16();
    if (!rd.good()) return;

    if (sub == XRR_MCM_SNAPSHOT)
    {
        // Parsed aside and swapped in whole: a truncated snapshot applied in
        // place would leave a PREFIX of the host's set live, which is worse
        // than either keeping the old overlay or having none.
        xr_map<xr_string, McmValue> fresh;
        xr_string path;
        McmValue  v;
        for (u16 i = 0; i < n; ++i)
        {
            if (!read_entry(rd, path, v))
            {
                Msg("![xrRazom] mcm overlay: snapshot truncated at %u/%u — overlay unchanged",
                    u32(i), u32(n));
                return;
            }
            fresh[path] = v;
        }
        s_map.swap(fresh);
        // No callbacks: this arrives at the main menu, and the VM that will
        // read these values does not exist yet.
        Msg("[xrRazom] mcm overlay: snapshot applied, %u keys", (u32)s_map.size());
        return;
    }

    if (sub == XRR_MCM_DELTA)
    {
        xr_vector<xr_string> changed;
        xr_string  path;
        McmValue   v;
        for (u16 i = 0; i < n; ++i)
        {
            // Upsert semantics, so a prefix is still a correct partial apply —
            // but say so, or a short read reads as a smaller delta.
            if (!read_entry(rd, path, v))
            {
                Msg("![xrRazom] mcm overlay: delta truncated at %u/%u", u32(i), u32(n));
                break;
            }
            s_map[path] = v;
            changed.push_back(path);
        }
        Msg("[xrRazom] mcm overlay: delta applied, %u keys", (u32)changed.size());
        notify(L, changed);
        return;
    }

    if (sub == XRR_MCM_REMOVE)
    {
        xr_vector<xr_string> changed;
        for (u16 i = 0; i < n; ++i)
        {
            const XrrStrView p = rd.r_str();
            if (!rd.good())
            {
                Msg("![xrRazom] mcm overlay: remove truncated at %u/%u", u32(i), u32(n));
                break;
            }
            xr_string path(p.ptr, p.len);
            if (s_map.erase(path) > 0) changed.push_back(path);
        }
        Msg("[xrRazom] mcm overlay: remove applied, %u keys", (u32)changed.size());
        notify(L, changed);
        return;
    }

    Msg("![xrRazom] mcm overlay: unknown MCM_AUTHORITY sub-action %u", u32(sub));
}

// ── Peer: overlay read path ──────────────────────────────────────────────────

int XrrMcmSync::overlay_tag(pcstr path)
{
    const McmValue* v = find(path);
    return v ? int(v->tag) : -1;
}

bool XrrMcmSync::overlay_bool(pcstr path)
{
    const McmValue* v = find(path);
    if (!v) return false;
    switch (v->tag)
    {
    case XRR_MCM_TAG_BOOL:   return v->b;
    case XRR_MCM_TAG_NUMBER: return v->n != 0.0;
    default:                 return v->s == "true";
    }
}

double XrrMcmSync::overlay_number(pcstr path)
{
    const McmValue* v = find(path);
    if (!v) return 0.0;
    switch (v->tag)
    {
    case XRR_MCM_TAG_BOOL:   return v->b ? 1.0 : 0.0;
    case XRR_MCM_TAG_NUMBER: return v->n;
    default:                 return atof(v->s.c_str());
    }
}

pcstr XrrMcmSync::overlay_string(pcstr path)
{
    // luabind copies into a Lua string before returning, so one buffer that
    // outlives the call is enough.
    static xr_string out;
    const McmValue* v = find(path);
    if (!v) { out.clear(); return out.c_str(); }
    switch (v->tag)
    {
    case XRR_MCM_TAG_BOOL:   out = v->b ? "true" : "false"; break;
    case XRR_MCM_TAG_NUMBER: out = number_to_string(v->n);  break;
    default:                 out = v->s;                    break;
    }
    return out.c_str();
}

void XrrMcmSync::reset()
{
    s_pending_upsert.clear();
    s_pending_remove.clear();
    if (s_map.empty()) return;

    const u32 n = (u32)s_map.size();
    s_map.clear();
    Msg("[xrRazom] mcm overlay: cleared (session end), %u keys", n);
}
