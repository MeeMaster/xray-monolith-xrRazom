#pragma once
#include "../net/xrr_net_rpc.h"
#include "../core/xrr_buf.h"          // XrrWriter
#include "../ai/xrr_ai_broadcast.h"   // XRR_BULK_CHUNK_BYTES
#include <cstring>

// Chunked emitter for join-bulk messages whose wire shape is
// [count:u16][entries...] and whose receiver applies entries independently
// per message. Each flushed chunk is a complete, self-contained message, so
// no terminator chunk is needed (unlike world_objects, whose receiver
// reconciles on an explicit count==0 terminator).
//
// Usage:
//   JoinBulkChunker c(conn, XrrMsgType::JOIN_FOO);
//   for (entry : entries) { c.next_entry(); write entry into c.w; }
//   u32 total = c.finish();
//
// next_entry() flushes BEFORE the write when the buffer is near
// XRR_BULK_CHUNK_BYTES, so a single oversized entry still ships (as one large
// chunk) rather than overflowing a following one.
struct JoinBulkChunker
{
    XrrWriter w;

    JoinBulkChunker(HSteamNetConnection conn, XrrMsgType type)
        : m_conn(conn), m_type(type)
    {
        begin();
    }

    // Call before serializing each entry into w.
    void next_entry()
    {
        if (w.buf.size() > XRR_BULK_CHUNK_BYTES - 256)
            flush();
        ++m_count;
    }

    // Flush the trailing partial chunk; returns the total entry count.
    u32 finish()
    {
        if (m_count > 0)
            flush();
        return m_total;
    }

    u32 total()  const { return m_total; }
    u32 chunks() const { return m_chunks; }

private:
    void begin()
    {
        w.buf.clear();
        w.w_u16(0);   // count placeholder, patched in flush()
        m_count = 0;
    }

    void flush()
    {
        std::memcpy(w.buf.data(), &m_count, 2);
        XrrRpcDispatcher::send_reliable(m_conn, m_type, w.buf);
        m_total += m_count;
        ++m_chunks;
        begin();
    }

    HSteamNetConnection m_conn;
    XrrMsgType          m_type;
    u16                 m_count  = 0;
    u32                 m_total  = 0;
    u32                 m_chunks = 0;
};
