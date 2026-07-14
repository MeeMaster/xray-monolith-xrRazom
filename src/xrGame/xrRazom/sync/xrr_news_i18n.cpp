#include "stdafx.h"
#include "xrr_news_i18n.h"
#include "../net/xrr_net_manager.h"
#include "../core/xrr_buf.h"
#include "string_table.h"
#include "InventoryOwner.h"  // TranslateName (name-key rebuild)
#include <algorithm>
#include <utility>
#include <string>
#include <unordered_map>

namespace
{
// ── Translation journal ──────────────────────────────────────────────────────
// Ring of the most recent (id → raw translated template) pairs. News text is
// decompiled synchronously with composition (xrr_queue_game_news runs inside
// the same give_game_news call stack), so the relevant entries are always
// near the head; the ring only needs to survive unrelated UI translations
// that happen in the same frame.

constexpr size_t JOURNAL_SIZE      = 512;
constexpr size_t MIN_FIXED_LEN     = 6;    // min anchored chars, placeholder templates
constexpr size_t MIN_PLAIN_LEN     = 3;    // min length, placeholder-FREE templates —
                                           // exact + word-boundary matches are safe
                                           // short ("Duty", "Loner" faction suffixes)
constexpr size_t MIN_ARG_REF_LEN   = 3;    // min length for arg → ref promotion
constexpr size_t MAX_PARTS         = 24;
constexpr size_t MAX_ARGS          = 12;
constexpr size_t MAX_ARG_SPAN      = 512;  // sanity cap on an extracted arg
constexpr size_t MAX_CANDIDATES    = 160;

struct JournalEntry
{
    shared_str id;
    shared_str value;
};

JournalEntry      s_journal[JOURNAL_SIZE];
size_t            s_journal_head = 0;   // next write slot
xrCriticalSection s_journal_lock;

// ── Name journal ─────────────────────────────────────────────────────────────
// translated display name → raw name key (string ID or "first:lname" pair).
// PERSISTENT, unlike the ring: NPC names translate at load time, long before
// any news composes. Bounded by NPC count; capped for safety.

constexpr size_t NAME_MAP_MAX      = 8192;
constexpr size_t MIN_NAME_LEN      = 4;    // min translated length for matching

std::unordered_map<std::string, std::string> s_name_map;
xrCriticalSection                            s_name_lock;

// ── Template tokenizing ──────────────────────────────────────────────────────
// chunks = n+1 fixed strings around n placeholders; names[i] = "" for %s
// (positional, _g.strformat) or the key for $key (utils_data.parse_string_keys).

struct TplTokens
{
    xr_vector<xr_string> chunks;
    xr_vector<xr_string> names;
    size_t fixed_len = 0;
};

bool is_key_char(unsigned char c)
{
    return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') ||
           (c >= 'a' && c <= 'z') || c == '_';
}

void tokenize_template(pcstr t, TplTokens& out)
{
    xr_string fixed;
    const char* p = t;
    while (*p)
    {
        if (p[0] == '%' && p[1] == 's')
        {
            out.chunks.push_back(fixed);
            out.names.push_back(xr_string());
            fixed.clear();
            p += 2;
        }
        else if (p[0] == '$' && is_key_char(static_cast<unsigned char>(p[1])))
        {
            const char* q = p + 1;
            while (is_key_char(static_cast<unsigned char>(*q))) ++q;
            out.chunks.push_back(fixed);
            out.names.push_back(xr_string(p + 1, q));
            fixed.clear();
            p = q;
        }
        else
        {
            fixed += *p++;
        }
    }
    out.chunks.push_back(fixed);
    for (const auto& c : out.chunks)
        out.fixed_len += c.size();
}

// Word-boundary test so short templates can't match inside longer words
// ("Base" inside "Database"). Bytes >= 0x80 count as letters (cp1251).
bool is_wordish(unsigned char c)
{
    return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') ||
           (c >= 'a' && c <= 'z') || c >= 0x80;
}

bool boundary_ok(const xr_string& S, size_t mb, size_t me,
                 bool check_left, bool check_right)
{
    if (check_left && mb > 0 && mb < S.size() &&
        is_wordish(static_cast<unsigned char>(S[mb - 1])) &&
        is_wordish(static_cast<unsigned char>(S[mb])))
        return false;
    if (check_right && me < S.size() && me > 0 &&
        is_wordish(static_cast<unsigned char>(S[me])) &&
        is_wordish(static_cast<unsigned char>(S[me - 1])))
        return false;
    return true;
}

// ── Matching ─────────────────────────────────────────────────────────────────
// Match a tokenized template against S within [b, e). Fixed chunks must appear
// in order; the gaps between them are the extracted args. A leading/trailing
// placeholder captures up to the region boundary. Middle empty chunks
// (adjacent placeholders, "%s%s") are unmatchable — rejected at candidate prep.

struct MatchArg
{
    xr_string name;
    xr_string value;
};

bool match_template(const xr_string& S, size_t b, size_t e, const TplTokens& t,
                    size_t& mb, size_t& me, xr_vector<MatchArg>& args)
{
    const size_t n_chunks = t.chunks.size();
    size_t cur;

    if (!t.chunks[0].empty())
    {
        const size_t p0 = S.find(t.chunks[0], b);
        if (p0 == xr_string::npos || p0 + t.chunks[0].size() > e) return false;
        mb  = p0;
        cur = p0 + t.chunks[0].size();
    }
    else
    {
        // Leading placeholder: the first arg starts at the region boundary.
        mb  = b;
        cur = b;
    }

    for (size_t i = 1; i < n_chunks; ++i)
    {
        const xr_string& chunk = t.chunks[i];
        if (chunk.empty())
        {
            // Only legal as the last chunk (trailing placeholder).
            if (i + 1 != n_chunks) return false;
            if (e - cur > MAX_ARG_SPAN) return false;
            args.push_back({t.names[i - 1], S.substr(cur, e - cur)});
            me = e;
            return boundary_ok(S, mb, me, !t.chunks[0].empty(), false);
        }
        const size_t pi = S.find(chunk, cur);
        if (pi == xr_string::npos || pi + chunk.size() > e) return false;
        if (pi - cur > MAX_ARG_SPAN) return false;
        args.push_back({t.names[i - 1], S.substr(cur, pi - cur)});
        cur = pi + chunk.size();
    }

    me = cur;
    return boundary_ok(S, mb, me, !t.chunks[0].empty(), !t.chunks.back().empty());
}

struct Candidate
{
    shared_str id;
    shared_str value;
    TplTokens  tokens;
};

// Snapshot the journal (newest first, deduped by id) and prepare candidates.
void collect_candidates(xr_vector<Candidate>& out)
{
    xr_vector<JournalEntry> snap;
    snap.reserve(JOURNAL_SIZE);
    s_journal_lock.Enter();
    for (size_t k = 0; k < JOURNAL_SIZE; ++k)
    {
        const size_t idx = (s_journal_head + JOURNAL_SIZE - 1 - k) % JOURNAL_SIZE;
        if (!s_journal[idx].id.size()) continue;
        snap.push_back(s_journal[idx]);
    }
    s_journal_lock.Leave();

    out.reserve(snap.size() < MAX_CANDIDATES ? snap.size() : MAX_CANDIDATES);
    for (const auto& en : snap)
    {
        if (out.size() >= MAX_CANDIDATES) break;
        bool seen = false;
        for (const auto& c : out)
            if (c.id == en.id) { seen = true; break; }
        if (seen) continue;

        Candidate c;
        c.id    = en.id;
        c.value = en.value;
        tokenize_template(c.value.c_str(), c.tokens);
        const bool plain = c.tokens.names.empty();
        if (c.tokens.fixed_len < (plain ? MIN_PLAIN_LEN : MIN_FIXED_LEN)) continue;

        // Reject middle empty chunks (adjacent placeholders — ambiguous).
        bool bad = false;
        for (size_t i = 1; i + 1 < c.tokens.chunks.size(); ++i)
            if (c.tokens.chunks[i].empty()) { bad = true; break; }
        if (bad) continue;

        out.push_back(std::move(c));
    }

    // Placeholder-free templates first (exact, safest), then by anchored
    // length descending so long templates win over short ones.
    std::sort(out.begin(), out.end(), [](const Candidate& a, const Candidate& b) {
        const bool a_plain = a.tokens.names.empty();
        const bool b_plain = b.tokens.names.empty();
        if (a_plain != b_plain) return a_plain;
        return a.tokens.fixed_len > b.tokens.fixed_len;
    });
}

} // namespace

