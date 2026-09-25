# Peer faction goodwill parity

Status: design reviewed (2026-09-24, re-reviewed 2026-09-25); steps 1–4
implemented 2026-09-25 on `feature/peer-goodwill-parity` (off `develop`, proto
108). GAMMA-verified the same day, host + 1 peer: a peer's friendly kills reached
its avatar as own (−140 dolg each, host untouched); a host Duty task reward
shared +50 dolg and its random −34 csky side effect to both. The rest of §7 is
untested.

Scope: per-faction goodwill toward a player (engine: *community goodwill*,
`RELATION_REGISTRY::SetCommunityGoodwill(community, to_id, value)`) — the number
the PDA relations tab shows (`ui_pda_relations_tab.script:324`,
`relation_registry.community_goodwill(faction, AC_ID)`). Not personal (per-NPC)
goodwill, not faction-vs-faction relations, not reputation.

The value lives in the engine: `RELATION_REGISTRY` is an A-Life registry
(`alife_registry_wrappers.h:62`), saved with the game, read by C++ for every NPC
attitude. Lua reaches it only through one-line bindings
(`level_script.cpp:1061-1081`).

## 1. Symptom

Base Anomaly, not GAMMA. Host and peer play a faction neutral to Mercenaries and
always play together. Both PDAs showed the same positive merc goodwill (hundreds).
Later the host read ~650 and the peer ~750: the host lost ~100 the peer never did.
Both values stayed positive, so the positive-only filter (§3.3) is not the cause
of this report.

Separately: in GAMMA, killing a friendly lowers goodwill below 0 (Grok's Killing
Friends Reduces Goodwill — Nito package 11), which a peer can never keep.

## 2. How goodwill reaches a peer today

- The canonical per-peer value lives on the host, on the peer's avatar
  (`RELATION_DATA` of the avatar id).
- **Quest capture (Lua).** `xrr_patch_quest_story_effects.script:342-397` wraps a
  list of `xr_effects` functions. Inside a condlist evaluation on the host
  (`_G.xrr_in_condlist_effects`, set around `xr_logic.pick_section_from_condlist`,
  `:276-284`), `REWARD_CAPTURE` (`:95-181`) **recomputes** a `community:delta`
  blob from the effect's arguments. `xrr_quest_reward.broadcast` /
  `broadcast_fail` send it as `QUEST_REWARD`. Peers apply it to their own actor
  (`xrr_patch_quests.script:2034-2041`); the host applies the same deltas to every
  avatar (`xrr_rpc_pda.cpp:390` → `xrr_relation_sync.cpp:594-639`).
- **Relation sync.** `RELATION_SYNC` pushes the avatar's community goodwill to its
  peer (`xrr_relation_sync.cpp:252-322`), positive entries only. The peer's apply
  (`:560-576`) writes what it receives and clears nothing.
- **Persistence.** Snapshot at release/save (`:29-53`), `PeerDb` save
  (`xrr_peer_db.cpp:383-396`), restore at avatar spawn (`:87-99`) — all positive-only.
- **Replays.** Task on_complete / on_fail condlists run on both machines
  (`xrr_patch_quests.script:957-967` on the peer); `SUPPRESS_ON_PEER`
  (`xrr_patch_quest_story_effects.script:13-43`) is a name list of effects the
  peer skips inside a condlist.

## 3. Findings

### 3.1 Side effects of `inc_faction_goodwill_to_actor` are never replicated — the reported case

`xr_effects.script:3745-3786`: every positive change to faction X also
- lowers a **random enemy** of X by 50–80% of the delta, if the actor's goodwill
  toward it is > 0 (`:3770-3774`);
- raises a **random non-enemy** of X by the rest, if > 0 (`:3775-3779`).

Candidates come from `game_relations.get_random_enemy_faction` /
`get_random_natural_faction` (`game_relations.script:429-448`), filtered by
`plugins\dynamic_faction_relations.ltx`. Under default relations the only
possible random enemy for a **Loner or Duty** reward is **Mercenaries**; for Army
it is one of Clear Sky / Freedom / Mercenaries.

