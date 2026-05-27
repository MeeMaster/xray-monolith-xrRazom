#include "stdafx.h"
#include "pch_script.h"
#include "xrr_mirror_apply.h"
#include "xrr_mirror_helpers.h"
#include "../player/xrr_player_lean.h"
#include "../ai/xrr_ai_flags.h"
#include "../net/xrr_net_manager.h"
#include "../net/xrr_net_rpc.h"
#include "../core/xrr_buf.h"
#include "../core/xrr_lua_call.h"
#include "../core/xrr_engine_bridge.h"

// Per-tick diagnostic for mirror NPC state apply.  Off by default — flip to
// true for surgical debugging only (writes thousands of lines per minute
// per active monster).  Block at apply_monster_flags() guards on this flag.
static const bool XRR_TRACE_MONSTER_APPLY = false;

namespace {
    std::unordered_map<u16, u8>  s_last_ability;
    std::unordered_map<u16, u32> s_shield_particle_time;
}

void xrr_clear_monster_ability_state()
{
    s_last_ability.clear();
    s_shield_particle_time.clear();
}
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
#include "ai/monsters/basemonster/base_monster.h"
#include "ai/monsters/control_animation_base.h"
#include "ai/monsters/control_manager_custom.h"
#include "ai/monsters/control_threaten.h"
#include "ai/monsters/bloodsucker/bloodsucker.h"
#include "ai/monsters/burer/burer.h"
#include "ai/monsters/controller/controller.h"
#include "ai/monsters/controller/controller_psy_hit.h"
#include "../Include/xrRender/KinematicsAnimated.h"
#include "../Include/xrRender/animation_motion.h"
#include "../sync/xrr_mirror_map.h"
#include "../core/xrr_buf.h"
#include <cstring>
#include <unordered_map>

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
void apply_strapped_mode(CAI_Stalker* st, u8 flags, u8 /*slot*/, u16 /*client_id*/)
{
    CWeapon* w = smart_cast<CWeapon*>(st->inventory().ActiveItem());
    if (!w) return;
    const bool want_strap = (flags & FLAG_STRAPPED) != 0;
    w->strapped_mode(want_strap);
}

