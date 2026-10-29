# Rescuer animation for wounded/rescue — research & design

Status: **superseded in part** by [xrr_rescue_first_person.md](xrr_rescue_first_person.md):
Leer's kneel clip replaces the `dinamit_*` pair and its stance pick (§2, §4), and the
§4c lock now covers look and actor keys, with the hold kept by distance instead of the
crosshair. PEER_ANIM, the cancel path and the movement lock stand.
Supersedes `xrr_wounded_rescue.md` §1.8
("Rescuer: no special animation"). Scope is the *rescuer's* gesture only — the
wounded player's crawl set (`xrr_wounded_*`, curated `xrr_wounded.omf`) is
unaffected and already shipped.

## 1. What vanilla uses for looting / helping

All references below are the base script layer,
`D:\Playground\anomaly_unpacked\scripts\`. None of these entries are overridden
by the mod layers — a grep for `dinamit_1` / `pickup_crouch` across the repo's
overlay copies (repo-root `gamedata/`, `3rd party mods/`, `xrRazom/gamedata/`)
hits only `xrRazom/deps/` (reference-only) and `xrr_patch_meet.script`.

### 1.1 Corpse looting

`xr_corpse_detection` sets state `search_corpse` (`:506`), or `field_dress`
when the corpse is a mutant (`:500`).

| layer | value |
| --- | --- |
| state (`state_mgr.set_state`) | `search_corpse` |
| animation key (`state_lib` → `animation =`) | `search_corpse` (`state_lib.script:641`) |
| actual OMF motion | **`dinamit_1`** (`state_mgr_animation_list.script:767`) |

The animation-list entry is `into`-only — no `idle`, no `out`. The item
transfer rides an animation callback at the end of the clip:

```lua
search_corpse = { prop = { maxidle = 1, sumidle = 1, rnd = 100 },
                  into = { [0] = { "dinamit_1", {f=xr_corpse_detection.get_all_from_corpse} } },
                  out = nil, rnd = nil, idle = nil }
```

`action_search_corpse:execute` re-fires `get_all_from_corpse` every 15 s while
the state holds (`:464-470`).

`field_dress` (`:774`) is the same clip with bookends and a knife:
`cr_raciya_0_draw_0` → attach `anim_knife` → `dinamit_1` → out
`cr_raciya_0_hide_0/1`.

### 1.2 Loose-item pickup

A different state — `pickup_crouch` (`state_lib.script:687`,
`state_mgr_animation_list.script:689`) — which reuses the radio *holster*
motions rather than `dinamit_*`:

```lua
into = { [0] = {"cr_raciya_0_hide_0", {f=xr_gather_items.gather_item}} },
out  = { [0] = {"cr_raciya_0_hide_1"} }
```

### 1.3 Helping a wounded NPC

`xr_help_wounded` sets `help_victim_1` or `help_victim_2` (`:301-305`),
choosing by whether the helper has a weapon unstrapped. Note the three naming
layers do **not** line up here:

| layer | value |
| --- | --- |
| state | `help_victim_1` / `help_victim_2` (`state_lib.script:665`, `:673`) |
| animation key | `cr_medical_1` / `cr_medical_2` |
| actual OMF motions | `cr_raciya_0_draw_0/1`, `dinamit_1`, `cr_raciya_0_hide_0/1` |

`cr_medical_1` is **not** a distinct clip — it is a composed sequence whose
working beat is `dinamit_1` again (`state_mgr_animation_list.script:677`):

```lua
into = {[0] = {"cr_raciya_0_draw_0", {a="medkit_script"}, "dinamit_1", {f=xr_help_wounded.help_wounded}}},
out  = {[0] = {"cr_raciya_0_hide_0", {d="medkit_script"}, "cr_raciya_0_hide_1"}}
```

`cr_medical_2` (`:682`) is the one that genuinely differs — it swaps
`dinamit_1` for `cr_raciya_0_draw_1`, has no `out`, and detaches the medkit
inline. The two states also differ in more than the clip: `help_victim_1` is
`weapon = "strapped"`, `help_victim_2` is `"unstrapped"`.

Selection is config-driven, `configs\ai_tweaks\xr_help_wounded.ltx:6` —
`anim_free_type = 1`, `anim_combat_type = 2`. So an unarmed helper gets the
`dinamit_1` variant, an armed helper the crouch-with-weapon variant.

A third entry, `help_wounded` (`:807`), is the bare old-set version: just
`dinamit_1` + callback, no medkit prop, no radio bookends.

### 1.4 Summary: one clip, six consumers, all crouch-locked

`dinamit_1` appears at exactly six sites in the base scripts —
`state_mgr_animation_list.script` `:677` (`cr_medical_1`), `:767`
(`search_corpse`), `:774` (`field_dress`), `:802` (`light_campfire`), `:810`
(`help_wounded`), plus `state_mgr_scenario.script:861` (`dynamite`).

**`dinamit_0` — the standing variant of the same pair — is referenced by no
vanilla script at all.** The crouch is not a property of the clip: every one of
those states hardcodes `bodystate = move.crouch` in `state_lib`. Vanilla ships
a standing clip and never wires a state to it.

The only current consumer of `dinamit_0` anywhere is xrRazom's own
`xrr_callbacks.script:69`, the peer avatar's mutant-skinning gesture:

```lua
if temp == "mutants" then
    XrrPlayers():SendPeerAnim("dinamit_0", 2.0, "")
