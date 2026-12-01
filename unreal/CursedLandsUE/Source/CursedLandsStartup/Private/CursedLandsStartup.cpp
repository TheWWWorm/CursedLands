#include "Brushes/SlateDynamicImageBrush.h"
#include "Framework/Application/SlateApplication.h"
#include "IImageWrapperModule.h"
#include "ImageCore.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/CoreDelegates.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "RHI.h"
#include "Styling/CoreStyle.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SScaleBox.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/SWindow.h"
#include "Widgets/Text/STextBlock.h"

namespace
{
IImageWrapperModule& Images()
{
	return FModuleManager::LoadModuleChecked<IImageWrapperModule>(TEXT("ImageWrapper"));
}

TSharedRef<SWidget> MakeCover()
{
	TArray64<uint8> Bitmap;
	FImage Image;
	TSharedPtr<FSlateDynamicImageBrush> Brush;
	const FString Path = FPaths::ProjectContentDir() / TEXT("Splash/Splash.bmp");
	if (FFileHelper::LoadFileToArray(Bitmap, *Path) && Images().DecompressImage(Bitmap.GetData(), Bitmap.Num(), Image))
	{
		Image.ChangeFormat(ERawImageFormat::BGRA8, EGammaSpace::sRGB);
		if (Image.RawData.Num() <= MAX_int32)
		{
			const TArray<uint8> Pixels(Image.RawData.GetData(), int32(Image.RawData.Num()));
			Brush = FSlateDynamicImageBrush::CreateWithImageData(TEXT("CursedLandsSplash"), FVector2D(Image.SizeX, Image.SizeY), Pixels);
		}
	}

	FString Title;
	GConfig->GetString(TEXT("/Script/EngineSettings.GeneralProjectSettings"), TEXT("ProjectName"), Title, GGameIni);
	TSharedRef<SWidget> Picture = Brush
		? StaticCastSharedRef<SWidget>(SNew(SImage).Image_Lambda([Brush] { return Brush.Get(); }))
		: StaticCastSharedRef<SWidget>(SNew(STextBlock).Text(FText::FromString(Title)).Font(FCoreStyle::GetDefaultFontStyle("Regular", 42)));
	return SNew(SBorder).Padding(0).BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush"))
		.BorderBackgroundColor(FLinearColor::Black).Visibility(EVisibility::HitTestInvisible)
		[SNew(SScaleBox).Stretch(EStretch::ScaleToFit).StretchDirection(EStretchDirection::DownOnly)[Picture]];
}

class FCursedLandsStartup final : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		if (!FApp::CanEverRender() || GUsingNullRHI || GIsEditor || !FSlateApplication::IsInitialized()) return;
		Cover = MakeCover();
		Cover->SetTag(TEXT("EILoadingCover"));
		FSlateApplication& Slate = FSlateApplication::Get();
		BeforeDraw = Slate.OnPreTick().AddRaw(this, &FCursedLandsStartup::Attach);
		if (FParse::Value(FCommandLine::Get(), TEXT("EILoadingShots="), ShotPrefix))
		{
			AfterDraw = Slate.OnPostTick().AddRaw(this, &FCursedLandsStartup::Capture);
		}
		FirstGameFrame = FCoreDelegates::OnEndFrame.AddRaw(this, &FCursedLandsStartup::Remove);
	}

	virtual void ShutdownModule() override { Remove(); }

private:
	void Attach(float)
	{
		if (!IsInGameThread() || Window.IsValid()) return;
		FSlateApplication& Slate = FSlateApplication::Get();
		for (const TSharedRef<SWindow>& Target : Slate.GetTopLevelWindows())
		{
			// CreateGameWindow ticks Slate with an empty client area before it
			// installs the game viewport. Driver prompts already have content.
			if (!Target->IsRegularWindow() || Target->GetContent() != SNullWidget::NullWidget) continue;
			Target->AddOverlaySlot(9999)[Cover.ToSharedRef()];
			Window = Target;
			Slate.OnPreTick().Remove(BeforeDraw);
			break;
		}
	}

	void Capture(float)
	{
		const TSharedPtr<SWindow> Target = Window.Pin();
		if (!IsInGameThread() || !Target) return;
		FSlateApplication& Slate = FSlateApplication::Get();
		Slate.OnPostTick().Remove(AfterDraw);
		TArray<FColor> Pixels;
		FIntVector Size;
		if (!Slate.TakeScreenshot(Target.ToSharedRef(), Pixels, Size) || Pixels.IsEmpty()) return;
		for (FColor& Pixel : Pixels) Pixel.A = 255;
		TArray64<uint8> Png;
		if (Images().CompressImage(Png, EImageFormat::PNG, FImageView(Pixels.GetData(), Size.X, Size.Y))
			&& FFileHelper::SaveArrayToFile(Png, *(ShotPrefix + TEXT("-startup-0.png"))))
		{
			UE_LOG(LogTemp, Display, TEXT("EILoading: first window cover captured"));
		}
	}

	void Remove()
	{
		FCoreDelegates::OnEndFrame.Remove(FirstGameFrame);
		if (FSlateApplication::IsInitialized())
		{
			FSlateApplication& Slate = FSlateApplication::Get();
			Slate.OnPreTick().Remove(BeforeDraw);
			Slate.OnPostTick().Remove(AfterDraw);
			if (const TSharedPtr<SWindow> Target = Window.Pin(); Target && Cover)
			{
				Target->RemoveOverlaySlot(Cover.ToSharedRef());
			}
		}
		Cover.Reset();
		Window.Reset();
	}

	TSharedPtr<SWidget> Cover;
	TWeakPtr<SWindow> Window;
	FDelegateHandle BeforeDraw, AfterDraw, FirstGameFrame;
	FString ShotPrefix;
};
}

IMPLEMENT_MODULE(FCursedLandsStartup, CursedLandsStartup);
