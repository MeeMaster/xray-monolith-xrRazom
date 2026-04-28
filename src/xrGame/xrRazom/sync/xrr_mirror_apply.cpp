#include "stdafx.h"
#include "pch_script.h"
#include "xrr_mirror_apply.h"
#include "xrr_mirror_helpers.h"
#include "../core/xrr_engine_bridge.h"
#include "xrr_player_lean.h"
#include "xrr_ai_flags.h"
#include "../net/xrr_net_manager.h"
#include "../net/xrr_net_rpc.h"
#include "../core/xrr_buf.h"
#include "../core/xrr_lua_call.h"
#include "CustomMonster.h"
#include "ai/stalker/ai_stalker.h"
#include "ai/stalker/ai_stalker_impl.h"
#include "stalker_movement_manager_smart_cover.h"
#include "stalker_animation_manager.h"
#include "stalker_animation_pair.h"
#include "Inventory.h"
#include "InventoryOwner.h"
#include "Weapon.h"
#include "WeaponMagazined.h"
#include "WeaponKnife.h"
#include "Missile.h"
#include "xr_level_controller.h"
#include "../xrServerEntities/inventory_space.h"
#include "Level.h"
#include "ai_monster_space.h"
#include "../Include/xrRender/KinematicsAnimated.h"
#include "../Include/xrRender/animation_motion.h"
#include <cstring>

using namespace MonsterSpace;

// Max entries kept in peer mirror's NET deque. Sized for player sync at
// 50 Hz with the receiver-side speed-derive in CAI_Stalker::UpdateCL using
// up to 5 samples for its velocity window — 12 leaves headroom for bursts
// between CCustomMonster::shedule_Update prune ticks.
static const u32 NET_DEQUE_MAX = 12;

// -----------------------------------------------------------------------------
// Helper: Decode body state from flags
// -----------------------------------------------------------------------------
static EBodyState decode_body_state(u8 flags)
{
    return (flags & FLAG_CROUCH) ? eBodyStateCrouch : eBodyStateStand;
}

// -----------------------------------------------------------------------------
// Helper: Decode mental state from flags bits
// -----------------------------------------------------------------------------
static EMentalState decode_mental_state(u8 flags)
{
    u8 mental_bits = flags & (FLAG_MENTAL_LO | FLAG_MENTAL_HI);
    if (mental_bits == FLAG_MENTAL_LO) return eMentalStateDanger;
    if (mental_bits == FLAG_MENTAL_HI) return eMentalStatePanic;
    return eMentalStateFree;
}

