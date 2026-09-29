# CUISequencer: cached input receiver dangles across a level change

Status: implemented; ST and MT both run clean in-game. Root-cause fix for
the host crash of 2026-08-25; supersedes the "add one more scrub" approach the
engine has already taken twice.

## Symptom

Host crash on base Anomaly, MT build, immediately after a debug fast travel into
`l01_escape` while the "Press Any Key to Continue" prompt was up. Two faults, the
second inside the crash handler's own window-hide:

```
01:30:12.923  [xrRazom] Host level change -> l01_escape
01:30:12.990  - Disconnect                      <- CLevel::net_Stop
01:30:13.787  - Destroying level                <- CLevel freed
01:30:23.046  intro_start game_loaded           <- prompt sequencer
01:30:24.706  CUISequencer::IR_OnMouseHold   (UIGameTutorial.cpp 377)  <- CInput::MouseUpdate
01:30:25.286  CUISequencer::IR_OnMouseRelease(UIGameTutorial.cpp 371)  <- IR_OnDeactivate
```

From the dump (`xray_player_08-25-26_01-30-25.mdmp`):

```
AnomalyDX11AVX!CUISequencer::IR_OnMouseRelease+0x42:
    48ff6028   jmp qword ptr [rax+28h]   ds:0000000000000028=????
rax=0000000000000000   rcx=000000015b423e60   r9=000000015b4243a0
```

The instructions leading in are `mov rcx,[r9+60h]` / `test rcx,rcx` / `mov rax,[rcx]`
/ `jmp [rax+28h]` — i.e. `m_pStoredInputReceiver->IR_OnMouseRelease(btn)`, where
`0x28` is the `IInputReceiver::IR_OnMouseRelease` vtable slot.

**What the dump proves:** the crashing sequencer (`r9`) is healthy and was
`cbStack.back()` — both faults arrive via normal dispatch (`CInput::MouseUpdate`,
then the window-hide → `OnWM_Activate` → `IR_OnDeactivate`, which synthesizes the
mouse release). Its stored receiver (`rcx`) is mapped but its vptr word reads 0: a
destroyed object. The crash is definitively the cached-member load.

**What it does not prove:** which sequencer, and what the dead object was — the
dump is stacks-only. The sequencer sits 1344 bytes above the dead pointer in the
same arena: two small allocations carved from the block freed 10 s earlier by
`- Destroying level`. That timing rules out the obvious suspect: a sequencer
allocated *after* the free also cached its receiver after the free, and by then
the previous `CLevel` had already left `cbStack` (`IGame_Level::net_Stop` does
`IR_Release()` — the `- Disconnect` line — before the destructor frees it). Every
other `cbStack` citizen (input dummy, console editor, `MainMenu`, demo recorder)
is long-lived and release-hygienic; the only objects routinely freed mid-session
that can be someone's stored receiver are **other sequencers**. Best-fit chain: a
second sequencer overlapped the prompt (a scheme/`xr_effects` tutorial, or
something hung off the `_G.OnLoadingScreenKeyPrompt` callback fired at prompt
start), cached it via `CurrentIR()`, and the prompt's dismissal — middle-of-stack
`iRelease` + `xr_delete` via `update_game_loaded` — freed the cached object under
it. No existing band-aid covers that pairing: `~CLevel` scrubs only pointers to
the level itself, and the `start_tutorial` copy only protects the
`g_tutorial`→`g_tutorial2` chain. Enabling `MiniDumpWithFullMemory`
(commented out in `src/xrCore/xrDebugNew.cpp`) would name the object next time;
the fix does not depend on the identity — every candidate chain goes through the
same cached member.

## Root cause

`CUISequencer::m_pStoredInputReceiver` caches `pInput->CurrentIR()` once, at
`Start()`, and forwards unhandled input to it for the rest of the sequencer's life.
It is a raw pointer to an object the sequencer neither owns nor outlives.

The engine already knows this. There are three separate pieces of code whose only
job is to prop the cached pointer up:

- `CLevel::~CLevel` nulls it — but only on `g_tutorial` / `g_tutorial2`, never on
  `CGamePersistent::m_intro`, and only for pointers to the level itself, never for
  a sequencer cached by another sequencer.
- `start_tutorial()` copies the outgoing sequencer's stored receiver into the
  incoming one, so the new sequencer does not point at the one about to be deleted
  — but only along the `g_tutorial`→`g_tutorial2` chain.
- `Destroy()` nulls the field.

