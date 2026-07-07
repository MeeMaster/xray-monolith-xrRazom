#include "stdafx.h"
#include "EngineThreading.h"
#include "CustomHUD.h"
#include "IGame_Persistent.h"
#include "IGame_Level.h"
#include "Rain.h"
#include "../../xrCDB/ISpatial.h"
#include "../../xrCDB/Frustum.h"
#include "Render.h"
#include "Irenderable.h"
#include "../../Include/xrRender/Kinematics.h"
#include "xrRazom/core/xrr_engine_bridge.h"   // xrRazom: xrr_peer_anchors — co-op bones-radius parity (doc-108/109)
#include <unordered_set>

// xrRazom: peer bones-bubble radius. Sized to the peer crow system's reach
// (XRR_PEER_CROW_RADIUS, xrr_mirror_registry.cpp — keep in sync) so every NPC
// forced to per-frame UpdateCL for a peer also gets per-frame bones — the
// invariant whose absence was the doc-108 bug. Deliberately NOT the live
// `ik_calc_dist` cvar (IK-LOD semantics, user-tunable 50-150) — retuning that
// knob must not silently resize the co-op bubble. Vanilla's own any-angle
// off-screen allowance for the host camera is 250 m (the distSq cull below);
// that is the parity ceiling if long-range peer symptoms ever surface.
static const float XRR_PEER_BONES_RADIUS    = 100.f;
static const float XRR_PEER_BONES_RADIUS_SQ = XRR_PEER_BONES_RADIUS * XRR_PEER_BONES_RADIUS;
// Scoped sightline tier: while a peer is glassing, extend bones down a thin
// forward cone — the peer-side analog of the host's own frustum→fog_distance
// branch (a scoped host gets full bones on anything on-screen out to fog).
// Geometry mirrors the crow scope tier (XRR_PEER_SCOPE_CROW_RADIUS_SQ /
// XRR_PEER_SCOPE_CROW_COS2, xrr_mirror_registry.cpp — keep the three in sync):
// scope-crowed NPCs run per-frame UpdateCL, so without this their host-side
// IK root motion integrates on frozen bones — the doc-108 mismatch, visible
// through a scope. Capped at fog_distance like the host branch.
static const float XRR_PEER_SCOPE_BONES_RADIUS = 600.f;
static const float XRR_PEER_SCOPE_BONES_COS2   = 0.933f;   // cos(15 deg)^2 → ~30 deg wedge

BOOL mt_Scheduler = TRUE;
BOOL mt_SchedulerRT = FALSE;

void XRay::Engine::PreRenderThread()
{
	PROF_THREAD("Secondary Task 1");

	if (g_pGamePersistent && g_pGamePersistent->pEnvironment && g_pGamePersistent->pEnvironment->eff_Rain)
	{
		PROF_EVENT("CEffect_Rain::UpdateItems");
		g_pGamePersistent->pEnvironment->eff_Rain->UpdateItems();
	}

	if (g_pGamePersistent && Device.ParticleWorkerCallback)
	{
		PROF_EVENT("Process Particles");
		Device.ParticleWorkerCallback();
	}
}

void XRay::Engine::PreRenderPostTransformsThread()
{
    PROF_THREAD("Secondary Task 1.1");
    {
        PROF_EVENT("seqParallelRender");
        for (auto& it : Device.seqParallelRender)
            it();
    }
}

struct SpatialSnapshot
{
	ISpatialShared ptr;
    IKinematics* pKin;
    float distSq;

