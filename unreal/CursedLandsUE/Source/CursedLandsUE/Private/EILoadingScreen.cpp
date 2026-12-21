#include "EILoadingScreen.h"
#include "EIServerLaunch.h"

#include "Dom/JsonObject.h"
#include "EICoopMenuDriver.h"
#include "EICoopSessionIdentity.h"
#include "EICoopSessionPlayerController.h"
#include "EICoopSessionSubsystem.h"
#include "EIPlayGameMode.h"
#include "EIPlayGameModeInternal.h"
#include "EIGameData.h"
#include "EIMovieSubsystem.h"
#include "EISaveScreens.h"
#include "EIText.h"
#include "EIUIFont.h"
#include "Engine/Engine.h"
#include "Engine/GameEngine.h"
#include "Engine/GameInstance.h"
#include "Engine/GameViewportClient.h"
#include "ShaderCompiler.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "Fonts/FontMeasure.h"
#include "Kismet/GameplayStatics.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Application/IInputProcessor.h"
#include "GameFramework/PlayerController.h"
#include "EIGamepadSubsystem.h"
#include "HAL/FileManager.h"
#include "ImageUtils.h"
#include "Layout/Children.h"
#include "Layout/Clipping.h"
#include "Layout/WidgetPath.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/SecureHash.h"
#include "Rendering/DrawElements.h"
#include "Rendering/SlateRenderer.h"
#include "RenderingThread.h"
#include "Serialization/JsonSerializer.h"
#include "Styling/CoreStyle.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"
#include "Widgets/SLeafWidget.h"
#include "Widgets/SWindow.h"

namespace
{
const FName LoadingCoverTag(TEXT("EILoadingCover"));

constexpr float WideAspect = 16.0f / 9.0f;
constexpr float SeamFraction = 0.08f;
constexpr float ColourMatchFraction = 0.55f;
constexpr int32 OriginalWidth = 800;
constexpr int32 OriginalHeight = 600;

struct FLoadingArtworkLayout
{
	FVector2f Origin;
	FVector2f Centre;
	float SideWidth;
};

FLoadingArtworkLayout FitLoadingArtwork(FVector2f Screen, FVector2f Frame, bool bHasSides)
{
	const float Scale = FMath::Min(Screen.X / Frame.X, Screen.Y / Frame.Y);
	const FVector2f Centre = Frame * Scale;
	// Keep the 4:3 picture full height in wide windows. Draw the full strips
	// at the same scale and clip their outside edges to the window.
	const float SideWidth = bHasSides && Screen.X > Centre.X ? (Centre.Y * WideAspect - Centre.X) * 0.5f : 0.0f;
	return {(Screen - Centre) * 0.5f, Centre, SideWidth};
}

FString LoadingArtworkPath(const FString& File)
{
	return FPaths::ProjectDir() / TEXT("Resources/Widescreen") / File;
}

const TSharedPtr<FJsonObject>& LoadingArtworkIndex()
{
	static const auto Index = []
	{
		FString Json;
		TSharedPtr<FJsonObject> Parsed;
		if (FFileHelper::LoadFileToString(Json, *LoadingArtworkPath(TEXT("loading-screens.json"))))
		{
			FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Parsed);
		}
		return Parsed;
	}();
	return Index;
}

bool ReadLoadingSides(const ei::Bytes& Clip, FImage& Sides)
{
	const auto& Index = LoadingArtworkIndex();
	if (!Index) return false;
	FSHAHash Hash;
	FSHA1::HashBuffer(Clip.data(), Clip.size(), Hash.Hash);
	FString Name;
	return Index->TryGetStringField(Hash.ToString().ToLower(), Name)
		&& FImageUtils::LoadImage(*LoadingArtworkPath(Name + TEXT(".png")), Sides)
		&& Sides.Format == ERawImageFormat::BGRA8 && Sides.SizeX >= 2 && Sides.SizeX % 2 == 0 && Sides.SizeY > 0;
}

