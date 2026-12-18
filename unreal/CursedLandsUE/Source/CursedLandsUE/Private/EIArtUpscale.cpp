#include "EIArtUpscale.h"
#include "EIAtomicFile.h"

#include "EIFormats_surface.h"
#include "EIOptions.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/Runnable.h"
#include "HAL/RunnableThread.h"
#include "ImageUtils.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/Compression.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/ScopeLock.h"
#include "Misc/SecureHash.h"
#include "RHIGlobals.h"

#include <algorithm>
#include <atomic>

namespace EIArtUpscale::Detail
{
constexpr int32 MaxSourceSide = 4096;
constexpr int64 MaxSourcePixels = 4 * 1024 * 1024;
// Bump when the model, padding, compositing, or cache format changes.
constexpr int32 CacheVersion = 1;
constexpr int32 TileSide = 128;
constexpr int32 Halo = 34; // One pixel of receptive field per convolution.
constexpr int32 NetworkChannels = 48;

FString Resource(const TCHAR* File)
{
	return FPaths::ConvertRelativePathToFull(FPaths::ProjectDir() / TEXT("Resources/ArtUpscale") / File);
}

FString CacheDirectory()
{
	FString Override;
	if (FParse::Value(FCommandLine::Get(), TEXT("EIArtUpscaleCache="), Override) && !Override.IsEmpty())
	{
		return Override / FString::Printf(TEXT("v%d"), CacheVersion);
	}
	return FPaths::ProjectSavedDir() / FString::Printf(TEXT("SharperArt/v%d"), CacheVersion);
}

bool Eligible(const ei::Image& Source, int32 MaxTextureSide)
{
	return Source.valid() && Source.width <= MaxSourceSide && Source.height <= MaxSourceSide
		&& Source.width <= MaxTextureSide / 2 && Source.height <= MaxTextureSide / 2
		&& int64(Source.width) * Source.height <= MaxSourcePixels
		&& Source.rgba().size() == size_t(Source.width) * Source.height * 4;
}

FString CacheKey(const ei::Image& Source, bool bWrap)
{
	FSHA1 Hash;
	const int32 Header[] = {Source.width, Source.height, int32(bWrap)};
	Hash.Update(reinterpret_cast<const uint8*>(Header), sizeof(Header));
	Hash.Update(Source.rgba().data(), Source.rgba().size());
	Hash.Final();
	FSHAHash Result;
	Hash.GetHash(Result.Hash);
	return Result.ToString();
}

ei::Image ReadCache(const FString& Path, int32 Width, int32 Height)
{
	const int32 Bytes = Width * Height * 4;
	const int64 Size = IFileManager::Get().FileSize(*Path);
	if (Size <= 0 || Size > FCompression::CompressMemoryBound(NAME_Zlib, Bytes))
	{
		return {};
	}
	TArray<uint8> Packed;
	if (!FFileHelper::LoadFileToArray(Packed, *Path) || Packed.Num() != Size)
	{
		return {};
	}
	ei::Image Image;
	Image.width = Width;
	Image.height = Height;
	Image.mips.emplace_back(Bytes);
	if (!FCompression::UncompressMemory(NAME_Zlib, Image.mips[0].data(), Bytes, Packed.GetData(), Packed.Num()))
	{
		return {};
	}
	return Image;
}

bool WriteCache(const FString& Path, const ei::Image& Image)
{
	TArray<uint8> Packed;
	const int32 Bytes = int32(Image.rgba().size());
	int32 Size = FCompression::CompressMemoryBound(NAME_Zlib, Bytes);
	Packed.SetNumUninitialized(Size);
	if (!FCompression::CompressMemory(NAME_Zlib, Packed.GetData(), Size, Image.rgba().data(), Bytes))
	{
		return false;
	}
	Packed.SetNum(Size);
	IFileManager& Files = IFileManager::Get();
	Files.MakeDirectory(*FPaths::GetPath(Path), true);
	const FString Temp = Path + TEXT(".") + FGuid::NewGuid().ToString() + TEXT(".tmp");
	const bool bSaved = FFileHelper::SaveArrayToFile(Packed, *Temp) && EIAtomicFile::Replace(Path, Temp);
	if (bSaved) return true;
	Files.Delete(*Temp, false, true, true);
	// A concurrent reader can hold the other launch's complete variant open on Windows.
	return ReadCache(Path, Image.width, Image.height).valid();
}

// Both inference modes use the same graph and tile layout. The texture's
// original coverage is expanded separately so cutouts and UI regions stay put.
void PreserveAlpha(const ei::Image& Source, ei::Image& Output)
{
	for (int32 Y = 0; Y < Output.height; ++Y)
	{
		for (int32 X = 0; X < Output.width; ++X)
		{
			Output.mips[0][(size_t(Y) * Output.width + X) * 4 + 3] =
				Source.rgba()[(size_t(Y / 2) * Source.width + X / 2) * 4 + 3];
		}
	}
}

// Extend visible colours into hidden pixels before the RGB-only network sees
// them. A multi-source flood visits each pixel once, with the same edge mode
// used when fetching tiles.
void FillHidden(const ei::Image& Source, bool bWrap, std::vector<float>& RGB)
{
	const int32 W = Source.width, H = Source.height;
	const int32 Count = W * H;
	std::vector<int32> Known;
	Known.reserve(Count);
	std::vector<bool> Visited(Count);
	for (int32 I = 0; I < Count; ++I)
	{
		for (int32 C = 0; C < 3; ++C) RGB[I * 3 + C] = Source.rgba()[I * 4 + C] / 255.f;
		if (Source.rgba()[I * 4 + 3] != 0)
		{
			Known.push_back(I);
			Visited[I] = true;
		}
	}
	if (Known.size() == size_t(Count)) return;

	for (size_t I = 0; I < Known.size(); ++I)
	{
		const int32 P = Known[I], X = P % W, Y = P / W;
		const int32 Neighbours[] = {
			X > 0 ? P - 1 : bWrap ? P + W - 1 : P,
			X + 1 < W ? P + 1 : bWrap ? P - W + 1 : P,
			Y > 0 ? P - W : bWrap ? P + (H - 1) * W : P,
			Y + 1 < H ? P + W : bWrap ? X : P
		};
		for (int32 Q : Neighbours)
		{
			if (!Visited[Q])
			{
				Visited[Q] = true;
				Known.push_back(Q);
				std::copy_n(RGB.data() + P * 3, 3, RGB.data() + Q * 3);
			}
		}
	}
}

class FNeuralBackend
{
	using FCreate = void* (*)(const uint8*, size_t, int, int);
	using FDestroy = void (*)(void*);
	using FShutdown = void (*)();
	using FTile = int (*)(void*, const float*, int, int, float*);
	void* Dll = nullptr;
	void* Gpu = nullptr;
	void* Cpu = nullptr;
	FCreate Create = nullptr;
	FDestroy Destroy = nullptr;
	FShutdown ShutdownGpu = nullptr;
	FTile Tile = nullptr;
	TArray<uint8> Weights;
	bool bTriedCpu = false;

