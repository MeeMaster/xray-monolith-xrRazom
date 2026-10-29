# Co-op save gate — investigation + design

Status: **F1–F3 implemented and verified in-game 2026-08-10** (rev 2; see §9).
F4 remains design-only. Original design rev 1, 2026-08-10.
Supersedes the "deferred, uninvestigated" verdict on the `ish_campfire_saving`
peer CTD ([SUPPORT_STATUS.md](../../gamma/SUPPORT_STATUS.md) follow-up 6).

Covers three reported symptoms that turn out to be **one architectural gap plus
one unrelated collateral-damage bug**:

1. Peer CTD — `ish_campfire_saving.script:83: attempt to compare nil with number`.
2. Host's new-game campfire toggle is OFF, peer still gets "you can only save
   near campfires".
3. When it does not crash, a peer's save goes through regardless of the gate.

---

## 0. Evidence note

The peer log for the 2026-08-09 run is **gone**. `D:\Games\Anomaly GAMMA
Peer\appdata\logs\` is now a byte-identical copy of the host's log directory
(md5 `1db7e712…` on both `…_HOST.log` files) — a `build_gamma.ps1` flatten
robocopied host `appdata\` over it, exactly the failure mode in memory
`gamma_flatten_clobbers_peer_appdata`. The surviving host log contains only
`loading script ish_campfire_saving.script` lines.

Everything below is therefore **static analysis of the shipped sources**, not
log evidence. The one runtime datum that survives is the original stack trace
recorded in memory, and it pins the crash exactly (§2). Nothing here has been
run in-game.

---

## 1. What actually gates saving in GAMMA

Three candidate layers exist; only one is live.

| Layer | Where | Gate condition | Live in the active profile? |
| --- | --- | --- | --- |
| Vanilla campfire mode | `bind_campfire.script:159-169`, registered at `:215-224` | `alife_storage_manager.get_state().enable_campfire_mode` (the new-game screen toggle) **and** `check_no_nearby_campfire()` | Registered, but **neutered** — see below |
| YACS | `ish_campfire_saving.script:40-77` | MCM `yasc/enableCampfireSaving`, **default `true`** | ✅ the real gate |
| Momopate's Anti Savecum | `momopate_savescummer_v2.script` | — | ❌ not a save gate at all, and disabled |

Notes that matter:

- **Anti Savecum blocks nothing.** It only re-seeds `math.randomseed` around
  loot rolls (`death_manager.*`, `item_parts.evaluate_parts`, …) so reloading
  cannot reroll loot. It is `-` (disabled) in both profiles. Rule it out.
- **YACS neuters the vanilla gate.** `on_game_start` does
  `bind_campfire.check_no_nearby_campfire = check_no_nearby_campfire`, where the
  replacement is `return false` (`ish_campfire_saving.script:170-172`) — the
  comment says so explicitly. So the vanilla handler still runs but can never
  veto.
- **Active profile is `G.A.M.M.A`** (`D:\GAMMA\ModOrganizer.ini`
  `selected_profile`, and `build_gamma.ps1 -ProfileName` defaults to it). In it,
  `+203- YACS Better Campfire Saves`, `-G.A.M.M.A. YACS no quit`,
  `-Momopate's Anti Savecum`. The `YACS no quit` variant ships its own
  `ish_campfire_saving.script` and **wins** in the `GAMMA Custom` profile — if a
  test run ever uses that profile, the file under analysis is a different one.
- `G.A.M.M.A. Cooking Overhaul` ships its own `bind_campfire.script` but leaves
  the save gate semantically identical.

### How YACS decides

`on_before_save_input(flags, typ_, text)` (`:40`):

```
error_message  = "no campfire within 36" or "campfire not lit"
within_safe    = is_within_friendly_base()  or  is_with_friendly_boss()
if error_message and not within_safe:
    exec_console_cmd("main_menu off"); flags.ret = true      -- always blocks
    if not redeem_token(): actor_menu.set_msg(error_message) -- unless a token was spent
```

`is_within_friendly_base()` (`:79-89`) walks `SIMBOARD.smarts_by_names`, keeps
smarts with `is_on_actor_level and props.base > 0` marked for the actor's
community, then tests `smart.dist_to_actor < base_radius`.

