# Corpse loot goes lazy — restoring the corpse-open event

Status: **design, rev 2, reviewed — R1/R2 folded in (§9)**, nothing implemented. 2026-08-26.
Rev 1 proposed two options (eager + explicit signal / lazy trigger restore); the
review (§9) killed both as written and this rev replaces them with one design:
**retire the death-time corpse path entirely**. Origin unchanged: GAMMA triage of
`49- Skill System - Haruka` — Scavenging gains no XP in co-op. The skill is a
symptom; the cause is that xrRazom moved corpse-loot generation from lazy to eager
and nothing replaced the trigger that mods hang off.

Everything below is code reading (doc + review). **Nothing observed in-game.** §8
lists what to run first.

## 1. Problem

Vanilla generates a corpse's loot **lazily**, the first time the corpse is opened.
That moment is the de-facto "corpse looted" event, and mods hook it — not because
it is a good event, but because it is the only one there is.

xrRazom generates loot **eagerly**, on the host, at death — and broadcasts the
corpse contents to every peer ~250 ms later. Generation sets the `death_dropped`
pstor flag on the host; the peer's snapshot reconcile sets it locally
([`xrr_container_sync.cpp:1141`](../../../src/xrGame/xrRazom/sync/xrr_container_sync.cpp:1141)).
So the vanilla lazy branch is gated shut on **every** machine before any player
opens the body, and every rider on it is dropped.

This is a **general gap** (CLAUDE.md GAMMA triage §2) — a class of mod behaviour
we stopped delivering — not a Haruka defect. §2 inventories the consumers that
hang off the same function.

## 2. What vanilla does

**The flag IS the generation marker.** `death_dropped` is written by
[`create_release_item`](../../../xrRazom/deps/death_manager.script:191) itself, right
after its own early-return check — its meaning is "loot generation has run for
this corpse", and vanilla's only triggers are the player's first open
([`motivator_binder:use_callback`](../../../xrRazom/extracted/vanilla_scripts/xr_motivator.script:409))
and NPC looters (`xr_corpse_detection`, which calls `create_release_item` itself).
Vanilla never sets it at death. The only other vanilla writers are two quest
scripts (`tasks_recover_item_on_corpse.script:178`,
`tasks_pump_station_defense.script:247`) that set it manually to *suppress*
generation on pre-stocked quest corpses — a mechanism that keeps working under
this design unchanged.

**Lazy trigger.** The `use_callback` corpse branch is gated on `not death_dropped`
and does four things, then returns:

| Step | Call | Half (§4) |
| --- | --- | --- |
| loot generation | `death_manager.create_release_item(obj)` | world |
| money | `item_money.actor_on_loot_money(obj)` | world |
| faction encyclopedia unlock | `SendScriptCallback("actor_on_interaction", "factions", nil, comm)` | per-player |
| generic use callback | `SendScriptCallback("npc_on_use", obj, who)` | mixed |

When `death_dropped` is already set the function falls through to the
**living-NPC** path instead: `trade_manager.update(corpse)`,
`SetEvent("used_npc_id")`, `xr_meet.notify_on_use`, dialog resets, and
`npc_on_use` again at the tail.

**Nuance the review surfaced:** vanilla is only half-lazy. The *cull* half also
runs at death — [`motivator_binder:update`](../../../xrRazom/extracted/vanilla_scripts/xr_motivator.script:456)
calls `decide_items_to_keep` on the corpse's first dead update (with nil id args,
so its own `death_dropped` guard never engages). Only the *spawn* half (ammo,
cosmetics, community/story items, money) is truly open-time.

**The idempotence trick riders depend on.** `create_release_item` early-returns on
`death_dropped` *inside its own body*, so a wrapper installed over it still runs
on a second call while the base no-ops. Note the asymmetry the review stressed:
the **body** is idempotent, the **wrappers are not** — every call through the
field fires every wrapper.