// Match the join from outside the frame so none of the original texels are painted over.
TArray<FColor> BlendLoadingSide(const FImage& Artwork, const FColor* Frame, bool bRight)
{
	const int32 Width = Artwork.SizeX / 2;
	const FColor* Atlas = reinterpret_cast<const FColor*>(Artwork.RawData.GetData());
	TArray<FColor> Blended;
	Blended.SetNumUninitialized(Width * Artwork.SizeY);
	const int32 EdgeX = bRight ? OriginalWidth - 1 : 0;
	const int32 AtlasStart = bRight ? Width : 0;
	const int32 AtlasEdge = bRight ? Width : Width - 1;
	const auto Channels = [](FColor Color) { return FVector3f(Color.R, Color.G, Color.B); };
	const auto FrameEdge = [&](int32 Y)
	{
		const float Row = FMath::Clamp((Y + 0.5f) * OriginalHeight / Artwork.SizeY - 0.5f, 0.0f, float(OriginalHeight - 1));
		const int32 Row0 = int32(Row), Row1 = FMath::Min(Row0 + 1, OriginalHeight - 1);
		return FMath::Lerp(Channels(Frame[Row0 * OriginalWidth + EdgeX]), Channels(Frame[Row1 * OriginalWidth + EdgeX]), Row - Row0);
	};
	const auto Channel = [](float Value) { return uint8(FMath::RoundToInt(FMath::Clamp(Value, 0.0f, 255.0f))); };
	TArray<FVector2f> Weights;
	Weights.Reserve(Width);
	for (int32 X = 0; X < Width; ++X)
	{
		const float Distance = (bRight ? X : Width - 1 - X) / float(Width);
		Weights.Emplace(FMath::SmoothStep(0.0f, SeamFraction, Distance), 1.0f - FMath::SmoothStep(0.0f, ColourMatchFraction, Distance));
	}
	// The broad colour adjustment follows the average lighting. Matching each row
	// on its own pulls Bink texture and compression bands sideways into the art.
	const int32 Radius = FMath::RoundToInt(Artwork.SizeY * 0.02f);
	TArray<FVector3f> ToneSums;
	ToneSums.SetNumUninitialized(Artwork.SizeY + 1);
	ToneSums[0] = FVector3f::ZeroVector;
	for (int32 Y = 0; Y < Artwork.SizeY; ++Y)
	{
		ToneSums[Y + 1] = ToneSums[Y] + (FrameEdge(Y) - Channels(Atlas[Y * Artwork.SizeX + AtlasEdge]));
	}
	for (int32 Y = 0; Y < Artwork.SizeY; ++Y)
	{
		const int32 First = FMath::Max(0, Y - Radius);
		const int32 End = FMath::Min(Artwork.SizeY, Y + Radius + 1);
		const FVector3f Edge = FrameEdge(Y);
		const FVector3f ToneDelta = ((ToneSums[End] - ToneSums[First]) / float(End - First))
			.BoundToCube(0.18f * 255.0f);
		const FColor* Source = Atlas + Y * Artwork.SizeX + AtlasStart;
		for (int32 X = 0; X < Width; ++X)
		{
			const FVector3f Art = Channels(Source[X]) + ToneDelta * Weights[X].Y;
			const FVector3f RGB = FMath::Lerp(Edge, Art.BoundToBox(FVector3f::ZeroVector, FVector3f(255.0f)), Weights[X].X);
			Blended[Y * Width + X] = FColor(Channel(RGB.X), Channel(RGB.Y), Channel(RGB.Z));
		}
	}
	return Blended;
}

int32 AttachedLoadingCovers(SWidget& Widget)
{
	int32 Count = Widget.GetTag() == LoadingCoverTag ? 1 : 0;
	FChildren* Children = Widget.GetAllChildren();
	for (int32 Index = 0; Children && Index < Children->Num(); ++Index)
	{
		Count += AttachedLoadingCovers(Children->GetChildAt(Index).Get());
	}
	return Count;
}
}

// The original progress picture and its optional sides over an opaque cover.
class SEILoadingView : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(SEILoadingView) {}
	SLATE_END_ARGS()

	void Construct(const FArguments&)
	{
		SetTag(LoadingCoverTag);
		SetVisibility(EVisibility::HitTestInvisible);
	}

	void SetFrame(UTexture2D* Texture, int32 W, int32 H)
	{
		Frame.SetResourceObject(Texture);
		Frame.ImageSize = FVector2f(float(W), float(H));
		FrameSize = Texture ? FVector2f(float(W), float(H)) : FVector2f::ZeroVector;
	}

	void SetSideArt(const ei::Bytes& Clip)
	{
		FImage Artwork;
		if (ReadLoadingSides(Clip, Artwork)) PendingSides = MakeUnique<FImage>(MoveTemp(Artwork));
	}

	void ClearSideArt()
	{
		PendingSides.Reset();
		for (int32 Side = 0; Side < 2; ++Side)
		{
			Sides[Side].SetResourceObject(nullptr);
			SideTextures[Side].Reset();
		}
	}

	void PrepareSideTextures(const uint8* MoviePixels)
	{
		if (!PendingSides) return;
		const int32 Width = PendingSides->SizeX / 2;
		const int32 Height = PendingSides->SizeY;
		for (int32 Side = 0; Side < 2; ++Side)
		{
			const auto Blended = BlendLoadingSide(*PendingSides, reinterpret_cast<const FColor*>(MoviePixels), Side == 1);
			SideTextures[Side].Reset(UTexture2D::CreateTransient(Width, Height, PF_B8G8R8A8, NAME_None,
				TConstArrayView64<uint8>(reinterpret_cast<const uint8*>(Blended.GetData()), int64(Blended.Num()) * sizeof(FColor))));
			if (UTexture2D* Texture = SideTextures[Side].Get())
			{
				Texture->SRGB = true;
				Texture->Filter = TF_Bilinear;
				Texture->AddressX = TA_Clamp;
				Texture->AddressY = TA_Clamp;
				Texture->UpdateResource();
				Sides[Side].SetResourceObject(Texture);
				Sides[Side].ImageSize = FVector2f(Width, Height);
			}
		}
		PendingSides.Reset();
	}

	void SetWord(const FString& InWord) { Word = InWord; }

	virtual FVector2D ComputeDesiredSize(float) const override { return FVector2D::ZeroVector; }

	virtual int32 OnPaint(const FPaintArgs&, const FGeometry& G, const FSlateRect&, FSlateWindowElementList& Out, int32 Layer,
		const FWidgetStyle&, bool) const override
	{
		const FVector2f Size = G.GetLocalSize();
		FSlateDrawElement::MakeBox(Out, Layer, G.ToPaintGeometry(), FCoreStyle::Get().GetBrush("WhiteBrush"), ESlateDrawEffect::None, FLinearColor::Black);
		if (FrameSize.X > 0.0f && FrameSize.Y > 0.0f && Frame.GetResourceObject())
		{
			const bool bHasSides = Sides[0].GetResourceObject() && Sides[1].GetResourceObject();
			const auto Layout = FitLoadingArtwork(Size, FrameSize, bHasSides);
			if (Layout.SideWidth > 0.0f)
			{
				Out.PushClip(FSlateClippingZone(G));
				const FVector2f SideSize(Layout.SideWidth, Layout.Centre.Y);
				const FVector2f Left(Layout.Origin.X - Layout.SideWidth, Layout.Origin.Y);
				const FVector2f Right(Layout.Origin.X + Layout.Centre.X, Layout.Origin.Y);
				FSlateDrawElement::MakeBox(Out, Layer + 1, G.ToPaintGeometry(SideSize, FSlateLayoutTransform(1.0f, Left)), &Sides[0], ESlateDrawEffect::None, FLinearColor::White);
				FSlateDrawElement::MakeBox(Out, Layer + 1, G.ToPaintGeometry(SideSize, FSlateLayoutTransform(1.0f, Right)), &Sides[1], ESlateDrawEffect::None, FLinearColor::White);
				Out.PopClip();
			}
			FSlateDrawElement::MakeBox(Out, Layer + 1, G.ToPaintGeometry(Layout.Centre, FSlateLayoutTransform(1.0f, Layout.Origin)), &Frame, ESlateDrawEffect::None, FLinearColor::White);
		}
		else if (!Word.IsEmpty())
		{
			// Rasterized at its displayed size: 32 px at 1080p, scaled with the window.
			const float Scale = G.Scale > 0.0f ? G.Scale : 1.0f;
			const FSlateFontInfo Font = EIUIFont::Info(FMath::RoundToInt(FMath::Max(32.0f, Size.Y * 32.0f / 1080.0f)));
			const FVector2f Text = FVector2f(FSlateApplication::Get().GetRenderer()->GetFontMeasureService()->Measure(Word, Font, Scale)) / Scale;
			FSlateDrawElement::MakeText(Out, Layer + 1, G.ToPaintGeometry(Text, FSlateLayoutTransform(1.0f, (Size - Text) * 0.5f)), Word, Font, ESlateDrawEffect::None, EIUIFont::TextColor);
		}
		return Layer + 1;
	}

