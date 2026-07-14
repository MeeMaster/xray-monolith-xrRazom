#pragma once
// ── Locale-independent GAME_NEWS (translation journal + decompiler) ──────────
//
// Problem: vanilla Lua translates and composes PDA news text long before the
// give_game_news choke point, so the GAME_NEWS broadcast used to carry fully
// baked host-locale strings — a mixed-locale peer saw them in the host's
// language.
//
// Mechanism: every composed message funnels through CStringTable::translate
// moments before the news call. While hosting with peers, translate() journals
// (id → raw translated template) into a small ring (xrr_note_translation, the
// only engine-side hook). When a news broadcast is queued — synchronously with
// composition, so the journal is fresh — decompile() greedily matches recorded
// templates against the final caption/text and emits a parts list:
//
//   part = literal chunk | ref { string id, args[], host-rendered span }
//   arg  = literal value | ref  (placeholder name carried for $key tokens)
//
// Kinds (parts and args alike):
//   0 = literal, 1 = string-table id (CStringTable::translate),
//   2 = NPC name key (TranslateName — a string ID or "first:lname" pair).
// Name keys come from a second, PERSISTENT journal fed by the TranslateName
// hook (xrr_note_name_translation): NPC display names translate at load time,
// long before any news composes, so the recent-translation ring never holds
// them.
//
// Placeholder grammar is Anomaly's two substitution mechanisms only:
//   %s    — _g.strformat            (positional)
//   $word — utils_data.parse_string_keys (named)
//
// The peer rebuilds each ref by translating the id in ITS locale and
// re-substituting the args ($key by name, %s positionally). Anything that
// doesn't match — or fails to rebuild — falls back to the host-rendered span,
// which is byte-for-byte today's behavior. Concatenating the host spans of all
// parts always reproduces the original string, so the fallback is total.

#include <cstring>

struct XrrWriter;
struct XrrReader;

struct XrrNewsArg
{
    u8        kind = 0;   // 0 literal, 1 string-table ref, 2 name key
    xr_string name;       // placeholder name ("" = positional %s)
    xr_string text;       // host-rendered value (fallback / literal)
    xr_string id;         // kind != 0 only
};

struct XrrNewsPart
{
    u8        kind = 0;   // 0 literal, 1 string-table ref, 2 name key
    xr_string text;       // literal text, or host-rendered span (ref fallback)
    xr_string id;         // kind != 0 only
    xr_vector<XrrNewsArg> args;  // kind == 1 only
};

namespace XrrNewsI18n
{
    // Host, at news queue time: decompose the final composed string into parts.
    // Always succeeds — unmatched content becomes literal parts.
    void decompile(pcstr s, xr_vector<XrrNewsPart>& out);

    // Receiver: rebuild the string in the local locale.
    xr_string rebuild(const xr_vector<XrrNewsPart>& parts);

    // Wire helpers (GAME_NEWS payload).
    void write_parts(XrrWriter& w, const xr_vector<XrrNewsPart>& parts);
    bool read_parts(XrrReader& rd, xr_vector<XrrNewsPart>& out);
}

// Engine bridge — called from CStringTable::translate on every hit. No-ops
// unless this machine is a host with active peers (checked inside).
void xrr_note_translation(const shared_str& str_id, const shared_str& value);

// Engine bridge — called from TranslateName for every NPC display-name
// resolution. Persistent (names translate at load, not at compose time);
// bounded; cheap enough to record whenever the net manager exists.
void xrr_note_name_translation(const char* raw_key, const char* translated);