end
```

That path bypasses `state_mgr` entirely (direct motion play on the avatar),
which is why it can use the standing clip with no state behind it — and it is
the same path this design uses.

## 2. Decision: two clips picked by stance, no sequence

Use `dinamit_0` when the rescuer is standing, `dinamit_1` when crouched.
**Do not** reproduce the NPC composed sequences.

Rationale:

- The **draw/hide bookends** exist because an NPC enters the gesture from
  arbitrary AI states with a continuously visible body. The rescuer holds a
  pose for a fixed 3 s window and then it ends.
- The **prop attach/detach beats** are the only visually valuable part of
  `cr_medical_1`, and the existing avatar channel already provides them
  (§3.2) without a sequencer.
- The avatar's full-body channel is **deadline-driven, not step-driven**
  (`xrr_peer_avatar.cpp:988`). Sequencing would mean building a second
  animation state machine to reproduce what `state_mgr` already does for NPCs
  — the hand-rolled-engine-substitute smell CLAUDE.md calls out.
- The bookends are themselves stance-specific (`cr_raciya_0_*` is the crouch
  radio set, `raciya_0_*` the standing one, `state_mgr_animation_list.script:599`),
  so sequencing *doubles* the stance work instead of avoiding it.

The stance split is worth its three lines because the full-body override
replaces legs+torso+head, so the clip's pose wins over whatever stance the
`PLAYER_STATE` stream is replicating for that avatar.

## 3. Existing plumbing (nothing new needed on the wire)

### 3.1 Path

`XrrNetManager::rpc_peer_anim_item(motion, duration, sound, item)`
(`xrr_net_manager_send.cpp:213`) → `PEER_ANIM` → `handle_peer_anim`
(`xrr_rpc_player_sync.cpp:1065`) → `CXrrPeerAvatar::play_use_anim`, which reads
the clip's authored `bone_or_part`, sees `BI_NONE` for the `dinamit_*` family,
and routes it to `xrr_full_body_motion()` — the same override slot the wounded
crawl uses at `ActorAnimation.cpp:455`. Held for `duration_sec` + 200 ms, then
released in `UpdateCL`.

No new `XrrMsgType`, no proto bump.

### 3.2 Free medkit prop

`play_use_anim`'s `item_section` argument attaches a pure-visual bone prop for
the anim's duration (`xrr_peer_avatar.cpp:1024`). Passing the section that
`cheapest_medkit()` already resolved gives the medkit-in-hand that
`cr_medical_1`'s `{a="medkit_script"}` beat provides, with no sequencer.

### 3.3 No local-side work

The rescuer is first-person, so their own body is never drawn. The wounded
player (forced 3rd person) sees the rescuer as a `CXrrPeerAvatar` — that is the
only machine whose rendering matters. `CActor::xrr_full_body_motion()` returns
invalid for non-avatars (`Actor.h:316`) and the crawl override is gated on
`actor->m_xrr_wounded`, so there is no conflict on the rescuer's own actor.
A wounded player cannot rescue (`xrr_wounded.cpp:409`), so the two full-body
consumers never contend.

## 4. Change sketch (~15 lines, two files)

Hook the **hold edges** in `xrr_wounded_frame` (`xrr_wounded.cpp:395`), not the
grant — the gesture should cover the 3 s the player actually sees.

Clip selector:

```cpp
// Rescuer gesture, picked by the rescuer's own stance. Both are full-body
// clips, so the avatar's g_SetAnimation override drives all three parts and
// the pose reads correctly whatever stance the state stream is replicating.
static pcstr rescue_gesture_clip()
{
    return (g_actor && (g_actor->MovingState() & mcCrouch)) ? "dinamit_1" : "dinamit_0";
}
```

Start where the hold arms (`:432-437`):

```cpp
if (!s_hold_was_valid || s_hold_target != target)
{
    s_hold_start_ms  = Device.dwTimeGlobal;
    s_hold_target    = target;
    s_hold_was_valid = true;
    mgr->rpc_peer_anim_item(rescue_gesture_clip(),
                            XRR_RESCUE_HOLD_MS / 1000.f, "", medkit);
}
```

Cancel on a broken hold (`:426-430`):

```cpp
if (!s_key_held || !target || !medkit || s_request_pending)
{
    if (s_hold_was_valid) mgr->rpc_peer_anim_cancel();
    s_hold_was_valid = false;
    return;
}
```

Completion needs no explicit stop: the deadline equals the hold length, so the
gesture expires as the request fires, and `s_hold_was_valid` is cleared inside
that branch, so the next frame's `s_request_pending` check cannot emit a
spurious cancel.

**Missing piece — the cancel sender.** `play_use_anim` handles `flags & 0x08`
(`xrr_peer_avatar.cpp:935`, ahead of the empty-motion guard at `:949`, so an
empty motion string is fine), but nothing in the codebase currently sends it.
Add a wrapper beside the others in `xrr_net_manager_send.cpp`:

```cpp
void XrrNetManager::rpc_peer_anim_cancel()
{
    send_peer_anim("", 0x08u, 0.f, "", "");
}
```

## 4a. What actually landed (deltas from the sketch)

Every reference in §3 and §4 was re-checked against the source before writing;
all of them held. Three things came out different:

- **The break branch is now the only teardown path.** `xrr_wounded_rescue_key_up`
  used to clear `s_hold_was_valid` itself, which would have swallowed the cancel
  on the most common exit of all — the player letting go of the key. It now
  clears only `s_key_held` and lets the next `xrr_wounded_frame` run the one
  break branch, so cancelling has exactly one owner. Both call sites go through
  `stop_rescue_gesture()`, which no-ops unless a hold was actually armed.
- **Going down mid-hold cancels too.** The `s_wounded` early return sits ahead of
  the break branch, so a rescuer wounded while helping would otherwise have left
  the gesture running to its deadline.
- **No `mgr->rpc_peer_anim_cancel()` on a world reload.**
  `xrr_wounded_on_local_actor_spawn` clears the hold without one — the avatar on
  the far machine expires it within 3.2 s and the world is going away anyway.

## 4b. The rescuer's own third-person body (user request, 2026-08-02)

§3.3 claimed no local-side work was needed because "the rescuer is first-person,
so their own body is never drawn". That is true for the default view, not for
the F1 third-person camera — under which the rescuer was the one person who
could not see their own gesture.

Fixed on the seam that already exists rather than a new one. The wounded crawl
is *also* a full-body clip on the local player's third-person body, through
`g_SetAnimation`'s `M_full` block (`ActorAnimation.cpp:455`) — so that bridge
function is now "the full-body clip xrRazom wants on this actor", covering both:

- Renamed `xrr_wounded_crawl_clip` → **`xrr_wounded_full_body_clip`**. One engine
  call site, no new engine edit, and the two states are mutually exclusive by
  construction (a wounded player cannot rescue).
- The rescue branch is gated on `actor == g_actor`. Peer avatars get the gesture
  through PEER_ANIM into `xrr_full_body_motion()`, which `g_SetAnimation` checks
  *ahead* of this seam, so the two paths can never stack on one visual.
- The clip is **latched** into `s_gesture_clip` when the hold arms instead of
  re-derived per frame — otherwise crouching mid-hold would play one clip on
  the local body and another on every remote avatar. `s_hold_was_valid` stays
  the single owner of "a hold is running" and the accessor reads through it, so
  no teardown path can leak a stale clip.

Note on scope: the local body ends the gesture the instant the hold ends, while
the remote copy rides out its `duration + 200 ms` deadline. That tail is
deliberate — on a completed rescue it covers the moment the revive lands.

## 4c. Movement lock during the hold (user request, 2026-08-02)

A rescuer free to walk slides through a frozen full-body pose. Vanilla already
owns this: `CActor::CanMove()` is what `IsTalking()` uses to pin the player
during a conversation, and `g_cl_CheckControls` responds by calling
`StopAnyMove()` and stripping `mcAnyMove | mcJump` from the wishful state
(`Actor_Movement.cpp:181`). A rescue hold is the same category, so it gets the
same seam — one `if` at the top of `CanMove`, beside the `m_xrr_wounded` guards
already in `CanAccelerate`/`CanJump` above it. No `state_mgr`-style sequencing,
which §2 rejects for good reason.

- **Mouse-look stays live**, deliberately: looking off the downed teammate is
  how you cancel a hold, and `CanMove` gates translation only.
- **Crouch still toggles.** `g_cl_CheckControls` strips only `mcAnyMove|mcJump`,
  and the latched clip overrides the pose either way, so there is nothing to fix
  and nothing to take away from the player.
- **The predicate is `s_hold_was_valid` and nothing else** (plus `actor ==
  g_actor`). It is set the frame the hold arms and cleared by every path out of
  one — including `xrr_wounded_on_local_actor_spawn`, which covers the single
  case where `xrr_wounded_frame` stops running mid-hold (`update()` gates the
  poll block on `game_live`, and a world reload clears that). Deliberately no
  second deadline guarding it: a stuck lock is the worst failure this feature
  could have, and a second owner of "is a hold running" is how you get one.

## 5. Open verification item

Whether **`dinamit_1` resolves is unverified.** `dinamit_0` does —
`xrr_callbacks.script:69` ships it today for the mutant-skinning gesture — and
`_0`/`_1` are near-certainly in the same OMF, so `_1` very likely resolves too.
That is inference, not a check.

It is **one** question, not two: `mod_system_xrr_proxy.ltx:14` declares
`[xrr_avatar]:actor`, so the avatar inherits the local actor's visual
(`actors\stalker_hero\stalker_hero_1.ogf`, `creatures\actor.ltx:15`). Both
bodies walk the same OMF chain, so §4b's local gesture resolves exactly when the
remote one does.

Failure mode is benign on both paths: `ID_Cycle_Safe` returns an invalid
`MotionID`, so `play_use_anim` returns early (`xrr_peer_avatar.cpp:959`) and
`M_full` stays invalid (vanilla per-part selection runs untouched). A crouched
rescuer would simply show no gesture — no crash, no stuck pose. Confirm on the
first host+peer run by rescuing once standing and once crouched, watching both
the downed player's screen and the rescuer's own F1 camera.