private:
	FSlateBrush Frame;
	FSlateBrush Sides[2];
	TStrongObjectPtr<UTexture2D> SideTextures[2];
	TUniquePtr<FImage> PendingSides;
	FVector2f FrameSize = FVector2f::ZeroVector;
	FString Word;
};

class FEILoadingInput final : public IInputProcessor
{
public:
	explicit FEILoadingInput(UEILoadingScreen& InOwner) : Owner(&InOwner) {}

	void Attach(const TSharedRef<SWindow>& InWindow)
	{
		Window = InWindow;
		if (!Covered()) return;
		// A key or stick already held when travel starts requires a new
		// actuation too. The controller's previous state is cleared separately.
		for (auto& Pair : Devices)
		{
			Pair.Value.SuppressedKeys.Append(Pair.Value.DownKeys);
			Pair.Value.SuppressedAxes.Append(Pair.Value.ActiveAxes);
		}
	}

	virtual void Tick(float, FSlateApplication&, TSharedRef<ICursor>) override {}

	virtual bool HandleKeyDownEvent(FSlateApplication& App, const FKeyEvent& Event) override
	{
		if (!OwnsFocus(App, Event)) return false;
		auto& State = Device(Event);
		const FKey Key = Event.GetKey();
		State.DownKeys.Add(Key);
		if (Covered())
		{
			State.SuppressedKeys.Add(Key);
			return true;
		}
		if (Event.IsRepeat() && State.SuppressedKeys.Contains(Key)) return true;
		State.SuppressedKeys.Remove(Key);
		return false;
	}

	virtual bool HandleKeyUpEvent(FSlateApplication&, const FKeyEvent& Event) override
	{
		if (auto* State = Devices.Find(Event.GetInputDeviceId().GetId()))
		{
			State->DownKeys.Remove(Event.GetKey());
			State->SuppressedKeys.Remove(Event.GetKey());
		}
		// Let an existing Slate capture and Enhanced Input mapping receive
		// its release, even when the corresponding press was suppressed.
		return false;
	}

	virtual bool HandleAnalogInputEvent(FSlateApplication& App, const FAnalogInputEvent& Event) override
	{
		if (!OwnsFocus(App, Event)) return false;
		auto& State = Device(Event);
		const FKey Key = Event.GetKey();
		if (FMath::Abs(Event.GetAnalogValue()) <= .05f)
		{
			State.ActiveAxes.Remove(Key);
			State.SuppressedAxes.Remove(Key);
		}
		else
		{
			State.ActiveAxes.Add(Key);
			if (Covered()) State.SuppressedAxes.Add(Key);
		}
		return Covered() || State.SuppressedAxes.Contains(Key);
	}

