#if WITH_DEV_AUTOMATION_TESTS
// CL-543: the Glow outline option (hover_outline, the EID3D renderer's hover glow). One pass for every seat
// (AEIOrderMarks::PresentSelection) marks the figure under the seat's pointer, a host's unit or a guest's replica alike,
// with custom-depth stencil 1 and, with the third choice, the selected ones with 2; M_EIOutline rings them. Off and a
// moved pointer clear the marks, and the outline is drawn only while a figure is marked.
#include "EICoopReplica.h"
#include "EICoopViewWire.h"
#include "EIFigureComponent.h"
#include "EIGameData.h"
#include "EILever.h"
#include "EIOptions.h"
#include "EIOrderMarks.h"
#include "EIPlayGameMode.h"
#include "EIUnit.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionCustom.h"
#include "MaterialShared.h"
#include "RHIGlobals.h"
#include "UObject/Package.h"
#include "Camera/CameraTypes.h"
#include "SceneView.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIHoverOutlineTest, "CursedLands.Campaign.Selection.HoverOutline",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)

bool FEIHoverOutlineTest::RunTest(const FString& Parameters)
{
	UEIGameDataSubsystem* Data = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (auto* D = UEIGameDataSubsystem::Get(Context.World()); D && D->IsOpen() && D->CampaignId() == TEXT("cursed_lands"))
			{
				Data = D;
				break;
			}
	if (!TestNotNull(TEXT("the base campaign's data"), Data)) return false;
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
		.CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	World->SetGameInstance(Data->GetGameInstance());
	const int32 Mode = EIOptions::Get("hover_outline"), Talk = EIOptions::Get("talk_outline");
	ON_SCOPE_EXIT
	{
		EIOptions::Set("hover_outline", Mode);
		EIOptions::Set("talk_outline", Talk);
		World->EndPlay(EEndPlayReason::Quit);
		World->DestroyWorld(false);
		GEngine->DestroyWorldContext(World);
	};
	FEIUnitSpawn Row;
	Row.Prototype = TEXT("Human Hero");
	const auto Stats = Data->UnitStats(Row.Prototype);
	Row.Template = Stats.Figure;
	Row.Complexion = Stats.Complexion;
	Row.Texture = TEXT("default0");
	AEIUnit* Unit = AEIPlayGameMode::SpawnUnitIn(World, Row, true);
	if (!TestTrue(TEXT("a host's unit with its figure"), Unit && Unit->Figure)) return false;
	// A guest's body: a replica from the unit's captured row, as a guest receives it.
	AEICoopReplica* Replica = World->SpawnActor<AEICoopReplica>();
	if (!TestNotNull(TEXT("a replica"), Replica)) return false;
	FEICoopSpawn Spawn;
	Spawn.View = EICoopViewWire::Capture(*Unit, 52, 1);
	Spawn.View.Look.Template = Stats.Figure;
	Spawn.Motion = EICoopViewWire::CaptureMotion(*Unit, 52, 1);
	if (!TestTrue(TEXT("a guest's replica with its figure"), Replica->Initialize(Spawn) && Replica->Figure)) return false;
	Replica->SetActorLocation(Unit->GetActorLocation() + FVector(300.0, 0.0, 0.0));
	AEIOrderMarks* Marks = World->SpawnActor<AEIOrderMarks>();
	if (!TestNotNull(TEXT("the marks"), Marks)) return false;
	UEIFigureComponent* UnitFig = Unit->Figure;
	UEIFigureComponent* ReplicaFig = Replica->Figure;

	// CL-551: the ring is drawn ahead of the temporal upscaler (before depth of field), which resolves it with the
	// scene. After the tonemapper it read the jittered stencil past TSR/DLSS: a jagged edge that shimmered frame to frame.
	// GitHub #341: it is a translucent surface over the marked figures' areas, drawn over everything, not a pass over
	// the whole view.
	const UMaterial* Ring = Cast<UMaterial>(UEIGameDataSubsystem::LoadBase(TEXT("/Game/EI/M_EIOutline.M_EIOutline")));
	if (!TestNotNull(TEXT("M_EIOutline"), Ring)) return false;
	TestEqual(TEXT("M_EIOutline draws ahead of the temporal upscaler"), int32(Ring->TranslucencyPass.GetValue()), int32(MTP_BeforeDOF));
	TestTrue(TEXT("M_EIOutline is a translucent surface over everything"), Ring->MaterialDomain == MD_Surface && Ring->BlendMode == BLEND_Translucent && Ring->bDisableDepthTest);

	// Under the pointer (the default): the hovered body, host unit or guest replica, is marked 1, the other not.
	EIOptions::Set("hover_outline", 1);
	Marks->PresentSelection({}, false, Unit);
	AddInfo(FString::Printf(TEXT("hovered unit: %d parts marked, outline %d"), UnitFig->OutlinedParts(1), Marks->OutlineShown() ? 1 : 0));
	TestTrue(TEXT("the unit under the pointer is outlined"), UnitFig->Outline() == 1 && UnitFig->OutlinedParts(1) > 0);
	TestEqual(TEXT("the replica is not"), ReplicaFig->Outline(), 0);
	TestEqual(TEXT("one outlined unit"), Marks->OutlinedUnits, 1);
	TestTrue(TEXT("the outline is drawn"), Marks->OutlineShown());

	// GitHub #341: the ring is drawn only near the marked figures. A view 8 m from the hovered unit gives one small
	// area around it, with its quad, and empties the rest; turned so the unit is off to its side, nothing is drawn;
	// facing away (the figure behind the eye) or with no view at all, the whole view is the area.
	const auto ViewAt = [&](double Yaw)
	{
		FMinimalViewInfo Info;
		Info.Location = Unit->GetActorLocation() + FVector(-800.0, 0.0, 300.0);
		Info.Rotation = (Unit->GetActorLocation() - Info.Location).Rotation() + FRotator(0.0, Yaw, 0.0);
		Info.FOV = 60.0f;
		Info.AspectRatio = 16.0f / 9.0f;
		FSceneViewProjectionData View;
		View.ViewOrigin = Info.Location;
		View.ViewRotationMatrix = FInverseRotationMatrix(Info.Rotation) * FMatrix(FPlane(0, 0, 1, 0), FPlane(1, 0, 0, 0), FPlane(0, 1, 0, 0), FPlane(0, 0, 0, 1));
		View.SetViewRectangle(FIntRect(0, 0, 1920, 1080));
		FMinimalViewInfo::CalculateProjectionMatrixGivenViewRectangle(Info, AspectRatio_MaintainXFOV, View.GetConstrainedViewRect(), View);
		return View;
	};
	const auto Covered = [&]
	{
		double Sum = 0.0;
		for (const FVector4f& A : Marks->OutlineAreas()) Sum += FMath::Max(A.Z - A.X, 0.0f) * FMath::Max(A.W - A.Y, 0.0f);
		return Sum;
	};
	FSceneViewProjectionData Facing = ViewAt(0.0);
	Marks->UpdateOutlineAreas(&Facing);
	const TArray<FVector4f> Areas = Marks->OutlineAreas();
	if (!TestEqual(TEXT("the outline supplies four areas"), Areas.Num(), 4)) return false;
	AddInfo(FString::Printf(TEXT("facing: area0 %s, %.3f of the view"), *Areas[0].ToString(), Covered()));
	FVector2D Centre;
	FSceneView::ProjectWorldToScreen(Unit->GetActorLocation(), Facing.GetConstrainedViewRect(), Facing.ComputeViewProjectionMatrix(), Centre);
	Centre /= FVector2D(1920.0, 1080.0);
	TestTrue(TEXT("the area holds the unit"), Areas.Num() == 4 && Centre.X > Areas[0].X && Centre.X < Areas[0].Z && Centre.Y > Areas[0].Y && Centre.Y < Areas[0].W);
	TestTrue(TEXT("and is a small part of the view"), Covered() > 0.0 && Covered() < 0.25);
	TestTrue(TEXT("the other areas are empty"), Areas.Num() == 4 && Areas[1].X > Areas[1].Z && Areas[3].Y > Areas[3].W);
	TestTrue(TEXT("its quad is laid out and drawn"), Marks->OutlineQuadVertices() == 16 && Marks->OutlineShown());
	FSceneViewProjectionData Aside = ViewAt(70.0);
	Marks->UpdateOutlineAreas(&Aside);
	TestFalse(TEXT("the unit off the view: nothing drawn"), Marks->OutlineShown());
	FSceneViewProjectionData Away = ViewAt(180.0);
	Marks->UpdateOutlineAreas(&Away);
	TestTrue(TEXT("the unit behind the eye: the whole view, drawn"), FMath::IsNearlyEqual(Covered(), 1.0, 1e-4) && Marks->OutlineShown());
	Marks->UpdateOutlineAreas(&Facing);
	Marks->UpdateOutlineAreas(nullptr);
	TestTrue(TEXT("no view: the whole view"), FMath::IsNearlyEqual(Covered(), 1.0, 1e-4) && Marks->OutlineShown());

	Marks->PresentSelection({}, false, Replica);
	TestTrue(TEXT("a guest's replica under its pointer is outlined by the same pass"), ReplicaFig->Outline() == 1 && ReplicaFig->OutlinedParts(1) > 0);
	TestTrue(TEXT("and the unit the pointer left is cleared"), UnitFig->Outline() == 0 && UnitFig->OutlinedParts(1) == 0);
	// A selection alone is not outlined under this choice.
	Marks->PresentSelection({Unit}, false, nullptr);
	TestEqual(TEXT("under the pointer only: a selected unit has no outline"), UnitFig->Outline(), 0);
	TestFalse(TEXT("nothing marked: no outline drawn"), Marks->OutlineShown());

	// Under the pointer and selected: the selection is marked 2, the hovered body 1.
	EIOptions::Set("hover_outline", 2);
	Marks->PresentSelection({Unit}, false, Replica);
	TestTrue(TEXT("the selected unit is outlined 2"), UnitFig->Outline() == 2 && UnitFig->OutlinedParts(2) > 0);
	TestEqual(TEXT("the hovered replica 1"), ReplicaFig->Outline(), 1);
	TestEqual(TEXT("two outlined units"), Marks->OutlinedUnits, 2);

	// A usable object under the pointer (a seat's SeatPointerLever pick): its drawn figure is marked 1 by the same
	// pass, the outline is drawn with no unit marked, and the mark goes when the pointer leaves it.
	AEILever* Lever = World->SpawnActor<AEILever>();
	if (!TestNotNull(TEXT("a lever"), Lever)) return false;
	EIOptions::Set("hover_outline", 1);
	EIOptions::Set("talk_outline", 0);
	Marks->PresentSelection({}, false, nullptr, Lever);
	TestTrue(TEXT("the object under the pointer is outlined"), Lever->Outline() == 1 && Lever->VisualOutlined(1));
	TestTrue(TEXT("an object alone turns the outline on"), Marks->OutlinedUnits == 0 && Marks->OutlineShown());
	Marks->PresentSelection({}, false, nullptr, nullptr);
	TestTrue(TEXT("the pointer left the object: no mark"), Lever->Outline() == 0 && !Lever->VisualOutlined(1));
	TestFalse(TEXT("and the outline is off"), Marks->OutlineShown());

	// talk_outline: a character this seat's talk light is on (LitTalk, set per seat by AEIQuestLights::Whiten) is
	// marked 3, a host's unit or a guest's replica alike, even with hover_outline off; off, none.
	UnitFig->SetLit(true, UEIFigureComponent::LitTalk);
	ReplicaFig->SetLit(true, UEIFigureComponent::LitTalk);
	EIOptions::Set("hover_outline", 0);
	Marks->PresentSelection({}, false, nullptr);
	TestEqual(TEXT("talk glow off: the talker has no outline"), UnitFig->Outline(), 0);
	EIOptions::Set("talk_outline", 1);
	Marks->PresentSelection({}, false, nullptr);
	TestTrue(TEXT("talk glow on: the unit to talk to is outlined 3"), UnitFig->Outline() == 3 && UnitFig->OutlinedParts(3) > 0);
	TestEqual(TEXT("and the replica to talk to"), ReplicaFig->Outline(), 3);
	TestTrue(TEXT("the outline is drawn"), Marks->OutlineShown());
	EIOptions::Set("hover_outline", 1);
	Marks->PresentSelection({}, false, Unit);
	TestEqual(TEXT("the pointer comes first"), UnitFig->Outline(), 1);
	UnitFig->SetLit(false, UEIFigureComponent::LitTalk);
	ReplicaFig->SetLit(false, UEIFigureComponent::LitTalk);
	Marks->PresentSelection({}, false, nullptr);
	TestEqual(TEXT("the talk light gone: no outline"), ReplicaFig->Outline(), 0);
	EIOptions::Set("talk_outline", 0);

	// Off: every mark goes.
	EIOptions::Set("hover_outline", 0);
	Marks->PresentSelection({Unit}, false, Replica);
	TestTrue(TEXT("off: no outline"), UnitFig->OutlinedParts(2) == 0 && ReplicaFig->OutlinedParts(1) == 0 && Marks->OutlinedUnits == 0);
	TestFalse(TEXT("off: no outline drawn"), Marks->OutlineShown());
	return !HasAnyErrors();
}

