#pragma once
#include <string>
#include <string_view>
#include <vector>

namespace ei::wiki::browse {
struct Choice { const char* id;const char* label; };
const std::vector<std::string>& categories();
const std::vector<Choice>& itemTypes();
// The descriptor is supplied by the loaded database adapter. No translated
// captions or item IDs are used to infer a category.
struct ItemDescriptor { std::string table,armorSlot;int weaponType=-1;bool wand=false; };
std::string subcategory(const ItemDescriptor& item);
std::string uriEncode(std::string_view value);
std::string uriDecode(std::string_view value);
struct Route { std::string key,variant; };
// Accept an internal key or a safe wiki:// link. Browser/network URLs never
// become game navigation. The optional version is decoded only once.
Route route(std::string_view value);

struct Filter {
 std::string category="All pages",subcategory,query;
 bool selectCategory(const std::string& value,bool clearQuery=false);
 bool selectSubcategory(const std::string& value);
 bool follow(const Route& destination);
};
struct Visit {
 std::string key,variant;
 double scroll=0;
 std::string highlight;  // WikiPanel history entry's highlight: the creature a map visit marks (PAR-6515777)
};
class History {
public:
 // As in WikiPanel, revisiting the current key updates its variant without
 // adding a duplicate. A different key drops the forward branch, capped100.
 const Visit* navigate(std::string key,std::string variant,double currentScroll);
 const Visit* step(int direction,double currentScroll);
 const Visit* current() const;
 // The current visit's highlight, kept with that visit for Back / Forward.
 void mark(std::string highlight) {if(position>=0 && size_t(position)<visits.size())visits[size_t(position)].highlight=std::move(highlight);}
 bool back() const {return position>0;}
 bool forward() const {return position>=0 && size_t(position+1)<visits.size();}
 size_t size() const {return visits.size();}
 void clear();
private:
 std::vector<Visit> visits;
 int position=-1;
};
}
