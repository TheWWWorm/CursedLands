#include "EICameraPawn.h"
#include "EICamp.h"
#include "EISideQuests.h"
#include "EISideQuestsPanel.h"
#include "EIBriefings.h"
#include "EIFormats.h"
#include "EIFormats_spells.h"
#include "EIGameData.h"
#include "EIGamepadSubsystem.h"
#include "EIGamepadRing.h"
#include "EIControlGuide.h"
#include "EIEquipmentView.h"
#include "EIUnitView.h"
#include "EIHUD.h"
#include "EINetworkPanel.h"
#include "EICoopFrontend.h"
#include "EICoopCommandFacade.h"
#include "EICoopSessionSubsystem.h"
#include "EIOptions.h"
#include "EIPlayGameMode.h"
#include "EIPlayerController.h"
#include "EIText.h"
#include "EIGridNav.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "NavigationSystem.h"

void AEICampaignViewController::UpdateForceFeedback(IInputInterface *InputInterface, const int32 ControllerId)
{
    if (auto *Pad = UEIGamepadSubsystem::Get(this); Pad && Pad->ApplyFeedback(InputInterface, ControllerId))
        return;
    Super::UpdateForceFeedback(InputInterface, ControllerId);
}
void AEIPlayerController::StopPadWalk(AEIUnit* Unit)
{
    if (auto* AI = Unit ? Cast<AEIUnitAI>(Unit->GetController()) : nullptr)
    {
        // StickWalking checks the latest re-aim against the live move generation. A replacement order wins.
        if (AI->StickWalking()) AI->ScriptStop();
        AI->PadWalkSerial = 0;
    }
}

void AEICampaignViewController::GamepadStopSteering()
{
    PadMoveInput = FVector2D::ZeroVector;
    bPadSteering = false;
    PadWalk.stop([this](uint64 Previous) { FieldStickOrder(Previous); });
}

FEIQuickFacts AEIPlayerController::SeatQuickFacts() const { return UEICoopSessionSubsystem::QuickFacts(this, 0); }

void AEICampaignViewController::GamepadStep(const UEIGamepadSubsystem& Pad, float Dt)
{
    const bool bField = Pad.Driving() && Pad.Field();
    if (!bField) PadAim = -1;
    // PadField._process stops before sampling either stick when the field is covered.
    if (!FieldPadSteers(bField && !GamepadPointer()))
    {
        if (bPadSteering || PadWalk.actor()) GamepadStopSteering();
        return;
    }
    const auto Move = Pad.State.movement();
    if (FieldDirectView())
    {
        GamepadStopSteering();
        PadMoveInput = Pad.DirectStickStep(Move, FirstPersonView(), Dt, DirectHeading, DirectTilt);
        bPadSteering = true;
        return;
    }
    if (bPadSteering) GamepadStopSteering();
    if (!SeatCamera() || Pad.AimingSpell() || Move.length() < .01)
    {
        GamepadStopSteering();
        return;
    }
    const uint64 Leader = FieldDirectLeader();
    const FVector Direction = PadStickGround(Move);
    PadWalk.step(Leader, {Direction.X, Direction.Y}, FPlatformTime::Seconds(), [&] {
        return FieldStickOrder(Leader, &Direction);
    }, [&] {
        FVector At;
        FieldSteerStart(Leader, SeatUnitFeet(Leader, At) ? &At : nullptr);
    }, [this](uint64 Previous) { FieldStickOrder(Previous); });
}

bool AEICampaignViewController::FieldStickOrder(uint64 Unit, const FVector* Direction)
{
    ei::coop::Command Order;
    Order.actor = Unit;
    Order.action = Direction ? ei::coop::Action::PadWalk : ei::coop::Action::PadRelease;
    if (Direction)
    {
        Order.x = Direction->X;
        Order.y = -Direction->Y;
    }
    return FieldSubmitOrder(Order);
}

bool AEIPlayerController::ApplyPadOrder(const UWorld* World, AEIUnit* Leader, const ei::coop::Command& Command, FVector& Goal)
{
    if (!World || !Leader || Leader->GetWorld() != World) return false;
    if (Command.action == ei::coop::Action::PadRelease)
    {
        StopPadWalk(Leader);
        return true;
    }
    return Command.action == ei::coop::Action::PadWalk && Leader->IsAlive() && !Leader->bScriptHidden
        && IssuePadWalk(Leader, FVector(Command.x, -Command.y, 0).GetSafeNormal(), Goal);
}

