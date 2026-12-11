#include "EIWikiPlannerSmoke.h"
#include "EIWiki.h"
#include "EIWikiPlanner.h"
#include "EIWikiPlannerText.h"
#include "EIWikiPlanJson.h"
#include "EIWikiConstructor.h"
#include "EIWikiReference.h"
#include "EIGameData.h"
#include "EIText.h"
#include "CoreGlobals.h"
#include "Containers/Ticker.h"
#include "Dom/JsonObject.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/PlatformApplicationMisc.h"
#include "HAL/PlatformMisc.h"
#include "InputCoreTypes.h"
#include "Input/HittestGrid.h"
#include "Kismet/GameplayStatics.h"
#include "Layout/WidgetPath.h"
#include "Misc/Base64.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "UnrealClient.h"
#include "Widgets/SWindow.h"
#include "Widgets/Text/STextBlock.h"
#include "Fonts/FontMeasure.h"
#include "Rendering/SlateRenderer.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBox.h"
#include "Layout/ArrangedChildren.h"

namespace {
void WikiPlannerProbeKey(const FKey& Key,bool Ctrl=false){auto& App=FSlateApplication::Get();const FModifierKeysState Mods(false,false,Ctrl,false,false,false,false,false,false);App.ProcessKeyDownEvent(FKeyEvent(Key,Mods,0,false,0,0));App.ProcessKeyUpEvent(FKeyEvent(Key,FModifierKeysState(),0,false,0,0));}
TSharedPtr<SWidget> WikiPlannerProbeTag(SWidget& Root,const FName& WidgetTag){if(Root.GetTag()==WidgetTag)return Root.AsShared();if(auto* Children=Root.GetChildren())for(int32 I=0;I<Children->Num();++I)if(auto Found=WikiPlannerProbeTag(Children->GetChildAt(I).Get(),WidgetTag))return Found;return {};}
TSharedPtr<STextBlock> WikiPlannerProbeLabel(SWidget& Root) {
 if(Root.GetType()==FName(TEXT("STextBlock")))return StaticCastSharedRef<STextBlock>(Root.AsShared());
 if(auto* Children=Root.GetChildren())for(int32 I=0;I<Children->Num();++I)if(auto Text=WikiPlannerProbeLabel(Children->GetChildAt(I).Get()))return Text;return {};
}
TSharedRef<FJsonObject> WikiPlannerProbeGeometry(const FGeometry& G) {
 const auto Local=G.GetLocalSize(),Min=G.LocalToAbsolute(FVector2D::ZeroVector),Max=G.LocalToAbsolute(Local);auto Out=MakeShared<FJsonObject>();
 Out->SetNumberField(TEXT("local_width"),Local.X);Out->SetNumberField(TEXT("local_height"),Local.Y);Out->SetNumberField(TEXT("layout_scale"),G.Scale);Out->SetNumberField(TEXT("absolute_left"),Min.X);Out->SetNumberField(TEXT("absolute_top"),Min.Y);Out->SetNumberField(TEXT("absolute_right"),Max.X);Out->SetNumberField(TEXT("absolute_bottom"),Max.Y);return Out;
}
bool WikiPlannerProbeFitsGeometry(const FGeometry& Button,const FGeometry& Text,const FVector2D& OneLine) {
 const auto Size=Text.GetLocalSize(),Min=Text.LocalToAbsolute(FVector2D::ZeroVector),Max=Text.LocalToAbsolute(OneLine),ButtonMin=Button.LocalToAbsolute(FVector2D::ZeroVector),ButtonMax=Button.LocalToAbsolute(Button.GetLocalSize());
 const double LocalPixel=1./FMath::Max(.01f,Text.Scale);
 return Size.X+LocalPixel>=OneLine.X && Size.Y<=OneLine.Y+LocalPixel && Min.X>=ButtonMin.X-1 && Min.Y>=ButtonMin.Y-1 && Max.X<=ButtonMax.X+1 && Max.Y<=ButtonMax.Y+1;
}
bool WikiPlannerProbeArrangedLabel(const SWidget& Root,const FGeometry& Geometry,FGeometry& Out) {
 if(Root.GetType()==FName(TEXT("STextBlock"))){Out=Geometry;return true;}FArrangedChildren Children(EVisibility::Visible);Root.ArrangeChildren(Geometry,Children);
 for(int32 I=0;I<Children.Num();++I)if(WikiPlannerProbeArrangedLabel(Children[I].Widget.Get(),Children[I].Geometry,Out))return true;return false;
}
bool WikiPlannerProbeArrangedWidget(const SWidget& Root,const FGeometry& Geometry,const SWidget* Target,FGeometry& Out) {
 if(&Root==Target){Out=Geometry;return true;}FArrangedChildren Children(EVisibility::Visible);Root.ArrangeChildren(Geometry,Children);
 for(int32 I=0;I<Children.Num();++I)if(WikiPlannerProbeArrangedWidget(Children[I].Widget.Get(),Children[I].Geometry,Target,Out))return true;return false;
}
bool WikiPlannerProbeLongHeaderControl(const TSharedPtr<STextBlock>& Text,float Scale,const FVector2D& OneLine,const TSharedRef<FJsonObject>& Metrics) {
 // A real wrapped localized title makes a real horizontal header taller. With
 // the same label/font/padding and sufficient width, default Fill must fail
 // while centered content must fit. This separates surplus row height from
 // clipping or automatic wrapping of the action label itself.
 // Spaces provide real wrap opportunities even for a one-word localized
 // action caption. The action itself keeps its original one-line text.
 const FString Caption=Text->GetText().ToString(),WrappedTitle=Caption+TEXT(" ")+Caption+TEXT(" ")+Caption;
 Metrics->SetStringField(TEXT("long_header_title"),WrappedTitle);
 const auto Arrange=[&](EVerticalAlignment Alignment,const TCHAR* Key,FGeometry& ButtonGeometry,FGeometry& LabelGeometry,FVector2D& TitleSize){
  TSharedPtr<SButton> Button;const auto Title=SNew(STextBlock).Text(FText::FromString(WrappedTitle)).Font(Text->GetFont()).WrapTextAt(FMath::Max(8.,OneLine.X*.45));
  const auto Header=SNew(SHorizontalBox)
   +SHorizontalBox::Slot().AutoWidth()[Title]
   +SHorizontalBox::Slot().AutoWidth()[SAssignNew(Button,SButton).HAlign(HAlign_Center).VAlign(Alignment)
    [SNew(STextBlock).Text(Text->GetText()).Font(Text->GetFont()).AutoWrapText(false)]];
  Header->SlatePrepass(Scale);TitleSize=Title->GetDesiredSize();const auto Geometry=FGeometry::MakeRoot(Header->GetDesiredSize(),FSlateLayoutTransform(Scale));
  const bool Ready=WikiPlannerProbeArrangedWidget(Header.Get(),Geometry,Button.Get(),ButtonGeometry)&&WikiPlannerProbeArrangedLabel(*Button,ButtonGeometry,LabelGeometry);
  auto Row=MakeShared<FJsonObject>();Row->SetBoolField(TEXT("arranged"),Ready);Row->SetNumberField(TEXT("wrapped_title_height"),TitleSize.Y);if(Ready){Row->SetObjectField(TEXT("button"),WikiPlannerProbeGeometry(ButtonGeometry));Row->SetObjectField(TEXT("text"),WikiPlannerProbeGeometry(LabelGeometry));}Metrics->SetObjectField(Key,Row);return Ready;
 };
 FGeometry FillButton,FillText,CenteredButton,CenteredText;FVector2D FillTitle,CenteredTitle;
 const bool FillReady=Arrange(VAlign_Fill,TEXT("long_header_fill"),FillButton,FillText,FillTitle);const bool CenteredReady=Arrange(VAlign_Center,TEXT("long_header_centered"),CenteredButton,CenteredText,CenteredTitle);
 const bool Wrapped=FillReady&&CenteredReady&&FillTitle.Y>OneLine.Y+1&&CenteredTitle.Y>OneLine.Y+1;
 const auto GlyphMin=FillText.LocalToAbsolute(FVector2D::ZeroVector),GlyphMax=FillText.LocalToAbsolute(OneLine),ButtonMin=FillButton.LocalToAbsolute(FVector2D::ZeroVector),ButtonMax=FillButton.LocalToAbsolute(FillButton.GetLocalSize());
 const bool FillOnlyUnusedHeight=FillReady&&FillText.GetLocalSize().Y>OneLine.Y+1./FMath::Max(.01f,Scale)&&FillText.GetLocalSize().X+1./FMath::Max(.01f,Scale)>=OneLine.X&&GlyphMin.X>=ButtonMin.X-1&&GlyphMin.Y>=ButtonMin.Y-1&&GlyphMax.X<=ButtonMax.X+1&&GlyphMax.Y<=ButtonMax.Y+1;
 Metrics->SetBoolField(TEXT("long_header_fill_only_unused_height"),FillOnlyUnusedHeight);
 const bool FillRejected=FillReady&&!WikiPlannerProbeFitsGeometry(FillButton,FillText,OneLine);const bool CenteredFits=CenteredReady&&WikiPlannerProbeFitsGeometry(CenteredButton,CenteredText,OneLine);
 Metrics->SetBoolField(TEXT("long_header_title_wrapped"),Wrapped);Metrics->SetBoolField(TEXT("long_header_fill_rejected"),FillRejected);Metrics->SetBoolField(TEXT("long_header_centered_fits"),CenteredFits);return Wrapped&&FillOnlyUnusedHeight&&FillRejected&&CenteredFits;
}
bool WikiPlannerProbeActionFits(const TSharedPtr<SWidget>& Button,const TSharedRef<FJsonObject>& Report,const TCHAR* Key) {
 if(!Button.IsValid())return false;const auto Text=WikiPlannerProbeLabel(*Button);if(!Text.IsValid())return false;const auto& G=Text->GetCachedGeometry();
 // Match STextBlock's full shaping/layout path and its actual prepass scale.
 // FSlateFontMeasure at scale1 is diagnostic only, not the layout oracle.
 const auto Reference=SNew(STextBlock).Text(Text->GetText()).Font(Text->GetFont()).AutoWrapText(false);Reference->SlatePrepass(G.Scale);const FVector2D OneLine=Reference->GetDesiredSize();
 const auto Simple=FSlateApplication::Get().GetRenderer()->GetFontMeasureService()->Measure(Text->GetText(),Text->GetFont());auto Metrics=MakeShared<FJsonObject>();
 Metrics->SetObjectField(TEXT("text"),WikiPlannerProbeGeometry(G));Metrics->SetObjectField(TEXT("button"),WikiPlannerProbeGeometry(Button->GetCachedGeometry()));Metrics->SetNumberField(TEXT("font_point_size"),Text->GetFont().Size);Metrics->SetNumberField(TEXT("unwrapped_layout_width"),OneLine.X);Metrics->SetNumberField(TEXT("unwrapped_layout_height"),OneLine.Y);Metrics->SetNumberField(TEXT("scale1_simple_width"),Simple.X);Metrics->SetNumberField(TEXT("scale1_simple_height"),Simple.Y);
 // A real Slate button arranged in a host half its required text width must
 // fail, including when its centered label overflows rather than wrapping.
 TSharedPtr<SButton> NarrowButton;const FVector2D NarrowSize(FMath::Max(1.,OneLine.X*.5),OneLine.Y+8);
 const auto Narrow=SNew(SBox).WidthOverride(NarrowSize.X).HeightOverride(NarrowSize.Y).Clipping(EWidgetClipping::ClipToBounds)
  [SAssignNew(NarrowButton,SButton).ContentPadding(FMargin(6,2))[SNew(STextBlock).Text(Text->GetText()).Font(Text->GetFont()).AutoWrapText(false)]];
 Narrow->SlatePrepass(G.Scale);const auto Root=FGeometry::MakeRoot(NarrowSize,FSlateLayoutTransform(G.Scale));FArrangedChildren Children(EVisibility::Visible);Narrow->ArrangeChildren(Root,Children);FGeometry LabelGeometry;
 const bool NarrowArranged=Children.Num()==1 && WikiPlannerProbeArrangedLabel(Children[0].Widget.Get(),Children[0].Geometry,LabelGeometry);const bool NarrowRejected=NarrowArranged && !WikiPlannerProbeFitsGeometry(Children[0].Geometry,LabelGeometry,OneLine);
 Metrics->SetBoolField(TEXT("narrow_control_rejected"),NarrowRejected);if(NarrowArranged){Metrics->SetObjectField(TEXT("narrow_button"),WikiPlannerProbeGeometry(Children[0].Geometry));Metrics->SetObjectField(TEXT("narrow_text"),WikiPlannerProbeGeometry(LabelGeometry));}
 const bool Fits=WikiPlannerProbeFitsGeometry(Button->GetCachedGeometry(),G,OneLine);Metrics->SetBoolField(TEXT("actual_fits"),Fits);Report->SetObjectField(Key,Metrics);const bool LongHeader=WikiPlannerProbeLongHeaderControl(Text,G.Scale,OneLine,Metrics);return Fits && NarrowRejected && LongHeader;
}
bool WikiPlannerProbeClick(const TSharedPtr<SWidget>& Widget,bool Double=false,bool Disabled=false) {
 if(!Widget.IsValid() || Widget->GetCachedGeometry().GetLocalSize().GetMin()<=0)return false;auto& App=FSlateApplication::Get();const auto Point=Widget->GetCachedGeometry().LocalToAbsolute(Widget->GetCachedGeometry().GetLocalSize()*.5);
 FWidgetPath Owner;if(!App.GeneratePathToWidgetUnchecked(Widget.ToSharedRef(),Owner))return false;auto Bubble=Owner.GetWindow()->GetHittestGrid().GetBubblePath(Point,0,false);FWidgetPath Path(MakeArrayView(Bubble));
 if(!Disabled && !Path.ContainsWidget(Widget.Get()))return false;
 if(Disabled){bool Inside=false;for(int32 I=0;I<Path.Widgets.Num();++I)Inside|=Path.Widgets[I].Widget->GetTag()==TEXT("WikiPlannerSurface");if(!Inside)return false;}
 TSet<FKey> Buttons;FPointerEvent Move(0,Point,Point,Buttons,EKeys::Invalid,0,FModifierKeysState());App.RoutePointerMoveEvent(Path,Move,true);Buttons.Add(EKeys::LeftMouseButton);FPointerEvent Down(0,Point,Point,Buttons,EKeys::LeftMouseButton,0,FModifierKeysState());
 const bool Pressed=App.RoutePointerDownEvent(Path,Down).IsEventHandled();Buttons.Reset();FPointerEvent Up(0,Point,Point,Buttons,EKeys::LeftMouseButton,0,FModifierKeysState());const bool Released=App.RoutePointerUpEvent(Path,Up).IsEventHandled();
 if(Double){const bool Repeated=App.RoutePointerDoubleClickEvent(Path,Down).IsEventHandled();App.RoutePointerUpEvent(Path,Up);return Pressed && Released && Repeated;}return Pressed && Released;
}
// The widget's middle is under the pointer's reach: on the screen, nothing over it.
bool WikiPlannerProbeHit(const TSharedPtr<SWidget>& Widget) {
 if(!Widget.IsValid() || Widget->GetCachedGeometry().GetLocalSize().GetMin()<=0)return false;auto& App=FSlateApplication::Get();const auto Point=Widget->GetCachedGeometry().LocalToAbsolute(Widget->GetCachedGeometry().GetLocalSize()*.5);
 FWidgetPath Owner;if(!App.GeneratePathToWidgetUnchecked(Widget.ToSharedRef(),Owner))return false;auto Bubble=Owner.GetWindow()->GetHittestGrid().GetBubblePath(Point,0,false);FWidgetPath Path(MakeArrayView(Bubble));
 return Path.ContainsWidget(Widget.Get());
}
void WikiPlannerProbeType(const FString& Text){WikiPlannerProbeKey(EKeys::A,true);WikiPlannerProbeKey(EKeys::BackSpace);for(TCHAR Ch:Text)FSlateApplication::Get().ProcessKeyCharEvent(FCharacterEvent(Ch,FModifierKeysState(),0,false));}
FString WikiPlannerProbeNumber(double Value){FString Out=FString::Printf(TEXT("%.3f"),Value);while(Out.EndsWith(TEXT("0")))Out.LeftChopInline(1);if(Out.EndsWith(TEXT(".")))Out.LeftChopInline(1);return Out==TEXT("-0")?TEXT("0"):Out;}
FString WikiPlannerProbeRawLink(const TSharedPtr<FJsonObject>& Input){FString Json;FJsonSerializer::Serialize(Input.ToSharedRef(),TJsonWriterFactory<>::Create(&Json));FTCHARToUTF8 Bytes(*Json);FString Encoded=FBase64::Encode(reinterpret_cast<const uint8*>(Bytes.Get()),Bytes.Length());Encoded.ReplaceInline(TEXT("+"),TEXT("-"));Encoded.ReplaceInline(TEXT("/"),TEXT("_"));while(Encoded.EndsWith(TEXT("=")))Encoded.LeftChopInline(1);return Encoded;}
bool WikiPlannerProbeAdapter(const TSharedPtr<FJsonObject>& Native,const TSharedPtr<FJsonObject>& Core,TSharedRef<FJsonObject> Report) {
 int32 NativeCount=0,CoreCount=0;bool Valid=Native.IsValid()&&Core.IsValid();
 if(Native.IsValid())for(const auto& Context:Native->Values)for(const auto& State:Context.Value->AsObject()->GetArrayField(TEXT("states"))){const auto Row=State->AsObject();const auto Decoded=EIWikiPlanJson::Decode(Row->GetStringField(TEXT("url")));Valid&=Decoded.has_value()&&EIWikiPlanJson::Encode(*Decoded)==Row->GetStringField(TEXT("encoded"));++NativeCount;}
 if(Core.IsValid())for(const auto& Context:Core->Values)for(const auto& Case:Context.Value->AsObject()->GetArrayField(TEXT("validation"))){const auto Row=Case->AsObject();const bool Expected=!Row->GetObjectField(TEXT("clean"))->Values.IsEmpty();const auto Decoded=EIWikiPlanJson::Decode(WikiPlannerProbeRawLink(Row->GetObjectField(TEXT("input"))));Valid&=Decoded.has_value()==Expected;if(Decoded)Valid&=EIWikiPlanJson::Encode(*Decoded)==Row->GetStringField(TEXT("encoded"));++CoreCount;}
 Report->SetNumberField(TEXT("adapter_native_cases"),NativeCount);Report->SetNumberField(TEXT("adapter_core_cases"),CoreCount);Report->SetBoolField(TEXT("actual_json_adapter"),Valid && NativeCount==60 && CoreCount==204);
 const auto Empty=EIWikiPlanJson::Decode(TEXT("a"));Report->SetBoolField(TEXT("malformed_base64_safe"),!Empty);
 return Valid && NativeCount==60 && CoreCount==204 && !Empty;
}
bool WikiPlannerProbeState(const SEIWikiPlanner& Panel,const TSharedPtr<FJsonObject>& Expected) {
 const auto* Model=Panel.CurrentPlan();if(!Model || !Expected.IsValid() || EIWikiPlanJson::Encode(*Model)!=Expected->GetStringField(TEXT("encoded")))return false;
 const auto Values=Expected->GetObjectField(TEXT("totals"));const auto& Actual=Panel.Values();
 const auto Near=[](double A,double B,double Epsilon=1e-10){return FMath::IsFinite(A)&&FMath::Abs(A-B)<=FMath::Max(Epsilon,FMath::Abs(B)*Epsilon);};
 if(!Near(Actual.health,Values->GetNumberField(TEXT("health"))) || !Near(Actual.stamina,Values->GetNumberField(TEXT("stamina"))) || !Near(Actual.weight,Values->GetNumberField(TEXT("weight")),3e-7) || Actual.capacity!=Values->GetNumberField(TEXT("capacity")) || Actual.training!=Values->GetNumberField(TEXT("training")) || Actual.value!=Values->GetNumberField(TEXT("value")) || Actual.construction!=Values->GetNumberField(TEXT("construction")))return false;
 for(const auto& Field:TArray<TPair<const char*,const TCHAR*>>{{"Health",TEXT("health")},{"Stamina",TEXT("stamina")},{"Maximum equipment load",TEXT("capacity")},{"Weight",TEXT("weight")},{"Training cost",TEXT("training")},{"Base value",TEXT("value")},{"Construction cost",TEXT("construction")}}){const FString Text=EIWikiPlannerText::T(UTF8_TO_TCHAR(Field.Key))+TEXT(": ")+WikiPlannerProbeNumber(Values->GetNumberField(Field.Value));if(!Panel.DisplayRows().Contains(Text))return false;}
 const auto& Rows=Values->GetArrayField(TEXT("rows"));if(Actual.rows.size()!=size_t(Rows.Num()))return false;
 for(int32 I=0;I<Rows.Num();++I){const auto Row=Rows[I]->AsObject();const auto& Item=Actual.rows[size_t(I)];if(Item.key!=TCHAR_TO_UTF8(*Row->GetStringField(TEXT("key"))) || Item.title!=TCHAR_TO_UTF8(*Row->GetStringField(TEXT("title"))) || Item.count!=Row->GetNumberField(TEXT("count")) || Item.valid!=Row->GetBoolField(TEXT("valid")) || Item.ready!=Row->GetBoolField(TEXT("ready")))return false;}
 const auto Materials=Values->GetObjectField(TEXT("materials"));if(Actual.materials.size()!=size_t(Materials->Values.Num()))return false;for(const auto& Item:Actual.materials){const TSharedPtr<FJsonObject>* Row=nullptr;if(!Materials->TryGetObjectField(UTF8_TO_TCHAR(Item.key.c_str()),Row) || Item.title!=TCHAR_TO_UTF8(*(*Row)->GetStringField(TEXT("title"))) || Item.count!=(*Row)->GetNumberField(TEXT("count")))return false;}return true;
}
void WikiPlannerProbeFinish(const FString& Output,const TSharedRef<FJsonObject>& Report,const FString& Clipboard,bool Restore){if(Restore)FPlatformApplicationMisc::ClipboardCopy(*Clipboard);FString Json;FJsonSerializer::Serialize(Report,TJsonWriterFactory<>::Create(&Json));FFileHelper::SaveStringToFile(Json,*Output,FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);FPlatformMisc::RequestExit(false);}
}

