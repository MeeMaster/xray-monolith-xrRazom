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

CProxyStalker::CProxyStalker()
    : m_phys_sync(this)
{
}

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
    // Diagnostic: log proxy↔prop contacts (read-only — no force or wake).
    xrr_install_proxy_contact_logger(character_physics_support()->movement());

    return TRUE;
}

// Path C semantics: the "velocity" argument is actually peer's
// commanded ACCELERATION (NET_SavedAccel — world-space accel vector from
// g_cl_CheckControls).  Wire field name kept for legacy compatibility;
// consumer is ai_stalker UpdateCL which feeds this into
// CPHMovementControl::Calculate(accel, camDir, ...) — same drive path the
// local actor uses via CActor::g_Physics.
void CProxyStalker::apply_remote_velocity(const Fvector& v)
{
    m_remote_velocity = v;
    m_remote_velocity_ts = Device.dwTimeGlobal;
}

bool CProxyStalker::get_remote_velocity(Fvector& out) const
{
    if (m_remote_velocity_ts == 0) return false;
    if (Device.dwTimeGlobal - m_remote_velocity_ts > 100) return false;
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

void CProxyStalker::UpdateCL()
{
    // CAI_Stalker handles animation / sight / look; the predicted-state
    // pipeline owns physics drive entirely via PH_B/I/A_CrPr + make_interpolation.
    // (Pre-fix this override did not exist and the per-frame drive lived in
    // CAI_Stalker::UpdateCL's xrr_is_player_dummy gate.  See plan
    // implement-this-approach-compressed-sparrow.md.)
    inherited::UpdateCL();
    if (m_phys_sync.active())
    {
        m_phys_sync.make_interpolation();

        // Vanilla g_Physics analog (CActor::g_Physics in Actor.cpp:1030).
        // Without this, SetAcceleration / SetMaximumVelocity on the character
        // body only get refreshed inside PH_B_CrPr (once per NET sample), so
        // the body's cached velocity goes stale between samples and the
        // stalker animation pipeline's movement.speed(direction) read sees
        // SpeedVector spikes from make_interpolation's SetVelocity rather
        // than the smoothed peer-intent. Calling Calculate per frame matches
        // vanilla CActor::shedule_Update remote-actor order:
        // make_Interpolation -> g_Physics(NET_SavedAccel, ...).
        Fvector accel, cam;
        m_phys_sync.get_drive_inputs(accel, cam);
        auto* mc = character_physics_support()->movement();
        const float dt = float(Device.dwTimeDelta) * 0.001f;
        mc->Calculate(accel, cam, 0.f, 0.f, dt, false);
        mc->GetPosition(Position());
    }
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
    // xrRazom CTD fix: when the proxy's weapon is GE_DESTROYed under it (teardown via
    // release_weapon), the engine removes it from inventory().m_all but CAI_Stalker's
    // best-item cache still points at the freed CInventoryItem. The next
    // CAI_Stalker::Hit → best_weapon() → update_best_item_info_impl then smart_casts
    // that dangling pointer and CTDs (ai_stalker_fire.cpp:478). Vanilla never destroys a
    // weapon under a live stalker (items are dropped, not freed), so this only bites
    // mirror/proxy. Note: this override does NOT chain CAI_Stalker::OnItemDrop, so its
    // own m_item_actuality reset never runs here — clear the cache explicitly.
    if (m_best_item_to_kill == item)       m_best_item_to_kill = nullptr;
    if (m_best_ammo == item)               m_best_ammo = nullptr;
    if (m_best_found_item_to_kill == item) m_best_found_item_to_kill = nullptr;
    if (m_best_found_ammo == item)         m_best_found_ammo = nullptr;
    m_item_actuality = false;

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
        // Hysteresis: set_movement_type triggers a stalker locomotion-clip
        // transition (stalker_movement_manager walks through set_desired_*
        // and resets the planner). Calling it every PLAYER_STATE (~50Hz)
        // with an unchanged value forces clip blend resets every packet,
        // producing visible leg flicker. Mirrors m_last_body / m_last_mental
        // guards below.
        u8 move_tier = vtier & 0x03;
        if (m_last_move_tier != move_tier)
        {
            EMovementType mt = (move_tier == 0) ? eMovementTypeStand :
                               (move_tier == 1) ? eMovementTypeWalk  :
                                                  eMovementTypeRun;
            movement().set_movement_type(mt);
            m_last_move_tier = move_tier;
        }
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
    //
    // 200ms dwell: a single dropped PLAYER_STATE packet that loses FLAG_AIM
    // (transient over a lossy link) would otherwise force a full torso
    // aim-out + aim-in retrigger every dropout, flickering the torso
    // animation. Honor a flip only if the new desired state is observed
    // consistently for DWELL_MS.
    {
        using namespace ObjectHandlerSpace;
        u32 prev = animation().mirror_planner_state();
        bool wants_aim  = (flags & FLAG_AIM) != 0;
        bool is_aim_now = (prev == u32(eWorldOperatorAim1));
        u8   desired    = wants_aim ? u8(1) : u8(0);

        if (desired == (is_aim_now ? u8(1) : u8(0)))
        {
            m_pending_aim = u8(-1);  // already matches reality; clear pending
        }
        else
        {
            const u32 DWELL_MS = 200;
            if (m_pending_aim != desired)
            {
                m_pending_aim       = desired;
                m_pending_aim_since = Device.dwTimeGlobal;
            }
            else if (Device.dwTimeGlobal - m_pending_aim_since >= DWELL_MS)
            {
                animation().set_mirror_planner_state(
                    desired ? u32(eWorldOperatorAim1) : u32(-1));
                m_pending_aim = u8(-1);
            }
        }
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

        // Fire preempts an in-progress reload: the proxy's reload is a puppet
        // (raw eReload, see apply_weapon_state) whose length tracks the host's,
        // so the proxy can still be mid-reload when the player fires. Cut the
        // leftover eReload first — FireStart() bails on eReload, which would both
        // drop the shot and keep the torso showing reload.
        if (w && (now_firing || shot_delta > 0) && w->GetState() == CWeapon::eReload)
            w->SetState(CWeapon::eIdle);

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
            // Puppet the reload (raw SetState — see apply_weapon_state) so the
            // proxy weapon's own reload machine doesn't run; its timing/short-
            // circuit (instant on a full mag) mismatched the real reload length.
            // The host's substate stream (AI_WEAPON_STATE) advances the phases.
            if (CWeapon* w = smart_cast<CWeapon*>(inventory().ActiveItem()))
            {
                w->SetState(CWeapon::eReload);
                w->SetReloadState(CWeapon::eSubstateReloadBegin);
            }
            // The puppet reload never runs ReloadMagazine, so force the magazine
            // full here (as the dead machine would have) — the proxy fires from
            // it after the reload.
            mgr->mirrors().refill_weapon(this, true);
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
            // End the puppet reload — raw reset to idle (no kWPN_RELOAD was issued).
            // Guard on eReload: if the firing block above already cut the reload and
            // started a shot this same tick, the weapon is in eFire — don't stomp it.
            if (CWeapon* w = smart_cast<CWeapon*>(inventory().ActiveItem()))
                if (w->GetState() == CWeapon::eReload)
                    w->SetState(CWeapon::eIdle);
        }
    }

    m_last_fire_flags = flags;
}

