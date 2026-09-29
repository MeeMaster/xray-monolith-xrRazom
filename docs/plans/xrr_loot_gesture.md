# Loot gesture: a phased full-body gesture for searching and skinning

Status: **implemented, tested in-game.** Clips come from `xrr_leer_anims (3).omf`
(the modder's export). Only the search clips this design plays are extracted
from it, into a new OMF of their own in `modded_stalker_animations/`, so the
ledge-grab branch's `xrr_leer_anims.omf` is left untouched.

All clips ship at their authored speed. Speed-ups are decided after the first
in-game run.

Scope: a player's avatar, as the other machines see it, kneels while its
player loots a corpse, a stash or a mutant. One avatar-side state machine
serves all three mechanics. The player's own first-person view is not changed.

## 1. The clips

| clip | frames | s @30fps | flags | role |
| --- | --- | --- | --- | --- |
| `xrr_leer_search_in` | 73 | 2.43 | stop-at-end | stand → kneel |
| `xrr_leer_search_idle` | 321 | 10.70 | `esmIdle` (0x40), **looped** | kneeling search |
| `xrr_leer_search_action` | 161 | 5.37 | stop-at-end | find and take, ends kneeling; a crouched confirm (§4.1) |
| `xrr_leer_search_out` | 81 | 2.70 | stop-at-end | kneel → stand |
| `xrr_leer_search_action_out` | 242 | 8.07 | stop-at-end | action + out, authored as one clip |

**Root fix applied at extraction.** The export stores `root_stalker` rotated
180° about the vertical axis and counter-rotates `bip01_pelvis`. The pose is
correct, but the engine blends each bone's local rotation separately, so the
avatar spun on every blend in and out. The shipped OMF moves that turn into the
pelvis keys, which leaves `root_stalker` at identity as in every vanilla clip.
The model-space pose is unchanged: the pelvis rotation is a permutation of its
int16 key components, and its translation flips sign on `x` and `z`. A
re-export must keep the armature unrotated, or be rebaked the same way.

All five are full-skeleton (`bone_or_part = BI_NONE`). The phased path plays
them through the full-body override unconditionally; it never reads
`bone_or_part`. A speed-up goes into the motion
def's `spd` field in the OMF. That needs no code, and `g_SetAnimation` plays
every blend at the def speed.

Against the local player's timings the speed-up candidate is `_action_out`,
about ×1.3: its action part is 5.37 s, while GAMMA Redone's after-confirm is
≈ 3.5–4.5 s and vanilla's is 5.57 s. Next come `_out` (×1.3–1.5) and
optionally `_in` (≤ ×1.3, so that it still covers FDDA 0.9b's 2.87 s
pre-dialog clip).

## 2. What the local player's machine goes through

### 2.1 Corpses and stashes

Both open `ui_inventory` in `loot` mode. Engine path: `StartCarBody` →
`ActorMenu_on_before_init_mode`. Script path: `npc_on_use` /
`physic_object_on_use_callback`.

`ui_inventory.start` does three things, in this order:

1. `change_last_mode(4)`, which raises `ActorMenu_on_mode_changed(4, 0)`. At
   this point the GUI still holds the previous target.
2. `LMode_Init(obj)`, which sets `npc_id` / `npc_is_box`.
3. `ShowDialog` + `Register_UI`, which raises `GUI_on_show("UIInventory")`.

Every close goes through `UIInventory:Close`, which raises
`ActorMenu_on_mode_changed(0, 4)`. `xrr_callbacks.on_actor_menu_mode` is
already registered on that callback, for trade.

**A companion's inventory is loot mode too:** `ui_companion_inv.start` calls
`start("loot", npc)` on a living NPC (`ui_inventory.script:3707`). FDDA Redone
skips its search clip for companions
(`liz_fdda_redone_body_search.script:162,171-174`).

FDDA Redone wraps `ui_inventory.start` with its own body-search HUD clip and
opens the UI 0.42 s later. In `looting_start` it also presses crouch when the
target is more than 0.9 m below the camera
(`liz_fdda_redone_body_search.script:117-131`), so under GAMMA a corpse ENTER
usually arrives crouched.

Loot mode disallows movement (`ui_inventory.script:500,562`), the dialog
holder swallows held keys (`UIDialogHolder.cpp:403-414`), and the actor clears
its wishful move bits every tick (`Actor.cpp:1889-1892`). So an open loot UI
clears the move bits on the wire.

### 2.2 Mutants

The shared start is `bind_monster:update`. It installs the use callback only
when a knife passes, so "no knife" never reaches a use. The use then raises
`monster_on_actor_use_callback`, and vanilla's subscriber runs
`ui_mutant_loot.start`.

| | before the UI | UI | confirm (`UIMutantLoot:Loot`) | after the UI |
| --- | --- | --- | --- | --- |
| vanilla | nothing, the UI opens at once | open | items created synchronously, then `play_item_fx("mutant_looting")`, then `Close()` | input locked ≈ 5.57 s by the actor_effects timeline (async, starts next update) |
| FDDA 0.9b | 2.87 s knife HUD clip, input locked, not cancellable. It plays even with no loot left | open | same `Loot`; FDDA skips the vanilla fx | 1.8 s HUD clip (`take_item_anim`), input locked |
| FDDA Redone (GAMMA) | nothing | open | same `Loot`; Redone skips the vanilla fx | lam2 queue: `mutant_skin` ≈ 2.9 s ± speed, then `mutant_loot`. Input is locked per action, with gaps between actions |

GAMMA forces FDDA 0.9b's mutant clip off through *Reliable Animation
Settings*. Redone stubs out `enhanced_animations`.

Facts the design rests on:

- **No UI after a use:** the UI never opens for an empty roll
  (`st_body_useless`), a decayed body (`st_body_decayed`), or, on a peer, a
  host denial such as `st_xrr_mutant_body_busy`. An already-looted mutant
  never gets that far: `bind_monster:update` removes its use callback.
- **Confirm vs cancel:** `Loot` calls `Close()` itself. With animations on it
  always closes, so `GUI_on_hide("UIMutantLoot")` fires *inside* `Loot`.
  Cancel means `Close` (button, Esc, `CloseAll_UI`) with no `Loot` call.
- **Redone `auto_loot_all`:** `start` runs `Reset`, `Close` and `Loot(true)`
  without ever registering the UI, so no `GUI_on_hide` fires.
- **Loot left after a partial loot:** with animations off and loot left,
  `Loot` refills the list and the UI stays open.
- **Peer path:** on a peer, the mutant UI is host-mediated
  (`xrr_patch_client` `SendMutantLootRequest`). It opens only when the host
  answers.

## 3. Why the avatar needs a phase machine

The avatar's full-body channel (`m_xrr_full_body_motion` +
`m_xrr_full_body_end_ms`) is deadline-driven. It cannot chain clips from the
sender.