    SpatialSnapshot(ISpatialShared _ptr, IKinematics* _pKin, float _distSq) : ptr(_ptr), pKin(_pKin), distSq(_distSq) {};
};
void XRay::Engine::CalculateBonesThread()
{
	PROF_THREAD("Secondary Task 3");

	PROF_EVENT("CalculateBones");

	if (!g_SpatialSpace) return;
	if (Device.Paused()) return;
	if (!psDeviceFlags.test(rsDrawDynamic)) return;
	if (!g_pGameLevel || !g_pGameLevel->bReady) return;
	if (!g_pGameLevel->CurrentEntity()) return;

	static CFrustum ViewBase;
	ViewBase.CreateFromMatrix(Device.mFullTransform_saved, FRUSTUM_P_LRTB | FRUSTUM_P_FAR);

	static xr_vector<ISpatialShared> spatials = {};
    spatials.clear();
	g_SpatialSpace->q_sphere(
		spatials,
		ISpatial_DB::O_ORDERED,
		STYPE_RENDERABLE + STYPE_RENDERABLESHADOW + STYPE_PARTICLE + STYPE_LIGHTSOURCE,
		Device.vCameraPosition_saved,
		g_pGamePersistent->Environment().CurrentEnv->fog_distance
	);

	static xr_vector<SpatialSnapshot> spatialsSnapshot;
	spatialsSnapshot.clear();
	{
		for (ISpatialShared spatial : spatials)
		{
			if (!spatial)
				continue;

            float distSq = Device.vCameraPosition_saved.distance_to_sqr(spatial->spatial.sphere.P);
			if (!ViewBase.testSphere_dirty(spatial->spatial.sphere.P, spatial->spatial.sphere.R))
			{
				if (distSq > 62500.f)//250 m
					continue;
			}
				
			spatial->spatial_updatesector();

            if
            (
                (spatial->spatial.type & (STYPE_PARTICLE | STYPE_LIGHTSOURCE)) ||
                !(spatial->spatial.type & (STYPE_RENDERABLE | STYPE_RENDERABLESHADOW))
            )
                continue;

            auto renderable = spatial->dcast_Renderable();
            if (!(renderable && renderable->renderable.visual))
                continue;

            IKinematics* pKin = renderable->renderable.visual->dcast_PKinematics();
            if (!pKin)
                continue;

			spatialsSnapshot.emplace_back(spatial, pKin, distSq);
		}
	}

	// xrRazom (doc-108): the query above is centered purely on the HOST camera —
	// an NPC near a remote peer never enters it and gets zero bone updates this
	// pass, every frame, unconditionally (frozen eye/aim bones, stale IK-driven
	// root motion) regardless of think-rate or crow status. Mirror this pass's
	// own AI-serving component — the any-angle sphere (the 250 m fallback above),
	// not the frustum wedge: host-side bones feed direction-agnostic simulation
	// inputs (eye/aim matrices, IK root motion — an NPC behind the peer engaging
	// it needs them just as much), and the peer's *screen* never reads host bones
	// at all (its mirrors' bones are computed peer-side by its own render pass).
	// So: per active peer, an isotropic near sphere admitted unconditionally (the
	// off-screen/250 m cull is host-camera-relative and meaningless here), plus —
	// while that peer is scoped — a thin forward sightline out to the scope reach,
	// mirroring the host's own frustum branch. No-op with no active session
	// (xrr_peer_anchors returns 0).
	static XrrPeerAnchor s_xrr_peers[8];
	const u32 xrr_peer_count = xrr_peer_anchors(s_xrr_peers, 8);
	if (xrr_peer_count)
	{
		static std::unordered_set<void*> s_xrr_seen;
		s_xrr_seen.clear();
		s_xrr_seen.reserve(spatialsSnapshot.size());
		for (const auto& s : spatialsSnapshot)
			s_xrr_seen.insert(s.ptr.get());

		const float xrr_fog = g_pGamePersistent->Environment().CurrentEnv->fog_distance;

		static xr_vector<ISpatialShared> xrr_peer_spatials;
		for (u32 pi = 0; pi < xrr_peer_count; ++pi)
		{
			const XrrPeerAnchor& peer = s_xrr_peers[pi];

			// Unknown facing → no cone to build; fall back to the near sphere only
			// (same rule as crow_classify's unknown-facing branch).
			const bool  scoped   = peer.scoped && (peer.fwd.x != 0.f || peer.fwd.z != 0.f);
			float       reach    = XRR_PEER_BONES_RADIUS;
			if (scoped)
			{
				const float scope_reach = (xrr_fog < XRR_PEER_SCOPE_BONES_RADIUS) ? xrr_fog : XRR_PEER_SCOPE_BONES_RADIUS;
				if (scope_reach > reach) reach = scope_reach;
			}
			const float reach_sq = reach * reach;

			g_SpatialSpace->q_sphere(
				xrr_peer_spatials,
				ISpatial_DB::O_ORDERED,
				STYPE_RENDERABLE + STYPE_RENDERABLESHADOW,
				peer.pos,
				reach
			);

			for (ISpatialShared spatial : xrr_peer_spatials)
			{
				if (!spatial || s_xrr_seen.count(spatial.get()))
					continue;   // null, or already admitted by the host camera / an earlier peer

				// Near sphere: any angle. Beyond it, only the scoped sightline
				// admits (sqrt-free horizontal cone, same math as crow_classify).
				Fvector to;
				to.sub(spatial->spatial.sphere.P, peer.pos);
				const float d_sq = to.square_magnitude();
				if (d_sq >= XRR_PEER_BONES_RADIUS_SQ)
				{
					if (!scoped || d_sq > reach_sq)
						continue;   // includes q_sphere's box-corner overshoot
					const float dot = to.x * peer.fwd.x + to.z * peer.fwd.z;
					if (dot <= 0.f)
						continue;   // behind the peer
					const float horiz_sq = to.x * to.x + to.z * to.z;
					if (dot * dot < XRR_PEER_SCOPE_BONES_COS2 * horiz_sq)
						continue;   // outside the ~30 deg sightline
				}

				spatial->spatial_updatesector();

				if
				(
					(spatial->spatial.type & (STYPE_PARTICLE | STYPE_LIGHTSOURCE)) ||
					!(spatial->spatial.type & (STYPE_RENDERABLE | STYPE_RENDERABLESHADOW))
				)
					continue;

				auto renderable = spatial->dcast_Renderable();
				if (!(renderable && renderable->renderable.visual))
					continue;

				IKinematics* pKin = renderable->renderable.visual->dcast_PKinematics();
				if (!pKin)
					continue;

				s_xrr_seen.insert(spatial.get());

				// Sort key = distance to the viewer that admitted it (the peer,
				// not the host camera) — keeps the nearest-first order meaningful
				// for these entries if a per-frame budget cap is ever added.
				spatialsSnapshot.emplace_back(spatial, pKin, d_sq);
			}
		}
	}

	static auto sortFunc = [](const SpatialSnapshot& _1, const SpatialSnapshot& _2) noexcept
	{
		return _1.distSq < _2.distSq;
	};
	std::sort(spatialsSnapshot.begin(), spatialsSnapshot.end(), sortFunc);

    for (const auto& snapshot : spatialsSnapshot)
        snapshot.pKin->CalculateBones(TRUE);
}

