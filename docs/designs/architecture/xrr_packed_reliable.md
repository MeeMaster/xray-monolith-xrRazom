# Compressed large reliable messages

Status: proposed. Nothing built. On hold until a GAMMA join is measured with `g_xrr_rpc_stats`;
the numbers below are vanilla.

The world cut (`WORLD_ROWS`, `sync/xrr_world_rows.cpp`) is the only payload xrRazom compresses. This
design adds one wrapper message, `PACKED`, that the reliable send path applies to any payload above a
size threshold. The receiver unwraps it before anything reads the type byte. One slot covers every
current and future large message, and no handler or writer changes.

## Why: where the join's bytes go

Host `RPC-out` for one join plus about 15 s of play (vanilla Anomaly, the scripted-test fixture save):

| Message | Count | Bytes | Per message |
|---|---|---|---|
| `WORLD_ROWS` | 23 | 1,362,719 | already packed: 5.2 MB raw → 1.36 MB, 3.83×, rtc |
| `ALIFE_ONLINE_BULK` | 3 | 173,097 | ~58 KB |
| `WORLD_CREATE` | 1 | 29,013 | 29 KB |
| `PLAYER_INVENTORY` (peer → host) | 1 | 27,910 | 28 KB |
| `JOIN_ENCYCLOPEDIA` | 1 | 7,761 | 7.7 KB |
| `RANKING_RESPONSE` | 1 | 7,373 | 7.4 KB |
| `COMMUNITY_RELATIONS` | 1 | 4,099 | 4.1 KB |
| `JOIN_INFO_PORTIONS` | 16 | 13,685 | < 1 KB |
| `ITEM_INTENT` | 1304 | 38,115 | ~29 B |
| `ALIFE_NPC_STATE_BULK`, `PLAYER_STATE` | ~80 per 5 s each | — | ~110 B, ~75 B |

The messages above 4 KB carry about 250 KB per join. At the rows ratio they would shrink to about
70 KB, saving roughly 180 KB. That is about 45 ms at `XRR_NET_SEND_RATE_MAX` (4 MB/s) and up to 0.7 s
at `XRR_NET_SEND_RATE_MIN` (256 KB/s). The second gain is shorter head-of-line blocking: every
reliable message shares one ordered stream
([xrr_gns_lane_separation.md](xrr_gns_lane_separation.md)), so a smaller bulk delays the messages
queued behind it less.

Out of scope:
- **Unreliable messages.** LZO finds repeats within one buffer. A ~100 B delta-encoded entry has
  almost none, and unreliable delivery rules out a dictionary shared across packets. `AiStateMask`
  delta encoding is already the compression for that stream.
- **`ITEM_INTENT`.** Its cost is 1304 separate messages, not their size. Batching is a separate
  question.
- **The world cut.** It keeps its own codec and chunking. The await step pulls its chunks from the
  queue before the game VM exists (`take_boot_cut`), and `g_xrr_rows_drop_chunk` tests a lost chunk.
  Neither concern applies to a single message.

## Wire format

One row in `net/xrr_msg_table.h`, in the session section, `jf=0`:

```
PACKED: u8 inner_type, u8 codec (XrrRowsCodec), u32 raw_len, LZO bytes
```

`jf` stays 0 because nothing outside the unwrap step ever sees a `PACKED` type byte (see Receiving).
A new row changes the table fingerprint, which already rejects a mismatched peer at `HELLO`. No
existing payload changes, so `XRR_PROTOCOL_VERSION` stays as it is.

The codec byte reuses `XrrRowsCodec` (move it out of `xrr_world_rows.h` into a small shared header,
`core/xrr_codec.h`). The wrapper always sends `XRR_ROWS_RTC` (LZO1X-1). `rtc9` is 30 times slower to
encode, and its dictionary file (`mp\lzo-dict.bin`) is not covered by the config fingerprint.

## Sending

The wrap happens in `XrrRpcDispatcher` (`net/xrr_net_rpc.cpp`), in one function that replaces
`make_packet` on the reliable paths, `send_reliable` and `broadcast_reliable`. Every reliable writer
reaches one of the two, including the peer's `XrrLink::send_to_host`. `broadcast_reliable` compresses
once for the whole fan-out, as it already builds one packet.

It wraps when all of the following hold, and otherwise sends the plain packet:
1. `payload.size() >= XRR_PACK_MIN_BYTES`, a constant of 4 KB. Below that the saving is a packet or
   two, and the message already fits a few MTUs.
2. The type is not one that crosses before the table is agreed. `HELLO` is matched by its raw first
   byte before the fingerprint check (`pull_inbound_messages`). `HELLO_MODS_DIFF` goes to a peer whose
   table may differ, and `xrr_peer_msg_handled_inline` reads its first byte before enqueue. A config
   manifest can exceed 4 KB, so the size test alone does not keep it plain.
3. The type is not `WORLD_ROWS`. Its chunks are LZO output already, and compressing them again would
   cost about 0.1 ms each to be rejected by rule 4.
4. The result is smaller: `6 + packed < payload.size()`. This rule also keeps a payload near
   `XRR_ONLINE_ENTRY_MAX_BYTES` (480 KB) under GNS's 512 KB message limit, since LZO's worst case is
   larger than its input.

Unreliable sends never wrap.

**RPC stats.** `send_reliable_pkt` records the inner type with the bytes actually sent. The
`RPC-out` line keeps naming `AL_ONL_BULK`, not `PACKED`, and its byte column becomes wire bytes. A
`PACKED` row in the same line records the raw total, so the ratio stays visible.

