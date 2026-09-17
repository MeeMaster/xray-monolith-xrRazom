#include "stdafx.h"
#include "pch_script.h"
#include "xrr_online_bulk.h"
#include "../net/xrr_net_manager.h"
#include "xrr_pstor_serialize.h"  // pstor_patch_u16
#include "../ai/xrr_ai_flags.h"
#include "../../xrEngine/xr_object.h"
#include "CustomMonster.h"
#include "movement_manager.h"
#include "ai/stalker/ai_stalker.h"
#include "stalker_movement_manager_smart_cover.h"
#include "ai/monsters/basemonster/base_monster.h"
#include "ai/monsters/control_animation_base.h"
#include "ai/monsters/bloodsucker/bloodsucker.h"
#include "ai_object_location.h"
#include "ai_space.h"
#include "alife_simulator.h"
#include "alife_object_registry.h"
#include "Inventory.h"
#include "Weapon.h"
#include "InventoryOwner.h"
#include "xrServer_Objects_ALife_Monsters.h"   // CSE_ALifeTraderAbstract — raw name key

float xrr_spawn_body_yaw(CObject* o)
{
    // Prefer the movement manager's heading over the XFORM: XFORM is stale between
    // net_Spawn and the first UpdateCL rotate — a host save-load spawned mirrors at
    // the save's stale angle, and anim-controlled ones stuck there. m_body.current.yaw
    // is right from spawn (seeded o_torso), and for dormant NPCs no settle ever fixes.
    if (auto* mon = smart_cast<CCustomMonster*>(o))
        return mon->movement().m_body.current.yaw;
    // Actor / avatar / crow: XFORM heading (the actor's o_Angle is kept in
    // sync with o_torso by the engine, so its spawn XFORM is already right).
    float h, p, b;
    o->XFORM().getHPB(h, p, b);
    return -h;   // getHPB heading = -rotateY angle (see header note)
}

// Initial pose for a stalker mirror. The state stream corrects it, so accuracy
// here only decides the first frames of rendering — but the receiver reads these
// fields raw, and eBodyStateCrouch / eMentalStateDanger are both 0, so a wrong
// answer is worse than no answer.
static void derive_stalker_initial_state(CAI_Stalker* s, bool pose_observable,
                                         u8& body, u8& mental, u8& movement, u8& flags)
{
    flags = 0;
    if (auto* w = smart_cast<CWeapon*>(s->inventory().ActiveItem()))
    {
        if (w->strapped_mode()) flags |= FLAG_STRAPPED;
        if (w->IsWorking())     flags |= FLAG_FIRING;
    }

    // Two ways the movement manager is not the visual truth, and the receiver
    // reads these fields raw — so where we cannot answer, we leave the neutral
    // defaults and let the first ALIFE_NPC_STATE_BULK say it instead.
    //
    // Not observable: at the net_Spawn seam the manager still holds
    // stalker_movement_params' ctor values — Stand / Stand / DANGER — so
    // sampling there mirrors every fresh NPC in alarm posture.
    //
    // Script pose: same gate derive_flags_stalker applies in xrr_ai_broadcast.cpp.
    // A campfire sit or scripted gesture overrides the visual but leaves
    // body_state() at whatever the pose expects, often Crouch, and the peer
    // cannot replay the script anim — it would render a bare crouch-idle squat.
    if (!pose_observable || s->bfScriptAnimation())
        return;

    body     = static_cast<u8>(s->movement().body_state());
    mental   = static_cast<u8>(s->movement().mental_state());
    movement = static_cast<u8>(s->movement().movement_type());
}

static void derive_monster_initial_flags(CBaseMonster* m, u8& flags)
{
    flags = 0;
    if (m->anim().is_attacking())
        flags |= FLAG_MONSTER_MELEE;

    if (auto* bs = smart_cast<CAI_Bloodsucker*>(m))
    {
        auto vis = bs->get_visibility_state();
        if (vis == CAI_Bloodsucker::partial_visibility)
            flags |= FLAG_MONSTER_VIS_PARTIAL;
        else if (vis == CAI_Bloodsucker::no_visibility)
            flags |= FLAG_MONSTER_VIS_NONE;
    }
}

