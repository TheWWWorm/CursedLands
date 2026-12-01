#if WITH_DEV_AUTOMATION_TESTS
#include "EIGraphicsHotCVars.h"
#include "EICameraPawn.h"
#include "EIDaylightSubsystem.h"
#include "EIHeroLights.h"
#include "EIMapActor.h"
#include "EIPlayGameMode.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/Texture2D.h"
#include "GameFramework/PlayerController.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/Guid.h"
#include "Misc/Parse.h"
#include "Misc/ScopeExit.h"
#include "RHIGPUReadback.h"
#include "RenderingThread.h"
#include "TextureResource.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIGraphicsHotCVarTest,"CursedLands.Development.Rendering.GraphicsHotCVarCache",
 EAutomationTestFlags::EditorContext|EAutomationTestFlags::ClientContext|EAutomationTestFlags::ServerContext|EAutomationTestFlags::CommandletContext|EAutomationTestFlags::EngineFilter)
bool FEIGraphicsHotCVarTest::RunTest(const FString&)
{
 auto& CM=IConsoleManager::Get();const FString Base=TEXT("ei.Tests.GraphicsHotCVarCache.")+FGuid::NewGuid().ToString(EGuidFormats::Digits);const FString A=Base+TEXT(".A"),B=Base+TEXT(".B");
 ON_SCOPE_EXIT{CM.UnregisterConsoleObject(*A,false);CM.UnregisterConsoleObject(*B,false);};
 const void* Owner=nullptr;
 {
  EIGraphicsSettings::detail::FHotCVars Cache(*A,*B);Owner=&Cache;
  const auto Read=[this,&Cache](int32 I){const auto* Live=Cache.Get(I);TestNotNull(TEXT("registered value remains readable"),Live);return Live?Live->GetInt():MIN_int32;};
  const auto Flag=[this,&Cache](EConsoleVariableFlags F){const auto* Live=Cache.Get(0);TestNotNull(TEXT("registered flags remain readable"),Live);return Live && Live->TestFlags(F);};
  TestNull(TEXT("missing first name is not permanently cached"),Cache.Get(0));
  auto* V=CM.RegisterConsoleVariable(*A,0,TEXT("Owned temporary lifecycle test"),ECVF_Default);if(!TestNotNull(TEXT("owned test registration succeeded"),V))return false;
  TestEqual(TEXT("late appearance reaches the live variable"),Cache.Get(0),V);const uint32 Warm=Cache.LookupCount(0);
  for(int32 I=0;I<2000;++I)TestEqual(TEXT("registered handle remains current"),Cache.Get(0),V);
  TestEqual(TEXT("2000 reads perform no additional registry lookup"),Cache.LookupCount(0),Warm);
  AddInfo(FString::Printf(TEXT("2000 registered reads; additional registry lookups=%u"),Cache.LookupCount(0)-Warm));
  V->Set(1,ECVF_SetByCode);TestEqual(TEXT("live value changed on cached handle"),Read(0),1);
  V->Set(0,ECVF_SetByCode);TestEqual(TEXT("live value changes back"),Read(0),0);
  V->SetFlags(ECVF_Cheat);TestTrue(TEXT("live flags are not snapshotted"),Flag(ECVF_Cheat));V->ClearFlags(ECVF_Cheat);
  TestFalse(TEXT("cleared flags remain live"),Flag(ECVF_Cheat));
  V->SetFlags(ECVF_CreatedFromIni);TestNull(TEXT("new ini-placeholder flag invalidates a cached handle"),Cache.Get(0));V->ClearFlags(ECVF_CreatedFromIni);TestEqual(TEXT("clearing placeholder flag is observed immediately"),Cache.Get(0),V);
  V->SetFlags(ECVF_Unregistered);TestNull(TEXT("live unregistered flag is never accepted"),Cache.Get(0));V->ClearFlags(ECVF_Unregistered);TestEqual(TEXT("registration flag restoration is observed"),Cache.Get(0),V);
  CM.UnregisterConsoleObject(*A,false);TestNull(TEXT("release unregister invalidates before freed object is read"),Cache.Get(0));
  V=CM.RegisterConsoleVariable(*A,9,TEXT("Owned replacement"),ECVF_Default);TestEqual(TEXT("new object after removal is reacquired"),Read(0),9);
  CM.UnregisterConsoleObject(*A,true);TestNull(TEXT("keep-state unregister is unavailable"),Cache.Get(0));
  V=CM.RegisterConsoleVariable(*A,77,TEXT("Owned keep-state replacement"),ECVF_Default);TestEqual(TEXT("engine keep-state value is preserved live"),Read(0),9);
  const uint32 BeforeReload=Cache.LookupCount(0);Cache.InvalidateReloadForTest();TestEqual(TEXT("reload invalidation reacquires the registered object"),Cache.Get(0),V);TestEqual(TEXT("reload completion performs one fresh lookup"),Cache.LookupCount(0),BeforeReload+1);
  TestNull(TEXT("second name also retries missing appearance"),Cache.Get(1));
  CM.RegisterConsoleVariable(*B,7,TEXT("Owned ini placeholder"),EConsoleVariableFlags(ECVF_CreatedFromIni|ECVF_Unregistered));
  TestNull(TEXT("ini placeholder never becomes a cached usable pointer"),Cache.Get(1));
  auto* Real=CM.RegisterConsoleVariable(*B,2,TEXT("Owned real registration"),ECVF_Default);TestEqual(TEXT("real registration replacing placeholder is found"),Cache.Get(1),Real);
  TestEqual(TEXT("placeholder value follows actual console manager semantics"),Read(1),7);
  TestTrue(TEXT("scoped owner has unregister subscription"),CM.OnConsoleObjectUnregistered().IsBoundToObject(Owner));
 }
 TestFalse(TEXT("destruction removes unregister subscription"),CM.OnConsoleObjectUnregistered().IsBoundToObject(Owner));
#if WITH_RELOAD
 TestFalse(TEXT("destruction removes reload subscription"),FCoreUObjectDelegates::ReloadCompleteDelegate.IsBoundToObject(Owner));
#endif
 return true;
}

