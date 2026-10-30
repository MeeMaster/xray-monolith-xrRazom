# Package E: the user's answers (phase 2, 2026-10-30)

Asked in one batch before writing.

1. **Before-hit identity swap** (`call_with_player_identity` / `patch_before_hit_identity_swap`,
   `xrr_patch_common.script`): **tested in-game, works.** No †.
2. **IsStalker avatar sweep** (Class tests). Already recorded verified: PDA rankings board, peer
   mutant-kill gossip. The user confirmed as seen working: **faction-relation change on a peer kill
   with no double count (G1), stealth parity (G4), solo unchanged (G5).** Not confirmed:
   **kill-tracker name (G3) → †.**
3. **Deferred-queue A1** as it exists now (`xrr_defer_child_props`, `HOLDER_ONLINE_PROPS_DEADLINE_MS`):
   **† on its join-stall expiry clause.** A2/A3 stay verified.
4. **`xr_logic` "nil" save trap**: **drop the "~6 s" figure**; say "a few seconds after the actor's
   first update".

Lead decisions (not asked; stated in closeout_E):
- DLTX / ltx loading (modding-book O6) → `engine/ui-dxml-fonts.md`, beside "dxml and XML loading".
- `-overlaypath` / `-fsltx` (O10): not written into an engine doc; proposed for CLAUDE.md "Logs" in the
  close-out as an untried-in-co-op fact, no recommendation.
- The deferred-audit TRIM remainder is rewritten in place (`docs/audits/deferred_state_timer_audit_2026-08-29.md`);
  moving it under `designs/` is proposed in the close-out.