// -----------------------------------------------------------------------------
// Helper: Apply firing state (NPC mirrors only — player proxies use
// CProxyStalker::apply_fire which owns its own edge-detection state).
// -----------------------------------------------------------------------------
void apply_firing_state(XrrNetManager* mgr, CAI_Stalker* st, u8 flags, u16 client_id, u32 host_id, u8 shot_delta)
{
    auto& last_flags = mgr->mirrors().last_flags();

    u8 prev_flags = last_flags.count(client_id) ? last_flags[client_id] : 0;
    bool was_firing = (prev_flags & FLAG_FIRING) != 0;
    bool now_firing = (flags & FLAG_FIRING) != 0;

    // Rising-credit shot model (mirrors CProxyStalker::apply_fire). FLAG_FIRING
    // edges drive bursts for automatic weapons (latched IsWorking); shot_delta
    // replays discrete shots for semi-auto/pump weapons whose brief FLAG_FIRING
    // pulses alias away at the broadcast sample rate. rising_credit tracks how
    // many shells the in-flight burst already accounts for, so a shot_delta that
    // the burst already produced isn't fired a second time.
    auto& credit_map = mgr->mirrors().rising_credit();
    u8 credit = credit_map.count(client_id) ? credit_map[client_id] : 0;

    CWeaponMagazined* w = smart_cast<CWeaponMagazined*>(st->inventory().ActiveItem());
    bool active_is_knife = smart_cast<CWeaponKnife*>(st->inventory().ActiveItem()) != nullptr;

    if (active_is_knife)
    {
        // Knife: discrete stabs have no magazine — keep the simple edge logic.
        if (!was_firing && now_firing)
        {
            mgr->mirrors().refill_weapon(st);
            if (w) w->SetQueueSize(w->GetCurrentFireMode());
            st->inventory().Action(kWPN_FIRE, CMD_START);
        }
        else if (was_firing && !now_firing)
        {
            if (CWeaponKnife* knife = smart_cast<CWeaponKnife*>(st->inventory().ActiveItem()))
            {
                u32 s = knife->GetState();
                if (s == CWeapon::eFire || s == CWeapon::eFire2)
                    knife->SwitchState(CWeapon::eIdle);
            }
        }
    }
    else
    {
        // Clear any leftover puppet reload state before issuing a fire command:
        // FireStart() bails when GetState()==eReload, and the reload falling-edge
        // reset below runs after this firing block — so a reload→fire transition
        // in a single tick would otherwise leave the weapon stuck in eReload and
        // the burst would never start. Firing and reloading are mutually exclusive
        // on the host, so if we're firing here the host is not reloading.
        if (w && (now_firing || shot_delta > 0) && w->GetState() == CWeapon::eReload)
            w->SetState(CWeapon::eIdle);

        if (!was_firing && now_firing)
        {
            // Burst start: reset + fire one fire-mode's worth, and credit it so a
            // trailing shot_delta for the same shells isn't replayed on top.
            mgr->mirrors().refill_weapon(st);
            st->inventory().Action(kWPN_FIRE, CMD_STOP);
            int q = w ? w->GetCurrentFireMode() : 1;
            if (w) { w->ForceReadyToFire(); w->SetQueueSize(q); }
            st->inventory().Action(kWPN_FIRE, CMD_START);
            if (q > 0)
            {
                int room = 255 - int(credit);
                credit = u8(int(credit) + (q < room ? q : room));
            }
            else
                credit = 0;   // q<0 = unbounded auto: no per-shot crediting
        }
        else if (was_firing && !now_firing)
        {
            st->inventory().Action(kWPN_FIRE, CMD_STOP);
            if (shot_delta > 0 && credit > 0)
                credit = (shot_delta >= credit) ? u8(0) : u8(credit - shot_delta);
            if (w && w->GetCurrentFireMode() < 0 && credit == 0)
                credit = 1;
        }
        else if (now_firing && shot_delta > 0)
        {
            // Still firing across ticks: drain credit, don't re-fire (the held
            // burst is already producing shots locally).
            mgr->mirrors().refill_weapon(st);
            credit = (shot_delta >= credit) ? u8(0) : u8(credit - shot_delta);
        }
        else if (!now_firing && shot_delta > 0)
        {
            // Shots happened with FLAG_FIRING already low (pulse missed): replay
            // exactly the surplus the in-flight burst didn't already cover.
            u8 effective = (shot_delta > credit) ? u8(shot_delta - credit) : u8(0);
            credit = 0;
            if (effective > 0)
            {
                mgr->mirrors().refill_weapon(st);
                st->inventory().Action(kWPN_FIRE, CMD_STOP);
                if (w) { w->ForceReadyToFire(); w->SetQueueSize(static_cast<int>(effective)); }
                st->inventory().Action(kWPN_FIRE, CMD_START);
            }
        }
    }
    credit_map[client_id] = credit;

    bool was_reloading = (prev_flags & FLAG_RELOAD) != 0;
    bool now_reloading = (flags & FLAG_RELOAD) != 0;
    if (!was_reloading && now_reloading)
    {
        if (CMissile* m = smart_cast<CMissile*>(st->inventory().ActiveItem()))
        {
            u32 cur = m->GetState();
            if (cur != CMissile::eIdle)
                m->OnStateSwitch(CMissile::eIdle, cur);
            m->OnStateSwitch(CMissile::eThrowStart, CMissile::eIdle);
            st->animation().torso().make_inactual();
        }
        else
        {
            // Puppet the reload state (raw SetState — see apply_weapon_state_sync)
            // so the weapon's autonomous reload machine doesn't run and finish
            // early. The torso selector animates from this state; the host's
            // substate stream advances the phases in lockstep.
            if (CWeapon* rw = smart_cast<CWeapon*>(st->inventory().ActiveItem()))
            {
                rw->SetState(CWeapon::eReload);
                rw->SetReloadState(CWeapon::eSubstateReloadBegin);
            }
            // Host just started a reload — on the host this refills the magazine (and,
            // with infinite_ammo, tops the ammo box via try_advance_ammo in the GOAP
            // reload action). That planner is dead on the mirror, so mirror its effect
            // directly: force the magazine to full. The host can never fire more than one
            // magazine per burst (reloading drops IsWorking() → FLAG_FIRING breaks), so a
            // full mag entering each burst guarantees the mirror can't run dry first.
            mgr->mirrors().refill_weapon(st, true);
        }
    }
    else if (was_reloading && !now_reloading)
    {
        if (CMissile* m = smart_cast<CMissile*>(st->inventory().ActiveItem()))
        {
            u32 ms = m->GetState();
            if (ms == CMissile::eReady || ms == CMissile::eThrowStart)
            {
                m->OnStateSwitch(CMissile::eIdle, ms);
                st->animation().torso().make_inactual();
            }
        }
        else
        {
            // End the puppet reload — drop straight back to idle so the torso
            // selector leaves the reload phase. No kWPN_RELOAD was ever issued
            // (we set the state raw), so this is a raw reset, not a CMD_STOP.
            // Guard on eReload: if the firing block above already cut the reload
            // and started a shot this tick, the weapon is in eFire — don't stomp it.
            if (CWeapon* rw = smart_cast<CWeapon*>(st->inventory().ActiveItem()))
                if (rw->GetState() == CWeapon::eReload)
                    rw->SetState(CWeapon::eIdle);
        }
    }

    last_flags[client_id] = flags;
}

// -----------------------------------------------------------------------------
// Helper: Apply stalker flags (body/movement/mental state, strap, firing)
// -----------------------------------------------------------------------------
void apply_stalker_flags(XrrNetManager* mgr, CAI_Stalker* st, u8 flags, u8 slot, u8 vtier, u16 client_id, u32 host_id, u8 shot_delta)
{
    EBodyState body = decode_body_state(flags);
    EMentalState mental = decode_mental_state(flags);

    // Unpack airborne state from vtier upper bits (bits 2-3).
    u8 airborne = (vtier >> 2) & 0x03;
    st->animation().set_mirror_airborne(airborne);

    // Use host-side vtier (bits 0-1) for movement type.
    {
        u8 move_tier = vtier & 0x03;
        EMovementType mt = (move_tier == 0) ? eMovementTypeStand :
                           (move_tier == 1) ? eMovementTypeWalk  :
                                              eMovementTypeRun;
        st->movement().set_movement_type(mt);
    }

    auto& last_body   = mgr->mirrors().last_body_state();
    auto& last_mental = mgr->mirrors().last_mental_state();

    auto body_it = last_body.find(client_id);
    if (body_it == last_body.end() || body_it->second != static_cast<u8>(body))
    {
        st->movement().set_body_state(body);
        last_body[client_id] = static_cast<u8>(body);
    }

    // Guard Free+Crouch (invalid combination)
    const bool ms_valid = !(mental == eMentalStateFree && body == eBodyStateCrouch);
    auto ms_it = last_mental.find(client_id);
    if (ms_valid && (ms_it == last_mental.end()
                     || ms_it->second != static_cast<u8>(mental)))
    {
        st->movement().set_mental_state(mental);
        last_mental[client_id] = static_cast<u8>(mental);
    }

    // Apply strapped mode
    apply_strapped_mode(st, flags, slot, client_id);

    // Apply firing state
    apply_firing_state(mgr, st, flags, client_id, host_id, shot_delta);
}

