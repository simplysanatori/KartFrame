#include "mods_json.h"

#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace kf::modstool {

bool Json::Truthy() const {
    switch (type_) {
    case Type::Null: return false;
    case Type::Bool: return bool_;
    case Type::Number: return num_ != 0.0;
    case Type::String: return !str_.empty();
    case Type::Array: return !items_.empty();
    case Type::Object: return !members_.empty();
    }
    return false;
}

const Json* Json::Find(const std::string& key) const {
    if (type_ != Type::Object) return nullptr;
    for (const auto& [k, v] : members_) {
        if (k == key) return &v;
    }
    return nullptr;
}

const Json& Json::operator[](const std::string& key) const {
    static const Json kNull;
    const Json* v = Find(key);
    return v ? *v : kNull;
}

void Json::Set(const std::string& key, Json v) {
    if (type_ != Type::Object) {
        *this = Object();
    }
    for (auto& [k, old] : members_) {
        if (k == key) {
            old = std::move(v);
            return;
        }
    }
    members_.emplace_back(key, std::move(v));
}

void Json::Erase(const std::string& key) {
    for (auto it = members_.begin(); it != members_.end(); ++it) {
        if (it->first == key) {
            members_.erase(it);
            return;
        }
    }
}

std::string Json::Str(const std::string& key, const std::string& fallback) const {
    const Json* v = Find(key);
    return v && v->IsString() ? v->str_ : fallback;
}

std::string JsonQuote(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 2);
    out.push_back('"');
    for (const unsigned char c : s) {
        switch (c) {
        case '"': out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        case '\b': out += "\\b"; break;
        case '\f': out += "\\f"; break;
        default:
            if (c < 0x20 || c == 0x7f) {
                char buf[8];
                std::snprintf(buf, sizeof(buf), "\\u%04x", c);
                out += buf;
            } else {
                out.push_back(static_cast<char>(c));
            }
        }
    }
    out.push_back('"');
    return out;
}

void Json::DumpTo(std::string& out, int indent, int depth) const {
    const auto newline = [&](int d) {
        if (indent < 0) return;
        out.push_back('\n');
        out.append(static_cast<size_t>(indent * d), ' ');
    };
    switch (type_) {
    case Type::Null: out += "null"; break;
    case Type::Bool: out += bool_ ? "true" : "false"; break;
    case Type::Number:
        if (isInt_) {
            out += std::to_string(int_);
        } else if (std::isfinite(num_)) {
            char buf[32];
            std::snprintf(buf, sizeof(buf), "%.17g", num_);
            out += buf;
        } else {
            out += "null";
        }
        break;
    case Type::String: out += JsonQuote(str_); break;
    case Type::Array:
        out.push_back('[');
        for (size_t i = 0; i < items_.size(); ++i) {
            if (i) out.push_back(',');
            newline(depth + 1);
            items_[i].DumpTo(out, indent, depth + 1);
        }
        if (!items_.empty()) newline(depth);
        out.push_back(']');
        break;
    case Type::Object:
        out.push_back('{');
        for (size_t i = 0; i < members_.size(); ++i) {
            if (i) out.push_back(',');
            newline(depth + 1);
            out += JsonQuote(members_[i].first);
            out += indent < 0 ? ":" : ": ";
            members_[i].second.DumpTo(out, indent, depth + 1);
        }
        if (!members_.empty()) newline(depth);
        out.push_back('}');
        break;
    }
}

std::string Json::Dump(int indent) const {
    std::string out;
    DumpTo(out, indent, 0);
    return out;
}

namespace {

struct Parser {
    const std::string& s;
    size_t i = 0;
    std::string error;
    int depth = 0;

