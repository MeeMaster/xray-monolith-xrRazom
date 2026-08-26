# Scoped player-identity swap for the before-hit dispatch

**Status:** design, not started. Written 2026-08-26.
**Scope:** GAMMA mod compat — the `shit.draftsman == "the player"` gate class.
**Verdict up front:** a dispatch-wide scoped swap of `db.actor` + `AC_ID`
(composed with the existing `IsStalker` class swap) is sound and fixes the
class structurally — **but only** together with one C++ prerequisite
(weapon-id fidelity on relayed hits, else it *introduces* crashes) and
per-mod opt-outs for three mods whose handlers apply player-personal
effects (else it *introduces* silent misdirection). Both are enumerated
below; neither is optional.

---

## 1. The gap

GAMMA mod code identifies "the player" by actor identity:
`shit.draftsman:id() == AC_ID` or `== db.actor:id()` inside the
`npc_on_before_hit` / `monster_on_before_hit` handlers. In co-op only the
host's own actor is `db.actor`; a peer's hit arrives on the host with
`draftsman` = that peer's `CXrrPeerAvatar` (CActorMP-derived, distinct
clsid, id ≠ 0), so every such gate misjudges the peer. Most mods then
silently skip a bonus (parity drift); two zero the damage outright
(blockers, §4 rows 1–2).

The class became visible after commit `65b51f5ae` (avatar
`character_community` fix): before it the avatar read as "monster" and the
worst offender (`grok_no_npc_friendly_fire`) bailed early. That commit is
correct and stays.

Facts the design rests on (all verified in-tree / in the GAMMA install):

- `AC_ID = 0` is a constant in `_g.script:51`; the actor's id is always 0.
  So `draftsman:id() == 0` comparisons are the *same* gate written
  differently — and are **unreachable by any global swap** (§6).
- The engine resolves the dispatcher functors **fresh on every hit**
  (`ai().script_engine().functor("_G.CAI_Stalker__BeforeHitCallback", …)`
  with a local functor — `ai_stalker_fire.cpp:434`,
  `base_monster.cpp:517`). Replacing the `_G` global from a patch therefore
  intercepts; the value-capture gotcha that bites `RegisterScriptCallback`
  wraps does not apply here.
- No mod in the class captures `AC_ID` into a local/upvalue
  (grepped: no `local … = AC_ID` anywhere under the MO2 root), and none
  captures `db.actor` early either: file-scope capture is impossible (nil
  at script-load time), and every audited gate body (§4) reads `db.actor`
  at call time. That is an audited-population fact, not a structural
  guarantee — a late capture (into an upvalue during `on_game_start`, say)
  is possible in principle, and re-checking for it is part of the
  new-subscriber audit (§5). For the current set, the swap is visible to
  every gate at the moment it evaluates.
- Anomaly's `IsStalker` (`_g.script:2798`) **includes the actor clsids**
  (`clsid.script_actor`, `clsid.actor`). The real actor passes it; the
  avatar does not. An identity stand-in must therefore also pass
  `IsStalker`, i.e. the new swap composes the existing class swap
  (`XrrAvatarAwareCall`) rather than sitting beside it.

## 2. Dispatch anatomy — where the swap runs and why host-side only

Peer side: both hit paths relay **before** any local callback and return —
`CAI_Stalker::Hit` (`ai_stalker_fire.cpp:283`) and `CBaseMonster::Hit`
(`base_monster.cpp:476`) call `xrr_send_peer_npc_hit` and bail. The peer
process never dispatches before-hit for its own shots. **The host dispatch
is the only gate**, confirmed for both the stalker and the monster shape.

Host side, two arrival paths — the swap must cover both, which is why it
belongs at the *dispatcher*, not inside the RPC handler:

1. **Relayed hits** — `xrr_handle_peer_npc_hit` (`xrr_rpc_npc_hit.cpp`)
   resolves the avatar as `SHit.who` and calls `target->Hit(&hit)`.
2. **Native engine hits** — objects the avatar owns on the host produce
   hits without any relay (a transferred grenade's explosion, physics
   impacts). `draftsman` is the avatar there too.

Wrap points, and the two deliberately excluded:

| functor | wrapped? | why |
| --- | --- | --- |
| `_G.CAI_Stalker__BeforeHitCallback` | **yes** | dispatches `npc_on_before_hit` |
| `_G.CBaseMonster__BeforeHitCallback` | **yes** | dispatches `monster_on_before_hit` |
| `_G.CActor__BeforeHitCallback` | no | The avatar never appears as `draftsman` there: hits *on* the avatar are swallowed by `CXrrPeerAvatar::Hit` (relay, no inherited call — `xrr_peer_avatar.cpp:1095`), and peer→host PvP hits are applied with self-attack semantics (`who` = the victim actor, `xrr_rpc_npc_hit.cpp` PEER_ACTOR_HIT). The one native case — a peer's grenade wounding the host — *should* read as an external hit, not a self-hit: swapping there would wrongly engage self-hit gates (e.g. PBA's `af_elektron` ignores self-hits). Excluding it is semantically right, not just convenient. |
| `_G.CPseudoGigant__BeforeHitCallback` | no | the attacker is the gigant by construction; a player is never `draftsman` |

## 3. The mechanism

All in `xrr_patch_common.script`, beside `call_with_proxy_isstalker` /
`patch_character_community_avatar`, whose shape it reuses.

**3a. Scoped identity helper** — the identity analogue of the class swap:

```lua
-- Run `fn` with player identity pointed at `avatar`: _G.db.actor and
-- _G.AC_ID answer as the avatar, and (composed) IsStalker admits it —
-- the real actor passes IsStalker, so its stand-in must too.
-- Nesting-safe: saves the *current* values, restores them on any exit.
-- No pcall of our own: call_with_proxy_isstalker already pcalls and
-- restores IsStalker, returning (ok, result) — so this call always
-- returns, both globals are restored, and THEN the error re-raises.
local function call_with_player_identity(avatar, fn, ...)
    local saved_actor, saved_ac_id = db.actor, _G.AC_ID
    db.actor, _G.AC_ID = avatar, avatar:id()
    local ok, result = call_with_proxy_isstalker(fn, ...)
    db.actor, _G.AC_ID = saved_actor, saved_ac_id
    if not ok then error(result) end   -- fail as loudly as vanilla
    return result
end
_G.XrrPlayerIdentityCall = call_with_player_identity
```

**Return contract — why the plumbing above is single-layer.** The engine
invokes both dispatchers as `luabind::functor<bool>` and **discards the
hit** when the return is false/nil (`if (!funct(...)) return;` —
`ai_stalker_fire.cpp:436`, `base_monster.cpp:519`), so the wrapper must
hand back the handler's boolean verbatim. Wrapping
`call_with_proxy_isstalker` in a second `pcall` would bind the *inner*
`ok` as the result — handler errors would surface as a silent
hit-discard and the re-raise branch would be unreachable. One layer:
consume the helper's `(ok, result)` pair directly, as above.

**3b. Dispatcher wrap** — engages only when the attacker is a player dummy:

```lua
local function wrap_before_hit_dispatcher(name)
    local orig = _G[name]
    _G[name] = function(victim, shit, bone_id)
        local d = shit and shit.draftsman
        if d and XrrPlayers():IsPlayerDummy(d:id()) then
            return call_with_player_identity(d, orig, victim, shit, bone_id)
        end
        return orig(victim, shit, bone_id)
    end
end
wrap_before_hit_dispatcher("CAI_Stalker__BeforeHitCallback")
wrap_before_hit_dispatcher("CBaseMonster__BeforeHitCallback")
```

`IsPlayerDummy` is false for every id in solo and on peers' own dispatches,
so the wrapper falls through to the original everywhere except a host
processing a player-dummy-attributed hit — the same no-session-no-behaviour
pattern every existing patch uses. The engine-side files are untouched;
byte-for-byte vanilla holds.

Installed once from `xrr_callbacks.on_game_start` like the rest of
`xrr_patch_common` — after every mod script has loaded, so a mod that
replaces a `_G.*BeforeHitCallback` global at file scope is captured as
`orig` and composed *under* the wrap rather than clobbering it. (The
fresh-per-hit functor resolution makes late installation effective; this
ordering is what makes it also safe against mod-side dispatcher
replacements.)

**Both globals, atomically, plus the class swap — why no narrower cut works:**

- `AC_ID` alone: misses the `db.actor:id()` half of the class — including
  both blockers — *and* actively misfires PBA: its gate would pass while
  `process_artefacts` (which passes `db.actor` and iterates the host's
  cached equipped-perk registry) still hands the **host's** artefacts to
  the peer's hit.
- `db.actor` alone: misses the `AC_ID` half (hxf, PBA gates, haru,
  peace-zone, NTA, half_damage).
