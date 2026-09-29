# Peer workshop: scoped release forwarding — design

Status: **implemented, core gates PASSED in-game** (2-machine GAMMA, 2026-08-15). rev 3.
Craft works on host and peer, from both the actor's own inventory and a container;
peer-consumed ingredients disappear from the peer's inventory and from the container,
and the host observes the container losing them. That is G2 + G3 + G5 — the release
forwarding does what it was built for. Gate ledger in §7; G1/G4/G6 not yet run.
Rev 2 records the one deviation found while implementing: the forwarding flag is
**Lua-only, no C++ and no build** (§4). Every workshop mod path releases through our
own `_G.alife_release` / `alife_release_id` wrapper, and the refusal being bypassed
lives in that wrapper — the C++ gate sits behind it and is never reached. Rev 1
proposed a C++ flag mirroring the create bypass; that would have been redundant.
Trigger: `9456411df` (host craft/repair dead — file-scope capture) exposed that the
peer runs a *different* crafting implementation from the host, and the user observed
the resulting split in-game (host craft window stays open, peer's closes).
Context: `766566ca1` (original peer overrides), `083152c92` (snapshot hack retired),
[xrr_file_scope_capture_audit](../../../.claude/memory/xrr_file_scope_capture_audit.md).

## 1. Problem

[xrr_patch_workshop.script](../../../xrRazom/gamedata/scripts/xrr_patch_workshop.script)
overrides four UI entry points. On host each override is a pass-through to the mod
chain; on peer each one **re-implements vanilla** instead of calling it.

That is two sources of truth for one engine concept — the smell CLAUDE.md names
directly. Its observable cost today:

- Every mod's body for those four methods is dropped on peer. Confirmed in-game:
  `Keep Crafting Window Opened` keeps the window open on host, peer closes it
  (our impl calls `self:Close()` at `:96`).
- Two constants that are `local` in their own scripts had to be hand-copied
  (`_COOK_INGREDIENT_SLOTS = 2`, `_FIELD_DEGRADE_FACTOR = 0.2`, `:15-16`). They match
  GAMMA today — `item_cooking.script:10` is `_size = 2`, and the repair mods read
  `item_repair.degrade_factor or 0.2`. Latent drift, not a live bug; worth noting that
  the mods themselves treat the value as mutable.
- Each new mod in this family needs its behaviour re-derived into our copy, forever.

## 2. What the peer branch actually buys

Of the three motivations in `766566ca1`, **one is already retired and one is already
solved by a mechanism that would work just as well around `_orig`**:

| # | Original motivation | Status today |
| --- | --- | --- |
| 1 | Consumed ingredients persisted in host `XrrPeerDb`, reappeared on F9 | **Still real.** See §3 |
| 2 | Crafted result never spawned — `alife():create` blocked on peer | **Solved by a scoped bypass.** `xrr_set_client_alife_create_bypass` ([xrr_mirror_registry.cpp:328](../../../src/xrGame/xrRazom/mirror/xrr_mirror_registry.cpp:328)); its own comment says *"bypassed for the workshop's scoped craft window"* |
| 3 | Deferred 1 s + 3 s inventory snapshots so PeerDb caught up before a save | **Gone.** Retired in `083152c92` once the delta-inventory arch emitted synchronous deltas for release / discharge / condition / pickup |

Splitting the current peer bodies by what is genuinely co-op work:

| override | co-op-specific | replicated vanilla |
| --- | --- | --- |
| `Craft` (`:80`) | `release_item` owner routing; `with_create_bypass` | multi-use discharge, stats, fx, `Close()` |
| `Repair` (`:112`) | `release_item` owner routing | per-part condition averaging, `item_parts.set_parts_con`, toolkit discharge |
| `OnCook` (`:151`) | `with_create_bypass` | fuel discharge, partial-use accounting, `set_remaining_uses` |
| `OnRepair` (`:201`) | **none** | condition write, donor discharge, multiuse-vs-degrade |

So the reimplementation now stands on **motivation 1 alone**, and `OnRepair` has no
co-op-specific work left in it at all.

## 3. Why motivation 1 is real — the ownership rule

`_G.alife_release` ([xrr_core.script:157](../../../xrRazom/gamedata/scripts/xrr_core.script:157))
**refuses** a host-owned release on peer and returns `false` (`:182-187`). The rule is
`host_owns` in [xrr_entity_release.cpp:81](../../../src/xrGame/xrRazom/sync/xrr_entity_release.cpp:81):

```cpp
if (se->ID_Parent == 0)       return false;  // the peer's own inventory
if (se->ID_Parent != u16(-1)) return true;   // inside something that is not the peer's actor
// parentless → per-channel ownership tests
```

An ingredient inside a mechanic's or trader's inventory has `ID_Parent` = that NPC's
id, so it is host-owned and the release is refused. If the peer simply called `_orig`
today, the mod chain's `alife_release_id(ingredient)` would silently no-op while the
result still spawned — **item duplication**. That is precisely what `release_item`
(`:41-50`) exists to prevent, and its `parent:id() == AC_ID` test mirrors the C++ rule.

The refusal itself is load-bearing well beyond the workshop (corpse loot, hideout
furniture, mod sweeps). **It must not become a global forward.**

### 3a. A predicted existing bug this explains

`Craft From Stashes` releases stash items inside *its own* body
(`zzzzzz_craft_use_low_cond_nearby_stashes.script`) before delegating to us. A stash
box has `ID_Parent` ≠ 0, so on peer those releases are refused **today**. Predicted
symptom: crafting from a nearby stash on peer consumes nothing from the stash but still
produces the item.

**Unverified** — this is read off the ownership rule, not observed. It is the cheapest
gate to run before committing to this design (§7 G0), because if it reproduces, the
current architecture is not merely losing mod behaviour, it is duplicating items.

## 4. Proposal — scoped release forwarding

Add the release-side twin of the create bypass: inside a scoped window on peer, a
host-owned release **forwards to the host** (`RequestEntityDespawn`) instead of
returning `false`. Outside the window nothing changes.

```lua
-- peer branch, all four overrides collapse to this
with_create_bypass(function()
    with_release_forwarding(function()
        _orig_workshop_craft(self)
    end)
end)
```

Surface — **all Lua, no C++, no build**:

- **`xrr_core.script`** — a module-local `_release_forwarding` flag plus
  `_G.xrr_set_release_forwarding(on)`, and a branch in `_G.alife_release`: when the
  flag is set and the entity is host-owned, call
  `XrrAlife():RequestEntityDespawn(se_obj.id)` and return true instead of logging the
  refusal and returning false.
- **`xrr_patch_workshop.script`** — `run_peer_chain(fn, self)` opens both gates,
  `pcall`s the chain, closes both.

Why no C++: every workshop mod path releases through our own wrapper —
`alife_release_id` (craft `zz_…:60`, repair `zz_…:154`, stash craft `zzzzzz_…:100`)
or `alife_release` (cook `zz_…:234`). The refusal being lifted is the Lua one at
[xrr_core.script:182](../../../xrRazom/gamedata/scripts/xrr_core.script:182); the C++
gate (`xrr_peer_release_blocked`, reached via `xrr_release_entity`) sits *behind* it
and is never reached once we forward. A C++ flag would have been dead weight.

**No new wire slot.** `RequestEntityDespawn` and its host handler
`OnEntityDespawnRequest` already exist and were already what the old `release_item`
used.

Why this is the right class of fix per CLAUDE.md: it closes a *class* — any mod that
consumes NPC- or container-owned items on peer, across craft, cook, and both repairs —
rather than adding a fifth per-mod reimplementation. It is symmetric with the create
gate, so it adds a mechanism the codebase already has a precedent and vocabulary for.

## 5. What deletes

All four peer branches (~90 lines), `release_item`, `host_release`, and both copied
vanilla constants. Host and peer then run the identical mod chain, differing only in
the two scoped flags.

## 6. Staging

Cheapest and least risky first; each stage is independently testable and revertible.

- **S1 — `OnRepair`.** Held at the time that field repair reached no `alife_release`
  and no `alife_create_item`, so the peer could call `_orig` with no new mechanism.
  **Stale since Craft From Stashes**: field repair now consumes stash materials and does
  release them, so `OnRepair` needs the window like the rest
  ([xrr_container_item_mutate_forward](xrr_container_item_mutate_forward.md) §5).
- **S2 — `OnCook`.** Needs the create bypass only if its ingredients are always
  actor-owned. Cooking ingredients come from the actor's inventory, so likely no
  forwarding needed — confirm, then it is create-bypass-only.
- **S3 — release forwarding + `Craft` + `Repair`.** The full mechanism, only once
  S1/S2 have shown the delegation model holds.

**Implemented as one change, not three.** Once the survey showed every override
collapses to the same two-line delegation, staging bought nothing at write time — the
stages carried no distinct risk. The gates below still exercise them separately, so
the test order is unchanged.

S1 landed as a *deletion*: `item_repair.UIRepair:OnRepair` is no longer overridden at
all. Verified zero `alife_release` / `alife_create_item` in vanilla `item_repair.script`
and in all three chain links (`zz_item_repair_keep_crafting_window_open`,
`zz_item_repair_sounds_oleh`, `zzzzzz_item_repair_nearby_stashes`,
`zzzzzzz_repair_modifiers`).

## 7. Verification gates

Two machines, GAMMA, host + peer both on the same build (check exe timestamps first).

- **G0** — *moot*, never run. §3a predicted peer craft-from-stashes consumed nothing
  pre-fix; the fix landed first, and G3 now passes. The prediction is neither
  confirmed nor refuted and cannot be without reverting. Left on record as the reason
  this was treated as a correctness fix rather than polish.
- **G1** — ⬜ peer craft: does the window now stay open, matching host? The direct
  proof that *mod* behaviour reaches the peer, not merely that crafting succeeds.
- **G2** — ✅ peer craft with a container-owned ingredient: gone on peer and on the
  host's view of the container. **F9-after-craft not yet re-run** — that was the
  original `766566ca1` failure, so it is worth one pass.
- **G3** — ✅ peer craft from a container: contents consumed, host observes it.
- **G4** — ⬜ low-condition-first selection applies on peer (`craft_use_low_cond`).
- **G5** — ✅ host craft unchanged; `9456411df` did not regress.
- **G6** — ⬜ solo: all four flows byte-identical to vanilla. `XrrIsHost()` returns
  true with no session, so solo takes the untouched vanilla path — verified by reading,
  not by playing.

## 8. Risks and open questions

- **Asynchrony.** `RequestEntityDespawn` is a network round-trip; the entity is not
  gone synchronously. The mod chain may read inventory immediately after. Our current
  peer impl already has this property (it uses the same call), so this is not a
  regression — but delegating means *mod* code, not ours, sits in that window. Watch
  for a mod that re-reads `craft_item` after release.
- **Scope width.** Inside the window, *every* host-owned release forwards, including
  ones we would rather refuse. The window is one craft/repair click, which bounds it,
  but this is the main thing to argue about before implementing.
- **Trust surface.** Forwarding lets a peer's mod chain drive host despawns more
  freely than today. `OnEntityDespawnRequest` is already an existing trust surface;
  this widens *when* it can be reached, not *what* it can do.
- **Re-entrancy.** Both flags are process-wide statics, not per-call. Nested use (a
  mod that crafts inside a craft) would restore early. `with_create_bypass` has this
  today; if S3 lands, consider a depth counter rather than a bool for both.
- **Open:** does any GAMMA workshop mod release an entity it does *not* own, relying
  on the refusal as a safety net? Unknown; G3 would surface it.

## 9. Non-goals

- Not touching the default refusal in `alife_release` for any non-scoped caller.
- Not a new wire message.
- Not the `_applied` capture-guard question — `xrr_patch_workshop.apply()` is
  definition-only (verified), so the apply()-wide guard from `9456411df` is correct
  here. The audit's "guard the capture, not all of apply()" nuance applies to
  `xrr_patch_quests`, not this file.
