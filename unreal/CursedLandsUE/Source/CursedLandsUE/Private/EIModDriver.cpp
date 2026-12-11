// Test driver: -EIModScript=<file> plays lines through the same window a player's input
// reaches (Slate's own mouse and key events on tagged widgets) and writes -EIModReport=<file>.
// Off without the flag and never in a shipping build. Lines:
//   wait <seconds>                 until <seconds> <condition>
//   click <tag>                    type <tag> <text>       key <name>
//   board <reg name>               res <w> <h>             shot <name>
//   report <what> [args]           quit
//   (report formula <hook> <value> [source], report partyxp <amount> <source>, report briefingxp: formula mods)
#include "EIModDriver.h"
#include "EIGameSetup.h"
#include "EIPlayerNameDialog.h"
#include "EIOptions.h"
#include "EIGraphicsSettings.h"
#include "EIPTPresets.h"
#include "EIDlssFG.h"
#include "GameFramework/PlayerController.h"
#include "EIScriptSubsystem.h"

#include "EIBriefings.h"
#include "EIAudioSubsystem.h"
#include "AudioDevice.h"
#include "AudioThread.h"
#include "EIDataFolder.h"
#include "EIFormats.h"
#include "EIFormats_talk.h"
#include "EIGameData.h"
#include "EIMenuGameMode.h"
#include "EIModPanel.h"
#include "EIMods.h"
#include "EICredits.h"
#include "EILightning.h"
#include "EILmp.h"
#include "EIMovieSubsystem.h"
#include "EIParticles.h"
#include "EIPlayGameMode.h"
#include "EIPlayerController.h"
#include "EIFigureComponent.h"
#include "EIMapActor.h"
#include "EIRenderLighting.h"
#include "Components/PointLightComponent.h"
#include "Components/CapsuleComponent.h"
#include "Components/StaticMeshComponent.h"
#include "EIRulesProfiles.h"
#include "EISaveGame.h"
#include "EISaveScreens.h"
#include "EIText.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "EIUnrealConvert.h"
#include "ActiveSound.h"
#include "Audio.h"
#include "AudioThread.h"
#include "Components/AudioComponent.h"
#include "Containers/Ticker.h"
#include "Dom/JsonObject.h"
#include "Engine/Engine.h"
#include "Engine/DamageEvents.h"
#include "Engine/GameInstance.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/IConsoleManager.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "UnrealClient.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/SWindow.h"
#include "Widgets/Text/STextBlock.h"

#include "EIFormats_campaignprofile.h"

#if !UE_BUILD_SHIPPING
struct FEIAmbientPauseProbe
{
	uint64 GameplayLoop = 0;

	void SetUp(UEIAudioSubsystem& Audio)
	{
		// Keep zero-volume sources in the mixer so we can observe their pause state while muted.
		if (IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(TEXT("au.WaveInstanceMinVolume"))) CVar->Set(-1.0f);
		const FString Loop = UTF8_TO_TCHAR(ei::ambient::loopPath("Gipat", 0).c_str());
		if (UAudioComponent* Control = UEIAudioSubsystem::SpellLoop(&Audio, Loop, Audio.ListenerAt)) GameplayLoop = Control->GetAudioComponentID();

		// Play the original sample as a one-shot from a known distance and interval.
		UEIAudioSubsystem::FRandomSource Source;
		Source.Waves.Add(Loop);
		Source.At = Audio.ListenerAt;
		Source.Last = Audio.GetWorld()->GetRealTimeSeconds();
		Source.MinMs = Source.MaxMs = 750.0f;
		Audio.RandomSources.Add(MoveTemp(Source));
		Audio.AmbientRandom.Initialize(222);
	}

	void Report(UEIAudioSubsystem& Audio, FJsonObject& Row) const
	{
		Audio.LogMixerVoices();
		TSet<uint64> Ambient;
		for (const auto& Slot : Audio.AmbientSlots)
		{
			if (const UAudioComponent* Loop = Slot.Loop.Get()) Ambient.Add(Loop->GetAudioComponentID());
		}
		const UWorld* World = Audio.GetWorld();
		Row.SetBoolField(TEXT("paused"), World->IsPaused());
		Row.SetNumberField(TEXT("game_time"), World->GetTimeSeconds());
		Row.SetNumberField(TEXT("ambient_ticks"), Audio.AmbientTicks);
		Row.SetNumberField(TEXT("terrain_shots"), Audio.AmbientOneShots);
		Row.SetNumberField(TEXT("random_shots"), Audio.MobRandomPlays);
		Row.SetNumberField(TEXT("bored_ticks"), Audio.BoredTicks);
		int32 Playing = 0, Paused = 0, PlayingOneShots = 0;
		bool bControlPlaying = false, bControlPaused = false;
		if (const FAudioDeviceHandle Device = World->GetAudioDevice())
		{
			FAudioThread::RunCommandOnAudioThread([&, this]
			{
				for (const auto& [Wave, Source] : Device->GetWaveInstanceSourceMap())
				{
					if (!Wave || !Wave->ActiveSound || !Source || !Source->IsPlaying()) continue;
					const uint64 Id = Wave->ActiveSound->GetAudioComponentID();
					if (Ambient.Contains(Id))
					{
						if (Source->IsPausedByGame()) ++Paused;
						else ++Playing;
					}
					if (Id == GameplayLoop)
					{
						bControlPlaying = !Source->IsPausedByGame();
						bControlPaused = Source->IsPausedByGame();
					}
					if (Wave->LoopingMode == ELoopingMode::LOOP_Never && Wave->ActiveSound->bIsUISound && !Source->IsPausedByGame()) ++PlayingOneShots;
				}
			});
			FAudioCommandFence ReadComplete;
			ReadComplete.BeginFence();
			ReadComplete.Wait();
		}
		Row.SetNumberField(TEXT("ambient_playing"), Playing);
		Row.SetNumberField(TEXT("ambient_paused"), Paused);
		Row.SetNumberField(TEXT("pause_enabled_one_shots_playing"), PlayingOneShots);
		Row.SetBoolField(TEXT("gameplay_playing"), bControlPlaying);
		Row.SetBoolField(TEXT("gameplay_paused"), bControlPaused);
	}
};

struct FEISpellOriginProbe
{
	static AEIUnit* PartyUnit(const UWorld* World, int32 Index)
	{
		const AEIPlayerController* Player = World ? Cast<AEIPlayerController>(World->GetFirstPlayerController()) : nullptr;
		return Player && Player->PartyUnits().IsValidIndex(Index) ? Player->PartyUnits()[Index].Get() : nullptr;
	}

	static const ei::fx::Emitter* CarrierEmitter(const AEIUnit* Unit, int32 Type)
	{
		const AEIParticles* Fx = Unit ? AEIParticles::Find(Unit) : nullptr;
		if (!Fx || !Unit) return nullptr;
		const int32 Found = Fx->Effects.FindLastByPredicate([Unit, Type](const auto& F)
		{
			return F.Carrier.Get() == Unit && F.Emitter.type == Type;
		});
		return Found == INDEX_NONE ? nullptr : &Fx->Effects[Found].Emitter;
	}

