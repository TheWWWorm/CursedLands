// Co-op menu driver: overlay, combat feedback, corpse pool, loading cover and interaction commands.
#include "EICoopMenuDriver.h"
#include "EICoopMenuDriverInternal.h"
#include "EICoopZoneAhead.h"
#include "EIQuestLights.h"
#include "EILoadingScreen.h"
#include "EIUnitFog.h"
#include "EIEquipmentView.h"
#include "EIFigureComponent.h"
#include "EIUnitView.h"
#include "EIOptions.h"
#include "HAL/IConsoleManager.h"
#include "EILightRadius.h"
#include "EIAmbientLife.h"
#include "EICoopSessionSubsystem.h"
#include "EIGrass.h"
#include "EIHeroLights.h"
#include "EILightning.h"
#include "EISpellScriptCue.h"
#include "EIParticles.h"
#include "EIRainSnow.h"
#include "EIFormats_particle_data.h"
#include "EIMusicSubsystem.h"
#include "EIPlayerSwap.h"
#include "EIWindSubsystem.h"
#include "EICoopReplica.h"
#include "EngineUtils.h"
#include "Camera/PlayerCameraManager.h"
#include "Components/PointLightComponent.h"
#include "Engine/PointLight.h"

TArray<FString> EIJournalShownLines(const AEIHUD& Hud);