	virtual bool HandleMouseButtonDownEvent(FSlateApplication& App, const FPointerEvent& Event) override { return CoversPointer(App, Event); }
	virtual bool HandleMouseButtonDoubleClickEvent(FSlateApplication& App, const FPointerEvent& Event) override { return CoversPointer(App, Event); }
	virtual bool HandleMouseMoveEvent(FSlateApplication& App, const FPointerEvent& Event) override { return CoversPointer(App, Event); }
	virtual bool HandleMouseWheelOrGestureEvent(FSlateApplication& App, const FPointerEvent& Event, const FPointerEvent*) override { return CoversPointer(App, Event); }

private:
	struct FDeviceState
	{
		TSet<FKey> DownKeys, SuppressedKeys;
		TSet<FKey> ActiveAxes, SuppressedAxes;
	};
	TWeakObjectPtr<UEILoadingScreen> Owner;
	TWeakPtr<SWindow> Window;
	TMap<int32, FDeviceState> Devices;

	FDeviceState& Device(const FInputEvent& Event) { return Devices.FindOrAdd(Event.GetInputDeviceId().GetId()); }
	bool Covered() const { return Owner.IsValid() && Owner->BlocksGameplayInput(); }

	bool OwnsFocus(FSlateApplication& App, const FInputEvent& Event) const
	{
		const auto Target = Window.Pin();
		if (!Target) return false;
		if (const auto Focus = App.GetUserFocusedWidget(Event.GetUserIndex()))
			if (const auto FocusWindow = App.FindWidgetWindow(Focus.ToSharedRef())) return FocusWindow == Target;
		return App.GetActiveTopLevelWindow() == Target;
	}

	bool CoversPointer(FSlateApplication& App, const FPointerEvent& Event) const
	{
		const auto Target = Window.Pin();
		if (!Covered() || !Target || !Target->GetClientRectInScreen().ContainsPoint(Event.GetScreenSpacePosition())) return false;
		const FWidgetPath Path = App.LocateWindowUnderMouse(Event.GetScreenSpacePosition(), App.GetInteractiveTopLevelWindows(), false, Event.GetUserIndex());
		return Path.IsValid() && Path.GetWindow() == Target.ToSharedRef();
	}
};

UEILoadingScreen* UEILoadingScreen::Get(const UObject* WorldContext)
{
	const UWorld* World = WorldContext ? WorldContext->GetWorld() : nullptr;
	const UGameInstance* Instance = World ? World->GetGameInstance() : nullptr;
	return Instance ? Instance->GetSubsystem<UEILoadingScreen>() : nullptr;
}

void UEILoadingScreen::OpenModeLevel(UObject* WorldContext, const FString& Options)
{
	UWorld* World = WorldContext ? WorldContext->GetWorld() : nullptr;
	if (!World) return;
	if (UEILoadingScreen* Loading = Get(WorldContext))
	{
		// CL-817: this switch has no zone to identify later. Show the default
		// progress picture now, including while OpenLevel blocks the game thread.
		if (Loading->IsUp()) Loading->Remove();
		Loading->Begin(FString(), FString(), ei::loading::Kind::NewZone);
	}
	UGameplayStatics::OpenLevel(World, FName(*World->GetOutermost()->GetName()), true, Options);
}

void UEILoadingScreen::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	PostLoadHandle = FCoreUObjectDelegates::PostLoadMapWithWorld.AddUObject(this, &UEILoadingScreen::MapLoaded);
}

void UEILoadingScreen::Deinitialize()
{
	FCoreUObjectDelegates::PostLoadMapWithWorld.Remove(PostLoadHandle);
	if (Input && FSlateApplication::IsInitialized()) FSlateApplication::Get().UnregisterInputPreProcessor(Input);
	Input.Reset();
	Remove();
	Super::Deinitialize();
}

bool UEILoadingScreen::Attach()
{
	if (!FApp::CanEverRender() || !FSlateApplication::IsInitialized())
	{
		return false;
	}
	if (View.IsValid() && Window.IsValid())
	{
		return true;
	}
	UGameInstance* Instance = GetGameInstance();
	UGameViewportClient* Viewport = Instance ? Instance->GetGameViewportClient() : nullptr;
	TSharedPtr<SWindow> Target = Viewport ? Viewport->GetWindow() : nullptr;
	// The launch's first load runs before the world context has its viewport client.
	if (!Target.IsValid())
	{
		if (const UGameEngine* GameEngine = Cast<UGameEngine>(GEngine)) Target = GameEngine->GameViewportWindow.Pin();
	}
	if (!Target.IsValid())
	{
		return false;
	}
	View = SNew(SEILoadingView);
	Target->AddOverlaySlot(10000)[View.ToSharedRef()];
	Window = Target;
	if (!Input)
	{
		Input = MakeShared<FEILoadingInput>(*this);
		// Run ahead of the campaign's gamepad and other gameplay preprocessors.
		FSlateApplication::Get().RegisterInputPreProcessor(Input, EInputPreProcessorType::PreEngine);
	}
	Input->Attach(Target.ToSharedRef());
	if (BlocksGameplayInput())
	{
		if (APlayerController* PC = Instance ? Instance->GetFirstLocalPlayerController() : nullptr) PC->FlushPressedKeys();
		if (auto* Pad = UEIGamepadSubsystem::Get(Instance)) Pad->SuspendForLoading();
	}
	return true;
}