When a stop-at-end clip reaches its end, `CBlend::update_play` fires
`legs_play_callback` once. That call invalidates `m_current_legs`, and the
next `g_SetAnimation` replays the still-held `M_full` from frame 0. So a
sender-timed `in` → `idle` handoff pops back to standing whenever the `idle`
message lands after `in` ends, which on a network it can. The rescue design
(`docs/designs/features/xrr_rescue_animation.md` §2) rejected a sequencer because a single clip was
enough there. Here the user asked for in/idle/out, and the handoff has to
happen on the machine that renders it.

The same engine signal is the clip-end detector, so there is no wall-clock
timer. A timer that fires one frame late shows exactly that frame-0 pop.

- `update_time` on a looped clip (`stop_at_end` false) wraps and returns
  false. `idle` therefore loops seamlessly, fires no callback and never reads
  as ended.
- A one-shot phase has ended when `m_current_legs` was seen equal to the phase
  motion and is now invalid.

## 4. Decision

### 4.1 Receiver: three phases, one pending exit

Both CONFIRM and EXIT are terminal: they differ only in the clip they leave
through. Nothing ever returns to `IDLE`.

Phases: `NONE`, `IN`, `IDLE`, `OUT`. `OUT` plays `_out` or `_action_out`,
whichever the edge chose. There is one pending slot, the exit clip, and it is
filled by an edge that arrives during `IN`. The sender sends only edges. The
avatar owns every transition.

| edge / event | effect |
| --- | --- |
| ENTER | `NONE` or `OUT` → `IN`. Goes to `IDLE` instead if `_in` is missing, or if the wire movement word has `mcCrouch`, since `_in` starts standing. From `OUT` this cuts the out clip, so looting the next stash within 2.7 s still kneels. In `IN` it clears any pending exit, so a close followed by the next open keeps the kneel. Ignored in `IDLE`. |
| CONFIRM | from `IDLE`: → `OUT` with `_action_out`. From `IN`: pending exit = `_action_out`. |
| EXIT | from `IDLE`: → `OUT` with `_out`. From `IN`: pending exit = `_out`, unless `_action_out` is already pending. |
| `IN` ends | pending exit → `OUT` with that clip. Else → `IDLE`. |
| `OUT` ends | → `NONE` (full-body override released). |
| any exit while crouched | The movement word at the moment `OUT` would start has `mcCrouch`. The player stays low: CONFIRM plays `_action`, which ends kneeling, then releases into the crouch; EXIT releases at once. This mirrors the crouched ENTER that skips `_in`. |