// -----------------------------------------------------------------------------
// Helper: Apply bloodsucker visibility state changes
// -----------------------------------------------------------------------------
static void apply_monster_visibility(CBaseMonster* bm, u8 prev_flags, u8 flags)
{
    static const u8 VIS_MASK = FLAG_MONSTER_VIS_PARTIAL | FLAG_MONSTER_VIS_NONE;
    u8 prev_vis = prev_flags & VIS_MASK;
    u8 now_vis  = flags      & VIS_MASK;
    if (prev_vis == now_vis) return;

    if (auto* bs = smart_cast<CAI_Bloodsucker*>(bm))
    {
        if (now_vis & FLAG_MONSTER_VIS_NONE)
            bs->force_visibility_state(CAI_Bloodsucker::no_visibility);
        else if (now_vis & FLAG_MONSTER_VIS_PARTIAL)
            bs->force_visibility_state(CAI_Bloodsucker::partial_visibility);
        else
            bs->force_visibility_state(CAI_Bloodsucker::full_visibility);
    }
}

// -----------------------------------------------------------------------------
// Helper: Apply monster jump state machine.
// Returns true if jump is active (caller should skip remaining processing).
// -----------------------------------------------------------------------------
static bool apply_monster_jump(CBaseMonster* /*bm*/, u8 /*prev_flags*/, u8 flags)
{
    // Mirror jump activation + grounding both happen out-of-band via reliable
    // messages (MONSTER_JUMP_BEGIN and MONSTER_JUMP_GROUND).  This function
    // only reports whether a jump is currently active so the caller can skip
    // locomotion sync (which would visually compete with the jump cycle).
    return (flags & FLAG_MONSTER_JUMP) != 0;
}

// -----------------------------------------------------------------------------
// Helper: Apply special ability animations (shield, gravi, psy, etc.).
// Returns true if an ability is active (caller should skip locomotion).
// -----------------------------------------------------------------------------
static bool apply_monster_ability(CBaseMonster* bm, u8 ability, u8 prev_ability,
                                  u16 client_id)
{
    // Shield particle end edge
    if (prev_ability == MA_BURER_SHIELD && ability != MA_BURER_SHIELD)
    {
        if (auto* burer = smart_cast<CBurer*>(bm))
        {
            if (burer->m_shield_keep_particle)
                burer->CParticlesPlayer::StopParticles(
                    burer->m_shield_keep_particle, BI_NONE, true);
        }
        s_shield_particle_time.erase(client_id);
    }

    if (ability == MA_NONE) return false;

    switch (ability)
    {
    case MA_BURER_SHIELD:
    {
        bm->anim().set_override_animation(eAnimShieldContinue);
        if (auto* burer = smart_cast<CBurer*>(bm))
        {
            if (burer->m_shield_keep_particle)
            {
                u32 now = Device.dwTimeGlobal;
                u32& last = s_shield_particle_time[client_id];
                if (prev_ability != MA_BURER_SHIELD || now >= last + burer->m_shield_keep_particle_period)
                {
                    burer->CParticlesPlayer::StartParticles(
                        burer->m_shield_keep_particle,
                        Fvector().set(0.f, 1.f, 0.f),
                        burer->ID(), -1, true);
                    last = now;
                }
            }
        }
        break;
    }
    case MA_BURER_GRAVI_PREP:
        bm->anim().set_override_animation(eAnimGraviPrepare);
        break;
    case MA_BURER_GRAVI_FIRE:
        bm->anim().set_override_animation(eAnimGraviFire);
        break;
    case MA_BURER_ANTIAIM:
        bm->anim().set_override_animation(eAnimAntiAimAbility);
        break;
    case MA_THREATEN_ANIM:
        // Direct SetCurAnim(eAnimThreaten) by bloodsucker/dog/pseudodog/flesh
        // (separate path from CControlThreaten — that com is handled via
        // MONSTER_THREATEN_BEGIN/END since 2026-05-26).
        bm->anim().set_override_animation(eAnimThreaten);
        break;
    case MA_ATTACK_ON_RUN_L:
        bm->anim().set_override_animation(eAnimAttackOnRunLeft);
        break;
    case MA_ATTACK_ON_RUN_R:
        bm->anim().set_override_animation(eAnimAttackOnRunRight);
        break;
    case MA_BLOODSUCKER_VAMPIRE:
        bm->anim().set_override_animation(eAnimCapturePrepare, 1);
        break;
    // MA_CONTROLLER_PSY_0..3 cases removed — controller psy-hit now syncs via
    // vanilla CControllerPsyHit on the mirror (MONSTER_PSY_HIT_BEGIN/END).
    // The xrr_ability byte still cycles 0..3 on host (CControllerPsyHit::on_event
    // updates it as each stage starts) and is broadcast, but the visual is
    // driven by the mirror's own com running through eventAnimationEnd —
    // PlayCycle would clobber the captured eControlAnimation slot.
    // See xrr_handle_monster_psy_hit_begin in this file.
    // MA_RUN_ATTACK case removed — eControlRunAttack rarely activates in
    // practice (its check_start_conditions are very strict).  What visually
    // looks like "attack while running" comes through
    // CStateMonsterAttackOnRun -> set_override_animation(eAnimAttackOnRun{L|R})
    // which is replicated via MA_ATTACK_ON_RUN_L/R above.  Enum value retained
    // in xrr_ai_flags.h for wire-format backward compat but no longer emitted
    // or consumed.
    // MA_ROTATION_JUMP_L/R cases removed — rotation jumps now sync via vanilla
    // CControlRotationJump on the mirror (MONSTER_ROTATION_JUMP_BEGIN/END
    // messages).  See xrr_handle_monster_rotation_jump_begin in this file.
    // MA_GIGANT_STOMP case removed — threaten/stomp now syncs via vanilla
    // CControlThreaten on the mirror (MONSTER_THREATEN_BEGIN/END).  Per-monster
    // animation correctness too: the old PlayCycle hardcoded "stand_kick_0"
    // (pseudogigant-specific) which silently broke snork (its threaten anim
    // is "stand_threaten_0" — wrong motion ID on snork's skeleton, PlayCycle
    // no-op).  The vanilla com pulls m_threaten_anim from the mirror's own
    // com_man, populated by each monster's init.
    // Sound effect: host's on_threaten_execute fires its monster-specific
    // sound (pseudogigant stomp explosion etc.) which the standard NPC sound
    // replication carries to peer — no need for the ad-hoc playback the old
    // case had.
    // See xrr_handle_monster_threaten_begin in this file.
    case MA_POLTER_FLAME:
        break;
    case MA_BURER_TELE:
        bm->anim().set_override_animation(eAnimTelekinesis, 1);
        break;
    case MA_POLTER_TELE:
        break;
    default:
        break;
    }
    return true;
}