// -----------------------------------------------------------------------------
// Helper: Apply NET deque update for interpolation
// -----------------------------------------------------------------------------
void apply_net_update(CCustomMonster* mon, u16 mask,
    const Fvector& pos, float body_yaw, float torso_yaw, float torso_pitch, float torso_roll, float health,
    u32 timestamp_ms)
{
    if ((mask & (AI_POS | AI_YAW | AI_AIM | PLAYER_LEAN)) && (mask & AI_POS || !mon->NET.empty()))
    {
        // Build the new sample. Fields not in mask fall back to NET.back()
        // when available, otherwise to the monster's current live state — the
        // empty-deque guard matters because some upstream sites historically
        // cleared NET, and CAI_Stalker::net_Export asserts !NET.empty() so we
        // can't afford even a transient empty window.
        const bool has_prev = !mon->NET.empty();
        CCustomMonster::net_update N;
        N.dwTimeStamp   = timestamp_ms;
        N.p_pos         = (mask & AI_POS)    ? pos          : (has_prev ? mon->NET.back().p_pos          : mon->Position());
        N.o_model       = (mask & AI_YAW)    ? body_yaw     : (has_prev ? mon->NET.back().o_model        : 0.f);
        N.o_torso.yaw   = (mask & AI_AIM)    ? torso_yaw    : (has_prev ? mon->NET.back().o_torso.yaw    : 0.f);
        N.o_torso.pitch = (mask & AI_AIM)    ? torso_pitch  : (has_prev ? mon->NET.back().o_torso.pitch  : 0.f);
        N.o_torso.roll  = (mask & PLAYER_LEAN) ? torso_roll : (has_prev ? mon->NET.back().o_torso.roll   : 0.f);
        N.fHealth       = (mask & AI_HEALTH) ? health       : (has_prev ? mon->NET.back().fHealth        : mon->GetfHealth());

        // Discontinuity handling — three triggers:
        //   • fresh-proxy: deque holds only the two engine-seeded entries
        //     (CCustomMonster::net_Spawn pushes 2 same-position samples).
        //   • spatial jump: position delta > 1 m vs newest deque sample
        //     (scripted teleport, vehicle exit, level transition).
        //   • temporal jump: timestamp gap > 200 ms (peer was idle, no
        //     packets, then started moving).
        //
        // Spatial jumps SNAP (overwrite positions) so the proxy doesn't
        // visibly slide across meters. fresh-proxy and temporal jumps
        // COMPRESS timestamps so the engine bracket lerps smoothly from
        // the previously-rendered position to the new one over the compress
        // window. Crucially: never empty NET — CAI_Stalker::net_Export runs
        // on the autosave thread and asserts !empty(), so any transient
        // empty window is a crash race.
        static const float TELEPORT_THRESH_M    = 1.f;
        static const u32   TIME_GAP_THRESH_MS   = 200;
        // Match the engine's render-side lag = NET_Latency (50 ms) so the
        // oldest compressed entry sits at the current render pointer; bracket
        // selection succeeds at packet receipt and slide starts immediately.
        static const u32   COMPRESS_WINDOW_MS   = 110;
        const bool fresh_proxy = mon->NET.size() == 2
            && mon->NET[0].p_pos.distance_to(mon->NET[1].p_pos) < 0.001f;
        const bool spatial_jump = has_prev && (mask & AI_POS)
            && pos.distance_to(mon->NET.back().p_pos) > TELEPORT_THRESH_M;
        const bool temporal_jump = has_prev
            && timestamp_ms > mon->NET.back().dwTimeStamp + TIME_GAP_THRESH_MS;
        if (spatial_jump)
        {
            // Genuine teleport (scripted, vehicle, large position jump).
            // Overwrite all positions to N's so lerp endpoints are equal
            // and the proxy snaps immediately — sliding several meters
            // across the compress window would look unnatural.
            for (auto& entry : mon->NET)
            {
                const u32 ts_keep = entry.dwTimeStamp;
                entry = N;
                entry.dwTimeStamp = ts_keep;
            }
        }
        else if (fresh_proxy || temporal_jump)
        {
            // Compress timestamps into a short window before the new sample
            // so the engine lerps from previously-rendered position to the
            // new packet's position smoothly. Positions are kept; only ts
            // is rewritten (1-ms apart, monotonic).
            const u32 base_ts = (timestamp_ms > COMPRESS_WINDOW_MS)
                ? timestamp_ms - COMPRESS_WINDOW_MS : 0;
            const size_t n = mon->NET.size();
            for (size_t i = 0; i < n; ++i)
                mon->NET[i].dwTimeStamp = base_ts + static_cast<u32>(i);
        }

        if (!mon->NET.empty() && static_cast<u32>(mon->NET.size()) >= NET_DEQUE_MAX)
            mon->NET.pop_front();
        mon->NET.push_back(N);
    }
    else if ((mask & AI_HEALTH) && !mon->NET.empty())
    {
        mon->NET.back().fHealth = health;
    }
}

// -----------------------------------------------------------------------------
// Helper: Apply strapped mode to weapon
// -----------------------------------------------------------------------------
void apply_strapped_mode(CAI_Stalker* st, u8 flags, u8 slot, u16 client_id)
{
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

    // Named-NPC strapped-path trace — prints only for "Fanatic"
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
}

