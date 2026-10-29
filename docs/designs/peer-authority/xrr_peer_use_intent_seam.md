# Peer→host use-intent seam — design

Status: **implemented**; the §7 rollout is complete apart from the backpack-poll migration.
Open items: §10. How it works now: `docs/guides/peer_world_actions.md`. Rev 4 (rev 3 + dynamic verb
registration: the `WORLD_USE_INTENT` envelope is now minted, string-named verbs replace
the typea range and the byte-allocation table; change record in §9, review record §8).
Context: `docs/designs/world/xrr_runtime_world_seed.md` §D5 (workbench exemplar),
`docs/gamma/mods/hideout_furniture.md` (§2 instruments, §3 entity classes).

## 1. Problem

"Peer used world object X, host must run the consequences" is re-implemented per case:

- `INTERACT` (0x5A) grew a sub-action byte: typea=0 campfire, typea=2 button — both
  *symmetric state events* — and now typea=3 (D5 workbench, uncommitted), which is a
  different animal: an *asymmetric request* ("host, materialize the workshop stash").
  `state` is meaningless for it, and the host's fanout relay
  ([xrr_rpc_world.cpp:476](../../../src/xrGame/xrRazom/net/xrr_rpc_world.cpp:476)) sends it
  to peers who can only no-op it.
- Host dispatch is a hardcoded if-chain in `OnPlayerInteracted`
  ([xrr_net_client.script:320](../../../xrRazom/gamedata/scripts/xrr_net_client.script:320))
  that names `xrr_patch_hideout_furniture` directly — every new verb edits the shared
  net-client file and couples it to a mod patch. Any *numeric* verb scheme keeps a
  variant of this cost: a central id table both machines must agree on, hand-edited per
  verb — a wall for third-party patches.
- The resolve-or-request machinery exists in three hand-rolled copies (two polls + one
  forward): `peer_resolve`/`peer_with_stash` in
  [xrr_patch_hideout_furniture.script:32-63](../../../xrRazom/gamedata/scripts/xrr_patch_hideout_furniture.script:32),
  and the backpack pair in
  [xrr_patch_client.script](../../../xrRazom/gamedata/scripts/xrr_patch_client.script:812)
  (`UICreateStash:OnAccept` forward at `:815`; quick-release `iterate_nearest` poll,
  60×0.25 s + give-up, at `:843-905`). Every next mod would copy-paste a fourth.
- The **creation** direction already has a one-off wire: `PEER_STASH_DEPLOY` (0x63,
  peer→host, backpack/tent/sleepbag). It is the right *model* but is hardcoded to the
  vanilla stash flow.

## 2. The action surface, surveyed

