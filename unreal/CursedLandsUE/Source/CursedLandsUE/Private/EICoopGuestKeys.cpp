// The field keys a co-op guest lacked beside the host's AEIPlayerController (Game._key_action, keyboard.ini): the
// camera's track, views 1-4 and turn keys, the party's select1-3 and select_all, the follow order, and the direct
// views' interact, posture and quests keys. Each acts on the guest's own units and camera; orders go through the
// host's session (ei::coop::Action::Follow).
#include "EICoopSessionPlayerController.h"
#include <algorithm>
#include "EIAudioSubsystem.h"
#include "EICamp.h"
#include "EICameraPawn.h"
#include "EIBriefings.h"
#include "EILoadingScreen.h"
#include "EIMovieSubsystem.h"
#include "EIDeathNotice.h"
#include "EITravelMap.h"
#include "EIZoneObjectives.h"
#include "EICoopGuest.h"
#include "EIFormats_camera.h"
#include "EIFormats_input_time.h"
#include "Engine/World.h"
#include "EIFormats_controls.h"
#include "EIHUD.h"
#include "EILever.h"
#include "EIUnitView.h"
#include "EIDirectAim.h"
#include "EIDirectInput.h"
#include "EIDaylightSubsystem.h"
#include "EIFormats_interaction.h"
#include "EIGameData.h"
#include "EIFormats_spells.h"
#include "EngineUtils.h"
#include "EIPlayerController.h"
#include "EICoopReplica.h"
#include "EIFigureComponent.h"
#include "EIFormats_coopguest.h"
#include "Components/InputComponent.h"


bool AEICoopSessionPlayerController::GuestOwnsView(const ei::unitview::Record& View) const
{
	// Game.my_units' owner test: the unit is granted to this player (its hero and its own companions).
	const auto Context = HUDContext();
	return Context.ready && Context.player >= 0 && View.identity.owner == Context.player && View.identity.epoch == Context.epoch;
}
const ei::unitview::Record* AEICoopSessionPlayerController::GuestOwnView(int64 Entity)
{
	const auto* View = Entity > 0 ? HUDView(Entity) : nullptr;
	return View && GuestOwnsView(*View) ? View : nullptr;
}
bool AEICoopSessionPlayerController::GuestHeroAlive()
{
	const auto* Hero = GuestOwnView(GuestOwnEntity());
	return Hero && Hero->alive;
}
TArray<int64> AEICoopSessionPlayerController::GuestOwnUnits()
{
	// Game.my_units: the living units this player commands, its hero first, in the faces' order.
	TArray<int64> Out;
	const auto Context = HUDContext();
	for (const int64 Id : HUDParty())
		if (const auto* View = HUDView(Id); View && View->alive && ei::unitview::canSelectOwned(*View, Context.player, Context.epoch)) Out.Add(Id);
	// The roster: the hero, then the companions as the host lists them (Camp.party_units), as the host's Party.
	std::vector<int64> Roster{GuestOwnEntity()};
	for (const int64 Follower : GuestRecord().FollowerEntities) Roster.push_back(Follower);
	const std::vector<int64> Ordered = ei::controls::rosterOrder(std::vector<int64>(Out.GetData(), Out.GetData() + Out.Num()), Roster);
	return TArray<int64>(Ordered.data(), int32(Ordered.size()));
}

// This seat's primitives of the shared field controls (EIFieldSeat.cpp); the flows themselves live there.
bool AEICoopSessionPlayerController::SeatKeysBlocked() const
{
	// The screens that take the field keys, as the host's FieldInputBlocked: menus, boxes, the travel map,
	// notices, talk, a movie, loading and the aim wheel. The local panels (journal, guide, item info, the
	// village offers, the camp) do not: J and PageUp/PageDown work on the journal they opened, as on the host.
	// Every seat's FieldInputBlocked (CL-329).
	return !EICoopGuest::IsGuest(this) || FieldInputBlocked();
}