	void* Open(bool bGpu) const
	{
		// The Windows bridge's OpenMP workers can fault in a long-running
		// Unreal process. Run CPU inference on the preparation thread itself.
		const int32 Threads = bGpu ? FMath::Clamp(FPlatformMisc::NumberOfCores() / 2, 1, 8) : 1;
		return Create(Weights.GetData(), Weights.Num(), int(bGpu), Threads);
	}

	static int32 Edge(int32 P, int32 Size, bool bWrap)
	{
		return bWrap ? (P % Size + Size) % Size : FMath::Clamp(P, 0, Size - 1);
	}

	bool Infer(void* Net, const ei::Image& Source, bool bWrap, const std::vector<float>& RGB,
		ei::Image& Output, const std::atomic<bool>& Stopping) const
	{
		std::vector<float> Input;
		std::vector<float> Features;
		for (int32 Y = 0; Y < Source.height; Y += TileSide)
		{
			for (int32 X = 0; X < Source.width; X += TileSide)
			{
				if (Stopping.load()) return false;
				const int32 CoreW = FMath::Min(TileSide, Source.width - X);
				const int32 CoreH = FMath::Min(TileSide, Source.height - Y);
				const int32 W = CoreW + 2 * Halo, H = CoreH + 2 * Halo;
				Input.resize(size_t(W) * H * 3);
				Features.resize(size_t(W) * H * NetworkChannels);
				for (int32 J = 0; J < H; ++J)
				{
					const int32 SY = Edge(Y + J - Halo, Source.height, bWrap);
					for (int32 I = 0; I < W; ++I)
					{
						const int32 SX = Edge(X + I - Halo, Source.width, bWrap);
						std::copy_n(RGB.data() + (size_t(SY) * Source.width + SX) * 3, 3,
							Input.data() + (size_t(J) * W + I) * 3);
					}
				}
				if (!Tile(Net, Input.data(), W, H, Features.data())) return false;
				for (int32 J = 0; J < CoreH; ++J)
				{
					for (int32 I = 0; I < CoreW; ++I)
					{
						const size_t Pixel = size_t(J + Halo) * W + I + Halo;
						const float* Residual = Features.data() + Pixel * NetworkChannels;
						const float* Base = Input.data() + Pixel * 3;
						for (int32 DY = 0; DY < 2; ++DY)
						{
							for (int32 DX = 0; DX < 2; ++DX)
							{
								const size_t At = (size_t((Y + J) * 2 + DY) * Output.width + (X + I) * 2 + DX) * 4;
								const int32 R = DY * 8 + DX * 2;
								// Pixel shuffle the network's 4x RGB and area-resample to 2x.
								for (int32 C = 0; C < 3; ++C)
								{
									const float* P = Residual + C * 16 + R;
									const float Sum = FMath::Clamp(Base[C] + P[0], 0.f, 1.f)
										+ FMath::Clamp(Base[C] + P[1], 0.f, 1.f)
										+ FMath::Clamp(Base[C] + P[4], 0.f, 1.f)
										+ FMath::Clamp(Base[C] + P[5], 0.f, 1.f);
									Output.mips[0][At + C] = uint8(FMath::RoundToInt(Sum * (255.f / 4.f)));
								}
							}
						}
					}
				}
			}
		}
		return true;
	}

public:
	FNeuralBackend()
	{
#if PLATFORM_WINDOWS
		if (!FFileHelper::LoadFileToArray(Weights, *Resource(TEXT("realesr-general-x4v3.bin")))) return;
		Dll = FPlatformProcess::GetDllHandle(*Resource(TEXT("CursedLandsArtUpscale.dll")));
		if (!Dll) return;
		Create = reinterpret_cast<FCreate>(FPlatformProcess::GetDllExport(Dll, TEXT("cl_art_upscale_create")));
		Destroy = reinterpret_cast<FDestroy>(FPlatformProcess::GetDllExport(Dll, TEXT("cl_art_upscale_destroy")));
		ShutdownGpu = reinterpret_cast<FShutdown>(FPlatformProcess::GetDllExport(Dll, TEXT("cl_art_upscale_shutdown")));
		Tile = reinterpret_cast<FTile>(FPlatformProcess::GetDllExport(Dll, TEXT("cl_art_upscale_tile")));
		if (!Create || !Destroy || !ShutdownGpu || !Tile)
		{
			Create = nullptr;
			return;
		}
		// CL-640: a process that cannot render (-nullrhi, the headless automation run) never prepares art for play,
		// and on an AMD Radeon there ncnn's Vulkan device faulted the whole process (0xC0000005) in
		// CursedLands.Art.Upscale. Such a process infers on the CPU.
		if (!FParse::Param(FCommandLine::Get(), TEXT("EIArtUpscaleCPU")) && FApp::CanEverRender()) Gpu = Open(true);
#endif
	}