// -----------------------------------------------------------------------------
// Helper: Apply locomotion by feeding vanilla SelectAnimation its real inputs.
// Wire format (packed by extract_monster_state in xrr_ai_broadcast.cpp):
//   bits 0-3 : m_tAction (0x0F = ACT_NONE)
//   bits 4-5 : turn state (0=none, 1=run-turn-L, 2=run-turn-R, 3=stand-turn)
//   bit  6   : stand-turn right (only when turn state == 3)
//   bit  7   : reserved
//
// Always runs (even during jumps / abilities). The fields written here are
// pure data that vanilla SelectAnimation reads if/when it runs. The jump
// state machine reads ctrl_data->global.motion directly, separate from
// cur_anim_info, so writing locomotion fields can't affect the jump anim.
//
// Override clearing is gated: ability handlers (Burer shield, Controller
// psy, etc.) legitimately set m_override_animation and must not be stomped.
// -----------------------------------------------------------------------------
static void apply_monster_locomotion(CBaseMonster* bm, u8 /*flags*/, u8 vtier,
                                     bool clear_override)
{
    const u8 act_bits = vtier & 0x0F;
    const u8 ts       = (vtier >> 4) & 0x03;
    const bool sr     = ((vtier >> 6) & 0x01) != 0;

    // 0x0F is the wire sentinel for ACT_NONE on the host. ACT_NONE has no
    // entry in m_tMotions, so feeding it to SelectAnimation would crash —
    // fall back to ACT_STAND_IDLE on the mirror.
    bm->anim().m_tAction =
        (act_bits == 0x0F) ? ACT_STAND_IDLE : static_cast<EAction>(act_bits);
    bm->m_bRunTurnLeft   = (ts == 1);
    bm->m_bRunTurnRight  = (ts == 2);

    // Stand-turn intent: vanilla CControlAnimationBase::SetTurnAnimation()
    // is mirror-aware and reads this field. Writing it once here and re-asserting
    // each AI_FLAGS tick gives us the same persistence as m_bRunTurnLeft/Right —
    // vanilla SelectAnimation re-runs SetTurnAnimation every tick and the synced
    // intent re-applies the stand-turn anim until host clears it.
    bm->xrr_turn_sync = (ts == 3) ? (sr ? 2u : 1u) : 0u;

    if (clear_override)
        xrr_force_clear_override_animation(bm);
}

// -----------------------------------------------------------------------------
// Apply monster flags — dispatches to per-concern helpers
// -----------------------------------------------------------------------------
static void apply_monster_flags(XrrNetManager* mgr, CBaseMonster* bm, u8 flags,
                                 u8 ability, u8 vtier, u16 client_id)
{
    auto& lf = mgr->mirrors().last_flags();
    u8 prev = lf.count(client_id) ? lf[client_id] : 0;
    lf[client_id] = flags;

    if (XRR_TRACE_MONSTER_APPLY)
    {
        EMotionAnim before   = bm->anim().GetCurAnim();
        EMotionAnim ovr      = bm->anim().get_override_animation();
        const u8    act_bits = vtier & 0x0F;
        const u8    ts       = (vtier >> 4) & 0x03;
        const u8    sr       = (vtier >> 6) & 0x01;

        // Edge-trigger per client_id on turn-state changes — keeps the trace
        // useful for diagnosing head-tilt/stand-turn issues without spamming
        // a line per AI_FLAGS apply tick per mirror.
        static std::unordered_map<u16, u8> s_last_ts;
        const u8 prev_ts = s_last_ts.count(client_id) ? s_last_ts[client_id] : 0;
        const bool ts_changed = (ts != prev_ts);
        if (ts_changed) s_last_ts[client_id] = ts;

        const bool now_jump = (flags & FLAG_MONSTER_JUMP) != 0;
        if (ts != 0 || ts_changed || ability != MA_NONE || now_jump)
        {
            Msg("[xrRazom][monster-apply] [%s] id=%u flags=0x%02x vtier=0x%02x "
                "(act=%u ts=%u sr=%u) ability=%u cur_anim=%d override=%d "
                "m_state_atk=%d jump=%d runturn=%d/%d",
                bm->cNameSect().c_str(), (unsigned)client_id, (unsigned)flags,
                (unsigned)vtier, (unsigned)act_bits, (unsigned)ts, (unsigned)sr,
                (unsigned)ability, (int)before, (int)ovr,
                (int)bm->anim().is_attacking(), now_jump ? 1 : 0,
                (int)bm->m_bRunTurnLeft, (int)bm->m_bRunTurnRight);
        }
    }

    apply_monster_visibility(bm, prev, flags);

    // Jump and ability handlers drive the *visible* anim through their own
    // channels (jump state machine writes ctrl_data->global directly; abilities
    // set m_override_animation). But we still need to keep the locomotion
    // fields (m_tAction, m_bRunTurn*, xrr_turn_sync) current so that when those
    // handlers stop, SelectAnimation has fresh inputs to work with — otherwise
    // the post-jump frame uses stale data captured before the jump started.
    apply_monster_jump(bm, prev, flags);

    u8 prev_ability = s_last_ability.count(client_id) ? s_last_ability[client_id] : MA_NONE;
    s_last_ability[client_id] = ability;

    const bool in_ability = apply_monster_ability(bm, ability, prev_ability, client_id);

    // Always update locomotion data. Clear override only when no ability is
    // governing the visible anim — otherwise we'd stomp legitimate overrides
    // (Burer shield, Controller psy, Burer telekinesis, etc.).
    apply_monster_locomotion(bm, flags, vtier, /*clear_override=*/ !in_ability);
}