Per fixture, what a player can actually do and what each action touches. The recurring
split: every action has an **actor half** (the requester's own inventory/UI) and a
**world half** (entity + `se_object`/mdata state the host owns).

| Fixture / action | Actor half | World half | World-half carrier today (host→peer) |
| --- | --- | --- | --- |
| Lamp **toggle** (`ui_furniture_light.toggle_light:157`) | consumes/degrades matches or tool (`:179-190`) | `hf_obj_manager.update_data{is_on}` → binder drives the engine light | ✅ D3 mutation voice (I3) |
| Lamp **refuel** (`:64`) | consumes `fuel_section` item | `wrapper.fuel = 1.0`, flushed to `hf_data.condition` (`bind_light_furniture:225`) | ✅ D3 voice — but the live value sits in the **binder instance**; the host handler must write the binder when online and fall back to mdata when not (§5 presence contract) |
| **Pickup** — lamp/prop (`bind_hf_base:110`), piano (`ui_furniture_piano:868`), radio (`placeable_radio:446`) — piano/radio have their **own** bodies, so each mod wraps its own site; one shared verb | item arrives via the gift-leg grant (§3) | release cascade: `hf_on_before_furniture_release` + linked-stash release (`bind_workshop_furniture:25`) + entity release | ✅ ENTITY_RELEASED / seed |
| Workbench **use stash** (D5, shipped uncommitted) | — | host `GetStash` creates companion box + bridge key | ✅ se_object rider + online delta |
| Stove **access stash** (`ui_stove_furniture:21`) | — | same lazily-created box, link in `m_data.stove_stashes` | same rails as D5 |
| Stove **cook** (`ui_stove_furniture:160-199`) | bulk `transfer_item` of ALL stash contents → actor, leftovers back on GUI hide; plus a peer-side `set_switch_online` on a host box (`:123`) | — | ⚠ must ride the container-take rails; **verify coverage of script-driven bulk `transfer_item` before the stove patch** — likeliest next desync in the family |
| Stove **pickup** (`:139`) | stash contents evacuated to actor | stash + fixture released | same container-rails caveat as cook |
| Harvester **open stash** (`bind_artifact_harvester:140`) | — | box create, link in `m_data.harvester_stashes` | same rails as D5 |
| Alarm **toggle** (`bind_alarm_system:44`); Expansion clock/fan binders are the same is_on class | — | `hf_obj_manager` is_on | ✅ D3 voice |
| **Placement** (any placeable; `placeable_furniture.create_object:125`) | source item leaves requester's inventory (ordering: §3) | I1 entity mint + I2 CSE rewrite + I3 mdata init, at pos **+ rotation**, seeded with the item's `hf_data` | seed runtime voice + D3 blob — *once the host does the creating* |
| Backpack/tent/sleepbag **deploy** (vanilla) | source item released locally | host creates `inv_backpack` + map spot | ✅ shipped: `PEER_STASH_DEPLOY` + STASH_ADD |
| Showcase **mount/unmount** (`weapon_showcase.script:210,301,411`) | the weapon item leaves/returns to the peer's inventory — trade/container rails | **display entity**: world-parented `alife_create_item` + CSE weapon-data rewrite (`:217-222`), fired from `ActorMenu_on_item_before_move` on the acting machine only — a deploy verb with an args payload (case id, slot, section) | ❌ nothing today; peer-mounted weapon gets a display on **no** machine |
| Trading computer (sell) | per-player money + items | trade | **not this seam** — ITEM_INTENT/trade rails |

Rev-1 mis-classified the toggles ("alarm = D3 carrier, not this seam" is only the
host→peer half — a **peer's** `update_data` writes its local copy and the host never
learns; D3 is the *return* path) and rev-2 mis-classified the showcase (the item half is
trade rails, but the display entity can only come from this seam — the row is split
above).

Out of scope, unchanged: autonomous binder simulation (fuel drain
`bind_light_furniture:183`, harvester production ticks). ⚠ Hazard note, though: the
harvester's production tick calls `alife_create` on whichever machine runs the binder —
on a peer the gate nils it, and any unguarded use of the result is the same CTD class as
S1. The binder host-gating design must not slip far behind this seam. Radio/piano *play*
state is binder-local sound (no `hf_data`) — cosmetic divergence, accepted.

## 3. The authority split — the seam's core principle

Three facts make the design fall out:

1. **The client-create gate blocks only what the host owns.** Actor-parented spawns pass
   ([alife_simulator_script.cpp:643](../../../src/xrGame/alife_simulator_script.cpp:643),
   `:655`) — a peer minting into its *own* actor is sanctioned (quest rewards do it,
   `OnQuestReward` → `alife_create_item(section, db.actor)`), and ITEM_INTENT ADD
   reports it upstream.
2. **The peer's inventory is peer-authoritative; the world is host-authoritative.**
3. **The host always knows who asked.** The envelope is peer→host; its dispatcher
   resolves the sender connection → netid (dummy registry, decimal string per the u64
   rule) and hands it to every handler. No wire field needed.

So every verb decomposes the same way: **the requester performs the actor half locally,
the host performs only the world half, and the answer comes back as replicated state or
an existing targeted channel — never as a new response message.** Consequences:

- Host verb handlers are **never** the mod's vanilla function verbatim — those mix
  halves (`toggle_light` would degrade the *host's* matches; `wrapper:pickup()` would
  mint into the *host's* actor). The per-mod handler is the world half extracted.
- **Pickup** (the sharp case) is single-authority, not split: the host handler reads
  the *authoritative* condition, runs the release cascade, and delivers the item to the
  requester via the existing gift leg — a host-synthesized `XrrItemSnapshot` through
  the same targeted relay + recipient-side `xrr_spawn_gift_into_actor`
  ([xrr_send_to_peer.h:32](../../../src/xrGame/xrRazom/sync/xrr_send_to_peer.h:32)) the
  RMB "Send To" flow uses (host-as-source is already a valid leg). One mint site, one
  release site, both host-decided: two peers racing the same fixture → first request
  wins, second finds the entity gone and no-ops; a host-player vanilla pickup racing a
  peer request resolves the same way; a peer timeout affects only UI messaging, never
  item existence. (Rev 2 had the peer mint locally on an "entity gone" poll — the
  review killed it: "gone" cannot attribute *why*, so cross-machine races dupe, and a
  timeout-then-late-release lost the item. §8 F2/F3.)
- **Placement** holds the source item until the fixture is confirmed: send the deploy
  verb (item section + transform + the item's `hf_data`/se_object blob in `args` — the
  full table, `transfer_item_data` copies more than condition), poll fixture-appeared,
  release the source item in `on_ready`. Crash/disconnect inside the window leaves item
  + fixture both alive — **dupe-favoring by policy** (below). The backpack flow's
  release-first order is loss-favoring and stays as-is only because `inv_backpack`
  creation is infallible in practice; furniture creation has real nil paths
  (`placeable_furniture.script:126-136`).

**Failure policy, per verb class** (the mechanism does not give one guarantee for all —
each class states its own):

| Class | On host-miss / timeout / crash window | Policy |
| --- | --- | --- |
| Fire-and-forget toggles | matches consumed, no echo | accepted skew exposure, self-heals on next host flush |
| Stash materialization | poll gives up loud | retryable — click again |
| Pickup / destructive | host decides both halves | **never loss-favoring**; worst case = fixture released, gift snapshot in flight on a reliable lane |
| Deploy / placement | item held until confirm | **dupe-favoring**; loud log on give-up with the item intact |

Known accepted limit (all classes): a host save rollback resurrects world state while
PeerDb keeps peer inventory — a pickup before the rollback dupes, a placement loses the
fixture but keeps the item. Pre-existing for backpack deploys; systematic here; not
solvable inside this seam.

## 4. Where the peer-side hook belongs

**At the mod's consequence function, per mod — not at `ui_on_interaction`, not in
`bind_hf_base`, not at `hf_obj_manager`.** Reasons:

- `ui_on_interaction` (config functor, resolved per-use in
  `bind_hf_base.hf_binder_wrapper:use_callback`) is the *entry*: it opens a local
  dialog, which is peer-safe. Hooking there means re-implementing dialog flows.
- A generic `bind_hf_base:use_callback` wrap has nothing generic to do, and only covers
  the HF family.
- The `hf_obj_manager` choke point (every satellite funnels through it) looks like the
  general hook but is wrong: peer binders write `condition` through the same funnel
  every frame (`bind_light_furniture:195`), so a "forward all writes" hook would spam
  verbs from simulation noise. Per-button wraps cost hand-copied mod-function bodies
  that drift when GAMMA updates the mod — accepted, and it is why each patch pins the
  wrapped function names in its header comment.
- For placement, wrap `create_object` itself. `hf_on_furniture_spawn` is **not** usable
  as the intercept: it fires *inside* `create_object` after the `alife_create`
  (`placeable_furniture.script:163`), which the gate nils on a peer — `create_object`
  bails at `:136` before the callback ever runs. (The I4 callbacks remain useful
  host-side, e.g. release-cascade hooks.)

Per-mod wrapping keeps the host side one-patch-per-mod too: the same patch file owns
both halves, as `xrr_patch_hideout_furniture` already does.

## 5. Wire — one envelope, string-named verbs

**`WORLD_USE_INTENT` — one new slot, peer → host, reliable.** Minted now because
dynamic registration is a requirement, and a dynamic verb id cannot ride a fixed-shape
message: deriving bytes locally mis-routes silently the moment the two machines register
different sets (a script-only addon doesn't move the config fingerprint), and a
host-synced name→byte table is a join message + session state whose only job is
compressing a string. Verbs are user clicks — the name goes on the wire:

```
str verb        -- namespaced: "hf:lamp_toggle", "gadgets:alarm", "xrr:<ours>"
u32 obj_id
u8  state       -- the ubiquitous bool, first-class
str args        -- "" for most verbs; encoding owned by the registering patch's
                -- writer/reader pair (rare traffic — an opaque blob is
                -- proportionate; heavy/hot data never rides this message)
```

Consequences of the envelope replacing rev-3's two carriers:

- **INTERACT reverts to what it was**: symmetric state events, typea 0–2, unconditional
  relay. No verb range, no range fence (review F7 gone), no relay raw-peek (gone), and
  the §1 semantics mixing is fixed at the root — requests and state events are
  different messages again. D5's typea=3 is uncommitted; it migrates to
  `"hf:workshop_stash"` in the envelope commit and the typea is never shipped.
- **`PEER_STASH_DEPLOY` stays vanilla-only forever.** Placement and showcase-mount are
  just verbs with `args` payloads (`"hf:place"`, `"hf:showcase_mount"`), so 0x63 never
  generalizes — the rev-3 sub-action byte and the `PEER_DEPLOY_INTENT` rename are both
  moot. Whether the vanilla stash deploy itself ever migrates into a verb is a
  no-pressure cleanup, not a plan item.
- **Sender identity is native** (§3 fact 3) — no `handle_interact` netid retrofit.
- **Skew diagnosis improves**: the proto bump rejects stale *builds* at HELLO; within
  same-proto sessions, a patch-set difference surfaces as a loud host-side
  `unknown verb "x:y"` drop naming the verb, and fire-and-forget verbs remain the one
  class where the requester's actor half is spent with no echo (accepted, §3 policy
  table).
- **Presence contract** (unchanged from rev 3, now hosted here): the envelope
  dispatcher does **not** require the fixture online — `level.object_by_id`-style gates
  are per-verb concerns. Each verb declares itself **se-level** (works on
  `alife_object` / `se_save_var` — toggles, stash bridges, release) or **binder-level**
  (refuel's `wrapper.fuel`), and binder-level handlers define their offline fallback
  (refuel: write `hf_data.condition = 1.0` via mdata when the binder is absent). This
  matters routinely: a fixture on a level the host isn't on is offline host-side while
  fully online peer-side.

Cost: one enum slot (end of its section), the standard 4-site message addition, one
proto bump — spent in the same commit that extracts the helper (§7), which this branch
can afford (it has bumped twice already, unpublished).

**Verb-family recap under the envelope** (families are semantics, not carriers, now):
F1 state verbs use `(obj_id, state)` and empty args; F2 deploy verbs carry their
payload in `args`; F3 conversion verbs are an F1-shaped release verb whose item half is
the gift leg (§3). Stove cook/pickup bulk transfers ride container-take rails —
coverage to be verified before that patch (§2).

## 6. The shared helper — `xrr_use_intent.script`

Thin Lua glue (registry + poll) — rare user clicks, no bulk work, so Lua is the right
layer. Fully observer-style: **no central verb table exists**; a verb is born when some
script registers it, ours or a third party's. Namespace discipline (`modname:verb`)
replaces byte coordination; collisions within one namespace are that mod's own bug.

```lua
-- HOST SIDE ------------------------------------------------------------------
-- handler(obj_id, state, args_str, sender_netid_str). Called from any script's
-- apply()/on_game_start. Re-registering a name overwrites (last wins, loud log)
-- so a hot-reload doesn't stack handlers.
function register(verb, handler)

-- Envelope dispatch target (replaces the OnPlayerInteracted if-chain tail).
-- CONTRACT: host-only by routing, defensively host-gated anyway; does NOT
-- require the fixture online (presence is the handler's per-verb concern, §5);
-- unknown verb = loud drop naming the verb (mod absent on host ⇒ unregistered).
function dispatch(verb, obj_id, state, args_str, sender_netid_str)

-- The write half of the D5 bridge: se_save_var(owner_id, nil, key, value) iff
-- hosted and changed (the guard that keeps the mutation voice quiet on repeats).
function host_bridge(owner_id, key, value)

-- PEER SIDE ------------------------------------------------------------------
-- resolve-or-request + poll. opts:
--   verb, obj_id, state, args — the request (args optional, encoded by caller)
--   resolve(obj_id) -> v|nil  — PURE READ of replicated state; never creates.
--                               nil resolve = fire-and-forget (toggles).
--   on_ready(v)               — at most once; may perform the requester's actor
--                               half (release the placed source item, open the
--                               box, …). Pickup has NO on_ready mint — the item
--                               arrives via the gift leg; its poll is UI-only.
--   timeout_ms (12000), poll_s (0.5)
-- CONTRACT: the CreateTimeEvent key is derived (verb, obj_id) — not a caller
-- tag — so _g.script:345's same-key drop dedupes double-clicks for free; a
-- repeat call while a poll for the same (verb, obj_id) is live is a no-op.
-- Solo/host-side callers fall through to on_ready(resolve()) synchronously
-- when resolve already succeeds, so patches don't need XrrIsClient forks for
-- the happy path.
function request(opts)

-- The concrete resolver the stash class shares: link key → alife_object +
-- IsInvbox validation + mirror into the mod's own mdata table (mirror_fn) so
-- vanilla read paths agree. Returns a resolve() for request().
function linked_box_resolver(key, mirror_fn)
```

**The response path stays channel-less — the load-bearing principle.** The host never
answers a verb on a new channel; consequences land in replicated state (se_object
mutation flush ≤0.5 s, online→seed-delta hop, ENTITY_RELEASED, container snapshot) or,
for pickup, in the existing targeted gift leg. The peer polls its *local* copy via
`resolve()` where it needs to continue a flow; toggles don't poll at all.

Migration targets for the poll machinery: the backpack quick-release poll in
`xrr_patch_client` (its `iterate_nearest` search becomes a `resolve`), and D5's
`peer_with_stash`.

**Trap: a container take and a use-intent sent in the same Lua call arrive out of order.**
A peer's takes from a container are frame-coalesced: `xrr_tick_intent_takes`
(`sync/xrr_container_intent.cpp`) flushes them from `XrrNetManager::update`. `request()`
sends inline on the same reliable lane. So a script that loots a container and then asks
for a verb on it in one call reaches the host verb first, takes second, whatever the ping.
Send the intent a frame later. `xrr_patch_autolooter.script` is the example: its corpse
delete waits for the next poll after the loot pass, or the host released the corpse with the
loot still inside.

## 7. Rollout recommendation

1. **Land D5 as-is** (gate-1-tested on INTERACT typea=3; a helper with one consumer is
   refactor risk for zero behavioural gain).
2. **Envelope + helper + lamp patch, one commit**: mint `WORLD_USE_INTENT` (4 sites +
   proto bump), ship `xrr_use_intent.script`, migrate D5's request to
   `"hf:workshop_stash"` and retire the typea=3 branch (re-verify with one workbench
   click — the host-side consequence path is untouched), convert `OnPlayerInteracted`
   back to symmetric-events-only. The lamp patch exercises the most verb shapes at once
   (fire-and-forget toggle, refuel with the presence fallback, pickup on the gift leg).
   (S1 itself is already fixed by the committed D3 carrier; the lamp patch is about the
   peer's *write* paths, not S1.)
3. Stove + harvester follow on `linked_box_resolver` rails — **after** the
   container-rails coverage check for the stove's bulk transfers (§2). 
4. Backpack poll copies in `xrr_patch_client` migrate opportunistically.
5. **Placement** is its own milestone: `"hf:place"` args codec + per-mod world-half
   deploy handlers + S4 close-out. Pickup's verb lands first — placement without pickup
   strands misplaced furniture. Showcase mount joins as `"hf:showcase_mount"`; its item
   half stays on trade/container rails.
6. Trading computer stays on the trade rails; alarm/clock/fan join F1 whenever their
   patches are written.

## 8. Review record — independent skeptical review of rev 2, 2026-08-09

Fable reviewer, adversarial charter (verify claims / attack authority split / attack
wire / attack pickup / completeness / proportionality). Verdict: **sound-with-fixes**.
Dispositions (against rev 3; §9 notes which items rev 4 made moot):

| # | Sev | Finding (compressed) | Disposition |
| --- | --- | --- | --- |
| F1 | NOTE | Factual claims verified; two nits (piano/radio own pickup bodies; "three polls" is two + a forward) | §1/§2 corrected |
| F2 | MAJOR | Pickup "entity gone" resolve can't attribute the release → dupes on 2-peer race and on host-pickup race | **Redesigned**: host-side single-authority release + gift-leg grant (§3); peer never mints |
| F3 | MAJOR | Pickup timeout/disconnect = permanent item loss | Dissolved by the same redesign — host decides both halves; timeout is UI-only |
| F4 | MAJOR | `level.object_by_id` gate drops all verbs for host-offline fixtures (peer on another level) | Presence contract added (§5): verbs declare se-level vs binder-level + offline fallback |
| F5 | MAJOR | Placement released the source item before host confirm → loss on fallible `create_object` | Inverted: hold-until-confirmed, dupe-favoring by stated policy; payload carries full `hf_data` blob (§3) |
| F6 | NOTE | Host save rollback dupes/loses across PeerDb vs world save | Stated as accepted limit (§3) |
| F7 | MINOR | typea range fence caps symmetric events at 0–2; relay check needs a raw-peek, not one line | Moot in rev 4 — envelope minted, INTERACT reverts (§9) |
| F8 | MINOR | Version skew silent for F1; dispatch host-gate unstated | Skew statement (§5) + host-gate in dispatch contract (§6); build-level skew now HELLO-rejected via the bump |
| F9 | MINOR | Double-click dedupe rested on unspecified time-event keying | Helper contract pins key = (verb, obj_id) + in-flight no-op (§6) |
| F10 | MAJOR | Showcase misclassified — display entity is world-parented, only this seam can carry it | Row split: item half trade rails, display = deploy verb (§2, §5) |
| F11 | MINOR | Stove UseCook bulk transfers unexamined | Row added + container-rails verification gate before the stove patch (§2, §7) |
| F12 | NOTE | Clock/fan unnamed; radio/piano play-state divergence; harvester peer-side production = live S1-class hazard | All noted (§2) |
| F13 | MINOR | `hf_on_furniture_spawn` can't fire on a peer (gate nils the create before it); S1 rollout wording wrong | Callback dropped as intercept (§4); rollout wording fixed (§7) |
| F14 | NOTE | Helper proportionate; `hf_obj_manager` choke-point alternative deserved explicit rejection; failure policy was the real under-design | Rejection rationale (§4) + per-class failure policy table (§3) |

## 9. Rev 4 change record — dynamic registration

Requirement (user, 2026-08-09): verb registration must not require editing a central
file — observer/subscriber, open to third-party patches. A dynamic verb id cannot ride
INTERACT's fixed shape, and of the three id-agreement mechanisms (locally derived bytes
— silent mis-route on set divergence; host-synced table — join state for nothing;
name-on-wire — free at click frequency), name-on-wire wins. That is exactly the
envelope trigger rev 3 reserved, so `WORLD_USE_INTENT` is minted (§5). Fallout:

- rev-3 `VERB`/`DEPLOY` byte tables deleted — the registry keyed by namespaced strings
  IS the allocation; F7 (typea fence) and the relay raw-peek are moot; the sender-netid
  retrofit of `handle_interact` is moot (envelope dispatch carries it).
- `PEER_STASH_DEPLOY` never generalizes: placement/showcase ride verb `args`, 0x63
  stays vanilla-only, and the rev-3 rename-to-`PEER_DEPLOY_INTENT` note is withdrawn.
- Cost accepted: one slot + one proto bump, moved up from the placement milestone to
  the helper-extraction commit (§7 step 2), where it also buys D5's migration off
  typea=3 before that byte ever ships.

## 10. Open

User-verified on two machines: lamp toggle (the wire proven, about 13 ms per round trip), lamp
pickup with the gift, crate pack-up after emptying, `hf:place`, workbench pickup, the showcase
mount. Still open:

- `hf:lamp_refuel` not confirmed in-game: it needs a time skip, and the offline-lamp fallback
  (stored condition) has never run.
- The piano and radio dialog pickups are wrapped but untested.
- The stove and harvester linked-stash verbs (§7 step 3) have no recorded test.
- `gs:throw` with `state == 0` (dropping a glowstick from the inventory) is untested; only the
  throw ran.
- The opportunistic migration of the backpack poll onto a verb was never done.
- The `xrr:stash_pickup` refusal message is hard-coded English.
- `UICookStove:Pickup` is dead code (its button is commented out in the mod) and deliberately not
  wrapped; `stove_stashes` is deliberately not torn down on pickup, matching the host's own
  vanilla path, which orphans the box.
- Showcase residue, low priority: a `+0.15` lift in the display fixup was reported to apply to
  pinned items too (it would read as floating; not observed, and its site is not confirmed in the
  xrRazom tree). Nothing un-pins a peer copy, which is moot because an unmount releases the display.
- Harvester: `hf:harvester_stash` (§7 step 3) is meant to close two gaps, a peer being unable to
  open the harvester's stash and a peer pickup handing its artefacts to the host player. Neither
  is confirmed in-game.
