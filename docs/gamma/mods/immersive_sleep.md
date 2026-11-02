# Mod notes — Immersive Sleep and G.A.M.M.A. Sleep Balance: the tiredness veto

Two copies of the same sleep dialog ship in GAMMA, both enabled. `G.A.M.M.A. Sleep Balance`
outranks `111- Immersive Sleep - tkcrits` in `modlist.txt` (highest priority first), so its
`ui_sleep_dialog.script` is live. Its veto threshold is `last_sleep < 5000`; mod 111's is 3000.

## The mechanism

The dialog refuses to sleep unless the actor is tired enough:
`actor_status_sleep.get_last_sleep()` is compared with an unnamed literal. The live Sleep Balance
copy checks in `UISleep:TestAndShow` and `UISleep:OnButtonSleep`; mod 111 checks in `TestAndShow`
only. In co-op, sleep is a party action
(`xrr_patch_weather.script`), but the veto judged only the local actor.

## Our patch

`xrRazom/gamedata/scripts/mod_patches/xrr_patch_immersive_sleep.script`, applied from `xrr_callbacks.script`
after `xrr_patch_weather` so that its `OnButtonSleep` wrap layers over the weather one:

1. Every 5 s each peer publishes its own tiredness, quantized to steps of 100, as the peer var
   `xrr_imsleep` (`SetPeerVar`).
2. The host takes the maximum over itself and the live peers. On a change of value or roster it
   pushes that to each peer as `xrr_imsleep_party` (`SetPeerVarOf`).
3. Around the mod's own `TestAndShow` / `OnButtonSleep` checks, `get_last_sleep` is swapped to
   return the party maximum. The swap is scoped, so the stat bars never see it, and the literal
   threshold needs no extraction.
4. The follow paths, `OnSleepBegin` on the peer and `OnPeerSleepRequest` on the host, pass the
   veto unconditionally (they spoof 10000).

Step 4 also fixed a latent desync. The veto came first in `OnButtonSleep`, which the forced
follow path also runs through, so a follower who was not tired silently dropped a coordinated
sleep.

The patch installs only when `ui_sleep_dialog.get_immersive_sleep_hours` exists; that function
exists only in this mod family.

Verified in-game.

## The dream callback

A peer's sleep and the host's forced nap must not move the shared clock, so `xrr_patch_weather`
`local_nap_dream` runs the winning `ui_sleep_dialog.dream_callback` with `level.change_game_time`
swapped for a no-op. That keeps this mod's `get_immersive_sleep_hours`: the comfort rest rate
(`set_rest_per_hour`), the early-wakeup roll and its message (`tools/xrr_test/tests/gamma_patch_fixes.lua`).

Known gap: the roll runs once per machine. The host broadcasts `SLEEP_BEGIN` with the requested hours
before its own `dream_callback` rolls, so the shared clock advances by the host's roll while each peer
recovers by its own.

## Rejected

A host-side re-veto in `OnPeerSleepRequest`. The weather patch broadcasts `SLEEP_BEGIN` before
`_xrr_host_sleep_now`, so a late veto would strand peers that are already fading out.