// -----------------------------------------------------------------------------
// Reliable edge handler for STALKER_PLANNER_EDGE (host → all).  Drives the
// mirror's Layer 2 torso animation override (CStalkerAnimationManager::
// set_mirror_planner_state) within one RTT of the host's planner transition
// instead of one bulk-broadcast tick.  Replaces the polled AI_PLANNER_STATE
// bit (now deprecated, kept reserved for mid-version peers).
// Wire: u16 host_id, u8 planner_state.
// -----------------------------------------------------------------------------
void xrr_handle_stalker_planner_edge(XrrReader& rd)
{
    u16 host_id       = rd.r_u16();
    u8  planner_state = rd.r_u8();
    if (!rd.good()) return;

    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !g_pGameLevel) return;

    u16 client_id = mgr->mirrors().client_id(host_id);
    if (client_id == u16(-1)) return;

    CObject* obj = Level().Objects.net_Find(client_id);
    if (!obj) return;

    CAI_Stalker* st = smart_cast<CAI_Stalker*>(obj);
    if (!st) return;

    st->animation().set_mirror_planner_state(static_cast<u32>(planner_state));
}

// -----------------------------------------------------------------------------
// Helper: Apply weapon state machine sync (reload animations)
// -----------------------------------------------------------------------------
static void apply_weapon_state_sync(CCustomMonster* mon, u8 weapon_state, u8 weapon_substate)
{
    if (weapon_state == 0) return;  // eIdle — handled by the FLAG_RELOAD falling edge

    auto* st = smart_cast<CAI_Stalker*>(mon);
    if (!st) return;
    CWeapon* w = smart_cast<CWeapon*>(st->inventory().ActiveItem());
    if (!w) return;

    if (weapon_state == CWeapon::eReload)
    {
        // Puppet the reload purely for the stalker torso animation selector
        // (stalker_animation_torso.cpp reads GetState()/GetReloadState() each
        // frame to pick the open / repeated-add-cartridge / close phase). These
        // are raw writes — NOT SwitchState — so the weapon's own tri-state reload
        // machine never runs. That machine would otherwise advance via its HUD
        // motion callbacks and, on the force-filled mirror magazine, short-circuit
        // straight to "end" and drop the NPC to idle well before the host finishes
        // its multi-shell reload. Holding the host's substate keeps the mirror's
        // phases in lockstep with the host instead of racing ahead. (Side effect:
        // no per-shell reload SFX on the mirror — visual fidelity is the priority.)
        w->SetState(CWeapon::eReload);
        w->SetReloadState(weapon_substate);
    }
    else if (weapon_state != CWeapon::eIdle)
    {
        // Showing / hiding / switch — a one-shot transition is correct here.
        // Firing is driven separately by apply_firing_state (kWPN_FIRE).
        if (static_cast<u32>(w->GetState()) != static_cast<u32>(weapon_state))
            w->SwitchState(weapon_state);
    }
}

