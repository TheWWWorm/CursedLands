#pragma once

#include "CoreMinimal.h"
#include "Commandlets/Commandlet.h"
#include "EIImportCommandlet.generated.h"

// Authored source-only arena surround mesh assets (required after materials):
//   UnrealEditor-Cmd.exe CursedLandsUE.uproject -run=EIImport -EIArenaMeshes
// Writes only /Game/EI/SM_EIArenaSurround64 and192, with cooked Lumen cards;
// no original-game root, archives, textures, maps or player profile are read.
//
// Editor-only bake of one original map into ordinary Unreal assets, the
// "local preprocessing" alternative to AEIMapActor's runtime build:
//   UnrealEditor-Cmd.exe CursedLandsUE.uproject -run=EIImport -EIRoot=<data>
//     -EIMap=zone1 [-EIMob=zone1] [-EIUnits] [-Nanite] [-EIOut=<folder name>]
// Writes /Game/Imported/<folder, default map>/ (meshes with distance fields and Lumen cards,
// compressed textures, material instances) and the level
// /Game/Imported/<folder>/L_<map>. The output is derived from the player's
// original files and must stay local (Content/ is not committed).
UCLASS()
class UEIImportCommandlet : public UCommandlet
{
	GENERATED_BODY()

public:
	UEIImportCommandlet();
	virtual int32 Main(const FString& Params) override;
};
