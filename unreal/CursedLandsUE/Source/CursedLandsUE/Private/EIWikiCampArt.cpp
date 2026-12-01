#include "EIWikiCampArt.h"
#include "EIFormats_wikicampart.h"
#include "EIGameData.h"
#include "EIUnrealConvert.h"
#include "EIWikiCampaign.h"
#include "Engine/Texture2D.h"
#include "Styling/CoreStyle.h"
#include "UObject/StrongObjectPtr.h"

namespace
{
struct FWikiCampArtState
{
	FString Root;
	TStrongObjectPtr<UTexture2D> PanelTexture, ButtonTexture, SpriteTexture[4];
	FSlateBrush PanelBrush, SpriteBrush[4];
	FButtonStyle ButtonStyle;
	bool bHasPanel = false;
};
FWikiCampArtState GWikiCampArt;

void Refresh(UWorld* World)
{
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(World);
	if (!Data || !Data->IsOpen())
	{
		return;
	}
	const ei::GameData& Game = EIWikiCampaign::Source(*Data);
	const FString Root = UTF8_TO_TCHAR(Game.root.c_str());
	if (GWikiCampArt.Root == Root)
	{
		return;
	}
	GWikiCampArt.Root = Root;
	GWikiCampArt.ButtonStyle = FCoreStyle::Get().GetWidgetStyle<FButtonStyle>("Button");
	const ei::Image Panel = ei::wiki::campart::panel(Game);
	GWikiCampArt.bHasPanel = Panel.valid();
	if (GWikiCampArt.bHasPanel)
	{
		GWikiCampArt.PanelTexture.Reset(EIUnreal::MakeTexture(Panel, true, true));
		GWikiCampArt.PanelBrush = FSlateBrush();
		GWikiCampArt.PanelBrush.SetResourceObject(GWikiCampArt.PanelTexture.Get());
		GWikiCampArt.PanelBrush.ImageSize = FVector2D(Panel.width, Panel.height);
	}
	const auto Sprite = [&](int32 At, const ei::Image& Picture)
	{
		GWikiCampArt.SpriteBrush[At] = FSlateBrush();
		GWikiCampArt.SpriteTexture[At].Reset();
		if (!Picture.valid()) return;
		GWikiCampArt.SpriteTexture[At].Reset(EIUnreal::MakeTexture(Picture, true, true));
		GWikiCampArt.SpriteBrush[At].SetResourceObject(GWikiCampArt.SpriteTexture[At].Get());
		GWikiCampArt.SpriteBrush[At].ImageSize = FVector2D(Picture.width, Picture.height);
	};
	Sprite(0, ei::wiki::campart::crop(Game, "campslots", 14, 14, 100, 100));
	Sprite(1, ei::wiki::campart::crop(Game, "campslots", 142, 14, 100, 100));
	Sprite(2, ei::wiki::campart::crop(Game, "campslots", 14, 142, 100, 100));
	Sprite(3, ei::wiki::campart::board(Game, "camp"));
	const ei::Image Button = ei::wiki::campart::crop(Game, "campinfo", 124, 138, 40, 15);
	if (Button.valid())
	{
		GWikiCampArt.ButtonTexture.Reset(EIUnreal::MakeTexture(Button, true, true));
		FSlateBrush Brush;
		Brush.SetResourceObject(GWikiCampArt.ButtonTexture.Get());
		Brush.ImageSize = FVector2D(Button.width, Button.height);
		FSlateBrush Lit = Brush;
		Lit.TintColor = FLinearColor(1.2f, 1.15f, 1.0f);
		GWikiCampArt.ButtonStyle.SetNormal(Brush).SetHovered(Lit).SetPressed(Lit).SetDisabled(Brush);
		GWikiCampArt.ButtonStyle.Disabled.TintColor = FLinearColor(0.6f, 0.6f, 0.6f);
		GWikiCampArt.ButtonStyle.SetNormalPadding(FMargin(5)).SetPressedPadding(FMargin(5));
	}
}
}

const FSlateBrush* EIWikiCampArt::Panel(UWorld* World)
{
	Refresh(World);
	return GWikiCampArt.bHasPanel ? &GWikiCampArt.PanelBrush : FCoreStyle::Get().GetBrush("WhiteBrush");
}

const FButtonStyle& EIWikiCampArt::Button(UWorld* World)
{
	Refresh(World);
	return GWikiCampArt.Root.IsEmpty() ? FCoreStyle::Get().GetWidgetStyle<FButtonStyle>("Button") : GWikiCampArt.ButtonStyle;
}

const FSlateBrush* EIWikiCampArt::Sprite(UWorld* World, const char* Name)
{
	Refresh(World);
	const FString Key = Name;
	const int32 At = Key == TEXT("weapon") ? 0 : Key == TEXT("quick") ? 1 : Key == TEXT("spell") ? 2 : 3;
	return GWikiCampArt.SpriteBrush[At].GetResourceObject() ? &GWikiCampArt.SpriteBrush[At] : nullptr;
}

void EIWikiCampArt::Release()
{
	GWikiCampArt = FWikiCampArtState();
}
