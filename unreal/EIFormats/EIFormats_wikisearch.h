#pragma once
#include <string>
#include <string_view>
#include <vector>

namespace ei::wiki::search {
// Godot and browser normalization/distance differences are explicit profiles.
// The index uses Godot's natural ordering; web locale ordering is audited in
// the read-only browser oracle rather than imitated with a machine C locale.
enum class Profile { Godot, Web };
std::string normalize(std::string_view value,Profile profile=Profile::Godot);
int distance(std::string_view left,std::string_view right,Profile profile=Profile::Godot);
int score(std::string_view query,std::string_view title,std::string_view text={},Profile profile=Profile::Godot);
// score() calls so far (AUD-933d55b: each builds a one-row index; a list filtered on every key uses Index::ranks).
unsigned long long scoreCalls();
int naturalCompare(std::string_view left,std::string_view right);

struct Document {
 std::string key,title,text,category,subcategory,kind;
 std::vector<std::string> aliases;
 bool listed=true;
};
struct Hit { std::string key;int rank=0; };
class Index {
public:
 void rebuild(std::vector<Document> documents,Profile profile=Profile::Godot);
 std::vector<Hit> query(std::string_view value,const std::string& category="All pages",const std::string& subcategory={}) const;
 // Each row's rank in row order, -1 where it does not match: score(value, title, text) of each row, prepared once,
 // without query()'s exact-match cut, filters or order (AUD-933d55b, the planner's item picker).
 std::vector<int> ranks(std::string_view value) const;
 std::vector<std::string> subcategories() const;
 size_t size() const { return rows.size(); }
private:
 struct Prepared {
  std::u32string title,text;
  std::vector<std::u32string> words;
 };
 struct Row { Document document;Prepared primary;std::vector<Prepared> aliases; };
 std::vector<Row> rows;
 Profile mode=Profile::Godot;
 static Prepared prepare(std::string_view title,std::string_view text,Profile profile);
 static int ranked(const std::u32string& query,const Prepared& row,Profile profile);
};
}
