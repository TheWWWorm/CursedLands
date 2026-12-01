#pragma once
#include "EIUnitView.h"
#include "EIFigureComponent.h"
#include "EILever.h"
#include "EIFormats_field_input.h"
#include "EIOptions.h"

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

// Selection uses the displayed body's bounds for both native units and replicas.
inline bool EIFieldBodyMeets(const APlayerController& Controller,AActor* Actor,const ei::controls::ScreenRect& Frame)
{
    EIUnitView::Presentation View;
    if(!Actor || Actor->IsHidden() || !EIUnitView::ReadPresentation(Actor,View))return false;
    FBox Body=View.Figure?View.Figure->Bounds.GetBox():FBox(ForceInit);
    if(!Body.IsValid || Body.GetSize().IsNearlyZero())Body=Actor->GetComponentsBoundingBox();
    ei::controls::ScreenRect Rect;
    return EIProjectBox(Controller,Body,Rect) && Rect.meets(Frame);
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
