#include "EISaveGame.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Kismet/GameplayStatics.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIAstralScriptStampTest, "CursedLands.Campaign.Astral.ScriptStamp",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ServerContext | EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)

bool FEIAstralScriptStampTest::RunTest(const FString& Parameters)
{
    UEISaveGame* Old = NewObject<UEISaveGame>();
    TestFalse(TEXT("old base saves carry no LiA stamp"), Old->bScriptLiaPatch);
    FEIScriptThread OldThread;
    TestFalse(TEXT("old threads do not invent source presence"), OldThread.bSourceKnown);
    UEISaveGame* Save = NewObject<UEISaveGame>();
    Save->CampaignId = TEXT("lost_in_astral");
    Save->bScriptState = true;
    Save->bScriptLiaPatch = true;
    Save->ScriptLiaPatchRevision = 1;
    Save->ScriptLiaPatchScript = TEXT("fbfc07a397998d98110f6671bfbceff2677b7523ceab907e2ea78aa11ca5892e");
    FEIScriptThread& Thread = Save->ScriptThreads.AddDefaulted_GetRef();
    Thread.Name = TEXT("WorldScript"); Thread.Source = TEXT("q:z1q1"); Thread.bSourceKnown = true;
    Thread.bSleeping = true; Thread.SleepTicks = 7; Thread.WaitLeft = 0.25; Thread.PollLeft = 0.02;
    Thread.Frames.Add({3, true, TEXT("loop"), {11, 12}, 1});
    TArray<uint8> Bytes;
    if (!TestTrue(TEXT("actual native SaveGame serialization"), UGameplayStatics::SaveGameToMemory(Save, Bytes))) return false;
    const UEISaveGame* Restored = Cast<UEISaveGame>(UGameplayStatics::LoadGameFromMemory(Bytes));
    if (!TestNotNull(TEXT("actual native SaveGame reload"), Restored)) return false;
    TestTrue(TEXT("migration stamp survives restart"), Restored->bScriptLiaPatch);
    TestEqual(TEXT("revision survives restart"), Restored->ScriptLiaPatchRevision, 1);
    TestEqual(TEXT("canonical script identity survives restart"), Restored->ScriptLiaPatchScript, Save->ScriptLiaPatchScript);
    if (!TestEqual(TEXT("thread count"), Restored->ScriptThreads.Num(), 1)) return false;
    const FEIScriptThread& Loaded = Restored->ScriptThreads[0];
    TestTrue(TEXT("source presence survives restart"), Loaded.bSourceKnown);
    TestEqual(TEXT("side quest WorldScript is retained"), Loaded.Source, Thread.Source);
    TestEqual(TEXT("sleep progress is retained"), Loaded.SleepTicks, Thread.SleepTicks);
    TestEqual(TEXT("wait is retained"), Loaded.WaitLeft, Thread.WaitLeft);
    if (!TestEqual(TEXT("loop frame count"), Loaded.Frames.Num(), 1)) return false;
    TestEqual(TEXT("frame address is retained"), Loaded.Frames[0].I, 3);
    TestEqual(TEXT("loop position is retained"), Loaded.Frames[0].K, 1);
    TestTrue(TEXT("loop group is retained"), Loaded.Frames[0].Items == Thread.Frames[0].Items);
    return true;
}
#endif
