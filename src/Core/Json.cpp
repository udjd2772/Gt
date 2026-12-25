#include "Core/Json.h"
#include <charconv>
#include <cmath>
#include <cstdio>

namespace sfim {

const Json& Json::operator[](const std::string& key) const {
    static const Json null;
    const auto it = members.find(key);
    return it == members.end() ? null : it->second;
}

static void writeString(const std::string& s, std::string& out) {
    out += '"';
    for (const unsigned char c : s) {
        if (c == '"' || c == '\\') { out += '\\'; out += static_cast<char>(c); }
        else if (c < 0x20) { char b[8]; std::snprintf(b, sizeof b, "\\u%04x", c); out += b; }
        else out += static_cast<char>(c);
    }
    out += '"';
}

void Json::write(std::string& out) const {
    switch (type) {
        case Type::Null: out += "null"; break;
        case Type::Bool: out += boolean ? "true" : "false"; break;
        case Type::Number: {
            char b[40];
            const auto r = std::to_chars(b, b + sizeof b, std::isfinite(number) ? number : 0.0,
                                         std::chars_format::general, 9);
            out.append(b, r.ptr);
            break;
        }
        case Type::String: writeString(text, out); break;
        case Type::Array:
            out += '[';
            for (size_t i = 0; i < items.size(); ++i) { if (i) out += ','; items[i].write(out); }
            out += ']';
            break;
        case Type::Object: {
            out += '{';
            bool first = true;
            for (const auto& [k, v] : members) {
                if (!first) out += ',';
                first = false;
                writeString(k, out); out += ':'; v.write(out);
            }
            out += '}';
            break;
        }
    }
}

std::string Json::dump() const { std::string s; write(s); return s; }

namespace {
struct Parser {
    const std::string& s;
    size_t i = 0;
    std::string error;
    int depth = 0;

    void skip() { while (i < s.size() && (s[i] == ' ' || s[i] == '\n' || s[i] == '\r' || s[i] == '\t')) ++i; }
    bool fail(const char* m) { if (error.empty()) error = std::string(m) + " at byte " + std::to_string(i); return false; }
    bool eat(char c) { skip(); if (i < s.size() && s[i] == c) { ++i; return true; } return false; }

    bool string(std::string& out) {
        if (!eat('"')) return fail("expected string");
        while (i < s.size()) {
            const char c = s[i++];
            if (c == '"') return true;
            if (c != '\\') { out += c; continue; }
            if (i >= s.size()) break;
            const char e = s[i++];
            switch (e) {
                case 'n': out += '\n'; break; case 't': out += '\t'; break;
                case 'r': out += '\r'; break; case 'b': out += '\b'; break; case 'f': out += '\f'; break;
                case 'u': {
                    unsigned cp = 0;
                    if (i + 4 > s.size() || std::from_chars(s.data() + i, s.data() + i + 4, cp, 16).ptr != s.data() + i + 4)
                        return fail("bad unicode escape");
                    i += 4;
                    if (cp < 0x80) out += static_cast<char>(cp);
                    else if (cp < 0x800) { out += static_cast<char>(0xC0 | (cp >> 6)); out += static_cast<char>(0x80 | (cp & 63)); }
                    else { out += static_cast<char>(0xE0 | (cp >> 12)); out += static_cast<char>(0x80 | ((cp >> 6) & 63)); out += static_cast<char>(0x80 | (cp & 63)); }
                    break;
                }
                default: out += e;
            }
        }
        return fail("unterminated string");
    }

    bool value(Json& out) {
        skip();
        if (i >= s.size()) return fail("unexpected end");
        if (++depth > 64) return fail("nesting too deep");
        const char c = s[i];
        bool ok = true;
        if (c == '{') {
            ++i; out = Json::object();
            if (!eat('}')) {
                do {
                    std::string k; Json v;
                    if (!string(k) || !(eat(':') || fail("expected ':'")) || !value(v)) return false;
                    out.set(k, std::move(v));
                } while (eat(','));
                ok = eat('}') || fail("expected '}'");
            }
        } else if (c == '[') {
            ++i; out = Json::array();
            if (!eat(']')) {
                do { Json v; if (!value(v)) return false; out.push(std::move(v)); } while (eat(','));
                ok = eat(']') || fail("expected ']'");
            }
        } else if (c == '"') {
            std::string t; ok = string(t); out = Json(std::move(t));
        } else if (s.compare(i, 4, "true") == 0) { i += 4; out = Json(true); }
        else if (s.compare(i, 5, "false") == 0) { i += 5; out = Json(false); }
        else if (s.compare(i, 4, "null") == 0) { i += 4; out = Json(); }
        else {
            double d = 0.0;
            const auto r = std::from_chars(s.data() + i, s.data() + s.size(), d);
            if (r.ec != std::errc() || !std::isfinite(d)) return fail("bad number");
            i = static_cast<size_t>(r.ptr - s.data()); out = Json(d);
        }
        --depth;
        return ok;
    }
};
} // namespace

bool Json::parse(const std::string& source, Json& out, std::string& error) {
    Parser p{source, 0, {}, 0};
    if (!p.value(out)) { error = p.error; return false; }
    p.skip();
    if (p.i != source.size()) { error = "trailing data"; return false; }
    return true;
}

} // namespace sfim
