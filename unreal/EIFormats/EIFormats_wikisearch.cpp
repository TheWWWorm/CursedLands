#include "EIFormats_wikisearch.h"
#include "EIFormats_wikiunicode.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cstdlib>
#include <limits>
#include <set>

namespace ei::wiki::search {
namespace {
std::u32string wikiSearchDecode(std::string_view value) {
 std::u32string out;
 for(size_t i=0;i<value.size();) {
  const auto first=uint8_t(value[i]);uint32_t point=first;size_t count=1;
  if(first>=0xC2 && first<=0xDF){point=first&31;count=2;}
  else if(first>=0xE0 && first<=0xEF){point=first&15;count=3;}
  else if(first>=0xF0 && first<=0xF4){point=first&7;count=4;}
  else if(first>=0x80){out+=char32_t(0xFFFD);++i;continue;}
  bool valid=i+count<=value.size();
  for(size_t j=1;valid && j<count;++j) {
   const auto byte=uint8_t(value[i+j]);valid=(byte&0xC0)==0x80;point=(point<<6)|(byte&63);
  }
  valid=valid && !(count==3 && point<0x800) && !(count==4 && point<0x10000)
   && point<=0x10FFFF && !(point>=0xD800 && point<=0xDFFF);
  if(!valid){out+=char32_t(0xFFFD);++i;continue;}
  out+=char32_t(point);i+=count;
 }
 return out;
}
std::string wikiSearchEncode(const std::u32string& value) {
 std::string out;
 for(uint32_t point:value) {
  if(point<0x80)out+=char(point);
  else if(point<0x800){out+=char(0xC0|(point>>6));out+=char(0x80|(point&63));}
  else if(point<0x10000){out+=char(0xE0|(point>>12));out+=char(0x80|((point>>6)&63));out+=char(0x80|(point&63));}
  else {out+=char(0xF0|(point>>18));out+=char(0x80|((point>>12)&63));out+=char(0x80|((point>>6)&63));out+=char(0x80|(point&63));}
 }
 return out;
}
char32_t wikiSearchLower(char32_t point) {
 if(point==0x130)return U'i';
 const auto first=std::begin(detail::WikiLowerRanges),last=std::end(detail::WikiLowerRanges);
 auto at=std::upper_bound(first,last,uint32_t(point),[](uint32_t p,const auto& row){return p<row.first;});
 if(at!=first){--at;if(point<=at->last && (point-at->first)%at->step==0)return char32_t(int64_t(point)+at->delta);}
 return point;
}
bool wikiSearchSpace(char32_t point,Profile profile) {
 if((point>=9 && point<=13) || point==32)return true;
 if(profile==Profile::Godot)return false; // actual RegEx \s uses the ASCII class
 return point==0xA0 || point==0x1680 || (point>=0x2000 && point<=0x200A)
  || point==0x2028 || point==0x2029 || point==0x202F || point==0x205F || point==0x3000
  || point==0xFEFF;
}
template<size_t N> bool wikiSearchProperty(char32_t point,const detail::WikiPropertyRange (&rows)[N]) {
 auto at=std::upper_bound(std::begin(rows),std::end(rows),uint32_t(point),[](uint32_t p,const auto& row){return p<row.first;});
 return at!=std::begin(rows) && point<=(--at)->last;
}
bool wikiSearchFinalSigma(const std::u32string& text,size_t position) {
 size_t before=position;
 while(before && wikiSearchProperty(text[before-1],detail::WikiIgnorableRanges))--before;
 if(!before || !wikiSearchProperty(text[before-1],detail::WikiCasedRanges))return false;
 size_t after=position+1;
 while(after<text.size() && wikiSearchProperty(text[after],detail::WikiIgnorableRanges))++after;
 return after==text.size() || !wikiSearchProperty(text[after],detail::WikiCasedRanges);
}
std::u32string wikiSearchNormalize(std::string_view value,Profile profile) {
 std::u32string out;
 const auto add=[&](char32_t point) {
  if(point==U'-' || point==0x2013 || wikiSearchSpace(point,profile))point=U' ';
  if(point!=U' ' || out.empty() || out.back()!=U' ')out+=point;
 };
 const auto decoded=wikiSearchDecode(value);
 for(size_t position=0;position<decoded.size();++position) {
  const char32_t raw=decoded[position];
  char32_t point=wikiSearchLower(raw);
  if(profile==Profile::Web && raw==0x3A3 && wikiSearchFinalSigma(decoded,position))point=0x3C2;
  if(point==0x451)point=0x435;
  if(point==0xE4)point=U'a';if(point==0xF6)point=U'o';if(point==0xFC)point=U'u';
  if(point==0xDF){add(U's');add(U's');continue;}
  if(profile==Profile::Godot){add(point==0xE9?U'e':point);continue;}
  if(point>=0xAC00 && point<=0xD7A3) {
   const auto syllable=point-0xAC00;add(char32_t(0x1100+syllable/588));add(char32_t(0x1161+(syllable%588)/28));
   if(syllable%28)add(char32_t(0x11A7+syllable%28));continue;
  }
  auto at=std::lower_bound(std::begin(detail::WikiCanonicalFolds),std::end(detail::WikiCanonicalFolds),uint32_t(point),
   [](const auto& row,uint32_t p){return row.point<p;});
  if(at!=std::end(detail::WikiCanonicalFolds) && at->point==point){for(const char32_t* p=at->text;*p;++p)add(*p);}
  else add(point);
 }
 return out;
}
std::u32string wikiSearchUnits(const std::u32string& value,Profile profile) {
 if(profile==Profile::Godot)return value;
 std::u32string out;
 for(uint32_t point:value) {
  if(point<=0xFFFF)out+=char32_t(point);
  else {point-=0x10000;out+=char32_t(0xD800+(point>>10));out+=char32_t(0xDC00+(point&1023));}
 }
 return out;
}
int wikiSearchDistance(const std::u32string& left,const std::u32string& right,int limit) {
 if(std::abs(int64_t(left.size())-int64_t(right.size()))>limit)return limit+1;
 // Three rows suffice for optimal-string-alignment transpositions. A narrow
 // band bounds runtime fuzzy matching even for very long modded tokens.
 const int infinity=std::numeric_limits<int>::max()/4;
 std::vector<int> previous2(right.size()+1,infinity),previous(right.size()+1,infinity),now(right.size()+1,infinity);
 for(size_t j=0;j<=right.size() && j<=size_t(limit);++j)previous[j]=int(j);
 for(size_t i=1;i<=left.size();++i) {
  const size_t low=i>size_t(limit)?i-size_t(limit):1,high=std::min(right.size(),i+size_t(limit));
  now[0]=i<=size_t(limit)?int(i):infinity;
  if(low>1)now[low-1]=infinity;
  if(high<right.size())now[high+1]=infinity;
  int minimum=now[0];
  for(size_t j=low;j<=high;++j) {
   now[j]=std::min({previous[j]+1,now[j-1]+1,previous[j-1]+int(left[i-1]!=right[j-1])});
   if(i>1 && j>1 && left[i-1]==right[j-2] && left[i-2]==right[j-1])now[j]=std::min(now[j],previous2[j-2]+1);
   minimum=std::min(minimum,now[j]);
  }
  if(minimum>limit)return limit+1;
  previous2.swap(previous);previous.swap(now);
 }
 return previous[right.size()];
}
bool wikiSearchWord(char32_t point){return (point>=U'a' && point<=U'z') || (point>=0x430 && point<=0x44F) || (point>=U'0' && point<=U'9');}
}

std::string normalize(std::string_view value,Profile profile){return wikiSearchEncode(wikiSearchNormalize(value,profile));}
int distance(std::string_view left,std::string_view right,Profile profile) {
 const auto a=wikiSearchUnits(wikiSearchDecode(left),profile),b=wikiSearchUnits(wikiSearchDecode(right),profile);
 if(std::abs(int64_t(a.size())-int64_t(b.size()))>2)return 99;
 return wikiSearchDistance(a,b,int(std::max(a.size(),b.size())));
}
Index::Prepared Index::prepare(std::string_view title,std::string_view text,Profile profile) {
 Prepared out;out.title=wikiSearchNormalize(title,profile);
 out.text=wikiSearchNormalize(std::string(title)+" "+std::string(text),profile);
 std::set<std::u32string> words;std::u32string word;
 for(char32_t point:out.text) {
  if(wikiSearchWord(point))word+=point;
  else if(!word.empty()){words.insert(wikiSearchUnits(word,profile));word.clear();}
 }
 if(!word.empty())words.insert(wikiSearchUnits(word,profile));
 out.words.assign(words.begin(),words.end());return out;
}
int Index::ranked(const std::u32string& raw,const Prepared& row,Profile profile) {
 const size_t first=raw.find_first_not_of(U' '),last=raw.find_last_not_of(U' ');
 if(first==std::u32string::npos)return 0;
 const auto query=raw.substr(first,last-first+1);if(query==row.title)return 1000;
 int rank=row.title.rfind(query,0)==0?800:row.title.find(query)!=std::u32string::npos?600:100;
 size_t begin=0;
 while(begin<query.size()) {
  const size_t end=std::min(query.find(U' ',begin),query.size());const auto word=query.substr(begin,end-begin);begin=end+1;
  if(row.text.find(word)!=std::u32string::npos)continue;
  const auto units=wikiSearchUnits(word,profile);if(units.size()<4)return -1;
  const int limit=units.size()<8?1:2;int closest=99;
  for(const auto& candidate:row.words)closest=std::min(closest,wikiSearchDistance(units,candidate,limit));
  if(closest>limit)return -1;rank-=closest*30;
 }
 return rank;
}
namespace { std::atomic<unsigned long long> scoreCount{0}; }
unsigned long long scoreCalls() { return scoreCount.load(); }
int score(std::string_view query,std::string_view title,std::string_view text,Profile profile) {
 // Same preparation as the cached index; exposed for original/web oracles.
 ++scoreCount;
 Index index;index.rebuild({{"sample",std::string(title),std::string(text),"","","",{},true}},profile);
 const auto hits=index.query(query);return hits.empty()?-1:hits[0].rank;
}
int naturalCompare(std::string_view left,std::string_view right) {
 auto a=wikiSearchDecode(left),b=wikiSearchDecode(right);
 for(auto& point:a)point=wikiSearchLower(point);for(auto& point:b)point=wikiSearchLower(point);
 size_t i=0,j=0;
 while(i<a.size() && j<b.size()) {
  if(a[i]>=U'0' && a[i]<=U'9' && b[j]>=U'0' && b[j]<=U'9') {
   const size_t ab=i,bb=j;while(i<a.size() && a[i]>=U'0' && a[i]<=U'9')++i;while(j<b.size() && b[j]>=U'0' && b[j]<=U'9')++j;
   size_t az=ab,bz=bb;while(az<i && a[az]==U'0')++az;while(bz<j && b[bz]==U'0')++bz;
   if(i-az!=j-bz)return i-az<j-bz?-1:1;
   for(size_t k=0;k<i-az;++k)if(a[az+k]!=b[bz+k])return a[az+k]<b[bz+k]?-1:1;
  } else {if(a[i]!=b[j])return a[i]<b[j]?-1:1;++i;++j;}
 }
 return i<a.size()?1:j<b.size()?-1:0;
}
void Index::rebuild(std::vector<Document> documents,Profile profile) {
 mode=profile;rows.clear();rows.reserve(documents.size());
 for(auto& document:documents) {
  if(!document.listed || (document.kind=="spell" && (document.key.find('{')!=std::string::npos
   || document.key.find("%7B")!=std::string::npos || document.key.find("%7b")!=std::string::npos)))continue;
  Row row;row.primary=prepare(document.title,document.text,mode);
  for(const auto& alias:document.aliases)row.aliases.push_back(prepare(alias,{},mode));
  row.document=std::move(document);rows.push_back(std::move(row));
 }
}
std::vector<Hit> Index::query(std::string_view value,const std::string& category,const std::string& subcategory) const {
 struct Ranked {const Row* row;int rank;};std::vector<Ranked> rankedRows;
 const auto normalized=wikiSearchNormalize(value,mode);bool exact=false;
 for(const auto& row:rows) {
  const auto& document=row.document;
  if(category!="All pages" && document.category!=category)continue;
  if(!subcategory.empty() && (document.kind!="item" || document.subcategory!=subcategory))continue;
  int rank=ranked(normalized,row.primary,mode);
  for(const auto& alias:row.aliases)rank=std::max(rank,ranked(normalized,alias,mode));
  if(rank>=0){rankedRows.push_back({&row,rank});exact|=rank>=100;}
 }
 const bool queryPresent=normalized.find_first_not_of(U' ')!=std::u32string::npos;
 if(exact)rankedRows.erase(std::remove_if(rankedRows.begin(),rankedRows.end(),[](const auto& row){return row.rank<100;}),rankedRows.end());
 std::sort(rankedRows.begin(),rankedRows.end(),[queryPresent](const Ranked& a,const Ranked& b){
  if(a.rank!=b.rank)return a.rank>b.rank;
  const auto& left=a.row->document;const auto& right=b.row->document;
  if(queryPresent && left.kind!=right.kind && (left.kind=="character" || right.kind=="character"))return left.kind=="character";
  const int compared=naturalCompare(left.title,right.title);return compared?compared<0:left.key<right.key;
 });
 std::vector<Hit> out;out.reserve(rankedRows.size());for(const auto& row:rankedRows)out.push_back({row.row->document.key,row.rank});return out;
}
std::vector<int> Index::ranks(std::string_view value) const {
 const auto normalized=wikiSearchNormalize(value,mode);
 std::vector<int> out;out.reserve(rows.size());
 for(const auto& row:rows) {
  int rank=ranked(normalized,row.primary,mode);
  for(const auto& alias:row.aliases)rank=std::max(rank,ranked(normalized,alias,mode));
  out.push_back(rank>=0?rank:-1);
 }
 return out;
}
std::vector<std::string> Index::subcategories() const {
 std::set<std::string> values;for(const auto& row:rows)if(row.document.kind=="item" && !row.document.subcategory.empty())values.insert(row.document.subcategory);
 return {values.begin(),values.end()};
}
}
