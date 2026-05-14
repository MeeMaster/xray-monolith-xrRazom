#include "stdafx.h"
#include "pch_script.h"
#include "xrr_ai_broadcast.h"
#include "xrr_ai_flags.h"
#include "../net/xrr_net_manager.h"
#include "../net/xrr_net_rpc.h"
#include "../core/xrr_buf.h"
#include "../sync/xrr_pstor_serialize.h"  // pstor_patch_u16

#include "CustomMonster.h"
#include "ai/stalker/ai_stalker.h"
#include "stalker_animation_manager.h"
#include "stalker_animation_pair.h"
#include "stalker_movement_manager_smart_cover.h"
#include "ai/monsters/basemonster/base_monster.h"
#include "ai/monsters/control_animation_base.h"
#include "ai/monsters/bloodsucker/bloodsucker.h"
#include "ai/monsters/burer/burer.h"
#include "ai/monsters/poltergeist/poltergeist.h"
#include "ai/monsters/telekinesis.h"
#include "ai/monsters/anti_aim_ability.h"
#include "ai_monster_space.h"
#include "stalker_movement_manager_base.h"
#include "CharacterPhysicsSupport.h"
#include "PHMovementControl.h"
#include "Inventory.h"
#include "InventoryOwner.h"
#include "Weapon.h"
#include "Level.h"
#include "../../xrEngine/xr_object_list.h"
#include "object_handler_space.h"
#include "object_handler_planner.h"
#include <cstring>

// Focused AI-sync trace: log host-side derivation for ONE named NPC.
// Empty → disabled.  Set to the substring to match CInventoryOwner::Name().
// Throttled to one line per heartbeat (60 ticks ≈ 2 s) via AiSentState::last_sent_tick.
static const char* XRR_TRACE_NPC_NAME = "";

// Monster locomotion trace — set true to log monster broadcast/apply data.
static const bool XRR_TRACE_MONSTER_LOCO = false;

// ── Constants ─────────────────────────────────────────────────────────────────

static const u32  HEARTBEAT_TICKS = 150;  // force full re-send every ~2 s at 75 fps host
static const float POS_THRESH     = 0.05f; // 5 cm
static const float YAW_THRESH     = 0.035f; // ~2 deg in radians
static const float HEALTH_THRESH  = 1.0f;

// velocity tier thresholds (m/s) — tune against live stalker configs
static const float VEL_WALK  = 0.5f;
static const float VEL_RUN   = 2.5f;
static const float VEL_SPRINT = 4.5f;

// ── FLAGS byte derivation ─────────────────────────────────────────────────────