`REWARD_CAPTURE` recomputes only the main `X:+delta`. Every positive quest or
dialog reward therefore changes one or two further factions on the host only. A
Loner reward of 50 × eco takes 25–40 (eco 1.0) or 38–60 (eco 1.5) from positive
merc goodwill — two to four rewards make the reported ~100. The side effect is
random, so replaying the effect call on the peer cannot reproduce it either.

Wrappers that reach it with a positive delta: `complete_task_inc_goodwill`
(472 task uses), `inc_goodwill_by_tasker_comm` / `_by_tasker_id`, direct
`inc_faction_goodwill_to_actor` calls in task ltx and dialogs.

### 3.2 Dialog rewards are outside the capture

The capture runs only inside a condlist. Dialog rewards call the same wrapped
`xr_effects` functions directly, outside one: `dialogs_mlr:1274-1286`,
`dialogs_marsh:55-57`, `dialogs_jupiter:92-94`, `dialogs_lostzone:464/503`,
`dialogs_darkvalley:49`, `dialogs_devushka:140`, `xr_effects:420/479` (from dialog
XML), `dialogs_agr_u:123/181`.

- Run by the **host**: host actor only; no peer or avatar sees it.
- Run by a **peer**: the wrapper suppresses only inside a condlist
  (`xrr_patch_quest_story_effects.script:350`), so it runs on the peer's actor
  alone. The avatar is not updated, and the next `RELATION_SYNC` carrying that
  faction overwrites the peer's value — the peer can end up *below* the host.

### 3.3 Negative values are dropped at four boundaries

Push (`xrr_relation_sync.cpp:279`), snapshot (`:45`), `PeerDb` save
(`xrr_peer_db.cpp:390-396`), restore (`:95`). The engine allows
`community_goodwill_limits = -3000, 3000` (`relation_registry.cpp:229-230`,
`configs\creatures\game_relations.ltx:180`, base and GAMMA alike). Consequences:
a negative the host applies to an avatar lasts until the next transition; the
peer's PDA never shows it; a value going from +100 to −50 leaves the peer at +100.

Origin: `3480c054a` (2026-07-01). A peer's avatar had reached −3000 toward the
loners' enemy factions during a storyline event (Sabaoth / Lost to the Zone)
while the host sat at 0, which broke disguise. The writer was never identified;
the filter hides the symptom and discards every legitimate negative. Nothing else
from that investigation survives.

Candidate (inferred, found in review): a released avatar's `RELATION_DATA` is
never cleared. `ClearRelations` runs only in
`CSE_ALifeMonsterAbstract::on_unregister` (`alife_monster_abstract.cpp:44-48`),
and the avatar's server entity is not one. An avatar reusing an id inherits
whatever an earlier avatar left there, and `xrr_restore_proxy_relations` writes
only on top of it — negatives included. The other static match,
`game_relations.set_community_goodwill_for_faction` (`:728-733`), is called only
by Warfare and Azazel.

The `[rel-dbg]` tracer (`relation_registry.cpp:233` →
`xrr_debug_community_goodwill_write`) logs community writes toward an avatar, but
every writer funnels through `SetCommunityGoodwill` with the same literal source
string — it cannot tell Lua, the engine cascade and a restore apart today.

### 3.4 `reward_goodwill` is parsed but vanilla never applies it

`xrr_quest_reward.extract` (`:109-122`) reads a task's `reward_goodwill` and
sends it to peers. No base script reads that field, so the host never gains it: a
mod task using it would give peers goodwill the host does not have. No base task
declares it.

### 3.5 Other writers, checked

