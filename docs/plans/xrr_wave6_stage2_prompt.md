# Prompt — Wave 6, Stage 2: the T1/T2/T3 folded fix

Written 2026-07-28, after stage 1 shipped (`2f6e32fe1`).

---

## Task

Implement **Stage 2 of Wave 6** on branch `refactor/shared-id-space-refactor`.

**Read `docs/plans/xrr_wave6_reparent_verb.md` §6.1 first** — Q1–Q5 are the whole
design. §7's stage table row 2 is the scope line. Everything below is either an
anchor re-measured today or a correction to that doc.

**No wire change. No proto bump. `XRR_PROTOCOL_VERSION` stays 65.**

---

## What this stage is

One defect with a false premise behind it: *"flCanSave=FALSE means the engine
handles the avatar for free"* — false for avatars, so xrRazom compensates by
explicitly destroying avatar-held entities at teardown, and routes that destroy
through the **gameplay** event path, which is network-hooked.

**§6.1 Q5's hunk order is load-bearing. Do not reorder it.**

1. **Fix `can_save` first.** `CSE_ALifeCreatureActor::can_save()` is a hard
   `return true` (`xrServer_Objects_ALife_Monsters.h:350`), and `CXrrPeerAvatar`
   registers as that class — so a stale avatar survives a save as a permanently
   offline, invisible CSE that still burns its id. Deferring to the base is
   behaviour-identical for vanilla actor persistence (`CSE_ALifeObject`'s ctor
   does `m_flags.one()`, so `flCanSave` is TRUE by default and nothing clears it
   on the real actor). A `CXrrPeerAvatar`-level override is fine if you want zero
   vanilla surface.

   ⚠ **`can_save()` also decides alife control** (`alife_simulator_base.cpp:250`),
   and the two xrRazom spawn sites set the flag on **opposite sides of
   `switch_online`**: `xrr_peer_proxy.cpp:546` sets it *after* (deliberately — its
   comment says "so it's save-path only, never the create() `m_bALifeControl`
   branch"), `xrr_mirror_spawn.cpp:186` sets it *before*. Evaluate against both
   orderings and against `entity_Destroy`'s `m_bALifeControl` branch.

2. **Then delete `begin_level_teardown`'s weapon release loop**
   (`xrr_mirror_registry.cpp:250-257`). Not before — today it is an accidental
   partial workaround for (1) on the peer.

3. **Keep the torch's `enable(false)`**, as a **new teardown-only helper**. Its
   real obligation is a release-build `R_ASSERT(attached_objects().empty())`
   (`attachment_owner.cpp:52`), which is separable from its destroy. Do not edit
   `release_torch` — it has six call sites and you would change five other
   behaviours. `release_prop` destroys no entity at all.

**Also folded in: T9** — `xrr_mirror_spawn.cpp`'s grenade spawn (~`:590`, in
`drain_pending_grenades`) is the only parentless mirror spawn of eight that does
not set `flCanSave = FALSE`. One line, for uniformity.

**T8 is already done — do not redo it.** Stage 0 shipped the
`s_pending_peer_destroys` id+section fingerprint and its enqueue/drain `Msg`
pair, and it measured clean (0 mismatches over ~8000 enqueues). §6.1's "T8 folds
in here" is stale.

---

## Corrections to §6.1 you need before starting

- **Q3: two of the three arguments for the release loop are wrong**, and must not
  end up in the commit message. `begin_level_teardown`'s own comment is refuted at
  the line (a weapon parented to its stalker at unload is the *ordinary vanilla
  state*, and `"incorrect destroy sequence"` is a bare `Msg` with no action
  attached). "Same end state" is **not** proven independently — the two paths
  converge only *because* fixing (1) sets `m_bALifeControl = false`. The strongest
  real argument is that on the quit-to-menu path `begin_level_teardown` runs only
  via phase 2, *after* `remove_objects`, so it cannot be preventing the crash its
  comment describes.
- **There IS a hard crash in that window:** `CLevel::ClearAllObjects`
  `GE_OWNERSHIP_REJECT`s every parented CObject and then
  `FATAL("pObj->H_Parent()==NULL")` in single-player — a **release-build FATAL**.
  It does not weaken the deletion case, but the gate must watch for it.
- **`release_weapon` now has two other call sites, not three.** Stage 1 deleted
  the `xrr_world_items.cpp` one. Remaining: `xrr_mirror_registry.cpp`,
  `xrr_mirror_spawn.cpp` — both untouched by a loop-only change.

---

## Gate (in-game, before any commit)

**Host + 2 peers.** Exercise: host level transition, host save-load, peer
disconnect.

PASS =

1. **Zero `lease grant: id N already taken locally` naming an `xrr_avatar` id or
   one of its children** after the reload. **This is the stage's real metric and
   it is live: measured 8 lines / 4 unique ids on 2026-07-28** — the avatar, its
   `device_pda`, and **two** avatar-held fallback weapons. Expect the avatar and
   PDA to clear. The two weapons are **stage 3's** duplication bug and may
   survive; judge them separately rather than failing the stage on them.
2. Zero `FATAL("pObj->H_Parent()==NULL")`.
3. No new `"incorrect destroy sequence"` lines.
4. No new crashes, no `WORLD-BUILD DIVERGENT`, `fingerprint_mismatch` stays 0.

> ⚠ **§6.1 Q5's "zero `WorldItemRemove BLOCKED` on either peer" is STRUCK.** It
> was measured at 4 and 14 in two ordinary sessions; it tracks how much container
> looting the players did, not correctness (every blocked item was destroyed
> correctly by the container channel in the same millisecond). Gating on it would
> fail a good build.

**Gate tooling exists**: `C:\Users\riabk\wave6-s0\tools\wave6-stage0-gate.ps1`
parses every marker above, attributes lines per machine, and diffs against a
saved baseline. Extend it rather than re-grepping.

⚠ **Peer 2's install is on a stale build and `build.ps1` does not deploy to it.**
`D:\Games\Anomaly xrRazom Peer - Copy\` must be hand-updated before the run, or
its log answers a different question. Compare `bin\AnomalyDX11AVX.exe` timestamps
across all three installs first. This stage genuinely needs the three-machine
shape (the peer-disconnect arm is T3).

---

## Constraints

- **The user triggers builds.** Never run `build.ps1` or MSBuild.
- **Do not commit before the user has tested in-game.**
- Engine-side edits stay behind `xrr_engine_bridge.h` predicates; the baseline
  path must be unchanged when xrRazom is inactive.
- Logs: `D:/Games/Anomaly xrRazom{, Peer, Peer - Copy}/appdata/logs/`. **The
  engine truncates on every launch** — archive between sessions only if asked.
  The log fully flushes only on a clean exit (main menu → Quit).

## Traps this refactor has already paid for

- **Line numbers go stale fast.** The anchors above were re-measured today;
  re-measure anything else before quoting it.
- **An exclusion is not an identification.** State what the logs *prove*
  separately from what you suspect. Several confidently-argued theories have been
  published during this refactor, each corrected by a log line rather than by
  more code reading.
- **Check which metric you are counting.** Two different messages contain the
  phrase "taken locally" (`xrr_mirror_map.cpp` vs `xrr_id_space.cpp`); conflating
  them produced a wrong gate number for stage 1. Stage 2's metric is the
  `xrr_id_space.cpp` one — `lease grant: id N already taken locally`.
- **Report honestly.** Stage 1's headline change turned out to be dead code, and
  saying so plainly was worth more than the change. If a hunk here turns out to
  fix nothing, say that.