namespace {

static u8 derive_velocity_tier(float v)
{
    if (v < VEL_WALK)   return 0; // idle / stand
    if (v < VEL_RUN)    return 1; // walk
    if (v < VEL_SPRINT) return 2; // run
    return 3;                      // sprint
}

// Map current monster animation to an idle action code (packed into vtier upper bits).
static u8 derive_monster_idle_action(EMotionAnim anim)
{
    switch (anim) {
    case eAnimEat:             return MIA_EAT;
    case eAnimSleep:           return MIA_SLEEP;
    case eAnimSleepStanding:   return MIA_SLEEP_STANDING;
    case eAnimLieIdle:         return MIA_LIE_IDLE;
    case eAnimSitIdle:         return MIA_SIT_IDLE;
    case eAnimCheckCorpse:     return MIA_CHECK_CORPSE;
    case eAnimLookAround:      return MIA_LOOK_AROUND;
    case eAnimScared:          return MIA_SCARED;
    case eAnimDragCorpse:      return MIA_DRAG_CORPSE;
    default:                   return MIA_STAND_IDLE;
    }
}

// Animation-based tier for monsters.  The current animation enum is the visual
// ground truth on the host — used as the primary tier source for ALL monsters,
// with physics velocity as fallback for sliding-while-idle only.
static u8 derive_vtier_from_anim(EMotionAnim anim)
{
    switch (anim) {
    case eAnimRun:
    case eAnimRunTurnLeft:
    case eAnimRunTurnRight:
    case eAnimRunDamaged:
    case eAnimAttackOnRunLeft:
    case eAnimAttackOnRunRight:
        return 2;
    case eAnimWalkFwd:
    case eAnimWalkBkwd:
    case eAnimWalkTurnLeft:
    case eAnimWalkTurnRight:
    case eAnimWalkDamaged:
    case eAnimSteal:
        return 1;
    default:
        return 0;
    }
}

static u8 derive_flags_stalker(CAI_Stalker* s)
{
    u8 flags = 0;

    // Strapped bit: computed first and preserved across the scripted short-circuit.
    // Peer needs this even for scripted NPCs so the torso animation selector picks
    // no_object_animation (weapon on back + idle gestures) vs weapon_animation.
    if (auto* w = smart_cast<CWeapon*>(s->inventory().ActiveItem()))
    {
        if (w->strapped_mode())
            flags |= FLAG_STRAPPED;
        // Firing bit: check IsWorking() on the active weapon.
        // This runs even for scripted NPCs — a scripted NPC can still fire.
        if (w->IsWorking())
            flags |= FLAG_FIRING;
        if (w->GetState() == CWeapon::eReload)
            flags |= FLAG_RELOAD;
    }

    // Script-driven poses (campfire sit, rest, scripted gestures) run as an animation
    // that overrides body_state() visually but leaves the underlying flag at whatever
    // the pose expects, often Crouch.  Peers can't replay the script anim, so shipping
    // the raw flags would make the mirror render a bare crouch-idle (= "squat").
    // Return just the strapped+firing bits → peer shows plain stand-idle, visually acceptable.
    // NOTE: animation_movement_controlled() is NOT gated here — walking NPCs use the
    // animation movement controller normally; their body/mental state IS the visual truth.
    if (s->bfScriptAnimation())
        return flags;

    if (s->movement().body_state() == MonsterSpace::eBodyStateCrouch)
        flags |= FLAG_CROUCH;
    switch (s->movement().mental_state()) {
        case MonsterSpace::eMentalStateDanger: flags |= FLAG_MENTAL_LO; break;
        case MonsterSpace::eMentalStatePanic:  flags |= FLAG_MENTAL_HI; break;
        default: break; // eMentalStateFree → 00
    }
    float v = 0.f;
    if (auto* phys = s->character_physics_support())
        if (auto* mc = phys->movement())
            v = mc->GetVelocityActual();
    u8 tier = derive_velocity_tier(v);
    if (tier == 2) flags |= FLAG_RUN;
    if (tier == 3) flags |= FLAG_SPRINT;
    return flags;
}

static u8 derive_flags_monster(CBaseMonster* m)
{
    u8 flags = 0;
    float v = 0.f;
    if (auto* phys = m->character_physics_support())
        if (auto* mc = phys->movement())
            v = mc->GetXZVelocityActual();
    u8 phys_tier = derive_velocity_tier(v);
    u8 anim_tier = derive_vtier_from_anim(m->anim().GetCurAnim());
    u8 tier = (anim_tier > phys_tier) ? anim_tier : phys_tier;
    if (tier == 2) flags |= FLAG_RUN;
    if (tier == 3) flags |= FLAG_SPRINT;

    // --- Action state (hooked from CControl_Manager::activate/deactivate) ---
    const u8 act = m->xrr_action;
    if (act == ControlCom::eControlJump)
    {
        flags |= FLAG_MONSTER_JUMP;
        auto* jc = m->com_man().get_jump_control();
        if (jc && jc->is_in_ground_state())
            flags |= FLAG_MONSTER_JUMP_GROUND;
    }
    else if (act == ControlCom::eControlMeleeJump)
        flags |= FLAG_MONSTER_MELEE;

    // Regular melee (ACT_ATTACK, not a 3rd-level control) — keep old detection
    if (!(flags & (FLAG_MONSTER_JUMP | FLAG_MONSTER_MELEE)))
    {
        EMotionAnim cur = m->anim().GetCurAnim();
        if (m->anim().is_attacking()
            || cur == eAnimAttack
            || cur == eAnimAttackRun
            || cur == eAnimAttackFromBack
            || cur == eAnimAttackOnRunLeft
            || cur == eAnimAttackOnRunRight)
            flags |= FLAG_MONSTER_MELEE;
    }

    // --- Turns (hooked from CBaseMonster::SetTurnAnimation) ---
    if (m->xrr_turn == 1)      flags |= FLAG_MONSTER_TURN_LEFT;
    else if (m->xrr_turn == 2) flags |= FLAG_MONSTER_TURN_RIGHT;

    if (auto* bs = smart_cast<CAI_Bloodsucker*>(m))
    {
        auto vis = bs->get_visibility_state();
        if (vis == CAI_Bloodsucker::partial_visibility)
            flags |= FLAG_MONSTER_VIS_PARTIAL;
        else if (vis == CAI_Bloodsucker::no_visibility)
            flags |= FLAG_MONSTER_VIS_NONE;
    }

    return flags;
}

static u8 derive_monster_ability(CBaseMonster* m)
{
    // Hook-set abilities (gravi, psy hit, vampire) take priority.
    if (m->xrr_ability != MA_NONE)
        return m->xrr_ability;

    // Active 3rd-level controls that need distinct animations on peer.
    const u8 act = m->xrr_action;
    if (act == ControlCom::eControlRunAttack)
        return MA_RUN_ATTACK;
    if (act == ControlCom::eControlRotationJump)
        return m->xrr_rotation_right ? MA_ROTATION_JUMP_R : MA_ROTATION_JUMP_L;
    if (act == ControlCom::eControlThreaten)
        return MA_GIGANT_STOMP;

    // Inspectable abilities detected by polling.
    if (auto* burer = smart_cast<CBurer*>(m))
    {
        if (burer->m_shield_active)
            return MA_BURER_SHIELD;
        if (burer->CTelekinesis::is_active() && burer->CTelekinesis::get_objects_count() > 0)
            return MA_BURER_TELE;
    }
    if (auto* aa = m->get_anti_aim())
    {
        if (aa->is_active())
            return MA_BURER_ANTIAIM;
    }
    if (m->anim().GetCurAnim() == eAnimThreaten)
        return MA_CHIMERA_THREATEN;
    if (auto* polter = smart_cast<CPoltergeist*>(m))
    {
        if (polter->CTelekinesis::is_active() && polter->CTelekinesis::get_objects_count() > 0)
            return MA_POLTER_TELE;
    }

    return MA_NONE;
}

static u8 derive_slot_stalker(CAI_Stalker* s)
{
    return static_cast<u8>(s->inventory().GetActiveSlot() & 0xFF);
}

// -----------------------------------------------------------------------------
// Helper: Trace NPC state changes for debugging
// -----------------------------------------------------------------------------
static void trace_npc_state(CAI_Stalker* s, u32 host_id, u32 tick, u8 flags,
                             u8 slot, float velocity, u32 planner_state)
{
    if (!XRR_TRACE_NPC_NAME || !XRR_TRACE_NPC_NAME[0]) return;

    const char* cname = static_cast<CInventoryOwner*>(s)->Name();
    if (!cname || !std::strstr(cname, XRR_TRACE_NPC_NAME)) return;

    CWeapon* w = smart_cast<CWeapon*>(s->inventory().ActiveItem());
    const bool strapped_host = w ? w->strapped_mode() : false;
    const bool can_strap     = w ? w->can_be_strapped() : false;
    const u32  planner_st    = s->CObjectHandler::planner().current_action_state_id();

    static u32 s_last_trace_tick  = 0;
    static u8  s_last_flags       = 0xFF;
    static int s_last_mental      = -1;
    static u32 s_last_planner     = u32(-1);

    const int  cur_mental = (int)s->movement().mental_state();
    const bool changed = (flags != s_last_flags)
                      || (cur_mental != s_last_mental)
                      || (planner_st != s_last_planner);

    if (changed || (tick - s_last_trace_tick >= HEARTBEAT_TICKS))
    {
        s_last_trace_tick  = tick;
        s_last_flags       = flags;
        s_last_mental      = cur_mental;
        s_last_planner     = planner_st;
        Msg("[xrRazom][AI-trace][HOST %s id=%u t=%u] scripted=%d anim_ctrl=%d "
            "body=%d mental=%d move=%d slot=%u vel=%.2f vtier=%u strap=%d "
            "can_strap=%d planner=%u -> flags=0x%02x%s",
            cname, host_id, tick,
            (int)s->bfScriptAnimation(),
            (int)s->animation_movement_controlled(),
            (int)s->movement().body_state(),
            cur_mental,
            (int)s->movement().movement_type(),
            (unsigned)slot, velocity,
            (unsigned)derive_velocity_tier(velocity),
            (int)strapped_host, (int)can_strap,
            (unsigned)planner_st,
            (unsigned)flags,
            changed ? " CHG" : "");
    }
}

} // namespace

