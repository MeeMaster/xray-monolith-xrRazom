#include "stdafx.h"
#include "pch_script.h"
#include "xrr_online_bulk.h"
#include "../net/xrr_net_manager.h"
#include "xrr_pstor_serialize.h"
#include "xrr_world_rows.h"
#include "../ai/xrr_ai_flags.h"
#include "../../xrEngine/xr_object.h"
#include "CustomMonster.h"
#include "movement_manager.h"
#include "ai/stalker/ai_stalker.h"
#include "stalker_movement_manager_smart_cover.h"
#include "stalker_animation_manager.h"
#include "../Include/xrRender/KinematicsAnimated.h"
#include "../../xrEngine/SkeletonMotions.h"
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
#include "xrServer_Objects_ALife_Monsters.h"

float xrr_spawn_body_yaw(CObject* o)
{
    // A monster's XFORM is stale until its first UpdateCL rotate; m_body.current.yaw
    // is seeded from o_torso at spawn.
    if (auto* mon = smart_cast<CCustomMonster*>(o))
        return mon->movement().m_body.current.yaw;
    // Actor / avatar / crow: o_Angle tracks o_torso, so the XFORM is right.
    float h, p, b;
    o->XFORM().getHPB(h, p, b);
    return -h;   // getHPB heading = -rotateY angle
}

static void derive_stalker_initial_state(CAI_Stalker* s, bool pose_observable,
                                         u8& body, u8& mental, u8& movement, u8& flags)
{
    flags = 0;
    if (auto* w = smart_cast<CWeapon*>(s->inventory().ActiveItem()))
    {
        if (w->strapped_mode()) flags |= FLAG_STRAPPED;
        if (w->IsWorking())     flags |= FLAG_FIRING;
    }

    // Keep the record's neutral defaults: an unobserved manager still holds its ctor
    // Stand/Stand/DANGER, and under a script anim body_state() is not the visual.
    if (!pose_observable || s->bfScriptAnimation())
        return;

    body     = static_cast<u8>(s->movement().body_state());
    mental   = static_cast<u8>(s->movement().mental_state());
    movement = static_cast<u8>(s->movement().movement_type());
}

// LL_MotionDefName_dbg is DEBUG-only; this is its reverse lookup over the cycle map
// ID_Cycle_Safe resolved the motion from, so the peer resolves the same name back.
static pcstr script_motion_name(IKinematicsAnimated* ka, const MotionID& m)
{
    if (!m.valid() || m.slot >= ka->LL_MotionsSlotCount()) return nullptr;
    // cycle() is a non-const read accessor; the slot itself is not const.
    accel_map* cycles = const_cast<shared_motions&>(ka->LL_MotionsSlot(m.slot)).cycle();
    for (const auto& kv : *cycles)
        if (kv.second == m.idx) return kv.first.c_str();
    return nullptr;
}