// ── Engine bridge ────────────────────────────────────────────────────────────

void xrr_note_translation(const shared_str& str_id, const shared_str& value)
{
    XrrNetManager* mgr = XrrNetManager::get();
    if (!mgr || !mgr->is_host() || !mgr->has_active_peers() || !mgr->news_broadcast())
        return;
    if (value.size() < MIN_PLAIN_LEN) return;
    if (value == str_id)  return;  // untranslated / self-mapping entry

    s_journal_lock.Enter();
    // Dedupe against the most recent few — UI code retranslates the same ids
    // in bursts and would otherwise churn the ring.
    bool dup = false;
    for (size_t k = 1; k <= 8; ++k)
    {
        const size_t idx = (s_journal_head + JOURNAL_SIZE - k) % JOURNAL_SIZE;
        if (s_journal[idx].id == str_id) { dup = true; break; }
    }
    if (!dup)
    {
        s_journal[s_journal_head] = {str_id, value};
        s_journal_head = (s_journal_head + 1) % JOURNAL_SIZE;
    }
    s_journal_lock.Leave();
}

void xrr_note_name_translation(const char* raw_key, const char* translated)
{
    // No peers-active gate: names translate at NPC LOAD — often before the
    // session starts — so the map must fill regardless. Cost is one bounded
    // insert per NPC name resolution; content is inert outside broadcasts.
    if (!XrrNetManager::get()) return;
    if (!raw_key || !translated || !*raw_key || !*translated) return;
    if (0 == std::strcmp(raw_key, translated)) return;  // untranslated (nicknames etc.)
    if (std::strlen(translated) < MIN_NAME_LEN) return;

    s_name_lock.Enter();
    if (s_name_map.size() < NAME_MAP_MAX || s_name_map.count(translated))
        s_name_map[translated] = raw_key;
    s_name_lock.Leave();
}

