#pragma once

// xrRazom configuration — the engine-owned store for the 19 player-facing
// options (docs/plans/xrr_settings_migration_from_mcm.md).
//
// Every value is a console variable registered in console_commands.cpp. The
// Options → xrRazom page (modxml_xrr_options.script) writes it with
// exec_console_cmd, cfg_save persists it into appdata\user.ltx, and
// execUserScript() replays that file before the device, the main menu or the
// Lua VM exist. The initialisers in xrr_settings.cpp are therefore the ONLY
// defaults anywhere: no Lua copy, no axr_options.ltx copy, one source of truth.
//
// Included by xrr_engine_bridge.h so console_commands.cpp still names exactly
// one xrRazom header. Safe to do because this file declares no types of its
// own — only an enum, externs and inline predicates over xrCore types.

// Bits of g_xrr_flags. A bool option MUST be registered as CCC_Mask, never
// CCC_Integer: UIOptions:On_Accept sends the literal "on"/"off" and
// CCC_Integer::Execute would atoi() that to 0, reading every enable as false.
enum XrrSettingsFlag : u32
{
    XRR_SET_HOST_SESSION         = 1u << 0,   // xrr_host_session
    XRR_SET_HOST_STEAM           = 1u << 1,   // xrr_host_steam
    XRR_SET_FRIENDLY_FIRE        = 1u << 2,   // xrr_friendly_fire
    XRR_SET_ALLOW_PEER_SAVE_LOAD = 1u << 3,   // xrr_allow_peer_save_load
    XRR_SET_SYNC_TELEPORT        = 1u << 4,   // xrr_sync_teleport
    XRR_SET_SHOW_MARKS           = 1u << 5,   // xrr_show_marks
    XRR_SET_SHOW_NAMES           = 1u << 6,   // xrr_show_names
    XRR_SET_SHOW_PLAYERS_HP      = 1u << 7,   // xrr_show_players_hp
    XRR_SET_SHOW_NET_HEALTH      = 1u << 8,   // xrr_show_net_health
    XRR_SET_CHAT_ENABLE          = 1u << 9,   // xrr_chat_enable
    XRR_SET_CHAT_SOUND           = 1u << 10,  // xrr_chat_sound
    XRR_SET_PARTY_FAST_TRAVEL    = 1u << 11,  // xrr_party_fast_travel
    // Host lets a peer with a different merged-config fingerprint join.
    // Unsupported: read at the HELLO check (xrr_net_handshake.cpp), and
    // every session it is on is stamped in the host log as such.
    XRR_SET_SKIP_MOD_CHECK       = 1u << 12,  // xrr_skip_mod_check
};

extern Flags32  g_xrr_flags;
extern int      g_xrr_host_lan_port;
extern int      g_xrr_max_players;
extern int      g_xrr_teleport_radius;   // metres; 0 = whole level
extern int      g_xrr_gather_radius;     // metres; group actions need the party this close
extern int      g_xrr_tag_duration;      // seconds
// CCC_String buffer. 64 keeps the truncation point (63 chars) identical to the
// rename sanitizer's cap and to m_nickname_hello[64].
extern string64 g_xrr_player_name;

inline bool xrr_setting(u32 mask) { return !!g_xrr_flags.test(mask); }

// Called after a value ACTUALLY changed — the CCC_Xrr* subclasses in
// console_commands.cpp compare before/after, so re-applying the same value is
// silent, which is what the deleted set_friendly_fire / set_draw_player_marks
// equality guards used to provide.
//
// Both tolerate XrrNetManager not existing yet: execUserScript replays
// user.ltx long before anything constructs the singleton.
void xrr_settings_on_flag_changed(u32 mask);
void xrr_settings_on_player_name_changed();

// Push every value that is *cached* elsewhere (nameplate atomic, net-health
// flag, chat-sound flag) into its cache. Called once from the XrrNetManager
// constructor: a fresh install has no user.ltx line to replay, so without this
// nothing would ever push the compiled default into those caches. The map-spot
// cache is seeded by that same constructor — it lives in the manager.
void xrr_settings_apply_all();

// Copy `name` into g_xrr_player_name and persist user.ltx. Used by the rename
// sync — the host-accepted (sanitized) name is canonical, and a rejected one is
// rolled back to the name still in use.
void xrr_settings_persist_player_name(const char* name);