- Without the composed `IsStalker` swap, any post-gate
  `IsStalker(draftsman)` branch treats the stand-in differently from the
  real actor (which passes it).

**3c. C++ prerequisite — weapon-id fidelity (must ship first).**
Relayed hits are built with the `SHit` value ctor → `weaponID = 0`
(`Hit.cpp`), and `level.object_by_id(0)` is **the host actor object, not
nil**. Today no handler dereferences it (the identity gates all fail
first). The swap unlocks those bodies: grok_bo would do
`wpn = level.object_by_id(0)` → the actor → `IsGrenade` false → ini reads
on section `"actor"` → arithmetic on nil → script error escalating through
the luabind functor. So, in `xrr_handle_peer_npc_hit`, set
`hit.weaponID` = the avatar's `inventory().ActiveItem()` id (the avatar
carries the peer's mirrored active weapon, `xrr_peer_avatar.cpp`), falling
back to `0xFFFF` (→ nil in Lua, which the handlers' nil-checks already
handle) when the avatar holds nothing **or is in strapped mode** — in
strapped mode the holstered weapon deliberately *stays* `ActiveItem` so it
renders on the back (`xrr_peer_avatar.cpp`), so without the guard a
bare-handed peer's melee hit would carry the strapped rifle's id into
grok_bo's ballistics and row 9's `wpn:section()`. Known approximation:
the id is resolved at apply time, so a weapon switch in flight (~RTT) or
a mid slot-switch (`ActiveItem` briefly the outgoing weapon) can mislabel
the weapon for a moment — bounded and cosmetic. In steady state this is
*more* vanilla-faithful, not less — vanilla actor hits always carry the
real weapon id — and it lives entirely inside the co-op-only RPC path.
It also improves the GBOOBS damage model for peers as a side effect
(§4 row 4).

## 4. Per-handler audit (the core)

Method: `grep -rn draftsman` over the MO2 root, filtered to the active
`G.A.M.M.A` profile (`modlist.txt`, top = highest priority), audited on the
**winning copy** of each script (`visual_memory_manager` →
290-Atmospherics-Latest; `arti_jamming` → Unjam Reload; `haru_skills` →
Skill System Balance; `perk_based_artefacts` → Artefacts Reinvention;
`grok_bo` → Close Quarter Combat; `grok_additional_storyline_npc_invincible`
→ Additional Storylines fixes). Every handler body read in full around its
gate; verdicts are for the swap **with** the weapon-id prerequisite.

### 4a. Becomes CORRECT (world-facing effect; the host owns the world)

| # | mod / handler | gate | what the peer gains | notes |
| --- | --- | --- | --- | --- |
| 1 | **G.A.M.M.A. No NPC Friendly Fire** `npc_on_before_hit` | `db.actor` | THE blocker: peer's gate takes the actor-exempt early return; damage no longer zeroed, relations no longer force-reset | the planned dedicated per-mod patch becomes redundant if this ships (kept independent per the brief; whichever lands second is dropped) |
| 2 | **G.A.M.M.A. Additional Storylines fixes** `grok_additional_storyline_npc_invincible` | `db.actor` | second, unlisted blocker: the fall-through branch is `shit.power = 0` — today a peer **cannot damage any storyline NPC at all**. Under the swap the peer gets the same 0.10/0.01 scaling as the host; `get_actor_true_community()` resolves against the swapped `db.actor`, i.e. per-peer faction | verify in test that the avatar's plain community form ("dolg") satisfies `is_factions_enemies` the way the stripped `actor_*` form does |
| 3 | **51- Tougher important NPCs** `npc_on_before_hit` | `AC_ID` | peer damage vs companions/important NPCs scaled like the host's (`PLAYER_*_DMG`); post-gate `IsMonster(draftsman)` branch: avatar fails it exactly as the actor does | pure `shit.power` scaling |
| 4 | **G.A.M.M.A. Close Quarter Combat** `grok_bo` `npc_/monster_on_before_hit` | `db.actor` | full GBOOBS ballistics (ammo, distance from `draftsman` position ≈ avatar ≈ peer, bone mults) applied to peer shots — today peers do un-remodelled damage, the largest silent parity drift in the set | **requires §3c**; without it: crash. Barrel-condition factor reads the host-local `barrel_con` cache — wrong-player data, bounded (condition ∈ sane range); acceptable, noted in §7 |
| 5 | **160- Military not attacked by duty at Rostok** `gameplay_peace_zone` | `AC_ID` | peer shooting dolg-friendlies in the Bar sets the shared crime flag, as the host would | consequence path (`on_enemy_eval`) is actor-gated but degrades correctly for peers |
| 6 | **290- Atmospherics (winning `visual_memory_manager`)** `npc_on_before_hit` | `db.actor` | NPCs mark the peer's victims + squad as alerted — stealth awareness reacts to peer shots | host-side AI memory; identical body in all three carrier mods |
| 7 | **281- Axes Remodel** `half_damage` | `AC_ID` | one-handed-axe damage nerf applies to peers; `db.actor:active_item()` / `:active_detector()` resolve on the avatar, whose active weapon and detector are mirrored (`ensure_detector`, `xrr_peer_avatar.cpp`) | worst case (detector not mirrored at that instant): inert, not wrong |
| 8 | **403- New Tasks** `tasks_gambling_with_life` `monster_on_before_hit` | `AC_ID` | peer axe strikes classify bloodsuckers exactly like host strikes — consistent with the committed party-aware NTA direction (`xrr_patch_nta`); this task and the next are the two NTA triggers that patch does **not** yet cover, and the swap covers them for free | |
| 9 | **403- New Tasks** `tasks_the_living_fire` `npc_on_before_hit` | `AC_ID` | peer can trigger the Prometheus encounter | endgame branch reads `wpn:section()` with no nil-check; with §3c the id resolves to the mirrored weapon whenever the peer holds one — same residual bare-handed risk vanilla has for the actor |

