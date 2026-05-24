#include "stdafx.h"
#include "pch_script.h"
#include "xrr_proxy_stalker.h"
#include "../core/xrr_engine_bridge.h"
#include "../net/xrr_net_manager.h"
#include "../sync/xrr_physics_sync.h"
#include "../mirror/xrr_mirror_registry.h"
#include "../mirror/xrr_mirror_helpers.h"
#include "../ai/xrr_ai_flags.h"
#include "xrr_player_lean.h"
#include "inventory_item.h"
#include "object_handler_planner.h"
#include "object_handler_space.h"
#include "stalker_animation_manager.h"
#include "stalker_animation_pair.h"
#include "stalker_movement_manager_smart_cover.h"
#include "CharacterPhysicsSupport.h"
#include "PHMovementControl.h"
#include "../../../xrPhysics/PHCharacter.h"
#include "Inventory.h"
#include "Weapon.h"
#include "WeaponMagazined.h"
#include "WeaponMagazinedWGrenade.h"
#include "WeaponKnife.h"
#include "Missile.h"
#include "script_game_object.h"
#include "ai_object_location.h"
#include "xr_level_controller.h"
#include "ai_monster_space.h"

using namespace MonsterSpace;

// ── Lifecycle overrides ──────────────────────────────────────────────────────

BOOL CProxyStalker::net_Spawn(CSE_Abstract* DC)
{
    if (!inherited::net_Spawn(DC))
        return FALSE;
    // Player-dummy proxies are driven by PLAYER_STATE health;
    // keep them invulnerable to peer-local damage unless FF is on.
    if (!xrr_friendly_fire())
        invulnerable(true);
    // Make anomalies visible to the proxy so that walking the remote player's
    // avatar into a zone triggers its activation locally. Damage absorbed by
    // invulnerability; health is host-authoritative regardless.
    m_enable_anomalies_pathfinding = true;
    m_enable_anomalies_damage      = true;
    DisableTalk();
    DisableTrade();
    // PHASE-1 PIVOT (host-authoritative kinematic): see Actor.cpp.  On host
    // side the velocity-fed proxy MUST push host's prop via natural ODE
    // contact so the peer-originating push is reflected in host's state
    // stream.  Filter would suppress that.  On peer side the proxy's
    // contact with the peer's prop body is irrelevant because the prop
    // body is disabled by push_kinematic_snapshot — no contact response
    // runs.
    // xrr_install_actor_prop_filter(character_physics_support()->movement());

    // DIAGNOSTIC: log proxy↔prop contacts so we can verify ODE is actually
    // generating them when peer is pressing into a box.
    xrr_install_proxy_contact_logger(character_physics_support()->movement());

    return TRUE;
}

void CProxyStalker::apply_remote_velocity(const Fvector& v)
{
    m_remote_velocity = v;
    m_remote_velocity_ts = Device.dwTimeGlobal;

    // Latch "active" samples (magnitude > 0.5 m/s) so we can hold the last
    // good walking velocity across the noise frames where peer's intent
    // override misses.  See the m_remote_velocity_active comment in the
    // header for the full rationale.
    const float mag_xz_sq = v.x*v.x + v.z*v.z;
    if (mag_xz_sq > 0.5f * 0.5f)
    {
        m_remote_velocity_active    = v;
        m_remote_velocity_active_ts = m_remote_velocity_ts;
    }

    // Mirror to the contact-callback lookup table so proxy_contact_log_cb can
    // push physics props in the player's INTENT direction rather than the
    // proxy's pinned actual velocity.  Key by the character dBodyID — the
    // body pointer is stable for the proxy's lifetime.
    if (auto* mc = character_physics_support()->movement())
    {
        if (auto* ch = mc->PHCharacter())
        {
            if (auto* body = ch->get_body())
                xrr_set_proxy_intent_velocity(static_cast<void*>(body), v);
        }
    }
}

