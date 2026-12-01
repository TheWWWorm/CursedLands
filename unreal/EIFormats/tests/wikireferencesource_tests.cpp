#include "../EIFormats_wikireferencesource.h"
#include "ei_test.h"
#include <chrono>
#include <cstring>
#include <filesystem>
#include <fstream>

namespace {
ei::DbValue referenceName(const char* name){ei::DbValue value;value.kind=ei::DbValue::Kind::String;value.s=name;return value;}
ei::DbValue referencePrice(double price){ei::DbValue value;value.kind=ei::DbValue::Kind::Number;value.n=price;return value;}
void reference32(ei::Bytes& bytes,uint32_t value){for(int at=0;at<4;++at)bytes.push_back(uint8_t(value>>(at*8)));}
ei::Bytes referenceArchive(const std::vector<std::pair<std::string,std::string>>& files) {
 ei::Bytes bytes;reference32(bytes,ei::ResArchive::MAGIC);reference32(bytes,uint32_t(files.size()));reference32(bytes,0);reference32(bytes,0);
 std::vector<uint32_t> offsets;for(const auto& file:files){offsets.push_back(uint32_t(bytes.size()));bytes.insert(bytes.end(),file.second.begin(),file.second.end());}
 const uint32_t table=uint32_t(bytes.size());std::string names;
 for(size_t at=0;at<files.size();++at){reference32(bytes,0);reference32(bytes,uint32_t(files[at].second.size()));reference32(bytes,offsets[at]);reference32(bytes,0);bytes.push_back(uint8_t(files[at].first.size()));bytes.push_back(uint8_t(files[at].first.size()>>8));reference32(bytes,uint32_t(names.size()));names+=files[at].first;}
 bytes.insert(bytes.end(),names.begin(),names.end());const uint32_t size=uint32_t(names.size());std::memcpy(bytes.data()+8,&table,4);std::memcpy(bytes.data()+12,&size,4);return bytes;
}
void referenceWrite(const std::filesystem::path& path,const ei::Bytes& bytes){std::ofstream file(path,std::ios::binary);file.write(reinterpret_cast<const char*>(bytes.data()),std::streamsize(bytes.size()));CHECK(file.good());}
struct ReferenceTemporary {
 std::filesystem::path path=std::filesystem::temp_directory_path()/std::filesystem::u8path("wiki source üЖ "+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
 ReferenceTemporary(){std::filesystem::create_directories(path/"base/res");std::filesystem::create_directories(path/"astral/res");}
 ~ReferenceTemporary(){std::error_code error;std::filesystem::remove_all(path,error);}
};
}
EI_TEST_CASE(testWikiReferenceDatabaseIsolation,"wiki merges missing LMP quests without touching primary rows or other tables") {
 auto primary=std::make_shared<ei::Database>();
 primary->appendMissing("quest_items",{{{"name",referenceName("Primary")},{"price",referencePrice(7)}}});
 primary->appendMissing("materials",{{{"name",referenceName("steel")},{"price",referencePrice(11)}}});
 ei::Database fallback;
 fallback.appendMissing("quest_items",{{{"name",referenceName("PRIMARY")},{"price",referencePrice(99)}},{{"name",referenceName("Missing")},{"price",referencePrice(13)}}});
 fallback.appendMissing("materials",{{{"name",referenceName("foreign")},{"price",referencePrice(99)}}});
 const auto view=ei::wiki::referenceDatabase(primary,fallback);
 CHECK(view!=primary && primary->table("quest_items").size()==1 && view->table("quest_items").size()==2);
 CHECK(ei::Database::number(*view->find("quest_items","primary"),"price")==7);
 CHECK(ei::Database::number(*view->find("quest_items","missing"),"price")==13);
 CHECK(!view->find("materials","foreign") && !primary->find("quest_items","missing"));
 CHECK(ei::wiki::referenceDatabase(view,fallback)==view);
 CHECK(ei::wiki::referenceDatabase({},fallback)==nullptr);
}
EI_TEST_CASE(testWikiReferenceRootAndTextLeases,"wiki LMP text uses source-specific read-only leases and primary collision precedence") {
 ReferenceTemporary directory;ei::GameData base,astral;
 const auto pathString=[](const std::filesystem::path& path){const auto utf8=path.u8string();return std::string(utf8.begin(),utf8.end());};
 base.root=pathString(directory.path/"base");astral.root=pathString(directory.path/"astral");
 base.db=std::make_shared<ei::Database>();astral.db=std::make_shared<ei::Database>();base.codePage=astral.codePage=1252;
 base.texts=ei::ResArchive::fromBytes(referenceArchive({{"questitem collision","Primary mod name"}}));
 astral.texts=ei::ResArchive::fromBytes(referenceArchive({}));
 auto absent=ei::wiki::referenceSource(base);CHECK(absent->db==base.db && absent->text("questitem missing").empty());
 referenceWrite(directory.path/"base/res/textslmp.res",referenceArchive({{"questitem missing","Base\r\nDescription"},{"questitem collision","Wrong fallback"}}));
 referenceWrite(directory.path/"astral/res/textslmp.res",referenceArchive({{"questitem missing","Astral\r\nDescription"}}));
 auto b=ei::wiki::referenceSource(base,[](const std::string&,const std::string& raw){return "policy:"+raw;});
 auto a=ei::wiki::referenceSource(astral);
 CHECK(b->text("QUESTITEM MISSING")=="policy:Base\nDescription");
 CHECK(a->text("questitem missing")=="Astral\nDescription");
 CHECK(b->text("questitem collision")=="policy:Primary mod name");
 CHECK(base.text("questitem missing").empty() && astral.text("questitem missing").empty());
 // Owning text archives survive removal of their file; primary text is borrowed.
 std::filesystem::remove(directory.path/"base/res/textslmp.res");
 CHECK(b->text("questitem missing")=="policy:Base\nDescription" && absent->text("questitem missing").empty());
}
