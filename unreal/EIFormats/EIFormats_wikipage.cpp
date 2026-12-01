#include "EIFormats_wikipage.h"
#include "EIFormats_arena_appearance.h"
#include "EIFormats_growth.h"
#include "EIFormats_hud.h"
#include "EIFormats_shops.h"
#include "EIFormats_spells.h"
#include "EIFormats_tutorial.h"
#include "EIFormats_wikibrowse.h"
#include "EIFormats_wikinavigation.h"
#include "EIFormats_wikipage_text.h"
#include "EIFormats_wikivariants.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <iomanip>
#include <locale>
#include <sstream>
#include <unordered_map>

namespace ei::wiki::page {
namespace {
using browse::uriDecode;
using browse::uriEncode;
const char* const WikiPageCategories[] = {"All pages", "Getting started", "Characters", "Allods", "Maps", "Quests", "Items", "Spells", "Creatures", "Materials", "Runes", "Game mechanics", "Cut content"};
const char* const WikiPageDamageTypes[] = {"Piercing", "Slashing", "Crushing", "Fire", "Acid", "Lightning", "General"};
const std::pair<const char*, const char*> WikiPageItemTypes[] = {
	{"weapon_sword", "Swords"}, {"weapon_axe", "Axes"}, {"weapon_dagger", "Daggers"}, {"weapon_spear", "Spears"}, {"weapon_hammer", "Hammers"},
	{"weapon_bow", "Bows"}, {"weapon_crossbow", "Crossbows"}, {"armor_helm", "Helmets"}, {"armor_plate", "Chest armour"}, {"armor_leggins", "Leggings"},
	{"armor_shirt", "Shirts"}, {"armor_pants", "Trousers"}, {"armor_gloves", "Gloves"}, {"armor_boots", "Boots"}, {"quest", "Quest items"},
	{"wand", "Wands"}, {"potion", "Potions"}, {"loot", "Trophies and valuables"}, {"other", "Other items"}};
const std::pair<const char*, const char*> WikiPageSpellNames[] = {
	{"detect_life", "Detect Life"}, {"lichdom", "Lichdom"}, {"stench", "Stench"}, {"possession", "Possession"}, {"shapechange", "Shapechange"}, {"link", "Link"},
	{"comprehend", "Comprehension"}, {"charm", "Charm"}, {"campfire", "Campfire"}, {"rick_magic", "Destruction"}, {"curse_magic", "Astral Rift"}};
const std::pair<const char*, const char*> WikiPageMechanics[] = {
	{"melee", "Melee and ranged damage"}, {"magic", "Magic and spell construction"}, {"armor", "Armor and damage types"}, {"crafting", "Materials and crafting"},
	{"attributes", "Attributes and skills"}, {"planning", "Build planner"}};
const std::pair<const char*, const char*> WikiPageLabels[] = {
	{"biography", "Character biography"}, {"people", "Inhabitants"}, {"person", "Related characters"}, {"region", "Locations"}, {"model", "In-game models"},
	{"carried", "Carried by"}, {"equipped", "Equipped by"}, {"cast", "Used by"}, {"material", "What uses it"}, {"stock", "Potential trader stock"},
	{"location", "Found in"}, {"inhabitant", "Creatures and people"}, {"item_location", "Recorded on this map"}, {"reward", "Rewarded by"},
	{"required", "Needed for"}, {"reward_item", "Reward items"}, {"required_item", "Required items"}, {"quest", "Quests"}, {"exit", "Connected locations"}};
struct WikiPageFigure { const char* name; const char* title; const char* texture; const char* text; };
const WikiPageFigure WikiPageFigures[] = {
	{"unmoog", "Early ogre model", "ogre00", "An earlier ogre figure in an older model format, which the released game can still read. It matches the Gipath ogre except for its hips, which carry a skull on the belt. The remake gives this belt to the Gipath ogres."},
	{"unmoel1", "Lava elemental model", "", "The lava elemental figure. No creature of this campaign uses it."},
	{"unanwigi", "Unfinished beast model", "", "A large four-legged beast with a jaw, ears and a long tail. It has animations, but no creature record and no texture of its own, so it is shown untextured."}};
const std::pair<const char*, const char*> WikiPagePalettes[] = {{"lizardman02", "Black lizard"}, {"lizardman03", "Dark blue lizard"}};
const std::pair<const char*, const char*> WikiPageSpecies[] = {{"Lizardman", "Lizard"}, {"Bat", "Foxbat"}, {"Boar", "Boar"}, {"Horse", "Horse"}};
const std::pair<const char*, const char*> WikiPageItemModels[] = {
	{"initqu0item", "Drawing compass"}, {"initqu1item", "Scissors"}, {"initqi22item", "Bundle of arrows"}, {"initqi23item", "Bundle of arrows"},
	{"initqi24item", "Bundle of arrows"}, {"initqi25item", "Bundle of arrows"}, {"initqi30item", "Lockpicks"}, {"initqi31item", "Lockpicks"},
	{"initqi32item", "Lockpicks"}, {"initqi33item", "Lockpicks"}, {"initqi34item", "File"}, {"initqi35item", "File"},
	{"initqi36item", "Crowbar"}, {"initqi37item", "Crowbar"}};

template <size_t N> const char* wikiPageLookup(const std::pair<const char*, const char*> (&table)[N], const std::string& key) {
	for (const auto& [from, to] : table) if (key == from) return to;
	return nullptr;
}
std::string wikiPageTrim(const std::string& value) {
	const auto begin = value.find_first_not_of(" \t\r\n");
	return begin == std::string::npos ? std::string() : value.substr(begin, value.find_last_not_of(" \t\r\n") - begin + 1);
}
std::string wikiPageFirstLine(const std::string& value) { return wikiPageTrim(value.substr(0, value.find('\n'))); }
std::string wikiPageReplace(std::string text, const std::string& from, const std::string& to) {
	for (size_t at = text.find(from); at != std::string::npos; at = text.find(from, at + to.size())) text.replace(at, from.size(), to);
	return text;
}
std::string wikiPageUnderscores(std::string id) { std::replace(id.begin(), id.end(), ' ', '_'); return id; }
std::string wikiPageEsc(std::string value) {
	value = wikiPageReplace(value, "&", "&amp;");
	value = wikiPageReplace(value, "<", "&lt;");
	value = wikiPageReplace(value, ">", "&gt;");
	value = wikiPageReplace(value, "\"", "&quot;");
	return wikiPageReplace(value, "'", "&apos;");
}
// String.num(value, 3).trim_suffix(".0")
std::string wikiPageNum(double value) {
	std::ostringstream out;out.imbue(std::locale::classic());out << std::fixed << std::setprecision(3) << std::round(value * 1000.0) / 1000.0;
	std::string text = out.str();
	while (!text.empty() && text.back() == '0') text.pop_back();
	if (!text.empty() && text.back() == '.') text.pop_back();
	return text == "-0" ? "0" : text;
}
std::string wikiPageHeading(const std::string& value) { return "<h2>" + wikiPageEsc(value) + "</h2>"; }
std::string wikiPageParagraph(const std::string& value, bool html = false) {
	if (value.empty()) return {};
	return "<p>" + (html ? value : wikiPageReplace(wikiPageEsc(value), "\n", "<br/>")) + "</p>";
}
std::string wikiPageLink(const std::string& key, const std::string& title) { return "<a href=\"wiki://" + wikiPageEsc(key) + "\">" + wikiPageEsc(title) + "</a>"; }
std::string wikiPageTable(const std::vector<std::string>& headers, const std::vector<std::vector<std::string>>& rows) {
	std::string out = "<table data-columns=\"" + std::to_string(headers.size()) + "\"><tr>";
	for (const std::string& header : headers) out += "<th>" + wikiPageEsc(header) + "</th>";
	out += "</tr>";
	for (const auto& row : rows) {
		out += "<tr>";
		for (const std::string& cell : row) out += "<td>" + cell + "</td>";
		out += "</tr>";
	}
	return out + "</table>";
}
std::vector<float> wikiPageNumbers(const DbRow& row, const char* column) {
	const auto it = row.find(column);
	if (it == row.end()) return {};
	if (it->second.kind == DbValue::Kind::Floats) return it->second.floats;
	std::vector<float> out;
	for (const DbValue& value : it->second.record) out.push_back(value.n);
	for (const uint8_t value : it->second.bytes) out.push_back(float(value));
	return out;
}
std::vector<std::string> wikiPageStrings(const DbRow& row, const char* column) {
	const auto it = row.find(column);
	if (it == row.end()) return {};
	if (it->second.kind == DbValue::Kind::Strings) return it->second.strings;
	return it->second.kind == DbValue::Kind::String && !it->second.s.empty() ? std::vector<std::string>{it->second.s} : std::vector<std::string>{};
}
// Items.info: "<base>.<material>|<spell>@<wear>"
struct WikiPageItem {
	std::string id, base, material, table;
	const DbRow* row = nullptr;
	const DbRow* mat = nullptr;
};
WikiPageItem wikiPageInfo(const Database& db, const std::string& raw) {
	WikiPageItem out;
	out.id = lower(wikiPageTrim(raw.substr(0, raw.find('@'))));
	out.base = out.id.substr(0, out.id.find('|'));
	const size_t dot = out.base.rfind('.');
	if (dot != std::string::npos && dot > 0) {
		out.material = wikiPageTrim(out.base.substr(dot + 1));
		out.base = wikiPageTrim(out.base.substr(0, dot));
	}
	for (const char* table : {"weapons", "armors", "quick_items", "quest_items", "loot_items"})
		if ((out.row = db.find(table, out.base))) { out.table = table; break; }
	if (!out.material.empty()) out.mat = db.find("materials", out.material);
	return out;
}
const char* wikiPagePrefix(const std::string& table) {
	return table == "weapons" ? "weapon" : table == "armors" ? "armor" : table == "quick_items" ? "qitem" : table == "quest_items" ? "questitem" : table == "loot_items" ? "litem" : "";
}
std::string wikiPagePlain(const std::string& id) { return shops::plain(id); }
// Items.from_spec with _native_spell_item: "rune.e1" names a modifier, not a material.
play::Stack wikiPageStack(const Database& db, const std::string& spec) {
	play::Stack stack = play::parseStack(spec);
	const std::string id = lower(wikiPageTrim(stack.id));
	if (id.rfind("prototype.", 0) == 0) stack.id = "keystone:" + id.substr(10);
	else if (id.rfind("modifier.", 0) == 0) stack.id = "rune:" + id.substr(9);
	else if (id.rfind("rune.", 0) == 0 && spells::modRow(db, id.substr(5))) stack.id = "rune:" + id.substr(5);
	return stack;
}
// Items.canonical_equipment
std::string wikiPageCanonical(const Database& db, const std::string& id) {
	const std::string raw = lower(wikiPageTrim(id.substr(0, id.find('@'))));
	const size_t bracket = raw.find('[');
	if (bracket == std::string::npos || raw.empty() || raw.back() != ']' || raw.find('|') != std::string::npos) return id;
	const std::string fixed = wikiPageStack(db, raw).id;
	if (fixed.find('|') == std::string::npos) return id;
	const std::string base = fixed.substr(0, fixed.find('|'));
	const size_t dot = base.rfind('.');
	if (dot == std::string::npos || !db.find("materials", base.substr(dot + 1))) return id;
	if (!db.find("armors", base.substr(0, dot)) && !db.find("weapons", base.substr(0, dot))) return id;
	if (!spells::parse(db, fixed.substr(fixed.find('|') + 1)).proto) return id;
	return fixed + (id.find('@') != std::string::npos ? "@" + id.substr(id.find('@') + 1) : std::string());
}
// Items._special_text
std::string wikiPageSpecial(const GameData& game, const WikiPageItem& item) {
	if ((item.table != "weapons" && item.table != "armors") || !item.row || Database::number(*item.row, "deconstructable") != 0) return {};
	const std::string prefix = item.table == "weapons" ? "weapon" : "armor";
	const std::string type = lower(Database::text(*item.row, "material_type"));
	for (const DbRow& mat : game.db->table("materials")) {
		if (lower(Database::text(mat, "type")) != type) continue;
		const std::string text = game.text(prefix + " " + wikiPageUnderscores(item.base) + " " + wikiPageUnderscores(lower(Database::text(mat, "name"))));
		if (!text.empty()) return text;
	}
	return {};
}
// WikiCatalog.item_subcategory is browse::itemSubcategory; its armour names keep Godot's spelling.
int wikiPageUtf8Next(const std::string& s, size_t& at) {
	const unsigned char c = (unsigned char)s[at];
	int code = c, extra = c < 0x80 ? 0 : c < 0xe0 ? 1 : c < 0xf0 ? 2 : 3;
	if (extra) code = c & (0x3f >> extra);
	++at;
	for (; extra > 0 && at < s.size(); --extra, ++at) code = (code << 6) | ((unsigned char)s[at] & 0x3f);
	return code;
}
// String._find_lower for the alphabets of the three languages' titles.
int wikiPageLower(int c) {
	if (c >= 'A' && c <= 'Z') return c + 32;
	if (c < 0x80) return c;
	if ((c >= 0xc0 && c <= 0xde && c != 0xd7) || (c >= 0x391 && c <= 0x3a9) || (c >= 0x410 && c <= 0x42f)) return c + 32;
	if (c >= 0x400 && c <= 0x40f) return c + 80;
	if (c >= 0x100 && c <= 0x17f && !(c >= 0x138 && c <= 0x148) && !(c >= 0x178)) return c | 1;
	return c;
}
int wikiPageUpper(int c) {
	if (c >= 'a' && c <= 'z') return c - 32;
	if (c < 0x80) return c;
	if ((c >= 0xe0 && c <= 0xfe && c != 0xf7) || (c >= 0x3b1 && c <= 0x3c9 && c != 0x3c2) || (c >= 0x430 && c <= 0x44f)) return c - 32;
	if (c >= 0x450 && c <= 0x45f) return c - 80;
	if (c == 0xff) return 0x178;
	if (c >= 0x100 && c <= 0x137 && (c & 1)) return c - 1;
	return c;
}
bool wikiPageDigit(int c) { return c >= '0' && c <= '9'; }
// String.to_lower for a word search in a title.
std::string wikiPageFold(const std::string& value) {
	std::string out;
	for (size_t at = 0; at < value.size();) {
		const int code = wikiPageLower(wikiPageUtf8Next(value, at));
		if (code < 0x80) out += char(code);
		else if (code < 0x800) { out += char(0xc0 | (code >> 6)); out += char(0x80 | (code & 0x3f)); }
		else if (code < 0x10000) { out += char(0xe0 | (code >> 12)); out += char(0x80 | ((code >> 6) & 0x3f)); out += char(0x80 | (code & 0x3f)); }
		else { out += char(0xf0 | (code >> 18)); out += char(0x80 | ((code >> 12) & 0x3f)); out += char(0x80 | ((code >> 6) & 0x3f)); out += char(0x80 | (code & 0x3f)); }
	}
	return out;
}
}  // namespace

int naturalCompare(const std::string& a, const std::string& b) {
	std::u32string x, y;
	for (size_t at = 0; at < a.size();) x.push_back(char32_t(wikiPageUtf8Next(a, at)));
	for (size_t at = 0; at < b.size();) y.push_back(char32_t(wikiPageUtf8Next(b, at)));
	x.push_back(0);y.push_back(0);
	const char32_t* p = x.data();
	const char32_t* q = y.data();
	while (*p == '.' || *q == '.') {
		if (*p++ != '.') return 1;
		if (*q++ != '.') return -1;
		if (!*q) return 1;
		if (!*p) return -1;
	}
	while (*p) {
		if (!*q) return 1;
		if (wikiPageDigit(int(*p))) {
			if (!wikiPageDigit(int(*q))) return -1;
			const char32_t* s1 = p;
			const char32_t* s2 = q;
			while (wikiPageDigit(int(*p))) ++p;
			while (wikiPageDigit(int(*q))) ++q;
			while (*s1 == '0') ++s1;
			while (*s2 == '0') ++s2;
			const auto n1 = p - s1, n2 = q - s2;
			if (n1 != n2) return n1 < n2 ? -1 : 1;
			for (; s1 != p && s2 != q; ++s1, ++s2)
				if (*s1 != *s2) return *s1 < *s2 ? -1 : 1;
		} else if (wikiPageDigit(int(*q))) return 1;
		else {
			// _find_upper, as Godot compares: Cyrillic Ё (0x401) sorts before А (0x410).
			const int l1 = wikiPageUpper(int(*p)), l2 = wikiPageUpper(int(*q));
			if (l1 != l2) return l1 < l2 ? -1 : 1;
			++p;++q;
		}
	}
	return *q ? -1 : 0;
}

namespace {
// core/templates/sort_array.h: introsort, insertion sort at 16.
struct WikiPageSort {
	using T = std::string;
	const std::function<bool(const std::string&, const std::string&)>& compare;
	T* a;
	const T& median(const T& x, const T& y, const T& z) const {
		if (compare(x, y)) { if (compare(y, z)) return y; return compare(x, z) ? z : x; }
		if (compare(x, z)) return x;
		return compare(y, z) ? z : y;
	}
	static int64_t bitlog(int64_t n) { int64_t k = 0; for (; n != 1; n >>= 1) ++k; return k; }
	void pushHeap(int64_t first, int64_t hole, int64_t top, T value) const {
		int64_t parent = (hole - 1) / 2;
		while (hole > top && compare(a[first + parent], value)) { a[first + hole] = a[first + parent]; hole = parent; parent = (hole - 1) / 2; }
		a[first + hole] = value;
	}
	void adjustHeap(int64_t first, int64_t hole, int64_t len, T value) const {
		const int64_t top = hole;
		int64_t second = 2 * hole + 2;
		while (second < len) {
			if (compare(a[first + second], a[first + (second - 1)])) --second;
			a[first + hole] = a[first + second];
			hole = second;
			second = 2 * (second + 1);
		}
		if (second == len) { a[first + hole] = a[first + (second - 1)]; hole = second - 1; }
		pushHeap(first, hole, top, value);
	}
	void popHeap(int64_t first, int64_t last, int64_t result, T value) const { a[result] = a[first]; adjustHeap(first, 0, last - first, value); }
	void partialSort(int64_t first, int64_t last, int64_t middle) const {
		if (middle - first >= 2) {
			const int64_t len = middle - first;
			for (int64_t parent = (len - 2) / 2;; --parent) { adjustHeap(first, parent, len, a[first + parent]); if (parent == 0) break; }
		}
		for (int64_t i = middle; i < last; ++i) if (compare(a[i], a[first])) popHeap(first, middle, i, a[i]);
		while (middle - first > 1) { popHeap(first, middle - 1, middle - 1, a[middle - 1]); --middle; }
	}
	int64_t partition(int64_t first, int64_t last, const T& pivot) const {
		while (true) {
			while (compare(a[first], pivot)) ++first;
			--last;
			while (compare(pivot, a[last])) --last;
			if (!(first < last)) return first;
			std::swap(a[first], a[last]);
			++first;
		}
	}
	void introsort(int64_t first, int64_t last, int64_t depth) const {
		while (last - first > 16) {
			if (depth == 0) { partialSort(first, last, last); return; }
			--depth;
			const T pivot = median(a[first], a[first + (last - first) / 2], a[last - 1]);
			const int64_t cut = partition(first, last, pivot);
			introsort(cut, last, depth);
			last = cut;
		}
	}
	void unguarded(int64_t last, T value) const {
		int64_t next = last - 1;
		while (compare(value, a[next])) { a[last] = a[next]; last = next; --next; }
		a[last] = value;
	}
	void insertion(int64_t first, int64_t last) const {
		if (first == last) return;
		for (int64_t i = first + 1; i != last; ++i) {
			T value = a[i];
			if (compare(value, a[first])) { for (int64_t j = i; j > first; --j) a[j] = a[j - 1]; a[first] = value; }
			else unguarded(i, value);
		}
	}
	void sort(int64_t n) const {
		if (n == 0) return;
		introsort(0, n, bitlog(n) * 2);
		if (n > 16) {
			insertion(0, 16);
			for (int64_t i = 16; i != n; ++i) unguarded(i, a[i]);
		} else insertion(0, n);
	}
};
}  // namespace

void sortLikeGodot(std::vector<std::string>& keys, const std::function<bool(const std::string&, const std::string&)>& less) {
	WikiPageSort{less, keys.data()}.sort(int64_t(keys.size()));
}

std::string text(const std::string& english, const std::string& language) {
	if (language != "ru" && language != "de") return english;
	static const std::unordered_map<std::string, const detail::PageText*> Table = [] {
		std::unordered_map<std::string, const detail::PageText*> out;
		for (const detail::PageText& row : detail::PageTexts) out.emplace(row.key, &row);
		return out;
	}();
	const auto it = Table.find(english);
	return it == Table.end() ? english : language == "ru" ? it->second->ru : it->second->de;
}

std::vector<sidequests::Quest> readSideQuests(const GameData& game) {
	std::vector<std::string> names;
	std::error_code error;
	const std::u8string root(reinterpret_cast<const char8_t*>(game.root.data()), game.root.size());
	for (const auto& entry : std::filesystem::directory_iterator(std::filesystem::path(root) / "maps", error))
		if (lower(entry.path().extension().string()) == ".mq") names.push_back(lower(entry.path().stem().string()));
	std::sort(names.begin(), names.end());
	std::vector<sidequests::Quest> out;
	for (const std::string& id : names)
		if (const auto archive = ResArchive::fromBytes(game.readFile("maps/" + id + ".mq")))
			out.push_back(sidequests::makeQuest(id, text::toUtf8(archive->read("quest " + id), game.codePage),
				text::toUtf8(archive->read(id + "/map.txt"), game.codePage), reg::parse(archive->read(id + "/quest.reg"))));
	return out;
}

std::string godotKey(const std::string& key) {
	if (key.rfind("material/", 0) == 0) return "item/material." + key.substr(9);
	const size_t slash = key.find('/');
	if (slash == std::string::npos || key.find('%') != std::string::npos) return key;
	if (key.rfind("cut/", 0) == 0 || key.rfind("mechanics/", 0) == 0 || key.rfind("guide/", 0) == 0) return key;
	return key.substr(0, slash + 1) + uriEncode(key.substr(slash + 1));
}
std::string portKey(const std::string& key) {
	if (key.rfind("item/material.", 0) == 0) return "material/" + key.substr(14);
	const std::string decoded = uriDecode(key);
	// A constructed spell keeps its escaped key: its base and runes are one transient page.
	return decoded.find('{') != std::string::npos ? key : decoded;
}

// ------------------------------------------------------------------ the catalog

// RemakeText.t reads WikiLoreData's texts as well.
std::string Model::t(const std::string& english) const {
	if (options_.lore && options_.language != "en")
		if (const auto* texts = options_.lore->find("texts"))
			if (const auto* row = texts->find(english); row && row->isArray() && row->array.size() >= 2)
				return row->array[options_.language == "ru" ? 0 : 1].string;
	return text(english, options_.language);
}
std::string Model::loreText(const std::string& english) const { return t(english); }

void Model::add(const std::string& key, const std::string& title, const std::string& category, const std::string& kind, const std::string& value) {
	const auto it = entries_.find(key);
	if (it == entries_.end()) order_.push_back(key);
	else if (!it->second.aliases.empty()) { Entry kept{key, title, category, kind, value, it->second.aliases}; entries_[key] = kept; return; }
	entries_[key] = Entry{key, title, category, kind, value, {}};
}
std::string Model::itemKey(const std::string& raw) const {
	std::string id = wikiPageCanonical(*game_->db, raw);
	if (id.rfind("bp:", 0) == 0) id = id.substr(3);
	const auto info = wikiPageInfo(*game_->db, id);
	return "item/" + uriEncode(info.base == "material" ? id : info.base);
}
std::string Model::knowledgeKey(const std::string& spec) const {
	const std::string id = wikiPageStack(*game_->db, lower(spec)).id;
	if (id.rfind("rune:", 0) == 0) return "rune/" + uriEncode(id.substr(5));
	if (id.rfind("spell:", 0) == 0) return "spell/" + uriEncode(id.substr(6, id.find('{') == std::string::npos ? std::string::npos : id.find('{') - 6));
	return itemKey(id);
}
std::string Model::itemTitle(const std::string& id) const {
	const GameData& game = *game_;
	if (id.rfind("bp:", 0) == 0) {
		const std::string title = wikiPageFirstLine(game.text("instr " + wikiPageUnderscores(id.substr(3))));
		return wikiPageReplace(t("Blueprint: %s"), "%s", !title.empty() ? title : itemTitle(id.substr(3)));
	}
	if (id.rfind("spell:", 0) == 0) return spellTitle(id.substr(6));
	if (id.rfind("keystone:", 0) == 0) return spellTitle(id.substr(9));
	if (id.rfind("rune:", 0) == 0) return spellTitle("");
	const auto i = wikiPageInfo(*game.db, id);
	const std::string base = wikiPageUnderscores(i.base), mat = wikiPageUnderscores(i.material);
	if (i.base == "material") {
		std::string name = wikiPageFirstLine(game.text("material " + mat));
		if (name.empty() && (mat == "troll_green2" || mat == "troll_blue2" || mat == "tiger_hide2")) {
			const std::string parent = wikiPageFirstLine(game.text("material " + mat.substr(0, mat.size() - 1)));
			if (!parent.empty()) name = wikiPageReplace(wikiPageReplace(t("%s (variant %d)"), "%s", parent), "%d", "2");
		}
		return !name.empty() ? name : t("Material");
	}
	const auto withMaterial = [&](std::string name) {
		if (i.mat) {
			const std::string material = itemTitle("material." + i.material);
			if (wikiPageFold(name).find(wikiPageFold(material)) == std::string::npos) name += " · " + material;
		}
		return name;
	};
	const std::string prefix = wikiPagePrefix(i.table);
	for (const std::string& key : {prefix + " " + base + " " + mat, prefix + " " + base}) {
		const std::string name = wikiPageFirstLine(game.text(key));
		if (name.empty()) continue;
		const std::string named = withMaterial(name);
		if (named == "[Must be, but need no translation]" || named == "[Must be, but needs no translation]") {
			if (id == "voodoowand") return t("Doll");
			if (id == "dragonwand") return t("Horn");
		}
		return named;
	}
	const std::string special = wikiPageFirstLine(wikiPageSpecial(game, i));
	if (!special.empty()) return withMaterial(special);
	const std::string recipe = wikiPageFirstLine(game.text("instr " + base));
	if (!recipe.empty() && recipe.find('_') == std::string::npos)
		return recipe + (!i.material.empty() ? " · " + itemTitle("material." + i.material) : std::string());
	std::string title = play::itemTypeText(game, id);
	if (title.empty()) title = t("Item");
	if (!i.material.empty()) title += " · " + itemTitle("material." + i.material);
	return title;
}
std::string Model::spellTitle(const std::string& spell) const {
	const std::string code = spell.substr(0, spell.find('{'));
	std::string title = wikiPageFirstLine(game_->text("spell " + code));
	if (title.empty()) {
		const char* name = wikiPageLookup(WikiPageSpellNames, code);
		title = t(name ? name : "Spell");
	}
	const auto mods = spells::modsOf(spell);
	if (mods.empty()) return title;
	std::vector<std::pair<std::string, int>> counts;
	for (const std::string& mod : mods) {
		const auto it = std::find_if(counts.begin(), counts.end(), [&](const auto& row) { return row.first == mod; });
		if (it == counts.end()) counts.push_back({mod, 1}); else ++it->second;
	}
	std::string names;
	for (const auto& [mod, count] : counts) {
		if (!names.empty()) names += ", ";
		names += runeTitle(mod) + (count > 1 ? " ×" + std::to_string(count) : std::string());
	}
	return title + " (" + names + ")";
}
std::string Model::runeTitle(const std::string& code) const {
	const std::string title = wikiPageFirstLine(game_->text("modifier " + code));
	if (!title.empty()) return title;
	const auto* row = spells::modRow(*game_->db, code);
	const auto formatted = [&](const char* key, const std::string& value) { return wikiPageReplace(wikiPageReplace(t(key), "%s", value), "%d", value); };
	if (code.rfind("ee", 0) == 0) return formatted("Scripted power modifier (%s)", wikiPageNum(row ? Database::number(*row, "value") : 0));
	if (code.size() > 1 && code[0] == 'c' && std::all_of(code.begin() + 1, code.end(), [](char c) { return c >= '0' && c <= '9'; }))
		return formatted("Scripted target modifier (%s)", wikiPageNum(row ? Database::number(*row, "value") : 0));
	const std::string name = row ? Database::text(*row, "name") : std::string();
	if (!name.empty() && std::any_of(std::begin(detail::PageTexts), std::end(detail::PageTexts), [&](const detail::PageText& row) { return name == row.key; })) return t(name);
	int ordinal = 1;
	for (const DbRow& candidate : game_->db->table("spell_modifiers")) { if (&candidate == row) break; ++ordinal; }
	return formatted("Rune %d", std::to_string(ordinal));
}
bool Model::runeListed(const std::string& code) const { return !wikiPageTrim(game_->text("modifier " + code)).empty(); }
std::string Model::runeCode(const std::string& raw) const {
	const std::string spec = lower(wikiPageTrim(raw));
	const auto& table = game_->db->table("spell_modifiers");
	for (const DbRow& row : table)
		if (spec == lower(Database::text(row, "name")) || spec == lower(Database::text(row, "code"))) return lower(Database::text(row, "code"));
	if (spec.empty()) return {};
	std::vector<std::string> candidates;
	std::map<std::string, double> complexity;
	for (const DbRow& row : table) {
		const std::string code = lower(Database::text(row, "code"));
		if (code.rfind(spec, 0) == 0) { candidates.push_back(code); complexity[code] = Database::number(row, "complex"); }
	}
	sortLikeGodot(candidates, [&](const std::string& a, const std::string& b) { return complexity[a] < complexity[b]; });
	return candidates.empty() ? std::string() : candidates[0];
}
std::string Model::authoredName(const std::string& id) const {
	const auto i = wikiPageInfo(*game_->db, id);
	const std::string prefix = wikiPagePrefix(i.table);
	for (const std::string& key : {prefix + " " + wikiPageUnderscores(i.base) + " " + wikiPageUnderscores(i.material), prefix + " " + wikiPageUnderscores(i.base)}) {
		const std::string title = wikiPageFirstLine(game_->text(key));
		if (!title.empty() && title.find('_') == std::string::npos) {
			if (title == "[Must be, but need no translation]" || title == "[Must be, but needs no translation]") {
				if (id == "voodoowand") return t("Doll");
				if (id == "dragonwand") return t("Horn");
			}
			return title;
		}
	}
	return {};
}
void Model::addSpell(const std::string& spell) { add("spell/" + uriEncode(spell), spellTitle(spell), "Spells", "spell", spell); }
std::string Model::guideTitle(const std::string& id) const {
	if (const tutorial::Topic* topic = tutorial::topic(id)) return t(topic->title);
	std::string title;
	const auto source = tutorial::pages(game_->text("tutorial " + id), title);
	if (!source.empty() && !title.empty()) { const std::string read = wikiPageTrim(game_->text("tutor " + title)); if (!read.empty()) return read; }
	return t("Archived hint");
}
void Model::refreshGuides() {
	tutorial::Progress progress;
	for (const std::string& id : options_.metHints) progress[id].insert("encountered");
	for (const std::string& id : tutorial::guideEntries(progress, [&](const std::string& id) {
			std::string title;
			return tutorial::available(id, !tutorial::pages(game_->text("tutorial " + id), title).empty());
		})) {
		if (id == "recent") add("guide/recent", t("Recent hints"), "Getting started", "guide_recent", "");
		else add("guide/" + id, guideTitle(id), "Getting started", "guide", id);
	}
	for (const std::string& id : options_.recentHints) {
		std::string title;
		if (tutorial::available(id, !tutorial::pages(game_->text("tutorial " + id), title).empty()) && !entries_.count("guide/" + id))
			add("guide/" + id, guideTitle(id), "Getting started", "guide", id);
	}
}

void Model::rebuild(const GameData& game, const cut::Data& cut, const Options& options) {
	game_ = &game;cut_ = &cut;options_ = options;
	entries_.clear();order_.clear();ordered_.clear();families_.clear();familyOrder_.clear();fixed_.clear();familyNames_.clear();placeholderNames_.clear();placeholderOrder_.clear();
	creatureNames_.clear();creatureFamilies_.clear();spellCodes_.clear();spellCodeOrder_.clear();unlisted_.clear();quests_.clear();questZones_.clear();questZoneOrder_.clear();links_.clear();seen_.clear();pins_.clear();subtitles_.clear();loreHashes_.clear();
	if (!game.db) return;
	const Database& db = *game.db;
	campaign_ = daylight::parseCampaign(game.text("map.txt"));
	add("home", t("Game wiki"), "Game mechanics", "home", "");
	refreshGuides();
	for (const auto& [key, title] : WikiPageMechanics) add(std::string("mechanics/") + key, t(title), "Game mechanics", "mechanics", key);
	for (const char* table : {"weapons", "armors", "quick_items", "quest_items", "loot_items"}) {
		for (const DbRow& row : db.table(table)) {
			const std::string base = lower(wikiPageTrim(Database::text(row, "name")));
			if (base.empty() || base == "material") continue;
			std::vector<std::string> family;
			const auto materials = shops::materialsFor(db, "bp:" + base);
			if (materials.empty()) family.push_back(base);
			else for (const std::string& material : materials) family.push_back(base + "." + material);
			if (!families_.count(base)) familyOrder_.push_back(base);
			families_[base] = family;
			add(itemKey(base), itemTitle(base), "Items", "item", base);
		}
	}
	for (const DbRow& mat : db.table("materials")) {
		const std::string id = "material." + lower(Database::text(mat, "name"));
		add(itemKey(id), itemTitle(id), "Materials", "material", id);
	}
	for (const DbRow& row : db.table("spell_prototypes")) {
		const std::string code = lower(wikiPageTrim(Database::text(row, "code")));
		if (code.empty()) continue;
		if (spellCodes_.insert(code).second) spellCodeOrder_.push_back(code);
		addSpell(code);
		if (wikiPageTrim(game.text("spell " + code)).empty()) unlisted_.insert("spell/" + uriEncode(code));
	}
	for (const char* table : {"spell_templates", "weapon_spell_templates", "armor_spell_templates"}) {
		for (const DbRow& row : db.table(table)) {
			const std::string code = lower(wikiPageTrim(Database::text(row, "prototype")));
			if (!spellCodes_.count(code)) continue;
			std::string spell = code;
			for (const std::string& spec : wikiPageStrings(row, "required")) {
				const std::string rune = runeCode(spec);
				if (!rune.empty() && spells::constrRuneFits(db, spell.substr(0, spell.find('{')), int(spells::modsOf(spell).size()), rune)) spell = spells::withMod(db, spell, rune);
			}
			addSpell(spell);
		}
	}
	for (const DbRow& row : db.table("spell_modifiers")) {
		const std::string code = lower(wikiPageTrim(Database::text(row, "code")));
		if (code.empty()) continue;
		add("rune/" + uriEncode(code), runeTitle(code), "Runes", "rune", code);
		if (!runeListed(code)) unlisted_.insert("rune/" + uriEncode(code));
	}
	std::map<std::string, int> counts;
	for (const DbRow& row : db.table("monster_prototypes")) {
		const std::string value = lower(Database::text(row, "name"));
		std::string title = game.unitTitle(value);
		if (title.empty()) title = t("Creature");
		creatureNames_[value] = title;
		creatureFamilies_[title].push_back(value);
		++counts[title];
	}
	for (const DbRow& row : db.table("monster_prototypes")) {
		const std::string value = lower(Database::text(row, "name"));
		std::string title = creatureNames_[value];
		if (counts[title] > 1) {
			const auto& family = creatureFamilies_[title];
			title = wikiPageReplace(wikiPageReplace(t("%s (variant %d)"), "%s", title), "%d", std::to_string(std::find(family.begin(), family.end(), value) - family.begin() + 1));
		}
		add("creature/" + uriEncode(value), title, "Creatures", "creature", value);
	}
	prepareItems();
	indexWorld();
	addCut();
	addLore();
	for (const std::string& key : order_) {
		const Entry& entry = entries_[key];
		if (unlisted_.count(key) || (entry.kind == "spell" && entry.value.find('{') != std::string::npos)) continue;
		ordered_.push_back(key);
	}
	sortLikeGodot(ordered_, [&](const std::string& a, const std::string& b) { return naturalCompare(entries_.at(a).title, entries_.at(b).title) < 0; });
	buildKnowledge();
	connectLore();
}

void Model::prepareItems() {
	const Database& db = *game_->db;
	std::map<std::string, std::vector<std::string>> owners, worn;
	for (const DbRow& creature : db.table("monster_prototypes")) {
		for (const std::string& spec : wikiPageStrings(creature, "wears")) {
			const std::string id = wikiPagePlain(wikiPageCanonical(db, wikiPageStack(db, lower(spec)).id));
			const std::string base = wikiPageInfo(db, id).base;
			const std::string owner = game_->unitTitle(lower(Database::text(creature, "name")));
			if (!owner.empty()) { auto& list = owners[base]; if (std::find(list.begin(), list.end(), owner) == list.end()) list.push_back(owner); }
			auto& list = worn[base];
			if (std::find(list.begin(), list.end(), id) == list.end()) list.push_back(id);
		}
	}
	int unnamed = 0;
	for (const std::string& key : order_) {
		Entry& entry = entries_[key];
		if (entry.kind != "item") continue;
		const std::string base = entry.value;
		std::string name = wikiPageFirstLine(game_->text("instr " + wikiPageUnderscores(base)));
		const auto info = wikiPageInfo(db, base);
		const bool craftable = info.row && shops::hasBlueprint(info.table, *info.row) && !name.empty() && name.find('_') == std::string::npos;
		std::string fixedName;
		if (!craftable) {
			std::vector<std::string> choices;
			for (const std::string& id : families_[base]) if (!authoredName(id).empty()) choices.push_back(id);
			if (choices.empty()) { const auto it = worn.find(base); if (it != worn.end()) choices = it->second; }
			if (choices.empty()) choices.push_back(families_[base][0]);
			families_[base] = {choices[0]};
			fixed_[base] = choices[0];
			fixedName = authoredName(choices[0]);
		}
		if (!fixedName.empty()) entry.title = fixedName;
		else if (name.find('_') != std::string::npos) {
			++unnamed;
			entry.title = wikiPageReplace(wikiPageReplace(t("%s (variant %d)"), "%s", play::itemTypeText(*game_, base)), "%d", std::to_string(unnamed));
			if (!placeholderNames_.count(name)) placeholderOrder_.push_back(name);
			placeholderNames_[name] = entry.title;
			// Every placeholder token of the recipe's own text: [A-Za-z][A-Za-z0-9]*(_[A-Za-z0-9]+)+
			const std::string flavor = play::itemFlavor(*game_, "bp:" + base);
			for (size_t at = 0; at < flavor.size();) {
				const auto alpha = [](char c) { return std::isalpha((unsigned char)c) != 0; };
				const auto alnum = [](char c) { return std::isalnum((unsigned char)c) != 0; };
				if (!alpha(flavor[at])) { ++at; continue; }
				size_t end = at;
				while (end < flavor.size() && alnum(flavor[end])) ++end;
				size_t tail = end;
				while (tail + 1 < flavor.size() && flavor[tail] == '_' && alnum(flavor[tail + 1])) { ++tail; while (tail < flavor.size() && alnum(flavor[tail])) ++tail; }
				if (tail != end) {
					const std::string token = flavor.substr(at, tail - at);
					if (!placeholderNames_.count(token)) placeholderOrder_.push_back(token);
					placeholderNames_[token] = entry.title;
				}
				at = tail;
			}
			unlisted_.insert(key);
		} else if (!name.empty()) entry.title = name;
		else if (owners.count(base) && (" " + base + " ").find(" special ") != std::string::npos && base.find(" special ") != std::string::npos) {
			name = wikiPageFirstLine(game_->text("instr " + wikiPageUnderscores(wikiPageReplace(base, " special ", " "))));
			if (!name.empty() && name.find('_') == std::string::npos) {
				std::string joined;
				for (const std::string& owner : owners[base]) joined += (joined.empty() ? "" : ", ") + owner;
				entry.title = joined + " · " + name;
			}
		} else if (entry.title == play::itemTypeText(*game_, base)) {
			++unnamed;
			entry.title = wikiPageReplace(wikiPageReplace(t("%s (variant %d)"), "%s", entry.title), "%d", std::to_string(unnamed));
			unlisted_.insert(key);
		}
		familyNames_[base] = entry.title;
	}
}

void Model::indexWorld() {
	const GameData& game = *game_;
	const Database& db = *game.db;
	for (const auto& zone : campaign_.zones) {
		if (zone.type == "edge" || zone.mpr.empty()) continue;
		const std::string title = wikiPageFirstLine(game.text("zone " + zone.id));
		if (title.empty()) continue;
		add("map/" + uriEncode(zone.id), title, "Maps", "map", zone.id);
	}
	std::vector<std::string> ids;
	std::set<std::string> known;
	const auto note = [&](const std::string& id) { if (known.insert(id).second) ids.push_back(id); };
	if (game.textArchive())
		for (const std::string& name : game.textArchive()->directoryOrder())
			if (name.rfind("quest ", 0) == 0) note(name.substr(6));
	for (const DbRow& row : db.table("quests")) note(lower(Database::text(row, "name")));
	for (const auto& quest : options_.sideQuests) note(quest.id);
	const auto addQuestZone = [&](const std::string& quest, const std::string& zone) {
		if (!questZones_.count(quest)) questZoneOrder_.push_back(quest);
		auto& zones = questZones_[quest];
		if (std::find(zones.begin(), zones.end(), zone) == zones.end()) zones.push_back(zone);
	};
	for (const std::string& id : ids) {
		std::string text = game.text("quest " + id);
		const sidequests::Quest* side = nullptr;
		for (const auto& quest : options_.sideQuests) if (quest.id == id) side = &quest;
		play::QuestDoc doc;
		if (!text.empty()) doc = play::parseQuestDoc(text);
		else if (side) doc = side->document;
		if (doc.title.empty()) continue;
		quests_[id] = Quest{doc, db.find("quests", id), side};
		add("quest/" + uriEncode(id), doc.title, "Quests", "quest", id);
		if (side)
			for (const auto& zone : campaign_.zones)
				if (lower(zone.mpr) == lower(side->mpr)) { addQuestZone(id, zone.id); break; }
	}
	std::set<std::string> seen;
	for (const auto& zone : campaign_.zones) {
		const std::string mob = lower(zone.mob);
		if (mob.empty() || !seen.insert(mob).second) continue;
		const auto record = cut_->maps.find(mob);
		if (record == cut_->maps.end()) continue;
		const std::string& script = record->second.script;
		const auto word = [](char c) { return std::isalnum((unsigned char)c) != 0 || c == '_'; };
		for (size_t at = script.find("q."); at != std::string::npos;) {
			size_t a = at + 2, b = a;
			while (b < script.size() && word(script[b])) ++b;
			if (b == a || b >= script.size() || script[b] != '.') { at = script.find("q.", at + 1); continue; }
			size_t c = b + 1, d = c;
			while (d < script.size() && word(script[d])) ++d;
			if (d == c) { at = script.find("q.", at + 1); continue; }
			const std::string location = script.substr(a, b - a), quest = script.substr(c, d - c);
			if (entries_.count("map/" + uriEncode(location)) && quests_.count(quest)) addQuestZone(quest, location);
			at = script.find("q.", d);
		}
	}
}

void Model::addCut() {
	add("cut/overview", t("Cut content"), "Cut content", "cut", "");
	for (const std::string& figure : cut_->figures) add("cut/figure/" + uriEncode(figure), figureTitle(figure), "Cut content", "cut_figure", figure);
	for (const auto& palette : cut_->palettes) add("cut/palette/" + uriEncode(palette.texture), paletteTitle(palette.texture), "Cut content", "cut_palette", palette.texture);
	for (const auto& face : cut_->faces) add("cut/face/" + uriEncode(face.id), faceTitle(face.id), "Cut content", "cut_face", face.id);
	for (const auto& model : cut_->itemModels) add("cut/item/" + uriEncode(model.model), itemModelTitle(model.model), "Cut content", "cut_item_model", model.model);
	if ((assets().figures && assets().figures->has("unmobi.mod")) || (assets().menus && assets().menus->has("unmobi.mod"))) add("figure/unmobi", t("Messenger bird"), "Creatures", "figure", "unmobi");
}
std::string Model::figureTitle(const std::string& figure) const {
	for (const auto& note : WikiPageFigures) if (figure == note.name) return t(note.title);
	const auto at = std::find(cut_->figures.begin(), cut_->figures.end(), figure);
	return wikiPageReplace(t("Unused creature model %d"), "%d", std::to_string(at - cut_->figures.begin() + 1));
}
std::string Model::paletteTitle(const std::string& texture) const {
	if (const char* name = wikiPageLookup(WikiPagePalettes, texture)) return t(name);
	const cut::Palette* info = nullptr;
	for (const auto& palette : cut_->palettes) if (palette.texture == texture) info = &palette;
	if (!info) return {};
	const char* species = wikiPageLookup(WikiPageSpecies, info->race);
	std::string word = species ? t(species) : game_->unitTitle(info->prototype);
	if (word.empty()) word = t("Creature");
	int series = 0;
	for (const auto& other : cut_->palettes) { if (other.race == info->race) ++series; if (other.texture == texture) break; }
	return wikiPageReplace(wikiPageReplace(t("%s: unused colour %d"), "%s", word), "%d", std::to_string(series));
}
std::string Model::faceTitle(const std::string& id) const {
	const cut::Face* info = nullptr;
	for (const auto& face : cut_->faces) if (face.id == id) info = &face;
	if (!info) return {};
	int series = 0;
	for (const auto& other : cut_->faces) { if (other.mask == info->mask) ++series; if (other.id == id) break; }
	return wikiPageReplace(t(info->mask == "unhufe" ? "Unused female face %d" : "Unused male face %d"), "%d", std::to_string(series));
}
std::string Model::itemModelTitle(const std::string& model) const {
	const char* own = wikiPageLookup(WikiPageItemModels, model);
	const std::string name = own ? t(own) : t("Unused item model");
	int same = 0, index = 0;
	for (const auto& other : cut_->itemModels) {
		const char* theirs = wikiPageLookup(WikiPageItemModels, other.model);
		if ((own ? std::string(own) : std::string()) == (theirs ? std::string(theirs) : std::string())) { ++same; if (other.model == model) index = same; }
	}
	return same > 1 ? wikiPageReplace(wikiPageReplace(t("%s (variant %d)"), "%s", name), "%d", std::to_string(index)) : name;
}
bool Model::placedCreature(const std::string& proto) const {
	return cut_->placed.count(proto) || cut_->scripts.find("\"" + proto + "\"") != std::string::npos || proto == "mainmenu" || proto == "human hero";
}
std::vector<std::string> Model::appearanceChoices(const std::string& proto) const {
	std::vector<std::string> out;
	const auto it = cut_->counts.find(proto);
	if (it == cut_->counts.end()) return out;
	for (const auto& [texture, count] : it->second) out.push_back(texture);
	std::sort(out.begin(), out.end(), [&](const std::string& a, const std::string& b) {
		const int ca = it->second.at(a), cb = it->second.at(b);
		return ca > cb || (ca == cb && a < b);
	});
	if (out.size() < 2) out.clear();
	return out;
}
std::string Model::appearanceLabel(const std::string& proto, const std::string& texture) const {
	const auto choices = appearanceChoices(proto);
	return wikiPageReplace(t("Appearance %d"), "%d", std::to_string(std::find(choices.begin(), choices.end(), texture) - choices.begin() + 1));
}
std::string Model::templateFor(const std::string& proto) const {
	const auto it = cut_->figureOf.find(proto);
	return it == cut_->figureOf.end() ? std::string() : it->second;
}

void Model::addLore() {
	if (!options_.lore) return;
	const auto* campaigns = options_.lore->find("campaigns");
	const auto* records = campaigns ? campaigns->find(options_.campaign) : nullptr;
	if (!records) return;
	for (const std::string& key : records->order) {
		const modjson::Value& row = records->object.at(key);
		const std::string kind = row.find("kind") ? row.find("kind")->string : "";
		if (kind == "map") continue;
		const std::string nameKey = row.find("name_key") ? row.find("name_key")->string : "";
		std::string title;
		if (kind == "character") {
			const std::string installed = wikiPageTrim(game_->text(nameKey));
			std::string stripped = installed;
			stripped.erase(std::remove(stripped.begin(), stripped.end(), '\r'), stripped.end());
			const std::string hash = fingerprint(wikiPageTrim(stripped));
			bool matches = false;
			if (const auto* hashes = row.find("name_hashes")) for (const auto& value : hashes->array) matches = matches || value.string == hash;
			title = installed;
			if (matches) if (const auto* names = row.find("names")) if (const auto* name = names->find(options_.language)) title = name->string;
		} else title = wikiPageFirstLine(game_->text(nameKey));
		if (title.empty()) continue;
		add(key, title, kind == "character" ? "Characters" : "Allods", kind, row.find("id") ? row.find("id")->string : "");
		if (kind == "character") {
			auto& aliases = entries_[key].aliases;
			if (const auto* names = row.find("names")) for (const auto& [language, name] : names->object) aliases.push_back(name.string);
			if (const auto* names = row.find("alias_names")) for (const auto& [language, name] : names->object) aliases.push_back(name.string);
		}
	}
}
std::string Model::loreSourceText(const std::string& key) const {
	const auto* all = options_.lore->find("sources");
	const auto* sources = all ? all->find(options_.campaign) : nullptr;
	const auto* source = sources ? sources->find(key) : nullptr;
	if (source)
		if (const auto* script = source->find("script")) {
			const auto record = cut_->maps.find(lower(script->string));
			return record == cut_->maps.end() ? std::string() : record->second.rawScript;
		}
	return assets().text(key);
}
bool Model::sectionMatches(const modjson::Value& section) const {
	const auto* all = options_.lore->find("sources");
	const auto* sources = all ? all->find(options_.campaign) : nullptr;
	const auto* keys = section.find("sources");
	if (!sources || !keys) return true;
	for (const auto& keyValue : keys->array) {
		const std::string& key = keyValue.string;
		auto cached = loreHashes_.find(key);
		if (cached == loreHashes_.end()) {
			std::string text = loreSourceText(key);
			text.erase(std::remove(text.begin(), text.end(), '\r'), text.end());
			cached = loreHashes_.emplace(key, fingerprint(wikiPageTrim(text))).first;
		}
		const auto* source = sources->find(key);
		const auto* hashes = source ? source->find("hashes") : nullptr;
		bool found = false;
		if (hashes) for (const auto& hash : hashes->array) found = found || hash.string == cached->second;
		if (!found) return false;
	}
	return true;
}

// ------------------------------------------------------------------ relationships

void Model::link(const std::string& from, const std::string& relation, const std::string& to, const std::string& detail) {
	if (!entries_.count(from) || !entries_.count(to) || from == to) return;
	if (!seen_.insert(from + "\n" + relation + "\n" + to + "\n" + detail).second) return;
	links_[from].push_back({relation, to, detail, {}});
}
void Model::pin(const std::string& mapKey, const std::string& target, float px, float py, int width, int height, const std::string& kind) {
	if (width <= 0 || height <= 0 || !entries_.count(target)) return;
	const float x = px / (32.0f * width), y = 1.0f - py / (32.0f * height);
	if (x < 0 || x > 1 || y < 0 || y > 1) return;
	pins_[mapKey].push_back({target, entries_[target].title, kind, x, y});
}
void Model::buildKnowledge() {
	const GameData& game = *game_;
	const Database& db = *game.db;
	for (const std::string& key : order_) {
		const Entry& entry = entries_[key];
		subtitles_[key] = t(entry.category);
		if (entry.kind == "item") {
			const std::string type = browse::itemSubcategory(db, entry.value);
			const char* label = "Other items";
			for (const auto& [id, name] : WikiPageItemTypes) if (type == id) label = name;
			subtitles_[key] = t(label);
			for (const std::string& id : variantsFor(key)) {
				if (id.rfind("bp:", 0) == 0) continue;
				const auto info = wikiPageInfo(db, id);
				if (info.mat) link(itemKey("material." + info.material), "material", key);
			}
		} else if (entry.kind == "creature") {
			const DbRow* row = db.find("monster_prototypes", entry.value);
			if (!row) continue;
			subtitles_[key] += " · " + t("Health") + " " + wikiPageNum(Database::number(*row, "hp"));
			for (const char* field : {"wears", "items"})
				for (const std::string& spec : wikiPageStrings(*row, field)) link(knowledgeKey(spec), std::string(field) == "wears" ? "equipped" : "carried", key);
			for (const char* field : {"weapon", "second_weapon"})
				if (const std::string spec = Database::text(*row, field); !spec.empty()) link(knowledgeKey(spec), "equipped", key);
			for (std::string spec : wikiPageStrings(*row, "spells")) {
				spec.erase(std::remove(spec.begin(), spec.end(), ' '), spec.end());
				spec = lower(spec);
				link("spell/" + uriEncode(spec.substr(0, spec.find('{'))), "cast", key);
			}
		}
	}
	const shops::Edition edition = game.officialAstral ? shops::Edition::Astral : shops::Edition::Campaign;
	for (const auto& zone : campaign_.zones) {
		const std::string key = "map/" + uriEncode(zone.id);
		if (!entries_.count(key)) continue;
		const std::string island = game.text("allod " + zone.allod);
		const std::string islandName = island.substr(0, island.find('\n'));
		subtitles_[key] = t("Maps") + " · " + t(zone.type == "brief" ? "Camp" : "Exploration") + (!islandName.empty() ? " · " + islandName : std::string());
		for (const auto& exit : zone.exits) {
			std::vector<std::string> pending = {exit.to};
			std::set<std::string> visited = {zone.id};
			for (size_t at = 0; at < pending.size(); ++at) {
				const std::string dest = pending[at];
				if (!visited.insert(dest).second) continue;
				const std::string destination = "map/" + uriEncode(dest);
				if (entries_.count(destination)) {
					link(key, "exit", destination);
					if (exit.hasDeployRect) pin(key, destination, (exit.deployRect[0] + exit.deployRect[2]) * .5f, (exit.deployRect[1] + exit.deployRect[3]) * .5f, zone.sectorsX, zone.sectorsY, "exit");
					continue;
				}
				if (const auto* next = campaign_.zone(dest)) for (const auto& edge : next->exits) pending.push_back(edge.to);
			}
		}
		const std::string mob = lower(zone.mob);
		if (mob.empty()) continue;
		const auto record = cut_->maps.find(mob);
		if (record == cut_->maps.end()) continue;
		for (const auto& unit : record->second.units) {
			const std::string creature = "creature/" + uriEncode(lower(unit.prototype));
			if (!entries_.count(creature)) continue;
			link(creature, "location", key);
			link(key, "inhabitant", creature);
			pin(key, creature, unit.x, unit.y, zone.sectorsX, zone.sectorsY, "inhabitant");
			for (const auto* list : {&unit.questItems, &unit.quickItems})
				for (const std::string& spec : *list) {
					const std::string item = knowledgeKey(spec);
					link(item, "item_location", key, entries_[creature].title);
					link(item, "carried", creature);
				}
		}
		// Topics name both the actual trader and the authored shop record.
		std::string script = record->second.rawScript;
		for (size_t at = 0; at + 1 < script.size();) {
			if (script[at] == '/' && script[at + 1] == '*') {
				const size_t end = script.find("*/", at + 2);
				if (end == std::string::npos) { at += 2; continue; }  // regex: no closing, not a comment
				script.erase(at, end + 2 - at);
			} else if (script[at] == '/' && script[at + 1] == '/') {
				const size_t end = script.find('\n', at);
				script.erase(at, end == std::string::npos ? std::string::npos : end - at);
			} else ++at;
		}
		const std::string folded = lower(script);
		const auto word = [](char c) { return std::isalnum((unsigned char)c) != 0 || c == '_'; };
		for (size_t at = folded.find("b."); at != std::string::npos;) {
			size_t a = at + 2, b = a;
			while (b < folded.size() && word(folded[b])) ++b;
			if (b == a || folded.compare(b, 7, ".constr") != 0) { at = folded.find("b.", at + 1); continue; }
			size_t c = b + 7;
			if (c < folded.size() && folded[c] == '_') ++c;
			if (c >= folded.size() || folded[c] < '1' || folded[c] > '5') { at = folded.find("b.", at + 1); continue; }
			const int shop = folded[c] - '0';
			const std::string name = folded.substr(a, b - a);
			at = folded.find("b.", c + 1);
			std::string trader;
			for (const auto& unit : record->second.units) if (lower(unit.name) == name) trader = game.unitTitle(lower(unit.prototype));
			const shops::Lists lists = shops::lists(db, shop, shops::Sold{}, edition);
			const auto stock = [&](const std::string& target) { link(target, "stock", key, trader); };
			if (shops::sellsItems(shop, edition)) {
				for (const DbRow* row : lists.weapons) if (shops::hasBlueprint("weapons", *row)) stock(itemKey(lower(Database::text(*row, "name"))));
				for (const DbRow* row : lists.armors) if (shops::hasBlueprint("armors", *row)) stock(itemKey(lower(Database::text(*row, "name"))));
				for (const DbRow* row : lists.quick) if (shops::hasBlueprint("quick_items", *row)) stock(itemKey(lower(Database::text(*row, "name"))));
				for (const DbRow* row : lists.materials) stock(itemKey("material." + lower(Database::text(*row, "name"))));
			}
			if (shops::sellsSpells(shop, edition)) {
				for (const DbRow* row : lists.protos) stock("spell/" + uriEncode(lower(Database::text(*row, "code"))));
				for (const DbRow* row : lists.mods) stock("rune/" + uriEncode(lower(Database::text(*row, "code"))));
			}
		}
	}
	for (const std::string& quest : questZoneOrder_) {
		const std::string key = "quest/" + uriEncode(quest);
		for (const std::string& zone : questZones_[quest]) {
			const std::string mapKey = "map/" + uriEncode(zone);
			link(key, "location", mapKey);
			link(mapKey, "quest", key);
			if (entries_.count(mapKey)) subtitles_[key] = t("Quests") + " · " + entries_[mapKey].title;
			const auto areas = campaign_.questAreas.find(quest);
			if (areas != campaign_.questAreas.end())
				if (const auto* record = campaign_.zone(zone))
					for (const Vec2& p : areas->second) pin(mapKey, key, p.x, p.y, record->sectorsX, record->sectorsY, "quest");
		}
	}
	for (const auto& quest : options_.sideQuests) {
		const std::string key = "quest/" + uriEncode(quest.id);
		for (const std::string& spec : quest.completeGive) { const std::string item = knowledgeKey(spec); link(item, "reward", key); link(key, "reward_item", item); }
		for (const std::string& spec : quest.completeTake) { const std::string item = knowledgeKey(spec); link(item, "required", key); link(key, "required_item", item); }
	}
}
void Model::connectLore() {
	if (!options_.lore) return;
	const auto* campaigns = options_.lore->find("campaigns");
	const auto* records = campaigns ? campaigns->find(options_.campaign) : nullptr;
	if (!records) return;
	const auto allodKey = [](const std::string& id) { return "allod/" + uriEncode(id == "gipat2" ? std::string("gipat") : id); };
	for (const std::string& key : records->order) {
		const modjson::Value& row = records->object.at(key);
		if (!entries_.count(key)) continue;
		const std::string kind = row.find("kind") ? row.find("kind")->string : "";
		if (kind == "character") {
			const auto* role = row.find("role");
			subtitles_[key] = loreText(role ? role->string : "Characters");
			if (const auto* locations = row.find("locations"))
				for (const auto& location : locations->array) {
					const std::string mapKey = "map/" + uriEncode(location.string);
					link(key, "location", mapKey);
					link(mapKey, "people", key);
					if (const auto* zone = campaign_.zone(location.string)) link(allodKey(zone->allod), "people", key);
				}
			if (const auto* prototypes = row.find("prototypes"))
				for (const auto& prototype : prototypes->array) {
					const std::string creature = "creature/" + uriEncode(prototype.string);
					link(key, "model", creature);
					link(creature, "biography", key);
				}
		}
		if (const auto* sections = row.find("sections"))
			for (const auto& section : sections->array) {
				if (!sectionMatches(section)) continue;
				const std::string& text = section.find("text")->string;
				for (size_t at = text.find("[[character/"); at != std::string::npos; at = text.find("[[character/", at + 2)) {
					const size_t end = text.find("]]", at);
					if (end == std::string::npos) break;
					std::string target = text.substr(at + 2, end - at - 2);
					target = target.substr(0, target.find('|'));
					link(key, "person", target);
					if (kind == "character") link(target, "person", key);
				}
			}
	}
	for (const auto& zone : campaign_.zones) link(allodKey(zone.allod), "region", "map/" + uriEncode(zone.id));
}
std::string Model::knowledgeHtml(const std::string& key) const {
	const auto edges = links_.find(key);
	if (edges == links_.end()) return {};
	std::string out;
	for (const auto& [relation, label] : WikiPageLabels) {
		std::vector<std::string> ids;
		std::map<std::string, const Edge*> byId;
		for (const Edge& edge : edges->second) {
			if (edge.relation != relation) continue;
			const std::string id = std::to_string(ids.size());
			ids.push_back(id);
			byId[id] = &edge;
		}
		if (ids.empty()) continue;
		sortLikeGodot(ids, [&](const std::string& a, const std::string& b) { return naturalCompare(entries_.at(byId[a]->key).title, entries_.at(byId[b]->key).title) < 0; });
		const std::string id = relation;
		if (id == "material" || id == "quest" || id == "exit") continue;
		out += wikiPageHeading(t(label));
		if (id == "stock") out += wikiPageParagraph(t("This trader can generate this stock. Selection, materials and availability vary; this is not a live shop inventory."));
		if (id == "equipped" || id == "carried" || id == "item_location") out += wikiPageParagraph(t("Authored equipment and carried items are references, not guaranteed drops. Scripts and quest state can change availability."));
		if (id == "location") out += wikiPageParagraph(t("These locations come from original records. Scripts may move or hide a character."));
		std::vector<std::vector<std::string>> rows;
		const bool single = id == "biography" || id == "people" || id == "person" || id == "region" || id == "model";
		for (const std::string& at : ids) {
			const Edge& edge = *byId[at];
			if (single) rows.push_back({wikiPageLink(edge.key, entries_.at(edge.key).title)});
			else rows.push_back({wikiPageLink(edge.key, entries_.at(edge.key).title), wikiPageEsc(edge.detail)});
		}
		out += single ? wikiPageTable({t("Related page")}, rows) : wikiPageTable({t("Related page"), t("Details")}, rows);
	}
	return out;
}

// ------------------------------------------------------------------ the pages

std::vector<std::string> Model::variantsFor(const std::string& key) const {
	std::vector<std::string> out;
	const auto it = entries_.find(key);
	if (it == entries_.end()) return out;
	if (it->second.kind == "creature") return appearanceChoices(it->second.value);
	if (it->second.kind != "item") return out;
	const std::string& base = it->second.value;
	const auto family = families_.find(base);
	if (family != families_.end()) out = family->second; else out.push_back(base);
	const auto info = wikiPageInfo(*game_->db, base);
	if (!fixed_.count(base) && info.row && shops::hasBlueprint(info.table, *info.row)) out.push_back("bp:" + base);
	return out;
}
std::string Model::displayItemTitle(const std::string& id) const {
	const std::string spell = shops::spellOf(id);
	if (!spell.empty()) return displayItemTitle(wikiPagePlain(id)) + " · " + spellTitle(spell);
	if (id.rfind("bp:", 0) == 0) {
		const auto named = familyNames_.find(id.substr(3));
		return wikiPageReplace(t("Blueprint: %s"), "%s", named != familyNames_.end() ? named->second : itemTitle(id.substr(3)));
	}
	const auto info = wikiPageInfo(*game_->db, id);
	const auto named = familyNames_.find(info.base);
	if (fixed_.count(info.base)) return named != familyNames_.end() ? named->second : itemTitle(id);
	std::string title = itemTitle(id);
	const std::string generic = play::itemTypeText(*game_, id);
	if (named != familyNames_.end() && (title == generic || title.rfind(generic + " · ", 0) == 0)) {
		title = named->second;
		if (!info.material.empty()) title += " · " + itemTitle("material." + info.material);
	}
	return title;
}
std::string Model::versionLabel(const std::string& key, const std::string& id) const {
	const auto it = entries_.find(key);
	if (it == entries_.end()) return {};
	if (it->second.kind == "creature") return appearanceLabel(it->second.value, id);
	if (id.rfind("bp:", 0) == 0) return t("Blueprint");
	const auto info = wikiPageInfo(*game_->db, id);
	if (info.mat) return itemTitle("material." + info.material);
	return displayItemTitle(id);
}
std::string Model::versionTitle(const std::string& key) const {
	const auto it = entries_.find(key);
	return t(it != entries_.end() && it->second.kind == "creature" ? "Appearance" : "Material / version");
}
bool Model::craftable(const std::string& key) const {
	const auto it = entries_.find(key);
	return it != entries_.end() && it->second.kind == "item" && !fixed_.count(it->second.value) && shops::validBlueprint(*game_->db, "bp:" + it->second.value);
}
const std::vector<Pin>* Model::pins(const std::string& key) const {
	const auto it = pins_.find(key);
	return it == pins_.end() ? nullptr : &it->second;
}
std::vector<std::string> Model::listed(const std::string& category, const std::string& subcategory) const {
	std::vector<std::string> out;
	for (const std::string& key : ordered_) {
		const Entry& entry = entries_.at(key);
		if (category != "All pages" && entry.category != category) continue;
		if (!subcategory.empty() && (entry.kind != "item" || browse::itemSubcategory(*game_->db, entry.value) != subcategory)) continue;
		out.push_back(key);
	}
	// catalog.search: its own sort over the listed order, all scores equal.
	sortLikeGodot(out, [&](const std::string& a, const std::string& b) { return naturalCompare(entries_.at(a).title, entries_.at(b).title) < 0; });
	return out;
}
std::string Model::addVariant(const std::string& spell) {
	const std::string code = spell.substr(0, spell.find('{'));
	if (!spellCodes_.count(code)) return {};
	const auto mods = spells::modsOf(spell);
	if (int(mods.size()) > spells::MaxMods) return {};
	std::string built = code;
	for (const std::string& mod : mods) {
		if (!spells::constrRuneFits(*game_->db, code, int(spells::modsOf(built).size()), mod)) return {};
		built = spells::withMod(*game_->db, built, mod);
	}
	addSpell(built);
	return "spell/" + uriEncode(built);
}
std::string Model::itemLink(const std::string& id, const std::string& title) const { return wikiPageLink(itemKey(id) + "?version=" + uriEncode(id), title); }
std::string Model::spellLink(const std::string& spell) {
	const std::string key = "spell/" + uriEncode(spell);
	if (!entries_.count(key)) addSpell(spell);
	return wikiPageLink(key, spellTitle(spell));
}
Preview Model::mapPreview(const std::string& id) const {
	Preview out;
	const auto* zone = campaign_.zone(id);
	if (!zone) return out;
	const std::string texture = lower(!zone->objtex.empty() ? zone->objtex : zone->minimap);
	if (!texture.empty() && assets().textures && assets().textures->has(texture + ".mmp")) {
		out.kind = "map";out.value = texture;out.width = zone->sectorsX;out.height = zone->sectorsY;
	} else if (zone->type == "brief" && !zone->mpr.empty()) {
		out.kind = "scene";out.value = id;
	}
	return out;
}
Preview Model::itemPreview(const std::string& value) const {
	Preview out;
	out.kind = "item";out.value = value;
	// WikiCatalog.preview_descriptor: a skin made for this exact model, including female costumes;
	// a representative material is labelled, and none at all shows no picture.
	const auto hasLayer = [&](const std::string& mask, const std::string& layer) {
		return (assets().redress && assets().redress->has(mask + layer + ".mmp")) || (assets().textures && assets().textures->has(layer + ".mmp"));
	};
	const auto look = hud::itemLook(*game_->db, assets().redress.get(), assets().textures.get(), value);
	if (look.layer.empty()) return out;
	// Items.look: a prototype whose figure is not in the data has no look at all, and the pane stays, empty.
	if (assets().figures && !assets().figures->has(look.model + ".fig") && !assets().figures->has(look.model + ".mod")) return out;
	if (hasLayer("unhuma", look.layer)) return out;
	if (hasLayer("unhufe", look.layer)) { out.mask = "unhufe";out.layer = look.layer;return out; }
	const auto info = wikiPageInfo(*game_->db, value);
	for (const std::string& material : shops::materialsFor(*game_->db, "bp:" + info.base)) {
		const auto candidate = hud::itemLook(*game_->db, assets().redress.get(), assets().textures.get(), info.base + "." + material);
		if (candidate.model != look.model || candidate.layer.empty()) continue;
		for (const char* mask : {"unhuma", "unhufe"})
			if (hasLayer(mask, candidate.layer)) { out.mask = mask;out.layer = candidate.layer;out.representative = true;return out; }
	}
	return Preview{};
}
Preview Model::lorePreview(const std::string& key) const {
	Preview out;
	if (!options_.lore) return out;
	const auto* campaigns = options_.lore->find("campaigns");
	const auto* records = campaigns ? campaigns->find(options_.campaign) : nullptr;
	const auto* row = records ? records->find(key) : nullptr;
	if (!row) return out;
	if (const auto* prototypes = row->find("prototypes"))
		for (const auto& prototype : prototypes->array)
			if (game_->db->find("monster_prototypes", prototype.string)) { out.kind = "creature";out.value = prototype.string;return out; }
	if (row->find("kind") && row->find("kind")->string == "allod") {
		out.kind = "allod";
		std::string nameKey = row->find("name_key") ? row->find("name_key")->string : "";
		out.value = nameKey.rfind("allod ", 0) == 0 ? nameKey.substr(6) : nameKey;
	}
	return out;
}
std::string Model::mapPage(const std::string& id) const {
	const auto* zone = campaign_.zone(id);
	const std::string text = game_->text("zone " + id);
	std::string out = text.find('\n') != std::string::npos ? wikiPageParagraph(text.substr(text.find('\n') + 1)) : std::string();
	out += loreHtml("map/" + uriEncode(id));
	const std::string allodId = zone ? zone->allod : std::string();
	const std::string allod = wikiPageFirstLine(game_->text("allod " + allodId));
	const std::string islandKey = "allod/" + uriEncode(allodId == "gipat2" ? std::string("gipat") : allodId);
	if (!allod.empty()) out += wikiPageTable({t("Property"), t("Value")}, {{wikiPageEsc(t("Island")), entries_.count(islandKey) ? wikiPageLink(islandKey, allod) : wikiPageEsc(allod)}});
	std::vector<std::string> pending;
	if (zone) for (const auto& exit : zone->exits) pending.push_back(exit.to);
	std::set<std::string> visited = {id};
	std::vector<std::vector<std::string>> routes;
	for (size_t at = 0; at < pending.size(); ++at) {
		const std::string destination = pending[at];
		if (!visited.insert(destination).second) continue;
		const std::string key = "map/" + uriEncode(destination);
		if (entries_.count(key)) { routes.push_back({wikiPageLink(key, entries_.at(key).title)}); continue; }
		if (const auto* next = campaign_.zone(destination)) for (const auto& exit : next->exits) pending.push_back(exit.to);
	}
	if (!routes.empty()) out += wikiPageHeading(t("Connected locations")) + wikiPageTable({t("Maps")}, routes);
	std::vector<std::vector<std::string>> quests;
	for (const std::string& quest : questZoneOrder_) {
		const auto& zones = questZones_.at(quest);
		if (std::find(zones.begin(), zones.end(), id) != zones.end()) {
			const std::string key = "quest/" + uriEncode(quest);
			quests.push_back({wikiPageLink(key, entries_.at(key).title)});
		}
	}
	if (!quests.empty()) out += wikiPageHeading(t("Quests")) + wikiPageTable({t("Quests")}, quests);
	return out;
}
std::string Model::questPage(const std::string& id) const {
	const Quest& quest = quests_.at(id);
	// JournalPanel._parse keeps a space after each line.
	std::string out = wikiPageParagraph(quest.doc.text.empty() ? std::string() : quest.doc.text + " ");
	if (!quest.doc.objectives.empty()) {
		out += wikiPageHeading(t("Objectives"));
		for (const auto& [number, objective] : quest.doc.objectives) out += wikiPageParagraph(objective.title);
	}
	std::vector<std::vector<std::string>> locations;
	const auto zones = questZones_.find(id);
	if (zones != questZones_.end())
		for (const std::string& location : zones->second) {
			const std::string key = "map/" + uriEncode(location);
			if (entries_.count(key)) locations.push_back({wikiPageLink(key, entries_.at(key).title)});
		}
	if (!locations.empty()) out += wikiPageHeading(t("Locations")) + wikiPageTable({t("Maps")}, locations);
	const double experience = quest.side ? quest.side->exp : quest.row ? (quest.row->count("exp") ? Database::number(*quest.row, "exp") : Database::number(*quest.row, "experience")) : 0;
	const double money = quest.side ? quest.side->money : quest.row ? Database::number(*quest.row, "money") : 0;
	std::vector<std::vector<std::string>> reward;
	if (experience > 0) reward.push_back({wikiPageEsc(t("Experience")), wikiPageNum(experience)});
	if (money > 0) reward.push_back({wikiPageEsc(t("Gold")), wikiPageNum(money)});
	if (!reward.empty()) {
		out += wikiPageHeading(t("Authored rewards")) + wikiPageTable({t("Property"), t("Value")}, reward);
		out += wikiPageParagraph(t("These are the authored base rewards. Scripts, choices and game rules can change the final reward."));
	}
	return out;
}
std::string Model::questGuide(const std::string& id) const {
	std::string out;
	for (const auto& [number, objective] : quests_.at(id).doc.objectives)
		if (!objective.text.empty()) out += wikiPageHeading(objective.title) + wikiPageParagraph(objective.text + " ");
	return out;
}
namespace {
std::string wikiPageDamageTable(const std::array<float, 7>& values, bool percent, const std::function<std::string(const std::string&)>& t) {
	std::vector<std::vector<std::string>> rows;
	for (size_t i = 0; i < 7; ++i) {
		if (std::fabs(values[i]) < 0.00001f) continue;
		rows.push_back({wikiPageEsc(t(WikiPageDamageTypes[i])), wikiPageNum(double(values[i]) * (percent ? 100.0 : 1.0)) + (percent ? "%" : "")});
	}
	return wikiPageTable({t("Damage type"), t(percent ? "Share" : "Value")}, rows);
}
}
std::string Model::itemPage(const std::string& id) {
	const Database& db = *game_->db;
	const bool blueprint = id.rfind("bp:", 0) == 0;
	const std::string value = blueprint ? id.substr(3) : id;
	const auto info = wikiPageInfo(db, value);
	const auto tr = [&](const std::string& key) { return t(key); };
	std::string out = wikiPageParagraph(play::itemFlavor(*game_, id));
	std::vector<std::vector<std::string>> rows;
	const auto row = [&](const char* name, double number) { rows.push_back({wikiPageEsc(t(name)), wikiPageNum(number)}); };
	const auto numbers = variants::itemNumbers(*game_, id);
	if (blueprint) row("Components", shops::components(db, id));
	else {
		if (info.table == "weapons") {
			rows.push_back({wikiPageEsc(t("Damage")), wikiPageNum(numbers.minimum) + "–" + wikiPageNum(numbers.maximum)});
			row("Attack rating", info.row ? Database::number(*info.row, "attack") : 0);
			row("Defense rating", info.row ? Database::number(*info.row, "defence") : 0);
			row("Range", info.row ? Database::number(*info.row, "range") : 0);
		}
		row("Weight", play::itemWeight(db, id));
		row("Base value", shops::price(db, id));
		row("Durability", play::itemMaxDurability(db, id));
		row("Rune slots", shops::slots(db, id));
		row("Charge capacity", shops::energy(db, id));
		const std::string enchantment = shops::spellOf(id);
		if (!enchantment.empty()) rows.push_back({wikiPageEsc(t("Spell")), spellLink(enchantment)});
		if (info.mat) {
			const std::string material = "material." + info.material;
			rows.push_back({wikiPageEsc(t("Material")), wikiPageLink(itemKey(material), itemTitle(material))});
		}
		if (info.table == "quick_items") {
			row("Charge capacity", shops::energy(db, id));
			const std::string spell = shops::potionSpell(db, id);
			if (spellCodes_.count(spell.substr(0, spell.find('{')))) rows.push_back({wikiPageEsc(t("Spell")), spellLink(spell)});
		}
	}
	out += wikiPageTable({t("Property"), t("Value")}, rows);
	if (!blueprint && info.table == "weapons") out += wikiPageHeading(t("Damage types")) + wikiPageDamageTable(numbers.damageTypes, true, tr);
	if (!blueprint && info.table == "armors") {
		out += wikiPageHeading(t("Armor: primary coverage")) + wikiPageDamageTable(numbers.primary, false, tr);
		out += wikiPageHeading(t("Armor: secondary coverage")) + wikiPageDamageTable(numbers.secondary, false, tr);
	}
	if (!fixed_.count(info.base) && info.row && shops::hasBlueprint(info.table, *info.row) && !blueprint) {
		out += wikiPageParagraph(itemLink("bp:" + info.base, t("Blueprint and materials")), true);
		out += wikiPageTable({t("Property"), t("Value")}, {{wikiPageEsc(t("Components")), wikiPageNum(shops::components(db, "bp:" + info.base))},
			{wikiPageEsc(t("Construction cost")), wikiPageNum(double(int(shops::price(db, id) * shops::DefaultCoef[shops::Constr])))}});
	}
	if (info.table == "weapons") out += wikiPageParagraph(wikiPageLink("mechanics/melee", t("Melee and ranged damage")), true);
	out += wikiPageParagraph(wikiPageLink(info.table == "armors" ? "mechanics/armor" : "mechanics/crafting", t("How these values work")), true);
	return out;
}
std::string Model::materialPage(const std::string& id) const {
	const Database& db = *game_->db;
	const auto info = wikiPageInfo(db, id);
	const auto tr = [&](const std::string& key) { return t(key); };
	std::vector<std::vector<std::string>> rows;
	for (const auto& [field, name] : std::vector<std::pair<const char*, const char*>>{{"damage", "Damage multiplier"}, {"weight", "Weight multiplier"}, {"durability", "Durability multiplier"}, {"price", "Base value"}, {"mana", "Charge capacity"}, {"slots", "Rune slots"}, {"skill", "Required skill"}})
		rows.push_back({wikiPageEsc(t(name)), wikiPageNum(info.mat ? Database::number(*info.mat, field) : 0)});
	std::string out = wikiPageParagraph(play::itemFlavor(*game_, id)) + wikiPageTable({t("Property"), t("Value")}, rows);
	std::array<float, 7> resist{};
	if (info.mat) { const auto values = Database::floats(*info.mat, "resist"); for (size_t at = 0; at < 7 && at < values.size(); ++at) resist[at] = values[at]; }
	out += wikiPageHeading(t("Resistance multipliers")) + wikiPageDamageTable(resist, false, tr);
	out += wikiPageHeading(t("Items using this material"));
	std::vector<std::vector<std::string>> uses;
	for (const std::string& base : familyOrder_)
		for (const std::string& variant : families_.at(base))
			if (wikiPageInfo(db, variant).material == info.material) uses.push_back({itemLink(variant, itemTitle(variant))});
	out += wikiPageTable({t("Items")}, uses);
	out += wikiPageParagraph(wikiPageLink("mechanics/crafting", t("Materials and crafting")), true);
	return out;
}
std::string Model::spellPage(const std::string& spell) {
	const Database& db = *game_->db;
	const auto p = spells::parse(db, spell);
	std::vector<std::vector<std::string>> rows;
	const std::string school = spells::school(p.subtype);
	if (!school.empty() && school != p.subtype) {
		const std::string perk = game_->text("perk " + school);
		rows.push_back({wikiPageEsc(t("School")), wikiPageEsc(perk.empty() ? school : wikiPageFirstLine(perk))});
	}
	for (const auto& [name, number] : std::vector<std::pair<const char*, double>>{{"Power", p.effect}, {"Stamina cost", p.mana}, {"Complexity", p.complex}, {"Range", p.range}, {"Area", p.area}, {"Radius", p.radius}, {"Duration (ticks)", p.duration}, {"Targets", p.targets}, {"Base value", p.price}})
		rows.push_back({wikiPageEsc(t(name)), wikiPageNum(number)});
	const auto description = [&](const std::string& key) {
		const std::string text = wikiPageTrim(game_->text(key));
		const size_t line = text.find('\n');
		return line == std::string::npos ? std::string() : wikiPageTrim(text.substr(line + 1));
	};
	std::string out = wikiPageParagraph(description("spell " + p.code));
	out += wikiPageTable({t("Property"), t("Value")}, rows);
	if (const int type = spells::damageType(p.code); type >= 0) out += wikiPageParagraph(wikiPageReplace(t("Damage type: %s"), "%s", t(WikiPageDamageTypes[type])));
	const auto installed = spells::modsOf(spell);
	if (!installed.empty()) {
		out += wikiPageHeading(t("Installed runes"));
		for (const std::string& code : installed) out += wikiPageParagraph(wikiPageLink("rune/" + uriEncode(code), runeTitle(code)), true);
	}
	out += wikiPageParagraph(t("Use the rune selector to explore legal variants. The preview uses the inventory's spell builder; your character and inventory are unchanged."));
	out += wikiPageParagraph(wikiPageLink("mechanics/magic", t("Magic and spell construction")), true);
	return out;
}
std::string Model::runePage(const std::string& code) {
	const Database& db = *game_->db;
	const DbRow* row = spells::modRow(db, code);
	std::vector<std::vector<std::string>> rows;
	for (const auto& [field, name] : std::vector<std::pair<const char*, const char*>>{{"mana", "Stamina cost"}, {"value", "Modifier value"}, {"complex", "Complexity"}, {"price", "Base value"}})
		rows.push_back({wikiPageEsc(t(name)), wikiPageNum(row ? Database::number(*row, field) : 0)});
	const std::string text = wikiPageTrim(game_->text("modifier " + code));
	const size_t line = text.find('\n');
	std::string out = wikiPageParagraph(line == std::string::npos ? std::string() : wikiPageTrim(text.substr(line + 1))) + wikiPageTable({t("Property"), t("Value")}, rows);
	out += wikiPageHeading(t("Compatible spells"));
	std::vector<std::vector<std::string>> compatible;
	for (const std::string& key : listed("Spells")) {
		const std::string spell = entries_.at(key).value;
		if (spells::constrRuneFits(db, spell.substr(0, spell.find('{')), int(spells::modsOf(spell).size()), code)) compatible.push_back({spellLink(spell)});
	}
	return out + wikiPageTable({t("Spells")}, compatible);
}
std::string Model::creaturePage(const std::string& value) {
	const GameData& game = *game_;
	const Database& db = *game.db;
	const DbRow* p = db.find("monster_prototypes", value);
	if (!p) return {};
	const DbRow* race = db.find("race_models", Database::text(*p, "base_race"));
	const auto n = [&](const char* field) { return Database::number(*p, field); };
	const int weaponType = int(Database::number(*p, "weapon_type_id", -1));
	const bool bow = weaponType == 5 || weaponType == 6;
	const int hardAttack = int(n("to_hit")), hardDefense = bow ? 0 : int(n("parry"));
	const double hardArmor = float(n("absorption"));
	const int easyAttack = int(hardAttack * double(game.aiValue("DifficultyLevels", "Attack", 1.0f, 1)));
	const int easyDefense = int(hardDefense * double(game.aiValue("DifficultyLevels", "Defence", 1.0f, 1)));
	const double easyArmor = hardArmor * double(game.aiValue("DifficultyLevels", "Absorption", 1.0f, 1));
	const auto diffRow = [&](const std::string& label, std::string a, std::string b) -> std::vector<std::string> {
		if (a != b) { a = "<strong>" + a + "</strong>"; b = "<strong>" + b + "</strong>"; }
		return {wikiPageEsc(label), a == b ? a : a + " / " + b};
	};
	std::vector<std::vector<std::string>> comparison;
	comparison.push_back(diffRow(t("Health"), wikiPageNum(n("hp")), wikiPageNum(n("hp"))));
	comparison.push_back(diffRow(t("Stamina"), wikiPageNum(n("mana")), wikiPageNum(n("mana"))));
	const std::string damage = wikiPageNum(n("damage_min")) + "–" + wikiPageNum(n("damage_min") + n("damage_max"));
	comparison.push_back(diffRow(t("Damage"), damage, damage));
	comparison.push_back(diffRow(t("Attack rating"), wikiPageNum(easyAttack), wikiPageNum(hardAttack)));
	comparison.push_back(diffRow(t("Defense rating"), wikiPageNum(easyDefense), wikiPageNum(hardDefense)));
	comparison.push_back(diffRow(t("Natural armor"), wikiPageNum(easyArmor), wikiPageNum(hardArmor)));
	for (const auto& [field, name] : std::vector<std::pair<const char*, const char*>>{{"attack_range", "Range"}, {"tuning_actions", "Action speed"}, {"tuning_move", "Movement multiplier"}, {"experience", "Experience"}, {"base_level", "Level"}})
		comparison.push_back({wikiPageEsc(t(name)), wikiPageNum(n(field))});
	const std::string unitText = wikiPageTrim(game.text("unit " + wikiPageUnderscores(value)));
	const size_t line = unitText.find('\n');
	std::string out = wikiPageParagraph(line == std::string::npos ? std::string() : wikiPageTrim(unitText.substr(line + 1)));
	out += wikiPageHeading(t("Difficulty comparison"));
	out += wikiPageTable({t("Property"), t("Value · Easy / Hard")}, comparison);
	const auto tr = [&](const std::string& key) { return t(key); };
	if (race) {
		const auto attack = Database::floats(*race, "attack");
		if (attack.size() >= 7) {
			std::array<float, 7> values{};
			for (size_t at = 0; at < 7; ++at) values[at] = attack[at];
			out += wikiPageHeading(t("Damage types")) + wikiPageDamageTable(values, true, tr);
		}
	}
	std::vector<std::vector<std::string>> armor;
	const auto factors = race ? Database::floats(*race, "defence") : std::vector<float>{};
	for (size_t i = 0; i < 7; ++i) {
		const double factor = i < factors.size() ? factors[i] : 1.0;
		if (std::fabs(hardArmor * factor) < 0.00001) continue;
		armor.push_back(diffRow(t(WikiPageDamageTypes[i]), wikiPageNum(easyArmor * factor), wikiPageNum(hardArmor * factor)));
	}
	if (!armor.empty()) out += wikiPageHeading(t("Natural armor by damage type")) + wikiPageTable({t("Damage type"), t("Value · Easy / Hard")}, armor);
	out += wikiPageParagraph(t("Named characters keep their attack and defense on Easy. Party members also keep their natural armor. These are prototype values; map scripts, equipment and temporary effects can change an individual creature."));
	const auto equipmentLink = [&](std::vector<std::vector<std::string>>& rows, const std::string& spec) {
		if (spec.empty()) return;
		const auto stack = wikiPageStack(db, lower(spec));
		if (entries_.count(itemKey(stack.id))) rows.push_back({itemLink(stack.id, itemTitle(stack.id)), std::to_string(stack.count)});
	};
	std::vector<std::vector<std::string>> equipment;
	for (const std::string& spec : wikiPageStrings(*p, "wears")) equipmentLink(equipment, spec);
	for (const char* field : {"weapon", "second_weapon"}) equipmentLink(equipment, Database::text(*p, field));
	if (!equipment.empty()) out += wikiPageHeading(t("Equipment")) + wikiPageTable({t("Items"), t("Count")}, equipment);
	std::vector<std::vector<std::string>> castable;
	for (std::string spec : wikiPageStrings(*p, "spells")) {
		spec.erase(std::remove(spec.begin(), spec.end(), ' '), spec.end());
		spec = lower(spec);
		if (spellCodes_.count(spec.substr(0, spec.find('{')))) castable.push_back({spellLink(spec)});
	}
	if (!castable.empty()) out += wikiPageHeading(t("Spells")) + wikiPageTable({t("Spells")}, castable);
	std::vector<std::vector<std::string>> carried;
	for (const std::string& spec : wikiPageStrings(*p, "items")) equipmentLink(carried, spec);
	if (!carried.empty()) out += wikiPageHeading(t("Carried items")) + wikiPageTable({t("Items"), t("Count")}, carried);
	std::vector<std::vector<std::string>> drops;
	for (const char* field : {"loot", "rare_loot"}) {
		const auto data = wikiPageNumbers(*p, field);
		if (data.size() >= 4 && data[3] > 0.0f)
			drops.push_back({wikiPageNum(data[0]) + "%", wikiPageNum(std::max(1, int(data[2]))) + "–" + wikiPageNum(std::max(1, int(data[3])))});
	}
	if (!drops.empty()) out += wikiPageHeading(t("Possible gold drops")) + wikiPageTable({t("Chance"), t("Amount")}, drops);
	const auto& family = creatureFamilies_[creatureNames_[value]];
	if (family.size() > 1) {
		std::vector<std::vector<std::string>> variants;
		for (const std::string& variant : family) {
			const std::string key = "creature/" + uriEncode(variant);
			const DbRow* row = db.find("monster_prototypes", variant);
			variants.push_back({wikiPageLink(key, entries_.at(key).title), wikiPageNum(row ? Database::number(*row, "hp") : 0)});
		}
		out += wikiPageHeading(t("Creature variants")) + wikiPageTable({t("Creatures"), t("Health")}, variants);
	}
	return out;
}
std::string Model::creatureCutHtml(const std::string& proto) const {
	std::string out;
	const auto choices = appearanceChoices(proto);
	if (!choices.empty()) {
		out += wikiPageHeading(t("Appearances"));
		out += wikiPageParagraph(t("Maps place this creature in more than one colour. Choose one in the version selector to see it."));
		std::vector<std::vector<std::string>> rows;
		for (const std::string& texture : choices) {
			std::string maps;
			if (const auto per = cut_->appearanceMobs.find(proto); per != cut_->appearanceMobs.end())
				if (const auto mobs = per->second.find(texture); mobs != per->second.end())
					for (const std::string& mob : mobs->second)
						for (const auto& zone : campaign_.zones) {
							if (lower(zone.mob) != mob) continue;
							const std::string mapKey = "map/" + uriEncode(zone.id);
							if (!entries_.count(mapKey)) continue;
							maps += (maps.empty() ? "" : ", ") + wikiPageLink(mapKey, entries_.at(mapKey).title);
						}
			rows.push_back({wikiPageLink("creature/" + uriEncode(proto) + "?version=" + uriEncode(texture), appearanceLabel(proto, texture)), maps});
		}
		out += wikiPageTable({t("Appearance"), t("Found in")}, rows);
	}
	if (!placedCreature(proto))
		out += wikiPageParagraph(wikiPageEsc(t("No map in this campaign places this creature variant.")) + " " + wikiPageLink("cut/overview", t("Cut content")), true);
	return out;
}
bool Model::obtainable(const std::string& base) const {
	if (cut_->placedItems.count(base) || cut_->scripts.find("\"" + base + ".") != std::string::npos || cut_->scripts.find("\"" + base + "\"") != std::string::npos) return true;
	const auto edges = links_.find(itemKey(base));
	if (edges != links_.end()) for (const Edge& edge : edges->second) if (edge.relation == "stock" || edge.relation == "reward") return true;
	return false;
}
std::string Model::itemCutHtml(const std::string& base) const {
	const auto info = wikiPageInfo(*game_->db, base);
	if ((info.table != "weapons" && info.table != "armors") || obtainable(base)) return {};
	return wikiPageParagraph(wikiPageEsc(t("Nothing in this campaign provides this item: no trader, map, creature, script or quest reward.")) + " " + wikiPageLink("cut/overview", t("Cut content")), true);
}
std::string Model::cutOverview() const {
	std::string out = wikiPageParagraph(t("These original models, colours, creatures and equipment are in the installed game data, but this campaign does not use them. The lists are calculated from the loaded databases, archives and map records, including active data mods. They describe the authored maps and scripts; they do not prove what the developers planned."));
	const auto trials = [&](const std::string& texture) { return arena::isRankPalette(texture); };
	struct Section { const char* heading; const char* description; std::vector<std::vector<std::string>> rows; };
	std::vector<Section> sections;
	std::vector<std::vector<std::string>> rows;
	for (const std::string& figure : cut_->figures)
		rows.push_back({wikiPageLink("cut/figure/" + uriEncode(figure), figureTitle(figure)), wikiPageEsc(cut_->obsoleteFigures.count(figure) ? t("Obsolete format; cannot be shown.") : std::string())});
	sections.push_back({"Unused creature models", "No creature record, map or game effect uses these models.", rows});rows.clear();
	for (const auto& palette : cut_->palettes)
		rows.push_back({wikiPageLink("cut/palette/" + uriEncode(palette.texture), paletteTitle(palette.texture)), wikiPageEsc(trials(palette.texture) ? t("Used in Trials") : std::string())});
	sections.push_back({"Unused colours", "These creature textures have no map placement in this campaign.", rows});rows.clear();
	for (const auto& face : cut_->faces)
		rows.push_back({wikiPageLink("cut/face/" + uriEncode(face.id), faceTitle(face.id)), wikiPageEsc(t(face.portrait ? "Portrait present" : "No portrait"))});
	sections.push_back({"Unused faces", "No character record selects these skins and portraits.", rows});rows.clear();
	for (const auto& model : cut_->itemModels) {
		const std::string kind = t(model.table == "quest_items" ? "Quest item" : model.table == "quick_items" ? "Usable item" : "Trophy");
		rows.push_back({wikiPageLink("cut/item/" + uriEncode(model.model), itemModelTitle(model.model)), wikiPageEsc(model.texture.empty() ? kind + "; " + t("no texture") : kind)});
	}
	sections.push_back({"Unused item models", "No item record uses these inventory models.", rows});rows.clear();
	int variant = 0;
	for (const std::string& race : cut_->modelless) {
		++variant;
		std::string title = t(race.rfind("Fungus", 0) == 0 ? "Mushroom creature" : "Creature");
		if (cut_->modelless.size() > 1) title = wikiPageReplace(wikiPageReplace(t("%s (variant %d)"), "%s", title), "%d", std::to_string(variant));
		rows.push_back({wikiPageEsc(title), wikiPageEsc(t("Textures and a creature type exist; the model is missing."))});
	}
	sections.push_back({"Creature types without a model", "These creature types have textures, but their model is absent from the archives.", rows});rows.clear();
	for (const std::string& key : ordered_) {
		const Entry& entry = entries_.at(key);
		if (entry.kind == "creature" && !placedCreature(entry.value)) rows.push_back({wikiPageLink(key, entry.title), wikiPageEsc(subtitles_.count(key) ? subtitles_.at(key) : std::string())});
	}
	sections.push_back({"Creatures that never appear", "No map of this campaign places these creature variants, and no map script names them.", rows});rows.clear();
	for (const std::string& key : ordered_) {
		const Entry& entry = entries_.at(key);
		if (entry.kind != "item") continue;
		const std::string table = wikiPageInfo(*game_->db, entry.value).table;
		if ((table == "weapons" || table == "armors") && !obtainable(entry.value)) rows.push_back({wikiPageLink(key, entry.title), wikiPageEsc(subtitles_.count(key) ? subtitles_.at(key) : std::string())});
	}
	sections.push_back({"Equipment that cannot be obtained", "No trader, map record, placed creature, script or quest reward provides these weapons and armour.", rows});
	for (const Section& section : sections) {
		if (section.rows.empty()) continue;
		out += wikiPageHeading(t(section.heading)) + wikiPageParagraph(t(section.description));
		out += wikiPageTable({t("Related page"), t("Details")}, section.rows);
	}
	return out;
}
std::string Model::cutPage(const Entry& entry, Preview& preview) const {
	const std::string back = wikiPageParagraph(wikiPageLink("cut/overview", t("Cut content")), true);
	if (entry.kind == "cut") return cutOverview();
	if (entry.kind == "cut_figure") {
		const WikiPageFigure* note = nullptr;
		for (const auto& candidate : WikiPageFigures) if (entry.value == candidate.name) note = &candidate;
		if (!cut_->obsoleteFigures.count(entry.value)) {
			preview.kind = "creature";preview.figure = entry.value;preview.identity = entry.value;
			if (note && *note->texture) preview.texture = note->texture;
		}
		return wikiPageParagraph(note ? t(note->text) : t("No creature record or map uses this model.")) + back;
	}
	if (entry.kind == "cut_palette") {
		const cut::Palette* info = nullptr;
		for (const auto& palette : cut_->palettes) if (palette.texture == entry.value) info = &palette;
		if (!info) return {};
		std::string body = wikiPageParagraph(t("This colour is in the texture archive, but no map of this campaign places a creature with it."));
		if (arena::isRankPalette(entry.value)) body += wikiPageParagraph(t("The remake's Trials mode uses this colour for higher-ranked recruits."));
		const std::string related = "creature/" + uriEncode(info->prototype);
		if (entries_.count(related)) body += wikiPageTable({t("Related page")}, {{wikiPageLink(related, entries_.at(related).title)}});
		preview.kind = "creature";preview.value = info->prototype;preview.identity = entry.value;preview.texture = entry.value;
		return body + back;
	}
	if (entry.kind == "cut_face") {
		const cut::Face* info = nullptr;
		for (const auto& face : cut_->faces) if (face.id == entry.value) info = &face;
		if (!info) return {};
		preview.kind = "creature";preview.value = info->prototype;preview.identity = entry.value;preview.skin = info->skin;
		return wikiPageParagraph(t("This skin is in the archives, but no character record of this campaign selects it. The preview shows it on a character of the same build."))
			+ wikiPageParagraph(t(info->portrait ? "A matching portrait is in the archives as well." : "There is no matching portrait.")) + back;
	}
	if (entry.kind == "cut_item_model") {
		const cut::ItemModel* info = nullptr;
		for (const auto& model : cut_->itemModels) if (model.model == entry.value) info = &model;
		if (!info) return {};
		std::string text = t("No item record uses this inventory model, so the game never shows it.");
		if (const char* name = wikiPageLookup(WikiPageItemModels, entry.value)) text = wikiPageReplace(t("Apparent object: %s."), "%s", t(name)) + " " + text;
		std::string body = wikiPageParagraph(text);
		if (info->texture.empty()) body += wikiPageParagraph(t("It has no texture, so it cannot be shown."));
		else { preview.kind = "item";preview.identity = entry.value;preview.lookModel = entry.value;preview.lookTexture = info->texture; }
		return body + back;
	}
	if (entry.kind == "figure") {
		preview.kind = "creature";preview.figure = entry.value;preview.identity = entry.value;preview.texture = "bird00";
		return wikiPageParagraph(t("The bird that flies to your hero when a whole quest is completed. It is scenery: it has no statistics and cannot be attacked."));
	}
	return {};
}
std::string Model::loreProse(const std::string& text) const {
	std::string out;
	size_t cursor = 0;
	for (size_t at = text.find("[["); at != std::string::npos; at = text.find("[[", cursor)) {
		const size_t end = text.find("]]", at);
		if (end == std::string::npos) break;
		out += wikiPageEsc(text.substr(cursor, at - cursor));
		const std::string reference = text.substr(at + 2, end - at - 2);
		const size_t bar = reference.find('|');
		const std::string key = reference.substr(0, bar);
		const auto entry = entries_.find(key);
		const std::string label = bar != std::string::npos ? reference.substr(bar + 1) : entry != entries_.end() ? entry->second.title : t("Page unavailable");
		out += entry != entries_.end() ? wikiPageLink(key, label) : wikiPageEsc(label);
		cursor = end + 2;
	}
	return out + wikiPageEsc(text.substr(cursor));
}
std::string Model::sourceLabel(const std::string& key) const {
	const auto* all = options_.lore->find("sources");
	const auto* sources = all ? all->find(options_.campaign) : nullptr;
	const auto* source = sources ? sources->find(key) : nullptr;
	if (!source) return {};
	std::vector<std::string> names;
	const auto addName = [&](const std::string& name) { if (std::find(names.begin(), names.end(), name) == names.end()) names.push_back(name); };
	const bool script = source->find("script") != nullptr, actors = source->find("actors") != nullptr;
	if (script) {
		if (const auto* zones = source->find("zones"))
			for (const auto& zone : zones->array) {
				const std::string target = "map/" + zone.string;
				if (entries_.count(target)) names.push_back(wikiPageLink(target, entries_.at(target).title));
			}
	} else if (actors) {
		const auto* records = options_.lore->find("campaigns")->find(options_.campaign);
		for (const auto& actor : source->find("actors")->array)
			for (const std::string& target : records->order) {
				const auto* theirs = records->object.at(target).find("actors");
				if (!theirs || !entries_.count(target)) continue;
				for (const auto& name : theirs->array)
					if (name.string == actor.string) { addName(wikiPageLink(target, entries_.at(target).title)); break; }
			}
	} else {
		const std::string title = wikiPageFirstLine(game_->text(key));
		if (!title.empty()) names.push_back(wikiPageEsc(title));
	}
	const char* label = script ? "Event script" : actors ? "Dialogue" : key.rfind("quest ", 0) == 0 ? "Quest journal" : "World description";
	std::string joined;
	for (const std::string& name : names) joined += (joined.empty() ? "" : ", ") + name;
	return wikiPageEsc(t(label)) + " · " + joined + " (" + wikiPageEsc(key) + ")";
}
std::string Model::loreHtml(const std::string& key) const {
	if (!options_.lore) return {};
	const auto* campaigns = options_.lore->find("campaigns");
	const auto* records = campaigns ? campaigns->find(options_.campaign) : nullptr;
	const auto* row = records ? records->find(key) : nullptr;
	if (!row) return {};
	std::string out;
	if (const auto* aliases = row->find("alias_names")) {
		const auto* alias = aliases->find(options_.language);
		out += wikiPageParagraph(wikiPageEsc(t("Also known as")) + ": " + wikiPageEsc(alias ? alias->string : std::string()), true);
	}
	std::vector<std::string> used;
	bool omitted = false;
	if (const auto* sections = row->find("sections"))
		for (const auto& section : sections->array) {
			if (!sectionMatches(section)) { omitted = true; continue; }
			std::string citations;
			if (const auto* sources = section.find("sources"))
				for (const auto& source : sources->array) {
					auto at = std::find(used.begin(), used.end(), source.string);
					if (at == used.end()) { used.push_back(source.string); at = used.end() - 1; }
					citations += (citations.empty() ? "" : ", ") + std::to_string(at - used.begin() + 1);
				}
			out += wikiPageHeading(loreText(section.find("heading")->string));
			out += wikiPageParagraph(loreProse(loreText(section.find("text")->string)) + " [" + citations + "]", true);
		}
	if (omitted) out += wikiPageParagraph(t("Some story sections are unavailable because the installed sources differ from those used for this article."));
	if (!used.empty()) {
		out += wikiPageHeading(t("Sources"));
		out += wikiPageParagraph(t("Based on the original dialogue, quest journals, event scripts and world descriptions. Source numbers identify the evidence listed below."));
		std::vector<std::vector<std::string>> rows;
		for (size_t i = 0; i < used.size(); ++i) rows.push_back({std::to_string(i + 1), sourceLabel(used[i])});
		out += wikiPageTable({"#", t("Sources")}, rows);
	}
	return out;
}
std::string Model::guidePage(const std::string& id) const {
	std::vector<tutorial::ResolvedPage> resolved;
	std::string titleKey;
	for (const auto& page : tutorial::pages(game_->text("tutorial " + id), titleKey))
		resolved.push_back({wikiPageTrim(game_->text("tutor " + page.headKey)), game_->text("tutor " + page.textKey)});
	std::string out;
	auto blocks = tutorial::article(id, resolved);
	if (id == "camp_skills") blocks.insert(blocks.begin() + 1, {tutorial::Block::Text, options_.skillResetButton ? "Training takes effect immediately. Reset training uses the training reset control." : "Training changes are pending until you confirm them. Cancel discards them."});
	for (const tutorial::Block& block : blocks)
		switch (block.kind) {
		case tutorial::Block::Text: out += wikiPageParagraph(t(block.text)); break;
		case tutorial::Block::Help: out += wikiPageParagraph(wikiPageReplace(t(block.text), "%s", options_.helpKey)); break;
		case tutorial::Block::Heading: out += wikiPageHeading(t(block.text)); break;
		case tutorial::Block::PageHeading: out += wikiPageHeading(block.text); break;
		case tutorial::Block::PageText: out += wikiPageParagraph(block.text); break;
		}
	return out;
}
std::string Model::recentPage() const {
	std::string html;
	for (const std::string& id : options_.recentHints) {
		const std::string key = "guide/" + id;
		if (entries_.count(key)) html += wikiPageParagraph(wikiPageLink(key, guideTitle(id)), true);
	}
	return !html.empty() ? html : wikiPageParagraph(t("No hints yet. Browse Getting started to learn at your own pace."));
}
Page Model::page(const std::string& key, const std::string& requested) {
	Page out;
	const auto found = entries_.find(key);
	if (found == entries_.end()) {
		out.html = "<article><h1>" + wikiPageEsc(t("Page unavailable")) + "</h1></article>";
		return out;
	}
	const Entry entry = found->second;
	std::string variant = requested, body, rawKind;
	Preview preview;
	if (entry.kind == "item") {
		const auto choices = variantsFor(key);
		if (std::find(choices.begin(), choices.end(), variant) == choices.end()) {
			const std::string plain = wikiPagePlain(variant);
			const bool enchanted = craftable(key) && !shops::spellOf(variant).empty() && std::find(choices.begin(), choices.end(), plain) != choices.end();
			if (!enchanted) variant = choices.empty() ? entry.value : choices[0];
		}
		body = itemPage(variant) + itemCutHtml(entry.value);
		preview = itemPreview(variant);
		rawKind = "item";
		preview.value = variant;
	} else if (entry.kind == "material") {
		body = materialPage(entry.value);
		preview = itemPreview(entry.value);
		rawKind = "item";
		preview.value = entry.value;
	} else if (entry.kind == "spell") {
		body = spellPage(entry.value);
		preview.kind = "item";preview.value = "spell:" + entry.value;
	} else if (entry.kind == "rune") {
		body = runePage(entry.value);
		preview.kind = "item";preview.value = "rune:" + entry.value;
	} else if (entry.kind == "creature") {
		const auto choices = variantsFor(key);
		if (std::find(choices.begin(), choices.end(), variant) == choices.end()) variant = choices.empty() ? std::string() : choices[0];
		body = creaturePage(entry.value) + creatureCutHtml(entry.value);
		preview.kind = "creature";preview.value = entry.value;
		preview.figure = templateFor(entry.value);
		if (const auto skin = cut_->skinOf.find(entry.value); skin != cut_->skinOf.end()) preview.texture = skin->second;
		if (!variant.empty()) preview.texture = variant;
	} else if (entry.kind == "character" || entry.kind == "allod") {
		body = loreHtml(key);
		preview = lorePreview(key);
	} else if (entry.kind == "map") {
		body = mapPage(entry.value);
		preview = mapPreview(entry.value);
	} else if (entry.kind == "quest") {
		body = questPage(entry.value);
		const auto zones = questZones_.find(entry.value);
		if (zones != questZones_.end())
			for (const std::string& location : zones->second) {
				preview = mapPreview(location);
				if (!preview.kind.empty()) break;
			}
	} else if (entry.kind == "mechanics") body = mechanicsPage(entry.value);
	else if (entry.kind == "guide") body = guidePage(entry.value);
	else if (entry.kind == "guide_recent") body = recentPage();
	else if (entry.kind.rfind("cut", 0) == 0 || entry.kind == "figure") body = cutPage(entry, preview);
	body += knowledgeHtml(key);
	if (rawKind.empty()) rawKind = preview.kind;
	std::string model;
	if (!rawKind.empty())
		model = "<figure><object type=\"application/x-cursedlands-model\" data=\"wiki://model/" + rawKind + "/" + uriEncode(preview.value) + "\"/><figcaption>" + wikiPageEsc(t("3D preview")) + "</figcaption></figure>";
	const std::string title = entry.kind == "item" ? displayItemTitle(variant) : entry.title;
	out.html = "<article><h1>" + wikiPageEsc(title) + "</h1>" + model + body + "</article>";
	for (const std::string& internal : placeholderOrder_) out.html = wikiPageReplace(out.html, wikiPageEsc(internal), wikiPageEsc(placeholderNames_[internal]));
	out.variant = variant;
	if (const auto subtitle = subtitles_.find(key); subtitle != subtitles_.end()) out.subtitle = subtitle->second;
	if (const auto marks = pins_.find(key); marks != pins_.end()) out.pins = marks->second;
	out.preview = preview;
	if (entry.kind == "quest") out.guide = questGuide(entry.value);
	return out;
}
std::string Model::mechanicsPage(const std::string& topic) {
	const auto P = [&](const char* value) { return wikiPageParagraph(t(value)); };
	const auto H = [&](const char* value) { return wikiPageHeading(t(value)); };
	const auto L = [&](const char* key, const char* title) { return wikiPageParagraph(wikiPageLink(key, t(title)), true); };
	const auto R = [&](const char* name, const std::string& value) { return std::vector<std::string>{wikiPageEsc(t(name)), value}; };
	const auto C = [&](const char* name, const char* value) { return std::vector<std::string>{wikiPageEsc(t(name)), wikiPageEsc(t(value))}; };
	std::string out = P("The formulas below describe this engine's current rules. Item and spell examples are calculated from your loaded game data.");
	const auto tuning = play::tuningFrom(game_->ai);
	if (topic == "planning") out += P("Add equipment and spells from their articles, then compare the load, crafting materials and spell requirements. Share a link to keep the entire plan.");
	else if (topic == "melee") {
		out += H("Why do my attacks miss?") + P("Compare your Attack with the target's Defense. Aiming at a head or limb adds a penalty; try the torso when accuracy matters. The weapon, its combat skill, Dexterity and perks contribute to the result.");
		out += H("Weapon damage") + P("Minimum damage = prototype minimum × material damage multiplier. Maximum damage = (prototype minimum + prototype damage range) × material damage multiplier. A strike rolls between those bounds, applies damage effects, and has a minimum raw damage of 1.");
		out += P("Each damage type receives its share of the strike. Natural armor and the equipment layers covering the struck body part then absorb that type separately.");
		out += H("Chance to hit") + P("Roll = max(0, Attack + 2 × k − (B + 1)), where k is a uniformly chosen integer from 0 to B. A hit succeeds when max(0, Roll − aimed-strike penalty) ≥ Defense. B comes from the attacker's random-hit tuning.");
		out += wikiPageTable({t("Aimed strike"), t("Attack penalty")}, {R("Head", wikiPageNum(play::aimPenalty(0))), R("Torso", wikiPageNum(play::aimPenalty(1))), R("Limb", wikiPageNum(play::aimPenalty(2)))});
		out += P("Bows and crossbows have zero defensive weapon rating. Ranged projectiles retain the damage rolled when fired. Backstabs use the configured base multiplier plus the backstab perk divided by 100.");
		out += wikiPageTable({t("Property"), t("Value")}, {R("Base backstab multiplier", wikiPageNum(tuning.backstabAdd))});
		out += L("mechanics/armor", "Armor and damage types");
	} else if (topic == "armor") {
		out += H("Why does this enemy resist my damage?") + P("Check the damage types on your weapon or spell against the enemy's protection. High protection against fire does not protect against slashing. Equipment only helps where it covers the body, and broken armour provides no protection.");
		out += H("A worked example") + P("For a single damage type, 30 incoming damage against 20 protection leaves 10. Against 40 protection, the original armour rule leaves zero; the 20% minimum rule leaves 6. The active rule is listed below.");
		out += P("For each damage type: remaining damage = max(minimum damage, incoming damage − natural armor − covering armor layers). Layers are applied from the outside inward. Different damage types do not absorb one another.");
		out += wikiPageParagraph(wikiPageReplace(t("Active armor rule: %s"), "%s", t(options_.armorFormula == 1 ? "At least 20% of each incoming damage type passes through armor." : "Armor can absorb damage completely.")));
		out += P("An item's protection for a damage type = coverage absorption × coverage type factor × material resistance. Primary and secondary coverage can differ. Broken equipment provides no protection.");
		out += wikiPageTable({t("Body part"), t("Covering equipment")}, {C("Head", "Helmet"), C("Torso", "Plate and shirt"), C("Arms", "Plate, shirt and gloves"), C("Legs", "Leggings, pants and boots")});
		out += P("Magic uses the armor for its actual damage type, which can differ from its knowledge school. Protection effects contribute the strongest matching protection. Lasting magic scales both damage and absorption per tick and distributes damage across body parts.");
	} else if (topic == "magic") {
		out += H("Why can't I equip this spell?") + P("Your knowledge must meet the finished spell's complexity, and your maximum stamina must cover its cost. Adding runes can raise both requirements. Check the completed spell in the build planner before buying more runes.");
		out += L("mechanics/planning", "Build planner");
		out += H("Spell damage") + P("For a damaging spell, raw power starts at its calculated effect. If duration exceeds one tick, the tick factor is 4 / duration; both power and armor absorption are scaled by that factor. Matching natural armor and the strongest matching protection effect are subtracted first, then worn armor acts on each body part's share. The active armor rule sets the minimum damage.");
		out += P("Runes modify the prototype's effect, area, range, duration, targets or stamina cost. Changes of the same kind add relative to the prototype; they do not multiply one another. Each rune also adds its stamina cost, complexity and value.");
		out += P("Area radius = √(area / π). Stamina cost cannot fall below the prototype's cost. Duration modifiers add whole ticks. Filter and item-enchantment runes change targeting rather than power.");
		out += P("A character needs sufficient knowledge of the spell's school and sufficient maximum stamina to equip it. A legal rune also needs a compatible prototype and available rune slots.");
		out += wikiPageTable({t("Property"), t("Value")}, {R("Maximum runes per spell", std::to_string(spells::MaxMods))});
		out += H("Calculated examples");
		std::vector<std::vector<std::string>> samples;
		for (const std::string& code : spellCodeOrder_) {
			if (spells::damageType(code) < 0) continue;
			const auto p = spells::parse(*game_->db, code);
			samples.push_back({spellLink(code), wikiPageNum(p.effect), wikiPageNum(p.mana), wikiPageNum(p.radius)});
		}
		out += wikiPageTable({t("Spell"), t("Power"), t("Stamina cost"), t("Radius")}, samples);
	} else if (topic == "crafting") {
		out += H("Which material should I choose?") + P("Choose the material on an item page to compare its finished statistics. For enchantments, check rune slots and charge capacity before cost: an affordable material may not support your spell. Add the finished item to a plan to collect the required materials.");
		out += H("Why is this enchantment unavailable?") + P("The spell must fit the item's slots and charge capacity. Weapons and armour also need an item-enchantment rune. The constructor reports incompatible combinations; fixed story items are not crafting recipes.");
		out += P("A recipe accepts materials of its authored material type. Each listed material variant is built with the same item calculations used by the inventory and shops.");
		out += P("Weight = prototype weight × material weight multiplier. Durability = prototype durability × material durability multiplier. Value = prototype value + component count × material value. Charge capacity and rune slots combine prototype and material values.");
		out += P("The blueprint view lists the component count. The material selector shows completed variants on the same item page. Material pages show multipliers and link to compatible items. Shop buy, sell and repair prices can differ from the base value.");
		out += L("category/Materials", "Browse materials");
	} else if (topic == "attributes") {
		out += H("Which skill unlocks a spell?") + P("Spell knowledge uses its magic-school skill, Intelligence minus 25, and the relevant perk bonus. Extra knowledge unlocks more complex spells; rune construction determines spell power. The planner compares your base knowledge and stamina with each planned spell.");
		out += L("mechanics/planning", "Build planner");
		out += P("Hero Attack combines the weapon rating, the corresponding combat skill and Dexterity − 25, then applies relevant perks. Melee Defense uses the melee skill and defensive weapon rating; bows and crossbows give zero weapon Defense.");
		out += P("Health and stamina pools use earned experience, attributes and the game's configured growth curves. Maximum equipment load starts at Strength × 12. Action speed starts at Dexterity × 0.2 + 10; perks and effects can change these values.");
		out += H("Calculated examples");
		std::vector<std::vector<std::string>> examples;
		for (const int attribute : {15, 25, 40})
			examples.push_back({std::to_string(attribute), wikiPageNum(play::basePoolWithTuning(0, float(attribute), tuning)), wikiPageNum(play::basePoolWithTuning(0, float(attribute), tuning, true))});
		out += wikiPageTable({t("Attribute at zero earned experience"), t("Health"), t("Stamina")}, examples);
	}
	return out;
}

// ------------------------------------------------------------------ WikiHtml

namespace {
std::string wikiPageUnescape(std::string value) {
	value = wikiPageReplace(value, "&lt;", "<");
	value = wikiPageReplace(value, "&gt;", ">");
	value = wikiPageReplace(value, "&quot;", "\"");
	value = wikiPageReplace(value, "&apos;", "'");
	return wikiPageReplace(value, "&amp;", "&");
}
}
std::vector<Block> parseHtml(const std::string& html) {
	std::vector<Block> out;
	Block current;
	bool open = false, inCell = false, bold = false;
	std::string link;
	std::vector<Run>* runs = nullptr;
	const auto flush = [&] {
		if (open && !current.runs.empty()) out.push_back(current);
		current = Block{};open = false;
	};
	const auto begin = [&](Block::Kind kind) { flush();current.kind = kind;open = true;runs = &current.runs; };
	Block table;
	bool inTable = false;
	for (size_t at = 0; at < html.size();) {
		if (html[at] != '<') {
			const size_t end = html.find('<', at);
			const std::string value = wikiPageUnescape(html.substr(at, end == std::string::npos ? std::string::npos : end - at));
			if (!open && !inTable) begin(Block::Kind::Paragraph);
			if (runs && !value.empty()) runs->push_back({value, link, bold});
			if (end == std::string::npos) break;
			at = end;
			continue;
		}
		const size_t close = html.find('>', at);
		if (close == std::string::npos) break;
		std::string tag = html.substr(at + 1, close - at - 1);
		at = close + 1;
		const bool ending = !tag.empty() && tag[0] == '/';
		if (ending) tag = tag.substr(1);
		const size_t space = tag.find(' ');
		const bool empty = !tag.empty() && tag.back() == '/';
		std::string name = lower(tag.substr(0, space));
		if (!name.empty() && name.back() == '/') name.pop_back();
		if (name == "figure") {
			const size_t end = html.find("</figure>", at);
			if (end != std::string::npos) at = end + 9;
			continue;
		}
		if (!ending) {
			if (name == "h1" || name == "h2") begin(Block::Kind::Heading);
			else if (name == "p") begin(Block::Kind::Paragraph);
			else if (name == "br") { if (runs) runs->push_back({"\n", link, bold}); }
			else if (name == "strong" || name == "b") bold = true;
			else if (name == "a") {
				const size_t href = tag.find("href=\"");
				if (href != std::string::npos) {
					const size_t quote = tag.find('"', href + 6);
					link = wikiPageUnescape(tag.substr(href + 6, quote - href - 6));
					if (link.rfind("wiki://", 0) != 0) link.clear();
				}
			} else if (name == "table") {
				flush();
				table = Block{};table.kind = Block::Kind::Table;inTable = true;runs = nullptr;
				const size_t columns = tag.find("data-columns=\"");
				table.columns = columns != std::string::npos ? std::max(1, std::min(8, std::atoi(tag.c_str() + columns + 14))) : 1;
			} else if (name == "tr") { if (inTable) table.rows.emplace_back(); }
			else if (name == "td" || name == "th") {
				if (inTable && !table.rows.empty()) { table.rows.back().emplace_back();runs = &table.rows.back().back();inCell = true; }
				if (name == "th") { table.headRow = true;bold = true; }
			}
			(void)empty;
		} else {
			if (name == "h1" || name == "h2" || name == "p") flush();
			else if (name == "strong" || name == "b") bold = false;
			else if (name == "a") link.clear();
			else if (name == "td" || name == "th") { inCell = false;runs = nullptr;if (name == "th") bold = false; }
			else if (name == "table") { out.push_back(table);inTable = false;runs = nullptr; }
		}
	}
	flush();
	(void)inCell;
	return out;
}
std::string plainText(const std::vector<Block>& blocks) {
	std::string out;
	const auto addRuns = [&](const std::vector<Run>& runs) { for (const Run& run : runs) out += run.text; };
	for (const Block& block : blocks) {
		if (block.kind == Block::Kind::Table) {
			for (const auto& row : block.rows) for (const auto& cell : row) { addRuns(cell);out += " "; }
		} else addRuns(block.runs);
		out += "\n";
	}
	return out;
}
}  // namespace ei::wiki::page
