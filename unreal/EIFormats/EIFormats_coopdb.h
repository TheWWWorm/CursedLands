#pragma once
// game/coop_db.gd CoopDb: a co-op joiner uses the host's database numbers
// while it plays. Editions ship different database files with the same rows
// (the Russian one gives maces and spears other attack values than the
// English one); the host's numbers rule the game, so the joiner's tooltips,
// inventory and trader screens take them too. The joiner sends a digest per
// table after its hello; the host answers with the rows of the tables that
// differ; the joiner copies their non-text fields over its own rows (matched
// by name, else by position; texts stay in its language), adds the named rows
// it lacks, and puts its own values back when the session ends.
#include "EIFormats.h"
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <vector>

namespace ei::coopdb {

using Tables = std::map<std::string, std::vector<DbRow>>;
using Digests = std::map<std::string, std::string>;

// The wire's limits: a frame is at most 8 MiB, a table at most 65536 rows.
constexpr size_t MaxFrame = 8u << 20;
constexpr uint32_t MaxRows = 65536, MaxFields = 256, MaxText = 65536, MaxItems = 65536, MaxDepth = 4;

namespace detail {
inline void u32(Bytes& o, uint32_t v) { for (int i = 0; i < 4; ++i) o.push_back(uint8_t(v >> (8 * i))); }
inline void str(Bytes& o, const std::string& s) { u32(o, uint32_t(s.size())); o.insert(o.end(), s.begin(), s.end()); }
inline void value(Bytes& o, const DbValue& v) {
	o.push_back(uint8_t(v.kind));
	switch (v.kind) {
	case DbValue::Kind::None: break;
	case DbValue::Kind::String: str(o, v.s); break;
	case DbValue::Kind::Number: {
		uint64_t b; static_assert(sizeof b == sizeof v.n); std::memcpy(&b, &v.n, sizeof b);
		u32(o, uint32_t(b)); u32(o, uint32_t(b >> 32)); break;
	}
	case DbValue::Kind::Floats: u32(o, uint32_t(v.floats.size())); for (float f : v.floats) { uint32_t b; std::memcpy(&b, &f, 4); u32(o, b); } break;
	case DbValue::Kind::Ints: u32(o, uint32_t(v.ints.size())); for (int32_t i : v.ints) u32(o, uint32_t(i)); break;
	case DbValue::Kind::Bytes: str(o, std::string(v.bytes.begin(), v.bytes.end())); break;
	case DbValue::Kind::Strings: u32(o, uint32_t(v.strings.size())); for (const auto& s : v.strings) str(o, s); break;
	case DbValue::Kind::Record: u32(o, uint32_t(v.record.size())); for (const auto& r : v.record) value(o, r); break;
	}
}
inline void row(Bytes& o, const DbRow& r) {
	u32(o, uint32_t(r.size()));
	for (const auto& [k, v] : r) { str(o, k); value(o, v); }
}
struct Reader {
	const Bytes& d;
	size_t p = 0;
	bool ok = true;
	uint32_t u32() {
		if (!ok || d.size() - p < 4) { ok = false; return 0; }
		uint32_t v = 0;
		for (int i = 0; i < 4; ++i) v |= uint32_t(d[p++]) << (8 * i);
		return v;
	}
	std::string str() {
		const uint32_t n = u32();
		if (!ok || n > MaxText || d.size() - p < n) { ok = false; return {}; }
		std::string s(d.begin() + std::ptrdiff_t(p), d.begin() + std::ptrdiff_t(p + n));
		p += n;
		return s;
	}
	uint32_t count(uint32_t limit) { const uint32_t n = u32(); if (n > limit) ok = false; return ok ? n : 0; }
	DbValue value(uint32_t depth) {
		DbValue v;
		if (!ok || p >= d.size() || depth > MaxDepth) { ok = false; return v; }
		const uint8_t k = d[p++];
		if (k > uint8_t(DbValue::Kind::Record)) { ok = false; return v; }
		v.kind = DbValue::Kind(k);
		switch (v.kind) {
		case DbValue::Kind::None: break;
		case DbValue::Kind::String: v.s = str(); break;
		case DbValue::Kind::Number: { const uint64_t lo = u32(), hi = u32(); const uint64_t b = lo | (hi << 32); std::memcpy(&v.n, &b, sizeof b); break; }
		case DbValue::Kind::Floats: for (uint32_t i = 0, n = count(MaxItems); i < n && ok; ++i) { const uint32_t b = u32(); float f; std::memcpy(&f, &b, 4); v.floats.push_back(f); } break;
		case DbValue::Kind::Ints: for (uint32_t i = 0, n = count(MaxItems); i < n && ok; ++i) v.ints.push_back(int32_t(u32())); break;
		case DbValue::Kind::Bytes: { const std::string s = str(); v.bytes.assign(s.begin(), s.end()); break; }
		case DbValue::Kind::Strings: for (uint32_t i = 0, n = count(MaxItems); i < n && ok; ++i) v.strings.push_back(str()); break;
		case DbValue::Kind::Record: for (uint32_t i = 0, n = count(MaxItems); i < n && ok; ++i) v.record.push_back(value(depth + 1)); break;
		}
		return v;
	}
};
}  // namespace detail

// digests: table -> a 64-bit FNV-1a of its rows' canonical encoding, as hex
// (coop_db.gd hashes var_to_bytes with MD5; only Unreal peers compare these).
inline std::string digest(const std::vector<DbRow>& rows) {
	Bytes b;
	for (const DbRow& r : rows) detail::row(b, r);
	uint64_t h = 1469598103934665603ull;
	for (uint8_t c : b) { h ^= c; h *= 1099511628211ull; }
	char out[24];
	std::snprintf(out, sizeof out, "%016llx", static_cast<unsigned long long>(h));
	return std::string(out) + ":" + std::to_string(rows.size());
}
inline Digests digests(const Database& db) {
	Digests out;
	for (const std::string& t : db.tableNames()) out[t] = digest(db.table(t));
	return out;
}

// rows_for (host): the rows of every table whose digest differs from the joiner's.
inline Tables rowsFor(const Database& db, const Digests& theirs) {
	Tables out;
	for (const std::string& t : db.tableNames()) {
		const auto it = theirs.find(t);
		if (it == theirs.end() || it->second != digest(db.table(t))) out[t] = db.table(t);
	}
	return out;
}

inline Bytes encodeDigests(const Digests& d) {
	Bytes o;
	detail::u32(o, uint32_t(d.size()));
	for (const auto& [t, h] : d) { detail::str(o, t); detail::str(o, h); }
	return o;
}
inline bool decodeDigests(const Bytes& b, Digests& out) {
	if (b.size() > MaxFrame) return false;
	detail::Reader r{b};
	out.clear();
	for (uint32_t i = 0, n = r.count(MaxFields); i < n && r.ok; ++i) { std::string t = r.str(); out[t] = r.str(); }
	return r.ok && r.p == b.size();
}
inline Bytes encodeTables(const Tables& t) {
	Bytes o;
	detail::u32(o, uint32_t(t.size()));
	for (const auto& [name, rows] : t) {
		detail::str(o, name);
		detail::u32(o, uint32_t(rows.size()));
		for (const DbRow& row : rows) detail::row(o, row);
	}
	return o;
}
inline bool decodeTables(const Bytes& b, Tables& out) {
	if (b.size() > MaxFrame) return false;
	detail::Reader r{b};
	out.clear();
	for (uint32_t i = 0, n = r.count(MaxFields); i < n && r.ok; ++i) {
		std::vector<DbRow>& rows = out[r.str()];
		for (uint32_t j = 0, m = r.count(MaxRows); j < m && r.ok; ++j) {
			DbRow row;
			for (uint32_t k = 0, f = r.count(MaxFields); k < f && r.ok; ++k) { std::string key = r.str(); row[key] = r.value(0); }
			rows.push_back(std::move(row));
		}
	}
	return r.ok && r.p == b.size();
}

inline bool sameValue(const DbValue& a, const DbValue& b) {
	Bytes x, y;
	detail::value(x, a);
	detail::value(y, b);
	return x == y;
}

// The joiner's own values while the host's apply.
struct Overlay {
	std::map<std::string, std::map<std::string, DbRow>> saved;  // table -> row key -> {field: own value}
	std::map<std::string, std::vector<std::string>> added;      // table -> names taken from the host
	bool empty() const { return saved.empty() && added.empty(); }
};

// apply (joiner): the host's numbers over its own rows; the count of changes.
inline int apply(Database& db, Overlay& overlay, const Tables& host) {
	int n = 0;
	for (const auto& [t, rows] : host) {
		for (size_t i = 0; i < rows.size(); ++i) {
			const DbRow& hr = rows[i];
			const std::string nm = lower(Database::text(hr, "name"));
			DbRow* row = nm.empty() ? db.rowAt(t, i) : db.findMutable(t, nm);
			if (!row) {
				if (nm.empty()) continue;
				db.appendMissing(t, {hr});
				overlay.added[t].push_back(nm);
				++n;
				continue;
			}
			const std::string key = nm.empty() ? std::to_string(i) : nm;
			for (const auto& [k, v] : hr) {
				const auto own = row->find(k);
				if (v.kind == DbValue::Kind::String || own == row->end() || sameValue(own->second, v)) continue;
				DbRow& saved = overlay.saved[t][key];
				if (!saved.count(k)) saved[k] = own->second;
				own->second = v;
				++n;
			}
		}
	}
	return n;
}

// restore (joiner leaving the session): its own numbers back, the host's extra rows gone.
inline void restore(Database& db, Overlay& overlay) {
	for (const auto& [t, rows] : overlay.saved) {
		for (const auto& [key, fields] : rows) {
			DbRow* row = db.findMutable(t, key);
			if (!row && !key.empty() && key.find_first_not_of("0123456789") == std::string::npos && key.size() < 9) row = db.rowAt(t, size_t(std::stoul(key)));
			if (!row) continue;
			for (const auto& [k, v] : fields) (*row)[k] = v;
		}
	}
	for (const auto& [t, names] : overlay.added)
		for (const std::string& nm : names) db.removeNamed(t, nm);
	overlay = {};
}

}  // namespace ei::coopdb