- **Engine hit/kill cascade** (`relation_registry_actions.cpp:208/281/344`): scaled
  by NPC sympathy. The community table is 0.0 for every faction
  (`[communities_sympathy]`), but squad descriptions can set `sympathy = 1` per
  character (`sim_squad_scripted.script:764`, `xr_motivator.script:141`) — ten base
  squads do (`squad_descr_marsh.ltx:20,29,37,45,53,68`, `_zaton.ltx:136,231`,
  `_jupiter.ltx:46,55`), none mercenary. For those the cascade is a live writer
  toward whoever attacks them (`free_community_member_attack_goodwill = -500`,
  `community_member_kill_goodwill = -2000`). Per-player; D1 marks it own.
- **Disguise `goodwill_hit` is dead**, in vanilla and ours: both pass a community
  *name* as the id (`gameplay_disguise.script:846`,
  `xrr_patch_disguise.script:245`), which luabind's `int` overload rejects; the
  error is swallowed (`xrr_disguise_sync.cpp:527`). Inferred. Leave it dead — a
  "fix" would turn it into a shared write.
- **`reset_goodwill`** (`game_relations.script:147-155`), reached from
  `change_faction_relations` on NPC deaths — including a peer's own mirror kills,
  which run `online_npc_on_death` on the peer. Only with `war_goodwill_reset`
  (default off, `ui_options.script:432`); the threshold is a random roll, so the
  machines can disagree. Per-player; D8 own-scopes it on both machines.
- **Warfare / Azazel** `set_community_goodwill_for_faction` sets the host faction's
  relations toward id 0; shared to a peer of another faction it is wrong. Those
  modes are unsupported here.
- No timer, decay, level-change or surge mechanism writes goodwill toward the actor.
- Loading a save does not go through the setters: `RELATION_DATA::load` reads the
  maps directly (`relation_registry.cpp:40-44`).

## 4. Design — capture at the engine setter

Every live write of per-faction goodwill ends in one of two functions:
`RELATION_REGISTRY::ChangeCommunityGoodwill` (relative; calls `Set`) and
`SetCommunityGoodwill` (absolute) (`relation_registry.cpp:226-244`). Capturing
there sees what actually happened — side effects, randomness, eco scaling, dialog
rewards, restrictor logic, any mod — with nothing recomputed. The feature moves to
C++; Lua keeps one scope marker for mod patches.

### D1. Model

- The **avatar** holds each peer's value and is the only source of truth for it.
  A peer's own actor is a display copy, set by `RELATION_SYNC`.
