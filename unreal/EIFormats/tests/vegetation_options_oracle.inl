struct Row {bool grass,cover,interaction,soft,actualGrass,actualCover,actualInteraction,actualSoft;};
static constexpr Row Rows[]={
 {false,false,false,false,false,false,false,false},
 {false,false,false,true,false,false,false,true},
 {true,false,false,false,true,false,false,false},
 {true,false,false,true,true,false,false,true},
 {false,true,false,false,false,true,false,false},
 {false,true,false,true,false,true,false,true},
 {true,true,false,false,true,true,false,false},
 {true,true,false,true,true,true,false,true},
 {false,false,true,false,false,false,false,false},
 {false,false,true,true,false,false,false,true},
 {true,false,true,false,true,false,true,false},
 {true,false,true,true,true,false,true,true},
 {false,true,true,false,false,true,true,false},
 {false,true,true,true,false,true,true,true},
 {true,true,true,false,true,true,true,false},
 {true,true,true,true,true,true,true,true},
};
