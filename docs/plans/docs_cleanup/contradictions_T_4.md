# Package T — contradictions, part 4 (docs/mt)

Doc says / code (or tree) does. Anchors are file + function.

**C1 — "enforced by absence" names `psDeviceFlags`.**
- Doc: `docs/mt/decisions.md` (first decision) and `docs/engine/threads-timing.md` "Threading console
  variables" ("xrRazom: nothing forces a threading variable off…"): no xrRazom code reads or writes
  `g_mt_config`, `psDeviceFlags` or an `mt_*` variable.
- Code: `src/xrGame/xrRazom/net/xrr_perf_probe.cpp` `xrr_probe_frame` reads `psDeviceFlags`
  (`rsConstantFPS`, `rsStatistic`); `src/xrGame/xrRazom/net/xrr_net_manager.cpp`
  `xrr_force_always_active` / `xrr_restore_always_active` write `psDeviceFlags2` (`rsAlwaysActive`).
  None is a threading bit, so the decision holds; the sentence does not.
- Proposed text (both docs): "nothing under `src/xrGame/xrRazom` reads or writes `g_mt_config`, an
  `mt_*` variable or a threading bit of `psDeviceFlags` (`mtSound`, `mtPhysics`, `mtNetwork`,
  `mtParticles`)."

**C2 — far-plane anchor.**
- Doc: `decisions.md` "Open, not scheduled", last item: `CCustomMonster::Exec_Visibility` uses the
  online distance as its far plane.
- Code: the read is in `CCustomMonster::update_range_fov` (`CustomMonster.cpp`), reached from
  `eye_pp_s1` (which `Exec_Visibility` runs) and `UpdateCamera`. Item itself still open.
- Proposed: "(`CCustomMonster::update_range_fov` uses the online distance as the view far plane)".

**C3 — 07's "left for separate work" items are fixed.**
- Doc: `docs/mt/upstream/07_2026.9.12.md` "Our follow-up commits": `add_cam_effector` wrapper drops
  the return value; the peer hit relay applies monster fx for any Wound/Strike hit.
- Code: `xrr_patch_effects.script` `level.add_cam_effector` wrapper returns `length` (`74771081c`);
  `xrr_rpc_npc_hit.cpp` gates the fx on `smart_cast<CBaseMonster*>(attacker)` (`892ce8213`).
  `known_defects.md` already lists both as fixed; the fov-only relay (X1) still holds.
- Proposed: append "— fixed later: `74771081c`, `892ce8213`; the fov-only relay is X1 in
  known_defects.md."

**C4 — README base release.**
- Doc: `README.md` "The engine is based on upstream Modded Exes MT release **2026.9.12**".
- Tree: `871e24912` (MT 2026.10.11) and tag `2026.10.11` (`c57fe5b9f`) are ancestors of HEAD.
  00_plan §8 ("say 'based on …' where a reader looks") was not repeated for 10.11.
- Same axis, stale: `00_plan.md` header ("Next release: 08…"), `docs/README.md` row for
  `upstream/00_plan.md` ("7.6 → 9.12 … fast-forwarded 2026-09-30") and row for
  `audits/upstream_delta_2026-08-27.md` (being deleted). Outside this package's write set — list only.

**C5 — U28 "not yet built or run".**
- Doc: `known_defects.md` U28 "Fix applied 2026-10-01, not yet built or run"; memory
  `project-modelpool-prefetch-race-crash.md` "not built or run".
- Tree/evidence: `2455735d6` is an ancestor of every build since; `PoolLock` is in
  `ModelPool.cpp` (`CModelPool::Create` etc.); the 3DSS memory note records the 2026-10-05 peer exe
  as including it; current installs run protocol 145. So it is built and running; efficacy (no
  `CModelPool` fault in long GAMMA sessions) is unverified. known_defects is another agent's file —
  handed over here.
- Proposed: "built and in every release since 2026-10-05; efficacy not confirmed."

**C6 — 08 stale sentences (history doc, low priority).**
- "Behaviour touching xrRazom": "Unverified that the vanilla graph has the `y04_pole` vertices" —
  settled by 08's own test gate (`+4 edges`, 5345 vertices).
- "Worth using": "Our wrapper currently swallows it — F1" — fixed by `42d25822f`.
