#include "EIWikiFigureSmoke.h"
#include "EIFigureComponent.h"
#include "EIPortraits.h"
#include "EIWiki.h"
#include "EIWikiCampaign.h"
#include "EIWikiPlanJson.h"
#include "EIWikiPlanner.h"
#include "EIGameData.h"
#include "EIText.h"
#include "Containers/Ticker.h"
#include "Dom/JsonObject.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformTime.h"
#include "Input/HittestGrid.h"
#include "Layout/WidgetPath.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "UnrealClient.h"
#include "Widgets/SWindow.h"

namespace
{
const TCHAR* const Board = TEXT("wiki-preview");

TSharedPtr<SWidget> Tagged(SWidget& Root, const FName Tag)
{
	if (Root.GetTag() == Tag) return Root.AsShared();
	if (FChildren* Children = Root.GetChildren())
	{
		for (int32 I = 0; I < Children->Num(); ++I)
		{
			if (TSharedPtr<SWidget> Found = Tagged(Children->GetChildAt(I).Get(), Tag)) return Found;
		}
	}
	return {};
}

FWidgetPath PathAt(const TSharedRef<SWidget>& Owner, const FVector2D& Point)
{
	FWidgetPath Own;
	if (!FSlateApplication::Get().GeneratePathToWidgetUnchecked(Owner, Own)) return Own;
	TArray<FWidgetAndPointer> Bubble = Own.GetWindow()->GetHittestGrid().GetBubblePath(Point, 0, false);
	return FWidgetPath(MakeArrayView(Bubble));
}

// The hit test decides the receiver, as for a real pointer.
bool Click(SEIWiki& Panel, const FName Tag)
{
	TSharedPtr<SWidget> Widget = Tagged(Panel, Tag);
	if (!Widget.IsValid()) return false;
	auto& App = FSlateApplication::Get();
	const FVector2D Point = Widget->GetCachedGeometry().LocalToAbsolute(Widget->GetCachedGeometry().GetLocalSize() * .5);
	FWidgetPath Path = PathAt(Panel.AsShared(), Point);
	if (!Path.ContainsWidget(Widget.Get())) return false;
	TSet<FKey> Buttons;
	App.RoutePointerMoveEvent(Path, FPointerEvent(0, Point, Point, Buttons, EKeys::Invalid, 0, FModifierKeysState()), true);
	Buttons.Add(EKeys::LeftMouseButton);
	const bool bDown = App.RoutePointerDownEvent(Path, FPointerEvent(0, Point, Point, Buttons, EKeys::LeftMouseButton, 0, FModifierKeysState())).IsEventHandled();
	Buttons.Reset();
	return App.RoutePointerUpEvent(Path, FPointerEvent(0, Point, Point, Buttons, EKeys::LeftMouseButton, 0, FModifierKeysState())).IsEventHandled() && bDown;
}

// A held left button from the middle of the figure, Pixels to the right.
bool Drag(SEIWiki& Panel, float Pixels)
{
	auto& App = FSlateApplication::Get();
	const FGeometry& G = Panel.GetCachedGeometry();
	const FVector2f Middle = Panel.PreviewRoomNow().GetCenter() / G.Scale;
	const FVector2D Point = G.LocalToAbsolute(FVector2D(Middle));
	FWidgetPath Path = PathAt(Panel.AsShared(), Point);
	TSet<FKey> Buttons;
	Buttons.Add(EKeys::LeftMouseButton);
	if (!App.RoutePointerDownEvent(Path, FPointerEvent(0, Point, Point, Buttons, EKeys::LeftMouseButton, 0, FModifierKeysState())).IsEventHandled()) return false;
	const FVector2D End = Point + FVector2D(Pixels, 0.0);
	App.RoutePointerMoveEvent(Path, FPointerEvent(0, End, Point, Buttons, EKeys::Invalid, 0, FModifierKeysState()), false);
	Buttons.Reset();
	App.RoutePointerUpEvent(Path, FPointerEvent(0, End, End, Buttons, EKeys::LeftMouseButton, 0, FModifierKeysState()));
	return true;
}

struct FFigureState
{
	FString Output, Base;
	TWeakObjectPtr<UWorld> World;
	double Start = FPlatformTime::Seconds();
	int32 Step = 0;
	float ClipAt = 0.0f, Yaw0 = 0.0f;
	int32 Resizes0 = 0;
	TSharedRef<FJsonObject> J = MakeShared<FJsonObject>();
};

UEIFigureComponent* Shown(UWorld* World)
{
	AEIPortraits* Stage = AEIPortraits::Find(World);
	return Stage ? Stage->BoardFigure(Board) : nullptr;
}

float YawOf(const UEIFigureComponent* F)
{
	return F ? float(F->GetComponentQuat().GetAngle()) : 0.0f;
}
}

