#include "stdafx.h"
#include "pch_script.h"
#include "xrr_proxy_stalker.h"
#include "xrr_proxy_anim.h"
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

DLL_Pure* CProxyStalker::_construct()
{
    // MP remote-actor body. CAI_Stalker::_construct allocates a CPHAICharacter
    // (etStalker), but the proxy runs the vanilla-MP remote-actor drive
    // (CRemotePhysSync), whose anti-launch guards live in CPHActorCharacter —
    // without them mutant rams / items spawning inside the capsule rocket the
    // proxy meters upward (clamb-jump + unclamped depenetration force). Swap
    // here, before net_Spawn's CreateCharacterSafe creates the ODE body.
    // See CPHMovementControl::xrr_AllocateMpActorCharacter.
    DLL_Pure* result = inherited::_construct();
    character_physics_support()->movement()->xrr_AllocateMpActorCharacter();
    return result;
}

CProxyStalker::~CProxyStalker()
{
    xr_delete(m_actor_anim);
}

void CProxyStalker::drive_body_anim()
{
    if (m_actor_anim)
        m_actor_anim->drive();
}

BOOL CProxyStalker::net_Spawn(CSE_Abstract* DC)
{
    if (!inherited::net_Spawn(DC))
        return FALSE;
    // Player-dummy proxies are driven by PLAYER_STATE health and never compute
    // their own — keep them permanently invulnerable to local damage so they
    // can't accrue a second, unsynced health pool or die independently of the
    // real peer. PvP damage reaches the peer through the relay in Hit() (gated
    // by FF there), not by making this avatar locally killable.
    // set_invulnerable_direct: the regular setter now blocks local writes on
    // player-dummy proxies (host-authoritative flag — see CCustomMonster::invulnerable).
    set_invulnerable_direct(true);
    // Make anomalies visible to the proxy so that walking the remote player's
    // avatar into a zone triggers its activation locally. Damage absorbed by
    // invulnerability; health is host-authoritative regardless.
    m_enable_anomalies_pathfinding = true;
    m_enable_anomalies_damage      = true;
    DisableTalk();
    DisableTrade();
    // Diagnostic: log proxy↔prop contacts (read-only — no force or wake).
    if (CPHMovementControl* mc = character_physics_support()->movement())
    {
        xrr_install_proxy_contact_logger(mc);
        // Let this proxy collide with corpses like the actor does — the engine's
        // dead-body gate (g_dead_body_collision == actor_only) otherwise excludes
        // AI characters, so the peer's avatar would walk through dead bodies on the
        // host and never disturb the ragdoll (→ CORPSE_POSE never re-streams).
        if (CPHCharacter* ch = mc->PHCharacter())
            ch->SetCollideDeadBodies(true);
    }

    // Body animation driver (ported CActor::g_SetAnimation). SActorMotions is
    // built lazily on the first drive() from the proxy's current visual.
    if (!m_actor_anim)
        m_actor_anim = xr_new<XrrProxyActorAnim>(this);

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
        update_strap_transition();
    }

    CCustomMonster::shedule_Update(DT);

    if (g_Alive())
    {
        START_PROFILE("stalker/schedule_update/proxy_inventory_owner")
            UpdateInventoryOwner(DT);
        STOP_PROFILE
    }

    // The proxy skips CAI_Stalker's m_pPhysics_support->in_shedule_Update (it runs its
    // own network-driven physics drive) — but that call is ALSO the only place a
    // RELEASED PHCapture gets torn down (movement in_shedule_Update → phcapture_destroy
    // once the capture reaches Failed()/cstFree). Without it, a corpse-drag capture
    // lingers after release and every later PHCaptureObject early-returns on the
    // non-null m_capture (drag works once, then never again). Run just the movement's
    // capture-cleanup tick here; it early-returns when there is no capture.
    if (CCharacterPhysicsSupport* cps = character_physics_support())
        if (CPHMovementControl* mc = cps->movement())
            mc->in_shedule_Update(DT);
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
// State inputs for the ported actor body driver (XrrProxyActorAnim) + the
// player-specific fire/reload state machine. The stalker movement-manager
// setters (set_movement_type / set_body_state / set_mental_state), the
// planner-aim override, set_mirror_airborne, and their hysteresis are GONE —
// legs/torso/head now come from the full mstate via drive_body_anim(), which
// diffs internally (no per-packet clip-reset flicker to guard against).

