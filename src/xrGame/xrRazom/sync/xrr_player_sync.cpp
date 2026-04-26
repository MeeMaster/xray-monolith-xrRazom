#include "stdafx.h"
#include "pch_script.h"
#include "xrr_player_sync.h"
#include "xrr_mirror_helpers.h"
#include "xrr_ai_flags.h"
#include "../net/xrr_net_manager.h"
#include "../net/xrr_net_rpc.h"
#include "../core/xrr_buf.h"
#include "../core/xrr_lua_call.h"
#include "Actor.h"
#include "CharacterPhysicsSupport.h"
#include "PHMovementControl.h"
#include "Inventory.h"
#include "Weapon.h"
#include "Level.h"
#include "xr_level_controller.h"
#include "../xrEngine/CameraBase.h"
#include <steam/isteamnetworkingsockets.h>

// ── Constants ─────────────────────────────────────────────────────────────────

static const u32  HEARTBEAT_TICKS = 60;    // force full re-send every ~2 s at 30 Hz
static const float POS_THRESH     = 0.05f; // 5 cm
static const float YAW_THRESH     = 0.035f; // ~2 deg in radians
static const float HEALTH_THRESH  = 1.0f;
static const float RADIATION_THRESH = 0.05f;

// velocity tier thresholds (m/s) — same as NPC sync
static const float VEL_WALK   = 0.5f;
static const float VEL_RUN    = 2.5f;
static const float VEL_SPRINT = 4.5f;

// State baseline lives on XrrNetManager::m_player_sync so end_session / level reload
// reset it cleanly. See xrr_player_sync.h for the struct definition.

// ── Helper: derive velocity tier from actor movement ───────────────────────────

static u8 derive_player_vtier(CActor* actor)
{
    if (!actor->character_physics_support() || !actor->character_physics_support()->movement())
        return 0;

    float v = actor->character_physics_support()->movement()->GetVelocityActual();

    if (v < VEL_WALK)   return 0; // idle / stand
    if (v < VEL_RUN)    return 1; // walk
    if (v < VEL_SPRINT) return 2; // run
    return 3;                      // sprint
}

// ── Helper: derive flags from actor state ──────────────────────────────────────

static u8 derive_player_flags(CActor* actor)
{
    u8 flags = 0;

    // Crouch state - use public MovingState() accessor
    if (actor->MovingState() & mcCrouch)
        flags |= FLAG_CROUCH;

    // Weapon state
    CWeapon* w = smart_cast<CWeapon*>(actor->inventory().ActiveItem());
    if (w)
    {
        if (w->IsWorking())
            flags |= FLAG_FIRING;
        if (w->GetState() == CWeapon::eReload)
            flags |= FLAG_RELOAD;
        // Mental state encoding for the proxy stalker's pose selector. Actors don't
        // have a real mental state — Free vs Danger here only switches between
        // relaxed and weapon-ready torso animations on the mirror. Panic is unused
        // because the actor never emits it.
        if (w->strapped_mode())
            flags |= FLAG_STRAPPED;          // weapon on back → Free (relaxed)
        else
            flags |= FLAG_MENTAL_LO;         // weapon in hand → Danger (ready pose)
    }
    // else: no weapon → Free mental state (default, bits stay 00)

    return flags;
}

// ── Main tick: read actor state and send PLAYER_STATE ──────────────────────────