	~FNeuralBackend()
	{
		if (Gpu) Destroy(Gpu);
		if (Cpu) Destroy(Cpu);
		if (ShutdownGpu) ShutdownGpu();
		// CL-648: the DLL stays loaded for the life of the process. Unloading it after ncnn's Vulkan instance was shut
		// down faulted the whole process (0xC0000005) on an AMD Radeon in a rendering game, once a preparation ended:
		// the driver still refers to the module. GetDllHandle on the next preparation finds it loaded.
	}

	ei::Image Upscale(const ei::Image& Source, bool bWrap, const std::atomic<bool>& Stopping)
	{
		if (!Create || Stopping.load()) return {};
		ei::Image Output;
		Output.width = Source.width * 2;
		Output.height = Source.height * 2;
		Output.mips.emplace_back(size_t(Output.width) * Output.height * 4);
		std::vector<float> RGB(size_t(Source.width) * Source.height * 3);
		FillHidden(Source, bWrap, RGB);
		if (Gpu)
		{
			if (Infer(Gpu, Source, bWrap, RGB, Output, Stopping))
			{
				UE_LOG(LogTemp, Verbose, TEXT("EIArtUpscale: Vulkan %dx%d"), Source.width, Source.height);
				return Output;
			}
			if (Stopping.load()) return {};
			Destroy(Gpu);
			Gpu = nullptr;
		}
		if (!bTriedCpu)
		{
			bTriedCpu = true;
			Cpu = Open(false);
		}
		if (Cpu && Infer(Cpu, Source, bWrap, RGB, Output, Stopping))
		{
			UE_LOG(LogTemp, Verbose, TEXT("EIArtUpscale: neural CPU %dx%d"), Source.width, Source.height);
			return Output;
		}
		return {};
	}
};

using FOverrides = std::shared_ptr<const std::map<std::string, std::string>>;

struct FArchiveInput
{
	FString Path;
	FOverrides Overrides;
	bool bRedress = false;
};

void AddArchives(TArray<FArchiveInput>& Inputs, const ei::GameData& Locator, const ei::GameData* Mounted)
{
	const auto Add = [&](const char* Name, const ei::ResArchive* Archive, bool bRedress)
	{
		const std::string File = Locator.findFile(Name);
		const FString Path = UTF8_TO_TCHAR(File.c_str());
		if (IFileManager::Get().FileExists(*Path))
		{
			Inputs.Add({Path, Archive ? Archive->overrides : FOverrides(), bRedress});
		}
	};
	Add("res/textures.res", Mounted ? Mounted->textures.get() : nullptr, false);
	Add("res/redress.res", Mounted ? Mounted->redress.get() : nullptr, true);
	Add("res/menus.res", Mounted ? Mounted->menus.get() : nullptr, false);
}

FString ManifestPath(const TArray<FArchiveInput>& Inputs, const TArray<FString>& InterfaceArt, int32 Limit)
{
	FSHA1 Hash;
	const auto Add = [&Hash](const FString& Value)
	{
		const FTCHARToUTF8 Text(*Value);
		Hash.Update(reinterpret_cast<const uint8*>(Text.Get()), Text.Length() + 1);
	};
	const auto File = [&Add](const FString& Path)
	{
		IFileManager& Files = IFileManager::Get();
		Add(Path);
		Add(FString::Printf(TEXT("%lld:%lld"), Files.FileSize(*Path), Files.GetTimeStamp(*Path).GetTicks()));
	};
	// The inventory uses its own version. The pixel cache format is unchanged.
	Add(FString::Printf(TEXT("collection-2:%d"), Limit));
	for (const FArchiveInput& Input : Inputs)
	{
		File(Input.Path);
		if (Input.Overrides)
		{
			for (const auto& [Name, Override] : *Input.Overrides)
			{
				Add(UTF8_TO_TCHAR(Name.c_str()));
				File(UTF8_TO_TCHAR(Override.c_str()));
			}
		}
		Add(FString());
	}
	// CL-544: the game's own interface art (items, portraits) by its folder, name and pixels. Each launcher update
	// installs the game in a new folder under game/ while Saved (and this cache) stays, so its path and write time
	// changed every version and the whole collection was checked again behind "Preparing sharper artwork".
	for (const FString& Path : InterfaceArt)
	{
		Add(FPaths::GetCleanFilename(FPaths::GetPath(Path)) / FPaths::GetCleanFilename(Path));
		TArray<uint8> Bytes;
		FSHAHash Content;
		if (FFileHelper::LoadFileToArray(Bytes, *Path, FILEREAD_Silent)) FSHA1::HashBuffer(Bytes.GetData(), Bytes.Num(), Content.Hash);
		Add(Content.ToString());
	}
	Hash.Final();
	FSHAHash Digest;
	Hash.GetHash(Digest.Hash);
	return CacheDirectory() / (TEXT("prepared-") + Digest.ToString() + TEXT(".txt"));
}

bool CollectionReady(const FString& Manifest)
{
	const FString Directory = CacheDirectory();
	IFileManager& Files = IFileManager::Get();
	// Load audit LDP: each menu open checked one file size per cached picture (thousands). A receipt found complete
	// stays complete while it and the cache folder keep their write times: adding or deleting a cached file
	// changes the folder's.
	static FCriticalSection ReadyLock;
	static FString ReadySeen;
	const FString Seen = FString::Printf(TEXT("%s|%lld|%lld"), *Manifest, Files.GetTimeStamp(*Manifest).GetTicks(),
		Files.GetTimeStamp(*Directory).GetTicks());
	{
		FScopeLock Lock(&ReadyLock);
		if (ReadySeen == Seen) return true;
	}
	TArray<FString> Keys;
	if (!FFileHelper::LoadFileToStringArray(Keys, *Manifest) || Keys.IsEmpty()) return false;
	for (const FString& Key : Keys)
	{
		if (Key.Len() != 40) return false;
		for (TCHAR C : Key) if (!FChar::IsHexDigit(C)) return false;
		if (Files.FileSize(*(Directory / (Key + TEXT(".z")))) <= 0) return false;
	}
	FScopeLock Lock(&ReadyLock);
	ReadySeen = Seen;
	return true;
}

bool SaveCollection(const FString& Manifest, const TSet<FString>& Keys)
{
	TArray<FString> Sorted = Keys.Array();
	Sorted.Sort();
	const FString Expected = FString::Join(Sorted, TEXT("\n"));
	if (EIAtomicFile::WriteString(Manifest, Expected)) return true;
	// Another launch may already be reading the winning receipt. Only accept
	// the exact set of variants that this worker successfully prepared.
	FString Existing;
	if (FFileHelper::LoadFileToString(Existing, *Manifest) && Existing.Equals(Expected, ESearchCase::CaseSensitive)) return true;
	UE_LOG(LogTemp, Warning, TEXT("EIArtUpscale: could not save collection %s"), *Manifest);
	return false;
}

class FPreparation final : public FRunnable
{
	const TArray<FArchiveInput> Inputs;
	const TArray<FString> InterfaceArt;
	const FString Manifest;
	const int32 Limit;
	const FString Directory = CacheDirectory();
	FRunnableThread* Thread = nullptr;
	std::atomic<int32> Processed{0}, Total{0}, Failed{0}, SkippedHD{0};
	std::atomic<bool> Running{true};
	std::atomic<bool> Stopping{false};