- A write is **shared** (a story outcome: everyone gets it) or **own** (the acting
  player's alone).
- On the **host**, a write toward the host actor is shared by default — matching
  today, where condlist and restrictor goodwill is already shared through the Lua
  capture. Own on the host:
  - the engine's hit/kill cascade, `RELATION_REGISTRY::Action` — marked there;
  - `game_relations.reset_goodwill` (§3.5) — per-player, wrapped in the own-scope
    on both machines (D8);
  - mod patches that penalise the acting player (package 11 first), which run
    their call inside an own-scope from Lua (D8).
- A write whose target is an avatar id is own by construction: it names one player.
- The same rule on both machines: the kind (delta / set) travels as observed, and
  a write is shared unless it is inside an own-scope. An absolute set is not own
  by itself — `set_level_faction_community` (`game_relations.script:711-724`) is
  an absolute set toward the actor from a story effect and stays shared.

### D2. Engine hook (host and peer)

Two bridge calls, guarded so single-player is byte-for-byte unchanged:

- `ChangeCommunityGoodwill` reports `(community, to, delta)` **after** its inner
  `Set` returns;
- `SetCommunityGoodwill` reports `(community, to, value)` as an absolute set,
  unless it is running inside a `Change`. The "inside `Change`" marker lives in
  xrRazom as a **depth counter** — incremented before the inner `Set`, decremented
  after it — so each engine function gets one guarded call.

The marker must be a counter, not a flag: D3 applies inside the hook by calling
`Change(avatar)`, whose nested `Set(avatar)` would consume a single flag, and the
outer `Set(actor)` would then report an absolute value and force-set every
avatar on top of the delta just applied. Both reports sit **after** the write
(`relation_data.communities[..].SetGoodwill`), so the log and any apply see
post-state; the registry is an `xr_map`, so the outer reference stays valid
across the nested inserts.

A relative write travels as its requested delta, so players holding different
values each gain the same increment, clamped on their own. An absolute write
travels as its value.

The hook replaces the `[rel-dbg]` trace at the same spot and logs kind
(delta / set), own-scope state, and a Lua traceback when the write came from Lua
and targets an avatar — so a stray write (§3.3) names its source.

### D3. Host side — apply at the hook

A report whose target is the host actor, outside an own-scope, is applied
immediately (main thread) to:

- every present avatar — `Change` / `Set` toward the avatar id, which does not
  re-report — then `xrr_request_relation_sync` for it (coalesced to 250 ms);
- the saved `PeerDb` values of every **connected** peer whose avatar is absent
  (`PeerPlayerData.relation_community`, `xrr_peer_db.cpp:622-630`) — so a peer
  mid-transition or mid-join does not miss a reward that lands while its avatar
  does not exist (`xrr_peer_proxy.cpp:641`, `:660-680`). Connected only: `PeerDb`
  also holds every peer that ever joined the save (rows are made at HELLO,
  `xrr_net_handshake.cpp:585`, and reloaded from the sidecar at each game start,
  `xrr_net_level_change.cpp:874`), and a player who is not in the session should
  not come back to a reward for a story they were not part of.

The `PeerDb` path bypasses the engine setter, so it clamps **per write** with
`community_goodwill_limits`, as `SetCommunityGoodwill` does: `relation_community`
is a vector of entries (find-or-append), and clamping only at restore would turn
+3500 then −600 into 2900 instead of 2400.

No pending list: nothing is held across a release, save or transition.

### D4. Peer side

A report whose target is the peer's local actor is forwarded to the host, unless:

- it comes from our own `RELATION_SYNC` apply (marked like D2's inner call); or
- it happens **inside a condlist evaluation** (`_G.xrr_in_condlist_effects`,
  bracketed at `xrr_patch_quest_story_effects.script:279-284`). Those are
  replays of what the host runs itself — task on_complete / on_fail, restrictor
  logic — and forwarding them would apply every such write twice. The C++ hook
  reads that one Lua global at write time; writes are rare and it is not a call
  back into Lua.

  One fix to the bracket first. The global is already seeded to `false` in
  `apply()` (`:259`), so a `lua_getglobal` from C++ never misses into the `_G`
  auto-loader. But `_orig_pick` runs unprotected: an error inside leaves the flag
  stuck true, which would silence all forwarding from then on. Run it under
  `xpcall` with a file-scope handler returning `debug.traceback`, restore the
  globals, rethrow.

Kind of what is forwarded (D1's rule, no peer-side special case): the kind as
observed, **shared** unless inside an own-scope. Dialog rewards
(`dialogs_marsh.script:55-57`, `dialogs_mlr.script:1274-1286`) are deltas outside
a condlist and travel shared. The only peer-side absolute setter outside a
condlist is `reset_goodwill`, which D8 own-scopes on both machines; every other
one found is a replayed story effect, which the condlist gate already holds.

The host applies **shared** to its own actor, which runs D3 — every avatar once,
the originator's included — and **own** to that peer's avatar only, then
`xrr_request_relation_sync` for it. The peer keeps its local write for instant
feedback; its next `RELATION_SYNC` sets the value from its avatar.

**Live-gate.** Forwarding runs only while the peer is in a live world:
`!is_host() && is_session_active() && m_game_loaded && g_pGameLevel &&
m_live_sent` — the `game_live` predicate at `xrr_net_manager.cpp:575` plus the
`PEER_LIVE` latch. `m_live_sent` is private (`xrr_net_manager.h:313`) and is reset
only at the next `set_game_loaded(true)` (`xrr_net_manager.cpp:174`), so on its
own it reads "live" through a load window; `m_game_loaded` closes that. What the
gate keeps out: the Survival start's −5000 (`ui_mm_faction_select.script:378-380`,
only under `IsSurvivalMode()`) and any load-window write. The new-game faction
reset (`:291`) does not run on a peer — it is keyed on `new_game_faction`
(`:188-191`), which a peer never sets (`xrr_net_client.script:407-408`).

### D5. One new message

`PEER_GOODWILL` (peer → host): a count, then per entry `u8 community`, `u8 kind`
(delta or set, shared or own), `s32 value`. One row in `xrr_msg_table.h` under
*NPC interaction (lock / trade / relations)*; the writer is
`XrrNetManager::send_peer_goodwill` because the live gate reads the private
`m_live_sent` (the CLAUDE.md rule: no public accessor just to keep the writer in
the domain module); the handler lives in `xrr_relation_sync`, the reader in the
dispatch. It carries every peer-side goodwill write that D4 lets
through, base game or mod. Nothing existing fits: `RELATION_SYNC` is host → peer,
and the use-intent registry is Lua — routing a C++ write through it and back
would be the forbidden DLL → Lua → DLL loop. The table fingerprint covers the new
row; no protocol bump for it.

### D6. Signed values end to end

- **First**, `RELATION_REGISTRY().ClearRelations(new_proxy_id)` at the top of
  `xrr_restore_proxy_relations`, so an avatar never starts on another avatar's
  leftovers (§3.3). `ClearRelations` wipes the id's `personal` map too
  (`relation_registry.cpp:125-132`); the avatar's own is empty at spawn (NPC →
  avatar goodwill lives in each NPC's data), so nothing is lost.
- Remove the positive-only filter at all four boundaries.
- `RELATION_SYNC` sends the **full community vector**: every index of the
  communities list with the avatar's value, 0 where the avatar has no entry. The
  peer sets each one. This replaces a clear-then-apply on the peer — there is no
  communities-only clear in the engine (`ClearRelations` would take the actor's
  personal map with it) — and a stale local entry for a faction the avatar lacks
  is overwritten with 0. The peer's writes run under the `RELATION_SYNC`-apply
  marker (D4) so they do not re-enter the forwarding hook.
- Join order is safe: the restore (`xrr_peer_proxy.cpp:508`) precedes the first
  sync (`:552`) in `restore_peer_session_state`, so the full map a joining peer
  receives is already restored.
- `PeerDb` already stores `s32`. Wire shape unchanged.

### D7. Lua removed

- The goodwill half of `REWARD_CAPTURE` and its helpers (`gw_from`,
  `gw_by_tasker_id`). The goodwill effects stay in `SUPPRESS_ON_PEER`.
- The gw accumulation and the `reward_goodwill` parse in `xrr_quest_reward`.
- The peer's gw apply in `OnQuestReward`.
- C++: `xrr_proxy_apply_quest_goodwill` and its call in
  `xrr_pda_send_quest_reward`; the `QUEST_REWARD` gw field
  (`lua_alife_send_quest_reward`, `xrr_net_script.cpp:886-888`). A payload
  change: bump `XRR_PROTOCOL_VERSION` (`xrr_net_handshake.cpp`; read it at the
  source when implementing — 105 on `develop`, already 107 on
  `feature/nito-pack-adaptation`).

### D8. Own-scope API

`XrrWorld():BeginOwnGoodwill()` / `EndOwnGoodwill()` (a depth counter, so
nesting is safe). A Lua wrap always has the shape Begin, `pcall(orig, ...)`, End,
rethrow — a raw Begin / call / End leaves the scope stuck on the first error.

Two users:

- `game_relations.reset_goodwill`, wrapped on both machines (D1). This is what
  lets the kind rule be the same on host and peer (D4).
- Package 11 wraps Grok's `relation_kill_check` on both machines: a host kill
  stays on the host actor; a peer kill is written on the peer and forwarded as
  own. The host never double-applies a peer kill: `patch_motivator_death_dispatch`
  gives Grok the avatar as killer, and its `killer:id() == db.actor:id()` test
  (`:18`) is false there.

### Not fixed

- **Existing drift.** A save already at 750 vs 650 stays there; which value is
  right cannot be known. New changes stay in step from then on.
- **Progress while a peer is away.** Goodwill the host gains while a peer is not
  connected at all does not reach it — D3 covers known peers mid-transition, not
  absent ones. Unchanged from today.

### Rejected

- **Recompute in Lua, extended.** The side effects are random; the host's roll
  cannot be recomputed.
- **Measure in Lua around the wrapped effects.** Covers only writers that go
  through those effects; any mod or script writing through
  `change_factions_community_num` directly is missed.
- **A pending list drained per tick.** Loses writes across avatar release and
  host load (D3).
- **Keep the filter.** It is a divergence of its own (§3.3).

## 5. Risks

- **Over-sharing.** A per-player host writer nobody scoped shows up as "a peer
  lost goodwill for something the host did". Fixed at that source with the
  own-scope.
- **A peer writer outside a condlist that the host also runs.** Would apply twice.
  None found; the D2 log shows it if one exists.
- **Shared side effects can push a peer negative.** The vanilla `> 0` guards on the
  side effects (`xr_effects.script:3770/3775`) are evaluated on the host actor; a
  peer sitting at 0 for that faction goes negative. Consistent with the shared
  model.
- **The July −3000 writer is unconfirmed.** The avatar-reuse candidate is closed by
  D6's clear; anything else writing an avatar is named by the D2 log.
- **Restrictor penalties stay shared**, as today (e.g.
  `cit_killers_smart_logic.ltx:26`, −500 mercs for a theft).
- **Save compatibility.** Existing sidecars hold positive entries only; they load
  unchanged.

## 6. Steps (one commit each)

1. D6 — clear at restore, signed values at the four boundaries, full-vector
   `RELATION_SYNC`. No wire change.
2. D1–D3 + D7 — engine hook with its log, host apply at the hook, own-scope on
   `Action`; remove the Lua capture, the peer's gw apply and the `QUEST_REWARD` gw
   field (protocol bump).
3. D4 + D5 — condlist-bracket fixes, peer forwarding with the condlist and live
   gates, `PEER_GOODWILL`.
4. D8 — own-scope binding, the `reset_goodwill` wrap; then package 11 as its mod
   patch.

Steps 1 to 3 land together in one test round: after step 1 alone, the full-map
sync overwrites a peer's local dialog reward; after step 2 alone, a peer's dialog
reward no longer reaches anyone.

## 7. Test plan

- Reported case (base Anomaly, Loner or Duty): host completes a Loner task with
  positive merc goodwill → both PDAs change by the same amounts, mercs included.
- Host fails a task with `fail_task_dec_goodwill` below 0 → both PDAs negative;
  survives a level transition and a reload.
- Dialog reward (`dialogs_marsh`: Ecolog / Clear Sky / Mercenaries), run once by
  the host and once by the peer → both PDAs gain the same, once.
- A condlist goodwill write outside `SUPPRESS_ON_PEER` firing on both machines →
  applied once.
- A host reward landing while the peer is mid-transition → the peer has it after.
- A host reward landing while a peer is fully disconnected → that peer does not
  have it after rejoining (D3 is connected-only).
- A peer joins, and one transitions, mid-session → the host's goodwill is
  untouched (live-gate).
- With `war_goodwill_reset` on: a peer's mirror kill → the host's goodwill is
  untouched; a host kill → the peer's goodwill is untouched.
- GAMMA, package 11: peer kills a neutral → only the peer loses goodwill, and keeps
  it after a transition; host kills one → only the host.
- Watch the D2 log for community writes of −3000 toward an avatar.
