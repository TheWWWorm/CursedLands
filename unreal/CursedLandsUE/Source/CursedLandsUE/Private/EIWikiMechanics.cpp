// Separate mechanics compilation keeps campaign/reference readers independent
// of the encyclopedia's Slate owner. No process-global widget is retained here.
#include "EIWikiMechanics.h"
THIRD_PARTY_INCLUDES_START
#include "EIFormats_wikimechanics.cpp"
THIRD_PARTY_INCLUDES_END

#include "EIWiki.h"
#include "EIWikiReference.h"
#include "EIGameData.h"
#include "EIGameplaySettings.h"
#include "EIText.h"
#include "Containers/Ticker.h"
#include "Dom/JsonObject.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/PlatformMisc.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "UnrealClient.h"

namespace {
void WikiMechanicsScrollValues(SEIWiki& Panel)
{
 const FGeometry& Geometry=Panel.GetCachedGeometry();
 const FVector2D Size=Geometry.GetLocalSize();
 const FVector2D At=Geometry.LocalToAbsolute(FVector2D(Size.X*.8,Size.Y*.6));
 const TSet<FKey> Buttons;
 // The normal article wheel handler; no system cursor movement or confinement.
 Panel.OnMouseWheel(Geometry,FPointerEvent(0,At,At,Buttons,EKeys::Invalid,-100.f,FModifierKeysState()));
}
}

void EIWikiMechanics::SmokeStart(UWorld* World)
{
 FString Output;
 if(!FParse::Value(FCommandLine::Get(),TEXT("EIWikiMechanicsSmoke="),Output)) return;
 static bool Started=false;if(Started) return;Started=true;
 struct FWikiMechanicsSmokeState {
  TWeakObjectPtr<UWorld> World;
  FString Output;
  TSharedRef<FJsonObject> Articles=MakeShared<FJsonObject>();
  ei::play::Tuning LiveTuning;
  double Start=FPlatformTime::Seconds();
  int32 Step=0,Count=0;
  bool Opened=false,Closed=false,PausedBefore=false;
 };
 const auto State=MakeShared<FWikiMechanicsSmokeState>();State->World=World;State->Output=Output;
 FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([State](float)
 {
  UWorld* W=State->World.Get();
  if(!W || W->bIsTearingDown || !FSlateApplication::IsInitialized()) return false;
  if(FPlatformTime::Seconds()-State->Start<8+State->Step*2) return true;
  SEIWiki* Panel=EIWiki::Panel(W);if(!Panel) return false;
  const FString Base=FPaths::ChangeExtension(State->Output,TEXT(""));
  const auto Shot=[&](const TCHAR* Stage){FScreenshotRequest::RequestScreenshot(Base+TEXT("-")+Stage+TEXT(".png"),true,false);};
  const auto Capture=[&](const TCHAR* Topic){State->Articles->SetStringField(Topic,FString::Join(Panel->ArticleLines,TEXT("\n")));};
  switch(State->Step++) {
  case 0:
   State->PausedBefore=UGameplayStatics::IsGamePaused(W);State->LiveTuning=ei::play::tuning();
   FSlateApplication::Get().SetAllUserFocusToGameViewport();
   FSlateApplication::Get().ProcessKeyDownEvent(FKeyEvent(EKeys::F7,FModifierKeysState(),0,false,0,0));
   FSlateApplication::Get().ProcessKeyUpEvent(FKeyEvent(EKeys::F7,FModifierKeysState(),0,false,0,0));
   State->Opened=Panel->IsUp();break;
  case 1:
   Panel->Filter(TEXT(""));Panel->CategoryAt(11);State->Count=Panel->Results.Num();
   Panel->Navigate(TEXT("mechanics/melee"));Shot(TEXT("melee"));break;
  case 2:Capture(TEXT("melee"));Panel->Navigate(TEXT("mechanics/armor"));Shot(TEXT("armor"));break;
  case 3:Capture(TEXT("armor"));Panel->Navigate(TEXT("mechanics/magic"));Shot(TEXT("magic"));break;
  case 4:Capture(TEXT("magic"));WikiMechanicsScrollValues(*Panel);Shot(TEXT("magic-values"));break;
  case 5:Panel->Navigate(TEXT("mechanics/crafting"));Shot(TEXT("crafting"));break;
  case 6:Capture(TEXT("crafting"));Panel->Navigate(TEXT("mechanics/attributes"));Shot(TEXT("attributes"));break;
  case 7:Capture(TEXT("attributes"));WikiMechanicsScrollValues(*Panel);Shot(TEXT("attributes-values"));break;
  case 8:
   FSlateApplication::Get().ProcessKeyDownEvent(FKeyEvent(EKeys::Escape,FModifierKeysState(),0,false,0,0));
   State->Closed=!Panel->IsUp();Shot(TEXT("closed"));break;
  case 9:
  {
   const auto Json=MakeShared<FJsonObject>();Json->SetObjectField(TEXT("articles"),State->Articles);
   Json->SetBoolField(TEXT("f7_opened"),State->Opened);Json->SetBoolField(TEXT("escape_closed"),State->Closed);
   Json->SetBoolField(TEXT("pause_restored"),UGameplayStatics::IsGamePaused(W)==State->PausedBefore);
   Json->SetNumberField(TEXT("mechanics_count"),State->Count);Json->SetStringField(TEXT("language"),EIText::Language());
   Json->SetNumberField(TEXT("armor_formula"),UEIGameplaySettings::ArmorFormulaNow());
   const auto& Live=ei::play::tuning();
   Json->SetBoolField(TEXT("live_tuning_unchanged"),Live.hpVal==State->LiveTuning.hpVal && Live.mpVal==State->LiveTuning.mpVal
    && Live.backstabAdd==State->LiveTuning.backstabAdd);
   if(auto* Data=UEIGameDataSubsystem::Get(W);Data && Data->IsOpen())
    Json->SetStringField(TEXT("campaign"),UTF8_TO_TCHAR(EIWikiReference::Campaign(Data->Game()).c_str()));
   FString Text;FJsonSerializer::Serialize(Json,TJsonWriterFactory<>::Create(&Text));
   FFileHelper::SaveStringToFile(Text,*State->Output);FPlatformMisc::RequestExit(false);return false;
  }
  }
  return true;
 }));
}
