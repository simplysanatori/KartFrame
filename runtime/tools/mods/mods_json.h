#pragma once
// A small JSON reader and writer for the Mods helper: the catalogue, state.json and job.json. Nothing in
// the tree had one; this is all the helper needs (objects keep their order, numbers keep 64-bit sizes).

#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace kf::modstool {

class Json {
public:
    enum class Type { Null, Bool, Number, String, Array, Object };

    Json() = default;
    Json(std::nullptr_t) {}
    Json(bool b) : type_(Type::Bool), bool_(b) {}
    Json(int v) : Json(static_cast<int64_t>(v)) {}
    Json(int64_t v) : type_(Type::Number), num_(static_cast<double>(v)), int_(v), isInt_(true) {}
    Json(double v) : type_(Type::Number), num_(v), int_(static_cast<int64_t>(v)), isInt_(false) {}
    Json(const char* s) : type_(Type::String), str_(s) {}
    Json(std::string s) : type_(Type::String), str_(std::move(s)) {}

    static Json Array() { Json j; j.type_ = Type::Array; return j; }
    static Json Object() { Json j; j.type_ = Type::Object; return j; }

    Type type() const { return type_; }
    bool IsNull() const { return type_ == Type::Null; }
    bool IsBool() const { return type_ == Type::Bool; }
    bool IsNumber() const { return type_ == Type::Number; }
    bool IsString() const { return type_ == Type::String; }
    bool IsArray() const { return type_ == Type::Array; }
    bool IsObject() const { return type_ == Type::Object; }

    bool AsBool() const { return bool_; }
    int64_t AsInt() const { return isInt_ ? int_ : static_cast<int64_t>(num_); }
    double AsDouble() const { return num_; }
    const std::string& AsString() const { return str_; }

    /// Python's truthiness, which the catalogue rules were written against.
    bool Truthy() const;

    // Arrays
    const std::vector<Json>& Items() const { return items_; }
    void Push(Json v) { items_.push_back(std::move(v)); }

    // Objects (order kept; a second Set of a key replaces it in place)
    const std::vector<std::pair<std::string, Json>>& Members() const { return members_; }
    bool Has(const std::string& key) const { return Find(key) != nullptr; }
    const Json* Find(const std::string& key) const;
    /// The member, or null when it is missing or this is not an object.
    const Json& operator[](const std::string& key) const;
    void Set(const std::string& key, Json v);
    void Erase(const std::string& key);

    /// The string member, else fallback (also for a member of another type).
    std::string Str(const std::string& key, const std::string& fallback = {}) const;

    std::string Dump(int indent = -1) const;

    /// Parses text; false (and out untouched) when it is not JSON.
    static bool Parse(const std::string& text, Json& out, std::string* error = nullptr);

private:
    void DumpTo(std::string& out, int indent, int depth) const;

    Type type_ = Type::Null;
    bool bool_ = false;
    double num_ = 0.0;
    int64_t int_ = 0;
    bool isInt_ = false;
    std::string str_;
    std::vector<Json> items_;
    std::vector<std::pair<std::string, Json>> members_;
};

/// A JSON string literal ("..." with escapes); non-ASCII stays as it is. Also a TOML basic string.
std::string JsonQuote(const std::string& s);

} // namespace kf::modstool