The strings are YACS's own (`ish_campfire.xml`):
`st_ui_no_save_campfire_base` = *"You can only %s near campfires and in friendly
bases."* — that is the notification in symptom 2.

---

## 2. Symptom 1 — the CTD, root cause

`smart.dist_to_actor` is **nil on every peer, always.**

Vanilla assigns it in exactly one place, inside the per-tick smart update
(`smart_terrain.script:1250`):

```lua
function se_smart_terrain:update()
    ...
    self.dist_to_actor = self.online and self.position:distance_to(se_actor.position) or math.huge
```

and [xrr_patch_client.script:697](../../../xrRazom/gamedata/scripts/xrr_patch_client.script:697)
replaces the whole method on the peer:

```lua
function smart_terrain.se_smart_terrain:try_respawn() end
function smart_terrain.se_smart_terrain:update()
    if not self.disabled then self.disabled = true end
end
```

So on a peer the field is never written, `smart.dist_to_actor < base_radius`
compares nil with a number, and the script error is fatal. The recorded trace
matches frame-for-frame: frame 2 is `func_or_userdata` at
`ish_campfire_saving.script:58` — that is `axr_main.make_callback`'s dispatch loop
(`gamedata/scripts/axr_main.script:282-288`) invoking YACS's handler, whose line 58
is the `is_within_friendly_base()` call.

The crash needs at least one friendly base smart on the peer's level. Where
there is none the loop body never runs, no comparison happens, and YACS quietly
returns "not safe" — which is why the peer sometimes nags instead of crashing.

### This is a class, not a YACS bug

The stub was written to suppress **host-authoritative simulation** (job
assignment, respawns, campfire dousing, faction recompute). It also destroys
**actor-local read-only bookkeeping** that vanilla's `update()` happens to
maintain in the same method, and that any machine may legitimately read:

| Lost on the peer | Vanilla site | Who reads it |
| --- | --- | --- |
| `self.dist_to_actor` | `:1250` | YACS `:83`; **vanilla** `axr_companions.script:763` (`sm.dist_to_actor <= 50`, warfare escort — identical nil-compare CTD, latent today); `try_respawn:1619`; `smart_terrain_warfare:616,967` |
| `nearest_to_actor_smart{id,dist}` | `:1262-1272` | `xr_conditions.script:258,265` — **condlist conditions in NPC logic schemes**; `se_actor.script:96`; `warfare.script:636` |
| `actor_on_interaction("smarts", …)` | `:1260` | guide-article unlock + statistics |

The four `self.disabled` consumers (`:627`, `:808`, `:1066`, `:1323`) are all
job machinery — host-only. Keeping `disabled = true` on the peer stays correct.

Every one of those readers is a mod or vanilla script that says "how far is the
player from this smart", which is a **pure local geometry question with a
correct peer-side answer**. The gap fix is to stop throwing that answer away.

---

## 3. Symptom 3 — the bypass

xrRazom delegates a peer's save by registering its own handler on the same
callback ([xrr_callbacks.script:415](../../../xrRazom/gamedata/scripts/xrr_callbacks.script:415)):

```lua
RegisterScriptCallback("on_before_save_input", function(flags, save_type, save_name)
    if XrrIsClient() then
        flags.ret = true
        if db.actor and XrrNet() then XrrPlayers():SendPeerQuicksaveRequest() end
    end
end)
```

`SendScriptCallback` (`_g.script:112`) routes to `axr_main.make_callback`
(repo-root `gamedata/scripts/axr_main.script:280-291`), which invokes **every**
registered handler with **no early-out on `flags.ret`**. Consequences:

- Our handler never reads `flags.ret`. It fires the RPC whether or not any other
  handler vetoed. **A peer's save is unconditional.**
- Order is deterministic, not hash order: `callback_set` (`axr_main.script:256`)
  stamps each registration with an incrementing index and `make_callback` iterates
  `spairs` ascending, so handlers run in registration order = `on_game_start`
  order = FS enumeration of `$game_scripts$` (`axr_main.script:317-334`). YACS
  registers before `xrr_callbacks`. That does not rescue anything — a handler
  inside the chain still cannot observe the chain's verdict, whatever the order.
- On the host, `OnPeerQuicksaveRequest`
  ([xrr_net_server.script:176](../../../xrRazom/gamedata/scripts/xrr_net_server.script:176))
  goes straight to `exec_console_cmd("save …")` and **never fires
  `on_before_save_input` at all**. The host's own gate is not consulted either.

