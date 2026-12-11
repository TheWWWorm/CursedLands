#pragma once
// WikiCatalog, WikiKnowledge and WikiLore's article pages: the same catalog in the same order and each
// page's HTML byte for byte, so a Godot oracle can check every page in every language
// (tools/tests/test_unreal_wikipage.py). The HTML is then read into blocks as WikiHtml.to_bbcode does.
#include "EIFormats_modjson.h"
#include "EIFormats_sidequests.h"
#include "EIFormats_tutorial.h"
#include "EIFormats_wiki.h"
#include "EIFormats_wikicut.h"
#include <map>
#include <set>
#include <string>
#include <vector>

namespace ei::wiki::page {
struct Entry {
	std::string key, title, category, kind, value;
	std::vector<std::string> aliases;
};
struct Edge { std::string relation, key, detail, variant; };
// WikiKnowledge._pin: a map's marker, in shares of the picture from its top left.
struct Pin {
	std::string key, title, kind;
	float x = 0, y = 0;
};
// WikiCatalog.page's "preview" as ui/wiki_preview.gd reads it.
struct Preview {
	std::string kind;                      // "", item, creature, map, scene, allod
	std::string value;                     // item: the specification; creature: the prototype; map: the picture; scene: the zone
	std::string figure, texture, identity; // creature: appearance.template, appearance.texture
	int skin = -1;                         // creature: appearance.skin
	std::string lookModel, lookTexture;    // item: look_override (the cut models)
	std::string mask, layer;               // item: another build's skin for an armour's plain picture
	bool representative = false;
	int width = 1, height = 1;             // map: "dimensions"
};
struct Page {
	std::string html, guide, subtitle, variant;
	std::vector<Pin> pins;
	Preview preview;
};
struct Options {
	std::string language = "en";
	int armorFormula = 0;
	const modjson::Value* lore = nullptr;  // EIWikiLoreData.inl: {texts, campaigns, sources}
	std::vector<sidequests::Quest> sideQuests;
	std::vector<std::string> recentHints;  // TutorialProgress.recent
	std::set<std::string> metHints;        // TutorialProgress.has
	std::string helpKey;                   // EIKeymap.key_of("tutorial_script")
	tutorial::Device device;               // TutorialGuide.article's input device and bindings (PAR-4125143)
	bool skillResetButton = true;          // GameData.option("skill_reset_button")
	std::string campaign = "cursed_lands";
	const GameData* source = nullptr;  // The installed game behind a text view: its picture archives, and WikiLore's sources before LiA's text patches
};

// Blocks of one article (WikiHtml.to_bbcode).
struct Run { std::string text, link; bool bold = false; };
struct Block {
	enum class Kind { Paragraph, Heading, Table, Items } kind = Kind::Paragraph;
	std::vector<Run> runs;                              // Paragraph, Heading
	int columns = 0;                                    // Table
	std::vector<std::vector<std::vector<Run>>> rows;    // Table: rows, cells, runs; the first row is the head
	bool headRow = false;
};
std::vector<Block> parseHtml(const std::string& html);
// What a page's parsed text reads: for the comparison of whole articles.
std::string plainText(const std::vector<Block>& blocks);

// Godot's String.naturalnocasecmp_to on UTF-8, and Array.sort_custom's SortArray: an equal title keeps
// the place Godot's unstable sort gives it.
int naturalCompare(const std::string& a, const std::string& b);
void sortLikeGodot(std::vector<std::string>& keys, const std::function<bool(const std::string&, const std::string&)>& less);

// RemakeText.t for this module's strings (generated: EIFormats_wikipage_text.h).
std::string text(const std::string& english, const std::string& language);
// All side quests of an installed game's maps/*.mq, in file order.
std::vector<sidequests::Quest> readSideQuests(const GameData& game);
// The port keeps its older page keys (no escaping, material/<id>); these are Godot's keys and back.
std::string godotKey(const std::string& portKey);
std::string portKey(const std::string& godotKey);

class Model {
public:
	void rebuild(const GameData& game, const cut::Data& cut, const Options& options);
	const std::map<std::string, Entry>& entries() const { return entries_; }
	const std::vector<std::string>& insertionOrder() const { return order_; }
	const std::vector<std::string>& ordered() const { return ordered_; }
	const std::map<std::string, std::string>& subtitles() const { return subtitles_; }
	bool has(const std::string& key) const { return entries_.count(key) != 0; }
	// WikiCatalog.search with an empty query: the listed pages of a category, Godot's order.
	std::vector<std::string> listed(const std::string& category, const std::string& subcategory = {}) const;
	// WikiCatalog.page: `variant` as chosen; a stale one falls back to the page's first.
	Page page(const std::string& key, const std::string& variant = {});
	std::vector<std::string> variantsFor(const std::string& key) const;
	std::string versionLabel(const std::string& key, const std::string& id) const;
	std::string versionTitle(const std::string& key) const;
	std::string displayItemTitle(const std::string& id) const;
	bool craftable(const std::string& key) const;
	// Each entry's reading of the map's markers.
	const std::vector<Pin>* pins(const std::string& key) const;
	std::string addVariant(const std::string& spell);
private:
	struct Quest { play::QuestDoc doc; const DbRow* row = nullptr; const sidequests::Quest* side = nullptr; };
	void add(const std::string& key, const std::string& title, const std::string& category, const std::string& kind, const std::string& value);
	void addSpell(const std::string& spell);
	void link(const std::string& from, const std::string& relation, const std::string& to, const std::string& detail = {});
	void pin(const std::string& mapKey, const std::string& target, float px, float py, int width, int height, const std::string& kind);
	std::string t(const std::string& english) const;
	const GameData& assets() const { return options_.source ? *options_.source : *game_; }
	std::string itemTitle(const std::string& id) const;
	std::string spellTitle(const std::string& spell) const;
	std::string runeTitle(const std::string& code) const;
	bool runeListed(const std::string& code) const;
	std::string runeCode(const std::string& spec) const;
	std::string authoredName(const std::string& id) const;
	std::string itemKey(const std::string& id) const;
	std::string knowledgeKey(const std::string& spec) const;
	std::string itemLink(const std::string& id, const std::string& title) const;
	std::string spellLink(const std::string& spell);
	std::string mapPage(const std::string& id) const;
	std::string questPage(const std::string& id) const;
	std::string questGuide(const std::string& id) const;
	std::string itemPage(const std::string& id);
	std::string materialPage(const std::string& id) const;
	std::string spellPage(const std::string& spell);
	std::string runePage(const std::string& code);
	std::string creaturePage(const std::string& value);
	std::string creatureCutHtml(const std::string& proto) const;
	std::string itemCutHtml(const std::string& base) const;
	std::string mechanicsPage(const std::string& topic);
	std::string guidePage(const std::string& id) const;
	std::string recentPage() const;
	std::string cutPage(const Entry& entry, Preview& preview) const;
	std::string cutOverview() const;
	std::string loreHtml(const std::string& key) const;
	std::string knowledgeHtml(const std::string& key) const;
	std::string sourceLabel(const std::string& key) const;
	std::string loreProse(const std::string& text) const;
	bool sectionMatches(const modjson::Value& section) const;
	std::string loreSourceText(const std::string& key) const;
	std::string loreText(const std::string& english) const;
	std::string guideTitle(const std::string& id) const;
	std::string figureTitle(const std::string& figure) const;
	std::string paletteTitle(const std::string& texture) const;
	std::string faceTitle(const std::string& id) const;
	std::string itemModelTitle(const std::string& model) const;
	bool placedCreature(const std::string& proto) const;
	bool obtainable(const std::string& base) const;
	Preview mapPreview(const std::string& id) const;
	Preview itemPreview(const std::string& value) const;
	Preview lorePreview(const std::string& key) const;
	std::vector<std::string> appearanceChoices(const std::string& proto) const;
	std::string appearanceLabel(const std::string& proto, const std::string& texture) const;
	std::string templateFor(const std::string& proto) const;
	void refreshGuides();
	void prepareItems();
	void indexWorld();
	void addCut();
	void addLore();
	void buildKnowledge();
	void connectLore();

	const GameData* game_ = nullptr;
	const cut::Data* cut_ = nullptr;
	Options options_;
	daylight::Campaign campaign_;
	std::map<std::string, Entry> entries_;
	std::vector<std::string> order_, ordered_;
	std::map<std::string, std::vector<std::string>> families_;
	std::vector<std::string> familyOrder_;
	std::map<std::string, std::string> fixed_, familyNames_, placeholderNames_, creatureNames_;
	std::vector<std::string> placeholderOrder_;
	std::map<std::string, std::vector<std::string>> creatureFamilies_;
	std::set<std::string> spellCodes_, unlisted_;
	std::vector<std::string> spellCodeOrder_;
	std::map<std::string, Quest> quests_;
	std::map<std::string, std::vector<std::string>> questZones_;
	std::vector<std::string> questZoneOrder_;
	std::map<std::string, std::vector<Edge>> links_;
	std::set<std::string> seen_;
	std::map<std::string, std::vector<Pin>> pins_;
	std::map<std::string, std::string> subtitles_;
	mutable std::map<std::string, std::string> loreHashes_;
};
}  // namespace ei::wiki::page
