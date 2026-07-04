#include "stdafx.h"
#include "poltergeist.h"
#include "../../../PhysicsShellHolder.h"
#include "../../../level.h"
#include "../../../actor.h"
#include "../../../../xrPhysics/icolisiondamageinfo.h"
#include "inventory_item.h"
#include "Artefact.h"
#include "xrRazom/core/xrr_engine_bridge.h"

CPolterTele::CPolterTele(CPoltergeist* polter) : inherited(polter), m_pmt_object_collision_damage(0.5f)
{
}

CPolterTele::~CPolterTele()
{
}

void CPolterTele::load(LPCSTR section)
{
	inherited::load(section);

	m_pmt_radius = READ_IF_EXISTS(pSettings, r_float, section, "Tele_Find_Radius", 10.f);
	m_pmt_object_min_mass = READ_IF_EXISTS(pSettings, r_float, section, "Tele_Object_Min_Mass", 40.f);
	m_pmt_object_max_mass = READ_IF_EXISTS(pSettings, r_float, section, "Tele_Object_Max_Mass", 500.f);
	m_pmt_object_count = READ_IF_EXISTS(pSettings, r_u32, section, "Tele_Object_Count", 10);
	m_pmt_time_to_hold = READ_IF_EXISTS(pSettings, r_u32, section, "Tele_Hold_Time", 3000);
	m_pmt_time_to_wait = READ_IF_EXISTS(pSettings, r_u32, section, "Tele_Wait_Time", 3000);
	m_pmt_time_to_wait_in_objects = READ_IF_EXISTS(pSettings, r_u32, section, "Tele_Delay_Between_Objects_Time", 500);
	m_pmt_distance = READ_IF_EXISTS(pSettings, r_float, section, "Tele_Distance", 50.f);
	m_pmt_object_height = READ_IF_EXISTS(pSettings, r_float, section, "Tele_Object_Height", 10.f);
	m_pmt_time_object_keep = READ_IF_EXISTS(pSettings, r_u32, section, "Tele_Time_Object_Keep", 10000);
	m_pmt_raise_speed = READ_IF_EXISTS(pSettings, r_float, section, "Tele_Raise_Speed", 3.f);
	m_pmt_raise_time_to_wait_in_objects = READ_IF_EXISTS(pSettings, r_u32, section,
	                                                     "Tele_Delay_Between_Objects_Raise_Time", 500);
	m_pmt_fly_velocity = READ_IF_EXISTS(pSettings, r_float, section, "Tele_Fly_Velocity", 30.f);
	m_pmt_object_collision_damage = READ_IF_EXISTS(pSettings, r_float, section, "Tele_Collision_Damage", 0.5f);
	::Sound->create(m_sound_tele_hold, pSettings->r_string(section, "sound_tele_hold"), st_Effect, SOUND_TYPE_WORLD);
	::Sound->create(m_sound_tele_throw, pSettings->r_string(section, "sound_tele_throw"), st_Effect, SOUND_TYPE_WORLD);

	m_state = eWait;
	m_time = 0;
	m_time_next = 0;
}

void CPolterTele::update_frame()
{
	inherited::update_frame();
}

void CPolterTele::update_schedule()
{
	inherited::update_schedule();

	if (!m_object->g_Alive() || m_object->get_actor_ignore())
		return;

	const CEntityAlive* enemy = m_object->EnemyMan.get_enemy();
	if (!enemy)
		return;

	Fvector const enemy_pos = enemy->Position();
	float const dist2enemy = enemy_pos.distance_to(m_object->Position());

	if (dist2enemy > m_pmt_distance)
		return;

	if (m_object->get_current_detection_level() < m_object->get_detection_success_level())
		return;

	switch (m_state)
	{
	case eStartRaiseObjects:
		if (m_time + m_time_next < time())
		{
			if (!tele_raise_objects())
				m_state = eRaisingObjects;

			m_time = time();
			m_time_next = m_pmt_raise_time_to_wait_in_objects / 2 + Random.randI(
				m_pmt_raise_time_to_wait_in_objects / 2);
		}

		if (m_state == eStartRaiseObjects)
		{
			if (m_object->CTelekinesis::get_objects_count() >= m_pmt_object_count)
			{
				m_state = eRaisingObjects;
				m_time = time();
			}
		}

		break;
	case eRaisingObjects:
		if (m_time + m_pmt_time_to_hold > time())
			break;

		m_time = time();
		m_time_next = 0;
		m_state = eFireObjects;
	case eFireObjects:
		if (m_time + m_time_next < time())
		{
			tele_fire_objects();

			m_time = time();
			m_time_next = m_pmt_time_to_wait_in_objects / 2 + Random.randI(m_pmt_time_to_wait_in_objects / 2);
		}

		if (m_object->CTelekinesis::get_objects_count() == 0)
		{
			m_state = eWait;
			m_time = time();
		}
		break;
	case eWait:
		if (m_time + m_pmt_time_to_wait < time())
		{
			m_time_next = 0;
			m_state = eStartRaiseObjects;
		}
		break;
	}
}

