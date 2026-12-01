#include "EIWikiCraftSlotSmoke.h"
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
void WikiCraftSlotProbeKey(const FKey& Key,bool Ctrl=false){auto& App=FSlateApplication::Get();const FModifierKeysState Mods(false,false,Ctrl,false,false,false,false,false,false);App.ProcessKeyDownEvent(FKeyEvent(Key,Mods,0,false,0,0));App.ProcessKeyUpEvent(FKeyEvent(Key,FModifierKeysState(),0,false,0,0));}
TSharedPtr<SWidget> WikiCraftSlotProbeTag(SWidget& Root,const FName& WidgetTag){if(Root.GetTag()==WidgetTag)return Root.AsShared();if(auto* Children=Root.GetChildren())for(int32 I=0;I<Children->Num();++I)if(auto Found=WikiCraftSlotProbeTag(Children->GetChildAt(I).Get(),WidgetTag))return Found;return {};}
TSharedPtr<STextBlock> WikiCraftSlotProbeLabel(SWidget& Root) {
 if(Root.GetType()==FName(TEXT("STextBlock")))return StaticCastSharedRef<STextBlock>(Root.AsShared());
 if(auto* Children=Root.GetChildren())for(int32 I=0;I<Children->Num();++I)if(auto Text=WikiCraftSlotProbeLabel(Children->GetChildAt(I).Get()))return Text;return {};
}
TSharedRef<FJsonObject> WikiCraftSlotProbeGeometry(const FGeometry& G) {
 const auto Local=G.GetLocalSize(),Min=G.LocalToAbsolute(FVector2D::ZeroVector),Max=G.LocalToAbsolute(Local);auto Out=MakeShared<FJsonObject>();
 Out->SetNumberField(TEXT("local_width"),Local.X);Out->SetNumberField(TEXT("local_height"),Local.Y);Out->SetNumberField(TEXT("layout_scale"),G.Scale);Out->SetNumberField(TEXT("absolute_left"),Min.X);Out->SetNumberField(TEXT("absolute_top"),Min.Y);Out->SetNumberField(TEXT("absolute_right"),Max.X);Out->SetNumberField(TEXT("absolute_bottom"),Max.Y);return Out;
}
bool WikiCraftSlotProbeFitsGeometry(const FGeometry& Button,const FGeometry& Text,const FVector2D& OneLine) {
 const auto Size=Text.GetLocalSize(),Min=Text.LocalToAbsolute(FVector2D::ZeroVector),Max=Text.LocalToAbsolute(OneLine),ButtonMin=Button.LocalToAbsolute(FVector2D::ZeroVector),ButtonMax=Button.LocalToAbsolute(Button.GetLocalSize());
 const double LocalPixel=1./FMath::Max(.01f,Text.Scale);
 return Size.X+LocalPixel>=OneLine.X && Size.Y<=OneLine.Y+LocalPixel && Min.X>=ButtonMin.X-1 && Min.Y>=ButtonMin.Y-1 && Max.X<=ButtonMax.X+1 && Max.Y<=ButtonMax.Y+1;
}
bool WikiCraftSlotProbeArrangedLabel(const SWidget& Root,const FGeometry& Geometry,FGeometry& Out) {
 if(Root.GetType()==FName(TEXT("STextBlock"))){Out=Geometry;return true;}FArrangedChildren Children(EVisibility::Visible);Root.ArrangeChildren(Geometry,Children);
 for(int32 I=0;I<Children.Num();++I)if(WikiCraftSlotProbeArrangedLabel(Children[I].Widget.Get(),Children[I].Geometry,Out))return true;return false;
}
bool WikiCraftSlotProbeArrangedWidget(const SWidget& Root,const FGeometry& Geometry,const SWidget* Target,FGeometry& Out) {
 if(&Root==Target){Out=Geometry;return true;}FArrangedChildren Children(EVisibility::Visible);Root.ArrangeChildren(Geometry,Children);
 for(int32 I=0;I<Children.Num();++I)if(WikiCraftSlotProbeArrangedWidget(Children[I].Widget.Get(),Children[I].Geometry,Target,Out))return true;return false;
}
bool WikiCraftSlotProbeLongHeaderControl(const TSharedPtr<STextBlock>& Text,float Scale,const FVector2D& OneLine,const TSharedRef<FJsonObject>& Metrics) {
 // A real wrapped localized title makes a real horizontal header taller. With
 // the same label/font/padding and sufficient width, default Fill must fail
 // while centered content must fit. This separates surplus row height from
 // clipping or automatic wrapping of the action label itself.
 const auto Arrange=[&](EVerticalAlignment Alignment,const TCHAR* Key,FGeometry& ButtonGeometry,FGeometry& LabelGeometry,FVector2D& TitleSize){
  TSharedPtr<SButton> Button;const auto Title=SNew(STextBlock).Text(Text->GetText()).Font(Text->GetFont()).WrapTextAt(FMath::Max(8.,OneLine.X*.45));
  const auto Header=SNew(SHorizontalBox)
   +SHorizontalBox::Slot().AutoWidth()[Title]
   +SHorizontalBox::Slot().AutoWidth()[SAssignNew(Button,SButton).HAlign(HAlign_Center).VAlign(Alignment)
    [SNew(STextBlock).Text(Text->GetText()).Font(Text->GetFont()).AutoWrapText(false)]];
  Header->SlatePrepass(Scale);TitleSize=Title->GetDesiredSize();const auto Geometry=FGeometry::MakeRoot(Header->GetDesiredSize(),FSlateLayoutTransform(Scale));
  const bool Ready=WikiCraftSlotProbeArrangedWidget(Header.Get(),Geometry,Button.Get(),ButtonGeometry)&&WikiCraftSlotProbeArrangedLabel(*Button,ButtonGeometry,LabelGeometry);
  auto Row=MakeShared<FJsonObject>();Row->SetBoolField(TEXT("arranged"),Ready);Row->SetNumberField(TEXT("wrapped_title_height"),TitleSize.Y);if(Ready){Row->SetObjectField(TEXT("button"),WikiCraftSlotProbeGeometry(ButtonGeometry));Row->SetObjectField(TEXT("text"),WikiCraftSlotProbeGeometry(LabelGeometry));}Metrics->SetObjectField(Key,Row);return Ready;
 };
 FGeometry FillButton,FillText,CenteredButton,CenteredText;FVector2D FillTitle,CenteredTitle;
 const bool FillReady=Arrange(VAlign_Fill,TEXT("long_header_fill"),FillButton,FillText,FillTitle);const bool CenteredReady=Arrange(VAlign_Center,TEXT("long_header_centered"),CenteredButton,CenteredText,CenteredTitle);
 const bool Wrapped=FillReady&&CenteredReady&&FillTitle.Y>OneLine.Y+1&&CenteredTitle.Y>OneLine.Y+1;
 const auto GlyphMin=FillText.LocalToAbsolute(FVector2D::ZeroVector),GlyphMax=FillText.LocalToAbsolute(OneLine),ButtonMin=FillButton.LocalToAbsolute(FVector2D::ZeroVector),ButtonMax=FillButton.LocalToAbsolute(FillButton.GetLocalSize());
 const bool FillOnlyUnusedHeight=FillReady&&FillText.GetLocalSize().Y>OneLine.Y+1./FMath::Max(.01f,Scale)&&FillText.GetLocalSize().X+1./FMath::Max(.01f,Scale)>=OneLine.X&&GlyphMin.X>=ButtonMin.X-1&&GlyphMin.Y>=ButtonMin.Y-1&&GlyphMax.X<=ButtonMax.X+1&&GlyphMax.Y<=ButtonMax.Y+1;
 Metrics->SetBoolField(TEXT("long_header_fill_only_unused_height"),FillOnlyUnusedHeight);
 const bool FillRejected=FillReady&&!WikiCraftSlotProbeFitsGeometry(FillButton,FillText,OneLine);const bool CenteredFits=CenteredReady&&WikiCraftSlotProbeFitsGeometry(CenteredButton,CenteredText,OneLine);
 Metrics->SetBoolField(TEXT("long_header_title_wrapped"),Wrapped);Metrics->SetBoolField(TEXT("long_header_fill_rejected"),FillRejected);Metrics->SetBoolField(TEXT("long_header_centered_fits"),CenteredFits);return Wrapped&&FillOnlyUnusedHeight&&FillRejected&&CenteredFits;
}
bool WikiCraftSlotProbeActionFits(const TSharedPtr<SWidget>& Button,const TSharedRef<FJsonObject>& Report,const TCHAR* Key) {
 if(!Button.IsValid())return false;const auto Text=WikiCraftSlotProbeLabel(*Button);if(!Text.IsValid())return false;const auto& G=Text->GetCachedGeometry();
 // Match STextBlock's full shaping/layout path and its actual prepass scale.
 // FSlateFontMeasure at scale1 is diagnostic only, not the layout oracle.
 const auto Reference=SNew(STextBlock).Text(Text->GetText()).Font(Text->GetFont()).AutoWrapText(false);Reference->SlatePrepass(G.Scale);const FVector2D OneLine=Reference->GetDesiredSize();
 const auto Simple=FSlateApplication::Get().GetRenderer()->GetFontMeasureService()->Measure(Text->GetText(),Text->GetFont());auto Metrics=MakeShared<FJsonObject>();
 Metrics->SetObjectField(TEXT("text"),WikiCraftSlotProbeGeometry(G));Metrics->SetObjectField(TEXT("button"),WikiCraftSlotProbeGeometry(Button->GetCachedGeometry()));Metrics->SetNumberField(TEXT("font_point_size"),Text->GetFont().Size);Metrics->SetNumberField(TEXT("unwrapped_layout_width"),OneLine.X);Metrics->SetNumberField(TEXT("unwrapped_layout_height"),OneLine.Y);Metrics->SetNumberField(TEXT("scale1_simple_width"),Simple.X);Metrics->SetNumberField(TEXT("scale1_simple_height"),Simple.Y);
 // A real Slate button arranged in a host half its required text width must
 // fail, including when its centered label overflows rather than wrapping.
 TSharedPtr<SButton> NarrowButton;const FVector2D NarrowSize(FMath::Max(1.,OneLine.X*.5),OneLine.Y+8);
 const auto Narrow=SNew(SBox).WidthOverride(NarrowSize.X).HeightOverride(NarrowSize.Y).Clipping(EWidgetClipping::ClipToBounds)
  [SAssignNew(NarrowButton,SButton).ContentPadding(FMargin(6,2))[SNew(STextBlock).Text(Text->GetText()).Font(Text->GetFont()).AutoWrapText(false)]];
 Narrow->SlatePrepass(G.Scale);const auto Root=FGeometry::MakeRoot(NarrowSize,FSlateLayoutTransform(G.Scale));FArrangedChildren Children(EVisibility::Visible);Narrow->ArrangeChildren(Root,Children);FGeometry LabelGeometry;
 const bool NarrowArranged=Children.Num()==1 && WikiCraftSlotProbeArrangedLabel(Children[0].Widget.Get(),Children[0].Geometry,LabelGeometry);const bool NarrowRejected=NarrowArranged && !WikiCraftSlotProbeFitsGeometry(Children[0].Geometry,LabelGeometry,OneLine);
 Metrics->SetBoolField(TEXT("narrow_control_rejected"),NarrowRejected);if(NarrowArranged){Metrics->SetObjectField(TEXT("narrow_button"),WikiCraftSlotProbeGeometry(Children[0].Geometry));Metrics->SetObjectField(TEXT("narrow_text"),WikiCraftSlotProbeGeometry(LabelGeometry));}
 const bool Fits=WikiCraftSlotProbeFitsGeometry(Button->GetCachedGeometry(),G,OneLine);Metrics->SetBoolField(TEXT("actual_fits"),Fits);Report->SetObjectField(Key,Metrics);const bool LongHeader=WikiCraftSlotProbeLongHeaderControl(Text,G.Scale,OneLine,Metrics);return Fits && NarrowRejected && LongHeader;
}
bool WikiCraftSlotProbeClick(const TSharedPtr<SWidget>& Widget,bool Double=false,bool Disabled=false) {
 if(!Widget.IsValid() || Widget->GetCachedGeometry().GetLocalSize().GetMin()<=0)return false;auto& App=FSlateApplication::Get();const auto Point=Widget->GetCachedGeometry().LocalToAbsolute(Widget->GetCachedGeometry().GetLocalSize()*.5);
 FWidgetPath Owner;if(!App.GeneratePathToWidgetUnchecked(Widget.ToSharedRef(),Owner))return false;auto Bubble=Owner.GetWindow()->GetHittestGrid().GetBubblePath(Point,0,false);FWidgetPath Path(MakeArrayView(Bubble));
 if(!Disabled && !Path.ContainsWidget(Widget.Get()))return false;
 if(Disabled){bool Inside=false;for(int32 I=0;I<Path.Widgets.Num();++I)Inside|=Path.Widgets[I].Widget->GetTag()==TEXT("WikiPlannerSurface");if(!Inside)return false;}
 TSet<FKey> Buttons;FPointerEvent Move(0,Point,Point,Buttons,EKeys::Invalid,0,FModifierKeysState());App.RoutePointerMoveEvent(Path,Move,true);Buttons.Add(EKeys::LeftMouseButton);FPointerEvent Down(0,Point,Point,Buttons,EKeys::LeftMouseButton,0,FModifierKeysState());
 const bool Pressed=App.RoutePointerDownEvent(Path,Down).IsEventHandled();Buttons.Reset();FPointerEvent Up(0,Point,Point,Buttons,EKeys::LeftMouseButton,0,FModifierKeysState());const bool Released=App.RoutePointerUpEvent(Path,Up).IsEventHandled();
 if(Double){const bool Repeated=App.RoutePointerDoubleClickEvent(Path,Down).IsEventHandled();App.RoutePointerUpEvent(Path,Up);return Pressed && Released && Repeated;}return Pressed && Released;
}
void WikiCraftSlotProbeType(const FString& Text){WikiCraftSlotProbeKey(EKeys::A,true);WikiCraftSlotProbeKey(EKeys::BackSpace);for(TCHAR Ch:Text)FSlateApplication::Get().ProcessKeyCharEvent(FCharacterEvent(Ch,FModifierKeysState(),0,false));}
FString WikiCraftSlotProbeNumber(double Value){FString Out=FString::Printf(TEXT("%.3f"),Value);while(Out.EndsWith(TEXT("0")))Out.LeftChopInline(1);if(Out.EndsWith(TEXT(".")))Out.LeftChopInline(1);return Out==TEXT("-0")?TEXT("0"):Out;}
FString WikiCraftSlotProbeRawLink(const TSharedPtr<FJsonObject>& Input){FString Json;FJsonSerializer::Serialize(Input.ToSharedRef(),TJsonWriterFactory<>::Create(&Json));FTCHARToUTF8 Bytes(*Json);FString Encoded=FBase64::Encode(reinterpret_cast<const uint8*>(Bytes.Get()),Bytes.Length());Encoded.ReplaceInline(TEXT("+"),TEXT("-"));Encoded.ReplaceInline(TEXT("/"),TEXT("_"));while(Encoded.EndsWith(TEXT("=")))Encoded.LeftChopInline(1);return Encoded;}
bool WikiCraftSlotProbeAdapter(const TSharedPtr<FJsonObject>& Native,const TSharedPtr<FJsonObject>& Core,TSharedRef<FJsonObject> Report) {
 int32 NativeCount=0,CoreCount=0;bool Valid=Native.IsValid()&&Core.IsValid();
 if(Native.IsValid())for(const auto& Context:Native->Values)for(const auto& State:Context.Value->AsObject()->GetArrayField(TEXT("states"))){const auto Row=State->AsObject();const auto Decoded=EIWikiPlanJson::Decode(Row->GetStringField(TEXT("url")));Valid&=Decoded.has_value()&&EIWikiPlanJson::Encode(*Decoded)==Row->GetStringField(TEXT("encoded"));++NativeCount;}
 if(Core.IsValid())for(const auto& Context:Core->Values)for(const auto& Case:Context.Value->AsObject()->GetArrayField(TEXT("validation"))){const auto Row=Case->AsObject();const bool Expected=!Row->GetObjectField(TEXT("clean"))->Values.IsEmpty();const auto Decoded=EIWikiPlanJson::Decode(WikiCraftSlotProbeRawLink(Row->GetObjectField(TEXT("input"))));Valid&=Decoded.has_value()==Expected;if(Decoded)Valid&=EIWikiPlanJson::Encode(*Decoded)==Row->GetStringField(TEXT("encoded"));++CoreCount;}
 Report->SetNumberField(TEXT("adapter_native_cases"),NativeCount);Report->SetNumberField(TEXT("adapter_core_cases"),CoreCount);Report->SetBoolField(TEXT("actual_json_adapter"),Valid && NativeCount==60 && CoreCount==204);
 const auto Empty=EIWikiPlanJson::Decode(TEXT("a"));Report->SetBoolField(TEXT("malformed_base64_safe"),!Empty);
 return Valid && NativeCount==60 && CoreCount==204 && !Empty;
}
bool WikiCraftSlotProbeState(const SEIWikiPlanner& Panel,const TSharedPtr<FJsonObject>& Expected) {
 const auto* Model=Panel.CurrentPlan();if(!Model || !Expected.IsValid() || EIWikiPlanJson::Encode(*Model)!=Expected->GetStringField(TEXT("encoded")))return false;
 const auto Values=Expected->GetObjectField(TEXT("totals"));const auto& Actual=Panel.Values();
 const auto Near=[](double A,double B,double Epsilon=1e-10){return FMath::IsFinite(A)&&FMath::Abs(A-B)<=FMath::Max(Epsilon,FMath::Abs(B)*Epsilon);};
 if(!Near(Actual.health,Values->GetNumberField(TEXT("health"))) || !Near(Actual.stamina,Values->GetNumberField(TEXT("stamina"))) || !Near(Actual.weight,Values->GetNumberField(TEXT("weight")),3e-7) || Actual.capacity!=Values->GetNumberField(TEXT("capacity")) || Actual.training!=Values->GetNumberField(TEXT("training")) || Actual.value!=Values->GetNumberField(TEXT("value")) || Actual.construction!=Values->GetNumberField(TEXT("construction")))return false;
 for(const auto& Field:TArray<TPair<const char*,const TCHAR*>>{{"Health",TEXT("health")},{"Stamina",TEXT("stamina")},{"Maximum equipment load",TEXT("capacity")},{"Weight",TEXT("weight")},{"Training cost",TEXT("training")},{"Base value",TEXT("value")},{"Construction cost",TEXT("construction")}}){const FString Text=EIWikiPlannerText::T(UTF8_TO_TCHAR(Field.Key))+TEXT(": ")+WikiCraftSlotProbeNumber(Values->GetNumberField(Field.Value));if(!Panel.DisplayRows().Contains(Text))return false;}
 const auto& Rows=Values->GetArrayField(TEXT("rows"));if(Actual.rows.size()!=size_t(Rows.Num()))return false;
 for(int32 I=0;I<Rows.Num();++I){const auto Row=Rows[I]->AsObject();const auto& Item=Actual.rows[size_t(I)];if(Item.key!=TCHAR_TO_UTF8(*Row->GetStringField(TEXT("key"))) || Item.title!=TCHAR_TO_UTF8(*Row->GetStringField(TEXT("title"))) || Item.count!=Row->GetNumberField(TEXT("count")) || Item.valid!=Row->GetBoolField(TEXT("valid")) || Item.ready!=Row->GetBoolField(TEXT("ready")))return false;}
 const auto Materials=Values->GetObjectField(TEXT("materials"));if(Actual.materials.size()!=size_t(Materials->Values.Num()))return false;for(const auto& Item:Actual.materials){const TSharedPtr<FJsonObject>* Row=nullptr;if(!Materials->TryGetObjectField(UTF8_TO_TCHAR(Item.key.c_str()),Row) || Item.title!=TCHAR_TO_UTF8(*(*Row)->GetStringField(TEXT("title"))) || Item.count!=(*Row)->GetNumberField(TEXT("count")))return false;}return true;
}
void WikiCraftSlotProbeFinish(const FString& Output,const TSharedRef<FJsonObject>& Report,const FString& Clipboard,bool Restore){if(Restore)FPlatformApplicationMisc::ClipboardCopy(*Clipboard);FString Json;FJsonSerializer::Serialize(Report,TJsonWriterFactory<>::Create(&Json));FFileHelper::SaveStringToFile(Json,*Output,FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);FPlatformMisc::RequestExit(false);}
}

