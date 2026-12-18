// Test driver: -EIModScript=<file> plays lines through the same window a player's input
// reaches (Slate's own mouse and key events on tagged widgets) and writes -EIModReport=<file>.
// Off without the flag and never in a shipping build. Lines:
//   wait <seconds>                 until <seconds> <condition>
//   click <tag>                    type <tag> <text>       key <name>
//   board <reg name>               res <w> <h>             shot <name>
//   report <what> [args]           quit
//   (report formula <hook> <value> [source], report partyxp <amount> <source>, report briefingxp: formula mods)
#include "EIModDriver.h"
#include "EIUnitPanelDetails.h"
#include "EIFormats_tame.h"
#include "EIGameSetup.h"
#include "EIPlayerNameDialog.h"
#include "EIOptions.h"
#include "EIGraphicsSettings.h"
#include "EIPTPresets.h"
#include "EIDlssFG.h"
#include "GameFramework/PlayerController.h"
#include "Camera/PlayerCameraManager.h"
#include "EIScriptSubsystem.h"
#include "EISpells.h"
#include "EITraps.h"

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
#include "EISpellScriptCue.h"
#include "EILmp.h"
#include "EIMovieSubsystem.h"
#include "EIParticles.h"
#include "EIRainSnow.h"
#include "EIDaylightSubsystem.h"
#include "EIEquipmentView.h"
#include "EIFormats_particle_data.h"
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
#include "EICamp.h"
#include "EIPlayGameState.h"
#include "EIFormats_shops.h"
#include "EIFormats_camp.h"
#include "EISaveScreens.h"
#include "EIText.h"
#include "EIUnit.h"
#include "EICharacterView.h"
#include "EIHostilitySubsystem.h"
#include "EIGridNav.h"
#include "EIArenaHooks.h"
#include "EICoopSessionCharacter.h"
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
	else if (Word == TEXT("modrules") && Data && Data->IsOpen())
	{
		const auto Row = MakeShared<FJsonObject>();
		UEIHostilitySubsystem::SetFieldSpeed(World, 1);
		Row->SetNumberField(TEXT("fast"), UGameplayStatics::GetGlobalTimeDilation(World));
		UEIHostilitySubsystem::SetFieldSpeed(World, 0);
		Row->SetNumberField(TEXT("normal"), UGameplayStatics::GetGlobalTimeDilation(World));
		if (const auto* Script = UEIScriptSubsystem::Get(World))
			if (auto* Hero = Script->Hero())
			{
				Row->SetNumberField(TEXT("actions"), Hero->Actions());
				Row->SetNumberField(TEXT("armor"), EIArenaHooks::ArmorMinimum(Hero, 0.f));
			}
		Row->SetNumberField(TEXT("limit"), ei::training::skillLimit());
		const auto Classes = EICoopSessionCharacter::Classes(Data);
		Row->SetNumberField(TEXT("classes"), Classes.Num());
		FEISavedUnit Record;
		FString Error;
		if (!Classes.IsEmpty() && EICoopSessionCharacter::BuildNew(*Data, Classes[0].Key, TEXT("Test"), Record, Error))
		{
			Row->SetStringField(TEXT("class"), Record.Prototype);
			Row->SetNumberField(TEXT("budget"), Record.TotalExperience);
			Row->SetStringField(TEXT("weapons"), FString::Join(Record.Weapons, TEXT(",")));
			Row->SetStringField(TEXT("quick"), FString::Join(Record.QuickItems, TEXT(",")));
			const auto View = EICharacterView::FromRecord(World, Record, 1, 1);
			ei::play::Training Start;
			if (View.StartingTraining(World, Start))
			{
				Row->SetNumberField(TEXT("melee"), Start.skills[0]);
				Row->SetNumberField(TEXT("archery"), Start.skills[1]);
				Row->SetBoolField(TEXT("perk"), Start.perks == std::vector<std::string>{"health1"});
			}
		}
		Row->SetStringField(TEXT("error"), Error);
		R->SetObjectField(TEXT("modrules"), Row);
	}
	else if (Word == TEXT("scriptspell") && World)
	{
		auto* Mode = World->GetAuthGameMode<AEIPlayGameMode>();
		auto* Script = UEIScriptSubsystem::Get(World);
		auto* Spells = UEISpellSubsystem::Get(World);
		auto* Hero = Mode ? AEIPlayGameMode::MainHero(Mode) : nullptr;
		if (!Script || !Spells || !Hero) return;
		auto Row = MakeShared<FJsonObject>();
		if (const AEIParticles* Particles = AEIParticles::Find(World))
		{
			for (const auto& Pair : Particles->DataQuads) Row->SetNumberField(Pair.Key, Pair.Value);
			Row->SetNumberField(TEXT("peakHitParticles"), Particles->PeakCastParticles.FindRef(TEXT("chainsparkhit")));
			Row->SetNumberField(TEXT("peakShockParticles"), Particles->PeakCastParticles.FindRef(TEXT("chainsparkshock")));
			Row->SetNumberField(TEXT("liveSpellSources"), Particles->OwnedParticles(true));
			Row->SetNumberField(TEXT("flightDistance"), Particles->FlightDistance);
			Row->SetNumberField(TEXT("ownedParticles"), Particles->OwnedParticles());
			Row->SetNumberField(TEXT("attachedCasts"), Particles->AttachedCasts);
			Row->SetNumberField(TEXT("hookCalls"), Particles->HookCalls);
			Row->SetNumberField(TEXT("hookErrors"), Particles->HookErrors);
			if (const auto* Aura = Particles->DataByName("showcase_aura"))
			{
				const auto& State = Aura->data;
				Row->SetNumberField(TEXT("auraRate"), State.rate);
				if (const auto* ModeInput = State.record->FindInput("mode"))
					Row->SetNumberField(TEXT("auraMode"), State.inputs[ModeInput->slot]);
				Row->SetNumberField(TEXT("auraSpeed"), Aura->motion.x);
				if (const auto* Charge = State.record->FindInput("charge"))
					Row->SetNumberField(TEXT("auraCharge"), State.inputs[Charge->slot]);
				for (const auto& V : State.record->vars)
					if (V.name == "pulses") Row->SetNumberField(TEXT("auraPulses"), State.vars[V.slot]);
			}
			if (const auto* Spiral = Particles->DataByName("showcase_hooks"))
			{
				const auto& State = Spiral->data;
				if (State.stage >= 0) Row->SetStringField(TEXT("hookStage"), EIMods::ToF(State.record->stages[State.stage].name));
			}
		}
		int32 LightningSounds = 0, SpeedEnds = 0;
		for (const FString& Path : Spells->SoundLog)
		{
			if (Path == TEXT("magic\\lightning\\start.wav")) ++LightningSounds;
			if (Path == TEXT("magic\\Speed\\end.wav")) ++SpeedEnds;
		}
		if (Rest == TEXT("training"))
		{
			// Project the active hero without moving the live party out of the spell test.
			FEISavedUnit Record;
			Hero->SaveState(Record);
			Row->SetNumberField(TEXT("activeMax"), Record.MaxHP);
			AEIPlayGameMode::ArrivalPartyRecord(Record);
			Row->SetNumberField(TEXT("arrivalMax"), Record.MaxHP);
			EICoopSessionCharacter::ProjectFullRespawn(*Hero, 0.f, Record);
			Row->SetNumberField(TEXT("respawnMax"), Record.MaxHP);
		}
		Row->SetNumberField(TEXT("speedEnds"), SpeedEnds);
		FString StatProbe;
		FParse::Value(FCommandLine::Get(), TEXT("EIStatProbe="), StatProbe);
		if (StatProbe == TEXT("schools"))
		{
			// Hold the training inputs fixed for this query only. Do not write
			// the fixture spells or skill levels into the campaign save.
			TGuardValue<TArray<FString>> Kit(Hero->Spells, TArray<FString>{TEXT("lightning"), TEXT("invisibility"), TEXT("healing")});
			TGuardValue<TArray<FString>> Perks(Hero->TrainedPerks, TArray<FString>{});
			TGuardValue<TArray<int32>> Skills(Hero->Skills, TArray<int32>{0,0,0,100,100,100});
			TGuardValue<float> Intel(Hero->Stats.Intel, 25.f);
			TGuardValue<float> ManaCap(Hero->Stats.MaxMana, 1000.f);
			for (const FString& Code : Hero->Spells)
			{
				Row->SetBoolField(Code, Hero->CanUseSpell(Code));
				for (const auto& Need : Hero->SpellNeeds(Code))
				{
					const FString School = UTF8_TO_TCHAR(Need.skill.c_str());
					Row->SetNumberField(School.IsEmpty() ? FString(TEXT("staminaNeed")) : School, Need.have);
				}
			}
		}
		if (StatProbe == TEXT("ratings"))
		{
			// Compare the same underlying ratings, varying only the held item.
			TGuardValue<float> Hit(Hero->Stats.ToHit, 17.f);
			TGuardValue<float> Parry(Hero->Stats.Parry, 20.f);
			TGuardValue<int32> Natural(Hero->Stats.WeaponTypeId, 8);
			TGuardValue<int32> Held(Hero->Stats.HeldWeaponType, 2);
			Row->SetNumberField(TEXT("meleeHit"), Hero->AttackRating(-1));
			Row->SetNumberField(TEXT("meleeParry"), Hero->DefenceRating(-1));
			Hero->Stats.HeldWeaponType = 5;
			Row->SetNumberField(TEXT("bowHit"), Hero->AttackRating(-1));
			Row->SetNumberField(TEXT("bowParry"), Hero->DefenceRating(-1));
			Hero->Stats.HeldWeaponType = -1;
			Row->SetNumberField(TEXT("bareHit"), Hero->AttackRating(-1));
			Row->SetNumberField(TEXT("bareParry"), Hero->DefenceRating(-1));
		}
		if (StatProbe == TEXT("pools"))
		{
			FEISavedUnit Record;
			Hero->SaveState(Record);
			Row->SetNumberField(TEXT("heroMax"), Record.MaxHP);
			Row->SetNumberField(TEXT("heroHp"), Hero->HP);
			Row->SetNumberField(TEXT("manaMax"), Record.MaxMana);
			AEIPlayGameMode::ArrivalPartyRecord(Record);
			Row->SetNumberField(TEXT("arrivalMax"), Record.MaxHP);
			Row->SetNumberField(TEXT("arrivalMana"), Record.MaxMana);
			EICoopSessionCharacter::ProjectFullRespawn(*Hero, 0.f, Record);
			Row->SetNumberField(TEXT("respawnMax"), Record.MaxHP);
			Row->SetNumberField(TEXT("respawnMana"), Record.MaxMana);
		}
		if (StatProbe == TEXT("might"))
		{
			Row->SetNumberField(TEXT("heroMax"), Hero->Stats.MaxHP);
		}
		if (StatProbe == TEXT("attributes"))
		{
			Row->SetNumberField(TEXT("dex"), Hero->Stats.Dex);
			Row->SetNumberField(TEXT("intel"), Hero->Stats.Intel);
			Row->SetNumberField(TEXT("rate"), Hero->Stats.Actions);
			Row->SetNumberField(TEXT("science"), Hero->ScienceValue());
			Row->SetNumberField(TEXT("taming"), Hero->TamingValue());
			Row->SetNumberField(TEXT("manaMax"), Hero->Stats.MaxMana);
			Row->SetNumberField(TEXT("curve"), ei::play::experiencePool(Hero->TotalExperience, Hero->Stats.Dex, Hero->Stats.ManaPerk, true));
			FEISavedUnit Record;
			Hero->SaveState(Record);
			AEIPlayGameMode::ArrivalPartyRecord(Record);
			Row->SetNumberField(TEXT("arrivalMana"), Record.MaxMana);
			TGuardValue<int32> Held(Hero->Stats.HeldWeaponType, 2);
			Row->SetNumberField(TEXT("hit"), Hero->AttackRating(-1));
			Row->SetNumberField(TEXT("parry"), Hero->DefenceRating(-1));
		}
		if (StatProbe == TEXT("regen"))
		{
			// Sample the hero's actual effects with fixed pools, perks and no AI.
			// The separate body avoids adding a healing pulse to the save.
			const FTransform At(FVector(1000., -1000., 100.));
			auto* TestUnit = World->SpawnActorDeferred<AEIUnit>(AEIUnit::StaticClass(), At, nullptr, nullptr,
				ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
			if (!TestUnit) return;
			TestUnit->AutoPossessAI = EAutoPossessAI::Disabled;
			TestUnit->FinishSpawning(At);
			TestUnit->Body.empty = true;
			auto& Stats = TestUnit->Stats;
			Stats.MaxHP = 100.f;
			Stats.MaxMana = 80.f;
			Stats.HealthRegen = 0.01f;
			Stats.ManaRegen = 0.025f;
			Stats.RegenHpPercent = 50;
			Stats.RegenManaPercent = 25;
			TestUnit->HP = 10.f;
			TestUnit->Mana = 0.f;
			TestUnit->CopyScriptStatsForProbe(*Hero);
			TestUnit->RefreshScriptStats();
			TestUnit->RegenPulse(ei::play::RegenSeconds);
			Row->SetNumberField(TEXT("pulseHp"), TestUnit->HP - 10.f);
			Row->SetNumberField(TEXT("pulseMana"), TestUnit->Mana);
			ei::spells::Buff Bonus;
			Bonus.ticks = 100;
			Bonus.regenMul = 2.f;
			TestUnit->AddBuff("regeneration", Bonus);
			TestUnit->HP = 10.f;
			TestUnit->RegenPulse(ei::play::RegenSeconds);
			Row->SetNumberField(TEXT("pulseStock"), TestUnit->HP - 10.f);
			TestUnit->Destroy();
		}
		Row->SetNumberField(TEXT("worldLights"), Script->LightsNow());
		Row->SetNumberField(TEXT("worldSources"), Script->ParticleSourcesNow());
		Row->SetNumberField(TEXT("lightningSounds"), LightningSounds);
		Row->SetNumberField(TEXT("soundsFound"), Spells->SoundsFound);
		Row->SetNumberField(TEXT("bolts"), Spells->FxBolts);
		EIReportCastLights(World, *Row);
		Spells->CastSoundFields(*Row);
		Row->SetNumberField(TEXT("visionCells"),Spells->VisionFogCells);
		Row->SetNumberField(TEXT("visionCount"),Spells->VisionFogsOpen());
		Row->SetStringField(TEXT("castColor"), Spells->LastCastLight);
		if (const auto* Arcs = AEILightning::Get(World)) Row->SetNumberField(TEXT("ownedBolts"), Arcs->OwnedBoltCount());
		const auto* Voices = UEIAudioSubsystem::Get(World);
		if (Voices) Row->SetNumberField(TEXT("cantTeleport"),Voices->AcksByCode.FindRef(ei::acks::CANT_TELEPORT));
		if (const auto* Nav = UEIGridNav::Get(World))
			if (const auto* Grid = Nav->View())
			{
				Row->SetBoolField(TEXT("wallCell"),Grid->spellAreaAt(Grid->indexOf({138,232})));
				Row->SetBoolField(TEXT("discCell"),Grid->spellAreaAt(Grid->indexOf({144,232})));
			}
		Row->SetBoolField(TEXT("loaded"),Mode->IsLoadedFromSave());
		for (TActorIterator<AEIUnit> It(World); It; ++It)
		{
			if (It->ScriptId == 4010 || It->ScriptId == 4011)
				Row->SetBoolField(FString::Printf(TEXT("hidden%lld"),It->ScriptId),It->bFogged);
			if (It->ScriptId < 4001 || It->ScriptId > 4003) continue;
			if (It->ScriptId == 4001 && (Rest == TEXT("spark") || Rest == TEXT("ember")))
			{
				const auto* Net = UEIHostilitySubsystem::Get(World);
				const int32 Before = Net ? Net->NoisesMade : 0;
				const int32 PreviousAcks = Voices ? Voices->AcksRequested : 0;
				const bool bFilter = StatProbe == TEXT("filter") && Rest == TEXT("spark");
				Spells->CastUnit(Hero,bFilter ? FString(TEXT("spark{fe}")) : Rest,*It,It->LogicLocation());
				if (Voices) Row->SetNumberField(TEXT("castAcks"),Voices->AcksRequested-PreviousAcks);
				if (Net) Row->SetNumberField(TEXT("castNoises"),Net->NoisesMade-Before);
			}
			const auto Suffix = FString::FromInt(int32(It->ScriptId));
			if (const auto* AI = Cast<AEIUnitAI>(It->GetController()))
				Row->SetNumberField(TEXT("suspicion")+Suffix,AI->SuspicionLevel());
			Row->SetNumberField(TEXT("hp")+Suffix,It->HP);
			Row->SetNumberField(TEXT("str")+Suffix,It->Stats.Str);
			Row->SetNumberField(TEXT("actions")+Suffix,It->Stats.Actions + It->ScriptHaste);
			if (It->ScriptId == 4001 && !StatProbe.IsEmpty())
			{
				Row->SetBoolField(TEXT("stunned"), It->IsStunned());
				Row->SetBoolField(TEXT("noCast"), It->CannotCast());
				Row->SetBoolField(TEXT("timeHeld"), It->Figure && It->Figure->TimeHeld());
				Row->SetNumberField(TEXT("walkSpeed"), It->WalkSpeed);
				Row->SetNumberField(TEXT("runSpeed"), It->RunSpeed);
				Row->SetNumberField(TEXT("gridSpeed"), It->GridMoveBase(true));
				Row->SetNumberField(TEXT("panelSpeed"), EIBuildPanelDetails(**It, false).Attributes.Speed);
				Row->SetNumberField(TEXT("naturalHit"), It->AttackRating(-1));
				Row->SetNumberField(TEXT("naturalParry"), It->DefenceRating(-1));
				if (StatProbe == TEXT("pools"))
				{
					Row->SetNumberField(TEXT("fixedMax"), It->Stats.MaxHP);
					Row->SetNumberField(TEXT("fixedMana"), It->Stats.MaxMana);
				}
				if (StatProbe == TEXT("might"))
				{
					Row->SetNumberField(TEXT("fixedMax"), It->Stats.MaxHP);
					TGuardValue<float> Min(It->Stats.DamageMin, 4.f);
					TGuardValue<float> Max(It->Stats.DamageMax, 8.f);
					float Low, High;
					TArray<float> Types;
					It->ShownDamageRange(Low, High, Types);
					Row->SetNumberField(TEXT("low"), Low);
					Row->SetNumberField(TEXT("high"), High);
				}
				if (StatProbe == TEXT("attributes"))
				{
					Row->SetNumberField(TEXT("fixedDex"), It->Stats.Dex);
					Row->SetNumberField(TEXT("fixedIntel"), It->Stats.Intel);
					Row->SetNumberField(TEXT("fixedActions"), It->Stats.Actions);
					Row->SetNumberField(TEXT("fixedScience"), It->ScienceValue());
					Row->SetNumberField(TEXT("fixedTaming"), It->TamingValue());
				}
				if (StatProbe == TEXT("skills"))
				{
					const float Science = It->ScienceValue();
					const float Taming = It->TamingValue();
					Row->SetNumberField(TEXT("science"), Science);
					Row->SetNumberField(TEXT("taming"), Taming);
					Row->SetBoolField(TEXT("steal"), ei::play::stealWorks(Science, It->Stats.StealValue + 2.f));
					Row->SetBoolField(TEXT("tame"), ei::spells::tameSucceeds(0, It->Stats.TameSkills - 4.f, Taming, false));
					const int32 Base = int32(It->Stats.StealValue);
					Row->SetBoolField(TEXT("lever"), ei::play::leverScienceOk({1,0,Base+2}, Science, {}));
					Row->SetBoolField(TEXT("nextLever"), ei::play::leverScienceOk({1,0,Base+3}, Science, {}));
				}
				Row->SetNumberField(TEXT("visible"), It->SightDetect());
				Row->SetNumberField(TEXT("loud"), It->HearingDetect());
				Row->SetNumberField(TEXT("close"), It->LifeDetect());
				Row->SetNumberField(TEXT("odor"), It->Smell(true));
				Row->SetNumberField(TEXT("smell"), It->Smell(false));
				Row->SetNumberField(TEXT("sight"), It->SightCm());
				Row->SetNumberField(TEXT("day"), It->NightSight());
				Row->SetNumberField(TEXT("near"), It->LifeSense());
				Row->SetNumberField(TEXT("hearing"), It->HearingRange());
				Row->SetNumberField(TEXT("sightFactor"), It->SightFactor());
				Row->SetNumberField(TEXT("panelSight"), EIBuildPanelDetails(**It, false).Attributes.Sight);
				if (const auto* AI = Cast<AEIUnitAI>(It->GetController()))
					Row->SetNumberField(TEXT("aiRadius"), AI->SightRadius());
				if (It->Figure)
				{
					const FVector Built = It->Figure->BuiltComplexion();
					Row->SetNumberField(TEXT("figureX"), Built.X);
					Row->SetNumberField(TEXT("figureY"), Built.Y);
					Row->SetNumberField(TEXT("figureZ"), Built.Z);
				}
			}
			Row->SetNumberField(TEXT("buffActions")+Suffix,ei::spells::buffActionsAdd(It->Buffs));
			if (const auto* Shown = It->BuffShown.Find(TEXT("speed")))
				Row->SetNumberField(TEXT("speedPower")+Suffix,Shown->Value);
		}
		if (Rest == TEXT("charge")) Spells->CastStartFx(Hero,TEXT("spark"),1.f);
		for (const char* Key : {"chain_spark.strikes","chain_spark.strike1","chain_spark.strike2","chain_spark.strike3",
			"ember_brand.burns","ember_brand.lost","ember_brand.ended","q.showcase.showcase_golem"})
			Row->SetNumberField(UTF8_TO_TCHAR(Key),Script->Var(Key));
		if (Rest == TEXT("save")) Row->SetBoolField(TEXT("saved"),Mode->SaveToSlot(TEXT("mission_probe"),TEXT("probe"),nullptr));
		R->SetObjectField(What,Row);
	}
	else if (Word == TEXT("mission") && World)
	{
		auto* Mode = World->GetAuthGameMode<AEIPlayGameMode>();
		auto* Script = UEIScriptSubsystem::Get(World);
		if (!Mode || !Script) return;
		auto Row = MakeShared<FJsonObject>();
		Row->SetBoolField(TEXT("loaded"), Mode->IsLoadedFromSave());
		Row->SetNumberField(TEXT("start"), Script->Var("lua.start"));
		Row->SetNumberField(TEXT("finish"), Script->Var("lua.finish"));
		if (Rest == TEXT("filters") && !Mode->Party.IsEmpty())
		{
			if (auto* Spells = UEISpellSubsystem::Get(World))
			{
				AEIUnit* Hero = Mode->Party[0].Get();
				Spells->CastUnit(Hero, TEXT("spark"), Hero, Hero->LogicLocation());
				Spells->CastUnit(Hero, TEXT("spark{fe}"), Hero, Hero->LogicLocation());
			}
		}
		if (Rest == TEXT("before-event") || Rest == TEXT("ending"))
		{
			Row->SetBoolField(TEXT("defeat"), Mode->IsGameOver());
			Row->SetBoolField(TEXT("scripted"), Mode->bGameOverScripted);
			Row->SetBoolField(TEXT("paused"), World->IsPaused());
			Row->SetBoolField(TEXT("end_box"), Mode->IsEndOfGameUp());
			Row->SetStringField(TEXT("title"), Mode->GameOverTitle);
			Row->SetStringField(TEXT("text"), Mode->GameOverText);
		}
		if (Rest == TEXT("sound") || Rest == TEXT("loops"))
		{
			Row->SetNumberField(TEXT("loopCount"), Script->FxSounds.Num());
			Row->SetStringField(TEXT("autoSound"), Script->FxSounds.FindRef(-3));
			Row->SetStringField(TEXT("namedSound"), Script->FxSounds.FindRef(10));
		}
		if (Rest == TEXT("fx") || Rest == TEXT("after"))
		{
			TArray<FEISavedScriptFxCommand> Commands;
			Script->WorldFxRecords(Commands);
			TArray<int32> Bolts, Sources;
			for (const auto& C : Commands)
			{
				if (C.Name == TEXT("CreateLuaLightning") || C.Name == TEXT("CreateLightning")) Bolts.Add(C.Id);
				if (C.Name == TEXT("CreateParticleSource")) Sources.Add(C.Id);
			}
			Bolts.Sort();
			Sources.Sort();
			const auto Format = [](int32 Id) { return FString::FromInt(Id); };
			Row->SetStringField(TEXT("boltIds"), FString::JoinBy(Bolts, TEXT(" "), Format));
			Row->SetStringField(TEXT("sourceIds"), FString::JoinBy(Sources, TEXT(" "), Format));
			Row->SetNumberField(TEXT("boltsNow"), Script->BoltsNow());
		}
		if (Rest == TEXT("armor-grant") && !Mode->Party.IsEmpty())
		{
			const auto* Npc = Script->FindScriptUnit(699);
			const auto* Db = UEIGameDataSubsystem::Db(World);
			if (Npc && Db)
			{
				int32 Helms = 0;
				for (const FString& Item : Npc->Armors)
					if (ei::camp::armorType(*Db, TCHAR_TO_UTF8(*Item)) == 0)
					{
						++Helms;
						Row->SetStringField(TEXT("helm"), Item);
					}
				Row->SetNumberField(TEXT("helm_count"), Helms);
				Row->SetBoolField(TEXT("plate"), Npc->Armors.Contains(TEXT("uniquegipathadagan plate.steel")));
				Row->SetBoolField(TEXT("hero_helm"), Mode->Party[0]->Armors.Contains(TEXT("uniquegipathadagan helm.iron")));
			}
		}
		if (Rest.StartsWith(TEXT("weapon-")) && !Mode->Party.IsEmpty())
		{
			const auto* Hero = Mode->Party[0].Get();
			Row->SetNumberField(TEXT("cells"), Hero->WeaponCells().Num());
			Row->SetNumberField(TEXT("active"), Hero->WeaponActiveCell());
			Row->SetBoolField(TEXT("instances"), EIEquipmentView::ValidInstances(Hero->Weapons.Num(),
				Hero->WeaponInstances, Hero->WeaponCellInstances));
			if (!Hero->Weapons.IsEmpty()) Row->SetStringField(TEXT("hero_hand"), Hero->Weapons[0]);
			const auto* Npc = Script->FindScriptUnit(699);
			const auto* Db = UEIGameDataSubsystem::Db(World);
			if (Npc && Db)
			{
				if (!Npc->Weapons.IsEmpty()) Row->SetStringField(TEXT("npc_hand"), Npc->Weapons[0]);
				const auto Base = ei::play::unitStats(*Db, TCHAR_TO_UTF8(*Npc->Prototype));
				Row->SetNumberField(TEXT("npc_min"), Npc->Stats.DamageMin);
				Row->SetNumberField(TEXT("npc_max"), Npc->Stats.DamageMax);
				Row->SetNumberField(TEXT("npc_attack"), Npc->Stats.ToHit);
				Row->SetNumberField(TEXT("npc_parry"), Npc->Stats.Parry);
				float Low = 0.f, High = 0.f, Types[7];
				const auto* Weapon = Db->find("weapons", "unique sword");
				Row->SetBoolField(TEXT("npc_override"), Weapon &&
					ei::play::heldItemDamage(*Db, "unique sword.steel", Low, High, Types) &&
					Low == Npc->Stats.DamageMin && High == Npc->Stats.DamageMax &&
					Npc->Stats.ToHit == Base.toHit + ei::Database::number(*Weapon, "attack", 0) &&
					Npc->Stats.Parry == Base.parry + ei::Database::number(*Weapon, "defence", 0));
			}
		}
		if (Rest == TEXT("background"))
		{
			if (auto* Daylight = UEIDaylightSubsystem::Get(World))
			{
				const auto& C = Daylight->FogColor;
				Row->SetStringField(TEXT("fog_script"), Daylight->LastScriptFog.ToHex());
				Row->SetStringField(TEXT("fog_live"), Daylight->SceneFogColour().ToHex());
				Row->SetStringField(TEXT("fog_zone"), FLinearColor(C[0], C[1], C[2]).ToFColor(false).ToHex());
			}
		}
		if (Rest == TEXT("parties") || Rest == TEXT("recreated")) Mode->PartyFields(*Row);
		if (Rest == TEXT("loot"))
		{
			if (const auto* GS = World->GetGameState<AEIPlayGameState>())
				Row->SetNumberField(TEXT("letters"), GS->Bag.FindRef(TEXT("letter2orcs00")));
			Row->SetBoolField(TEXT("removed"), Script->HasTomb(699) && !Script->FindScriptUnit(699));
		}
		if (Rest == TEXT("spoken"))
		{
			TArray<FString> Messages;
			if (const auto* GS = World->GetGameState<AEIPlayGameState>())
				for (const FEIMessage& Message : GS->Messages) Messages.Add(Message.Text);
			Row->SetStringField(TEXT("messages"), FString::Join(Messages, TEXT("\n")));
		}
		if (Rest.StartsWith(TEXT("camera-")))
		{
			const auto* PC = World->GetFirstPlayerController();
			if (PC && PC->PlayerCameraManager)
			{
				const FVector Location = PC->PlayerCameraManager->GetCameraLocation();
				Row->SetNumberField(TEXT("x"), Location.X);
				Row->SetNumberField(TEXT("y"), Location.Y);
				Row->SetNumberField(TEXT("z"), Location.Z);
				Row->SetNumberField(TEXT("down"), PC->PlayerCameraManager->GetCameraRotation().Vector().Z);
			}
		}
		if (Rest == TEXT("held") || Rest == TEXT("continued"))
			Row->SetBoolField(TEXT("paused"), World->IsPaused());
		if (Rest.StartsWith(TEXT("weather-")))
		{
			if (const AEIMapActor* Terrain = AEIMapActor::Find(World))
			{
				Row->SetNumberField(TEXT("wave_force"), Terrain->Waves.force);
				Row->SetNumberField(TEXT("wave_x"), Terrain->Waves.gradX);
				Row->SetNumberField(TEXT("wave_y"), Terrain->Waves.gradY);
			}
			if (const AEIRainSnow* Rain = AEIRainSnow::Find(World))
			{
				Row->SetNumberField(TEXT("state"), Rain->State());
				Row->SetNumberField(TEXT("shown"), Rain->Shown());
				Row->SetNumberField(TEXT("fade"), Rain->ChangeFade);
				Row->SetNumberField(TEXT("density"), Rain->Density);
				Row->SetNumberField(TEXT("drift_x"), Rain->DrawnWind.R);
				Row->SetNumberField(TEXT("drift_y"), Rain->DrawnWind.G);
				Row->SetNumberField(TEXT("drift_z"), Rain->DrawnWind.B);
				Row->SetNumberField(TEXT("delay"), Rain->WeatherDelay());
			}
		}
		if (Rest == TEXT("slots"))
		{
			if (const AEIUnit* Hero = Script->Hero())
				Row->SetStringField(TEXT("hero"), FString::Join(Hero->Spells, TEXT("|")));
			for (const AEIUnit* U : Mode->Units)
				if (U && U->ScriptId == int64(Script->Var("lua.recipient")))
					Row->SetStringField(TEXT("npc"), FString::Join(U->HasTraining() ? U->Spells : U->Stats.ProtoSpells, TEXT("|")));
		}
		if (Rest == TEXT("modes") || Rest == TEXT("guard") || Rest == TEXT("sentry") || Rest == TEXT("idle"))
		{
			if (const AEIUnit* Hero = Script->Hero())
			{
				if (auto* AI = Cast<AEIUnitAI>(Hero->GetController()))
				{
					float Radius, Stay;
					FVector Home;
					TArray<FEIPatrolPoint> Route;
					AI->CalmParams(Radius, Home, Stay, Route);
					const auto& M = AI->Motivations();
					Row->SetNumberField(TEXT("model"), AI->CalmModel());
					Row->SetNumberField(TEXT("radius"), Radius);
					Row->SetNumberField(TEXT("stay"), Stay);
					Row->SetBoolField(TEXT("modes"), M.fight && M.revenge && M.suspicion && M.corpse && M.fear == 1);
					Row->SetBoolField(TEXT("alerts"), M.fight && !M.revenge && M.suspicion && M.corpse && !M.player && M.fear == 0);
					Row->SetBoolField(TEXT("cleared"), !M.fight && !M.revenge && !M.suspicion && !M.corpse && !M.player && M.fear < 0);
					if (Rest == TEXT("sentry"))
					{
						Row->SetNumberField(TEXT("returned"), Script->Var("probe.returned"));
						Script->SetVar("probe.idle", 1.f);
					}
				}
			}
		}
		if (Rest == TEXT("patrol") || Rest == TEXT("modes"))
		{
			for (const AEIUnit* U : Mode->Units)
			{
				if (!U || U->ScriptId != int64(Script->Var("lua.patroller"))) continue;
				const auto* AI = Cast<AEIUnitAI>(U->GetController());
				if (!AI) continue;
				TArray<FEIPatrolPoint> Route;
				float Radius, Stay;
				FVector Home;
				AI->CalmParams(Radius, Home, Stay, Route);
				Row->SetNumberField(TEXT("points"), Route.Num());
				if (Rest == TEXT("modes"))
				{
					FEISavedUnit Saved;
					AI->SavePatrol(Saved);
					Row->SetNumberField(TEXT("cursor"), Saved.PatrolPoint);
				}
				Row->SetNumberField(TEXT("remaining"), AI->GlanceLeftForCheck());
				if (Route.IsEmpty()) continue;
				const auto& Looks = Route.Last().Glances;
				Row->SetNumberField(TEXT("looks"), Looks.Num());
				if (Looks.IsEmpty()) continue;
				Row->SetNumberField(TEXT("yaw"), Looks[0].Yaw);
				Row->SetNumberField(TEXT("rate"), Looks[0].TurnRate);
				Row->SetNumberField(TEXT("hold"), Looks[0].Hold);
			}
		}
		if (Rest == TEXT("trainingkit") && !Mode->Party.IsEmpty())
		{
			Mode->Party[0]->TrainedPerks = {TEXT("sword1"), TEXT("sword2")};
			Script->SetVar("lua.resume", 1.f);
		}
		if (Rest == TEXT("training") && !Mode->Party.IsEmpty())
		{
			const auto& Skills = Mode->Party[0]->Skills;
			for (int32 I = 0; I < ei::play::SkillCount && Skills.IsValidIndex(I); ++I)
			{
				const std::string Key = ei::play::SkillList[I];
				Row->SetNumberField(UTF8_TO_TCHAR(Key.c_str()), Script->Var("probe." + Key));
				Row->SetNumberField(FString(TEXT("unit_")) + UTF8_TO_TCHAR(Key.c_str()), Skills[I]);
			}
		}
		if (Rest == TEXT("experiencekit") && !Mode->Party.IsEmpty())
		{
			Mode->Party[0]->ExperienceDebt = 13.25f;
			Script->SetVar("lua.resume", 1.f);
		}
		if (Rest == TEXT("experience") && !Mode->Party.IsEmpty())
		{
			const AEIUnit* Hero = Mode->Party[0].Get();
			Row->SetNumberField(TEXT("total"), Hero->TotalExperience);
			Row->SetNumberField(TEXT("unspent"), Hero->Experience);
			Row->SetNumberField(TEXT("debt"), Hero->ExperienceDebt);
			for (const char* Key : {"max", "spent", "penalty", "real"})
				Row->SetNumberField(UTF8_TO_TCHAR(Key), Script->Var(std::string("probe.") + Key));
		}
		if (Rest == TEXT("armorkit") && !Mode->Party.IsEmpty())
		{
			AEIUnit* Hero = Mode->Party[0].Get();
			Hero->Stats.Worn.SetNum(4);
			for (auto& Group : Hero->Stats.Worn) Group.Layers.Init(0.f, 21);
			Hero->Stats.Worn[1].Layers[0] = 2.25f;
			Hero->Stats.Worn[1].Layers[7] = 3.5f;
			Hero->Stats.Worn[1].Layers[14] = 4.f;
			Hero->Stats.Armour.Init(0.f, 7);
			Hero->Stats.Armour[0] = 2.f;
			for (int32 I = 0; I < 6; ++I)
			{
				Hero->Body.parts[I].type = I < 2 ? I : I < 4 ? 2 : 3;
				Hero->Body.parts[I].state = 3;
			}
			Script->SetVar("lua.resume", 1.f);
		}
		if ((Rest == TEXT("water") || Rest == TEXT("settled")) && Mode->Map)
		{
			const auto* Change = Script->WaterLevels.Find(4);
			Row->SetNumberField(TEXT("left"), Change ? Change->X : -1);
			Row->SetNumberField(TEXT("step"), Change ? Change->Z : 0);
			Row->SetNumberField(TEXT("level"), Mode->Map->WaterOffset(4));
			Row->SetNumberField(TEXT("other"), Mode->Map->WaterOffset(5));
		}
		if (Rest == TEXT("trap") || Rest == TEXT("armed"))
		{
			if (auto* Traps = UEITrapSubsystem::Get(World))
			{
				if (const auto* Trap = Traps->Find(1324))
					Row->SetBoolField(TEXT("active"), Trap->active);
				Row->SetBoolField(TEXT("fired"), Traps->CastLog.ContainsByPredicate(
					[](const FString& Entry) { return Entry.StartsWith(TEXT("1324 lightning")); }));
			}
		}
		if (Rest == TEXT("shore") && Mode->Map && !Mode->Party.IsEmpty())
		{
			const FVector Start = Mode->Party[0]->LogicLocation();
			Row->SetNumberField(TEXT("ground"), Mode->Map->HeightAtEI(float(Start.X / 100), float(-Start.Y / 100)));
			const auto* Nav = UEIGridNav::Get(World);
			if (const auto* Grid = Nav ? Nav->View() : nullptr)
			{
				for (int32 I = 0; I < int32(Grid->depth().size()); ++I)
				{
					if (Grid->depth()[I] <= 0 || Grid->liquidType()[I] == 255) continue;
					const auto P = ei::nav::centerOf(Grid->cellAt(I));
					const float Bed = Mode->Map->HeightAtEI(P.x, P.y);
					const float Liquid = Mode->Map->WaterLevelAtEI(P.x, P.y);
					if (Liquid <= Bed + 0.1f) continue;
					Script->SetVar("probe.wx", P.x);
					Script->SetVar("probe.wy", P.y);
					Row->SetNumberField(TEXT("liquid"), Liquid);
					Row->SetNumberField(TEXT("bed"), Bed);
					break;
				}
			}
			Script->SetVar("lua.resume", 1.f);
		}
		if (Rest == TEXT("surface"))
		{
			Row->SetNumberField(TEXT("dry"), Script->Var("probe.dry"));
			Row->SetNumberField(TEXT("wet"), Script->Var("probe.wet"));
		}
		if (Rest == TEXT("stats") && !Mode->Party.IsEmpty())
		{
			const AEIUnit* Hero = Mode->Party[0].Get();
			const auto& Stats = Hero->Stats;
			Row->SetNumberField(TEXT("unit_strength"),Stats.Str);
			Row->SetNumberField(TEXT("unit_dex"),Stats.Dex);
			Row->SetNumberField(TEXT("unit_intel"),Stats.Intel);
			Row->SetNumberField(TEXT("unit_rate"),Hero->Actions());
			Row->SetNumberField(TEXT("unit_base"),10.f + Stats.Dex*0.2f);
			Row->SetNumberField(TEXT("unit_weight"),Stats.Load);
			Row->SetNumberField(TEXT("unit_capacity"),Stats.MaxLoad);
			for (const char* Key : {"strength","dex","intel","rate","base","weight","capacity"})
				Row->SetNumberField(UTF8_TO_TCHAR(Key),Script->Var(std::string("probe.")+Key));
		}
		if (Rest == TEXT("save")) Row->SetBoolField(TEXT("saved"), Mode->SaveToSlot(TEXT("mission_probe"), TEXT("probe"), nullptr));
		if (Rest == TEXT("resume")) Script->SetVar("lua.resume", 1.f);
		R->SetObjectField(What, Row);
	}
	else if (Word == TEXT("shoprules") && World)
	{
		auto* Mode = World->GetAuthGameMode<AEIPlayGameMode>();
		auto* Camp = UEICampSubsystem::Get(World);
		auto* GS = World->GetGameState<AEIPlayGameState>();
		if (!Mode || !Camp || !GS) return;
		const TSharedRef<FJsonObject> Row = MakeShared<FJsonObject>();
		Row->SetBoolField(TEXT("loaded"), Mode->IsLoadedFromSave());
		Row->SetNumberField(TEXT("before"), GS->Shops.Num());
		const auto Edition = Camp->ShopEdition();
		for (int32 Id = 1; Id <= 5; ++Id)
		{
			if (!Camp->PrepareShop(Id)) continue;
			const FString Key = FString::FromInt(Id);
			Row->SetBoolField(Key + TEXT("_items"), ei::shops::sellsItems(Id, Edition));
			Row->SetBoolField(Key + TEXT("_spells"), ei::shops::sellsSpells(Id, Edition));
			Row->SetNumberField(Key + TEXT("_buy"), ei::shops::coef(Id, Edition)[ei::shops::Buy]);
			Row->SetNumberField(Key + TEXT("_goods"), GS->Shops.FindChecked(Id).Goods.Num());
		}
		if (Rest == TEXT("save")) Row->SetBoolField(TEXT("saved"), Mode->SaveToSlot(TEXT("shop_probe"), TEXT("probe"), nullptr));
		R->SetObjectField(TEXT("shoprules"), Row);
	}
	else if (Word == TEXT("mercxp") && World)
	{
		auto* Mode = World->GetAuthGameMode<AEIPlayGameMode>();
		auto* Script = UEIScriptSubsystem::Get(World);
		auto* Hero = AEIPlayGameMode::MainHero(World);
		const TSharedRef<FJsonObject> Row = MakeShared<FJsonObject>();
		auto Record = [&Row, Mode](const FString& Key, const AEIUnit* U)
		{
			if (!U) return;
			Row->SetNumberField(Key + TEXT("_party"), Mode->Party.Num());
			Row->SetNumberField(Key + TEXT("_total"), U->TotalExperience);
			Row->SetNumberField(Key + TEXT("_available"), U->Experience);
			Row->SetNumberField(Key + TEXT("_intel"), U->Stats.Intel);
		};
		TArray<int32> Mercs;
		if (Mode && Script && Hero)
		{
			for (const AEIUnit* U : Mode->Units)
			{
				if (!U || U->bPlayerUnit || U->MercNumber >= 0 || !U->MobName.StartsWith(TEXT("merc"), ESearchCase::IgnoreCase)) continue;
				Mercs.AddUnique(FCString::Atoi(*U->MobName.Mid(4)));
			}
			Record(TEXT("start"), Hero);
			Script->GivePartyExperience(300.f, "quest");
			Record(TEXT("solo"), Hero);
			if (Mercs.Num() >= 2 && Mode->HireMerc(Mercs[0]))
			{
				Record(TEXT("first"), Mode->PartyMerc(Mercs[0]));
				Script->GivePartyExperience(300.f, "side");
				Record(TEXT("pair"), Hero);
				Record(TEXT("paid"), Mode->PartyMerc(Mercs[0]));
				Mode->DismissMerc(Mercs[0], true);
				if (Mode->HireMerc(Mercs[1]))
				{
					Record(TEXT("replacement"), Mode->PartyMerc(Mercs[1]));
					Script->GivePartyExperience(300.f, "quest");
					Record(TEXT("away"), Hero);
					if (Mode->HireMerc(Mercs[0]))
					{
						Record(TEXT("rehired"), Mode->PartyMerc(Mercs[0]));
						Script->GivePartyExperience(300.f, "talk");
						Record(TEXT("three"), Hero);
						Record(TEXT("final"), Mode->PartyMerc(Mercs[0]));
						Record(TEXT("other"), Mode->PartyMerc(Mercs[1]));
					}
				}
			}
		}
		R->SetObjectField(TEXT("mercxp"), Row);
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
	else if (Word == TEXT("figure") && Data && Data->IsOpen() && Data->Game().figures)
	{
		const auto Model = ei::fig::loadModel(*Data->Game().figures, EIMods::ToUtf8(Rest));
		int64 Vertices = 0, Triangles = 0;
		for (const auto& Part : Model.parts)
		{
			if (!Part.hasFig) continue;
			const auto Mesh = ei::fig::build(Part.fig, {});
			Vertices += Mesh.positions.size();
			Triangles += Mesh.indices.size() / 3;
		}
		const TSharedRef<FJsonObject> Row = MakeShared<FJsonObject>();
		Row->SetNumberField(TEXT("vertices"), double(Vertices));
		Row->SetNumberField(TEXT("triangles"), double(Triangles));
		R->SetObjectField(TEXT("figure ") + Rest, Row);
	}
	else if (Word == TEXT("clips") && Data && Data->IsOpen() && Data->Game().figures)
	{
		const auto Archive = ei::anim::anmArchive(*Data->Game().figures, EIMods::ToUtf8(Rest));
		const TSharedRef<FJsonObject> Clips = MakeShared<FJsonObject>();
		for (const auto& Name : ei::anim::clipNamesIn(Archive.get()))
		{
			const auto Clip = ei::anim::loadClipIn(Archive.get(), Name);
			const TSharedRef<FJsonObject> Row = MakeShared<FJsonObject>();
			Row->SetNumberField(TEXT("tracks"), double(Clip.tracks.size()));
			Row->SetNumberField(TEXT("seconds"), Clip.length);
			Clips->SetObjectField(EIMods::ToF(Name), Row);
		}
		R->SetObjectField(TEXT("clips ") + Rest, Clips);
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