void UEILoadingScreen::OpenMovie(const FString& Name)
{
	MovieName = Name;
	LastMovie = Name;
	Movie.Reset();
	Decoded = -1;
	if (View.IsValid()) View->ClearSideArt();
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	if (Data && Data->IsOpen())
	{
		ei::Bytes File = UEIMovieSubsystem::ReadMovie(*Data, Name);
		if (!File.empty())
		{
			if (View.IsValid()) View->SetSideArt(File);
			TUniquePtr<ei::bink::Movie> Opened = MakeUnique<ei::bink::Movie>();
			if (Opened->open(std::move(File)) && Opened->frameCount > 0)
			{
				Movie = MoveTemp(Opened);
			}
		}
	}
	if (View.IsValid())
	{
		View->SetFrame(nullptr, 0, 0);
		if (!Movie || Movie->width != OriginalWidth || Movie->height != OriginalHeight) View->ClearSideArt();
		// Missing progress art must never expose an unfinished view.
		View->SetWord(Movie ? FString() : EIText::T(TEXT("Loading…")));
	}
	if (Movie && FApp::CanEverRender() && (!Texture || Texture->GetSizeX() != Movie->width || Texture->GetSizeY() != Movie->height))
	{
		Texture = UTexture2D::CreateTransient(Movie->width, Movie->height, PF_B8G8R8A8);
		if (Texture)
		{
			Texture->SRGB = true;
			Texture->Filter = TF_Bilinear;
			Texture->AddressX = TA_Clamp;
			Texture->AddressY = TA_Clamp;
			Texture->UpdateResource();
		}
	}
	if (Movie)
	{
		Pixels.SetNumUninitialized(Movie->width * Movie->height * 4);
	}
}

void UEILoadingScreen::Prepare(const FString& Zone, const FString& Allod, ei::loading::Kind InKind)
{
	if (EIServer::Requested()) return;
	if (bUp)
	{
		Remove();
	}
	++Loads;
	FramesShown.Reset();
	Kind = InKind;
	bUp = true;
	bFinishing = false;
	UE_LOG(LogTemp, Display, TEXT("EILoading cover up (load %d, prepared)"), Loads);
	Attach();
	if (!Zone.IsEmpty())
	{
		OpenMovie(UTF8_TO_TCHAR(ei::loading::movieFor(TCHAR_TO_UTF8(*Zone), TCHAR_TO_UTF8(*Allod)).c_str()));
		Show(ei::loading::firstFrame(Kind));
	}
	else
	{
		MovieName.Reset();
		Draw();
	}
}

void UEILoadingScreen::PrepareSave(const FString& Slot)
{
	const FEISaveEntry Info = EISaves::Read(Slot);
	Prepare(Info.Zone, Info.Allod, ei::loading::Kind::SavedZone);
}

void UEILoadingScreen::BeginZone(const FString& Zone, ei::loading::Kind InKind)
{
	const ei::daylight::Zone Record = TravelZoneRecord(this, Zone);
	Begin(Zone, Record.found ? FString(UTF8_TO_TCHAR(Record.allod.c_str())) : FString(), InKind);
}

void UEILoadingScreen::Begin(const FString& Zone, const FString& Allod, ei::loading::Kind InKind)
{
	if (EIServer::Requested()) return;
	if (!FailedWorld.IsExplicitlyNull()) Remove();
	const FString Name = UTF8_TO_TCHAR(ei::loading::movieFor(TCHAR_TO_UTF8(*Zone), TCHAR_TO_UTF8(*Allod)).c_str());
	if (bUp && !bFinishing && MovieName == Name)
	{
		Kind = InKind;  // shown by Prepare for this load: kept
		return;
	}
	if (!bUp || bFinishing)
	{
		if (bUp)
		{
			Remove();
		}
		++Loads;
		FramesShown.Reset();
		bUp = true;
		bFinishing = false;
		UE_LOG(LogTemp, Display, TEXT("EILoading cover up (load %d, %s)"), Loads, *Name);
	}
	Kind = InKind;
	Attach();
	OpenMovie(Name);
	Show(ei::loading::firstFrame(Kind));
}

void UEILoadingScreen::Splash()
{
	if (bSplashDone || bUp)
	{
		return;
	}
	bSplashDone = true;
	if (const UEIMovieSubsystem* Movies = UEIMovieSubsystem::Get(this)) StartupFilmsEnded = Movies->Finished + Movies->Skipped;
	bSplash = true;
	++Loads;
	FramesShown.Reset();
	bUp = true;
	bFinishing = false;
	Kind = ei::loading::Kind::NewZone;
	Attach();
	OpenMovie(TEXT("progres"));
	Show(0);
}

void UEILoadingScreen::Step(int32 Frame)
{
	// The startup image is its own screen (main.gd StartupScreen): the menu island's map load under it does not
	// advance it; its stages play at its finish (AUD-acece53).
	if (bUp && !bFinishing && !bSplash && FailedWorld.IsExplicitlyNull())
	{
		Show(Frame);
	}
}

void UEILoadingScreen::MapRead()
{
	if (Kind == ei::loading::Kind::SavedZone)
	{
		Step(1);
	}
}