So the current model bypasses *every* save-gating mod on *both* machines. A host
who wants to savescum needs only ask the peer to press F5.

Two related paths are already correct and should stay:

- `console_commands.cpp:1023` hard-blocks the `save` command in a peer session,
  so YACS's SHIFT-F5 `create_emergency_save()` is a harmless no-op today.
- `console_commands.cpp:1198` already turns the peer's `load_last_save` into
  `xrr_send_peer_load_last_save_request()` — **the exact delegation shape §5
  wants for saves.**

---

## 4. Symptom 2 — the host's toggle never reaches the peer

`enable_campfire_mode` is a **world-level** flag: written once into
`alife_storage_manager.get_state()` from the new-game screen
(`ui_mm_faction_select.script:89-93`), read back by `IsCampfireMode()`
(`_g.script:2803`). It is a property of the save, not of the machine.

The peer never goes through that screen. `main_menu:ShowFactionUI`
([ui_main_menu.script:450](../../xrRazom/gamedata/scripts/ui_main_menu.script:450))
routes a connected non-host to `xrr_ui_peer_faction.UIPeerFaction`, which writes
no `character_creation` values at all. Therefore on every peer:

- `axr_main.config:r_value("character_creation","new_game_campfire_mode",1)` → nil
- `alife_storage_manager.get_state().enable_campfire_mode` → nil
- ⇒ **`IsCampfireMode()` is false on a peer, always**, whatever the host chose.

So the two halves are independent and both wrong:

- The **vanilla** gate silently does *not* apply to a peer even when the host
  turned it ON.
- The **YACS** gate applies to a peer even when the host turned the vanilla
  toggle OFF — because YACS is MCM-driven and ignores `IsCampfireMode()` by
  design (it is a *forces campfire saves* mod). That part is mod behaviour, not
  our bug; the host sees the same nag. What *is* our bug is that the peer's
  local YACS verdict is then discarded (§3).

This generalises past campfires. The same "world mode set at new game, read via
`Is*Mode()`" shape covers `enable_survival_mode`, `enable_azazel_mode`,
`enable_conditions_mode`, `enable_timer_mode`, `enable_warfare_mode`,
`ironman`, `opened_routes`, `story_mode_disabled`. **None of them reach a peer**
except the two already hand-carried in the join `game_mode_flags` byte
([xrr_net_server.script:42-51](../../../xrRazom/gamedata/scripts/xrr_net_server.script:42):
bit 0 story, bit 1 warfare) — and that byte is sent only on the *new peer* path,
not on the returning-peer `SendLoadLevel` path.

---

## 5. Design

Four changes, three of them structural gap fixes, none of them YACS-specific.
Each is independently shippable and independently testable; take them in order.

### F1 — Narrow the peer smart-terrain stub (closes the CTD class)

Replace the peer override in `xrr_patch_client.script` with one that keeps the
actor-local bookkeeping and drops only the simulation:

```lua
function smart_terrain.se_smart_terrain:update()
    -- Peer: the host owns jobs/respawns/campfire dousing/faction. Actor-local
    -- bookkeeping is pure local geometry and has a correct answer here — vanilla
    -- and mods read it on any machine (xr_conditions dist-to-smart condlists,
    -- axr_companions escort, campfire-save mods).
    local sim = alife()
    self.dist_to_actor = self.online and self.position:distance_to(sim:actor().position) or math.huge
    if self.online then
        <nearest_to_actor_smart update, verbatim from smart_terrain.script:1262-1272>
    end
    self.disabled = true
end
```

Deliberately **not** carried over:

- `SendScriptCallback("smart_terrain_on_update", self)` — that is the "simulate
  this smart" tick; emitting it on a peer would wake mod-side simulation. (Note
  `smart_terrain_warfare.smart_terrain_on_update = NOP` at
  `xrr_patch_client.script:678` is dead code today for this reason, and stays
  dead.)
- `SendScriptCallback("actor_on_interaction", "smarts", …)` — guide-unlock and
  statistics side effects. Peer-side article discovery is arguably right, but it
  crosses into the encyclopedia/achievement sync domains. **Separate change,
  separate evaluation.**