Each is a patch on the same wound, and the wound has more holders than band-aids.
Patches four and five would be scrubbing `m_intro` in `~CLevel` and scrubbing every
live sequencer's cache in `CUISequencer::Destroy`. Instead: stop caching. The
intended semantics — evidenced by both of the first two workarounds — is "forward
to whoever is beneath me on the input stack, **now**".

## The change

Net removal: the lookup replaces three pieces of defensive code.

**1. `CInput` gains the lookup** (`cbStack` is private, so it lives here).

`src/xrEngine/xr_input.h`, after `CurrentIR()`:

```cpp
IInputReceiver* ReceiverBelow(IInputReceiver* p);
```

`src/xrEngine/Xr_input.cpp`, beside `CurrentIR()`:

```cpp
// Topmost occurrence: dispatch always targets cbStack.back(), so that is the caller.
IInputReceiver* CInput::ReceiverBelow(IInputReceiver* p)
{
	for (u32 i = cbStack.size(); i > 1; --i)
		if (cbStack[i - 1] == p)
			return cbStack[i - 2];
	return NULL;
}
```

Not found, or bottom of stack, returns `NULL` — a lookup result, not a guard.

**2. `CUISequencer` stops caching.** Delete the member (`UIGameTutorial.h:23`), the
assignment in `Start()` (`:181`) and the null-out in `Destroy()` (`:252`). Add one
helper beside `GrabInput()`:

```cpp
// Resolved per event, not cached: the receiver beneath (level, another sequencer)
// can die before this one, so a stored pointer dangles.
IInputReceiver* CUISequencer::ForwardTarget()
{
	return GrabInput() ? NULL : pInput->ReceiverBelow(this);
}
```

The nine forwarding sites (`:360, 366, 372, 378, 384, 390, 397, 404, 439`) collapse
from three concepts to one:

```cpp
if (IInputReceiver* target = ForwardTarget())
	target->IR_OnMouseHold(btn);
```

`IR_OnKeyboardPress` keeps its extra `b` test.

**3. Delete the two props.** `Level.cpp:359-362` (the scrub) and its now-unused
externs at `:75-76`; `level_script.cpp:1218-1219` (the inheritance copy).

Leave the `#include "UI/UIGameTutorial.h"` at `Level.cpp:45` — removing an include
from a 3000-line file with tangled transitive deps is unrelated risk for no gain.

**4. Port MT's re-entry guard into ST `IGame_Level::Load`** — the one-line
`if (bReady) return TRUE;` that `develop-mt` already has. Rationale: the live
lookup shifts the safety invariant from "the cache must not outlive its referent"
to "`cbStack` holds no dead entries". Audit of every capture user says that
invariant holds — with one exception: a repeated `Load()` double-`IR_Capture`s the
level in ST, and `net_Stop`'s single `IR_Release` later leaves a *stale duplicate
entry* on the stack once the level is freed. Today the `~CLevel` scrub accidentally
neutralizes the cached copy of that for `g_tutorial`/`g_tutorial2`; with the scrub
gone, `ReceiverBelow` would hand the stale entry back. The guard removes the
producer instead of scrubbing the product — the same principle as the rest of this
change. (`develop-mt` also wraps `Load` in `lloadcs`; ST is single-threaded here
and does not need the lock.)

## Deliberately not added

- **No `m_intro` scrub in `~CLevel`, no per-sequencer scrub in `Destroy`.** Those
  are patches four and five on the same wound. Both holders are fixed for free
  because nothing holds a pointer any more.
- **No emptiness guard in `iRelease`.** `Xr_input.cpp:665` reads `cbStack.back()`
  after `pop_back()` — real UB, but unreachable in practice (console / main menu sit
  at the bottom) and not this root cause. The fix does not touch `iRelease`.
- **No fix for `Level_network.cpp:135`**, where `g_tutorial2 && !g_tutorial->Persistent()`
  null-derefs after `g_tutorial->Stop()` nulls `g_tutorial`. Separate defect,
  separate cause, separate commit.

## Ordering correctness

Both dispatch entry points resolve while `this` is still on `cbStack`:

- `iCapture` fires `IR_OnDeactivate()` on the **old** top *before* `push_back`, then
  `IR_OnActivate()` *after*. `CUISequencer::IR_OnActivate` re-delivers held movement
  keys through `IR_OnKeyboardPress(i)` -> `ForwardTarget()`; `this` is already pushed,
  so it resolves to exactly what the old code cached.
- `iRelease` fires `IR_OnDeactivate()` — which synthesizes `IR_OnMouseRelease`, hence
  forwarding — *before* `pop_back`.