int32 AEICoopSessionPlayerController::SeatSelectedCount() const { return int32(HUDSelection().selected().size()); }
void AEICoopSessionPlayerController::SeatSelectedStates(TArray<TPair<uint64, bool>>& Out) const
{
	// FieldStripCells' guest primitive (CL-463): the HUD selection's units with the host's records, each living or not.
	auto* Self = const_cast<AEICoopSessionPlayerController*>(this);
	for (const uint64 Entity : HUDSelection().selected())
		if (const auto* View = Self->HUDView(int64(Entity))) Out.Add({Entity, View->alive});
}
void AEICoopSessionPlayerController::SeatSelectedGaits(std::vector<int>& Out) const
{
	// FieldPadPageState's guest primitive (CL-470): the HUD selection's own units' gaits from the host's views.
	auto* Self = const_cast<AEICoopSessionPlayerController*>(this);
	for (const uint64 Id : HUDSelection().selected())
		if (const auto* View = Self->GuestOwnView(int64(Id))) Out.push_back(ei::unitview::gait(*View));
}
int32 AEICoopSessionPlayerController::SeatUnitScience(uint64 Unit) const
{
	// FieldStripScienceLevel's guest primitive (CL-472): the host's record of that party unit (its character document
	// carries the skills, CL-36), its science skill.
	const auto* Record = GuestRecord().PartyRecord(int64(Unit), GuestOwnEntity());
	// PAR-ccc3c34: the host's trained check too (ei::play::trainedSkill); before, any list's third entry.
	return Record ? ei::play::trainedSkill(Record->Skills.GetData(), size_t(Record->Skills.Num()), 2) : 0;
}

bool AEICoopSessionPlayerController::SeatSelectMember(int32 Index, bool bAdd)
{
	const TArray<int64> Units = GuestOwnUnits();
	// bAdd toggles the member (SelectHUDSaid's extend), as the host's SeatSelectMember.
	if (!Units.IsValidIndex(Index) || !SelectHUDSaid(Units[Index], bAdd)) return false;
	++GuestMemberSelects;
	const auto& Now = HUDSelection().selected();
	return std::find(Now.begin(), Now.end(), uint64(Units[Index])) != Now.end();
}

bool AEICoopSessionPlayerController::SeatSelectAll(uint64& First, AActor*& FirstBody)
{
	bool bFirst = true;
	First = 0;
	FirstBody = nullptr;
	for (const int64 Id : GuestOwnUnits())
	{
		SelectHUD(Id, !bFirst);
		if (bFirst)
		{
			First = uint64(Id);
			FirstBody = HUDSubject(Id);
		}
		bFirst = false;
	}
	return !bFirst;
}

void AEICoopSessionPlayerController::SeatCameraFollowSelected()
{
	// CameraRig.follow: the first selected unit; none stops the follow.
	const auto Selected = HUDSelection().selected();
	if (!Selected.empty()) FollowHUD(int64(Selected[0]));
	else StopFollowHUD();
}

AEICameraPawn* AEICoopSessionPlayerController::SeatCamera() const { return HUDCameraPawn(); }
int32 AEICoopSessionPlayerController::SeatOwnLiving() const
{
	return const_cast<AEICoopSessionPlayerController*>(this)->GuestOwnUnits().Num();
}
bool AEICoopSessionPlayerController::SeatSelectFirstOwn()
{
	const TArray<int64> Units = GuestOwnUnits();
	return Units.Num() > 0 && SelectHUD(Units[0]);
}
void AEICoopSessionPlayerController::SeatViewSlotUsed(bool) { ++GuestViewSlots; }
void AEICoopSessionPlayerController::SeatClock(int32 Sector) { GuestClockSector(Sector); }
bool AEICoopPlayerController::SeatCasterSpell(uint64 Caster, int32 Slot, FString& Spell)
{
	// The caster's record (FieldDirectLeader's key, CL-450; this had read the first selected record).
	RefreshHUD();
	const auto* View = HUDView(int64(Caster));
	if (!View || Slot < 0 || Slot >= FMath::Min(8, int32(View->spells.size()))) return false;
	Spell = UTF8_TO_TCHAR(View->spells[size_t(Slot)].code.c_str());
	return true;
}
FString AEICoopSessionPlayerController::SeatArmedSpell() const
{
	return GuestBelt.IsEmpty() ? FString(UTF8_TO_TCHAR(HUDSelection().pendingSpell().c_str())) : FString();
}
bool AEICoopPlayerController::SeatSelfCastState(uint64 Caster, const FString& Spell, bool& bStarted, float& ClipTime, float& ClipLength, bool& bWaiting)
{
	// Game._self_cast_key_blocked on a client: the replica's cast clip, started after the tap's order went out.
	const auto* View = HUDView(int64(Caster));
	if (!View || !View->alive) return false;
	const std::string Code = TCHAR_TO_UTF8(*Spell);
	const auto Known = std::find_if(View->spells.begin(), View->spells.end(), [&](const auto& S) { return S.code == Code; });
	if (Known == View->spells.end() || !Known->usable) return false;
	const auto* Replica = Cast<AEICoopReplica>(PresentationActor(int64(Caster)));
	const double Since = FPlatformTime::Seconds() - SelfCastKey.At;
	bStarted = Replica && Replica->Figure && Replica->bInActionClip && Replica->Figure->ClipTime() <= Since;
	ClipTime = bStarted ? Replica->Figure->ClipTime() : 0.0f;
	ClipLength = bStarted ? Replica->Figure->ClipLength() : 0.0f;
	// The order is on its way to the host until the cast clip shows; a refused one stops waiting.
	bWaiting = !bStarted && Since < ei::coopguest::SelfCastOrderWait;
	return true;
}
// The spell slots (FieldUseSpell) are every co-op controller's (AEICoopPlayerController, CL-461); the village is this seat's.
bool AEICoopSessionPlayerController::SeatCastAllowed() const
{
	return ei::controls::commandAllowed(GuestState.bVillage, ei::controls::Command::Cast);
}

