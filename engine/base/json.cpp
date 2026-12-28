#include "base/json.h"
#include "base/file.h"
#include <charconv>

namespace core {
const Json& Json::null() { static const Json n; return n; }
Json& Json::set(string_view key, Json v) {
    m_type = Type::Object;
    for (size_t i = 0; i < m_keys.size(); i++) if (m_keys[i] == key) { m_items[i] = std::move(v); return *this; }
    m_keys.emplace_back(key); m_items.push_back(std::move(v));
    return *this;
}
void Json::remove(string_view key) { for (size_t i = 0; i < m_keys.size(); i++) if (m_keys[i] == key) { m_keys.erase(m_keys.begin() + i); m_items.erase(m_items.begin() + i); return; } }

static void writeString(string& o, const string& s) {
    o += '"';
    for (char c : s) switch (c) {
        case '"': o += "\\\""; break; case '\\': o += "\\\\"; break; case '\n': o += "\\n"; break; case '\r': o += "\\r"; break; case '\t': o += "\\t"; break;
        default: if (u8(c) < 0x20) o += format("\\u%04x", u8(c)); else o += c;
    }
    o += '"';
}
void Json::write(string& o, int ind, bool pretty) const {
    auto nl = [&](int n) { if (pretty) { o += '\n'; o.append(size_t(n) * 2, ' '); } };
    switch (m_type) {
    case Type::Null: o += "null"; break;
    case Type::Bool: o += m_num != 0 ? "true" : "false"; break;
    case Type::Number: {
        char b[40]; std::to_chars_result r;
        if (!std::isfinite(m_num)) { o += "0"; break; }
        if (m_num == std::floor(m_num) && std::fabs(m_num) < 1e15) r = std::to_chars(b, b + 40, i64(m_num));
        else r = m_single ? std::to_chars(b, b + 40, f32(m_num)) : std::to_chars(b, b + 40, m_num);
        o.append(b, r.ptr); break;
    }
    case Type::String: writeString(o, m_str); break;
    case Type::Array: {
        bool flat = true; for (auto& i : m_items) if (i.m_type >= Type::Array) flat = false;
        o += '[';
        for (size_t i = 0; i < m_items.size(); i++) { if (i) o += pretty && flat ? ", " : ","; if (!flat) nl(ind + 1); m_items[i].write(o, ind + 1, pretty); }
        if (!flat && !m_items.empty()) nl(ind);
        o += ']'; break;
    }
    case Type::Object:
        o += '{';
        for (size_t i = 0; i < m_items.size(); i++) { if (i) o += ','; nl(ind + 1); writeString(o, m_keys[i]); o += pretty ? ": " : ":"; m_items[i].write(o, ind + 1, pretty); }
        if (!m_items.empty()) nl(ind);
        o += '}'; break;
    }
}
string Json::brief() const {
    if (m_type != Type::Object) return dump(false) + "\n"; string s = "{"; bool first = true;
    for (size_t i = 0; i < m_keys.size(); i++) {
        const Json& v = m_items[i]; if (!first) s += ", "; first = false; writeString(s, m_keys[i]); s += ": "; bool lines = v.m_type == Type::Array && v.m_items.size() > 1 && v.m_items[0].m_type >= Type::Array;
        if (!lines) { v.write(s, 0, false); continue; } s += '['; for (size_t k = 0; k < v.m_items.size(); k++) { s += k ? ",\n" : "\n"; v.m_items[k].write(s, 0, false); } s += "]";
    }
    return s + "}\n";
}
string Json::dump(bool pretty) const { string s; write(s, 0, pretty); if (pretty) s += '\n'; return s; }

namespace {
struct Parser {
    const char *p, *e, *start; string err; int depth = 0;
    void ws() { for (;;) { while (p < e && (*p == ' ' || *p == '\n' || *p == '\r' || *p == '\t')) p++; if (p + 1 < e && p[0] == '/' && p[1] == '/') { while (p < e && *p != '\n') p++; continue; } return; } }
    bool fail(const char* m) { if (err.empty()) { int line = 1; for (const char* c = start; c < p && c < e; c++) line += *c == '\n'; err = format("line %d: %s", line, m); } return false; }
    static void utf8(string& s, u32 c) {
        if (c < 0x80) s += char(c); else if (c < 0x800) { s += char(0xC0 | c >> 6); s += char(0x80 | (c & 63)); }
        else if (c < 0x10000) { s += char(0xE0 | c >> 12); s += char(0x80 | (c >> 6 & 63)); s += char(0x80 | (c & 63)); }
        else { s += char(0xF0 | c >> 18); s += char(0x80 | (c >> 12 & 63)); s += char(0x80 | (c >> 6 & 63)); s += char(0x80 | (c & 63)); }
    }
    bool hex4(u32& v) { if (e - p < 4) return fail("bad \\u escape"); v = 0; auto r = std::from_chars(p, p + 4, v, 16); if (r.ptr != p + 4) return fail("bad \\u escape"); p += 4; return true; }
    bool str(string& s) {
        p++;
        while (p < e && *p != '"') {
            if (*p != '\\') { s += *p++; continue; }
            if (++p >= e) break;
            char c = *p++;
            switch (c) {
            case 'n': s += '\n'; break; case 't': s += '\t'; break; case 'r': s += '\r'; break; case 'b': s += '\b'; break; case 'f': s += '\f'; break;
            case 'u': { u32 v; if (!hex4(v)) return false; if (v >= 0xD800 && v < 0xDC00 && e - p > 6 && p[0] == '\\' && p[1] == 'u') { p += 2; u32 lo; if (!hex4(lo)) return false; v = 0x10000 + ((v - 0xD800) << 10) + (lo - 0xDC00); } utf8(s, v); break; }
            default: s += c;
            }
        }
        if (p >= e) return fail("unterminated string");
        p++; return true;
    }
    bool value(Json& out) {
        ws(); if (p >= e) return fail("unexpected end");
        if (++depth > 200) return fail("nesting too deep");
        CORE_DEFER { depth--; };
        if (*p == '{') {
            p++; out = Json::object();
            for (;;) {
                ws(); if (p < e && *p == '}') { p++; return true; }
                string k; if (p < e && *p == '"') { if (!str(k)) return false; } else { while (p < e && (isalnum(u8(*p)) || *p == '_' || *p == '.')) k += *p++; if (k.empty()) return fail("expected key"); } // quotes are optional around simple names
                ws(); if (p >= e || *p != ':') return fail("expected ':'"); p++;
                Json v; if (!value(v)) return false; out.set(k, std::move(v));
                ws(); if (p < e && *p == ',') { p++; continue; }
                if (p < e && *p == '}') { p++; return true; }
                return fail("expected ',' or '}'");
            }
        }
        if (*p == '[') {
            p++; out = Json::array();
            for (;;) {
                ws(); if (p < e && *p == ']') { p++; return true; }
                Json v; if (!value(v)) return false; out.push(std::move(v));
                ws(); if (p < e && *p == ',') { p++; continue; }
                if (p < e && *p == ']') { p++; return true; }
                return fail("expected ',' or ']'");
            }
        }
        if (*p == '"') { string s; if (!str(s)) return false; out = Json(std::move(s)); return true; }
        if (isalpha(u8(*p)) || *p == '_') { string s; while (p < e && (isalnum(u8(*p)) || strchr("_./:*@+-", *p))) s += *p++; if (s == "true") out = true; else if (s == "false") out = false; else if (s == "null") out = Json(); else out = Json(std::move(s)); return true; } // also around simple words: core:cube, assets/a.png
        f64 v; auto r = std::from_chars(p, e, v);
        if (r.ptr == p) return fail("unexpected token");
        p = r.ptr; out = Json(v); return true;
    }
};
} // namespace
Json Json::parse(string_view t, string* error) {
    Parser ps{t.data(), t.data() + t.size(), t.data()};
    if (t.size() >= 3 && !memcmp(t.data(), "\xEF\xBB\xBF", 3)) ps.p += 3;
    Json j; bool ok = ps.value(j);
    if (ok) { ps.ws(); if (ps.p != ps.e) ok = ps.fail("trailing characters"); }
    if (!ok) { if (error) *error = ps.err; return Json(); }
    return j;
}
Json Json::load(string_view path, string* error) { string t; if (!fs::readText(path, t)) { if (error) *error = "cannot read " + string(path); return Json(); } return parse(t, error); }
bool Json::save(string_view path) const { return fs::writeText(path, dump()); }
} // namespace core
