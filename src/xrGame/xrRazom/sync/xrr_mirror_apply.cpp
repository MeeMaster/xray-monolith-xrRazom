#include "stdafx.h"
#include "pch_script.h"
#include "xrr_mirror_apply.h"
#include "../net/xrr_net_manager.h"
#include "../net/xrr_net_rpc.h"
#include "../core/xrr_buf.h"
#include "../core/xrr_lua_call.h"
#include "CustomMonster.h"
#include "ai/stalker/ai_stalker.h"
#include "ai/stalker/ai_stalker_impl.h"
#include "stalker_movement_manager_smart_cover.h"
#include "stalker_animation_manager.h"
#include "Inventory.h"
#include "InventoryOwner.h"
#include "Weapon.h"
#include "xr_level_controller.h"
#include "../xrServerEntities/inventory_space.h"
#include "Level.h"
#include "ai_monster_space.h"
#include "../Include/xrRender/KinematicsAnimated.h"
#include "../Include/xrRender/animation_motion.h"
#include <cstring>

using namespace MonsterSpace;

static const u32 NET_DEQUE_MAX = 6; // max entries kept in peer mirror's NET deque

// AI_FLAGS bit layout (matches xrr_ai_broadcast.cpp)
static const u8 FLAG_CROUCH    = 0x01;
static const u8 FLAG_RUN       = 0x02;
static const u8 FLAG_SPRINT    = 0x04;
static const u8 FLAG_MENTAL_LO = 0x08;
static const u8 FLAG_MENTAL_HI = 0x10;
static const u8 FLAG_STRAPPED  = 0x20;
static const u8 FLAG_FIRING    = 0x40;

