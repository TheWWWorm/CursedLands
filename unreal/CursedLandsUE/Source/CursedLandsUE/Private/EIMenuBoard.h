#pragma once

class UEIFigureComponent;
class UEIGameDataSubsystem;

// MenuMultiplayerBoard (ui/menu_multiplayer_board.gd): LiA's signpost, whose Multiplayer board is a bare skull with
// an empty click area, gets the board back in the original's middle place: the expansion's own Authors board shape
// and stone, its painted caption cleared, under a localized "Multiplayer" caption. The base game keeps its own.
namespace EIMenuBoard
{
// True when the board was rebuilt.
bool Install(UEIFigureComponent* Signpost, UEIGameDataSubsystem* Data);
}
