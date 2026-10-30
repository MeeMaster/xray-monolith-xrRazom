# Contradictions — package T, `docs/audits/upstream_contribution_candidates_2026-10-12.md`

Checked against HEAD `27ab18a62`; upstream baseline `871e24912`. "Doc" = the audit unless a code comment
is named.

1. **§A #20 (R1 LOD clear).**
   Doc says: `c57a6324c` is a vanilla fix upstream still lacks (`FStaticRender_Loader.cpp`).
   Code does: the clear is gone — `c6fc54347` (2026-08-28, before the audit) removed it because the
   three containers do not exist on MT, and `CRender::level_Unload`'s `GMBase.clear()` →
   `RGraph.clear()` → `clear_lods()` already empties `mapLOD`. Not a candidate. Settled.

2. **L2 framing.**
   Doc says: the `|| !xrr_zone_state_is_remote()` term leaks particles in solo/host, "the bug the
   commit set out to fix".
   Code does: `fdddf4c77` was written on ST, where vanilla was an unconditional `PlayIdleParticles()`
   and the term kept solo byte-identical; it targeted the peer leak. Upstream MT independently fixed the
   solo leak (`034bcccb9`, `if (IsEnabled())`) and merge `450270b66` kept our line, undoing that fix
   on MT. The effect claim is right; the mechanism is a merge regression. Settled.

3. **L4 commit attribution.**
   Doc says: `3029e05a5` and follow-ups (poltergeist + controller).
   Code does: the poltergeist drift is `3029e05a5` (and `53c875c4c`); the `controller_psy_hit.cpp` /
   `CController::net_Relcase` drift is `17f7d3036`. Settled.

4. **L6 — code comment vs code.**
   `CWeapon::shedule_Scale` comment (`Weapon.cpp`) says: "the -1 sentinel keeps peer / single-player on
   the exact vanilla distance/200 path".
   Code does: any weapon with `H_Parent()` returns `dist(camera, owner)/200`; vanilla
   `CObject::shedule_Scale` uses the weapon's own `Position()`. Only the peer substitution is gated.
   The audit is right; the comment is false. Settled.

5. **L9 fix vs code rationale.**
   Doc says: fix = "Gate on session".
   Code does: `xrr_note_name_translation` (`sync/xrr_news_i18n.cpp`) states it is ungated on purpose —
   "names translate at NPC load, often before the session starts, so the map must fill regardless".
   Not settled: a session gate would break the news-name rebuild for names translated before hosting;
   the user decides between "accepted cost" and a different design (e.g. a lazy fill). Stopped here.

6. **"Minor": `CMapManager::Update` — code comment vs code.**
   `map_manager.cpp` comment says: "CMapLocation::Update asserts it is called at most once per frame".
   Code does: `CMapLocation::Update` (`map_location.cpp`) early-returns `true` when
   `m_cached.m_updatedFrame == Device.dwFrame`; no assert. The audit is right; the comment is false.
   Settled.

7. **L1 third commit.**
   Doc says: `f91c15cdf`, `fafbefdb5`, `9c52e88cc`.
   Code does: the override terms come from `f91c15cdf` (early-return) and `fafbefdb5`
   (`SelectVelocities` skip); `9c52e88cc` is a wip commit that touched `select_animation` (mirror
   diagnostics, since removed). Minor. Settled.

8. **L11 commit list incomplete.**
   Doc says: `9bb4c2e4c`, `f0539eac1`.
   Code does: the relaxed-safemode torso overlay in `CActor::g_SetAnimation` comes from `fa63c5331`; the
   strapped-weapon-as-unarmed pose in the same function also applies to the solo actor's body. Settled
   (an addition, not a conflict).

9. **§A #9 status.**
   Doc says: "ST only — MT still owed".
   Code does: the MT commit is `059b4ab01`, a cherry-pick of ST `ec0bed52f` whose body still says "MT
   still owed"; no MT test record found. Not verifiable statically — test status is the user's.
