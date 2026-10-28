# Multithreading track

`develop-mt` runs themrdemonized's multithreaded Modded Exes engine
(`all-in-one-vs2022-wpo-mt`), merged in release by release. This folder holds what the track
*decides* and what each merge *did*. How the MT engine *behaves* lives in `docs/engine/` with the
rest of the engine knowledge, so each fact has one home.

| Doc | What it holds |
| --- | --- |
| [decisions.md](decisions.md) | Standing decisions with their reasons and reopen criteria, plus the open unscheduled items |
| [upstream/00_plan.md](upstream/00_plan.md) | The merge procedure: what to merge, prescribed conflict resolutions, the checks every batch runs, the batch-doc template |
| `upstream/NN_<release>.md` | One record per merged release: what it brought, the conflicts, what touches xrRazom, the test gate |
| [upstream/known_defects.md](upstream/known_defects.md) | Upstream and xrRazom defects found across the merges that still hold, are fixed, or were withdrawn |

MT engine behaviour, by subject:
- [threads-timing.md](../engine/threads-timing.md): the frame and its worker threads; which xrRazom
  code runs on a worker; the threading console variables and what diverges between machines; the
  level loader; frame time during a join; merging the MT upstream.
- [actor-avatar-npc.md](../engine/actor-avatar-npc.md): NPC refresh (crows, the scheduler interval,
  `CalculateBonesThread` and the host's bubbles around peers), and actor-anchored sites.
- [networking.md](../engine/networking.md): the network threads, the dispatch pumps, and the gates
  around a level transition.

The July 2026 stage plans, diagnoses and agent prompts that used to live here were deleted after
their facts had been re-checked against the code and moved into the docs above. `git log --
docs/mt/` still has them.
