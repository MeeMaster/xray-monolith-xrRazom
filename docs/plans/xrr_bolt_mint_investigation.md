# Handoff — who mints the peer's bolts?

Status: **OPEN, not started.** Small, self-contained, and it is the last
named blocker on Wave 3/4's "adopt fallbacks → 0" criterion.
Branch: `refactor/shared-id-space-wave-0` (NEVER push — design private).
Written 2026-07-27 at the end of the Stage 5 session.

---

## The question

The peer mints ~28 `bolt` entities per session from its **own** generator.
Some of those land on ids the host later wants, which is 8 of the 9 remaining
adopt fallbacks — the rows that stop `mirror_map` from being empty, which is
what Wave 3/4 needs before it can delete the map.

**Find the code that mints them.** The fix follows from the answer and is
almost certainly small; guessing at it is what wasted time in this session.

## What is measured (one join, peer log 2026-07-27 03:56)

```
bootstrap segment (pre game_loaded): 18757 fresh mints, 259 sections
      (breakdown truncated at top 40 — "… and 219 more sections (2254 mints)",
       so bolt CANNOT be ruled out of this segment from the log alone)

session end: 153 fresh mints, 48 sections
     28  bolt              <-- the target
     17  xrr_squad_beacon
     15  device_torch       (mirror-torch registry — expected)
    ~30  zone_mine_*        (anomaly respawns)
    ~25  sim_default_* / bar_*  (mirror NPCs)
      6  wpn_fake_missile
```

Adopt fallbacks in heavier sessions are consistently `bolt` at low ids —
observed 308, 309, 332, 34886 — with the occupant reported as
`reserved, NO entity (lease pool?)`.

## Ruled out — do not re-investigate

- **The gear restore.** Peer `kulya` carries 10 `bolt` + 6 `bolt_bullet`
  (confirmed by parsing `28.xrr_peers`, see below). All 16 are spawned by
  `XrrPendingRestore::try_restore` on a save load and cost **zero** fresh
  mints — they adopt the host's ids. `bolt_bullet` does not even appear in the
  session breakdown (its tail is "8 more sections, 8 mints", i.e. ≤1 each).
- **PeerDb / sidecar corruption.** The sidecar is exact. A full binary parse of
  `28.xrr_peers` consumed 40644 of 40644 bytes: `kulya` has 640 items, 10
  `bolt`, 6 `bolt_bullet` (one at `slot=6 place=1` = equipped), **0
  `device_torch` items**, zero duplicate ids — matching the player's own count
  exactly. An earlier alarm about phantom torches/bolts was a **false positive
  from a raw string count**: that file holds FOUR peers (`kulya`, `3`, `Gaben`,
  `HibiscusT`), and the four `device_torch` hits were each peer's
  `torch_section` header field, not inventory entries.
- **`CSE_ALifeHumanAbstract::spawn_supplies`.** Already returns early on a peer
  (`alife_human_abstract.cpp:86-88`), so mirror NPCs spawn no configured
  loadout. This was an earlier wrong theory; the mint census only *looked* like
  NPC inventories because of the temp-CSE issue fixed in `9cae96f98`.

## Hypotheses, in order of plausibility

1. **Per-throw regeneration.** Anomaly's bolt is effectively infinite;
   `CMissile::Throw` (Missile.cpp:593) launches `m_fake_missile` and the actor
   keeps a bolt in hand. If a fresh bolt is spawned per throw, bolts are a
   *per-action* mint, long after the lease exists — in which case neither an
   earlier lease grant nor loadout suppression helps, and the fix is to make
   that spawn draw the pool correctly (or to let it, and accept the ids are
   host-granted). Note `wpn_fake_missile: 6` in the same session; 28 does not
   divide by 6, so this is not sufficient on its own.
2. **Actor default loadout at world creation.** Would mint during
   `xrServer::Connect` → all.spawn, i.e. inside the bootstrap segment and
   before ANY xrRazom seam exists in the new world (`xrr_inject_peer_gear` at
   `net_start2` is already too late). The low ids (301–682) fit this: they are
   inside the static range, so they were handed out while the generator was
   nearly empty.
3. **Something in the Lua layer** re-supplying bolts (loadout scripts,
   `xr_logic`, quick-slot refill).

1 and 2 are not mutually exclusive and the counts suggest both.

## Proposed next step — a targeted tap

`xrr_note_fresh_id_mint(id, section)` (`core/xrr_id_space.cpp`, called from
`CALifeSimulatorBase::spawn_item` at `alife_simulator_base.cpp:110-111` only on
the vanilla-fresh path) already sees every fresh mint and its section. Add a
temporary tap there: when the section is `bolt` or `bolt_bullet`, emit a
`LogStackTrace` **capped at 4** and a one-line `Msg` uncapped.

The cap is not optional. Stage 4 shipped an uncapped `LogStackTrace` on an
event that later became bulk and froze the peer for ~3 minutes (536 symbolised
walks against a 27 MB PDB). See the Stage 4 gate round 3 notes.

Then: one short session — join, throw a few bolts deliberately, quit cleanly —
and the stack names the minter outright.

## Why it matters

Wave 3/4 deletes `mirror_map`, and its two entry criteria are now:

| criterion | state |
| --- | --- |
| Starvation | **0** |
| Adopt fallbacks | **9** — 8 `bolt` (this issue), 1 `mlr_strelok_item_01` |

`mlr_strelok_item_01` is one deterministic quest item and the recommendation is
to accept it. So this issue is the difference between "the map holds two named
classes" and "the map holds one item we chose to tolerate".

## Working constraints

- The user triggers all in-game tests. Do not run the game.
- Build with `.\build.ps1 -SkipGamedata -SkipSteamDeploy` (script-only changes:
  `-SkipBuild`). Never commit before the user has tested and said so.
- Read BOTH logs before reasoning from code — host
  `D:\Games\Anomaly xrRazom\appdata\logs\xray_riabk.log`, peer
  `D:\Games\Anomaly xrRazom Peer\appdata\logs\xray_riabk.log`. The host log
  only flushes on a clean exit; ask the user to quit before analysing.
- **Two log-reading traps hit twice each in the Stage 5 session:**
  (a) several handlers log ONLY on failure (`xrr_host_container_detach_addon`,
  the trade buy/sell path), so *silence means success* — do not read absence as
  "not exercised"; (b) raw string counts across a multi-peer file or a truncated
  census answer a different question than the one asked. Parse, don't grep.

## Related

`docs/plans/xrr_track_b_possession.md` §Stage 5 (as-built + gate) and §5
(measured Wave 1 residuals). Memory: `project_shared_id_space`,
`engine_deferred_state_seams`, `engine_vffreeid_unchecked`.
