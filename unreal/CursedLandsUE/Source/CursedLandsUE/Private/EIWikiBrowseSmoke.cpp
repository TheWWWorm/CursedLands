#include "EIWikiBrowseSmoke.h"
#include "EIWiki.h"
#include "Engine/World.h"
#include "Containers/Ticker.h"
#include "Dom/JsonObject.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/PlatformMisc.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "UnrealClient.h"

void EIWikiBrowseSmoke::Baseline(UWorld* World)
{
 FString Output;if(!FParse::Value(FCommandLine::Get(),TEXT("EIWikiBrowseBaseline="),Output))return;
 static bool Started=false;if(Started)return;Started=true;
 struct FWikiBrowseBaselineState
 {
  TWeakObjectPtr<UWorld> World;FString Output;double Start=FPlatformTime::Seconds();int Step=0;
  bool Opened=false,Paused=false;TArray<FString> Results;
 };
 const auto State=MakeShared<FWikiBrowseBaselineState>();State->World=World;State->Output=Output;
 FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([State](float)
 {
  auto* W=State->World.Get();if(!W || W->bIsTearingDown || !FSlateApplication::IsInitialized())return false;
  if(FPlatformTime::Seconds()-State->Start<8+State->Step*2)return true;
  auto* P=EIWiki::Panel(W);if(!P)return false;
  switch(State->Step++)
  {
  case 0:
   FSlateApplication::Get().SetAllUserFocusToGameViewport();
   FSlateApplication::Get().ProcessKeyDownEvent(FKeyEvent(EKeys::F7,FModifierKeysState(),0,false,0,0));break;
  case 1:
   State->Opened=P->IsUp();State->Paused=UGameplayStatics::IsGamePaused(W);
   P->CategoryAt(6);P->Filter(TEXT("swrod"));break;
  case 2:
   State->Results=P->Results;
   FScreenshotRequest::RequestScreenshot(FPaths::ChangeExtension(State->Output,TEXT(""))+TEXT("-fuzzy.png"),true,false);break;
  default:
   const auto Json=MakeShared<FJsonObject>();Json->SetBoolField(TEXT("opened"),State->Opened);Json->SetBoolField(TEXT("paused"),State->Paused);
   Json->SetBoolField(TEXT("fuzzy_search"),!State->Results.IsEmpty());Json->SetNumberField(TEXT("matches"),State->Results.Num());
   TArray<TSharedPtr<FJsonValue>> Keys;for(const auto& Key:State->Results)Keys.Add(MakeShared<FJsonValueString>(Key));Json->SetArrayField(TEXT("keys"),Keys);
   FString Text;FJsonSerializer::Serialize(Json,TJsonWriterFactory<>::Create(&Text));FFileHelper::SaveStringToFile(Text,*State->Output,FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
   P->Close();FPlatformMisc::RequestExit(false);return false;
  }
  return true;
 }));
}
