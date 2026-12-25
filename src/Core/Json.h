#pragma once
#include <map>
#include <string>
#include <vector>

namespace sfim {

/** Small strict JSON value used for profiles and presets. Not for the audio thread. */
class Json {
public:
    enum class Type { Null, Bool, Number, String, Array, Object };
    Json() = default;
    Json(bool v) : type(Type::Bool), boolean(v) {}
    Json(double v) : type(Type::Number), number(v) {}
    Json(int v) : type(Type::Number), number(v) {}
    Json(const char* v) : type(Type::String), text(v) {}
    Json(std::string v) : type(Type::String), text(std::move(v)) {}
    static Json array() { Json j; j.type = Type::Array; return j; }
    static Json object() { Json j; j.type = Type::Object; return j; }

    Type getType() const { return type; }
    bool isObject() const { return type == Type::Object; }
    bool isArray() const { return type == Type::Array; }
    double num(double fallback = 0.0) const { return type == Type::Number ? number : fallback; }
    bool flag(bool fallback = false) const { return type == Type::Bool ? boolean : fallback; }
    std::string str(const std::string& fallback = {}) const { return type == Type::String ? text : fallback; }

    Json& set(const std::string& key, Json v) { type = Type::Object; members[key] = std::move(v); return *this; }
    void push(Json v) { type = Type::Array; items.push_back(std::move(v)); }
    const Json& operator[](const std::string& key) const;
    const std::vector<Json>& elements() const { return items; }

    std::string dump() const;
    /** Returns false and fills error on malformed input. */
    static bool parse(const std::string& source, Json& out, std::string& error);

private:
    void write(std::string& out) const;
    Type type = Type::Null;
    bool boolean = false;
    double number = 0.0;
    std::string text;
    std::vector<Json> items;
    std::map<std::string, Json> members;
};

} // namespace sfim