### 4b. WRONG under the swap → per-mod opt-out required

The failure mode the brief predicted: player-personal effects, silently
misdirected. The avatar is CActor-derived so nothing errors — state just
lands on the wrong player or the wrong process. Opt-outs are trivial
because the swap does **not** disguise the avatar's nature: `draftsman` is
still the avatar object, and `XrrPlayers():IsPlayerDummy(shit.draftsman:id())`
still answers truthfully inside the window. Each opt-out is a value-keyed
re-register (unregister the module's public handler, register a wrapper
that early-returns for dummy draftsmen — restoring today's behaviour),
one per-mod patch file per CLAUDE.md.

| # | mod / handler | what goes wrong under a bare swap | opt-out effect |
| --- | --- | --- | --- |
| 10 | **G.A.M.M.A. Skill System Balance** `haru_skills.creature_on_before_hit` | peer melee grants **the host's** skill store strength/endurance XP (`increase_skill` writes host-process state, incl. `exec_console_cmd` side effects); peer melee damage scaled by the *host's* strength stat | back to status quo (peer melee unbonused); routing peer XP to the peer is effect-routing, §7 |
| 11 | **G.A.M.M.A. Artefacts Reinvention** `perk_based_artefacts` `npc_/monster_on_before_hit` | `process_artefacts` iterates the module's cached registry of the **host's equipped perks** and passes the (swapped) avatar as `actor`: host offensive perks proc on peer hits, and perk bodies mutate the *avatar* (`set_condition`, `change_power` on mirrored items — fighting peer-authoritative state). Also removes in-window reachability of PBA's forged `s_hit.draftsman = db.actor` hits | back to status quo (no perk procs on peer hits) |
| 12 | **G.A.M.M.A. Artefacts Reinvention** moh-invisibility `enable_enemy_on_hit` (closure, registered while the perk is active) | a peer's hit breaks the **host's** invisibility perk | lowest severity of the three; opt-out via the same PBA patch |
| 13 | **G.A.M.M.A. Tutorials** `npe_gamma_tutorial_ammo_mcm.is_ammo_item_used` | peer's shot flags `ammo_spent` → host gets the ammo tutorial popup | one-shot, cosmetic; opt out for cleanliness, lowest priority |

### 4c. Unreachable by any swap — literal `0` comparisons

These read neither `AC_ID` nor `db.actor`; a global swap cannot touch them.
They keep today's behaviour (peer treated as non-player). Per-mod patches
if ever wanted; none is a blocker.

| mod | gate | drift that remains |
| --- | --- | --- |
| **G.A.M.M.A. Unjam Reload** (winning `arti_jamming`) `reduce_damage` | `id() == 0` | WPO barrel-condition damage cut skips peers — would also need peer barrel data the host doesn't have (`barrel_con` is fed by the local `actor_on_weapon_fired`) |
| **G.A.M.M.A. Killing Friends Reduces Goodwill** | `id() == 0` or companion | peers don't mark self-defence (`aggressive_npcs`); kill-path check is outside this dispatch anyway |
| **374- Stealth Kill Detection Fix** | `killer_id ~= 0` | peer stealth kills don't trigger the detection callbacks; stealth domain otherwise handled by `xrr_patch_stealth` |

### 4d. In the dispatch but indifferent (blast radius of the blanket)

Every other active subscriber of the two callbacks was read: none reads
player identity or actor-personal state inside the window.
`xcv_phantoms` (no identity read — its draftsman gate is commented out),
`drx_da_main` (draftsman compared against zone ids; avatar id never
matches; our `xrr_patch_drx_da` sits above it), `momo_multihit_fix` (keys
dedupe tables by `draftsman:id()` — per-attacker, works unchanged), our own
`xrr_patch_mines` (host-gated, no identity read), `axr_main` (registry
only). Vanilla `_g` dispatcher bodies contain no identity reads before
`SendScriptCallback`.

### 4e. Out of window / inactive

- **338- Soulslike**: records `draftsman_id` at hit time, resolves and
  compares at death-processing time — outside any dispatch window; a
  peer-caused death classifies as `Other` instead of `Self`/`Stalker`.
  Harmless; unfixable by a scoped swap by construction (stored-id,
  deferred-read pattern — worth remembering as a class limit).
- **Disabled in the active profile** (idiom matches; auto-covered if ever
  enabled, but audit first): 216-Duty Expansion, 381-Mugging Squads,
  Fuji's ISG Teleport, 133-No more companions friendly fire (this last is
  literal-0 → 4c class).
