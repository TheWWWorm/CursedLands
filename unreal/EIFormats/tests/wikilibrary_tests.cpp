#include "../EIFormats_wikilibrary.h"
#include "ei_test.h"
#include "wikilibrary_golden.h"
#include <limits>

namespace {
ei::wiki::library::Value libraryTestRows(const ei::wiki::library::State& state){using V=ei::wiki::library::Value;V::Array rows;for(const auto& record:state.records)rows.push_back(ei::wiki::library::document(record));return rows;}
}
EI_TEST_CASE(testWikiLibraryOriginalAllCases,"wiki library all174original schemas and72file scenarios plus18real save types") {
 namespace L=ei::wiki::library;using V=L::Value;size_t validations=0,files=0,saved=0;
 for(const auto& [name,context]:wikiLibraryGolden::Contexts){
  const auto campaign=std::string(name).substr(0,std::string(name).find(':'));const auto blank=ei::wiki::plan::blank(campaign);
  for(const auto& row:context.get("validation").array()){const auto before=row.get("input");const auto actual=L::clean(before);const auto result=actual?L::document(*actual):V(V::Object{});CHECK(result==row.get("clean"));CHECK(before==row.get("input"));++validations;}
  const auto reader=[&](std::string_view bytes)->std::optional<V>{const auto& parses=context.get("json_reader");const auto key=std::string(bytes);return parses.has(key)?std::optional<V>(parses.get(key)):std::nullopt;};
  for(const auto& row:context.get("files").array()){const auto kind=row.get("name").text();L::State state;
   if(row.has("raw"))state=L::read(row.get("raw").text(),reader);
   else if(row.has("input"))state=L::validate(row.get("input"));
   else if(kind=="missing")state=L::read(L::Store{[]{return L::Blob{};},{}},reader);
   else {int parses=0;const size_t size=kind=="over2m"?L::MaxBytes+1:L::MaxBytes;state=L::read(std::string(size,' '),[&](std::string_view)->std::optional<V>{++parses;return V::Object{{"v",1},{"records",V::Array{}}};});CHECK(parses==(kind=="over2m"?0:1));}
   if(row.has("state")){const auto& expected=row.get("state");CHECK(std::string(L::message(state.error))==expected.get("error").text());CHECK(libraryTestRows(state)==expected.get("records"));}
   if(row.has("state_count"))CHECK(state.records.size()==size_t(row.get("state_count").integer()));
   if(row.has("save_error")){int writes=0;const auto result=L::save(state,"new_record","New","character",12345,blank,[&](std::string_view){++writes;return true;});CHECK(std::string(L::message(result.error))==row.get("save_error").text());CHECK(writes==0);CHECK(row.get("unchanged").boolean());}
   if(row.has("remove_error")){int writes=0;const auto result=L::remove(state,"fixed_record-1",[&](std::string_view){++writes;return true;});CHECK(std::string(L::message(result))==row.get("remove_error").text());CHECK(writes==0);}
   ++files;
  }
  const auto& persistence=context.get("persistence");CHECK(persistence.get("read_count").integer()==3&&persistence.get("after_remove_count").integer()==2&&persistence.get("removed_only_requested").boolean()&&persistence.get("temporary_absent").boolean());
  for(const auto& source:persistence.get("saved").array()){const auto plan=ei::wiki::plan::validate(source.get("plan"));CHECK(plan);if(!plan)continue;std::string written;const auto result=L::save({},"0123456789abcdef0123456789abcdef",source.get("record_name").text(),source.get("type").text(),12345,*plan,[&](std::string_view bytes){written=bytes;return true;});CHECK(result.error==L::Error::None&&result.record&& !written.empty());if(result.record)CHECK(ei::wiki::plan::document(result.record->plan)==source.get("plan"));CHECK(source.get("id_is_random32hex").boolean()&&source.get("timestamp_nonnegative").boolean());++saved;}
 }
 CHECK(validations==174&&files==72&&saved==18);
}
EI_TEST_CASE(testWikiLibraryFailureTransactions,"wiki library failed writers corrupt stores limits and independent profiles never overwrite data") {
 namespace L=ei::wiki::library;using V=L::Value;auto blank=ei::wiki::plan::blank("cursed_lands");L::State empty;std::string image="original bytes";int writes=0;
 const auto failed=L::save(empty,"record","Name","character",1,blank,[&](std::string_view){++writes;return false;});CHECK(failed.error==L::Error::WriteFailed&&failed.record&&image=="original bytes"&&empty.records.empty()&&writes==1);
 L::Store corrupt{[]{return L::Blob{L::ReadKind::Bytes,"broken bytes"};},[&](std::string_view bytes){image=bytes;++writes;return true;}};
 const auto invalid=[](std::string_view)->std::optional<V>{return {};};writes=0;CHECK(L::save(corrupt,invalid,"record","Name","character",1,blank).error==L::Error::Corrupt);CHECK(L::remove(corrupt,invalid,"record")==L::Error::Corrupt);CHECK(writes==0&&image=="original bytes");
 L::Store unavailable{[]{return L::Blob{L::ReadKind::Failed,{}};},corrupt.replace};CHECK(L::read(unavailable,invalid).error==L::Error::Unavailable);CHECK(L::save(unavailable,invalid,"record","Name","character",1,blank).error==L::Error::Unavailable&&writes==0);
 L::Store oversize{[]{return L::Blob{L::ReadKind::TooLarge,{}};},corrupt.replace};CHECK(L::read(oversize,invalid).error==L::Error::Corrupt);CHECK(L::save(oversize,invalid,"record","Name","character",1,blank).error==L::Error::Corrupt&&writes==0);
 auto seed=L::save(empty,"one","First","character",1,blank,[](std::string_view){return true;});CHECK(seed.record);if(!seed.record)return;L::State first{{*seed.record}};const auto preserved=L::document(first.records);
 CHECK(L::save(first,"bad id","Name","character",2,blank,corrupt.replace).error==L::Error::Invalid);CHECK(writes==0&&L::document(first.records)==preserved);
 CHECK(L::save(first,"one","Duplicate","character",2,blank,corrupt.replace).error==L::Error::WriteFailed);CHECK(writes==0&&L::document(first.records)==preserved);
 int removeWrites=0;CHECK(L::remove(first,"missing",[&](std::string_view bytes){++removeWrites;return bytes==L::json(first.records);})==L::Error::None&&removeWrites==1);CHECK(L::document(first.records)==preserved);
 const auto record=L::document(*seed.record);auto huge=record;huge["updated"]=std::numeric_limits<double>::infinity();CHECK(!L::clean(huge));huge["updated"]=9223372036854775808.0;CHECK(!L::clean(huge));huge["updated"]=true;CHECK(!L::clean(huge));
 CHECK(L::validate(V::Object{{"v",true},{"records",V::Array{}}}).error==L::Error::Corrupt);auto badPlan=record;badPlan["plan"]["v"]=true;CHECK(!L::clean(badPlan));
 std::string profileA,profileB;L::Store a{[]{return L::Blob{};},[&](std::string_view bytes){profileA=bytes;return true;}},b{[]{return L::Blob{};},[&](std::string_view bytes){profileB=bytes;return true;}};
 CHECK(L::save(a,invalid,"a","Profile A","character",1,blank).error==L::Error::None);CHECK(!profileA.empty()&&profileB.empty());CHECK(L::save(b,invalid,"b","Profile B","character",2,blank).error==L::Error::None);CHECK(!profileB.empty()&&profileA!=profileB);
}