bool AEIPlayerController::IssuePadWalk(AEIUnit* Leader, const FVector& Direction, FVector& Goal)
{
    auto* AI = Leader ? Cast<AEIUnitAI>(Leader->GetController()) : nullptr;
    if (!AI || !Obeys(Leader, "move")) return false;
    const auto Issue = [&](const FVector& Wanted) {
        Goal = VillageSteerGoal(Leader, Wanted);
        const uint32 Serial = AI->MoveOrderSerial() + 1;
        AI->OrderMove(Goal, Leader->bGaitRun, {}, true);  // PadField._submit_move(u, goal, true): a line order
        if (AI->MoveOrderSerial() != Serial) return false;
        // Session "move" with walk_exit: the circle stays on the order, its steps may take an open exit's corridor
        // (unit.gd _outside_village_move; AUD-d088680).
        AI->LimitOrderToCircle(EICoopCommand::VillageMoveLimit(Leader), [Weak = TWeakObjectPtr<AEIUnit>(Leader)](const FVector& At)
        {
            const AEIUnit* Unit = Weak.Get();
            return Unit && OnVillageExitPath(Unit, At);
        });
        AI->PadWalkDirection = Direction;  // AUD-1627236: PadWalkTick re-aims it near its goal
        AI->PadWalkGoal = Goal;
        AI->PadWalkSerial = Serial;
        return true;
    };
    // Use the ordinary order with the source's progressively shorter candidates.
    // Never translate the actor through collision or bypass AI rules. PadField._walk_goal:
    // first the points the leader can walk to straight, then the first walkable one. The turned points are tried
    // on the side last taken first (PadField._side, AUD-1627236).
    const bool bGrid = EINavQuery::UsesGrid(Leader);
    const float Side = AI->PadTurnSide < 0.f ? -1.f : 1.f;
    for (const bool bStraight : {true, false})
    {
        if (!bStraight && !bGrid)
            break;
        for (float Distance : {300.f, 200.f, 120.f})
            for (float Angle : {0.f, 25.f * Side, -25.f * Side, 50.f * Side, -50.f * Side})
            {
                const FVector At =
                    Leader->GetActorLocation() + Direction.RotateAngleAxis(Angle, FVector::UpVector) * Distance;
                FVector Candidate = At;
                if (!(bGrid && bStraight) && !EINavQuery::Project(Leader, nullptr, At, 0.0f, Candidate, FVector(70, 70, 250)))
                    continue;
                if (bStraight && !EINavQuery::LineClear(Leader, Leader, Leader->GetActorLocation(), Candidate, true,
                                                        AI->GetDefaultNavigationFilterClass(), AI))
                    continue;
                if (!Issue(Candidate)) return false;
                if (Angle != 0.f) AI->PadTurnSide = FMath::Sign(Angle);
                return true;
            }
    }
    return bGrid && Issue(Leader->GetActorLocation() + Direction * 300.f);
}
int32 AEIPlayerController::NextPadView(int32 Current, bool Tactical, int32& LastPerspective)
{
    if (Tactical && Current > 1) { LastPerspective = Current; return 1; }
    if (!Tactical && Current > 1) LastPerspective = Current == 3 ? 2 : 3;
    return LastPerspective;
}
void AEICampaignViewController::GamepadAction(const FString &Action, int32 Index)
{
    const auto *Pad = UEIGamepadSubsystem::Get(this);
    if (!Pad || !Pad->Driving() || !Pad->Field())
        return;
    // The shared pad actions (EIFieldSeat.cpp), the same code a guest's pad runs.
    FieldPadAction(Action, Index, Pad->ActionModifier());
}

