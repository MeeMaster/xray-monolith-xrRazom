# Package T — memory notes (MT / upstream)

Memory dir: `C:\Users\riabk\.claude\projects\D--Playground-prison-xray-monolith-xrRazom\memory\`.
Checked against HEAD `27ab18a62`. Proposals only; no memory file was edited.

Other notes citing the targets: a grep for `upstream_delta_2026-08-27`, `upstream_contribution_candidates`
and `docs/mt/` finds only `project-upstream-mt-release-merges.md` (the audit + known_defects),
`project-modelpool-prefetch-race-crash.md` (known_defects, valid), `project-mounted-gun-sync.md`
(known_defects X9/X13, valid) and `memory-index-project-history.md` line 10 (dead 100/108/109).
No note cites `upstream_contribution_candidates`.

## 1. project-upstream-mt-release-merges.md — needs a rewrite

Fact check:

| Fact | Tree says | Where else |
| --- | --- | --- |
| 9.12 campaign closed 2026-09-30 | true (`576a9cec3`) | 00_plan header, 07 |
| 10.11 merged as `91ae14ff9`, SPAWN_VERSION 128–129 fix folded in | true | 08 |
| follow-ups `c7d582ea6..7594083f7`, batch closed `1dfb6e873` | true, all ancestors | 08 |
| develop-mt ff'd to `7594083f7` "(not pushed)" | **stale**: `7594083f7` is an ancestor of the local `origin/develop-mt` ref; only `cc88cc3dd` is ahead | — |
| proto 145 "unbuilt" | **stale**: `f6713460f`; host `D:\Games\Anomaly xrRazom` exe 2026-10-29, its log, the GAMMA host (`D:\Anomaly`) and GAMMA peer logs all print `protocol 145` | 08 follow-ups |
| "Open: GAMMA run" | **ran, outcome unconfirmed**: GAMMA host log 2026-10-30 03:05 (cwd `D:\Anomaly\bin`) `HELLO accepted … nick=pes`, protocol 145; also 2026-10-29 archived log. Ask the user | 08 test gate (still "not exercised") |
| four must-land commits | all landed (SSRS `c7d582ea6`, step_manager in merge `91ae14ff9`, fingerprint `e16586e58`, callback_set `42d25822f`) | 08 |
| "Open user choices: footstep bubble = cvar vs 50 m; proto bump" | **decided**: cvar taken (08 step_manager resolution), bump done `f6713460f` | 08 |
| "apply the 08 doc's updates to known_defects only after that merge lands" | **done** (`1dfb6e873`, known_defects header "Updated for 2026.10.11 at `7594083f7`") | known_defects |
| policy: full merges, MT merge commit, one per release, ff-only | duplicated | decisions.md, 00_plan §3 |
| new projects / `engine-vs2022.sln` / LNK1181 | duplicated | 00_plan §5.10 |
| "diff-of-diffs survived ≠ correct (step_manager/SSRS)" | duplicated in substance | 00_plan §5.1, 08 "Overlap files" |
| "confirm the companion reached the install before trusting a test log" | **memory-only** (03/05 test gates show it as history, no rule) | — |
| PRs 772/773 = next batch | true (present locally, not ancestors) | 08 |
| Why: `docs/audits/upstream_delta_2026-08-27.md` | **dead link** (audit being deleted) | decisions.md |

Proposed new text (body; frontmatter `description` →
`"Upstream MT merges: develop-mt based on 2026.10.11 (91ae14ff9, pushed); next batch PRs 772/773; open: confirm the 10.11 GAMMA session"`):

```
develop-mt is based on upstream MT release 2026.10.11 (merge `91ae14ff9`, follow-ups through
`7594083f7`, pushed). Procedure, batch records and defects: `docs/mt/upstream/00_plan.md`,
`NN_<release>.md`, `known_defects.md`. Next batch's head: PR 772 `f1e5557a1`, PR 773 `f768576c0`.

Open: the 10.11 GAMMA gate. A GAMMA host + peer session on protocol 145 ran 2026-10-29/30
(peer `pes`); the user has not said how it went, so 08's test gate still reads "not exercised".

Lessons the docs don't hold as rules:
- Before trusting a merge test log, confirm the companion gamedata reached the install (the 7.22
  and 8.9 runs used a stale companion pack, so their script side went untested).

**Why:** user rejected cherry-picking; the decision is `docs/mt/decisions.md`, "Upstream is merged
release by release".