- **55- Mutants Bleeding**: gate is `draftsman == victim` (self-hit), not
  in the class. **56- Phantoms**: identity line commented out.

Net: 9 handlers become correct (including two hard blockers), 4 need
opt-outs concentrated in 3 mods, 3 are structurally out of reach, the rest
are unaffected. That distribution is what justifies the blanket (§5).

## 5. Blanket dispatch-wide swap vs per-handler allowlist — the call

**Blanket, with the three opt-outs.** The argument:

- The class is defined by a shared *idiom*, and the audit shows the idiom's
  population is ~75% world-facing (swap-correct) vs 3 mods of
  player-personal effects. An allowlist wires ~10 mods today via
  value-keyed re-registration each (the `RegisterScriptCallback`
  value-capture rule makes every allowlist entry a re-register dance), and
  every future mod in the idiom defaults to *broken for peers* — the
  status-quo drift this design exists to end. The blanket inverts the
  maintenance burden onto the small, enumerated exception set, and future
  mods default to correct.
- The blanket wraps two globals the engine re-resolves per call — no
  registry surgery at all for the main mechanism; only the opt-outs touch
  the registry.
- The exceptions are cheap and honest: the swap leaves `draftsman` itself
  untouched, so an opt-out is a two-line "is the attacker a dummy" check —
  no hidden state, no protocol.
- The risk a blanket carries — un-audited subscribers misreading the
  swapped identity — was surveyed, not assumed (§4d): the active profile's
  full subscriber list contains no further identity readers. A new mod
  install changes that surface; the config-fingerprint handshake already
  forces both machines onto the same mod set, and "audit new
  before-hit subscribers" goes into the GAMMA triage checklist.

Rejected alternatives, for the record:

- **Peer-side self-dispatch** (peer runs its own local before-hit chain for
  its own shots so player-personal mods self-credit with true local
  identity): double-executes world-facing handlers on divergent
  peer-local state (relations, crime flags, `void_pact`) and re-opens the
  relay-before-callback design that deliberately keeps mirrors dumb.
  The *idea* survives as the eventual effect-routing direction (§7), the
  implementation does not.
- **Swap inside `xrr_handle_peer_npc_hit` (C++)**: misses native
  engine-origin avatar hits (grenades), and setting/restoring Lua globals
  from C++ around a `Hit()` call is a DLL→Lua→DLL round-trip in the
  forbidden shape.

## 6. Answers to the framing questions

1. **Audit** — §4.
2. **Which globals** — both, atomically, plus the composed `IsStalker`
   swap; each narrower cut is wrong in a specific, named way (§3b).
   Capture-safety verified across the class (grep for `AC_ID` captures;
   load-order argument for `db.actor`). Literal-0 gates are the enumerated
   remainder no swap reaches (§4c).
