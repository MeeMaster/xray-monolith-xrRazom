#include "stdafx.h"
#include "pch_script.h"
#include "xrr_world_mdata.h"
#include "xrr_pstor_serialize.h"
#include "xrr_peer_pstor.h"           // XRR_PEER_PSTOR_KEY_MAX / _TOTAL_MAX — the
                                      // same sanity bounds, one definition
#include "../net/xrr_net_manager.h"
#include "../net/xrr_net_rpc.h"
#include "../core/xrr_lua_call.h"
#include <map>

namespace
{

constexpr u32 REPORT_PERIOD_MS = 5000;

// Must match MAX_DEPTH in xrr_world_mdata.script: the Lua walk and this one
// have to bottom out together or the peer decodes a table the host truncated.
constexpr int VALUE_DEPTH = 8;

// Session state (file-static, reset by xrr_world_mdata_reset). The cache maps
// key → the bytes peers were last SENT, which is what the rotation diffs
// against; s_arm_failed is sticky so a missing manifest logs once rather than
// every tick.
bool   s_armed = false;
bool   s_arm_failed = false;
u32    s_next_ms = 0;
size_t s_rot = 0;
xr_vector<xr_string> s_keys;
std::map<xr_string, xr_vector<u8>> s_cache;

// Absent and Failed must stay distinct: the caller ships Absent as a delete, so
// folding a Lua error into it would let one throw nil the key on every peer.
enum class KeyRead { Value, Absent, Failed };

// One manifest key's live value, straight out of the host's m_data. The Lua
// side reads the table directly, so nothing here fires the save_state registry.
KeyRead encode_live_key(lua_State* L, const xr_string& key, xr_vector<u8>& out)
{
    lua_getglobal(L, "xrr_world_mdata_live_key");
    if (!lua_isfunction(L, -1)) { lua_pop(L, 1); return KeyRead::Failed; }
    lua_pushlstring(L, key.c_str(), key.size());
    if (!xrr_lua_pcall(L, 1, 1, "WorldMData: live key")) return KeyRead::Failed;

    const bool live = !lua_isnil(L, -1);
    if (live)
    {
        XrrWriter w;
        pstor_write_value(w, L, -1, VALUE_DEPTH);
        out = std::move(w.buf);
    }
    lua_pop(L, 1);
    return live ? KeyRead::Value : KeyRead::Absent;
}

// str key | u32 len | len bytes. A null `bytes` writes len == 0, which the
// peer applies as m_data[key] = nil.
void frame_key(XrrWriter& w, const xr_string& key, const xr_vector<u8>* bytes)
{
    w.w_str(key.c_str());
    const u32 len = bytes ? static_cast<u32>(bytes->size()) : 0;
    w.w_u32(len);
    if (len) w.buf.insert(w.buf.end(), bytes->begin(), bytes->end());
}

// Read the manifest once, then cache every key's current bytes WITHOUT
// sending. Seeding against present reality is what stops the first rotation
// from emitting one broadcast per manifest key.
void arm(lua_State* L)
{
    s_keys.clear();
    s_cache.clear();
    s_rot = 0;

    if (!xrr_lua_collect_table(L, "xrr_world_mdata_manifest", "WorldMData: manifest"))
    {
        s_arm_failed = true;
        Msg("![xrRazom][WorldMData] manifest unavailable — mirror disabled");
        return;
    }
    const int n = static_cast<int>(lua_objlen(L, -1));
    s_keys.reserve(n > 0 ? n : 0);
    for (int i = 1; i <= n; ++i)
    {
        lua_rawgeti(L, -1, i);
        if (lua_isstring(L, -1))
        {
            size_t klen = 0;
            const char* k = lua_tolstring(L, -1, &klen);
            if (klen && klen <= XRR_PEER_PSTOR_KEY_MAX)
                s_keys.emplace_back(k, klen);
        }
        lua_pop(L, 1);
    }
    lua_pop(L, 1);

    for (const xr_string& key : s_keys)
    {
        xr_vector<u8> bytes;
        if (encode_live_key(L, key, bytes) == KeyRead::Value)
            s_cache[key] = std::move(bytes);
    }
    s_armed = true;
    Msg("[xrRazom][WorldMData] rotation armed: %u keys", static_cast<u32>(s_keys.size()));
}

// Lazy arm shared by both host entry points — whichever runs first pays it.
bool ensure_armed(lua_State* L)
{
    if (s_armed) return true;
    if (s_arm_failed) return false;
    arm(L);
    return s_armed;
}

bool over_cap(const xr_string& key, size_t len, pcstr context)
{
    if (len <= XRR_PEER_PSTOR_TOTAL_MAX) return false;
    Msg("![xrRazom][WorldMData] %s: '%s' %u B over cap — not sent",
        context, key.c_str(), static_cast<u32>(len));
    return true;
}

}  // namespace

