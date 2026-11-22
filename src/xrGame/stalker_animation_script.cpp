////////////////////////////////////////////////////////////////////////////
//	Module 		: stalker_animation_script.cpp
//	Created 	: 25.02.2003
//  Modified 	: 19.11.2004
//	Author		: Dmitriy Iassenev
//	Description : Stalker animation manager : script animations
////////////////////////////////////////////////////////////////////////////

#include "pch_script.h"
#include "stalker_animation_manager.h"
#include "ai/stalker/ai_stalker.h"
#include "script_engine.h"
#include "game_object_space.h"
#include "script_callback_ex.h"
#include "ai_space.h"
#include "xrRazom/bridge/xrr_bridge_creatures.h"  // xrRazom

void CStalkerAnimationManager::script_play_callback(CBlend* blend)
{
	CAI_Stalker* object = (CAI_Stalker*)blend->CallbackParam;
	VERIFY(object);

	CStalkerAnimationManager& animation_manager = object->animation();
	CStalkerAnimationPair& pair = animation_manager.script();
	const SCRIPT_ANIMATIONS& animations = animation_manager.script_animations();

#if 0
	Msg							(
		"%6d Script callback [%s]",
		Device.dwTimeGlobal,
		animations.empty()
		?
		"unknown"
		:
		animation_manager.m_skeleton_animated->LL_MotionDefName_dbg(animations.front().animation())
	);
#endif

	if (
		pair.animation() &&
		!animations.empty() &&
		(pair.animation() == animations.front().animation())
	)
	{
		animation_manager.pop_script_animation();
		// xrRazom: a queue emptied here makes the planner's later clear an empty one, which
		// sends nothing; a mirror whose own pop did not fire would keep the clip.
		if (animations.empty())
			animation_manager.m_script_clear_pending = true;
	}

	animation_manager.m_call_script_callback = true;
	animation_manager.m_start_new_script_animation = true;

	pair.on_animation_end();
}

void CStalkerAnimationManager::add_script_animation(LPCSTR animation, bool hand_usage, Fvector position,
                                                    Fvector rotation, bool local_animation)
{
	const MotionID& motion = m_skeleton_animated->ID_Cycle_Safe(animation);
	if (!motion)
	{
		ai().script_engine().script_log(eLuaMessageTypeError, "There is no animation %s (object %s)!", animation,
		                                *object().cName());
		return;
	}

	//	Msg("add_script_animation %f,%f,%f %f,%f,%f local=%s [%s]",
	//		position.x,position.y,position.z, 
	//		rotation.x,rotation.y,rotation.z,
	//		local_animation ? "true" : "false",
	//		m_object->animation_movement() ? "true" : "false"
	//	);

	Fmatrix transform;
	rotation.mul(PI / 180.f);
	transform.setXYZ(rotation);
	transform.c = position;
	m_script_animations.push_back(CStalkerAnimationScript(motion, hand_usage, true, &transform, local_animation));
	send_pending_script_clear();  // xrRazom
	// xrRazom: the transform is not sent: a mirror lacks the world-position context.
	xrr_send_npc_script_anim(object().ID(), animation, 0x01u | (hand_usage ? 0x02u : 0u));
}

void CStalkerAnimationManager::add_script_animation(LPCSTR animation, bool hand_usage, bool use_movement_controller)
{
	const MotionID& motion = m_skeleton_animated->ID_Cycle_Safe(animation);
	if (!motion)
	{
		ai().script_engine().script_log(eLuaMessageTypeError, "There is no animation %s (object %s)!", animation,
		                                *object().cName());
		return;
	}

	m_script_animations.push_back(CStalkerAnimationScript(motion, hand_usage, use_movement_controller));
	// xrRazom
	send_pending_script_clear();
	xrr_send_npc_script_anim(object().ID(), animation,
	                         0x01u | (hand_usage ? 0x02u : 0u) | (use_movement_controller ? 0x04u : 0u));
}

// xrRazom: on a mirror an add appends behind the clip it still holds, so a clear owed
// from an earlier emptying must reach peers before the next add.
void CStalkerAnimationManager::send_pending_script_clear()
{
	if (!m_script_clear_pending)
		return;

	m_script_clear_pending = false;
	xrr_send_npc_script_anim_clear(object().ID());
}

void CStalkerAnimationManager::clear_script_animations()
{
	// xrRazom: here, not in the Lua clear_animations: planner transitions and
	// attach_Holder clear this queue directly. An empty clear, the common case on
	// every planner transition, sends nothing.
	if (!m_script_animations.empty())
		xrr_send_npc_script_anim_clear(object().ID());

	m_script_animations.clear();
	script().reset();
}

const CStalkerAnimationScript& CStalkerAnimationManager::assign_script_animation()
{
	VERIFY(!script_animations().empty());

	const CStalkerAnimationScript& animation = script_animations().front();
	if (animation.use_movement_controller() || script().use_animation_movement_control(
		m_skeleton_animated, animation.animation()))
		script().target_matrix(object().XFORM());

	return (script_animations().front());
}
