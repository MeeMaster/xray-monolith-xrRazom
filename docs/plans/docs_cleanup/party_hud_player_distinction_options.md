# Ledger: docs/designs/features/party_hud_player_distinction_options.md

Package U. **Verdict: STAY** (proposed, not built; status line already says so).

Evidence (read, `xrRazom/gamedata/scripts/xrr_peer_hud.script` and
`xrRazom/gamedata/configs/ui/ui_xrrazom_hud.xml`):
- A (accent border): no edge strips — the slot children built in the panel's init are the
  nameplate backing (`peer_list:nameplate_bg`), role dot + shadow, icon and name; no border statics.
- B (tinted slot background): no `SetTextureColor` on the slot background; the only tints are the
  role shadow (black), the role dot (faction colour) and the portrait icon (`icon_clr`, the wounded
  red tint).
- C (coloured nameplate bar): `nameplate_bg` is still `ui_xrr_solid` black at alpha 140 in
  `ui_xrrazom_hud.xml`.
- The player palette colour (`PLAYER_ROSTER`, `XrrPlayers():MyColor`) is not used by the party
  panel either; `xrr_coop_map_marks.md` §5 left the HUD out and pointed here.

`coop_ui.md` Known gaps already links this doc as "proposed, not built" — correct, keep the link. One
note for the doc if touched later: the player palette colour now exists and would be a natural
accent (instead of the fixed cyan the doc recommends); that is a design remark, not a contradiction.
