#include "EIFormats_wikilibraryfile.h"
#include <atomic>
#include <algorithm>
#include <system_error>
#if defined(_WIN32)
#ifndef EI_WIKILIBRARY_WINDOWS_INCLUDED
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>
#endif
#else
#include <cerrno>
#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace ei::wiki::library {
namespace {
#if defined(_WIN32)
using LibraryHandle=HANDLE;
const LibraryHandle LibraryBadHandle=INVALID_HANDLE_VALUE;
void libraryClose(LibraryHandle handle){if(handle!=LibraryBadHandle)CloseHandle(handle);}
#else
using LibraryHandle=int;
constexpr LibraryHandle LibraryBadHandle=-1;
void libraryClose(LibraryHandle handle){if(handle!=LibraryBadHandle)close(handle);}
#endif
struct LibraryFileHandle {
 LibraryHandle value=LibraryBadHandle;
 explicit LibraryFileHandle(LibraryHandle handle):value(handle){}
 LibraryFileHandle(const LibraryFileHandle&)=delete;
 LibraryFileHandle& operator=(const LibraryFileHandle&)=delete;
 ~LibraryFileHandle(){libraryClose(value);}
 void close(){libraryClose(value);value=LibraryBadHandle;}
 bool valid()const{return value!=LibraryBadHandle;}
};
class LibraryFileLock {
 LibraryFileHandle handle_{LibraryBadHandle};
 bool locked_=false;
public:
 explicit LibraryFileLock(const std::filesystem::path& path){
  std::error_code error;std::filesystem::create_directories(path.parent_path(),error);if(error)return;
  auto lock=path;lock+=".lock";
#if defined(_WIN32)
  handle_.value=CreateFileW(lock.c_str(),GENERIC_READ|GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr);
  if(handle_.valid()){OVERLAPPED overlap{};locked_=LockFileEx(handle_.value,LOCKFILE_EXCLUSIVE_LOCK|LOCKFILE_FAIL_IMMEDIATELY,0,1,0,&overlap)!=0;}
#else
  handle_.value=open(lock.c_str(),O_CREAT|O_RDWR|O_CLOEXEC,0600);
  if(handle_.valid())locked_=flock(handle_.value,LOCK_EX|LOCK_NB)==0;
#endif
 }
 bool valid()const{return locked_;}
 // Closing releases the byte-range/flock lock even when the process exits.
};
Blob libraryFileLoad(const std::filesystem::path& path){
#if defined(_WIN32)
 LibraryFileHandle file(CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr));
 if(!file.valid()){const DWORD error=GetLastError();return {error==ERROR_FILE_NOT_FOUND||error==ERROR_PATH_NOT_FOUND?ReadKind::Missing:ReadKind::Failed,{}};}
 LARGE_INTEGER size{};if(!GetFileSizeEx(file.value,&size)||size.QuadPart<0)return {ReadKind::Failed,{}};
 if(uint64_t(size.QuadPart)>MaxBytes)return {ReadKind::TooLarge,{}};
#else
 LibraryFileHandle file(open(path.c_str(),O_RDONLY|O_CLOEXEC|O_NONBLOCK));
 if(!file.valid())return {errno==ENOENT?ReadKind::Missing:ReadKind::Failed,{}};
 struct stat info{};if(fstat(file.value,&info)||!S_ISREG(info.st_mode)||info.st_size<0)return {ReadKind::Failed,{}};
 if(uint64_t(info.st_size)>MaxBytes)return {ReadKind::TooLarge,{}};
#endif
 std::string bytes;char buffer[8192];
 for(;;){
#if defined(_WIN32)
  DWORD amount=0;if(!ReadFile(file.value,buffer,DWORD(std::min(sizeof(buffer),MaxBytes+1-bytes.size())),&amount,nullptr))return {ReadKind::Failed,{}};
#else
  ssize_t amount=::read(file.value,buffer,std::min(sizeof(buffer),MaxBytes+1-bytes.size()));if(amount<0){if(errno==EINTR)continue;return {ReadKind::Failed,{}};}
#endif
  if(amount==0)break;bytes.append(buffer,size_t(amount));if(bytes.size()>MaxBytes)return {ReadKind::TooLarge,{}};
 }
 return {ReadKind::Bytes,std::move(bytes)};
}
bool libraryFileReplace(const std::filesystem::path& path,std::string_view bytes){
 if(bytes.size()>MaxBytes)return false;
 static std::atomic<uint64_t> serial{0};std::filesystem::path temporary;LibraryFileHandle file(LibraryBadHandle);
 for(int attempt=0;attempt<64&&!file.valid();++attempt){
  temporary=path;
#if defined(_WIN32)
  temporary+=".tmp-"+std::to_string(GetCurrentProcessId())+"-"+std::to_string(++serial);
  file.value=CreateFileW(temporary.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
  if(!file.valid()&&GetLastError()!=ERROR_FILE_EXISTS&&GetLastError()!=ERROR_ALREADY_EXISTS)return false;
#else
  temporary+=".tmp-"+std::to_string(getpid())+"-"+std::to_string(++serial);
  file.value=open(temporary.c_str(),O_WRONLY|O_CREAT|O_EXCL|O_CLOEXEC,0600);if(!file.valid()&&errno!=EEXIST)return false;
#endif
 }
 if(!file.valid())return false;
 // Only this successfully created sibling may be removed on failure.
 struct Temporary {LibraryFileHandle& file;std::filesystem::path path;~Temporary(){file.close();std::error_code error;std::filesystem::remove(path,error);}} cleanup{file,temporary};
 size_t offset=0;
 while(offset<bytes.size()){
#if defined(_WIN32)
  DWORD amount=0;if(!WriteFile(file.value,bytes.data()+offset,DWORD(bytes.size()-offset),&amount,nullptr)||amount==0)return false;
#else
  const ssize_t amount=::write(file.value,bytes.data()+offset,bytes.size()-offset);if(amount<0){if(errno==EINTR)continue;return false;}if(amount==0)return false;
#endif
  offset+=size_t(amount);
 }
#if defined(_WIN32)
 if(!FlushFileBuffers(file.value))return false;file.close();
 return MoveFileExW(temporary.c_str(),path.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH)!=0;
#else
 if(fsync(file.value))return false;file.close();
 if(::rename(temporary.c_str(),path.c_str()))return false;
 // Rename is the commit point: a later directory fsync failure cannot be
 // reported as an uncommitted write. This is atomic replacement, not a
 // guarantee against filesystem/hardware failures during power loss.
 LibraryFileHandle directory(open(path.parent_path().c_str(),O_RDONLY|O_DIRECTORY|O_CLOEXEC));if(directory.valid())fsync(directory.value);return true;
#endif
}
Store libraryFileStore(const std::filesystem::path& path){return {[path]{return libraryFileLoad(path);},[path](std::string_view bytes){return libraryFileReplace(path,bytes);}};}
}
ProfileFile::ProfileFile(std::filesystem::path profileDirectory,plan::JsonReader reader):path_(std::move(profileDirectory)/"wiki-creations.json"),reader_(std::move(reader)){}
State ProfileFile::read()const {LibraryFileLock lock(path_);return lock.valid()?library::read(libraryFileStore(path_),reader_):State{{},Error::Unavailable};}
SaveResult ProfileFile::save(std::string id,std::string name,std::string type,int64_t updated,const plan::Plan& plan)const {LibraryFileLock lock(path_);if(!lock.valid())return {Error::Unavailable,{}};return library::save(libraryFileStore(path_),reader_,std::move(id),std::move(name),std::move(type),updated,plan);}
Error ProfileFile::remove(const std::string& id)const {LibraryFileLock lock(path_);return lock.valid()?library::remove(libraryFileStore(path_),reader_,id):Error::Unavailable;}
}
