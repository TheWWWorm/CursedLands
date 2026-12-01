#pragma once
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
namespace ei::stream_events {
enum class Kind:unsigned {Create,Delete};
enum class Type:unsigned {Unknown,Texture2D,TextureCube,RenderTarget2D,StaticMesh,SkeletalMesh,Other,Count};
struct Record {std::uint64_t epoch=0;std::uintptr_t identity=0;int index=-1;Kind kind=Kind::Create;Type type=Type::Unknown;};
// Fixed append-only publication: constructors/callbacks allocate nothing and never wait.
template<std::size_t Capacity=512> class Ledger {
 struct Slot {Record record;std::atomic<bool> ready{false};};
 std::array<Slot,Capacity> slots{};std::array<std::atomic<unsigned>,unsigned(Type::Count)*2> totals{};
 std::atomic<bool> active{false},begun{false};std::atomic<std::uint64_t> reserved{0};std::atomic<unsigned> writers{0};
public:
 static constexpr std::size_t capacity=Capacity;
 bool begin(){if(begun.exchange(true,std::memory_order_acq_rel))return false;active.store(true,std::memory_order_release);return true;}
 void end(){active.store(false,std::memory_order_release);}
 bool enabled()const{return active.load(std::memory_order_acquire);}
 void append(const Record& record){
  writers.fetch_add(1,std::memory_order_acq_rel);
  if(!active.load(std::memory_order_acquire)){writers.fetch_sub(1,std::memory_order_release);return;}
  totals[unsigned(record.type)*2+unsigned(record.kind)].fetch_add(1,std::memory_order_relaxed);
  const auto position=reserved.fetch_add(1,std::memory_order_relaxed);
  if(position<Capacity){slots[std::size_t(position)].record=record;slots[std::size_t(position)].ready.store(true,std::memory_order_release);}
  writers.fetch_sub(1,std::memory_order_release);
 }
 std::uint64_t count()const{return reserved.load(std::memory_order_acquire);}
 std::uint64_t overflow()const{const auto n=count();return n>Capacity?n-Capacity:0;}
 unsigned total(Type type,Kind kind)const{return totals[unsigned(type)*2+unsigned(kind)].load(std::memory_order_acquire);}
 bool read(std::size_t i,Record& out)const{if(i>=Capacity||i>=count()||!slots[i].ready.load(std::memory_order_acquire))return false;out=slots[i].record;return true;}
 bool complete()const{const auto n=count();if(enabled()||writers.load(std::memory_order_acquire)||n>Capacity)return false;Record r;for(std::size_t i=0;i<n;++i)if(!read(i,r))return false;return count()==n&&!enabled()&&writers.load(std::memory_order_acquire)==0;}
 bool coversEpochs(std::uint64_t begin,std::uint64_t end)const{
  if(!complete()||end<begin||count()!=end-begin)return false;
  Record r,previous;for(std::size_t i=0;i<count();++i){if(!read(i,r)||r.epoch<=begin||r.epoch>end)return false;for(std::size_t j=0;j<i;++j)if(read(j,previous)&&previous.epoch==r.epoch)return false;}
  return true;
 }
 bool currentCreate(std::size_t i)const{
  Record event;if(enabled()||!complete()||!read(i,event)||event.kind!=Kind::Create)return false;
  Record later;for(std::size_t j=0;j<count();++j)if(read(j,later)&&later.index==event.index&&later.epoch>event.epoch)return false;
  return true;
 }
};
}
