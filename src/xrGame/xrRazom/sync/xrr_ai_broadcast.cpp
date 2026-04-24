#include "stdafx.h"
#include "pch_script.h"
#include "xrr_ai_broadcast.h"
#include "../net/xrr_net_manager.h"
#include "../net/xrr_net_rpc.h"
#include "../core/xrr_buf.h"
#include "xrr_pstor_serialize.h"  // pstor_patch_u16

#include "CustomMonster.h"
#include "ai/stalker/ai_stalker.h"
#include "stalker_animation_manager.h"
#include "stalker_animation_pair.h"
#include "stalker_movement_manager_smart_cover.h"
#include "ai/monsters/basemonster/base_monster.h"
#include "ai_monster_space.h"
#include "stalker_movement_manager_base.h"
#include "CharacterPhysicsSupport.h"
#include "PHMovementControl.h"
#include "Inventory.h"
#include "InventoryOwner.h"
#include "Weapon.h"
#include "xrServer.h"
#include "Level.h"
#include "object_handler_space.h"
#include "object_handler_planner.h"
#include <cstring>

// Focused AI-sync trace: log host-side derivation for ONE named NPC.
// Empty → disabled.  Set to the substring to match CInventoryOwner::Name().
// Throttled to one line per heartbeat (60 ticks ≈ 2 s) via AiSentState::last_sent_tick.
static const char* XRR_TRACE_NPC_NAME = "Fanatic";

// ── Constants ─────────────────────────────────────────────────────────────────

static const u32  HEARTBEAT_TICKS = 60;   // force full re-send every ~2 s at 30 Hz
static const float POS_THRESH     = 0.05f; // 5 cm
static const float YAW_THRESH     = 0.035f; // ~2 deg in radians
static const float HEALTH_THRESH  = 1.0f;

// velocity tier thresholds (m/s) — tune against live stalker configs
static const float VEL_WALK  = 0.5f;
static const float VEL_RUN   = 2.5f;
static const float VEL_SPRINT = 4.5f;

// ── FLAGS byte derivation ─────────────────────────────────────────────────────

namespace {

// body_state_flags layout (must match xrr_apply_npc_state_bulk in xrr_mirror_apply.cpp)
enum AiFlagBit : u8
{
    FLAG_CROUCH        = 0x01,
    FLAG_RUN           = 0x02,
    FLAG_SPRINT        = 0x04,
    // bits 0x08+0x10 encode mental_state as a 2-bit field:
    //   00 = Free, 01 = Danger, 10 = Panic  (11 unused)
    FLAG_MENTAL_LO     = 0x08,
    FLAG_MENTAL_HI     = 0x10,
    // Weapon visually slung on back (CWeapon::strapped_mode).
    // Independent of active slot: a calm stalker keeps slot=3 but flips strapped=true,
    // causing SelectAnimation to pick no_object_animation (idle gestures + weapon-on-back)
    // instead of weapon_animation (weapon-in-hand pose).
    FLAG_STRAPPED      = 0x20,
    // Host NPC is currently firing (active weapon IsWorking() == true)
    FLAG_FIRING        = 0x40,
    // 0x80 reserved
};

static u8 derive_velocity_tier(float v)
{
    if (v < VEL_WALK)   return 0; // idle / stand
    if (v < VEL_RUN)    return 1; // walk
    if (v < VEL_SPRINT) return 2; // run
    return 3;                      // sprint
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
    }

    // Script-driven poses (campfire sit, rest, scripted gestures) run as an animation
    // that overrides body_state() visually but leaves the underlying flag at whatever
    // the pose expects, often Crouch.  Peers can't replay the script anim, so shipping
    // the raw flags would make the mirror render a bare crouch-idle (= "squat").
    // Return just the strapped+firing bits → peer shows plain stand-idle, visually acceptable.
    if (s->bfScriptAnimation() || s->animation_movement_controlled())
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
            v = mc->GetVelocityActual();
    u8 tier = derive_velocity_tier(v);
    if (tier == 2) flags |= FLAG_RUN;
    if (tier == 3) flags |= FLAG_SPRINT;
    return flags;
}

