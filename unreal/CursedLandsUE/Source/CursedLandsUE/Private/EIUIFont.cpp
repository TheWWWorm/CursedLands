#include "EIUIFont.h"

#include "Engine/Font.h"
#include "Fonts/CompositeFont.h"
#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Rendering/SlateRenderer.h"

namespace EIUIFont
{
const TSharedPtr<FStandaloneCompositeFont>& Composite(FString* OutFile)
{
	static FString File;
	static TSharedPtr<FStandaloneCompositeFont> Font = []
	{
		const FString Windows = FPlatformMisc::GetEnvironmentVariable(TEXT("WINDIR")) / TEXT("Fonts");
		for (const FString& Path : {Windows / TEXT("times.ttf"), FString(TEXT("/usr/share/fonts/truetype/msttcorefonts/Times_New_Roman.ttf")),
				 FString(TEXT("/System/Library/Fonts/Supplemental/Times New Roman.ttf")), FString(TEXT("/usr/share/fonts/truetype/liberation/LiberationSerif-Regular.ttf")),
				 FString(TEXT("/usr/share/fonts/liberation-serif/LiberationSerif-Regular.ttf")), FString(TEXT("/usr/share/fonts/truetype/dejavu/DejaVuSerif.ttf"))})
		{
			if (FPaths::FileExists(Path))
			{
				File = Path;
				return TSharedPtr<FStandaloneCompositeFont>(MakeShared<FStandaloneCompositeFont>(TEXT("EIDialog"), Path, EFontHinting::Default, EFontLoadingPolicy::LazyLoad));
			}
		}
		return TSharedPtr<FStandaloneCompositeFont>();
	}();
	if (OutFile)
	{
		*OutFile = File;
	}
	return Font;
}

FVector2f Metrics()
{
	static const FVector2f Values = []
	{
		FString File;
		Composite(&File);
		TArray<uint8> B;
		if (File.IsEmpty() || !FFileHelper::LoadFileToArray(B, *File) || B.Num() < 12)
		{
			return FVector2f::ZeroVector;
		}
		auto U16 = [&B](int32 At) { return At + 1 < B.Num() ? int32(B[At]) << 8 | B[At + 1] : 0; };
		auto U32 = [&B, &U16](int32 At) { return uint32(U16(At)) << 16 | uint32(U16(At + 2)); };
		int32 Head = -1, Hhea = -1;
		for (int32 I = 0, N = U16(4); I < N; ++I)
		{
			const int32 Rec = 12 + 16 * I;
			const uint32 Tag = U32(Rec);
			Head = Tag == 0x68656164 ? int32(U32(Rec + 8)) : Head;  // 'head'
			Hhea = Tag == 0x68686561 ? int32(U32(Rec + 8)) : Hhea;  // 'hhea'
		}
		const int32 Em = Head >= 0 ? U16(Head + 18) : 0;
		if (Em <= 0 || Hhea < 0)
		{
			return FVector2f::ZeroVector;
		}
		return FVector2f(float(int16(U16(Hhea + 4))) / float(Em), -float(int16(U16(Hhea + 6))) / float(Em));
	}();
	return Values;
}

FSlateFontInfo Sans(int32 Px)
{
	static UFont* Roboto = []
	{
		UFont* F = LoadObject<UFont>(nullptr, TEXT("/Engine/EngineFonts/Roboto.Roboto"));
		if (F)
		{
			F->AddToRoot();  // kept for the session
		}
		return F;
	}();
	FSlateFontInfo Font(Roboto, 10);
	Font.Size = float(Px) * 0.75f;
	return Font;
}

FSlateFontInfo WikiSans(int32 Px)
{
	static TSharedPtr<FStandaloneCompositeFont> Font = []
	{
		const FString Path = FPaths::ProjectDir() / TEXT("Resources/WikiFonts/LiberationSans-Regular.ttf");
		return FPaths::FileExists(Path)
			? TSharedPtr<FStandaloneCompositeFont>(MakeShared<FStandaloneCompositeFont>(TEXT("EIWikiSans"), Path, EFontHinting::Default, EFontLoadingPolicy::LazyLoad))
			: TSharedPtr<FStandaloneCompositeFont>();
	}();
	return Font.IsValid() ? FSlateFontInfo(Font, float(Px) * 0.75f) : Sans(Px);
}

FSlateFontInfo WikiBold(int32 Px)
{
	static TSharedPtr<FStandaloneCompositeFont> Font = []
	{
		const FString Path = FPaths::ProjectDir() / TEXT("Resources/WikiFonts/LiberationSans-Bold.ttf");
		return FPaths::FileExists(Path)
			? TSharedPtr<FStandaloneCompositeFont>(MakeShared<FStandaloneCompositeFont>(TEXT("EIWikiBold"), Path, EFontHinting::Default, EFontLoadingPolicy::LazyLoad))
			: TSharedPtr<FStandaloneCompositeFont>();
	}();
	return Font.IsValid() ? FSlateFontInfo(Font, float(Px) * 0.75f) : WikiSans(Px);
}

FSlateFontInfo WikiSerif(int32 Px)
{
	static TSharedPtr<FStandaloneCompositeFont> Font = []
	{
		const FString Path = FPaths::ProjectDir() / TEXT("Resources/WikiFonts/LiberationSerif-Regular.ttf");
		return FPaths::FileExists(Path)
			? TSharedPtr<FStandaloneCompositeFont>(MakeShared<FStandaloneCompositeFont>(TEXT("EIWikiSerif"), Path, EFontHinting::Default, EFontLoadingPolicy::LazyLoad))
			: TSharedPtr<FStandaloneCompositeFont>();
	}();
	return Font.IsValid() ? FSlateFontInfo(Font, float(Px) * 0.75f) : Info(Px);
}

FSlateFontInfo ConsoleMono(int32 Px)
{
	static TSharedPtr<FStandaloneCompositeFont> Font = []
	{
		const FString Path = FPaths::ProjectDir() / TEXT("Resources/WikiFonts/LiberationMono-Regular.ttf");
		return FPaths::FileExists(Path)
			? TSharedPtr<FStandaloneCompositeFont>(MakeShared<FStandaloneCompositeFont>(TEXT("EIConsoleMono"), Path, EFontHinting::Default, EFontLoadingPolicy::LazyLoad))
			: TSharedPtr<FStandaloneCompositeFont>();
	}();
	return Font.IsValid() ? FSlateFontInfo(Font, float(Px) * 0.75f) : Sans(Px);
}

FSlateFontInfo Info(int32 Px)
{
	const TSharedPtr<FStandaloneCompositeFont>& Font = Composite();
	if (Font.IsValid())
	{
		return FSlateFontInfo(Font, float(Px) * 0.75f);
	}
	static UFont* Roboto = []
	{
		UFont* F = LoadObject<UFont>(nullptr, TEXT("/Engine/EngineFonts/Roboto.Roboto"));
		if (F)
		{
			F->AddToRoot();  // kept for the session
		}
		return F;
	}();
	return FSlateFontInfo(Roboto, float(Px) * 0.75f);
}

float LineHeight(int32 Px)
{
	const FVector2f M = Metrics();
	if (M.X > 0.0f)
	{
		return FMath::RoundToFloat(M.X * float(Px)) + FMath::RoundToFloat(M.Y * float(Px));
	}
	return FSlateApplication::IsInitialized() ? float(FSlateApplication::Get().GetRenderer()->GetFontMeasureService()->GetMaxCharacterHeight(Info(Px)))
		: float(Px);
}

}  // namespace EIUIFont