void xrr_fill_creature_record(PendingMirrorSpawn& e, CObject* o, CCustomMonster* mon,
                              u16 host_id, pcstr section, bool pose_observable)
{
    e.host_id       = host_id;
    e.section       = xrr_wire_str(section);
    e.pos           = mon->Position();
    e.yaw           = xrr_spawn_body_yaw(mon);
    e.gvid          = mon->ai_location().game_vertex_id();
    e.lvid          = mon->ai_location().level_vertex_id();
    e.alive         = mon->g_Alive() ? 1 : 0;
    e.planner_state = XRR_PLANNER_NPC;
    e.invulnerable  = mon->invulnerable() ? 1 : 0;

    if (CAI_Stalker* st = smart_cast<CAI_Stalker*>(o))
    {
        // Snapshot the host's *actual* drawn weapon: ActiveItem() is null when
        // stowed (scripted idle/sit/talk), so the mirror must be weaponless too.
        // A strapped rifle is still the active item and carries normally. The
        // spawn-race null is covered by ALIFE_NPC_WEAPON_CHANGE's deferral (MirrorRegistry).
        if (PIItem item = st->inventory().ActiveItem())
            e.weap_sec = xrr_wire_str(item->object().cNameSect().c_str());
        e.weap_slot = static_cast<u8>(st->inventory().GetActiveSlot());
        e.visual    = xrr_wire_str(o->cNameVisual().c_str());
        // LIVE community, not the section profile — a story faction swap
        // (agent-rescue join) must survive into the mirror.
        e.community = xrr_wire_str(*st->CharacterInfo().Community().id());

        if (const CALifeSimulator* alife = ai().get_alife())
        {
            CSE_Abstract* se = alife->objects().object(host_id, true);
            // Raw name key (string ID / "first:lname" pair), NOT the translated
            // m_character_name — the mirror-spawn apply TranslateName()s it, so
            // each peer resolves the name in its own locale.
            if (auto* trader = smart_cast<CSE_ALifeTraderAbstract*>(se))
                e.char_name = xrr_wire_str(trader->m_character_name_str.c_str());
        }

        derive_stalker_initial_state(st, pose_observable, e.body_state,
                                     e.mental_state, e.movement_type, e.flags);
    }
    else if (auto* bm = smart_cast<CBaseMonster*>(o))
    {
        // Not gated on pose_observable: "not attacking, fully visible" is the
        // right answer for a monster that has only just spawned.
        derive_monster_initial_flags(bm, e.flags);
    }
}

void OnlineBulkAccumulator::begin(u64 target_netid)
{
    m_writer = XrrWriter{};
    m_writer.w_u16(0);                         // count placeholder — patched in flush
    m_writer.w_u64(m_mgr.get_my_snetid());     // host identity — read by peer to key player dummy
    m_target_netid = target_netid;
    m_count        = 0;
}

void OnlineBulkAccumulator::add_entity(const PendingMirrorSpawn& e)
{
    e.write(m_writer);
    ++m_count;

    // Mid-accumulation flush when chunk threshold reached
    if (m_count >= CHUNK_ENTITIES)
    {
        pstor_patch_u16(m_writer.buf, 0, m_count);
        m_mgr.send_rpc_to(m_target_netid, XrrMsgType::ALIFE_ONLINE_BULK, m_writer.buf);
        Msg("[xrRazom] AlifeOnlineBulk mid-flush: %u entities → peer %llu", m_count, m_target_netid);
        m_writer = XrrWriter{};
        m_writer.w_u16(0);                         // count placeholder for next chunk
        m_writer.w_u64(m_mgr.get_my_snetid());     // host identity repeated for each chunk
        m_count = 0;
    }
}

void OnlineBulkAccumulator::flush()
{
    // Guard: mid-accumulation flush may have already drained the last chunk
    if (m_count == 0) return;

    pstor_patch_u16(m_writer.buf, 0, m_count);
    m_mgr.send_rpc_to(m_target_netid, XrrMsgType::ALIFE_ONLINE_BULK, m_writer.buf);
    Msg("[xrRazom] AlifeOnlineBulk: %u entities → peer %llu", m_count, m_target_netid);
}

void OnlineBulkAccumulator::reset()
{
    m_writer.buf.clear();
    m_count          = 0;
    m_target_netid   = 0;
    m_inbound_source = 0;
}
