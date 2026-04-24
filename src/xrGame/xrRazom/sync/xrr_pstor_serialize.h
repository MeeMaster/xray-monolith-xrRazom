#pragma once
#include "../core/xrr_buf.h"

struct lua_State;
class XrrPlayerManager;

// ── Writer-side utilities (also used by xrr_join_sync.cpp) ───────────────────

// Patch a u16 count in-place at a previously-reserved offset.
void pstor_patch_u16    (xr_vector<u8>& buf, size_t offset, u16 value);

// Write a Lua string (may contain embedded nulls) as a u16-length-prefixed blob.
void pstor_write_lua_str(XrrWriter& w, const char* s, size_t len);

// ── Writer: Lua → wire ────────────────────────────────────────────────────────

// Returns true if this top-level pstor key should be excluded from host→peer sync.
bool pstor_strip_key(const char* k, size_t n);

// Recursively serialise a Lua value at stack index idx into w.
// depth_left prevents runaway on pathological tables.
void pstor_write_value(XrrWriter& w, lua_State* L, int idx, int depth_left = 3);

// ── Reader: wire → Lua ────────────────────────────────────────────────────────

// Reads one typed value from the wire and pushes it onto the Lua stack.
// ids: optional — enables alife server→local ID translation for known pstor fields.
// key_for_id / key_len: non-null when reading a table field.
void pstor_read_value(XrrReader& rd, lua_State* L,
                      const XrrPlayerManager* ids = nullptr,
                      const char* key_for_id = nullptr, size_t key_len = 0);