void CProxyStalker::apply_flags(u8 flags, u8 slot, u8 vtier, u32 mstate)
{
    (void)vtier;  // superseded by mstate; still on the wire for HUD/intent.

    // Feed the body driver. Crouch / direction / sprint / airborne all ride in
    // mstate; aim is the synced FLAG_AIM bit (replaces the proxy weapon's
    // never-set IsZoomed()).
    if (m_actor_anim)
    {
        m_actor_anim->set_mstate(mstate);
        m_actor_anim->set_aim((flags & FLAG_AIM) != 0);
        m_actor_anim->set_safemode((flags & FLAG_SAFE) != 0);
    }

    // Scoped/ADS/glassing state for the host-side scope tier (AI broadcast + crow).
    m_zoom_aim = (flags & FLAG_AIM) != 0;

    // Posture bits for the xr_meet patch (xrr_safemode / xrr_weapon_strapped).
    m_xrr_safemode = (flags & FLAG_SAFE) != 0;
    m_xrr_strapped = (flags & FLAG_STRAPPED) != 0;

    // "Body aims" = ready weapon in hand (Danger). Drives xrr_player_lean's spine/
    // shoulder pitch: armed → body bends with the look; relaxed (no MENTAL_LO: fists /
    // safe mode / PDA / slung) → upright, head-only look (no shoulder-wrench look-down).
    m_body_aim = (flags & FLAG_MENTAL_LO) != 0;

    // Weapon-on-back placement, animated: plays the holster/draw gesture on the
    // FLAG_STRAPPED edge, then slings/draws (vanilla CObjectActionStrapping order).
    apply_strap_transition((flags & FLAG_STRAPPED) != 0);

    // Drive the proxy weapon/missile into eFire/eReload+substate; the body
    // driver's torso selector renders those states.
    apply_fire(flags);
}

// ── apply_fire ───────────────────────────────────────────────────────────────
// Knife stabs + reload puppeting only — the player-proxy counterpart to the NPC
// apply_firing_state. Bullet fire is NOT here: it arrives on the reliable
// ACTOR_SHOTS channel (handle_actor_shots) and replays via the shared
// fire_mirror_shells, exactly like mirror NPCs. The old FLAG_FIRING + shot_delta
// + rising-credit gun path (which under-fired fast/discrete weapons) is gone.

