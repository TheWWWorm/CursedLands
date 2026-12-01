#pragma once
#include "EIFormats_wikiplan.h"

namespace ei::wiki::library {
using Value=plan::Value;
constexpr int Version=1,Limit=100;
constexpr size_t MaxBytes=2000000;
enum class Error { None,Unavailable,Corrupt,Full,Invalid,WriteFailed };
const char* message(Error);
struct Record {std::string id,type,name;int64_t updated=0;plan::Plan plan;};
struct State {std::vector<Record> records;Error error=Error::None;};
std::optional<Record> clean(const Value&);
Value document(const Record&);
Value document(const std::vector<Record>&);
State validate(const Value&);
// JSON belongs to the engine adapter. The core owns all typed schema checks.
State read(std::string_view bytes,const plan::JsonReader&);
std::string json(const std::vector<Record>&);
struct SaveResult {Error error=Error::None;std::optional<Record> record;};
// A backend must atomically replace the profile-local file with the complete
// UTF-8 bytes, or return false while preserving the previous bytes exactly.
using AtomicWriter=std::function<bool(std::string_view)>;
SaveResult save(const State&,std::string id,std::string name,std::string type,int64_t updated,const plan::Plan&,const AtomicWriter&);
Error remove(const State&,const std::string& id,const AtomicWriter&);
enum class ReadKind { Missing,Bytes,Failed,TooLarge };
struct Blob {ReadKind kind=ReadKind::Missing;std::string bytes;};
struct Store {std::function<Blob()> load;AtomicWriter replace;};
State read(const Store&,const plan::JsonReader&);
SaveResult save(const Store&,const plan::JsonReader&,std::string id,std::string name,std::string type,int64_t updated,const plan::Plan&);
Error remove(const Store&,const plan::JsonReader&,const std::string& id);
}