//////////////////////////////////////////////////////////////////////////
// Выбор подходящих объектов для телекинеза
//////////////////////////////////////////////////////////////////////////
class best_object_predicate
{
	Fvector enemy_pos;
	Fvector monster_pos;
public:
	best_object_predicate(const Fvector& m_pos, const Fvector& pos)
	{
		monster_pos = m_pos;
		enemy_pos = pos;
	}

	bool operator()(const CGameObject* tpObject1, const CGameObject* tpObject2) const
	{
		float dist1 = monster_pos.distance_to(tpObject1->Position());
		float dist2 = enemy_pos.distance_to(tpObject2->Position());
		float dist3 = enemy_pos.distance_to(monster_pos);

		return ((dist1 < dist3) && (dist2 > dist3));
	};
};

class best_object_predicate2
{
	Fvector enemy_pos;
	Fvector monster_pos;
public:
	typedef CObject* CObject_ptr;

	best_object_predicate2(const Fvector& m_pos, const Fvector& pos)
	{
		monster_pos = m_pos;
		enemy_pos = pos;
	}

	bool operator()(const CObject_ptr& tpObject1, const CObject_ptr& tpObject2) const
	{
		float dist1 = enemy_pos.distance_to(tpObject1->Position());
		float dist2 = enemy_pos.distance_to(tpObject2->Position());

		return (dist1 < dist2);
	};
};

//////////////////////////////////////////////////////////////////////////

bool CPolterTele::trace_object(CObject* obj, const Fvector& target)
{
	Fvector trace_from;
	obj->Center(trace_from);

	Fvector dir;
	float range;
	dir.sub(target, trace_from);

	range = dir.magnitude();
	if (range < 0.0001f)
		return false;

	dir.normalize();

	collide::rq_result l_rq;
	if (Level().ObjectSpace.RayPick(trace_from, dir, range, collide::rqtBoth, l_rq, obj))
	{
		if (l_rq.O == Actor()) return true;
		if (l_rq.O && xrr_is_player_dummy(l_rq.O->ID())) return true;
	}

	return false;
}

extern BOOL g_telekinetic_objects_include_corpses;
void CPolterTele::tele_find_objects(xr_vector<CObject*>& objects, const Fvector& pos)
{
	m_nearest.clear_not_free();
	Level().ObjectSpace.GetNearest(m_nearest, pos, m_pmt_radius, NULL);

	for (u32 i = 0; i < m_nearest.size(); i++)
	{
		CPhysicsShellHolder* obj = smart_cast<CPhysicsShellHolder *>(m_nearest[i]);
		CCustomMonster* custom_monster = smart_cast<CCustomMonster *>(m_nearest[i]);
		CInventoryItem* itm = smart_cast<CInventoryItem*>(m_nearest[i]);
		if (!obj ||
			!obj->PPhysicsShell() ||
			!obj->PPhysicsShell()->isActive() ||
			custom_monster && (!g_telekinetic_objects_include_corpses || custom_monster->g_Alive()) ||
			(obj->spawn_ini() && obj->spawn_ini()->section_exist("ph_heavy")) ||
			(obj->m_pPhysicsShell->getMass() < m_pmt_object_min_mass) ||
			(obj->m_pPhysicsShell->getMass() > m_pmt_object_max_mass) ||
			(obj == m_object) ||
			m_object->CTelekinesis::is_active_object(obj) ||
			!obj->m_pPhysicsShell->get_ApplyByGravity() ||
			// xrRazom: vanilla predicate is (itm && itm->IsQuestItem()); in an
			// active co-op session artefacts are additionally excluded — they ride
			// their own sync channel and is_physics_prop keeps them off
			// PHYS_STATE_BULK, so a grabbed artefact's flight would never
			// replicate to peers.
			(itm && (itm->IsQuestItem()
			         || (xrr_session_active() && smart_cast<CArtefact*>(obj)))))
			continue;


		const CEntityAlive* enemy = m_object->EnemyMan.get_enemy();
		if (!enemy) enemy = Actor();
		if (!enemy) continue;

		Fvector center;
		const_cast<CEntityAlive*>(enemy)->Center(center);

		if (trace_object(obj, center) || trace_object(obj, get_head_position(const_cast<CEntityAlive*>(enemy))))
			objects.push_back(obj);
	}
}

