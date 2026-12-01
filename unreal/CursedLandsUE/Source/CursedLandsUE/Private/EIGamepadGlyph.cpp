#include "EIGamepadGlyph.h"
#include "EIFormats_gamepad.h"
#include "EIText.h"
#include "Layout/Geometry.h"
#include "Rendering/DrawElements.h"
#include "Engine/Texture2D.h"
#include "ImageUtils.h"
#include "Misc/Paths.h"
#include "HAL/FileManager.h"
#include "UObject/StrongObjectPtr.h"

bool EIGamepadGlyph::DrawFace(FSlateWindowElementList& Out,const FGeometry& G,int32 Layer,
    const FString& Token,FVector2D Centre,float R,float Thickness,const FLinearColor& Colour)
{
    using ei::pad::FaceGlyph;
    const FaceGlyph Kind=ei::pad::faceGlyph(TCHAR_TO_UTF8(*Token));
    if(Kind==FaceGlyph::None)return false;
    const float Dpi=G.Scale;
    const auto Stroke=[&](TArray<FVector2f> Points) {
        for(auto& P:Points)P/=Dpi;
        FSlateDrawElement::MakeLines(Out,Layer,G.ToPaintGeometry(),Points,ESlateDrawEffect::None,Colour,true,Thickness/Dpi);
    };
    if(Kind==FaceGlyph::Cross) {
        Stroke({FVector2f(Centre-FVector2D(R,R)),FVector2f(Centre+FVector2D(R,R))});
        Stroke({FVector2f(Centre+FVector2D(-R,R)),FVector2f(Centre+FVector2D(R,-R))});
    }else if(Kind==FaceGlyph::Square) {
        Stroke({FVector2f(Centre+FVector2D(-R,-R)),FVector2f(Centre+FVector2D(R,-R)),
            FVector2f(Centre+FVector2D(R,R)),FVector2f(Centre+FVector2D(-R,R)),FVector2f(Centre+FVector2D(-R,-R))});
    }else if(Kind==FaceGlyph::Triangle) {
        Stroke({FVector2f(Centre+FVector2D(0,-R)),FVector2f(Centre+FVector2D(R,R)),
            FVector2f(Centre+FVector2D(-R,R)),FVector2f(Centre+FVector2D(0,-R))});
    }else {
        TArray<FVector2f> Points;
        for(int32 I=0;I<=32;++I)Points.Add(FVector2f(Centre+FVector2D(FMath::Cos(I*2*PI/32),FMath::Sin(I*2*PI/32))*R));
        Stroke(Points);
    }
    return true;
}

FString EIGamepadGlyph::PictureName(const std::string& Button,const std::string& Family)
{
    // PadInput.GLYPH.
    static const TMap<FString,FString> Files={{TEXT("A"),TEXT("a")},{TEXT("B"),TEXT("b")},{TEXT("X"),TEXT("x")},{TEXT("Y"),TEXT("y")},{TEXT("LB"),TEXT("lb")},{TEXT("RB"),TEXT("rb")},{TEXT("LT"),TEXT("lt")},{TEXT("RT"),TEXT("rt")},
        {TEXT("L3"),TEXT("l3")},{TEXT("R3"),TEXT("r3")},{TEXT("VIEW"),TEXT("view")},{TEXT("MENU"),TEXT("menu")},{TEXT("TOUCHPAD"),TEXT("touchpad")},{TEXT("SHARE"),TEXT("view")},{TEXT("LS"),TEXT("ls")},{TEXT("RS"),TEXT("rs")},
        {TEXT("UP"),TEXT("dpad_up")},{TEXT("DOWN"),TEXT("dpad_down")},{TEXT("LEFT"),TEXT("dpad_left")},{TEXT("RIGHT"),TEXT("dpad_right")},{TEXT("DPAD"),TEXT("dpad")},{TEXT("DPAD_LR"),TEXT("dpad_lr")},{TEXT("DPAD_UD"),TEXT("dpad_ud")}};
    const FString* File=Files.Find(UTF8_TO_TCHAR(Button.c_str()));
    if(!File)return FString();
    const FString Name=File->StartsWith(TEXT("dpad"))?*File:FString(UTF8_TO_TCHAR(Family.c_str()))+TEXT("_")+*File;
    return Name;
}

UTexture2D* EIGamepadGlyph::Picture(const std::string& Button,const std::string& Family)
{
    const FString Name=PictureName(Button,Family);
    if(Name.IsEmpty())return nullptr;
    static TMap<FString,TStrongObjectPtr<UTexture2D>> Loaded;
    if(const auto* Found=Loaded.Find(Name))return Found->Get();
    const FString Staged=FPaths::ProjectContentDir()/TEXT("ArenaUI/pad_glyphs")/(Name+TEXT(".png"));
    const FString Path=IFileManager::Get().FileExists(*Staged)?Staged:FPaths::ProjectDir()/TEXT("Assets/ArenaUI/pad_glyphs")/(Name+TEXT(".png"));
    UTexture2D* Texture=IFileManager::Get().FileExists(*Path)?FImageUtils::ImportFileAsTexture2D(Path):nullptr;
    Loaded.Add(Name,TStrongObjectPtr<UTexture2D>(Texture));
    return Texture;
}

FString EIGamepadGlyph::ButtonName(const std::string& Button,const std::string& Family)
{
    if(Button=="TOUCHPAD")return EIText::T(TEXT("Touchpad button"));
    if(Button=="SHARE")return EIText::T(TEXT("Share button"));
    const auto Token=ei::pad::label(Button,Family);
    switch(ei::pad::faceGlyph(Token)) {
    case ei::pad::FaceGlyph::Cross:return EIText::T(TEXT("Cross button"));
    case ei::pad::FaceGlyph::Circle:return EIText::T(TEXT("Circle button"));
    case ei::pad::FaceGlyph::Square:return EIText::T(TEXT("Square button"));
    case ei::pad::FaceGlyph::Triangle:return EIText::T(TEXT("Triangle button"));
    default:return UTF8_TO_TCHAR(Token.c_str());
    }
}
