#pragma once
#include "CoreMinimal.h"
#include "Styling/SlateTypes.h"

class UWorld;

// ui/wiki_camp_art.gd: the workshop pages' frames and buttons from the camp's own sprites
// (campinfo). The brushes follow the campaign the wiki reads; null brushes keep the flat look.
namespace EIWikiCampArt
{
const FSlateBrush* Panel(UWorld* World);
const FButtonStyle& Button(UWorld* World);
// WikiCampArt.texture: "weapon", "quick", "spell"; "board": WikiWorkbench.frame("camp"). Null when the art is absent.
const FSlateBrush* Sprite(UWorld* World, const char* Name);
void Release();
}
