#pragma once
#include "EIFormats_wikilibrary.h"
#include <filesystem>

namespace ei::wiki::library {
// Exactly one active profile, supplied by the engine; never a campaign save.
// Each operation takes an OS lock covering fresh read + validation + replace.
// The small stable .lock sidecar must remain: deleting it can split locks.
class ProfileFile {
 std::filesystem::path path_;
 plan::JsonReader reader_;
public:
 ProfileFile(std::filesystem::path profileDirectory,plan::JsonReader reader);
 const std::filesystem::path& path()const{return path_;}
 State read()const;
 SaveResult save(std::string id,std::string name,std::string type,int64_t updated,const plan::Plan&)const;
 Error remove(const std::string& id)const;
};
}