**Known riders** (GAMMA `D:\GAMMA\mods\`, profile `G.A.M.M.A`):

| Mod | Hook | What it wants |
| --- | --- | --- |
| `49- Skill System - Haruka` (live copy: `G.A.M.M.A. Skill System Balance`, [`haru_skills.script:327`](file:///D:/GAMMA/mods/G.A.M.M.A.%20Skill%20System%20Balance/gamedata/scripts/haru_skills.script)) | file-scope wrap of `create_release_item`; fires `scavanger_effect` on a 0.1 s time event | **per-player**: Scavenging XP, gated on the loot UI being open on that corpse. **world**: `alife_create_item` pass over the corpse (the shadowed base copy also has a low-skill `alife_release` branch; Balance comments it out at `:359`) |
| `447- FDDA Redone - lizzardman` ([`liz_fdda_redone_body_search.script:65`](file:///D:/GAMMA/mods/447-%20FDDA%20Redone%20-%20lizzardman/gamedata/scripts/liz_fdda_redone_body_search.script)) | file-scope **replacement** of Haruka's wrap, calling the captured pristine original; arms a latch (`haruka_scav_skill_npc`) consumed at body-search UI open | re-times the above behind its search animation |
| `452- Interaction Dot Marks - Catspaw` (`ui_hud_dotmarks.script:5815`) | pokes `fddar_bodysearch.*` — a namespace that does not exist in this modlist (the script is `liz_…`), and the fields it sets are file-locals there | dead as installed; ignore |
| `208- Ironman Roguelite`, `Momopate's Anti Savecum` | wrap `create_release_item` | loot determinism / corpse handling |
| vanilla `xr_corpse_detection` | calls `create_release_item(corpse)` for NPC looters | NPC looting |

Load-order note: all mod wraps are installed at file scope; xrRazom's peer patch
runs later (`xrr_callbacks.on_game_start`), so today's blanket NOP (§3) discards
the whole wrapper chain on peers.

## 3. What xrRazom does today

**Host — eager.** [`xrr_on_entity_die`](../../../src/xrGame/xrRazom/sync/xrr_alife_send.cpp:852)
calls [`xrr_finalize_corpse`](../../../src/xrGame/xrRazom/sync/xrr_alife_send.cpp:935)
immediately (empty-handed NPC) or after the active-slot weapon physically drops
(OnItemDrop bridge, 1.5 s deadline fallback). That runs Lua
[`xrr_corpse_finalize`](../../../xrRazom/gamedata/scripts/xrr_net_client.script:1088)
→ `create_release_item` + `actor_on_loot_money`, then schedules the corpse
broadcast (250 ms).

**Peer — suppressed and pre-gated.** [`xrr_patch_client.script:598`](../../../xrRazom/gamedata/scripts/xrr_patch_client.script:598)
blanket-NOPs the chain. And — the rev 1 error the review caught — the death-time
broadcast is **unsolicited and reconciled by every ready peer**
([`xrr_container_sync.cpp:724`](../../../src/xrGame/xrRazom/sync/xrr_container_sync.cpp:724)),
whose corpse tail sets `death_dropped` locally
([`:1141`](../../../src/xrGame/xrRazom/sync/xrr_container_sync.cpp:1141)). So a peer
that witnessed the kill has the gate closed **~250 ms after death**, long before
its first open — the lazy branch never runs on peers at all (rev 1 claimed "first
open with a NOP inside"; wrong).

**Resulting matrix (corrected).**

| | Loot spawned | `death_dropped` set | Lazy branch ever runs | Rider fires |
| --- | --- | --- | --- | --- |
| Host | at death | at death (by generation) | no — gate closed | erratic — see below |
| Peer (saw the kill) | never (host snapshot) | at death + ε (push reconcile) | never | no |
| Peer (joined later) | never | never (§7 census leg is dead) | first open, NOPs inside | no |

**Host row nuance (GAMMA):** the host runs the mod chain un-patched, so the eager
call at death goes through FDDA's replacement and arms its latch with the freshest
kill. Whether that latch is ever *consumed* is config-dependent: the only
consumers found are the no-animation branch
([`liz_fdda_redone_body_search.script:153`](file:///D:/GAMMA/mods/447-%20FDDA%20Redone%20-%20lizzardman/gamedata/scripts/liz_fdda_redone_body_search.script))
and the dead dot-marks hook — the animation path shows no consumer, which is
the known "fddar scav bug" that `liz:151`'s own fix-flag guard names. So host
reality today is somewhere between "zero" and "erratic freshest-kill-only XP
plus wrong-corpse world passes", depending on the body-search MCM config. §8
test 2 treats either outcome as consistent with the diagnosis.

**Second-order, same root:** with `death_dropped` pre-set, the host's
`use_callback` takes the living-NPC path for corpses (`trade_manager.update` on a
corpse, `xr_meet`, dialog resets), and the faction encyclopedia unlock never
fires. `npc_on_use` survives via the fall-through tail.

## 4. Design principle

The event is **local** — vanilla fires it on the machine whose actor opened the
body, and so do we. **No new wire message, no protocol bump**
(`CONTAINER_OPEN`/`CONTAINER_CONTENTS` already exist; the one message this design
deletes, §7's `JOIN_ENTITIES_BULK`, retires its slot in place — R2).

The riders split the way [`xrr_peer_use_intent_seam.md`](xrr_peer_use_intent_seam.md)
§3 splits use verbs — **per-player** (XP, stats, encyclopedia: every player, own
machine, own first open) vs **world** (item spawn/release on the corpse:
host-authoritative, once ever). Rev 1 called the peer-side protection of the world
half "luck"; the review corrected this: it is **already the contract**, enforced
by two deliberate structural guards —

- the C++ client-create gate, armed at
  [`xrr_patch_client.script:460`](../../../xrRazom/gamedata/scripts/xrr_patch_client.script:460)
  (blocks Lua-facing `alife():create`/`register` at the binding; the
  `alife_create_item` wrap above it exempts only the peer's own actor), and
- the host-owned release refusal at
  [`xrr_core.script:188`](../../../xrRazom/gamedata/scripts/xrr_core.script:188),
  whose comment names "corpse loot and mod sweeps" as its purpose.

Haruka's world pass exercises the create channel (the base copy's release branch
is commented out in the live Balance shadow — §2), but both guards matter: the
release refusal is what makes the whole *class* safe, not this one mod's current
shape. No per-handler contract parameter is needed; rev 1's §6.3 option is
withdrawn as an unrequested abstraction.

## 5. The fix — retire the death-time corpse path

Generation returns to vanilla's trigger and the corpse-contents channel becomes
solicited-only. This deletes code rather than adding it:

**Deleted (host side):**

- the finalize block in `xrr_on_entity_die` — `mark_pending_death_drop`, the
  immediate/empty-handed branch, `xrr_finalize_corpse`, Lua `xrr_corpse_finalize`;
- the pending-death-drop machinery: the inline OnItemDrop bridge call in the
  engine file, [`xrr_on_inventory_owner_item_drop`](../../../src/xrGame/xrRazom/sync/xrr_alife_send.cpp:957),
  `tick_pending_death_drops` and the 1.5 s deadline;
- the death-time `xrr_schedule_corpse_broadcast` call. The scheduling utility
  itself **stays** — the container-detach handler uses it as the addon-swap
  corrective ([`xrr_container_sync.cpp:1451`](../../../src/xrGame/xrRazom/sync/xrr_container_sync.cpp:1451)).

Untouched: `NPC_DIED`, the ragdoll corpse-pose streaming (`register_corpse`), the
reconcile pipeline, and the reconcile's `death_dropped` tail — under lazy
generation the peer's first snapshot arrives just after its own open, so that same
line starts setting the flag at *vanilla's* timing and keeps doing its real job
(closing the branch so money and riders don't re-fire on re-opens).

**Host flow:** vanilla, unmodified. First open → `use_callback` corpse branch →
generation (through the live mod chain, so wrappers fire at the right moment on
the right corpse) → money, faction unlock, `npc_on_use`. NPC looters self-serve as
in vanilla. The physics-UAF deferral (e6256db0b) is not re-opened: that crash
needed two *unsolicited* snapshots oscillating around the weapon drop; with the
death push gone, snapshots are solicited-only (one per open, 5 s TTL) and cannot
oscillate. The other two eager-era motives are equally moot: "peers must see final
loot the instant they open it" (27a1d6a6a) is already served by the solicited
deferred send that stale save-game corpses use today, and "the Lua death callback
never fires for peer kills" (3b70b9a44) is irrelevant when generation is
open-driven rather than death-driven.

**The fact channel is the transport — the snapshot is only the corrective.**
The death snapshot is not merely retire-able; it is largely redundant *today*.
Generation's spawns are corpse-parented, and the stage-5c creation seam
([`xrr_on_item_created_in_parent`](../../src/xrGame/xrRazom/sync/xrr_world_items.h:55),
hooked at both engine mint sites, corpse parents explicitly deliverable —
[`xrr_world_items.cpp:1086`](../../src/xrGame/xrRazom/sync/xrr_world_items.cpp:1086))
already announces each one to every peer as `ITEM_SPAWN(parent = corpse)`; every
`keep_item` cull goes through the global `alife_release` wrap, which in-session
routes host-owned items to `xrr_release_entity`/GE_DESTROY
([`xrr_core.script:212`](../../../xrRazom/gamedata/scripts/xrr_core.script:212)) —
the destroy path peers already mirror — with `xrr_on_host_alife_item_release`
catching raw/offline releases; reparents into the corpse ride
`xrr_on_npc_item_added` → `ITEM_MOVE`; and the death weapon drop already reaches
peers through the shipped drop path, which this design does not touch. Under
lazy generation these same seams fire at
first open instead of at death — corpse contents converge by facts on **all**
peers, opener or not, with no corpse-specific push channel at all. What the
snapshot uniquely carried — money, the `death_dropped` set, full-set
reconciliation — reduces to: money (the lootable money **item** is minted by
`actor_on_loot_money` on the generating trigger — host `use_callback`, or the
extended `xrr_ensure_corpse_loot` for peer-first opens (R1) — and then rides the
creation seam like any spawned item; the snapshot's raw money tail is only the
mirror-field corrective), the opener's flag (the vanilla body sets it locally at
[`death_manager.script:191`](../../../xrRazom/deps/death_manager.script:191), making
the reconcile tail belt-and-suspenders, kept because it is also the re-open
guard), and self-heal (the solicited snapshot's actual job — the same
request/echo corrective role boxes already have).

**Peer-open flow:** already shipping. `StartCarBody`
([`UIGameSP.cpp:236`](../../../src/xrGame/UIGameSP.cpp:236)) →
[`xrr_request_container_open`](../../../src/xrGame/xrRazom/sync/xrr_container_sync.cpp:1746)
→ `CONTAINER_OPEN` → host [`handle_container_open`](../../../src/xrGame/xrRazom/net/xrr_rpc_npc_trade.cpp:68)
→ `xrr_ensure_corpse_loot` → deferred solicited snapshot. Today a "fallback for
stale save corpses"; under this design it is **the** generation path for
peer-first opens — same shape as vanilla MP's request/echo item model. One
change (R1): `xrr_ensure_corpse_loot` grows the money half — `create_release_item`
**plus** `item_money.actor_on_loot_money` — becoming the full world half of
vanilla's corpse branch. Without it corpse money is never converted for a
peer-first open (the host's own later open falls through the closed gate), a
regression against today's `xrr_corpse_finalize`, which runs both. The addition
is idempotent — the conversion zeroes `corpse:money()` — and also closes the
same gap on today's stale-save fallback path.

**Peer local riders:** the blanket `create_release_item = NOP` becomes leaf NOPs,
so at the peer's first open the vanilla branch runs, wrappers fire over an inert
body, and the body's own `se_save_var` closes the local gate exactly as in
vanilla.

Inertness does **not** rest on this list being complete — it cannot be. A mod is
free to add a spawn leaf the list has never heard of, and GAMMA Economy's
`death_manager` adds four (`try_spawn_powders` / `_bullets` / `_casings` /
`_sin_artefacts`). What holds is the client alife-spawn gate in
[`alife_simulator_script.cpp`](../../../src/xrGame/alife_simulator_script.cpp:612),
which refuses every non-actor-parented spawn on a peer — `create_ammo` included,
since the three ammo-class leaves above reach it and nothing else would have
stopped them. The leaf NOPs suppress RNG churn and keep the log quiet. The peer
NOP set:

| Function | Disposition | Why |
| --- | --- | --- |
| `create_item`, `try_spawn_ammo`, `spawn_cosmetics` | NOP (as today) | world spawns |
| `keep_item` | RETURN_FALSE (as today) | holds every `alife_release` reachable from `decide_items_to_keep`. It is **not** what makes this path inert: `create_release_item` sets `death_dropped` before calling `decide_items_to_keep`, which re-reads that var and returns, so `keep_item` never runs from here. The NOP earns its place at the other two `decide_items_to_keep` callers ([`xr_motivator.script:362`](../../../xrRazom/extracted/vanilla_scripts/xr_motivator.script:362), `:456`), where the flag is not yet set |
| `set_weapon_drop_condition` | NOP (as today) | unreachable while `keep_item` is NOPed, but it spawns ammo and writes item condition, which no gate catches — cheap insurance |
| `item_money.actor_on_loot_money` | **NOP (new)** | now-live branch would generate divergent local money; the money item is minted host-side (R1: `use_callback` or the extended `xrr_ensure_corpse_loot`) and arrives like any spawned item. Also closes a live today-bug: a late joiner's un-gated lazy branch already runs this locally (§3 matrix row 3) |
| `death_manager.item_by_story_id` | **wrap `init_drop_settings` to empty it (new)** | the body's story-id branch evaluates a condlist via `xr_logic.pick_section_from_condlist` ([`death_manager.script:201`](../../../xrRazom/deps/death_manager.script:201)) — condlist side effects (`%+info%`) execute on the peer and info portions replicate. A one-shot `= {}` at patch time is NOT enough: `init_drop_settings` repopulates the table at actor spawn (`bind_stalker.script:53`), after `on_game_start` — so wrap it to empty the table after it runs |
| `create_release_item` | **un-NOP** | wrappers must fire |

## 6. Accepted costs and edge cases

1. **Host is first-opener-gated.** A peer-first open sets the host's
   `death_dropped` (generation ran), so the host's own later open takes the
   fall-through: no host XP or faction unlock for that corpse. Peers never have
   this problem (each one's local flag stays unset until its own open). Accepted:
   it also answers rev 1's §6.4 farming question conservatively for the host, and
   an already-looted corpse is a diminished prize anyway.
2. **Peer-triggered generation fires mod wrappers on the host.**
   `xrr_ensure_corpse_loot` calls the wrapped field, so FDDA's latch arms for a
   corpse the host didn't open. No wrong XP — Haruka's UI gate blocks it — but the
   world dup/delete pass can run over that (host-owned) corpse at the host's next
   body-search. Accepted as FDDA's own latch pathology at much lower frequency
   than today's every-death arming; revisit as a dedicated FDDA patch only if §8
   shows it in practice. More broadly: **the target is SP parity.** FDDA's
   config-dependent latch consumption (§3) breaks Scavenging in single-player
   GAMMA too — that bug is FDDA's, and this design restores the co-op behaviour
   to whatever the installed body-search config does in SP, no better.
3. **Detach-corrective early flag.** The addon-swap corrective (§5) is an
   unsolicited corpse snapshot; a third peer that never opened that corpse
   reconciles it and closes its local gate early — its riders never fire for that
   one corpse. This is now the *only* unsolicited corpse snapshot left (everything
   else rides the fact channel, which sets no flags), so the exposure is a single
   rare path: a scope swap inside a corpse another peer has open. Accepted.
4. **Death-grip window.** Opening a corpse within ~500 ms of death can catch the
   active weapon mid-drop in the solicited snapshot; no oscillation is possible
   (no second unsolicited send), and the 5 s TTL re-request self-heals, but a
   transient duplicate (corpse list + ground mirror) is conceivable. §8 gates it;
   if it bites, the contained fix is a short defer in `handle_container_open`
   while the corpse still holds an active-slot item — not a return of the
   pending-death-drop machinery.
5. **Late joiners** need nothing: no local flag → riders fire once at their own
   first open, which is the desired per-player semantics. This is what lets §7
   delete the census leg instead of wiring it up.
6. **Open: no avatar guard on corpse loot generation.** The host's Corpse arm of
   `handle_container_open` (`net/xrr_rpc_npc_trade.cpp`) calls Lua
   `xrr_ensure_corpse_loot`, which runs `death_manager.create_release_item`, with no
   player-dummy check, and the peer's `xrr_request_container_open`
   (`sync/xrr_container_sync.cpp`) does not exclude avatars either. Avatar corpses are
   not lootable today, so this is a missing guard, not a live bug. The guard belongs
   at the host's Corpse arm.

## 7. Cleanups folded in

Both rev 1 finds are confirmed dead and, under this design, stay dead — delete:

- the join-census loot-flag leg: [`xrr_join_sync.cpp:340`](../../../src/xrGame/xrRazom/sync/xrr_join_sync.cpp:340)
  → [`OnJoinEntity`](../../../xrRazom/gamedata/scripts/xrr_net_client.script:1018)
  writes `xrr_sync_state.looted`, which nothing reads (Lua or C++). This kills
  `JOIN_ENTITIES_BULK`'s only sender and only consumer (both kinds — box and
  corpse — feed the same dead table), so the message itself is retired: its
  `0x0A` slot stays in the enum as a `// retired` marker — no renumbering, no
  `XRR_PROTOCOL_VERSION` bump, a deliberate documented gap in the no-gaps
  convention (R2);
- [`xrr_net_server.IsUsedStorage`](../../../xrRazom/gamedata/scripts/xrr_net_server.script:362)
  and its `_G` export (`:773`) — no C++ caller, no Lua caller.

## 8. Verify before building

Pre-build, one host+peer session, confirms §3's corrected matrix:

1. Host kills two stalkers, loots the **first-killed** — Scavenging must not move
   (`<HARU>` debug lines, or the skill page).
2. Host kills one stalker, immediately loots it (freshest kill) — per §3 the XP
   *may* fire here today; either result is consistent with the diagnosis, so do
   not read a tick here as "no problem to solve".
3. Peer loots any corpse — Scavenging must not move on the peer.
4. Log check: peer's `use_callback` fires at all for a mirror corpse (the design
   assumes mirror NPCs carry motivator binders — verify once, cheaply, before
   building on it).

Post-build gates (host + 1 peer per the default scale):

1. Host first-open: XP on the opened corpse, faction unlock fires, loot appears.
2. Peer first-open: XP on the peer, loot **and the money item** appear after the
   solicited snapshot (R1); host gets no XP for that corpse (accepted cost §6.1)
   and generation ran host-side exactly once.
3. Both open the same corpse (host first, peer second and vice versa): loot
   generated once, each opener's per-player riders fire at most once per machine,
   money correct on both.
4. Death-grip window: kill and open within ~1 s — no crash, no lasting duplicate
   weapon (§6.4).
5. Seam timing under lazy: the creation/release seams were tuned in the eager
   era, when death-gen facts fired with no loot UI up anywhere. Now they fire at
   open, possibly with a *peer's* loot window already showing that corpse — verify
   the fact-apply + UI refresh handles it (same shape as a trade restock under an
   open window).
6. Save/load on host and peer after looting: `death_dropped` persists, no re-fire,
   no loot regeneration.
7. Late joiner opens a pre-looted corpse: riders fire once, no money/loot
   divergence.
8. Host NPC looter (`xr_corpse_detection`): generation fires once at the NPC's
   loot; peers opening the corpse afterwards see the post-loot state; the host
   player's own later open fires no riders (flag already set — the same thing SP
   does when an NPC loots first).

## 9. Review record — adversarial review of rev 1, 2026-08-26

Fable reviewer, charter: attack §5B's separation claim, §3's matrix, §6.2's
inertness, §4's split, proportionality; sanity-check §7. Verdict: **both rev 1
options rejected**; user directed the rewrite to the lazy design with the
death-time path retired ("B-extended"). Dispositions:

| # | Sev | Finding (compressed) | Disposition |
| --- | --- | --- | --- |
| F1 | MAJOR | Peer gate closes at death + ε: unsolicited death push is reconciled by every ready peer and its tail sets `death_dropped` — §3 matrix cell wrong; rev 1's Option B (kept the push) could never fire peer riders | Matrix corrected (§3); death push retired (§5), so the reconcile's flag-set lands at vanilla timing by itself |
| F2 | MAJOR | §5B's "hazard is broadcast-only" reading of e6256db0b verified true — but eager gen was also load-bearing for 27a1d6a6a ("instant loot") and 3b70b9a44 ("peer kills"), and gen-before-first-broadcast kept the cull invisible to peers | All three motives dissolved by solicited-only contents (§5); cull-visibility race gated in §8 with a named contained fix (§6.4) |
| F3 | MAJOR | Option B fused per-player and world gates on the host: peer-first open kills the host's riders; §6.6's "latch correct again" false for peer-triggered gen | Host first-opener gating accepted and documented (§6.1); FDDA latch mis-arm accepted (§6.2) |
| F4 | MAJOR | §4's "luck, not the contract" wrong: create gate + release refusal are deliberate structural guards, and rev 1 missed that Haruka's low-skill branch calls `alife_release` (the covered-but-unexamined half) | §4 re-framed; explicit-parameter option withdrawn |
| F5 | MINOR | §6.2 inertness holds (every release lives in `keep_item`) except the story-id condlist evaluation side-channel; body also writes the local flag (benign) | Leaf-NOP table extended: `item_by_story_id = {}`, `set_weapon_drop_condition` kept (§5) |
| F6 | MINOR | Option A's replay list broke §4's own split (`actor_on_loot_money` on peers) and re-opened double-fire for flagless late joiners | Moot — Option A rejected; money NOPed on peers regardless (§5); late joiners resolved flag-free (§6.5) |
| F7 | MINOR | §3 host row overstated ("zero"): GAMMA+FDDA host XP fires erratically on loot-the-freshest-kill; §2 credited 452 with a call into a nonexistent namespace | Host row corrected + §8 test 2 worded to avoid a false refutation; 452 row marked dead as installed (§2) |
| F8 | NOTE | Vanilla is only half-lazy — `motivator_binder:update` culls on the first dead update | Noted (§2); narrows the open-time cull the F2 race can touch |
| F9 | NOTE | §7 both confirmed dead (table written never read; `IsUsedStorage` uncalled incl. `_G` export) | Both deleted (§7); census leg not revived since the design needs no late-join flags |

**Rev 2 addenda (same day, post-review):**

- User-directed: the fact-channel transport statement (§5) — the creation /
  arrival / release seams already carry corpse mutations item-by-item, demoting
  the solicited snapshot to corrective + money tail; §6.3 narrowed, §8 gate 5
  added.
- Self-review corrections: Balance's live `haru_skills` comments out the
  low-skill `alife_release` branch (§2 row, §4 rephrased); `init_drop_settings`
  repopulates `item_by_story_id` at actor spawn, so the peer NOP must wrap it
  rather than empty once (§5 table); the `keep_item` cull's peer-visible removal
  rides the `alife_release` wrap → GE_DESTROY path in-session, not the
  alife-release seam (§5); FDDA latch consumption is config-dependent — the
  known "fddar scav bug" — so §3's host row spans zero-to-erratic and §6.2 pins
  the goal to SP parity; late-joiner local money generation identified as a live
  today-bug the money NOP also closes (§5 table); NPC-looter gate added (§8.8).

**Rev 2 review, 2026-08-26** — design-review pass; §2/§3/§5/§7 anchors
re-verified in-tree, including the live GAMMA copies of `haru_skills` and
`liz_fdda_redone_body_search`. Two findings, both accepted:

| # | Sev | Finding (compressed) | Disposition |
| --- | --- | --- | --- |
| R1 | MAJOR | Peer-first open never converts corpse money: `xrr_ensure_corpse_loot` ran `create_release_item` only, the host's later open falls through the closed gate, and the snapshot money tail is a raw mirror field the loot UI cannot loot (vanilla mints a money item for exactly that reason) — a regression vs today's `xrr_corpse_finalize`, which runs both | `xrr_ensure_corpse_loot` extended with `actor_on_loot_money` (§5); money wording corrected in the transport paragraph, the peer NOP table, and §8 gate 2 |
| R2 | MINOR | §7's census deletion kills `JOIN_ENTITIES_BULK`'s only sender+consumer while §4 claimed the message set unchanged; slot disposition unstated | Slot retired in place — no renumber, no proto bump (§4, §7) |

## 10. Open

Implemented and merged. The origin bug is fixed in-game (GAMMA Scavenging XP rises on the peer)
and the base-Anomaly gates pass. Not exercised in-game: FDDA body search, the faction
encyclopedia unlock.