// ── Decompile (host) ─────────────────────────────────────────────────────────

namespace XrrNewsI18n
{

void decompile(pcstr s, xr_vector<XrrNewsPart>& out)
{
    out.clear();
    const xr_string S(s ? s : "");
    if (S.empty()) return;

    XrrNewsPart whole;
    whole.kind = 0;
    whole.text = S;
    out.push_back(whole);

    xr_vector<Candidate> cands;
    collect_candidates(cands);

    for (const auto& c : cands)
    {
        if (out.size() >= MAX_PARTS) break;
        for (size_t pi = 0; pi < out.size() && out.size() < MAX_PARTS; /*in body*/)
        {
            XrrNewsPart& p = out[pi];
            if (p.kind != 0 || p.text.empty()) { ++pi; continue; }

            size_t mb = 0, me = 0;
            xr_vector<MatchArg> margs;
            if (!match_template(p.text, 0, p.text.size(), c.tokens, mb, me, margs) ||
                me <= mb || margs.size() > MAX_ARGS)
            {
                ++pi;
                continue;
            }

            XrrNewsPart ref;
            ref.kind = 1;
            ref.id   = c.id.c_str();
            ref.text = p.text.substr(mb, me - mb);  // host span = total fallback
            for (auto& ma : margs)
            {
                XrrNewsArg a;
                a.kind = 0;
                a.name = ma.name;
                a.text = ma.value;
                ref.args.push_back(std::move(a));
            }

            const xr_string pre  = p.text.substr(0, mb);
            const xr_string post = p.text.substr(me);

            // Replace p with [pre][ref][post], dropping empty literals.
            xr_vector<XrrNewsPart> repl;
            if (!pre.empty())  { XrrNewsPart q; q.kind = 0; q.text = pre;  repl.push_back(std::move(q)); }
            repl.push_back(std::move(ref));
            if (!post.empty()) { XrrNewsPart q; q.kind = 0; q.text = post; repl.push_back(std::move(q)); }

            out.erase(out.begin() + pi);
            out.insert(out.begin() + pi, repl.begin(), repl.end());
            // Don't advance: the pre-literal at pi may contain another
            // occurrence; each match strictly shrinks literal spans, so this
            // terminates.
        }
    }

    // Name pass: split NPC display names (persistent journal) out of literal
    // parts as kind-2 refs. Runs after the template passes so string-table
    // refs win overlapping spans.
    xr_vector<std::pair<xr_string, xr_string>> names;  // translated → raw key
    s_name_lock.Enter();
    names.reserve(s_name_map.size());
    for (const auto& kv : s_name_map)
        names.push_back({xr_string(kv.first.c_str()), xr_string(kv.second.c_str())});
    s_name_lock.Leave();
    std::sort(names.begin(), names.end(),
              [](const auto& a, const auto& b) { return a.first.size() > b.first.size(); });

    for (const auto& nm : names)
    {
        if (out.size() >= MAX_PARTS) break;
        for (size_t pi = 0; pi < out.size() && out.size() < MAX_PARTS; /*in body*/)
        {
            XrrNewsPart& p = out[pi];
            if (p.kind != 0 || p.text.size() < nm.first.size()) { ++pi; continue; }

            const size_t mb = p.text.find(nm.first);
            const size_t me = (mb == xr_string::npos) ? 0 : mb + nm.first.size();
            if (mb == xr_string::npos || !boundary_ok(p.text, mb, me, true, true))
            {
                ++pi;
                continue;
            }

            XrrNewsPart ref;
            ref.kind = 2;
            ref.id   = nm.second;
            ref.text = p.text.substr(mb, me - mb);

            const xr_string pre  = p.text.substr(0, mb);
            const xr_string post = p.text.substr(me);

            xr_vector<XrrNewsPart> repl;
            if (!pre.empty())  { XrrNewsPart q; q.kind = 0; q.text = pre;  repl.push_back(std::move(q)); }
            repl.push_back(std::move(ref));
            if (!post.empty()) { XrrNewsPart q; q.kind = 0; q.text = post; repl.push_back(std::move(q)); }

            out.erase(out.begin() + pi);
            out.insert(out.begin() + pi, repl.begin(), repl.end());
            // Don't advance — same rationale as the template loop.
        }
    }

    // Final pass: promote template args that exactly equal a recent
    // translation (kind 1) or a recorded NPC display name (kind 2).
    for (auto& p : out)
    {
        if (p.kind != 1) continue;
        for (auto& a : p.args)
        {
            if (a.text.size() < MIN_ARG_REF_LEN) continue;
            for (const auto& c : cands)
            {
                if (a.text == c.value.c_str())
                {
                    a.kind = 1;
                    a.id   = c.id.c_str();
                    break;
                }
            }
            if (a.kind != 0) continue;
            for (const auto& nm : names)
            {
                if (a.text == nm.first)
                {
                    a.kind = 2;
                    a.id   = nm.second;
                    break;
                }
            }
        }
    }
}

// ── Rebuild (receiver) ───────────────────────────────────────────────────────

// TranslateName's pair path R_ASSERTs on the ':' item count — never feed it
// unvalidated wire data.
static bool name_key_safe(const xr_string& id)
{
    if (id.find(":lname_") == xr_string::npos) return true;  // plain translate path
    return std::count(id.begin(), id.end(), ':') == 1;
}

static xr_string translate_name_key(const xr_string& id, const xr_string& fallback)
{
    if (!id.empty() && name_key_safe(id))
    {
        xr_string v = TranslateName(id.c_str());
        if (!v.empty() && v != id)
            return v;
    }
    return fallback;
}

static xr_string rebuild_arg(const XrrNewsArg& a)
{
    if (a.kind == 1 && !a.id.empty())
    {
        STRING_VALUE v = CStringTable().translate(a.id.c_str());
        if (v.size() && 0 != xr_strcmp(v.c_str(), a.id.c_str()))
            return xr_string(v.c_str());
    }
    if (a.kind == 2)
        return translate_name_key(a.id, a.text);
    return a.text;
}

static bool rebuild_ref(const XrrNewsPart& p, xr_string& out)
{
    STRING_VALUE tpl = CStringTable().translate(p.id.c_str());
    if (!tpl.size() || 0 == xr_strcmp(tpl.c_str(), p.id.c_str()))
        return false;  // id unknown locally — use host span

    TplTokens t;
    tokenize_template(tpl.c_str(), t);

    xr_vector<u8> used(p.args.size(), 0);
    xr_string res;
    for (size_t i = 0; i < t.names.size(); ++i)
    {
        res += t.chunks[i];
        const XrrNewsArg* arg = nullptr;
        if (!t.names[i].empty())
        {
            // Named token: match by name (locales may reorder $keys).
            for (size_t k = 0; k < p.args.size(); ++k)
                if (!used[k] && p.args[k].name == t.names[i]) { arg = &p.args[k]; used[k] = true; break; }
        }
        else
        {
            // Positional %s: next unused positional arg.
            for (size_t k = 0; k < p.args.size(); ++k)
                if (!used[k] && p.args[k].name.empty()) { arg = &p.args[k]; used[k] = true; break; }
        }
        if (!arg)
            return false;  // local template expects more args than we carry
        res += rebuild_arg(*arg);
    }
    res += t.chunks.back();

    out = res;
    return true;
}

xr_string rebuild(const xr_vector<XrrNewsPart>& parts)
{
    xr_string out;
    for (const auto& p : parts)
    {
        if (p.kind == 1)
        {
            xr_string r;
            if (rebuild_ref(p, r)) { out += r; continue; }
        }
        else if (p.kind == 2)
        {
            out += translate_name_key(p.id, p.text);
            continue;
        }
        out += p.text;  // literal, or host-rendered fallback span
    }
    return out;
}

// ── Wire ─────────────────────────────────────────────────────────────────────

void write_parts(XrrWriter& w, const xr_vector<XrrNewsPart>& parts)
{
    // decompile() bounds its output well below these caps; the clamps guard
    // the u8 wire fields against any future caller that doesn't.
    const size_t n_parts = parts.size() < MAX_PARTS + 8 ? parts.size() : MAX_PARTS + 8;
    w.w_u8(static_cast<u8>(n_parts));
    for (size_t i = 0; i < n_parts; ++i)
    {
        const XrrNewsPart& p = parts[i];
        w.w_u8(p.kind);
        w.w_str(p.text.c_str());
        if (p.kind != 0)
            w.w_str(p.id.c_str());
        if (p.kind == 1)
        {
            const size_t n_args = p.args.size() < MAX_ARGS + 4 ? p.args.size() : MAX_ARGS + 4;
            w.w_u8(static_cast<u8>(n_args));
            for (size_t k = 0; k < n_args; ++k)
            {
                const XrrNewsArg& a = p.args[k];
                w.w_u8(a.kind);
                w.w_str(a.name.c_str());
                w.w_str(a.text.c_str());
                if (a.kind != 0)
                    w.w_str(a.id.c_str());
            }
        }
    }
}

bool read_parts(XrrReader& rd, xr_vector<XrrNewsPart>& out)
{
    out.clear();
    const u8 count = rd.r_u8();
    if (!rd.good() || count > MAX_PARTS + 8) return false;
    out.reserve(count);
    for (u8 i = 0; i < count; ++i)
    {
        XrrNewsPart p;
        p.kind = rd.r_u8();
        if (p.kind > 2) return false;  // framing depends on kind — reject unknown
        XrrStrView text = rd.r_str();
        p.text.assign(text.ptr, text.len);
        if (p.kind != 0)
        {
            XrrStrView id = rd.r_str();
            p.id.assign(id.ptr, id.len);
        }
        if (p.kind == 1)
        {
            const u8 argc = rd.r_u8();
            if (!rd.good() || argc > MAX_ARGS + 4) return false;
            p.args.reserve(argc);
            for (u8 k = 0; k < argc; ++k)
            {
                XrrNewsArg a;
                a.kind = rd.r_u8();
                if (a.kind > 2) return false;
                XrrStrView name = rd.r_str();
                XrrStrView val  = rd.r_str();
                a.name.assign(name.ptr, name.len);
                a.text.assign(val.ptr, val.len);
                if (a.kind != 0)
                {
                    XrrStrView aid = rd.r_str();
                    a.id.assign(aid.ptr, aid.len);
                }
                p.args.push_back(std::move(a));
            }
        }
        if (!rd.good()) return false;
        out.push_back(std::move(p));
    }
    return rd.good();
}

} // namespace XrrNewsI18n