bool CProxyStalker::get_remote_velocity(Fvector& out) const
{
    // Prefer the active sample (last received with magnitude > 0.5 m/s),
    // held for 200 ms.  Without this hold, the velocity-feed block in
    // CAI_Stalker::UpdateCL drives the proxy's character body with the
    // raw oscillating value (1.5 ⇆ 0.04 ⇆ 1.5 across consecutive frames),
    // which makes the contact constraint with host's physics props yo-yo:
    // push, decelerate, push, decelerate — net momentum transfer ≈ zero.
    // The held value gives the contact solver a stable walk vector to
    // work with.  Falls back to the raw current value when no active
    // sample was received recently.
    const u32 now = Device.dwTimeGlobal;
    if (m_remote_velocity_active_ts != 0
        && now - m_remote_velocity_active_ts <= 200)
    {
        out = m_remote_velocity_active;
        return true;
    }
    if (m_remote_velocity_ts == 0) return false;
    if (now - m_remote_velocity_ts > 100) return false;
    out = m_remote_velocity;
    return true;
}

void CProxyStalker::Hit(SHit* pHDS)
{
    // Relay to remote actor before the invulnerability gate. CCustomMonster::Hit
    // short-circuits when invulnerable() is true, which would skip the relay.
    xrr_relay_npc_hit_to_peer(ID(), *pHDS);
    xrr_send_peer_actor_hit(ID(), *pHDS);
    inherited::Hit(pHDS);
}

void CProxyStalker::shedule_Update(u32 DT)
{
    VERIFY2(getEnabled() || PPhysicsShell(), *cName());

    if (!CObjectHandler::planner().initialized())
        update_object_handler();

    if (g_Alive())
    {
        animation().play_delayed_callbacks();
        if (m_anim_deadline_ms > 0)
        {
            if (Device.dwTimeGlobal >= m_anim_deadline_ms)
                cancel_peer_anim();
            else if ((m_anim_flags & 0x04) && m_anim_name[0] && animation().script_animations().empty())
                animation().add_script_animation(m_anim_name, (m_anim_flags & 0x01) != 0, false);
        }
    }

    CCustomMonster::shedule_Update(DT);

    if (g_Alive())
    {
        START_PROFILE("stalker/schedule_update/proxy_inventory_owner")
            UpdateInventoryOwner(DT);
        STOP_PROFILE
    }
}

void CProxyStalker::OnItemTake(CInventoryItem* item)
{
    CInventoryOwner::OnItemTake(item);
}

void CProxyStalker::OnItemDrop(CInventoryItem* item, bool just_before_destroy)
{
    CInventoryOwner::OnItemDrop(item, just_before_destroy);
}

// ── apply_flags ──────────────────────────────────────────────────────────────
// Replaces apply_stalker_flags + apply_firing_state for player proxies.
// Body/mental/strap/airborne + the player-specific fire state machine.

void CProxyStalker::apply_flags(u8 flags, u8 slot, u8 vtier, u8 shot_delta)
{
    EBodyState body = (flags & FLAG_CROUCH) ? eBodyStateCrouch : eBodyStateStand;

    u8 mental_bits = flags & (FLAG_MENTAL_LO | FLAG_MENTAL_HI);
    EMentalState mental;
    if (mental_bits == FLAG_MENTAL_LO)       mental = eMentalStateDanger;
    else if (mental_bits == FLAG_MENTAL_HI)   mental = eMentalStatePanic;
    else                                      mental = eMentalStateFree;

    u8 airborne = (vtier >> 2) & 0x03;
    animation().set_mirror_airborne(airborne);

    {
        u8 move_tier = vtier & 0x03;
        EMovementType mt = (move_tier == 0) ? eMovementTypeStand :
                           (move_tier == 1) ? eMovementTypeWalk  :
                                              eMovementTypeRun;
        movement().set_movement_type(mt);
    }

    if (m_last_body != static_cast<u8>(body))
    {
        movement().set_body_state(body);
        m_last_body = static_cast<u8>(body);
    }

    const bool ms_valid = !(mental == eMentalStateFree && body == eBodyStateCrouch);
    if (ms_valid && m_last_mental != static_cast<u8>(mental))
    {
        movement().set_mental_state(mental);
        m_last_mental = static_cast<u8>(mental);
    }

    // Drive proxy torso aim pose via planner-state override.
    // FLAG_AIM (0x02) repurposes the NPC-only FLAG_RUN slot — safe because
    // derive_player_flags() never writes FLAG_RUN/FLAG_SPRINT.
    {
        using namespace ObjectHandlerSpace;
        u32 prev = animation().mirror_planner_state();
        bool is_aiming = (flags & FLAG_AIM) != 0;
        if (is_aiming && prev == u32(-1))
            animation().set_mirror_planner_state(eWorldOperatorAim1);
        else if (!is_aiming && prev == u32(eWorldOperatorAim1))
            animation().set_mirror_planner_state(u32(-1));
    }

    apply_strapped_mode(this, flags, slot, ID());

    apply_fire(flags, shot_delta);
}

