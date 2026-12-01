#include "EIMenuBoard.h"

#include "EIFigureComponent.h"
#include "EIFormats_hud.h"
#include "EIGameData.h"
#include "EIText.h"
#include "EIUIFont.h"
#include "EIUnrealConvert.h"
#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "Rendering/SlateRenderer.h"
#include "Widgets/Layout/SBox.h"
#include "Engine/Texture2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "RenderingThread.h"
#include "Slate/WidgetRenderer.h"
#include "TextureResource.h"
#include "Widgets/Text/STextBlock.h"

namespace
{
// The caption strip at this many texels a unit of the 256-unit sheet: sharp at 4K.
constexpr int32 SkinScale = 8;
const FColor Ink(189, 181, 158);      // MenuMultiplayerBoard.INK
const FColor Outline(26, 20, 15);     // and OUTLINE

// The caption's coverage (0..255), rendered with the interface's serif: W x H.
TArray<uint8> CaptionCoverage(const FString& Text, int32 W, int32 H)
{
	TArray<uint8> Out;
	Out.SetNumZeroed(W * H);
	UTextureRenderTarget2D* Target = NewObject<UTextureRenderTarget2D>();
	Target->ClearColor = FLinearColor::Transparent;
	Target->InitCustomFormat(W, H, PF_B8G8R8A8, true);
	Target->UpdateResourceImmediate(true);
	// As large as fits, centred on the strip: the longest translations narrow it.
	int32 Px = H * 3 / 4;
	const TSharedRef<FSlateFontMeasure> Measure = FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
	const float Wanted = float(Measure->Measure(Text, EIUIFont::Info(Px)).X);
	if (Wanted > float(W) * 0.9f)
	{
		Px = FMath::Max(8, FMath::FloorToInt(float(Px) * float(W) * 0.9f / Wanted));
	}
	const TSharedRef<SWidget> Widget = SNew(SBox).WidthOverride(float(W)).HeightOverride(float(H)).HAlign(HAlign_Center).VAlign(VAlign_Center)
	[
		SNew(STextBlock).Font(EIUIFont::Info(Px)).ColorAndOpacity(FLinearColor::White).Justification(ETextJustify::Center).Text(FText::FromString(Text))
	];
	Widget->SlatePrepass(1.0f);
	FWidgetRenderer Renderer(false, false);
	Renderer.DrawWidget(Target, Widget, FVector2D(W, H), 0.0f, false);
	FlushRenderingCommands();
	TArray<FColor> Pixels;
	if (FTextureRenderTargetResource* Resource = Target->GameThread_GetRenderTargetResource())
	{
		Resource->ReadPixels(Pixels);
	}
	for (int32 I = 0; I < Pixels.Num() && I < Out.Num(); ++I)
	{
		Out[I] = FMath::Max3(Pixels[I].R, Pixels[I].G, Pixels[I].B);
	}
	return Out;
}
}