Deletion safety does not depend on frame ordering at all: every sequencer death
path runs `IR_Release()` (in `Destroy`, before the free), so a sequencer is never
simultaneously freed and on the stack. Forwarding can reach a dying sequencer only
while it is still alive; the moment it leaves the stack the lookup resolves past
it. (A previous revision argued this from `seqFrame` priorities — wrongly:
`IGame_Persistent` registers at `REG_PRIORITY_HIGH + 1` and `CRegistrator` sorts
descending, so `CGamePersistent::OnFrame` runs *before* `CInput::OnFrame`. The
invariant above is what actually carries the argument.)

## Behaviour change

With two overlapping tutorials the new sequencer now forwards *through* the old
one while it remains alive on the stack, instead of skipping it via the deleted
inheritance copy. Forwarded events therefore execute the old sequencer's own
handlers — its item `OnMousePress`/`OnKeyboardPress`, its own downward forwarding —
for events the new one declines. This overlap state is normal and was explicitly
handled (the copy existed for it; the `VERIFY(!g_tutorial2)` in `start_tutorial`
rejects only a *third* overlap). Input still reaches the level, now through one
extra live hop; once the old sequencer is destroyed it leaves the stack and the
hop disappears.

`etsPersistent` sequencers that survive `CLevel::net_Stop`
(`Level_network.cpp:134`): today the `~CLevel` scrub nulls their cache, silently
killing their forwarding for the rest of their life. Under the live lookup,
forwarding resumes against the new level once it captures. An improvement, not a
removed crash — the scrub was already preventing the dangle there.

## ST / MT impact

The defect is branch-common: `Xr_input.cpp`, `xr_input.h`, `IInputReceiver.*` are
identical between `develop` and `develop-mt` bar one `PROF_EVENT` line;
`pure.h`/`pure.cpp` and the `seqFrame` priorities match; the
`m_pStoredInputReceiver` use-set is the same in both trees.

**Why it was caught on MT** (verified on `develop-mt`): `mt_Scheduler = TRUE` by
default, and `GameThread()` runs the Sheduler (`UpdateDeferred`/`UpdateFinalize`),
so scheme and binder Lua — including any `level.start_tutorial()` — executes on
GameThread, concurrently with the render phase. Sequencer `Start()`/`Destroy()`
(a `CurrentIR()` read plus `cbStack` push/erase) can therefore interleave with the
pump thread's `OnWM_Activate` → `CInput::OnAppActivate/Deactivate` →
`CurrentIR()` reads at timings ST cannot produce — ST runs the Sheduler inside
main-thread `FrameMove`, fully ordered. MT makes sequencer overlap and teardown
timing far more varied, and co-op keeps the world (and its schemes) ticking under
the prompt — together the likely reason the crash surfaced on the MT co-op host.
No MT-only mechanism is *required*, though: the same dangle is reachable on ST
through plain sequencer overlap, so the fix belongs on `develop` first.

Input dispatch stays main-thread on MT: `on_idle` runs `FrameMove()` before
`secondary_tasks.run(&GameThread)` and `wait()`s before the next frame, so the new
per-event lookup executes on the same thread, in the same phase, where
`cbStack.back()` is already read today. The one fence-external reader is the pump
path above — pre-existing, and strictly better off reading the live stack than a
guaranteed-dangling cache.

`develop-mt` already has the `Load` re-entry guard; change item 4 ports it to
`develop`, closing the stale-duplicate-entry producer on both branches.

Land on `develop`, cherry-pick to `develop-mt` — the sequencer/input hunks apply
with line offsets only; item 4 is already present there.

## Verification

The design was static analysis plus one stacks-only dump. Both builds have since
run clean in-game.

1. Build both configs.
2. Repro: co-op host, `keypress_on_start on`, debug fast travel -> level load ->
   hold/click through the "Press Any Key" prompt. That is the exact crash context.
3. Sanity: intro logo -> main menu -> new game; the load prompt on a plain save
   load; and a tutorial started *while* the prompt is up (scheme or
   `level.start_tutorial` from console) to exercise the overlap chain directly.
4. Same on MT, including an alt-tab while the prompt is up (the pump-thread
   deactivate path): several level transitions plus alt-tabs, no crash. Clean MT
   runs are evidence, not proof — the exposure is timing-dependent. What actually
   carries the fix is structural: no pointer is stored, so none can dangle.

Tooling: enable `MiniDumpWithFullMemory` in `src/xrCore/xrDebugNew.cpp` before the
repro runs, so a recurrence names the dead object instead of leaving another
stacks-only dump.