// ── apply_fire ───────────────────────────────────────────────────────────────
// Player-specific fire state machine with rising-credit ammo accounting.
// Owns m_last_fire_flags and m_rising_credit — no shared registry map.

void CProxyStalker::apply_fire(u8 flags, u8 shot_delta)
{
    if (m_anim_deadline_ms > 0 && (m_anim_flags & 0x02))
        return;

    auto* mgr = XrrNetManager::get();
    if (!mgr) return;

    bool was_firing = (m_last_fire_flags & FLAG_FIRING) != 0;
    bool now_firing = (flags & FLAG_FIRING) != 0;
    bool active_is_knife = smart_cast<CWeaponKnife*>(inventory().ActiveItem()) != nullptr;

    if (!active_is_knife)
    {
        CWeaponMagazined* w = smart_cast<CWeaponMagazined*>(inventory().ActiveItem());

        if (!was_firing && now_firing)
        {
            mgr->mirrors().refill_weapon(this);
            inventory().Action(kWPN_FIRE, CMD_STOP);
            int q = w ? w->GetCurrentFireMode() : 1;
            if (w) { w->ForceReadyToFire(); w->SetQueueSize(q); }
            inventory().Action(kWPN_FIRE, CMD_START);
            if (q > 0) m_rising_credit = u8(m_rising_credit + std::min(q, int(255 - m_rising_credit)));
            else        m_rising_credit = 0;
        }
        else if (was_firing && !now_firing)
        {
            inventory().Action(kWPN_FIRE, CMD_STOP);
            if (shot_delta > 0 && m_rising_credit > 0)
                m_rising_credit = (shot_delta >= m_rising_credit) ? u8(0) : u8(m_rising_credit - shot_delta);
            if (w && w->GetCurrentFireMode() < 0 && m_rising_credit == 0)
                m_rising_credit = 1;
        }
        else if (now_firing && shot_delta > 0)
        {
            mgr->mirrors().refill_weapon(this);
            m_rising_credit = (shot_delta >= m_rising_credit) ? u8(0) : u8(m_rising_credit - shot_delta);
        }
        else if (!now_firing && shot_delta > 0)
        {
            u8 effective = (shot_delta > m_rising_credit) ? (shot_delta - m_rising_credit) : u8(0);
            m_rising_credit = 0;
            if (effective > 0)
            {
                mgr->mirrors().refill_weapon(this);
                inventory().Action(kWPN_FIRE, CMD_STOP);
                if (w) { w->ForceReadyToFire(); w->SetQueueSize(static_cast<int>(effective)); }
                inventory().Action(kWPN_FIRE, CMD_START);
            }
        }
    }
    else
    {
        // Knife: same edge-based logic as NPC mirrors.
        if (!was_firing && now_firing)
        {
            mgr->mirrors().refill_weapon(this);
            if (CWeaponMagazined* w = smart_cast<CWeaponMagazined*>(inventory().ActiveItem()))
                w->SetQueueSize(w->GetCurrentFireMode());
            inventory().Action(kWPN_FIRE, CMD_START);
        }
        else if (was_firing && !now_firing)
        {
            if (CWeaponKnife* knife = smart_cast<CWeaponKnife*>(inventory().ActiveItem()))
            {
                u32 s = knife->GetState();
                if (s == CWeapon::eFire || s == CWeapon::eFire2)
                    knife->SwitchState(CWeapon::eIdle);
            }
            else
            {
                inventory().Action(kWPN_FIRE, CMD_STOP);
            }
        }
    }

    // Reload / grenade-charging edge.
    bool was_reloading = (m_last_fire_flags & FLAG_RELOAD) != 0;
    bool now_reloading = (flags & FLAG_RELOAD) != 0;
    if (!was_reloading && now_reloading)
    {
        if (CMissile* m = smart_cast<CMissile*>(inventory().ActiveItem()))
        {
            u32 cur = m->GetState();
            if (cur != CMissile::eIdle)
                m->OnStateSwitch(CMissile::eIdle, cur);
            m->OnStateSwitch(CMissile::eThrowStart, CMissile::eIdle);
            animation().torso().make_inactual();
        }
        else
        {
            if (CWeapon* w = smart_cast<CWeapon*>(inventory().ActiveItem()))
                w->SwitchState(CWeapon::eReload);
        }
    }
    else if (was_reloading && !now_reloading)
    {
        if (CMissile* m = smart_cast<CMissile*>(inventory().ActiveItem()))
        {
            u32 ms = m->GetState();
            if (ms == CMissile::eReady || ms == CMissile::eThrowStart)
            {
                m->OnStateSwitch(CMissile::eIdle, ms);
                animation().torso().make_inactual();
            }
        }
        else
        {
            inventory().Action(kWPN_RELOAD, CMD_STOP);
        }
    }

    m_last_fire_flags = flags;
}

