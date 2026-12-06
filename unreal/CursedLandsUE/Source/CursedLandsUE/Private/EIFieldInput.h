#pragma once
#include "EIUnitView.h"
#include "EIFigureComponent.h"
#include "EILever.h"
#include "EIFormats_field_input.h"
#include "EIOptions.h"
#include "Components/StaticMeshComponent.h"

inline double EIFieldFrameThreshold(bool bDirect)
{
	return bDirect ? 0.0 : EIOptions::Get("rubber_select") * 10.0;
}

inline bool EIFieldSelectionBox(ei::controls::FieldGesture& Gesture, bool bDirect, FVector2D& A, FVector2D& B,
	auto ReadFieldPointer)
{
	if (!Gesture.active || bDirect) return false;
	float X = 0, Y = 0;
	if (!ReadFieldPointer(X, Y) || !Gesture.frame(X, Y, EIFieldFrameThreshold(bDirect))) return false;
	A = FVector2D(Gesture.x, Gesture.y);
	B = FVector2D(X, Y);
	return true;
}

// Unit.screen_rects: the displayed body's rectangles on screen, each drawn part's own (its posed bounds), for a
// native unit and a replica alike; without drawn parts the whole body's. False when nothing projects.
inline bool EIFieldBodyRects(const APlayerController& Controller,AActor* Actor,TArray<ei::controls::ScreenRect>& Out)
{
    Out.Reset();
    EIUnitView::Presentation View;
    if(!Actor || Actor->IsHidden() || !EIUnitView::ReadPresentation(Actor,View))return false;
    if(View.Figure)
        for(const UStaticMeshComponent* Part:View.Figure->Parts())
        {
            if(!Part || !Part->IsVisible() || Part->bHiddenInGame)continue;
            const FBox Box=Part->Bounds.GetBox();
            ei::controls::ScreenRect Rect;
            if(Box.IsValid && !Box.GetSize().IsNearlyZero() && EIProjectBox(Controller,Box,Rect))Out.Add(Rect);
        }
    if(!Out.IsEmpty())return true;
    FBox Body=View.Figure?View.Figure->Bounds.GetBox():FBox(ForceInit);
    if(!Body.IsValid || Body.GetSize().IsNearlyZero())Body=Actor->GetComponentsBoundingBox();
    ei::controls::ScreenRect Rect;
    if(!EIProjectBox(Controller,Body,Rect))return false;
    Out.Add(Rect);
    return true;
}

// Game._box_select: a part's rectangle meets the frame, overlapping it (Rect2i.intersects: touching an edge is not
// meeting). Before, one box round the whole figure met it inclusively, so a frame in the space between the limbs or
// on the box's edge selected the unit (AUD-51d6be1).
inline bool EIFieldRectOverlaps(const ei::controls::ScreenRect& A,const ei::controls::ScreenRect& B)
{
    return A.x0 < B.x1 && B.x0 < A.x1 && A.y0 < B.y1 && B.y0 < A.y1;
}

inline bool EIFieldBodyMeets(const APlayerController& Controller,AActor* Actor,const ei::controls::ScreenRect& Frame)
{
    TArray<ei::controls::ScreenRect> Rects;
    if(!EIFieldBodyRects(Controller,Actor,Rects))return false;
    for(const ei::controls::ScreenRect& Rect:Rects)
        if(EIFieldRectOverlaps(Rect,Frame))return true;
    return false;
}

// Each seat supplies its eligible bodies in selection order and the handle by which it knows each body.
template<class Handle, class VisitBodies>
std::vector<Handle> EIFieldBodiesInBox(const APlayerController& Controller, const FVector2D& A, const FVector2D& B, VisitBodies Visit)
{
	const ei::controls::ScreenRect Frame{float(FMath::Min(A.X, B.X)), float(FMath::Min(A.Y, B.Y)),
		float(FMath::Max(A.X, B.X)), float(FMath::Max(A.Y, B.Y))};
	std::vector<Handle> Inside;
	Visit([&](Handle Id, AActor* Body)
	{
		if (EIFieldBodyMeets(Controller, Body, Frame)) Inside.push_back(Id);
	});
	return Inside;
}