int32 EIGamepadRing::BuildPage(const APlayerController& Controller, const FString& Kind, int32 Page, const FPageState& State,
    TArray<FString>& Labels, TArray<FString>& Commands, TArray<int32>& Indices, TArray<AEIPlayerController::FPadEntryInfo>* Info)
{
    using FPadEntryInfo = AEIPlayerController::FPadEntryInfo;
    const auto Add = [&](const FString &Label, const TCHAR *Command, int32 I = -1)
    {
        Labels.Add(Label);
        Commands.Add(Command);
        Indices.Add(I);
        if (Info) Info->Add(FPadEntryInfo());
    };
    int32 Preselect = INDEX_NONE;
    // The last entry's presentation (PadField._page_entries, _gait_entries, _camera_entries).
    FPadEntryInfo Spare;
    const auto Last = [&]() -> FPadEntryInfo& { return Info ? Info->Last() : Spare; };
    auto* Data = UEIGameDataSubsystem::Get(&Controller);
    const bool bData = Data && Data->IsOpen() && Data->Game().db;
    const auto GameTip = [&](const char* Key) { return bData ? FString(UTF8_TO_TCHAR(Data->Game().text(Key).c_str())).TrimStartAndEnd() : FString(); };
    const auto Text = [&](const TCHAR *Label, const TCHAR *Command, int32 I = -1)
    { Add(EIText::T(Label), Command, I); };
    if (Kind == TEXT("actions") && Page % 2 == 0 && State.bHasSpellList && bData)
    {
        // Every known spell; one whose requirements fail stays, greyed with Godot's tip.
        for (int32 I = 0; I < FMath::Min(8, int32(State.Spells.size())); ++I)
        {
            const auto& Spell = State.Spells[size_t(I)];
            Add(UTF8_TO_TCHAR(ei::spells::title(Data->Game(), Spell.code).c_str()), TEXT("spell"), I);
            Last().bEnabled = Spell.usable;
            {
                const ei::spells::Spell P = ei::spells::parse(*Data->Game().db, Spell.code);
                Last().SpellTexture = P.proto ? int32(ei::Database::number(*P.proto, "texture_type", -1.0f)) : -1;
            }
            Last().bOn = State.PendingSpell == UTF8_TO_TCHAR(Spell.code.c_str());
            if (!Last().bEnabled) Last().Tip = EIText::T(TEXT("Spell requirements are not met."));
        }
    }
    else if (Kind == TEXT("actions"))
    {
        // _page_entries "actions": aggression (its state as the caption), Use/Steal, Follow, the panel's view.
        Text(TEXT("Aggressive / defensive"), TEXT("aggression"));
        if (const FString Original = GameTip("string action_swarm"); !Original.IsEmpty())
            Labels.Last() = Original;  // _orig("action_swarm"): the original's own words
        Last().bEnabled = ei::controls::commandAllowed(State.bVillage, ei::controls::Command::Aggression);
        // pad_field.gd: "Defensive" if every selected unit is aggressive, else "Aggressive" (pad_field.gd:1018-1021):
        // what the press makes them (GameHUD.toggle_aggression). CL-469: this had shown the state they were in.
        Last().Short = EIText::T(State.Aggression == 1 ? TEXT("Defensive") : TEXT("Aggressive"));
        Last().Tip = GameTip("tip action_swarm");
        Text(TEXT("Use / steal"), TEXT("science"));
        Last().bEnabled = State.bHeroLeads && ei::controls::commandAllowed(State.bVillage, ei::controls::Command::Steal);
        Text(TEXT("Follow"), TEXT("follow"));
        Last().Tip = GameTip("tip 10510");
        Text(TEXT("Unit panel view"), TEXT("panelview"));
        Last().Short = EIText::T(TEXT("View"));
    }
    else if (Kind == TEXT("items") && State.Equipment && State.Equipment->Ready && bData)
    {
        const auto& Items = Page % 2 ? State.Equipment->Weapons : State.Equipment->Quick;
        for (int32 I = 0; I < FMath::Min(4, Items.Num()); ++I)
            if (!Items[I].IsEmpty())
            {
                Add(UTF8_TO_TCHAR(ei::play::itemTitle(Data->Game(), TCHAR_TO_UTF8(*Items[I])).c_str()),
                    Page % 2 ? TEXT("weapon") : TEXT("belt"), I);
                Last().Item = Items[I];  // PadWheel._place_items: the item's own model in the cell
                Last().bOn = Page % 2 ? State.Equipment->Active == I : State.PendingBeltSlot == I;
                Last().Equipment = State.Equipment;
            }
    }
    else if (Kind == TEXT("system") && Page % 2 == 0)
    {
        // _system_entries: in Godot's order, Side quests in a village, the guide.
        Text(TEXT("Inventory"), TEXT("inventory"));
        Last().bEnabled = State.bInventory;
        Text(TEXT("Journal"), TEXT("journal"));
        Text(TEXT("Quests"), TEXT("quests"));
        if (State.bSideQuests)
            Text(TEXT("Side quests"), TEXT("sidequests"));
        Text(TEXT("Minimap"), TEXT("minimap"));
        Text(TEXT("Messages"), TEXT("log"));
        Text(TEXT("Quick save"), TEXT("save"));
        Last().bEnabled = State.bSave;
        Text(TEXT("Quick load"), TEXT("load"));
        Last().bEnabled = State.bLoad;
        Text(TEXT("Help"), TEXT("tutorial"));
        Text(TEXT("Guide"), TEXT("guide"));
        if (const AEIHUD *Hud = Cast<AEIHUD>(Controller.GetHUD()); Hud && Hud->TutorialHintShown())
            Text(TEXT("Hide hint"), TEXT("hidehint"));
        if (State.bChat)
        {
            Text(TEXT("Chat"), TEXT("chat"));
            if (State.bPlayers)
                Text(TEXT("Players"), TEXT("players"));
        }
    }
    else if (Kind == TEXT("system"))
    {
        // _camera_entries (pad_field.gd:1062-1070): views 1-4 at the four sides under the original's names
        // (_orig "action_cameraN"), then the centring up-right; the stick and the D-pad go through them in this order.
        // PAR-48749f3: the views had come after the centring, as "Camera N", and the tip named "LT" whatever the
        // modifier's button.
        const FString Mod = State.ModButton.IsEmpty() ? FString(TEXT("LT")) : State.ModButton;
        const FString ViewTip = EIText::T(TEXT("Recalls this camera view; with %s held, stores the current view in it.")).Replace(TEXT("%s"), *Mod);
        static const double ViewAngles[4] = {0.0, 90.0, 180.0, 270.0};
        for (int32 I = 0; I < 4; ++I)
        {
            const FString Original = GameTip(TCHAR_TO_UTF8(*FString::Printf(TEXT("string action_camera%d"), I + 1)));
            Add(Original.IsEmpty() ? EIText::T(TEXT("Camera view")) + FString::Printf(TEXT(" %d"), I + 1) : Original, TEXT("camera"), I);
            Last().Short = FString::FromInt(I + 1);
            Last().Angle = ViewAngles[I];
            Last().Tip = ViewTip;
        }
        Text(TEXT("Centre the camera"), TEXT("camera"));
        Last().Short = EIText::T(TEXT("Centre"));
        Last().Angle = 45.0;
        Last().Tip = EIText::T(TEXT("Centres the camera on the leader and follows again."));
    }
    else if (Kind == TEXT("gait"))
    {
        // _gait_entries: run at the top, clockwise to crawl; the leader's gait marked; tips 10501-10504.
        const TCHAR *Names[4] = {TEXT("Run"), TEXT("Walk"), TEXT("Sneak"), TEXT("Crawl")};
        const int32 Gaits[4] = {3, 2, 1, 0};
        for (int32 I = 0; I < 4; ++I)
        {
            Text(Names[I], TEXT("gait"), Gaits[I]);
            Last().Angle = 90.0 * I;
            Last().Gait = Gaits[I];
            Last().bEnabled = ei::controls::commandAllowed(State.bVillage, ei::controls::Command::Gait, Gaits[I]);
            Last().bOn = State.Gait == Gaits[I];
            if (Last().bOn) Preselect = I;  // the selection's gait preselected
            Last().Tip = GameTip(TCHAR_TO_UTF8(*FString::Printf(TEXT("tip %d"), 10501 + Gaits[I])));
        }
    }
    // _page_entries: an empty page shows one greyed "Empty" entry ("—").
    if (Labels.IsEmpty() && (Kind == TEXT("actions") || Kind == TEXT("items")))
    {
        Text(TEXT("Empty"), TEXT("none"));
        Last().Short = TEXT("—");
        Last().bEnabled = false;
    }
    return Preselect;
}

