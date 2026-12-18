// GitHub #290: in the unit panel's general view a dragon's or a harpy's wings tore while it moved: the panel doll
// copies its unit's pose (CopyPoseFrom), but only the parts' places. Its own clip never advances while it follows,
// so its vertex-morph meshes (the wings) kept their first shape. The doll now also shows its unit's morph blend.
#include "EIFigureComponent.h"
#include "EIGameData.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInterface.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "ProceduralMeshComponent.h"

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIFigureDollMorphTest, "CursedLands.Figure.DollCopiesMorphs",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext) | EAutomationTestFlags::EngineFilter)

bool FEIFigureDollMorphTest::RunTest(const FString& Parameters)
{
	UGameInstance* Game = nullptr;
	UEIGameDataSubsystem* Data = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (auto* Open = UEIGameDataSubsystem::Get(Context.World()); Open && Open->IsOpen())
			{
				Game = Context.World()->GetGameInstance();
				Data = Open;
				break;
			}
	if (!TestTrue(TEXT("game instance with open data"), Game && Data)) return false;
	const FEIUnitStats Stats = Data->UnitStats(TEXT("willowispm1"));
	if (!TestTrue(TEXT("the Will-o'-wisp prototype"), Stats.bFound && !Stats.Figure.IsEmpty())) return false;
	const ei::anim::Morphs* Morphs = Data->Morphs(Stats.Figure);
	if (!TestTrue(TEXT("its morphs"), Morphs && !Morphs->empty())) return false;
	// A clip with morph frames for some part, and a time inside it.
	FString Clip;
	float Seconds = 0.0f;
	for (const auto& [Part, Morph] : *Morphs)
		for (const auto& [Name, Span] : Morph.clips)
			if (Span.second >= 3 && Clip.IsEmpty())
			{
				Clip = UTF8_TO_TCHAR(Name.c_str());
				Seconds = float(Span.second) * 0.5f / ei::anim::FPS;
			}
	if (!TestFalse(TEXT("a clip with morph frames"), Clip.IsEmpty())) return false;
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
		.CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("isolated world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	World->SetGameInstance(Game);
	ON_SCOPE_EXIT { GEngine->DestroyWorldContext(World); World->DestroyWorld(false); };
	auto MakeOf = [&](const FEIUnitStats& Of, const FString& Prototype) -> UEIFigureComponent*
	{
		AActor* Holder = World->SpawnActor<AActor>();
		if (!Holder) return nullptr;
		UEIFigureComponent* F = NewObject<UEIFigureComponent>(Holder);
		Holder->SetRootComponent(F);
		F->RegisterComponent();
		return F->SetupGear(Of.Figure, Prototype, TEXT("default0"), Of.Complexion, {}) ? F : nullptr;
	};
	auto Make = [&]() { return MakeOf(Stats, TEXT("willowispm1")); };
	UEIFigureComponent* Unit = Make();
	UEIFigureComponent* Doll = Make();
	if (!TestTrue(TEXT("the unit's figure and the doll"), Unit && Doll && Unit->MorphPartCount() > 0)) return false;

	// The unit mid-clip; the doll follows its pose.
	Unit->Resume(Clip, 1.0f, Seconds);
	Unit->SynchronizePose();
	const FString Shown = Unit->MorphState();
	TArray<FString> Parts;
	Shown.ParseIntoArray(Parts, TEXT(" "));
	bool bBlended = false;
	for (const FString& Part : Parts) bBlended |= !Part.Contains(TEXT(":-"));  // "index:A-B@T", A >= 0
	TestTrue(TEXT("some unit morph is blended mid-clip"), bBlended);
	const FString Before = Doll->MorphState();
	if (!TestTrue(TEXT("the doll follows the unit's pose"), Doll->CopyPoseFrom(Unit))) return false;
	TestEqual(TEXT("the doll shows the unit's morph blend (its first shape before)"), Doll->MorphState(), Shown);
	TestNotEqual(TEXT("which it did not show by itself"), Before, Shown);
	// Later in the clip both move on together.
	Unit->Resume(Clip, 1.0f, Seconds * 1.5f);
	Unit->SynchronizePose();
	Doll->CopyPoseFrom(Unit);
	TestEqual(TEXT("and follows it on"), Doll->MorphState(), Unit->MorphState());

	// GAP-60bc08f: a morph part's own mesh takes what the figure's other parts take: the wound layer, the selection light,
	// the stealth material, and its part's visibility and shadow. A creature with wound layers shows them all.
	const uint8 Hurt[6] = {2, 2, 2, 2, 2, 2}, Whole[6] = {0, 0, 0, 0, 0, 0};
	UEIFigureComponent* Beast = nullptr;
	FString BeastName, BeastClip;
	TSet<FString> Seen;
	for (const ei::DbRow& Row : Data->Game().db->table("monster_prototypes"))
	{
		const FString Name = UTF8_TO_TCHAR(ei::Database::text(Row, "name").c_str());
		const FEIUnitStats Of = Data->UnitStats(Name);
		if (!Of.bFound || Of.Figure.IsEmpty() || Of.Figure == Stats.Figure || Seen.Contains(Of.Figure)) continue;
		Seen.Add(Of.Figure);
		const ei::anim::Morphs* Keys = Data->Morphs(Of.Figure);
		if (!Keys) continue;
		UEIFigureComponent* F = MakeOf(Of, Name);
		if (!F || F->MorphPartCount() == 0) continue;
		F->SetWounds(Hurt);
		const bool bLayered = F->WoundedParts() > 0;  // its ordinary parts take a wound layer
		F->SetWounds(Whole);
		if (!bLayered) continue;
		Beast = F;
		BeastName = Name;
		for (const auto& [Part, Morph] : *Keys)
			for (const auto& [ClipKey, Span] : Morph.clips)
				if (BeastClip.IsEmpty() && F->HasClip(UTF8_TO_TCHAR(ClipKey.c_str()))) BeastClip = UTF8_TO_TCHAR(ClipKey.c_str());
		break;
	}
	if (!TestTrue(TEXT("a creature with morph parts, wound layers and a clip"), Beast && !BeastClip.IsEmpty())) return false;
	AddInfo(FString::Printf(TEXT("%s: %d morph parts, clip %s"), *BeastName, Beast->MorphPartCount(), *BeastClip));
	TArray<UProceduralMeshComponent*> Wings;
	Beast->GetOwner()->GetComponents(Wings);
	if (!TestEqual(TEXT("one mesh per morph part"), Wings.Num(), Beast->MorphPartCount())) return false;
	const auto Marked = [&Wings](const TCHAR* Parameter, float At)
	{
		int32 N = 0;
		for (const UProceduralMeshComponent* Wing : Wings)
		{
			float V = 0.0f;
			const UMaterialInterface* M = Wing->GetMaterial(0);
			N += M && M->GetScalarParameterValue(FHashedMaterialParameterInfo(Parameter), V) && FMath::IsNearlyEqual(V, At, 1e-4f) ? 1 : 0;
		}
		return N;
	};
	TestEqual(TEXT("no morph mesh is wounded at first"), Marked(TEXT("WoundOn"), 1.0f), 0);
	Beast->SetWounds(Hurt);
	TestEqual(TEXT("every morph mesh takes the wound layer"), Marked(TEXT("WoundOn"), 1.0f), Wings.Num());
	Beast->RefreshLighting(0);  // not path traced, where the cue is light instead of emission
	Beast->SetLit(true, UEIFigureComponent::LitSelected);
	TestEqual(TEXT("every morph mesh takes the selection light"), Marked(TEXT("Lit"), 1.0f), Wings.Num());
	Beast->SetLit(false, UEIFigureComponent::LitSelected);
	TestEqual(TEXT("and loses it"), Marked(TEXT("Lit"), 1.0f), 0);
	Beast->SetStealth(0.5f);
	const UMaterialInterface* StealthBase = UEIGameDataSubsystem::LoadBase(TEXT("/Game/EI/M_EIFigureStealth.M_EIFigureStealth"));
	if (!TestNotNull(TEXT("the stealth material"), StealthBase)) return false;
	int32 Hidden = 0;
	for (const UProceduralMeshComponent* Wing : Wings) Hidden += Wing->GetMaterial(0) && Wing->GetMaterial(0)->GetMaterial() == StealthBase->GetMaterial() ? 1 : 0;
	TestEqual(TEXT("every morph mesh is drawn with the stealth material"), Hidden, Wings.Num());
	TestEqual(TEXT("at the figure's amount"), Marked(TEXT("Stealth"), 0.5f), Wings.Num());
	TestEqual(TEXT("with its wounds kept"), Marked(TEXT("WoundOn"), 1.0f), Wings.Num());
	Beast->SetStealth(0.0f);
	Beast->Resume(BeastClip, 1.0f, 0.0f);
	const auto Follows = [&](bool bOn)
	{
		bool bAll = true;
		for (const UProceduralMeshComponent* Wing : Wings)
		{
			UStaticMeshComponent* Part = Cast<UStaticMeshComponent>(Wing->GetAttachParent());
			if (!Part) return false;
			Part->SetVisibility(bOn);
			Part->SetCastShadow(bOn);
		}
		Beast->Resume(BeastClip, 1.0f, bOn ? 0.1f : 0.05f);
		for (const UProceduralMeshComponent* Wing : Wings) bAll &= Wing->GetVisibleFlag() == bOn && bool(Wing->CastShadow) == bOn;
		return bAll;
	};
	TestTrue(TEXT("a hidden part hides its morph mesh and its shadow"), Follows(false));
	TestTrue(TEXT("a shown part shows them"), Follows(true));
	return !HasAnyErrors();
}

#endif