// ── State extraction ──────────────────────────────────────────────────────────

struct AiEntityState
{
    Fvector pos          { 0.f, 0.f, 0.f };
    float   body_yaw     { 0.f };
    float   torso_yaw    { 0.f };
    float   torso_pitch  { 0.f };
    float   health       { 0.f };
    float   velocity     { 0.f };
    u8      flags        { 0 };
    u8      slot         { 0xFF };
    u8      vtier        { 0 };
    u8      planner_state{ u8(-1) };
    u8      weapon_state { 0 };
    u8      weapon_substate{ 0 };
    pcstr   weapon_section{ "" };
    bool    scripted     { false };
    bool    invulnerable { false };
};

static void extract_stalker_state(CAI_Stalker* s, AiEntityState& out, u32 host_id, u32 tick)
{
    out.scripted = s->bfScriptAnimation() || s->animation_movement_controlled();
    out.flags    = derive_flags_stalker(s);
    out.slot     = derive_slot_stalker(s);

    // Weapon section for delta detection
    PIItem aw = s->inventory().ActiveItem();
    out.weapon_section = aw ? aw->object().cNameSect().c_str() : "";

    // Weapon state machine
    if (CWeapon* w = smart_cast<CWeapon*>(aw))
    {
        out.weapon_state    = static_cast<u8>(w->GetState() & 0xFF);
        out.weapon_substate = static_cast<u8>(w->GetReloadState() & 0xFF);
    }

    // Planner state (suppressed for scripted NPCs)
    if (!out.scripted)
        out.planner_state = static_cast<u8>(
            s->CObjectHandler::planner().current_action_state_id() & 0xFF);

    // Velocity (suppressed for scripted NPCs)
    if (!out.scripted)
    {
        if (auto* phys = s->character_physics_support())
            if (auto* mc = phys->movement())
                out.velocity = mc->GetVelocityActual();
    }

    out.body_yaw    = s->movement().m_body.current.yaw;
    // Aim direction lives on m_head — sight().Exec_Look smooths it toward the
    // target. Reading from m_body would always give body-aligned yaw and ~0
    // pitch, so mirrors looked dead-ahead even when the local NPC was aiming
    // up/down at an elevated target. Receiver applies these to m_head as well
    // (ai_stalker.cpp:1087-1090).
    out.torso_yaw   = s->movement().m_head.current.yaw;
    out.torso_pitch = s->movement().m_head.current.pitch;

    // vtier derived from movement_type(), NOT from physics velocity.
    // Walking stalkers activate animation_movement_controlled() which was
    // suppressing velocity above, causing vtier=0 (Stand) for all walking NPCs.
    // movement_type() is the authoritative locomotion state on the host.
    if (!s->bfScriptAnimation())
    {
        switch (s->movement().movement_type())
        {
        case MonsterSpace::eMovementTypeWalk: out.vtier = 1; break;
        case MonsterSpace::eMovementTypeRun:  out.vtier = 2; break;
        default:                              out.vtier = 0; break;
        }
    }
    // else scripted: vtier stays 0 (peer shows idle, can't replay script anim)

    // Debug trace
    trace_npc_state(s, host_id, tick, out.flags, out.slot, out.velocity,
                    s->CObjectHandler::planner().current_action_state_id());
}

