# Proxy Animation Sync — Design Draft

> Status: design only, no code yet.
> Source material:
> - [stogether_animation_analysis.md](stogether_animation_analysis.md) — STogether werasik2aa_ + detector + PDA, OMF merge tooling
> - [xrmpe_analysis.md](xrmpe_analysis.md) — XRMPE `norm_torso_item_*`, full-body-replace outfit pattern
> - Asset: `C:\Users\riabk\Desktop\prison\xRazom-anims\xrr_anims_merged.omf` (123 motions, 1.5 MB)
> - Memory: `omf_animation_tooling.md`, `xrmpe_player_proxy.md`, `project_player_sync.md`, `project_peer_actor_proxy.md`

## 1. Goal & Scope

Make the player-dummy proxy (`CProxyStalker`, formerly bare `CAI_Stalker`) play the right 3rd-person animation when the peer:

- uses a consumable (medkit, bandage, drink, eat, smoke, tablets, drug)
- sleeps
- interacts with mutant (skinning)
- plays an instrument or presses a button (already-broken TODOs in `xrr_patch_activatables.script`)
- holds a detector (overlay, dual-wield with weapon — STogether torso-only set)
- holds a PDA (overlay)

**Out of scope (this doc):**

- Outfit/helmet swap visuals — already handled by `set_visual_name()` in `apply_equipped()`.
- Combat torso anims (fire, reload, GL, throw) — already shipped in `CProxyStalker::apply_fire` /
  `apply_grenade_throw`. We are *not* re-architecting those.
- NPC mirror script-anim sync — already shipped via `ALIFE_NPC_SCRIPT_ANIM` (0x1E).
- Custom rig with separate body/head meshes — long-term goal, see
  `project_peer_actor_proxy.md`. Orthogonal to this work; we want playback on the
  current dummy-stalker proxy so the rig swap, when it lands, just changes the
  Visual().

## 2. What's Already In Place

This is mostly a wiring job. Components that already exist:

### 2.1 Engine extension point — already there

`src/Layers/xrRender/SkeletonAnimated.cpp:838-851` — immediately after the engine
loads `actors\stalker_animation.omf`, it scans
`$game_meshes$\actors\modded_stalker_animations\*.omf` and loads every OMF found
as additional motion slots on every stalker skeleton. **No engine change needed
to integrate our OMF.** Drop the file, motions are available via
`IKinematicsAnimated::ID_Cycle_Safe()` on every stalker visual.

### 2.2 Stalker animation manager — already takes named motions

