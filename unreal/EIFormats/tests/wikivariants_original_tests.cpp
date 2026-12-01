#include "../EIFormats_wikivariants.h"
#include "../EIFormats_wikireferencesource.h"
#include "../EIFormats_astralpatch.h"
#include "ei_test.h"
#include <cstdlib>
#include <algorithm>
#include <cctype>
#include <fstream>
#include <iomanip>
#include <sstream>

EI_TEST_CASE(testWikiCalculatedOriginalVectors,"wiki calculated original data vectors for both campaigns and three languages") {
 const char* requests=std::getenv("EI_WIKI_VARIANTS_REQUESTS");
 const char* output=std::getenv("EI_WIKI_VARIANTS_NATIVE_OUTPUT");
 if(!requests || !output)return;
 std::ifstream input(requests);std::ofstream vectors(output);CHECK(input.good() && vectors.good());
 if(!input.good() || !vectors.good())return;
 vectors<<std::setprecision(17);
 const auto tuning=ei::play::tuning();
 std::map<std::string,std::unique_ptr<ei::GameData>> sources;
 std::string line;
 while(std::getline(input,line)) {
  if(!line.empty() && line.back()=='\r')line.pop_back();
  std::istringstream parts(line);std::string campaign,language,kind,specification;
  std::getline(parts,campaign,'\t');std::getline(parts,language,'\t');std::getline(parts,kind,'\t');std::getline(parts,specification);
  const std::string key=campaign+":"+language;
  if(!sources.count(key)) {
   std::string locale=language;std::transform(locale.begin(),locale.end(),locale.begin(),[](unsigned char c){return char(std::toupper(c));});
   const std::string variable=campaign=="lost_in_astral"?"EI_WIKI_VARIANTS_ASTRAL_ROOT":"EI_WIKI_VARIANTS_BASE_"+locale;
   const char* root=std::getenv(variable.c_str());CHECK(root && *root);if(!root)continue;
   auto source=std::make_unique<ei::GameData>();source->root=root;source->language=language;
   source->database=ei::ResArchive::open(source->findFile("res/database.res"));
   source->texts=ei::ResArchive::open(source->findFile("res/texts.res"));
   CHECK(source->database && source->texts);if(!source->database || !source->texts)continue;
   source->codePage=ei::text::detectCodePage(*source->texts);
   source->officialAstral=campaign=="lost_in_astral";
   if(source->officialAstral)source->database->entryFilter=[](const std::string& name,const ei::Bytes& bytes){return ei::astral::databaseEntry(name,bytes);};
   source->db=std::make_shared<ei::Database>(ei::Database::load(*source->database));
   auto reference=ei::wiki::referenceSource(*source);
   // Preserve source lifetime alongside the borrowed text view.
   sources.emplace(key+":primary",std::move(source));
   sources.emplace(key,std::move(reference));
  }
  const auto& source=*sources.at(key);vectors<<line;
  if(kind=="default")vectors<<'\t'<<ei::wiki::variants::defaultItem(source,specification);
  else if(kind=="item") {
   const auto view=ei::wiki::variants::itemNumbers(source,specification);CHECK(view.valid);
   vectors<<'\t'<<view.valid<<'\t'<<view.blueprint<<'\t'<<view.weapon<<'\t'<<view.armor
    <<'\t'<<view.minimum<<'\t'<<view.maximum<<'\t'<<view.attack<<'\t'<<view.defence<<'\t'<<view.range
    <<'\t'<<view.weight<<'\t'<<view.value<<'\t'<<view.durability<<'\t'<<view.slots<<'\t'<<view.energy<<'\t'<<view.components;
   for(const auto& array:{view.primary,view.secondary,view.damageTypes})for(float value:array)vectors<<'\t'<<value;
  } else if(kind=="spell") {
   const auto view=ei::wiki::variants::spellNumbers(source,specification);CHECK(view.valid);
   vectors<<'\t'<<view.valid<<'\t'<<view.power<<'\t'<<view.stamina<<'\t'<<view.complexity<<'\t'<<view.range<<'\t'<<view.area
    <<'\t'<<view.radius<<'\t'<<view.duration<<'\t'<<view.value<<'\t'<<view.targets<<'\t'<<view.flags<<'\t'<<view.filter;
  } else if(kind=="material") {
   const auto view=ei::wiki::variants::materialNumbers(source,specification);CHECK(view.valid);
   vectors<<'\t'<<view.valid<<'\t'<<view.damage<<'\t'<<view.weight<<'\t'<<view.durability<<'\t'<<view.value
    <<'\t'<<view.energy<<'\t'<<view.slots<<'\t'<<view.skill;
   for(float value:view.resist)vectors<<'\t'<<value;
  } else CHECK(false);
  vectors<<'\n';
 }
 CHECK(vectors.good() && sources.size()==12);
 CHECK(ei::play::tuning().hpVal==tuning.hpVal && ei::play::tuning().mpVal==tuning.mpVal);
}