// Downward tier hysteresis for monsters: steps down one tier at a time after a
// hold period, so walk is visible during deceleration.  Brief dips (<267ms) during
// turns are filtered.  Upward transitions are instant.
static const u32 MONSTER_TIER_DOWN_HOLD = 8; // ticks at 30 Hz ≈ 267 ms per step

struct MonsterTierState { u8 sent_tier; u32 hold; };
static xr_hash_map<u16, MonsterTierState> s_monster_tier;

static void extract_monster_state(CBaseMonster* m, AiEntityState& out)
{
    out.flags = derive_flags_monster(m);
    out.slot  = derive_monster_ability(m);
    if (auto* phys = m->character_physics_support())
        if (auto* mc = phys->movement())
            out.velocity = mc->GetXZVelocityActual();

    u8 phys_tier = derive_velocity_tier(out.velocity);
    u8 anim_tier = derive_vtier_from_anim(m->anim().GetCurAnim());
    // Animation-first: the current animation is the visual ground truth on the
    // host, so let it drive the tier whenever it reports locomotion.  Physics
    // serves as fallback for sliding-while-idle (tier 0) only.  This matches
    // the behaviour invisible bloodsuckers get accidentally (physics = 0) and
    // eliminates run→walk tier drops caused by physics decelerating faster
    // than the animation transitions.
    u8 raw_tier  = (anim_tier > 0) ? anim_tier : phys_tier;
    auto& ts = s_monster_tier[m->ID()];

    if (raw_tier >= ts.sent_tier)
    {
        ts.sent_tier = raw_tier;
        ts.hold      = 0;
    }
    else if (++ts.hold >= MONSTER_TIER_DOWN_HOLD)
    {
        ts.sent_tier--;
        ts.hold = 0;
    }

    out.vtier = ts.sent_tier;

    // Pack idle action into bits 2-5 when monster is stationary.
    if (ts.sent_tier == 0)
    {
        u8 idle = derive_monster_idle_action(m->anim().GetCurAnim());
        out.vtier |= (idle & VTIER_MONSTER_IDLE_MASK) << VTIER_MONSTER_IDLE_SHIFT;
    }
}

