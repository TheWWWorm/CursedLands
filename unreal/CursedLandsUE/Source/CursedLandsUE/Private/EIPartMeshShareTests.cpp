#if WITH_DEV_AUTOMATION_TESTS
// AUD-d73529c: the figure part cache was keyed by the material too, so one figure in two outfits built every part
// twice (zone13: 574 meshes for 514 geometries). A part's mesh is now one per fig and complexion; the component keeps
// its own material.
#include "EIGameData.h"
#include "Engine/Engine.h"
#include "Engine/StaticMesh.h"
#include "Materials/Material.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIPartMeshShareTest, "CursedLands.Campaign.Figures.PartMeshSharedAcrossMaterials",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)

bool FEIPartMeshShareTest::RunTest(const FString& Parameters)
{
	UEIGameDataSubsystem* Data = nullptr;
	for (const auto& Context : GEngine->GetWorldContexts())
		if (auto* Found = UEIGameDataSubsystem::Get(Context.World()); Found && Found->IsOpen())
		{
			Data = Found;
			break;
		}
	if (!TestNotNull(TEXT("open game data"), Data)) return false;
	const ei::FigModel* Model = Data->Model(TEXT("unhuma"));
	if (!TestNotNull(TEXT("the human model"), Model)) return false;
	const ei::FigModel::Part* Part = nullptr;
	for (const auto& P : Model->parts)
		if (P.hasFig && P.fig.valid())
		{
			Part = &P;
			break;
		}
	if (!TestNotNull(TEXT("a part with geometry"), Part)) return false;
	UMaterialInterface* Plain = UMaterial::GetDefaultMaterial(MD_Surface);
	UMaterialInterface* Outfit = Data->FigureMaterial(TEXT("unhuma"));
	if (!TestTrue(TEXT("two materials"), Plain && Outfit && Plain != Outfit)) return false;
	const ei::Vec3 Complexion{0.25f, 0.5f, 0.75f};
	UStaticMesh* A = Data->PartMesh(Part->fig, Complexion, Plain);
	UStaticMesh* B = Data->PartMesh(Part->fig, Complexion, Outfit);
	TestNotNull(TEXT("built"), A);
	TestTrue(TEXT("a second material reuses the part's geometry (before: a second mesh)"), A == B);
	TestTrue(TEXT("another complexion is its own geometry"), Data->PartMesh(Part->fig, ei::Vec3{0.75f, 0.5f, 0.25f}, Outfit) != A);
	return !HasAnyErrors();
}
#endif