**Relays bypass it.** `relay_raw_reliable_except` and `relay_player_state_to_all_except`
(`net/xrr_net_manager.cpp`) forward the received packet through `XrrLink::send_raw`. That packet was
already unwrapped at enqueue, so a large relayed message goes out plain. Today no relayed type crosses
4 KB. If one does, the relays should build their packet through the wrap function. Stage 1 of
[xrr_declared_message_semantics.md](xrr_declared_message_semantics.md) moves the byte-copy relays into
one dispatcher path, which is then the single place to apply the wrap.

## Receiving

The unwrap happens in `XrrRpcDispatcher::enqueue`, before the message enters the queue. The stored
`XrrRawMessage::data` becomes `[inner_type][raw payload]`, as if the message had been sent plain;
`recv_ms` and `seq` are unchanged. `enqueue` is where `data[0]` first matters, for the join-flow flag.
Every later reader then sees the inner type with no change: `peek_boot_message`, `take_boot_cut`, the
`LOAD_LEVEL` watermark and `is_world_family`, the `is_actor_state_msg` hold, `PLAYER_STATE`
coalescing, `ALIFE_NPC_STATE_BULK` thinning, `purge_type`, inbound RPC stats, and `dispatch_typed`.

`enqueue` drops a `PACKED` message, with a `![xrRazom][RPC]` log line naming the sender connection,
when any of these holds:
- `inner_type` is not a table row, or is `PACKED`, `HELLO`, `HELLO_MODS_DIFF` or `WORLD_ROWS`;
- `codec` is not `XRR_ROWS_RTC`;
- `raw_len` is below `XRR_PACK_MIN_BYTES` or above `XRR_PACK_MAX_RAW_BYTES`. The host allocates this
  size on a peer's word (`PLAYER_INVENTORY` is peer → host), so it is checked before the allocation.
  The cap is GNS's own message limit (512 KB), not more: a payload must stay sendable plain. Relays,
  unreliable sends and a rejected wrap (rule 4) all send it unwrapped;
- the decoder fails or returns a length other than `raw_len`.

**The decoder must be the bounds-checked one.** `rtc_decompress` calls `lzo1x_decompress`, which does
not check its bounds, and its `VERIFY` is not evaluated in the shipping build
([build-configs.md](../../engine/build-configs.md)). The world cut makes this safe with a CRC over
chunks it assembled itself. A single GNS reliable message is already integrity-checked, so a CRC would
add nothing here; what the receiver needs is protection from a malformed payload.
`lzo1x_decompress_safe` is compiled into xrCore (`rt_lzo1x_d2.cpp`) but not exported. Add
`rtc_decompress_safe` beside `rtc_decompress` in `xrCore/rt_compressor.{h,cpp}`: a new
`XRCORE_API` function that returns 0 on any LZO error. No existing caller changes.

## Threads

Encoding, decoding and sending stay on the caller's thread. Moving any of them to a worker would gain
nothing and would put the wire order at risk:

- **Encoding is cheap.** The rows cut encodes 5.2 MB in 11 ms, about 2 ms per MB. A 58 KB
  `ALIFE_ONLINE_BULK` costs about 0.1 ms, and the whole join's wrapped payloads under 1 ms.
- **Sending is already off the main thread.** `SendMessageToConnection` copies the packet into GNS's
  queue and returns; fragmentation, encryption, pacing and retransmits run inside GNS. The rows cut
  queues 1.35 MB in 2 ms (`cut -> peer … queued in 2 ms`).
- **Decoding is cheap.** The peer decodes the 5.2 MB cut in 4 ms. The host decodes only peer → host
  payloads, of which `PLAYER_INVENTORY` (28 KB) is the largest.
- **An asynchronous send reorders the stream.** Reliable messages on a connection arrive in the order
  they were sent. The join depends on that order: `WORLD_ROWS` before `WORLD_CREATE`, the bulks before
  `JOIN_PRE_COMPLETE`, and the `LOAD_LEVEL` watermark. A worker that sends later would let messages
  queued after it overtake it. Keeping the order would mean sending every reliable message on that
  connection through the worker.
- **The expensive step cannot move.** The host's join cost is serialization: 39 ms for the rows cut,
  plus the bulk builders. `Spawn_Write` enters Lua through `STATE_Write` and reads the a-life
  registry, which the a-life tick writes on `GameThread`
  ([threads-timing.md](../../engine/threads-timing.md#xrrazom-code-on-worker-threads)).

For later reference: `rtc_wrkmem` and `rtc9_wrkmem` are `__declspec(thread)`, so `rtc_*` may be
called from any thread. `rtc9_initialize`'s lazy dictionary load is not thread-safe.

## Changes

1. `xrCore/rt_compressor.{h,cpp}`: `rtc_decompress_safe`.
2. `core/xrr_codec.h`: `XrrRowsCodec`, moved out of `sync/xrr_world_rows.h`.
3. `net/xrr_msg_table.h`: the `PACKED` row.
4. `net/xrr_net_rpc.cpp`: the wrap on the reliable send paths, the unwrap and its checks in
   `enqueue`, the stats attribution.
5. `docs/engine/networking.md`, Sending and the inbound queue: the wrap and where it unwraps.

## Checks

- A scripted join (`test.ps1`) with `g_xrr_rpc_stats` on: `RPC-out` shows the wire bytes for
  `AL_ONL_BULK`, `WORLD_CREATE` and `PL_INV`, plus a `PACKED` raw total. The tests still pass.
- A config-mismatched peer still gets a readable `HELLO_MODS_DIFF`.
- A join from the GAMMA save, where the bulks are larger.
- A hand-built `PACKED` with `raw_len` past the cap, and one with corrupt LZO bytes, are both dropped
  with a log line, and the session continues.
