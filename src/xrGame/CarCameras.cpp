#include "stdafx.h"
#pragma hdrstop
#ifdef DEBUG

#include "PHDebug.h"
#include "../xrphysics/iphworld.h"
#endif
#include "alife_space.h"
#include "hit.h"
#include "PHDestroyable.h"
#include "car.h"
#include "actor.h"
#include "cameralook.h"
#include "camerafirsteye.h"
#include "level.h"
#include "../xrEngine/cameramanager.h"

#ifdef CAR_NEW
#include "../Include/xrRender/Kinematics.h"
#endif

bool CCar::HUDView() const
{
	return active_camera->tag == ectFirst;
}

void CCar::cam_Update(float dt, float fov)
{
	cam_UpdateSeat(dt, fov, OwnerActor(), 0);
}

// The camera set is shared: each machine's view belongs to the seat its own actor holds.
void CCar::cam_UpdateSeat(float dt, float fov, CActor* viewer, int seat)
{
#ifdef DEBUG
	VERIFY(!physics_world()->Processing());
#endif
	Fvector P, Da;
	Da.set(0, 0, 0);
	//bool							owner = !!Owner();

#ifdef CAR_NEW
    u16 bone_id = seat ? BI_NONE : GetCameraBone();
	if (bone_id != BI_NONE)
	{
		Fvector D = Fvector().set(0, 0, 0);
		CCameraBase *cam = Camera();
		switch (cam->tag)
		{
		case ectFirst:
		{
			Fmatrix xfm = Visual()->dcast_PKinematics()->LL_GetTransform(bone_id);
			XFORM().transform_tiny(P, xfm.c);
			if (m_remote_control == false)
			{
				if (viewer)
					viewer->Orientation().yaw = -cam->yaw;
				if (viewer)
					viewer->Orientation().pitch = -cam->pitch;
			}
		}
		break;
		case ectChase:
		case ectFree:
		{
			XFORM().transform_tiny(P, m_camera_position);
		}
		break;
		}

		cam->f_fov = fov / GetZoomFactor();
		cam->Update(P, D);
		Level().Cameras().UpdateFromCamera(cam);
		return;
	}
#endif

	Fvector cam_pos = m_camera_position;
	if (seat > 0 && active_camera->tag == ectFirst)
		cam_pos.add(m_seats[seat - 1].cam_offset);
	XFORM().transform_tiny(P, cam_pos);

	switch (active_camera->tag)
	{
	case ectFirst:
		// rotate head
		if (viewer) viewer->Orientation().yaw = -active_camera->yaw;
		if (viewer) viewer->Orientation().pitch = -active_camera->pitch;
		break;
	case ectChase: break;
	case ectFree: break;
	}
	active_camera->f_fov = fov;
	active_camera->Update(P, Da);
	Level().Cameras().UpdateFromCamera(active_camera);
}

void CCar::OnCameraChange(int type)
{
	// The camera is this machine's view: hide its own occupant, never another seat's.
	CActor* viewer = (SeatOf(g_actor) >= 0) ? g_actor : NULL;
	if (viewer)
	{
		if (type == ectFirst)
		{
#ifdef CAR_NEW
			if (m_remote_control)
			{
				viewer->setVisible(TRUE);
			}
			else
			{
				viewer->setVisible(FALSE);
			}
#else
			viewer->setVisible(FALSE);
#endif
		}
		else if (active_camera->tag == ectFirst)
		{
			viewer->setVisible(TRUE);
		}
	}

	if (!active_camera || active_camera->tag != type)
	{
		active_camera = camera[type];
		if (ectFree == type)
		{
			Fvector xyz;
			XFORM().getXYZi(xyz);
			active_camera->yaw = xyz.y;
		}
	}
}