void EIWikiFigureSmoke::Start(UWorld* World)
{
	FString Output;
	if (!FParse::Value(FCommandLine::Get(), TEXT("EIWikiFigureSmoke="), Output)) return;
	static bool bStarted = false;
	if (bStarted) return;
	bStarted = true;
	const auto S = MakeShared<FFigureState>();
	S->Output = Output;
	S->Base = FPaths::ChangeExtension(Output, TEXT(""));
	S->World = World;
	FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([S](float)
	{
		UWorld* W = S->World.Get();
		if (!W || W->bIsTearingDown || !FSlateApplication::IsInitialized()) return false;
		if (FPlatformTime::Seconds() - S->Start < 8.0 + S->Step * 2.0) return true;
		if (S->Step == 0) EIWiki::Open(W);
		SEIWiki* P = EIWiki::Panel(W);
		if (!P) return true;
		const FName Tag = FName(TEXT("WikiPreviewRight"));
		TSharedRef<FJsonObject>& J = S->J;
		switch (S->Step++)
		{
		case 0:
		{
			FString Page, Campaign;
			FParse::Value(FCommandLine::Get(), TEXT("EIWikiPage="), Page);
			// CL-536: -EIWikiCampaign=<id> browses another installed campaign (its folder from -EIWikiRoots).
			if (FParse::Value(FCommandLine::Get(), TEXT("EIWikiCampaign="), Campaign)) J->SetBoolField(TEXT("campaign_selected"), P->SelectCampaign(Campaign));
			// "creature/*": the browsed catalog's first creature page.
			if (Page.EndsWith(TEXT("/*"))) Page = P->FirstPage(Page.LeftChop(1));
			P->Navigate(Page);
			J->SetStringField(TEXT("page"), P->Current);
			J->SetStringField(TEXT("prototype"), UTF8_TO_TCHAR(P->PreviewNow().prototype.c_str()));
			J->SetStringField(TEXT("model"), UTF8_TO_TCHAR(P->PreviewNow().value.c_str()));
			J->SetBoolField(TEXT("turns"), P->PreviewTurns());
			break;
		}
		case 1:
		{
			const UEIFigureComponent* F = Shown(W);
			J->SetBoolField(TEXT("figure"), F != nullptr);
			if (F) J->SetStringField(TEXT("template"), F->Template());
			if (F)
			{
				TArray<TSharedPtr<FJsonValue>> Layers, Parts;
				for (const FString& L : F->Layers()) Layers.Add(MakeShared<FJsonValueString>(L));
				for (const FString& N : F->PartNames()) Parts.Add(MakeShared<FJsonValueString>(N));
				J->SetArrayField(TEXT("layers"), Layers);
				J->SetArrayField(TEXT("parts"), Parts);
				J->SetStringField(TEXT("weapon"), F->WeaponType());
				J->SetStringField(TEXT("clip"), F->CurrentClip());
				S->ClipAt = F->ClipTime();
				S->Yaw0 = YawOf(F);
			}
			FScreenshotRequest::RequestScreenshot(S->Base + TEXT("-front.png"), true, false);
			break;
		}
		case 2:
			if (const AEIPortraits* Stage = AEIPortraits::Find(W))
			{
				S->Resizes0 = Stage->TargetResizes;
				J->SetNumberField(TEXT("label_parts"), Stage->BoardLabelParts);  // CL-228: a unit has no labels sheet
			}
			J->SetBoolField(TEXT("idle_moves"), Shown(W) && Shown(W)->ClipTime() != S->ClipAt);
			J->SetBoolField(TEXT("drag_handled"), Drag(*P, 120.0f));
			J->SetNumberField(TEXT("turn_after_drag"), P->PreviewTurn);
			break;
		case 3:
			J->SetNumberField(TEXT("figure_angle_change"), FMath::Abs(YawOf(Shown(W)) - S->Yaw0));
			// CL-227: the turn's paints made the preview's render target anew (each one a blank frame).
			if (const AEIPortraits* Stage = AEIPortraits::Find(W)) J->SetNumberField(TEXT("drag_target_resizes"), Stage->TargetResizes - S->Resizes0);
			FScreenshotRequest::RequestScreenshot(S->Base + TEXT("-dragged.png"), true, false);
			break;
		case 4:
		{
			const float Before = P->PreviewTurn;
			J->SetBoolField(TEXT("right_clicked"), Click(*P, Tag));
			J->SetNumberField(TEXT("right_button_turn"), P->PreviewTurn - Before);
			const float Left = P->PreviewTurn;
			J->SetBoolField(TEXT("left_clicked"), Click(*P, FName(TEXT("WikiPreviewLeft"))));
			J->SetNumberField(TEXT("left_button_turn"), P->PreviewTurn - Left);
			J->SetBoolField(TEXT("in_clicked"), Click(*P, FName(TEXT("WikiPreviewIn"))));
			J->SetNumberField(TEXT("zoom_after_in"), P->PreviewZoom);
			J->SetBoolField(TEXT("out_clicked"), Click(*P, FName(TEXT("WikiPreviewOut"))));
			J->SetNumberField(TEXT("zoom_after_out"), P->PreviewZoom);
			break;
		}
		case 5:
		{
			const FGeometry& G = P->GetCachedGeometry();
			const FVector2D At = G.LocalToAbsolute(FVector2D(P->PreviewRoomNow().GetCenter() / G.Scale));
			const float Before = P->PreviewZoom;
			P->OnMouseWheel(G, FPointerEvent(0, At, At, TSet<FKey>(), EKeys::Invalid, 100.f, FModifierKeysState()));
			J->SetNumberField(TEXT("wheel_up_zoom"), P->PreviewZoom / Before);
			J->SetNumberField(TEXT("article_scroll_after_wheel"), P->ScrollPosition());
			FScreenshotRequest::RequestScreenshot(S->Base + TEXT("-zoomed.png"), true, false);
			break;
		}
		case 6:
			J->SetBoolField(TEXT("reset_clicked"), Click(*P, FName(TEXT("WikiPreviewReset"))));
			J->SetNumberField(TEXT("turn_after_reset"), P->PreviewTurn);
			J->SetNumberField(TEXT("zoom_after_reset"), P->PreviewZoom);
			// AUD-ad6c51e: -EIWikiPlanLink=<campaign> imports a build link of that campaign into the open campaign's
			// planner. Installed (-EIWikiRoots), the wiki switches to it and its planner takes the plan; else the
			// planner refuses it and keeps its plan.
			if (FString Link; FParse::Value(FCommandLine::Get(), TEXT("EIWikiPlanLink="), Link))
			{
				P->OpenPlanner();
				const TSharedPtr<SEIWikiPlanner> Before = P->PlannerNow() ? StaticCastSharedRef<SEIWikiPlanner>(P->PlannerNow()->AsShared()) : TSharedPtr<SEIWikiPlanner>();
				const ei::wiki::plan::Plan* Had = Before.IsValid() ? Before->CurrentPlan() : nullptr;
				J->SetBoolField(TEXT("plan_link_planner_open"), Before.IsValid() && Before->IsUp() && Had);
				J->SetStringField(TEXT("plan_link_home"), Had ? FString(UTF8_TO_TCHAR(Had->campaign.c_str())) : FString());
				const FString Was = Had ? EIWikiPlanJson::Encode(*Had) : FString();
				if (Before.IsValid()) Before->ImportText(EIWikiPlanJson::Url(ei::wiki::plan::blank(TCHAR_TO_UTF8(*Link)), EIText::Language()));
				const SEIWikiPlanner* After = P->PlannerNow();
				const ei::wiki::plan::Plan* Now = After ? After->CurrentPlan() : nullptr;
				if (UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(W)) J->SetStringField(TEXT("plan_link_wiki_campaign"), EIWikiCampaign::Selected(*Data));
				J->SetStringField(TEXT("plan_link_plan_campaign"), Now ? FString(UTF8_TO_TCHAR(Now->campaign.c_str())) : FString());
				J->SetBoolField(TEXT("plan_link_planner_up"), After && After->IsUp());
				J->SetNumberField(TEXT("plan_link_imports"), After ? After->Imports : -1);
				J->SetNumberField(TEXT("plan_link_refusals"), Before.IsValid() ? Before->Refusals : -1);
				J->SetBoolField(TEXT("plan_link_same_planner"), After == Before.Get());
				J->SetBoolField(TEXT("plan_link_plan_kept"), After == Before.Get() && Now && EIWikiPlanJson::Encode(*Now) == Was);
				J->SetNumberField(TEXT("plan_link_switches"), P->PlanCampaignSwitches);
			}
			break;
		default:
		{
			FString Json;
			FJsonSerializer::Serialize(J, TJsonWriterFactory<>::Create(&Json));
			FFileHelper::SaveStringToFile(Json, *S->Output, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
			FPlatformMisc::RequestExit(false);
			return false;
		}
		}
		return true;
	}));
}