void UEILoadingScreen::Show(int32 Frame)
{
	if (!Movie)
	{
		const int32 Shown = FMath::Max(Decoded, Frame);
		if (Shown != Decoded)
		{
			Decoded = Shown;
			FramesShown += (FramesShown.IsEmpty() ? TEXT("") : TEXT(" ")) + FString::FromInt(Decoded);
		}
		Draw();
		return;
	}
	const int32 Target = ei::loading::shownFrame(Decoded, Frame, Movie->frameCount);
	if (Target == Decoded)
	{
		Draw();  // the retained picture
		return;
	}
	while (Decoded < Target)
	{
		if (!Movie->decode(++Decoded))
		{
			break;
		}
	}
	FramesShown += (FramesShown.IsEmpty() ? TEXT("") : TEXT(" ")) + FString::FromInt(Decoded);
	if (Texture && View.IsValid())
	{
		Movie->bgra(Pixels.GetData());
		View->PrepareSideTextures(Pixels.GetData());
		// The render thread copies the texels later: hand it its own copy.
		uint8* Copy = static_cast<uint8*>(FMemory::Malloc(Pixels.Num()));
		FMemory::Memcpy(Copy, Pixels.GetData(), Pixels.Num());
		FUpdateTextureRegion2D* Region = new FUpdateTextureRegion2D(0, 0, 0, 0, Movie->width, Movie->height);
		Texture->UpdateTextureRegions(0, 1, Region, Movie->width * 4, 4, Copy, [](uint8* Data, const FUpdateTextureRegion2D* Regions)
			{
				FMemory::Free(Data);
				delete Regions;
			});
		View->SetFrame(Texture, Movie->width, Movie->height);
	}
	Draw();
	Shot(Decoded);
}

void UEILoadingScreen::Draw()
{
	// The remake's force_draw: the load holds the game thread, nothing else draws.
	TSharedPtr<SWindow> Target = Window.Pin();
	if (Target.IsValid() && FSlateApplication::IsInitialized())
	{
		FSlateApplication::Get().ForceRedrawWindow(Target.ToSharedRef());
		FlushRenderingCommands();
	}
}

void UEILoadingScreen::Shot(int32 Frame)
{
	// -EILoadingShots=<prefix>: the window as it is, as PNGs at frames 0, 5 and 11.
	static FString Prefix;
	static const bool bShots = FParse::Value(FCommandLine::Get(), TEXT("EILoadingShots="), Prefix);
	TSharedPtr<SWindow> Target = Window.Pin();
	if (!bShots || !Target.IsValid() || (Frame != 0 && Frame != 5 && Frame != 11))
	{
		return;
	}
	TArray<FColor> Colors;
	FIntVector Size;
	if (!FSlateApplication::Get().TakeScreenshot(Target.ToSharedRef(), Colors, Size) || Colors.IsEmpty())
	{
		return;
	}
	double Sum = 0.0;
	for (const FColor& C : Colors)
	{
		Sum += 0.2126 * C.R + 0.7152 * C.G + 0.0722 * C.B;
	}
	ShotLuma = float(Sum / double(Colors.Num()));
	++Shots;
	for (FColor& C : Colors)
	{
		C.A = 255;
	}
	TArray64<uint8> Png;
	FImageUtils::PNGCompressImageArray(Size.X, Size.Y, TArrayView64<const FColor>(Colors.GetData(), Colors.Num()), Png);
	FFileHelper::SaveArrayToFile(Png, *FString::Printf(TEXT("%s-%s-%d.png"), *Prefix, *MovieName, Frame));
}

void UEILoadingScreen::End()
{
	if (!bUp || bFinishing || !FailedWorld.IsExplicitlyNull())
	{
		return;
	}
	if (!bSplash)
	{
		Show(11);
	}
	bFinishing = true;
	Drawn = 0;
	Stable = 0;
	CoverTicks = 0;
	bCoverTickFallback = false;
	LastViewportDraw = FPlatformTime::Seconds();  // grace starts now, even without a first draw
	if (!View.IsValid() || !Window.IsValid())
	{
		Remove();
		return;
	}
	if (!ViewportDrawn.IsValid()) ViewportDrawn = UGameViewportClient::OnViewportRendered().AddUObject(this, &UEILoadingScreen::OnViewportDrawn);
	TickHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateUObject(this, &UEILoadingScreen::TickCover));
}

void UEILoadingScreen::OnViewportDrawn(FViewport*)
{
	// A presented draw of the world under the cover (frame_post_draw). It is steady when it follows the last within
	// 100 ms and no shader is still compiling for it (loading_screen.gd also waits on its pipeline compilations).
	if (!bFinishing || bSplash) return;
	const double Now = FPlatformTime::Seconds();
	const bool bCompiling = GShaderCompilingManager && GShaderCompilingManager->IsCompiling();
	Stable = Drawn > 0 && Now - LastViewportDraw < 0.1 && !bCompiling ? Stable + 1 : 0;
	LastViewportDraw = Now;
	++Drawn;
}

bool UEILoadingScreen::TickCover(float Delta)
{
#if WITH_DEV_AUTOMATION_TESTS
	if (!bSplash && EICoopMenuDriver::HoldInitialInputCover()) return true;
#endif
	if (bSplash && Movie && Decoded < Movie->frameCount - 1)
	{
		// StartupScreen.finish: each stage presented, 25 a second.
		const double Now = FPlatformTime::Seconds();
		if (Now >= SplashNext)
		{
			SplashNext = Now + 1.0 / 25.0;
			Show(Decoded + 1);
		}
		return true;
	}
	if (bSplash) LastViewportDraw = FPlatformTime::Seconds();
	bSplash = false;
	// Keep the cover through the finished world's first real draws (first-use
	// pipelines hitch them), bounded for animated scenes. The draws are the viewport's own (OnViewportDrawn); a run
	// where no viewport draws within 10 s counts ticks instead, so the cover cannot stay forever.
	++CoverTicks;
	if (!bCoverTickFallback && ei::loading::drawStalled(LastViewportDraw, FPlatformTime::Seconds()))
	{
		bCoverTickFallback = true;
		UE_LOG(LogTemp, Warning, TEXT("EILoading cover: viewport stalled for 10 seconds (%d total ticks), counting ticks"), CoverTicks);
	}
	if (bCoverTickFallback)
	{
		++Drawn;
		Stable = Delta < 0.1f ? Stable + 1 : 0;
	}
	CoverFrames = Drawn;
	if (ei::loading::coverDone(Drawn, Stable))
	{
		TickHandle.Reset();
		Remove();
		return false;
	}
	return true;
}