void xrr_apply_npc_state_bulk(lua_State* L, XrrReader& rd)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !g_pGameLevel) return;  // level gone (main-menu path) — discard

    /* server_tick — for lag-comp reference */
    [[maybe_unused]] u32 server_tick = rd.r_u32();
    u16 count = rd.r_u16();

    for (u16 i = 0; i < count; ++i)
    {
        u32 host_id = rd.r_u32();
        u16 mask    = rd.r_u16();

        // Read all present fields (must happen even if we can't apply them,
        // so the reader position advances correctly).
        Fvector pos       { 0.f, 0.f, 0.f };
        float   body_yaw  { 0.f };
        float   torso_yaw { 0.f }, torso_pitch { 0.f };
        float   health    { 0.f };
        u8      flags     { 0 }, slot { 0xFF }, vtier { 0 };
        u8      planner_state { u8(-1) };
        u8      weapon_state { 0 }, weapon_substate { 0 };

        if (mask & AI_POS)   { pos.x = rd.r_f32(); pos.y = rd.r_f32(); pos.z = rd.r_f32(); }
        if (mask & AI_YAW)   { body_yaw = rd.r_f32(); }
        if (mask & AI_AIM)   { torso_yaw = rd.r_f32(); torso_pitch = rd.r_f32(); }
        if (mask & AI_HEALTH){ health = rd.r_f32(); }
        if (mask & AI_FLAGS)         { flags = rd.r_u8(); slot = rd.r_u8(); vtier = rd.r_u8(); }
        if (mask & AI_PLANNER_STATE) { planner_state = rd.r_u8(); }
        if (mask & AI_WEAPON_STATE)  { weapon_state = rd.r_u8(); weapon_substate = rd.r_u8(); }

        u16 client_id = mgr->mirror_client_id(host_id);
        if (client_id == u16(-1)) continue;

        CObject* obj = Level().Objects.net_Find(client_id);
        if (!obj) continue;

        CCustomMonster* mon = smart_cast<CCustomMonster*>(obj);
        if (!mon) continue;

        // Push a fresh net_update into the deque.
        // The engine's CCustomMonster::UpdateCL interpolation path picks it up.
        // Partial masks (e.g. AI_YAW without AI_POS) fall back to NET.back() for
        // missing fields — guard against empty deque before any back() access.
        if ((mask & (AI_POS | AI_YAW | AI_AIM)) && (mask & AI_POS || !mon->NET.empty()))
        {
            CCustomMonster::net_update N;
            N.dwTimeStamp  = Level().timeServer();
            N.p_pos        = (mask & AI_POS)  ? pos          : mon->NET.back().p_pos;
            N.o_model      = (mask & AI_YAW)  ? body_yaw     : mon->NET.back().o_model;
            N.o_torso.yaw  = (mask & AI_AIM)  ? torso_yaw    : mon->NET.back().o_torso.yaw;
            N.o_torso.pitch= (mask & AI_AIM)  ? torso_pitch  : mon->NET.back().o_torso.pitch;
            N.fHealth      = (mask & AI_HEALTH)? health       : mon->NET.back().fHealth;

            if (!mon->NET.empty() && static_cast<u32>(mon->NET.size()) >= NET_DEQUE_MAX)
                mon->NET.pop_front();
            mon->NET.push_back(N);
        }
        else if ((mask & AI_HEALTH) && !mon->NET.empty())
        {
            mon->NET.back().fHealth = health;
        }

        // Health: also set directly (for HUD indicators once we add them)
        if (mask & AI_HEALTH)
            mon->SetfHealth(health);

        // FLAGS: apply body/movement/mental state directly to stalker
        if (mask & AI_FLAGS)
        {
            if (auto* st = smart_cast<CAI_Stalker*>(mon))
            {
                // Decode body state from flags
                EBodyState body = (flags & FLAG_CROUCH) ? eBodyStateCrouch : eBodyStateStand;

                // Decode movement type from velocity tier
                EMovementType mtype;
                if (vtier == 0)
                    mtype = eMovementTypeStand;
                else if (vtier == 1)
                    mtype = eMovementTypeWalk;
                else
                    mtype = eMovementTypeRun;

                // Decode mental state from flags bits 0x08+0x10
                u8 mental_bits = flags & (FLAG_MENTAL_LO | FLAG_MENTAL_HI);
                EMentalState mental;
                if (mental_bits == FLAG_MENTAL_LO)
                    mental = eMentalStateDanger;
                else if (mental_bits == FLAG_MENTAL_HI)
                    mental = eMentalStatePanic;
                else
                    mental = eMentalStateFree;

                // Apply body and movement state
                st->movement().set_body_state(body);
                st->movement().set_movement_type(mtype);

                // Apply mental state — guard Free+Crouch (invalid combination)
                if (!(mental == eMentalStateFree && body == eBodyStateCrouch))
                    st->movement().set_mental_state(mental);

                // FLAG_STRAPPED (0x20) bit controls CWeapon::strapped_mode — the
                // "weapon on back vs in hand" distinction that assign_torso_animation
                // reads to pick no_object_animation (idle gestures) vs weapon_animation
                // (stiff ready pose).  Apply directly in C++ — no Lua binding needed.
                CWeapon* w = smart_cast<CWeapon*>(st->inventory().ActiveItem());
                const bool want_strap = (flags & FLAG_STRAPPED) != 0;
                bool before = false, after = false, can_strap = false;
                if (w)
                {
                    before = w->strapped_mode();
                    can_strap = w->can_be_strapped();
                    w->strapped_mode(want_strap);
                    after = w->strapped_mode();
                }

                // Named-NPC strapped-path trace — prints only when flags change.
                auto* io = smart_cast<CInventoryOwner*>(st);
                const char* nm = io ? io->Name() : "";
                if (nm && std::strstr(nm, "Fanatic"))
                {
                    Msg("[xrRazom][AI-trace][PEER STRAP %s id=%u] "
                        "wire flags=0x%02x want=%d active=%s can_strap=%d "
                        "strapped_before=%d strapped_after=%d slot=%u",
                        nm, client_id, (unsigned)flags, (int)want_strap,
                        w ? "yes" : "NULL", (int)can_strap,
                        (int)before, (int)after, (unsigned)slot);
                }

                // FLAG_FIRING (0x40) edge detection — fire sync for mirror NPCs.
                // Rising edge: refill magazine and start firing.
                // Falling edge: stop firing.
                u8 prev_flags = mgr->m_mirror_last_flags.count(client_id)
                                ? mgr->m_mirror_last_flags[client_id] : 0;
                bool was_firing = (prev_flags & FLAG_FIRING) != 0;
                bool now_firing = (flags & FLAG_FIRING) != 0;

                if (!was_firing && now_firing)
                {
                    // Rising edge: start firing
                    Msg("[xrRazom][fire] FIRE START mirror=%u host=%u", client_id, host_id);
                    mgr->refill_mirror_weapon(st);
                    st->inventory().Action(kWPN_FIRE, CMD_START);
                }
                else if (was_firing && !now_firing)
                {
                    // Falling edge: stop firing
                    Msg("[xrRazom][fire] FIRE STOP mirror=%u host=%u", client_id, host_id);
                    st->inventory().Action(kWPN_FIRE, CMD_STOP);
                }

                mgr->m_mirror_last_flags[client_id] = flags;
            }
        }

        // AI_PLANNER_STATE: drive Layer 2 (planner-driven torso animations).
        // Stores the received ObjectHandler planner state in CStalkerAnimationManager
        // so assign_torso_animation() selects the correct draw/holster/aim/fire torso
        // motion instead of falling through to the Layer 1 base-pose path.
        if ((mask & AI_PLANNER_STATE) && planner_state != u8(-1))
        {
            if (auto* st = smart_cast<CAI_Stalker*>(mon))
                st->animation().set_mirror_planner_state(static_cast<u32>(planner_state));
        }

        // AI_WEAPON_STATE: drive weapon state machine (reload animations).
        // The weapon's internal state machine drives reload/show/hide animations,
        // which are NOT handled by the planner state. We call SwitchState()
        // so the weapon's switch2_* handlers run and play sounds.
        if ((mask & AI_WEAPON_STATE) && weapon_state != 0)
        {
            if (auto* st = smart_cast<CAI_Stalker*>(mon))
            {
                CWeapon* w = smart_cast<CWeapon*>(st->inventory().ActiveItem());
                if (w)
                {
                    // Only sync non-idle states (reload, fire, etc.)
                    // Idle is the default and doesn't need explicit sync
                    if (weapon_state != CWeapon::eIdle)
                    {
                        // SwitchState() triggers OnStateSwitch() which plays sounds
                        w->SwitchState(weapon_state);
                        w->SetReloadState(weapon_substate);
                    }
                }
            }
        }
    }
}

