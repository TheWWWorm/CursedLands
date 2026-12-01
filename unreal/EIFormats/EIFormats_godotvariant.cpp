#include "EIFormats_godotvariant.h"

#include "EIFormats_codec.h"

#include <charconv>
#include <cstring>

namespace ei::godotvariant {
namespace {
constexpr uint32_t TypeMask = 0xff;
constexpr uint32_t Flag64 = 1u << 16;

uint32_t u32At(const uint8_t* p) { return uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24; }
uint64_t u64At(const uint8_t* p) { return uint64_t(u32At(p)) | uint64_t(u32At(p + 4)) << 32; }
double f32At(const uint8_t* p) { const uint32_t v = u32At(p); float f; std::memcpy(&f, &v, 4); return double(f); }
double f64At(const uint8_t* p) { const uint64_t v = u64At(p); double f; std::memcpy(&f, &v, 8); return f; }

class Reader {
public:
	Reader(const uint8_t* data, size_t size, const Limits& limits) : p_(data), left_(size), start_(data), limits_(limits) {}

	bool value(Value& out, size_t depth);
	size_t consumed() const { return size_t(p_ - start_); }
	const std::string& error() const { return error_; }

private:
	bool fail(std::string text) {
		if (error_.empty()) error_ = std::move(text) + " at byte " + std::to_string(consumed());
		return false;
	}
	bool need(size_t n) { return n <= left_ || fail("the file ends early"); }
	void skip(size_t n) { p_ += n; left_ -= n; }
	bool u32(uint32_t& v) { if (!need(4)) return false; v = u32At(p_); skip(4); return true; }
	bool node() { return ++nodes_ <= limits_.maxNodes || fail("too many values"); }
	bool string(std::string& out);
	bool numbers(Value& out, size_t count, bool wide);
	bool ints(Value& out, size_t count);
	bool typeTag(uint32_t kind);
	bool container(uint32_t& count, size_t perItem, const char* what);

