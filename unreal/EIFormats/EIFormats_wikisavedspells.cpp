#include "EIFormats_wikisavedspells.h"

namespace ei::wiki::constructor {
std::vector<Choice> savedSpells(const GameData& game,const Catalog& pages,const std::vector<library::Record>& records,const std::string& campaign) {
 std::vector<Choice> out;
 for(const auto& record:records) {
  if(record.type!="spell" || record.plan.campaign!=campaign || record.plan.entries.empty())continue;
  const auto totals=plan::totals(game,pages,record.plan);
  if(totals.rows.empty() || !totals.rows[0].valid)continue;
  const auto magic=plan::spell(record.plan.entries[0]);
  if(magic.empty() || !variants::spellNumbers(game,magic).valid)continue;
  out.push_back({magic,record.name,true});
 }
 return out;
}
}