void UEILoadingScreen::AbortForRecovery(UWorld* World)
{
	if (bUp && !bFinishing) FailedWorld = World;
}

void UEILoadingScreen::MapLoaded(UWorld* World)
{
	if (!FailedWorld.IsExplicitlyNull())
	{
		// The engine also announces the rejected campaign world. Keep it
		// covered until this game instance has built its replacement.
		if (World && World != FailedWorld.Get() && World->GetGameInstance() == GetGameInstance()) Remove();
		return;
	}
	if (bUp && !bFinishing)
	{
		// CL-160: in a co-op session the play world is not shown at its map load, while the heroes still stand
		// still. One rule for every seat (TickSessionCover): the cover goes once this seat's session gameplay is
		// live and the world no longer waits for a guest (HoldWorldForGuests; only the host ever holds).
		if (EICoopSessionIdentity::MenuSession() && World && (World->GetAuthGameMode<AEIPlayGameMode>() || Kind == ei::loading::Kind::Client))
		{
			SessionDeadline = FPlatformTime::Seconds() + 45.0;
			SessionLoad = Loads;
			if (!SessionHandle.IsValid())
				SessionHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateUObject(this, &UEILoadingScreen::TickSessionCover));
			return;
		}
		End();
	}
}

bool UEILoadingScreen::TickSessionCover(float Delta)
{
	// The activation ended it, or another load replaced it: nothing left to wait for.
	if (!bUp || bFinishing || Loads != SessionLoad)
	{
		SessionHandle.Reset();
		return false;
	}
	const auto* Session = UEICoopSessionSubsystem::Get(this);
	const bool bLive = Session && Session->LocalSeatLive() && !Session->HoldingWorld();
	if (!bLive && FPlatformTime::Seconds() < SessionDeadline) return true;
	SessionHandle.Reset();
	End();
	return false;
}

void UEILoadingScreen::Remove()
{
	if (TickHandle.IsValid())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(TickHandle);
		TickHandle.Reset();
	}
	if (ViewportDrawn.IsValid())
	{
		UGameViewportClient::OnViewportRendered().Remove(ViewportDrawn);
		ViewportDrawn.Reset();
	}
	if (bUp)
	{
		++Removed;
		UE_LOG(LogTemp, Display, TEXT("EILoading cover down (load %d)"), Loads);
	}
	bUp = false;
	bFinishing = false;
	bSplash = false;
	FailedWorld.Reset();
	if (TSharedPtr<SWindow> Target = Window.Pin(); Target.IsValid() && View.IsValid())
	{
		Target->RemoveOverlaySlot(View.ToSharedRef());
	}
	View.Reset();
	Window.Reset();
	Movie.Reset();
	MovieName.Reset();
	Decoded = -1;
}

void UEILoadingScreen::Fields(FJsonObject& J) const
{
	J.SetNumberField(TEXT("loading_loads"), Loads);
	J.SetNumberField(TEXT("loading_startup_films_ended"), StartupFilmsEnded);
	J.SetStringField(TEXT("loading_frames"), FramesShown);
	J.SetStringField(TEXT("loading_movie"), LastMovie);
	J.SetBoolField(TEXT("loading_up"), bUp);
	J.SetBoolField(TEXT("loading_finishing"), bFinishing);
	J.SetBoolField(TEXT("loading_session_wait"), SessionHandle.IsValid());
	J.SetNumberField(TEXT("loading_session_load"), SessionLoad);
	if (const auto* Session = UEICoopSessionSubsystem::Get(this)) J.SetBoolField(TEXT("loading_seat_live"), Session->LocalSeatLive());
	J.SetBoolField(TEXT("loading_client"), Kind == ei::loading::Kind::Client);
	const UGameViewportClient* Viewport = GetGameInstance() ? GetGameInstance()->GetGameViewportClient() : nullptr;
	TSharedPtr<SWindow> Target = Viewport ? Viewport->GetWindow() : nullptr;
	if (!Target.IsValid())
	{
		if (const UGameEngine* GameEngine = Cast<UGameEngine>(GEngine)) Target = GameEngine->GameViewportWindow.Pin();
	}
	// Inspect the window tree even after Remove() releases its own View pointer.
	J.SetNumberField(TEXT("loading_attached"), Target ? AttachedLoadingCovers(*Target) : -1);
	J.SetNumberField(TEXT("loading_removed"), Removed);
	J.SetNumberField(TEXT("loading_cover_frames"), CoverFrames);
	J.SetNumberField(TEXT("loading_cover_ticks"), CoverTicks);
	J.SetBoolField(TEXT("loading_cover_tick_fallback"), bCoverTickFallback);
	J.SetNumberField(TEXT("loading_shots"), Shots);
	J.SetNumberField(TEXT("loading_shot_luma"), ShotLuma);
}

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
// CL-184: Autochess <-> menu switches reload the level; the loading picture appears on click and goes once the new
// world's first frames settle, instead of the last frame frozen on screen through the load.
namespace
{
struct FModeSwitchState
{
	TWeakObjectPtr<UWorld> Old;
	int32 LoadsBefore = 0;
	bool bUpAtClick = false;
	double Deadline = 0.0;
};

class FVerifyModeSwitchCover : public IAutomationLatentCommand
{
public:
	FVerifyModeSwitchCover(FAutomationTestBase& InTest, TSharedRef<FModeSwitchState> InState) : Test(InTest), State(InState) {}

