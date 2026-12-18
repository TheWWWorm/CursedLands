#if WITH_DEV_AUTOMATION_TESTS
#include "EICoopTypes.h"
#include "EICoopViewWire.h"
#include "Misc/AutomationTest.h"
#include "UObject/CoreNet.h"

// The packed motion row (FEICoopMotion::NetSerialize): every field survives the wire, Feet to well under a
// millimetre, and a walking unit's row stays far below the 168 bytes the property-by-property form took in
// the 2026-11-19 battle check (a big fight at 2x posed each unit only about five times a second).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopMotionWireTest, "CursedLands.Coop.Replica.PackedMotionRow",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext |
     EAutomationTestFlags::ServerContext | EAutomationTestFlags::CommandletContext) |
     EAutomationTestFlags::EngineFilter)
bool FEICoopMotionWireTest::RunTest(const FString& Parameters)
{
    const auto RoundTrip = [this](const FEICoopMotion& In, FEICoopMotion& Out, int32& Bytes)
    {
        FNetBitWriter Writer(nullptr, 65536);
        FEICoopMotion Copy = In;
        bool bSaved = true;
        Copy.NetSerialize(Writer, nullptr, bSaved);
        Bytes = int32((Writer.GetNumBits() + 7) / 8);
        FNetBitReader Reader(nullptr, Writer.GetData(), Writer.GetNumBits());
        bool bLoaded = true;
        Out.NetSerialize(Reader, nullptr, bLoaded);
        return bSaved && bLoaded && !Writer.IsError() && !Reader.IsError() && Reader.AtEnd();
    };

    FEICoopMotion Walk;
    Walk.Entity = 48213; Walk.MetadataVersion = 7; Walk.Visible = true;
    Walk.Feet = FVector(183456.25, -97211.5, 3412.75); Walk.Yaw = -137.5f; Walk.Stance = 1;
    Walk.HP = 41.5f; Walk.Mana = 12.f; Walk.Clip = TEXT("walk"); Walk.Pose = .375f; Walk.Rate = 1.f;
    Walk.Gait.Clip = TEXT("walk"); Walk.Gait.Angle = 12.f; Walk.Gait.Speed = 412.f; Walk.Gait.ClockScale = 2.f;
    Walk.Gait.Moving = true; Walk.Gait.Stride = true; Walk.Gait.Pose.phase = .25f; Walk.Gait.Pose.weight = 1.f;
    Walk.HostTime = 81234.0166666; Walk.AttackReady = true; Walk.DirectContacts = 3;
    FEICoopMotion Back;
    int32 Bytes = 0;
    if (!TestTrue(TEXT("walking row round-trips"), RoundTrip(Walk, Back, Bytes))) return false;
    TestTrue(TEXT("walking row is packed"), Bytes <= 100);
    TestEqual(TEXT("bytes match MotionBytes"), int32(EICoopViewWire::MotionBytes(Walk)), Bytes);
    TestTrue(TEXT("feet within a millimetre"), Back.Feet.Equals(Walk.Feet, .1));
    FEICoopMotion Expected = Walk; Expected.Feet = Back.Feet;
    TestTrue(TEXT("every other field equal"), EICoopViewWire::SameMotionState(Expected, Back) && Back.HostTime == Walk.HostTime
        && Back.Pose == Walk.Pose && Back.Gait.Identical(&Walk.Gait, 0));

    // The rarer fields: a body, a slowed clip, an eye-idle clip, a non-ASCII name, a revival, a dead unit.
    FEICoopMotion Rare = Walk;
    Rare.HasBody = true; Rare.Body[2].Health = 3.5f; Rare.Body[5].State = 2; Rare.Rate = .5f;
    Rare.EyeIdleClip = TEXT("idle2"); Rare.Clip = TEXT("smré"); Rare.ReviveStep = 4; Rare.Dead = true; Rare.InActionClip = true;
    Rare.Steers = false;
    Rare.Visible = false;
    if (!TestTrue(TEXT("rare row round-trips"), RoundTrip(Rare, Back, Bytes))) return false;
    Expected = Rare; Expected.Feet = Back.Feet;
    TestFalse(TEXT("a leader the stick may not walk"), Back.Steers);
    TestTrue(TEXT("rare fields equal"), EICoopViewWire::SameMotionState(Expected, Back) && Back.Pose == Rare.Pose);

    // ONE-7f913f9: a unit the fog takes is hidden *and* fogged, so the guest fades it out as the host does. The packed
    // row once dropped Fogged, and every guest popped the unit away.
    FEICoopMotion Fogged = Walk;
    Fogged.Visible = false; Fogged.Fogged = true; Fogged.Stance = 2;
    if (!TestTrue(TEXT("fogged row round-trips"), RoundTrip(Fogged, Back, Bytes))) return false;
    TestTrue(TEXT("the fog's hide reaches the guest"), Back.Fogged && !Back.Visible);
    TestEqual(TEXT("the stance beside it is intact"), Back.Stance, uint8(2));
    Expected = Fogged; Expected.Feet = Back.Feet;
    TestTrue(TEXT("fogged row equal"), EICoopViewWire::SameMotionState(Expected, Back));
    TestEqual(TEXT("the fog bit costs no byte"), Bytes, int32(EICoopViewWire::MotionBytes(Walk)));
    Fogged.Fogged = false;
    if (!TestTrue(TEXT("script-hidden row round-trips"), RoundTrip(Fogged, Back, Bytes))) return false;
    TestFalse(TEXT("a script's hide is not the fog's"), Back.Fogged);

    // Body values without HasBody are still carried; an idle row with no gait is small.
    FEICoopMotion Idle;
    Idle.Entity = 3; Idle.MetadataVersion = 1; Idle.Body[0].Health = 1.f; Idle.Clip = TEXT("stand");
    if (!TestTrue(TEXT("idle row round-trips"), RoundTrip(Idle, Back, Bytes))) return false;
    TestEqual(TEXT("body kept without HasBody"), Back.Body[0].Health, 1.f);
    // CL-201: only the set parts travel; the parts the previous (rare) row filled are cleared on load.
    TestTrue(TEXT("unset parts read back empty"), Back.Body[2].Health == 0.f && Back.Body[5].State == 0);
    TestTrue(TEXT("idle row is small"), Bytes <= 60);
    TestEqual(TEXT("idle bytes match MotionBytes"), int32(EICoopViewWire::MotionBytes(Idle)), Bytes);

    // A hostile length is refused, not allocated.
    FNetBitWriter Bad(nullptr, 256);
    uint64 Id = 1, Version = 1; uint8 Flags = 0; float Zero = 0; uint8 Byte = 0; uint32 Huge = 1u << 30;
    Bad.SerializeIntPacked64(Id); Bad.SerializeIntPacked64(Version); Bad << Flags << Zero << Zero << Zero << Zero << Byte << Zero << Zero;
    Bad.SerializeIntPacked(Huge);
    FNetBitReader Reader(nullptr, Bad.GetData(), Bad.GetNumBits());
    FEICoopMotion Refused;
    bool bOk = true;
    Refused.NetSerialize(Reader, nullptr, bOk);
    TestFalse(TEXT("oversized clip refused"), bOk);
    return true;
}
#endif