void xrr_apply_npc_script_anim(XrrReader& rd)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !g_pGameLevel) return;

    u32 host_id  = rd.r_u32();
    u8  flags    = rd.r_u8();
    u8  name_len = rd.r_u8();

    char anim_name[256] = {};
    if (name_len > 0) rd.r_raw(anim_name, name_len);

    u16 client_id = mgr->mirror_client_id(host_id);
    if (client_id == u16(-1)) return;

    CObject* obj = Level().Objects.net_Find(client_id);
    if (!obj) return;

    CAI_Stalker* st = smart_cast<CAI_Stalker*>(obj);
    if (!st || !st->g_Alive()) return;

    auto* io = smart_cast<CInventoryOwner*>(st);
    const char* npc_name = io ? io->Name() : "";
    const bool trace = npc_name && std::strstr(npc_name, "Fanatic");

    // Handle clear sentinel (flags = 0xFF)
    if (flags == 0xFFu)
    {
        st->animation().clear_script_animations();
        if (trace)
            Msg("[xrRazom][AI-trace][PEER SCRIPT_ANIM clear %s id=%u]", npc_name, client_id);
        return;
    }

    const bool is_add_anim       = (flags & 0x01) != 0;
    const bool mix_in_or_hand    = (flags & 0x02) != 0;
    const bool use_movement_ctrl = (flags & 0x04) != 0;

    if (is_add_anim)
    {
        st->animation().add_script_animation(anim_name, mix_in_or_hand, use_movement_ctrl);
        if (trace)
            Msg("[xrRazom][AI-trace][PEER SCRIPT_ANIM add %s id=%u] anim=%s hand=%d move_ctrl=%d",
                npc_name, client_id, anim_name, (int)mix_in_or_hand, (int)use_movement_ctrl);
    }
    else
    {
        IKinematicsAnimated* sa = smart_cast<IKinematicsAnimated*>(st->Visual());
        if (sa)
        {
            MotionID m = sa->ID_Cycle_Safe(anim_name);
            if (m)
            {
                sa->PlayCycle(m, (BOOL)mix_in_or_hand);
                if (trace)
                    Msg("[xrRazom][AI-trace][PEER SCRIPT_ANIM play_cycle %s id=%u] anim=%s mix=%d",
                        npc_name, client_id, anim_name, (int)mix_in_or_hand);
            }
        }
    }
}