void CProxyStalker::apply_fire(u8 flags)
{
    if (m_anim_deadline_ms > 0 && (m_anim_flags & 0x02))
        return;

    // Mid slot-switch: ActiveItem is the OUTGOING weapon (hiding). Puppeting fire/reload
    // state on it (raw SetState) re-pins it and stalls the switch — same wedge as the
    // strap puppet. Skip this tick; the settled weapon picks up the host's fire/reload
    // edges after the switch completes. Keep m_last_fire_flags aligned so the switch's
    // completion doesn't replay a spurious edge.
    if (weapon_switch_in_flight())
    {
        m_last_fire_flags = flags;
        return;
    }

    auto* mgr = XrrNetManager::get();
    if (!mgr) return;

    bool was_firing = (m_last_fire_flags & FLAG_FIRING) != 0;
    bool now_firing = (flags & FLAG_FIRING) != 0;

    // Knife: discrete stabs have no magazine and emit no OnShot, so the FLAG_FIRING
    // edge is the only signal (bullet weapons fire via ACTOR_SHOTS instead).
    if (CWeaponKnife* knife = smart_cast<CWeaponKnife*>(inventory().ActiveItem()))
    {
        if (!was_firing && now_firing)
        {
            mgr->mirrors().refill_weapon(this);
            inventory().Action(kWPN_FIRE, CMD_START);
        }
        else if (was_firing && !now_firing)
        {
            u32 s = knife->GetState();
            if (s == CWeapon::eFire || s == CWeapon::eFire2)
                knife->SwitchState(CWeapon::eIdle);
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
// Reload puppet ONLY. Raw SetState/SetReloadState (no SwitchState), so the proxy
// weapon's own reload machine never runs (it is mistimed vs the real reload and
// short-circuits to 'end' on a full mag). The g_SetAnimation torso selector reads
// GetState()/GetReloadState() each frame, so holding the host's substate keeps the
// reload phases (open / repeated add-cartridge / close) in lockstep with the host.
//
// Showing / hiding / draw / holster is NOT driven here — it follows ensure_weapon
// (the PLAYER_EQUIPPED swap → inventory().Activate plays the draw). Firing follows
// ACTOR_SHOTS. The old SwitchState(eShowing/...) branch raced ensure_weapon on a
// separate channel and double-triggered the draw animation on weapon swap (and
// would have re-driven eFire that ACTOR_SHOTS already owns).
void CProxyStalker::apply_weapon_state(u8 weapon_state, u8 substate)
{
    if (weapon_state != CWeapon::eReload) return;  // reload puppet only (see above)

    // Same wedge as the strap puppet: don't raw-SetState the active item while a slot
    // switch is in flight, or eReload pins the outgoing weapon and stalls the hide.
    if (weapon_switch_in_flight()) return;

    CWeapon* w = smart_cast<CWeapon*>(inventory().ActiveItem());
    if (!w) return;

    w->SetState(CWeapon::eReload);
    w->SetReloadState(substate);
}

// ── strap transition (holster / draw gesture) ───────────────────────────────────
// Vanilla CObjectActionStrapping animates first, then slings (sets strapped at the
// torso anim's end). We mirror that: on the FLAG_STRAPPED edge drive the weapon's
// GetState (raw SetState, like the reload puppet — keeps the weapon in hand/visible,
// just signals the g_SetAnimation torso selector) so it plays TW->holster / TW->draw,
// then flip strapped_mode once the gesture window elapses. Gesture length is a fixed
// approximation of the clip; tune if it cuts or lingers.
static const u32 XRR_STRAP_HOLSTER_MS = 700;  // hand → (holster gesture) → back
static const u32 XRR_STRAP_DRAW_MS    = 600;  // back → (draw gesture) → hand

bool CProxyStalker::weapon_switch_in_flight() const
{
    return inventory().GetActiveSlot() != inventory().GetNextActiveSlot();
}

void CProxyStalker::apply_strap_transition(bool want_strapped)
{
    CWeapon* w = smart_cast<CWeapon*>(inventory().ActiveItem());
    if (!w)
    {
        m_strap_anim_kind = 0;
        return;
    }

    // Mid slot-switch: the active item is the OUTGOING weapon (hiding). Starting a
    // holster/draw gesture on it would re-pin it and stall the switch — defer. The
    // strap state is re-evaluated against the settled weapon on a later PLAYER_STATE
    // (the slot change + the ~480 ms AI_FLAGS heartbeat both re-call this).
    if (weapon_switch_in_flight())
        return;

    // Non-strappable weapon: never sling (would THROW3 in weapon_bones). Keep in hand.
    if (want_strapped && !w->can_be_strapped())
    {
        if (w->strapped_mode()) w->strapped_mode(false);
        m_strap_anim_kind = 0;
        return;
    }

    const bool is_strapped = w->strapped_mode();

    if (want_strapped && !is_strapped && m_strap_anim_kind != 1)
    {
        // Begin holstering: weapon stays in hand (strapped_mode still false), the
        // torso plays TW->holster. Slung to the back when the window elapses.
        w->SetState(CWeapon::eHiding);
        m_strap_anim_kind     = 1;
        m_strap_anim_until_ms = Device.dwTimeGlobal + XRR_STRAP_HOLSTER_MS;
    }
    else if (!want_strapped && (is_strapped || m_strap_anim_kind == 1))
    {
        if (is_strapped)
        {
            // Begin drawing: weapon back to hand bones now, torso plays TW->draw.
            w->strapped_mode(false);
            w->SetState(CWeapon::eShowing);
            m_strap_anim_kind     = 2;
            m_strap_anim_until_ms = Device.dwTimeGlobal + XRR_STRAP_DRAW_MS;
        }
        else
        {
            // Holster cancelled before it slung — drop straight back to idle.
            if (w->GetState() == CWeapon::eHiding) w->SetState(CWeapon::eIdle);
            m_strap_anim_kind = 0;
        }
    }
}

void CProxyStalker::update_strap_transition()
{
    if (m_strap_anim_kind == 0) return;

    CWeapon* w = smart_cast<CWeapon*>(inventory().ActiveItem());
    if (!w)
    {
        m_strap_anim_kind = 0;
        return;
    }

    // A real slot switch (Activate to a different slot) is in flight: the engine owns
    // hide-then-show of the outgoing weapon. Stand down — release the gesture state to
    // eIdle ONCE so CInventory::Update's deactivate path can start the hide, then cancel
    // the gesture (kind=0 → subsequent ticks early-return at the top, never re-pinning
    // it). Re-asserting eShowing/eHiding here every tick is exactly what keeps the
    // outgoing weapon un-hidden and wedges the switch (rapid select/deselect + swap →
    // "stuck weapon"). The settled strap state is re-driven from FLAG_STRAPPED once the
    // switch completes.
    if (weapon_switch_in_flight())
    {
        if (w->GetState() == CWeapon::eHiding || w->GetState() == CWeapon::eShowing)
            w->SetState(CWeapon::eIdle);
        m_strap_anim_kind = 0;
        return;
    }

    if (Device.dwTimeGlobal >= m_strap_anim_until_ms)
    {
        if (m_strap_anim_kind == 1)
            w->strapped_mode(true);   // gesture done → sling on the back
        w->SetState(CWeapon::eIdle);  // release the gesture state
        m_strap_anim_kind = 0;
        return;
    }

    // Re-assert the gesture state each tick so the torso keeps playing holster/draw
    // (raw SetState doesn't run the weapon's own machine, but UpdateCL may reset it).
    const u32 desired = (m_strap_anim_kind == 1) ? u32(CWeapon::eHiding) : u32(CWeapon::eShowing);
    if (w->GetState() != desired)
        w->SetState(desired);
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
                // IKinematics rebuilt → cached SActorMotions MotionIDs are stale.
                if (m_actor_anim)
                    m_actor_anim->invalidate_visual();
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
    m_strap_anim_kind = 0;
    set_invulnerable_direct(false);
    Die(this);
}
