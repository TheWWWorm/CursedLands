#if WITH_DEV_AUTOMATION_TESTS
// PAR-ef496be: "View location" on a camp map's preview was painted with a hint but no click did anything, so a press
// went unanswered. CL-653: the press loads the location's scene (WikiPreview.load_scene, WikiScenePreview) in a world
// of its own and the preview draws it; a scene that cannot load is answered as wiki_panel.gd does: the button goes and
// the page says so.
#include "EIWiki.h"
#include "EIGameData.h"
#include "EIMapActor.h"
#include "EngineUtils.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Framework/Application/SlateApplication.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Engine/TextureRenderTarget2D.h"
#include "ImageUtils.h"
#include "Misc/App.h"
#include "RenderingThread.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIWikiViewLocationTest, "CursedLands.Wiki.Preview.ViewLocationAnswers",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext) | EAutomationTestFlags::EngineFilter)

bool FEIWikiViewLocationTest::RunTest(const FString& Parameters)
{
	UWorld* World = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (UWorld* W = Context.World(); W && W->GetGameInstance()) { World = W; break; }
	if (!TestNotNull(TEXT("game world"), World)) return false;
	UEIGameDataSubsystem* Data = World->GetGameInstance()->GetSubsystem<UEIGameDataSubsystem>();
	if (!TestTrue(TEXT("game data open"), Data && Data->IsOpen())) return false;
	if (!TestTrue(TEXT("Slate"), FSlateApplication::IsInitialized())) return false;
	const TSharedRef<SEIWiki> Wiki = SNew(SEIWiki);
	Wiki->Setup(World);
	ON_SCOPE_EXIT { Wiki->Close(); Wiki->ReleaseControls(); };
	Wiki->Open();
	if (!TestTrue(TEXT("the wiki opens"), Wiki->IsUp())) return false;
	Wiki->LastSize = FVector2f(1920, 1080);
	FString Key, Scenes;
	for (const auto& [PageKey, Page] : Wiki->Pages)
	{
		const FString K = UTF8_TO_TCHAR(PageKey.c_str());
		if (!K.StartsWith(TEXT("map/"))) continue;
		Wiki->Navigate(K);
		if (Wiki->PageNow.preview.kind == "scene") { if (Key.IsEmpty()) Key = K; Scenes += K + TEXT(" "); }
	}
	AddInfo(FString::Printf(TEXT("location scene pages: %s"), *Scenes));
	if (!Key.IsEmpty()) Wiki->Navigate(Key);
	if (!TestFalse(TEXT("a camp map with a location scene"), Key.IsEmpty())) return false;
	AddInfo(FString::Printf(TEXT("location scene page %s"), *Key));
	auto F = Wiki->Layout(Wiki->LastSize);
	if (!TestTrue(TEXT("View location is shown"), bool(F.ViewLocation.bIsValid))) return false;
	TestFalse(TEXT("no note before the press"), bool(F.UnavailableNote.bIsValid));
	const auto MapsIn = [](UWorld* W) { int32 N = 0; for (TActorIterator<AEIMapActor> It(W); It; ++It) ++N; return N; };
	const int32 PlayerMaps = MapsIn(World), Contexts = GEngine->GetWorldContexts().Num();
	Wiki->ClickAt(F.ViewLocation.GetCenter());
	F = Wiki->Layout(Wiki->LastSize);
	// CL-653: the press loads the scene (before: the note, and before PAR-ef496be nothing).
	if (!TestTrue(TEXT("the location's scene loads"), Wiki->Scene.IsValid() && Wiki->Scene->IsOpen())) return false;
	TestFalse(TEXT("no note"), bool(F.UnavailableNote.bIsValid));
	TestFalse(TEXT("the button is gone"), bool(F.ViewLocation.bIsValid));
	TestEqual(TEXT("the page stays"), Wiki->Current, Key);
	TestEqual(TEXT("the scene is the page's zone"), Wiki->Scene->ZoneId(), FString(UTF8_TO_TCHAR(Wiki->PageNow.preview.value.c_str())));
	UWorld* SceneWorld = Wiki->Scene->SceneWorld();
	TestTrue(TEXT("in a world of its own"), SceneWorld && SceneWorld != World);
	TestEqual(TEXT("the player's world gains no map"), MapsIn(World), PlayerMaps);
	TestEqual(TEXT("the scene's world holds its one map"), MapsIn(SceneWorld), 1);
	const AEIMapActor* Map = Wiki->Scene->SceneMap();
	TestTrue(TEXT("with the zone's land"), Map && Map->SizeEI().X > 0);
	int32 Scenery = 0;
	if (Map) for (const UActorComponent* C : Map->GetComponents()) if (const UInstancedStaticMeshComponent* I = Cast<UInstancedStaticMeshComponent>(C)) Scenery += I->GetInstanceCount();
	TestTrue(TEXT("and its .mob objects"), Scenery > 0);
	// WikiScenePreview: the camera above the village centre and to its south, looking down at it.
	const FVector Eye = Wiki->Scene->Eye, Centre = Wiki->Scene->Centre;
	TestTrue(TEXT("the camera is above the centre"), Eye.Z > Centre.Z && Eye.Y > Centre.Y && FMath::IsNearlyEqual(Eye.X, Centre.X));
	TestTrue(TEXT("the scene is drawn"), Wiki->Scene->Draw(FIntPoint(640, 480), 1.0f) != nullptr && Wiki->Scene->Captures == 1);
	// The picture shows the location: varied colours, not one flat fill (a capture of an empty or unlit scene).
	// Only where something renders: the editor's registered run is headless (-nullrhi), a package draws off screen.
	if (FApp::CanEverRender())
	{
	FlushRenderingCommands();
	TArray<FColor> Pixels;
	if (FTextureRenderTargetResource* Resource = Wiki->Scene->Picture()->GameThread_GetRenderTargetResource())
		Resource->ReadPixels(Pixels);
	TestEqual(TEXT("at the box's pixels"), Pixels.Num(), 640 * 480);
	int32 Lit = 0, Varied = 0;
	for (const FColor& C : Pixels)
	{
		if (C.R + C.G + C.B > 60) ++Lit;
		if (FMath::Abs(int32(C.R) - Pixels[0].R) + FMath::Abs(int32(C.G) - Pixels[0].G) + FMath::Abs(int32(C.B) - Pixels[0].B) > 24) ++Varied;
	}
	TestTrue(TEXT("most of it is lit scenery"), Lit > Pixels.Num() / 2);
	TestTrue(TEXT("and not one flat colour"), Varied > Pixels.Num() / 10);
	// The picture beside the test's log, for a look.
	if (Pixels.Num() == 640 * 480)
	{
		for (FColor& C : Pixels) C.A = 255;
		TArray64<uint8> Png;
		FImageUtils::PNGCompressImageArray(640, 480, TArrayView64<const FColor>(Pixels.GetData(), Pixels.Num()), Png);
		FFileHelper::SaveArrayToFile(Png, *(FPaths::ProjectSavedDir() / TEXT("EIWikiScene.png")));
	}
	}
	Wiki->Scene->Draw(FIntPoint(640, 480), 1.0f);
	TestEqual(TEXT("an unchanged box draws nothing again"), Wiki->Scene->Captures, 1);
	Wiki->Scene->Draw(FIntPoint(640, 480), 1.5f);
	TestEqual(TEXT("a zoom draws again"), Wiki->Scene->Captures, 2);
	TestEqual(TEXT("scroll zoom narrows or widens the view (fov 50 x zoom, 25-85)"), FEIWikiScene::FieldOfView(3.0f), 85.0f);
	Wiki->Navigate(Key);
	TestFalse(TEXT("a new visit releases the scene"), Wiki->Scene.IsValid() && Wiki->Scene->IsOpen());
	TestEqual(TEXT("and its world"), GEngine->GetWorldContexts().Num(), Contexts);
	TestTrue(TEXT("a new visit offers it again"), bool(Wiki->Layout(Wiki->LastSize).ViewLocation.bIsValid));
	// A zone whose scene cannot load is answered with the note, as before.
	Wiki->PageNow.preview.value = "no-such-zone";
	F = Wiki->Layout(Wiki->LastSize);
	Wiki->ClickAt(F.ViewLocation.GetCenter());
	F = Wiki->Layout(Wiki->LastSize);
	TestTrue(TEXT("an unloadable scene is answered with the note"), bool(F.UnavailableNote.bIsValid));
	TestFalse(TEXT("its button is gone"), bool(F.ViewLocation.bIsValid));
	TestEqual(TEXT("and leaves no world"), GEngine->GetWorldContexts().Num(), Contexts);
	return true;
}
#endif