    void Ws() {
        while (i < s.size() && (s[i] == ' ' || s[i] == '\t' || s[i] == '\n' || s[i] == '\r')) ++i;
    }
    bool Fail(const char* what) {
        if (error.empty()) error = std::string(what) + " at " + std::to_string(i);
        return false;
    }
    static void PutUtf8(std::string& out, uint32_t cp) {
        if (cp < 0x80) {
            out.push_back(static_cast<char>(cp));
        } else if (cp < 0x800) {
            out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        } else if (cp < 0x10000) {
            out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        } else {
            out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        }
    }
    bool Hex4(uint32_t& v) {
        if (i + 4 > s.size()) return Fail("short \\u escape");
        v = 0;
        for (int k = 0; k < 4; ++k) {
            const char c = s[i++];
            v <<= 4;
            if (c >= '0' && c <= '9') v |= static_cast<uint32_t>(c - '0');
            else if (c >= 'a' && c <= 'f') v |= static_cast<uint32_t>(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') v |= static_cast<uint32_t>(c - 'A' + 10);
            else return Fail("bad \\u escape");
        }
        return true;
    }
    bool String(std::string& out) {
        ++i; // the opening quote
        while (i < s.size()) {
            const char c = s[i++];
            if (c == '"') return true;
            if (static_cast<unsigned char>(c) < 0x20) return Fail("control character in a string");
            if (c != '\\') {
                out.push_back(c);
                continue;
            }
            if (i >= s.size()) break;
            const char e = s[i++];
            switch (e) {
            case '"': out.push_back('"'); break;
            case '\\': out.push_back('\\'); break;
            case '/': out.push_back('/'); break;
            case 'b': out.push_back('\b'); break;
            case 'f': out.push_back('\f'); break;
            case 'n': out.push_back('\n'); break;
            case 'r': out.push_back('\r'); break;
            case 't': out.push_back('\t'); break;
            case 'u': {
                uint32_t cp = 0;
                if (!Hex4(cp)) return false;
                if (cp >= 0xD800 && cp < 0xDC00 && i + 1 < s.size() && s[i] == '\\' && s[i + 1] == 'u') {
                    i += 2;
                    uint32_t lo = 0;
                    if (!Hex4(lo)) return false;
                    if (lo >= 0xDC00 && lo < 0xE000) cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                    else cp = 0xFFFD;
                } else if (cp >= 0xD800 && cp < 0xE000) {
                    cp = 0xFFFD;
                }
                PutUtf8(out, cp);
                break;
            }
            default: return Fail("bad escape");
            }
        }
        return Fail("unterminated string");
    }
    bool Number(Json& out) {
        const size_t start = i;
        if (s[i] == '-') ++i;
        bool frac = false;
        while (i < s.size() && ((s[i] >= '0' && s[i] <= '9') || s[i] == '.' || s[i] == 'e' || s[i] == 'E' ||
                                s[i] == '+' || s[i] == '-')) {
            if (s[i] == '.' || s[i] == 'e' || s[i] == 'E') frac = true;
            ++i;
        }
        const std::string text = s.substr(start, i - start);
        if (text.empty() || text == "-") return Fail("bad number");
        char* end = nullptr;
        if (!frac) {
            errno = 0;
            const long long v = std::strtoll(text.c_str(), &end, 10);
            if (end && *end == '\0' && errno == 0) {
                out = Json(static_cast<int64_t>(v));
                return true;
            }
        }
        const double d = std::strtod(text.c_str(), &end);
        if (!end || *end != '\0') return Fail("bad number");
        out = Json(d);
        return true;
    }
    bool Literal(const char* word) {
        size_t n = 0;
        while (word[n]) ++n;
        if (s.compare(i, n, word) != 0) return Fail("bad literal");
        i += n;
        return true;
    }
    bool Value(Json& out) {
        if (++depth > 200) return Fail("nested too deep");
        Ws();
        if (i >= s.size()) return Fail("unexpected end");
        const char c = s[i];
        bool ok = true;
        if (c == '{') {
            ++i;
            out = Json::Object();
            Ws();
            if (i < s.size() && s[i] == '}') {
                ++i;
            } else {
                while (true) {
                    Ws();
                    if (i >= s.size() || s[i] != '"') { ok = Fail("expected a key"); break; }
                    std::string key;
                    if (!String(key)) { ok = false; break; }
                    Ws();
                    if (i >= s.size() || s[i] != ':') { ok = Fail("expected ':'"); break; }
                    ++i;
                    Json v;
                    if (!Value(v)) { ok = false; break; }
                    out.Set(key, std::move(v));
                    Ws();
                    if (i < s.size() && s[i] == ',') { ++i; continue; }
                    if (i < s.size() && s[i] == '}') { ++i; break; }
                    ok = Fail("expected ',' or '}'");
                    break;
                }
            }
        } else if (c == '[') {
            ++i;
            out = Json::Array();
            Ws();
            if (i < s.size() && s[i] == ']') {
                ++i;
            } else {
                while (true) {
                    Json v;
                    if (!Value(v)) { ok = false; break; }
                    out.Push(std::move(v));
                    Ws();
                    if (i < s.size() && s[i] == ',') { ++i; continue; }
                    if (i < s.size() && s[i] == ']') { ++i; break; }
                    ok = Fail("expected ',' or ']'");
                    break;
                }
            }
        } else if (c == '"') {
            std::string str;
            ok = String(str);
            if (ok) out = Json(std::move(str));
        } else if (c == 't') {
            ok = Literal("true");
            if (ok) out = Json(true);
        } else if (c == 'f') {
            ok = Literal("false");
            if (ok) out = Json(false);
        } else if (c == 'n') {
            ok = Literal("null");
            if (ok) out = Json();
        } else if (c == '-' || (c >= '0' && c <= '9')) {
            ok = Number(out);
        } else {
            ok = Fail("unexpected character");
        }
        --depth;
        return ok;
    }
};

} // namespace

bool Json::Parse(const std::string& text, Json& out, std::string* error) {
    Parser p{text};
    Json v;
    if (!p.Value(v)) {
        if (error) *error = p.error;
        return false;
    }
    p.Ws();
    if (p.i != text.size()) {
        if (error) *error = "trailing data at " + std::to_string(p.i);
        return false;
    }
    out = std::move(v);
    return true;
}

} // namespace kf::modstool
