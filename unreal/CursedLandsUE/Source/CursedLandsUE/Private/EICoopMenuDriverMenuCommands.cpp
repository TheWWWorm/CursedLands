// Co-op menu driver: Do's menu, report, order, panel and spell commands.
#include "EICoopMenuDriver.h"
#include "EIParticles.h"
#include "EIShaderWarmup.h"
#include "EICameraPawn.h"
#include "EIUnrealConvert.h"
#include "AudioDevice.h"
#include "EICoopMenuDriverInternal.h"
#include "EIMods.h"

namespace EICoopMenuDriver
{
// Do's commands, part 1: menu screens, typing and keys, the chat line, enemy health bars and map marks.
bool RunMenuInputCommands(FCoopMenuDriverState& D, UEICoopFrontend* Fe, const FString& Line, UGameInstance* Instance, UWorld* World,
	TSharedPtr<SEINetworkPanel>& Screen, TSharedPtr<SEICoopOverlay>& Overlay, FString& Cmd, FString& Rest,
	AEICoopSessionPlayerController* PC, AEIPlayGameMode* Mode, FString& Result)
{
	if (Cmd == TEXT("click")) {if (!Screen.IsValid() || !Screen->PressTarget(Rest)) Result = TEXT("missing");}
	else if (Cmd == TEXT("board"))
	{
		auto* Menu = World ? Cast<AEIMenuGameMode>(World->GetAuthGameMode()) : nullptr;
		if (!Menu || !Menu->ClickBoard(Rest)) Result = TEXT("missing");
	}
	else if (Cmd == TEXT("crashok"))
	{
		// OK on the previous session's crash box, which comes before the 3D menu (AUD-f02c148).
		auto* Menu = World ? Cast<AEIMenuGameMode>(World->GetAuthGameMode()) : nullptr;
		if (!Menu || !Menu->DriverCloseCrashBox()) Result = TEXT("missing");
	}
	else if (Cmd == TEXT("optionsgroup"))
	{
		// The Options screen at a page ("optionsgroup 11": System), for its screenshot in each language.
		auto* Menu = World ? Cast<AEIMenuGameMode>(World->GetAuthGameMode()) : nullptr;
		if (!Menu || !Rest.IsNumeric() || !Menu->DriverOptionsPage(FCString::Atoi(*Rest)).IsValid()) Result = TEXT("missing");
	}
	else if (Cmd == TEXT("optionsaccept"))
	{
		// "optionsaccept q_shadows 3": the row's page, the value, the check mark (CL-545: the video memory question).
		auto* Menu = World ? Cast<AEIMenuGameMode>(World->GetAuthGameMode()) : nullptr;
		FString Name, Value;
		const ei::options::Option* Row = Rest.Split(TEXT(" "), &Name, &Value) ? ei::options::find(TCHAR_TO_UTF8(*Name)) : nullptr;
		const TSharedPtr<SEIOptions> Panel = Menu && Row ? Menu->DriverOptionsPage(Row->group) : nullptr;
		if (!Panel.IsValid() || !Value.IsNumeric()) Result = TEXT("missing");
		else
		{
			Panel->SetValue(Name, FCString::Atoi(*Value));
			Panel->Accept();
		}
	}
	else if (Cmd == TEXT("netpage"))
	{
		// The Multiplayer screen at a page whatever it remembered ("netpage join_coop" / "host_coop").
		if (!Screen.IsValid() || (Rest != TEXT("join_coop") && Rest != TEXT("host_coop"))) Result = TEXT("missing");
		else Screen->ShowPage(Rest == TEXT("join_coop") ? ei::netmenu::Page::JoinCoop : ei::netmenu::Page::HostCoop);
	}
	else if (Cmd == TEXT("clicklan"))
	{
		// The first game the LAN list heard, whichever address answered first.
		const auto Games = Fe->Lan() ? Fe->Lan()->Games() : TArray<ei::netmenu::Game>();
		if (Games.IsEmpty() || !Screen.IsValid() || !Screen->PressTarget(FString(TEXT("lan:")) + UTF8_TO_TCHAR(Games[0].address.c_str()))) Result = TEXT("missing");
		else D.Report->SetStringField(TEXT("lan_address"), UTF8_TO_TCHAR(Games[0].address.c_str()));
	}
	else if (Cmd == TEXT("type")) {if (Screen.IsValid()) Screen->TypeText(Rest);}
	else if (Cmd == TEXT("clear")) {if (Screen.IsValid()) {for (int32 I = 0; I < 300; ++I) Screen->PressKey(EKeys::BackSpace);}}
	else if (Cmd == TEXT("key")) {if (Screen.IsValid()) Screen->PressKey(FKey(*Rest));}
	else if (Cmd == TEXT("shot")) FScreenshotRequest::RequestScreenshot(D.ShotBase + TEXT("-") + Rest + TEXT(".png"), true, false);
	else if (Cmd == TEXT("authoredtutorial") && Mode)
	{
		// The original Zone 1 movement lesson, through the same VM builtin and guest broadcast.
		auto* Script = UEIScriptSubsystem::Get(Mode);
		double Ignored = 0.0;
		FString Error;
		const bool bEmitted = Script && Script->RecordedEval(TEXT("SendStringEvent(0, \"tutorial zt1\")"), false, Ignored, Error);
		D.Report->SetBoolField(TEXT("authored_tutorial_emitted"), bEmitted);
		if (!bEmitted)
		{
			Result = Error.IsEmpty() ? TEXT("tutorial script unavailable") : Error;
		}
	}
	else if (Cmd == TEXT("tutorialclick") && PC)
	{
		const auto* Hud = Cast<AEIHUD>(PC->GetHUD());
		const FBox2D* Box = !Hud ? nullptr : Rest == TEXT("book") ? &Hud->TutorialBook
			: Rest == TEXT("guide") ? &Hud->TutorialGuideButton : Rest == TEXT("close") ? &Hud->TutorialClose : nullptr;
		if (Box && Box->bIsValid) SlateClick(Instance, Box->GetCenter());
		else Result = TEXT("tutorial control unavailable");
	}
	else if (Cmd == TEXT("say"))
	{
		if (!Overlay.IsValid()) Result = TEXT("no overlay");
		else {Overlay->OpenChat();Overlay->TypeText(Rest);Overlay->Submit();}
	}
	else if (Cmd == TEXT("shaman_stage") && Mode)
	{
		if (!StageSupportCast(D, *Mode)) Result = TEXT("shaman staging failed");
	}
	else if ((Cmd == TEXT("shaman_report") || Cmd == TEXT("shaman_alert")) && Mode)
	{
		auto* Unit = D.Shaman.Get();
		auto* Ally = D.SupportAlly.Get();
		auto* AI = Unit ? Cast<AEIUnitAI>(Unit->GetController()) : nullptr;
		auto* Threat = AEIPlayGameMode::MainHero(Mode);
		if (!AI || !Ally || !Threat) Result = TEXT("missing participant");
		else if (Cmd == TEXT("shaman_alert"))
		{
			Mode->Map->SetRelation(Unit->Side, Threat->Side, 2);
			AI->NoticeThreat(Threat);
		}
		else
		{
			Record(D, Rest + TEXT("_orders"), AI->AiCalmCasts - D.CalmBefore);
			Record(D, Rest + TEXT("_started"), AI->CastsStarted - D.SpellsBefore);
			Record(D, Rest + TEXT("_distance"), FVector::Dist2D(Unit->LogicLocation(), Ally->LogicLocation()));
			Record(D, Rest + TEXT("_speed"), Unit->GetVelocity().Size2D());
			Record(D, Rest + TEXT("_relation"), Unit->RelationToSide(Ally->Side));
			D.Report->SetBoolField(Rest + TEXT("_distinct"), Unit->Side != Ally->Side);
			D.Report->SetBoolField(Rest + TEXT("_enemy"), AI->HasNoticedHostile());
			D.Report->SetBoolField(Rest + TEXT("_approach"), AI->CastPhaseNow() == 0 && AI->ActTarget() == Ally);
			D.Report->SetBoolField(Rest + TEXT("_running"), Unit->bRunning);
			D.Report->SetBoolField(Rest + TEXT("_strength"), Ally->Buffs.count("strength") != 0);
			D.Report->SetStringField(Rest + TEXT("_clip"), Unit->Figure->CurrentClip());
		}
	}
	else if (Cmd == TEXT("lethal_stage") && Mode)
	{
		if (!Overlay.IsValid() || !StageLethalParty(D, *Mode)) Result = TEXT("no combat group");
		else
		{
			const auto& Ids = D.LethalIds;
			Overlay->OpenChat();
			Overlay->TypeText(FString::Printf(TEXT("combat group %lld %lld %lld"), Ids[0], Ids[1], Ids[2]));
			Overlay->Submit();
		}
	}
	else if (Cmd == TEXT("lethal_watch") && PC)
	{
		if (!ReadActorTrio(D.Chats, TEXT("Hostess: combat group "), D.LethalIds)) Result = TEXT("no combat ids");
	}
	else if (Cmd == TEXT("lethal_report"))
	{
		if (!RecordLethalParty(D, World, PC, Rest)) Result = TEXT("missing participant");
	}
	else if ((Cmd == TEXT("lethal_hit") || Cmd == TEXT("lethal_rise")) && Mode)
	{
		auto* Session = UEICoopSessionSubsystem::Get(World);
		const int32 Which = Rest == TEXT("host") ? 0 : Rest == TEXT("guest") ? 1 : Rest == TEXT("orc") ? 2 : -1;
		auto* Target = Session && D.LethalIds.IsValidIndex(Which)
			? Cast<AEIUnit>(Session->GameplaySubject(D.LethalIds[Which])) : nullptr;
		if (!Target) Result = TEXT("missing target");
		else if (Cmd == TEXT("lethal_rise")) Target->Rise(Target->Stats.MaxHP);
		else Target->TakeDamage(Target->Stats.MaxHP * 1.5f, FDamageEvent(), nullptr, nullptr);
	}
	else if (Cmd == TEXT("enemybarseed") && Mode)
	{
		auto* Local = Instance->GetFirstLocalPlayerController(World);
		auto* Camera = Local ? Cast<AEICameraPawn>(Local->GetPawn()) : nullptr;
		if (!Camera || !Overlay.IsValid() || !StageEnemyBarPair(D.EnemyBars, *Mode, *Camera))
		{
			Result = TEXT("enemy bar fixture unavailable");
		}
		else
		{
			const auto& Ids = D.EnemyBars.Ids;
			D.Report->SetBoolField(TEXT("enemy_bar_fixture"), true);
			Overlay->OpenChat();
			Overlay->TypeText(FString::Printf(TEXT("bar actors %lld %lld %lld"), Ids[0], Ids[1], Ids[2]));
			Overlay->Submit();
		}
	}
	else if (Cmd == TEXT("enemybarwatch") && PC)
	{
		const bool bReady = ReadActorTrio(D.Chats, TEXT("Hostess: bar actors "), D.EnemyBars.Ids);
		D.Report->SetBoolField(TEXT("enemy_bar_fixture"), bReady && !World->GetAuthGameMode());
		if (!bReady) Result = TEXT("enemy bar entity receipt unavailable");
	}
	else if (Cmd == TEXT("enemybarfocus") && PC)
	{
		const auto& Ids = D.EnemyBars.Ids;
		auto* Camera = PC->HUDCameraPawn();
		const auto* Left = Ids.Num() == 3 ? PC->HUDSubject(Ids[0]) : nullptr;
		const auto* Right = Ids.Num() == 3 ? PC->HUDSubject(Ids[2]) : nullptr;
		if (!Camera || !Left || !Right) Result = TEXT("enemy bar camera unavailable");
		else FocusEnemyBarPair(*Camera, *Left, *Right);
	}
	else if (Cmd == TEXT("enemybarmode"))
	{
		const int32 Choice = FCString::Atoi(*Rest);
		if (!EIOptions::Set("enemy_hp_bars", Choice) || EIOptions::Get("enemy_hp_bars") != Choice)
			Result = TEXT("enemy bar setting unavailable");
	}
	else if (Cmd == TEXT("enemybarhide") && Mode && D.EnemyBars.HostActors.Num() == 3)
	{
		if (auto* Hurt = D.EnemyBars.HostActors[0].Get()) Hurt->SetScriptHidden(true);
		else Result = TEXT("hurt enemy unavailable");
	}
	else if (Cmd == TEXT("enemybarrecord"))
	{
		auto* Local = Instance->GetFirstLocalPlayerController(World);
		const auto* HostPC = Cast<AEIPlayerController>(Local);
		const auto* Hud = Local ? Cast<AEIHUD>(Local->GetHUD()) : nullptr;
		const auto& S = D.EnemyBars;
		if (!Hud || S.Ids.Num() != 3 || (!PC && S.HostActors.Num() != 3))
		{
			Result = TEXT("enemy bar report unavailable");
		}
		else
		{
			auto Row = MakeShared<FJsonObject>();
			Hud->EnemyBarFields(*Row);
			const auto* Field = Cast<AEICampaignViewController>(Local);
			Row->SetBoolField(TEXT("tactical"), Field && !Field->FieldDirectView());
			Row->SetNumberField(TEXT("drawn"), Hud->OverheadBarsDrawn);
			if (HostPC && S.HostAI.IsValid() && S.EngagedEnemyAI.IsValid() && S.GuestHero.IsValid())
			{
				const auto* Full = S.HostActors[1].Get();
				Row->SetBoolField(TEXT("authority_engaged"), S.HostAI->UICombatTarget() == Full && S.EngagedEnemyAI->UICombatTarget() == S.GuestHero.Get());
			}
			TArray<TSharedPtr<FJsonValue>> Units;
			for (int32 I = 0; I < S.Ids.Num(); ++I)
			{
				const int64 Id = S.Ids[I];
				const AActor* Subject = PC ? PC->HUDSubject(Id) : static_cast<AActor*>(S.HostActors[I].Get());
				auto Unit = MakeShared<FJsonObject>();
				Unit->SetStringField(TEXT("entity"), LexToString(Id));
				Unit->SetBoolField(TEXT("visible"), Subject && !Subject->IsHidden());
				if (const auto* View = PC ? PC->HUDView(Id) : nullptr)
				{
					Unit->SetBoolField(TEXT("view_visible"), View->visible);
					Unit->SetBoolField(TEXT("alive"), View->alive);
					Unit->SetBoolField(TEXT("party"), View->party);
					Unit->SetNumberField(TEXT("health"), View->health);
					Unit->SetNumberField(TEXT("max_health"), View->maxHealth);
				}
				const auto* Native = Cast<AEIUnit>(Subject);
				const auto* Replica = Cast<AEICoopReplica>(Subject);
				const auto* Figure = Native ? Native->Figure.Get() : Replica ? Replica->Figure.Get() : nullptr;
				if (S.GroundHeights.IsValidIndex(I))
					Unit->SetNumberField(TEXT("ground_z"), S.GroundHeights[I]);
				if (Figure)
				{
					const FBox Model = EnemyBarModelBounds(*Figure);
					const FVector Feet = Native ? Native->FeetLocation() : Replica->GetActorLocation();
					Unit->SetStringField(TEXT("figure"), Figure->Template());
					Unit->SetNumberField(TEXT("feet_z"), Feet.Z);
					if (Model.IsValid)
					{
						Unit->SetNumberField(TEXT("figure_bottom_z"), Model.Min.Z);
						Unit->SetNumberField(TEXT("figure_top_z"), Model.Max.Z);
					}
				}
				Unit->SetBoolField(TEXT("painted"), Subject && Hud->EnemyBarPaintFor(Subject, *Unit));
				Units.Add(MakeShared<FJsonValueObject>(Unit));
			}
			Row->SetArrayField(TEXT("units"), Units);
			D.Report->SetObjectField(TEXT("enemy_bars_") + Rest, Row);
		}
	}
	else if (Cmd == TEXT("players")) {if (Overlay.IsValid()) {if (Rest == TEXT("open")) Overlay->OpenPlayers();else Overlay->ClosePlayers();}}
	else if (Cmd == TEXT("playersplate"))
	{
		// CL-221: a left press on the player list plate as Slate gets it; reports whether the list opened, then
		// closes it again. Rest names the stage.
		const FVector2D At = Overlay.IsValid() ? Overlay->PlayersPlateCenter() : FVector2D::ZeroVector;
		D.Report->SetBoolField(Rest + TEXT("_plate_drawn"), !At.IsZero());
		if (At.IsZero() || Overlay->PlayersOpen()) Result = TEXT("no plate");
		else
		{
			SlateClick(Instance, At - WindowOrigin(Instance));
			const APlayerController* Seat = Instance->GetFirstLocalPlayerController();
			D.Report->SetBoolField(Rest + TEXT("_pointer_shown"), Seat && Seat->ShouldShowMouseCursor());
			D.Report->SetBoolField(Rest + TEXT("_players_open"), Overlay->PlayersOpen());
			Overlay->ClosePlayers();
		}
	}
	else if (Cmd == TEXT("overlay")) {if (!Overlay.IsValid() || !Overlay->PressTarget(Rest)) Result = TEXT("missing");}
	else if (Cmd == TEXT("hostmods"))
	{
		// GH-307: the offer of the host's mod setup after a refusal (its text, "" without one); "yes" or "no" answers
		// it. Taking the setup restarts the game: the run ends there with what it recorded (-EIModNoRelaunch keeps a
		// second process from starting).
		const TSharedPtr<SEIMessageBox> Box = Fe->HostModsBox();
		const bool bUp = Box.IsValid() && Box->IsUp();
		D.Report->SetStringField(TEXT("host_mods_offer"), bUp ? Box->Message : FString());
		if (!Rest.IsEmpty() && !bUp) Result = TEXT("no offer");
		else if (!Rest.IsEmpty())
		{
			Box->Answer(Rest == TEXT("yes"));
			D.Report->SetStringField(TEXT("host_mods_status"), Fe->Status);
			D.Report->SetBoolField(TEXT("host_mods_restart"), EIMods::RestartRequested());
			if (EIMods::RestartRequested()) Finish(D, TEXT("PASS"));
		}
	}
	else if (Cmd == TEXT("mark"))
	{
		if (const AActor* Hero = OwnHero(Instance, World)) D.Marks.Add(TEXT("move"), Hero->GetActorLocation());
		else Result = TEXT("no hero");
	}
	else return false;
	return true;
}

// Do's commands, part 2: the state report, move and attack orders, the projectile pair and travel.
bool RunReportOrderCommands(FCoopMenuDriverState& D, UEICoopFrontend* Fe, const FString& Line, UGameInstance* Instance, UWorld* World,
	TSharedPtr<SEINetworkPanel>& Screen, TSharedPtr<SEICoopOverlay>& Overlay, FString& Cmd, FString& Rest,
	AEICoopSessionPlayerController* PC, AEIPlayGameMode* Mode, FString& Result)
{
	if (Cmd == TEXT("report"))
	{
		// A value worth keeping, under the name given.
		const AActor* Hero = OwnHero(Instance, World);
		if (Rest.StartsWith(TEXT("objects:"))) EIObjectCounts::Record(*D.Report, Rest.Mid(8));
		else if (Rest == TEXT("moved_m") && Hero && D.Marks.Contains(TEXT("move"))) Record(D, Rest, FVector::Dist2D(Hero->GetActorLocation(), D.Marks[TEXT("move")]) / 100.0);
		else if (Rest.StartsWith(TEXT("volume:")))
		{
			const FAudioDeviceHandle Device = GEngine ? GEngine->GetMainAudioDevice() : FAudioDeviceHandle();
			Record(D, Rest + TEXT("_primary"), Device ? Device->GetPrimaryVolume() : -1.0);
			Record(D, Rest + TEXT("_setting"), EIOptions::Get("volume_master"));
		}
		else if (Rest.StartsWith(TEXT("warmup:")))
		{
			// The shader warmup's counters (AUD-993fe55: the material preload before the cover), as NAME_FIELD.
			FJsonObject Fields;
			EIShaderWarmup::Fields(Fields);
			const FString Name = Rest.Mid(7);
			for (const TCHAR* Key : {TEXT("warmup_preload_ms"), TEXT("warmup_preloaded"), TEXT("warmup_startup_ms"), TEXT("warmup_worlds")})
				Record(D, Name + TEXT("_") + Key, Fields.GetNumberField(Key));
		}
		else if (Rest == TEXT("framewatch"))
		{
			// The longest frame from here on (a screen's open hitch, WPT-6eeceb0), as "report longest:NAME" reads it.
			D.bFrameWatch = true;
			D.FrameWatchLast = FPlatformTime::Seconds();
			D.FrameWatchLongest = 0.0;
			D.FrameWatchFrames = 0;
		}
		else if (Rest.StartsWith(TEXT("longest:")))
		{
			const FString Name = Rest.Mid(8);
			Record(D, Name + TEXT("_longest_ms"), D.bFrameWatch ? D.FrameWatchLongest * 1000.0 : -1.0);
			Record(D, Name + TEXT("_frames"), D.FrameWatchFrames);
		}
		else if (Rest == TEXT("firelook") && World)
		{
			// GitHub #327: this seat's camera over the map's first fire, so a shot shows it.
			const AEIParticles* Fx = AEIParticles::Find(World);
			const APlayerController* Local = World->GetFirstPlayerController();
			auto* Camera = Local ? Cast<AEICameraPawn>(Local->GetViewTarget()) : nullptr;
			ei::Vec3 First{};
			if (!Fx || !Camera || Fx->FireEffects(nullptr, &First) == 0) Result = TEXT("no fire or camera");
			else
			{
				Camera->Follow(nullptr);
				Camera->Focus(EIUnreal::ToUnreal(First));
			}
		}
		else if (Rest.StartsWith(TEXT("fires:")) && World)
		{
			// GitHub #327: the map's fires as drawn now (a paused load showed them put out): fire effects, their
			// particles, the instances the last draw showed, and whether the world is paused.
			const FString Name = Rest.Mid(6);
			const AEIParticles* Fx = AEIParticles::Find(World);
			int32 Particles = 0;
			if (Fx) Fx->ForEachOrderMarkParticle(0x2001, [&Particles](const ei::Vec3&) { ++Particles; });
			Record(D, Name + TEXT("_fires"), Fx ? Fx->FireEffects(nullptr, nullptr) : -1);
			Record(D, Name + TEXT("_fire_particles"), Particles);
			Record(D, Name + TEXT("_drawn"), Fx ? Fx->DrawnParticles : -1);
			Record(D, Name + TEXT("_paused"), World->IsPaused() ? 1 : 0);
		}
		else if (Rest == TEXT("players")) Record(D, Rest, Fe->Players().Num());
		else if (Rest == TEXT("status")) D.Report->SetStringField(Rest, Fe->Status);
		else if (Rest == TEXT("page_status")) D.Report->SetStringField(Rest, Screen.IsValid() ? Screen->StatusLine() : FString());
		else if (Rest == TEXT("frontend_status")) D.Report->SetStringField(Rest, Fe->Status);  // "status" is the run's own result
		else if (Rest == TEXT("address")) D.Report->SetStringField(Rest, Fe->Address);
		else if (Rest == TEXT("upnp")) D.Report->SetStringField(Rest, Fe->UpnpText);
		else if (Rest == TEXT("hostport")) Record(D, Rest, Fe->HostPort);
		else if (Rest == TEXT("mounted_mods"))
		{
			const auto& Mounted = EIMods::Current();
			TArray<TSharedPtr<FJsonValue>> Packages;
			for (const auto& Key : Mounted.order) Packages.Add(MakeShared<FJsonValueString>(EIMods::ToF(Key)));
			D.Report->SetArrayField(Rest, Packages);
			const auto Textures = Mounted.overrides.find("textures.res");
			Record(D, TEXT("mounted_textures"), Textures == Mounted.overrides.end() ? 0 : int32(Textures->second.size()));
		}
		else if (Rest == TEXT("scale") && Mode)
		{
			for (const AEIUnit* U : Mode->Units)
				if (U && !U->bPlayerUnit && U->IsAlive())
				{
					Record(D, TEXT("monster_health_mul"), U->CoopHealthMul);
					Record(D, TEXT("monster_damage_mul"), U->CoopDamageMul);
					break;
				}
		}
		else if (Rest == TEXT("guest_xp") && World)
		{
			auto* Session = UEICoopSessionSubsystem::Get(World);
			const TArray<AEIUnit*> Guests = Session ? Session->GuestHeroes() : TArray<AEIUnit*>();
			Record(D, TEXT("guest_xp"), Guests.IsEmpty() ? -1.0 : Guests[0]->TotalExperience);
		}
		else if (Rest == TEXT("hero") && Mode)
		{
			const AEIUnit* Main = AEIPlayGameMode::MainHero(Mode);
			Record(D, TEXT("hero_hp"), Main ? Main->HP : -1.0);
			Record(D, TEXT("hero_max_hp"), Main ? Main->Stats.MaxHP : -1.0);
			auto* Session = UEICoopSessionSubsystem::Get(World);
			const TArray<AEIUnit*> Guests = Session ? Session->GuestHeroes() : TArray<AEIUnit*>();
			Record(D, TEXT("guest_hp"), Guests.IsEmpty() ? -1.0 : Guests[0]->HP);
			if (!Guests.IsEmpty()) D.Report->SetStringField(TEXT("guest_at"), Guests[0]->GetActorLocation().ToCompactString());
			if (Main) D.Report->SetStringField(TEXT("hero_at"), Main->GetActorLocation().ToCompactString());
		}
		else if (Rest == TEXT("hostview") && World)
		{
			// What the host's screen is built from.
			const APlayerController* First = World->GetFirstPlayerController();
			const APlayerController* Local = Instance->GetFirstLocalPlayerController(World);
			D.Report->SetStringField(TEXT("first_controller"), First ? First->GetClass()->GetName() : TEXT("none"));
			D.Report->SetStringField(TEXT("local_controller"), Local ? Local->GetClass()->GetName() : TEXT("none"));
			D.Report->SetStringField(TEXT("local_pawn"), Local && Local->GetPawn() ? Local->GetPawn()->GetClass()->GetName() : TEXT("none"));
			D.Report->SetStringField(TEXT("view_target"), Local && Local->GetViewTarget() ? Local->GetViewTarget()->GetClass()->GetName() : TEXT("none"));
			if (Local && Local->GetPawn()) D.Report->SetStringField(TEXT("pawn_at"), Local->GetPawn()->GetActorLocation().ToCompactString());
			if (Mode) Record(D, TEXT("mode_party"), Mode->Party.Num());
			if (const auto* Hud = Local ? Cast<AEIHUD>(Local->GetHUD()) : nullptr) Record(D, TEXT("hud_faces"), Hud->FacesDrawn);
		}
		else if (Rest == TEXT("names") && Overlay.IsValid()) Record(D, Rest, Overlay->NamesDrawn());
		else if (Rest.StartsWith(TEXT("hero_tag "))) D.WatchedTagPose = Rest.Mid(9);
		else if (Rest == TEXT("grid") && World) Record(D, Rest, UEIGridNav::Get(World) && UEIGridNav::Get(World)->Applies() ? 1 : 0);
		else if (Rest == TEXT("units") && Mode) Record(D, Rest, Mode->Units.Num());
		else if (Rest == TEXT("replicas") && PC) Record(D, Rest, PC->HUDSubjects().Num());
		else if (Rest.StartsWith(TEXT("chess-commander:")))
		{
			if (const auto* Chess = UEIArenaOnline::Get(World))
			{
				auto Row = MakeShared<FJsonObject>();
				Row->SetNumberField(TEXT("mode"), Chess->ArenaMode);
				Row->SetStringField(TEXT("selected"), Chess->Commander);
				if (const auto* Member = Chess->Members().Find(Chess->Seat()))
					Row->SetStringField(TEXT("seat"), UTF8_TO_TCHAR(Member->commander.c_str()));
				if (const auto* Board = Cast<AEIArenaGameMode>(Mode); Board && Board->OnlineSession() && Board->Run())
					Row->SetStringField(TEXT("board"), UTF8_TO_TCHAR(Board->Run()->commander.c_str()));
				D.Report->SetObjectField(Rest, Row);
			}
		}
		else if (Rest == TEXT("guide-follow") && PC)
		{
			if (const auto* Hud = Cast<AEIHUD>(PC->GetHUD()))
			{
				Hud->ControlGuideFields(*D.Report);
				Record(D, TEXT("guide_followed_portrait"), double(PC->HUDSelection().followed()));
				Record(D, TEXT("guide_portrait_double_clicks"), Hud->FaceFollows);
			}
		}
        else if (Rest == TEXT("ground") && World)
        {
            int32 Steps=0,Prints=0,Visible=0,Snow=0;
            for(TActorIterator<AEIGroundMarks> It(World);It;++It)
            {
                Steps+=It->Steps;Prints+=It->Footprints;
                Visible+=It->VisibleSurfaceMarkCount();Snow+=It->SnowStamps;
            }
            Record(D,TEXT("ground_steps"),Steps);Record(D,TEXT("ground_prints"),Prints);
            Record(D,TEXT("ground_visible"),Visible);Record(D,TEXT("ground_snow"),Snow);
        }
		else if (Rest == TEXT("zone")) D.Report->SetStringField(Rest, Mode ? Mode->CurrentZone : Fe->CurrentGuestZone());
		else if (Rest == TEXT("guest_hp") && World)
		{
			if (auto* Session = UEICoopSessionSubsystem::Get(World); Session && !Session->GuestHeroes().IsEmpty()) Record(D, Rest, Session->GuestHeroes()[0]->HP);
		}
		else Result = TEXT("no value");
	}
	else if (Cmd == TEXT("move"))
	{
		// East, then Rest metres: the HUD's own move dispatch on a guest; the
		// session's command facade on the host (the same order path).
		const float Metres = FCString::Atof(*Rest);
		if (PC && PC->HasGameplayBaseline())
		{
			const int64 Self = OwnHeroEntity(PC);
			const AActor* Hero = PC->HUDSubject(Self);
			if (!Hero) Result = TEXT("no hero");
			else
			{
				// What a click on the ground ends in: the HUD's checked request.
				PC->SelectHUD(Self);
				const FVector Goal = Hero->GetActorLocation() + FVector(Metres * 100, 0, 0);
				ei::coop::Command Command;
				Command.action = ei::coop::Action::Move;
				Command.actor = uint64(Self);
				Command.x = Goal.X / 100;
				Command.y = -Goal.Y / 100;
				Command.run = true;
				if (!PC->SubmitHUD(Command)) Result = TEXT("refused");
			}
		}
		else if (Mode)
		{
			AEIUnit* Hero = AEIPlayGameMode::MainHero(Mode);
			if (auto* AI = Hero ? Cast<AEIUnitAI>(Hero->GetController()) : nullptr) AI->OrderMove(Hero->GetActorLocation() + FVector(Metres * 100, 0, 0), true);
			else Result = TEXT("no hero");
		}
	}
	else if (Cmd == TEXT("attack"))
	{
		// The guest's HUD attacks the nearest hostile it can see: a unit in the fog takes no order (CL-235).
		if (PC && PC->HasGameplayBaseline())
		{
			const int64 Self = OwnHeroEntity(PC);
			PC->SelectHUD(Self);
			const int64 Best = NearestProbeUnit(PC, ENearProbe::Foe).Entity;
			D.Target = Best;
			ei::coop::Command Command;
			Command.action = ei::coop::Action::Attack;
			Command.actor = uint64(Self);
			Command.target = uint64(Best);
			Command.aim = -1;
			Command.run = true;
			if (!Best || !PC->SubmitHUD(Command)) Result = TEXT("refused");
			Record(D, TEXT("attack_target"), double(Best));
		}
	}
	else if (Cmd == TEXT("projectilestage") && Mode)
	{
		if (!StageProjectile(D.Projectile, *Mode, Rest)) Result = TEXT("projectile fixture unavailable");
	}
	else if (Cmd == TEXT("projectilewatch") && PC)
	{
		D.Projectile = {};
		D.Projectile.Stage = Rest;
		D.Projectile.Target = ProjectileTarget(*PC, Rest);
		D.Projectile.Launches = AEIMissile::Launched;
		D.Projectile.Arrivals = AEIMissile::Arrived;
		const auto* Target = PC->HUDView(D.Projectile.Target);
		if (!Target) Result = TEXT("projectile victim not replicated");
		else if (auto* Camera = PC->HUDCameraPawn())
		{
			Camera->Focus(FVector(Target->feet[0] - ProjectileDistance * 0.5f, Target->feet[1], Target->feet[2]));
			Camera->SetDistance(3400.0f);
		}
	}
    else if (Cmd == TEXT("meleetaprecovery") && Mode)
    {
        auto* Shooter = D.Projectile.Shooter.Get();
        if (!Shooter) Result = TEXT("melee shooter unavailable");
        else Shooter->HoldActionAtLeast(4.0f);
    }
	else if (Cmd == TEXT("projectilehost") && Mode)
	{
		auto* Shooter = D.Projectile.Shooter.Get();
		auto* AI = Shooter ? Cast<AEIUnitAI>(Shooter->GetController()) : nullptr;
		if (!AI || !D.Projectile.Victim.IsValid()) Result = TEXT("projectile fixture unavailable");
		else if (!D.Projectile.IsDirect()) AI->OrderAttack(D.Projectile.Victim.Get());
		else if (!AI->DirectAttack(FVector::ForwardVector, -1)) Result = TEXT("direct strike refused");
	}
	else if (Cmd == TEXT("projectileguest") && PC)
	{
		const int64 Own = OwnHeroEntity(PC);
		if (!Own || !PC->SelectHUD(Own)) Result = TEXT("projectile shooter unavailable");
		else if (Rest == TEXT("aim")) PC->SeatPadView(3);
		else if (Rest == TEXT("tactical")) PC->SeatPadView(1);
        else if(Rest==TEXT("align") || Rest==TEXT("turnaway") || Rest==TEXT("checkaim") || Rest==TEXT("checkaway"))
        {
            EIUnitView::Presentation Target;
            if(!EIUnitView::ReadPresentation(PC->HUDSubject(D.Projectile.Target),Target))Result=TEXT("projectile aim target unavailable");
            else
            {
                FVector Eye;FRotator Look;PC->GetPlayerViewPoint(Eye,Look);
                if(Rest==TEXT("checkaim") || Rest==TEXT("checkaway"))
                {
                    const FVector End=Eye+Look.Vector()*6000;
                    float Fraction=EIDirectAim::SceneFraction(World,PC->HUDSubject(Own),Eye,End);
                    const bool Aligned=EIDirectAim::ShownBody(World,PC->HUDSubject(Own),Eye,End,Fraction)==Target.Actor;
                    D.Report->SetBoolField(TEXT("direct_fixture_camera_on_target"),Aligned);
                    if (Aligned != (Rest == TEXT("checkaim"))) Result = TEXT("camera ray did not reach the requested direction");
                }
                else
                {
                    // Aim the fixture through ordinary mouse input. A flat strike
                    // used to hit despite its default -7 degree camera missing.
                    FRotator Wanted=(Target.Centre()-Eye).Rotation();
                    if (Rest == TEXT("turnaway")) Wanted.Yaw += 90.f;
                    ei::direct::ControlInput In;In.mouseX=In.mouseY=1;In.mode=PC->DirectViewMode();
                    In.sensitivity=EIOptions::Get(In.mode==3?"direct_mouse_first":"direct_mouse_third");
                    In.invertX=EIOptions::Get("direct_invert_x")!=0;In.invertY=EIOptions::Get("direct_invert_y")!=0;
                    bool Neutral=false;const auto Gain=ei::direct::interpret(In,0,0,Neutral);
                    PC->InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::MouseX,IE_Axis,FMath::FindDeltaAngleDegrees(Look.Yaw,Wanted.Yaw)/Gain.heading,1));
                    PC->InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::MouseY,IE_Axis,(Wanted.Pitch-Look.Pitch)/Gain.tilt,1));
                }
            }
        }
		else if (Rest == TEXT("direct"))
		{
			D.Projectile.DirectBefore = PC->GuestDirectSent[1];
			PC->InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::LeftMouseButton, IE_Pressed, 1));
		}
		else if (Rest == TEXT("ordered"))
		{
			ei::coop::Command Command;
			Command.action = ei::coop::Action::Attack;
			Command.actor = uint64(Own);
			Command.target = uint64(D.Projectile.Target);
			if (!PC->SubmitHUD(Command)) Result = TEXT("ordered strike refused");
		}
		else Result = TEXT("unknown projectile input");
	}
	else if (Cmd == TEXT("projectilereport"))
	{
		const auto& Shot = D.Projectile;
		const FString Pre = Shot.Stage + TEXT("_");
		Record(D, Pre + TEXT("arrow"), Shot.ArrowId);
		Record(D, Pre + TEXT("samples"), Shot.Samples);
		Record(D, Pre + TEXT("first_x"), Shot.First.X);
		Record(D, Pre + TEXT("last_x"), Shot.Last.X);
		D.Report->SetBoolField(Pre + TEXT("rendered"), Shot.bRendered);
		D.Report->SetBoolField(Pre + TEXT("visual_only"), Shot.bVisualOnly);
		D.Report->SetBoolField(Pre + TEXT("direct"), Shot.IsDirect());
		Record(D, Pre + TEXT("launches"), AEIMissile::Launched - Shot.Launches);
		Record(D, Pre + TEXT("arrivals"), AEIMissile::Arrived - Shot.Arrivals);
		if (const auto* Victim = Shot.Victim.Get()) Record(D, Pre + TEXT("hp"), Victim->HP);
		if (const auto* Shooter = Shot.Shooter.Get())
			if (const auto* AI = Cast<AEIUnitAI>(Shooter->GetController()))
            {
                Record(D, Pre + TEXT("hits"), AI->Hits - Shot.Hits);
                if (Shot.Stage == TEXT("guest_melee") && Shot.Victim.IsValid())
                {
                    Record(D, Pre + TEXT("contacts"), AI->DirectContacts);
                    Record(D, Pre + TEXT("swings"), AI->DirectSwings);
                    Record(D, Pre + TEXT("posts"), AI->DirectBufferPosts);
                    Record(D, Pre + TEXT("fired"), AI->DirectBufferFired);
                    D.Report->SetStringField(Pre + TEXT("separation"), (Shot.Victim->FeetLocation() - Shooter->FeetLocation()).ToString());
                }
            }
		if (const auto* View = PC ? PC->HUDView(Shot.Target) : nullptr) Record(D, Pre + TEXT("hp"), View->health);
	}
	else if (Cmd == TEXT("fight_report") && Mode)
	{
		auto* Session = UEICoopSessionSubsystem::Get(World);
		TArray<AEIUnit*> Guests = Session ? Session->GuestHeroes() : TArray<AEIUnit*>();
		if (!Guests.IsEmpty())
		{
			Record(D, TEXT("guest_hp"), Guests[0]->HP);
			Record(D, TEXT("guest_max_hp"), Guests[0]->Stats.MaxHP);
			Record(D, TEXT("guest_experience"), Guests[0]->TotalExperience);
			if (const auto* AI = Cast<AEIUnitAI>(Guests[0]->GetController())) D.Report->SetBoolField(TEXT("guest_fighting"), AI->HostileAct());
		}
		int32 Hurt = 0, Dead = 0;
		for (const AEIUnit* U : Mode->Units)
			if (U && !U->bPlayerUnit) {Hurt += U->IsAlive() && U->HP < U->Stats.MaxHP ? 1 : 0;Dead += U->IsAlive() ? 0 : 1;}
		Record(D, TEXT("monsters_hurt"), Hurt);
		Record(D, TEXT("monsters_dead"), Dead);
	}
	else if (Cmd == TEXT("attack_report") && PC)
	{
		const auto* V = D.Target ? PC->HUDView(D.Target) : nullptr;
		Record(D, TEXT("target_health"), V ? V->health : -1.0);
		Record(D, TEXT("target_max_health"), V ? V->maxHealth : -1.0);
		D.Report->SetBoolField(TEXT("target_alive"), V && V->alive);
	}
	else if (Cmd == TEXT("travel") && Mode)
	{
		TArray<FString> P;
		Rest.ParseIntoArray(P, TEXT(" "), true);
		Mode->TravelPicked(P[0], P.Num() > 1 ? FCString::Atoi(*P[1]) : 0, 0.0f);
	}
	else if (Cmd == TEXT("playerbutton"))
	{
		// A button of the first guest's line on the open players screen: kick, ban, pause, speed, save, load.
		const auto Lines = Fe->Players();
		if (Lines.Num() < 2 || !Overlay.IsValid() || !Overlay->PressTarget(FString::Printf(TEXT("%s:%lld"), *Rest, Lines[1].Owner))) Result = TEXT("missing");
	}
	else return false;
	return true;
}