void AEICampaignViewController::FieldPadPageState(const FString& Kind, int32 Page, EIGamepadRing::FPageState& State) const
{
    // pad_field.gd _page_entries, _system_entries and _gait_entries' facts (pad_field.gd:994-1093) on every seat
    // (CL-457; the host's GamepadEntries and a guest's GuestPadEntries each built them, the actions page's hero check
    // the host's IsPartyHero beside a guest's PartyHero trait): the village (Session.shop_available); leader()'s
    // has_meta("hero") (pad_field.gd:1023, the ring's steal gate FieldRingLeaderIsHero); the selection's aggression
    // (game_hud.gd:1068-1074 _selected_aggression, its value as it is: CL-469); leader()'s
    // known spells and game.pending_spell (a picked belt item's "@belt:" key names no spell, game.gd:1249-1263:
    // SeatArmedSpell); the leader's belt or weapons with its picked belt item; its gait; the game page's inventory,
    // quick save and load, and in a network game (Session.multiplayer_game) the chat and, for the game's manager
    // (Session.can_manage_game), the players list. The seat gives its facts; the page is EIGamepadRing::BuildPage.
    State = EIGamepadRing::FPageState();
    State.bVillage = SeatVillage();
    const uint64 Leader = FieldDirectLeader();
    if (Kind == TEXT("actions"))
    {
        State.bHeroLeads = FieldRingLeaderIsHero();
        State.Aggression = SeatSelectionAggression();
        // The spells page belongs to the leader, including a companion with no training.
        State.bHasSpellList = Leader != 0;
        if (Leader)
        {
            FieldSpells(Leader).CopyTo(State.Spells, false);
            State.PendingSpell = SeatArmedSpell();
        }
    }
    else if (Kind == TEXT("items"))
    {
        if (Leader) SeatPadEquipment(Leader, Page % 2 == 1, State.Equipment, State.PendingBeltSlot);
    }
    else if (Kind == TEXT("gait"))
    {
        // _gait_entries: the selection's mode, the leader's when they differ (CL-470: this had read the leader's alone).
        State.Gait = FieldSelectedModes().WheelGait;
    }
    else if (Kind == TEXT("system"))
    {
        State.bInventory = FieldInventoryReady();
        State.bSideQuests = State.bVillage;
        State.bSave = FieldQuickAllowed(true);
        State.bLoad = FieldQuickAllowed(false);
        State.bChat = SeatNetworkGame();
        State.bPlayers = State.bChat && SeatCanManageGame();
        // PAR-48749f3: the camera page names the modifier as bound and in the pad's glyphs (before: "LT" always).
        if (const UEIGamepadSubsystem* Pad = UEIGamepadSubsystem::Get(this)) State.ModButton = Pad->Glyph("mod");
    }
}