	static const ei::fx::Emitter* Emitter(const UWorld* World, const FString& Phase)
	{
		const int32 Type = Phase == TEXT("windup") ? 0x202e : Phase == TEXT("bone") ? 0x2027 : 0x2006;
		return CarrierEmitter(PartyUnit(World, Phase == TEXT("ally") ? 1 : 0), Type);
	}

	static bool HareEffectVisible(const AEIUnit* Hare, bool bBlast)
	{
		const AEIParticles* Fx = Hare ? AEIParticles::Find(Hare) : nullptr;
		if (!Fx) return false;
		FVector Body;
		if (!Hare->BonePoint(0, Body)) Body = Hare->GetActorLocation();
		for (const auto& Effect : Fx->Effects)
		{
			const auto& E = Effect.Emitter;
			if (E.type != (bBlast ? 0x2002 : 0x2000) || !FMath::IsNearlyEqual(E.k128, bBlast ? 2.5f : .45f)) continue;
			if (bBlast)
			{
				if (Effect.Carrier.IsValid() || FVector::DistSquared(EIUnreal::ToUnreal(E.wp), Body) > FMath::Square(150.0)) continue;
			}
			else if (Effect.Carrier.Get() != Hare) continue;
			if (Fx->FogHides(Effect)) continue;
			for (const auto& Particle : E.parts)
			{
				const auto Sprite = ei::fx::sprite(Particle, 1.f);
				if (Sprite.halfExtent > 0.f && Sprite.a > 0.f) return true;
			}
		}
		return false;
	}

	static void OrderHealing(UWorld* World, const FString& Recipient)
	{
		AEIUnit* Caster = PartyUnit(World, 0);
		AEIUnit* Target = PartyUnit(World, Recipient == TEXT("ally") ? 1 : 0);
		AEIUnitAI* AI = Caster ? Cast<AEIUnitAI>(Caster->GetController()) : nullptr;
		if (!AI || !Target) return;
		Target->TakeDamage(12.0f, FDamageEvent(), nullptr, nullptr);
		Caster->Mana = Caster->Stats.MaxMana;
		AI->OrderCast(TEXT("healing"), Target, Target->FeetLocation(), FString(), true);
	}

	static void Report(const UWorld* World, const FString& Phase, FJsonObject& Row)
	{
		const ei::fx::Emitter* Effect = Emitter(World, Phase);
		const AEIUnit* Unit = PartyUnit(World, Phase == TEXT("ally") ? 1 : 0);
		if (!Effect || !Unit) return;
		const FVector Origin = EIUnreal::ToUnreal(Effect->wp);
		FVector Bone;
		if (!Unit->BonePoint(0, Bone)) return;
		Row.SetNumberField(TEXT("particles"), Effect->parts.size());
		Row.SetNumberField(TEXT("distance_from_feet_cm"), FVector::Dist(Origin, Unit->FeetLocation()));
		Row.SetNumberField(TEXT("planar_offset_cm"), FVector::Dist2D(Origin, Unit->FeetLocation()));
		Row.SetNumberField(TEXT("distance_from_bone_cm"), FVector::Dist(Origin, Bone));
		Row.SetStringField(TEXT("origin"), Origin.ToString());
		Row.SetStringField(TEXT("feet"), Unit->FeetLocation().ToString());
	}
};
#endif

namespace
{
#if !UE_BUILD_SHIPPING
// Isolate the shadow of Kir cast by the authored LiA campfire from the moving daylight.
struct FCampfireShadowProbe
{
	TWeakObjectPtr<UPointLightComponent> Fire;
	TArray<TWeakObjectPtr<UPrimitiveComponent>> Casters;

	void SetUp(AEIPlayGameMode& Mode, APlayerController& PC, FJsonObject& Report)
	{
		AEIUnit* Hero = AEIPlayGameMode::MainHero(&Mode);
		AEIMapActor* Map = Mode.Map;
		if (!Hero || !Hero->Figure || !Map) return;
		TInlineComponentArray<UPointLightComponent*> Lights(Map);
		for (auto* Light : Lights)
			if (FVector2D::Distance(FVector2D(Light->GetComponentLocation()), FVector2D(1951, -9480)) < 40 &&
				Light->CastShadows && Light->SourceRadius > 15 && Light->AttenuationRadius > 450)
			{
				Fire = Light;
				break;
			}
		if (!Fire.IsValid()) return;
		FString Start;
		FString Left, Right;
		if (!FParse::Value(FCommandLine::Get(), TEXT("EIStart="), Start, false) ||
			!Start.Split(TEXT(","), &Left, &Right)) return;
		const float X = FCString::Atof(*Left), Y = FCString::Atof(*Right);
		const FVector Feet(X * 100, -Y * 100, Map->HeightAtEI(X, Y) * 100);
		Hero->SetActorLocationAndRotation(Feet + FVector(0, 0, Hero->GetCapsuleComponent()->GetScaledCapsuleHalfHeight()),
			FRotator(0, 108, 0), false, nullptr, ETeleportType::TeleportPhysics);
		Map->SetActorTickEnabled(false);
		PC.SetPause(true);
		if (auto* Var = IConsoleManager::Get().FindConsoleVariable(TEXT("r.EyeAdaptationQuality"))) Var->Set(0, ECVF_SetByCode);
		TArray<USceneComponent*> Parts;
		Hero->Figure->GetChildrenComponents(true, Parts);
		for (auto* Child : Parts)
			if (auto* Part = Cast<UPrimitiveComponent>(Child); Part && Part->bVisibleInRayTracing && Part->CastShadow && Part->IsVisible())
				Casters.Add(Part);
		Report.SetNumberField(TEXT("campfire_casters"), Casters.Num());
		Report.SetNumberField(TEXT("campfire_mode"), EIRenderLighting::EffectiveMode());
		Report.SetNumberField(TEXT("campfire_distance"), FVector::Dist2D(Feet, Fire->GetComponentLocation()));
	}

	void Sample(AEIPlayGameMode& Mode, APlayerController& PC, FJsonObject& Report) const
	{
		if (!Fire.IsValid() || !Mode.Map) return;
		const AEIUnit* Hero = AEIPlayGameMode::MainHero(&Mode);
		if (!Hero) return;
		const FVector2D Feet(Hero->FeetLocation());
		const FVector2D Forward = (Feet - FVector2D(Fire->GetComponentLocation())).GetSafeNormal();
		const FVector2D Side(-Forward.Y, Forward.X);
		TArray<TSharedPtr<FJsonValue>> Pixels;
		for (int32 Along = 63; Along <= 117; Along += 9)
			for (int32 Across = -9; Across <= 9; Across += 9)
			{
				const FVector2D At = Feet + Forward * Along + Side * Across;
				const double Z = 100.0 * Mode.Map->HeightAtEI(At.X * .01, -At.Y * .01);
				FVector2D Pixel;
				if (PC.ProjectWorldLocationToScreen(FVector(At, Z), Pixel))
				{
					auto Point = MakeShared<FJsonObject>();
					Point->SetNumberField(TEXT("x"), Pixel.X);
					Point->SetNumberField(TEXT("y"), Pixel.Y);
					Pixels.Add(MakeShared<FJsonValueObject>(Point));
				}
			}
		Report.SetArrayField(TEXT("campfire_pixels"), Pixels);
	}

