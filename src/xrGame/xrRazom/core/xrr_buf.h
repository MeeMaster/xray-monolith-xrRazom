#pragma once
#include <cstring>

// Minimal little-endian binary writer/reader for xrRazom wire messages.
// All message schemas are fixed — a general serializer adds no value here.

// A borrowed slice of wire string: what r_str hands back, pointing into the
// message buffer. Declared ahead of XrrWriter so the writer can take one.
struct XrrStrView { const char* ptr; u16 len; };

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
    // Same bytes as w_str, for a slice that is not NUL-terminated — a view read
    // off the wire, or a Lua string with its own length. This is what
    // pstor_write_lua_str does; it predates the view type and lives in sync/,
    // which is why core-side holders of a view had nothing to call.
    //
    // Guards the pointer for the same reason the pcstr overload does: these two
    // share a name, so they must share a null contract, or the one that happens
    // to be picked decides whether a NULL from an unset shared_str (see
    // xrr_wire_str below) is absorbed or memcpy'd from address zero.
    void w_str (const XrrStrView& s) {
        const u16 len = s.ptr ? s.len : u16(0);
        w_u16(len);
        const auto* b = reinterpret_cast<const u8*>(s.ptr);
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
    void w_vec3(const Fvector& v) { w_f32(v.x); w_f32(v.y); w_f32(v.z); }
    void w_quat(const Fquaternion& q) { w_f32(q.x); w_f32(q.y); w_f32(q.z); w_f32(q.w); }
    // A unit quaternion's components are bounded by construction, so the pose
    // streams quantise all four to a byte apiece.
    void w_quat_q8(const Fquaternion& q) {
        w_float_q8(q.x, -1.f, 1.f); w_float_q8(q.y, -1.f, 1.f);
        w_float_q8(q.z, -1.f, 1.f); w_float_q8(q.w, -1.f, 1.f);
    }
};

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

// pcstr → xr_string for wire records that hold their strings. shared_str::c_str()
// yields NULL when the value was never set — an NPC with no character name, a
// missing visual — which w_str() absorbs but std::string assignment does not.
inline xr_string xrr_wire_str(pcstr s) { return s ? xr_string(s) : xr_string(); }

// pcstr → XrrStrView for wire records whose string field is a borrowed view.
// Same NULL contract as w_str(pcstr), and the same length: this is what the
// writer would have computed anyway, hoisted so the record can carry it.
// The view borrows s — it must outlive the write that consumes it.
inline XrrStrView xrr_str_view(pcstr s)
{
    return XrrStrView{ s ? s : "", s ? static_cast<u16>(strlen(s)) : u16(0) };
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
    // Statements, not an initialiser list: the component reads must stay in
    // wire order, and only sequenced statements guarantee that.
    Fvector r_vec3() {
        Fvector v; v.x = r_f32(); v.y = r_f32(); v.z = r_f32(); return v;
    }
    Fquaternion r_quat() {
        Fquaternion q; q.x = r_f32(); q.y = r_f32(); q.z = r_f32(); q.w = r_f32(); return q;
    }
    Fquaternion r_quat_q8() {
        Fquaternion q;
        q.x = r_float_q8(-1.f, 1.f); q.y = r_float_q8(-1.f, 1.f);
        q.z = r_float_q8(-1.f, 1.f); q.w = r_float_q8(-1.f, 1.f);
        return q;
    }
    size_t remaining() const { return size_t(end - p); }
    bool good() const { return ok && p <= end; }
};