// ── apply_equipped ───────────────────────────────────────────────────────────
// Weapon/detector/torch sync + fire-mode + GL-mode + visual swap.

void CProxyStalker::apply_equipped(pcstr visual, pcstr weapon, u8 slot,
                                    u8 addon_state, u8 fire_mode, u8 gl_mode,
                                    pcstr detector, pcstr torch_sec, u8 torch_on)
{
    auto* mgr = XrrNetManager::get();
    if (!mgr) return;

    u16 cid = ID();
    mgr->mirrors().ensure_weapon(cid, slot, weapon, addon_state);
    mgr->mirrors().ensure_detector(cid, detector);
    mgr->mirrors().ensure_torch(cid, torch_sec, torch_on != 0);

    if (CWeaponMagazined* w = smart_cast<CWeaponMagazined*>(inventory().ActiveItem()))
    {
        w->SetFireMode(static_cast<int>(fire_mode));
        if (CWeaponMagazinedWGrenade* glw = smart_cast<CWeaponMagazinedWGrenade*>(w))
            glw->SetGrenadeLauncherMode(gl_mode != 0);
    }

    if (visual && visual[0])
    {
        pcstr cur = cNameVisual().c_str();
        if (!cur || std::strcmp(visual, cur) != 0)
        {
            cancel_peer_anim();
            if (CScriptGameObject* sgo = lua_game_object())
            {
                // set_visual_name rebuilds IKinematics, so previously-installed
                // spine callbacks are gone. Drop our installed-state record so
                // the immediate re-install actually runs.
                xrr_invalidate_player_lean(ID());
                sgo->set_visual_name(visual, false);
                xrr_install_player_lean(this);
            }
        }
    }
}

// ── apply_grenade_throw ──────────────────────────────────────────────────────
// Enqueue grenade spawn + drive proxy missile through throw animation.

void CProxyStalker::apply_grenade_throw(pcstr section, const Fvector& origin, const Fvector& velocity)
{
    auto* mgr = XrrNetManager::get();
    if (!mgr) return;

    PendingPeerGrenade e;
    e.section      = section;
    e.pos          = origin;
    e.vel          = velocity;
    e.lvid         = ai_location().level_vertex_id();
    e.gvid         = ai_location().game_vertex_id();
    e.entity_id    = 0;
    e.initiator_id = ID();
    e.deadline_ms  = 0;
    mgr->mirrors().enqueue_grenade(std::move(e));

    if (CMissile* proxy_missile = smart_cast<CMissile*>(inventory().ActiveItem()))
    {
        pcstr proxy_sec = proxy_missile->cNameSect().c_str();
        if (proxy_sec && std::strcmp(proxy_sec, section) == 0)
        {
            u32 cur = proxy_missile->GetState();
            if (cur != CMissile::eIdle)
                proxy_missile->OnStateSwitch(CMissile::eIdle, cur);
            proxy_missile->OnStateSwitch(CMissile::eThrow, CMissile::eIdle);
            animation().torso().make_inactual();
        }
    }
}

// ── apply_death ──────────────────────────────────────────────────────────────

void CProxyStalker::apply_death()
{
    if (!g_Alive()) return;
    cancel_peer_anim();
    set_invulnerable_direct(false);
    Die(this);
}
