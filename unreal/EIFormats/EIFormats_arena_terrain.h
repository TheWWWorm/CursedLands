#pragma once
#include "EIFormats_arena.h"
namespace ei::arena {
double snowHeight(double x,double y);
// Builds the same authored 2x2 Ingos courtyard, using only the installed MP
// metadata. No original sector or image is copied or changed.
std::unique_ptr<Terrain> courtyard(const ResArchive& source,bool meshes=true);
std::unique_ptr<Terrain> courtyardHeader(Bytes header,bool meshes=true);
struct Scenery { std::string model,texture;double x,y,z,yaw,scale; };
const std::vector<Scenery>& scenery();
Point boardOrigin(int player);
Point boardWorld(int player,Point local);
// The player whose 64 m board cell (boardOrigin) holds a world point; -1 outside the 3x3 layout.
int boardAt(Point world);
Point boardLocal(int player,Point world);
bool insideBoard(Point local,double radius=0);
double figureFit(double width,double depth,double top);
} // namespace ei::arena
