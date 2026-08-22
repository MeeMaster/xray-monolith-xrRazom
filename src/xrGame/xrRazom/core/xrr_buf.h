#pragma once
#include <cstring>

// Minimal little-endian binary writer/reader for xrRazom wire messages.
// All message schemas are fixed — a general serializer adds no value here.

struct XrrWriter
{
    xr_vector<u8> buf;

    void w_u8  (u8    v) { buf.push_back(v); }
    void w_bool(bool  v) { buf.push_back(v ? 1u : 0u); }
    void w_u16 (u16   v) { w_u8(u8(v)); w_u8(u8(v >> 8)); }
    void w_u32 (u32   v) { w_u16(u16(v)); w_u16(u16(v >> 16)); }
    void w_u64 (u64   v) { w_u32(u32(v)); w_u32(u32(v >> 32)); }
    void w_f32 (float v) { u32 bits; memcpy(&bits, &v, 4); w_u32(bits); }
    void w_f64 (double v) { u64 bits; memcpy(&bits, &v, 8); w_u64(bits); }
    void w_str (pcstr s) {
        u16 len = s ? static_cast<u16>(strlen(s)) : 0;
        w_u16(len);
        const auto* b = reinterpret_cast<const u8*>(s);
        buf.insert(buf.end(), b, b + len);
    }
    void w_raw (const void* data, u16 len) {
        const auto* b = reinterpret_cast<const u8*>(data);
        buf.insert(buf.end(), b, b + len);
    }
    void w_s32 (s32   v) { w_u32(static_cast<u32>(v)); }
    void w_i16 (s16   v) { w_u16(static_cast<u16>(v)); }
    void w_float_q8(float a, float mn, float mx) {
        float q = (a - mn) / (mx - mn);
        if (q < 0.f) q = 0.f; if (q > 1.f) q = 1.f;
        w_u8(static_cast<u8>(iFloor(q * 255.f + 0.5f)));
    }
    void w_float_q16(float a, float mn, float mx) {
        float q = (a - mn) / (mx - mn);
        if (q < 0.f) q = 0.f; if (q > 1.f) q = 1.f;
        w_u16(static_cast<u16>(iFloor(q * 65535.f + 0.5f)));
    }
};

struct XrrStrView { const char* ptr; u16 len; };

// Copy a wire string view into a fixed stack buffer, truncating to the buffer
// capacity and always NUL-terminating. Replaces the hand-rolled
// min(len, N-1) + memcpy + '\0' idiom in the RPC handlers.
template <size_t N>
inline void xrr_copy_strview(char (&dst)[N], const XrrStrView& sv)
{
    static_assert(N > 0, "destination buffer must have room for the NUL");
    const size_t n = sv.len < N - 1 ? sv.len : N - 1;
    std::memcpy(dst, sv.ptr, n);
    dst[n] = '\0';
}

struct XrrReader
{
    const u8* p;
    const u8* end;
    bool      ok = true;

    XrrReader(const u8* data, size_t size) : p(data), end(data + size) {}

    u8   r_u8()   { if (p >= end) { ok = false; return 0; } return *p++; }
    bool r_bool() { return r_u8() != 0; }
    u16  r_u16()  { u16 lo = r_u8(); u16 hi = r_u8(); return lo | u16(hi << 8); }
    u32  r_u32()  { u32 lo = r_u16(); return lo | (u32(r_u16()) << 16); }
    u64  r_u64()  { u64 lo = r_u32(); return lo | (u64(r_u32()) << 32); }
    float r_f32() { u32 bits = r_u32(); float v; memcpy(&v, &bits, 4); return v; }
    double r_f64() { u64 bits = r_u64(); double v; memcpy(&v, &bits, 8); return v; }
    XrrStrView r_str() {
        u16 len = r_u16();
        // Bound against the remaining size, never `p + len` — same reason as
        // r_str_raw below: pointer arithmetic past the buffer can wrap.
        if (!ok || len > size_t(end - p)) { ok = false; return {"", 0}; }
        XrrStrView sv{ reinterpret_cast<const char*>(p), len };
        p += len;
        return sv;
    }
    void r_raw(void* dst, u32 len) {
        if (!ok || len > size_t(end - p)) { ok = false; return; }
        memcpy(dst, p, len);
        p += len;
    }
    s32 r_s32() { return static_cast<s32>(r_u32()); }
    s16 r_i16() { return static_cast<s16>(r_u16()); }
    XrrStrView r_str_raw(u32 len) {
        // len is wire-controlled u32: `p + len` can wrap the pointer on Win32,
        // defeating the bound — compare against the remaining size instead.
        if (!ok || len > size_t(end - p)) { ok = false; return {"", 0}; }
        XrrStrView sv{ reinterpret_cast<const char*>(p), static_cast<u16>(len) };
        p += len;
        return sv;
    }
    float r_float_q8(float mn, float mx) {
        return mn + (r_u8() / 255.f) * (mx - mn);
    }
    float r_float_q16(float mn, float mx) {
        return mn + (r_u16() / 65535.f) * (mx - mn);
    }
    size_t remaining() const { return size_t(end - p); }
    bool good() const { return ok && p <= end; }
};