	bool Prepare(const ei::Image& Source, bool bWrap, TSet<FString>& Ready, TUniquePtr<FNeuralBackend>& Backend)
	{
		const FString Key = CacheKey(Source, bWrap);
		if (Ready.Contains(Key)) return true;
		const FString Path = Directory / (Key + TEXT(".z"));
		if (!ReadCache(Path, Source.width * 2, Source.height * 2).valid())
		{
			if (!Backend) Backend = MakeUnique<FNeuralBackend>();
			ei::Image Prepared = Backend->Upscale(Source, bWrap, Stopping);
			if (Stopping.load()) return false;
			if (!Prepared.valid())
			{
				Prepared = ei::surface::upscale2x(Source, bWrap);
				UE_LOG(LogTemp, Verbose, TEXT("EIArtUpscale: Lanczos CPU %dx%d"), Source.width, Source.height);
			}
			if (!Prepared.valid() || Stopping.load()) return false;
			PreserveAlpha(Source, Prepared);
			if (!WriteCache(Path, Prepared)) return false;
		}
		Ready.Add(Key);
		return true;
	}

public:
	FPreparation(TArray<FArchiveInput> InInputs, TArray<FString> InInterfaceArt, FString InManifest, int32 InLimit)
		: Inputs(MoveTemp(InInputs)), InterfaceArt(MoveTemp(InInterfaceArt)), Manifest(MoveTemp(InManifest)), Limit(InLimit) {}