static void derive_stalker_script_anim(CAI_Stalker* s, xr_string& name, u8& flags)
{
    const auto& queue = s->animation().script_animations();
    if (queue.empty()) return;
    auto* ka = smart_cast<IKinematicsAnimated*>(s->Visual());
    if (!ka) return;

    const CStalkerAnimationScript& front = queue.front();
    pcstr anim = script_motion_name(ka, front.animation());
    if (!anim) return;

    name  = xrr_wire_str(anim);
    // The transform overload goes out as a plain add on the edge too.
    flags = 0x01u | (front.hand_usage() ? 0x02u : 0u)
          | (front.use_movement_controller() && !front.has_transform() ? 0x04u : 0u)
          | (ka->LL_GetMotionDef(front.animation())->StopAtEnd() ? 0u : XRR_SCRIPT_ANIM_LOOPED);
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

void xrr_fill_creature_record(PendingMirrorSpawn& e, CCustomMonster* mon, bool pose_observable)
{
    const u16 host_id = mon->ID();
    e.host_id       = host_id;
    e.section       = xrr_wire_str(mon->cNameSect().c_str());
    e.pos           = mon->Position();
    e.yaw           = xrr_spawn_body_yaw(mon);
    // At the net_Spawn seam CCustomMonster has not seeded m_body yet: take the yaw
    // it is about to seed, from the server entity.
    if (!pose_observable)
        if (const CALifeSimulator* alife = ai().get_alife())
            if (auto* cr = smart_cast<CSE_ALifeCreatureAbstract*>(alife->objects().object(host_id, true)))
                e.yaw = -cr->o_torso.yaw;
    e.gvid          = mon->ai_location().game_vertex_id();
    e.lvid          = mon->ai_location().level_vertex_id();
    e.alive         = mon->g_Alive() ? 1 : 0;
    e.planner_state = XRR_PLANNER_NPC;
    e.invulnerable  = mon->invulnerable() ? 1 : 0;

    if (CAI_Stalker* st = smart_cast<CAI_Stalker*>(mon))
    {
        // Null while stowed (scripted idle/sit/talk): the mirror spawns weaponless too.
        if (PIItem item = st->inventory().ActiveItem())
            e.weap_sec = xrr_wire_str(item->object().cNameSect().c_str());
        e.weap_slot = static_cast<u8>(st->inventory().GetActiveSlot());
        e.visual    = xrr_wire_str(mon->cNameVisual().c_str());
        // Live community, not the profile's: a story faction swap must reach the mirror.
        e.community = xrr_wire_str(*st->CharacterInfo().Community().id());

        if (const CALifeSimulator* alife = ai().get_alife())
        {
            CSE_Abstract* se = alife->objects().object(host_id, true);
            // The raw name key, not the translated name: each peer translates it
            // in its own locale.
            if (auto* trader = smart_cast<CSE_ALifeTraderAbstract*>(se))
                e.char_name = xrr_wire_str(trader->m_character_name_str.c_str());
        }

        derive_stalker_initial_state(st, pose_observable, e.body_state,
                                     e.mental_state, e.movement_type, e.flags);

        if (e.alive)
            derive_stalker_script_anim(st, e.script_anim, e.script_anim_flags);
    }
    else if (auto* bm = smart_cast<CBaseMonster*>(mon))
    {
        derive_monster_initial_flags(bm, e.flags);
    }
}

bool xrr_creature_is_mirrored(const CSE_Abstract* se)
{
    const CSE_ALifeDynamicObject* dyn = smart_cast<const CSE_ALifeDynamicObject*>(se);
    if (!dyn || dyn->ID_Parent != 0xffff || !const_cast<CSE_ALifeDynamicObject*>(dyn)->cast_creature_abstract())
        return false;
    return !smart_cast<const CSE_ALifeCreatureActor*>(dyn) && !smart_cast<const CSE_ALifeCreaturePhantom*>(dyn);
}

bool xrr_creature_rides_rows(const CSE_Abstract* se)
{
    if (!xrr_creature_is_mirrored(se) || smart_cast<const CSE_ALifeCreatureCrow*>(se))
        return false;
    // A phantom's row would bind it to the dog's mirror.
    if (const auto* mb = smart_cast<const CSE_ALifeMonsterBase*>(se))
        if (mb->m_spec_object_id != 0xffff)
            return false;
    return true;
}

void xrr_write_creature_online_entry(XrrWriter& w, CSE_ALifeDynamicObject* root, CCustomMonster* live)
{
    w.w_u8(XRR_ONLINE_ROWS);
    xrr_write_creature_rows(w, root, /*refresh_children*/ live != nullptr);

    PendingMirrorSpawn tail;
    if (live)
        xrr_fill_creature_record(tail, live, /*pose_observable=*/true);
    else
    {
        tail.host_id = root->ID;
        // The yaw the host's client will seed from this entity.
        if (auto* cr = smart_cast<CSE_ALifeCreatureAbstract*>(root))
            tail.yaw = -cr->o_torso.yaw;
    }
    tail.write_tail(w);
}

void OnlineBulkAccumulator::begin(u64 target_netid)
{
    m_writer = XrrWriter{};
    m_writer.w_u16(0);                         // count, patched on send
    m_writer.w_u64(m_mgr.get_my_snetid());     // keys the host's player dummy on the peer
    m_target_netid = target_netid;
    m_count        = 0;
}

void OnlineBulkAccumulator::send_chunk(pcstr what)
{
    pstor_patch_u16(m_writer.buf, 0, m_count);
    m_mgr.send_rpc_to(m_target_netid, XrrMsgType::ALIFE_ONLINE_BULK, m_writer.buf);
    Msg("[xrRazom] AlifeOnlineBulk%s: %u entities, %u B → peer %llu",
        what, m_count, u32(m_writer.buf.size()), m_target_netid);
}

void OnlineBulkAccumulator::flush_if_full()
{
    if (m_count < CHUNK_ENTITIES && m_writer.buf.size() < CHUNK_BYTES) return;
    send_chunk(" mid-flush");
    m_writer = XrrWriter{};
    m_writer.w_u16(0);
    m_writer.w_u64(m_mgr.get_my_snetid());
    m_count = 0;
}

void OnlineBulkAccumulator::add_entity(const PendingMirrorSpawn& e)
{
    m_writer.w_u8(XRR_ONLINE_RECORD);
    e.write(m_writer);
    ++m_count;
    flush_if_full();
}

u32 OnlineBulkAccumulator::add_creature_rows(CSE_ALifeDynamicObject* root, CCustomMonster* live)
{
    XrrWriter entry;
    xrr_write_creature_online_entry(entry, root, live);
    const u32 bytes = u32(entry.buf.size());
    if (bytes > XRR_ONLINE_ENTRY_MAX_BYTES)
    {
        Msg("![xrRazom] AlifeOnlineBulk: creature %u %s is %u B, over the message cap — not sent",
            u32(root->ID), root->s_name.c_str(), bytes);
        return 0;
    }
    add_entry(entry);
    return bytes;
}

void OnlineBulkAccumulator::add_entry(const XrrWriter& entry)
{
    const u32 bytes = u32(entry.buf.size());
    if (m_count && m_writer.buf.size() + bytes > XRR_ONLINE_ENTRY_MAX_BYTES)
    {
        send_chunk(" mid-flush");
        m_writer = XrrWriter{};
        m_writer.w_u16(0);
        m_writer.w_u64(m_mgr.get_my_snetid());
        m_count = 0;
    }
    m_writer.buf.insert(m_writer.buf.end(), entry.buf.begin(), entry.buf.end());
    ++m_count;
    flush_if_full();
}

void OnlineBulkAccumulator::flush()
{
    if (m_count == 0) return;
    send_chunk("");
}

void OnlineBulkAccumulator::reset()
{
    m_writer.buf.clear();
    m_count          = 0;
    m_target_netid   = 0;
    m_inbound_source = 0;
}
