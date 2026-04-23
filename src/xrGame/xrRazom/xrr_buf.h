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
    void w_str (pcstr s) {
        u16 len = s ? static_cast<u16>(strlen(s)) : 0;
        w_u16(len);
        const auto* b = reinterpret_cast<const u8*>(s);
        buf.insert(buf.end(), b, b + len);
    }
    void w_raw (const void* data, u8 len) {
        const auto* b = reinterpret_cast<const u8*>(data);
        buf.insert(buf.end(), b, b + len);
    }
};

struct XrrStrView { const char* ptr; u16 len; };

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
    XrrStrView r_str() {
        u16 len = r_u16();
        if (!ok || p + len > end) { ok = false; return {"", 0}; }
        XrrStrView sv{ reinterpret_cast<const char*>(p), len };
        p += len;
        return sv;
    }
    void r_raw(void* dst, u8 len) {
        if (!ok || p + len > end) { ok = false; return; }
        memcpy(dst, p, len);
        p += len;
    }
    bool good() const { return ok && p <= end; }
};
