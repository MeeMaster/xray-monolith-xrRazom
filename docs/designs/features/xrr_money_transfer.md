# Money transfer between players

Send part of your money to another connected player from the inventory screen.
No range gate (money is digital by lore); same-level only in practice because
the co-op keeps every player on the host's level.

## Model

Money authority is per-machine: each player's balance lives only on their own
install (`CInventoryOwner::m_money` on the actor); the host's `PeerData.money`
is a periodically refreshed copy (PLAYER_STATE / PLAYER_INVENTORY) used for
saves and self-corrects after a transfer. A transfer is therefore
**sender-authoritative**: clamp to own balance, deduct locally, send; the host
relays (or credits its own actor) and **refunds** when the target is gone.
No request/echo round-trip — the only cross-machine race is "target left
between confirm and host receipt", and the refund leg covers exactly that.

The host does NOT validate the sender's balance: its copy is stale by design,
and the sender's machine is already the authority (a cheating peer can mint
money locally regardless).

## Wire

`MONEY_TRANSFER = 0xAC`, reliable. Payload:

```
u8  kind          0 = transfer, 1 = refund (XRR_MONEY_SEND / XRR_MONEY_REFUND)
u64 sender_netid  0 when the host is the sender
u64 target_netid  host sentinel: 0 or the host's snetid
str sender_nick   for the recipient's notification
u32 amount
```

Routing (PEER_PUSH pattern): peer → host; host credits own actor when the
target is itself, else relays unchanged to the target's connection; when the
target netid is no longer in the peer registry the host sends `kind=refund`
back **on the sender's own connection** (no lookup needed). Refund is terminal:
receiver credits the amount back, no further hops. Host-as-sender verifies the
target's connection *before* deducting, so it never needs a self-refund.
Protocol version bumped (69 → 70): an old install would silently drop 0xAC
*after* the sender deducted — money would evaporate.

## Sender path

`XrrPlayers():SendMoneyTransfer(netid_str, amount)` →
`XrrNetManager::send_money_transfer` clamps to the actor's balance (overdraft
sends everything), deducts and sends in one step, returns the amount actually
sent (0 = refused). Lua pre-clamps too (so the number always fits u32 before
luabind conversion) and refuses ≤ 0 / zero balance with a tip.

## UI (xrr_patch_inventory.script)

- Envelope button (generated atlas `ui\xrr_icons.dds`, source of truth
  `tools/gen_ui_icons.py` — normal + bright hover rows) attached to
  `player_dialog`, positioned at runtime just left of `player_money`, created
  lazily in a `UIInventory:Reset` wrap, shown only while a session is active.
  Missing anchors → skip silently, feature absent.
- Both money readouts refresh in place after a transfer: sender calls
  `UpdateCharacter()` on confirm, receiver/refund side does the same from the
  Lua notification handlers when the inventory is open (the Tronex UI only
  redraws money on open).
- Click → recipient dropdown via the existing `item_props`
  (`UICellProperties:Reset` is a generic popup list). All connected peers,
  no radius filter, nick via `GetPeerNicknameAt` (avatar-backed).
- Recipient click → amount dialog: our own `CUIMessageBoxEx` (own instance +
  own callbacks — the vanilla "mbr" box is wired to repair confirm) with the
  `msg_box_xrr_send_money` template (type `direct_ip` = caption + edit box +
  OK/Cancel; password/remember rows hidden via height=0). `message_text` node
  is mandatory — `CUIMessageBox::SetText` null-derefs without it; it carries
  "Send money to <nick>".
  `ui_numpad` was rejected: nil `Close` (no working close path), never closes
  on OK, `start()` singleton captures its first owner forever.
- Confirm → parse (`tonumber`, floor, reject <1), re-resolve the target in the
  registry (gone → tip, no send), clamp, send, tip the result.

## Notifications

`OnMoneyReceived(nick, amount)` / `OnMoneyRefunded(amount)` (xrr_net_client,
`send_tip_local` pattern); sender tip shown directly by the UI code.
Strings in text/eng|rus|ukr/ui_xrrazom.xml; amounts suffixed with
`xrr_currency.suffix()`.

## Guard mapping (feature rules)

1. Dropdown-click recipient — `item_props` list.
2. Overdraft ⇒ send ALL — clamp at confirm + again in C++.
3. Negative input impossible — `tonumber` parse rejects, wire is u32,
   C++ refuses 0.
4. Target disconnected while dialog open — confirm-time registry re-check;
   true race → host refund; host handler is registry-lookup-only (no entity
   derefs), so no crash surface.
