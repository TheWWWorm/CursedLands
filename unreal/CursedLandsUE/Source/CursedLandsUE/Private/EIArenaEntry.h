#pragma once
#include "CoreMinimal.h"
#include "Widgets/SCompoundWidget.h"

class SEIArenaEntry : public SCompoundWidget
{
public:
    SLATE_BEGIN_ARGS(SEIArenaEntry):_Rim(nullptr),_Face(nullptr){}
    SLATE_EVENT(FSimpleDelegate,OnOpen)
    SLATE_ARGUMENT(class UTexture2D*,Rim)
    SLATE_ARGUMENT(class UTexture2D*,Face)
    SLATE_ATTRIBUTE(FVector2D,Pixels)
    SLATE_ATTRIBUTE(float,Scale)
    SLATE_ATTRIBUTE(FMargin,Place)
    SLATE_END_ARGS()
    void Construct(const FArguments& Args);
    TSharedPtr<SWidget> Button()const;
    FString Label()const;  // the button's text (CL-483)
    void SmokeTick();
private:
    TSharedPtr<class SEIStoneButton> OpenButton;
    double SmokeSince=0;
    bool SmokeClicked=false;
};
