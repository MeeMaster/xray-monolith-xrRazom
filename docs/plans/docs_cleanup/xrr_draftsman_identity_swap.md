# Ledger: `designs/avatar/xrr_draftsman_identity_swap.md`

Package E, target `docs/engine/actor-avatar-npc.md` ("### The identity swap", "## Hits",
"### Before-hit callbacks run on both machines").

## Verdict

**ABSORBED, confirmed.** Built by `af277e185` (`feat(gamma): judge peer hits as player hits in the
before-hit dispatch`). The core mechanism the target describes matches the code:
`call_with_player_identity` / `_G.XrrPlayerIdentityCall` and `patch_before_hit_identity_swap`
(`xrRazom/gamedata/scripts/xrr_patch_common.script`). Three parts of the source are stale (the code
went further or another way since); see Contradictions. The source's status line ("design, not
started") is wrong; README row says `implemented`, which is right.

## Facts to add to actor-avatar-npc.md

All under "### The identity swap" unless stated.

1. **The engine looks the dispatcher up by name on every hit, so a late `_G` replacement intercepts
   it.** `CAI_Stalker::Hit` (`ai/stalker/ai_stalker_fire.cpp`) and `CBaseMonster::Hit`
   (`ai/monsters/basemonster/base_monster.cpp`) call
   `ai().script_engine().functor("_G.CAI_Stalker__BeforeHitCallback" / "_G.CBaseMonster__BeforeHitCallback", funct)`
   into a local functor each time. `patch_before_hit_identity_swap` is installed from
   `xrr_patch_common.apply()`, which `xrr_callbacks.script`'s `on_game_start` calls after every
   mod script has loaded. So a mod that replaces either global at file scope is captured as `orig`
   and runs under the wrap.
2. **The wrap returns the dispatcher's result verbatim.** Both call sites do
   `if (!funct(...)) return;`: a false/nil return discards the hit. `call_with_player_identity` takes
   `call_with_proxy_isstalker`'s `(ok, result)` pair directly (no second `pcall`), restores
   `db.actor` and `AC_ID`, then `error(result)` on failure. A second `pcall` layer would turn a
   handler error into a silent hit discard. (The code comment above `patch_before_hit_identity_swap`
   states the return rule; the target says only "re-raises any error".)