int32 AEICoopSessionPlayerController::SeatLeaderGait() const
{
	auto* Self = const_cast<AEICoopSessionPlayerController*>(this);
	const auto* Leader = Self->GuestPadLeader();
	const auto* Member = Leader ? Self->GuestOwnView(int64(Leader->identity.entity)) : nullptr;
	return Member ? ei::unitview::gait(*Member) : -1;
}
void AEICoopSessionPlayerController::SeatUseBelt(int32 Slot, bool bNow) { GuestUseBelt(Slot, bNow); }

bool AEICoopSessionPlayerController::SeatPanelsReady() const
{
	// The unit panel's and log's records arrive with the host's baseline.
	return HasGameplayBaseline() && const_cast<AEICoopSessionPlayerController*>(this)->GuestInventoryReady();
}

bool AEICoopSessionPlayerController::SeatVillage() const { return GuestState.bVillage; }
void AEICoopSessionPlayerController::SeatOpenQuests() { GuestOpenQuests(); }
void AEICoopSessionPlayerController::SeatQuick(bool bSave) { GuestQuick(bSave); }

void AEICoopSessionPlayerController::SeatToggleCamp()
{
	if (auto* Camp = UEICampSubsystem::Get(this); Camp && HasGameplayBaseline()) Camp->Toggle();
}

bool AEICoopSessionPlayerController::SeatExamining() const { return HUDSelection().inspected() != 0; }
void AEICoopSessionPlayerController::SeatEndExamination() { ClearInspectHUD(); }

void AEICoopPlayerController::SeatStopSelection()
{
	for (const auto Actor : HUDSelection().selected())
	{
		const auto* View = HUDView(int64(Actor));
		if (!View || !View->alive) continue;
		ei::coop::Command Stop;
		Stop.actor = Actor;
		Stop.action = ei::coop::Action::Stop;
		SubmitHUD(Stop);
	}
}

void AEICoopSessionPlayerController::TickGuestKeys(float DeltaSeconds)
{
	// camera_rotate_left / right reach the camera once, through ApplyTacticalInput (the HUD's tactical step), as the
	// host's TurnAction does; this tick no longer writes a second turn (ONE-turn).
	// handle_input's keys under `usable() and not pointer` on every seat (FieldDirectControlAllowed, CL-453;
	// direct_control.gd:363): a driven direct view, no Tab pointer, no aim wheel (CL-436), the pad's field (the
	// session's world, the camera as the view, no screen over it, the host's map shut) and the host's clock running.
	// The guest's copy had asked only its own screens and its own world's pause.
	if (!FieldDirectControlAllowed())
	{
		GuestDirect.PostureHeld = -1.0f;
		return;
	}
	// The direct views (DirectControl): posture, the quests and interact ahead.
	HandleDirectObjectivesKey(GuestDirect.Keys);
    const auto* Leader = GuestOwnView(GuestDirect.Entity);
    if (Leader)
    {
        const int32 Gait = EIDirectInput::Posture(*this, GuestDirect.Keys, GuestDirect.PostureHeld, ei::unitview::gait(*Leader));
        if (Gait >= 0) GuestSetGait(Gait);
    }
    else GuestDirect.PostureHeld = -1;
    if (GuestDirectPressed(TEXT("direct_interact"))) FieldDirectInteractKey();  // every seat's (CL-358)
}


