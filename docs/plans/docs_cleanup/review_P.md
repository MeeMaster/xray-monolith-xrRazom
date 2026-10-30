# Review: package P (player sync)

Phase-4 independent review of `docs/guides/player_sync.md` (rewrite), the two engine-doc edits
(`engine/actor-avatar-npc.md`, `engine/render-physics-anim.md`) and the code-comment fixes in
`closeout_P.md` §(g). Every finding below was checked against the code, not only the ledgers.

Severity: **error** = the doc says something the code does not do; **loss** = a decision or open
item dropped silently; **style** = a style-rule breach or unclear wording; **cut** = a duplicate or a
length cut candidate.

## Findings

**R1 — error (minor).** Wounded and rescue → The session rules.
- Doc: "`xrr_rescue` is cached in `s_rule_rescue`, refreshed once per frame … a peer's first tick of a
  session runs on its local value."
- Code: `s_rule_rescue` is a static initialised to `true` and refreshed only in `xrr_wounded_frame`
  after its `!is_session_active()` early-out (`sync/xrr_wounded.cpp`). Before the first in-session
  frame, `armed()` reads whatever was cached last: `true` at process start, otherwise the previous
  session's last value, not the local flag. (Once refreshed, a peer whose overlay has not arrived yet
  does read its local flag through `session_rule`; that may be what was meant.)
- Fix: "until the session's first frame refreshes it, `armed()` reads the last cached value (`true`
  at process start); a peer whose overlay has not arrived reads its local flag."

**R2 — style (wording).** Wounded and rescue → What the rescuer sees, `xrr_wounded_view_stop` bullet.
- Doc: "stops the clip and sound and removes the shake, after the clip has stopped (`allow_activation`
  refuses a device during a script anim). It shows the detector again only if …"
- Code (`sync/xrr_wounded_view.cpp` `xrr_wounded_view_stop`): the "after the clip stops" ordering
  belongs to the detector re-show, not to the shake removal. The zoom is not removed there; it eases
  out on its own.
- Fix: "stops the clip and sound and removes the shake; the zoom eases out by itself. Only then, since
  `allow_activation` refuses a device during a script anim, it shows the detector again if it hid it
  and the rescuer is alive …"

**R3 — error.** How the avatar applies state → Gestures, first paragraph (`PEER_ANIM` flags).
- Doc: "Flags (`player/xrr_peer_avatar.h`): bit 0 hand usage, bit 1 full body, bit 2 loop, `0x08`
  cancel, `0x10` …, `0x40` …, `0x80` (with `0x40`) the phased confirm."
- Code: the senders (`net/xrr_rpc_player_sync.cpp` `xrr_player_send_anim*`) set `0x01|0x02` on every
  non-cancel send, `0x04` on the loop variant, but nothing on the receiver reads bits 0–2:
  `CXrrPeerAvatar::play_use_anim` (`player/xrr_peer_avatar.cpp`) picks full body vs torso from the
  clip's `bone_or_part` and `0x10`, so "bit 1 full body" is set even for a torso overlay. The header
  named as the anchor documents only `0x08`, `0x10`, `0x40`; `0x40`/`0x80`/`0x08` as phased bits are
  `XRR_PEER_ANIM_*` in `player/xrr_phased_gesture.h`. (Inherited from the old guide, but the paragraph
  was edited, so it counts.)
- Fix: "Flags: `0x08` cancel, `0x10` a full-body clip played as a torso overlay
  (`player/xrr_peer_avatar.h`); `0x40` a phased edge and `0x80` its confirm (`XRR_PEER_ANIM_*`,
  `player/xrr_phased_gesture.h`). The senders also set `0x01|0x02` (and `0x04` for a loop), which no
  receiver reads; full body or torso comes from the clip's bone part."

**R4 — error (minor).** Phased gestures and the loot kneel, paragraph after the numbered receiver list.
- Doc: the local gesture "resets outside a session, when dead, or on a non-phased local gesture."
- Code: `xrr_local_full_body_motion` (`player/xrr_player_sync.cpp`) resets outside a session or when
  dead; the only other reset of `local_gesture` is `xrr_on_outfit_worn_changed` (the outfit overlay).
  A local use gesture (`xrr_on_actor_item_use`) does not reset it. `xrr_player_sync_reset` also clears
  it with the whole state.
- Fix: "… when dead, or when the outfit-change overlay starts."

**R5 — loss (question for the user).** The outfit change; Decisions that stand → Avatar.
- Doc: the own body plays the outfit overlay "solo too". The relaxed stance's solo effect is recorded
  as a deliberate exception to "vanilla unchanged when inactive"; the outfit overlay's is not.
- Code: `xrr_on_outfit_worn_changed` (`player/xrr_player_sync.cpp`, called from
  `CCustomOutfit::OnMoveToSlot` / `OnMoveToRuck`) has no session gate: a solo player's third-person
  body and shadow play `xrr_leer_outfit` on every outfit change from the ruck. The memory note
  (`project-outfit-change-gesture`) says the same ("in solo too"); no source records it as a decision.
- Fix: ask the user whether it is a deliberate exception like `xrr_relaxed`; if yes, add it to the
  relaxed-stance decision ("the relaxed stance and the outfit overlay are deliberately not
  session-gated"); if no, it is a known gap (the CLAUDE.md rule) and goes under Known gaps → Code.

**R6 — error (minor).** The player's record → Health and vitals, second paragraph.
- Doc: "`OnPeerConditionRestore` re-applies the blob at 1 s and 3 s, because of the same `reinit()`
  race."
- Code (`xrr_net_client.script` `OnPeerConditionRestore`): thirst, sleep and boosters are applied
  once (boosters survive `reinit()`, per its own comment); only satiety and radiation + wounds are
  re-applied at 1 s and 3 s.
- Fix: "re-applies satiety, radiation and wounds at 1 s and 3 s (the same `reinit()` race); thirst,
  sleep and boosters are applied once."

**R7 — cut.** Rank, reputation and money: "On the host" paragraph vs drift step 3.
- "On the host, `xrr_handle_peer_progress` … writes rank, reputation and money into PeerDb first, then
  forwards any drift not yet sent …, then sets the avatar's values and takes them as the new baseline"
  and step 3 "The host forwards any drift not yet sent, then writes the totals as the new baseline"
  say the same thing twice (code: `sync/xrr_peer_report.cpp` `xrr_handle_peer_progress`, matches both).
- Fix: step 3 → "**Peer:** its next `PEER_PROGRESS` reports the new totals (handled as above)."