// -----------------------------------------------------------------------------
// Bridge: resolve a host_id to the local CObject* that represents it.
// Tries NPC mirror registry first, player dummy registry second, then identity
// fallback.  Returns nullptr if none resolves.
//
// Used by CAI_Stalker::UpdateCL's per-frame aim override to convert
// AI_AIM_TARGET host ids into live local objects for SetPointLookAngles.
// Logs once per (host_id, mirror) at WARN when nothing resolves, so mapping
// gaps surface without spam.
// -----------------------------------------------------------------------------
CObject* xrr_resolve_aim_target(u16 host_id)
{
    if (host_id == 0xFFFF) return nullptr;

    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !g_pGameLevel) return nullptr;

    // 1) NPC mirror registry — most aim targets are other NPCs the host is shooting.
    u16 cid = mgr->mirrors().client_id(host_id);
    if (cid != u16(-1))
        if (CObject* obj = Level().Objects.net_Find(cid))
            return obj;

    // 2) Player dummy registry — remote peer's avatar in 3+-player sessions.
    cid = mgr->player_dummy_client_id_from_host(host_id);
    if (cid != u16(-1))
        if (CObject* obj = Level().Objects.net_Find(cid))
            return obj;

    // 3) Identity fallback — covers all.spawn-resident squad NPCs the host
    //    didn't runtime-spawn (host_id == client_id on peer).
    return Level().Objects.net_Find(host_id);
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
        u8      weapon_state { 0 }, weapon_substate { 0 };
        u8      invulnerable { 0 };
        u16     aim_target_host_id { 0xFFFF };
        u8      shot_delta { 0 };

        if (mask & AI_POS)   { pos.x = rd.r_f32(); pos.y = rd.r_f32(); pos.z = rd.r_f32(); }
        if (mask & AI_YAW)   { body_yaw = rd.r_f32(); }
        if (mask & AI_AIM)   { torso_yaw = rd.r_f32(); torso_pitch = rd.r_f32(); }
        if (mask & AI_HEALTH){ health = rd.r_f32(); }
        if (mask & AI_FLAGS)         { flags = rd.r_u8(); slot = rd.r_u8(); vtier = rd.r_u8(); }
        // AI_PLANNER_STATE deprecated — driven by reliable STALKER_PLANNER_EDGE now.
        // Bit shouldn't appear on the wire from a same-version host; nothing to skip.
        if (mask & AI_WEAPON_STATE)  { weapon_state = rd.r_u8(); weapon_substate = rd.r_u8(); }
        if (mask & AI_INVULN)        { invulnerable = rd.r_u8(); }
        if (mask & AI_AIM_TARGET)    { aim_target_host_id = rd.r_u16(); }
        if (mask & PLAYER_SHOTS)     { shot_delta = rd.r_u8(); }

        // Resolve host_id → client_id
        u16 client_id = mgr->mirrors().client_id(host_id);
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

        // Apply entity-specific flags
        if (mask & AI_FLAGS)
        {
            if (auto* st = smart_cast<CAI_Stalker*>(mon))
                apply_stalker_flags(mgr, st, flags, slot, vtier, client_id, host_id, shot_delta);
            else if (auto* bm = smart_cast<CBaseMonster*>(mon))
                apply_monster_flags(mgr, bm, flags, slot, vtier, client_id);
        }
        else if ((mask & PLAYER_SHOTS) && shot_delta > 0)
        {
            // Shells fired with no flag change (NPC firing in place — FLAG_FIRING
            // pulse fell between flag samples). Replay against the last-known
            // flags so discrete shots aren't dropped. apply_firing_state writes
            // last_flags[client_id] back unchanged in this case.
            if (auto* st = smart_cast<CAI_Stalker*>(mon))
            {
                auto& lf = mgr->mirrors().last_flags();
                u8 cur_flags = lf.count(client_id) ? lf[client_id] : 0;
                apply_firing_state(mgr, st, cur_flags, client_id, host_id, shot_delta);
            }
        }

        // Planner state now driven by reliable STALKER_PLANNER_EDGE
        // (xrr_handle_stalker_planner_edge above); no bulk-tick apply.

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

        // AI_AIM_TARGET — cache the host's sight-action target on the mirror
        // stalker.  Per-frame head-angle override happens in CAI_Stalker::UpdateCL
        // via xrr_resolve_aim_target (see xrr_engine_bridge.h).
        if ((mask & AI_AIM_TARGET) != 0)
        {
            if (auto* st = smart_cast<CAI_Stalker*>(mon))
                st->m_xrr_aim_target_host_id = aim_target_host_id;
        }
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

    u16 client_id = mgr->mirrors().client_id(host_id);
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

    // Prop attach/detach sentinels (0xFE = attach, 0xFD = detach).  `anim_name`
    // carries the prop's ltx section (guitar_a, vodka, anim_binoc, hand_radio).
    // Spawns a local cosmetic inventory item if missing, then drives
    // CAttachableItem::enable so the visual appears on the mirror's hand bone.
    if (flags == 0xFEu || flags == 0xFDu)
    {
        const bool attached = (flags == 0xFEu);
        extern bool g_xrr_trace_prop_sync;
        if (g_xrr_trace_prop_sync)
            Msg("[xrRazom][prop] PEER recv host=%u client=%u sec=%s %s",
                host_id, (unsigned)client_id, anim_name,
                attached ? "ATTACH" : "DETACH");
        mgr->mirrors().ensure_prop(client_id, anim_name, attached);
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

// ── MONSTER_JUMP_BEGIN handler ───────────────────────────────────────────────
// Peer-side activation of vanilla CControlJump on a mirrored monster, in
// response to host's CControlJump::activate rising edge.  Decodes entry_state
// = (cur << 4) | prev (4-bit EStateAnimJump each) and routes to
// CControlManagerCustom::mirror_jump which seeds the anim state machine so
// the engine drives prepare→glide phase advance via eventAnimationEnd.
// Misses are tolerated: handler silently no-ops if mirror is not yet spawned
// or has gone offline; host's next ALIFE_NPC_STATE_BULK still carries the
// FLAG_MONSTER_JUMP/JUMP_GROUND bits so the apply path stays consistent.
void xrr_handle_monster_jump_begin(XrrReader& rd)
{
    u16 host_id     = rd.r_u16();
    u8  entry_state = rd.r_u8();
    if (!rd.good()) return;

    // NPC mirrors use MirrorRegistry (host_id → client_id), same as
    // ALIFE_NPC_STATE_BULK apply.  xrr_resolve_host_id is for items / world
    // objects / grenades — wrong for AI mirrors.
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !g_pGameLevel) return;
    u16 client_id = mgr->mirrors().client_id(host_id);
    if (client_id == u16(-1)) return;
    CObject* obj = Level().Objects.net_Find(client_id);
    CBaseMonster* bm = smart_cast<CBaseMonster*>(obj);
    if (!bm) return;

    bm->com_man().mirror_jump((entry_state >> 4) & 0x0F, entry_state & 0x0F);
}

// ── MONSTER_JUMP_GROUND host-side send (engine bridge) ───────────────────────
// Called from CControlJump::grounding() on the host — the exact moment vanilla
// decides the jump landed (via update_frame's ray pick or velocity-bounce
// event).  Sub-second windows make this far more reliable than the
// FLAG_MONSTER_JUMP_GROUND bit on ALIFE_NPC_STATE_BULK (unreliable + skip).
void xrr_send_monster_jump_ground(u16 host_id)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_host()) return;
    XrrWriter w;
    w.w_u16(host_id);
    mgr->send_rpc_all(XrrMsgType::MONSTER_JUMP_GROUND, w.buf);
}

