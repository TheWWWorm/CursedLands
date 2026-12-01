#pragma once
#include <array>
#include <cstdint>
#include <map>
#include <vector>

namespace ei::sight_graph {
enum class List : uint8_t { InRange, OutOfRange, Pending };
struct Query {
 uint32_t listener=0,target=0;
 List list=List::InRange;
 uint64_t age=0; // Never read FrameInfo/GetAge for pending engine queries.
 bool listenerValid=true,targetValid=true;
};
struct Summary {
 std::array<uint64_t,3> lists{};
 uint64_t uniquePairs=0,duplicateRows=0,repeatedPairs=0,crossListPairs=0;
 uint64_t missingListeners=0,missingTargets=0,agedRows=0,maxAge=0,totalAge=0;
};
inline Summary summarize(const std::vector<Query>& queries) {
 Summary out;
 struct Entry {uint64_t count=0;uint8_t lists=0;};
 std::map<std::pair<uint32_t,uint32_t>,Entry> pairs;
 for(const auto& q:queries){
  const auto index=std::size_t(q.list);
  ++out.lists.at(index);
  out.missingListeners+=!q.listenerValid;out.missingTargets+=!q.targetValid;
  auto& pair=pairs[{q.listener,q.target}];++pair.count;pair.lists|=uint8_t(1u<<index);
  if(q.list!=List::Pending){++out.agedRows;out.totalAge+=q.age;if(q.age>out.maxAge)out.maxAge=q.age;}
 }
 out.uniquePairs=pairs.size();
 for(const auto& [key,entry]:pairs){
  out.duplicateRows+=entry.count-1;out.repeatedPairs+=entry.count>1;
  out.crossListPairs+=(entry.lists&(entry.lists-1))!=0;
 }
 return out;
}
}
