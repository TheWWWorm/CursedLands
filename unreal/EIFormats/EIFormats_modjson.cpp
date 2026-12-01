#include "EIFormats_modjson.h"

#include <charconv>
#include <cstdio>
#include <cstdlib>

namespace ei::modjson {
namespace {
struct JsonParser {
	const std::string& t;
	size_t p = 0;
	int maxDepth;
	void space() {
		while (p < t.size() && (t[p] == ' ' || t[p] == '\t' || t[p] == '\n' || t[p] == '\r')) ++p;
	}
	static void appendCode(std::string& out, uint32_t c) {
		if (c < 0x80) out.push_back(char(c));
		else if (c < 0x800) { out.push_back(char(0xC0 | c >> 6)); out.push_back(char(0x80 | (c & 63))); }
		else if (c < 0x10000) { out.push_back(char(0xE0 | c >> 12)); out.push_back(char(0x80 | ((c >> 6) & 63))); out.push_back(char(0x80 | (c & 63))); }
		else { out.push_back(char(0xF0 | c >> 18)); out.push_back(char(0x80 | ((c >> 12) & 63))); out.push_back(char(0x80 | ((c >> 6) & 63))); out.push_back(char(0x80 | (c & 63))); }
	}
	bool hex4(uint32_t& out) {
		if (p + 4 > t.size()) return false;
		out = 0;
		for (int i = 0; i < 4; ++i) {
			const char c = t[p++];
			out <<= 4;
			if (c >= '0' && c <= '9') out |= uint32_t(c - '0');
			else if (c >= 'a' && c <= 'f') out |= uint32_t(c - 'a' + 10);
			else if (c >= 'A' && c <= 'F') out |= uint32_t(c - 'A' + 10);
			else return false;
		}
		return true;
	}
	bool str(std::string& out) {
		if (p >= t.size() || t[p] != '"') return false;
		++p;
		while (p < t.size()) {
			const unsigned char c = t[p++];
			if (c == '"') return true;
			if (c < 0x20) return false;
			if (c == '\\') {
				if (p >= t.size()) return false;
				const char e = t[p++];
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
					uint32_t code;
					if (!hex4(code)) return false;
					if (code >= 0xD800 && code < 0xDC00) {
						uint32_t low;
						if (p + 2 > t.size() || t[p] != '\\' || t[p + 1] != 'u') return false;
						p += 2;
						if (!hex4(low) || low < 0xDC00 || low >= 0xE000) return false;
						code = 0x10000 + ((code - 0xD800) << 10) + (low - 0xDC00);
					} else if (code >= 0xDC00 && code < 0xE000) return false;
					appendCode(out, code);
					break;
				}
				default: return false;
				}
				continue;
			}
			out.push_back(char(c));
			if (c >= 0x80) {
				int extra = 0;
				if (c >= 0xc2 && c <= 0xdf) extra = 1;
				else if (c >= 0xe0 && c <= 0xef) extra = 2;
				else if (c >= 0xf0 && c <= 0xf4) extra = 3;
				else return false;
				if (p + size_t(extra) > t.size()) return false;
				uint32_t cp = c & (extra == 1 ? 0x1f : extra == 2 ? 0x0f : 0x07);
				for (int k = 0; k < extra; ++k) {
					const unsigned char d = t[p++];
					if ((d & 0xc0) != 0x80) return false;
					cp = (cp << 6) | (d & 0x3f);
					out.push_back(char(d));
				}
				// Overlong forms, encoded surrogates and values past U+10FFFF are not UTF-8 (AUD-0200b17).
				if ((extra == 2 && cp < 0x800) || (extra == 3 && cp < 0x10000) || cp > 0x10ffff || (cp >= 0xd800 && cp <= 0xdfff)) return false;
			}
		}
		return false;
	}
	bool value(Value& out, int depth) {
		if (depth > maxDepth) return false;
		space();
		if (p >= t.size()) return false;
		const char c = t[p];
		if (c == '{') {
			++p;
			out = Value::makeObject();
			space();
			if (p < t.size() && t[p] == '}') { ++p; return true; }
			while (true) {
				space();
				std::string key;
				if (!str(key)) return false;
				space();
				if (p >= t.size() || t[p++] != ':') return false;
				Value item;
				if (!value(item, depth + 1)) return false;
				out.order.push_back(key);
				if (!out.object.emplace(std::move(key), std::move(item)).second) return false;
				space();
				if (p >= t.size()) return false;
				const char next = t[p++];
				if (next == '}') return true;
				if (next != ',') return false;
			}
		}
		if (c == '[') {
			++p;
			out = Value::makeArray();
			space();
			if (p < t.size() && t[p] == ']') { ++p; return true; }
			while (true) {
				Value item;
				if (!value(item, depth + 1)) return false;
				out.array.push_back(std::move(item));
				space();
				if (p >= t.size()) return false;
				const char next = t[p++];
				if (next == ']') return true;
				if (next != ',') return false;
			}
		}
		if (c == '"') {
			out = Value{};
			out.type = Value::Type::String;
			return str(out.string);
		}
		if (t.compare(p, 4, "true") == 0) { p += 4; out = Value::makeBool(true); return true; }
		if (t.compare(p, 5, "false") == 0) { p += 5; out = Value::makeBool(false); return true; }
		if (t.compare(p, 4, "null") == 0) { p += 4; out = Value{}; return true; }
		// Number, in the JSON grammar.
		const size_t start = p;
		if (p < t.size() && t[p] == '-') ++p;
		if (p >= t.size() || t[p] < '0' || t[p] > '9') return false;
		if (t[p] == '0') ++p;
		else while (p < t.size() && t[p] >= '0' && t[p] <= '9') ++p;
		if (p < t.size() && t[p] == '.') {
			++p;
			if (p >= t.size() || t[p] < '0' || t[p] > '9') return false;
			while (p < t.size() && t[p] >= '0' && t[p] <= '9') ++p;
		}
		if (p < t.size() && (t[p] == 'e' || t[p] == 'E')) {
			++p;
			if (p < t.size() && (t[p] == '+' || t[p] == '-')) ++p;
			if (p >= t.size() || t[p] < '0' || t[p] > '9') return false;
			while (p < t.size() && t[p] >= '0' && t[p] <= '9') ++p;
		}
		const double number = std::strtod(t.substr(start, p - start).c_str(), nullptr);
		if (!std::isfinite(number)) return false;
		out = Value::makeNumber(number);
		return true;
	}
};