// ── MONSTER_JUMP_GROUND handler (peer-side) ──────────────────────────────────
// Bridges glide→ground on the mirror by calling vanilla CControlJump::grounding()
// directly.  grounding() short-circuits its host-only side effects (path-builder,
// dir_stop) via xrr_mirror_anim and just advances the anim state machine to
// eStateGround → select_next_anim_state writes state_ground.motion.
void xrr_handle_monster_jump_ground(XrrReader& rd)
{
    u16 host_id = rd.r_u16();
    if (!rd.good()) return;

    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !g_pGameLevel) return;
    u16 client_id = mgr->mirrors().client_id(host_id);
    if (client_id == u16(-1)) return;
    CObject* obj = Level().Objects.net_Find(client_id);
    CBaseMonster* bm = smart_cast<CBaseMonster*>(obj);
    if (!bm) return;

    auto* jc = bm->com_man().get_jump_control();
    if (!jc) return;
    // Only act if jc currently owns eControlAnimation — otherwise mirror_jump
    // hasn't activated yet (BEGIN message in flight) and grounding would write
    // through the wrong capturer.  Vanilla's host-side flow will re-send
    // grounding implicitly if the peer reconnects mid-jump, but a single miss
    // here just leaves the mirror parked at glide pose briefly until the
    // next jump activation resets state.
    if (bm->control().get_capturer(ControlCom::eControlAnimation) != jc) return;
    jc->grounding();
}

// ── MONSTER_JUMP_END host-side send (engine bridge) ──────────────────────────
// Called from CControlJump::stop() on the host so the mirror exits glide
// cleanly even on the termination paths that don't go through grounding()
// (velocity bounce while airborne, ePrepareSkip with no glide, etc.).
void xrr_send_monster_jump_end(u16 host_id)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_host()) return;
    XrrWriter w;
    w.w_u16(host_id);
    mgr->send_rpc_all(XrrMsgType::MONSTER_JUMP_END, w.buf);
}

// ── MONSTER_JUMP_END handler (peer-side) ─────────────────────────────────────
// Calls jc->stop() to fire eventJumpEnd → CControlManagerCustom catches it
// and calls m_man->release(eControlJump) → on_release frees the four pure
// controls (eControlAnimation back to CControlAnimationBase) so locomotion
// SelectAnimation resumes writing motion on the next tick.
void xrr_handle_monster_jump_end(XrrReader& rd)
{
    u16 host_id = rd.r_u16();
    if (!rd.good()) return;

    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !g_pGameLevel) return;
    u16 client_id = mgr->mirrors().client_id(host_id);
    if (client_id == u16(-1)) return;
    CObject* obj = Level().Objects.net_Find(client_id);
    CBaseMonster* bm = smart_cast<CBaseMonster*>(obj);
    if (!bm) return;

    auto* jc = bm->com_man().get_jump_control();
    if (!jc) return;
    // Only stop if jc still owns the slot — guards against double-fire
    // (host can call stop() multiple times in pathological cases) and against
    // arrival after a fresh BEGIN already replaced state.
    if (bm->control().get_capturer(ControlCom::eControlAnimation) != jc) return;
    jc->stop();
}

// ── MONSTER_ROTATION_JUMP_BEGIN handler ──────────────────────────────────────
// Peer-side activation of vanilla CControlRotationJump on a mirror, response
// to host's CControlRotationJump::activate rising edge.  Decodes flags byte
// (bit 0=right_side, bit 1=eStopAtOnce, bit 2=eRotateOnce), routes via
// CControlManagerCustom::mirror_rotation_jump which seeds the data and
// triggers vanilla's eventAnimationEnd-driven eStop→eRun stage transition.
void xrr_handle_monster_rotation_jump_begin(XrrReader& rd)
{
    u16 host_id = rd.r_u16();
    u8  flags   = rd.r_u8();
    if (!rd.good()) return;

    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !g_pGameLevel) return;
    u16 client_id = mgr->mirrors().client_id(host_id);
    if (client_id == u16(-1)) return;
    CObject* obj = Level().Objects.net_Find(client_id);
    CBaseMonster* bm = smart_cast<CBaseMonster*>(obj);
    if (!bm) return;

    bm->com_man().mirror_rotation_jump(flags);
}

// ── MONSTER_ROTATION_JUMP_END host-side send (engine bridge) ─────────────────
// Called from CControlRotationJump::notify_end() on the host — single
// chokepoint for the 4 eventRotationJumpEnd notify sites.  Mirror exits the
// rotation cycle via the same vanilla event chain on receipt.
void xrr_send_monster_rotation_jump_end(u16 host_id)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_host()) return;
    XrrWriter w;
    w.w_u16(host_id);
    mgr->send_rpc_all(XrrMsgType::MONSTER_ROTATION_JUMP_END, w.buf);
}

// ── MONSTER_ROTATION_JUMP_END handler (peer-side) ────────────────────────────
// Calls jc_rot->notify_end() which fires eventRotationJumpEnd →
// CControlManagerCustom releases eControlRotationJump → on_release frees the
// four pure controls (eControlAnimation back to CControlAnimationBase).
// Mirror short-circuit guard in notify_end() prevents loopback.
void xrr_handle_monster_rotation_jump_end(XrrReader& rd)
{
    u16 host_id = rd.r_u16();
    if (!rd.good()) return;

    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !g_pGameLevel) return;
    u16 client_id = mgr->mirrors().client_id(host_id);
    if (client_id == u16(-1)) return;
    CObject* obj = Level().Objects.net_Find(client_id);
    CBaseMonster* bm = smart_cast<CBaseMonster*>(obj);
    if (!bm) return;

    auto* jc_rot = bm->com_man().get_rotation_jump_control();
    if (!jc_rot) return;
    if (bm->control().get_capturer(ControlCom::eControlAnimation) != jc_rot) return;
    jc_rot->notify_end();
}