#if WITH_EDITOR
// GitHub #341: Android 2.3.0 shipped an M_EIOutline that its cook failed. The engine drew its default material in
// the outline's place, and the unbound volume spread that grid over the whole view on every hover and loot. An
// outline without shaders for the renderer is not drawn at all, and the scene shows.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIOutlineNeedsShadersTest, "CursedLands.Campaign.Selection.OutlineNeedsShaders",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)

bool FEIOutlineNeedsShadersTest::RunTest(const FString& Parameters)
{
	UEIGameDataSubsystem* Data = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (auto* D = UEIGameDataSubsystem::Get(Context.World()); D && D->IsOpen() && D->CampaignId() == TEXT("cursed_lands"))
			{
				Data = D;
				break;
			}
	if (!TestNotNull(TEXT("the base campaign's data"), Data)) return false;
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
		.CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	World->SetGameInstance(Data->GetGameInstance());
	const int32 Mode = EIOptions::Get("hover_outline");
	// A material of the outline's kind and name whose shader does not compile, as the failed cook left it.
	UMaterial* Broken = NewObject<UMaterial>(GetTransientPackage(), TEXT("M_EIOutline"), RF_Transient);
	ON_SCOPE_EXIT
	{
		EIOptions::Set("hover_outline", Mode);
		World->EndPlay(EEndPlayReason::Quit);
		World->DestroyWorld(false);
		GEngine->DestroyWorldContext(World);
		Broken->Rename(nullptr, GetTransientPackage(), REN_DontCreateRedirectors | REN_NonTransactional);
		Broken->MarkAsGarbage();
	};
	Broken->MaterialDomain = MD_Surface;
	Broken->BlendMode = BLEND_Translucent;
	Broken->SetShadingModel(MSM_Unlit);
	Broken->bDisableDepthTest = true;
	UMaterialExpressionCustom* Custom = NewObject<UMaterialExpressionCustom>(Broken);
	Custom->Code = TEXT("return gh341_not_a_shader_symbol;");
	Custom->OutputType = CMOT_Float3;
	Broken->GetExpressionCollection().AddExpression(Custom);
	Broken->GetEditorOnlyData()->EmissiveColor.Expression = Custom;
	Broken->ForceRecompileForRendering();
	const ERHIFeatureLevel::Type Level = World->GetFeatureLevel();
	if (FMaterialResource* Resource = Broken->GetMaterialResource(GShaderPlatformForFeatureLevel[Level])) Resource->FinishCompilation();

	const UMaterial* Ring = Cast<UMaterial>(UEIGameDataSubsystem::LoadBase(TEXT("/Game/EI/M_EIOutline.M_EIOutline")));
	if (!TestNotNull(TEXT("M_EIOutline"), Ring)) return false;
	TestTrue(TEXT("the generated outline has shaders here"), AEIOrderMarks::OutlineDrawable(Ring, Level));
	TestFalse(TEXT("an outline whose shader failed has none"), AEIOrderMarks::OutlineDrawable(Broken, Level));

	FEIUnitSpawn Row;
	Row.Prototype = TEXT("Human Hero");
	const auto Stats = Data->UnitStats(Row.Prototype);
	Row.Template = Stats.Figure;
	Row.Complexion = Stats.Complexion;
	Row.Texture = TEXT("default0");
	AEIUnit* Unit = AEIPlayGameMode::SpawnUnitIn(World, Row, true);
	if (!TestTrue(TEXT("a unit with its figure"), Unit && Unit->Figure)) return false;
	EIOptions::Set("hover_outline", 1);

	AEIOrderMarks* Marks = World->SpawnActor<AEIOrderMarks>();
	if (!TestNotNull(TEXT("the marks"), Marks)) return false;
	Marks->OutlinePath = Broken->GetPathName();
	Marks->PresentSelection({}, false, Unit);
	TestEqual(TEXT("the hovered unit is still marked"), Unit->Figure->Outline(), 1);
	TestFalse(TEXT("but the shaderless outline is not drawn over the view"), Marks->OutlineShown());

	AEIOrderMarks* Good = World->SpawnActor<AEIOrderMarks>();
	if (!TestNotNull(TEXT("marks with the generated outline"), Good)) return false;
	Good->PresentSelection({}, false, Unit);
	TestTrue(TEXT("the generated outline is drawn"), Good->OutlineShown());
	return !HasAnyErrors();
}
#endif
#endif