Transitions are resolved in one place, `xrr_full_body_motion()`, at the top of
`g_SetAnimation`. Edges only set state.

Which path plays which clip:

- **Skinning confirmed** (vanilla, FDDA, Redone): `_action_out`.
- **Skinning cancelled, corpse / stash closed:** `_out`.
- **An edge while still kneeling down (`IN`)**, which happens because vanilla
  and Redone open the UI at once: the exit waits for `in` to finish, keeping
  the authored pose continuity.

`_action` on its own serves only a crouched confirm; a standing confirm leaves
through `_action_out`.

Release rules, all local to the receiver. Each one drops straight to
`NONE`, with no out clip:

1. **Movement.** `m_xrr_wire_mstate & mcAnyMove`, but only after the gesture
   is *armed*.
   - **Why the wire word:** the avatar's `mstate_real` is rewritten locally.
     `g_cl_ValidateMState` clears `mcAnyMove` below 0.2 m/s or at a wall
     (`Actor_Movement.cpp:106-110`), which is exactly the case of walking into
     the corpse.
   - **Arming:** at the first still frame since ENTER, or when `IN` ends,
     whichever comes first. A player who presses use while still walking has
     `mcFwd` on the wire at ENTER. Movement that outlasts `in` means they are
     not looting. Under a UI the move bits are already clear (§2.1), so the
     `IN`-end arm cannot misfire there.
   - **What it covers:**
     - the no-UI case the user asked for, where the player just walks off;
     - a player who walks away while the avatar is still in a long
       `_action_out`.

     Out-clip-then-slide would look worse than a 0.5 s blend into the walk.
2. **Wounded.** `XRR_MSTATE_WOUNDED` in the same wire word. This rule is required:
   `g_SetAnimation` takes `M_full` *before* the wounded-crawl seam
   (`ActorAnimation.cpp` ~455–470), so a held kneel would override a downed
   player's crawl.
3. `apply_death`, visual swap, hard cancel (flag 0x08 on a non-phased
   message), and any non-phased PEER_ANIM (eating mid-loot, §7).

The in-clip must start at frame 0, and this is required. When the actor was
moving, `g_SetAnimation`'s legs carry-over starts a new legs clip at the walk
phase, and it writes `timeCurrent` only on the part-0 blend
(`ActorAnimation.cpp:860-861`). Without the fix, legs would also desync from
torso and head. The ledge-grab branch's `b90cace4c` already forces `pos = 0`
for any `M_full`. Either land that first or carry the same line here.

### 4.2 Wire: PEER_ANIM, two new flag bits

Nothing changes in the payload shape (`netid | motion | flags | duration |
sound | item`).

- **0x40, phased set.** `motion` is the base name (`xrr_leer_search`). The
  receiver resolves `_in` / `_idle` / `_out` / `_action_out` with
  `ID_Cycle_Safe`, and a missing phase is skipped. The base name is kept, so a
  later set is just a new clip family, with no config.
- The edges are encoded in the flag bits:

  | flags | edge |
  | --- | --- |
  | `0x40` | ENTER |
  | `0x40 \| 0x80` | CONFIRM: leave through `_action_out` |
  | `0x40 \| 0x08` | EXIT. This is the existing cancel bit, which on a phased set means leave through `_out`. |

- PEER_ANIM is reliable on every leg, and each connection is ordered:
  - a peer's edge goes up through `send_to_host_reliable`, and the host
    relays it with `relay_raw_reliable_except`
    (`xrr_rpc_player_sync.cpp:838-839`);
  - a host edge goes out through `send_rpc_all_except` →
    `broadcast_reliable`.
- **A lost EXIT** (e.g. the sender crashes before closing its UI, while the
  avatar survives) degrades to kneeling until the next movement, death or
  gesture. It is never a lock.
- `duration`, `sound` and `item` are unused on phased edges. `item` is kept
  free for a knife prop during the action (§8).
- 0x20 is taken on the unmerged ledge branch (fit), so 0x40 and 0x80 are the
  free bits.
- **Bump `XRR_PROTOCOL_VERSION`**: same shape, new meaning, as in the
  precedent `39e4c96de`. An old receiver would skip the unknown clip name
  harmlessly anyway.

No new `XrrMsgType` row and no LTX gesture set; nobody asked for either.

### 4.3 Sender: edges from existing callbacks, no per-mod code

