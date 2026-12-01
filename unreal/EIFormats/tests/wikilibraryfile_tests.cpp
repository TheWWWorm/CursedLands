#include "../EIFormats_wikilibraryfile.h"
#include "ei_test.h"
#include <fstream>
#include <map>
#include <thread>
#include <condition_variable>
#include <mutex>
#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>
#else
#include <unistd.h>
#include <sys/stat.h>
#endif
namespace {
namespace LF=ei::wiki::library;
struct LibraryFileFixture {
 std::filesystem::path root;
 std::map<std::string,LF::Value> values;
 std::vector<LF::Record> rows;
 LibraryFileFixture(){
  const auto base=std::filesystem::temp_directory_path()/std::filesystem::u8path("wiki library file Ã¼Ð– ");
  for(int i=0;i<1000;++i){auto attempt=base;attempt+=std::to_string(std::chrono::steady_clock::now().time_since_epoch().count())+"-"+std::to_string(i);std::error_code error;if(std::filesystem::create_directory(attempt,error)){root=attempt;break;}}
  for(int i=0;i<2;++i){LF::Record row;row.id=i?"two":"one";row.name=i?"Second":"First";row.type="character";row.updated=i+1;row.plan=ei::wiki::plan::blank("cursed_lands");rows.push_back(row);}
  remember({});remember({rows[0]});remember({rows[1]});remember({rows[1],rows[0]});
 }
 ~LibraryFileFixture(){std::error_code error;if(!root.empty())std::filesystem::remove_all(root,error);}
 void remember(std::vector<LF::Record> rows){values.emplace(LF::json(rows),LF::document(rows));}
 auto reader(){return [this](std::string_view bytes)->std::optional<LF::Value>{const auto found=values.find(std::string(bytes));return found==values.end()?std::nullopt:std::optional<LF::Value>(found->second);};}
 static std::string bytes(const std::filesystem::path& path){std::ifstream file(path,std::ios::binary);return {std::istreambuf_iterator<char>(file),{}};}
 static void write(const std::filesystem::path& path,const std::string& bytes){std::filesystem::create_directories(path.parent_path());std::ofstream file(path,std::ios::binary);file.write(bytes.data(),std::streamsize(bytes.size()));}
 bool temporariesAbsent(const std::filesystem::path& directory){for(const auto& entry:std::filesystem::directory_iterator(directory))if(entry.path().filename().string().find(".tmp-")!=std::string::npos)return false;return true;}
};
}
EI_TEST_CASE(testWikiLibraryRealProfileFiles,"wiki library real bounded files fresh reopen and isolated Unicode profiles") {
 LibraryFileFixture f;CHECK(!f.root.empty());if(f.root.empty())return;
 LF::ProfileFile a(f.root/"A",f.reader()),b(f.root/"B",f.reader());CHECK(a.read().error==LF::Error::None&&a.read().records.empty());
 const auto& one=f.rows[0];const auto& two=f.rows[1];CHECK(a.save(one.id,one.name,one.type,one.updated,one.plan).error==LF::Error::None);CHECK(!std::filesystem::exists(b.path()));
 LF::ProfileFile reopened(f.root/"A",f.reader());const auto loaded=reopened.read();CHECK(loaded.error==LF::Error::None&&loaded.records.size()==1&&loaded.records[0].id==one.id);
 CHECK(b.save(two.id,two.name,two.type,two.updated,two.plan).error==LF::Error::None);CHECK(f.bytes(a.path())==LF::json({one})&&f.bytes(b.path())==LF::json({two}));
 CHECK(reopened.remove(one.id)==LF::Error::None&&reopened.read().records.empty());CHECK(b.read().records.size()==1);CHECK(f.temporariesAbsent(f.root/"A")&&f.temporariesAbsent(f.root/"B"));
 const std::string corrupt("{malformed unique bytes\0tail",28);
 f.write(a.path(),corrupt);CHECK(a.read().error==LF::Error::Corrupt);CHECK(a.save(one.id,one.name,one.type,one.updated,one.plan).error==LF::Error::Corrupt&&a.remove(one.id)==LF::Error::Corrupt);CHECK(f.bytes(a.path())==corrupt);
 int parses=0;LF::ProfileFile oversized(f.root/"oversized",[&](std::string_view)->std::optional<LF::Value>{++parses;return {};});const std::string huge(LF::MaxBytes+1,'x');f.write(oversized.path(),huge);CHECK(oversized.read().error==LF::Error::Corrupt&&parses==0);CHECK(oversized.remove("one")==LF::Error::Corrupt&&parses==0&&f.bytes(oversized.path())==huge);
 // A directory at the file path is an I/O failure, not a missing library.
 LF::ProfileFile blocked(f.root/"blocked",f.reader());std::filesystem::create_directories(blocked.path());CHECK(blocked.read().error==LF::Error::Unavailable);CHECK(blocked.save(one.id,one.name,one.type,one.updated,one.plan).error==LF::Error::Unavailable);
}
EI_TEST_CASE(testWikiLibraryRealTransactionLock,"wiki library actual OS lock spans read validate and replacement across instances") {
 LibraryFileFixture f;CHECK(!f.root.empty());if(f.root.empty())return;const auto& one=f.rows[0];const auto& two=f.rows[1];LF::ProfileFile seed(f.root/"shared",f.reader());CHECK(seed.save(one.id,one.name,one.type,one.updated,one.plan).error==LF::Error::None);
 std::mutex mutex;std::condition_variable condition;bool reading=false,release=false;auto reader=f.reader();
 LF::ProfileFile held(f.root/"shared",[&](std::string_view bytes)->std::optional<LF::Value>{std::unique_lock lock(mutex);reading=true;condition.notify_one();condition.wait(lock,[&]{return release;});return reader(bytes);});
 LF::State observed;std::thread thread([&]{observed=held.read();});{std::unique_lock lock(mutex);CHECK(condition.wait_for(lock,std::chrono::seconds(5),[&]{return reading;}));}
 LF::ProfileFile contender(f.root/"shared",f.reader());CHECK(contender.save(two.id,two.name,two.type,two.updated,two.plan).error==LF::Error::Unavailable);CHECK(f.bytes(seed.path())==LF::json({one}));
 {std::lock_guard lock(mutex);release=true;}condition.notify_one();thread.join();CHECK(observed.error==LF::Error::None&&observed.records.size()==1);
 CHECK(contender.save(two.id,two.name,two.type,two.updated,two.plan).error==LF::Error::None);const auto both=seed.read();CHECK(both.error==LF::Error::None&&both.records.size()==2&&both.records[0].id==two.id&&both.records[1].id==one.id);CHECK(f.temporariesAbsent(seed.path().parent_path()));
}
EI_TEST_CASE(testWikiLibraryPlatformWriteFailure,"wiki library platform file failures preserve exact previous bytes and remove owned temporaries") {
 LibraryFileFixture f;CHECK(!f.root.empty());if(f.root.empty())return;LF::ProfileFile file(f.root/"replace",f.reader());const auto& one=f.rows[0];const auto& two=f.rows[1];CHECK(file.save(one.id,one.name,one.type,one.updated,one.plan).error==LF::Error::None);const auto before=f.bytes(file.path());
 #if defined(_WIN32)
 HANDLE handle=CreateFileW(file.path().c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);CHECK(handle!=INVALID_HANDLE_VALUE);if(handle==INVALID_HANDLE_VALUE)return;
 CHECK(file.save(two.id,two.name,two.type,two.updated,two.plan).error==LF::Error::WriteFailed);CHECK(f.bytes(file.path())==before&&f.temporariesAbsent(file.path().parent_path()));CloseHandle(handle);
 #else
 if(geteuid()!=0){const auto parent=file.path().parent_path();CHECK(chmod(parent.c_str(),0500)==0);const auto result=file.save(two.id,two.name,two.type,two.updated,two.plan);CHECK(chmod(parent.c_str(),0700)==0);CHECK(result.error==LF::Error::WriteFailed);CHECK(f.bytes(file.path())==before&&f.temporariesAbsent(parent));}
 else {const auto blocker=f.root/"file-instead-of-profile-directory";f.write(blocker,"unchanged profile blocker");LF::ProfileFile invalid(blocker,f.reader());CHECK(invalid.save(two.id,two.name,two.type,two.updated,two.plan).error==LF::Error::Unavailable&&f.bytes(blocker)=="unchanged profile blocker");CHECK(f.bytes(file.path())==before);}
 #endif
 CHECK(file.save(two.id,two.name,two.type,two.updated,two.plan).error==LF::Error::None&&file.read().records.size()==2);
}
