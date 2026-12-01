#include "../EIFormats_options.h"
#include "../EIFormats_cursor.h"
#include "../EIFormats_controlguide.h"
#include "guide_cursor_golden.h"
#include "ei_test.h"
#include <string>

EI_TEST_CASE(guideCursorSavedChoices,"cursor size and guide authored option persistence") {
    using namespace ei::options;
    const Option* cursor=find("cursor_size"),*guide=find("direct_hints");
    // Both on the Interface tab (owner's menu, 2026-11-13; the guide row stood on the first / third person page).
    CHECK(cursor && cursor->group==InterfaceGroup && cursor->row==3 && cursor->max==4 && cursor->def==0);
    CHECK(guide && guide->group==InterfaceGroup && guide->row==5 && guide->max==3 && guide->def==1);
    CHECK(applied("cursor_size") && applied("direct_hints"));
    CHECK(!live("cursor_size") && !live("direct_hints"));
    CHECK((choices("cursor_size")==std::vector<std::string>{"Automatic","32 px","48 px","64 px"}));
    CHECK((choices("direct_hints")==std::vector<std::string>{"Off","Compact","Full guide"}));
    for(int size=0;size<4;++size)for(int mode=0;mode<3;++mode){
        const Values values=parse("cursor_size="+std::to_string(size)+"\ndirect_hints="+std::to_string(mode)+"\nvolume_sfx=0\nshow_fps=1\n");
        CHECK(values.count("cursor_size") && values.count("direct_hints"));
        if(values.count("cursor_size") && values.count("direct_hints")){
            CHECK(values.at("cursor_size")==size && values.at("direct_hints")==mode);
            CHECK(parse(serialize(values))==values);
        }
        CHECK(values.at("volume_sfx")==0 && values.at("show_fps")==1);
    }
    const Values legacy=parse("direct_mouse_first=23\nenemy_hp_bars=0\nrtx_upscaling=2\nkey.wiki_context=F10\n");
    CHECK(legacy.count("cursor_size") && legacy.count("direct_hints"));
    if(legacy.count("cursor_size") && legacy.count("direct_hints"))CHECK(legacy.at("cursor_size")==0 && legacy.at("direct_hints")==1);
    CHECK(legacy.at("direct_mouse_first")==23 && legacy.at("enemy_hp_bars")==0 && legacy.at("rtx_upscaling")==2);
    CHECK(parseKeys("key.wiki_context=F10\n").at("wiki_context")[0]=="F10");
}

#ifndef EI_GUIDE_CURSOR_OPTIONS_ONLY
EI_TEST_CASE(guideCursorPixelSize,"cursor fixed pixels preserve automatic sizing and hotspots") {
    using namespace ei::cursor;
    for(int height:{450,600,720,1080,1440,2160,4320,99999}){
        CHECK(size(height,0)==size(height));
        CHECK(size(height,1)==32 && size(height,2)==48 && size(height,3)==64);
    }
    CHECK(size(1080,0)==58 && size(2160,0)==115 && size(99999,0)==256);
    CHECK(size(1080,-1)==58 && size(1080,999)==64);
    // Kind/animation/hotspots remain independent of the size preference.
    CHECK(hotspot(DownRight).x==31 && hotspot(DownRight).y==31);
    Animation animation;
    CHECK(animation.step(Attack,4,.125)==1 && animation.step(Attack,4,.125)==2);
}

EI_TEST_CASE(controlGuideGodotGolden,"control guide matches actual Godot presentation contexts") {
    using namespace ei::controlguide;
    for(const auto& row:GuideCursorCases){
        Context c{row.mode,row.direct,row.usable,row.canSwitch,row.pointer,row.keyboard};
        const auto p=presentation(c);
        CHECK(int(p.layout)==row.layout && p.reticle==row.reticle && p.interaction==row.interaction);
    }
    // Only explanatory recovering/friendly text changes; a blocked or out-of-
    // reach attack remains visible with lower guide Off, including pad/touch.
    for(const auto& row:GuideFeedbackCases){
        const Feedback f=feedback(row.mode,row.friendly,row.recovery);
        const std::string result=f==Feedback::FriendlyShort?"Friendly":f==Feedback::HideRecovery?"":row.status;
        CHECK(result==row.expected);
    }
}
#endif

EI_TEST_CASE(testDirectReticleFeedback, "the direct crosshair's kind, colour, gap, status and E verb follow DirectControl") {
	namespace g = ei::controlguide;
	// DirectCombat.preview
	g::PreviewIn in;
	in.target = in.targetShown = true;
	CHECK(g::preview(in).kind == g::Kind::Friendly && std::string(g::preview(in).text) == "Friendly in line of fire");
	in.enemy = true;
	CHECK(g::preview(in).kind == g::Kind::Reach && std::string(g::preview(in).text) == "In reach");
	in.ranged = true;
	CHECK(std::string(g::preview(in).text).empty());
	g::PreviewIn wall;
	wall.wallBefore = true;
	CHECK(g::preview(wall).kind == g::Kind::Blocked && std::string(g::preview(wall).text) == "Obstructed");
	g::PreviewIn far;
	far.aimUnit = far.aimShown = true;
	CHECK(g::preview(far).kind == g::Kind::Far && std::string(g::preview(far).text) == "Out of reach");
	far.ranged = true;
	CHECK(g::preview(far).kind == g::Kind::Neutral);
	// Reticle._draw colours (sRGB) and gap
	CHECK(g::style(g::Kind::Neutral, true).rgb == 0xeeeece && g::style(g::Kind::Neutral, true).gap == 3.0f);
	CHECK(g::style(g::Kind::Neutral, false).rgb == 0x8f9298 && g::style(g::Kind::Neutral, false).gap == 5.0f);
	CHECK(g::style(g::Kind::Friendly, true).rgb == 0xf4c45d && g::style(g::Kind::Blocked, false).rgb == 0xed9165);
	CHECK(g::style(g::Kind::Reach, true).rgb == 0xa9e2b0 && g::style(g::Kind::Far, true).rgb == 0xeeeece);
	// The status line by guide mode
	CHECK(g::status(1, g::Kind::Friendly, "Friendly in line of fire", false).key == "Friendly");
	CHECK(g::status(2, g::Kind::Friendly, "Friendly in line of fire", false).key == "Friendly in line of fire");
	CHECK(g::status(0, g::Kind::Neutral, "Recovering", true).key.empty());
	CHECK(g::status(2, g::Kind::Reach, "In reach", true).addRecovering);
	CHECK(!g::status(2, g::Kind::Neutral, "Recovering", true).addRecovering);
	// interaction_hint's verb
	CHECK(std::string(g::verb(g::Target::Unit, true, true, false)) == "Revive");
	CHECK(std::string(g::verb(g::Target::Unit, false, true, false)) == "Loot");
	CHECK(std::string(g::verb(g::Target::Unit, false, false, false)) == "Talk");
	CHECK(std::string(g::verb(g::Target::Lever, false, false, true)) == "Loot");
	CHECK(std::string(g::verb(g::Target::Lever, false, false, false)) == "Use");
	CHECK(std::string(g::verb(g::Target::Exit, false, false, false)) == "Exit");
}