	~FPreparation()
	{
		Stop();
		if (Thread)
		{
			Thread->WaitForCompletion();
			delete Thread;
		}
	}

	bool Launch()
	{
		Thread = FRunnableThread::Create(this, TEXT("EIArtPreparation"), 0, TPri_BelowNormal);
		return Thread != nullptr;
	}

	FProgress Progress() const
	{
		const bool bRunning = Running.load();
		return {Processed.load(), Total.load(), Failed.load(), bRunning, Stopping.load()};
	}

	uint32 Run() override
	{
		struct FArchive
		{
			std::unique_ptr<ei::ResArchive> Handle;
			std::vector<std::string> Names;
			bool bRedress = false;
		};
		try
		{
			TArray<FArchive> Archives;
			Total = InterfaceArt.Num();
			for (const FArchiveInput& Input : Inputs)
			{
				auto Archive = ei::ResArchive::open(TCHAR_TO_UTF8(*Input.Path));
				if (!Archive)
				{
					UE_LOG(LogTemp, Warning, TEXT("EIArtUpscale: could not open artwork archive %s"), *Input.Path);
					++Failed;
					continue;
				}
				Archive->overrides = Input.Overrides;
				auto Names = Archive->namesWithSuffix(".mmp");
				Total += int32(Names.size());
				Archives.Add({MoveTemp(Archive), MoveTemp(Names), Input.bRedress});
			}
			TUniquePtr<FNeuralBackend> Backend;
			TSet<FString> Ready;
			for (const FArchive& Archive : Archives)
			{
				for (const std::string& Name : Archive.Names)
				{
					if (Stopping.load()) break;
					const ei::Image Source = ei::mmp::decode(Archive.Handle->read(Name));
					// CL-200: a pack's larger replacement (HD land atlases) is used as it is; preparing it was wasted.
					const bool bReplaced = Archive.Handle->overrides && Archive.Handle->overrides->count(Name) != 0;
					const bool bAuthoredHD = bReplaced && Source.valid()
						&& !ei::surface::upscaleReplacement(Source.width, ei::mmp::decode(Archive.Handle->readOriginal(Name)).width);
					if (bAuthoredHD) ++SkippedHD;
					if (!bAuthoredHD && Eligible(Source, Limit))
					{
						const bool bWrapped = Prepare(Source, true, Ready, Backend);
						const bool bClamped = Archive.bRedress || Prepare(Source, false, Ready, Backend);
						if ((!bWrapped || !bClamped) && !Stopping.load())
						{
							UE_LOG(LogTemp, Warning, TEXT("EIArtUpscale: could not prepare %s"), UTF8_TO_TCHAR(Name.c_str()));
							++Failed;
						}
					}
					++Processed;
				}
			}
			for (const FString& Path : InterfaceArt)
			{
				if (Stopping.load()) break;
				FImage Loaded;
				const bool bLoaded = FImageUtils::LoadImage(*Path, Loaded);
				const ei::Image Source = bLoaded ? EIArtUpscale::InterfaceImage(Loaded) : ei::Image();
				if ((!bLoaded || (Eligible(Source, Limit) && !Prepare(Source, false, Ready, Backend)))
					&& !Stopping.load())
				{
					UE_LOG(LogTemp, Warning, TEXT("EIArtUpscale: could not prepare interface art %s"), *Path);
					++Failed;
				}
				++Processed;
			}
			if (!Stopping.load() && Failed.load() == 0 && (Ready.IsEmpty() || !SaveCollection(Manifest, Ready))) ++Failed;
			UE_LOG(LogTemp, Display, TEXT("EIArtUpscale: processed %d of %d artworks, %d cached variants, %d authored HD kept, %d errors"),
				Processed.load(), Total.load(), Ready.Num(), SkippedHD.load(), Failed.load());
		}
		catch (const std::exception& Error)
		{
			++Failed;
			UE_LOG(LogTemp, Warning, TEXT("EIArtUpscale: %s"), UTF8_TO_TCHAR(Error.what()));
		}
		Running.store(false);
		return 0;
	}

