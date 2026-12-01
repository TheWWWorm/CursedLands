#if WITH_DEV_AUTOMATION_TESTS
#include "EIDisplayTransform.h"
#include "Materials/MaterialInterface.h"
#include "EIFormats_gfx.h"
#include "Engine/Engine.h"
#include "Engine/PostProcessVolume.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIDisplayTransformTest,"CursedLands.Development.Rendering.DisplayTransformLifecycle",
 (EAutomationTestFlags::EditorContext|EAutomationTestFlags::ClientContext|EAutomationTestFlags::ServerContext|EAutomationTestFlags::CommandletContext)|EAutomationTestFlags::EngineFilter)
bool FEIDisplayTransformTest::RunTest(const FString& Parameters)
{
 using namespace EIDisplayTransform;
 for(int32 Mode:{-1,0,1,4})TestFalse(TEXT("off GI unsupported or unknown algorithm keeps linear display"),TracedOutput(Mode,false,false));
 for(int32 Mode:{2,3})TestTrue(TEXT("both actual NvRTX PT algorithms select curve"),TracedOutput(Mode,false,false));
 TestTrue(TEXT("actual progressive view selects curve"),TracedOutput(0,true,false));
 TestTrue(TEXT("progressive CLI startup remains compatible"),TracedOutput(0,false,true));
 const FPostProcessSettings Defaults;
 const float ExpectedBase=10.f-ei::gfx::cameraEV100(Defaults.DepthOfFieldFstop,Defaults.CameraShutterSpeed,Defaults.CameraISO);
 const float ExpectedPT=ExpectedBase+FMath::Log2(1.82f);
 auto Check=[&](const TCHAR* Prefix,const FPostProcessSettings& P,bool Traced,bool KeepCurve){
  const bool Linear=!Traced&&!KeepCurve;
  TestEqual(FString(Prefix)+TEXT(" tone override"),bool(P.bOverride_ToneCurveAmount),Linear);
  TestEqual(FString(Prefix)+TEXT(" gamut override"),bool(P.bOverride_ExpandGamut),Linear);
  TestEqual(FString(Prefix)+TEXT(" blue override"),bool(P.bOverride_BlueCorrection),Linear);
  TestEqual(FString(Prefix)+TEXT(" tone"),P.ToneCurveAmount,Linear?0.f:Defaults.ToneCurveAmount);
  TestEqual(FString(Prefix)+TEXT(" gamut"),P.ExpandGamut,Linear?0.f:Defaults.ExpandGamut);
  TestEqual(FString(Prefix)+TEXT(" blue"),P.BlueCorrection,Linear?0.f:Defaults.BlueCorrection);
  TestTrue(FString(Prefix)+TEXT(" absolute exposure"),FMath::IsNearlyEqual(P.AutoExposureBias,Traced?ExpectedPT:ExpectedBase,1.e-6f));
 };
 FPostProcessSettings Settings;Settings.VignetteIntensity=.321f;Settings.DepthOfFieldFstop=32.f;
 Apply(Settings,false,false);Check(TEXT("initial off"),Settings,false,false);
 Apply(Settings,true,false);Check(TEXT("saved/live PT"),Settings,true,false);
 for(int32 Repeat=0;Repeat<1000;++Repeat)Apply(Settings,true,false);
 Check(TEXT("1000 repeated PT refreshes"),Settings,true,false);
 Apply(Settings,false,false);Check(TEXT("Off/rollback"),Settings,false,false);
 for(int32 Repeat=0;Repeat<1000;++Repeat)Apply(Settings,false,false);
 Check(TEXT("1000 repeated Off refreshes"),Settings,false,false);
 Apply(Settings,false,true);Check(TEXT("EIToneCurve conventional"),Settings,false,true);
 Apply(Settings,true,true);Check(TEXT("EIToneCurve PT"),Settings,true,true);
 TestEqual(TEXT("display does not change authored vignette"),Settings.VignetteIntensity,.321f);
 TestEqual(TEXT("DOF lens preserved and never feeds manual display exposure"),Settings.DepthOfFieldFstop,32.f);
 if(!TestNotNull(TEXT("native engine world-context owner"),GEngine))return false;
 const auto Init=UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
 auto A=UWorld::CreateWorld(EWorldType::Game,false,NAME_None,nullptr,true,ERHIFeatureLevel::Num,&Init);
 auto B=UWorld::CreateWorld(EWorldType::Game,false,NAME_None,nullptr,true,ERHIFeatureLevel::Num,&Init);
 if(!TestTrue(TEXT("actual isolated display worlds"),A&&B))return false;
 GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(A);GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(B);
 ON_SCOPE_EXIT {for(UWorld* World:{A,B}){if(World->HasBegunPlay())World->EndPlay(EEndPlayReason::Quit);World->DestroyWorld(false);GEngine->DestroyWorldContext(World);}};
 auto Owned=A->SpawnActor<APostProcessVolume>();auto Other=A->SpawnActor<APostProcessVolume>();auto Foreign=B->SpawnActor<APostProcessVolume>();
 if(!TestTrue(TEXT("actual owned unrelated and foreign post volumes"),Owned&&Other&&Foreign))return false;
 Initialize(Owned);Initialize(Foreign);Initialize(Owned);
 TestEqual(TEXT("initialization is idempotent ownership"),Owned->Tags.Num(),1);
 Other->Settings.AutoExposureBias=7.25f;Other->Settings.ToneCurveAmount=.123f;Other->Settings.bOverride_ToneCurveAmount=true;
 Foreign->Settings.AutoExposureBias=-3.5f;Foreign->Settings.ToneCurveAmount=.789f;
 ApplyToOwnedVolumes(A,false,false);Check(TEXT("owned Off"),Owned->Settings,false,false);
 ApplyToOwnedVolumes(A,true,false);Check(TEXT("owned saved/live PT"),Owned->Settings,true,false);
 ApplyToOwnedVolumes(A,false,false);Check(TEXT("owned rollback"),Owned->Settings,false,false);
 TestEqual(TEXT("unrelated volume exposure untouched"),Other->Settings.AutoExposureBias,7.25f);
 TestEqual(TEXT("unrelated volume curve untouched"),Other->Settings.ToneCurveAmount,.123f);
 TestTrue(TEXT("unrelated override untouched"),Other->Settings.bOverride_ToneCurveAmount!=0);
 TestEqual(TEXT("foreign owned volume exposure untouched"),Foreign->Settings.AutoExposureBias,-3.5f);
 TestEqual(TEXT("foreign owned volume curve untouched"),Foreign->Settings.ToneCurveAmount,.789f);
 // Actual sampled modes own global contrast/saturation and FilmToe; exposure logic above
 // is unchanged. Preserve even nonidentity authored values and asymmetric flags.
 for(int32 Mode:{-1,0,1,4})TestFalse(TEXT("unsupported Off GI do not select mild grade"),SampledGradeMode(Mode));
 for(int32 Mode:{2,3})TestTrue(TEXT("both actual sampled PT modes select mild grade"),SampledGradeMode(Mode));
 auto& Grade=Owned->Settings;Grade.ColorContrast=FVector4(.8,.9,1.1,.77);Grade.ColorSaturation=FVector4(.7,.6,.5,.81);Grade.bOverride_ColorContrast=true;Grade.bOverride_ColorSaturation=false;
 const FVector4 OriginalContrast=Grade.ColorContrast,OriginalSaturation=Grade.ColorSaturation;
 Grade.ColorGamma=FVector4(1.1,1.2,1.3,.87);Grade.FilmToe=.43f;Grade.bOverride_FilmToe=false;Grade.FilmSlope=.76f;
 Other->Settings.FilmToe=.23f;Other->Settings.bOverride_FilmToe=true;Foreign->Settings.FilmToe=.73f;Foreign->Settings.bOverride_FilmToe=true;
 Other->Settings.ColorContrast=FVector4(.1,.2,.3,.4);Other->Settings.bOverride_ColorContrast=true;Foreign->Settings.ColorSaturation=FVector4(.4,.3,.2,.1);Foreign->Settings.bOverride_ColorSaturation=true;
 // With M_EIPathTraceTonemap in the project the sampled modes take the remake's curve instead of the grade.
 UMaterialInterface* AgX=LoadObject<UMaterialInterface>(nullptr,TEXT("/Game/EI/M_EIPathTraceTonemap.M_EIPathTraceTonemap"),nullptr,LOAD_NoWarn|LOAD_Quiet);
 auto CheckGrade=[&](bool ActiveIn){
  const bool Curve=ActiveIn&&AgX;const bool Active=ActiveIn&&!AgX;
  TestEqual(TEXT("the curve is a blendable only while sampled"),Grade.WeightedBlendables.Array.ContainsByPredicate([&](const FWeightedBlendable& B){return AgX&&B.Object==AgX;}),Curve);
  if(Curve){
   TestEqual(TEXT("no engine curve under the remake's"),Grade.ToneCurveAmount,0.f);
   TestTrue(TEXT("the remake's exposure"),FMath::IsNearlyEqual(Grade.AutoExposureBias,ExpectedBase+FMath::Log2(ei::gfx::AgXExposure),1.e-6f));
  }else Check(TEXT("owned grade preserves calibrated exposure/profile"),Grade,Active,false);
  TestTrue(TEXT("grade absolute contrast or exact baseline"),Grade.ColorContrast==(Active?FVector4(1,1,1,1.0):OriginalContrast));
  TestTrue(TEXT("grade absolute saturation or exact baseline"),Grade.ColorSaturation==(Active?FVector4(1,1,1,.74):OriginalSaturation));
  TestTrue(TEXT("grade original contrast override restored"),Grade.bOverride_ColorContrast!=0);
  TestEqual(TEXT("grade original saturation override restored"),bool(Grade.bOverride_ColorSaturation),Active);
  TestTrue(TEXT("grade leaves custom gamma untouched"),Grade.ColorGamma==FVector4(1.1,1.2,1.3,.87));TestEqual(TEXT("grade owns toe or restores custom baseline exactly"),Grade.FilmToe,Active?.52f:.43f);TestEqual(TEXT("grade owns toe flag or restores original disabled flag"),bool(Grade.bOverride_FilmToe),Active);TestEqual(TEXT("grade leaves custom slope untouched"),Grade.FilmSlope,.76f);
 };
 ApplyToOwnedVolumes(A,true,false,SampledGradeMode(2));CheckGrade(true);
 for(int32 Repeat=0;Repeat<1000;++Repeat)ApplyToOwnedVolumes(A,true,false,SampledGradeMode(3));CheckGrade(true);
 TestTrue(TEXT("1000 refreshes never compound .74 to .55"),AgX || (Grade.ColorContrast.W==1.0 && Grade.ColorSaturation.W==.74));
 Initialize(Owned); // Repeated ownership must not replace an active saved baseline.
 // Initialize reads real hardware mode; reenter explicitly regardless of it.
 ApplyToOwnedVolumes(A,true,false,true);CheckGrade(true);
 ApplyToOwnedVolumes(A,false,false,SampledGradeMode(0));CheckGrade(false);
 for(int32 Repeat=0;Repeat<1000;++Repeat)ApplyToOwnedVolumes(A,false,false,SampledGradeMode(1));CheckGrade(false);
 ApplyToOwnedVolumes(A,true,false,true);ApplyToOwnedVolumes(A,false,false,false);CheckGrade(false);
 Grade.ColorContrast=FVector4(.9,.8,.7,.66);Grade.bOverride_ColorContrast=false;Grade.FilmToe=.67f;Grade.bOverride_FilmToe=true;
 ApplyToOwnedVolumes(A,true,false,true);ApplyToOwnedVolumes(A,false,false,false);
 TestEqual(TEXT("new authored toe survives saved/live PT reentry and rollback"),Grade.FilmToe,.67f);TestTrue(TEXT("new authored enabled toe flag survives rollback"),Grade.bOverride_FilmToe!=0);
 TestTrue(TEXT("new authored inactive baseline survives PT reentry"),Grade.ColorContrast==FVector4(.9,.8,.7,.66));TestFalse(TEXT("new authored override survives PT reentry"),Grade.bOverride_ColorContrast!=0);
 TestTrue(TEXT("unrelated color/flag untouched"),Other->Settings.ColorContrast==FVector4(.1,.2,.3,.4) && Other->Settings.bOverride_ColorContrast);
 TestTrue(TEXT("foreign world owned color/flag untouched"),Foreign->Settings.ColorSaturation==FVector4(.4,.3,.2,.1) && Foreign->Settings.bOverride_ColorSaturation);
 TestEqual(TEXT("unrelated volume toe untouched"),Other->Settings.FilmToe,.23f);TestTrue(TEXT("unrelated volume toe flag untouched"),Other->Settings.bOverride_FilmToe!=0);
 TestEqual(TEXT("foreign world owned toe untouched"),Foreign->Settings.FilmToe,.73f);TestTrue(TEXT("foreign world owned toe flag untouched"),Foreign->Settings.bOverride_FilmToe!=0);
 ApplyToOwnedVolumes(nullptr,true,false);
 return true;
}
#endif
