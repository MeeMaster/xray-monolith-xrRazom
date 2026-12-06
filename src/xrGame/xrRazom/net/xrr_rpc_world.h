#pragma once
#include "xrr_net_rpc.h"
#include "xrr_dispatch_ctx.h"

struct lua_State;
struct XrrReader;
class  XrrNetManager;

// The shared world's messages: interactables, emissions, clock, weather, HUD.

// false = the message is not ours.
bool xrr_dispatch_world_up  (XrrMsgType type, XrrUp& up);
bool xrr_dispatch_world_down(XrrMsgType type, XrrDown& down);

// Host news stays on the host unless raised under a share scope or from a declared
// shared origin; a suppress scope keeps it local regardless. Both nest.
struct XrrNewsBroadcastSuppress
{
    XrrNewsBroadcastSuppress();
    ~XrrNewsBroadcastSuppress();
};

struct XrrNewsBroadcastShare
{
    XrrNewsBroadcastShare();
    ~XrrNewsBroadcastShare();
};

// A shared origin: any Lua frame of the script (namespace name), or of the one
// function defined at source:linedefined. Cleared with the script VM.
void xrr_news_share_script(pcstr name);
void xrr_news_share_function(pcstr source, int linedefined);
void xrr_news_origins_clear();

// A share scope is open, no suppress scope inside it, and peers are connected.
bool xrr_news_share_scope_open();

// The local actor's AddGameNews, plus the sound through xr_sound.set_sound_play. No actor
// or no texture = nothing.
void xrr_receive_game_news(LPCSTR caption, LPCSTR text, LPCSTR texture_name,
                           int delay, int show_time, int type, LPCSTR sound);

// Interactables, doors, radio

void xrr_world_send_interact(u16 obj_id, u8 type, bool state);
void xrr_world_apply_campfire(u16 obj_id, bool on);

// Peer only: the host releases directly.
void xrr_world_request_entity_despawn(XrrPeer& peer, u16 se_id);

void xrr_world_send_use_intent(XrrPeer& peer, pcstr verb, u32 obj_id, u8 state, pcstr args);

// An object's active xr_logic section (doors, restrictors), not a bool: the
// receiver re-runs switch_to_section so door physics never welds shut out-of-band.
void xrr_world_send_logic_section(u16 obj_id, pcstr section);

// effect is xrr_patch_restrictor_logic's code, opaque here. target_avatar is the
// host-side id of one peer's avatar, or XRR_EVERY_PEER.
constexpr u16 XRR_EVERY_PEER = u16(-1);
void xrr_world_send_restrictor_effect(u16 target_avatar, u16 restrictor_id, u8 effect, pcstr args);
// One peer by netid: a joiner has no avatar yet.
void xrr_world_send_restrictor_effect_to(u64 netid, u16 restrictor_id, u8 effect, pcstr args);

void xrr_world_send_radio_channel_state(XrrHost& host, u8 channel, u8 kind, pcstr name);

// A replicated $game_sounds$ file, played once at pos and attached to anchor_id unless
// that is the local actor. A missing file is skipped.
void xrr_world_play_sound_at(pcstr file_name, const Fvector& pos, u16 anchor_id);

// Emissions, anomalies, the pulse

void xrr_world_send_emission_psy(XrrHost& host, bool is_psy, bool active,
                                 u32 year, u32 month, u32 day, u32 hour, u32 minute, u32 second, u32 delta,
                                 u32 ay, u32 amo, u32 ad, u32 ah, u32 ami, u32 as);

void xrr_world_send_anomaly_zones_sync();

// originator = the connection it came from, Invalid when local.
void xrr_world_send_pulse_anomaly(pcstr level, float x, float y, float z,
                                  HSteamNetConnection originator = k_HSteamNetConnection_Invalid);

// Clock and weather

void xrr_world_send_time_changed(XrrHost& host);
void xrr_world_send_weather_changed(XrrHost& host, bool changed);

// Optional WEATHER_SYNC tail, sent only on join: what the host shows beyond the cycle.
enum class XrrWeatherJoinTail : u8
{
    Blend = 1, // str from_cycle, str to_cycle, f32 weight
    Fx    = 2, // str fx, f32 remaining game-seconds
};

// reason = XrrTimeAdvanceReason.
void xrr_world_send_time_advance_request(XrrPeer& peer, u16 minutes, u8 reason);

// Effectors, mines, screen messages

void xrr_world_send_effector(u8 kind, pcstr name, u16 id, u8 loop, float param);

// Self-gating.
void xrr_world_send_mine_plant(pcstr section, u8 mode, u8 delay,
                               float x, float y, float z, u32 lvid, u16 gvid);

// The kinds OnPeerScreenMsg composes. A transition wait's arg is the nickname still loading.
enum : u8 { XRR_SCREEN_TRANSITION_WAIT = 2, XRR_SCREEN_SAVE_REFUSED = 3, XRR_SCREEN_LOAD_REFUSED = 4 };

// Composed in the peer's locale. C++ senders only; Lua notices use SCRIPT_EVENT.
void xrr_world_send_peer_screen_msg(XrrHost& host, u64 target_netid, u8 kind, pcstr arg);

// scope 0 = every other player, 1 = the host, 2 = one peer (target = its netid).
// false = not handed to the network.
bool xrr_script_event_send(u8 scope, u64 target, pcstr name, pcstr args);
