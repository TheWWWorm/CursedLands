// Read-only probe: compile EIFormats/*.cpp and this file with -I EIFormats.
#include "EIFormats_astralpatch.h"
#include <cstdio>
int main(int argc,char** argv) {
 ei::GameData game;
 for(int i=1;i<argc;++i){
  std::string error;if(!game.open(argv[i],&error)){printf("ERROR %s\n",error.c_str());return 2;}
  printf("OPEN\t%d\t%d\n",i-1,int(game.officialAstral));
  auto original=ei::ResArchive::open(game.findFile("res/database.res"));
  for(const auto& row:ei::astral::official().database){const auto raw=original->read(row.first);const auto actual=game.database->read(row.first);printf("DB\t%d\t%s\t%s\t%s\t%zu\n",i-1,row.first.c_str(),ei::astral::fingerprint(raw).c_str(),ei::astral::fingerprint(actual).c_str(),actual.size());}
  for(const auto& row:ei::astral::official().files){ei::GameData raw;raw.root=argv[i];const auto before=raw.readFile(row.first);const auto actual=game.readFile(row.first);printf("FILE\t%d\t%s\t%s\t%s\t%zu\n",i-1,row.first.c_str(),ei::astral::fingerprint(before).c_str(),ei::astral::fingerprint(actual).c_str(),actual.size());}
  for(const auto* language:{"en","ru","de"}){game.language=language;for(const auto& row:ei::astral::official().texts){const auto actual=game.text(row.first);printf("TEXT\t%d\t%s\t%s\t%s\t%zu\n",i-1,language,row.first.c_str(),ei::astral::fingerprint(actual).c_str(),actual.size());}}
 }
 return 0;
}