	void Stop() override { Stopping.store(true); }
};

TUniquePtr<FPreparation> Preparation;
}

bool EIArtUpscale::Enabled()
{
	return FApp::CanEverRender() && !IsRunningCommandlet() && EIOptions::Get("sharper_art") != 0;
}

int32 EIArtUpscale::TextureLimit()
{
	return int32(GetMax2DTextureDimension());
}

ei::Image EIArtUpscale::InterfaceImage(const FImage& Source)
{
	if (Source.Format != ERawImageFormat::BGRA8 || Source.SizeX <= 0 || Source.SizeY <= 0 || Source.NumSlices != 1)
		return {};
	ei::Image Image;
	Image.width = Source.SizeX;
	Image.height = Source.SizeY;
	Image.mips.emplace_back(Source.RawData.GetData(), Source.RawData.GetData() + Source.RawData.Num());
	auto& Pixels = Image.mips[0];
	for (size_t I = 0; I < Pixels.size(); I += 4) std::swap(Pixels[I], Pixels[I + 2]);
	return Image;
}

ei::Image EIArtUpscale::Resolve(const ei::Image& Source, bool bWrap, int32 MaxTextureSide)
{
	using namespace Detail;
	if (!Eligible(Source, MaxTextureSide)) return {};
	const FString Path = CacheDirectory() / (CacheKey(Source, bWrap) + TEXT(".z"));
	ei::Image Ready = ReadCache(Path, Source.width * 2, Source.height * 2);
	Ready.name = Source.name;
	return Ready;
}

bool EIArtUpscale::Start(const ei::GameData& ActiveGame, const TArray<FString>& InstalledRoots, const TArray<FString>& InterfaceArt)
{
	using namespace Detail;
	if (Preparation && Preparation->Progress().bRunning) return false;
	Preparation.Reset();
	TArray<FArchiveInput> Inputs;
	AddArchives(Inputs, ActiveGame, &ActiveGame);
	TArray<FString> Roots = InstalledRoots;
	Roots.Sort();
	const FString ActiveRoot = FPaths::ConvertRelativePathToFull(UTF8_TO_TCHAR(ActiveGame.root.c_str()));
	for (const FString& Root : Roots)
	{
		if (FPaths::IsSamePath(Root, ActiveRoot)) continue;
		ei::GameData Locator;
		Locator.root = TCHAR_TO_UTF8(*Root);
		AddArchives(Inputs, Locator, nullptr);
	}
	if (Inputs.IsEmpty() && InterfaceArt.IsEmpty()) return false;
	Inputs.Sort([](const FArchiveInput& A, const FArchiveInput& B) { return A.Path < B.Path; });
	TArray<FString> SortedArt = InterfaceArt;
	SortedArt.Sort();
	const int32 Limit = TextureLimit();
	FString Manifest = ManifestPath(Inputs, SortedArt, Limit);
	if (CollectionReady(Manifest)) return false;
	Preparation = MakeUnique<FPreparation>(MoveTemp(Inputs), MoveTemp(SortedArt), MoveTemp(Manifest), Limit);
	if (Preparation->Launch()) return true;
	Preparation.Reset();
	return false;
}

EIArtUpscale::FProgress EIArtUpscale::Progress()
{
	return Detail::Preparation ? Detail::Preparation->Progress() : FProgress();
}

void EIArtUpscale::Cancel()
{
	if (Detail::Preparation) Detail::Preparation->Stop();
}

void EIArtUpscale::Shutdown()
{
	Detail::Preparation.Reset();
}

#if WITH_DEV_AUTOMATION_TESTS
#include "EINativePath.h"
#include "HAL/PlatformFileManager.h"
#include "Misc/AutomationTest.h"