A new `xrr_loot_gesture.script`, or rows in `xrr_callbacks`. It sends through
one new binding, `XrrPlayers():SendPeerGesture(base, edge)`, which maps to
`xrr_player_send_phased(mgr, base, edge)` beside the other PEER_ANIM writers
in `xrr_rpc_player_sync.cpp`. The sender keeps a single `active` flag, and
sends CONFIRM / EXIT only while it is set. ENTER is never gated on it: the
no-UI mutant cases (§2.2) send no terminal edge, so `active` can be left set
and would block the next corpse's ENTER. ENTER is deduplicated only within one
frame, which drops the host's own mutant loot re-raising it through
`GUI_on_show` in the same call chain. A later repeat ENTER is harmless under
§4.1.

- **Corpse / stash:**
  - `GUI_on_show("UIInventory")` → ENTER. This fires after `LMode_Init`, so
    the target is known. Send it only when `ui_inventory.GUI.mode == "loot"`
    and the target is a stash (`npc_is_box`) or a dead stalker, so a
    companion's inventory never kneels.
  - `on_actor_menu_mode` with mode 0 and `last_mode == 4` → EXIT, only if
    `active`.
- **Mutant:**
  - `monster_on_actor_use_callback(obj, who)` → ENTER, guarded on
    `who:id() == AC_ID` as `npc_on_use` already is. This callback only exists
    past the knife gate.
  - The host's own wraps (`xrr_net_server.script:537-570`) only send
    looted-state edges. They never open the UI or call `Loot` for a peer's
    request, so the host never sends a gesture on a peer's behalf.
  - `GUI_on_show("UIMutantLoot")` → ENTER again. This covers the peer's
    host-mediated open, when the player moved during the round-trip; the
    receiver ignores it while active.
  - The edge is decided when the UI closes: CONFIRM if anything was looted
    during this UI session, else EXIT.
  - Wrap `ui_mutant_loot.UIMutantLoot.Loot`:
    - If the UI is not shown, send ENTER first. Under Redone `auto_loot_all`
      on a synchronous open, `Loot` runs inside `ui_mutant_loot`'s use
      callback, which is registered ahead of this module's; without this the
      terminal edge is dropped and the later ENTER is never closed. The test
      is `IsShown`, not `active`, which a no-UI use can leave set.
    - Before calling the original, set `in_loot = true` and snapshot the
      summed counts of `self.loot`.
    - After it returns, a smaller sum sets `looted = true`. Vanilla `Loot`
      decrements `self.loot[sec].count` in place and nils emptied entries
      (`ui_mutant_loot.script:403-405`, `422-424`).
    - If `not self:IsShown()`, the UI closed inside the call, so send the
      edge. The UI's state is read from `IsShown`, not from `GUI_on_hide`,
      which fires inside `Loot` and never fires under Redone
      `auto_loot_all`.
    - Clear `in_loot`.
  - `GUI_on_hide("UIMutantLoot")` with `in_loot` false → send the edge. This
    covers cancel, and the rare vanilla animations-off case where a partial
    loot keeps the UI open: the avatar keeps idling until the close, then
    plays `_action_out`.
  - Delete the `dinamit_0` gesture in `xrr_callbacks.actor_on_interaction`.
    This replaces it.

There is no watch on the after-loot input lock (`g_bDisableAllInput`). That
lock would be a generic "after-anim running" signal, but it is not clean:

- Vanilla's timeline starts the lock one update after `Loot`.
- lam2 enables and disables input per action (`lam2.script:430/463`), so the
  lock has gaps between `wpn_hide`, `mutant_skin` and `mutant_loot`.

Any lock-based end needs grace and debounce constants. An edge at UI close
gives the same picture:

- Vanilla: the action part of `_action_out` (5.37 s) already matches
  vanilla's 5.57 s lock.
- FDDA / Redone: a length difference is either tuned with OMF `spd` or
  absorbed by release rule 1.

## 5. Receiver change sketch

Keep it out of the avatar's body: a small `XrrPhasedGesture` in
`player/xrr_phased_gesture.{h,cpp}`, owned by `CXrrPeerAvatar`.

```cpp
// play_use_anim, ahead of the existing cancel branch
if (flags & 0x40)
{
    // as the full-body branch does: this override writes m_current_torso
    m_bAnimTorsoPlayed = FALSE;
    m_xrr_use_end_ms = 0;
    m_xrr_use_motion = MotionID();
    m_phased.on_edge(ka, motion, flags, m_xrr_wire_mstate);
    return;
}
// any other gesture replaces a phased one
m_phased.reset();

MotionID CXrrPeerAvatar::xrr_full_body_motion()
{
    if (m_phased.active())
        return m_phased.resolve(m_current_legs, m_xrr_wire_mstate);   // advances / releases
    return m_xrr_full_body_end_ms ? m_xrr_full_body_motion : MotionID();
}
```