void AEICampaignViewController::GamepadEntries(const FString &Kind, int32 Page, TArray<FString> &Labels,
                                         TArray<FString> &Commands, TArray<int32> &Indices, TArray<FPadEntryInfo> *Info) const
{
    if (Kind == TEXT("context"))
    {
        PadRingEntries(Labels, Commands, Indices, Info, PadRingTitle);
        return;
    }
    // Page facts and preselection for the active player (CL-457).
    EIGamepadRing::FPageState State;
    FieldPadPageState(Kind, Page, State);
    PadWheelPreselect = EIGamepadRing::BuildPage(*this, Kind, Page, State, Labels, Commands, Indices, Info);
}

void AEICampaignViewController::SeatPadEquipment(uint64 Leader, bool bWeapons, TSharedPtr<const FEIEquipmentView>& Out, int32& BeltSlot) const
{
    auto Gear = FieldEquipment(Leader, bWeapons);
    if (!Gear.Ready) return;
    BeltSlot = bWeapons ? INDEX_NONE : ArmedBeltSlot(Gear);
    Out = MakeShared<FEIEquipmentView>(MoveTemp(Gear));
}

bool AEIPlayerController::SeatNetworkGame() const
{
    // Session.multiplayer_game on the host: a session is running.
    const auto* Coop = UEICoopFrontend::Get(this);
    return Coop && Coop->InGame();
}
