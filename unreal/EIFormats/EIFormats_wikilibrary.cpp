#include "EIFormats_wikilibrary.h"
#include <algorithm>
#include <cmath>
#include <set>

namespace ei::wiki::library {
namespace {
size_t libraryCharacters(const std::string& text){return size_t(std::count_if(text.begin(),text.end(),[](unsigned char c){return (c&0xc0)!=0x80;}));}
std::string libraryTrim(const std::string& text){size_t first=0,last=text.size();while(first<last&&static_cast<unsigned char>(text[first])<=32)++first;while(last>first&&static_cast<unsigned char>(text[last-1])<=32)--last;return text.substr(first,last-first);}
bool libraryId(const std::string& id){return !id.empty()&&id.size()<=80&&std::all_of(id.begin(),id.end(),[](unsigned char c){return (c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='_'||c=='-';});}
void libraryQuote(std::string& out,const std::string& value){constexpr char Hex[]="0123456789abcdef";out+='"';for(unsigned char c:value)switch(c){case '"':out+="\\\"";break;case '\\':out+="\\\\";break;case '\b':out+="\\b";break;case '\f':out+="\\f";break;case '\n':out+="\\n";break;case '\r':out+="\\r";break;case '\t':out+="\\t";break;default:if(c<32){out+="\\u00";out+=Hex[c>>4];out+=Hex[c&15];}else out+=char(c);}out+='"';}
Error libraryWrite(const std::vector<Record>& records,const AtomicWriter& writer){const auto bytes=json(records);return !bytes.empty()&&writer&&writer(bytes)?Error::None:Error::WriteFailed;}
}
const char* message(Error error){switch(error){case Error::None:return "";case Error::Unavailable:return "Local storage is unavailable. Copy a link to keep your creation.";case Error::Corrupt:return "Saved creations cannot be read. Existing data was left untouched.";case Error::Full:return "You can save up to 100 creations. Remove one before saving another.";case Error::Invalid:return "This creation is invalid and cannot be saved.";case Error::WriteFailed:return "Could not save locally. Check free disk space and copy a link as a backup.";}return "Saved creations cannot be read. Existing data was left untouched.";}
std::optional<Record> clean(const Value& input){
 if(!input.isObject()||!input.get("id").isString()||!input.get("type").isString()||!input.get("name").isString())return {};
 Record out;out.id=input.get("id").text();out.type=input.get("type").text();const auto name=input.get("name").text();out.name=libraryTrim(name);
 if(!libraryId(out.id)||(out.type!="item"&&out.type!="spell"&&out.type!="character")||out.name.empty()||libraryCharacters(name)>120)return {};
 const auto& timestamp=input.get("updated");if(!timestamp.isNumber())return {};
 if(const auto integer=std::get_if<int64_t>(&timestamp.data)){if(*integer<0)return {};out.updated=*integer;}
 else {const double number=timestamp.number();if(!std::isfinite(number)||number<0||number>=9223372036854775808.0)return {};out.updated=int64_t(number);}
 const auto validated=plan::validate(input.get("plan"));if(!validated)return {};out.plan=*validated;
 if(out.type!="character"){if(out.plan.entries.size()!=1||out.plan.entries[0].key.rfind(out.type+"/",0)!=0)return {};out.plan.entries[0].slot="";out.plan.entries[0].count=1;}
 return out;
}
Value document(const Record& row){return Value::Object{{"id",row.id},{"type",row.type},{"name",row.name},{"updated",row.updated},{"plan",plan::document(row.plan)}};}
Value document(const std::vector<Record>& records){Value::Array rows;for(const auto& row:records)rows.push_back(document(row));return Value::Object{{"v",Version},{"records",std::move(rows)}};}
State validate(const Value& input){
 State result;if(!input.isObject()||!input.get("v").isNumber()||input.get("v").number()!=Version||!input.get("records").isArray()||input.get("records").array().size()>Limit){result.error=Error::Corrupt;return result;}
 std::set<std::string> ids;for(const auto& value:input.get("records").array()){const auto row=clean(value);if(!row||!ids.insert(row->id).second){result.records.clear();result.error=Error::Corrupt;return result;}result.records.push_back(*row);}
 std::stable_sort(result.records.begin(),result.records.end(),[](const Record& a,const Record& b){return a.updated>b.updated;});return result;
}
State read(std::string_view bytes,const plan::JsonReader& reader){if(bytes.size()>MaxBytes||!reader)return {{},Error::Corrupt};const auto value=reader(bytes);return value?validate(*value):State{{},Error::Corrupt};}
std::string json(const std::vector<Record>& records){
 if(records.size()>Limit)return {};std::set<std::string> ids;std::string out="{\"records\":[";bool comma=false;
 for(const auto& input:records){const auto record=clean(document(input));if(!record||!ids.insert(record->id).second)return {};const auto& row=*record;if(comma)out+=',';comma=true;out+="{\"id\":";libraryQuote(out,row.id);out+=",\"name\":";libraryQuote(out,row.name);out+=",\"plan\":";out+=plan::json(row.plan);out+=",\"type\":";libraryQuote(out,row.type);out+=",\"updated\":"+std::to_string(row.updated)+'}';}
 out+="],\"v\":1}";return out.size()<=MaxBytes?out:std::string();
}
SaveResult save(const State& current,std::string id,std::string name,std::string type,int64_t updated,const plan::Plan& plan,const AtomicWriter& writer){
 if(current.error!=Error::None)return {current.error,{}};if(current.records.size()>=Limit)return {Error::Full,{}};
 const auto row=clean(Value::Object{{"id",std::move(id)},{"name",std::move(name)},{"type",std::move(type)},{"updated",updated},{"plan",plan::document(plan)}});if(!row)return {Error::Invalid,{}};
 auto candidate=current.records;candidate.insert(candidate.begin(),*row);return {libraryWrite(candidate,writer),row};
}
Error remove(const State& current,const std::string& id,const AtomicWriter& writer){if(current.error!=Error::None)return current.error;auto candidate=current.records;candidate.erase(std::remove_if(candidate.begin(),candidate.end(),[&](const Record& row){return row.id==id;}),candidate.end());return libraryWrite(candidate,writer);}
State read(const Store& store,const plan::JsonReader& reader){if(!store.load)return {{},Error::Unavailable};const auto blob=store.load();if(blob.kind==ReadKind::Missing)return {};if(blob.kind==ReadKind::Failed)return {{},Error::Unavailable};if(blob.kind==ReadKind::TooLarge)return {{},Error::Corrupt};return read(blob.bytes,reader);}
SaveResult save(const Store& store,const plan::JsonReader& reader,std::string id,std::string name,std::string type,int64_t updated,const plan::Plan& plan){return save(read(store,reader),std::move(id),std::move(name),std::move(type),updated,plan,store.replace);}
Error remove(const Store& store,const plan::JsonReader& reader,const std::string& id){return remove(read(store,reader),id,store.replace);}
}