void XrrAiBroadcast::reset()
{
    m_sent.clear();
    m_tick  = 0;
    m_accum = 0;
    m_npc_count = 0;
    m_player_positions.clear();
    m_cursor = 0;
    s_monster_tier.clear();
}

void XrrAiBroadcast::prune_entity(u32 host_id)
{
    m_sent.erase(host_id);
    s_monster_tier.erase(static_cast<u16>(host_id));
}

void XrrAiBroadcast::collect_player_positions(XrrNetManager* mgr)
{
    m_player_positions.clear();
    CObject* actor = Level().CurrentEntity();
    if (actor)
        m_player_positions.push_back(actor->Position());
    for (u32 hid : mgr->player_dummy_host_ids())
    {
        CObject* dummy = Level().Objects.net_Find(static_cast<u16>(hid));
        if (dummy)
            m_player_positions.push_back(dummy->Position());
    }
}

float XrrAiBroadcast::dist_sq_to_nearest_player(const Fvector& pos) const
{
    float best = FLT_MAX;
    for (const Fvector& pp : m_player_positions)
    {
        float d = pp.distance_to_sqr(pos);
        if (d < best) best = d;
    }
    return best;
}

u32 XrrAiBroadcast::skip_interval_for_dist_sq(float dist_sq)
{
    if (dist_sq <= XRR_BAND_NEAR_SQ)  return XRR_SKIP_NEAR;
    if (dist_sq <= XRR_BAND_MID_SQ)   return XRR_SKIP_MID;
    if (dist_sq <= XRR_BAND_FAR_SQ)   return XRR_SKIP_FAR;
    return XRR_SKIP_VERY_FAR;
}

// ── Delta mask computation ────────────────────────────────────────────────────