void EIWikiPlannerSmoke::Start(UWorld* World) {
 FString Output,Expected,CoreExpected;if(!FParse::Value(FCommandLine::Get(),TEXT("EIWikiPlannerSmoke="),Output))return;FParse::Value(FCommandLine::Get(),TEXT("EIWikiPlannerExpected="),Expected);FParse::Value(FCommandLine::Get(),TEXT("EIWikiPlannerCoreExpected="),CoreExpected);static bool Started=false;if(Started)return;Started=true;
 struct FWikiPlannerProbeState {
  TWeakObjectPtr<UWorld> World;FString Output,Clipboard,Exported,BeforeInvalid;TSharedRef<FJsonObject> Report=MakeShared<FJsonObject>();TSharedPtr<FJsonObject> Context;TArray<TSharedPtr<FJsonValue>> SelectionTrace;
  std::shared_ptr<ei::Database> Database;ei::play::Tuning Tuning;size_t Quests=0,Weapons=0;
  bool Paused=false,Fatal=false,ClipboardTouched=false;int32 Step=0,Selection=0,CleanupKeys=0;uint64 ReadyFrame=0;double ReadyTime=FPlatformTime::Seconds()+8,Deadline=FPlatformTime::Seconds()+150;
 };
 const auto State=MakeShared<FWikiPlannerProbeState>();State->World=World;State->Output=Output;FString Json;TSharedPtr<FJsonObject> Native,Core;
 if(FFileHelper::LoadFileToString(Json,*Expected))FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json),Native);if(FFileHelper::LoadFileToString(Json,*CoreExpected))FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json),Core);
 WikiPlannerProbeAdapter(Native,Core,State->Report);if(auto* Data=UEIGameDataSubsystem::Get(World)){const FString Campaign=UTF8_TO_TCHAR(EIWikiReference::Campaign(Data->Game()).c_str());State->Report->SetStringField(TEXT("campaign"),Campaign);State->Report->SetStringField(TEXT("language"),EIText::Language());if(Native.IsValid()){const TSharedPtr<FJsonObject>* Context=nullptr;if(Native->TryGetObjectField(Campaign+TEXT(":")+EIText::Language(),Context))State->Context=*Context;}}
 State->Report->SetBoolField(TEXT("independent_oracle_loaded"),State->Context.IsValid() && State->Context->GetArrayField(TEXT("states")).Num()==10);
 FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([State](float){
  auto* W=State->World.Get();if(!W || W->bIsTearingDown || !FSlateApplication::IsInitialized()){State->Report->SetStringField(TEXT("failure"),TEXT("world_or_slate_unavailable"));WikiPlannerProbeFinish(State->Output,State->Report,State->Clipboard,State->ClipboardTouched);return false;}if(FPlatformTime::Seconds()<State->ReadyTime || GFrameCounter<State->ReadyFrame)return true;
  auto* P=EIWiki::Panel(W);auto* Data=UEIGameDataSubsystem::Get(W);if(FPlatformTime::Seconds()>State->Deadline){State->Report->SetStringField(TEXT("failure"),TEXT("workflow_deadline"));State->Report->SetNumberField(TEXT("failed_step"),State->Step);WikiPlannerProbeFinish(State->Output,State->Report,State->Clipboard,State->ClipboardTouched);return false;}if(!P || !Data)return true;
  const auto Set=[&](const TCHAR* Key,bool Value){State->Report->SetBoolField(Key,Value);};const auto Wait=[&]{State->ReadyTime=FPlatformTime::Seconds()+.2;State->ReadyFrame=GFrameCounter+4;};const auto Next=[&]{++State->Step;Wait();};
  const auto Tag=[&](const TCHAR* Name){return WikiPlannerProbeTag(*P,FName(Name));};const auto Click=[&](const TCHAR* Name){return WikiPlannerProbeClick(Tag(Name));};const auto Shot=[&](const TCHAR* Name){FScreenshotRequest::RequestScreenshot(FPaths::ChangeExtension(State->Output,TEXT(""))+TEXT("-")+Name+TEXT(".png"),true,false);};
  if(State->Fatal){if(P->IsUp() && State->CleanupKeys++<3){WikiPlannerProbeKey(EKeys::Escape);Wait();return true;}Set(TEXT("failure_cleanup_closed"),!P->IsUp());Set(TEXT("pause_restored"),!P->IsUp() && UGameplayStatics::IsGamePaused(W)==State->Paused);WikiPlannerProbeFinish(State->Output,State->Report,State->Clipboard,State->ClipboardTouched);return false;}
  if(!State->Context.IsValid() || !Data->Game().db){State->Report->SetStringField(TEXT("failure"),TEXT("missing_oracle_or_source"));WikiPlannerProbeFinish(State->Output,State->Report,State->Clipboard,false);return false;}
  const auto ExpectedState=[&](int32 Index){return State->Context->GetArrayField(TEXT("states"))[Index]->AsObject();};const auto Selected=State->Context->GetObjectField(TEXT("selected"))->GetObjectField(TEXT("weapons"));
  if(State->Step==0){State->Paused=UGameplayStatics::IsGamePaused(W);State->Database=Data->Game().db;State->Quests=State->Database->table("quest_items").size();State->Weapons=State->Database->table("weapons").size();State->Tuning=ei::play::tuning();FPlatformApplicationMisc::ClipboardPaste(State->Clipboard);FSlateApplication::Get().SetAllUserFocusToGameViewport();WikiPlannerProbeKey(EKeys::F7);Next();return true;}
  if(State->Step==1){Set(TEXT("ordinary_f7"),P->IsUp());const bool Entry=Click(TEXT("WikiPlannerOpen"));Set(TEXT("entry_tag_found"),Entry);Shot(Entry?TEXT("entry"):TEXT("missing-entry"));if(!Entry){State->Report->SetStringField(TEXT("failure"),P->IsUp()?TEXT("planner_entry_missing"):TEXT("ordinary_f7_did_not_open"));State->Fatal=true;Wait();return true;}Next();return true;}
  const auto Surface=Tag(TEXT("WikiPlannerSurface"));auto* C=Surface.IsValid()?static_cast<SEIWikiPlanner*>(Surface.Get()):nullptr;
  const auto Check=[&](const TCHAR* Flag,int32 Index){Set(Flag,C && C->IsUp() && WikiPlannerProbeState(*C,ExpectedState(Index)));};
  const auto Type=[&](const TCHAR* Control,const FString& Text){if(!Click(Control)){State->Report->SetStringField(TEXT("failed_control"),Control);State->Fatal=true;Shot(TEXT("failed-control"));Wait();return false;}WikiPlannerProbeType(Text);return true;};
  const auto Number=[&](const TCHAR* Control,const TCHAR* Text){if(!WikiPlannerProbeClick(Tag(Control),true)){State->Fatal=true;State->Report->SetStringField(TEXT("failed_number"),Control);Shot(TEXT("failed-number"));Wait();return false;}WikiPlannerProbeType(Text);WikiPlannerProbeKey(EKeys::Enter);return true;};
  const auto Choose=[&](const TCHAR* Control,const FString& Id){const auto Constructor=Tag(TEXT("WikiConstructorSurface"));auto* Builder=Constructor.IsValid()?static_cast<SEIWikiConstructor*>(Constructor.Get()):nullptr;
   const auto Index=[&]{return FString(Control).StartsWith(TEXT("WikiConstructor")) && Builder?Builder->ChoiceIndex(FName(Control),Id):C?C->ChoiceIndex(FName(Control),Id):INDEX_NONE;};
   if(State->Selection==0){if(Index()==INDEX_NONE || !Click(Control)){State->Fatal=true;State->Report->SetStringField(TEXT("failed_choice"),Id);State->Report->SetStringField(TEXT("failed_control"),Control);Shot(TEXT("failed-choice"));Wait();return false;}State->Selection=1;Wait();return false;}
   if(State->Selection==1){const int32 At=Index();auto Trace=MakeShared<FJsonObject>();Trace->SetStringField(TEXT("control"),Control);Trace->SetStringField(TEXT("expected_choice"),Id);Trace->SetNumberField(TEXT("choice_index"),At);
    const auto Focus=[](){const auto Widget=FSlateApplication::Get().GetKeyboardFocusedWidget();return Widget.IsValid()?Widget->GetTypeAsString():TEXT("none");};Trace->SetStringField(TEXT("focus_before"),Focus());Trace->SetBoolField(TEXT("popup_before"),FSlateApplication::Get().AnyMenusVisible());
    WikiPlannerProbeKey(EKeys::Home);Trace->SetStringField(TEXT("focus_after_home"),Focus());for(int32 I=0;I<At;++I)WikiPlannerProbeKey(EKeys::Down);Trace->SetStringField(TEXT("focus_after_arrows"),Focus());WikiPlannerProbeKey(EKeys::Enter);Trace->SetStringField(TEXT("focus_after_enter"),Focus());Trace->SetBoolField(TEXT("popup_after_enter"),FSlateApplication::Get().AnyMenusVisible());if(C && C->CurrentPlan())Trace->SetStringField(TEXT("committed_plan"),EIWikiPlanJson::Encode(*C->CurrentPlan()));State->SelectionTrace.Add(MakeShared<FJsonValueObject>(Trace));State->Report->SetArrayField(TEXT("selection_trace"),State->SelectionTrace);
    State->Selection=2;Wait();return false;}State->Selection=0;return true;
  };
  // The picker opens from a free slot of the kind, the link from Import build, a row by scrolling to it: real presses.
  {
   static const TMap<int32,TPair<const TCHAR*,const TCHAR*>> Reach={{11,{TEXT("WikiPlanSearch"),TEXT("weapon")}},{12,{TEXT("WikiPlanItem"),TEXT("weapon")}},{13,{TEXT("WikiPlanVersion"),TEXT("weapon")}},{14,{TEXT("WikiPlanAddPicked"),TEXT("weapon")}},
    {37,{TEXT("WikiPlanSearch"),TEXT("spell")}},{38,{TEXT("WikiPlanItem"),TEXT("spell")}},{39,{TEXT("WikiPlanCraft"),TEXT("spell")}},{51,{TEXT("WikiPlanItem"),TEXT("weapon")}},
    {22,{TEXT("WikiPlanCount0"),nullptr}},{23,{TEXT("WikiPlanSlot0"),nullptr}},{24,{TEXT("WikiPlanSlot1"),nullptr}},{26,{TEXT("WikiPlanRemove2"),nullptr}},
    {16,{TEXT("WikiPlanStrength"),nullptr}},{17,{TEXT("WikiPlanDexterity"),nullptr}},{18,{TEXT("WikiPlanIntelligence"),nullptr}},{19,{TEXT("WikiPlanSkill:elemental"),nullptr}},{20,{TEXT("WikiPlanExperience"),nullptr}},
    {29,{TEXT("WikiPlanLink"),nullptr}},{32,{TEXT("WikiPlanLink"),nullptr}},{34,{TEXT("WikiPlanLink"),nullptr}},{44,{TEXT("WikiPlanLink"),nullptr}},{47,{TEXT("WikiPlanLink"),nullptr}},{49,{TEXT("WikiPlanLink"),nullptr}}};
   if(const auto* Need=Reach.Find(State->Step);Need && C && C->IsUp() && State->Selection==0)
   {
    const FString Control=Need->Key;
    if(Need->Value && !C->PickerOpen()){if(!WikiPlannerProbeClick(Tag(*C->FreeSlotTag(Need->Value)))){C->RevealControl(Tag(*C->FreeSlotTag(Need->Value)));}Wait();return true;}
    if(Control==TEXT("WikiPlanLink") && !C->LinkOpen()){Click(TEXT("WikiPlanImport"));Wait();return true;}
    if(const auto Widget=Tag(*Control);Widget.IsValid() && !WikiPlannerProbeHit(Widget)){C->RevealControl(Widget);Wait();return true;}
   }
  }
  switch(State->Step) {
  case 2:Set(TEXT("planner_opened"),C && C->IsUp());Set(TEXT("planner_actions_fit"),WikiPlannerProbeActionFits(Tag(TEXT("WikiPlanBack")),State->Report,TEXT("back_metrics")) & WikiPlannerProbeActionFits(Tag(TEXT("WikiPlanCopy")),State->Report,TEXT("copy_metrics")) & WikiPlannerProbeActionFits(Tag(TEXT("WikiPlanImport")),State->Report,TEXT("import_metrics")));Check(TEXT("empty_values"),0);Shot(TEXT("empty"));Next();break;
  case 3:Click(TEXT("WikiPlanBack"));Next();break;
  case 4:P->OpenContext(Selected->GetStringField(TEXT("item")));Next();break;
  // PAR-41e1b90: an article's Add to plan stays on the article (WikiPanel._add_current_to_plan); the planner is opened
  // as a player does, by its own button.
  case 5:Set(TEXT("article_add_clicked"),Click(TEXT("WikiAddToPlan")) && Click(TEXT("WikiPlannerOpen")));Next();break;
  case 6:Check(TEXT("article_weapon_values"),1);Shot(TEXT("article-weapon"));Next();break;
  case 7:Click(TEXT("WikiPlanBack"));Next();break;
  case 8:P->OpenContext(TEXT("spell:arrow{e1}"));Next();break;
  case 9:Click(TEXT("WikiAddToPlan"));Click(TEXT("WikiPlannerOpen"));Next();break;
  case 10:Check(TEXT("article_spell_values"),2);Shot(TEXT("article-spell"));Next();break;
  case 11:if(Type(TEXT("WikiPlanSearch"),ExpectedState(1)->GetObjectField(TEXT("totals"))->GetArrayField(TEXT("rows"))[0]->AsObject()->GetStringField(TEXT("title"))))Next();break;
  case 12:if(Choose(TEXT("WikiPlanItem"),Selected->GetStringField(TEXT("key"))))Next();break;
  case 13:if(Choose(TEXT("WikiPlanVersion"),Selected->GetStringField(TEXT("item"))))Next();break;
  case 14:Set(TEXT("picker_add_clicked"),Click(TEXT("WikiPlanAddPicked")));Next();break;
  case 15:Check(TEXT("picker_weapon_values"),3);Shot(TEXT("picker"));Next();break;
  case 16:if(Number(TEXT("WikiPlanStrength"),TEXT("40")))Next();break;
  case 17:if(Number(TEXT("WikiPlanDexterity"),TEXT("30")))Next();break;
  case 18:if(Number(TEXT("WikiPlanIntelligence"),TEXT("45")))Next();break;
  case 19:if(Number(TEXT("WikiPlanSkill:elemental"),TEXT("20")))Next();break;
  case 20:if(Number(TEXT("WikiPlanExperience"),TEXT("100000")))Next();break;
  case 21:Check(TEXT("attributes_skills_values"),4);Shot(TEXT("attributes"));Next();break;
  case 22:if(Number(TEXT("WikiPlanCount0"),TEXT("3")))Next();break;
  case 23:if(Choose(TEXT("WikiPlanSlot0"),TEXT("weapon2")))Next();break;
  case 24:if(Choose(TEXT("WikiPlanSlot1"),TEXT("")))Next();break;
  case 25:Check(TEXT("count_and_slot_values"),5);Shot(TEXT("slots"));Next();break;
  case 26:Set(TEXT("remove_clicked"),Click(TEXT("WikiPlanRemove2")));Next();break;
  case 27:Check(TEXT("remove_values"),6);Next();break;
  case 28:Set(TEXT("copy_clicked"),Click(TEXT("WikiPlanCopy")));State->ClipboardTouched=true;Next();break;
  case 29:FPlatformApplicationMisc::ClipboardPaste(State->Exported);Set(TEXT("copy_source_link"),State->Exported==ExpectedState(6)->GetStringField(TEXT("url")));State->BeforeInvalid=C&&C->CurrentPlan()?EIWikiPlanJson::Encode(*C->CurrentPlan()):FString();if(Type(TEXT("WikiPlanLink"),TEXT("not_a_valid_build_link")))Next();break;
  case 30:Click(TEXT("WikiPlanImport"));Next();break;
  case 31:{const auto Status=Tag(TEXT("WikiPlanStatus"));Set(TEXT("invalid_import_unchanged"),C && C->CurrentPlan() && EIWikiPlanJson::Encode(*C->CurrentPlan())==State->BeforeInvalid && C->Refusals==1);Set(TEXT("invalid_import_localized"),Status.IsValid() && StaticCastSharedPtr<STextBlock>(Status)->GetText().ToString()==EIWikiPlannerText::T(TEXT("This build link is invalid or uses an unsupported version.")));Next();break;}
  case 32:{auto Other=ei::wiki::plan::blank(State->Context->GetArrayField(TEXT("states"))[0]->AsObject()->GetObjectField(TEXT("plan"))->GetStringField(TEXT("campaign"))==TEXT("cursed_lands")?"lost_in_astral":"cursed_lands");if(Type(TEXT("WikiPlanLink"),EIWikiPlanJson::Url(Other,EIText::Language())))Next();break;}
  case 33:Click(TEXT("WikiPlanImport"));Next();break;
  case 34:Set(TEXT("campaign_import_unchanged"),C && C->CurrentPlan() && EIWikiPlanJson::Encode(*C->CurrentPlan())==State->BeforeInvalid && C->Refusals==2);if(Type(TEXT("WikiPlanLink"),ExpectedState(7)->GetStringField(TEXT("url"))))Next();break;
  case 35:Click(TEXT("WikiPlanImport"));Next();break;
  case 36:Check(TEXT("import_values"),7);Set(TEXT("import_committed"),C && C->Imports==1);Shot(TEXT("import"));Next();break;
  case 37:if(Type(TEXT("WikiPlanSearch"),State->Context->GetStringField(TEXT("base_spell_title"))))Next();break;
  case 38:if(Choose(TEXT("WikiPlanItem"),TEXT("spell/arrow")))Next();break;
  case 39:Set(TEXT("craft_bridge_clicked"),Click(TEXT("WikiPlanCraft")));Next();break;
  case 40:if(Choose(TEXT("WikiConstructorRune"),TEXT("e1")))Next();break;
  case 41:Click(TEXT("WikiConstructorAddRune"));Next();break;
  case 42:Set(TEXT("constructor_add_action_fits"),WikiPlannerProbeActionFits(Tag(TEXT("WikiConstructorAddPlan")),State->Report,TEXT("constructor_add_metrics")));Set(TEXT("constructor_add_clicked"),Click(TEXT("WikiConstructorAddPlan")));Next();break;
  case 43:Check(TEXT("constructor_add_values"),8);Shot(TEXT("constructor-add"));Next();break;
  case 44:if(Type(TEXT("WikiPlanLink"),ExpectedState(9)->GetStringField(TEXT("url"))))Next();break;
  case 45:Click(TEXT("WikiPlanImport"));Next();break;
  case 46:Check(TEXT("maximum_values"),9);Shot(TEXT("maximum"));Next();break;
  case 47:{
   // WikiPlanner: _picker_apply.disabled = _picker_saved_index<0 and the plan is full. A row of this build may still be
   // applied, and a slot's picker opens on one, so a page is chosen before the full plan refuses it.
   if(C && !C->PickerOpen())
   {
    std::string SpellSlot;for(const auto* SlotName:ei::wiki::plan::Slots)if(ei::wiki::plan::slotType(SlotName)=="spell"){SpellSlot=SlotName;break;}
    const auto Cell=Tag(*(TEXT("WikiPlanEquip:")+FString(UTF8_TO_TCHAR(SpellSlot.c_str()))));
    if(!WikiPlannerProbeClick(Cell))C->RevealControl(Cell);
    Wait();break;
   }
   if(!State->Report->HasField(TEXT("maximum_item_chosen"))){if(!Choose(TEXT("WikiPlanItem"),TEXT("spell/arrow")))break;State->Report->SetBoolField(TEXT("maximum_item_chosen"),true);Wait();break;}
   const auto Button=Tag(TEXT("WikiPlanAddPicked"));const FString Before=C&&C->CurrentPlan()?EIWikiPlanJson::Encode(*C->CurrentPlan()):FString();Set(TEXT("maximum_add_disabled"),Button.IsValid()&&!Button->IsEnabled());Set(TEXT("maximum_add_no_mutation"),WikiPlannerProbeClick(Button,false,true) && C && C->CurrentPlan() && EIWikiPlanJson::Encode(*C->CurrentPlan())==Before);if(Type(TEXT("WikiPlanLink"),ExpectedState(6)->GetStringField(TEXT("url"))))Next();break;}
  case 48:Click(TEXT("WikiPlanImport"));Next();break;
  case 49:Check(TEXT("restored_values"),6);if(Type(TEXT("WikiPlanLink"),TEXT("uncommitted_editor_text")))Next();break;
  case 50:WikiPlannerProbeKey(EKeys::F7);Set(TEXT("editing_f7_guard"),C && C->IsUp() && C->EditingText() && P->IsUp());Next();break;
  case 51:Set(TEXT("popup_clicked"),Click(TEXT("WikiPlanItem")));Next();break;
  case 52:WikiPlannerProbeKey(EKeys::Escape);Set(TEXT("popup_escape_owned"),C && C->IsUp() && !FSlateApplication::Get().AnyMenusVisible());Next();break;
  case 53:WikiPlannerProbeKey(EKeys::Escape);Set(TEXT("planner_escape_owned"),C && !C->IsUp() && P->IsUp() && UGameplayStatics::IsGamePaused(W));Shot(TEXT("escape-return"));Next();break;
  case 54:WikiPlannerProbeKey(EKeys::Escape);Set(TEXT("first_pause_restored"),!P->IsUp() && UGameplayStatics::IsGamePaused(W)==State->Paused);Next();break;
  case 55:WikiPlannerProbeKey(EKeys::F7);Next();break;
  case 56:Click(TEXT("WikiPlannerOpen"));Next();break;
  case 57:Check(TEXT("plan_reopens_unchanged"),6);Shot(TEXT("reopen"));Next();break;
  case 58:WikiPlannerProbeKey(EKeys::Escape);Next();break;
  default:WikiPlannerProbeKey(EKeys::Escape);Set(TEXT("pause_restored"),!P->IsUp() && UGameplayStatics::IsGamePaused(W)==State->Paused);Set(TEXT("live_source_unchanged"),Data->Game().db==State->Database && State->Database->table("quest_items").size()==State->Quests && State->Database->table("weapons").size()==State->Weapons && ei::play::tuning().hpVal==State->Tuning.hpVal && ei::play::tuning().mpVal==State->Tuning.mpVal);WikiPlannerProbeFinish(State->Output,State->Report,State->Clipboard,State->ClipboardTouched);return false;
  }
  return true;
 }));
}
