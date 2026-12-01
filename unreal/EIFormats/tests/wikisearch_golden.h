// Synthetic fixtures captured from actual Godot/native-remake and web source.
// Fixtures SHA256: bd80bd9c38983afec8af0133b6800e3ad4142e9e79ffbfb2ea21e9570ae5027b
// Godot WikiSearch SHA256: fe5d6c469f13f5f5cc35cdf57ba158449becce49eced937c9ebe44b1e91a0caa
// Web search SHA256: c27375aa1378b56b593b7c67122fc381c58b1199d976690a3e23e251a7a41743
struct WikiNormalizeGolden { const char *input,*godot,*web; };
const WikiNormalizeGolden WikiNormalizeValues[] = {
 {"GR\303\234N Stra\303\237e Caf\303\251","grun strasse cafe","grun strasse cafe"},
 {"\320\247\320\201\320\240\320\235\320\220\320\257 \320\261\321\200\320\276\320\275\321\217","\321\207\320\265\321\200\320\275\320\260\321\217 \320\261\321\200\320\276\320\275\321\217","\321\207\320\265\321\200\320\275\320\260\321\217 \320\261\321\200\320\276\320\275\321\217"},
 {"fire\011 arrow\015\012","fire arrow ","fire arrow "},
 {"a\314\210","a\314\210","a"},
 {"\303\251","e","e"},
 {"e\314\201","e\314\201","e"},
 {"\320\271","\320\271","\320\270"},
 {"\320\270\314\206","\320\270\314\206","\320\270"},
 {"\320\201","\320\265","\320\265"},
 {"\320\201\320\273\320\272\320\260\342\200\223\320\274\320\265\321\207","\320\265\320\273\320\272\320\260 \320\274\320\265\321\207","\320\265\320\273\320\272\320\260 \320\274\320\265\321\207"},
 {"  two\302\240 words  "," two\302\240 words "," two words "},
 {"\360\220\220\200 A","\360\220\220\250 a","\360\220\220\250 a"},
 {"\352\260\201","\352\260\201","\341\204\200\341\205\241\341\206\250"},
 {"\341\274\204\316\273\317\206\316\261","\341\274\204\316\273\317\206\316\261","\316\261\316\273\317\206\316\261"},
 {"\316\237\316\243","\316\277\317\203","\316\277\317\202"},
 {"\357\273\277test","\357\273\277test"," test"},
 {"test\302\205word","test\302\205word","test\302\205word"},
};
struct WikiScoreGolden { const char *query,*title,*text; int godot,web; };
const WikiScoreGolden WikiScoreValues[] = {
 {"swrod","Long sword","",70,70},
 {"schwert","Schwert","",1000,1000},
 {"schwert","Bronzeschwert","",600,600},
 {"grun","Gr\303\274n","",1000,1000},
 {"\321\207\320\265\321\200\320\275\320\260\321\217","\320\247\321\221\321\200\320\275\320\260\321\217","",1000,1000},
 {"fire\011 arrow","Fire arrow","",1000,1000},
 {"zz","Long sword","",-1,-1},
 {"brnoze swrod","Bronze sword","",40,40},
 {"axe","Axle","",-1,-1},
 {"sword","Equipment","A sword is equipped",100,100},
 {"cafe\314\201","Caf\303\251","",70,1000},
 {"\320\262\320\276\320\270\320\275","\320\222\320\276\320\271\320\275","",70,1000},
 {"\316\261\316\273\317\206\316\261","\341\274\204\316\273\317\206\316\261","",-1,1000},
 {"\360\237\230\200sword","\360\237\230\203sword","",70,-1},
 {"skelton","Skeleton","",70,70},
 {"aurevior","Au revoir","",-1,-1},
 {" ","Any page","",0,0},
 {"\320\236\321\201","\316\237\316\243","",-1,-1},
};
struct WikiDistanceGolden { const char *left,*right; int godot,web; };
const WikiDistanceGolden WikiDistanceValues[] = {
 {"swrod","sword",1,1},
 {"kitten","sitting",3,3},
 {"abc","abcdef",99,99},
 {"\360\237\230\200x","x",1,2},
 {"\360\237\230\200\360\237\230\200x","x",2,99},
 {"\320\271","\320\270",1,1},
 {"same","same",0,0},
};
struct WikiNaturalGolden { const char *left,*right; int comparison; };
const WikiNaturalGolden WikiNaturalValues[] = {
 {"Rune 2","Rune 10",-1},
 {"Rune 02","Rune 2",0},
 {"a","A",0},
 {".a","a",-1},
 {"A 0","A 00",0},
 {"A 9b","A 9a",1},
 {"\303\226l","Ofen",1},
 {"\320\234\320\265\321\207 2","\320\234\320\265\321\207 10",-1},
};
std::vector<ei::wiki::search::Document> wikiSearchOracleDocuments() { return {
 {"item/hero","Hero","","Items","weapon_sword","item",{},true},
 {"character/hero","Hero","","Characters","","character",{"Mira","\320\234\320\270\321\200\320\260"},true},
 {"item/sword10","Sword 10","","Items","weapon_sword","item",{},true},
 {"item/sword2","Sword 2","","Items","weapon_sword","item",{},true},
 {"item/boot","Boots","","Items","armor_boots","item",{},true},
 {"item/hidden","Secret sword","","Items","weapon_sword","item",{},false},
 {"spell/arrow{e1}","Fire arrow variant","","Spells","","spell",{},true},
 {"spell/arrow%7Be1%7D","Encoded fire arrow variant","","Spells","","spell",{},true},
}; }
struct WikiQueryGolden { const char *query,*category,*subcategory; std::vector<std::string> keys; };
const WikiQueryGolden WikiQueryValues[] = {
 {"hero","All pages","",{"character/hero","item/hero"}},
 {"Mira","All pages","",{"character/hero"}},
 {"\320\234\320\270\321\200\320\260","All pages","",{"character/hero"}},
 {"","Items","weapon_sword",{"item/hero","item/sword2","item/sword10"}},
 {"","Items","armor_boots",{"item/boot"}},
 {"swrod","All pages","",{"item/sword2","item/sword10"}},
 {"","Spells","",{}},
};