static u16 compute_delta_mask(const AiEntityState& cur, const AiSentState& prev,
                                bool is_new, bool is_stalker)
{
    u16 mask = 0;

    if (is_new || cur.vtier > 0 || cur.pos.distance_to(prev.pos) > POS_THRESH)
        mask |= AI_POS;

    // Pair AI_YAW/AI_AIM with AI_POS
    if (mask & AI_POS)
        mask |= AI_YAW | AI_AIM;

    if (is_new || std::fabsf(cur.body_yaw - prev.body_yaw) > YAW_THRESH)
        mask |= AI_YAW;
    if (is_new || std::fabsf(cur.torso_yaw - prev.torso_yaw) > YAW_THRESH
              || std::fabsf(cur.torso_pitch - prev.torso_pitch) > YAW_THRESH)
        mask |= AI_AIM;
    if (is_new || std::fabsf(cur.health - prev.health) > HEALTH_THRESH)
        mask |= AI_HEALTH;
    if (is_new || cur.flags != prev.flags || cur.slot != prev.slot || cur.vtier != prev.velocity_tier)
        mask |= AI_FLAGS;
    // Piggyback AI_FLAGS on every position send for moving NPCs so newly-joined
    // peers receive the current vtier without waiting for a 0→N transition.
    if ((mask & AI_POS) && cur.vtier > 0)
        mask |= AI_FLAGS;
    u8 cur_invuln = cur.invulnerable ? 1u : 0u;
    if (is_new || cur_invuln != prev.invulnerable)
        mask |= AI_INVULN;
    if (is_stalker && (is_new || cur.planner_state != prev.planner_state))
        mask |= AI_PLANNER_STATE;
    if (is_stalker && (is_new || cur.weapon_state != prev.weapon_state
                     || cur.weapon_substate != prev.weapon_substate))
        mask |= AI_WEAPON_STATE;

    return mask;
}

// ── Wire serialization ─────────────────────────────────────────────────────────

static void write_state_wire(XrrWriter& w, u32 host_id, u16 mask, const AiEntityState& cur)
{
    w.w_u32(host_id);
    w.w_u16(mask);

    if (mask & AI_POS)
    {
        w.w_f32(cur.pos.x);
        w.w_f32(cur.pos.y);
        w.w_f32(cur.pos.z);
    }
    if (mask & AI_YAW)
        w.w_f32(cur.body_yaw);
    if (mask & AI_AIM)
    {
        w.w_f32(cur.torso_yaw);
        w.w_f32(cur.torso_pitch);
    }
    if (mask & AI_HEALTH)
        w.w_f32(cur.health);
    if (mask & AI_FLAGS)
    {
        w.w_u8(cur.flags);
        w.w_u8(cur.slot);
        w.w_u8(cur.vtier);
    }
    if (mask & AI_PLANNER_STATE)
        w.w_u8(cur.planner_state);
    if (mask & AI_WEAPON_STATE)
    {
        w.w_u8(cur.weapon_state);
        w.w_u8(cur.weapon_substate);
    }
    if (mask & AI_INVULN)
        w.w_u8(cur.invulnerable ? 1u : 0u);
}

// ── Cache update ──────────────────────────────────────────────────────────────

static void update_cache(AiSentState& prev, const AiEntityState& cur, u32 tick)
{
    prev.pos            = cur.pos;
    prev.body_yaw       = cur.body_yaw;
    prev.torso_yaw      = cur.torso_yaw;
    prev.torso_pitch    = cur.torso_pitch;
    prev.health         = cur.health;
    prev.flags          = cur.flags;
    prev.slot           = cur.slot;
    prev.velocity_tier  = cur.vtier;
    prev.last_sent_tick = tick;
    prev.planner_state  = cur.planner_state;
    prev.weapon_state   = cur.weapon_state;
    prev.weapon_substate = cur.weapon_substate;
    prev.invulnerable   = cur.invulnerable ? 1u : 0u;
}

// ── Main entity write ─────────────────────────────────────────────────────────