void xrr_player_sync_tick(XrrNetManager* mgr)
{
    if (!mgr) return;
    if (!mgr->is_session_active()) return;
    if (!mgr->is_host() && !mgr->get_client()->is_connected()) return;

    // Get local actor
    CActor* actor = smart_cast<CActor*>(Level().CurrentViewEntity());
    if (!actor || !actor->g_Alive()) return;

    // Read current state
    Fvector pos = actor->Position();

    // Get orientation from Direction() vector (public method)
    Fvector dir = actor->Direction();
    float body_yaw = atan2f(dir.x, dir.z);  // yaw from direction vector

    // Get torso orientation from active camera
    CCameraBase* cam = actor->cam_Active();
    float torso_yaw = cam ? cam->yaw : body_yaw;
    float torso_pitch = cam ? cam->pitch : 0.f;

    float health = actor->GetfHealth();
    float radiation = actor->g_Radiation();
    u8 flags = derive_player_flags(actor);
    u8 slot = static_cast<u8>(actor->inventory().GetActiveSlot());
    u8 vtier = derive_player_vtier(actor);

    auto& st = mgr->m_player_sync;

    // Compute delta mask
    st.tick_count++;
    bool is_heartbeat = (st.tick_count % HEARTBEAT_TICKS == 0);

    u16 mask = 0;
    if (is_heartbeat || !st.baseline_valid)
    {
        // First send or heartbeat: force all bits
        mask = AI_POS | AI_YAW | AI_AIM | AI_HEALTH | AI_FLAGS | PLAYER_RADIATION;
    }
    else
    {
        if (pos.distance_to(st.pos) > POS_THRESH)
            mask |= AI_POS;
        // Pair AI_YAW/AI_AIM with AI_POS for interpolation
        if (mask & AI_POS)
            mask |= AI_YAW | AI_AIM;

        if (std::fabsf(body_yaw - st.body_yaw) > YAW_THRESH)
            mask |= AI_YAW;
        if (std::fabsf(torso_yaw - st.torso_yaw) > YAW_THRESH
            || std::fabsf(torso_pitch - st.torso_pitch) > YAW_THRESH)
            mask |= AI_AIM;
        if (std::fabsf(health - st.health) > HEALTH_THRESH)
            mask |= AI_HEALTH;
        if (flags != st.flags || slot != st.slot || vtier != st.vtier)
            mask |= AI_FLAGS;
        if (std::fabsf(radiation - st.radiation) > RADIATION_THRESH)
            mask |= PLAYER_RADIATION;
    }

    if (mask == 0) return; // Nothing changed

    // Serialize
    XrrWriter w;
    w.w_u64(mgr->get_my_snetid());
    w.w_u16(mask);

    if (mask & AI_POS)
    {
        w.w_f32(pos.x);
        w.w_f32(pos.y);
        w.w_f32(pos.z);
    }
    if (mask & AI_YAW)
        w.w_f32(body_yaw);
    if (mask & AI_AIM)
    {
        w.w_f32(torso_yaw);
        w.w_f32(torso_pitch);
    }
    if (mask & AI_HEALTH)
        w.w_f32(health);
    if (mask & AI_FLAGS)
    {
        w.w_u8(flags);
        w.w_u8(slot);
        w.w_u8(vtier);
    }
    if (mask & PLAYER_RADIATION)
        w.w_f32(radiation);

    // Send
    if (mgr->is_host())
    {
        mgr->send_rpc_all_unreliable(XrrMsgType::PLAYER_STATE, w.buf);
    }
    else
    {
        mgr->send_to_host_unreliable(XrrMsgType::PLAYER_STATE, w.buf);
    }

    // Update baseline
    st.pos = pos;
    st.body_yaw = body_yaw;
    st.torso_yaw = torso_yaw;
    st.torso_pitch = torso_pitch;
    st.health = health;
    st.radiation = radiation;
    st.flags = flags;
    st.slot = slot;
    st.vtier = vtier;
    st.baseline_valid = true;
}

// ── Force-send full state to specific peer (join-time) ─────────────────────────

void xrr_player_sync_send_full(XrrNetManager* mgr, u64 to_netid)
{
    if (!mgr) return;
    if (!mgr->is_session_active()) return;

    CActor* actor = smart_cast<CActor*>(Level().CurrentViewEntity());
    if (!actor) return;

    Fvector pos = actor->Position();

    // Get orientation from Direction() vector (public method)
    Fvector dir = actor->Direction();
    float body_yaw = atan2f(dir.x, dir.z);  // yaw from direction vector

    // Get torso orientation from active camera
    CCameraBase* cam = actor->cam_Active();
    float torso_yaw = cam ? cam->yaw : body_yaw;
    float torso_pitch = cam ? cam->pitch : 0.f;

    float health = actor->GetfHealth();
    float radiation = actor->g_Radiation();
    u8 flags = derive_player_flags(actor);
    u8 slot = static_cast<u8>(actor->inventory().GetActiveSlot());
    u8 vtier = derive_player_vtier(actor);

    u16 mask = AI_POS | AI_YAW | AI_AIM | AI_HEALTH | AI_FLAGS | PLAYER_RADIATION;

    XrrWriter w;
    w.w_u64(mgr->get_my_snetid());
    w.w_u16(mask);

    w.w_f32(pos.x);
    w.w_f32(pos.y);
    w.w_f32(pos.z);
    w.w_f32(body_yaw);
    w.w_f32(torso_yaw);
    w.w_f32(torso_pitch);
    w.w_f32(health);
    w.w_u8(flags);
    w.w_u8(slot);
    w.w_u8(vtier);
    w.w_f32(radiation);

    // Find peer connection
    HSteamNetConnection conn = k_HSteamNetConnection_Invalid;
    for (const auto& peer : mgr->get_player_manager()->peers())
    {
        if (peer.netid == to_netid)
        {
            conn = peer.conn;
            break;
        }
    }

    if (conn != k_HSteamNetConnection_Invalid)
    {
        xr_vector<u8> pkt;
        pkt.push_back(static_cast<u8>(XrrMsgType::PLAYER_STATE));
        pkt.insert(pkt.end(), w.buf.begin(), w.buf.end());

        SteamNetworkingSockets()->SendMessageToConnection(
            conn,
            pkt.data(), pkt.size(),
            k_nSteamNetworkingSend_Reliable,
            nullptr);

        Msg("[xrRazom][player-sync] send_full to peer=%llu", to_netid);
    }
}