// -----------------------------------------------------------------------------
// Helper: Apply firing state
// -----------------------------------------------------------------------------
void apply_firing_state(XrrNetManager* mgr, CAI_Stalker* st, u8 flags, u16 client_id, u32 host_id, u8 shot_delta)
{
    u8 prev_flags = mgr->m_mirror_last_flags.count(client_id)
                    ? mgr->m_mirror_last_flags[client_id] : 0;
    bool was_firing = (prev_flags & FLAG_FIRING) != 0;
    bool now_firing = (flags & FLAG_FIRING) != 0;

    bool is_player = xrr_is_player_dummy(client_id);
    bool active_is_knife = smart_cast<CWeaponKnife*>(st->inventory().ActiveItem()) != nullptr;

    if (is_player && !active_is_knife)
    {
        CWeaponMagazined* w = smart_cast<CWeaponMagazined*>(st->inventory().ActiveItem());
        const char* wpn_sec = w ? w->cNameSect().c_str() : "none";

        if (!was_firing && now_firing)
        {
            mgr->refill_mirror_weapon(st);
            st->inventory().Action(kWPN_FIRE, CMD_STOP);
            int q = w ? w->GetCurrentFireMode() : 1;
            if (w) { w->ForceReadyToFire(); w->SetQueueSize(q); }
            st->inventory().Action(kWPN_FIRE, CMD_START);
            // Debit q shots so a late ammo-delta packet (PLAYER_SHOTS after FALLING)
            // doesn't trigger a duplicate FALLBACK fire.
            mgr->m_rising_credit[client_id] = (q > 0) ? static_cast<u8>(std::min(q, 255)) : u8(0);
            Msg("[xrRazom][fire] RISING  id=%u wpn=%s flags=0x%02x prev=0x%02x delta=%u queue=%d",
                client_id, wpn_sec, (unsigned)flags, (unsigned)prev_flags, (unsigned)shot_delta, q);
        }
        else if (was_firing && !now_firing)
        {
            st->inventory().Action(kWPN_FIRE, CMD_STOP);
            Msg("[xrRazom][fire] FALLING id=%u wpn=%s flags=0x%02x prev=0x%02x delta=%u",
                client_id, wpn_sec, (unsigned)flags, (unsigned)prev_flags, (unsigned)shot_delta);
        }
        else if (now_firing && shot_delta > 0)
        {
            mgr->refill_mirror_weapon(st);
            u8& cr = mgr->m_rising_credit[client_id];
            cr = (shot_delta >= cr) ? u8(0) : u8(cr - shot_delta);
            Msg("[xrRazom][fire] MIDBURST id=%u wpn=%s flags=0x%02x delta=%u",
                client_id, wpn_sec, (unsigned)flags, (unsigned)shot_delta);
        }
        else if (!now_firing && shot_delta > 0)
        {
            // Subtract RISING credit — ammo delta may belong to a shot already fired
            // by the rising edge (bWorking cleared before the ammo counter ticked).
            u8& cr = mgr->m_rising_credit[client_id];
            u8 effective = (shot_delta > cr) ? (shot_delta - cr) : u8(0);
            cr = 0;
            if (effective > 0)
            {
                mgr->refill_mirror_weapon(st);
                st->inventory().Action(kWPN_FIRE, CMD_STOP);
                if (w) { w->ForceReadyToFire(); w->SetQueueSize(static_cast<int>(effective)); }
                st->inventory().Action(kWPN_FIRE, CMD_START);
            }
            Msg("[xrRazom][fire] FALLBACK id=%u wpn=%s flags=0x%02x prev=0x%02x delta=%u effective=%u",
                client_id, wpn_sec, (unsigned)flags, (unsigned)prev_flags, (unsigned)shot_delta, (unsigned)effective);
        }
    }
    else
    {
        // NPC mirrors + player proxy knife. Knife: FireStart doesn't set bWorking,
        // so GetState()==eFire is the only reliable indicator (matches derive_player_flags).
        if (!was_firing && now_firing)
        {
            // Rising edge: start firing.
            mgr->refill_mirror_weapon(st);
            // Planner normally calls SetQueueSize before each fire action.
            // NPC mirrors bypass the planner; sync queue size here so single-fire
            // weapons (PM → 1) fire once per edge and auto weapons fire until CMD_STOP.
            if (CWeaponMagazined* w = smart_cast<CWeaponMagazined*>(st->inventory().ActiveItem()))
                w->SetQueueSize(w->GetCurrentFireMode());
            st->inventory().Action(kWPN_FIRE, CMD_START);
        }
        else if (was_firing && !now_firing)
        {
            // Falling edge: stop firing.
            // Knife ignores CMD_STOP. If the attack animation stalled, force reset.
            if (CWeaponKnife* knife = smart_cast<CWeaponKnife*>(st->inventory().ActiveItem()))
            {
                u32 s = knife->GetState();
                if (s == CWeapon::eFire || s == CWeapon::eFire2)
                    knife->SwitchState(CWeapon::eIdle);
            }
            else
            {
                st->inventory().Action(kWPN_FIRE, CMD_STOP);
            }
        }
    }

    // Reload / grenade-charging edge. FLAG_RELOAD is repurposed when the active
    // item is a CMissile (player charging RMB hold) — drives the proxy missile
    // into eThrowStart so the stalker plays the windup torso animation, which
    // settles into eReady (held charge pose). Falling edge returns to eIdle.
    bool was_reloading = (prev_flags & FLAG_RELOAD) != 0;
    bool now_reloading = (flags & FLAG_RELOAD) != 0;
    if (!was_reloading && now_reloading)
    {
        if (CMissile* m = smart_cast<CMissile*>(st->inventory().ActiveItem()))
        {
            // Synchronous state transition via OnStateSwitch — see
            // PLAYER_GRENADE_THROW handler for why we bypass SwitchState
            // and force the torso pair inactual.
            u32 cur = m->GetState();
            if (cur != CMissile::eIdle)
                m->OnStateSwitch(CMissile::eIdle, cur);
            m->OnStateSwitch(CMissile::eThrowStart, CMissile::eIdle);
            st->animation().torso().make_inactual();
        }
        else
        {
            // Do NOT call refill_mirror_weapon here: it would top up the magazine
            // to full, causing Action(kWPN_RELOAD)'s guard (iAmmoElapsed < iMagazineSize)
            // to bail and never call Reload(). Bypass Action entirely — SwitchState
            // drives switch2_Reload() directly (plays animation + sound). At animation
            // end, ReloadMagazine() safely no-ops (no ammo items in proxy inventory).
            if (CWeapon* w = smart_cast<CWeapon*>(st->inventory().ActiveItem()))
                w->SwitchState(CWeapon::eReload);
        }
    }
    else if (was_reloading && !now_reloading)
    {
        if (CMissile* m = smart_cast<CMissile*>(st->inventory().ActiveItem()))
        {
            // Charge released without throw (player canceled). Return to idle.
            // If a throw fires immediately after, PLAYER_GRENADE_THROW will
            // override with eThrow.
            u32 ms = m->GetState();
            if (ms == CMissile::eReady || ms == CMissile::eThrowStart)
            {
                m->OnStateSwitch(CMissile::eIdle, ms);
                st->animation().torso().make_inactual();
            }
        }
        else
        {
            st->inventory().Action(kWPN_RELOAD, CMD_STOP);
        }
    }

    mgr->m_mirror_last_flags[client_id] = flags;
}

