#include "ei_test.h"
#include "../EIFormats_sight_graph.h"
#include <limits>

EI_TEST_CASE(sight_graph_identity, "sight graph preserves full pair identity") {
 using namespace ei::sight_graph;
 std::vector<Query> rows{{1,7,List::InRange,3},{1,7,List::InRange,5},
  {1,7,List::OutOfRange,9},{7,1,List::InRange,2},
  {0xffffffffu,7,List::OutOfRange,11},{1,0xffffffffu,List::Pending,0}};
 const auto original=rows;const auto s=summarize(rows);
 CHECK(s.uniquePairs==4);CHECK(s.duplicateRows==2);CHECK(s.repeatedPairs==1);
 CHECK(s.crossListPairs==1);CHECK(s.lists[0]==3);CHECK(s.lists[1]==2);CHECK(s.lists[2]==1);
 CHECK(s.agedRows==5);CHECK(s.totalAge==30);CHECK(s.maxAge==11);
 CHECK(rows.size()==original.size());
 for(size_t i=0;i<rows.size();++i){CHECK(rows[i].listener==original[i].listener);CHECK(rows[i].target==original[i].target);CHECK(rows[i].list==original[i].list);CHECK(rows[i].age==original[i].age);}
}
EI_TEST_CASE(sight_graph_pending, "sight graph excludes pending union ages") {
 using namespace ei::sight_graph;
 const auto s=summarize({{3,4,List::Pending,std::numeric_limits<uint64_t>::max(),false,true},
  {3,4,List::Pending,std::numeric_limits<uint64_t>::max(),true,false}});
 CHECK(s.agedRows==0);CHECK(s.maxAge==0);CHECK(s.totalAge==0);
 CHECK(s.missingListeners==1);CHECK(s.missingTargets==1);
 CHECK(s.uniquePairs==1);CHECK(s.duplicateRows==1);CHECK(s.crossListPairs==0);
 const auto empty=summarize({});CHECK(empty.uniquePairs==0);CHECK(empty.duplicateRows==0);
 CHECK(empty.lists[0]==0 && empty.lists[1]==0 && empty.lists[2]==0);CHECK(empty.agedRows==0);
}