`resolve()` holds the table in §4.1 and runs these steps:

1. Mark the current one-shot "seen" once `m_current_legs == phase_motion`. The
   latch resets at every phase start. Otherwise an ENTER during `OUT` starts
   an `IN` that inherits the stale latch and ends at once.
2. Treat "seen and `m_current_legs` now invalid" as the clip end.
3. Arm movement on the first still frame, or at `IN` end.
4. Return the phase motion, or invalid on release.

`apply_death` calls `m_phased.reset()`. A visual swap is caught inside
`resolve()`, which releases when the owner's visual is no longer the one the
clips were resolved against.

**Local actor.** The same class plays the player's own third-person body.
`SendPeerGesture` sends the edge and also applies it to an instance in
`XrrPlayerSyncState`, which the session reset clears. `CActor::xrr_full_body_motion()`
reaches that instance through the bridge function `xrr_local_full_body_motion`,
fed with the same movement word the wire carries (`derive_player_mstate`). The
bridge returns invalid for any other actor, outside a session and after death,
so solo play is untouched.

**Torso.** While any full-body gesture plays (`m_xrr_gesture_playing`, set in
`g_SetAnimation`), `xrr_torso_pitch_active()` is false, so the aim pitch stays
off the spine and shoulders, as it does with empty hands. Without this, a
drawn weapon bent the kneeling arms back by the camera pitch.

**Held item.** The same flag makes `CHudItem::renderable_Render` skip the
owner's in-hand world model (weapon, detector, binoculars, grenade), including
the local body's shadow pass. A slung weapon stays on the back. This is a
render-only change: `SetWeaponHideState` would holster for real, change the
looter's gameplay, and make every avatar play holster and draw clips.

## 6. Test gates

Run host + one peer, with the gesture originating from each side, on a vanilla
install and on GAMMA (Redone). Watch the gesture from the *other* machine.

- Corpse and stash: open, idle held, close → out. Walk up and press use
  without stopping (arming). Close and walk off at once (release). Close and
  open the next one immediately (kneel kept). Open a companion's inventory
  (no kneel). A stash on a shelf or at waist height (no kneel). Close while
  still crouched: no stand-up, straight into the crouch. A crouched mutant
  confirm: the action plays, then the crouch, with no stand-up. On GAMMA, a low corpse with Redone's crouch (straight to idle).
- Mutant, vanilla: confirm → `_action_out`. Cancel → out. No knife → nothing.
  Empty roll, decayed body, and a peer's "busy" denial → kneel until the
  player moves, including when they keep walking (arm at `IN` end).
- Mutant, GAMMA Redone: confirm with the skin queue. `auto_loot_all` on.
- Downed while kneeling: the crawl must win.
- Loot with a weapon drawn: the avatar's arms stay with the clip, not bent
  back by the camera pitch. The weapon is not drawn while kneeling and
  reappears in hand after the out clip. A slung weapon stays on the back.
- Local third person (F1) or the body shadow: the looting player's own body
  kneels and stands the same way the other machine shows it.
- Peer-originated mutant loot: ENTER at use, UI after the host round-trip.

## 7. Settled, not bugs

- **Eating mid-loot:** not possible, and slight overlaps between a loot
  gesture and another gesture are accepted.
- **`xrr_leer_loot_creature`** and the ledge-branch clips are not part of this
  design's OMF.

## 8. Open items

1. **Waist-high and higher stashes: gated.** Kneeling at a locker or a shelf
   looks wrong, so the sender skips ENTER when the box origin is more than
   0.6 m above the actor's feet. The measure is `obj:position()`, the same one
   Redone uses for containers; `obj:center()` is unusable, because a box with
   no visual leaves it uninitialised. A tall box whose origin is at floor level
   still kneels.
2. **Clip speeds** (§1): authored speed first, then judge in-game.
3. **Knife prop during `_action_out`** on mutants. The `item` field can carry the
   knife section, but `ensure_prop` is deadline-based today. Leave it out
   unless the user wants it.
4. **Momopate's Loot Stabilizer** wraps `UIMutantLoot.Loot`. Verify that
   `self.loot` still shrinks synchronously inside the call and that
   `IsShown()` is final when it returns.
   - Immersive Skinning's wrap relies on the same synchronous shrink: it
     `dup_table`s `self.loot`, calls the original and diffs the counts
     (`immersive_skinning.script:357-369`).
   - GAMMA's `ui_mutant_loot` overrides keep vanilla's decrement and `Close`
     shape.
