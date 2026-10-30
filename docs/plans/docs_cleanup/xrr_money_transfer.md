# Ledger: docs/designs/features/xrr_money_transfer.md

Package I, target `docs/guides/item_sync.md` (new subsection "Money" under "Peer actions on items").
`PS` = `src/xrGame/xrRazom/net/xrr_rpc_player_sync.cpp`; `PI` = `xrRazom/gamedata/scripts/xrr_patch_inventory.script`.

## 1. Verdict

**FOLD → `guides/item_sync.md`**. Built as designed (the slot, the sender path, the host relay /
refund, the UI, the notifications). The guide has no money text at all. Short doc, short section:
model, wire, three host arms, the UI in two lines, decisions. One minor claim (where the host's copy of
a peer's money is refreshed) is stated wrongly by the doc (VB21).

## 2. Facts to fold — all **[missing]**

### Model
- A player's money lives on its own machine (`CInventoryOwner` money on the local actor); the transfer
  is **sender-authoritative**: clamp to own balance, deduct, send. The host does not validate the
  sender's balance (its copy is stale by design and a peer can mint money locally anyway).
- The host's copy of a peer's money is `PeerPlayerData::money`, refreshed by `PEER_PROGRESS`
  (`xrr_peer_progress_poll` → `send_peer_progress_report`, ~0.5 s poll, sent on change;
  `xrr_handle_peer_progress`, `sync/xrr_peer_report.cpp`) and by `PLAYER_INVENTORY`
  (`XrrPeerDb::store_inventory`, `player/xrr_peer_db.cpp`); saved in the sidecar. So a transfer's
  effect reaches the host's record at the next report.

### Wire: `MONEY_TRANSFER`
- Row in `net/xrr_msg_table.h` (join-flow 0, log `MONEY_XFER`); kind `XrrMoneyTransferKind`
  (`net/xrr_net_rpc.h`): `XRR_MONEY_SEND` 0, `XRR_MONEY_REFUND` 1. Payload `XrrMoneyWire` (`PS`):
  `u8 kind, u64 sender_netid (0 = host), u64 target_netid, str nick (sender's; empty on refund),
  u32 amount`. Dispatched in `PS`'s switch → `handle_money_transfer`.

### Sender (`xrr_player_send_money_transfer`, `PS`; Lua `XrrPlayers():SendMoneyTransfer(netid_str,
amount)`, `net/xrr_net_script.cpp`, netid as decimal string)
- Refuses with no session, zero amount, no actor or zero balance; clamps an overdraft to everything.
- Host sender: refuses send-to-self, checks the target is connected **before** deducting (the host has
  no refund leg), deducts, sends straight to the target's connection.
- Peer sender: deducts, sends to the host. Returns the amount sent (0 = refused).

### Host and receiver (`handle_money_transfer`, `PS`)
- `REFUND`: credit the local actor (`credit_local_actor_money`, clamped at `u32` max), Lua
  `OnMoneyRefunded(amount)`. Terminal.
- Host, target is the host (0 or its own snetid): credit, `OnMoneyReceived(nick, amount)`.
- Host, target a connected peer: relay unchanged to its connection.
- Host, target gone: `REFUND` back on the sender's own connection (no lookup).
- Peer receiver: credit, `OnMoneyReceived`.
- Lua handlers (`xrr_net_client.script`): refresh the inventory money readout if the inventory is open
  (`UpdateCharacter`; the Tronex inventory redraws money only on open), and a `news_manager.send_tip`
  with `st_xrr_money_received` / `st_xrr_money_refunded` and `xrr_currency.suffix()`.

### UI (`PI`)
- An envelope button created lazily in a `UIInventory:Reset` wrap (`xrr_EnsureMoneyUI`), placed left of
  `player_money`, shown only in a session; missing anchors disable it with one `printe`.
- Click → recipient list in `item_props` (`refresh_money_slots`: up to 8 avatars that have a live
  nickname, via `GetPeerCount` / `GetPeerNetidAt` / `GetPeerNicknameAt`) → amount box (own
  `CUIMessageBoxEx`, template `msg_box_xrr_send_money`; the vanilla `mbr` box's YES is wired to the
  repair confirm) → confirm: `floor(tonumber)`, reject < 1, re-check the target is still listed, clamp,
  send, tip (`st_xrr_money_sent` / `_none` / `_no_peers` / `_no_target`).

## 3. Decisions worth keeping

- **Sender-authoritative, no request/echo.** The only cross-machine race is "target left between
  confirm and host receipt", and the refund leg covers exactly that.
- **The host never validates the balance** (its copy is stale; a cheating peer can mint locally anyway).
- **The host as sender checks the target before deducting**, so it never needs a self-refund.
- **Own message box, not `ui_numpad`** (nil `Close`, never closes on OK, `start()` singleton captures its
  first owner). Optional; UI trivia — keep one clause or drop.
- **No range gate**: money is digital by lore.

## 4. Open items / known gaps

| Item | Code confirms open? | In-game status claimed | Home |
|---|---|---|---|
| The recipient list is avatar-backed: a connected peer whose avatar is not live locally is not offered (empty nickname skipped) | yes (`refresh_money_slots`) | — | one line in the section, or drop |
| A credit to a machine with no local actor is lost (`credit: no local actor — %u lost`) | yes (`credit_local_actor_money`) | — | known gaps (rare: a refund or receipt during a load) |
| No in-game run recorded | — | README † | ask user |

## 5. Contradictions (prefix VB)

- **VB21 host money copy.** Doc: "`PeerData.money` is a periodically refreshed copy (PLAYER_STATE /
  PLAYER_INVENTORY)". Code: refreshed by `PEER_PROGRESS` (rank/rep/money report, `sync/xrr_peer_report.cpp`)
  and `PLAYER_INVENTORY`; `PLAYER_STATE` carries no money. Settled by code.
- **VB22 slot / proto.** Doc: `MONEY_TRANSFER = 0xAC`, proto 69 → 70. Slots have no wire value now
  (`xrr_msg_table.h`); proto is current in `xrr_net_handshake.cpp`. Drop.
- **VB23 button visibility.** Doc: "shown only while a session is active". Code:
  `Show(XrrIsConnected() or XrrIsHost())`. Equivalent in practice; note only.

## 6. In-game test status

- README row: `implemented †`.
- Doc: no status line, no run recorded.
- No memory note mentions money transfer.
- **Questions for the user:** has a peer → peer, peer → host and host → peer transfer been done in-game
  (balances and tips right on both ends)? Has the refund ever been seen (target leaves mid-dialog)? If
  not, the section carries `†`.

## 7. Drop list

- Slot value, proto bump, the atlas/`tools/gen_ui_icons.py` note (asset trivia), the `message_text`
  null-deref note (UI trivia; could go to `engine/ui-dxml-fonts.md` if not already there — package E's
  call), the "guard mapping" list (each guard is in §2).

## 8. Code findings

(a) Wrong code comments: none found.

(b) Suspected defects: none.

## 9. Stale claims in other docs

- `docs/guides/item_sync.md` "Known gaps": "Peer trades never change the host trader's money" — a
  trader-money gap, unrelated to transfers; leave.
- If `engine/ui-dxml-fonts.md` lacks "`CUIMessageBox::SetText` null-derefs without a `message_text`
  node", package E may want it (not checked here).