bool CPolterTele::tele_raise_objects()
{
	const CEntityAlive* enemy = m_object->EnemyMan.get_enemy();
	if (!enemy) return true;
	Fvector const enemy_pos = enemy->Position();

	xr_vector<CObject*> tele_objects;
	tele_objects.reserve(20);

	tele_find_objects(tele_objects, enemy_pos);
	tele_find_objects(tele_objects, m_object->Position());

	float dist = enemy_pos.distance_to(m_object->Position());
	Fvector dir;
	dir.sub(enemy_pos, m_object->Position());
	dir.normalize();

	Fvector pos;
	pos.mad(m_object->Position(), dir, dist / 2.f);
	tele_find_objects(tele_objects, pos);

	std::sort(tele_objects.begin(), tele_objects.end(),
	          best_object_predicate2(m_object->Position(), enemy_pos));

	// оставить уникальные объекты
	tele_objects.erase(
		std::unique(
			tele_objects.begin(),
			tele_objects.end()
		),
		tele_objects.end()
	);

	// оставить необходимое количество объектов
	//if (tele_objects.size() > m_pmt_tele_object_count) tele_objects.resize	(m_pmt_tele_object_count);

	//// активировать
	//for (u32 i=0; i<tele_objects.size(); i++) {
	//	CPhysicsShellHolder *obj = smart_cast<CPhysicsShellHolder *>(tele_objects[i]);

	//	// применить телекинез на объект
	//	bool	rotate = false;

	//	CTelekinesis::activate		(obj, m_pmt_tele_raise_speed, m_pmt_tele_object_height, m_pmt_tele_time_object_keep, rotate);
	//}

	if (!tele_objects.empty())
	{
		CPhysicsShellHolder* obj = smart_cast<CPhysicsShellHolder *>(tele_objects[0]);

		// применить телекинез на объект
		bool rotate = false;

		CTelekineticObject* tele_obj = m_object->CTelekinesis::activate(obj, m_pmt_raise_speed, m_pmt_object_height,
		                                                                m_pmt_time_object_keep, rotate);
		tele_obj->set_sound(m_sound_tele_hold, m_sound_tele_throw);
		xrr_tele_on_activate(m_object->ID(), obj->ID(), 1, m_pmt_object_height);

		return true;
	}

	return false;
}

struct SCollisionHitCallback :
	public ICollisionHitCallback

{
	//	CollisionHitCallbackFun				*m_collision_hit_callback																																						;
	CPoltergeist* m_object;
	float m_pmt_object_collision_damage;
    bool done = false;

	SCollisionHitCallback(CPoltergeist* obj, float pmt_object_collision_damage):
		m_object(obj), m_pmt_object_collision_damage(pmt_object_collision_damage)
	{
		VERIFY(obj);
	}

	void call(CObject*& obj, float min_cs, float max_cs, float& cs, float& hl, ICollisionDamageInfo* di) override
	{
        if (done) return;
        done = true;

        obj = nullptr;

        if (cs > min_cs * 0.5f)
        {
            hl = m_pmt_object_collision_damage;
            obj = m_object;
        }

		di->SetInitiated();
	}
};

void CPolterTele::tele_fire_objects()
{
	for (u32 i = 0; i < m_object->CTelekinesis::get_objects_total_count(); i++)
	{
		CTelekineticObject tele_object = m_object->CTelekinesis::get_object_by_index(i);
		//if (tele_object.get_state() != TS_Fire) {
		if ((tele_object.get_state() == TS_Raise) || (tele_object.get_state() == TS_Keep))
		{
			// xrRazom: target the current enemy (may be a peer proxy), not Actor() unconditionally
			const CEntityAlive* enemy = m_object->EnemyMan.get_enemy();
			if (!enemy) return;
			CPhysicsShellHolder* hobj = tele_object.get_object();
			VERIFY(hobj);

			const Fvector enemy_pos = get_head_position(const_cast<CEntityAlive*>(enemy));
			const float fire_time = hobj->Position().distance_to(enemy_pos) / m_pmt_fly_velocity;
			hobj->set_collision_hit_callback(xr_new<SCollisionHitCallback>(m_object, m_pmt_object_collision_damage));
			m_object->CTelekinesis::fire_t(hobj, enemy_pos, fire_time);
			xrr_tele_on_fire_t(m_object->ID(), hobj->ID(),
			                   enemy_pos.x, enemy_pos.y, enemy_pos.z, fire_time);
			return;
		}
	}
}