void JsonQuote(const std::string& s, std::string& out) {
	out.push_back('"');
	for (const char c : s) {
		switch (c) {
		case '"': out += "\\\""; break;
		case '\\': out += "\\\\"; break;
		case '\b': out += "\\b"; break;
		case '\f': out += "\\f"; break;
		case '\n': out += "\\n"; break;
		case '\r': out += "\\r"; break;
		case '\t': out += "\\t"; break;
		default:
			if (static_cast<unsigned char>(c) < 0x20) {
				char buffer[8];
				std::snprintf(buffer, sizeof(buffer), "\\u%04x", unsigned(static_cast<unsigned char>(c)));
				out += buffer;
			} else out.push_back(c);
		}
	}
	out.push_back('"');
}

std::string JsonNumber(double n) {
	if (n == std::floor(n) && std::fabs(n) < 1e15) {
		char buffer[32];
		std::snprintf(buffer, sizeof(buffer), "%.1f", n);
		return buffer;
	}
	char buffer[40];
	std::snprintf(buffer, sizeof(buffer), "%.17g", n);
	for (int digits = 15; digits < 17; ++digits) {
		char shorter[40];
		std::snprintf(shorter, sizeof(shorter), "%.*g", digits, n);
		if (std::strtod(shorter, nullptr) == n) return shorter;
	}
	return buffer;
}
}  // namespace

bool parse(const std::string& text, Value& out, int maxDepth) {
	JsonParser parser{text, 0, maxDepth};
	Value value;
	if (!parser.value(value, 0)) return false;
	parser.space();
	if (parser.p != text.size()) return false;
	out = std::move(value);
	return true;
}

std::string canonical(const Value& value) {
	std::string out;
	switch (value.type) {
	case Value::Type::Null: return "null";
	case Value::Type::Bool: return value.boolean ? "true" : "false";
	case Value::Type::Number: return JsonNumber(value.number);
	case Value::Type::String: JsonQuote(value.string, out); return out;
	case Value::Type::Array: {
		out.push_back('[');
		bool first = true;
		for (const Value& item : value.array) {
			if (!first) out.push_back(',');
			first = false;
			out += canonical(item);
		}
		out.push_back(']');
		return out;
	}
	case Value::Type::Object: {
		out.push_back('{');
		bool first = true;
		for (const auto& [key, item] : value.object) {
			if (!first) out.push_back(',');
			first = false;
			JsonQuote(key, out);
			out.push_back(':');
			out += canonical(item);
		}
		out.push_back('}');
		return out;
	}
	}
	return out;
}

std::string write(const Value& value) {
	return canonical(value);
}
}  // namespace ei::modjson