extern BOOL psLua_ParallelGC;
int psLua_ParallelGC_CallAmount = 25;
void XRay::Engine::GameThread()
{
	PROF_THREAD("Secondary Task 2")
		
	// we has granted permission to execute
	if (g_hud)
	{
		PROF_EVENT("g_hud OnFrameMT");
		g_hud->OnFrameMT();
	}

	if (g_pGameLevel && g_pGameLevel->bReady)
	{
		PROF_EVENT("SoundEvent_Dispatch");
		g_pGameLevel->SoundEvent_Dispatch();
	}

	if (!Device.Paused())
	{
		if (mt_Scheduler)
		{
			PROF_EVENT("Sheduler Deferred");
            if (mt_SchedulerRT)
            {
                ::Engine.Sheduler.Update();
            }
            else
            {
                ::Engine.Sheduler.UpdateDeferred();
                ::Engine.Sheduler.UpdateFinalize();
            }
		}
	}

	{
		PROF_EVENT("seqParallel");
		for (u32 pit = 0; pit < Device.seqParallel.size(); pit++)
			Device.seqParallel[pit]();
		Device.seqParallel.clear();
	}

    // demonized: While Renderer prepares frame and GPU renders it, use time opportunity to repeatedly call Lua GC with small step value
    // Reduces stutters since less work will be done in main GC step or no work at all
    static auto LuaGC = []()
    {
        PROF_EVENT("seqLuaGC");
        // Do at least once
        do
        {
            Device.LuaGCCount++;
            if (Device.LuaGC() == 1) // 1 informs that GC cycle is complete
            {
                Device.LuaGCDone = true;
                break;
            }

        } while (Device.isRendering && Device.LuaGCCount < psLua_ParallelGC_CallAmount);
    };
    if (psLua_ParallelGC && Device.LuaGC)
        Device.secondary_tasks.run(LuaGC);

	{
		PROF_EVENT("seqFrameMT");
		Device.seqFrameMT.Process(rp_Frame);
	}
}