- `self:show()` (DEV_DEBUG map spots) and `cse_alife_smart_zone.update(self)` —
  the current stub already omits both; leave the diff minimal.

Risk: low. `dist_to_actor` and `nearest_to_actor_smart` are written, never read,
by anything host-authoritative. If the peer's smarts are offline the value is
`math.huge`, which every reader already handles.

Verify: peer stands in a friendly base with YACS on and presses F5 — no CTD, and
the save is allowed (not just "nagged without crashing").

### F2 — One save chokepoint, in C++, after the whole Lua chain

**Delete** the `on_before_save_input` handler at `xrr_callbacks.script:415`. A
handler inside the chain cannot see the chain's verdict — `pairs()` order is
undefined and there is no early-out — so it is the wrong seam by construction.

**Move the delegation to the place the chain already funnels into**: the `save`
console command. `console_commands.cpp:1019-1027` is the single point every save
path reaches *after* `on_before_save_input` has run and returned "allowed" —
F5 (`level_input.script:48-60`), F6 hardsave
([ui_main_menu.script:511](../../xrRazom/gamedata/scripts/ui_main_menu.script:511)),
the menu save dialog, YACS's own `create_emergency_save`, and any future mod
that issues `exec_console_cmd("save …")`. Change the peer branch from *refuse*
to *delegate*:

```cpp
if (xrr_is_peer_session())
{
    xrr_send_peer_quicksave_request();   // was: Msg("Save blocked…"); return;
    return;
}
```

This is the exact mirror of the `load_last_save` delegation that already lives
at `console_commands.cpp:1198`, and it is the align-with-vanilla move: the
peer's save key keeps meaning "save", the whole vanilla + mod veto chain runs
untouched on the peer, the mod prints its own message in the peer's own locale
for free, and **zero new wire messages are needed**.

Keep `main_menu:OnButton_save_clicked`'s client early-return
(`ui_main_menu.script:297`) — a peer browsing the host's named-save list to pick
an overwrite slot is a different feature and out of scope.

### F3 — The host runs its own gate for a peer-initiated save

`OnPeerQuicksaveRequest` (`xrr_net_server.script:176`) must stop being a raw
`exec_console_cmd("save …")`. Fire the host's own chain first and honour it:

```lua
local flags = { ret = false }
SendScriptCallback("on_before_save_input", flags, 2, game.translate_string("st_ui_save"))
if flags.ret then <tell the requester it was refused>; return end
```

Without this, F2 only moves the hole: a host in a firefight savescums by asking
the peer to press F5. With it, the rule is **"a save happens only if the
requesting player and the host both pass their own local gate."**

Rejected alternative — *all connected players must pass*: it is the most
faithful reading of anti-savescum intent, but it needs an N-way request/reply
with a timeout and a partial-answer policy, for a hole that barely exists (a
third peer is not saving anything of its own; its state rides the host's
snapshot). Not worth the machinery. Revisit only if 3-machine play shows it
matters.

**Open decision — how the host answers a refusal.** Success already has a
carrier: `HOST_GAME_SAVED` (0x08), which today the peer only logs
(`xrr_net_rpc.cpp:584`) and could surface as a confirmation. Refusal has none.
Options, in preference order:

1. **Generalise `WARFARE_TIP` (0x82) into a host→one-peer screen message** —
   string-table id + args, composed in the peer's locale, delivered to
   `actor_menu.set_msg`. That is precisely what it already does; only its name
   and payload are warfare-specific. One mechanism then serves warfare tips,
   save refusals, and every future "host tells one peer something". Mints no
   slot, and needs no proto bump: 76 is not published to testers or players, so
   the payload change folds into it (memory `feedback_no_bump_unpublished_branch`
   — "published" is a build shipped out, not a push to `origin`).
2. Reuse `GAME_NEWS` (0x54) — locale-safe via `xrr_news_i18n` parts, but it is a
   PDA news entry, not a screen message, and its targeting needs checking.
3. Mint `0xB4` (next free; canonical list is `xrr_net_rpc.h`, do not trust this
   number). Last resort — a per-case slot for one refusal string is the kind of
   wire growth CLAUDE.md warns against.

Recommend (1), decided before implementation, not during.

### F4 — World-mode flags must reach the peer

