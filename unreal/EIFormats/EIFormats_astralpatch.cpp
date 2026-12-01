#include "EIFormats_astralpatch.h"
#include "EIFormats_transitions.h"

namespace ei::astral {
namespace {
void AstralSetStatus(Status* out,Status value){if(out)*out=value;}
bool AstralUtf8Offsets(const std::string& text,std::vector<size_t>& offsets) {
    offsets={0};
    for(size_t i=0;i<text.size();) {
        const unsigned char first=static_cast<unsigned char>(text[i]);
        const size_t n=first<0x80?1:first>=0xc2&&first<=0xdf?2:first>=0xe0&&first<=0xef?3:first>=0xf0&&first<=0xf4?4:0;
        if(!n||n>text.size()-i)return false;
        uint32_t cp=first& (n==1?0x7f:n==2?0x1f:n==3?0x0f:0x07);
        for(size_t k=1;k<n;++k){const auto b=static_cast<unsigned char>(text[i+k]);if((b&0xc0)!=0x80)return false;cp=(cp<<6)|(b&0x3f);}
        if((n==2&&cp<0x80)||(n==3&&cp<0x800)||(n==4&&cp<0x10000)||cp>0x10ffff||(cp>=0xd800&&cp<=0xdfff))return false;
        i+=n;offsets.push_back(i);
    }
    return true;
}
#include "EIFormats_astralpatch_data.inl"
}

std::string fingerprint(const Bytes& bytes) {
    const auto digest=transitions::sha256(bytes.data(),bytes.size());
    constexpr char Hex[]="0123456789abcdef";
    std::string result;result.reserve(64);
    for(uint8_t byte:digest){result.push_back(Hex[byte>>4]);result.push_back(Hex[byte&15]);}
    return result;
}
std::string fingerprint(const std::string& text){return fingerprint(Bytes(text.begin(),text.end()));}

Bytes applyBytes(const BinaryPatch& patch,const Bytes& input,Status* status) {
    const auto source=fingerprint(input);
    AstralSetStatus(status,Status::Unrecognized);
    if(source==patch.after){AstralSetStatus(status,input.size()==patch.outputBytes?Status::AlreadyCanonical:Status::Rejected);return input;}
    if(source!=patch.before)return input;
    AstralSetStatus(status,Status::Rejected);
    // The authored catalog's largest output is <1MiB; a corrupt recipe must
    // not allocate an unbounded buffer before its output hash can reject it.
    constexpr size_t MaxOutput=128*1024*1024;
    if(patch.outputBytes>MaxOutput)return input;
    Bytes output;output.reserve(patch.outputBytes);
    size_t cursor=0;
    for(const auto& edit:patch.edits) {
        if(edit.at<cursor||edit.at>input.size()||edit.remove>input.size()-edit.at)return input;
        const size_t copied=edit.at-cursor;
        if(copied>patch.outputBytes-output.size())return input;
        output.insert(output.end(),input.begin()+cursor,input.begin()+edit.at);
        if(edit.insert.size()>patch.outputBytes-output.size())return input;
        output.insert(output.end(),edit.insert.begin(),edit.insert.end());
        cursor=edit.at+edit.remove;
    }
    if(input.size()-cursor>patch.outputBytes-output.size())return input;
    output.insert(output.end(),input.begin()+cursor,input.end());
    if(output.size()!=patch.outputBytes||fingerprint(output)!=patch.after)return input;
    AstralSetStatus(status,Status::Applied);return output;
}

std::string applyText(const TextPatch& patch,const std::string& input,const std::string& language,
    const std::function<std::string(const std::string&)>& remake,Status* status) {
    const auto source=fingerprint(input);
    std::string result=input;
    AstralSetStatus(status,Status::Unrecognized);
    if(source!=patch.canonical) {
        const auto variant=patch.variants.find(source);
        if(variant==patch.variants.end())return input;
        AstralSetStatus(status,Status::Rejected);
        std::vector<size_t> offsets;
        if(!AstralUtf8Offsets(input,offsets))return input;
        const size_t characters=offsets.size()-1;
        size_t cursor=0;result.clear();
        for(const auto& edit:variant->second) {
            if(edit.at<cursor||edit.at>characters||edit.remove>characters-edit.at)return input;
            std::vector<size_t> insertedOffsets;
            if(!AstralUtf8Offsets(edit.insert,insertedOffsets))return input;
            result.append(input,offsets[cursor],offsets[edit.at]-offsets[cursor]);
            result+=edit.insert;cursor=edit.at+edit.remove;
        }
        result.append(input,offsets[cursor],std::string::npos);
        if(fingerprint(result)!=patch.canonical)return input;
        AstralSetStatus(status,Status::Applied);
    } else AstralSetStatus(status,Status::AlreadyCanonical);
    if(!patch.remakeKey.empty()) {
        const size_t lang=language=="ru"?1:language=="de"?2:0;
        return remake?remake(patch.remakeKey)+patch.suffix:patch.localized[lang];
    }
    return result;
}

const Catalog& official(){static const Catalog CatalogData=AstralMakeCatalog();return CatalogData;}
Bytes databaseEntry(const std::string& name,const Bytes& input,Status* status) {
    const auto patch=official().database.find(lower(name));
    if(patch==official().database.end()){AstralSetStatus(status,Status::Unrecognized);return input;}
    return applyBytes(patch->second,input,status);
}
Bytes mapFile(const std::string& path,const Bytes& input,Status* status) {
    const auto patch=official().files.find(lower(path));
    if(patch==official().files.end()){AstralSetStatus(status,Status::Unrecognized);return input;}
    return applyBytes(patch->second,input,status);
}
std::string sourceText(const GameData& game,const std::string& key) {
    const std::string name=lower(key);
    if(!game.officialAstral || !official().texts.count(name))return game.text(key);
    const ResArchive* archive=game.textArchive();
    Bytes raw=archive?archive->read(name):Bytes();
    if(raw.empty())if(const ResArchive* lmp=game.textLmpArchive();lmp && lmp!=archive)raw=lmp->read(name);
    std::string s=text::toUtf8(raw,game.codePage);
    s.erase(std::remove(s.begin(),s.end(),'\r'),s.end());
    return s;
}
std::string text(const std::string& key,const std::string& input,const std::string& language,
    const std::function<std::string(const std::string&)>& remake,Status* status) {
    const auto patch=official().texts.find(lower(key));
    if(patch==official().texts.end()){AstralSetStatus(status,Status::Unrecognized);return input;}
    return applyText(patch->second,input,language,remake,status);
}
}
