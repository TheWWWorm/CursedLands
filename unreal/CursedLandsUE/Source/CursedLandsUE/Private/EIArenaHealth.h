#pragma once
#include "CoreMinimal.h"
#include "Widgets/SLeafWidget.h"
class AEIArenaGameMode;
class FSlateWindowElementList;
namespace EIArenaStars
{
    int32 Draw(const FGeometry& Geometry,FSlateWindowElementList& Out,int32 Layer,const FVector2D& At,int32 Count,const FLinearColor& Tint,float Scale=1.f,float Step=14.f);
    FLinearColor Tint(int32 Family);
    TSharedRef<SWidget> Widget(int32 Count,int32 Family=-1,float Scale=1.f,float Step=14.f);
}
class SEIArenaHealth : public SLeafWidget
{
public:
    SLATE_BEGIN_ARGS(SEIArenaHealth){} SLATE_ARGUMENT(AEIArenaGameMode*,Mode) SLATE_END_ARGS()
    void Construct(const FArguments& Args);
    void Fields(class FJsonObject& Json)const;
    virtual FVector2D ComputeDesiredSize(float)const override{return FVector2D::ZeroVector;}
    virtual int32 OnPaint(const FPaintArgs&,const FGeometry&,const FSlateRect&,FSlateWindowElementList&,int32,const FWidgetStyle&,bool)const override;
private:
    TWeakObjectPtr<AEIArenaGameMode> Mode;
    mutable int32 Markers=0,Numbers=0,Stars=0,HeadFallbacks=0,StarVertices=0; mutable int32 FlyingDrawn=0;
    struct FOverviewHeader {
        int32 Player=-1;FString Title,Status;FVector2D TitleExtent,StatusExtent;
        FSlateRect Rect;FVector2D TitleAt,StatusAt;bool bPainted=false;
        FString DrawnTitle;
        float TitleFontSize=14.f;
        double TitleWidth=0.0;
    };
    struct FOverviewDot {int32 Player=-1;FVector2D At;bool bFriend=false;};
    mutable TArray<FOverviewHeader> OverviewHeaders;
    mutable TArray<FOverviewDot> OverviewDots;
    mutable int32 HeaderMeasures=0;
    mutable uint64 PaintFrame=0;
    mutable FVector2D OverviewPixelScale=FVector2D(1);
    int32 DrawOverview(const FGeometry&,FSlateWindowElementList&,int32,const FVector2D&)const;
    mutable FVector2D StarSample=FVector2D(-1,-1);
    mutable FColor StarColor=FColor::White;
};
