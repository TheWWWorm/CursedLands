#pragma once
// Official LiA 1.01/1.02 corrections, applied to exact recognized inputs only.
// AST patches and sleeping-script position migration are separate work.
#include "EIFormats.h"

namespace ei::astral {
enum class Status { Unrecognized, AlreadyCanonical, Applied, Rejected };
struct BinaryEdit { size_t at=0, remove=0; Bytes insert; };
struct BinaryPatch { std::string before, after; size_t outputBytes=0; std::vector<BinaryEdit> edits; };
struct TextEdit { size_t at=0, remove=0; std::string insert; }; // Unicode scalar indexes, as Godot String.substr
struct TextPatch {
    std::string canonical;
    std::map<std::string,std::vector<TextEdit>> variants;
    std::array<std::string,3> localized;
    std::string remakeKey, suffix;
};
struct Catalog {
    unsigned revision=0;
    std::map<std::string,BinaryPatch> database, files;
    std::map<std::string,TextPatch> texts;
};
std::string fingerprint(const Bytes& bytes);
std::string fingerprint(const std::string& text);
Bytes applyBytes(const BinaryPatch& patch,const Bytes& input,Status* status=nullptr);
std::string applyText(const TextPatch& patch,const std::string& input,const std::string& language,
    const std::function<std::string(const std::string&)>& remake={},Status* status=nullptr);
const Catalog& official();
Bytes databaseEntry(const std::string& name,const Bytes& input,Status* status=nullptr);
Bytes mapFile(const std::string& path,const Bytes& input,Status* status=nullptr);
std::string text(const std::string& key,const std::string& input,const std::string& language,
    const std::function<std::string(const std::string&)>& remake={},Status* status=nullptr);
// WikiLore.source_text: for a text the official corrections replace, the archive's own text (GameData.archive_text,
// CR removed, textslmp.res when texts.res has none) that the reviewed lore history follows; any other key as
// game.text gives it (AUD-d668e92: the corrected quest q10j failed the source hash in every language).
std::string sourceText(const GameData& game,const std::string& key);
}