**How to apply:** don't argue for cherry-picking; follow 00_plan §3–§5 and §7 for the next release.
See [[feedback-never-contact-upstream]], [[feedback-commit-directly-to-develop]].
```

(The two GAMMA-run sentences assume the user does not confirm before the edit; if they confirm a
pass, write "Gate passed 2026-10-30 (user)" and drop the Open line.)

MEMORY.md index line to match:
`- [Upstream MT release merges](project-upstream-mt-release-merges.md) — develop-mt based on 2026.10.11 (91ae14ff9, pushed); open: confirm the 10.11 GAMMA session.`

## 2. project-modelpool-prefetch-race-crash.md — one stale fact

| Fact | Tree says | Where else |
| --- | --- | --- |
| crash 2026-10-01, mechanism (Pool/Registry unlocked, prefetch thread) | consistent | known_defects U28 (full) |
| upstream tried/reverted a Pool lock (`ae249aca5`/`c4e70f846`) | not re-checked | known_defects U28 |
| fix `2455735d6`, `PoolLock`, thread_local flags, deletes out of `ModelsLock` | true (`ModelPool.cpp`, ancestor) | known_defects U28 |
| "not built, not run in-game" | **stale**: in every build since; the 3DSS note records the 2026-10-05 peer exe as including it | known_defects U28 says the same (contradiction C5) |
| residuals: no ref on `Base`; `~CLevel` doesn't join; U29 open | consistent | known_defects U28/U29 |
| `spawn_antifreeze 0` mitigation; `prefetched_models` never cleared | memory-only (mitigation); U28 | — |
| `check-cpp.ps1` cannot parse a render TU — use `cl /Zs` with R4 includes + `USE_DX11;XRRENDER_R4_EXPORTS` | **memory-only**, tooling fact | — |
| logs/dump archive path | memory-only | — |

Proposed changes:
- description: `"… PoolLock fix 2455735d6 in every build since 2026-10-05; efficacy unconfirmed."`
- replace "Fix committed 2026-10-01 as 2455735d6 (not built, not run in-game; Fable review: approve,
  minor follow-ups applied; U29 motions container + `~CLevel` join still open)." with:
  `Fix 2455735d6 (2026-10-01) has shipped in every build since 2026-10-05; no CModelPool fault has been reported, but nobody has confirmed it in a long GAMMA session. U29 (motions container) and the ~CLevel join are still open.`
- Everything mechanism-level is duplicated by U28; the note could shrink to the mitigation, the
  render-TU `cl /Zs` trick, the archive path and a pointer to U28. Optional.

## 3. project-3dss-reticle-shader-uaf-crash.md — no change needed

Facts verified: `CRenderTarget::phase_3DSSReticle` exists (`rendertarget_phase_nightvision.cpp`,
called from `r4_rendertarget_phase_combine.cpp`); `r__dsgraph_build.cpp` scope-lens `case 3` pushes
to `mapScopeHUDSorted`; both candidate rows exist in `docs/plans/code_issues_to_revalidate.md`
(shader registry resurrection race, shader swap while `g_bRendering`); `docs/gamma/mods/3dss.md`
"Open" carries the crash. Duplicated: the open item and candidates (3dss.md + code_issues).
Memory-only: exe timestamp, archive path, the three offered fix options. Already handled by
package G (`memory_G_mods.md`) — no T proposal.

## 4. feedback-never-contact-upstream.md — no change needed

Rule is duplicated in `docs/mt/decisions.md` ("Agents never contact upstream") and 00_plan header.
Valid as a behavioural rule; the "Why" (user said so 2026-09-29) is memory-only. Keep.

## 5. memory-index-project-history.md line 10 — dead citations

`docs/mt/100`, `108`, `109` were deleted in `883292e67`. Where their content went:
- bones peer bubble mechanism → `docs/engine/actor-avatar-npc.md` ("xrRazom: on the host, the pass
  also runs around every peer") and `docs/guides/npc_mirror_sync.md` (fidelity table row "Bone
  computation (MT)", "Bones matter for AI, not only for drawing").
- AI-dullness: 108 was marked **RESOLVED** (root cause found, fix confirmed 2026-07-08) — not an
  open item.
- The July A/B side items — 109's 100 m true-sphere vs box-corner near tier "flagged for the in-game
  A/B", 100's `monster_stuck_fix 1` A/B and the crowed dog with no `UpdateCL` — survive nowhere in
  `docs/` (grep hits only the `monster_stuck_fix` cvar row in threads-timing.md).

Proposed line 10:

```
How these work: `docs/guides/npc_mirror_sync.md` (the per-peer NPC stream, sim bubble and scope tier, fire/reload replay, hits both ways, player-owned hit perks, monster abilities, telekinesis, helis, meet/talk/wounded dialog, co-op companions, teardown; open items in its known gaps); the host's bones bubble around peers in `docs/engine/actor-avatar-npc.md`. The July MT A/B leftovers (bones near-tier shape, `monster_stuck_fix 1`) were not carried forward — `git log -- docs/mt/` before `883292e67`.
```

(If the user wants the A/B leftovers tracked, they belong as one line in npc_mirror_sync.md known
gaps — user's call; they are unverified hunches from July, not defects.)