bool EIMenuBoard::Install(UEIFigureComponent* Signpost, UEIGameDataSubsystem* Data)
{
	if (!Signpost || !Data || !Data->IsOpen() || !Data->Game().menus || !ei::menu::multiplayerBoardNeeded(ei::reg::parse(Data->Game().menus->read("menus.reg"))))
	{
		return false;
	}
	const ei::Image Native = Data->Game().loadImage("mainmenu00");
	if (!Native.valid() || Native.width != Native.height)
	{
		return false;
	}
	// The board made once per game folder, language and texture overlay in this process: every menu open (each
	// return to the menu, each campaign switch) enlarged the sheet, drew and read back the caption and outlined it
	// again (load audit LDP). The kept texture is rooted; a different key replaces it.
	static TWeakObjectPtr<UTexture2D> KeptBoard;
	static FString KeptBoardKey;
	const FString BoardKey = Data->CampaignRoot() + TEXT("|") + EIText::Language() + FString::Printf(TEXT("|%d|%p"),
		Native.width, Data->Game().menus->overrides.get()) + FString::Printf(TEXT("|%p"), Data->Game().textures ? Data->Game().textures->overrides.get() : nullptr);
	UTexture2D* Texture = KeptBoardKey == BoardKey ? KeptBoard.Get() : nullptr;
	if (!Texture)
	{
	// The sheet enlarged, the donor's letters cleared.
	const int32 K = FMath::Max(1, SkinScale * 256 / Native.width);
	const int32 NW = Native.width, Size = NW * K;
	const int32 Texels = Size / 256;
	ei::Image Skin;
	Skin.width = Skin.height = Size;
	Skin.name = "mainmenu00";
	std::vector<uint8_t> Big(size_t(Size) * size_t(Size) * 4);
	const std::vector<uint8_t>& From = Native.rgba();
	for (int32 Y = 0; Y < Size; ++Y)
	{
		for (int32 X = 0; X < Size; ++X)
		{
			const size_t S = size_t(Y / K * NW + X / K) * 4, D = size_t(Y * Size + X) * 4;
			for (int32 C = 0; C < 4; ++C)
			{
				Big[D + size_t(C)] = From[S + size_t(C)];
			}
		}
	}
	ei::menu::clearBoardCaption(Big, Size, Size, Texels);
	// The caption over it, outlined, in the strip's own orientation.
	const int32 W = ei::menu::BoardCaptionW * Texels, H = ei::menu::BoardCaptionH * Texels;
	// FText upper-cases by the language; FString only ASCII.
	const TArray<uint8> Cover = CaptionCoverage(FText::FromString(EIText::T(TEXT("Multiplayer"))).ToUpper().ToString(), W, H);
	const int32 Ox = ei::menu::BoardCaptionX * Texels, Oy = ei::menu::BoardCaptionY * Texels;
	const int32 Reach = FMath::Max(1, Texels * 3 / 4);
	for (int32 Y = 0; Y < H; ++Y)
	{
		for (int32 X = 0; X < W; ++X)
		{
			int32 Near = 0;
			for (int32 Dy = -Reach; Dy <= Reach; ++Dy)
			{
				for (int32 Dx = -Reach; Dx <= Reach; ++Dx)
				{
					if (Cover.IsValidIndex((Y + Dy) * W + X + Dx) && X + Dx >= 0 && X + Dx < W)
					{
						Near = FMath::Max(Near, int32(Cover[(Y + Dy) * W + X + Dx]));
					}
				}
			}
			const int32 Own = Cover[Y * W + X];
			uint8* Pixel = &Big[size_t((Oy + Y) * Size + Ox + X) * 4];
			const auto Mix = [Pixel](const FColor& C, int32 A)
			{
				Pixel[0] = uint8((Pixel[0] * (255 - A) + C.R * A) / 255);
				Pixel[1] = uint8((Pixel[1] * (255 - A) + C.G * A) / 255);
				Pixel[2] = uint8((Pixel[2] * (255 - A) + C.B * A) / 255);
			};
			Mix(Outline, Near);
			Mix(Ink, Own);
		}
	}
	Skin.mips.push_back(MoveTemp(Big));
	Texture = EIUnreal::MakeTexture(Skin, true, false, true);
	if (UTexture2D* Old = KeptBoard.Get()) Old->RemoveFromRoot();
	KeptBoard = Texture;
	KeptBoardKey = Texture ? BoardKey : FString();
	if (Texture) Texture->AddToRoot();
	}
	UMaterialInterface* Base = Data->FigureMaterial(TEXT("mainmenu00"));
	// The figure material's own parent: an instance of a dynamic instance does not take a new texture.
	const UMaterialInstance* Instance = Cast<UMaterialInstance>(Base);
	UMaterialInstanceDynamic* Material = Texture && Instance && Instance->Parent ? UMaterialInstanceDynamic::Create(Instance->Parent, Signpost) : nullptr;
	if (!Material)
	{
		return false;
	}
	Material->CopyParameterOverrides(const_cast<UMaterialInstance*>(Instance));
	Material->SetTextureParameterValue(TEXT("Tex"), Texture);
	if (!Signpost->ReplacePartShape(TEXT("button03_multiplayer"), TEXT("button06_credits"), Material))
	{
		return false;
	}
	// LiA's blank label plane belonged to the skull.
	Signpost->HidePart(TEXT("but03"));
	return true;
}
