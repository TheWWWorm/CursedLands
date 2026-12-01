#pragma once
// The campaign variables' native hash table (game/script/gs_table.gd; 460ba0,
// 460bc0, 461750, 460ee0): its bucket order, not the names' order, decides which
// pending conversation an NPC offers first and which zone briefing plays. Buckets
// ascend; a new key goes to the head of its chain.
#include <algorithm>
#include <cstdint>
#include <iterator>
#include <map>
#include <string>
#include <vector>

namespace ei::script {

struct GsTable {
	static constexpr uint32_t Initial = 193;  // 581790 asks for 100, 408a50 takes the next prime
	uint32_t capacity = Initial;
	int count = 0;
	std::map<uint32_t, std::vector<std::string>> buckets;

	static uint32_t hashName(const std::string& key) {
		uint32_t h = 0;
		for (char c : key) h = h * 5u + uint32_t(int32_t(static_cast<signed char>(c)));
		return h;
	}
	bool has(const std::string& key) const {
		const auto chain = buckets.find(hashName(key) % capacity);
		return chain != buckets.end() && std::find(chain->second.begin(), chain->second.end(), key) != chain->second.end();
	}
	std::vector<std::string> keys() const {
		std::vector<std::string> out;
		for (const auto& [index, chain] : buckets) out.insert(out.end(), chain.begin(), chain.end());
		return out;
	}
	void put(const std::string& key) {
		if (key.empty()) return;
		grow(uint32_t(count) + 1);  // growth precedes even an update of an existing key
		std::vector<std::string>& chain = buckets[hashName(key) % capacity];
		if (std::find(chain.begin(), chain.end(), key) == chain.end()) {
			chain.insert(chain.begin(), key);
			++count;
		}
	}
	void erase(const std::string& key) {
		const auto chain = buckets.find(hashName(key) % capacity);
		if (chain == buckets.end()) return;
		const auto found = std::find(chain->second.begin(), chain->second.end(), key);
		if (found == chain->second.end()) return;
		chain->second.erase(found);
		--count;
		if (chain->second.empty()) buckets.erase(chain);
	}
	// 460ee0 copies the buckets in ascending order into a cleared store, so head
	// insertion reverses collisions: the order the native UI lists read.
	GsTable filtered(const std::string& prefix) const {
		GsTable out;
		for (const std::string& key : keys())
			if (key.rfind(prefix, 0) == 0) out.put(key);
		return out;
	}

private:
	void grow(uint32_t need) {
		if (need <= capacity) return;
		static constexpr uint32_t Primes[] = {53u, 97u, 193u, 389u, 769u, 1543u, 3079u, 6151u, 12289u, 24593u, 49157u, 98317u, 196613u,
			393241u, 786433u, 1572869u, 3145739u, 6291469u, 12582917u, 25165843u, 50331653u, 100663319u, 201326611u, 402653189u,
			805306457u, 1610612741u, 3221225473u, 4294967291u};
		uint32_t next = Primes[std::size(Primes) - 1];
		for (uint32_t p : Primes)
			if (p >= need) { next = p; break; }
		if (next <= capacity) return;
		const std::vector<std::string> old = keys();
		std::map<uint32_t, std::vector<std::string>> rebuilt;
		for (const std::string& key : old) {
			std::vector<std::string>& chain = rebuilt[hashName(key) % next];
			chain.insert(chain.begin(), key);
		}
		capacity = next;
		buckets = std::move(rebuilt);
	}
};

}  // namespace ei::script
