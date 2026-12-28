// Core Engine - small JSON DOM. Object keys keep insertion order so scene files diff cleanly.
#pragma once
#include "base/math.h"

namespace core {
class CORE_API Json {
public:
    enum class Type : u8 { Null, Bool, Number, String, Array, Object };
    Json() = default;
    Json(bool b) : m_type(Type::Bool), m_num(b) {}
    Json(f64 v) : m_type(Type::Number), m_num(v) {}
    Json(f32 v) : m_type(Type::Number), m_num(v), m_single(true) {}
    Json(i32 v) : m_type(Type::Number), m_num(v) {}
    Json(u32 v) : m_type(Type::Number), m_num(v) {}
    Json(i64 v) : m_type(Type::Number), m_num(f64(v)) {}
    Json(u64 v) : m_type(Type::Number), m_num(f64(v)) {}
    Json(const char* s) : m_type(Type::String), m_str(s) {}
    Json(string s) : m_type(Type::String), m_str(std::move(s)) {}
    Json(string_view s) : m_type(Type::String), m_str(s) {}
    Json(float2 v) : m_type(Type::Array), m_items{v.x, v.y} {}
    Json(float3 v) : m_type(Type::Array), m_items{v.x, v.y, v.z} {}
    Json(float4 v) : m_type(Type::Array), m_items{v.x, v.y, v.z, v.w} {}
    Json(quat v) : m_type(Type::Array), m_items{v.x, v.y, v.z, v.w} {}
    static Json array() { Json j; j.m_type = Type::Array; return j; }
    static Json object() { Json j; j.m_type = Type::Object; return j; }

    Type type() const { return m_type; }
    bool isNull() const { return m_type == Type::Null; }
    bool isObject() const { return m_type == Type::Object; }
    bool isArray() const { return m_type == Type::Array; }
    bool isString() const { return m_type == Type::String; }
    bool isNumber() const { return m_type == Type::Number; }

    f64 number(f64 d = 0) const { return m_type == Type::Number || m_type == Type::Bool ? m_num : d; }
    f32 f(f32 d = 0) const { return f32(number(d)); }
    i32 i(i32 d = 0) const { return i32(number(d)); }
    u32 u(u32 d = 0) const { return u32(number(d)); }
    bool b(bool d = false) const { return m_type == Type::Bool || m_type == Type::Number ? m_num != 0 : d; }
    const string& str() const { return m_str; }
    string str(string_view d) const { return m_type == Type::String ? m_str : string(d); }
    float2 f2(float2 d = {}) const { return m_items.size() >= 2 ? float2(m_items[0].f(), m_items[1].f()) : d; }
    float3 f3(float3 d = {}) const { return m_items.size() >= 3 ? float3(m_items[0].f(), m_items[1].f(), m_items[2].f()) : isNumber() ? float3(f()) : d; }
    float4 f4(float4 d = {}) const { return m_items.size() >= 4 ? float4(m_items[0].f(), m_items[1].f(), m_items[2].f(), m_items[3].f()) : m_items.size() == 3 ? float4(f3(), d.w) : d; }

    size_t size() const { return m_items.size(); }
    const vector<Json>& items() const { return m_items; }
    vector<Json>& items() { return m_items; }
    const vector<string>& keys() const { return m_keys; }
    const Json& operator[](size_t i) const { return i < m_items.size() ? m_items[i] : null(); }
    const Json& operator[](int i) const { return (*this)[size_t(i)]; }
    const Json& operator[](string_view key) const { const Json* j = find(key); return j ? *j : null(); }
    const Json& operator[](const char* key) const { return (*this)[string_view(key)]; }
    const Json* find(string_view key) const { for (size_t i = 0; i < m_keys.size(); i++) if (m_keys[i] == key) return &m_items[i]; return nullptr; }
    bool has(string_view key) const { return find(key) != nullptr; }
    Json& set(string_view key, Json v); // returns *this for chaining
    void remove(string_view key);
    void push(Json v) { m_type = Type::Array; m_items.push_back(std::move(v)); }

    string dump(bool pretty = true) const;
    string brief() const; // valid JSON on few lines: only the elements of the outer lists get their own line. For the command line
    static Json parse(string_view text, string* error = nullptr); // accepts // comments, trailing commas, and simple keys and words without quotes: {model: core:cube, on: true}
    static Json load(string_view path, string* error = nullptr);
    bool save(string_view path) const;
private:
    static const Json& null();
    void write(string& out, int indent, bool pretty) const;
    Type m_type = Type::Null; f64 m_num = 0; bool m_single = false;
    string m_str; vector<Json> m_items; vector<string> m_keys;
};
} // namespace core