u16 XrrAiBroadcast::write_entity(XrrWriter& w, u32 host_id,
                                 CCustomMonster* mon, bool is_stalker)
{
    // Skip player dummy NPCs — they have their own sync path (PLAYER_STATE messages)
    if (XrrNetManager::get() && XrrNetManager::get()->is_player_dummy(host_id))
        return 0;
    if (mon && std::strncmp(mon->cNameSect().c_str(), "stalker_xrr_proxy", 17) == 0)
        return 0;

    // Extract current state
    AiEntityState cur;
    cur.health       = mon->GetfHealth();
    cur.invulnerable = mon->invulnerable() != 0;
    cur.pos          = mon->Position();

    if (is_stalker)
    {
        CAI_Stalker* s = static_cast<CAI_Stalker*>(mon);
        extract_stalker_state(s, cur, host_id, m_tick);
    }
    else
    {
        CBaseMonster* bm = smart_cast<CBaseMonster*>(mon);
        if (bm)
            extract_monster_state(bm, cur);

        // Read heading from XFORM directly (safe — no sub-system dependency).
        // getHPB returns h = -yaw; negate to get the value rotateY() expects.
        {
            float h, p, b;
            mon->XFORM().getHPB(h, p, b);
            cur.body_yaw    = -h;
            cur.torso_yaw   = cur.body_yaw;
            cur.torso_pitch = 0.f;
        }

        if (XRR_TRACE_MONSTER_LOCO && bm)
        {
            const bool has_atk  = (cur.flags & FLAG_MONSTER_MELEE) != 0;
            const bool has_jump = (cur.flags & FLAG_MONSTER_JUMP)  != 0;
            const u8   act      = bm->xrr_action;
            const u8   trn      = bm->xrr_turn;
            static u32 s_mon_trace_tick = 0;
            static u32 s_mon_trace_id   = 0;
            if (has_atk || has_jump || act != 0
                || m_tick - s_mon_trace_tick >= 30 || host_id != s_mon_trace_id)
            {
                s_mon_trace_tick = m_tick;
                s_mon_trace_id   = host_id;
                Msg("[xrRazom][monster-bcast] id=%u vel=%.2f vtier=%u flags=0x%02x act=%u trn=%u anim=%d",
                    host_id, cur.velocity, (unsigned)cur.vtier, (unsigned)cur.flags,
                    (unsigned)act, (unsigned)trn, (int)bm->anim().GetCurAnim());
            }
        }
    }

    // Find or create cache entry
    auto it = m_sent.find(host_id);
    const bool is_new = (it == m_sent.end());
    if (is_new)
        it = m_sent.emplace(host_id, AiSentState{}).first;
    AiSentState& prev = it->second;

    if (is_stalker && is_new)
        prev.last_weapon_section = cur.weapon_section;

    // Compute delta mask
    u16 mask = compute_delta_mask(cur, prev, is_new, is_stalker);

    // Heartbeat for idle NPCs
    if (mask == 0)
    {
        if (m_tick - prev.last_sent_tick < HEARTBEAT_TICKS)
            return 0;
        mask = AI_POS | AI_YAW | AI_AIM | AI_HEALTH | AI_FLAGS;
        if (is_stalker) mask |= AI_PLANNER_STATE;
    }

    // Write to wire
    write_state_wire(w, host_id, mask, cur);

    // Update cache
    update_cache(prev, cur, m_tick);

    return mask;
}

// ── Tick rate selection ───────────────────────────────────────────────────────

u32 XrrAiBroadcast::target_period_ms(u32 npc_count, u32 peer_count) const
{
    u32 load = npc_count * peer_count;
    if (load > 600) return 66;  // ~15 Hz — extreme load
    if (load > 300) return 33;  // ~30 Hz — heavy load
    return 0;                    // every host frame — NEAR band at host FPS
}

// ── Main tick ─────────────────────────────────────────────────────────────────