	void Capture(const FString& State) const
	{
		if (!Fire.IsValid()) return;
		const bool bClear = State.StartsWith(TEXT("clear"));
		for (const auto& Part : Casters)
			if (Part.IsValid()) Part->SetVisibleInRayTracing(!bClear);
		Fire->SetVisibility(!State.EndsWith(TEXT("off")));
	}
};

struct FModDriverState
{
	TArray<FString> Lines;
	int32 Next = 0;
	int32 ScrolledLine = -1;  // the click/type line whose target was scrolled into view on an earlier frame
	float Wait = 0, Age = 0, Limit = 0;
	bool bWaiting = false, bFinished = false;
	FString ReportPath, ShotBase;
	TSharedRef<FJsonObject> Report = MakeShared<FJsonObject>();
	TArray<TSharedPtr<FJsonValue>> Steps;
	FEIAmbientPauseProbe AmbientProbe;
	FCampfireShadowProbe CampfireProbe;
};
TSharedPtr<FModDriverState> GModDriver;
FTSTicker::FDelegateHandle GModDriverTick;

UWorld* ModDriverWorld()
{
	return GEngine && GEngine->GameViewport ? GEngine->GameViewport->GetWorld() : nullptr;
}
TSharedPtr<SWidget> ModDriverRoot()
{
	const UGameViewportClient* V = GEngine ? GEngine->GameViewport : nullptr;
	return V ? StaticCastSharedPtr<SWidget>(V->GetWindow()) : nullptr;
}
TSharedPtr<SWidget> ModDriverFind(const TSharedPtr<SWidget>& From, FName Tag)
{
	if (!From.IsValid() || !From->GetVisibility().IsVisible()) return nullptr;
	if (From->GetTag() == Tag) return From;
	FChildren* Children = From->GetAllChildren();
	for (int32 I = Children ? Children->Num() - 1 : -1; I >= 0; --I)
	{
		if (TSharedPtr<SWidget> Found = ModDriverFind(Children->GetChildAt(I), Tag)) return Found;
	}
	return nullptr;
}
void ModDriverScrollTo(const TSharedPtr<SWidget>& From, const TSharedRef<SWidget>& Target)
{
	if (!From.IsValid()) return;
	if (From->GetType() == TEXT("SScrollBox")) StaticCastSharedPtr<SScrollBox>(From)->ScrollDescendantIntoView(Target, false, EDescendantScrollDestination::IntoView);
	FChildren* Children = From->GetAllChildren();
	for (int32 I = 0; Children && I < Children->Num(); ++I) ModDriverScrollTo(Children->GetChildAt(I), Target);
}
void ModDriverClick(const TSharedPtr<SWidget>& Widget)
{
	FSlateApplication& App = FSlateApplication::Get();
	const FGeometry G = Widget->GetPaintSpaceGeometry();
	const FVector2f Screen = FVector2f(G.GetAbsolutePositionAtCoordinates(FVector2f(0.5f, 0.5f)));
	const FPointerEvent Move(0, Screen, Screen - FVector2f(1, 1), TSet<FKey>(), EKeys::Invalid, 0, FModifierKeysState());
	App.SetCursorPos(FVector2D(Screen));
	App.ProcessMouseMoveEvent(Move);
	TSet<FKey> Held;
	Held.Add(EKeys::LeftMouseButton);
	App.ProcessMouseButtonDownEvent(nullptr, FPointerEvent(0, Screen, Screen, Held, EKeys::LeftMouseButton, 0, FModifierKeysState()));
	App.ProcessMouseButtonUpEvent(FPointerEvent(0, Screen, Screen, TSet<FKey>(), EKeys::LeftMouseButton, 0, FModifierKeysState()));
}
void ModDriverKey(const FKey& Key)
{
	FSlateApplication& App = FSlateApplication::Get();
	const uint32* Code = nullptr, *Char = nullptr;
	FInputKeyManager::Get().GetCodesFromKey(Key, Code, Char);
	const FKeyEvent Event(Key, FModifierKeysState(), 0, false, Char ? *Char : 0, Code ? *Code : 0);
	App.ProcessKeyDownEvent(Event);
	App.ProcessKeyUpEvent(Event);
}
void ModDriverWrite(FModDriverState& D)
{
	if (D.ReportPath.IsEmpty()) return;
	D.Report->SetArrayField(TEXT("steps"), D.Steps);
	FString Text;
	FJsonSerializer::Serialize(D.Report, TJsonWriterFactory<>::Create(&Text));
	FFileHelper::SaveStringToFile(Text, *D.ReportPath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
}
void ModDriverFinish(FModDriverState& D, const FString& Status)
{
	if (D.bFinished) return;
	D.bFinished = true;
	D.Report->SetStringField(TEXT("status"), Status);
	ModDriverWrite(D);
}
AEIMenuGameMode* ModDriverMenu()
{
	UWorld* World = ModDriverWorld();
	return World ? World->GetAuthGameMode<AEIMenuGameMode>() : nullptr;
}
FString ModDriverTextOf(const TSharedPtr<SWidget>& Widget)
{
	if (Widget.IsValid() && Widget->GetType() == TEXT("STextBlock")) return StaticCastSharedPtr<STextBlock>(Widget)->GetText().ToString();
	return FString();
}
// Every drawn line under a widget, and how many do not fit the room they have.
void ModDriverTexts(const TSharedPtr<SWidget>& From, TArray<FString>& Out, int32& Clipped, const FSlateRect& Window)
{
	if (!From.IsValid() || !From->GetVisibility().IsVisible()) return;
	if (From->GetType() == TEXT("STextBlock"))
	{
		const FString Text = ModDriverTextOf(From);
		if (!Text.IsEmpty())
		{
			Out.Add(Text);
			const FGeometry G = From->GetPaintSpaceGeometry();
			const FVector2f Size = G.GetLocalSize();
			const FVector2f Desired = FVector2f(From->GetDesiredSize());
			if (Desired.X > Size.X + 1.5f)
			{
				++Clipped;
				Out.Add(TEXT("CLIPPED: ") + Text);
			}
			(void)Window;
		}
	}
	FChildren* Children = From->GetAllChildren();
	for (int32 I = 0; Children && I < Children->Num(); ++I) ModDriverTexts(Children->GetChildAt(I), Out, Clipped, Window);
}
bool ModDriverCondition(const FString& Condition)
{
	FString Word, Rest;
	if (!Condition.Split(TEXT(" "), &Word, &Rest)) Word = Condition;
	const TSharedPtr<SWidget> Root = ModDriverRoot();
	if (Word == TEXT("menu"))
	{
		const AEIMenuGameMode* Menu = ModDriverMenu();
		return Menu && !Menu->IsBusy() && ModDriverFind(Root, TEXT("mod.open")).IsValid();
	}
	if (Word == TEXT("folder")) return ModDriverMenu() && ModDriverFind(Root, TEXT("data.path")).IsValid();
	if (Word == TEXT("tag")) return ModDriverFind(Root, FName(*Rest)).IsValid();
	if (Word == TEXT("notag")) return !ModDriverFind(Root, FName(*Rest)).IsValid();
	if (Word == TEXT("heal_fx"))
	{
		const ei::fx::Emitter* Fx = FEISpellOriginProbe::Emitter(ModDriverWorld(), Rest);
		return Fx && !Fx->parts.empty();
	}
	if (Word == TEXT("paused") || Word == TEXT("unpaused"))
	{
		const UWorld* World = ModDriverWorld();
		return World && World->IsPaused() == (Word == TEXT("paused"));
	}
	if (Word == TEXT("text")) return ModDriverTextOf(ModDriverFind(Root, FName(*Rest.Left(Rest.Find(TEXT(" ")))))).Contains(Rest.Mid(Rest.Find(TEXT(" ")) + 1));
	if (Word == TEXT("ingame"))
	{
		const UWorld* World = ModDriverWorld();
		const AEIPlayGameMode* Mode = World ? World->GetAuthGameMode<AEIPlayGameMode>() : nullptr;
		if (!Mode) return false;
		int32 Units = 0;
		for (TActorIterator<AEIUnit> It(const_cast<UWorld*>(World)); It; ++It) ++Units;
		return Units > 0;
	}
	return false;
}
void ModDriverReport(FModDriverState& D, const FString& What)
{
	FString Word, Rest;
	if (!What.Split(TEXT(" "), &Word, &Rest)) Word = What;
	TSharedRef<FJsonObject>& R = D.Report;
	UWorld* World = ModDriverWorld();
	UEIGameDataSubsystem* Data = World ? UEIGameDataSubsystem::Get(World) : nullptr;
	if (Word == TEXT("mods"))
	{
		const TSharedRef<FJsonObject> Row = MakeShared<FJsonObject>();
		TArray<TSharedPtr<FJsonValue>> Keys, Order, Errors;
		for (const auto& [Key, Package] : EIMods::Store().catalog()) Keys.Add(MakeShared<FJsonValueString>(EIMods::ToF(Key)));
		for (const std::string& Key : EIMods::Current().order) Order.Add(MakeShared<FJsonValueString>(EIMods::ToF(Key)));
		for (const auto& Problem : EIMods::Store().errors()) Errors.Add(MakeShared<FJsonValueString>(EIMods::Text(Problem)));
		Row->SetArrayField(TEXT("installed"), Keys);
		const TSharedRef<FJsonObject> Digests = MakeShared<FJsonObject>();
		for (const auto& [Key, Package] : EIMods::Store().catalog()) Digests->SetStringField(EIMods::ToF(Key), EIMods::ToF(Package.digest));
		Row->SetObjectField(TEXT("digests"), Digests);
		Row->SetArrayField(TEXT("mounted"), Order);
		Row->SetArrayField(TEXT("errors"), Errors);
		Row->SetStringField(TEXT("startup_error"), EIMods::StartupError());
		Row->SetStringField(TEXT("profile"), EIRulesProfiles::SelectedId());
		Row->SetStringField(TEXT("profile_name"), EIRulesProfiles::SelectedName());
		Row->SetStringField(TEXT("campaign"), Data ? Data->CampaignId() : FString());
		Row->SetStringField(TEXT("root"), Data ? Data->CampaignRoot() : FString());
		Row->SetStringField(TEXT("language"), EIText::Language());
		Row->SetNumberField(TEXT("revival_seconds"), EIMods::Capability("revival.seconds"));
		Row->SetNumberField(TEXT("revival_health"), EIMods::Capability("revival.health"));
		Row->SetStringField(TEXT("mode_error"), EIMods::ModeError("single_player"));
		Row->SetNumberField(TEXT("formula_calls"), EIMods::FormulaCalls());
		Row->SetBoolField(TEXT("formula_stopped"), EIMods::FormulaStopped());
		R->SetObjectField(Rest.IsEmpty() ? TEXT("mods") : *Rest, Row);
	}
	else if (Word == TEXT("partyxp") && World)
	{
		// "partyxp <amount> <source>": XpRules.give through the script's party award; the
		// hero's total experience before and after (a formula mod's experience_reward between).
		TArray<FString> Parts;
		Rest.ParseIntoArray(Parts, TEXT(" "));
		UEIScriptSubsystem* Script = UEIScriptSubsystem::Get(World);
		const AEIUnit* Hero = Script ? Script->Hero() : nullptr;
		const TSharedRef<FJsonObject> Row = MakeShared<FJsonObject>();
		Row->SetNumberField(TEXT("before"), Hero ? Hero->TotalExperience : -1.0f);
		const std::string Source = Parts.Num() > 1 ? EIMods::ToUtf8(Parts[1]) : std::string("quest");
		if (Script && Parts.Num()) Script->GivePartyExperience(FCString::Atof(*Parts[0]), Source.c_str());
		Row->SetNumberField(TEXT("after"), Hero ? Hero->TotalExperience : -1.0f);
		Row->SetNumberField(TEXT("calls"), EIMods::FormulaCalls());
		R->SetObjectField(TEXT("partyxp ") + Rest, Row);
	}
	else if (Word == TEXT("briefingxp") && World)
	{
		// Give the authored conversation an XP reward in this isolated test.
		UEIBriefingSubsystem* Talk = UEIBriefingSubsystem::Get(World);
		const UEIScriptSubsystem* Script = UEIScriptSubsystem::Get(World);
		const AEIUnit* Hero = Script ? Script->Hero() : nullptr;
		ei::Database* Db = Data && Data->IsOpen() ? Data->Game().db.get() : nullptr;
		const TSharedRef<FJsonObject> Row = MakeShared<FJsonObject>();
		const float Before = Hero ? Hero->TotalExperience : -1.0f;
		const int32 CallsBefore = EIMods::FormulaCalls();
		bool bSettled = false;
		const auto Original = ei::talk::reward(Db ? Db->find("briefings", "s1") : nullptr);
		if (Talk && Hero && Original.found && !Data->Game().text("briefing s1").empty()
			&& Db->patchNumber("briefings", "s1", "unknown", 120.0))
		{
			const FString Var = TEXT("b.auditxp.s1");
			const int32 CompletedBefore = Talk->Completed;
			Talk->Play(TEXT("s1"), Var, nullptr, true);
			Talk->DoneBy(0, Var);
			bSettled = Talk->Completed == CompletedBefore + 1 && Talk->LastCompleted == Var;
			Db->patchNumber("briefings", "s1", "unknown", Original.experience);
			Row->SetStringField(TEXT("id"), TEXT("s1"));
			Row->SetNumberField(TEXT("base_reward"), 120.0);
		}
		Row->SetBoolField(TEXT("settled"), bSettled);
		Row->SetNumberField(TEXT("delta"), Hero ? Hero->TotalExperience - Before : 0.0f);
		Row->SetNumberField(TEXT("calls"), EIMods::FormulaCalls() - CallsBefore);
		R->SetObjectField(TEXT("briefingxp"), Row);
	}
	else if (Word == TEXT("formula") && World)
	{
		// "formula <hook> <value> [source]": EIMods::Formula as a hook site calls it; then whether
		// the run stopped, a save is refused and the world stays held through an unpause.
		TArray<FString> Parts;
		Rest.ParseIntoArray(Parts, TEXT(" "));
		const std::string Hook = Parts.Num() ? EIMods::ToUtf8(Parts[0]) : std::string();
		const std::string Source = Parts.Num() > 2 ? EIMods::ToUtf8(Parts[2]) : std::string();
		float Value = Parts.Num() > 1 ? FCString::Atof(*Parts[1]) : 0.0f;
		const bool bOk = EIMods::Formula(World, Hook.c_str(), Value, {{"helper_intelligence", 25.0}, {"target_max_health", 100.0}}, Source.empty() ? nullptr : Source.c_str());
		const TSharedRef<FJsonObject> Row = MakeShared<FJsonObject>();
		Row->SetBoolField(TEXT("ok"), bOk);
		Row->SetNumberField(TEXT("value"), Value);
		Row->SetBoolField(TEXT("stopped"), EIMods::FormulaStopped());
		Row->SetNumberField(TEXT("calls"), EIMods::FormulaCalls());
		Row->SetBoolField(TEXT("paused"), World->IsPaused());
		if (EIMods::FormulaStopped())
		{
			if (AEIPlayGameMode* Mode = World->GetAuthGameMode<AEIPlayGameMode>()) Row->SetBoolField(TEXT("saved"), Mode->SaveToSlot(TEXT("formula_probe"), TEXT("probe"), nullptr));
			if (APlayerController* PC = World->GetFirstPlayerController()) PC->SetPause(false);
			Row->SetBoolField(TEXT("paused_after_unpause"), World->IsPaused());
		}
		R->SetObjectField(TEXT("formula ") + Rest, Row);
	}
	else if (Word == TEXT("ambiencesetup") && World)
	{
		if (UEIAudioSubsystem* Audio = UEIAudioSubsystem::Get(World)) D.AmbientProbe.SetUp(*Audio);
	}
	else if (Word == TEXT("campfire") && World)
	{
		auto* Mode = World->GetAuthGameMode<AEIPlayGameMode>();
		auto* PC = World->GetFirstPlayerController();
		if (Mode && PC)
		{
			if (Rest == TEXT("setup")) D.CampfireProbe.SetUp(*Mode, *PC, *R);
			else if (Rest == TEXT("sample")) D.CampfireProbe.Sample(*Mode, *PC, *R);
			else D.CampfireProbe.Capture(Rest);
		}
	}
	else if (Word == TEXT("eyeshadow") && World)
	{
		const auto* Mode = World->GetAuthGameMode<AEIPlayGameMode>();
		AEIUnit* Hero = Mode ? AEIPlayGameMode::MainHero(Mode) : nullptr;
		auto* Head = Hero && Hero->Figure ? Hero->Figure->DetailHeadPart() : nullptr;
		auto* PC = Cast<AEIPlayerController>(World->GetFirstPlayerController());
		if (PC && Head)
		{
			// The fixture's sun falls behind UE yaw -90, the old zone1 deploy heading; since ACC-53f4846 the
			// party faces the map centre, so the view is turned there rather than depending on the deploy.
			if (Rest == TEXT("look")) PC->SeatDirectHold(0, Hero, -90.0f, -70.0f);
			else
			{
				PC->SetPause(true);
				TInlineComponentArray<UStaticMeshComponent*> Meshes(Hero);
				int32 Found = 0;
				for (UStaticMeshComponent* Mesh : Meshes)
				{
					if (Mesh == Head || !Mesh->bCastHiddenShadow || Mesh->GetStaticMesh() != Head->GetStaticMesh()) continue;
					if (Rest == TEXT("without")) Mesh->SetCastShadow(false);
					else if (Rest == TEXT("restored")) Mesh->SetCastShadow(true);
					if (Mesh->CastShadow != (Rest != TEXT("without"))) continue;
					++Found;
				}
				R->SetNumberField(What, Found);
			}
		}
	}
	else if (Word == TEXT("healcast") && World) FEISpellOriginProbe::OrderHealing(World, Rest);
	else if (Word == TEXT("healbone") && World)
	{
		if (AEIParticles* Fx = AEIParticles::Find(World)) Fx->SpawnOnOwn(0x2027, FEISpellOriginProbe::PartyUnit(World, 0), 1.0f, 60);
	}
	else if (Word == TEXT("heal_origin") && World)
	{
		const TSharedRef<FJsonObject> Row = MakeShared<FJsonObject>();
		FEISpellOriginProbe::Report(World, Rest, *Row);
		R->SetObjectField(What, Row);
	}
	else if (Word == TEXT("mixeroneshot") && World)
	{
		// Exercise the real componentless UI path with a sample long enough to observe on the audio thread.
		UEIAudioSubsystem::Ui(World, UTF8_TO_TCHAR(ei::ambient::loopPath("Gipat", 0).c_str()));
	}
	else if (Word == TEXT("ambience") && World)
	{
		const TSharedRef<FJsonObject> Row = MakeShared<FJsonObject>();
		if (UEIAudioSubsystem* Audio = UEIAudioSubsystem::Get(World)) D.AmbientProbe.Report(*Audio, *Row);
		R->SetObjectField(What, Row);
	}
	else if (Word == TEXT("image") && Data && Data->IsOpen())
	{
		const ei::Image Image = Data->Game().loadImage(EIMods::ToUtf8(Rest));
		const TSharedRef<FJsonObject> Row = MakeShared<FJsonObject>();
		Row->SetNumberField(TEXT("width"), Image.width);
		Row->SetNumberField(TEXT("height"), Image.height);
		Row->SetStringField(TEXT("rgba"), Image.valid() ? EIMods::ToF(ei::codec::sha256Hex(Image.rgba().data(), Image.rgba().size())) : FString());
		R->SetObjectField(TEXT("image ") + Rest, Row);
	}
	else if (Word == TEXT("movie") && Data && Data->IsOpen())
	{
		// GitHub #141: the film a start of <name> plays, and where it came from.
		FString From;
		ei::bink::Movie Movie;
		const bool bOpen = Movie.open(UEIMovieSubsystem::ReadMovie(*Data, Rest, &From));
		const TSharedRef<FJsonObject> Row = MakeShared<FJsonObject>();
		Row->SetStringField(TEXT("from"), From);
		Row->SetBoolField(TEXT("open"), bOpen);
		Row->SetNumberField(TEXT("frames"), bOpen ? Movie.frameCount : 0);
		Row->SetNumberField(TEXT("width"), bOpen ? Movie.width : 0);
		R->SetObjectField(TEXT("movie ") + Rest, Row);
	}
	else if (Word == TEXT("ground") && Data && Data->IsOpen())
	{
		// GH-308: a ground type's step sound and path cost as the game reads them (aiinfo.res tiledesc.reg).
		const int32 Type = FCString::Atoi(*Rest);
		const TSharedRef<FJsonObject> Row = MakeShared<FJsonObject>();
		Row->SetNumberField(TEXT("step_sound"), ei::play::stepSound(Data->Game().tiledesc, Type));
		Row->SetNumberField(TEXT("cost_mul"), ei::play::groundCostMul(Data->Game().tiledesc, Type));
		R->SetObjectField(TEXT("ground ") + Rest, Row);
	}
	else if (Word == TEXT("lightning") && World)
	{
		// GH-308: the lightning noise tables the bolts use (gfx.res lightning.dat, a mod's overlay).
		const TSharedRef<FJsonObject> Row = MakeShared<FJsonObject>();
		if (const AEILightning* L = AEILightning::Get(World))
		{
			Row->SetBoolField(TEXT("tables"), L->bTables);
			TArray<TSharedPtr<FJsonValue>> First;
			for (int32 I = 0; I < 4; ++I) First.Add(MakeShared<FJsonValueNumber>(L->LoadedTables()[0][I]));
			Row->SetArrayField(TEXT("first"), First);
			Row->SetNumberField(TEXT("last"), L->LoadedTables()[ei::lightning::TableCount - 1][ei::lightning::TableSize - 1]);
		}
		R->SetObjectField(TEXT("lightning"), Row);
	}
	else if (Word == TEXT("films") && Data && Data->IsOpen())
	{
		// GH-308: the films config/movie.ini lists for a sequence (a mod's movie.ini through the loose overrides).
		TArray<TSharedPtr<FJsonValue>> Films;
		for (const FString& Film : EICreditsMovies(World, TCHAR_TO_UTF8(*Rest))) Films.Add(MakeShared<FJsonValueString>(Film));
		R->SetArrayField(TEXT("films ") + Rest, Films);
	}
	else if (Word == TEXT("credits") && Data && Data->IsOpen())
	{
		// GH-308: the credits scroll's text and speed as the panel fills them (res/outro.res, a mod's overlay).
		const TSharedRef<SEICredits> Panel = SNew(SEICredits);
		const bool bFilled = EIFillCredits(World, *Panel);
		const TSharedRef<FJsonObject> Row = MakeShared<FJsonObject>();
		TArray<TSharedPtr<FJsonValue>> Lines;
		for (const SEICredits::FLine& Line : Panel->Lines) Lines.Add(MakeShared<FJsonValueString>(Line.Text));
		Row->SetBoolField(TEXT("filled"), bFilled);
		Row->SetNumberField(TEXT("speed"), Panel->Speed);
		Row->SetArrayField(TEXT("lines"), Lines);
		R->SetObjectField(TEXT("credits"), Row);
	}
	else if (Word == TEXT("keys"))
	{
		// GH-308: an action's default keys in the Classic layout and the WASD one, as the options and bindings take
		// them (config/keyboard.ini, a mod's copy once mounted).
		const TSharedRef<FJsonObject> Row = MakeShared<FJsonObject>();
		for (const bool bClassic : {true, false})
		{
			TArray<TSharedPtr<FJsonValue>> Keys;
			for (const FKey& Key : AEIPlayerController::DefaultOptionKeysIn(Rest, bClassic)) Keys.Add(MakeShared<FJsonValueString>(Key.GetFName().ToString()));
			Row->SetArrayField(bClassic ? TEXT("classic") : TEXT("wasd"), Keys);
		}
		R->SetObjectField(TEXT("keys ") + Rest, Row);
	}
	else if (Word == TEXT("lmpdata") && Data && Data->IsOpen())
	{
		// GH-308: what a network game on the original's multiplayer maps reads: a field's sum over a database table
		// (databaselmp.res) and the digest of a textslmp.res entry, beside the game's own database; table|field|entry.
		TArray<FString> Parts;
		Rest.ParseIntoArray(Parts, TEXT("|"));
		const TSharedRef<FJsonObject> Row = MakeShared<FJsonObject>();
		UEILmpSubsystem* Lmp = World && World->GetGameInstance() ? World->GetGameInstance()->GetSubsystem<UEILmpSubsystem>() : nullptr;
		if (Lmp && Parts.Num() == 3 && Data->Game().db)
		{
			const std::string Table = EIMods::ToUtf8(Parts[0]), Field = EIMods::ToUtf8(Parts[1]);
			double Main = 0, Sum = 0;
			for (const ei::DbRow& Each : Data->Game().db->table(Table)) Main += ei::Database::number(Each, Field);
			Row->SetNumberField(TEXT("main_sum"), Main);
			Row->SetNumberField(TEXT("main_rows"), Data->Game().db->table(Table).size());
			FString Error;
			ei::Bytes Read;
			const bool bOn = Lmp->ReadNetworkData(Table, Field, EIMods::ToUtf8(Parts[2]), Sum, Read, Error);
			Row->SetBoolField(TEXT("on"), bOn);
			Row->SetStringField(TEXT("error"), Error);
			Row->SetNumberField(TEXT("lmp_sum"), Sum);
			Row->SetStringField(TEXT("text_sha"), EIMods::ToF(ei::codec::sha256Hex(Read.data(), Read.size())));
		}
		R->SetObjectField(TEXT("lmpdata ") + Rest, Row);
	}
	else if (Word == TEXT("db") && Data && Data->IsOpen())
	{
		TArray<FString> Parts;
		Rest.ParseIntoArray(Parts, TEXT("|"));
		const ei::DbRow* Row = Parts.Num() == 3 && Data->Game().db ? Data->Game().db->find(EIMods::ToUtf8(Parts[0]), EIMods::ToUtf8(Parts[1])) : nullptr;
		R->SetNumberField(TEXT("db ") + Rest, Row ? ei::Database::number(*Row, EIMods::ToUtf8(Parts[2])) : -1.0);
	}
	else if (Word == TEXT("stats") && Data && Data->IsOpen())
	{
		R->SetNumberField(TEXT("stats ") + Rest, Data->UnitStats(Rest).MaxHP);
	}
	else if (Word == TEXT("units") && World)
	{
		TArray<TSharedPtr<FJsonValue>> Rows;
		for (TActorIterator<AEIUnit> It(World); It; ++It)
		{
			const TSharedRef<FJsonObject> Row = MakeShared<FJsonObject>();
			Row->SetStringField(TEXT("prototype"), It->Prototype);
			Row->SetNumberField(TEXT("max_hp"), It->Stats.MaxHP);
			Rows.Add(MakeShared<FJsonValueObject>(Row));
		}
		R->SetArrayField(Rest.IsEmpty() ? TEXT("units") : *Rest, Rows);
	}
	else if (Word == TEXT("archive") && Data && Data->IsOpen())
	{
		TArray<FString> Parts;
		Rest.ParseIntoArray(Parts, TEXT("|"));
		const ei::ResArchive* Archive = Parts.Num() == 2 && Parts[0] == TEXT("textures") ? Data->Game().textures.get() : Parts.Num() == 2 && Parts[0] == TEXT("menus") ? Data->Game().menus.get() : Parts.Num() == 2 && Parts[0] == TEXT("redress") ? Data->Game().redress.get() : Parts.Num() == 2 && Parts[0] == TEXT("database") ? Data->Game().database.get() : nullptr;
		const ei::Bytes Read = Archive ? Archive->read(EIMods::ToUtf8(Parts[1])) : ei::Bytes();
		R->SetStringField(TEXT("archive ") + Rest, EIMods::ToF(ei::codec::sha256Hex(Read.data(), Read.size())));
	}
	else if (Word == TEXT("savecheck"))
	{
		// What the load path asks of a save: EIRulesProfiles::Compatible and the reason it keeps.
		const TSharedRef<FJsonObject> Row = MakeShared<FJsonObject>();
		const UEISaveGame* Save = Cast<UEISaveGame>(UGameplayStatics::LoadGameFromSlot(EISaves::StorageSlot(UEISaveGame::QuickSlot), 0));
		Row->SetBoolField(TEXT("found"), Save != nullptr);
		if (Save)
		{
			Row->SetStringField(TEXT("config"), Save->ModConfig);
			Row->SetBoolField(TEXT("compatible"), EIRulesProfiles::Compatible(*Save));
			Row->SetStringField(TEXT("error"), EIMods::TakeSaveError());
		}
		R->SetObjectField(TEXT("savecheck"), Row);
	}
	else if (Word == TEXT("gfx") && World)
	{
		// The graphics rows, renderer variables and what they left on the materials (EIGraphicsSettings::Fields).
		const TSharedRef<FJsonObject> Row = MakeShared<FJsonObject>();
		EIGraphicsSettings::Fields(World, *Row);
		EIPTPresets::Fields(World, *Row);  // path preset, tuning rows and the live NvRTX variables
		EIDlssFG::Fields(*Row);            // DLSS frame generation: support, gate and Streamline modes
		R->SetObjectField(Rest.IsEmpty() ? TEXT("gfx") : *Rest, Row);
	}
	else if (Word == TEXT("tagtext"))
	{
		R->SetStringField(TEXT("tagtext ") + Rest, ModDriverTextOf(ModDriverFind(ModDriverRoot(), FName(*Rest))));
	}
	else if (Word == TEXT("texts"))
	{
		TArray<FString> Out;
		int32 Clipped = 0;
		ModDriverTexts(ModDriverRoot(), Out, Clipped, FSlateRect());
		TArray<TSharedPtr<FJsonValue>> Rows;
		for (const FString& Text : Out) Rows.Add(MakeShared<FJsonValueString>(Text));
		const TSharedRef<FJsonObject> Row = MakeShared<FJsonObject>();
		Row->SetArrayField(TEXT("lines"), Rows);
		Row->SetNumberField(TEXT("clipped"), Clipped);
		FVector2D Size = FVector2D::ZeroVector;
		if (GEngine && GEngine->GameViewport) GEngine->GameViewport->GetViewportSize(Size);
		Row->SetNumberField(TEXT("width"), Size.X);
		Row->SetNumberField(TEXT("height"), Size.Y);
		R->SetObjectField(TEXT("texts ") + Rest, Row);
	}
}
bool ModDriverTick(float DeltaSeconds)
{
	FModDriverState& D = *GModDriver;
	if (D.bFinished) return true;
	// The age runs on after the last line, so a script that never quits still times out (AUD-3894cf0); a game-driven
	// exit (the installer) still ends the run first.
	D.Age += DeltaSeconds;
	if (D.Age > 900)
	{
		ModDriverFinish(D, TEXT("driver timeout"));
		FPlatformMisc::RequestExit(false);
		return true;
	}
	if (D.Next >= D.Lines.Num()) return true;
	if (D.Wait > 0)
	{
		D.Wait -= DeltaSeconds;
		return true;
	}
	const FString Line = D.Lines[D.Next].TrimStartAndEnd();
	const auto Step = [&D, &Line](const FString& Result)
	{
		const TSharedRef<FJsonObject> Row = MakeShared<FJsonObject>();
		Row->SetStringField(TEXT("line"), Line);
		Row->SetStringField(TEXT("result"), Result);
		D.Steps.Add(MakeShared<FJsonValueObject>(Row));
		UE_LOG(LogTemp, Display, TEXT("EIModDriver: %s -> %s"), *Line, *Result);
		ModDriverWrite(D);
	};
	if (Line.IsEmpty() || Line.StartsWith(TEXT("#")))
	{
		++D.Next;
		return true;
	}
	if (Line.StartsWith(TEXT("wait ")))
	{
		D.Wait = FCString::Atof(*Line.RightChop(5));
		++D.Next;
		return true;
	}
	if (Line.StartsWith(TEXT("until ")))
	{
		FString Seconds, Condition;
		Line.RightChop(6).Split(TEXT(" "), &Seconds, &Condition);
		if (!D.bWaiting)
		{
			D.bWaiting = true;
			D.Limit = FCString::Atof(*Seconds);
		}
		if (ModDriverCondition(Condition))
		{
			D.bWaiting = false;
			++D.Next;
			Step(TEXT("ok"));
			return true;
		}
		D.Limit -= DeltaSeconds;
		if (D.Limit <= 0)
		{
			D.bWaiting = false;
			Step(TEXT("timeout"));
			ModDriverFinish(D, TEXT("timeout: ") + Line);
			FPlatformMisc::RequestExit(false);
		}
		return true;
	}
	++D.Next;
	FString Cmd, Rest;
	if (!Line.Split(TEXT(" "), &Cmd, &Rest)) Cmd = Line;
	FString Result = TEXT("ok");
	const TSharedPtr<SWidget> Root = ModDriverRoot();
	// A widget that has not been drawn yet has no place to click: the line waits a frame.
	if (Cmd == TEXT("click") || Cmd == TEXT("type"))
	{
		FString Tag = Rest, Ignored;
		if (Cmd == TEXT("type")) Rest.Split(TEXT(" "), &Tag, &Ignored);
		const TSharedPtr<SWidget> Target = ModDriverFind(Root, FName(*Tag));
		// A scroll applies on the next Slate tick: scroll the target into view on one frame and press it on a later
		// one, at its scrolled place. CL-318: a button half under a scroll box's edge was pressed at its clipped
		// centre in the same call and the press missed. Never drawn yet (below the visible part): keep waiting.
		const int32 Here = D.Next - 1;
		if (Target.IsValid() && (D.ScrolledLine != Here || Target->GetPaintSpaceGeometry().GetLocalSize().X <= 0.0f))
		{
			ModDriverScrollTo(Root, Target.ToSharedRef());
			D.ScrolledLine = Here;
			--D.Next;
			return true;
		}
	}
	if (Cmd == TEXT("click"))
	{
		const TSharedPtr<SWidget> Widget = ModDriverFind(Root, FName(*Rest));
		if (Widget.IsValid())
		{
			D.Wait = 0.0f;
			ModDriverClick(Widget);
		}
		else Result = TEXT("missing");
	}
	else if (Cmd == TEXT("scroll"))
	{
		const TSharedPtr<SWidget> Widget = ModDriverFind(Root, FName(*Rest));
		if (Widget.IsValid()) ModDriverScrollTo(Root, Widget.ToSharedRef());
		else Result = TEXT("missing");
	}
	else if (Cmd == TEXT("type"))
	{
		FString Tag, Text;
		Rest.Split(TEXT(" "), &Tag, &Text);
		const TSharedPtr<SWidget> Widget = ModDriverFind(Root, FName(*Tag));
		if (Widget.IsValid())
		{
			ModDriverClick(Widget);
			FSlateApplication& App = FSlateApplication::Get();
			// A spin box's click has put its own text field in focus already.
			if (Widget->GetType() != TEXT("SSpinBox<float>")) App.SetKeyboardFocus(Widget, EFocusCause::Mouse);
			// Select what is there, then the characters as the keyboard sends them.
			const FKeyEvent SelectAll(EKeys::A, FModifierKeysState(false, false, true, true, false, false, false, false, false), 0, false, 0, 0);
			App.ProcessKeyDownEvent(SelectAll);
			App.ProcessKeyUpEvent(SelectAll);
			for (const TCHAR C : Text)
			{
				const FCharacterEvent Event(C, FModifierKeysState(), 0, false);
				App.ProcessKeyCharEvent(Event);
			}
		}
		else Result = TEXT("missing");
	}
	else if (Cmd == TEXT("key")) ModDriverKey(FKey(*Rest));
	else if (Cmd == TEXT("board"))
	{
		AEIMenuGameMode* Menu = ModDriverMenu();
		if (!Menu || !Menu->ClickBoard(Rest)) Result = TEXT("missing");
	}
	else if (Cmd == TEXT("res"))
	{
		FString W, H;
		Rest.Split(TEXT(" "), &W, &H);
		if (IConsoleVariable* Var = IConsoleManager::Get().FindConsoleVariable(TEXT("r.SetRes"))) Var->Set(*FString::Printf(TEXT("%sx%sw"), *W, *H));
		if (GEngine && GEngine->GameViewport && ModDriverWorld()) GEngine->Exec(ModDriverWorld(), *FString::Printf(TEXT("r.SetRes %sx%sw"), *W, *H));
	}
	else if (Cmd == TEXT("quicksave"))
	{
		UWorld* World = ModDriverWorld();
		AEIPlayGameMode* Mode = World ? World->GetAuthGameMode<AEIPlayGameMode>() : nullptr;
		if (!Mode || !Mode->QuickSave()) Result = TEXT("refused");
	}
	else if (Cmd == TEXT("gamefiles"))
	{
		AEIMenuGameMode* Menu = ModDriverMenu();
		if (Menu) Menu->OpenGameFiles();
		else Result = TEXT("missing");
	}
	else if (Cmd == TEXT("quitifmounted"))
	{
		// A relaunched copy of this script stops here instead of playing it again.
		if (std::find(EIMods::Current().order.begin(), EIMods::Current().order.end(), EIMods::ToUtf8(Rest)) != EIMods::Current().order.end())
		{
			ModDriverReport(D, TEXT("mods relaunched"));
			ModDriverFinish(D, TEXT("PASS"));
			FPlatformMisc::RequestExit(false);
		}
	}
	else if (Cmd == TEXT("shot")) FScreenshotRequest::RequestScreenshot(D.ShotBase + TEXT("-") + Rest + TEXT(".png"), true, false);
	else if (Cmd == TEXT("report")) ModDriverReport(D, Rest);
	else if (Cmd == TEXT("rulespage"))
	{
		// Options > Game setup during play, then its rules button (control 4): the in-game rules page.
		const TSharedPtr<SEIGameSetup> Setup = EIPlayerName::OpenSetup(ModDriverWorld());
		if (Setup.IsValid()) Setup->Press(4);
		else Result = TEXT("no setup");
	}
	else if (Cmd == TEXT("option"))
	{
		// option <name> <value>: a row set as the Options screen does while it is up, the world refreshed.
		FString Name, Value;
		if (!Rest.Split(TEXT(" "), &Name, &Value) || !EIOptions::Set(TCHAR_TO_UTF8(*Name), FCString::Atoi(*Value))) Result = TEXT("option refused");
		else if (UWorld* W = ModDriverWorld()) EIGraphicsSettings::RefreshWorld(W);
	}
	else if (Cmd == TEXT("commit"))
	{
		// commit <name> <value>: the Options screen's check mark for one row (EIOptions::Commit).
		FString Name, Value;
		ei::options::Values One;
		if (Rest.Split(TEXT(" "), &Name, &Value)) One[TCHAR_TO_UTF8(*Name)] = FCString::Atoi(*Value);
		if (One.empty() || !EIOptions::Commit(One)) Result = TEXT("commit refused");
	}
	else if (Cmd == TEXT("quit"))
	{
		ModDriverFinish(D, TEXT("PASS"));
		FPlatformMisc::RequestExit(false);
	}
	else Result = TEXT("unknown");
	Step(Result);
	if (Result != TEXT("ok"))
	{
		ModDriverFinish(D, Result + TEXT(": ") + Line);
		FPlatformMisc::RequestExit(false);
	}
	return true;
}
#endif
}

namespace EIModDriver
{
bool CarrierEffect(const AEIUnit* Unit, int32 Type, FVector& Origin, int32& Particles)
{
#if !UE_BUILD_SHIPPING
	if (const auto* E = FEISpellOriginProbe::CarrierEmitter(Unit, Type))
	{
		Origin = EIUnreal::ToUnreal(E->wp);
		Particles = int32(E->parts.size());
		return true;
	}
#endif
	return false;
}
bool HareEffectVisible(const AEIUnit* Hare, bool bBlast)
{
#if !UE_BUILD_SHIPPING
	return FEISpellOriginProbe::HareEffectVisible(Hare, bBlast);
#else
	return false;
#endif
}
void Start()
{
#if !UE_BUILD_SHIPPING
	static bool bTried = false;
	if (bTried) return;
	bTried = true;
	FString Path;
	if (!FParse::Value(FCommandLine::Get(), TEXT("EIModScript="), Path)) return;
	auto D = MakeShared<FModDriverState>();
	if (!FFileHelper::LoadFileToStringArray(D->Lines, *Path)) return;
	FParse::Value(FCommandLine::Get(), TEXT("EIModReport="), D->ReportPath);
	D->ShotBase = FPaths::Combine(FPaths::GetPath(D->ReportPath), FPaths::GetBaseFilename(D->ReportPath));
	GModDriver = D;
	GModDriverTick = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateStatic(&ModDriverTick));
#endif
}
}