bool AEICoopSessionPlayerController::SeatDirectSource(EIUnitView::Presentation& Out, float& Heading) const
{
    Heading = GuestDirect.Heading;
    return GuestDirect.Entity && EIUnitView::ReadPresentation(HUDSubject(GuestDirect.Entity), Out);
}

bool AEICoopSessionPlayerController::SeatInteractUnitAt(const FVector2D& At, uint64 Skip, FEISeatInteractUnit& Out) const
{
    // FieldCrosshairUnit's guest primitive (CL-460): the replica the authority shows at the point (HUDUnitAt: a row this
    // seat may inspect, so a visible one; Skip never picked), with the authority's facts for this player: whom it may
    // talk to, the lootable trait and a fall it may revive. The point and the skip are the shared rule's (this had read
    // the centre itself and asked its row's visible flag a second time).
    auto* Self = const_cast<AEICoopSessionPlayerController*>(this);
    const int64 Target = HUDUnitAt(float(At.X), float(At.Y), int64(Skip));
    const auto* View = Target ? Self->HUDView(Target) : nullptr;
    if (!View) return false;
    using Trait = ei::unitview::TargetTrait;
    Out.Unit = uint64(Target);
    Out.Body = HUDSubject(Target);
    Out.Feet = FVector(View->feet[0], View->feet[1], View->feet[2]);
    Out.bAlive = View->alive;
    Out.bTalkable = View->alive && GuestState.Talkable.Contains(Target);
    Out.bLootable = (View->targetTraits & ei::unitview::trait(Trait::Lootable)) != 0 && FieldMayLoot(View->bodyOwner);
    Out.bRevivable = !View->alive && Self->GuestCanRevive(*View);
    return true;
}

void AEICoopSessionPlayerController::SeatShownLoot(TArray<FEISeatInteractUnit>& Out) const
{
    auto* Self = const_cast<AEICoopSessionPlayerController*>(this);
    using Trait = ei::unitview::TargetTrait;
    for (int64 Id : HUDSubjects())
    {
        const auto* Body = Self->HUDView(Id);
        if (Id == GuestDirect.Entity || !Body || !Body->visible || Body->alive
            || !(Body->targetTraits & ei::unitview::trait(Trait::Lootable)) || !FieldMayLoot(Body->bodyOwner)) continue;
        AActor* Shown = HUDSubject(Id);
        EIUnitView::Presentation Seen;
        if (!EIUnitView::ReadPresentation(Shown, Seen) || !Seen.Visible) continue;
        FEISeatInteractUnit& Loot = Out.AddDefaulted_GetRef();
        Loot.Unit = uint64(Id);
        Loot.Body = Shown;
        Loot.Feet = Seen.Feet;
        Loot.bLootable = true;
    }
}

bool AEICoopSessionPlayerController::SeatDirectInteractStop()
{
    // Transport: the steer ends with the direct-move stop, never an ordinary stop order.
    ei::coop::Command Stop;
    Stop.action = ei::coop::Action::DirectMove;
    Stop.actor = uint64(GuestDirect.Entity);
    Stop.aim = -1;
    if (!DispatchHUDRequest(Stop)) return false;
    GuestDirect.WaitNeutral = true;
    GuestDirect.SentSteer = FVector2D::ZeroVector;
    return true;
}

bool AEICoopSessionPlayerController::SeatInteractUnit(uint64 Unit, AActor* Body)
{
    return FieldOrderOn(Unit, Body, false, false, false);  // the host's OrderOn(Target, false, false, false) (CL-338)
}

bool AEICoopSessionPlayerController::SeatInteractLever(AEILever& Lever)
{
    GuestUseLever(Lever, false, false);  // use_lever for the selection, as the host's OrderLeverUse
    return true;
}

bool AEICoopSessionPlayerController::SeatInteractExit(int32 Exit, const FVector& At)
{
    // Transport: the authority decides with the host's own rule (EICoopCommandFacade ExitPlan, ei::controls::
    // exitInteraction): a closed exit refused, arming it from inside, else the approach.
    ei::coop::Command Move;
    Move.action = ei::coop::Action::Move;
    Move.actor = uint64(GuestDirect.Entity);
    Move.aim = Exit;
    Move.x = At.X / 100.;
    Move.y = -At.Y / 100.;
    return SubmitHUD(Move);
}