Generalise the join `game_mode_flags` byte into a **world-modes word** carrying
every `Is*Mode()` flag that lives in `alife_storage_manager` state, and apply it
into the peer's own state at join so `IsCampfireMode()`, `IsSurvivalMode()`,
`IsAgonyMode()`, `IsTimerMode()`, `IsAzazelMode()`, `IsWarfare()`, `IsStoryMode()`
answer with the **host's world's** value on every machine.

Two requirements the current byte fails:

- It is sent only on the new-peer `SendShowStart` path
  (`xrr_net_server.script:49`); the returning-peer `SendLoadLevel` path
  (`:37`) carries nothing. Both paths need it.
- It must be *applied*, not just displayed — written into the peer's
  `alife_storage_manager.get_state()` so the vanilla predicates read it.

Out of scope here, named so it is not forgotten: `ironman` is a table (uuid,
lives, counters), not a flag; `enable_timer_mode` is a number. Carry the plain
booleans first and leave the structured ones documented as unsupported.

Explicitly **not** part of F4: syncing MCM settings. YACS's gate is MCM-driven,
so F4 does not make the host's YACS configuration authoritative on the peer —
each machine keeps its own. That is the correct scope: MCM sync waits for the
general mod-settings seam (see the DAO plan, `xrr_dao_coop_support.md` §10a),
and F2 makes per-machine MCM settings *harmless* anyway, because each player's
save request is gated by their own machine's rules.

---

## 6. What the fixed behaviour looks like

Peer presses F5, YACS on, host's world has campfire mode off:

1. Peer's `on_before_save_input` chain runs in full. YACS evaluates against the
   **peer's** position, the peer's nearby campfires (already synced — campfire
   lit state rides the interactables domain,
   `xrr_patch_activatables.script:58-106`) and the peer's nearby friendly bases
   (now computable, F1).
2. Not near a campfire → YACS vetoes, prints its own message in the peer's
   locale, `flags.ret = true`, `action_quick_save` returns. **No RPC, no save.**
3. Near a lit campfire → chain passes → `exec_console_cmd("save …")` → C++
   chokepoint delegates to the host (F2).
4. Host runs its own chain (F3). Host also at a campfire → save happens,
   `HOST_GAME_SAVED` acks. Host in a firefight → refusal message back to the
   requesting peer only.

No new save-domain wire message in F1–F3; F4 widens one existing join field.

---

## 7. Staging and gates

| Stage | Change | Gate |
| --- | --- | --- |
| F1 | narrow peer smart stub | peer at a friendly base: F5 → no CTD, save allowed. Peer far from any base: F5 → YACS nag, no CTD |
| F2 | delete Lua handler, delegate at the C++ chokepoint | peer away from a campfire: F5 → nag, **host save file unchanged** (this is the bypass gate — check the host's save list, not just the peer's screen) |
| F3 | host-side gate + refusal answer | host away from a campfire, peer at one: peer F5 → refusal reaches the peer, no save |
| F4 | world-mode word both join paths | host new game with campfire mode ON and YACS's MCM option OFF → peer is gated by the vanilla rule; toggle OFF → peer is not |

Two machines are enough for all four (memory
`feedback_no_bump_unpublished_branch`). Archive both logs before relaunching,
and **do not run `build_gamma.ps1` without `-SkipFlatten` between the run and
reading the peer log** — that is what destroyed the 2026-08-09 peer evidence
(§0).

---

## 8. Mod-triage classification

Per CLAUDE.md's GAMMA triage rule:

| Finding | Class | Fix |
| --- | --- | --- |
| `dist_to_actor` nil on peer | **General gap** — the peer stub discards actor-local bookkeeping every "how far am I from smart X" reader needs. `axr_companions:763` and `xr_conditions:258,265` are further members of the same class, one of them a vanilla CTD | F1, structural |
| Peer save bypasses every gate | **General gap** — xrRazom's delegation ignores the vanilla veto chain it sits inside | F2 + F3, structural |
| World new-game modes stop at the host | **General gap** — one shape, ~8 flags | F4, structural |
| YACS ignores `IsCampfireMode()` | **Mod behaviour, not a defect** — it is a "forces campfire saves" mod and does the same on the host | none |

No `xrr_patch_ish_campfire_saving.script` is needed. That is the point: the mod
was never doing anything unusual — it read a vanilla field we had quietly
stopped maintaining, through a vanilla callback we had quietly stopped honouring.