`CStalkerAnimationManager::add_script_animation(LPCSTR animation, ...)` —
[stalker_animation_script.cpp:53-103](../src/xrGame/stalker_animation_script.cpp#L53).
Takes an animation **name string**, looks it up via `ID_Cycle_Safe`, pushes onto
`m_script_animations` queue, drains in `assign_script_animation()`. Already runs
on player dummies (they're `CAI_Stalker`-derived).

It also already broadcasts! Lines 77-80 / 94-102:

```cpp
if (XrrNetManager* nm = XrrNetManager::get())
    if (nm->is_host())
        if (!xrr_is_mirror_npc(object().ID()))
            nm->send_npc_script_anim(object().ID(), animation, flags);
```

The host echoes any `add_script_animation` call to all peers as
`ALIFE_NPC_SCRIPT_ANIM` (0x1E). Peer receiver:
[xrr_mirror_apply.cpp:656-700](../src/xrGame/xrRazom/mirror/xrr_mirror_apply.cpp#L656)
calls `add_script_animation` on the local mirror.

**Caveat — the existing broadcaster checks `xrr_is_mirror_npc` only.** Player
dummies live in a separate registry (`m_player_dummy_host_ids`). They are NOT
mirror NPCs, so an `add_script_animation` call on a player-dummy on the host
*would* re-broadcast back to all peers (including the peer who originated the
action) — fine for host-driven animation (sleeping at host's bed), wrong for a
host echoing a peer-originated event.

### 2.3 OMF asset — already built

`xrr_anims_merged.omf` (123 motions, 1.5 MB) at
`C:\Users\riabk\Desktop\prison\xRazom-anims\` contains:

| Source           | Motions | Notes |
|------------------|---------|-------|
| XRMPE items (renamed) | 4 | medkit/bandage/drink/antirad — clean originals |
| STogether items kept   | 3 | smoke (reshaped), eat (retimed 2 s), tablets (Blender hand edit) |
| XRMPE detectors       | 80 | torso-overlay `norm_torso_*+detector_*` set, dual-wield aware |
| XRMPE PDA            | 21 | torso-overlay PDA holding poses |
| STogether detectors   | 14 | original `norm_torso_detector_*` torso-only set |

`xrr_use_pickup` was dropped from the merged set — pickup happens too fast
(item-take is single-tick) for a 1 s full-body anim to read; we render the
take silently and skip the trigger entirely.

Full motion list in `omf_animation_tooling.md`. **Deploy target:**
`gamedata\meshes\actors\modded_stalker_animations\xrr_anims_merged.omf`.

### 2.4 Lua trigger scaffolding — TODO placeholders already in tree

Two sites already call `GameManager:OnProxyAnimation("TODO", ...)`:

- [xrr_callbacks.script:82-120](../xrRazom/gamedata/scripts/xrr_callbacks.script#L82) — `actor_on_item_take`, `actor_on_item_use`, `actor_on_sleep`, `actor_on_interaction` (mutant skinning)
- [xrr_patch_activatables.script:101-125](../xrRazom/gamedata/scripts/xrr_patch_activatables.script#L101) — guitar / harmonica / button

The `OnProxyAnimation` Lua method is bound in
[xrr_net_script.cpp:134](../src/xrGame/xrRazom/net/xrr_net_script.cpp#L134) to
`XrrNetManager::rpc_animation` — sends the legacy
`XrrMsgType::ANIMATION` (0x05) typed message. The receiver
([xrr_net_rpc.cpp:185-199](../src/xrGame/xrRazom/net/xrr_net_rpc.cpp#L185))
unpacks `(anim, section, exec_self, duration, sound)` and calls
`xrr_lua_call_safe(L, "OnPlayerAnimation", 5)` — but **no Lua handler named
`OnPlayerAnimation` is registered anywhere in the tree**. Calls drop on the
floor today.

This whole pipe is dead: `OnProxyAnimation` Lua → `rpc_animation` send →
`ANIMATION` (0x05) wire → `handle_animation` receive → `OnPlayerAnimation`
Lua callback (does not exist). It carries no addressing field (no
`actor_host_id`), so even if a Lua handler appeared, the host's fan-out to
other peers would lose the originator. **The 0x05 slot, the C++ helper, the
Lua method, and the unimplemented callback all get deleted in this work** —
see §5.

### 2.5 What's NOT in place

- The OMF is not deployed to either of the two test-installs.
- `OnPlayerAnimation` Lua handler doesn't exist (`xrr_callbacks.script`
  reference comment line 82 confirms it as TODO).
- No proxy-side state machine: nothing freezes the weapon while a full-body
  use anim plays, nothing schedules return-to-idle, nothing cancels on death.
- Trigger sites use the placeholder string `"TODO"` instead of real motion names.
- No item-section → motion-name dispatch table.
- No item-class predicate checks live in C++ — `IsTablets` / `IsDrink` etc. are
  Lua-only.

## 3. Architectural Choice

Three plausible routes; recommendation **Route A**.

### Route A — Lua triggers, C++ animation state machine, typed wire (Recommended)

```
Local actor uses bandage
  ↓ Lua: actor_on_item_use(item) [xrr_callbacks.script]
  ↓ resolves item→motion via Lua dispatch table (or C++ helper)
  ↓ GameManager:OnPeerAnim(motion_name, hand_usage, duration)   ← new typed call
  ↓ XrrNetManager::rpc_peer_anim
  ↓ wire: PEER_ANIM (0x05) { u32 actor_host_id, str motion, u8 flags, f32 duration }
  ↓ host-side fan-out to all peers (excluding originator)
  ↓ XrrPeerAnimSM::play(motion, flags, duration)  ← C++ on receiver
  ↓ proxy stalker plays animation
```

State machine lives in C++. Lua only fires the trigger, doesn't know about
mirroring. Matches `feedback_sync_architecture.md`: "heavy sync logic in C++;
Lua gets only essentials."

**Pros**
- Trigger sites are already in Lua (`actor_on_item_use` etc.) and have access
  to `IsTablets` / `IsDrink` / `item:section()` — let them stay there.
- Local-actor-side classification is simple and matches the existing pattern.
- C++ gets full control of the state machine, weapon-freeze, cancel rules.
- Reuses `add_script_animation` queueing on the proxy — no parallel infra.

**Cons**
- New typed message + new RPC + new dispatch entry.
- Lua-side dispatch table for item→motion (tunable, but lives in scripts).

### Route B — Reuse `ALIFE_NPC_SCRIPT_ANIM` + flip the broadcaster

Same dispatch logic, but instead of a new message, the local actor's proxy
calls `add_script_animation` on the *local mirror of itself* (the
player-dummy registered for the local actor doesn't exist — only peers'
proxies are registered as dummies on the host). On second thought, this is
awkward: there's no local proxy of yourself to drive the existing code path
from. The path would have to be:

- Peer: send a peer→host typed message "I'm using item X, fire on my dummy"
- Host: looks up the peer's dummy, calls `add_script_animation` on it,
  the existing broadcaster does the rest

This works but the `xrr_is_mirror_npc` guard at the broadcaster needs to
become "is mirror NPC OR is player dummy I don't own" so we don't echo back.
And the receiver path doesn't know about our durations or weapon-freeze; we'd
extend the wire protocol of an existing typed message, which is uglier than
adding a new one.

**Verdict: pick Route A.** ALIFE_NPC_SCRIPT_ANIM stays for NPCs.

### Route C — Engine extension via `CStalkerAnimationManager` slot map

Add an "item-use" slot/action group to `m_data_storage->m_part_animations`,
treat it like vanilla weapon slots. Massively invasive — requires editing
`stalker_animation_data_storage.cpp` and the global selector machinery. Buys
us nothing the queueing route doesn't: the queue already supports named
motion lookup. **Reject.**

## 4. State Machine

A single proxy can be in one of:

```
                   ┌─────────────┐
                   │    IDLE     │  (no override; vanilla stalker anims)
                   └──────┬──────┘
                          │ PEER_ANIM received
                          │ flags: full_body / hand_usage
                          ▼
                   ┌─────────────┐
                   │   PLAYING   │  m_motion = motion_id
                   │             │  m_deadline_ms = now + duration*1000
                   │             │  m_freeze_weapon = (full_body)
                   └──┬──────────┘
                      │
       ┌──────────────┼─────────────────┬───────────────┐
       │              │                 │               │
   deadline       PEER_ANIM         apply_death     visual swap
   reached        (different)                       / equip change
       │              │                 │               │
       ▼              ▼                 ▼               ▼
   IDLE          replace m_motion   IDLE (Die)     IDLE (rebuild
                 + reset deadline                  kinematics; reinstall lean)
```

### State data on `CProxyStalker`

```cpp
class CProxyStalker : public CAI_Stalker {
    // ... existing members
    MotionID m_anim_motion;        // .valid() while PLAYING
    u32      m_anim_deadline_ms;   // 0 while IDLE
    u8       m_anim_flags;         // bit0 = hand_usage, bit1 = full_body
};
```

`Update`/`shedule_Update` checks `m_anim_deadline_ms > 0 && now > deadline →
exit_animation()`. (Lifecycle is already overridden in
[xrr_proxy_stalker.cpp:52](../src/xrGame/xrRazom/player/xrr_proxy_stalker.cpp#L52),
add the deadline check inside the existing block.)

### Why a deadline rather than `OnAnimationEnd`?

`project_player_sync.md` documents that **stalker torso anims with `esmStopAtEnd`
never fire `OnAnimationEnd` on player dummies** (no HUD model → `motion_length()`
returns 0). The grenade-throw path bypasses with `OnStateSwitch` but that's
weapon-state-machine specific. For named torso motions played via
`add_script_animation`, the queue's `script_play_callback` fires only if the
animation completes naturally — which our use anims may not, especially with
mid-anim cancel.

**Driving exit from a wall-clock deadline is simpler and matches what
STogether did.** The duration argument from the wire is the source of truth.

### Weapon freeze during full-body anim

XRMPE's item anims are full-body — the proxy's right arm must NOT keep the
weapon up. Two options:

1. Temporarily holster: call `inventory().Activate(NO_ACTIVE_SLOT)` on entry,
   restore previous slot on exit. **Risk:** triggers our existing fire-state
   machine in `apply_fire`; weapon de-equip animation plays underneath the
   item-use anim → visual mess.
2. Force the proxy's animation pair into "global" mode via
   `play_global_animation` — overrides both torso and legs. The proxy keeps
   the weapon in its hand but doesn't aim/fire. Cleaner.

**Recommendation: option 2.** Use `m_global` pair (already exists in
`stalker_animation_manager.h:40`) for full-body item-use animations. Use the
`add_script_animation` queue for torso-only overlays (detector idle, PDA
idle).

There's already a `m_global_selector` callback — we don't need to wire one
unless we want fine-grained mid-blend control. For v1, push directly via
`add_script_animation(name, hand_usage=true, use_movement_controller=false)` —
the existing global mode handles it.

### Cancel triggers

Hard cancels (snap to IDLE without playing exit blend):

- `apply_death()` — proxy ragdolls, animation moot
- visual swap (`apply_equipped` → `set_visual_name`) — kinematics rebuilt;
  re-installing lean callbacks is already handled, animation state is lost
- proxy released (`release_peer_proxy`)

Soft cancels (start exit blend, then IDLE):

- new PEER_ANIM arrives mid-play — replace `m_motion` and `m_deadline_ms`;
  `m_global` handles cross-fade automatically
- weapon-fire requested (`apply_fire(now_firing=true)`) — suppressed on the
  proxy while `m_anim_deadline_ms > 0` (see §9.2). Fire-credit accounting
  already tolerates dropped frames.

## 5. Wire Protocol

### 5.1 Repurpose 0x05 as PEER_ANIM (delete the dead path)

The 0x05 slot is unused dead code. Rather than reserve a new enum entry, we
**rename it to PEER_ANIM and replace its payload with the meaningful one**.
The whole legacy chain — `OnProxyAnimation` Lua method, `rpc_animation`
sender, `handle_animation` receiver, `OnPlayerAnimation` callback — gets
deleted in the same patch. No back-compat: nothing reads or writes the old
shape today, so flipping the wire format is safe.

```text
PEER_ANIM = 0x05  (renamed from ANIMATION; payload completely replaced)

direction:
  - peer → host (originating action)
  - host → all peers (host-originated, e.g. host's own item use OR
    fan-out from a peer-originated message)

reliability: reliable (it's a single event, ~30 B; latency tolerant)

payload:
  u32  actor_host_id     — which player-dummy/host-actor plays the anim
  str  motion_name       — e.g. "xrr_use_bandage"
  u8   flags             — bit0=hand_usage, bit1=full_body, bit2=loop, bit3=cancel
  f32  duration_sec      — wall-clock duration; ignored if loop bit set
  str  sound_resource    — optional ambient sound (instruments only); empty otherwise
```

`actor_host_id` resolves on receive:
- if equals local actor's host ID → ignore (originator self-mirrors via
  vanilla actor anims, not proxy)
- else → `mgr->mirrors().client_id(host_id)` finds the proxy local id;
  `Level().Objects.net_Find(local_id)` gives the `CProxyStalker*`

The `cancel` bit lets the originator force-stop a long-loop anim (instrument
play that ended early). For one-shot use anims, the deadline handles it.

### 5.2 What gets deleted

- `XrrMsgType::ANIMATION` enum name → renamed to `PEER_ANIM` at the same value (0x05).
- `XrrNetManager::rpc_animation` ([xrr_net_manager_send.cpp:85-95](../src/xrGame/xrRazom/net/xrr_net_manager_send.cpp#L85), declaration in [xrr_net_manager.h:71](../src/xrGame/xrRazom/net/xrr_net_manager.h#L71)) — replaced by `send_peer_anim`.
- `handle_animation` ([xrr_net_rpc.cpp:185-199](../src/xrGame/xrRazom/net/xrr_net_rpc.cpp#L185)) — replaced by `handle_peer_anim` in `xrr_rpc_peer_anim.cpp`.
- The luabind `.def("OnProxyAnimation", ...)` entry ([xrr_net_script.cpp:134](../src/xrGame/xrRazom/net/xrr_net_script.cpp#L134)) — replaced by the new luabind defs in §7.2.
- All fourteen `GameManager:OnProxyAnimation("TODO", ...)` Lua call sites (11 in xrr_callbacks.script, 3 in xrr_patch_activatables.script) — replaced by the real call sites in §7.1.
- The `OnPlayerAnimation` callback contract (referenced in
  [xrr-lua-loop-checker.md:80](../.claude/agents/xrr-lua-loop-checker.md#L80) and
  the TODO comment in xrr_callbacks.script line 82) — handler never existed; just remove the references.

The `// --- world events ---` enum group keeps its monotonic numbering;
no neighbours shift.

### 5.3 Send-side: who originates

Any local actor that takes an animation-relevant action:

- Host actor → host directly fan-outs PEER_ANIM to all peers (host=originator)
- Peer actor → peer sends PEER_ANIM to host; host **fans out** to other peers
  AND mirrors the originator's action onto the originator's player-dummy on
  the host (so the host sees the peer's avatar play the anim too)

The host's fan-out skips the originating peer (Steam connection ID match) so
the originator doesn't echo onto themselves.

## 6. Animation Dispatch Table

C++-side helper, used by both Lua trigger sites and the C++ apply path. Lives
in `src/xrGame/xrRazom/player/xrr_peer_anim_table.cpp`.

```cpp
struct PeerAnimEntry {
    pcstr motion_name;
    f32   duration_sec;
    u8    flags;          // FB|HU
};

enum PeerAnimKind {
    PA_TABLETS,   PA_DRINK,     PA_EAT,
    PA_SMOKE,     PA_DRUG,      PA_BANDAGE,   PA_MEDKIT,
    PA_MEDICAL,   PA_SLEEP,     PA_MUTANT,
    PA_GUITAR,    PA_HARMONICA, PA_BUTTON,
    PA_DETECTOR_IDLE, PA_PDA_IDLE,
    // ...
};

// Section-pattern → kind classifier (mirrors Lua predicates)
PeerAnimKind classify_use_item(pcstr section);

// Kind → motion + duration (tunable, see §6.2)
const PeerAnimEntry& peer_anim_entry(PeerAnimKind kind);
```

Lua callers shrink from a 9-branch if/elseif to:

```lua
local function actor_on_item_use(item)
    if not item or not (IIsHosted() or IIsConnected()) then return end
    -- C++ side will classify and broadcast; we just hand it the section.
    GameManager:OnPeerUseItem(item:section())
end
```

The Lua predicates (`IsTablets`, `IsBandages` etc.) come from
`item_classifier.script` — they read MCM-tunable section lists. To avoid
duplicating the lists in C++, **call back into Lua via `xrr_lua_call_safe`
once at session start to snapshot the section→kind tables into a C++
unordered_map** (similar to how `feedback_lua_first_lifecycle.md` describes:
prototype in Lua, snapshot or migrate when ready). One call at session
start, fixed afterward — cheap.

### 6.1 v1 motion names (from merged OMF)

| Kind             | Motion                              | Layer       |
|------------------|-------------------------------------|-------------|
| PA_TABLETS       | `xrr_use_tablets`                   | full_body   |
| PA_DRINK         | `xrr_use_drink`                     | full_body   |
| PA_EAT           | `xrr_use_eat`                       | full_body   |
| PA_SMOKE         | `xrr_use_smoke`                     | full_body   |
| PA_DRUG          | `xrr_use_drug`                      | full_body   |
| PA_BANDAGE       | `xrr_use_bandage`                   | full_body   |
| PA_MEDKIT        | `xrr_use_medkit`                    | full_body   |
| PA_MEDICAL       | `xrr_use_drug`                      | full_body   |
| PA_SLEEP         | `sleep_idle_0` (stock)              | full_body   |
| PA_MUTANT        | `dinamit_0` (stock skin-mutant)     | full_body   |
| PA_GUITAR        | `guitar_0` (stock)                  | full_body   |
| PA_HARMONICA     | `harmonica_0` (stock)               | full_body   |
| PA_BUTTON        | `knopka_0` (stock)                  | full_body   |
| PA_DETECTOR_IDLE | `norm_torso_detector_idle_0` (or `pistol+detector_idle`) | torso |
| PA_PDA_IDLE      | `norm_torso_pda_idle_0`             | torso       |

Stock motions ship with Anomaly's `meshes_actors.db0` and resolve on every
stalker skeleton without our OMF (verified in
`stogether_animation_analysis.md` §"Other Non-Standard Animations").

### 6.2 v1 durations

Use STogether's third-person durations as the baseline (see
`stogether_animation_analysis.md` §"Item-Use Timing"). Tune later if needed:

| Kind     | sec  | Rationale |
|----------|------|-----------|
| TABLETS  | 2.0  | STogether |
| DRINK    | 2.0  | STogether |
| EAT      | 2.0  | STogether |
| SMOKE    | 3.0  | STogether |
| DRUG     | 3.5  | STogether |
| BANDAGE  | 4.0  | matches 1P `[bandage]` 4.15 s |
| MEDKIT   | 5.0  | STogether (1P is 12.8 s — too long for 3P) |
| MEDICAL  | 3.5  | IsMedical catch-all (shares PA_DRUG motion) |
| SLEEP    | 1.6  | matches stale `actor_on_sleep` placeholder |
| MUTANT   | 2.0  | STogether |
| GUITAR/HARMONICA | (period)/1000 | already passes period from itms_manager |
| BUTTON   | 1.7  | placeholder STogether |

Detector / PDA idles loop indefinitely — driven by the
existing `ensure_mirror_detector` / equip-state path, not the
duration-bounded use anims. (The detector-arm bone-callback hack in
[xrr_player_lean.cpp:81-157](../src/xrGame/xrRazom/player/xrr_player_lean.cpp#L81)
is currently in place and disabled-by-default; replacing it with a real
torso anim is a stretch goal of this work.)

## 7. Trigger Sites & Wiring

### 7.1 Lua side — replace `"TODO"` with real calls

**`xrr_callbacks.script` (lines 83-120):**

```lua
-- actor_on_item_take: dropped — see §2.3 (no xrr_use_pickup motion)

local function actor_on_sleep(hour)
    if not (IIsHosted() or IIsConnected()) then return end
    GameManager:OnPeerUseItem("__sleep__")
end

local function actor_on_item_use(item)
    if not item or not (IIsHosted() or IIsConnected()) then return end
    GameManager:OnPeerUseItem(item:section())  -- C++ classifier resolves kind
end

local function actor_on_interaction(temp, _, section)
    if temp ~= "mutants" then return end
    if not (IIsHosted() or IIsConnected()) then return end
    GameManager:OnPeerUseItem("__mutant__")
end
```

Sentinel strings handle the no-section cases without proliferating Lua-side
RPC methods. C++ classifier checks for the sentinel prefix first.

**`xrr_patch_activatables.script` (lines 101, 112, 125):**

```lua
GameManager:OnPeerInstrument(obj:section(), "guitar",    period / 1000, "music\\guitar_"..n)
GameManager:OnPeerInstrument(obj:section(), "harmonica", period / 1000, "music\\harmonica_"..n)
GameManager:OnPeerInstrument("__button__",  "button",    1.7,            "")
```

Or unified: `GameManager:OnPeerAnim(motion_name, duration, sound)` with the
caller providing the motion name directly. This bypasses the dispatch table
for instruments (their motion name is fixed and has no item section).

### 7.2 C++ side — three new luabind defs + send/handle pair

`xrr_net_script.cpp`:

```cpp
.def("OnPeerUseItem",   &XrrNetManager::rpc_peer_use_item)    // (pcstr section)
.def("OnPeerAnim",      &XrrNetManager::rpc_peer_anim)        // (pcstr motion, f32 dur, pcstr sound)
.def("OnPeerInstrument",&XrrNetManager::rpc_peer_instrument)  // (pcstr obj_sec, pcstr kind, f32 dur, pcstr sound)
```

Internally all three resolve to `XrrNetManager::send_peer_anim(host_id,
motion, flags, duration, sound)` which writes the `PEER_ANIM` payload.

### 7.3 Receiver pipeline

```
xrr_net_rpc.cpp dispatch (line ~864):
    case XrrMsgType::PEER_ANIM: handle_peer_anim(rd); break;

xrr_rpc_player_sync.cpp (new function or new file xrr_rpc_peer_anim.cpp):
    handle_peer_anim(rd):
        host_id, motion, flags, duration, sound = read fields
        if (host_id == local_actor_id) return;            // originator self
        proxy = lookup_proxy_stalker(host_id)
        if (!proxy) return;                               // not online or not a dummy
        proxy->play_peer_anim(motion, flags, duration);   // new method on CProxyStalker
        if (sound[0]) play_ambient_sound(sound, proxy->Position(), proxy);

CProxyStalker::play_peer_anim(motion, flags, duration):
    IKinematicsAnimated* K = smart_cast<IKinematicsAnimated*>(Visual());
    MotionID m = K->ID_Cycle_Safe(motion);
    if (!m) { Msg("![xrRazom] PEER_ANIM unknown motion '%s'", motion); return; }
    m_anim_motion       = m;
    m_anim_flags        = flags;
    m_anim_deadline_ms  = Device.dwTimeGlobal + u32(duration * 1000);
    if (flags & FB) animation().add_script_animation(motion, /*hand*/true, /*movctl*/false);
    else            K->PlayCycle(m, /*mix*/true);    // torso-only overlay
```

### 7.4 Host fan-out

`handle_peer_anim` on the host (sender_steam_id ≠ host's own connection):

```
mgr->send_peer_anim_fanout(originator_steam_id, host_id, motion, flags, duration, sound)
    — broadcasts to all peers except originator AND
    — calls handle_peer_anim path locally so host-side proxy plays the anim
```

This is the standard pattern (see `xrr_rpc_player_sync.cpp` for
`PLAYER_GRENADE_THROW`'s fan-out). Reuse the helper that already exists for
PLAYER_STATE-style relays.

## 8. Asset Deployment

Two paths:

### 8.1 Loose deploy (dev-loop)

Copy `xrr_anims_merged.omf` to:

```
D:\Games\Anomaly xrRazom\gamedata\meshes\actors\modded_stalker_animations\xrr_anims_merged.omf
D:\Games\Anomaly xrRazom Peer\gamedata\meshes\actors\modded_stalker_animations\xrr_anims_merged.omf
```

(Note: peer install is in Sandboxie at the path documented in
`peer_log_path.md`.)

`build.ps1` already deploys to both installs for code; need a one-line
extension for the OMF copy. Could be:

- New build flag `-PackAnims` that copies to both gamedata trees, OR
- Just symlink the file once and leave it.

### 8.2 Packed deploy (release)

`tools/converter.exe -pack` per `gamedata_layout.md`. This is the ship-mode
path; defer to release build script.

### 8.3 Repo-side reference

Add a note in `xrRazom/gamedata/configs/` or a new
`xrRazom/gamedata/meshes/actors/modded_stalker_animations/README.md`
pointing at `C:\Users\riabk\Desktop\prison\xRazom-anims\` as the source
directory. The OMF itself is binary; no point adding it to git.

## 9. Risks & Open Questions

### Resolved by existing infrastructure

- ✓ Engine extension point for additional OMFs — already there
  (SkeletonAnimated.cpp:838-851).
- ✓ MotionID lookup on stalker skeleton — `ID_Cycle_Safe` works on every
  stalker visual including our proxy section (verified by existing
  detector callbacks).
- ✓ Player dummy is a CAI_Stalker, has `m_skeleton_animated`, has
  `CStalkerAnimationManager`. No wrapper needed.

### Open

1. **Mirror-NPC echo from the existing broadcaster.** When we add
   `play_peer_anim` on host's proxy of a peer, it calls
   `add_script_animation`. The existing broadcaster at
   `stalker_animation_script.cpp:77-80` will then re-emit
   `ALIFE_NPC_SCRIPT_ANIM` for that proxy if `xrr_is_mirror_npc(id)` is
   false. Player dummies are NOT mirror NPCs, so it WILL re-broadcast,
   creating a feedback loop.

   **Fix:** the broadcaster also needs to skip player dummies. Change line 79
   to:

   ```cpp
   if (!xrr_is_mirror_npc(object().ID()) && !xrr_is_player_dummy(object().ID()))
   ```

   Verify there are no other paths that legitimately want NPC anim
   broadcasting on a player dummy. (None today — player dummies don't run
   AI planners that fire script anims.)

2. **`m_global` pair conflicts with weapon-fire state.** Combat firing
   already manipulates the torso animation pair via `apply_fire`'s
   `kWPN_FIRE` actions. If a use anim is playing on `m_global` and the
   peer fires their weapon (somehow — would have to mid-bandage), the two
   layers fight. Not a hard crash, but visual glitch.

   **Mitigation:** in `apply_fire`, if `m_anim_deadline_ms > 0`, drop the
   fire request (mirror-only suppression — peer's local actor does fire,
   they just don't see their proxy fire on the host). Fire-credit accounting
   already tolerates dropped frames per
   `project_player_sync.md` §"Fire-credit accounting".

3. **Animation-during-locomotion.** Sleep/mutant interactions are stationary,
   but pickup/medkit can happen while moving. STogether's solution was that
   the actor stops moving during the use lockout. Our peer's actor input is
   not gated by the proxy state — peer can still walk during `xrr_use_eat`.
   The full-body anim driver via `m_global` engages a movement controller
   (see CStalkerAnimationPair `use_animation_movement_control`) that may
   freeze proxy translation, but `project_player_sync.md` notes
   "Unconditional `XFORM().translate_over(NET_Last.p_pos)`" already overrides
   the movement controller for mirrors. So legs play anim, but XFORM still
   tracks NET_Last position — which is correct.

   **Verify in v1 testing.** If legs visually slide during use anims while
   walking, may need to skip translate_over while
   `m_anim_deadline_ms > 0` — but this conflicts with
   the run-fix mentioned in player_sync memory. Decision deferred to
   testing.

4. **Detector / PDA torso overlays interact with weapon torso anims.**
   Detector idle is meant to be additive: torso pair plays the detector
   pose, weapon arm still aims. The CStalkerAnimationManager's
   bone-partition system *does* support multiple torso parts but our
   stalker rig's partition map may not separate the detector-holding
   left arm from the weapon-holding right arm cleanly enough.

   **Defer**: the existing bone-callback hack in `xrr_player_lean.cpp`
   (DetectorUpperarmCb) is what's shipped today. Replacing with a real anim
   is a stretch goal; ship use-item anims first, revisit detectors in a
   follow-up.

5. **Cancellation on weapon swap during use anim.** If peer pulls knife
   mid-medkit, `apply_equipped` runs and changes the active weapon. The
   global-pair anim continues. Visually the knife appears in hand
   abruptly. Acceptable for v1 — players will work around it.

6. **Sound playback.** Instrument anims need ambient sound playback. The
   existing `XrrMsgType::SOUND` (0x04) handler exists for this. We can
   piggyback: PEER_ANIM with non-empty `sound_resource` triggers a
   3D-positional `CSound` at the proxy's position. Implementation is
   straightforward (~5 lines) but worth scoping.

## 10. Phased Plan

**Phase 1 — Asset deployment & smoke test** (1 day)

- Deploy `xrr_anims_merged.omf` to both gamedata installs.
- Add to `build.ps1`'s deploy path so subsequent rebuilds keep it in sync.
- Smoke test: in-game console eval `K->ID_Cycle_Safe("xrr_use_bandage").valid()`
  on a stalker → must return true.

**Phase 2 — Wire protocol + minimal SM** (1-2 days)

- Repurpose `XrrMsgType::ANIMATION` (0x05) as `PEER_ANIM` with the new
  payload; delete `rpc_animation`, `handle_animation`, `OnProxyAnimation`
  luabind def, and the dead `OnPlayerAnimation` callback contract (§5.2).
- New `CProxyStalker::play_peer_anim(motion, flags, duration)` + member
  `m_anim_motion / m_anim_deadline_ms / m_anim_flags`.
- Deadline drain in `shedule_Update`.
- Hard-cancel hooks in `apply_death` / visual swap.
- Broadcaster guard: skip player dummies in the existing
  `stalker_animation_script.cpp` broadcaster.
- One luabind def: `OnPeerAnim(motion, duration, sound)` — caller
  passes the resolved motion name.

**Phase 3 — Lua trigger sites** (0.5 day)

- Wire `actor_on_item_use`, `actor_on_sleep`,
  `actor_on_interaction` (xrr_callbacks.script).
  (`actor_on_item_take` dropped — no pickup motion; see §2.3 / §7.1.)
- Wire guitar / harmonica / button (xrr_patch_activatables.script).
- For now, hard-code the motion-name table in Lua (no C++ classifier).
  This keeps Phase 3 self-contained.

**Phase 4 — Section dispatch in C++** (0.5 day, optional)

- Move classification into C++ `peer_anim_table.cpp`.
- Lua callers shrink to `OnPeerUseItem(item:section())`.
- Snapshots Lua predicate tables at session start.
- This step is purely a code-clean-up; defer if Phase 3 looks fine.

**Phase 5 — Detector overlay (stretch)** (1-2 days)

- Replace bone-callback detector pose with real `norm_torso_detector_idle_0`
  played on the torso pair (looping, not deadline-bounded).
- Engages on `ensure_mirror_detector` → engages overlay; disengages on
  detector unequip.
- Validate weapon arm still aims correctly.

## 11. Concrete Files Touched (Phase 1-3 estimate)

```text
NEW:
  src/xrGame/xrRazom/player/xrr_peer_anim.cpp           — CProxyStalker::play_peer_anim, deadline drain
  src/xrGame/xrRazom/net/xrr_rpc_peer_anim.cpp          — handle_peer_anim + host fan-out (replaces handle_animation)
  docs/impl_proxy_animation.md                          — implementation log (created at ship time)

MODIFIED:
  src/xrGame/xrRazom/net/xrr_net_rpc.h                  — rename ANIMATION → PEER_ANIM at 0x05
  src/xrGame/xrRazom/net/xrr_net_rpc.cpp                — replace handle_animation dispatch with handle_peer_anim;
                                                          delete handle_animation function body
  src/xrGame/xrRazom/net/xrr_net_manager.h              — delete rpc_animation decl; declare send_peer_anim
  src/xrGame/xrRazom/net/xrr_net_manager_send.cpp       — delete rpc_animation; add send_peer_anim
  src/xrGame/xrRazom/net/xrr_net_script.cpp             — drop .def("OnProxyAnimation", ...);
                                                          add .def("OnPeerAnim", ...) (and OnPeerUseItem / OnPeerInstrument helpers)
  src/xrGame/xrRazom/player/xrr_proxy_stalker.h         — m_anim_motion / deadline / flags
  src/xrGame/xrRazom/player/xrr_proxy_stalker.cpp       — apply_death cancel, deadline drain
  src/xrGame/stalker_animation_script.cpp:79            — skip player dummies in broadcaster
  xrRazom/gamedata/scripts/xrr_callbacks.script         — drop OnProxyAnimation calls; wire OnPeerUseItem / OnPeerAnim
                                                          (actor_on_item_take handler removed entirely — no pickup motion)
  xrRazom/gamedata/scripts/xrr_patch_activatables.script — replace "TODO" with motion names
  .claude/agents/xrr-lua-loop-checker.md                — drop OnPlayerAnimation from the callback list (line 80)
  build.ps1                                              — copy xrr_anims_merged.omf to both gamedata trees

DEPLOYED:
  D:\Games\Anomaly xrRazom\gamedata\meshes\actors\modded_stalker_animations\xrr_anims_merged.omf
  D:\Games\Anomaly xrRazom Peer\gamedata\meshes\actors\modded_stalker_animations\xrr_anims_merged.omf
```

Total ≈ 12 source files, mostly small additions. No engine-internal changes.