void EIWikiCraftSlotSmoke::Start(UWorld* World) {
 FString Output,Oracle,IntentOracle;if(!FParse::Value(FCommandLine::Get(),TEXT("EIWikiCraftSlotSmoke="),Output))return;FParse::Value(FCommandLine::Get(),TEXT("EIWikiCraftSlotExpected="),Oracle);FParse::Value(FCommandLine::Get(),TEXT("EIWikiCraftIntentExpected="),IntentOracle);static bool Started=false;if(Started)return;Started=true;
 struct FState {
  TWeakObjectPtr<UWorld> World;FString Output;TSharedRef<FJsonObject> Report=MakeShared<FJsonObject>();TSharedRef<FJsonObject> ActionMetrics=MakeShared<FJsonObject>();TSharedPtr<FJsonObject> Context,IntentContext;
  std::shared_ptr<ei::Database> Database;ei::play::Tuning Tuning;size_t Quests=0,Weapons=0;bool Paused=false,Fatal=false,Labels=true,Fits=true,ArticleFits=true,BeforeActionShot=false;int32 ArticleActions=0,Step=0,Case=0,Selection=0,CleanupKeys=0;uint64 Frame=0;double Time=FPlatformTime::Seconds()+8,Deadline=FPlatformTime::Seconds()+210;
 };
 const auto State=MakeShared<FState>();State->World=World;State->Output=Output;State->Report->SetObjectField(TEXT("action_metrics_by_case"),State->ActionMetrics);FString Json;TSharedPtr<FJsonObject> Captured;if(FFileHelper::LoadFileToString(Json,*Oracle))FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json),Captured);
 if(auto* Data=UEIGameDataSubsystem::Get(World);Data && Captured.IsValid()){const FString Campaign=UTF8_TO_TCHAR(EIWikiReference::Campaign(Data->Game()).c_str());State->Report->SetStringField(TEXT("campaign"),Campaign);State->Report->SetStringField(TEXT("language"),EIText::Language());const TSharedPtr<FJsonObject>* Context=nullptr;if(Captured->TryGetObjectField(Campaign+TEXT(":")+EIText::Language(),Context))State->Context=*Context;}
 bool Codec=Captured.IsValid();int32 Cases=0;if(Captured.IsValid())for(const auto& Pair:Captured->Values)for(const auto& Value:Pair.Value->AsObject()->GetArrayField(TEXT("states"))){const auto Row=Value->AsObject();for(const auto& Entry:{Row,Row->GetObjectField(TEXT("before"))}){const auto Plan=EIWikiPlanJson::Decode(Entry->GetStringField(TEXT("url")));Codec&=Plan.has_value()&&EIWikiPlanJson::Encode(*Plan)==Entry->GetStringField(TEXT("encoded"));}++Cases;}
 FString IntentJson;TSharedPtr<FJsonObject> IntentCaptured;if(FFileHelper::LoadFileToString(IntentJson,*IntentOracle))FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(IntentJson),IntentCaptured);
 bool IntentCodec=IntentCaptured.IsValid();int32 IntentCases=0;if(IntentCaptured.IsValid()){for(const auto& Pair:IntentCaptured->Values)for(const auto& Value:Pair.Value->AsObject()->GetArrayField(TEXT("states"))){const auto Row=Value->AsObject();const auto Plan=EIWikiPlanJson::Decode(Row->GetStringField(TEXT("url")));IntentCodec&=Plan.has_value()&&EIWikiPlanJson::Encode(*Plan)==Row->GetStringField(TEXT("encoded"));++IntentCases;}const TSharedPtr<FJsonObject>* Context=nullptr;const FString Key=State->Report->GetStringField(TEXT("campaign"))+TEXT(":")+State->Report->GetStringField(TEXT("language"));if(IntentCaptured->TryGetObjectField(Key,Context))State->IntentContext=*Context;}
 State->Report->SetBoolField(TEXT("source60_intent_codec"),IntentCodec && IntentCases==60);
 State->Report->SetBoolField(TEXT("source36_codec"),Codec && Cases==36);State->Report->SetBoolField(TEXT("oracle_loaded"),State->Context.IsValid() && State->Context->GetArrayField(TEXT("states")).Num()==6 && State->IntentContext.IsValid() && State->IntentContext->GetArrayField(TEXT("states")).Num()==10);
 // Regression: a newly constructed rune spell must not depend on a prior
 // article visit. Use the actual adapter against a fresh immutable catalog,
 // independently of the UI history, and compare its exact original plan.
 if(auto* Data=UEIGameDataSubsystem::Get(World);Data && State->Context.IsValid()){
  TSharedPtr<FJsonObject> Expected;for(const auto& Row:State->Context->GetArrayField(TEXT("states")))if(Row->AsObject()->GetStringField(TEXT("name"))==TEXT("spell_free")){Expected=Row->AsObject();break;}
  if(Expected.IsValid()){const auto Model=EIWikiPlanJson::Decode(Expected->GetStringField(TEXT("url")));if(Model && Model->entries.size()==1){const auto Reference=EIWikiReference::Create(Data->Game());const auto Pages=ei::wiki::build(*Reference.View,{});const auto BeforeSize=Pages.size();const auto Specification=std::string("spell:")+ei::wiki::plan::spell(Model->entries[0]);const auto Context=ei::wiki::browse::itemContext(*Reference.View->db,Specification);State->Report->SetBoolField(TEXT("fresh_spell_not_cached"),!Context.spell.empty() && Pages.count(Context.key)==0);
   auto Fresh=ei::wiki::plan::blank(Model->campaign);const auto Result=EIWikiPlanJson::Append(*Reference.View,Pages,Fresh,UTF8_TO_TCHAR(Specification.c_str()),UTF8_TO_TCHAR(Model->entries[0].slot.value_or("").c_str()));State->Report->SetBoolField(TEXT("fresh_spell_append_matches_source"),Result==EIWikiPlanJson::AddResult::Added && EIWikiPlanJson::Encode(Fresh)==Expected->GetStringField(TEXT("encoded")));State->Report->SetBoolField(TEXT("fresh_append_catalog_unchanged"),Pages.size()==BeforeSize && Pages.count(Context.key)==0);
  }}
 }
 FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([State](float){
  auto* W=State->World.Get();if(!W || W->bIsTearingDown || !FSlateApplication::IsInitialized()){State->Report->SetStringField(TEXT("failure"),TEXT("world_or_slate_unavailable"));WikiCraftSlotProbeFinish(State->Output,State->Report,FString(),false);return false;}
  if(FPlatformTime::Seconds()<State->Time || GFrameCounter<State->Frame)return true;auto* P=EIWiki::Panel(W);auto* Data=UEIGameDataSubsystem::Get(W);
  const auto Set=[&](const TCHAR* Key,bool Value){State->Report->SetBoolField(Key,Value);};const auto Wait=[&]{State->Time=FPlatformTime::Seconds()+.2;State->Frame=GFrameCounter+4;};const auto Next=[&]{++State->Step;Wait();};
  if(FPlatformTime::Seconds()>State->Deadline){State->Report->SetStringField(TEXT("failure"),TEXT("workflow_deadline"));State->Report->SetNumberField(TEXT("failed_step"),State->Step);WikiCraftSlotProbeFinish(State->Output,State->Report,FString(),false);return false;}if(!P || !Data)return true;
  const auto Tag=[&](const TCHAR* Name){return WikiCraftSlotProbeTag(*P,FName(Name));};const auto Click=[&](const TCHAR* Name){return WikiCraftSlotProbeClick(Tag(Name));};const auto Shot=[&](const FString& Name){FScreenshotRequest::RequestScreenshot(FPaths::ChangeExtension(State->Output,TEXT(""))+TEXT("-")+Name+TEXT(".png"),true,false);};
  if(State->Fatal){if(P->IsUp() && State->CleanupKeys++<3){WikiCraftSlotProbeKey(EKeys::Escape);Wait();return true;}Set(TEXT("failure_cleanup_closed"),!P->IsUp());Set(TEXT("pause_restored"),!P->IsUp() && UGameplayStatics::IsGamePaused(W)==State->Paused);WikiCraftSlotProbeFinish(State->Output,State->Report,FString(),false);return false;}
  if(!State->Context.IsValid() || !State->IntentContext.IsValid() || !Data->Game().db){State->Report->SetStringField(TEXT("failure"),TEXT("missing_oracle_or_source"));WikiCraftSlotProbeFinish(State->Output,State->Report,FString(),false);return false;}
  const auto Fail=[&](const TCHAR* Reason){State->Report->SetStringField(TEXT("failure"),Reason);State->Report->SetNumberField(TEXT("failed_case"),State->Case);State->Fatal=true;Shot(TEXT("failure"));Wait();};
  if(State->Step==0){State->Paused=UGameplayStatics::IsGamePaused(W);State->Database=Data->Game().db;State->Quests=State->Database->table("quest_items").size();State->Weapons=State->Database->table("weapons").size();State->Tuning=ei::play::tuning();FSlateApplication::Get().SetAllUserFocusToGameViewport();WikiCraftSlotProbeKey(EKeys::F7);Next();return true;}
  if(State->Step==1){Set(TEXT("ordinary_f7"),P->IsUp());if(!Click(TEXT("WikiPlannerOpen"))){Fail(TEXT("planner_entry_missing"));return true;}Next();return true;}
  const bool Intent=State->Case>=6;const auto Row=Intent?State->IntentContext->GetArrayField(TEXT("states"))[State->Case-6]->AsObject():State->Context->GetArrayField(TEXT("states"))[State->Case]->AsObject();
  const auto Before=Intent?State->Context->GetArrayField(TEXT("states"))[0]->AsObject()->GetObjectField(TEXT("before")):Row->GetObjectField(TEXT("before"));
  const FString InitialKey=Row->GetStringField(Intent?TEXT("initial_key"):TEXT("key")),InitialVariant=Row->GetStringField(Intent?TEXT("initial_variant"):TEXT("variant")),TargetSlot=Row->GetStringField(Intent?TEXT("initial_target"):TEXT("target"));
  FString BaseTitle;if(!Intent)BaseTitle=Row->GetStringField(TEXT("base_title"));else for(const auto& Original:State->Context->GetArrayField(TEXT("states"))){const auto OriginalRow=Original->AsObject();if(OriginalRow->GetStringField(TEXT("key"))==InitialKey){BaseTitle=OriginalRow->GetStringField(TEXT("base_title"));break;}}
const FString Name=Row->GetStringField(TEXT("name"));const auto Surface=Tag(TEXT("WikiPlannerSurface"));auto* C=Surface.IsValid()?static_cast<SEIWikiPlanner*>(Surface.Get()):nullptr;
  const auto Type=[&](const TCHAR* Control,const FString& Text){if(!Click(Control)){Fail(TEXT("input_control_not_routable"));State->Report->SetStringField(TEXT("failed_control"),Control);return false;}WikiCraftSlotProbeType(Text);return true;};
  const auto Choose=[&](const TCHAR* Control,const FString& Id){const auto Index=[&]{const auto Builder=Tag(TEXT("WikiConstructorSurface"));return FString(Control).StartsWith(TEXT("WikiConstructor")) && Builder.IsValid()?static_cast<SEIWikiConstructor*>(Builder.Get())->ChoiceIndex(FName(Control),Id):C?C->ChoiceIndex(FName(Control),Id):INDEX_NONE;};
   if(State->Selection==0){if(Index()==INDEX_NONE || !Click(Control)){Fail(TEXT("choice_not_routable"));State->Report->SetStringField(TEXT("failed_control"),Control);State->Report->SetStringField(TEXT("failed_choice"),Id);return false;}State->Selection=1;Wait();return false;}if(State->Selection==1){const int32 At=Index();WikiCraftSlotProbeKey(EKeys::Home);for(int32 I=0;I<At;++I)WikiCraftSlotProbeKey(EKeys::Down);WikiCraftSlotProbeKey(EKeys::Enter);State->Selection=2;Wait();return false;}State->Selection=0;return true;};
  if(Intent && State->Step>=10) {
   const auto Builder=Tag(TEXT("WikiConstructorSurface"));auto* Workbench=Builder.IsValid()?static_cast<SEIWikiConstructor*>(Builder.Get()):nullptr;const bool ConstructorUp=Workbench && Workbench->IsUp();
   const bool Cancel=Name==TEXT("cancel_same_article") || Name==TEXT("cancel_same_article_navigate") || Name==TEXT("material_after_cancel");
   const bool DifferentArticle=Name==TEXT("different_article") || Name==TEXT("different_article_then_back");const bool DifferentBase=Name==TEXT("different_base_spell") || Name==TEXT("different_base_then_back");
   switch(State->Step) {
   case 10:
    if(Cancel || DifferentArticle){if(Click(TEXT("WikiConstructorBack")))Next();else Fail(TEXT("constructor_cancel_not_routable"));}
    else if(DifferentBase){if(Choose(TEXT("WikiConstructorSpell"),TEXT("acid_ray")))Next();}
    else if(Name==TEXT("wiki_close_reopen")){WikiCraftSlotProbeKey(EKeys::Escape);Next();}
    else if(Name==TEXT("same_family_material")){if(Choose(TEXT("WikiConstructorMaterial"),Row->GetObjectField(TEXT("material"))->GetStringField(TEXT("second"))))Next();}
    else if(Name==TEXT("rune_reset_same_family")){if(Choose(TEXT("WikiConstructorRune"),TEXT("e1")))Next();}
    else Next();break;
   case 11:
    if(Name==TEXT("cancel_same_article_navigate"))P->OpenContext(Row->GetStringField(TEXT("initial_variant")));
    else if(DifferentArticle)P->OpenContext(TEXT("spell:arrow"));
    else if(Name==TEXT("wiki_close_reopen"))WikiCraftSlotProbeKey(EKeys::Escape);
    else if(Name==TEXT("material_after_cancel"))P->OpenContext(Row->GetObjectField(TEXT("material"))->GetStringField(TEXT("second")));
    else if(Name==TEXT("rune_reset_same_family") && !Click(TEXT("WikiConstructorAddRune"))){Fail(TEXT("intent_rune_add_not_routable"));break;}
    else if(Name==TEXT("different_base_then_back")){if(Choose(TEXT("WikiConstructorSpell"),TEXT("arrow")))Next();break;}
    Next();break;
   case 12:
    if(Name==TEXT("wiki_close_reopen")){Set(TEXT("intent_close_pause_restored"),!P->IsUp() && UGameplayStatics::IsGamePaused(W)==State->Paused);WikiCraftSlotProbeKey(EKeys::F7);}
    else if(Name==TEXT("different_article_then_back"))P->OpenContext(Row->GetStringField(TEXT("initial_variant")));
    else if(Name==TEXT("rune_reset_same_family") && !Click(TEXT("WikiConstructorReset"))){Fail(TEXT("intent_rune_reset_not_routable"));break;}
    Next();break;
   case 13:if(Name==TEXT("wiki_close_reopen"))P->OpenContext(Row->GetStringField(TEXT("initial_variant")));Next();break;
   case 14:{const auto Button=Tag(ConstructorUp?TEXT("WikiConstructorAddPlan"):TEXT("WikiAddToPlan"));const auto Label=Button.IsValid()?WikiCraftSlotProbeLabel(*Button):TSharedPtr<STextBlock>();const TCHAR* ExpectedLabel=Row->GetStringField(TEXT("intent_before_add")).IsEmpty()?TEXT("Add to plan"):TEXT("Craft and equip");State->Labels&=Label.IsValid() && Label->GetText().ToString()==EIWikiPlannerText::T(ExpectedLabel);const bool ActionFits=WikiCraftSlotProbeActionFits(Button,State->Report,TEXT("intent_action_metrics"));State->Fits&=ActionFits;if(!ConstructorUp){State->ArticleFits&=ActionFits;++State->ArticleActions;State->Report->SetNumberField(TEXT("article_action_count"),State->ArticleActions);Set(TEXT("article_action_labels_unwrapped"),State->ArticleFits && State->ArticleActions==6);}State->ActionMetrics->SetObjectField(Name,State->Report->GetObjectField(TEXT("intent_action_metrics")));Set(TEXT("target_label_fits"),State->Fits);Shot(TEXT("intent-before-")+Name);Next();break;}
   case 15:if(Click(ConstructorUp?TEXT("WikiConstructorAddPlan"):TEXT("WikiAddToPlan")))Next();else Fail(TEXT("intent_add_not_routable"));break;
   case 16:{const bool Matches=C && C->IsUp() && WikiCraftSlotProbeState(*C,Row);Set(TEXT("intent_value_matches_source"),Matches);if(!Matches){if(C && C->CurrentPlan())State->Report->SetStringField(TEXT("actual_encoded"),EIWikiPlanJson::Encode(*C->CurrentPlan()));State->Report->SetStringField(TEXT("expected_encoded"),Row->GetStringField(TEXT("encoded")));Fail(TEXT("constructor_intent_scope_differs_from_source"));}else Next();break;}
   case 17:Shot(TEXT("intent-")+Name);Next();break;
   case 18:if(State->Case<15){if(!Click(TEXT("WikiPlanBack"))){Fail(TEXT("intent_back_not_routable"));break;}++State->Case;State->Step=1;Wait();}else{Set(TEXT("all10_intent_cases"),true);Set(TEXT("target_label_localized"),State->Labels);WikiCraftSlotProbeKey(EKeys::Escape);Next();}break;
   default:WikiCraftSlotProbeKey(EKeys::Escape);Set(TEXT("pause_restored"),!P->IsUp() && UGameplayStatics::IsGamePaused(W)==State->Paused);Set(TEXT("live_source_unchanged"),Data->Game().db==State->Database && State->Database->table("quest_items").size()==State->Quests && State->Database->table("weapons").size()==State->Weapons && ei::play::tuning().hpVal==State->Tuning.hpVal && ei::play::tuning().mpVal==State->Tuning.mpVal);WikiCraftSlotProbeFinish(State->Output,State->Report,FString(),false);return false;
   }
   return true;
  }
  switch(State->Step){
  case 2:if(C && !C->LinkOpen()){if(!Click(TEXT("WikiPlanImport")))Fail(TEXT("import_not_routable"));Wait();break;}if(Type(TEXT("WikiPlanLink"),Before->GetStringField(TEXT("url"))))Next();break;
  case 3:if(Click(TEXT("WikiPlanImport")))Next();else Fail(TEXT("import_not_routable"));break;
  case 4:if(!C || !WikiCraftSlotProbeState(*C,Before))Fail(TEXT("before_values_differ"));else Next();break;
  // WikiPlanner._choose_slot: the slot's own button opens its picker.
  case 5:{const FString SlotTag=TEXT("WikiPlanEquip:")+TargetSlot;if(!Tag(*SlotTag).IsValid()){Fail(TEXT("slot_button_missing"));break;}if(!Click(*SlotTag)){if(C)C->RevealControl(Tag(*SlotTag));Wait();break;}Next();break;}
  case 6:if(Type(TEXT("WikiPlanSearch"),BaseTitle))Next();break;
  case 7:if(Choose(TEXT("WikiPlanItem"),InitialKey))Next();break;
  case 8:if(InitialKey.StartsWith(TEXT("spell/")) || Choose(TEXT("WikiPlanVersion"),InitialVariant))Next();break;
  case 9:if(Click(TEXT("WikiPlanCraft")))Next();else Fail(TEXT("craft_not_routable"));break;
  case 10:if(!Name.StartsWith(TEXT("spell")) || Choose(TEXT("WikiConstructorRune"),TEXT("e1")))Next();break;
  case 11:if(!Name.StartsWith(TEXT("spell")) || Click(TEXT("WikiConstructorAddRune")))Next();else Fail(TEXT("rune_not_routable"));break;
  case 12:{if(!State->BeforeActionShot){const auto Button=Tag(TEXT("WikiConstructorAddPlan"));const auto Label=Button.IsValid()?WikiCraftSlotProbeLabel(*Button):TSharedPtr<STextBlock>();State->Labels&=Label.IsValid() && Label->GetText().ToString()==EIWikiPlannerText::T(TEXT("Craft and equip"));State->Fits&=WikiCraftSlotProbeActionFits(Button,State->Report,TEXT("target_action_metrics"));State->ActionMetrics->SetObjectField(Name,State->Report->GetObjectField(TEXT("target_action_metrics")));Set(TEXT("target_label_fits"),State->Fits);Shot(TEXT("before-")+Name);State->BeforeActionShot=true;Wait();break;}State->BeforeActionShot=false;if(Click(TEXT("WikiConstructorAddPlan")))Next();else Fail(TEXT("constructor_add_not_routable"));break;}
  case 13:{const bool Matches=C && C->IsUp() && WikiCraftSlotProbeState(*C,Row);Set(TEXT("slot_value_matches_source"),Matches);if(!Matches){if(C && C->CurrentPlan())State->Report->SetStringField(TEXT("actual_encoded"),EIWikiPlanJson::Encode(*C->CurrentPlan()));State->Report->SetStringField(TEXT("expected_encoded"),Row->GetStringField(TEXT("encoded")));Fail(TEXT("crafted_row_did_not_use_requested_slot"));}else{Shot(Name);Next();}break;}
  case 14:if(State->Case==5)Set(TEXT("all6_source_cases"),true);if(State->Case<15){if(!Click(TEXT("WikiPlanBack"))){Fail(TEXT("back_not_routable"));break;}++State->Case;State->Step=1;Wait();}else{Set(TEXT("all6_source_cases"),true);Set(TEXT("target_label_localized"),State->Labels);WikiCraftSlotProbeKey(EKeys::Escape);Next();}break;
  default:WikiCraftSlotProbeKey(EKeys::Escape);Set(TEXT("pause_restored"),!P->IsUp() && UGameplayStatics::IsGamePaused(W)==State->Paused);Set(TEXT("live_source_unchanged"),Data->Game().db==State->Database && State->Database->table("quest_items").size()==State->Quests && State->Database->table("weapons").size()==State->Weapons && ei::play::tuning().hpVal==State->Tuning.hpVal && ei::play::tuning().mpVal==State->Tuning.mpVal);WikiCraftSlotProbeFinish(State->Output,State->Report,FString(),false);return false;
  }
  return true;
 }));
}