// -----------------------------------------------------------------------------
// Helper: Apply stalker flags (body/movement/mental state, strap, firing)
// -----------------------------------------------------------------------------
void apply_stalker_flags(XrrNetManager* mgr, CAI_Stalker* st, u8 flags, u8 slot, u8 vtier, u16 client_id, u32 host_id, u8 shot_delta)
{
    // Decode body/mental from flags; skip set_* when unchanged so we don't
    // re-trigger the animation selector. movement_type is NOT applied here —
    // it's owned by the receiver-side speed-derive in CAI_Stalker::UpdateCL
    // which classifies from a NET-deque velocity window so animation cadence
    // tracks body ground speed exactly. The vtier byte stays on the wire for
    // AI broadcast compatibility but is ignored for player proxies.
    EBodyState body = decode_body_state(flags);
    EMentalState mental = decode_mental_state(flags);
    (void)vtier;

    auto body_it = mgr->m_mirror_last_body_state.find(client_id);
    if (body_it == mgr->m_mirror_last_body_state.end() || body_it->second != static_cast<u8>(body))
    {
        st->movement().set_body_state(body);
        mgr->m_mirror_last_body_state[client_id] = static_cast<u8>(body);
    }

    // Guard Free+Crouch (invalid combination)
    const bool ms_valid = !(mental == eMentalStateFree && body == eBodyStateCrouch);
    auto ms_it = mgr->m_mirror_last_mental_state.find(client_id);
    if (ms_valid && (ms_it == mgr->m_mirror_last_mental_state.end()
                     || ms_it->second != static_cast<u8>(mental)))
    {
        st->movement().set_mental_state(mental);
        mgr->m_mirror_last_mental_state[client_id] = static_cast<u8>(mental);
    }

    // Apply strapped mode
    apply_strapped_mode(st, flags, slot, client_id);

    // Apply firing state
    apply_firing_state(mgr, st, flags, client_id, host_id, shot_delta);
}

// -----------------------------------------------------------------------------
// Helper: Apply planner state for Layer 2 torso animations
// -----------------------------------------------------------------------------
static void apply_planner_state(CCustomMonster* mon, u8 planner_state)
{
    if (planner_state == u8(-1)) return;

    if (auto* st = smart_cast<CAI_Stalker*>(mon))
        st->animation().set_mirror_planner_state(static_cast<u32>(planner_state));
}

