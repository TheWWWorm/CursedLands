#pragma once
#include <array>
#include <algorithm>
#include <cmath>
#include <initializer_list>

namespace ei::arena {
struct CameraRect { double x=0,y=0,width=0,height=0; };
struct CameraView {
    // Godot world coordinates (x, up, -EI y), before the explicit UE adapter.
    std::array<double,3> position{},right{},up{},back{};
    double vertical=0,farPlane=0;
};
// ArenaPveField._drag_camera uses screen deltas (Y down). Unreal's raw MouseY
// grows upward, while cameraView keeps the Godot yaw and pitch axes.
inline std::array<double,2> mouseOrbitDegrees(double mouseX, double mouseY, double speed, bool reverseX, bool reverseY) {
    constexpr double degreesPerRadian = 180.0 / 3.14159265358979323846;
    return {-mouseX * .006 * degreesPerRadian * speed * (reverseX ? -1.0 : 1.0),
            -mouseY * .004 * degreesPerRadian * speed * (reverseY ? -1.0 : 1.0)};
}
// ArenaPveField._gui_input's right button (AUD-0252355): a press starts an orbit, the view turns once the pointer has
// moved 3 px, and only a release that never got there is the click that cancels (the selection, the held item).
struct RightGesture {
    bool held = false, dragged = false;
    double dx = 0, dy = 0;
    void press() { held = true; dragged = false; dx = dy = 0; }
    // The pointer moved (screen px): true once the gesture turns the view.
    bool move(double x, double y) {
        if (!held) return false;
        dx += x; dy += y;
        if (!dragged && std::sqrt(dx * dx + dy * dy) >= 3.0) dragged = true;
        return dragged;
    }
    // The button came up: true for a click (cancel), false after a drag or without a press.
    bool release() { const bool click = held && !dragged; held = dragged = false; dx = dy = 0; return click; }
};
// The player's zoom (CL-481): 14.5 frames the whole board (cameraView's reference). Godot opens there and stops at 8,
// so a wheel can bring the view only 1.8 times closer; the owner wants it to start closer and come in much further.
// Every seat's wheel and the camera reset use these.
constexpr double CameraZoomDefault = 11.0, CameraZoomClosest = 3.0, CameraZoomFarthest = 35.0;
// CL-578: the WASD pan's top speed, metres a second. Godot's is 14 x zoom / 14.5, so its opening view (14.5) pans at
// 14 m/s; CL-481 opens closer (11), which slowed the opening pan by the same ratio. The opening view keeps Godot's
// 14 m/s and the speed still follows the zoom (the same share of the view a second at every zoom).
inline double cameraPanSpeed(double zoom) { return 14.0 * zoom / CameraZoomDefault; }
// ArenaPveField.advance_camera (CL-578): the held keys ease the pan and the turn toward their targets (18 a second
// while held, 32 when let go), scaled by the camera options as the campaign camera is: cam_pan_speed and
// cam_rotate_speed (controls::speedFactor) and camera_reverse_x for the turn. Before, the port moved at a fixed,
// unscaled rate. right/back: the ground directions of the view's right and back (unit vectors); move: D-A, S-W;
// turn: E-Q. advance returns this frame's pan (metres) and yaw change (radians); every seat calls it.
struct CameraKeyMotion {
    double panX = 0, panY = 0, yaw = 0;  // the current velocities
    struct Step { double panX = 0, panY = 0, yaw = 0; };
    Step advance(double dt, double turn, double moveX, double moveY, double rightX, double rightY, double backX, double backY,
        double zoom, double panFactor, double turnFactor, bool reverseX) {
        const double turnTarget = -turn * 2.0 * turnFactor * (reverseX ? -1.0 : 1.0);
        yaw += (turnTarget - yaw) * (1.0 - std::exp(-(turn != 0 ? 18.0 : 32.0) * dt));
        if (std::abs(yaw) < 0.001) yaw = 0;
        double x = rightX * moveX + backX * moveY, y = rightY * moveX + backY * moveY;
        const double length = std::sqrt(x * x + y * y);
        if (length > 1) { x /= length; y /= length; }
        const double speed = cameraPanSpeed(zoom) * panFactor, k = 1.0 - std::exp(-((moveX != 0 || moveY != 0) ? 18.0 : 32.0) * dt);
        panX += (x * speed - panX) * k;
        panY += (y * speed - panY) * k;
        if (panX * panX + panY * panY < 0.000001) panX = panY = 0;
        return {panX * dt, panY * dt, yaw * dt};
    }
    void stop() { panX = panY = yaw = 0; }
};
inline double cameraZoomStep(double zoom, bool closer) {
    return std::clamp(zoom * (closer ? .85 : 1.0 / .85), CameraZoomClosest, CameraZoomFarthest);
}
// ArenaPveField._update_camera: stable complete-board fit, safe-area centering,
// player orbit/zoom/pan, and the reference-height correction along the view ray.
inline CameraView cameraView(double width,double height,CameraRect safe,double zoom=14.5,double yaw=-3.14159265358979323846/6,double pitchOffset=0,double panX=0,double panY=0,bool overview=false,double uiScale=0){
    CameraView v;if(width<=0||height<=0)return v;
    const double k=uiScale>0?uiScale:height/1080.;
    if(overview){v.position={96,160,-96};v.right={1,0,0};v.up={0,0,-1};v.back={0,1,0};v.vertical=std::max(208.,192.*height/std::max(100.,std::min(width-48*k,height-128*k)));v.farPlane=300;return v;}
    safe.width=std::max(100.,safe.width);safe.height=std::max(100.,safe.height);
    const double angle=std::clamp(34.*3.14159265358979323846/180+pitchOffset,18.*3.14159265358979323846/180,75.*3.14159265358979323846/180),sn=std::sin(angle),cs=std::cos(angle),sy=std::sin(yaw),cy=std::cos(yaw),distance=72.*std::max(1.,zoom/14.5);
    v.back={sy*cs,sn,cy*cs};v.right={cy,0,-sy};v.up={-sy*sn,cs,-cy*sn};v.position={32+panX+v.back[0]*distance,v.back[1]*distance,-32-panY+v.back[2]*distance};
    std::array<double,2> low{INFINITY,INFINITY},high{-INFINITY,-INFINITY};
    for(double x:{18.5,45.5})for(double y:{18.5,45.5})for(double z:{0.,4.5}){std::array<double,3>d{x-32,z,32-y};double px=0,py=0;for(int i=0;i<3;++i){px+=v.right[i]*d[i];py-=v.up[i]*d[i];}low[0]=std::min(low[0],px);low[1]=std::min(low[1],py);high[0]=std::max(high[0],px);high[1]=std::max(high[1],py);}
    v.vertical=std::max((high[0]-low[0])*height/safe.width,(high[1]-low[1])*height/safe.height)*zoom/14.5;
    const double scale=height/v.vertical,sx=(width*.5-safe.x-safe.width*.5)/scale+(low[0]+high[0])*.5,sy2=(height*.5-safe.y-safe.height*.5)/scale+(low[1]+high[1])*.5;
    for(int i=0;i<3;++i)v.position[i]+=v.right[i]*sx-v.up[i]*sy2;
    const double referenceSize=std::max(27.*height/safe.width,(27.*sn+4.5*cs)*height/safe.height)*zoom/14.5,referenceShift=(height*.5-safe.y-safe.height*.5)*referenceSize/height-2.25*cs,targetHeight=distance*sn-cs*referenceShift,rayShift=(targetHeight-v.position[1])/v.back[1];
    for(int i=0;i<3;++i){v.position[i]+=v.back[i]*rayShift;}
    v.farPlane=std::max(150.,distance+v.vertical/std::tan(angle)+32.);return v;
}
} // namespace ei::arena