void xrr_world_mdata_tick(XrrNetManager* mgr, lua_State* L)
{
    // No peers means nothing to mirror: the join push re-reads every key live,
    // so a cache that goes stale while the host is alone costs nothing.
    if (!mgr || !mgr->is_host() || !L || !mgr->has_active_peers()) return;
    if (!ensure_armed(L) || s_keys.empty()) return;

    const u32 now = Device.dwTimeGlobal;
    if (now < s_next_ms) return;
    s_next_ms = now + REPORT_PERIOD_MS;

    const xr_string& key = s_keys[s_rot];
    if (++s_rot >= s_keys.size()) s_rot = 0;

    xr_vector<u8> bytes;
    const KeyRead read = encode_live_key(L, key, bytes);
    if (read == KeyRead::Failed) return;   // xrr_lua_pcall already named the error
    const bool live = read == KeyRead::Value;
    if (live && over_cap(key, bytes.size(), "tick")) return;

    auto it = s_cache.find(key);
    const bool had_prev = it != s_cache.end();
    if (live ? (had_prev && it->second == bytes) : !had_prev) return;

    XrrWriter w;
    frame_key(w, key, live ? &bytes : nullptr);
    // ...incl_joining: a peer is in peers() from HELLO but not ready until its
    // CLIENT_READY 15-60 s later, and send_rpc_all drops it for exactly that
    // window. The receiver defers us to its first-update gate either way
    // (is_join_flow_candidate), so arriving mid-build is safe.
    if (!mgr->send_rpc_all_incl_joining(XrrMsgType::WORLD_MDATA, w.buf))
        return;   // cache only what actually went out, so a failure retries

    const u32 len = static_cast<u32>(bytes.size());   // 0 B == the key went absent
    if (live) s_cache[key] = std::move(bytes);
    else      s_cache.erase(key);
    Msg("[xrRazom][WorldMData] '%s' -> all (%u B)", key.c_str(), len);
}

void xrr_world_mdata_send_join(HSteamNetConnection conn, lua_State* L)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_host() || !L) return;
    if (!ensure_armed(L)) return;

    u32 sent = 0;
    for (const xr_string& key : s_keys)
    {
        xr_vector<u8> bytes;
        const KeyRead read = encode_live_key(L, key, bytes);
        if (read == KeyRead::Failed) continue;
        const bool live = read == KeyRead::Value;
        if (live && over_cap(key, bytes.size(), "join")) continue;

        // Sent even when the key is absent host-side — that len == 0 is what
        // clears a rejoining peer's stale entry.
        XrrWriter w;
        frame_key(w, key, live ? &bytes : nullptr);
        XrrRpcDispatcher::send_reliable(conn, XrrMsgType::WORLD_MDATA, w.buf);
        ++sent;
    }
    // The cache deliberately keeps the broadcast baseline: it records what
    // ALREADY-connected peers hold, and refreshing it from a single-peer push
    // would make the next rotation diff clean and strand them on stale bytes.
    Msg("[xrRazom][WorldMData] join push -> peer: %u keys", sent);
}

void xrr_world_mdata_handle(XrrReader& rd, lua_State* L)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || mgr->is_host() || !L) return;

    const XrrStrView key = rd.r_str();
    if (!rd.good() || !key.len || key.len > XRR_PEER_PSTOR_KEY_MAX) return;
    const u32 len = rd.r_u32();
    if (!rd.good() || len > XRR_PEER_PSTOR_TOTAL_MAX)
    {
        Msg("![xrRazom][WorldMData] '%.*s': bad length %u — ignored",
            int(key.len), key.ptr, len);
        return;
    }

    lua_getglobal(L, "xrr_world_mdata_apply");
    if (!lua_isfunction(L, -1)) { lua_pop(L, 1); return; }
    lua_pushlstring(L, key.ptr, key.len);
    if (len) pstor_read_value(rd, L);
    else     lua_pushnil(L);
    if (!rd.good()) { lua_pop(L, 3); return; }
    if (!xrr_lua_pcall(L, 2, 0, "WorldMData: apply")) return;

    Msg("[xrRazom][WorldMData] apply '%.*s' (%u B)", int(key.len), key.ptr, len);
}

void xrr_world_mdata_reset()
{
    s_armed = false;
    s_arm_failed = false;
    s_next_ms = 0;
    s_rot = 0;
    s_keys.clear();
    s_cache.clear();
}
