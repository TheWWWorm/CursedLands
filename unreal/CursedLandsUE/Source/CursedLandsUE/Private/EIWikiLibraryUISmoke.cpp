#include "EIWikiLibraryUISmoke.h"
#include "Widgets/Layout/SScrollBox.h"
#include "EIWikiLibraryView.h"
#include "EIWikiLibraryJson.h"
#include "EIWikiLibraryText.h"
#include "EIWiki.h"
#include "EIWikiPlanner.h"
#include "EIWikiConstructor.h"
#include "EIWikiPlanJson.h"
#include "EIWikiReference.h"
#include "EIGameData.h"
#include "EIText.h"
#include "EIOptions.h"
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
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/DateTime.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "UnrealClient.h"
#include "Widgets/SWindow.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Fonts/FontMeasure.h"
#include "Rendering/SlateRenderer.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBox.h"
#include "Layout/ArrangedChildren.h"
#include <algorithm>
namespace {
void WikiLibraryUIKey(const FKey& Key,bool Ctrl=false){auto& App=FSlateApplication::Get();const FModifierKeysState Mods(false,false,Ctrl,false,false,false,false,false,false);App.ProcessKeyDownEvent(FKeyEvent(Key,Mods,0,false,0,0));App.ProcessKeyUpEvent(FKeyEvent(Key,FModifierKeysState(),0,false,0,0));}
TSharedPtr<SWidget> WikiLibraryUITag(SWidget& Root,const FName& WidgetTag){if(Root.GetTag()==WidgetTag)return Root.AsShared();if(auto* Children=Root.GetChildren())for(int32 I=0;I<Children->Num();++I)if(auto Found=WikiLibraryUITag(Children->GetChildAt(I).Get(),WidgetTag))return Found;return {};}
TSharedPtr<STextBlock> WikiLibraryUILabel(SWidget& Root) {
 if(Root.GetType()==FName(TEXT("STextBlock")))return StaticCastSharedRef<STextBlock>(Root.AsShared());
 if(auto* Children=Root.GetChildren())for(int32 I=0;I<Children->Num();++I)if(auto Text=WikiLibraryUILabel(Children->GetChildAt(I).Get()))return Text;return {};
}
TSharedRef<FJsonObject> WikiLibraryUIGeometry(const FGeometry& G) {
 const auto Local=G.GetLocalSize(),Min=G.LocalToAbsolute(FVector2D::ZeroVector),Max=G.LocalToAbsolute(Local);auto Out=MakeShared<FJsonObject>();
 Out->SetNumberField(TEXT("local_width"),Local.X);Out->SetNumberField(TEXT("local_height"),Local.Y);Out->SetNumberField(TEXT("layout_scale"),G.Scale);Out->SetNumberField(TEXT("absolute_left"),Min.X);Out->SetNumberField(TEXT("absolute_top"),Min.Y);Out->SetNumberField(TEXT("absolute_right"),Max.X);Out->SetNumberField(TEXT("absolute_bottom"),Max.Y);return Out;
}
bool WikiLibraryUIFitsGeometry(const FGeometry& Button,const FGeometry& Text,const FVector2D& OneLine) {
 const auto Size=Text.GetLocalSize(),Min=Text.LocalToAbsolute(FVector2D::ZeroVector),Max=Text.LocalToAbsolute(OneLine),ButtonMin=Button.LocalToAbsolute(FVector2D::ZeroVector),ButtonMax=Button.LocalToAbsolute(Button.GetLocalSize());
 const double LocalPixel=1./FMath::Max(.01f,Text.Scale);
 return Size.X+LocalPixel>=OneLine.X && Size.Y<=OneLine.Y+LocalPixel && Min.X>=ButtonMin.X-1 && Min.Y>=ButtonMin.Y-1 && Max.X<=ButtonMax.X+1 && Max.Y<=ButtonMax.Y+1;
}
bool WikiLibraryUIArrangedLabel(const SWidget& Root,const FGeometry& Geometry,FGeometry& Out) {
 if(Root.GetType()==FName(TEXT("STextBlock"))){Out=Geometry;return true;}FArrangedChildren Children(EVisibility::Visible);Root.ArrangeChildren(Geometry,Children);
 for(int32 I=0;I<Children.Num();++I)if(WikiLibraryUIArrangedLabel(Children[I].Widget.Get(),Children[I].Geometry,Out))return true;return false;
}
bool WikiLibraryUIActionFits(const TSharedPtr<SWidget>& Button,const TSharedRef<FJsonObject>& Report,const TCHAR* Key) {
 if(!Button.IsValid())return false;const auto Text=WikiLibraryUILabel(*Button);if(!Text.IsValid())return false;const auto& G=Text->GetCachedGeometry();
 // Match STextBlock's full shaping/layout path and its actual prepass scale.
 // FSlateFontMeasure at scale1 is diagnostic only, not the layout oracle.
 const auto Reference=SNew(STextBlock).Text(Text->GetText()).Font(Text->GetFont()).AutoWrapText(false);Reference->SlatePrepass(G.Scale);const FVector2D OneLine=Reference->GetDesiredSize();
 const auto Simple=FSlateApplication::Get().GetRenderer()->GetFontMeasureService()->Measure(Text->GetText(),Text->GetFont());auto Metrics=MakeShared<FJsonObject>();
 Metrics->SetObjectField(TEXT("text"),WikiLibraryUIGeometry(G));Metrics->SetObjectField(TEXT("button"),WikiLibraryUIGeometry(Button->GetCachedGeometry()));Metrics->SetNumberField(TEXT("font_point_size"),Text->GetFont().Size);Metrics->SetNumberField(TEXT("unwrapped_layout_width"),OneLine.X);Metrics->SetNumberField(TEXT("unwrapped_layout_height"),OneLine.Y);Metrics->SetNumberField(TEXT("scale1_simple_width"),Simple.X);Metrics->SetNumberField(TEXT("scale1_simple_height"),Simple.Y);
 // A real Slate button arranged in a host half its required text width must
 // fail, including when its centered label overflows rather than wrapping.
 TSharedPtr<SButton> NarrowButton;const FVector2D NarrowSize(FMath::Max(1.,OneLine.X*.5),OneLine.Y+8);
 const auto Narrow=SNew(SBox).WidthOverride(NarrowSize.X).HeightOverride(NarrowSize.Y).Clipping(EWidgetClipping::ClipToBounds)
  [SAssignNew(NarrowButton,SButton).ContentPadding(FMargin(6,2))[SNew(STextBlock).Text(Text->GetText()).Font(Text->GetFont()).AutoWrapText(false)]];
 Narrow->SlatePrepass(G.Scale);const auto Root=FGeometry::MakeRoot(NarrowSize,FSlateLayoutTransform(G.Scale));FArrangedChildren Children(EVisibility::Visible);Narrow->ArrangeChildren(Root,Children);FGeometry LabelGeometry;
 const bool NarrowArranged=Children.Num()==1 && WikiLibraryUIArrangedLabel(Children[0].Widget.Get(),Children[0].Geometry,LabelGeometry);const bool NarrowRejected=NarrowArranged && !WikiLibraryUIFitsGeometry(Children[0].Geometry,LabelGeometry,OneLine);
 Metrics->SetBoolField(TEXT("narrow_control_rejected"),NarrowRejected);if(NarrowArranged){Metrics->SetObjectField(TEXT("narrow_button"),WikiLibraryUIGeometry(Children[0].Geometry));Metrics->SetObjectField(TEXT("narrow_text"),WikiLibraryUIGeometry(LabelGeometry));}
 const bool Fits=WikiLibraryUIFitsGeometry(Button->GetCachedGeometry(),G,OneLine);Metrics->SetBoolField(TEXT("actual_fits"),Fits);Report->SetObjectField(Key,Metrics);return Fits && NarrowRejected;
}
bool WikiLibraryUIClick(const TSharedPtr<SWidget>& Widget,bool Double=false,bool Disabled=false) {
 if(!Widget.IsValid() || Widget->GetCachedGeometry().GetLocalSize().GetMin()<=0)return false;auto& App=FSlateApplication::Get();const auto Point=Widget->GetCachedGeometry().LocalToAbsolute(Widget->GetCachedGeometry().GetLocalSize()*.5);
 FWidgetPath Owner;if(!App.GeneratePathToWidgetUnchecked(Widget.ToSharedRef(),Owner))return false;auto Bubble=Owner.GetWindow()->GetHittestGrid().GetBubblePath(Point,0,false);FWidgetPath Path(MakeArrayView(Bubble));
 if(!Disabled && !Path.ContainsWidget(Widget.Get()))return false;
 if(Disabled){bool Inside=false;for(int32 I=0;I<Path.Widgets.Num();++I)Inside|=Path.Widgets[I].Widget->GetTag()==TEXT("WikiPlannerSurface");if(!Inside)return false;}
 TSet<FKey> Buttons;FPointerEvent Move(0,Point,Point,Buttons,EKeys::Invalid,0,FModifierKeysState());App.RoutePointerMoveEvent(Path,Move,true);Buttons.Add(EKeys::LeftMouseButton);FPointerEvent Down(0,Point,Point,Buttons,EKeys::LeftMouseButton,0,FModifierKeysState());
 const bool Pressed=App.RoutePointerDownEvent(Path,Down).IsEventHandled();Buttons.Reset();FPointerEvent Up(0,Point,Point,Buttons,EKeys::LeftMouseButton,0,FModifierKeysState());const bool Released=App.RoutePointerUpEvent(Path,Up).IsEventHandled();
 if(Double){const bool Repeated=App.RoutePointerDoubleClickEvent(Path,Down).IsEventHandled();App.RoutePointerUpEvent(Path,Up);return Pressed && Released && Repeated;}return Pressed && Released;
}
void WikiLibraryUIType(const FString& Text){WikiLibraryUIKey(EKeys::A,true);WikiLibraryUIKey(EKeys::BackSpace);for(TCHAR Ch:Text)FSlateApplication::Get().ProcessKeyCharEvent(FCharacterEvent(Ch,FModifierKeysState(),0,false));}
struct FWikiLibraryUIOperation {FString Name;TFunction<bool()> Run;};
struct FWikiLibraryUIState {
 TWeakObjectPtr<UWorld> World;FString Output,OriginalClipboard,File,ExpectedRoot;TSharedRef<FJsonObject> Report=MakeShared<FJsonObject>();
 TSharedPtr<FJsonObject> Context;TSharedRef<FJsonObject> Metrics=MakeShared<FJsonObject>();TMap<FString,TSharedPtr<FJsonObject>> Source;
 TMap<FString,FString> Names,Ids;TSet<FString> Checked;TArray<FWikiLibraryUIOperation> Operations;TArray<uint8> GoodBytes;
 std::shared_ptr<ei::Database> Database;ei::play::Tuning Tuning;size_t Quests=0,Weapons=0,Baseline=0;
 FString ModalName,Broken=TEXT("unique native UI corrupt-library preservation bytes");int32 Reads=0,At=0,Cleanup=0;uint64 Frame=0;double Next=0,Deadline=0,StartupWait=0;bool Paused=false,Fatal=false,Fits=true,Labels=true,Reopened=false;
 SEIWiki* Panel()const{return EIWiki::Panel(World.Get());}
 TSharedPtr<SWidget> Tag(const FString& Name)const{auto* P=Panel();return P?WikiLibraryUITag(*P,FName(*Name)):TSharedPtr<SWidget>();}
 SEIWikiLibraryView* Library()const{const auto Widget=Tag(TEXT("WikiLibrarySurface"));return Widget.IsValid()?static_cast<SEIWikiLibraryView*>(Widget.Get()):nullptr;}
 bool Click(const FString& Name){const auto Widget=Tag(Name);if(Widget.IsValid()&&Widget->GetType()==FName(TEXT("SButton"))){FString Key;
 if(Name==TEXT("WikiLibraryOpen"))Key=TEXT("Saved creations");else if(Name==TEXT("WikiSaveCreation")||Name==TEXT("WikiConstructorSave")||Name==TEXT("WikiPlanSave")||Name==TEXT("WikiLibrarySave"))Key=TEXT("Save locally");else if(Name==TEXT("WikiLibraryClose"))Key=TEXT("Close");else if(Name==TEXT("WikiLibraryCancel"))Key=TEXT("Cancel");else if(Name==TEXT("WikiLibraryCopyLink"))Key=TEXT("Copy link");else if(Name==TEXT("WikiLibraryConfirmRemove")||Name.StartsWith(TEXT("WikiLibraryRemove:")))Key=TEXT("Remove");else if(Name.StartsWith(TEXT("WikiLibraryOpen:")))Key=TEXT("Open");else if(Name.StartsWith(TEXT("WikiLibraryAdd:")))Key=TEXT("Add to plan");
 // AcceptDialog's title bar closes with its mark, in every language.
 if(!Key.IsEmpty()){const auto Text=WikiLibraryUILabel(*Widget);Labels&=Text.IsValid()&&Text->GetText().ToString()==(Name==TEXT("WikiLibraryClose")?FString(TEXT("×")):EIWikiLibraryText::T(Key));}
 if(!Key.IsEmpty()){const bool Fit=WikiLibraryUIActionFits(Widget,Report,TEXT("last_action_metrics"));Fits&=Fit;Metrics->SetObjectField(Name,Report->GetObjectField(TEXT("last_action_metrics")));}}return WikiLibraryUIClick(Widget);}
 bool Type(const FString& Control,const FString& Text){if(!Click(Control))return false;WikiLibraryUIType(Text);return true;}
 void Add(FString Name,TFunction<bool()> Run){Operations.Add({std::move(Name),std::move(Run)});}
 void Button(const FString& Name){Add(TEXT("click:")+Name,[this,Name]{return Click(Name);});}
 // The planner's rows lie under its doll, as in WikiPlanner: the page scrolls to them first.
 void Reveal(const FString& Name){Add(TEXT("reveal:")+Name,[this,Name]{const auto Box=Tag(TEXT("WikiPlanScroll"));const auto Widget=Tag(Name);if(!Box.IsValid()||!Widget.IsValid())return false;static_cast<SScrollBox*>(Box.Get())->ScrollDescendantIntoView(Widget,false,EDescendantScrollDestination::IntoView);return true;});}
 void Input(const FString& Control,const FString& Text){Add(TEXT("type:")+Control,[this,Control,Text]{return Type(Control,Text);});}
 void Key(const FKey& Value){Add(TEXT("key:")+Value.ToString(),[Value]{WikiLibraryUIKey(Value);return true;});}
 void Shot(const FString& Name){Add(TEXT("shot:")+Name,[this,Name]{FScreenshotRequest::RequestScreenshot(FPaths::ChangeExtension(Output,TEXT(""))+TEXT("-")+Name+TEXT(".png"),true,false);return true;});}
 bool Snapshot(const FString& Name){const auto Expected=Source.FindRef(Name);auto* P=Panel();const auto Actual=P?P->CreationSnapshot():std::optional<ei::wiki::library::Record>();const bool Match=Expected.IsValid()&&Actual&&FString(UTF8_TO_TCHAR(Actual->type.c_str()))==Expected->GetStringField(TEXT("type"))&&FString(UTF8_TO_TCHAR(Actual->name.c_str()))==Expected->GetStringField(TEXT("default_name"))&&EIWikiPlanJson::Encode(Actual->plan)==Expected->GetStringField(TEXT("encoded"));const auto Constructor=Tag(TEXT("WikiConstructorSurface")),Planner=Tag(TEXT("WikiPlannerSurface"));const bool Mode=Expected.IsValid()&&(Constructor.IsValid()&&static_cast<SEIWikiConstructor*>(Constructor.Get())->IsUp())==Expected->GetBoolField(TEXT("workbench_open"))&&(!Actual||Actual->type!="character"||(Planner.IsValid()&&static_cast<SEIWikiPlanner*>(Planner.Get())->IsUp()));if(Match&&Mode)Checked.Add(Name);else if(Actual){Report->SetStringField(TEXT("actual_encoded"),EIWikiPlanJson::Encode(Actual->plan));Report->SetStringField(TEXT("actual_default_name"),UTF8_TO_TCHAR(Actual->name.c_str()));}return Match&&Mode;}
 void Check(const FString& Name){Add(TEXT("source-state:")+Name,[this,Name]{return Snapshot(Name);});}
 FString NameFor(const FString& Kind)const{return Names.FindRef(Kind);}
 FString IdFor(const FString& Kind)const{return Ids.FindRef(Kind);}
 bool StoreId(const FString& Kind,const FString& ExpectedState){const auto State=EIWikiLibrary::Read();const auto Name=NameFor(Kind);const auto Row=std::find_if(State.records.begin(),State.records.end(),[&](const auto& R){return R.name==TCHAR_TO_UTF8(*Name);});const auto Expected=Source.FindRef(ExpectedState);if(State.error!=ei::wiki::library::Error::None||Row==State.records.end()||!Expected.IsValid()||EIWikiPlanJson::Encode(Row->plan)!=Expected->GetStringField(TEXT("encoded"))||FString(UTF8_TO_TCHAR(Row->type.c_str()))!=Expected->GetStringField(TEXT("type")))return false;Ids.Add(Kind,UTF8_TO_TCHAR(Row->id.c_str()));return true;}
 void LibrarySearch(const FString& Kind){Button(TEXT("WikiLibraryOpen"));Add(TEXT("cache-before-query"),[this]{if(!Library()||!Library()->IsUp())return false;Reads=Library()->DiskReads();return true;});Add(TEXT("search-record:")+Kind,[this,Kind]{return Type(TEXT("WikiLibrarySearch"),NameFor(Kind));});Add(TEXT("query-has-no-profile-reload"),[this]{return Library()&&Library()->DiskReads()==Reads;});}
 void RecordButton(const FString& Action,const FString& Kind){Add(TEXT("record:")+Action+TEXT(":")+Kind,[this,Action,Kind]{return !IdFor(Kind).IsEmpty()&&Click(TEXT("WikiLibrary")+Action+TEXT(":")+IdFor(Kind));});}
 void Import(const FString& Url){Button(TEXT("WikiPlannerOpen"));Button(TEXT("WikiPlanImport"));Input(TEXT("WikiPlanLink"),Url);Button(TEXT("WikiPlanImport"));}
};
void WikiLibraryUIFinish(const TSharedRef<FWikiLibraryUIState>& State){FPlatformApplicationMisc::ClipboardCopy(*State->OriginalClipboard);FString Json;FJsonSerializer::Serialize(State->Report,TJsonWriterFactory<>::Create(&Json));FFileHelper::SaveStringToFile(Json,*State->Output,FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);FPlatformMisc::RequestExit(false);}
bool WikiLibraryUILoad(const TSharedRef<FWikiLibraryUIState>& State){
 FString Path,Bytes;FParse::Value(FCommandLine::Get(),TEXT("EIWikiLibraryUIExpected="),Path);TSharedPtr<FJsonObject> Root;if(!Path.IsEmpty()&&FFileHelper::LoadFileToString(Bytes,*Path))FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Bytes),Root);if(!Root.IsValid())return false;
 const TSet<FString> ExpectedNames={TEXT("item_plain_snapshot"),TEXT("item_enchanted_snapshot"),TEXT("spell_runes_snapshot"),TEXT("character_snapshot"),TEXT("item_open"),TEXT("spell_open"),TEXT("item_add"),TEXT("spell_add"),TEXT("character_open"),TEXT("recipe_add_full_refused")};int32 Count=0;bool Valid=Root->Values.Num()==6;
 for(const auto& [Context,Value]:Root->Values){const auto Object=Value->AsObject();TSet<FString> Seen;for(const auto& Entry:Object->GetArrayField(TEXT("states"))){const auto Row=Entry->AsObject();const auto Name=Row->GetStringField(TEXT("name"));const auto Model=EIWikiPlanJson::Decode(Row->GetStringField(TEXT("url")));Valid&=ExpectedNames.Contains(Name)&&!Seen.Contains(Name)&&Model&&EIWikiPlanJson::Encode(*Model)==Row->GetStringField(TEXT("encoded"));Seen.Add(Name);++Count;}Valid&=Seen.Num()==10;}
 State->Report->SetBoolField(TEXT("source60_ui_codec"),Valid&&Count==60);const FString Key=State->Report->GetStringField(TEXT("campaign"))+TEXT(":")+EIText::Language();const TSharedPtr<FJsonObject>* Context=nullptr;if(Root->TryGetObjectField(Key,Context)){State->Context=*Context;for(const auto& Value:State->Context->GetArrayField(TEXT("states"))){auto Object=Value->AsObject();State->Source.Add(Object->GetStringField(TEXT("name")),Object);}}
 return Valid&&Count==60&&State->Source.Num()==10;
}
void WikiLibraryUIRun(const TSharedRef<FWikiLibraryUIState>& State){
 State->Next=FPlatformTime::Seconds()+.25;State->Frame=GFrameCounter+6;State->Deadline=State->Next+240;State->Report->SetObjectField(TEXT("ui_action_metrics"),State->Metrics);
 FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([State](float){
  auto* W=State->World.Get();if(!W||W->bIsTearingDown||!FSlateApplication::IsInitialized()){State->Report->SetStringField(TEXT("failure"),TEXT("world_or_slate_unavailable"));WikiLibraryUIFinish(State);return false;}if(FPlatformTime::Seconds()<State->Next||GFrameCounter<State->Frame)return true;auto* P=State->Panel();if(!P)return true;
  if(FPlatformTime::Seconds()>State->Deadline){State->Fatal=true;State->Report->SetStringField(TEXT("failure"),TEXT("library_ui_explicit_deadline"));}
  if(State->Fatal){if(P->IsUp()&&State->Cleanup++<5){WikiLibraryUIKey(EKeys::Escape);State->Next=FPlatformTime::Seconds()+.25;State->Frame=GFrameCounter+6;return true;}State->Report->SetBoolField(TEXT("failure_cleanup_closed"),!P->IsUp());State->Report->SetBoolField(TEXT("pause_restored"),!P->IsUp()&&UGameplayStatics::IsGamePaused(W)==State->Paused);WikiLibraryUIFinish(State);return false;}
  if(State->At<State->Operations.Num()){
   // Copy the operation before invocation, as an action may release a modal's
   // controls synchronously. Never erase a callback while executing it.
   // A fresh process still holds its loading pause for a moment: the state to restore is the game's own, sampled after it.
   if(State->Reopened && State->At==0 && UGameplayStatics::IsGamePaused(W) && !State->Report->HasField(TEXT("startup_pause_over"))){const double Now=FPlatformTime::Seconds();if(State->StartupWait==0)State->StartupWait=Now;if(Now-State->StartupWait<30){State->Next=Now+.25;State->Frame=GFrameCounter+6;return true;}State->Report->SetBoolField(TEXT("startup_pause_over"),false);}
   const auto Operation=State->Operations[State->At];if(!Operation.Run()){State->Fatal=true;State->Report->SetStringField(TEXT("failure"),TEXT("library_ui_operation_failed"));State->Report->SetStringField(TEXT("failed_operation"),Operation.Name);State->Report->SetNumberField(TEXT("failed_operation_index"),State->At);FScreenshotRequest::RequestScreenshot(FPaths::ChangeExtension(State->Output,TEXT(""))+TEXT("-ui-failure.png"),true,false);}else ++State->At;
   State->Next=FPlatformTime::Seconds()+.25;State->Frame=GFrameCounter+6;return true;
  }
  auto* Data=UEIGameDataSubsystem::Get(W);State->Report->SetBoolField(TEXT("ordinary_escape_closed"),!P->IsUp());State->Report->SetBoolField(TEXT("pause_restored"),!P->IsUp()&&UGameplayStatics::IsGamePaused(W)==State->Paused);State->Report->SetBoolField(TEXT("ui_all_actions_fit"),State->Fits);State->Report->SetBoolField(TEXT("ui_labels_localized"),State->Labels);State->Report->SetNumberField(TEXT("ui_source_state_count"),State->Checked.Num());State->Report->SetBoolField(TEXT("live_source_unchanged"),Data&&Data->Game().db==State->Database&&Data->Game().db->table("quest_items").size()==State->Quests&&Data->Game().db->table("weapons").size()==State->Weapons&&ei::play::tuning().hpVal==State->Tuning.hpVal&&ei::play::tuning().mpVal==State->Tuning.mpVal);State->Report->SetBoolField(State->Reopened?TEXT("fresh_process_workflow_complete"):TEXT("library_workflow_complete"),State->Fits&&State->Labels&&State->Checked.Num()==(State->Reopened?1:10)&&!P->IsUp()&&UGameplayStatics::IsGamePaused(W)==State->Paused);WikiLibraryUIFinish(State);return false;
 }));
}
}
void EIWikiLibraryUISmoke::Start(UWorld* World,const FString& Output,TSharedRef<FJsonObject> Report,bool PreviouslyPaused){
 const auto State=MakeShared<FWikiLibraryUIState>();State->World=World;State->Output=Output;State->Report=Report;State->Paused=PreviouslyPaused;State->File=EIWikiLibrary::Path();FPlatformApplicationMisc::ClipboardPaste(State->OriginalClipboard);auto* Data=UEIGameDataSubsystem::Get(World);
 if(Data){State->Database=Data->Game().db;State->Quests=State->Database->table("quest_items").size();State->Weapons=State->Database->table("weapons").size();State->Tuning=ei::play::tuning();}
 if(!WikiLibraryUILoad(State)){State->Report->SetStringField(TEXT("failure"),TEXT("missing_or_incomplete_ui_source60"));State->Fatal=true;WikiLibraryUIRun(State);return;}auto* S=&State.Get();State->Baseline=EIWikiLibrary::Read().records.size();
 const auto PlanUrl=[S](const TCHAR* Name){return S->Source.FindRef(Name)->GetStringField(TEXT("url"));};
 State->Shot(TEXT("library-entry-before"));State->Add(TEXT("entry-label-localized"),[S]{const auto W=S->Tag(TEXT("WikiLibraryOpen"));const auto Label=W.IsValid()?WikiLibraryUILabel(*W):TSharedPtr<STextBlock>();S->Labels&=Label.IsValid()&&Label->GetText().ToString()==EIWikiLibraryText::T(TEXT("Saved creations"));return S->Labels;});
 const TCHAR* Snapshots[]={TEXT("item_plain_snapshot"),TEXT("item_enchanted_snapshot"),TEXT("spell_runes_snapshot"),TEXT("character_snapshot")};const TCHAR* Kinds[]={TEXT("plain"),TEXT("item"),TEXT("spell"),TEXT("character")};
 for(int32 Index=0;Index<4;++Index){
  const FString Name=Snapshots[Index],Kind=Kinds[Index];const auto Expected=State->Source.FindRef(Name);State->Names.Add(Kind,Index==0?State->Context->GetObjectField(TEXT("dialogs"))->GetStringField(TEXT("saved_name")):Expected->GetStringField(TEXT("default_name"))+FString::Printf(TEXT(" · %d"),Index+1));
  State->Import(PlanUrl(Snapshots[Index]));if(Index!=3){State->Reveal(TEXT("WikiPlanArticle0"));State->Button(TEXT("WikiPlanArticle0"));if(Index!=0)State->Button(TEXT("WikiWorkbenchOpen"));}State->Check(Name);
  const FString Save=Index==0?TEXT("WikiSaveCreation"):Index==3?TEXT("WikiPlanSave"):TEXT("WikiConstructorSave");State->Button(Save);
  State->Add(TEXT("actual-default-name:")+Kind,[S,Name]{const auto W=S->Tag(TEXT("WikiLibraryName"));const auto Input=W.IsValid()?static_cast<SEditableTextBox*>(W.Get()):nullptr;return Input&&Input->GetText().ToString()==S->Source.FindRef(Name)->GetStringField(TEXT("default_name"));});
  State->Shot(TEXT("save-name-")+Kind);
  if(Index==0){
   State->Add(TEXT("before-blank-profile-bytes"),[S]{return FFileHelper::LoadFileToArray(S->GoodBytes,*S->File);});State->Input(TEXT("WikiLibraryName"),TEXT("   "));State->Button(TEXT("WikiLibrarySave"));
   State->Add(TEXT("blank-name-native-refused"),[S]{TArray<uint8> After;const auto Status=S->Tag(TEXT("WikiLibraryStatus"));const auto Label=Status.IsValid()?WikiLibraryUILabel(*Status):TSharedPtr<STextBlock>();return S->Library()&&S->Library()->IsUp()&&FFileHelper::LoadFileToArray(After,*S->File)&&After==S->GoodBytes&&Label.IsValid()&&Label->GetText().ToString()==EIWikiLibraryText::T(TEXT("Enter a name for this creation."));});State->Shot(TEXT("blank-refused"));State->Key(EKeys::Escape);State->Check(Name);State->Button(Save);
   State->Button(TEXT("WikiLibraryCopyLink"));State->Add(TEXT("actual-backup-clipboard-plan"),[S,Name]{FString Clipboard;FPlatformApplicationMisc::ClipboardPaste(Clipboard);const auto Plan=EIWikiPlanJson::Decode(Clipboard);return Plan&&EIWikiPlanJson::Encode(*Plan)==S->Source.FindRef(Name)->GetStringField(TEXT("encoded"));});
   State->Input(TEXT("WikiLibraryName"),State->NameFor(Kind)+State->NameFor(Kind).Left(2));State->Add(TEXT("actual120-codepoint-name-clip"),[S,Kind]{const auto W=S->Tag(TEXT("WikiLibraryName"));const auto Input=W.IsValid()?static_cast<SEditableTextBox*>(W.Get()):nullptr;return Input&&Input->GetText().ToString()==S->NameFor(Kind);});
  }else{
   if(Index==3){State->Button(TEXT("WikiLibraryCancel"));State->Check(Name);State->Button(Save);}State->Input(TEXT("WikiLibraryName"),State->NameFor(Kind));
  }
  if(Index==3)State->Key(EKeys::Enter);else State->Button(TEXT("WikiLibrarySave"));State->Add(TEXT("actual-save-and-reopen:")+Kind,[S,Kind,Name]{return S->Library()&&!S->Library()->IsUp()&&S->StoreId(Kind,Name);});State->Check(Name);
  if(Index==3){
   State->Button(TEXT("WikiPlanSave"));State->Input(TEXT("WikiLibraryName"),TEXT("Corrupt storage attempt"));State->Add(TEXT("inject-only-explicit-profile-corruption"),[S]{if(!FFileHelper::LoadFileToArray(S->GoodBytes,*S->File)||!FFileHelper::SaveArrayToFile(S->GoodBytes,*(FPaths::ChangeExtension(S->Output,TEXT(""))+TEXT("-profile-before-corrupt.json"))))return false;return FFileHelper::SaveStringToFile(S->Broken,*S->File,FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);});State->Button(TEXT("WikiLibrarySave"));
   State->Add(TEXT("actual-ui-corrupt-file-preserved"),[S]{FString After;const auto W=S->Tag(TEXT("WikiLibraryStatus"));const auto Label=W.IsValid()?WikiLibraryUILabel(*W):TSharedPtr<STextBlock>();const bool Pass=S->Library()&&S->Library()->IsUp()&&FFileHelper::LoadFileToString(After,*S->File)&&After==S->Broken&&Label.IsValid()&&Label->GetText().ToString()==EIWikiLibraryText::T(TEXT("Saved creations cannot be read. Existing data was left untouched."));S->Report->SetBoolField(TEXT("ui_corrupt_exact_bytes_preserved"),Pass);return Pass;});State->Shot(TEXT("ui-corrupt-refused"));State->Add(TEXT("restore-owned-profile-only"),[S]{return FFileHelper::SaveArrayToFile(S->GoodBytes,*S->File);});State->Key(EKeys::Escape);State->Check(Name);
  }
  if(Index!=0)State->Key(EKeys::Escape);
 }
 const TCHAR* OpenKinds[]={TEXT("item"),TEXT("spell"),TEXT("character")};const TCHAR* OpenStates[]={TEXT("item_open"),TEXT("spell_open"),TEXT("character_open")};
 for(int32 Index=0;Index<3;++Index){const FString Kind=OpenKinds[Index];State->LibrarySearch(Kind);State->Shot(TEXT("library-")+Kind);State->RecordButton(TEXT("Open"),Kind);State->Check(OpenStates[Index]);State->Shot(TEXT("opened-")+Kind);State->Key(EKeys::Escape);}
 const auto Campaign=State->Database?EIWikiReference::Campaign(Data->Game()):std::string();const FString Blank=EIWikiPlanJson::Url(ei::wiki::plan::blank(Campaign),EIText::Language());
 for(int32 Index=0;Index<2;++Index){const FString Kind=Index==0?TEXT("item"):TEXT("spell");State->Import(Blank);State->LibrarySearch(Kind);State->RecordButton(TEXT("Add"),Kind);State->Check(Index==0?TEXT("item_add"):TEXT("spell_add"));State->Shot(TEXT("added-")+Kind);State->Key(EKeys::Escape);}
 State->Import(PlanUrl(TEXT("recipe_add_full_refused")));State->LibrarySearch(TEXT("item"));State->RecordButton(TEXT("Add"),TEXT("item"));State->Check(TEXT("recipe_add_full_refused"));State->Add(TEXT("full32-no-mutation-library-visible"),[S]{const auto W=S->Tag(TEXT("WikiLibraryStatus"));const auto Label=W.IsValid()?WikiLibraryUILabel(*W):TSharedPtr<STextBlock>();return S->Library()&&S->Library()->IsUp()&&Label.IsValid()&&Label->GetText().ToString()==S->Source.FindRef(TEXT("recipe_add_full_refused"))->GetStringField(TEXT("status"));});State->Shot(TEXT("full32-refused"));State->Key(EKeys::Escape);State->Key(EKeys::Escape);
 // Popup Escape closes exactly one modal level; filtering remains cached.
 State->LibrarySearch(TEXT("plain"));State->Button(TEXT("WikiLibraryFilter"));State->Key(EKeys::Escape);State->Add(TEXT("popup-escape-retains-library"),[S]{return S->Library()&&S->Library()->IsUp()&&!FSlateApplication::Get().AnyMenusVisible()&&S->Library()->DiskReads()==S->Reads;});
 State->Button(TEXT("WikiLibraryFilter"));State->Add(TEXT("select-character-filter-genuine-keys"),[]{WikiLibraryUIKey(EKeys::Home);for(int32 I=0;I<3;++I)WikiLibraryUIKey(EKeys::Down);WikiLibraryUIKey(EKeys::Enter);return true;});State->Add(TEXT("type-filter-does-not-read-profile"),[S]{return S->Library()&&S->Library()->DiskReads()==S->Reads&&!S->Tag(TEXT("WikiLibraryOpen:")+S->IdFor(TEXT("plain"))).IsValid();});
 State->Button(TEXT("WikiLibraryFilter"));State->Add(TEXT("restore-all-filter-genuine-keys"),[]{WikiLibraryUIKey(EKeys::Home);WikiLibraryUIKey(EKeys::Enter);return true;});State->RecordButton(TEXT("Remove"),TEXT("plain"));State->Shot(TEXT("remove-confirm-before-cancel"));State->Add(TEXT("before-cancel-profile-bytes"),[S]{return FFileHelper::LoadFileToArray(S->GoodBytes,*S->File);});State->Key(EKeys::Escape);State->Add(TEXT("cancel-remove-preserves-exact-profile"),[S]{TArray<uint8> After;return S->Library()&&S->Library()->IsUp()&&FFileHelper::LoadFileToArray(After,*S->File)&&After==S->GoodBytes;});State->Button(TEXT("WikiLibraryClose"));
 for(const TCHAR* KindValue:{TEXT("plain"),TEXT("item"),TEXT("spell")}){const FString Kind=KindValue;State->LibrarySearch(Kind);State->RecordButton(TEXT("Remove"),Kind);if(Kind==TEXT("spell"))State->Key(EKeys::Enter);else State->Button(TEXT("WikiLibraryConfirmRemove"));State->Add(TEXT("selective-ui-remove:")+Kind,[S,Kind]{const auto Now=EIWikiLibrary::Read();return Now.error==ei::wiki::library::Error::None&&std::none_of(Now.records.begin(),Now.records.end(),[&](const auto& Row){return Row.id==TCHAR_TO_UTF8(*S->IdFor(Kind));})&&std::any_of(Now.records.begin(),Now.records.end(),[&](const auto& Row){return Row.id==TCHAR_TO_UTF8(*S->IdFor(TEXT("character")));});});State->Key(EKeys::Escape);}
 State->LibrarySearch(TEXT("character"));State->Shot(TEXT("carry-record-final"));State->Add(TEXT("retained-for-fresh-process"),[S]{const auto Now=EIWikiLibrary::Read();const bool Pass=Now.error==ei::wiki::library::Error::None&&Now.records.size()==S->Baseline+1&&S->StoreId(TEXT("character"),TEXT("character_snapshot"));S->Report->SetBoolField(TEXT("ui_selective_remove_keeps_other_records"),Pass);S->Report->SetStringField(TEXT("carry_record_id"),S->IdFor(TEXT("character")));S->Report->SetStringField(TEXT("carry_record_name"),S->NameFor(TEXT("character")));return Pass;});State->Key(EKeys::Escape);State->Key(EKeys::Escape);WikiLibraryUIRun(State);
}
void EIWikiLibraryUISmoke::Reopen(UWorld* World,const FString& Output,const FString& ProfileRoot){
 const auto State=MakeShared<FWikiLibraryUIState>();State->World=World;State->Output=Output;State->Reopened=true;State->File=EIWikiLibrary::Path();FPlatformApplicationMisc::ClipboardPaste(State->OriginalClipboard);auto* Data=UEIGameDataSubsystem::Get(World);State->Report->SetStringField(TEXT("campaign"),Data?UTF8_TO_TCHAR(EIWikiReference::Campaign(Data->Game()).c_str()):TEXT(""));State->Report->SetStringField(TEXT("language"),EIText::Language());
 if(Data){State->Database=Data->Game().db;State->Quests=State->Database->table("quest_items").size();State->Weapons=State->Database->table("weapons").size();State->Tuning=ei::play::tuning();}
 const bool Profile=!ProfileRoot.IsEmpty()&&FPaths::IsSamePath(FPaths::GetPath(State->File),FPaths::ConvertRelativePathToFull(ProfileRoot))&&FPaths::IsSamePath(FPaths::GetPath(EIOptions::Path()),FPaths::ConvertRelativePathToFull(ProfileRoot))&&FPaths::FileExists(State->File);State->Report->SetBoolField(TEXT("actual_existing_isolated_profile"),Profile);
 if(!Profile||!WikiLibraryUILoad(State)){State->Fatal=true;State->Report->SetStringField(TEXT("failure"),TEXT("fresh_process_profile_or_oracle_invalid"));WikiLibraryUIRun(State);return;}
 const auto Source=State->Source.FindRef(TEXT("character_snapshot"));const FString Name=Source->GetStringField(TEXT("default_name"))+TEXT(" · 4");State->Names.Add(TEXT("character"),Name);const auto Stored=EIWikiLibrary::Read();State->Report->SetBoolField(TEXT("fresh_process_disk_record_valid"),Stored.error==ei::wiki::library::Error::None&&Stored.records.size()==3&&State->StoreId(TEXT("character"),TEXT("character_snapshot")));if(!State->Report->GetBoolField(TEXT("fresh_process_disk_record_valid"))){State->Fatal=true;State->Report->SetStringField(TEXT("failure"),TEXT("fresh_process_saved_record_missing"));WikiLibraryUIRun(State);return;}
 auto* S=&State.Get();State->Add(TEXT("ordinary-f7-in-fresh-process"),[S]{S->Paused=UGameplayStatics::IsGamePaused(S->World.Get());FSlateApplication::Get().SetAllUserFocusToGameViewport();WikiLibraryUIKey(EKeys::F7);return true;});State->Add(TEXT("wiki-visible-in-fresh-process"),[S]{return S->Panel()&&S->Panel()->IsUp();});State->LibrarySearch(TEXT("character"));State->Shot(TEXT("fresh-process-library"));State->RecordButton(TEXT("Open"),TEXT("character"));State->Check(TEXT("character_open"));State->Shot(TEXT("fresh-process-character-open"));State->Key(EKeys::Escape);State->Key(EKeys::Escape);WikiLibraryUIRun(State);
}