	const uint8_t* p_;
	size_t left_;
	const uint8_t* start_;
	const Limits& limits_;
	size_t nodes_ = 0;
	std::string error_;
};

bool Reader::string(std::string& out) {
	uint32_t length = 0;
	if (!u32(length) || !need(length)) return false;
	out.assign(reinterpret_cast<const char*>(p_), length);
	const size_t padded = (size_t(length) + 3) & ~size_t(3);
	// Godot pads to four bytes, and may end the buffer with its padding.
	skip(length);
	const size_t pad = padded - length;
	if (pad > left_) return fail("a string's padding runs past the end");
	skip(pad);
	return true;
}

bool Reader::numbers(Value& out, size_t count, bool wide) {
	const size_t width = wide ? 8 : 4;
	if (!need(count * width)) return false;
	out.nums.resize(count);
	for (size_t k = 0; k < count; ++k) {
		out.nums[k] = wide ? f64At(p_) : f32At(p_);
		skip(width);
	}
	return true;
}

bool Reader::ints(Value& out, size_t count) {
	if (!need(count * 4)) return false;
	out.nums.resize(count);
	for (size_t k = 0; k < count; ++k) {
		out.nums[k] = double(int32_t(u32At(p_)));
		skip(4);
	}
	return true;
}

// A typed container names its element type before its count: 0 untyped, 1 a
// builtin type number, 2 a class name, 3 a script path. Only read past: the
// classes are never looked up.
bool Reader::typeTag(uint32_t kind) {
	if (kind == 0) return true;
	if (kind == 1) { uint32_t type = 0; return u32(type); }
	if (kind == 2 || kind == 3) { std::string name; return string(name); }
	return fail("an unknown typed-container mark");
}

bool Reader::container(uint32_t& count, size_t perItem, const char* what) {
	if (!u32(count)) return false;
	count &= 0x7fffffffu;  // the "shared" bit
	if (perItem && size_t(count) > left_ / perItem) return fail(std::string("a ") + what + " claims more than the file holds");
	return true;
}

bool Reader::value(Value& out, size_t depth) {
	if (depth > limits_.maxDepth) return fail("values nested too deeply");
	if (!node()) return false;
	uint32_t header = 0;
	if (!u32(header)) return false;
	const uint32_t raw = header & TypeMask;
	if (raw > uint32_t(Type::PackedVector4)) return fail("an unknown value type " + std::to_string(raw));
	const Type type = Type(raw);
	const bool wide = (header & Flag64) != 0;
	out.type = type;
	switch (type) {
	case Type::Nil: return true;
	case Type::Bool: { uint32_t v = 0; if (!u32(v)) return false; out.i = v != 0; return true; }
	case Type::Int:
		if (wide) { if (!need(8)) return false; out.i = int64_t(u64At(p_)); skip(8); }
		else { uint32_t v = 0; if (!u32(v)) return false; out.i = int32_t(v); }
		return true;
	case Type::Float:
		if (wide) { if (!need(8)) return false; out.f = f64At(p_); skip(8); }
		else { if (!need(4)) return false; out.f = f32At(p_); skip(4); }
		return true;
	case Type::String: case Type::StringName: return string(out.s);
	case Type::Vector2: return numbers(out, 2, wide);
	case Type::Vector2i: return ints(out, 2);
	case Type::Rect2: return numbers(out, 4, wide);
	case Type::Rect2i: return ints(out, 4);
	case Type::Vector3: return numbers(out, 3, wide);
	case Type::Vector3i: return ints(out, 3);
	case Type::Transform2D: return numbers(out, 6, wide);
	case Type::Vector4: return numbers(out, 4, wide);
	case Type::Vector4i: return ints(out, 4);
	case Type::Plane: case Type::Quaternion: return numbers(out, 4, wide);
	case Type::Aabb: return numbers(out, 6, wide);
	case Type::Basis: return numbers(out, 9, wide);
	case Type::Transform3D: return numbers(out, 12, wide);
	case Type::Projection: return numbers(out, 16, wide);
	case Type::Color: return numbers(out, 4, false);  // always 32-bit
	case Type::NodePath: {
		uint32_t names = 0;
		if (!u32(names)) return false;
		if (!(names & 0x80000000u)) {  // the old form, a string
			if (!need(names)) return false;
			out.s.assign(reinterpret_cast<const char*>(p_), names);
			const size_t pad = ((size_t(names) + 3) & ~size_t(3)) - names;
			skip(names);
			if (pad > left_) return fail("a path's padding runs past the end");
			skip(pad);
			return true;
		}
		names &= 0x7fffffffu;
		uint32_t subnames = 0, flags = 0;
		if (!u32(subnames) || !u32(flags)) return false;
		const uint64_t total = uint64_t(names) + subnames;
		if (total > left_ / 4) return fail("a path claims more than the file holds");
		for (uint64_t k = 0; k < total; ++k) {
			std::string part;
			if (!string(part)) return false;
			out.s += (k == 0 ? "" : k < names ? "/" : ":") + part;
		}
		return true;
	}
	case Type::Rid: case Type::Object:
		// Never instantiated: with its id flag an object is a number and nothing
		// else; without it a full object follows, which Godot's own get_var(false)
		// refuses too.
		if (type == Type::Object && !wide) {
			std::string cls;
			if (!string(cls)) return false;
			if (!cls.empty()) return fail("a full object in the save");
			return true;
		}
		if (!need(8)) return false;
		out.i = int64_t(u64At(p_));
		skip(8);
		return true;
	case Type::Callable: return true;  // nothing is written for one
	case Type::Signal: {
		if (!string(out.s) || !need(8)) return false;
		skip(8);
		return true;
	}
	case Type::Dictionary: {
		if (!typeTag((header >> 16) & 3) || !typeTag((header >> 18) & 3)) return false;
		uint32_t count = 0;
		if (!container(count, 8, "dictionary")) return false;
		if (nodes_ + 2 * uint64_t(count) > limits_.maxNodes) return fail("too many values");
		out.entries.resize(count);
		for (auto& [key, item] : out.entries)
			if (!value(key, depth + 1) || !value(item, depth + 1)) return false;
		return true;
	}
	case Type::Array: {
		if (!typeTag((header >> 16) & 3)) return false;
		uint32_t count = 0;
		if (!container(count, 4, "list")) return false;
		if (nodes_ + uint64_t(count) > limits_.maxNodes) return fail("too many values");
		out.items.resize(count);
		for (Value& item : out.items)
			if (!value(item, depth + 1)) return false;
		return true;
	}
	case Type::PackedByte: {
		uint32_t count = 0;
		if (!container(count, 1, "byte array")) return false;
		if (nodes_ + count > limits_.maxNodes) return fail("too many values");
		out.items.resize(count);
		for (Value& item : out.items) { item.type = Type::Int; item.i = *p_; skip(1); }
		nodes_ += count;
		const size_t pad = ((size_t(count) + 3) & ~size_t(3)) - count;
		if (pad > left_) return fail("an array's padding runs past the end");
		skip(pad);
		return true;
	}
	case Type::PackedInt32: case Type::PackedInt64: case Type::PackedFloat32: case Type::PackedFloat64: {
		const size_t width = type == Type::PackedInt64 || type == Type::PackedFloat64 ? 8 : 4;
		uint32_t count = 0;
		if (!container(count, width, "number array")) return false;
		if (nodes_ + count > limits_.maxNodes) return fail("too many values");
		out.items.resize(count);
		for (Value& item : out.items) {
			if (type == Type::PackedInt32) { item.type = Type::Int; item.i = int32_t(u32At(p_)); }
			else if (type == Type::PackedInt64) { item.type = Type::Int; item.i = int64_t(u64At(p_)); }
			else if (type == Type::PackedFloat32) { item.type = Type::Float; item.f = f32At(p_); }
			else { item.type = Type::Float; item.f = f64At(p_); }
			skip(width);
		}
		nodes_ += count;
		return true;
	}
	case Type::PackedString: {
		uint32_t count = 0;
		if (!container(count, 4, "string array")) return false;
		if (nodes_ + count > limits_.maxNodes) return fail("too many values");
		out.items.resize(count);
		for (Value& item : out.items) {
			item.type = Type::String;
			if (!string(item.s)) return false;
			// Written with its terminating zero.
			while (!item.s.empty() && item.s.back() == '\0') item.s.pop_back();
		}
		nodes_ += count;
		return true;
	}
	case Type::PackedVector2: case Type::PackedVector3: case Type::PackedColor: case Type::PackedVector4: {
		const size_t parts = type == Type::PackedVector2 ? 2 : type == Type::PackedVector3 ? 3 : 4;
		const bool wideElement = wide && type != Type::PackedColor;
		const size_t width = parts * (wideElement ? 8 : 4);
		uint32_t count = 0;
		if (!container(count, width, "vector array")) return false;
		if (nodes_ + count > limits_.maxNodes) return fail("too many values");
		out.items.resize(count);
		const Type element = type == Type::PackedVector2 ? Type::Vector2 : type == Type::PackedVector3 ? Type::Vector3 : type == Type::PackedColor ? Type::Color : Type::Vector4;
		for (Value& item : out.items) {
			item.type = element;
			if (!numbers(item, parts, wideElement)) return false;
		}
		nodes_ += count;
		return true;
	}
	}
	return fail("an unknown value type");
}

// FastLZ, both levels (Compression::decompress MODE_FASTLZ). Bounded by `limit`
// and by the input: damage gives false.
bool fastLz(const uint8_t* in, size_t size, std::vector<uint8_t>& out, size_t limit) {
	if (size == 0) return false;
	const int level = (in[0] >> 5) + 1;
	if (level != 1 && level != 2) return false;
	size_t ip = 0;
	uint32_t ctrl = in[ip++] & 31;
	bool loop = true;
	while (loop) {
		if (ctrl >= 32) {
			size_t len = (ctrl >> 5) - 1;
			size_t ofs = size_t(ctrl & 31) << 8;
			if (len == 6) {
				if (level == 1) { if (ip >= size) return false; len += in[ip++]; }
				else {
					uint8_t code;
					do { if (ip >= size) return false; code = in[ip++]; len += code; } while (code == 255);
				}
			}
			if (ip >= size) return false;
			const uint8_t code = in[ip++];
			ofs += code;
			if (level == 2 && code == 255 && ofs == (size_t(31) << 8) + 255) {
				if (ip + 2 > size) return false;
				ofs = (size_t(in[ip]) << 8) + in[ip + 1] + 8191;
				ip += 2;
			}
			len += 3;
			if (ofs + 1 > out.size() || out.size() + len > limit) return false;
			loop = ip < size;
			const uint32_t next = loop ? in[ip] : 0;
			if (loop) ++ip;
			size_t from = out.size() - ofs - 1;
			for (size_t k = 0; k < len; ++k) out.push_back(out[from + k]);
			ctrl = next;
		} else {
			const size_t run = size_t(ctrl) + 1;
			if (ip + run > size || out.size() + run > limit) return false;
			out.insert(out.end(), in + ip, in + ip + run);
			ip += run;
			loop = ip < size;
			if (loop) ctrl = in[ip++];
		}
	}
	return true;
}

// Mode 1: a zlib stream; mode 3: a gzip stream (Compression, both through zlib).
bool inflateBlock(int mode, const uint8_t* in, size_t size, std::vector<uint8_t>& out, size_t limit) {
	size_t at = 0;
	if (mode == 1) {
		if (size < 2 || (in[0] & 15) != 8 || (in[1] & 0x20)) return false;
		at = 2;
	} else {
		if (size < 10 || in[0] != 0x1f || in[1] != 0x8b || in[2] != 8) return false;
		const uint8_t flags = in[3];
		at = 10;
		if (flags & 4) { if (at + 2 > size) return false; at += 2 + size_t(in[at]) + (size_t(in[at + 1]) << 8); }
		for (const uint8_t bit : {uint8_t(8), uint8_t(16)})
			if (flags & bit) { while (at < size && in[at]) ++at; ++at; }
		if (flags & 2) at += 2;
		if (at > size) return false;
	}
	return codec::inflateRaw(in + at, size - at, out, limit, true);
}

bool undoCompressed(const uint8_t* data, size_t size, const Limits& limits, std::vector<uint8_t>& out, std::string& error) {
	if (size < 20 || std::memcmp(data + size - 4, "GCPF", 4) != 0) { error = "the compressed file is cut short"; return false; }
	const uint32_t mode = u32At(data + 4), blockSize = u32At(data + 8), total = u32At(data + 12);
	if (mode == 2 || mode == 4) { error = mode == 2 ? "Zstandard-compressed file" : "Brotli-compressed file"; return false; }
	if (mode > 4) { error = "an unknown compression mode"; return false; }
	if (blockSize == 0 || blockSize > 64u * 1024 * 1024 || total > limits.maxInflated) { error = "impossible compressed sizes"; return false; }
	const size_t blocks = size_t(total) / blockSize + 1;
	if (blocks > (size - 20) / 4) { error = "the compressed file is cut short"; return false; }
	size_t at = 16 + blocks * 4;
	out.reserve(total);
	for (size_t k = 0; k < blocks; ++k) {
		const size_t packed = u32At(data + 16 + k * 4);
		if (packed > size - 4 || at > size - 4 - packed) { error = "a compressed block runs past the end"; return false; }
		const size_t want = k + 1 == blocks ? size_t(total) % blockSize : size_t(blockSize);
		std::vector<uint8_t> block;
		if (want) {
			const bool fine = mode == 0 ? fastLz(data + at, packed, block, want < 16 ? 16 : want) : inflateBlock(int(mode), data + at, packed, block, want);
			if (!fine || block.size() < want) { error = "a compressed block is damaged"; return false; }
		}
		out.insert(out.end(), block.begin(), block.begin() + std::ptrdiff_t(want));
		at += packed;
	}
	return true;
}
}  // namespace

double Value::num(double fallback) const {
	if (type == Type::Int || type == Type::Bool) return double(i);
	if (type == Type::Float) return f;
	return fallback;
}

int64_t Value::integer(int64_t fallback) const {
	if (type == Type::Int || type == Type::Bool) return i;
	if (type == Type::Float) {
		// int(float): a value out of range is the fallback, never undefined behaviour.
		if (!(f > -9.0e18 && f < 9.0e18)) return fallback;
		return int64_t(f);
	}
	return fallback;
}

bool Value::flag(bool fallback) const {
	if (type == Type::Bool || type == Type::Int) return i != 0;
	if (type == Type::Float) return f != 0.0;
	return fallback;
}

const std::string& Value::text() const {
	static const std::string none;
	return isString() || type == Type::NodePath ? s : none;
}

const Value* Value::find(std::string_view key) const {
	if (!isDict()) return nullptr;
	for (const auto& [k, v] : entries)
		if (k.isString() && k.s == key) return &v;
	int64_t number = 0;
	const auto parsed = std::from_chars(key.data(), key.data() + key.size(), number);
	if (parsed.ec == std::errc() && parsed.ptr == key.data() + key.size())
		for (const auto& [k, v] : entries)
			if (k.type == Type::Int && k.i == number) return &v;
	return nullptr;
}

const Value* Value::find(int64_t key) const {
	if (!isDict()) return nullptr;
	for (const auto& [k, v] : entries)
		if (k.type == Type::Int && k.i == key) return &v;
	const std::string text = std::to_string(key);
	for (const auto& [k, v] : entries)
		if (k.isString() && k.s == text) return &v;
	return nullptr;
}

const Value* Value::at(size_t index) const {
	return isList() && index < items.size() ? &items[index] : nullptr;
}

double Value::component(size_t index, double fallback) const {
	return index < nums.size() ? nums[index] : fallback;
}

Decoded decode(const uint8_t* data, size_t size, const Limits& limits) {
	Decoded out;
	if (size > limits.maxBytes) { out.error = "the file is too large"; return out; }
	Reader reader(data, size, limits);
	if (!reader.value(out.value, 0)) {
		out.error = reader.error();
		out.value = Value();
		return out;
	}
	out.ok = true;
	out.consumed = reader.consumed();
	return out;
}

Decoded decodeFile(const uint8_t* data, size_t size, const Limits& limits) {
	Decoded out;
	if (size > limits.maxBytes) { out.error = "the file is too large"; return out; }
	std::vector<uint8_t> inflated;
	if (size >= 4 && std::memcmp(data, "GDEC", 4) == 0) { out.error = "an encrypted file"; return out; }
	if (size >= 4 && std::memcmp(data, "GCPF", 4) == 0) {
		if (!undoCompressed(data, size, limits, inflated, out.error)) return out;
		data = inflated.data();
		size = inflated.size();
	}
	if (size < 8) { out.error = "the file is too short"; return out; }
	const uint32_t length = u32At(data);
	if (length > size - 4) { out.error = "the file ends early: it says " + std::to_string(length) + " bytes and holds " + std::to_string(size - 4); return out; }
	out = decode(data + 4, length, limits);
	if (out.ok && out.consumed != length) { out.ok = false; out.error = "the value ends before its stated length"; out.value = Value(); }
	return out;
}
}  // namespace ei::godotvariant
