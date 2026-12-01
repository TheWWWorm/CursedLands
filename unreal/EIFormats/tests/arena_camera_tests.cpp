#include "../EIFormats_arena_camera.h"
#include "arena_camera_golden.h"
#include "ei_test.h"

EI_TEST_CASE(testArenaMouseOrbit,"arena right and middle drag follow screen axes and camera preferences") {
    const auto normal = ei::arena::mouseOrbitDegrees(40, -30, 1.0, false, false);
    CHECK(std::abs(normal[0] + 13.7509870831) < .0001);
    CHECK(std::abs(normal[1] - 6.8754935416) < .0001);
    const auto reversed = ei::arena::mouseOrbitDegrees(40, -30, 2.0, true, true);
    CHECK(std::abs(reversed[0] + 2 * normal[0]) < .0001);
    CHECK(std::abs(reversed[1] + 2 * normal[1]) < .0001);
}
EI_TEST_CASE(testArenaCameraGodot,"arena camera safe area orthographic framing matches actual Godot4.7 transforms") {
 for(const auto& g:ArenaCameraGolden){auto v=ei::arena::cameraView(g.viewport[0],g.viewport[1],{g.safe[0],g.safe[1],g.safe[2],g.safe[3]},g.input[0],g.input[1],g.input[2],g.input[3],g.input[4],g.overview);std::array<double,14> actual{};for(int i=0;i<3;++i){actual[i]=v.position[i];actual[i+3]=v.right[i];actual[i+6]=v.up[i];actual[i+9]=v.back[i];}actual[12]=v.vertical;actual[13]=v.farPlane;for(size_t i=0;i<actual.size();++i){if(std::abs(actual[i]-g.expected[i])>.0001)std::printf("CAMERA_MISMATCH %.0f %.0f %zu actual %.15g expected %.15g\n",g.viewport[0],g.viewport[1],i,actual[i],g.expected[i]);CHECK(std::abs(actual[i]-g.expected[i])<=.0001);}}
}
EI_TEST_CASE(testArenaCameraBoardFit,"arena camera fits all board corners and tall figures at normal and high resolution") {
 for(double width:{1280.,2560.,3840.}){double height=width*9/16,k=height/1080;ei::arena::CameraRect safe{342*k,120*k,width-684*k,height-394*k};auto v=ei::arena::cameraView(width,height,safe);for(double x:{18.5,45.5})for(double y:{18.5,45.5})for(double z:{0.,4.5}){std::array<double,3>d{x-v.position[0],z-v.position[1],-y-v.position[2]};double px=0,py=0;for(int i=0;i<3;++i){px+=v.right[i]*d[i];py-=v.up[i]*d[i];}px=width*.5+px*height/v.vertical;py=height*.5+py*height/v.vertical;CHECK(px>=safe.x-.01&&px<=safe.x+safe.width+.01&&py>=safe.y-.01&&py<=safe.y+safe.height+.01);}}
}
EI_TEST_CASE(testArenaCameraZoomReach,"arena camera opens closer than the whole-board fit and zooms in well past Godot's 8 (CL-481)") {
 CHECK(ei::arena::CameraZoomDefault<14.5);
 double z=ei::arena::CameraZoomDefault;int in=0;while(in<40&&ei::arena::cameraZoomStep(z,true)<z){z=ei::arena::cameraZoomStep(z,true);++in;}
 CHECK(std::abs(z-ei::arena::CameraZoomClosest)<1e-9);
 CHECK(14.5/z>=4.0);  // before: 14.5/8, 1.8 times the board fit
 CHECK(in>=8);        // many wheel notches in, not four
 double out=ei::arena::CameraZoomDefault;for(int i=0;i<40;++i)out=ei::arena::cameraZoomStep(out,false);
 CHECK(std::abs(out-ei::arena::CameraZoomFarthest)<1e-9);
 // Closer narrows the frame; the step is the same 0.85 per notch as before.
 auto a=ei::arena::cameraView(2560,1440,{400,150,1760,1000},ei::arena::CameraZoomDefault),b=ei::arena::cameraView(2560,1440,{400,150,1760,1000},ei::arena::cameraZoomStep(ei::arena::CameraZoomDefault,true));
 CHECK(b.vertical<a.vertical&&std::abs(b.vertical/a.vertical-.85)<1e-6);
}

EI_TEST_CASE(testArenaRightClickOrDrag,"arena right button: a click cancels, a drag past 3 px turns the view and cancels nothing") {
    // AUD-0252355: the press cleared the selection before the same gesture could orbit the board.
    ei::arena::RightGesture g;
    CHECK(!g.release());  // no press
    g.press();CHECK(!g.move(1,1));CHECK(!g.move(0.5,0.5));CHECK(g.release());  // under 3 px: a click
    g.press();CHECK(!g.move(2,0));CHECK(g.move(1.5,0));CHECK(g.move(-10,0));CHECK(!g.release());  // a drag
    g.press();CHECK(!g.move(0,-2.9));CHECK(g.release());
    CHECK(!g.move(50,50));  // no press: nothing turns
}