namespace EICoopMenuDriver
{
bool RunOverlayCommand(FCoopMenuDriverState& D, UGameInstance* Instance, UWorld* World, const TSharedPtr<SEICoopOverlay>& Overlay,
	const FString& Cmd, const FString& Rest, FString& Result)
{
	if (Cmd == TEXT("holdfirstfog"))
	{
		auto* Hold = IConsoleManager::Get().FindConsoleVariable(TEXT("ei.Test.HoldFirstFogPass"));
		if (!Hold || (Rest != TEXT("0") && Rest != TEXT("1"))) Result = TEXT("expected 0 or 1");
		else Hold->Set(FCString::Atoi(*Rest));
	}
	else if (Cmd == TEXT("fogscreen"))
	{
		const auto* PC = World ? Instance->GetFirstLocalPlayerController(World) : nullptr;
		const auto* Hud = PC ? Cast<AEIHUD>(PC->GetHUD()) : nullptr;
		const auto* Cover = UEILoadingScreen::Get(World);
		const auto* Fog = UEIUnitFogSubsystem::Get(World);
		if (!Hud || !Fog) { Result = TEXT("field HUD unavailable"); return true; }
		int32 Party = 0, Residents = 0;
		EIUnitView::ForEachPresentation(*World, [&](const EIUnitView::Presentation& Body)
		{
			if (Body.Alive)
			{
				if (Body.PlayerUnit) ++Party;
				else ++Residents;
			}
		});
		auto State = MakeShared<FJsonObject>();
		State->SetBoolField(TEXT("covered"), Cover && Cover->IsUp());
		State->SetBoolField(TEXT("awaiting"), Fog->AwaitingPass());
		State->SetStringField(TEXT("picture"), Hud->MapTexture);
		State->SetNumberField(TEXT("triangles"), Hud->MapTris);
		State->SetNumberField(TEXT("markers"), Hud->MapUnits);
		State->SetNumberField(TEXT("party"), Party);
		State->SetNumberField(TEXT("residents"), Residents);
		// GitHub #295: this seat's own option and the fog it draws by (a guest's comes from the host).
		State->SetNumberField(TEXT("option"), EIOptions::Get("unit_fog"));
		State->SetBoolField(TEXT("fogging"), Fog->Fogging());
		D.Report->SetObjectField(Rest, State);
	}
	else if (Cmd == TEXT("seatfacts"))
	{
		// "seatfacts NAME": what this seat shows of the facts both seats share: its ground marks, the fog it draws
		// by, the save notice and the missed blows it sounded (ONE-da93c5b, ONE-4dd59dc, ONE-230555f, ONE-85e85c9).
		const auto* PC = World ? Instance->GetFirstLocalPlayerController(World) : nullptr;
		const auto* Hud = PC ? Cast<AEIHUD>(PC->GetHUD()) : nullptr;
		const auto* Fog = UEIUnitFogSubsystem::Get(World);
		const auto* Audio = UEIAudioSubsystem::Get(World);
		if (!Hud || !Fog || !Audio) { Result = TEXT("field HUD unavailable"); return true; }
		int32 Marks = 0, Steps = 0, Pools = 0;
		for (TActorIterator<AEIGroundMarks> It(World); It; ++It) { ++Marks; Steps += It->Steps; Pools += It->Pools; }
		auto State = MakeShared<FJsonObject>();
		TArray<TSharedPtr<FJsonValue>> Cells;
		for (const FString& Code : Hud->SpellCells) Cells.Add(MakeShared<FJsonValueString>(Code));
		State->SetArrayField(TEXT("spell_cells"), Cells);
		const auto Gear = EIEquipmentView::Read(Instance->GetFirstLocalPlayerController(World));
		TArray<TSharedPtr<FJsonValue>> Weapons;
		for (const FString& Id : Gear.Weapons) Weapons.Add(MakeShared<FJsonValueString>(Id));
		State->SetArrayField(TEXT("weapon_cells"), Weapons);
		State->SetNumberField(TEXT("weapon_active"), Gear.Active);
		State->SetNumberField(TEXT("weapon_hud"), Hud->WeaponActive);
		int32 FoggedUnits = 0, DrawnInFog = 0;
		auto CountFog = [&](const AActor& Body, float Shown)
		{
			++FoggedUnits;
			if (!Body.IsHidden() && Shown >= 1.f) ++DrawnInFog;
		};
		for (TActorIterator<AEIUnit> It(World); It; ++It)
			if (It->bFogged && !It->bScriptHidden && !It->bShotHidden) CountFog(**It, It->FogShown);
		for (TActorIterator<AEICoopReplica> It(World); It; ++It)
			if (It->bFogShownFogged) CountFog(**It, It->FogShown);
		State->SetNumberField(TEXT("fogged_units"), FoggedUnits);
		State->SetNumberField(TEXT("drawn_in_fog"), DrawnInFog);
		if (const AEIMapActor* Terrain = AEIMapActor::Find(World))
		{
			State->SetNumberField(TEXT("wave_force"), Terrain->Waves.force);
			State->SetNumberField(TEXT("wave_x"), Terrain->Waves.gradX);
			State->SetNumberField(TEXT("wave_y"), Terrain->Waves.gradY);
		}
		if (const AEIRainSnow* Rain = AEIRainSnow::Find(World))
		{
			State->SetNumberField(TEXT("weather"), Rain->State());
			State->SetNumberField(TEXT("weather_fade"), Rain->ChangeFade);
			State->SetNumberField(TEXT("precipitation"), Rain->Shown());
			State->SetNumberField(TEXT("density"), Rain->Density);
			State->SetNumberField(TEXT("drift_x"), Rain->DrawnWind.R);
			State->SetNumberField(TEXT("drift_y"), Rain->DrawnWind.G);
			State->SetNumberField(TEXT("drift_z"), Rain->DrawnWind.B);
		}
		State->SetNumberField(TEXT("marks"), Marks);
		State->SetNumberField(TEXT("steps"), Steps);
		State->SetNumberField(TEXT("pools"), Pools);
		State->SetBoolField(TEXT("fogging"), Fog->Fogging());
		TArray<TSharedPtr<FJsonValue>> Circles;
		for (const FVector& C : Fog->SightCircles)
			Circles.Add(MakeShared<FJsonValueString>(FString::Printf(TEXT("%.0f %.0f %.0f"), C.X / 100, C.Y / 100, C.Z / 100)));
		State->SetArrayField(TEXT("sight"), Circles);
		State->SetNumberField(TEXT("notices"), Hud->Notifies);
		State->SetStringField(TEXT("notice"), Hud->NotifyText);
		State->SetNumberField(TEXT("misses"), Audio->UnitMisses);
		State->SetNumberField(TEXT("notice_frames"), Hud->NotifyFrames);
		// The world's dressing, which a guest's world once lacked (AUD-3e563de, AUD-9f332be, AUD-fa329d2), the battle
		// score's flag (AUD-57a2cd4) and the portrait strip.
		int32 Ambient = 0, Alive = 0, Grass = 0;
		for (TActorIterator<AEIAmbientLife> It(World); It; ++It) { ++Ambient; Alive += It->Particles + It->SpeciesSeen.Num(); }
		for (TActorIterator<AEIGrass> It(World); It; ++It) ++Grass;
		const auto* Wind = UEIWindSubsystem::Get(World);
		const auto* Lights = AEIHeroLights::Find(World);
		const auto* Music = UEIMusicSubsystem::Get(World);
		State->SetNumberField(TEXT("ambient"), Ambient);
		State->SetNumberField(TEXT("ambient_alive"), Alive);
		State->SetNumberField(TEXT("grass"), Grass);
		State->SetBoolField(TEXT("wind"), Wind && Wind->IsRunning());
		State->SetNumberField(TEXT("hero_lights"), Lights ? Lights->Shown() : -1);
		State->SetNumberField(TEXT("music_combat"), Music ? Music->CombatFlag : -1);
		State->SetStringField(TEXT("music_forced"), Music ? Music->ForcedPlaying() : FString());
		// The round trip this seat's player list shows for each player (AUD-d2fbbfb; -1: none).
		TArray<TSharedPtr<FJsonValue>> Pings;
		for (int64 Owner = 0; Owner < 2; ++Owner) Pings.Add(MakeShared<FJsonValueNumber>(EIPlayerSwap::PingOf(World, Owner)));
		State->SetArrayField(TEXT("pings"), Pings);
		State->SetNumberField(TEXT("faces"), Hud->FacesDrawn);
		State->SetNumberField(TEXT("faces_own"), Hud->FaceOwn);
#if !UE_BUILD_SHIPPING
		State->SetNumberField(TEXT("face_health_limit"), Hud->FaceHealthLimit);
		State->SetNumberField(TEXT("face_mana_limit"), Hud->FaceManaLimit);
#endif
		if (const auto* Seat = Cast<AEICampaignViewController>(PC))
		{
			TArray<float> Skills;
			Seat->FieldLeverActors(Skills);
			if (Skills.Num() == 1) State->SetNumberField(TEXT("lever_skill"), Skills[0]);
		}
		double Widest = -1.;
		EIUnitView::ForEachPresentation(*World, [&](const EIUnitView::Presentation& Body)
		{
			if (Body.Alive && !Body.PlayerUnit && Body.Figure)
				Widest = FMath::Max(Widest, Body.Figure->BuiltComplexion().Y);
		});
		State->SetNumberField(TEXT("figure_width"), Widest);
		if (const auto* Host = Cast<AEIPlayerController>(PC))
		{
			// The host's strip shows each guest's hero, and no command of the host's takes one (AUD-99429b5, AUD-acda38f).
			const auto* Session = UEICoopSessionSubsystem::Get(World);
			int32 Guests = 0, Commanded = 0;
			if (Session)
				for (const AEIUnit* Hero : Session->ConnectedGuestHeroes()) { ++Guests; Commanded += Host->CommandsUnit(Hero) ? 1 : 0; }
			State->SetNumberField(TEXT("guest_heroes"), Guests);
			State->SetNumberField(TEXT("guest_heroes_commanded"), Commanded);
		}
		if (const auto* Fx = AEIParticles::Find(World))
		{
			State->SetNumberField(TEXT("spark_distance"), Fx->FlightDistance);
			State->SetNumberField(TEXT("spark_peak"), Fx->PeakCastParticles.FindRef(TEXT("chainspark")));
			State->SetNumberField(TEXT("hit_peak"), Fx->PeakCastParticles.FindRef(TEXT("chainsparkhit")));
			State->SetNumberField(TEXT("shock_peak"), Fx->PeakCastParticles.FindRef(TEXT("chainsparkshock")));
			State->SetNumberField(TEXT("spark_live"), Fx->OwnedParticles(true));
			State->SetNumberField(TEXT("spark_hits"), Fx->AttachedCasts);
			if (const auto* Aura = Fx->DataByName("showcase_aura"))
			{
				State->SetNumberField(TEXT("velocity"), Aura->motion.x);
				State->SetNumberField(TEXT("wind_x"), Aura->windDirection.x);
				State->SetNumberField(TEXT("wind_y"), Aura->windDirection.y);
				State->SetNumberField(TEXT("wind_z"), Aura->windDirection.z);
				State->SetNumberField(TEXT("wind_strength"), Aura->windStrength);
				const auto& Data = Aura->data;
				for (const char* Key : {"charge","mode"})
					if (const auto* Input = Data.record->FindInput(Key))
						State->SetNumberField(UTF8_TO_TCHAR(Key),Data.inputs[Input->slot]);
				for (const auto& Var : Data.record->vars)
					if (Var.name == "pulses") State->SetNumberField(TEXT("pulses"),Data.vars[Var.slot]);
			}
		}
		if (const auto* Spells = UEISpellSubsystem::Get(World))
		{
			State->SetNumberField(TEXT("spark_bolts"), Spells->FxBolts);
			EIReportCastLights(World, *State);
			Spells->CastSoundFields(*State);
			int32 VisionMeshes = 0;
			for (TActorIterator<AActor> It(World); It; ++It)
				if (It->ActorHasTag(TEXT("EIVisionFog"))) ++VisionMeshes;
			State->SetNumberField(TEXT("visionMeshes"),VisionMeshes);
			State->SetStringField(TEXT("castColor"), Spells->LastCastLight);
			if (const auto* Arcs = AEILightning::Get(World)) State->SetNumberField(TEXT("owned_bolts"), Arcs->OwnedBoltCount());
			State->SetNumberField(TEXT("fx_spawns"), Spells->FxSpawns);
			State->SetNumberField(TEXT("fx_replayed"), Spells->RunningFxReplayed);
			State->SetStringField(TEXT("fx_code"), Spells->LastFxCode);
			State->SetNumberField(TEXT("fx_dir_x"), Spells->LastFxDir.X);
			State->SetNumberField(TEXT("fx_dir_y"), Spells->LastFxDir.Y);
			State->SetBoolField(TEXT("fx_caster"), Spells->bLastFxCaster);
			State->SetBoolField(TEXT("fx_target"), Spells->bLastFxTarget);
		}
		D.Report->SetObjectField(Rest, State);
	}
	else if (Cmd == TEXT("seatcast"))
	{
		// Host: "seatcast SPELL self" casts at the hero's own feet; "seatcast SPELL ahead" 25 m before it; "seatcast SPELL foe" on
		// the nearest living hostile; "seatcast EFFECT fogged" puts an effect's visuals on a unit hidden by the fog.
		auto* Mode = World ? World->GetAuthGameMode<AEIPlayGameMode>() : nullptr;
		auto* Spells = UEISpellSubsystem::Get(World);
		AEIUnit* Hero = Mode && !Mode->Party.IsEmpty() ? Mode->Party[0].Get() : nullptr;
		FString Spell, On;
		if (!Hero || !Spells || !Rest.Split(TEXT(" "), &Spell, &On)) { Result = TEXT("seatcast SPELL self|ahead|foe|fogged"); return true; }
		const auto* AI = Cast<AEIUnitAI>(Hero->GetController());
		AEIUnit* Best = nullptr;
		for (AEIUnit* U : Mode->Units)
		{
			if (!U || !U->IsAlive() || U->bPlayerUnit || !AI || !AI->IsHostile(U) || U->FogDrawnOut() != (On == TEXT("fogged"))) continue;
			if (!Best || U->GetSquaredDistanceTo(Hero) < Best->GetSquaredDistanceTo(Hero)) Best = U;
		}
		if (On == TEXT("self"))
		{
			Spells->CastUnit(Hero, Spell, nullptr, Hero->FeetLocation());
			D.Report->SetNumberField(TEXT("seatcast_yaw"), Hero->GetActorRotation().Yaw);
		}
		else if (On == TEXT("ahead")) Spells->CastUnit(Hero, Spell, nullptr, Hero->FeetLocation() + Hero->GetActorForwardVector().GetSafeNormal2D() * 2500.0);
		else if (!Best) Result = TEXT("no such unit");
		else if (On == TEXT("fogged")) Spells->MagicFx(Best, Spell, 20.0f, 1.0f);
		else Spells->CastUnit(Hero, Spell, Best, Best->FeetLocation());
	}
	else if (Cmd == TEXT("seatmusic"))
	{
		// Host: the track the zone plays now, forced as a script's PlayMusic forces one.
		auto* Music = UEIMusicSubsystem::Get(World);
		const FString Track = Music ? FString(UTF8_TO_TCHAR(Music->Rules().current().c_str())) : FString();
		if (Track.IsEmpty()) Result = TEXT("no zone track");
		else Music->PlayForced(Track);
	}
	else if (Cmd == TEXT("seatmiss"))
	{
		// Host: the nearest hostile's blow misses, through the rule a resolved miss calls.
		auto* Mode = World ? World->GetAuthGameMode<AEIPlayGameMode>() : nullptr;
		AEIUnit* Hero = Mode && !Mode->Party.IsEmpty() ? Mode->Party[0].Get() : nullptr;
		if (!Hero) { Result = TEXT("no hero"); return true; }
		UEIAudioSubsystem::Miss(Hero);
	}
	else if (Cmd == TEXT("groundclick"))
	{
		// A click on the rendered terrain at authored EI coordinates, using this seat's own camera.
		auto* Local = World ? Instance->GetFirstLocalPlayerController(World) : nullptr;
		const auto* Map = AEIMapActor::Find(World);
		FString SX, SY;
		if (!Local || !Map || !Rest.Split(TEXT(" "), &SX, &SY) || !SX.IsNumeric() || !SY.IsNumeric())
		{
			Result = TEXT("expected a field and two ground coordinates");
			return true;
		}
		const float X = FCString::Atof(*SX), Y = FCString::Atof(*SY);
		const FVector Goal(X * 100, -Y * 100, Map->HeightAtEI(X, Y) * 100);
		FVector2D Pixel;
		const FVector2D Size = ViewportSize(Instance);
		if (!Local->ProjectWorldLocationToScreen(Goal, Pixel) || Pixel.X < 0 || Pixel.Y < 0 || Pixel.X >= Size.X || Pixel.Y >= Size.Y)
			Result = TEXT("ground outside viewport");
		else SlateClick(Instance, Pixel);
	}
	else if (Cmd == TEXT("pathdots"))
	{
		// Exact submitted particle positions in EI metres, shared by local and replicated order marks.
		const auto* Fx = AEIParticles::Find(World);
		if (!Fx) { Result = TEXT("no field particles"); return true; }
		TArray<TSharedPtr<FJsonValue>> Dots;
		Fx->ForEachOrderMarkParticle(0x2039, [&](const ei::Vec3& P)
		{
			TArray<TSharedPtr<FJsonValue>> XY;
			XY.Add(MakeShared<FJsonValueNumber>(P.x));
			XY.Add(MakeShared<FJsonValueNumber>(P.y));
			Dots.Add(MakeShared<FJsonValueArray>(XY));
		});
		D.Report->SetArrayField(Rest, Dots);
	}
	else if (Cmd == TEXT("journal"))
	{
		APlayerController* Local = World ? Instance->GetFirstLocalPlayerController(World) : nullptr;
		AEIHUD* Hud = Local ? Cast<AEIHUD>(Local->GetHUD()) : nullptr;
		if (Hud) Hud->SetJournal(Rest == TEXT("open"));
		else Result = TEXT("no hud");
	}
	else if (Cmd == TEXT("lightprobe"))
	{
		// AUD-874a0e9: "lightprobe spawn" puts a movable, unshadowed point light 5 m before the camera;
		// "lightprobe radius CM" changes only its radius through EISetLightRadius, "lightprobe rawradius CM" through
		// the engine's SetAttenuationRadius alone (the control: a development build reports stale GPU Scene data).
		static TWeakObjectPtr<UPointLightComponent> Probe;
		APlayerController* Local = World ? Instance->GetFirstLocalPlayerController(World) : nullptr;
		FString Verb, Value;
		if (!Rest.Split(TEXT(" "), &Verb, &Value)) Verb = Rest;
		if (Verb == TEXT("spawn"))
		{
			if (!Local || !Local->PlayerCameraManager) { Result = TEXT("no camera"); return true; }
			const FVector At = Local->PlayerCameraManager->GetCameraLocation() + Local->PlayerCameraManager->GetCameraRotation().Vector() * 500.0;
			APointLight* Actor = World->SpawnActor<APointLight>(At, FRotator::ZeroRotator);
			UPointLightComponent* L = Actor ? Cast<UPointLightComponent>(Actor->GetLightComponent()) : nullptr;
			if (!L) { Result = TEXT("no light"); return true; }
			Actor->GetRootComponent()->SetMobility(EComponentMobility::Movable);
			L->SetMobility(EComponentMobility::Movable);
			L->SetCastShadows(false);
			L->SetIntensity(2000.0f);
			EISetLightRadius(*L, 450.0f);
			Probe = L;
		}
		else if ((Verb == TEXT("radius") || Verb == TEXT("rawradius")) && Probe.IsValid() && !Value.IsEmpty())
		{
			if (Verb == TEXT("radius")) EISetLightRadius(*Probe, FCString::Atof(*Value));
			else Probe->SetAttenuationRadius(FCString::Atof(*Value));
			UE_LOG(LogTemp, Display, TEXT("EICoopMenuDriver: lightprobe %s %.0f"), *Verb, Probe->AttenuationRadius);
		}
		else Result = TEXT("expected spawn, radius CM or rawradius CM after a spawn");
	}
	else if (Cmd == TEXT("journallines"))
	{
		// "journallines NAME": the journal's drawn lines on this seat (mark, tab, text), as NAME_journal_lines.
		APlayerController* Local = World ? Instance->GetFirstLocalPlayerController(World) : nullptr;
		const AEIHUD* Hud = Local ? Cast<AEIHUD>(Local->GetHUD()) : nullptr;
		if (!Hud) { Result = TEXT("no hud"); return true; }
		TArray<TSharedPtr<FJsonValue>> Shown;
		for (const FString& L : EIJournalShownLines(*Hud)) Shown.Add(MakeShared<FJsonValueString>(L));
		D.Report->SetArrayField(Rest + TEXT("_journal_lines"), Shown);
	}
	else if (Cmd == TEXT("questcarrierreport"))
	{
		// Measure a unique carrier's actual field light against its local body on either seat.
		FString Label, Prototype;
		const auto* Lights = AEIQuestLights::Find(World);
		if (!World || !Lights || !Rest.Split(TEXT(" "), &Label, &Prototype)) { Result = TEXT("expected a quest scene, label and prototype"); return true; }
		int32 Matches = 0;
		FVector Feet;
		EIUnitView::ForEachPresentation(*World, [&](const EIUnitView::Presentation& Body)
		{
			if (Body.Prototype().Equals(Prototype, ESearchCase::IgnoreCase))
			{
				++Matches;
				Feet = Body.Feet;
			}
		});
		if (Matches != 1) { Result = FString::Printf(TEXT("found %d matching bodies"), Matches); return true; }
		const TArray<FVector> Points = Lights->ShownPoints();
		Record(D, Label + TEXT("_lights"), Points.Num());
		if (!Points.IsEmpty())
		{
			const FVector* Nearest = &Points[0];
			for (const FVector& Candidate : Points)
				if (FVector::DistSquaredXY(Candidate, Feet) < FVector::DistSquaredXY(*Nearest, Feet)) Nearest = &Candidate;
			const FVector& Point = *Nearest;
			D.Report->SetNumberField(Label + TEXT("_distance_xy"), FVector::Dist2D(Point, Feet));
			D.Report->SetNumberField(Label + TEXT("_height"), Point.Z - Feet.Z);
		}
		const auto* PC = Instance->GetFirstLocalPlayerController(World);
		if (const auto* Hud = PC ? Cast<AEIHUD>(PC->GetHUD()) : nullptr)
		{
			D.Report->SetStringField(Label + TEXT("_minimap"), Hud->MapTexture);
			Record(D, Label + TEXT("_minimap_lights"), Hud->MapQuestLights);
		}
	}
	// "quests open|close": this process's quest screen, as Tab opens it on the host or a guest (GitHub #191).
	else if (Cmd == TEXT("quests"))
	{
		AEIPlayGameMode* Mode = World ? World->GetAuthGameMode<AEIPlayGameMode>() : nullptr;
		auto* Guest = World ? Cast<AEICoopSessionPlayerController>(Instance->GetFirstLocalPlayerController(World)) : nullptr;
		const TSharedPtr<SEIZoneObjectives> Screen = Mode ? Mode->Objectives : Guest ? Guest->GuestObjectives() : nullptr;
		if (Rest == TEXT("open"))
		{
			if (Mode) Mode->OpenQuests();
			else if (Guest) Guest->GuestOpenQuests();
			else Result = TEXT("no game");
		}
		else if (Screen.IsValid() && Screen->IsUp() && Rest.StartsWith(TEXT("select ")))
		{
			const int32 Index = Screen->Quests.Find(Rest.Mid(7));
			if (Index == INDEX_NONE) Result = TEXT("quest missing");
			else Screen->SelectRow(Index);
		}
		else if (Screen.IsValid() && Screen->IsUp() && Rest == TEXT("report") && Screen->Quests.IsValidIndex(Screen->Sel))
		{
			D.Report->SetStringField(TEXT("map_quest"), Screen->Quests[Screen->Sel]);
			D.Report->SetBoolField(TEXT("map_picture"), Screen->HasPicture());
			FString Description;
			for (const auto& Line : Screen->Desc)
			{
				for (const auto& Run : Line) Description += UTF8_TO_TCHAR(Run.text.c_str());
				Description += TEXT("\n");
			}
			D.Report->SetStringField(TEXT("map_description"), Description);
			TArray<TSharedPtr<FJsonValue>> Areas;
			for (const auto& Point : Screen->Areas)
			{
				auto Area = MakeShared<FJsonObject>();
				Area->SetNumberField(TEXT("x"), Point.x);
				Area->SetNumberField(TEXT("y"), Point.y);
				Areas.Add(MakeShared<FJsonValueObject>(Area));
			}
			D.Report->SetArrayField(TEXT("map_areas"), Areas);
		}
		else if (Screen.IsValid() && Screen->IsUp() && Rest == TEXT("close"))
		{
			Screen->Close();
			if (Screen->OnBack) Screen->OnBack();
		}
		else Result = TEXT("not open");
	}
	// "chatfocus": the chat line opened, then the game viewport given the keys, as a click into the field does;
	// chat_open_after_focus records whether the line stayed open (GitHub #195).
	else if (Cmd == TEXT("chatfocus"))
	{
		if (!Overlay.IsValid() || !FSlateApplication::IsInitialized()) {Result = TEXT("missing");return true;}
		Overlay->OpenChat();
		Record(D, TEXT("chat_open_before_focus"), Overlay->ChatOpen() ? 1 : 0);
		FSlateApplication::Get().SetAllUserFocusToGameViewport();
		Record(D, TEXT("chat_open_after_focus"), Overlay->ChatOpen() ? 1 : 0);
	}
	else if (Cmd == TEXT("report") && Rest.StartsWith(TEXT("overlay:")))
	{
		if (!Overlay.IsValid()) {Result = TEXT("missing");return true;}
		Record(D, TEXT("overlay_") + Rest.Mid(8) + TEXT("_lines"), Overlay->Lines());
		Record(D, TEXT("overlay_") + Rest.Mid(8) + TEXT("_drawn"), Overlay->LinesDrawn());
		Record(D, TEXT("overlay_") + Rest.Mid(8) + TEXT("_covered"), Overlay->Covered() ? 1 : 0);
	}
	else return false;
	return true;
}
bool RunCombatFeedbackCommand(FCoopMenuDriverState& D, UGameInstance* Instance, UWorld* World, AEICoopSessionPlayerController* PC, AEIPlayGameMode* Mode,
	const FString& Cmd, const FString& Rest, FString& Result)
{
	if (Cmd == TEXT("calm"))
	{
		// A still zone for a check at one spot (shortcut, host): the zone's random tornadoes (weather type 3) stop
		// and those running go, so none carries a hero off the lock it stands at.
		if (AEITornadoes* Tornadoes = Mode ? AEITornadoes::Find(Mode) : nullptr) {Tornadoes->Setup(false, true); Tornadoes->Restore({});}
		else Result = TEXT("no tornadoes");
		return true;
	}
	if (Cmd == TEXT("guestintel") && Mode)
	{
		// "guestintel N" (host): the guest's hero's Intelligence, so its spells' knowledge falls short (Spells.unmet).
		const auto* Session = UEICoopSessionSubsystem::Get(World);
		const auto Guests = Session ? Session->GuestHeroes() : TArray<AEIUnit*>();
		if (Guests.IsEmpty()) Result = TEXT("guest hero missing");
		else Guests[0]->Stats.Intel = FCString::Atof(*Rest);
		return true;
	}
	if (Cmd == TEXT("beltaim") && PC)
	{
		// "beltaim LABEL METRES": belt cell 0 armed (GuestUseBelt, as its click) and aimed at the nearest unit the
		// guest's hero is hostile to at least METRES away, through the HUD's own path (HUDAimedClick on that unit).
		// "beltaim raw LABEL METRES" sends the aimed order with the direct view's in-place flag straight to the host,
		// past the guest's own check.
		const bool bRaw = Rest.StartsWith(TEXT("raw "));
		FString Label = bRaw ? Rest.Mid(4) : Rest, Metres;
		double Nearest = 0.0;
		if (Label.Split(TEXT(" "), &Label, &Metres)) Nearest = FCString::Atod(*Metres);
		const int64 Own = OwnHeroEntity(PC);
		const auto* Hero = PC->HUDView(Own);
		int64 Target = 0;
		double Best = TNumericLimits<double>::Max();
		FString Seen;
		for (const int64 Id : PC->GuestRecord().Hostile)
		{
			const auto* V = PC->HUDView(Id);
			if (V && Hero)
				Seen += FString::Printf(TEXT("%lld:%d%d@%.1f;"), Id, V->alive ? 1 : 0, V->visible ? 1 : 0,
					FVector2D::Distance(FVector2D(Hero->feet[0], Hero->feet[1]), FVector2D(V->feet[0], V->feet[1])) / 100.0);
			else Seen += FString::Printf(TEXT("%lld:none;"), Id);
			if (!Hero || !V || !V->alive) continue;
			const double Dist = FVector2D::Distance(FVector2D(Hero->feet[0], Hero->feet[1]), FVector2D(V->feet[0], V->feet[1])) / 100.0;
			if (Dist >= Nearest && Dist < Best) { Best = Dist; Target = Id; }
		}
		if (PC->GuestBeltPending().IsEmpty()) PC->GuestUseBelt(0, false);
		const FString Item = PC->GuestBeltPending();
		auto* Data = UEIGameDataSubsystem::Get(World);
		double Range = -1.0;
		if (Data && Data->IsOpen() && Data->Game().db && !Item.IsEmpty())
			Range = ei::spells::parse(*Data->Game().db, ei::shops::beltSpell(*Data->Game().db, TCHAR_TO_UTF8(*Item))).range;
		Record(D, Label + TEXT("_distance"), Target ? Best : -1.0);
		Record(D, Label + TEXT("_range"), Range);
		D.Report->SetStringField(Label + TEXT("_hostile"), Seen);
		D.Report->SetBoolField(Label + TEXT("_inplace"), PC->GuestBeltInPlace());
		D.Report->SetBoolField(Label + TEXT("_armed"), !Item.IsEmpty());
		const int32 Refused = PC->BeltRefusals, Aims = PC->GuestBeltAims;
		if (!Target || Item.IsEmpty()) Result = TEXT("no target or item");
		else if (bRaw)
		{
			FEICoopGuestOrder Order;
			Order.Kind = uint8(ei::coopguest::Order::Belt);
			Order.Character = Own;
			Order.A = Item;
			Order.bFlag = true;
			Order.Entity = Target;
			Order.Number = 1;
			PC->SendGuestOrder(Order);
		}
		else PC->HUDAimedClick(Target, true);
		Record(D, Label + TEXT("_refused"), PC->BeltRefusals - Refused);
		Record(D, Label + TEXT("_aims"), PC->GuestBeltAims - Aims);
		return true;
	}
	if (Cmd == TEXT("guestdirect") && PC)
	{
		// "guestdirect N": the guest's own hero in view mode N (1 tactical, 2 third person, 3 first person).
		const int64 Own = OwnHeroEntity(PC);
		if (!Own || !PC->SelectHUD(Own)) Result = TEXT("own hero unavailable");
		else PC->SetGuestDirectMode(FCString::Atoi(*Rest));
		return true;
	}
	if (Cmd == TEXT("modifierheld"))
	{
		// "modifierheld NAME": whether this seat's field controls read Ctrl or Alt as held (FieldModifierHeld).
		const auto* Local = Cast<AEICampaignViewController>(Instance->GetFirstLocalPlayerController(World));
		if (!Local) Result = TEXT("field controller unavailable");
		else D.Report->SetBoolField(TEXT("modifier_") + Rest, Local->FieldModifierHeld());
		return true;
	}
	if (Cmd == TEXT("hostclock") && Mode)
	{
		// "hostclock N": the host's clock dial sector N (0 pause, 1 slower, 2 faster), as its own click.
		auto* Host = Cast<AEIPlayerController>(World->GetFirstPlayerController());
		if (!Host) Result = TEXT("host controller unavailable");
		else Host->SetClockSector(FCString::Atoi(*Rest));
		return true;
	}
	if (Cmd == TEXT("feedbackseed") && Mode)
	{
		auto* Session = UEICoopSessionSubsystem::Get(World);
		const TArray<AEIUnit*> Guests = Session ? Session->GuestHeroes() : TArray<AEIUnit*>();
		auto* Target = Guests.IsEmpty() ? nullptr : Guests[0];
		auto* Local = Instance->GetFirstLocalPlayerController(World);
		auto* Camera = Local ? Cast<AEICameraPawn>(Local->GetPawn()) : nullptr;
		if (!Target || !Target->IsAlive() || Target->Body.empty || Target->Stats.BloodType <= 0
			|| !Session || !Camera || !AEIParticles::Find(World))
		{
			Result = TEXT("feedback fixture unavailable");
		}
		else
		{
			for (AEIUnit* U : Mode->Units)
				if (auto* AI = U ? Cast<AEIUnitAI>(U->GetController()) : nullptr)
				{
					AI->ScriptStop();
					AI->SetActorTickEnabled(false);
				}
			Target->FlyingNumbers.Reset();
			Target->Stats.HealthRegen = Target->Stats.RegenHpPercent = 0.0f;
			Target->SetFogged(false);
			Camera->Follow(nullptr);
			Camera->Focus(Target->FeetLocation());
			Camera->SetDistance(2200.0f);
			D.CombatFeedback.HostSubject = Target;
			D.CombatFeedback.Entity = Session->EntityOf(Target);
			D.CombatFeedback.GroundBefore = FeedbackSplatters(*World);
			D.CombatFeedback.bRecording = D.CombatFeedback.Entity > 0;
			D.Report->SetBoolField(TEXT("feedback_fixture"), D.CombatFeedback.bRecording);
		}
	}
	else if (Cmd == TEXT("feedbackwatch") && PC)
	{
		D.CombatFeedback.Entity = PC->GuestOwnEntity();
		D.CombatFeedback.GroundBefore = FeedbackSplatters(*World);
		const auto* View = PC->HUDView(D.CombatFeedback.Entity);
		D.CombatFeedback.bRecording = View && View->visible && View->alive;
		D.Report->SetBoolField(TEXT("feedback_fixture"), D.CombatFeedback.bRecording
			&& Cast<AEICoopReplica>(PC->HUDSubject(D.CombatFeedback.Entity)) && !World->GetAuthGameMode());
	}
	else if (Cmd == TEXT("feedbackhits") && Mode)
	{
		auto* Target = D.CombatFeedback.HostSubject.Get();
		if (!Target || !D.CombatFeedback.bRecording)
		{
			Result = TEXT("feedback subject unavailable");
		}
		else
		{
			const int32 BloodBefore = Target->BloodSprays, ElectricalBefore = Target->ElectricalHits;
			const auto Point = [&](int32 Part, float Portion, uint8 Flags)
			{
				const float Damage = Part >= 0 ? FMath::Max(0.0f, Target->Body.parts[size_t(Part)].cur) * Portion : 0.0f;
				FEIHitDamageEvent Hit;
				Hit.HitInfo.Item = Part;
				Hit.Types[2] = Damage;
				Hit.HitFlags = Flags;
				Target->TakeDamage(Damage, Hit, nullptr, AEIPlayGameMode::MainHero(Mode));
			};
			Point(0, .30f, 0); // Head label and blood.
			const float BeforeBlank = Target->HP;
			Point(INDEX_NONE, 0.0f, 4); // Fully absorbed electrical attack, no inferred HP change.
			D.Report->SetBoolField(TEXT("feedback_blank_kept_hp"), Target->HP == BeforeBlank);
			Point(1, .18f, 0);
			Point(1, .33f, 1); // Two distinct contacts within one authority tick.
			D.Report->SetBoolField(TEXT("feedback_rapid_same_tick"), Target->FlyingNumbers.Num() == 4
				&& Target->FlyingNumbers[2].Start == Target->FlyingNumbers[3].Start);
			Target->GainExperience(40.0f);
			TArray<TPair<int32, uint8>> Accepted;
			for (const FEIFlyingNumber& Hit : Target->FlyingNumbers)
				Accepted.Emplace(Hit.Number, uint8(Hit.Flags & 0x0b));
			D.Report->SetArrayField(TEXT("feedback_accepted"), FeedbackRows(Accepted));
			Record(D, TEXT("feedback_hp"), Target->HP);
			Record(D, TEXT("feedback_body_blood"), Target->BloodSprays - BloodBefore);
			Record(D, TEXT("feedback_body_electrical"), Target->ElectricalHits - ElectricalBefore);
		}
	}
	else if (Cmd == TEXT("feedbackvisibility") && Mode)
	{
		auto* Target = D.CombatFeedback.HostSubject.Get();
		if (!Target || (Rest != TEXT("hide") && Rest != TEXT("show"))) Result = TEXT("feedback visibility fixture unavailable");
		else Target->SetScriptHidden(Rest == TEXT("hide"));
	}
	else if (Cmd == TEXT("feedbackguardmark") && PC)
	{
		const auto* View = PC->HUDView(D.CombatFeedback.Entity);
		if (!View || !View->alive) Result = TEXT("feedback replica unavailable");
		else
		{
			D.CombatFeedback.GuardHealth = View->health;
			D.CombatFeedback.GroundBefore = FeedbackSplatters(*World);
		}
	}
	else if (Cmd == TEXT("feedbackresultsoff") && PC)
	{
		if (!EIOptions::Set("show_flying_hp", 0) || EIOptions::Get("show_flying_hp") != 0)
			Result = TEXT("could not disable guest hit numbers");
	}
	else if (Cmd == TEXT("feedbackguardhit") && Mode)
	{
		const auto& Sample = D.CombatFeedback;
		auto* Target = Sample.HostSubject.Get();
		if (!Target || !Target->IsAlive() || !Sample.bRecording)
		{
			Result = TEXT("feedback guard target unavailable");
		}
		else
		{
			const float BeforeHP = Target->HP;
			const int32 BeforeBlood = Sample.Blood;
			const int32 BeforeElectrical = Sample.Electrical;
			const int32 BeforeGround = FeedbackSplatters(*World);
			FEIHitDamageEvent Physical;
			Physical.HitInfo.Item = 0;
			Physical.Types[2] = Target->Body.parts[0].cur * 0.25f;
			Target->TakeDamage(Physical.Types[2], Physical, nullptr, nullptr);
			FEIHitDamageEvent Electrical;
			Electrical.HitInfo.Item = INDEX_NONE;
			Electrical.HitFlags = 4;
			Target->TakeDamage(0.0f, Electrical, nullptr, nullptr);

			auto Row = MakeShared<FJsonObject>();
			Row->SetStringField(TEXT("entity"), LexToString(Sample.Entity));
			Row->SetBoolField(TEXT("visible"), !Target->bScriptHidden && !Target->bFogged);
			Row->SetBoolField(TEXT("alive"), Target->IsAlive());
			Row->SetBoolField(TEXT("show_results"), EIOptions::Get("show_flying_hp") != 0);
			Row->SetNumberField(TEXT("hp_before"), BeforeHP);
			Row->SetNumberField(TEXT("hp"), Target->HP);
			Row->SetNumberField(TEXT("blood"), Sample.Blood - BeforeBlood);
			Row->SetNumberField(TEXT("electrical"), Sample.Electrical - BeforeElectrical);
			RecordFeedbackSplatters(*Row, *World, BeforeGround);
			D.Report->SetObjectField(TEXT("feedback_guard_") + Rest, Row);
		}
	}
	else if (Cmd == TEXT("feedbackguardreport") && PC)
	{
		const auto& Sample = D.CombatFeedback;
		const auto* View = PC->HUDView(Sample.Entity);
		const auto* Replica = Cast<AEICoopReplica>(PC->HUDSubject(Sample.Entity));
		if (!View || !Replica || !Sample.bRecording)
		{
			Result = TEXT("feedback guard replica unavailable");
		}
		else
		{
			auto Row = MakeShared<FJsonObject>();
			Row->SetStringField(TEXT("entity"), LexToString(Sample.Entity));
			Row->SetBoolField(TEXT("visible"), View->visible && !Replica->IsHidden());
			Row->SetBoolField(TEXT("alive"), View->alive);
			Row->SetBoolField(TEXT("show_results"), EIOptions::Get("show_flying_hp") != 0);
			Row->SetBoolField(TEXT("saw_glyph"), Sample.FirstHitAt > 0.0 || Sample.FirstXpAt > 0.0);
			Row->SetNumberField(TEXT("hp_before"), Sample.GuardHealth);
			Row->SetNumberField(TEXT("hp"), View->health);
			Row->SetNumberField(TEXT("blood"), Sample.Blood);
			Row->SetNumberField(TEXT("electrical"), Sample.Electrical);
			RecordFeedbackSplatters(*Row, *World, Sample.GroundBefore);
			D.Report->SetObjectField(TEXT("feedback_guard_") + Rest, Row);
		}
	}
	else if (Cmd == TEXT("feedbackreport"))
	{
		const auto& Sample = D.CombatFeedback;
		auto Row = MakeShared<FJsonObject>();
		Row->SetStringField(TEXT("entity"), LexToString(Sample.Entity));
		Row->SetNumberField(TEXT("blood"), Sample.Blood);
		Row->SetNumberField(TEXT("electrical"), Sample.Electrical);
		RecordFeedbackSplatters(*Row, *World, Sample.GroundBefore);
		if (const auto* Audio = UEIAudioSubsystem::Get(World))
			Row->SetStringField(TEXT("impact"), Audio->LastImpact);
		Row->SetNumberField(TEXT("xp_delay_ms"), Sample.FirstHitAt > 0.0 && Sample.FirstXpAt > 0.0
			? (Sample.FirstXpAt - Sample.FirstHitAt) * 1000.0 : -1.0);
		// Capture/readback can stall a frame. Keep the most complete actual draw
		// for the active sample, while checking expiry against the current frame.
		const bool bActive = Rest == TEXT("active");
		const bool bFresh = Sample.DrawFrame + 1 >= GFrameCounter;
		Row->SetArrayField(TEXT("glyphs"), bActive ? FeedbackRows(Sample.PeakGlyphs)
			: bFresh ? FeedbackRows(Sample.Glyphs) : TArray<TSharedPtr<FJsonValue>>());
		TArray<TSharedPtr<FJsonValue>> Bounds;
		if (bActive || bFresh)
		{
			for (const auto& Box : bActive ? Sample.PeakBounds : Sample.GlyphBounds)
			{
				TArray<TSharedPtr<FJsonValue>> Corners;
				for (const float Value : {Box.x, Box.y, Box.x + Box.w, Box.y + Box.h})
				{
					Corners.Add(MakeShared<FJsonValueNumber>(Value));
				}
				Bounds.Add(MakeShared<FJsonValueArray>(MoveTemp(Corners)));
			}
		}
		Row->SetArrayField(TEXT("glyph_bounds"), Bounds);
		if (const auto* View = PC ? PC->HUDView(Sample.Entity) : nullptr)
			Row->SetNumberField(TEXT("hp"), View->health);
		D.Report->SetObjectField(TEXT("feedback_") + Rest, Row);
	}
	else return false;
	return true;
}

bool RunCorpsePoolCommand(FCoopMenuDriverState& D, UWorld* World, AEICoopSessionPlayerController* PC, AEIPlayGameMode* Mode,
	const FString& Cmd, const FString& Rest, FString& Result)
{
	if (Cmd == TEXT("poolkill") && Mode)
	{
		if (!KillPoolSubject(D, *Mode, Rest == TEXT("initial"))) Result = TEXT("no eligible pool subject");
	}
	else if (Cmd == TEXT("poolloot") && Mode)
	{
		auto* GS = World->GetGameState<AEIPlayGameState>();
		auto* Corpse = D.PoolCorpse.Get();
		auto* Hero = AEIPlayGameMode::MainHero(Mode);
		if (!GS || !Hero || !Corpse || Corpse->IsAlive())
		{
			Result = TEXT("no corpse to loot");
		}
		else
		{
			const int32 Before = GS->CorpsesLooted;
			GS->TakeLoot(Hero, Corpse);
			D.Report->SetBoolField(TEXT("pool_looted_") + Rest,
				GS->CorpsesLooted == Before + 1 && !Mode->Units.Contains(Corpse) && !D.PoolCorpse.IsValid());
		}
	}
	else if (Cmd == TEXT("poolhostreport") && Mode)
	{
		RecordPool(D, World, Rest, PoolNear(World, D.PoolAt, 350.0, D.PoolsBeforeKill), D.PoolEntity, D.PoolCorpse.IsValid());
	}
	else if (Cmd == TEXT("poolguestreport") && PC)
	{
		TArray<FString> Args;
		Rest.ParseIntoArrayWS(Args);
		FVector At;
		int64 Entity;
		if (Args.Num() != 2 || !PC->HasGameplayBaseline() || !ReadHostPool(D, Args[0], At, Entity))
		{
			Result = TEXT("no pool fixture reference");
		}
		else
		{
			RecordPool(D, World, Args[1], PoolNear(World, At, 1.0), Entity, PC->PresentationActor(Entity) != nullptr);
			PC->GuestLookAt(At);
			if (auto* Camera = PC->HUDCameraPawn())
			{
				// Capture the ground from above the ruins rather than through the columns.
				EIOptions::Set("camera_style", 0);
				Camera->SetStyleView(950.0f, 78.0f, false);
			}
			if (Args[1] == TEXT("live")) {D.PoolGuestBeforeRebaseline = PC->PresentationActor(PC->GuestOwnEntity());D.PoolBaselinesBefore = PC->BaselinesInstalled();}
		}
	}
	else return false;
	return true;
}

bool RunLoadingCoverCommand(FCoopMenuDriverState& D, UGameInstance* Instance, UWorld* World,
	AEICoopSessionPlayerController* PC, AEIPlayGameMode* Mode,
	const FString& Cmd, const FString& Rest, FString& Result)
{
	if (Cmd == TEXT("coverhold"))
	{
		if (!D.CoverAckMode.IsEmpty() || (Rest != TEXT("initial") && Rest != TEXT("refresh") && Rest != TEXT("world")))
			Result = TEXT("invalid cover hold");
		else D.CoverAckMode = Rest;
	}
	else if (Cmd == TEXT("coverrelease"))
	{
		if (!D.CoverAck) Result = TEXT("no gameplay acknowledgement");
		else
		{
			auto Send = MoveTemp(D.CoverAck);
			D.CoverAckMode.Reset();
			Send();
		}
	}
	else if (Cmd == TEXT("coverinput") && Mode)
	{
		auto* Local = Cast<AEIPlayerController>(Instance->GetFirstLocalPlayerController(World));
		auto* Camera = Local ? Cast<AEICameraPawn>(Local->GetPawn()) : nullptr;
		auto* Hud = Local ? Cast<AEIHUD>(Local->GetHUD()) : nullptr;
		auto* Loading = UEILoadingScreen::Get(Mode);
		if (!Camera || !Hud || !Loading || Hud->FacesDrawn == 0) Result = TEXT("field cover fixture unavailable");
		else if (Rest == TEXT("release")) D.bReleaseInputCover = true;
		else if (Rest == TEXT("down")) SlateKeyEvent(EKeys::W, true);
		else if (Rest == TEXT("repeat")) SlateKeyEvent(EKeys::W, true, FModifierKeysState(), true);
		else if (Rest == TEXT("up")) SlateKeyEvent(EKeys::W, false);
		else if (Rest.StartsWith(TEXT("stick-")))
		{
			auto* Pad = UEIGamepadSubsystem::Get(Local);
			if (!Pad) Result = TEXT("tactical stick fixture unavailable");
			else
			{
				FJsonObject Before, After;
				Pad->Fields(Before);
				const float Value = Rest == TEXT("stick-neutral") ? 0.0f : .9f;
				FSlateApplication::Get().ProcessAnalogInputEvent(FAnalogInputEvent(
					EKeys::Gamepad_LeftY, FModifierKeysState(), 0u, false, 0, 0, Value));
				Pad->Fields(After);
				D.Report->SetNumberField(Rest, After.GetNumberField(TEXT("pad_analog_events")) -
					Before.GetNumberField(TEXT("pad_analog_events")));
			}
		}
		else if (Rest == TEXT("face-down") || Rest == TEXT("face-up"))
		{
			auto& App = FSlateApplication::Get();
			const bool bDown = Rest == TEXT("face-down");
			if (bDown)
			{
				const FVector2D Size = ViewportSize(Instance);
				ei::hud::Layout Layout;
				Layout.width = float(Size.X);
				Layout.height = float(Size.Y);
				const auto Cell = Hud->FaceCellAt(Hud->FacesDrawn - 1);
				D.InputCoverFace = FVector2D(Layout.x(Cell.x + Cell.w * .5f), Layout.y(Cell.y + Cell.h * .5f));
				SlateMove(Instance, D.InputCoverFace);
			}
			const FVector2f Screen = FVector2f(WindowOrigin(Instance) + D.InputCoverFace);
			TSet<FKey> Held;
			if (bDown) Held.Add(EKeys::LeftMouseButton);
			const FPointerEvent Event(0, Screen, Screen, Held, EKeys::LeftMouseButton, 0, FModifierKeysState());
			if (bDown) App.ProcessMouseButtonDownEvent(nullptr, Event);
			else App.ProcessMouseButtonUpEvent(Event);
		}
		else
		{
			FVector At;
			float Yaw, Distance, Tilt;
			Camera->GetPose(At, Yaw, Distance, Tilt);
			auto Row = MakeShared<FJsonObject>();
			Loading->Fields(*Row);
			Row->SetNumberField(TEXT("camera_x"), At.X);
			Row->SetNumberField(TEXT("camera_y"), At.Y);
			Row->SetNumberField(TEXT("face_clicks"), Hud->FaceClicks);
			D.Report->SetObjectField(TEXT("input_") + Rest, Row);
		}
	}
	else if (Cmd == TEXT("solodefeatrelease"))
	{
		D.bReleaseInputCover = true;
	}
	else if (Cmd == TEXT("solodefeatload") && Mode)
	{
		// Start from a real isolated slot and alter its records, as a save
		// can represent this party without first opening the live death UI.
		auto* Data = UEIGameDataSubsystem::Get(Mode);
		if (!Data || !Mode->QuickSave())
		{
			Result = TEXT("cannot write solo defeat fixture");
		}
		else if (auto* Save = Cast<UEISaveGame>(UGameplayStatics::LoadGameFromSlot(EISaves::StorageSlot(TEXT("quick")), 0));
			Save && Save->Party.Num() == 1 && Save->Party[0].HP > 0.0f && !Save->Party[0].bDead)
		{
			FEISavedUnit Companion;
			FString Error;
			if (!EICoopSessionCharacter::BuildNew(*Data, TEXT("Human Mercenary Shaivar"), TEXT("merc1"), Companion, Error))
			{
				Result = Error;
			}
			else
			{
				FEISavedUnit& Hero = Save->Party[0];
				Hero.bDead = true;
				Hero.HP = 0.0f;
				Save->bClockPaused = Rest == TEXT("all-paused");
				Companion.Merc = 1;
				Companion.Location = Hero.Location + FVector(150.0, 0.0, 0.0);
				Companion.Yaw = Hero.Yaw;
				Companion.bDead = Rest != TEXT("mercenary");
				if (Companion.bDead) Companion.HP = 0.0f;
				Save->Party.Add(MoveTemp(Companion));
				D.bReleaseInputCover = false; // hold this reload after its real stage 11
				if (!EISaves::WriteSave(TEXT("quick"), Save) || !Mode->QuickLoad()) Result = TEXT("cannot queue solo defeat reload");
			}
		}
		else Result = TEXT("unexpected starting party");
	}
	else if (Cmd == TEXT("solodefeatreport") && Mode)
	{
		const auto* Loading = UEILoadingScreen::Get(Mode);
		auto Row = MakeShared<FJsonObject>();
		if (Loading) Loading->Fields(*Row);
		int32 Dead = 0, LivingMercs = 0;
		for (const AEIUnit* Unit : Mode->Party)
		{
			if (!Unit) continue;
			Dead += !Unit->IsAlive();
			LivingMercs += Unit->IsAlive() && Unit->MercNumber >= 0;
		}
		Row->SetNumberField(TEXT("party"), Mode->Party.Num());
		Row->SetNumberField(TEXT("dead"), Dead);
		Row->SetNumberField(TEXT("living_mercs"), LivingMercs);
		Row->SetBoolField(TEXT("loaded"), Mode->IsLoadedFromSave());
		Row->SetBoolField(TEXT("defeat"), Mode->IsGameOver());
		Row->SetBoolField(TEXT("paused"), World && World->IsPaused());
		const auto Focus = FSlateApplication::Get().GetUserFocusedWidget(0);
		Row->SetStringField(TEXT("focus"), Focus ? Focus->GetTypeAsString() : FString());
		D.Report->SetObjectField(TEXT("solo_defeat_") + Rest, Row);
	}
	else if (Cmd == TEXT("coverreport"))
	{
		auto* Loading = UEILoadingScreen::Get(Instance);
		if (!Loading) Result = TEXT("no loading screen subsystem");
		else
		{
			auto Row = MakeShared<FJsonObject>();
			Loading->Fields(*Row);
			Row->SetBoolField(TEXT("ack_held"), bool(D.CoverAck));
			Row->SetNumberField(TEXT("epoch"), D.CoverEpoch);
			Row->SetNumberField(TEXT("baseline"), D.CoverBaseline);
			Row->SetBoolField(TEXT("active"), PC && PC->HasGameplayBaseline());
			const auto* Menu = World ? World->GetAuthGameMode<AEIMenuGameMode>() : nullptr;
			Row->SetBoolField(TEXT("menu"), Menu != nullptr);
			Row->SetBoolField(TEXT("menu_free"), Menu && Menu->MenuFree());
			// CL-160: the world this seat sees, and whether the session still waits for a guest.
			Row->SetBoolField(TEXT("world_paused"), World && World->IsPaused());
			const auto* HoldSession = World ? UEICoopSessionSubsystem::Get(World) : nullptr;
			Row->SetBoolField(TEXT("holding_world"), HoldSession && HoldSession->HoldingWorld());
			// CL-141: the guest's early map builds, and how many began under its cover.
			Row->SetNumberField(TEXT("zone_ahead_built"), EICoopZoneAhead::Counts().Built);
			Row->SetNumberField(TEXT("zone_ahead_covered"), EICoopZoneAhead::Counts().Covered);
			D.Report->SetObjectField(TEXT("cover_") + Rest, Row);
		}
	}
	else if (Cmd == TEXT("coverchurn") && Mode)
	{
		auto* Session = UEICoopSessionSubsystem::Get(World);
		AEIUnit* Subject = nullptr;
		for (AEIUnit* Unit : Mode->Units)
		{
			if (Unit && !Unit->bPlayerUnit && Unit->IsAlive() && Session && Session->EntityOf(Unit) > 0)
			{
				Subject = Unit;
				break;
			}
		}
		if (!Subject) Result = TEXT("no registered non-player unit");
		else
		{
			Record(D, TEXT("cover_removed_entity"), Session->EntityOf(Subject));
			Mode->RemoveUnit(Subject);
		}
	}
	else return false;
	return true;
}

bool RunInteractionProbe(FCoopMenuDriverState& D,UWorld* World,AEIPlayGameMode* Mode,
    AEICoopSessionPlayerController* PC,const FString& Cmd,const FString& Rest,FString& Result)
{
    if(Cmd==TEXT("interactionprobe") && PC) {
        if(Rest==TEXT("start")) {
            const int64 Own=OwnHeroEntity(PC);
            if(!Own || !PC->SelectHUD(Own))Result=TEXT("interaction actor unavailable");
            else PC->SetGuestDirectMode(2);
        } else if(Rest==TEXT("down") || Rest==TEXT("up")) {
            const auto Keys=AEIPlayerController::OptionKeysNow(TEXT("direct_interact"));
            if(Keys.IsEmpty())Result=TEXT("interact has no key");
            else PC->InputKey(FInputKeyEventArgs::CreateSimulated(Keys[0],Rest==TEXT("down")?IE_Pressed:IE_Released,Rest==TEXT("down")?1:0));
        } else if(Rest==TEXT("read")) {
            const auto Pick=PC->FieldDirectInteractionTarget(true);
            int32 W=0,H=0;PC->GetViewportSize(W,H);
            Record(D,TEXT("interaction_target"),double(Pick.Unit));
            Record(D,TEXT("interaction_crosshair"),double(PC->HUDUnitAt(W*.5f,H*.5f,int64(PC->FieldDirectLeader()))));  // CL-460
            Record(D,TEXT("interaction_inputs"),PC->FieldDirectInteracts);
            if(const auto* HUD=Cast<AEIHUD>(PC->GetHUD())) {
                HUD->ControlGuideFields(*D.Report);
                D.Report->SetStringField(TEXT("interaction_hint"),HUD->InteractionHintText);
                D.Report->SetStringField(TEXT("reticle_status"),HUD->ReticleStatus);
            }
            const auto* View=Pick.Unit?PC->HUDView(Pick.Unit):nullptr;
            D.Report->SetBoolField(TEXT("interaction_loot_candidate"),View && !View->alive && (View->targetTraits&ei::unitview::trait(ei::unitview::TargetTrait::Lootable)));
            if(!View)Result=TEXT("no nearby interaction candidate");
        } else Result=TEXT("unknown interaction probe");
    }
    else if(Cmd==TEXT("producerpause") && Mode) {
        auto* Host=Cast<AEIPlayerController>(World->GetFirstPlayerController());
        if(!Host)Result=TEXT("host controller unavailable");
        else {Host->SetClockSector(0);if(!Host->IsPaused())Result=TEXT("pause refused");}
    }
    else if(Cmd==TEXT("interactionreport") && Mode) {
        const auto* Session=UEICoopSessionSubsystem::Get(World);
        const auto Guests=Session?Session->GuestHeroes():TArray<AEIUnit*>();
        const auto* AI=Guests.IsEmpty()?nullptr:Cast<AEIUnitAI>(Guests[0]->GetController());
        Record(D,TEXT("interaction_authority_loot_orders"),AI?AI->LootOrders:-1);
        Record(D,TEXT("interaction_authority_loots_taken"),AI?AI->LootsTaken:-1);
    }
    else return false;
    return true;
}
}  // namespace EICoopMenuDriver