namespace
{
TArray<FLinearColor> ReadVillageLightPositions(const UMaterialInstanceDynamic& Material)
{
	float Count = 0.0f;
	UTexture* BoundTexture = nullptr;
	const bool bHasTable = Material.GetScalarParameterValue(FName(TEXT("VillageLightCount")), Count) && Count > 0.0f
		&& Material.GetTextureParameterValue(FName(TEXT("VillageLightTable")), BoundTexture);
	TArray<FLinearColor> Positions;
	if (bHasTable)
	{
		const UTexture2D* Table = Cast<UTexture2D>(BoundTexture);
		const FTextureResource* Resource = Table ? Table->GetResource() : nullptr;
		if (!Resource || Table->GetSizeX() != 2 || Table->GetSizeY() != int32(Count)) return Positions;
		ENQUEUE_RENDER_COMMAND(EIReadVillageLights)([Resource, Rows = int32(Count), &Positions](FRHICommandListImmediate& Commands)
		{
			FRHITexture* Texture = Resource->GetTexture2DRHI();
			if (!Texture || Texture->GetFormat() != PF_A32B32G32R32F) return;
			FRHIGPUTextureReadback Readback(TEXT("EIVillageLights"));
			Readback.EnqueueCopy(Commands, Texture);
			Commands.BlockUntilGPUIdle();
			int32 Pitch = 0, Height = 0;
			const FLinearColor* Data = static_cast<const FLinearColor*>(Readback.Lock(Pitch, &Height));
			if (Data && Pitch >= 2 && Height >= Rows)
			{
				for (int32 Row = 0; Row < Rows; ++Row)
				{
					const FLinearColor Colour = Data[Row * Pitch + 1];
					if (FMath::Max3(Colour.R, Colour.G, Colour.B) > 0.01f)
						Positions.Add(Data[Row * Pitch]);
				}
			}
			if (Data) Readback.Unlock();
		});
		FlushRenderingCommands();
		return Positions;
	}
	for (int32 I = 0; I < 4; ++I)
	{
		FLinearColor Position, Colour;
		if (Material.GetVectorParameterValue(FName(*FString::Printf(TEXT("LandLight%d"), I)), Position)
			&& Material.GetVectorParameterValue(FName(*FString::Printf(TEXT("LandLightC%d"), I)), Colour)
			&& FMath::Max3(Colour.R, Colour.G, Colour.B) > 0.01f)
			Positions.Add(Position);
	}
	return Positions;
}
}