	virtual bool Update() override
	{
		UWorld* World = GEngine && GEngine->GameViewport ? GEngine->GameViewport->GetWorld() : nullptr;
		const UEILoadingScreen* Loading = World ? UEILoadingScreen::Get(World) : nullptr;
		const bool bNewWorld = World && World != State->Old.Get();
		if ((!bNewWorld || !Loading || Loading->IsUp()) && FPlatformTime::Seconds() < State->Deadline) return false;
		Test.TestTrue(TEXT("the cover was up at the click"), State->bUpAtClick);
		Test.TestTrue(TEXT("the level changed"), bNewWorld);
		Test.TestTrue(TEXT("the cover went after the new world's first frames"), Loading && !Loading->IsUp());
		Test.TestTrue(TEXT("it stayed over the new world's first draws"), Loading && Loading->CoverFrames > 0);
		Test.TestEqual(TEXT("one covered load"), Loading ? Loading->Loads : -1, State->LoadsBefore + 1);
		return true;
	}

private:
	FAutomationTestBase& Test;
	TSharedRef<FModeSwitchState> State;
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIModeSwitchCovered, "CursedLands.Development.Menu.ModeSwitchCovered",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
bool FEIModeSwitchCovered::RunTest(const FString& Parameters)
{
	UWorld* World = GEngine && GEngine->GameViewport ? GEngine->GameViewport->GetWorld() : nullptr;
	UEILoadingScreen* Loading = World ? UEILoadingScreen::Get(World) : nullptr;
	if (!TestTrue(TEXT("running in a game world with the loading screen"), Loading != nullptr && FApp::CanEverRender())) return false;
	const TSharedRef<FModeSwitchState> State = MakeShared<FModeSwitchState>();
	State->Old = World;
	State->LoadsBefore = Loading->Loads;
	State->Deadline = FPlatformTime::Seconds() + 60.0;
	// The arena's Main menu, as the Autochess screen's button does it.
	UEILoadingScreen::OpenModeLevel(World, Parameters.IsEmpty() ? FString(TEXT("game=menu")) : Parameters);
	State->bUpAtClick = Loading->IsUp();
	ADD_LATENT_AUTOMATION_COMMAND(FVerifyModeSwitchCover(*this, State));
	return true;
}

// CL-411: the widescreen sides are found by the film's bytes, and editions differ in them. The Russian GOG base's
// progres.bik and progres1.bik (its captions are Russian) found none and stayed 4:3; its other three are LiA 1.02's.
// Every progres*.bik of each edition's films kept under the workspace's local/runtime/reference has its sides.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEILoadingSidesByEditionTest, "CursedLands.Loading.WidescreenSidesByEdition",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEILoadingSidesByEditionTest::RunTest(const FString& Parameters)
{
	// The workspace's reference films: the first parent of the project that holds local/runtime/reference.
	FString Reference;
	for (FString Dir = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir()); !Dir.IsEmpty();)
	{
		const FString Candidate = Dir / TEXT("local/runtime/reference");
		if (FPaths::DirectoryExists(Candidate)) {Reference = Candidate;break;}
		const FString Parent = FPaths::GetPath(Dir.LeftChop(Dir.EndsWith(TEXT("/")) ? 1 : 0));
		if (Parent == Dir || Parent.IsEmpty()) break;
		Dir = Parent;
	}
	if (!TestFalse(TEXT("the workspace's local/runtime/reference"), Reference.IsEmpty())) return false;
	struct FEdition {const TCHAR* Folder; int32 Films;};
	const FEdition Editions[] = {
		{TEXT("evil-islands-en-native"), 5},
		{TEXT("lia-1.02-native"), 6},
		{TEXT("evil-islands-ru-gog-movies"), 5},  // Q-53: the owner's Russian GOG base
	};
	for (const FEdition& Edition : Editions)
	{
		const FString Movies = Reference / Edition.Folder / TEXT("movies");
		TArray<FString> Files;
		IFileManager::Get().FindFiles(Files, *(Movies / TEXT("progres*.bik")), true, false);
		TestEqual(*FString::Printf(TEXT("%s: its loading films"), Edition.Folder), Files.Num(), Edition.Films);
		for (const FString& File : Files)
		{
			TArray<uint8> Data;
			if (!TestTrue(*FString::Printf(TEXT("%s/%s read"), Edition.Folder, *File), FFileHelper::LoadFileToArray(Data, *(Movies / File)))) continue;
			const ei::Bytes Clip(Data.GetData(), Data.GetData() + Data.Num());
			FImage Sides;
			TestTrue(*FString::Printf(TEXT("%s/%s has widescreen sides"), Edition.Folder, *File), ReadLoadingSides(Clip, Sides));
		}
	}
	return true;
}
#endif
