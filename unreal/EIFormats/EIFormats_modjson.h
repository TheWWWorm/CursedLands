#pragma once
// A strict JSON reader and ModSchema.canonical for untrusted manifests, indexes
// and service answers: bounded depth, no duplicate keys, well-formed UTF-8.
#include <cmath>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace ei::modjson {
struct Value {
	enum class Type { Null, Bool, Number, String, Array, Object } type = Type::Null;
	bool boolean = false;
	double number = 0;
	std::string string;
	std::vector<Value> array;
	std::map<std::string, Value> object;
	std::vector<std::string> order;  // the object's keys as written
	bool isBool() const { return type == Type::Bool; }
	bool isNumber() const { return type == Type::Number; }
	bool isString() const { return type == Type::String; }
	bool isArray() const { return type == Type::Array; }
	bool isObject() const { return type == Type::Object; }
	bool isWhole() const { return isNumber() && std::isfinite(number) && number == std::floor(number); }
	const Value* get(const std::string& key) const {
		if (!isObject()) return nullptr;
		const auto it = object.find(key);
		return it == object.end() ? nullptr : &it->second;
	}
	bool has(const std::string& key) const { return get(key) != nullptr; }
	const Value* find(const std::string& key) const { return get(key); }
	static Value makeString(std::string s) { Value v; v.type = Type::String; v.string = std::move(s); return v; }
	static Value makeNumber(double n) { Value v; v.type = Type::Number; v.number = n; return v; }
	static Value makeBool(bool b) { Value v; v.type = Type::Bool; v.boolean = b; return v; }
	static Value makeArray() { Value v; v.type = Type::Array; return v; }
	static Value makeObject() { Value v; v.type = Type::Object; return v; }
};

// A Lua list may be empty (the same table as an empty dictionary).
inline Value strings(const std::vector<std::string>& items) {
	Value out = Value::makeArray();
	for (const auto& item : items) out.array.push_back(Value::makeString(item));
	return out;
}
inline bool stringList(Value& v, std::vector<std::string>& out, size_t limit, size_t length = 128) {
	if (v.isObject() && v.object.empty()) v = Value::makeArray();
	if (!v.isArray() || v.array.size() > limit) return false;
	out.clear();
	for (const auto& item : v.array) {
		if (!item.isString() || item.string.empty() || item.string.size() > length || item.string.find('\0') != std::string::npos) return false;
		out.push_back(item.string);
	}
	return true;
}

// False on any syntax error, excess depth, duplicate key or bad UTF-8.
bool parse(const std::string& text, Value& out, int maxDepth = 64);
// Keys sorted, whole numbers "1.0" as the remake's JSON.stringify(float).
std::string canonical(const Value& value);
// Pretty form for a written manifest.
std::string write(const Value& value);
}  // namespace ei::modjson