// ── MONSTER_PSY_HIT_BEGIN handler ────────────────────────────────────────────
// Peer-side activation of vanilla CControllerPsyHit on a mirrored controller,
// triggered by host's CControllerPsyHit::activate rising-edge (detected in
// xrr_ai_broadcast.cpp via xrr_action == eComCustom1).  Routes through
// CControllerPsyHit::mirror_activate which sets the entry sentinel and triggers
// vanilla's 4-stage anim sequence (psy_attack_0..3) driven by eventAnimationEnd.
// Mirror short-circuits skip death_glide_*/hit (host-only damage/camera/weapon).
void xrr_handle_monster_psy_hit_begin(XrrReader& rd)
{
    u16 host_id = rd.r_u16();
    if (!rd.good()) return;

    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !g_pGameLevel) return;
    u16 client_id = mgr->mirrors().client_id(host_id);
    if (client_id == u16(-1)) return;
    CObject* obj = Level().Objects.net_Find(client_id);
    CController* ctrl = smart_cast<CController*>(obj);
    if (!ctrl || !ctrl->m_psy_hit) return;

    ctrl->m_psy_hit->mirror_activate();
}

// ── MONSTER_PSY_HIT_END host-side send (engine bridge) ───────────────────────
// Called from CControllerPsyHit::deactivate() on the host — single chokepoint
// for both natural 4-stage completion AND every early-exit path.  Mirror
// triggers its own deactivate on receipt so the same vanilla cleanup runs.
void xrr_send_monster_psy_hit_end(u16 host_id)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_host()) return;
    XrrWriter w;
    w.w_u16(host_id);
    mgr->send_rpc_all(XrrMsgType::MONSTER_PSY_HIT_END, w.buf);
}

// ── MONSTER_PSY_HIT_END handler (peer-side) ──────────────────────────────────
// Triggers the mirror's deactivate via CControl_Manager::deactivate(eComCustom1)
// which calls CControllerPsyHit::deactivate() — the mirror branch there skips
// the host-only weapon-unblock/ability-effect work but still does
// release_pure/unsubscribe and zeros xrr_ability so eControlAnimation returns
// to CControlAnimationBase and locomotion resumes.  Mirror guard in deactivate()
// prevents loopback (xrr_send_monster_psy_hit_end short-circuits on xrr_mirror_anim).
void xrr_handle_monster_psy_hit_end(XrrReader& rd)
{
    u16 host_id = rd.r_u16();
    if (!rd.good()) return;

    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !g_pGameLevel) return;
    u16 client_id = mgr->mirrors().client_id(host_id);
    if (client_id == u16(-1)) return;
    CObject* obj = Level().Objects.net_Find(client_id);
    CController* ctrl = smart_cast<CController*>(obj);
    if (!ctrl || !ctrl->m_psy_hit) return;

    if (ctrl->control().get_capturer(ControlCom::eControlAnimation) != ctrl->m_psy_hit) return;
    ctrl->control().deactivate(ctrl->m_psy_hit);
}

// ── MONSTER_THREATEN_BEGIN handler ───────────────────────────────────────────
// Peer-side activation of vanilla CControlThreaten on a mirrored monster,
// triggered by host's CControlThreaten::activate rising-edge (detected in
// xrr_ai_broadcast.cpp via xrr_action == eControlThreaten).  Routes through
// CControlManagerCustom::mirror_threaten which copies the mirror's own
// m_threaten_anim/m_threaten_time into the data struct + sets the entry
// sentinel.  Vanilla activate() short-circuits skip EnemyMan deref / path
// stops / add_anim_event (which would re-fire on_threaten_execute on the
// mirror — host-only damage/sound side effects).
void xrr_handle_monster_threaten_begin(XrrReader& rd)
{
    u16 host_id = rd.r_u16();
    if (!rd.good()) return;

    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !g_pGameLevel) return;
    u16 client_id = mgr->mirrors().client_id(host_id);
    if (client_id == u16(-1)) return;
    CObject* obj = Level().Objects.net_Find(client_id);
    CBaseMonster* bm = smart_cast<CBaseMonster*>(obj);
    if (!bm) return;

    bm->com_man().mirror_threaten();
}

// ── MONSTER_THREATEN_END host-side send (engine bridge) ──────────────────────
// Called from CControlThreaten::notify_end() on the host — single chokepoint
// for the eventThreatenEnd notify.  Mirror exits the threaten cycle via the
// same event chain on receipt.
void xrr_send_monster_threaten_end(u16 host_id)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_host()) return;
    XrrWriter w;
    w.w_u16(host_id);
    mgr->send_rpc_all(XrrMsgType::MONSTER_THREATEN_END, w.buf);
}

// ── MONSTER_THREATEN_END handler (peer-side) ─────────────────────────────────
// Calls notify_end() on the mirror's CControlThreaten which fires
// eventThreatenEnd → CControlManagerCustom releases eControlThreaten →
// on_release frees capture chain (eControlAnimation back to
// CControlAnimationBase).  Mirror guard in notify_end() prevents loopback.
void xrr_handle_monster_threaten_end(XrrReader& rd)
{
    u16 host_id = rd.r_u16();
    if (!rd.good()) return;

    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !g_pGameLevel) return;
    u16 client_id = mgr->mirrors().client_id(host_id);
    if (client_id == u16(-1)) return;
    CObject* obj = Level().Objects.net_Find(client_id);
    CBaseMonster* bm = smart_cast<CBaseMonster*>(obj);
    if (!bm) return;

    auto* jc_thr = bm->com_man().get_threaten_control();
    if (!jc_thr) return;
    if (bm->control().get_capturer(ControlCom::eControlAnimation) != jc_thr) return;
    jc_thr->notify_end();
}