// Do's commands, part 3: saves, the guest's command panel, immediate spells and the bring screen.
bool RunPanelSpellCommands(FCoopMenuDriverState& D, UEICoopFrontend* Fe, const FString& Line, UGameInstance* Instance, UWorld* World,
	TSharedPtr<SEINetworkPanel>& Screen, TSharedPtr<SEICoopOverlay>& Overlay, FString& Cmd, FString& Rest,
	AEICoopSessionPlayerController* PC, AEIPlayGameMode* Mode, FString& Result)
{
	if (Cmd == TEXT("confirm")) {if (!Overlay.IsValid() || !Overlay->AnswerConfirm(Rest == TEXT("yes"))) Result = TEXT("missing");}
	else if (Cmd == TEXT("quicksave") && Mode) {if (!Mode->QuickSave()) Result = TEXT("refused");}
	else if (Cmd == TEXT("quickload") && Mode) {if (!Mode->QuickLoad()) Result = TEXT("refused");}
	else if (Cmd == TEXT("savedguests"))
	{
		// The quick save's co-op guests (CoopProgress.before_save): how many, and the first one's purse.
		const auto* Save = Cast<UEISaveGame>(UGameplayStatics::LoadGameFromSlot(EISaves::StorageSlot(TEXT("quick")), 0));
		Record(D, Rest + TEXT("_count"), Save ? Save->CoopGuests.Num() : -1);
		if (Save && !Save->CoopGuests.IsEmpty())
		{
			const FEISavedCoopGuest& Row = Save->CoopGuests[0];
			int32 Items = 0;
			for (const auto& Item : Row.Bag) Items += Item.Value;
			D.Report->SetStringField(Rest + TEXT("_key"), Row.Key);
			D.Report->SetBoolField(Rest + TEXT("_hero"), Row.bHero);
			Record(D, Rest + TEXT("_money"), Row.Money);
			Record(D, Rest + TEXT("_items"), Items);
		}
	}
	else if (Cmd == TEXT("guestcommand") && PC) PC->ServerSessionCommand(uint8(FCString::Atoi(*Rest)));
	else if (Cmd == TEXT("panelhost"))
	{
		auto* Session = UEICoopSessionSubsystem::Get(World);
		auto* Local = Instance->GetFirstLocalPlayerController(World);
		auto* Hud = Local ? Cast<AEIHUD>(Local->GetHUD()) : nullptr;
		const TArray<AEIUnit*> Guests = Session ? Session->GuestHeroes() : TArray<AEIUnit*>();
		auto* GuestHero = Guests.IsEmpty() ? nullptr : Guests[0];
		auto* Unit = Rest == TEXT("foreign") ? (Mode ? AEIPlayGameMode::MainHero(Mode) : nullptr)
			: Rest == TEXT("seed") ? GuestHero : D.PanelSubject.Get();
		if (Rest == TEXT("enemy"))
		{
			Unit = nullptr;
			const auto* OwnAI = GuestHero ? Cast<AEIUnitAI>(GuestHero->GetController()) : nullptr;
			if (Mode && OwnAI)
			{
				for (AEIUnit* Candidate : Mode->Units)
				{
					if (Candidate && !Candidate->bPlayerUnit && Candidate->IsAlive() && !Candidate->bScriptHidden
						&& OwnAI->IsHostile(Candidate) && Cast<AEIUnitAI>(Candidate->GetController()))
					{
						Unit = Candidate;
						break;
					}
				}
			}
		}
		if (!Session || !Hud || !Unit || !Unit->IsAlive())
		{
			Result = TEXT("panel fixture unavailable");
		}
		else if (Rest == TEXT("seed") || Rest == TEXT("foreign") || Rest == TEXT("enemy"))
		{
			D.PanelSubject = Unit;
			D.PanelTarget = Session->EntityOf(Unit);
			Unit->SetFogged(false);
			Hud->ExamineUnit(Unit);
			// The Attributes key toggles a panel already open on Attributes shut (the original's keyPanel): after
			// 'foreign' the 'enemy' step pressed it again and recorded a closed panel, which passed only while the
			// host's old drawing kept the previous frame's attribute lines (before CL-514's one DrawPanel).
			if (!Hud->UnitPanelState().open || Hud->UnitPanelState().view != ei::hud::PanelTab::Attributes) Hud->KeyPanel(2);
			if (Rest == TEXT("seed"))
			{
				Unit->Stats.HealthRegen = Unit->Stats.RegenHpPercent = 0.0f;
				// This imported hero's stock kneel falls back to walk speed. Seed distinct
				// race speeds so the real stance change and the wound exercise separate rows.
				Unit->Stats.bStanceSpeeds = true;
				Unit->Stats.RaceSneak = Unit->Stats.RaceWalk * 0.5f;
				Unit->Stats.RaceCrawl = Unit->Stats.RaceWalk * 0.25f;
				Unit->bRunning = Unit->bGaitRun = false;
				Unit->SetStance(ei::play::StanceStand, false);
				if (auto* AI = Cast<AEIUnitAI>(Unit->GetController())) AI->ScriptStop();
			}
			else if (Rest == TEXT("enemy"))
			{
				auto* AI = CastChecked<AEIUnitAI>(Unit->GetController());
				AI->ScriptStop();
				AI->SetActorTickEnabled(false);
				Unit->GetCharacterMovement()->DisableMovement();
				if (auto* Grid = UEIGridNav::Get(Unit)) Grid->SetAbsent(Unit, true);
				// The guest's wounded, kneeling hero stays as recorded: an aggressive party unit engages a hostile in
				// aggression and stands to strike (EIUnitAI PartyTarget), which changed its panel's speed (CL-597).
				GuestHero->bAggressive = false;
				Unit->SetActorLocation(GuestHero->GetActorLocation() + FVector(300, 0, 0), false, nullptr, ETeleportType::TeleportPhysics);
				D.Report->SetBoolField(TEXT("panel_enemy_hostile"), CastChecked<AEIUnitAI>(GuestHero->GetController())->IsHostile(Unit));
			}
		}
		else if (Rest == TEXT("stance"))
		{
			const bool bChanged = Unit->Stance != ei::play::StanceKneel && Unit->SetStance(ei::play::StanceKneel, false);
			D.Report->SetBoolField(TEXT("panel_stance_changed"), bChanged);
		}
		else if (Rest == TEXT("heal"))
		{
			Unit->Heal(Unit->Stats.MaxHP);
		}
		else if (Rest == TEXT("wound") || Rest == TEXT("arm"))
		{
			const bool bArm = Rest == TEXT("arm");
			const float Before = Unit->LegFactor();
			const float HP = Unit->HP;
			if (!Unit->Body.empty)
			{
				for (int32 Index = 0; Index < int32(Unit->Body.parts.size()); ++Index)
				{
					const auto& Part = Unit->Body.parts[size_t(Index)];
					if (Part.type != (bArm ? 2 : 3) || Part.state < 2 || Part.cur <= 0.0f) continue;
					const float Damage = Part.cur * .7f;
					FEIHitDamageEvent Event;
					Event.HitInfo.Item = Index;
					Event.Types[2] = Damage;
					Unit->TakeDamage(Damage, Event, nullptr, nullptr);
					break;
				}
			}
			D.Report->SetBoolField(bArm ? TEXT("panel_arm_wounded") : TEXT("panel_leg_wounded"),
				Unit->IsAlive() && (bArm || Unit->LegFactor() < Before) && Unit->HP < HP);
		}
		else if (Rest == TEXT("effect"))
		{
			auto* Spells = UEISpellSubsystem::Get(World);
			if (Spells)
			{
				ei::spells::Buff Buff;
				Buff.ticks = 220;
				Buff.dmgMul = 1.1f;
				Unit->AddBuff("strength", Buff);
				Spells->RestoreBuffs(Unit, false);
			}
			D.Report->SetBoolField(TEXT("panel_effect_added"), Spells && Unit->Buffs.find("strength") != Unit->Buffs.end());
			if (auto* Data = UEIGameDataSubsystem::Get(World); Data && Data->IsOpen())
			{
				D.Report->SetStringField(TEXT("panel_effect_title"), UTF8_TO_TCHAR(ei::spells::title(Data->Game(), "strength").c_str()));
			}
			Hud->KeyPanel(3);
		}
		else if (Rest == TEXT("hide") || Rest == TEXT("hideenemy"))
		{
			Unit->SetScriptHidden(true);
			D.Report->SetBoolField(Rest == TEXT("hide") ? TEXT("panel_foreign_hidden") : TEXT("panel_enemy_hidden"), Unit->bScriptHidden);
		}
	}
	else if (Cmd == TEXT("panelenemy") && Overlay.IsValid() && D.PanelTarget > 0)
	{
		Overlay->OpenChat();
		Overlay->TypeText(TEXT("panel enemy ") + LexToString(D.PanelTarget));
		Overlay->Submit();
	}
	else if (Cmd == TEXT("panelinspect") && PC)
	{
		D.PanelTarget = PickEntity(D, Fe, Rest == TEXT("enemy") ? TEXT("chat") : Rest, PC);
		const auto* View = PC->HUDView(D.PanelTarget);
		if (Rest == TEXT("own") && View) D.PanelUnwoundedHP = View->health;
		D.Report->SetBoolField(TEXT("panel_inspected_") + Rest, PC->InspectHUD(D.PanelTarget));
	}
	else if (Cmd == TEXT("panelpointer") && PC)
	{
		const FVector2D Size = ViewportSize(Instance);
		SlateMove(Instance, FVector2D(Size.X * 0.5, Size.Y * 0.25));
	}
	else if (Cmd == TEXT("paneltab") && Rest == TEXT("effects"))
	{
		auto* Local = Instance->GetFirstLocalPlayerController(World);
		auto* Hud = Local ? Cast<AEIHUD>(Local->GetHUD()) : nullptr;
		const FVector2D Size = ViewportSize(Instance);
		if (!Hud || Size.Y <= 0.0)
		{
			Result = TEXT("panel click unavailable");
		}
		else
		{
			const auto& Panel = Hud->UnitPanelState();
			const auto Rect = ei::hud::panelTabRect(ei::hud::PanelTab::Effects);
			const float Scale = float(Size.Y) / 600.0f;
			SlateClick(Instance, FVector2D((Rect.x + Rect.w * .5f - ei::hud::panelOffset(Panel.slide)) * Scale,
				(Rect.y + Rect.h * .5f) * Scale));
		}
	}
	else if (Cmd == TEXT("paneldenied") && PC)
	{
		D.Report->SetBoolField(Rest == TEXT("enemy") ? TEXT("panel_enemy_hidden_denied") : TEXT("panel_hidden_denied"),
			D.PanelTarget > 0 && !PC->InspectHUD(D.PanelTarget));
	}
	else if (Cmd == TEXT("panelrecord"))
	{
		auto* Local = Instance->GetFirstLocalPlayerController(World);
		const auto* Hud = Local ? Cast<AEIHUD>(Local->GetHUD()) : nullptr;
		if (!Hud)
		{
			Result = TEXT("panel report unavailable");
		}
		else
		{
			const auto StringRows = [](const TArray<FString>& Lines)
			{
				TArray<TSharedPtr<FJsonValue>> Rows;
				for (const FString& Line : Lines) Rows.Add(MakeShared<FJsonValueString>(Line));
				return Rows;
			};
			auto Row = MakeShared<FJsonObject>();
			auto* Session = UEICoopSessionSubsystem::Get(World);
			const int64 Pick = PC ? Hud->CoopPanelSubjectForDiagnostics() : Session ? Session->EntityOf(Hud->PanelUnitForDiagnostics()) : 0;
			TArray<FString> Selected;
			if (PC)
			{
				for (const auto Id : PC->HUDSelection().selected()) Selected.Add(LexToString(Id));
			}
			else if (const auto* Host = Cast<AEIPlayerController>(Local); Host && Session)
			{
				for (const auto& Unit : Host->Selection()) Selected.Add(LexToString(Session->EntityOf(Unit.Get())));
			}
			Row->SetArrayField(TEXT("selection"), StringRows(Selected));
			if (const auto* Camera = Cast<AEICameraPawn>(Local->GetViewTarget()))
				Row->SetStringField(TEXT("camera"), Camera->GetActorLocation().ToString());
			Row->SetStringField(TEXT("expected"), LexToString(D.PanelTarget));
			Row->SetStringField(TEXT("picked"), LexToString(Pick));
			Row->SetStringField(TEXT("name"), Hud->PanelName);
			Row->SetNumberField(TEXT("view"), int32(Hud->UnitPanelState().view));
			Row->SetNumberField(TEXT("keys"), Hud->PanelKeys);
			Row->SetBoolField(TEXT("open"), Hud->UnitPanelState().open);
			Row->SetNumberField(TEXT("clicks"), Hud->PanelClicks);
			Row->SetArrayField(TEXT("attributes"), StringRows(Hud->PanelAttributes));
			Row->SetArrayField(TEXT("texts"), StringRows(Hud->PanelTexts));
			D.Report->SetObjectField(TEXT("panel_") + Rest, Row);
		}
	}
	else if (Cmd == TEXT("press")) SlateKey(FKey(*Rest));
	else if (Cmd == TEXT("immediatestage") && Mode)
	{
		if (!StageImmediateSpell(D, *Mode, Rest)) Result = TEXT("spell fixture unavailable");
		else if (Rest == TEXT("silenced") && D.ImmediateCaster.IsValid())
		{
			auto& Silence = D.ImmediateCaster->Buffs["fixture-silence"];
			Silence.noCast = true;
			Silence.ticks = 5000;
		}
	}
	else if (Cmd == TEXT("spellcursor") && PC)
	{
		const FVector2D Size = ViewportSize(Instance);
		FVector2D At(Size.X * .62, Size.Y * .4);
		// "edge": the pointer at the screen's right side, where the shared rule shows the scroll arrow (rig.edge).
		// The pair profile keeps scroll_border 0 (a still camera); the reading turns it on for its own frame.
		const int32 Border = EIOptions::Get("scroll_border");
		ON_SCOPE_EXIT {EIOptions::Set("scroll_border", Border);};
		if (Rest == TEXT("edge")) {EIOptions::Set("scroll_border", 3); At = FVector2D(Size.X - 2, Size.Y * .4);}
		else if (Rest == TEXT("portrait"))
		{
			const auto Faces = AEIHUD::DrawnPartyFaces(*PC);
			if (Faces.empty()) {Result = TEXT("no portrait");}
			else
			{
				const auto Box = ei::coophud::pixels(Faces[0].cell, float(Size.X), float(Size.Y));
				At = FVector2D(Box.x + Box.w * .5f, Box.y + Box.h * .5f);
			}
		}
		else
		{
			for (const double X : {.62, .68, .74, .80})
			{
				At.X = Size.X * X;
				SlateMove(Instance, At);
				FVector Ground;
				if (!PC->FieldPointerUnit() && PC->FieldPointerGround(Ground)) break;
			}
		}
		if (Result == TEXT("ok"))
		{
			SlateMove(Instance, At);
			FSlateApplication::Get().QueryCursor();
			D.Report->SetStringField(TEXT("cursor_") + Rest, UTF8_TO_TCHAR(ei::cursor::name(PC->HUDCursorKind())));
			auto* Viewport = Instance->GetGameViewportClient();
			D.Report->SetBoolField(TEXT("cursor_art_") + Rest, Viewport
				&& Viewport->MapCursor(Viewport->Viewport, FCursorReply::Cursor(EMouseCursor::Default)).IsSet());
		}
	}
	else if (Cmd == TEXT("immediateguest") && PC)
	{
		PC->CancelHUDTarget();
		D.ImmediateStage = Rest;
		FJsonObject Inputs;
		PC->HUDFields(Inputs);
		D.ImmediateRequests = int32(Inputs.GetNumberField(TEXT("hud_cast_requests")));
		const auto* Hud = Cast<AEIHUD>(PC->GetHUD());
		D.ImmediateClicks = Hud ? Hud->SpellCellClicks : 0;
		D.ImmediateBeltPicks = PC->BeltPicks;
		D.ImmediateBeltRefused = PC->BeltRefusals;
		D.ImmediateRawSequence = 0;
	}
	else if (Cmd == TEXT("spellmodifier"))
	{
		const bool bControl = Rest.StartsWith(TEXT("ctrl "));
		const bool bDown = Rest.EndsWith(TEXT(" down"));
		const FModifierKeysState Modifiers(false, false, bControl && bDown, false, !bControl && bDown, false, false, false, false);
		SlateKeyEvent(bControl ? EKeys::LeftControl : EKeys::LeftAlt, bDown, Modifiers);
	}
	else if (Cmd == TEXT("spellkey") && PC)
	{
		const bool bCtrl = PC->IsInputKeyDown(EKeys::LeftControl);
		const bool bAlt = PC->IsInputKeyDown(EKeys::LeftAlt);
		D.Report->SetBoolField(D.ImmediateStage + TEXT("_ctrl_down"), bCtrl);
		D.Report->SetBoolField(D.ImmediateStage + TEXT("_alt_down"), bAlt);
		const FModifierKeysState Modifiers(false, false, bCtrl, false, bAlt, false, false, false, false);
		const FKey Key = AEIPlayerController::SpellKey(FCString::Atoi(*Rest));
		SlateKeyEvent(Key, true, Modifiers);
		SlateKeyEvent(Key, false, Modifiers);
	}
	else if (Cmd == TEXT("spellclick") || Cmd == TEXT("spellhover"))
	{
		auto* Seat = Cast<AEICampaignViewController>(Instance->GetFirstLocalPlayerController(World));
		const auto* Hud = Seat ? Cast<AEIHUD>(Seat->GetHUD()) : nullptr;
		const int32 Cell = FCString::Atoi(*Rest);
		if (!Hud) Result = TEXT("spell bar unavailable");
		else if (Cmd == TEXT("spellhover") && Rest == TEXT("off"))
		{
			const auto At = Hud->HoverAnchorForDiagnostics();
			D.Report->SetNumberField(TEXT("spell_tip_x"), At.X);
			D.Report->SetNumberField(TEXT("spell_tip_y"), At.Y);
			D.Report->SetNumberField(TEXT("spell_tip_lines"), Hud->HoverTipForDiagnostics().Num());
			Seat->PlacedCursor.Reset();
		}
		else if (!Hud->SpellCells.IsValidIndex(Cell)) Result = TEXT("spell cell unavailable");
		else
		{
			const FVector2D Size = ViewportSize(Instance);
			const auto Rect = ei::hud::spellCell(Cell, Hud->SpellCells.Num(), float(Size.X), float(Size.Y));
			const FVector2D Point(Rect.x + Rect.w * 0.5f, Rect.y + Rect.h * 0.5f);
			if (Cmd == TEXT("spellclick")) SlateClick(Instance, Point);
			else
			{
				Seat->PlacedCursor = Point;
				D.Report->SetNumberField(TEXT("spell_hover_x"), Point.X);
				D.Report->SetNumberField(TEXT("spell_hover_y"), Point.Y);
			}
		}
	}
	else if (Cmd == TEXT("immediateraw") && PC)
	{
		const auto* Hero = PC->GuestRecord().bHero ? &PC->GuestRecord().Hero : nullptr;
		if (D.ImmediateStage != TEXT("belt_none") || !Hero || Hero->QuickItems.IsEmpty())
		{
			Result = TEXT("raw belt fixture unavailable");
		}
		else
		{
			// Fixture-only request. Bypass the local no-target guard to exercise the host's guard.
			FEICoopGuestOrder Order;
			Order.Kind = uint8(ei::coopguest::Order::Belt);
			Order.Character = PC->GuestOwnEntity();
			Order.A = Hero->QuickItems[0];
			PC->SendGuestOrder(Order);
			D.ImmediateRawSequence = Order.Sequence;
			Record(D, TEXT("belt_none_raw_sent"), Order.Sequence);
			D.Report->SetBoolField(TEXT("belt_none_raw_un_aimed"), !Order.bFlag && Order.Entity == 0);
			D.Report->SetStringField(TEXT("belt_none_raw_item"), Order.A);
		}
	}
	else if (Cmd == TEXT("immediatereport"))
	{
		const FString Pre = D.ImmediateStage + (Rest == TEXT("raw") ? TEXT("_raw_") : TEXT("_"));
		if (const auto* Caster = D.ImmediateCaster.Get(); Mode && Caster)
		{
			const auto* AI = CastChecked<AEIUnitAI>(Caster->GetController());
			Record(D, Pre + TEXT("orders"), AI->CastOrders - D.ImmediateOrders);
			D.Report->SetBoolField(Pre + TEXT("waiting"), AI->WaitingForCastStamina());
			D.Report->SetBoolField(Pre + TEXT("steering"), Caster->IsDirectSteering());
			D.Report->SetNumberField(Pre + TEXT("point_x"), AI->OrderedCastPoint().X);
			D.Report->SetNumberField(Pre + TEXT("point_y"), AI->OrderedCastPoint().Y);
			Record(D, Pre + TEXT("started"), AI->CastsStarted - D.ImmediateStarted);
			D.Report->SetStringField(Pre + TEXT("cast_clip"), AI->CastsStarted > D.ImmediateStarted ? AI->LastCastClip : FString());
			Record(D, Pre + TEXT("fire_tick"), AI->CastsStarted > D.ImmediateStarted ? AI->LastCastFire : 0);
			D.Report->SetBoolField(Pre + TEXT("weak"), D.ImmediateTarget.IsValid() && D.ImmediateTarget->Buffs.count("weak") != 0);
			D.Report->SetBoolField(Pre + TEXT("weak_decoy"), D.ImmediateDecoy.IsValid() && D.ImmediateDecoy->Buffs.count("weak") != 0);
			Record(D, Pre + TEXT("quick"), Caster->QuickUses - D.ImmediateQuick);
			Record(D, Pre + TEXT("mana_used"), D.ImmediateMana - Caster->Mana);
			Record(D, Pre + TEXT("healed"), Caster->HP - D.ImmediateOwnHP);
			Record(D, Pre + TEXT("own_hp"), Caster->HP);
			Record(D, Pre + TEXT("own_max_hp"), Caster->Stats.MaxHP);
			D.Report->SetBoolField(Pre + TEXT("own_alive"), Caster->IsAlive());
			Record(D, Pre + TEXT("target_hp"), D.ImmediateTarget.IsValid() ? D.ImmediateTarget->HP : -1);
			Record(D, Pre + TEXT("decoy_hp"), D.ImmediateDecoy.IsValid() ? D.ImmediateDecoy->HP : -1);
			Record(D, Pre + TEXT("hidden_hp"), D.ImmediateHiddenTarget.IsValid() ? D.ImmediateHiddenTarget->HP : -1);
			D.Report->SetStringField(Pre + TEXT("belt_text"), Caster->QuickItems.IsEmpty() ? FString() : Caster->QuickItems[0]);
		}
		else if (PC)
		{
			FJsonObject Inputs;
			PC->HUDFields(Inputs);
			Record(D, Pre + TEXT("requests"), Inputs.GetNumberField(TEXT("hud_cast_requests")) - D.ImmediateRequests);
			const auto* Hud = Cast<AEIHUD>(PC->GetHUD());
			Record(D, Pre + TEXT("clicks"), Hud ? Hud->SpellCellClicks - D.ImmediateClicks : -1);
			Record(D, Pre + TEXT("belt_picks"), PC->BeltPicks - D.ImmediateBeltPicks);
			Record(D, Pre + TEXT("belt_refused"), PC->BeltRefusals - D.ImmediateBeltRefused);
			if (Rest == TEXT("raw"))
			{
				Record(D, Pre + TEXT("ack"), PC->GuestRecord().Acknowledged);
				const auto* Hero = PC->GuestRecord().bHero ? &PC->GuestRecord().Hero : nullptr;
				D.Report->SetStringField(Pre + TEXT("belt_text"), !Hero || Hero->QuickItems.IsEmpty() ? FString() : Hero->QuickItems[0]);
			}
			D.Report->SetStringField(Pre + TEXT("pending"), PC->SeatArmedSpell());
			// CL-138: the heal the guest sees, carried on a replica (or found no carrier).
			if (const UEISpellSubsystem* Spells = UEISpellSubsystem::Get(PC))
			{
				D.Report->SetNumberField(Pre + TEXT("cast_starts"), Spells->FxCastStarts);
				D.Report->SetNumberField(Pre + TEXT("heal_carried"), Spells->HealCarried);
				D.Report->SetNumberField(Pre + TEXT("heal_uncarried"), Spells->HealUncarried);
				D.Report->SetNumberField(Pre + TEXT("cues_presented"), Spells->CuesPresented);
			}
		}
	}
	else if (Cmd == TEXT("clickpx"))
	{
		TArray<FString> P;
		Rest.ParseIntoArray(P, TEXT(" "), true);
		SlateClick(Instance, FVector2D(FCString::Atof(*P[0]), FCString::Atof(*P[1])));
	}
	else if (Cmd == TEXT("bring"))
	{
		Fe->RefreshStartSaves();
		const TArray<FString> Choices = Fe->BringChoices();
		if (Rest == TEXT("firstsave") && Choices.Num() > 2) Fe->BringSlot = Choices[2];
		else if (Rest == TEXT("new")) Fe->BringSlot = UEICoopFrontend::NewHeroSlot;
		else Result = TEXT("no save");
		D.Report->SetStringField(TEXT("bring_slot"), Fe->BringSlot);
		D.Report->SetStringField(TEXT("bring_title"), Fe->BringTitle());
	}
	else if (Cmd == TEXT("fields"))
	{
		// The screen's rows as id=value, and the row whose dropdown is open, under "fields_<name>" / "dropdown_<name>".
		TArray<FString> Fields;
		if (Screen.IsValid()) Screen->FieldReport(Fields);
		TArray<TSharedPtr<FJsonValue>> Values;
		for (const FString& F : Fields) Values.Add(MakeShared<FJsonValueString>(F));
		D.Report->SetArrayField(TEXT("fields_") + Rest, Values);
		D.Report->SetStringField(TEXT("dropdown_") + Rest, Screen.IsValid() ? Screen->OpenDropdown() : FString());
	}
	else if (Cmd == TEXT("hero"))
	{
		// GH-316: "hero NAME" continues the offered hero of that name, "hero new" makes one, "hero firstsave" imports.
		Fe->RefreshStartSaves();
		const TArray<FString> Choices = Fe->HeroChoices();
		FString Pick;
		if (Rest == TEXT("new")) Pick = TEXT("new");
		else if (Rest == TEXT("firstsave")) {for (const FString& C : Choices) if (C.StartsWith(TEXT("import:"))) {Pick = C;break;}}
		else for (const FEICoopHeroOffer& O : Fe->HeroOffers) if (O.Name == Rest || O.Key == Rest.ToLower()) Pick = TEXT("offer:") + O.Key;
		if (Pick.IsEmpty() || !Fe->ChoosingHero()) Result = TEXT("no such hero");
		else Fe->HeroPick = Pick;
	}
	else if (Cmd == TEXT("autohero")) D.bAutoHero = Rest != TEXT("off");
	else if (Cmd == TEXT("heroreport"))
	{
		// The offers as the guest sees them: "Name|prototype|experience|occupied", and the row's shown text.
		TArray<TSharedPtr<FJsonValue>> Rows;
		for (const FEICoopHeroOffer& O : Fe->HeroOffers)
			Rows.Add(MakeShared<FJsonValueString>(FString::Printf(TEXT("%s|%s|%d|%d"), *O.Name, *O.Prototype, FMath::RoundToInt(O.Experience), O.bOccupied ? 1 : 0)));
		D.Report->SetArrayField(TEXT("hero_offers"), Rows);
		D.Report->SetStringField(TEXT("hero_pick"), Fe->HeroPick);
		D.Report->SetStringField(TEXT("hero_title"), Fe->HeroTitleOf(Fe->HeroPick));
		D.Report->SetStringField(TEXT("hero_hint"), Fe->HeroHint());
		D.Report->SetBoolField(TEXT("hero_choosing"), Fe->ChoosingHero());
		D.Report->SetBoolField(TEXT("hero_refused"), Fe->bHeroRefused);
	}
	else if (Cmd == TEXT("bringreport"))
	{
		D.Report->SetStringField(TEXT("bring_slot"), Fe->BringSlot);
		D.Report->SetStringField(TEXT("bring_title"), Fe->BringTitle());
	}
	else return false;
	return true;
}
}  // namespace EICoopMenuDriver