// ── Reset baseline ─────────────────────────────────────────────────────────────

void xrr_player_sync_reset()
{
    if (auto* mgr = XrrNetManager::get())
        mgr->m_player_sync = XrrPlayerSyncState{};
    Msg("[xrRazom][player-sync] reset");
}

// ── PLAYER_EQUIPPED send (visual/armor/weapon/slot + addon state) ──────────────

void xrr_player_sync_send_equipped(XrrNetManager* mgr,
                                   pcstr visual, pcstr armor_section,
                                   pcstr weapon_section, u8 slot)
{
    if (!mgr || !mgr->is_session_active()) return;

    // Read addon state (scope/silencer/GL bitfield) from the local actor's active
    // weapon. Done here in C++ to avoid plumbing a new Lua binding for GetAddonsState.
    u8 addon_state = 0;
    if (g_pGameLevel)
    {
        if (CActor* actor = smart_cast<CActor*>(Level().CurrentViewEntity()))
        {
            if (CWeapon* wpn = smart_cast<CWeapon*>(actor->inventory().ActiveItem()))
                addon_state = wpn->GetAddonsState();
        }
    }

    XrrWriter w;
    w.w_u64(mgr->get_my_snetid());
    w.w_str(visual ? visual : "");
    w.w_str(armor_section ? armor_section : "");
    w.w_str(weapon_section ? weapon_section : "");
    w.w_u8(slot);
    w.w_u8(addon_state);

    if (mgr->is_host())
        mgr->send_rpc_all(XrrMsgType::PLAYER_EQUIPPED, w.buf);
    else
        mgr->send_to_host_reliable(XrrMsgType::PLAYER_EQUIPPED, w.buf);
}

// ── Per-tick addon-state poll ──────────────────────────────────────────────────
// The Lua poller catches weapon section/slot changes; this catches scope/silencer/GL
// attach/detach on the same weapon (which keeps the section unchanged).

void xrr_player_sync_poll_addon(XrrNetManager* mgr)
{
    if (!mgr || !mgr->is_session_active()) return;
    if (!g_pGameLevel) return;  // session may be active before/after a level

    CActor* actor = smart_cast<CActor*>(Level().CurrentViewEntity());
    if (!actor) return;

    auto& st = mgr->m_player_sync;

    CWeapon* wpn = smart_cast<CWeapon*>(actor->inventory().ActiveItem());
    if (!wpn)
    {
        st.last_addon_state = 0;
        st.last_weapon_sec.clear();
        st.last_slot = 0;
        return;
    }

    pcstr sec   = wpn->cNameSect().c_str();
    u8    slot  = static_cast<u8>(actor->inventory().GetActiveSlot());
    u8    state = wpn->GetAddonsState();

    // Fire only on addon-state change while the same weapon stays active. The Lua
    // poller already covers section/slot transitions; firing here on those would
    // duplicate the send.
    bool same_weapon = (st.last_weapon_sec == sec) && (st.last_slot == slot);
    if (same_weapon && state == st.last_addon_state) return;

    if (same_weapon && state != st.last_addon_state)
    {
        // Visual/armor empty — peer's xrr_on_player_equipped applies visual only when
        // non-empty, so this won't accidentally clobber it.
        xrr_player_sync_send_equipped(mgr, "", "", sec, slot);
    }

    st.last_addon_state = state;
    st.last_weapon_sec  = sec;
    st.last_slot        = slot;
}