// ── apply_weapon_state ─────────────────────────────────────────────────────────
// Puppet the reload animation from the host's weapon state-machine sample. Raw
// SetState/SetReloadState only — no SwitchState, so the proxy weapon's own reload
// machine never runs (it is mistimed vs the real reload and short-circuits to
// 'end' on a full mag). The stalker torso selector reads GetState()/
// GetReloadState() each frame, so holding the host's substate keeps the reload
// phases (open / repeated add-cartridge / close) in lockstep with the host.
void CProxyStalker::apply_weapon_state(u8 weapon_state, u8 substate)
{
    if (weapon_state == 0) return;  // eIdle — handled by the FLAG_RELOAD falling edge

    CWeapon* w = smart_cast<CWeapon*>(inventory().ActiveItem());
    if (!w) return;

    if (weapon_state == CWeapon::eReload)
    {
        w->SetState(CWeapon::eReload);
        w->SetReloadState(substate);
    }
    else if (weapon_state != CWeapon::eIdle)
    {
        // Showing / hiding / switch — one-shot transition. Firing is driven by
        // apply_fire (kWPN_FIRE).
        if (static_cast<u32>(w->GetState()) != static_cast<u32>(weapon_state))
            w->SwitchState(weapon_state);
    }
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
//
// host_grenade_id is the host's canonical id for this grenade.  Passed via the
// PendingPeerGrenade so drain_pending_grenades can register an xrr_mirror_map
// entry once the local entity comes online — that mapping lets host-side
// PHYS_STATE_BULK and TELE_GRAB messages resolve to this peer body.
// host_grenade_id == 0 means the host applied its own throw (no mapping needed
// because host_id IS the local id on host).

void CProxyStalker::apply_grenade_throw(pcstr section, u32 host_grenade_id,
                                        const Fvector& origin, const Fvector& velocity)
{
    auto* mgr = XrrNetManager::get();
    if (!mgr) return;

    PendingPeerGrenade e;
    e.section         = section;
    e.pos             = origin;
    e.vel             = velocity;
    e.lvid            = ai_location().level_vertex_id();
    e.gvid            = ai_location().game_vertex_id();
    e.entity_id       = 0;
    e.initiator_id    = ID();
    e.host_grenade_id = host_grenade_id;
    e.deadline_ms     = 0;
    mgr->mirrors().enqueue_grenade(std::move(e));

    drive_throw_animation(section);
}

void CProxyStalker::drive_throw_animation(pcstr section)
{
    CMissile* proxy_missile = smart_cast<CMissile*>(inventory().ActiveItem());
    if (!proxy_missile) return;
    pcstr proxy_sec = proxy_missile->cNameSect().c_str();
    if (!proxy_sec || std::strcmp(proxy_sec, section) != 0) return;
    u32 cur = proxy_missile->GetState();
    if (cur != CMissile::eIdle)
        proxy_missile->OnStateSwitch(CMissile::eIdle, cur);
    proxy_missile->OnStateSwitch(CMissile::eThrow, CMissile::eIdle);
    animation().torso().make_inactual();
}

// ── apply_death ──────────────────────────────────────────────────────────────

void CProxyStalker::apply_death()
{
    if (!g_Alive()) return;
    cancel_peer_anim();
    set_invulnerable_direct(false);
    Die(this);
    // Reset hysteresis state so a respawn re-emits movement_type / aim
    // transitions instead of inheriting the dead proxy's last state.
    m_last_move_tier    = u8(-1);
    m_pending_aim       = u8(-1);
    m_pending_aim_since = 0;
}