IMPLEMENT_COMPLEX_AUTOMATION_TEST(FEIVillageLightPanTest, "CursedLands.Campaign.Rendering.VillageLightPan",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)

void FEIVillageLightPanTest::GetTests(TArray<FString>& Names, TArray<FString>& Commands) const
{
	if (FParse::Param(FCommandLine::Get(), TEXT("EIVillageLightPanTest")))
	{
		Names.Add(GetBeautifiedTestName());
		Commands.Add(FString());
	}
}

bool FEIVillageLightPanTest::RunTest(const FString&)
{
	UWorld* World = GEngine && GEngine->GameViewport ? GEngine->GameViewport->GetWorld() : nullptr;
	auto* Mode = World ? World->GetAuthGameMode<AEIPlayGameMode>() : nullptr;
	auto* PC = World ? World->GetFirstPlayerController() : nullptr;
	auto* Camera = PC ? Cast<AEICameraPawn>(PC->GetPawn()) : nullptr;
	AEIMapActor* Map = Mode ? Mode->Map.Get() : nullptr;
	const auto* Daylight = World ? UEIDaylightSubsystem::Get(World) : nullptr;
	if (!TestTrue(TEXT("Gipat village play session with raster terrain lighting"), Daylight && Daylight->Zone.type == "brief" && Daylight->bRasterLit
		&& Mode && Mode->LoadedMapName() == TEXT("basegipat") && Camera && Map && Map->GetTerrainMaterial())) return false;
	for (const float CameraY : {53.0f, 65.0f, 81.0f})
	{
		ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([Camera, Map, CameraY]
		{
			Camera->Follow(nullptr);
			Camera->SetPose(FVector(6300, -CameraY * 100.0f, Map->HeightAtEI(63.0f, CameraY) * 100.0f), 0.0f, 3200.0f, 20.0f);
			return true;
		}));
		ADD_LATENT_AUTOMATION_COMMAND(FDelayedFunctionLatentCommand([this, PC, Map, CameraY]
		{
			TArray<FVector> Emitters = {FVector(7676, -6250, 482), FVector(6150, -7645, 482),
				FVector(5161, -6783, 482), FVector(5676, -5658, 482)};
			if (const auto* Hero = AEIHeroLights::Find(Map)) Hero->Positions(Emitters);
			if (!TestEqual(TEXT("four original lamps and one enabled hero light"), Emitters.Num(), 5)) return;
			int32 Width = 0, Height = 0;
			PC->GetViewportSize(Width, Height);
			const TArray<FLinearColor> Positions = ReadVillageLightPositions(*Map->GetTerrainMaterial());
			AddInfo(FString::Printf(TEXT("Camera Y %.0f: %d emitters in the terrain lighting inputs"), CameraY, Positions.Num()));
			for (const FVector& Emitter : Emitters)
			{
				FVector2D Screen = FVector2D::ZeroVector;
				const bool bProjected = PC->ProjectWorldLocationToScreen(Emitter, Screen, true);
				TestTrue(FString::Printf(TEXT("emitter at (%.0f, %.0f) projects inside the viewport (%.0f, %.0f) at camera Y %.0f"),
					Emitter.X, Emitter.Y, Screen.X, Screen.Y, CameraY),
					bProjected && Screen.X >= 0 && Screen.X < Width && Screen.Y >= 0 && Screen.Y < Height);
				TestTrue(FString::Printf(TEXT("visible light at (%.0f, %.0f) still reaches terrain at camera Y %.0f"),
					Emitter.X, Emitter.Y, CameraY), Positions.ContainsByPredicate([&](const FLinearColor& Position)
				{
					return Position.A > 0 && FVector2D(Position.R, Position.G).Equals(FVector2D(Emitter.X, Emitter.Y), 5.0f);
				}));
			}
		}, 1.0f));
	}
	return true;
}
#endif