3. **Side** — host-only in effect. Both engine hit paths on the peer relay
   and return before any callback (stalker `ai_stalker_fire.cpp:283`,
   monster `base_monster.cpp:476` — same shape, confirmed); the wrapper's
   `IsPlayerDummy` condition makes host-only true without an explicit gate.
4. **Safety** — nesting-safe (saves *current* values, so a handler that
   synchronously causes another player-attributed hit — e.g. a scripted
   retaliation — restores correctly on unwind); the helper's inner `pcall`
   (inside `call_with_proxy_isstalker`) means the call always returns, so
   both globals are restored before the error **re-raises** — a broken
   handler fails as loudly as vanilla instead of being silently swallowed
   (return contract, §3a); a yield cannot cross the luabind functor's C
   boundary (LuaJIT raises, which that pcall catches);
   entities spawned inside a handler fire their own callbacks on later
   ticks, outside the window. The window is synchronous Lua — nothing else
   interleaves.
5. **C++ vs Lua** — the swap is Lua: it manipulates Lua globals around a
   Lua dispatch, runs only per player-attributed hit (not per tick), and a
   C++ version would be a forbidden round-trip. The one C++ piece is §3c,
   which is wire/apply fidelity and belongs in the RPC handler. This also
   matches the Lua-first rule and the `XrrAvatarAwareCall` precedent.
   Blanket vs allowlist — §5.

## 7. Non-goals and deferred

- **Effect routing.** The swap fixes *gates*, not effect *destinations*.
  Player-personal effects (skill XP, artefact procs, tutorials) belong on
  the acting peer's process; the codebase already routes such credit
  per-domain (`rpc_stat_increment`, `PEER_PROGRESS_DELTA`, the
  `npc_on_death_callback` forwarding in `xrr_patch_common`). Extending
  that to haru XP / PBA procs is follow-up work per mod, on top of the
  opt-outs — not blocked by, and not blocking, this design.
- **The `npc_on_hit_callback` / `monster_on_hit_callback` surface** (the
  post-hit binder dispatch) carries the same idiom (PBA gates it on
  `who:id() ~= AC_ID`). `XrrPlayerIdentityCall` is deliberately a free
  primitive so that surface can adopt it later — after its own audit, not
  by assumption.
- **Literal-0 mods** (§4c) — per-mod patches if ever justified; none is a
  blocker; arti_jamming additionally needs data that doesn't exist
  host-side.
- **`on_enemy_eval` identity gates** (PBA moh-invisibility protects only
  `enemy:id() == AC_ID`) — different callback, already dispatched
  avatar-aware for class purposes in `xr_combat_ignore.is_enemy`; an
  identity variant there is future work.
- **Observed in passing, separate investigation:** `momo_multihit_fix`
  dedupes hits against a `hit_id` fed by `bullet_on_impact`; a relayed
  peer hit arrives with no impact event and could collide with a stale id,
  swallowing a legitimate peer hit. Pre-existing if real, unrelated to the
  swap.
- **Avatar community form** — `grok_sin_allied_to_mutants` compares
  against `"actor_greh"`; the avatar's community is the plain seeded form,
  so it stays inert even under the swap (harmless). Row 2's
  `get_actor_true_community` interaction is flagged for the test pass.

## 8. Implementation order and test gates

Order matters: **§3c (weaponID) → swap + opt-outs in the same change → per-mod follow-ups.**
Shipping the swap without §3c is a crash; without the opt-outs it is
silent misdirection. Proto bump: none (no wire-format change; §3c fills an
existing field).

Files: `xrr_rpc_npc_hit.cpp` (§3c), `xrr_patch_common.script` (helper +
dispatcher wraps), new `xrr_patch_skills.script` / `xrr_patch_pba.script` /
`xrr_patch_npe_tutorial.script` (opt-outs; one file per mod).

Gates (host + 1 peer, GAMMA):
- G1 peer shoots a neutral NPC → damage lands, relations degrade like a
  host shot (row 1); host solo behaviour unchanged.
- G2 peer shoots a storyline NPC as faction enemy → 10% damage, not 0 (row 2).
- G3 peer vs host damage parity on the same NPC/weapon/range within GBOOBS
  expectations (row 4); no script error with the peer bare-handed.
- G4 peer melee on an NPC → **no** host skill-XP change (row 10 opt-out);
  host melee still grants XP.
- G5 host wearing an offensive PBA artefact, peer shoots an NPC → no perk
  proc (row 11 opt-out); host shot still procs.
- G6 solo smoke run, session never started → no behaviour change, no log
  installs beyond the patch banners.
