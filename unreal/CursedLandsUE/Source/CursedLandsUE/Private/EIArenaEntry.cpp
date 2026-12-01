#include "EIArenaEntry.h"
#include "EIArenaText.h"
#include "EIStoneButton.h"
#include "EIUIFont.h"
#include "Framework/Application/SlateApplication.h"
#include "Layout/WidgetPath.h"
#include "Input/HittestGrid.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/SToolTip.h"
#include "Styling/CoreStyle.h"

TSharedPtr<SWidget> SEIArenaEntry::Button()const{return OpenButton;}

void SEIArenaEntry::Construct(const FArguments& Args)
{
    SetVisibility(EVisibility::SelfHitTestInvisible);
    // MainMenu._arena_pve_button: 288 x 64 of the menu's stone, beside Mods and rules.
    SAssignNew(OpenButton,SEIStoneButton).Text(EIArenaText::T(TEXT("Autochess"))).Pixels(Args._Pixels).Scale(Args._Scale).OnClicked(Args._OnOpen);
    OpenButton->SetTextures(Args._Rim,Args._Face);
    OpenButton->SetToolTip(SNew(SToolTip)[SNew(STextBlock).Font(EIUIFont::Info(17)).WrapTextAt(420)
        .Text(FText::FromString(EIArenaText::T(TEXT("Recruit creatures from Gipath, Ingos and Suslanger. Survive thirty battles."))))]);
    ChildSlot[SNew(SBox).HAlign(HAlign_Left).VAlign(VAlign_Top).Padding(Args._Place)[OpenButton.ToSharedRef()]];
}

void SEIArenaEntry::SmokeTick()
{
    if(SmokeClicked||!GetVisibility().IsVisible()||!OpenButton||!OpenButton->IsEnabled())return;
    FString Output;if(!FParse::Value(FCommandLine::Get(),TEXT("EIArenaSmoke="),Output))return;
    if(SmokeSince==0){SmokeSince=FPlatformTime::Seconds();return;}
    if(FPlatformTime::Seconds()-SmokeSince<2||OpenButton->GetCachedGeometry().GetLocalSize().IsNearlyZero())return;
    auto& App=FSlateApplication::Get();const auto& Geometry=OpenButton->GetCachedGeometry();
    const FVector2D Point=Geometry.LocalToAbsolute(Geometry.GetLocalSize()*.5);
    FWidgetPath OwnerPath;if(!App.GeneratePathToWidgetUnchecked(OpenButton.ToSharedRef(),OwnerPath))return;
    auto Bubble=OwnerPath.GetWindow()->GetHittestGrid().GetBubblePath(Point,0,false);FWidgetPath Path(MakeArrayView(Bubble));
    if(!Path.ContainsWidget(OpenButton.Get()))return;
    TSet<FKey> Pressed;
    FPointerEvent Move(0,Point,Point,Pressed,EKeys::Invalid,0,FModifierKeysState());
    App.RoutePointerMoveEvent(Path,Move,true);Pressed.Add(EKeys::LeftMouseButton);
    FPointerEvent Down(0,Point,Point,Pressed,EKeys::LeftMouseButton,0,FModifierKeysState());
    const bool Handled=App.RoutePointerDownEvent(Path,Down).IsEventHandled();
    Pressed.Reset();FPointerEvent Up(0,Point,Point,Pressed,EKeys::LeftMouseButton,0,FModifierKeysState());
    SmokeClicked=App.RoutePointerUpEvent(Path,Up).IsEventHandled()&&Handled;
}
FString SEIArenaEntry::Label()const{return OpenButton.IsValid()?OpenButton->Label():FString();}
