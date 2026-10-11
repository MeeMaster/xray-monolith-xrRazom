#include "stdafx.h"
#include "xrr_host_clock.h"

static constexpr u32 WINDOW_MS = 1000;

void XrrHostClock::observe(u32 host_ms)
{
    // The least-delayed packet bounds the true offset.  A min over the last two
    // windows forgets a sample within 2 windows, so a latency rise or a host
    // pause re-anchors instead of pinning playback ahead of the data.
    const u32 now = Device.dwTimeGlobal;
    const s32 sample = xrr_ms_diff(now, host_ms);
    const u32 since = now - m_window_ms;
    if (!m_valid || since > 2 * WINDOW_MS)
    {
        m_prev_min = m_cur_min = sample;
        m_window_ms = now;
    }
    else if (since > WINDOW_MS)
    {
        m_prev_min = m_cur_min;
        m_cur_min = sample;
        m_window_ms = now;
    }
    else
        m_cur_min = std::min(m_cur_min, sample);

    m_offset = std::min(m_prev_min, m_cur_min);
    m_valid = true;
}

void XrrHostClock::reset()
{
    *this = XrrHostClock{};
}

XrrHostClock& xrr_host_clock()
{
    static XrrHostClock s_clock;
    return s_clock;
}
