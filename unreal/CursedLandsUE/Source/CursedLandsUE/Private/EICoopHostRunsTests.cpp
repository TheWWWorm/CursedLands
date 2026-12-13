#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "EICoopFrontend.h"
#include "EICoopSessionIdentity.h"
#include "EICoopTypes.h"
#include "EILmp.h"
#include "EIText.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"

// PAR-fc398c1: a joiner's "The host runs" line follows the host's mode, which the host's session manifest carries
// (session.gd's lobby event, network_panel.gd _connection_text); before, the joiner's own page chose it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopHostRunsTest, "CursedLands.Coop.Frontend.HostRunsFromHostMode",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
bool FEICoopHostRunsTest::RunTest(const FString& Parameters)
{
	UWorld* World = nullptr;
	if (GEngine) for (const FWorldContext& C : GEngine->GetWorldContexts()) if (C.World() && C.World()->GetGameInstance()) { World = C.World(); break; }
	if (!TestNotNull(TEXT("a game world"), World)) return false;
	const UObject* Context = World->GetGameInstance();
	const auto* Lmp = UEILmpSubsystem::Get(Context);
	const FString Base = Lmp ? Lmp->BaseTitle(TEXT("bz1mpg")) : FString(TEXT("bz1mpg"));
	TestEqual(TEXT("an LMP host's line names its base"), UEICoopFrontend::HostRunsText(Context, TEXT("lmp:bz1mpg")),
		EIText::T(TEXT("The host runs: multiplayer game, base %s.")).Replace(TEXT("%s"), *Base));
	TestEqual(TEXT("a co-op host's line"), UEICoopFrontend::HostRunsText(Context, TEXT("coop")), EIText::T(TEXT("The host runs: co-op campaign.")));
	TestTrue(TEXT("nothing before the host's manifest arrives"), UEICoopFrontend::HostRunsText(Context, FString()).IsEmpty());
	FEICoopManifest Manifest;
	FString Error;
	if (EICoopSessionIdentity::Manifest(Context, Manifest, Error))
		TestEqual(TEXT("a host outside LMP says it runs co-op"), Manifest.Lobby, (Lmp && Lmp->Active()) ? TEXT("lmp:") + Lmp->BaseChoice : FString(TEXT("coop")));
	else AddInfo(TEXT("no session manifest here: ") + Error);
	const FString Was = EIText::Language();
	for (const FString& Lang : {FString(TEXT("ru")), FString(TEXT("de"))})
	{
		EIText::SetLanguage(Lang);
		TestNotEqual(TEXT("the LMP line is translated: ") + Lang, EIText::T(TEXT("The host runs: multiplayer game, base %s.")), FString(TEXT("The host runs: multiplayer game, base %s.")));
	}
	EIText::SetLanguage(Was);
	return true;
}
#endif