namespace
{
// A local texture archive using the same directory and 8888 layout as the game.
bool WriteArtworkFixture(const FString& Root, const ei::Image& Image)
{
	constexpr ANSICHAR Name[] = "batch-probe.mmp";
	constexpr int32 NameSize = sizeof(Name) - 1;
	constexpr int32 ImageOffset = 16 + ei::ResArchive::ENTRY_SIZE + NameSize;
	const int32 ImageSize = 76 + int32(Image.rgba().size());
	TArray<uint8> Bytes;
	Bytes.SetNumZeroed(ImageOffset + ImageSize);
	const auto Word = [&Bytes](int32 At, uint32 Value) { FMemory::Memcpy(Bytes.GetData() + At, &Value, sizeof(Value)); };
	Word(0, ei::ResArchive::MAGIC);
	Word(4, 1);
	Word(8, 16);
	Word(12, NameSize);
	Word(20, ImageSize);
	Word(24, ImageOffset);
	Bytes[32] = NameSize;
	FMemory::Memcpy(Bytes.GetData() + 38, Name, NameSize);
	const uint32 Header[] = {0x00504d4d, uint32(Image.width), uint32(Image.height), 1, 0x8888, 32,
		0xff000000, 24, 8, 0xff0000, 16, 8, 0xff00, 8, 8, 0xff, 0, 8};
	FMemory::Memcpy(Bytes.GetData() + ImageOffset, Header, sizeof(Header));
	uint8* BGRA = Bytes.GetData() + ImageOffset + 76;
	for (int32 Y = Image.height - 1; Y >= 0; --Y)
	{
		for (int32 X = 0; X < Image.width; ++X)
		{
			const uint8* RGBA = Image.rgba().data() + (Y * Image.width + X) * 4;
			*BGRA++ = RGBA[2]; *BGRA++ = RGBA[1]; *BGRA++ = RGBA[0]; *BGRA++ = RGBA[3];
		}
	}
	const FString Directory = Root / TEXT("res");
	IFileManager::Get().MakeDirectory(*Directory, true);
	return FFileHelper::SaveArrayToFile(Bytes, *(Directory / TEXT("textures.res")));
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIArtUpscaleTest, "CursedLands.Art.Upscale",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIArtUpscaleTest::RunTest(const FString&)
{
	using namespace EIArtUpscale::Detail;
	ei::Image Source;
	Source.width = 7;
	Source.height = 5;
	Source.mips.emplace_back(Source.width * Source.height * 4);
	const FGuid Nonce = FGuid::NewGuid();
	for (int32 I = 0; I < Source.width * Source.height; ++I)
	{
		auto& Pixels = Source.mips[0];
		Pixels[I * 4] = uint8(Nonce.A + I * 41);
		Pixels[I * 4 + 1] = uint8(Nonce.B + I * 17);
		Pixels[I * 4 + 2] = uint8(Nonce.C + I * 73);
		Pixels[I * 4 + 3] = uint8(I * 7);
	}
	const FString Path = CacheDirectory() / (CacheKey(Source, false) + TEXT(".z"));
	TestNotEqual(TEXT("Wrap mode has its own cache key"), CacheKey(Source, false), CacheKey(Source, true));
	TestFalse(TEXT("The source cannot exceed the RHI limit when doubled"), EIArtUpscale::Resolve(Source, false, 13).valid());
	TestFalse(TEXT("An uncached request immediately draws original art"), EIArtUpscale::Resolve(Source, false, 16).valid());
	TestFalse(TEXT("Looking up an uncached image does not launch preparation"), EIArtUpscale::Progress().bRunning);
	// CL-928: imported archives have native roots on Android. Keep the output cache on
	// the normal engine path so texture and receipt replacement exercise the real mapping.
	const FString Fixture = EINativePath(CacheDirectory() / (TEXT("fixture-") + Nonce.ToString()));
	const FString Base = Fixture / TEXT("base");
	const FString Expansion = Fixture / TEXT("expansion");
	ei::Image Other = Source;
	Other.mips[0][4] ^= 0xff;
	if (!TestTrue(TEXT("Both original archive layouts can be written"),
		WriteArtworkFixture(Base, Source) && WriteArtworkFixture(Expansion, Other))) return false;
	ei::GameData Locator;
	Locator.root = TCHAR_TO_UTF8(*Base);
	TArray<FArchiveInput> Inputs;
	AddArchives(Inputs, Locator, nullptr);
	ei::GameData OtherLocator;
	OtherLocator.root = TCHAR_TO_UTF8(*Expansion);
	AddArchives(Inputs, OtherLocator, nullptr);
	const FString Manifest = ManifestPath(Inputs, {}, EIArtUpscale::TextureLimit());
	{
		// CL-544: the same interface art from another version's install folder, written at another time, is the
		// same collection; changed pixels are not.
		const FString Old = Fixture / TEXT("game/2.1.0/ArenaUI/items/aegis.png");
		const FString New = Fixture / TEXT("game/2.1.1/ArenaUI/items/aegis.png");
		const TArray<uint8> Png = {0x89, 'P', 'N', 'G', 1, 2, 3};
		TestTrue(TEXT("two installs' art is written"), FFileHelper::SaveArrayToFile(Png, *Old) && FFileHelper::SaveArrayToFile(Png, *New));
		IFileManager::Get().SetTimeStamp(*Old, FDateTime(2026, 12, 1));
		const int32 Limit = EIArtUpscale::TextureLimit();
		TestEqual(TEXT("a new version's unchanged art keeps the completed collection"), ManifestPath(Inputs, {New}, Limit), ManifestPath(Inputs, {Old}, Limit));
		TestNotEqual(TEXT("art in another folder is another picture"), ManifestPath(Inputs, {Fixture / TEXT("game/2.1.1/ArenaUI/portraits/aegis.png")}, Limit), ManifestPath(Inputs, {Old}, Limit));
		const TArray<uint8> Changed = {0x89, 'P', 'N', 'G', 1, 2, 4};
		FFileHelper::SaveArrayToFile(Changed, *New);
		TestNotEqual(TEXT("changed art is prepared again"), ManifestPath(Inputs, {New}, Limit), ManifestPath(Inputs, {Old}, Limit));
	}
	if (!TestTrue(TEXT("Preparation starts with the installed roots"), EIArtUpscale::Start(Locator, {Expansion}))) return false;

	const double Deadline = FPlatformTime::Seconds() + 30;
	ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Source = MoveTemp(Source), Other = MoveTemp(Other), Path, Fixture, Base, Expansion, Manifest, Deadline]()
	{
		const auto P = EIArtUpscale::Progress();
		if (P.bRunning)
		{
			if (FPlatformTime::Seconds() < Deadline) return false;
			EIArtUpscale::Cancel();
			AddError(TEXT("Artwork preparation timed out"));
			return true;
		}
		TestEqual(TEXT("Both archive members were processed"), P.Processed, 2);
		TestEqual(TEXT("Every cache entry was written"), P.Failed, 0);
		const ei::Image Ready = ReadCache(Path, Source.width * 2, Source.height * 2);
		if (!TestTrue(TEXT("The preparation worker wrote a valid cache entry"), Ready.valid())) return true;
		const ei::Image Reloaded = EIArtUpscale::Resolve(Source, false, 16);
		TestTrue(TEXT("The next request reads identical cached pixels"),
			Reloaded.valid() && Reloaded.rgba() == Ready.rgba());
		TestTrue(TEXT("Art from an unvisited installed campaign is already cached"), EIArtUpscale::Resolve(Other, true, 16).valid());
		bool bAlphaMatches = true, bRgbChanged = false;
		for (int32 Y = 0; Y < Ready.height; ++Y)
		{
			for (int32 X = 0; X < Ready.width; ++X)
			{
				const int32 Before = (Y / 2 * Source.width + X / 2) * 4;
				const int32 After = (Y * Ready.width + X) * 4;
				bAlphaMatches &= Ready.rgba()[After + 3] == Source.rgba()[Before + 3];
				bRgbChanged |= Ready.rgba()[After] != Source.rgba()[Before];
			}
		}
		TestTrue(TEXT("Alpha coverage matches the authored pixels"), bAlphaMatches);
		TestTrue(TEXT("RGB contains newly resolved detail"), bRgbChanged);
		TestTrue(TEXT("The completed collection has a durable receipt"), CollectionReady(Manifest));
		// Another launch can reach the menu and read its receipt while this worker finishes.
		TSet<FString> Expected;
		for (const ei::Image* Input : {&Source, &Other})
			for (bool bWrap : {false, true}) Expected.Add(CacheKey(*Input, bWrap));
		{
			IPlatformFile& Platform = FPlatformFileManager::Get().GetPlatformFile();
			TUniquePtr<IFileHandle> ArtReader(Platform.OpenRead(*Path));
			TUniquePtr<IFileHandle> ReceiptReader(Platform.OpenRead(*Manifest));
			TestTrue(TEXT("The first launch is reading the artwork and receipt"), ArtReader.IsValid() && ReceiptReader.IsValid());
			TestTrue(TEXT("The second launch can use the first launch's completed artwork"), WriteCache(Path, Ready));
			TestTrue(TEXT("The second launch accepts the same completed collection"), SaveCollection(Manifest, Expected));
			if (PLATFORM_WINDOWS)
			{
				Expected.Remove(CacheKey(Source, false));
				TestFalse(TEXT("A locked receipt for different artwork cannot satisfy the second launch"), SaveCollection(Manifest, Expected));
			}
		}
		ei::GameData Warm;
		Warm.root = TCHAR_TO_UTF8(*Base);
		TestFalse(TEXT("The same inputs do not start a second preparation"), EIArtUpscale::Start(Warm, {Expansion}));
		EIArtUpscale::Shutdown();
		IFileManager& Files = IFileManager::Get();
		for (const ei::Image* Input : {&Source, &Other})
			for (bool bWrap : {false, true})
				Files.Delete(*(CacheDirectory() / (CacheKey(*Input, bWrap) + TEXT(".z"))));
		Files.Delete(*Manifest);
		Files.DeleteDirectory(*Fixture, false, true);
		return true;
	}));
	return true;
}
#endif