// -----------------------------------------------------------------------------
// Helper: Apply weapon state machine sync (reload animations)
// -----------------------------------------------------------------------------
static void apply_weapon_state_sync(CCustomMonster* mon, u8 weapon_state, u8 weapon_substate)
{
    if (weapon_state == 0) return;

    if (auto* st = smart_cast<CAI_Stalker*>(mon))
    {
        CWeapon* w = smart_cast<CWeapon*>(st->inventory().ActiveItem());
        if (w && weapon_state != CWeapon::eIdle)
        {
            // SwitchState() triggers OnStateSwitch() which plays sounds
            w->SwitchState(weapon_state);
            w->SetReloadState(weapon_substate);
        }
    }
}

// -----------------------------------------------------------------------------
// Main: Apply bulk NPC state updates from host
// -----------------------------------------------------------------------------
void xrr_apply_npc_state_bulk(lua_State* L, XrrReader& rd)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !g_pGameLevel) return;  // level gone (main-menu path) — discard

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
        u8      invulnerable { 0 };

        if (mask & AI_POS)   { pos.x = rd.r_f32(); pos.y = rd.r_f32(); pos.z = rd.r_f32(); }
        if (mask & AI_YAW)   { body_yaw = rd.r_f32(); }
        if (mask & AI_AIM)   { torso_yaw = rd.r_f32(); torso_pitch = rd.r_f32(); }
        if (mask & AI_HEALTH){ health = rd.r_f32(); }
        if (mask & AI_FLAGS)         { flags = rd.r_u8(); slot = rd.r_u8(); vtier = rd.r_u8(); }
        if (mask & AI_PLANNER_STATE) { planner_state = rd.r_u8(); }
        if (mask & AI_WEAPON_STATE)  { weapon_state = rd.r_u8(); weapon_substate = rd.r_u8(); }
        if (mask & AI_INVULN)        { invulnerable = rd.r_u8(); }

        // Resolve host_id → client_id
        u16 client_id = mgr->mirror_client_id(host_id);
        if (client_id == u16(-1)) continue;

        CObject* obj = Level().Objects.net_Find(client_id);
        if (!obj) continue;

        CCustomMonster* mon = smart_cast<CCustomMonster*>(obj);
        if (!mon) continue;

        // Apply NET deque update for interpolation. AI broadcast is already 20 Hz
        // throttled at the sender, so receive-time stamping is acceptable here;
        // PLAYER_STATE uses an explicit translated send-time instead.
        // NPCs don't lean — pass roll=0; PLAYER_LEAN is never set in AI broadcast.
        apply_net_update(mon, mask, pos, body_yaw, torso_yaw, torso_pitch, 0.f, health,
                         Level().timeServer());

        // Install upper-body bone callbacks so the mirror tilts its spine when
        // aiming in danger state instead of only rotating its head. Idempotent
        // and self-heals once kinematics is loaded; same callbacks used for
        // player dummies (lean is always 0 here, only the danger-state pitch
        // contribution is used).
        xrr_install_player_lean(obj);

        // Apply health directly (for HUD indicators)
        if (mask & AI_HEALTH)
            mon->SetfHealth(health);

        // Apply stalker-specific flags
        if (mask & AI_FLAGS)
        {
            if (auto* st = smart_cast<CAI_Stalker*>(mon))
                apply_stalker_flags(mgr, st, flags, slot, vtier, client_id, host_id);
        }

        // Apply planner state
        if (mask & AI_PLANNER_STATE)
            apply_planner_state(mon, planner_state);

        // Apply weapon state machine sync
        if (mask & AI_WEAPON_STATE)
            apply_weapon_state_sync(mon, weapon_state, weapon_substate);

        // Apply invulnerability — propagates host script flags so peer can't kill
        // quest NPCs or scripted-immune targets by shooting their local mirrors.
        // Must use set_invulnerable_direct: the regular setter now blocks false-writes
        // on mirror NPCs to prevent stalker_generic.update_invulnerability from
        // resetting this every tick via the NPC's logic INI.
        if (mask & AI_INVULN)
            mon->set_invulnerable_direct(invulnerable != 0);
    }
}

// -----------------------------------------------------------------------------
// Apply script animation to mirror NPC
// -----------------------------------------------------------------------------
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