---

## 9. Implementation record (2026-08-10)

F1–F3 implemented as designed. F4 not started.

### 9.1 Decision taken before implementation

§3's open question resolved in favour of option 1: `WARFARE_TIP` (0x82) is
generalised into `PEER_SCREEN_MSG`, a host → one-peer carrier with a leading
`u8 kind` (0 = warfare auto-capture, arg = raw smart name; 1 = host refused your
save, arg unused). No slot minted. `XRR_PROTOCOL_VERSION` stays at 76 — it is
unpublished, so the payload changes ride it.

Wire changes, both unbumped:

| Message | Change |
| --- | --- |
| `PEER_QUICKSAVE_REQUEST` (0x06) | payload was empty → now `u64 snetid` of the requester |
| `PEER_SCREEN_MSG` (0x82, was `WARFARE_TIP`) | `u8 kind` prepended before the existing `str` |

Because the handshake cannot reject a stale install across these changes,
install drift was guarded by comparing exe timestamps, not by the protocol.

### 9.2 Deviation from the design

One change beyond the planned file set: the `SendPeerQuicksaveRequest` luabind
binding and its thunk were removed (`xrr_net_script.cpp`). Deleting F2's Lua
handler left it with no callers, and leaving it in place would be worse than
dead — any script calling it bypasses the veto chain F2 exists to honour, which
is exactly the defect being fixed.

### 9.3 Gate results

Run 2026-08-10, GAMMA profile `G.A.M.M.A`, YACS enabled, host + peer.
Gate 5 was run separately on the plain-Anomaly pair (warfare is easier to reach
there); all four installs were confirmed on the same build first.

| Gate | Result | Evidence |
| --- | --- | --- |
| 1 — peer in friendly base, F5 | PASS | no CTD and the save was allowed; `attempt to compare` = 0 in both logs |
| 2 — peer far from campfire, F5 | PASS | request never reached the host at all (peer's own chain vetoed first) — the F2 proof |
| 3 — both at lit campfires | PASS | `server - quicksave_4` written 18:34:15, matching the peer's `HOST_GAME_SAVED` to the second |
| 4 — peer at campfire, host in the open | PASS | 2× `PEER_QUICKSAVE_REQUEST refused by host save gate` (18:34:31, 18:34:35), **no** save file written |
| 5 — warfare auto-capture | PASS | capture tip still shown on the peer; 0 `send_rpc_to … dropped` |

Supporting negatives across both GAMMA logs: `FATAL ERROR`, `Access violation`,
`denied by MCM`, `throttled (cooldown)`, and the retired `Save blocked` string
are all 0. The 15 `[SCRIPT ERROR]` entries are identical on host and peer (same
five mod scripts, same lines, same counts, all at load time) — pre-existing
GAMMA noise, not co-op-specific. Plain-Anomaly logs: 0 script errors.

Gate 3's save-file check is the load-bearing one for F2/F3: the previous
quicksave was from the day before, so exactly one save was written all session
while three requests were made. The peer's *screen* looked correct before this
fix too — only the host's save list distinguishes fixed from broken.

### 9.4 Left open, deliberately

- **F4** (world-mode flags reaching the peer) — unchanged from §5; the
  `write_game_mode_config` mechanism in `xrr_rpc_join.cpp` already exists to
  extend, and the returning-peer `LOAD_LEVEL` path still carries no flags.
- **Silent MCM / cooldown denials.** `check_peer_save_load_allowed` still
  refuses without telling the peer, and it consumes the 3 s cooldown *before*
  the Lua gate runs — so a host-refused save still burns it, and a fast retry
  is dropped silently. Now a one-line addition each, given `PEER_SCREEN_MSG`.
- **The load-side mirror defect.** `on_before_load_input` has the same
  ignores-`flags.ret` shape, but the F2 chokepoint does not transfer: quickload
  ends in `CCC_ALifeLoadFrom`, not `CCC_LoadLastSave`.
- **`smart_terrain_warfare.smart_terrain_on_update = NOP`** at
  `xrr_patch_client.script` — unsound rather than merely dead (it rebinds a
  module field after `warfare.script` registered the function *object*, so it
  suppresses nothing and breaks `resetter()`'s unregister). Deletion belongs in
  its own commit and was not folded in here.
