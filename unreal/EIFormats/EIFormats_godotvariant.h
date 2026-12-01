#pragma once
// A pure decoder of Godot 4's binary Variant (core/io/marshalls.cpp) and of
// FileAccess.store_var's framing, for reading a Godot save as untrusted data.
// It builds a plain value tree and nothing else: no object is ever instantiated,
// an object reference stays a number. Every count is checked against the bytes
// left before anything is allocated, and depth and node totals are limited.
// Damage is reported as an error string in `Decoded`, never thrown.
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ei::godotvariant {
// Godot's Variant::Type numbers (4.x).
enum class Type : uint8_t {
	Nil = 0, Bool, Int, Float, String, Vector2, Vector2i, Rect2, Rect2i, Vector3, Vector3i, Transform2D,
	Vector4, Vector4i, Plane, Quaternion, Aabb, Basis, Transform3D, Projection, Color, StringName, NodePath,
	Rid, Object, Callable, Signal, Dictionary, Array, PackedByte, PackedInt32, PackedInt64, PackedFloat32,
	PackedFloat64, PackedString, PackedVector2, PackedVector3, PackedColor, PackedVector4,
};

struct Value {
	Type type = Type::Nil;
	int64_t i = 0;              // Bool, Int, Rid, Object (the id alone)
	double f = 0.0;             // Float
	std::string s;              // String, StringName, NodePath (as written), Signal's name
	std::vector<double> nums;   // the components of a vector type
	std::vector<Value> items;   // Array and every packed array, one value an element
	std::vector<std::pair<Value, Value>> entries;  // Dictionary, in the file's order

	bool isNil() const { return type == Type::Nil; }
	bool isBool() const { return type == Type::Bool; }
	bool isNum() const { return type == Type::Int || type == Type::Float; }
	bool isString() const { return type == Type::String || type == Type::StringName; }
	bool isDict() const { return type == Type::Dictionary; }
	bool isList() const { return type == Type::Array || (type >= Type::PackedByte && type <= Type::PackedVector4); }
	bool isVector() const { return !nums.empty(); }

	double num(double fallback = 0.0) const;
	int64_t integer(int64_t fallback = 0) const;
	// Godot's bool(): numbers and booleans; anything else is the fallback.
	bool flag(bool fallback = false) const;
	const std::string& text() const;  // "" unless a string type
	// A dictionary's value under a string key, or under a number whose decimal text is `key`; null if none.
	const Value* find(std::string_view key) const;
	const Value* find(int64_t key) const;
	const Value* at(size_t index) const;  // a list's element; null when out of range
	size_t size() const { return isDict() ? entries.size() : items.size(); }
	double component(size_t index, double fallback = 0.0) const;  // a vector's
};

struct Limits {
	size_t maxBytes = size_t(512) * 1024 * 1024;  // a file past this is refused unread
	size_t maxDepth = 96;                         // containers inside containers
	size_t maxNodes = size_t(48) * 1000 * 1000;   // values in all
	size_t maxInflated = size_t(1024) * 1024 * 1024;
};

struct Decoded {
	bool ok = false;
	Value value;
	std::string error;     // what was wrong, in English; for the record and the log
	size_t consumed = 0;
};

// One encoded Variant (var_to_bytes).
Decoded decode(const uint8_t* data, size_t size, const Limits& limits = {});
// A whole file: FileAccess.store_var's u32 length and Variant, after undoing
// FileAccess.open_compressed's "GCPF" container (FastLZ, Deflate and gzip; Zstd
// and Brotli are refused by name). An encrypted file ("GDEC") is refused.
Decoded decodeFile(const uint8_t* data, size_t size, const Limits& limits = {});
inline Decoded decodeFile(const std::vector<uint8_t>& bytes, const Limits& limits = {}) { return decodeFile(bytes.data(), bytes.size(), limits); }
}  // namespace ei::godotvariant