3. **Saves and restores the current values, so it nests.** `call_with_player_identity` saves the
   `db.actor` / `AC_ID` it finds, not the vanilla ones; the `IsStalker` half is depth-counted
   (`swap_depth`, already in the target's class-test section).
4. **Only two dispatchers are wrapped** (`wrap("CAI_Stalker__BeforeHitCallback")`,
   `wrap("CBaseMonster__BeforeHitCallback")`); `CActor__BeforeHitCallback` (`CActor::Hit`,
   `Actor.cpp`) and `CPseudoGigant__BeforeHitCallback` (`CPseudoGigant::on_threaten_execute`,
   `pseudo_gigant.cpp`) are not. Put this as a decision (below).
5. **The wrap tests `XrrPlayers():IsPlayerDummy(shit.draftsman:id())` and nothing else.** It is
   false in solo and for a peer's own (id 0) draftsman, so it engages only on the host for an
   avatar-attributed hit, wherever the hit came from (relayed through `xrr_handle_peer_npc_hit`, or a
   native host-side hit whose `who` is the avatar). `draftsman` itself is left as the avatar, so a
   handler can still recognise the peer inside the window and decline. Note: unlike most
   `xrr_patch_common` wraps it is not gated on `XrrPeerCount > 0`, so solo pays one C++
   `IsPlayerDummy` call per drafted hit (no Lua garbage). Observation only.
6. **Literal `id() == 0` tests are out of the swap's reach.** `AC_ID` is the constant `0`
   (`_g.script`), so a mod that writes `draftsman:id() == 0` instead of `== AC_ID` is not rebound.
   The target already has `XrrIsPlayerId(id)` as the co-op reading; add one sentence tying the two
   together (literal-zero sites take `XrrIsPlayerId` via a rewrite or per-mod patch, as
   `xrr_silent_kills.ltx` does — see npc_mirror_sync.md's consumer table).
7. **Player-personal before-hit handlers are declined on the host, not swapped.** Under the swap a
   handler that writes local-player state (skill XP, belt perks, tutorial flags, a crime bit) would
   write the host's. The host-side declines are `xrr_patch_skills`, `xrr_patch_pba`,
   `xrr_patch_npe_tutorial`, `xrr_patch_rostok_peace_zone`, `xrr_patch_nta`; the mechanism (decline
   plus relayed hit scale) is in `guides/npc_mirror_sync.md` ("Player-owned hit perks"). Add a
   one-line cross-link from "The identity swap"; do not duplicate.
8. **Install banners** (optional, for log reading): `[xrRazom][common] before-hit dispatch: peer hits
   judged as player hits`; `INSTALL FAILED: _G.<name> missing` when a global is absent
   (`patch_before_hit_identity_swap`). npc_mirror_sync.md already lists the failure line.
9. **"## Hits", weaponID** (target subsection "Hits", the vanilla `SHit` paragraph): add that id 0 is
   the actor, so a zeroed `weaponID` resolves through `level.object_by_id(0)` to the actor rather
   than to nil — a handler that reads the weapon takes the actor for one. That is why a relay has to
   carry the real id (`XrrHitWire`, `core/xrr_hit_wire.h`, `to_shit` sets `h.weaponID`). See
   contradiction C4 for the target's current wording.

## Decisions worth keeping

Into a Decisions note under "The identity swap" (or the doc's decisions section if it has one):

- **Both globals plus the `IsStalker` swap, together.** `AC_ID` alone misses every `db.actor:id()`
  gate and lets PBA-style code pass its gate while still reading the host's `db.actor`; `db.actor`
  alone misses the `AC_ID` half; without `IsStalker` the stand-in fails a test the real actor passes
  (vanilla `IsStalker` admits `clsid.actor` / `script_actor`). Code: `call_with_player_identity`.
- **At the dispatcher, not in `xrr_handle_peer_npc_hit`.** Covers native host-side hits with the
  avatar as `who` as well as relayed ones, and setting Lua globals from C++ around `Hit()` would be a
  DLL→Lua→DLL round-trip. (The native-hit path — e.g. a peer's grenade exploding on the host — was
  not re-traced in this check.)
- **`CActor__BeforeHitCallback` is excluded on purpose.** A hit on an avatar never reaches it on the
  host: `CXrrPeerAvatar::Hit` relays (`xrr_relay_npc_hit_to_peer`, `xrr_send_peer_actor_hit`) and does
  not call the inherited `Hit`. A PvP hit is applied on the victim's machine with the victim as
  attacker (`xrr_handle_peer_actor_hit`, "Self as attacker"). Swapping there would turn an external
  hit into a self-hit for self-hit gates. `CPseudoGigant__BeforeHitCallback`: the gigant is the
  attacker by construction.
- **Blanket swap with enumerated declines, not a per-handler allowlist.** Most handlers in the idiom
  are world-facing and become correct; the exceptions are few and each is a "draftsman is a dummy"
  test in its own per-mod patch. A future mod in the idiom defaults to correct, not to broken.
  Standing rule: re-audit before-hit subscribers when the GAMMA profile changes (npc_mirror_sync.md
  already says "Re-run the sweep when the GAMMA profile changes").
- **The swap fixes gates, not effect destinations.** Player-personal effects belong on the acting
  peer's process; that is now the peer's `raise_before_hit` plus the hit-scale trailer
  (npc_mirror_sync.md). The source's "rejected: peer-side self-dispatch" is **not** a standing
  decision any more — see C5.

## Open items and where they go

- **`npc_on_hit_callback` / `monster_on_hit_callback` surface** (post-hit binder dispatch, PBA gates it
  on `who:id() ~= AC_ID`): not swapped; adopting `XrrPlayerIdentityCall` there needs its own audit.
  → actor-avatar-npc.md "The identity swap" as a known gap (one line), unless npc_mirror_sync.md's
  known gaps already carry it (not found by grep).
- **Stored-id, deferred-read pattern is unreachable by any scoped swap** (338- Soulslike records
  `draftsman_id` at hit time, classifies at death; a peer kill reads as `Other`). Class limit worth
  one line in the same known-gaps note.
- **`momo_multihit_fix` hit-id dedupe vs relayed hits** (relayed peer hit has no `bullet_on_impact`,
  may collide with a stale `hit_id`): "pre-existing if real", never investigated. → npc_mirror_sync.md
  known gaps (it already names `momo_multihit_fix` as a consumer) or
  `plans/code_issues_to_revalidate.md`; low confidence.
- **`on_enemy_eval` identity gates** (PBA moh invisibility protects only `enemy:id() == AC_ID`):
  `xrr_patch_pba`'s `moh_invisibility` copy declines peer hits breaking it but the enemy-eval side is
  still host-only. → npc_mirror_sync.md / perk_based_artefacts.md owner (package N/G); not E.
- **Row 2 test note** (`grok_additional_storyline_npc_invincible`: whether the avatar's plain
  community form satisfies `is_factions_enemies`): no test record found. → keep as a † note only if
  the target mentions this mod; it does not, so drop or hand to package G.

## In-game tested / untested

The source's gates G1–G6 have no record anywhere I could find (no memory note mentions the identity
swap; commit `af277e185` states no test). Treat the before-hit identity swap as **† untested in
record**; the target carries no tested/untested mark, so records do not disagree, they are just
silent. Ask the user before adding a †.

## Contradictions

| # | Doc says | Code does |
|---|---|---|
| C1 | Source §2 / §6.3: the peer "never dispatches before-hit for its own shots"; "the host dispatch is the only gate" | `CAI_Stalker::Hit` / `CBaseMonster::Hit` call `xrr_on_mirror_hit` (`net/xrr_rpc_npc_hit.cpp`), which runs `raise_before_hit` on the mirror for a local-actor hit. Target already describes the as-built (both machines). Stale source only; don't fold. |
| C2 | Source §3c: host sets `hit.weaponID` from the avatar's `ActiveItem()`, `0xFFFF` when empty-handed or strapped | Built that way in `af277e185`, then replaced in `2ee95b182` (#63): the sender's real `weaponID` rides in `XrrHitWire` (`core/xrr_hit_wire.h`); no `ActiveItem`/strapped logic left in `xrr_rpc_npc_hit.cpp`. Target is correct. Stale source only. |
| C3 | Source §4c: `arti_jamming` `reduce_damage` (winning copy, G.A.M.M.A. Unjam Reload) is a live literal-0 gate | Dead: in `mods\G.A.M.M.A. Unjam Reload on the same key\gamedata\scripts\arti_jamming.script` `on_game_start` the two `RegisterScriptCallback("npc_on_before_hit"/"monster_on_before_hit", …)` lines are commented out; nothing else calls `arti_jamming.npc_on_before_hit` / `reduce_damage`. The WPO copy (`140- Weapon Parts Overhaul - arti`) registers them live but is shadowed (Unjam Reload is higher in the `G.A.M.M.A` modlist). actor-avatar-npc.md does **not** name it (no `arti_jamming` hit there) — nothing to remove from the target. Side note for package G: `gamma/INVESTIGATION_RESULTS.md`'s WPO row ("before-hit executes on peer for mirrors") describes the shadowed copy. |
| C4 | Target "## Hits": the `SHit` ctors zero `weaponID`; `grok_actor_damage_balancer.actor_on_before_hit` "returns (without vetoing) when `level.object_by_id(shit.weapon_id)` is nil" — framed as what happens to a zero-weapon relay | `AC_ID = 0` (`_g.script`): `level.object_by_id(0)` is the local actor, not nil, so a zero `weaponID` does not take that nil return; the handler goes on with the actor as `wpn` (`wpn:section()`, `wpn:get_ammo_type()`, `grok_actor_damage_balancer.script`). What that then did (error vs garbage, and why BHS limb damage was skipped) is **not settleable by reading**. Recommend rewording to "does not resolve to a weapon" and leaving the mechanism of the old symptom out; ask the user if the precise old failure matters. Historical either way (the relay now carries the real id). |
| C5 | Source §5: peer-side self-dispatch is a rejected alternative (double-executes world-facing handlers) | The code now does raise the peer's own before-hit for its shots (`raise_before_hit` in `xrr_on_mirror_hit`) and discards the `CScriptHit`, sending the original hit; world-facing side effects that leak there are handled per consumer (`xrr_patch_silent_kills` etc., npc_mirror_sync.md). Don't carry the rejection into the target's decisions. |
| C6 | Source §4a row 5: `gameplay_peace_zone` becomes correct under the swap (peer sets the shared crime flag) | `xrr_patch_rostok_peace_zone.script` declines that: the host tracks crime per peer instead of letting the identity-swapped hit set the host's bit. Covered in npc_mirror_sync.md. Stale source only. |
| C7 | Source §4b rows 10–11: opt-outs restore "status quo (no bonus)" via value-keyed re-registration | `xrr_patch_skills` / `xrr_patch_pba` relay the peer's own factor (`RelayedHitScale`) and PBA declines at `process_artefacts`, not by re-registering handlers. Both covered as-built in npc_mirror_sync.md. Stale source only. |

## Inbound links (outside `docs/plans/docs_cleanup/` and `docs/audits/`)

- `docs/README.md` — designs/avatar row for `xrr_draftsman_identity_swap.md`.
- `docs/gamma/mods/zcp.md` — inline link `../../designs/avatar/xrr_draftsman_identity_swap.md`;
  repoint to `../../engine/actor-avatar-npc.md#the-identity-swap`.
- `docs/plans/docs_cleanup_scope.md` — inventory row and §6 handed row (plan doc, dies with the
  cleanup).
- No hits in `.claude/commands`, `tools/`, `src/`, `xrRazom/` or the memory folder. (Stale copies under
  `.claude/worktrees/*/` mention it; those are other worktrees, ignore.)