static u8 derive_slot_stalker(CAI_Stalker* s)
{
    return static_cast<u8>(s->inventory().GetActiveSlot() & 0xFF);
}

} // namespace

// ── Delta-mask computation ────────────────────────────────────────────────────

u16 XrrAiBroadcast::write_entity(XrrWriter& w, u32 host_id,
                                 CCustomMonster* mon, bool is_stalker)
{
    // Position is always read live; orientation from movement manager for stalkers
    // so we never broadcast the stale values that shedule_Update pushes every 100-250 ms.
    const float   health    = mon->GetfHealth();
    const bool    alive     = mon->g_Alive() != 0;
    const Fvector live_pos  = mon->Position();

    float body_yaw    = 0.f;
    float torso_yaw   = 0.f;
    float torso_pitch = 0.f;
    float velocity    = 0.f;
    u8    flags       = 0;
    u8    slot        = 0xFF;
    u8    vtier            = 0;
    u8    planner_state_cur = u8(-1);
    u8    weapon_state_cur  = 0;   // CWeapon::EWeaponStates
    u8    weapon_substate_cur = 0; // CWeapon::EWeaponSubStates (reload phases)
    pcstr cur_section      = "";  // weapon section for delta detection (stalkers only)
    if (is_stalker)
    {
        CAI_Stalker* s = static_cast<CAI_Stalker*>(mon);
        const bool scripted = s->bfScriptAnimation() || s->animation_movement_controlled();
        flags  = derive_flags_stalker(s);
        slot   = derive_slot_stalker(s);
        // Derive current weapon section for weapon-change delta detection.
        PIItem aw = s->inventory().ActiveItem();
        cur_section = aw ? aw->object().cNameSect().c_str() : "";
        // Weapon state — drives reload/show/hide animations (not planner-driven).
        // Reload is a weapon state machine, not an ObjectHandler planner action.
        CWeapon* w = smart_cast<CWeapon*>(aw);
        if (w)
        {
            weapon_state_cur = static_cast<u8>(w->GetState() & 0xFF);
            weapon_substate_cur = static_cast<u8>(w->GetReloadState() & 0xFF);
        }
        // Planner action state — drives Layer 2 torso animations (draw, holster, aim, fire).
        // current_action_state_id() returns (current_action_id & 0xffff); eWorldOperatorDummy
        // (u32(-1) = 0xffffffff → & 0xffff = 0xffff → & 0xff = 0xff = u8(-1)) is treated as
        // "no active action" on the peer and falls through to the Layer 1 base-pose path.
        // Suppressed for scripted NPCs: the planner keeps running during scripted poses but
        // the peer can't replay the script anim anyway, so mixing Layer 2 state with it
        // would produce conflicting poses (e.g. scripted campfire sit + draw animation).
        if (!scripted)
            planner_state_cur = static_cast<u8>(
                s->CObjectHandler::planner().current_action_state_id() & 0xFF);
        // Scripted NPCs: leave velocity=0 so vtier=0 (idle), matching the
        // neutral flags from derive_flags_stalker() — peer renders plain stand-idle.
        if (!scripted)
        {
            if (auto* phys = s->character_physics_support())
                if (auto* mc = phys->movement())
                    velocity = mc->GetVelocityActual();
        }
        body_yaw    = s->movement().m_body.current.yaw;
        torso_yaw   = s->movement().m_body.current.yaw;
        torso_pitch = s->movement().m_body.current.pitch;

        // Focused AI-sync trace: named-NPC end-to-end diagnostic.
        // Logs each state CHANGE (plus periodic heartbeat) so the delay between
        // host mental-state flips and peer reception is visible on the timeline.
        // planner= is the ObjectHandler action state — the key Layer-2 signal:
        //   4 = eWorldOperatorStrapping    (playing holster-weapon animation on host)
        //   5 = eWorldOperatorStrapping2Idle
        //   6 = eWorldOperatorUnstrapping  (playing draw-weapon animation on host)
        //   7 = eWorldOperatorUnstrapping2Idle
        //   8 = eWorldOperatorStrapped     (idle, weapon on back)
        //   9 = eWorldOperatorIdle         (weapon in hand, nothing special)
        //  10 = eWorldOperatorAim1
        // See object_handler_space.h and docs/ai_sync_design.md §13.
        if (XRR_TRACE_NPC_NAME && XRR_TRACE_NPC_NAME[0])
        {
            const char* cname = static_cast<CInventoryOwner*>(s)->Name();
            if (cname && std::strstr(cname, XRR_TRACE_NPC_NAME))
            {
                CWeapon* w = smart_cast<CWeapon*>(s->inventory().ActiveItem());
                const bool strapped_host = w ? w->strapped_mode() : false;
                const bool can_strap     = w ? w->can_be_strapped() : false;
                const u32  planner_state = s->CObjectHandler::planner().current_action_state_id();
                static u32 s_last_trace_tick  = 0;
                static u8  s_last_flags       = 0xFF;
                static int s_last_mental      = -1;
                static u32 s_last_planner     = u32(-1);
                const int  cur_mental = (int)s->movement().mental_state();
                const bool changed = (flags != s_last_flags)
                                  || (cur_mental != s_last_mental)
                                  || (planner_state != s_last_planner);
                if (changed || (m_tick - s_last_trace_tick >= HEARTBEAT_TICKS))
                {
                    s_last_trace_tick  = m_tick;
                    s_last_flags       = flags;
                    s_last_mental      = cur_mental;
                    s_last_planner     = planner_state;
                    Msg("[xrRazom][AI-trace][HOST %s id=%u t=%u] scripted=%d anim_ctrl=%d "
                        "body=%d mental=%d move=%d slot=%u vel=%.2f vtier=%u strap=%d "
                        "can_strap=%d planner=%u -> flags=0x%02x%s",
                        cname, host_id, m_tick,
                        (int)s->bfScriptAnimation(),
                        (int)s->animation_movement_controlled(),
                        (int)s->movement().body_state(),
                        cur_mental,
                        (int)s->movement().movement_type(),
                        (unsigned)slot, velocity,
                        (unsigned)derive_velocity_tier(velocity),
                        (int)strapped_host, (int)can_strap,
                        (unsigned)planner_state,
                        (unsigned)flags,
                        changed ? " CHG" : "");
                }
            }
        }
    }
    else
    {
        CBaseMonster* bm = smart_cast<CBaseMonster*>(mon);
        if (bm)
        {
            flags = derive_flags_monster(bm);
            if (auto* phys = bm->character_physics_support())
                if (auto* mc = phys->movement())
                    velocity = mc->GetVelocityActual();
        }
        // Monsters: no m_body equivalent — fall back to last NET entry for orientation.
        if (!mon->NET.empty())
        {
            body_yaw    = mon->NET.back().o_model;
            torso_yaw   = mon->NET.back().o_torso.yaw;
            torso_pitch = mon->NET.back().o_torso.pitch;
        }
    }
    vtier = derive_velocity_tier(velocity);

    // Find / create cache entry
    auto it = m_sent.find(host_id);
    const bool is_new = (it == m_sent.end());
    if (is_new)
        it = m_sent.emplace(host_id, AiSentState{}).first;
    AiSentState& prev = it->second;

    // Weapon section change detection (stalkers only) — send separate WEAPON_CHANGE message.
    // For new entities, we just cache the section; the spawn-time ALIFE_ONLINE_BULK message
    // already carries weapon_section/active_slot, so no separate WEAPON_CHANGE is needed.
    if (is_stalker)
    {
        if (is_new)
        {
            prev.last_weapon_section = cur_section;
        }
        else if (xr_strcmp(cur_section, prev.last_weapon_section.c_str()) != 0)
        {
            // Weapon section changed since last tick → notify peers
            XrrNetManager::get()->send_npc_weapon_change(host_id, cur_section, slot);
            prev.last_weapon_section = cur_section;
        }
    }

    // Compute delta mask
    u16 mask = 0;
    if (is_new || live_pos.distance_to(prev.pos) > POS_THRESH)
        mask |= AI_POS;

    // Pair AI_YAW/AI_AIM with AI_POS: a moving NPC whose yaw drift stays below
    // YAW_THRESH every tick (gentle patrol curves) would otherwise never re-emit
    // yaw — peer would render the NPC sliding at a stale angle.  +8 B/tick.
    if (mask & AI_POS)
        mask |= AI_YAW | AI_AIM;

    if (is_new || std::fabsf(body_yaw - prev.body_yaw) > YAW_THRESH)
        mask |= AI_YAW;
    if (is_new || std::fabsf(torso_yaw - prev.torso_yaw) > YAW_THRESH
              || std::fabsf(torso_pitch - prev.torso_pitch) > YAW_THRESH)
        mask |= AI_AIM;
    if (is_new || std::fabsf(health - prev.health) > HEALTH_THRESH)
        mask |= AI_HEALTH;
    if (is_new || flags != prev.flags || slot != prev.slot || vtier != prev.velocity_tier)
        mask |= AI_FLAGS;
    if (!alive && prev.alive)
        mask |= AI_DEAD;
    if (is_stalker && (is_new || planner_state_cur != prev.planner_state))
        mask |= AI_PLANNER_STATE;
    // Weapon state sync (reload, show, hide animations)
    if (is_stalker && (is_new || weapon_state_cur != prev.weapon_state
                     || weapon_substate_cur != prev.weapon_substate))
        mask |= AI_WEAPON_STATE;

    // Full-state heartbeat (not just POS): recovers from (a) dropped initial
    // broadcasts — mirror might be unregistered when our first packet arrives,
    // RPC handler drops those at xrr_net_rpc.cpp:554-555; and (b) single-field
    // loss on idle NPCs that never trip per-field deltas.  ~35 B / idle NPC / 2 s.
    // NOTE: AI_WEAPON_STATE is excluded from heartbeat - it has its own delta
    // detection and resending it would cause reload animations to loop.
    if (mask == 0)
    {
        if (m_tick - prev.last_sent_tick < HEARTBEAT_TICKS)
            return 0; // nothing to send
        mask = AI_POS | AI_YAW | AI_AIM | AI_HEALTH | AI_FLAGS;
        if (is_stalker) mask |= AI_PLANNER_STATE;
    }

    // Write wire entry
    w.w_u32(host_id);
    w.w_u16(mask);
    if (mask & AI_POS)
    {
        w.w_f32(live_pos.x);
        w.w_f32(live_pos.y);
        w.w_f32(live_pos.z);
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
    if (mask & AI_PLANNER_STATE)
        w.w_u8(planner_state_cur);
    if (mask & AI_WEAPON_STATE)
    {
        w.w_u8(weapon_state_cur);
        w.w_u8(weapon_substate_cur);
    }

    // Update cache
    prev.pos          = live_pos;
    prev.body_yaw     = body_yaw;
    prev.torso_yaw    = torso_yaw;
    prev.torso_pitch  = torso_pitch;
    prev.health       = health;
    prev.flags        = flags;
    prev.slot         = slot;
    prev.velocity_tier = vtier;
    prev.alive        = alive ? 1u : 0u;
    prev.last_sent_tick = m_tick;
    prev.planner_state = planner_state_cur;
    prev.weapon_state = weapon_state_cur;
    prev.weapon_substate = weapon_substate_cur;

    return mask;
}

// ── Tick rate selection ───────────────────────────────────────────────────────

u32 XrrAiBroadcast::target_period_ms(u32 npc_count, u32 peer_count) const
{
    u32 load = npc_count * peer_count;
    if (load > 600) return 66;  // ~15 Hz
    if (load > 300) return 50;  // ~20 Hz
    return 33;                   // ~30 Hz
}

// ── Main tick ─────────────────────────────────────────────────────────────────

void XrrAiBroadcast::on_host_tick(u32 dt_ms, XrrNetManager* mgr)
{
    if (!g_pGameLevel) return;  // main-menu path: level already torn down
    if (!mgr->has_active_peers()) return;

    const u32 peer_count = static_cast<u32>(mgr->get_player_manager()->peers().size());
    if (peer_count == 0) return;

    // Iterate server entities to count live NPCs for period selection.
    xrServer* srv = Level().Server;
    if (!srv) return;

    // Count living online NPCs for degradation check (cheap, just size lookup)
    u32 npc_count = 0;
    const u32 ent_count = srv->GetEntitiesNum();
    for (u32 idx = 0; idx < ent_count; ++idx)
    {
        CSE_Abstract* se = srv->GetEntity(idx);
        if (!se) continue;
        CObject* obj = Level().Objects.net_Find(se->ID);
        if (!obj) continue;
        if (!obj->Local()) continue;
        if (smart_cast<CAI_Stalker*>(obj) || smart_cast<CBaseMonster*>(obj))
            ++npc_count;
    }

    m_accum += dt_ms;
    const u32 period = target_period_ms(npc_count, peer_count);
    if (m_accum < period) return;
    m_accum -= period;
    ++m_tick;

    // Build ALIFE_NPC_STATE_BULK packet(s), chunked to stay under GNS MTU.
    // Each chunk is a complete message with its own tick+count header.
    auto flush_chunk = [&](XrrWriter& w, u16 cnt) {
        if (cnt == 0) return;
        pstor_patch_u16(w.buf, 4, cnt);
        Msg("[xrRazom][AI-bulk] chunk sent count=%u size=%u", cnt, (u32)w.buf.size());
        mgr->send_rpc_all_unreliable(XrrMsgType::ALIFE_NPC_STATE_BULK, w.buf);
    };

    XrrWriter w;
    w.w_u32(m_tick);       // server_tick
    w.w_u16(0);            // count placeholder — patched on flush
    u16 count = 0;

    for (u32 idx = 0; idx < ent_count; ++idx)
    {
        CSE_Abstract* se = srv->GetEntity(idx);
        if (!se) continue;

        CObject* obj = Level().Objects.net_Find(se->ID);
        if (!obj || !obj->Local()) continue;

        CCustomMonster* mon = nullptr;
        bool is_stalker     = false;

        if (CAI_Stalker* s = smart_cast<CAI_Stalker*>(obj))
        {
            mon = s;
            is_stalker = true;
        }
        else if (CBaseMonster* bm = smart_cast<CBaseMonster*>(obj))
        {
            mon = bm;
        }

        if (!mon) continue;
        if (!mon->g_Alive()) continue;
        if (mon->NET.empty()) continue;

        // Check if adding this entity would exceed chunk limit.
        // Maximum entry size is ~100 bytes; we check against threshold before writing.
        if (w.buf.size() >= XRR_BULK_CHUNK_BYTES && count > 0)
        {
            flush_chunk(w, count);
            // Start new chunk
            w = XrrWriter{};
            w.w_u32(m_tick);
            w.w_u16(0);
            count = 0;
        }

        u16 mask = write_entity(w, static_cast<u32>(se->ID), mon, is_stalker);
        if (mask != 0) ++count;
    }

    // Flush final chunk
    flush_chunk(w, count);
}