void XrrAiBroadcast::on_host_tick(u32 dt_ms, XrrNetManager* mgr)
{
    if (!g_pGameLevel) return;
    if (!mgr->has_active_peers()) return;

    const u32 peer_count = static_cast<u32>(mgr->get_player_manager()->peers().size());
    if (peer_count == 0) return;

    m_accum += dt_ms;
    const u32 period = target_period_ms(m_npc_count, peer_count);
    if (m_accum < period) return;
    m_accum -= period;
    ++m_tick;

    collect_player_positions(mgr);

    // ── Scan: weapon changes + distance filter → eligible list ───────────

    struct NpcEntry { u32 host_id; CCustomMonster* mon; bool is_stalker; };
    xr_vector<NpcEntry> eligible;
    eligible.reserve(64);

    CObjectList& list = Level().Objects;
    const u32 n = list.o_count();
    u32 npc_count = 0;

    for (u32 i = 0; i < n; ++i)
    {
        CObject* obj = list.o_get_by_iterator(i);
        if (!obj || !obj->Local()) continue;
        if (mgr->is_player_dummy_local(static_cast<u16>(obj->ID()))) continue;

        CCustomMonster* mon = nullptr;
        bool is_stalker = false;

        if (CAI_Stalker* s = smart_cast<CAI_Stalker*>(obj))
        { mon = s; is_stalker = true; }
        else if (CBaseMonster* bm = smart_cast<CBaseMonster*>(obj))
        { mon = bm; }

        if (!mon || !mon->g_Alive() || mon->NET.empty()) continue;

        const u32 host_id = static_cast<u32>(obj->ID());
        ++npc_count;

        auto sent_it = m_sent.find(host_id);

        // Weapon change detection — runs every tick regardless of distance band.
        if (is_stalker)
        {
            PIItem aw = static_cast<CAI_Stalker*>(mon)->inventory().ActiveItem();
            pcstr cur_section = aw ? aw->object().cNameSect().c_str() : "";
            if (sent_it != m_sent.end()
                && xr_strcmp(cur_section, sent_it->second.last_weapon_section.c_str()) != 0)
            {
                u8 slot = derive_slot_stalker(static_cast<CAI_Stalker*>(mon));
                mgr->send_npc_weapon_change(host_id, cur_section, slot);
                sent_it->second.last_weapon_section = cur_section;
            }
        }

        // Distance-band skip: check if this NPC is due for update.
        const float dist_sq = dist_sq_to_nearest_player(mon->Position());
        const u32 skip = skip_interval_for_dist_sq(dist_sq);

        if (skip > 1 && sent_it != m_sent.end()
            && m_tick - sent_it->second.last_sent_tick < skip)
            continue;

        eligible.push_back({ host_id, mon, is_stalker });
    }

    m_npc_count = npc_count;
    if (eligible.empty()) return;

    // ── Amortized emit with round-robin cursor ───────────────────────────

    if (m_cursor >= eligible.size())
        m_cursor = 0;

    auto flush_chunk = [&](XrrWriter& w, u16 cnt) {
        if (cnt == 0) return;
        pstor_patch_u16(w.buf, 4, cnt);
        mgr->send_rpc_all_unreliable(XrrMsgType::ALIFE_NPC_STATE_BULK, w.buf);
    };

    XrrWriter w;
    w.w_u32(m_tick);
    w.w_u16(0);
    u16 count = 0;
    u32 emitted = 0;

    const u32 total = static_cast<u32>(eligible.size());
    for (u32 idx = 0; idx < total && emitted < XRR_AMORT_CAP; ++idx)
    {
        const u32 wrapped = (m_cursor + idx) % total;
        const NpcEntry& e = eligible[wrapped];

        if (w.buf.size() >= XRR_BULK_CHUNK_BYTES && count > 0)
        {
            flush_chunk(w, count);
            w = XrrWriter{};
            w.w_u32(m_tick);
            w.w_u16(0);
            count = 0;
        }

        u16 mask = write_entity(w, e.host_id, e.mon, e.is_stalker);
        if (mask != 0) ++count;
        ++emitted;
    }

    flush_chunk(w, count);
    m_cursor = (m_cursor + emitted) % total;
}
