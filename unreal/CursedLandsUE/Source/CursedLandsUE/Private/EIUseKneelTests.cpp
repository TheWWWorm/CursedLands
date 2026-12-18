#if WITH_DEV_AUTOMATION_TESTS
// AUD-59ddebe: a crawling looter (and a standing lever user or thief) turned and played its use clip at once. Godot's
// _do_use, which the port follows elsewhere, first crosses from the shown pose into kneeling, resolves the use at the
// use clip's hit frame, and crosses back after the clip; a standing looter bends in its own clip and does not cross.
#include "EIFigureComponent.h"
#include "EIFormats.h"
#include "EIGameData.h"
#include "EIPlayGameMode.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIUseKneelTest, "CursedLands.Campaign.Interaction.UseKneelsFirst",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIUseKneelTest::RunTest(const FString& Parameters)
{
	UGameInstance* Game = nullptr;
	UEIGameDataSubsystem* Data = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (auto* Open = UEIGameDataSubsystem::Get(Context.World()); Open && Open->IsOpen() && Open->Game().db)
			{
				Game = Context.World()->GetGameInstance();
				Data = Open;
				break;
			}
	if (!TestTrue(TEXT("the original data"), Game && Data)) return false;
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
		.CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
	auto* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("isolated world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	World->SetGameInstance(Game);
	ON_SCOPE_EXIT
	{
		World->EndPlay(EEndPlayReason::Quit);
		World->DestroyWorld(false);
		GEngine->DestroyWorldContext(World);
	};
	const FURL URL(nullptr, TEXT("/Engine/Maps/Entry?game=/Script/CursedLandsUE.EIPlayGameMode"), TRAVEL_Absolute);
	if (!TestTrue(TEXT("campaign mode"), World->SetGameMode(URL))) return false;
	World->InitializeActorsForPlay(URL);

	const FEIUnitStats Stats = Data->UnitStats(TEXT("Human Hero"), true);
	FEIUnitSpawn Row;
	Row.Prototype = TEXT("Human Hero");
	Row.Template = Stats.Figure;
	Row.Complexion = Stats.Complexion;
	const auto Spawn = [&](const FVector& At, const TCHAR* Name) -> AEIUnit*
	{
		Row.Location = At;
		Row.Name = Name;
		AEIUnit* U = AEIPlayGameMode::SpawnUnitIn(World, Row, true);
		if (!U || !U->Figure) return nullptr;
		if (!Cast<AEIUnitAI>(U->GetController()))
			if (AEIUnitAI* AI = World->SpawnActor<AEIUnitAI>()) AI->Possess(U);
		U->TurnRate = 3600.0f;
		return U;
	};

	// One loot from a stance: the clips it plays, when the body is collected, and the crossings.
	struct FRun
	{
		TArray<FString> Clips;
		int32 TakenAt = -1, EndedAt = -1, CrossesIn = 0, CrossesBack = 0;
		FString CrossIn, CrossBack;
	};
	const auto Loot = [&](int32 Stance, double X) -> FRun
	{
		FRun Run;
		AEIUnit* Body = Spawn(FVector(X + 60.0, 0.0, 150.0), TEXT("body"));
		AEIUnit* Looter = Spawn(FVector(X, 0.0, 150.0), TEXT("looter"));
		AEIUnitAI* AI = Looter ? Cast<AEIUnitAI>(Looter->GetController()) : nullptr;
		if (!Body || !Looter || !AI) return Run;
		Body->bPlayerUnit = false;
		Body->Kill();
		Body->Loot = {TEXT("money [7]")};
		Looter->Stance = Stance;
		const uint32 From = Looter->PoseState();
		Run.CrossIn = AEIUnitAI::KneelCrossClip(Looter, From, ei::anim::ST_WARRY);
		Run.CrossBack = AEIUnitAI::KneelCrossClip(Looter, ei::anim::ST_WARRY, From);
		AI->OrderLoot(Body, false);
		for (int32 Tick = 0; Tick < 600 && Run.EndedAt < 0; ++Tick)
		{
			++GFrameCounter;
			Looter->Tick(ei::play::LogicTick);
			if (AI->State == AEIUnitAI::EState::Looting && AI->LootPhase > 0) AI->LootTick(ei::play::LogicTick);
			const FString Clip = Looter->Figure->CurrentClip();
			if (Run.Clips.IsEmpty() || Run.Clips.Last() != Clip) Run.Clips.Add(Clip);
			if (Run.TakenAt < 0 && AI->LootsTaken > 0) Run.TakenAt = Tick;
			if (AI->State != AEIUnitAI::EState::Looting) Run.EndedAt = Tick;
		}
		Run.CrossesIn = AI->UseCrossesIn;
		Run.CrossesBack = AI->UseCrossesBack;
		AddInfo(FString::Printf(TEXT("stance %d: clips %s, taken at tick %d, ended at %d"), Stance,
			*FString::Join(Run.Clips, TEXT(" > ")), Run.TakenAt, Run.EndedAt));
		return Run;
	};

	const FRun Crawl = Loot(ei::play::StanceCrawl, 0.0);
	if (!TestTrue(TEXT("the model has the crawl-to-kneel crossings"), !Crawl.CrossIn.IsEmpty() && !Crawl.CrossBack.IsEmpty())) return false;
	// Before: the loot clip at once, no crossing.
	TestEqual(TEXT("a crawling looter crosses into kneeling first"), Crawl.CrossesIn, 1);
	TestTrue(TEXT("its first clip is that crossing"), Crawl.Clips.Num() > 0 && Crawl.Clips.Contains(Crawl.CrossIn)
		&& Crawl.Clips.IndexOfByKey(Crawl.CrossIn) < Crawl.Clips.Num() - 1);
	TestTrue(TEXT("the body is collected after the crossing"), Crawl.TakenAt > 0);
	TestEqual(TEXT("and crosses back after the clip"), Crawl.CrossesBack, 1);
	TestTrue(TEXT("the crossing back is the last clip"), Crawl.Clips.Num() > 0 && Crawl.Clips.Last() == Crawl.CrossBack);
	TestTrue(TEXT("the order ends after the body was taken"), Crawl.EndedAt > Crawl.TakenAt);

	// A standing looter bends in its own clip: no crossing.
	const FRun Stand = Loot(ei::play::StanceStand, 2000.0);
	TestEqual(TEXT("a standing looter does not kneel first"), Stand.CrossesIn, 0);
	TestEqual(TEXT("nor crosses back"), Stand.CrossesBack, 0);
	TestTrue(TEXT("and collects the body"), Stand.TakenAt >= 0);
	TestTrue(TEXT("the crawling looter took longer (the crossing before the use)"), Crawl.TakenAt > Stand.TakenAt);
	// WPT-304f9b2: the clip a loot plays is the exact modifier's (standing 48, bow 52; kneeling 53, bow 22), never another special.
	const auto SpecialModifiers = [&](const FRun& Run)
	{
		TArray<uint32> Mods;
		for (const FString& Clip : Run.Clips)
			if (const ei::anim::AdbClip* Rec = Data->AdbRecord(Stats.Figure, Clip))
				if ((Rec->code & 0x3c0000u) == 0x40000u) Mods.Add((Rec->code & 0x3fc00000u) / ei::anim::MOD_1);
		return Mods;
	};
	TArray<uint32> StandMods = SpecialModifiers(Stand);
	for (int32 Again = 1; Again <= 8; ++Again) StandMods.Append(SpecialModifiers(Loot(ei::play::StanceStand, 2000.0 + 400.0 * Again)));
	TestTrue(TEXT("standing loots played special clips"), StandMods.Num() >= 8);
	for (const uint32 M : StandMods) TestTrue(FString::Printf(TEXT("a standing loot plays modifier 48 or 52, not %u"), M), M == 48u || M == 52u);
	TArray<uint32> CrawlMods = SpecialModifiers(Crawl);
	for (int32 Again = 1; Again <= 4; ++Again) CrawlMods.Append(SpecialModifiers(Loot(ei::play::StanceCrawl, -2000.0 - 400.0 * Again)));
	TestTrue(TEXT("crawling loots played special clips"), CrawlMods.Num() >= 4);
	for (const uint32 M : CrawlMods) TestTrue(FString::Printf(TEXT("a crawling loot plays modifier 53 or 22, not %u"), M), M == 53u || M == 22u);

	// AUD-09c18ed: a loot or a theft whose clip marks no hit frame settles when the clip ends (before: halfway through
	// it), and a mark past the clip's end settles there too (before: that much later).
	const auto SettleAgainstClip = [&](int32 HitFrame, bool bSteal, double X)
	{
		const FString Label = FString::Printf(TEXT("%s, hit frame %d"), bSteal ? TEXT("theft") : TEXT("loot"), HitFrame);
		auto* Records = const_cast<TArray<ei::anim::AdbClip>*>(Data->AdbClips(Stats.Figure));
		TArray<int32> Was;
		for (ei::anim::AdbClip& Record : *Records)
		{
			Was.Add(Record.hitFrame);
			Record.hitFrame = HitFrame;
		}
		ON_SCOPE_EXIT { for (int32 I = 0; I < Was.Num(); ++I) (*Records)[I].hitFrame = Was[I]; };
		AEIUnit* Body = Spawn(FVector(X + 60.0, 0.0, 150.0), TEXT("body"));
		AEIUnit* User = Spawn(FVector(X, 0.0, 150.0), TEXT("user"));
		AEIUnitAI* AI = User ? Cast<AEIUnitAI>(User->GetController()) : nullptr;
		if (!TestTrue(Label + TEXT(": a user and a body"), Body && AI)) return;
		Body->bPlayerUnit = false;
		if (bSteal) AI->OrderSteal(Body, false);
		else
		{
			Body->Kill();
			Body->Loot = {TEXT("money [7]")};
			AI->OrderLoot(Body, false);
		}
		for (int32 Tick = 0; Tick < 300 && AI->State == AEIUnitAI::EState::Looting && AI->LootPhase != 2; ++Tick)
		{
			++GFrameCounter;
			User->Tick(ei::play::LogicTick);
			if (AI->LootPhase > 0) AI->LootTick(ei::play::LogicTick);
		}
		const float Clip = User->Figure->ClipLength();
		if (!TestTrue(Label + TEXT(": the use clip has begun"), AI->LootPhase == 2 && Clip > 0.0f
			&& Data->AdbHitFrame(User->Figure->Template(), User->Figure->CurrentClip()) == HitFrame)) return;
		TestEqual(Label + TEXT(": it settles at the clip's end"), AI->ImpactIn, Clip, 0.001f);
	};
	SettleAgainstClip(-1, false, 8000.0);
	SettleAgainstClip(-1, true, 8400.0);
	SettleAgainstClip(100000, false, 8800.0);
	SettleAgainstClip(100000, true, 9200.0);
	return !HasAnyErrors();
}
#endif
