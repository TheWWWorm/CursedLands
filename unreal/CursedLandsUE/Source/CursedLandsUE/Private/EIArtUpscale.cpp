#include "EIArtUpscale.h"
#include "EIAtomicFile.h"
#include "EINativePath.h"

#include "EIFormats_surface.h"
#include "EIMods.h"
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
#include "Misc/SecureHash.h"
#include "RHIGlobals.h"

#include <algorithm>
#include <atomic>

namespace EIArtUpscale::Detail
{
constexpr int32 MaxSourceSide = 4096;
constexpr int64 MaxSourcePixels = 4 * 1024 * 1024;
// The cache holds predictions. Reconstructing them with the source at load time also
// improves already prepared art without asking the player to rerun inference.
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
using FFlips = std::shared_ptr<const std::set<std::string>>;

FString Digest(const FString& Value)
{
	const FTCHARToUTF8 Bytes(*Value);
	FSHAHash Result;
	FSHA1::HashBuffer(Bytes.Get(), Bytes.Length(), Result.Hash);
	return Result.ToString();
}

FString FileStamp(const FString& Path)
{
	const FFileStatData Stat = IFileManager::Get().GetStatData(*Path);
	return FString::Printf(TEXT("%lld:%lld"), Stat.FileSize, Stat.ModificationTime.GetTicks());
}

struct FArchiveInput
{
	FString Path, Stat, Stamp;
	FOverrides Overrides;
	FFlips Flipped;
	bool bRedress = false;
	TMap<FString, FString> Replacements;

	FString Id(const std::string& Name) const
	{
		const FString Entry = UTF8_TO_TCHAR(Name.c_str());
		return Digest(Stamp + Entry + Replacements.FindRef(Entry));
	}
};

void AddArchives(TArray<FArchiveInput>& Inputs, const ei::GameData& Locator, const ei::GameData* Mounted)
{
	const auto Add = [&](const char* Name, const ei::ResArchive* Archive, bool bRedress)
	{
		const std::string File = Locator.findFile(Name);
		const FString Path = UTF8_TO_TCHAR(File.c_str());
		if (!IFileManager::Get().FileExists(*Path)) return;
		FArchiveInput& Input = Inputs.AddDefaulted_GetRef();
		Input.Path = Path;
		Input.Stat = FileStamp(Path);
		Input.Stamp = Digest(Path + TEXT("|") + Input.Stat);
		Input.bRedress = bRedress;
		if (!Archive || !Archive->overrides) return;
		Input.Overrides = Archive->overrides;
		Input.Flipped = Archive->flipped;
		for (const auto& [Entry, Override] : *Input.Overrides)
		{
			// Use the mod store's installed content identity even when a package preserved the
			// previous file's size and timestamp. Include the mount's image orientation (CL-205).
			const auto& Hashes = EIMods::Current().artHashes;
			const auto Hash = Hashes.find(Override);
			const FString Replacement = UTF8_TO_TCHAR(Override.c_str());
			const bool bFlip = Input.Flipped && Input.Flipped->count(Entry);
			const FString Id = Hash == Hashes.end() ? Digest(Replacement + TEXT("|") + FileStamp(Replacement)) : UTF8_TO_TCHAR(Hash->second.c_str());
			Input.Replacements.Add(UTF8_TO_TCHAR(Entry.c_str()), Id + (bFlip ? TEXT("F") : TEXT("N")));
		}
	};
	Add("res/textures.res", Mounted ? Mounted->textures.get() : nullptr, false);
	Add("res/redress.res", Mounted ? Mounted->redress.get() : nullptr, true);
	Add("res/menus.res", Mounted ? Mounted->menus.get() : nullptr, false);
}

// Match the previous collection-2 receipt for stock installs, so those players can
// upgrade without decoding even the originals. Old mod receipts omitted flip_vertical.
FString CollectionId(const TArray<FArchiveInput>& Inputs, const TArray<FString>& InterfaceArt, int32 Limit,
	TArray<FString>* PictureIds = nullptr)
{
	FSHA1 Hash;
	const auto Add = [&Hash](const FString& Value)
	{
		const FTCHARToUTF8 Text(*Value);
		Hash.Update(reinterpret_cast<const uint8*>(Text.Get()), Text.Length() + 1);
	};
	Add(FString::Printf(TEXT("collection-2:%d"), Limit));
	for (const FArchiveInput& Input : Inputs)
	{
		Add(Input.Path);
		Add(Input.Stat);
		for (const auto& Entry : Input.Replacements)
		{
			Add(Entry.Key);
			Add(Entry.Value);
		}
		Add(FString());
	}
	for (const FString& Path : InterfaceArt)
	{
		// CL-544. Each release has its own folder. Use the picture's relative name and content.
		TArray<uint8> Bytes;
		FSHAHash Content{};
		if (FFileHelper::LoadFileToArray(Bytes, *Path, FILEREAD_Silent)) FSHA1::HashBuffer(Bytes.GetData(), Bytes.Num(), Content.Hash);
		const FString Name = FPaths::GetCleanFilename(FPaths::GetPath(Path)) / FPaths::GetCleanFilename(Path);
		Add(Name);
		Add(Content.ToString());
		if (PictureIds) PictureIds->Add(Digest(Name + Content.ToString()));
	}
	Hash.Final();
	FSHAHash Result;
	Hash.GetHash(Result.Hash);
	return Result.ToString();
}

// Keep the index below the output directory so saving it cannot change the directory's
// timestamp. Give different sets of installed campaigns and test fixtures their own index.
FString IndexPath(const TArray<FArchiveInput>& Inputs, int32 Limit)
{
	FString Roots = FString::FromInt(Limit);
	for (const FArchiveInput& Input : Inputs) Roots += Digest(Input.Path);
	return CacheDirectory() / TEXT("index") / (TEXT("prepared-") + Digest(Roots) + TEXT(".txt"));
}

FString RepairPath(const FString& Key)
{
	return CacheDirectory() / TEXT("index/repair") / (Key + TEXT(".pending"));
}

TSet<FString> PendingRepairs()
{
	TArray<FString> Names;
	IFileManager::Get().FindFiles(Names, *(CacheDirectory() / TEXT("index/repair/*.pending")), true, false);
	TSet<FString> Keys;
	for (const FString& Name : Names) Keys.Add(FPaths::GetBaseFilename(Name));
	return Keys;
}

bool ReadIndex(const FString& Path, FString& Body)
{
	const int64 Size = IFileManager::Get().FileSize(*Path);
	FString Text;
	if (Size <= 41 || Size > 32 * 1024 * 1024 || !FFileHelper::LoadFileToString(Text, *Path)
		|| Text.Len() <= 41 || Text[40] != '\n') return false;
	Body = Text.Mid(41);
	return Digest(Body) == Text.Left(40);
}

int64 OutputStamp()
{
	// Unreal truncates Windows timestamps to seconds. A deletion immediately after
	// saving the index must still invalidate it, even in the same second.
	const FString Native = EINativePath(CacheDirectory());
	std::error_code Error;
	const auto Time = std::filesystem::last_write_time(ei::archives::fromUtf8(TCHAR_TO_UTF8(*Native)), Error);
	return Error ? 0 : int64(Time.time_since_epoch().count());
}

bool CollectionReady(const FString& Path, const FString& Id)
{
	FString Body;
	const int64 Stamp = OutputStamp();
	if (!Stamp || !ReadIndex(Path, Body) || !Body.StartsWith(Id + FString::Printf(TEXT("|%lld\n"), Stamp))) return false;
	// A reader can discover damage even between a worker's last lookup and its commit.
	for (const FString& Key : PendingRepairs()) if (Body.Contains(Key, ESearchCase::CaseSensitive)) return false;
	return true;
}

struct FArtIndex
{
	// An archive entry or interface picture maps to one or two cache keys. An HD or
	// ineligible entry has no keys. The cache paths never come from the file.
	TMap<FString, FString> Previous, Sources;
	TSet<FString> Ready, Existing, Repairs;
	bool bFilesUnchanged = false;
	int64 StartStamp = 0;

	static TSet<FString> Outputs()
	{
		TSet<FString> Keys;
		IFileManager::Get().IterateDirectoryStat(*CacheDirectory(), [&Keys](const TCHAR* Name, const FFileStatData& Stat)
		{
			if (!Stat.bIsDirectory && Stat.FileSize > 0 && FPaths::GetExtension(Name) == TEXT("z"))
				Keys.Add(FPaths::GetBaseFilename(Name));
			return true;
		});
		return Keys;
	}

	void Load(const FString& Path)
	{
		StartStamp = OutputStamp();
		Repairs = PendingRepairs();
		for (const FString& File : {Path, Path + TEXT(".partial")})
		{
			FString Body;
			if (!ReadIndex(File, Body)) continue;
			TArray<FString> Lines;
			Body.ParseIntoArrayLines(Lines);
			if (Lines.IsEmpty()) continue;
			bFilesUnchanged = StartStamp && File == Path && Lines[0].EndsWith(FString::Printf(TEXT("|%lld"), StartStamp));
			for (int32 I = 1; I < Lines.Num(); ++I)
			{
				const FString& Line = Lines[I];
				if (Line.Len() != 40 && Line.Len() != 80 && Line.Len() != 120) continue;
				bool bValid = true;
				for (TCHAR C : Line) bValid &= FChar::IsHexDigit(C);
				if (bValid) Previous.Add(Line.Left(40), Line.Mid(40));
			}
		}
		// One directory walk on migration, resume or external edits. No inflating predictions.
		if (!bFilesUnchanged) Existing = Outputs();
	}

	bool AdoptLegacy(const FString& Id)
	{
		if (bFilesUnchanged || !Previous.IsEmpty()) return false;
		const FString File = CacheDirectory() / (TEXT("prepared-") + Id + TEXT(".txt"));
		const int64 Size = IFileManager::Get().FileSize(*File);
		TArray<FString> Keys;
		if (Size <= 0 || Size > 32 * 1024 * 1024 || !FFileHelper::LoadFileToStringArray(Keys, *File) || Keys.IsEmpty()) return false;
		for (const FString& Key : Keys) if (Key.Len() != 40 || Repairs.Contains(Key) || !Existing.Contains(Key)) return false;
		for (const FString& Key : Keys) Ready.Add(Key);
		return true;
	}

	bool Save(const FString& Path, const FString& Id, bool bComplete = true)
	{
		IFileManager& Files = IFileManager::Get();
		Files.MakeDirectory(*FPaths::GetPath(Path), true);
		int64 Stamp = OutputStamp();
		if (bComplete && StartStamp != Stamp)
		{
			// A successful write moves the folder clock. Don't sign off on a file removed concurrently.
			const TSet<FString> Present = Outputs();
			for (const FString& Key : Ready) if (!Present.Contains(Key)) { Stamp = 0; break; }
		}
		const FString Partial = Path + TEXT(".partial");
		const FString& Destination = bComplete ? Path : Partial;
		if (!bComplete)
		{
			// A cancellation or a failed read must never replace a complete index or
			// forget the unvisited tail. Recheck availability on the next pass.
			for (const auto& Entry : Previous) if (!Sources.Contains(Entry.Key)) Sources.Add(Entry.Key, Entry.Value);
		}
		FString Body = (bComplete ? Id : FString(TEXT("partial"))) + FString::Printf(TEXT("|%lld\n"), Stamp);
		TArray<FString> Names;
		Body.Reserve(Body.Len() + Sources.Num() * 121);
		Sources.GenerateKeyArray(Names);
		Names.Sort();
		for (const FString& Name : Names) Body += Name + Sources.FindChecked(Name) + TEXT("\n");
		// An old receipt has output keys only. Keep them for repair detection until the first input change.
		if (Sources.IsEmpty())
		{
			Names = Ready.Array();
			Names.Sort();
			for (const FString& Key : Names) Body += TEXT("+") + Key + TEXT("\n");
		}
		const FString Text = Digest(Body) + TEXT("\n") + Body;
		if (EIAtomicFile::WriteString(Destination, Text))
		{
			if (bComplete) Files.Delete(*Partial, false, false, true);
			return true;
		}
		// Another process may be holding the same completed receipt open.
		FString ExistingText;
		return FFileHelper::LoadFileToString(ExistingText, *Destination) && ExistingText.Equals(Text, ESearchCase::CaseSensitive);
	}

	bool Available(const FString& Directory, const FString& Key)
	{
		if (Ready.Contains(Key)) return true;
		IFileManager& Files = IFileManager::Get();
		if (Repairs.Contains(Key) && Files.FileExists(*RepairPath(Key))) return false;
		// Another launch can finish a variant after the directory walk.
		if (!Existing.Contains(Key) && Files.FileSize(*(Directory / (Key + TEXT(".z")))) <= 0) return false;
		Ready.Add(Key);
		return true;
	}

	bool Reuse(const FString& Directory, const FString& Id)
	{
		const FString* Keys = Previous.Find(Id);
		if (!Keys) return false;
		for (int32 I = 0; I < Keys->Len(); I += 40)
		{
			const FString Key = Keys->Mid(I, 40);
			if (bFilesUnchanged && !Repairs.Contains(Key)) Ready.Add(Key);
			else if (!Available(Directory, Key)) return false;
		}
		Sources.Add(Id, *Keys);
		return true;
	}
};

class FPreparation final : public FRunnable
{
	const TArray<FArchiveInput> Inputs;
	const TArray<FString> InterfaceArt;
	const TArray<FString> PictureIds;
	const FString Collection;
	const int32 Limit;
	const FString Directory = CacheDirectory();
	FRunnableThread* Thread = nullptr;
	std::atomic<int32> Processed{0}, Total{0}, Failed{0}, Generated{0}, Decoded{0};
	std::atomic<bool> Running{true}, Stopping{false};
	std::atomic<double> ShowProgressAt{TNumericLimits<double>::Max()};

	bool Prepare(const ei::Image& Source, bool bWrap, FArtIndex& Index, FString& Keys, TUniquePtr<FNeuralBackend>& Backend)
	{
		const FString Key = CacheKey(Source, bWrap);
		Keys += Key;
		if (Index.Available(Directory, Key)) return true;
		if (!Backend)
		{
			// Don't take focus for a quick repair or one new picture in a release.
			// A cold build shows Cancel immediately. Longer updates offer it after 3 s of real work.
			const bool bCold = Index.Existing.IsEmpty() && Index.Previous.IsEmpty();
			ShowProgressAt.store(FPlatformTime::Seconds() + (bCold ? 0.0 : 3.0));
			Backend = MakeUnique<FNeuralBackend>();
		}
		ei::Image Prepared = Backend->Upscale(Source, bWrap, Stopping);
		if (Stopping.load()) return false;
		if (!Prepared.valid())
		{
			Prepared = ei::surface::upscale2x(Source, bWrap);
			UE_LOG(LogTemp, Verbose, TEXT("EIArtUpscale: Lanczos CPU %dx%d"), Source.width, Source.height);
		}
		if (!Prepared.valid() || Stopping.load()) return false;
		if (Index.Available(Directory, Key)) return true;
		PreserveAlpha(Source, Prepared);
		if (!WriteCache(Directory / (Key + TEXT(".z")), Prepared)) return false;
		if (Index.Repairs.Contains(Key)) IFileManager::Get().Delete(*RepairPath(Key), false, false, true);
		++Generated;
		Index.Ready.Add(Key);
		return true;
	}

public:
	FPreparation(TArray<FArchiveInput> InInputs, TArray<FString> InInterfaceArt, TArray<FString> InPictureIds,
		FString InCollection, int32 InLimit)
		: Inputs(MoveTemp(InInputs)), InterfaceArt(MoveTemp(InInterfaceArt)), PictureIds(MoveTemp(InPictureIds)),
		  Collection(MoveTemp(InCollection)), Limit(InLimit)
	{}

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
		const bool bShow = FPlatformTime::Seconds() >= ShowProgressAt.load();
		return {Processed.load(), Total.load(), Failed.load(), bRunning, Stopping.load(), bShow, Decoded.load(), Generated.load()};
	}

	uint32 Run() override
	{
		struct FArchive
		{
			std::unique_ptr<ei::ResArchive> Handle;
			std::vector<std::string> Names;
			const FArchiveInput* Input;
		};
		try
		{
			const double StartTime = FPlatformTime::Seconds();
			FArtIndex Index;
			const FString Manifest = IndexPath(Inputs, Limit);
			Index.Load(Manifest);
			if (Index.AdoptLegacy(Collection))
			{
				if (!Index.Save(Manifest, Collection)) ++Failed;
				UE_LOG(LogTemp, Display, TEXT("EIArtUpscale: adopted %d cached variants, %d errors, 0 decoded, 0 generated in %.3f s"),
					Index.Ready.Num(), Failed.load(), FPlatformTime::Seconds() - StartTime);
				Running.store(false);
				return 0;
			}
			int32 SkippedHD = 0;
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
				Archive->flipped = Input.Flipped;
				auto Names = Archive->namesWithSuffix(".mmp");
				Total += int32(Names.size());
				Archives.Add({MoveTemp(Archive), MoveTemp(Names), &Input});
			}
			TUniquePtr<FNeuralBackend> Backend;
			for (const FArchive& Archive : Archives)
			{
				for (const std::string& Name : Archive.Names)
				{
					if (Stopping.load()) break;
					const FString Id = Archive.Input->Id(Name);
					if (Index.Reuse(Directory, Id))
					{
						++Processed;
						continue;
					}
					const auto Bytes = Archive.Handle->read(Name);
					if (Bytes.empty())
					{
						// An I/O failure is not an intentional HD skip. Keep the member retryable.
						UE_LOG(LogTemp, Warning, TEXT("EIArtUpscale: could not read %s"), UTF8_TO_TCHAR(Name.c_str()));
						++Failed;
						++Processed;
						continue;
					}
					++Decoded;
					const ei::Image Source = ei::mmp::decode(Bytes);
					// CL-200: a pack's larger replacement (HD land atlases) is used as it is; preparing it was wasted.
					const bool bReplaced = Archive.Handle->overrides && Archive.Handle->overrides->count(Name) != 0;
					const bool bAuthoredHD = bReplaced && Source.valid()
						&& !ei::surface::upscaleReplacement(Source.width, ei::mmp::decode(Archive.Handle->readOriginal(Name)).width);
					if (bAuthoredHD) ++SkippedHD;
					FString Keys;
					bool bOk = true;
					if (!bAuthoredHD && Eligible(Source, Limit))
					{
						bOk = Prepare(Source, true, Index, Keys, Backend)
							&& (Archive.Input->bRedress || Prepare(Source, false, Index, Keys, Backend));
					}
					if (bOk) Index.Sources.Add(Id, MoveTemp(Keys));
					else if (!Stopping.load())
					{
						UE_LOG(LogTemp, Warning, TEXT("EIArtUpscale: could not prepare %s"), UTF8_TO_TCHAR(Name.c_str()));
						++Failed;
					}
					++Processed;
				}
			}
			for (int32 I = 0; I < InterfaceArt.Num() && !Stopping.load(); ++I)
			{
				const FString& Id = PictureIds[I];
				if (!Index.Reuse(Directory, Id))
				{
					++Decoded;
					const FString& Path = InterfaceArt[I];
					FImage Loaded;
					const bool bLoaded = FImageUtils::LoadImage(*Path, Loaded);
					const ei::Image Source = bLoaded ? EIArtUpscale::InterfaceImage(Loaded) : ei::Image();
					FString Keys;
					if (bLoaded && (!Eligible(Source, Limit) || Prepare(Source, false, Index, Keys, Backend)))
						Index.Sources.Add(Id, MoveTemp(Keys));
					else if (!Stopping.load())
					{
						UE_LOG(LogTemp, Warning, TEXT("EIArtUpscale: could not prepare interface art %s"), *Path);
						++Failed;
					}
				}
				++Processed;
			}
			const bool bComplete = !Stopping.load() && !Failed.load();
			// Checkpoint even a cancelled pass. Only a complete one can skip the worker next time.
			if ((bComplete || !Index.Sources.IsEmpty()) && !Index.Save(Manifest, Collection, bComplete))
			{
				UE_LOG(LogTemp, Warning, TEXT("EIArtUpscale: could not save %s"), *Manifest);
				++Failed;
			}
			UE_LOG(LogTemp, Display, TEXT("EIArtUpscale: processed %d of %d artworks, %d cached variants, %d authored HD kept, %d errors, %d decoded, %d generated in %.3f s"),
				Processed.load(), Total.load(), Index.Ready.Num(), SkippedHD, Failed.load(), Decoded.load(), Generated.load(),
				FPlatformTime::Seconds() - StartTime);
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
	const FString Key = CacheKey(Source, bWrap);
	const FString Path = CacheDirectory() / (Key + TEXT(".z"));
	ei::Image Ready = ReadCache(Path, Source.width * 2, Source.height * 2);
	if (Ready.valid()) ei::surface::reconstruct2x(Source, Ready, bWrap);
	else if (IFileManager::Get().FileExists(*Path))
	{
		// Inflation happens only when drawing. A damaged entry falls back immediately.
		// A separate marker survives other launches saving their own completed index.
		const FString Marker = RepairPath(Key);
		if (!IFileManager::Get().FileExists(*Marker)) EIAtomicFile::WriteString(Marker, TEXT("repair"));
	}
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
	TArray<FString> PictureIds;
	FString Collection = CollectionId(Inputs, SortedArt, Limit, &PictureIds);
	if (CollectionReady(IndexPath(Inputs, Limit), Collection)) return false;
	Preparation = MakeUnique<FPreparation>(MoveTemp(Inputs), MoveTemp(SortedArt), MoveTemp(PictureIds), MoveTemp(Collection), Limit);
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
	const FString Manifest = IndexPath(Inputs, EIArtUpscale::TextureLimit());
	const FString Collection = CollectionId(Inputs, {}, EIArtUpscale::TextureLimit());
	{
		// CL-544: the same interface art from another version's install folder, written at another time, is the
		// same collection; changed pixels are not.
		const FString Old = Fixture / TEXT("game/2.1.0/ArenaUI/items/aegis.png");
		const FString New = Fixture / TEXT("game/2.1.1/ArenaUI/items/aegis.png");
		const TArray<uint8> Png = {0x89, 'P', 'N', 'G', 1, 2, 3};
		TestTrue(TEXT("two installs' art is written"), FFileHelper::SaveArrayToFile(Png, *Old) && FFileHelper::SaveArrayToFile(Png, *New));
		IFileManager::Get().SetTimeStamp(*Old, FDateTime(2026, 12, 1));
		const int32 Limit = EIArtUpscale::TextureLimit();
		TestEqual(TEXT("a new version's unchanged art keeps the completed collection"), CollectionId(Inputs, {New}, Limit), CollectionId(Inputs, {Old}, Limit));
		TestNotEqual(TEXT("art in another folder is another picture"), CollectionId(Inputs, {Fixture / TEXT("game/2.1.1/ArenaUI/portraits/aegis.png")}, Limit), CollectionId(Inputs, {Old}, Limit));
		const TArray<uint8> Changed = {0x89, 'P', 'N', 'G', 1, 2, 4};
		FFileHelper::SaveArrayToFile(Changed, *New);
		TestNotEqual(TEXT("changed art is prepared again"), CollectionId(Inputs, {New}, Limit), CollectionId(Inputs, {Old}, Limit));
	}
	if (!TestTrue(TEXT("Preparation starts with the installed roots"), EIArtUpscale::Start(Locator, {Expansion}))) return false;

	const double Deadline = FPlatformTime::Seconds() + 30;
	ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Source = MoveTemp(Source), Other = MoveTemp(Other), Path, Fixture, Base, Expansion, Manifest, Collection, Deadline]()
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
		TestEqual(TEXT("Two originals were decoded"), P.Decoded, 2);
		TestEqual(TEXT("Both sampler variants were generated for both originals"), P.Generated, 4);
		const ei::Image Ready = ReadCache(Path, Source.width * 2, Source.height * 2);
		if (!TestTrue(TEXT("The preparation worker wrote a valid cache entry"), Ready.valid())) return true;
		const ei::Image Reloaded = EIArtUpscale::Resolve(Source, false, 16);
		ei::Image ExpectedArt = Ready;
		ei::surface::reconstruct2x(Source, ExpectedArt, false);
		TestTrue(TEXT("The next request restores detail from the source without changing the saved prediction"),
			Reloaded.valid() && Reloaded.rgba() == ExpectedArt.rgba() && Reloaded.rgba() != Ready.rgba()
			&& ReadCache(Path, Ready.width, Ready.height).mips == Ready.mips);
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
		TestTrue(TEXT("The completed collection has a durable receipt"), CollectionReady(Manifest, Collection));
		// Another launch can reach the menu and read its receipt while this worker finishes.
		FArtIndex Index;
		Index.Load(Manifest);
		Index.Sources = Index.Previous;
		TestEqual(TEXT("Each archive member has a durable record"), Index.Sources.Num(), 2);
		{
			IPlatformFile& Platform = FPlatformFileManager::Get().GetPlatformFile();
			TUniquePtr<IFileHandle> ArtReader(Platform.OpenRead(*Path));
			TUniquePtr<IFileHandle> ReceiptReader(Platform.OpenRead(*Manifest));
			TestTrue(TEXT("The first launch is reading the artwork and receipt"), ArtReader.IsValid() && ReceiptReader.IsValid());
			TestTrue(TEXT("The second launch accepts the same completed collection"), Index.Save(Manifest, Collection));
			if (PLATFORM_WINDOWS)
			{
				Index.Sources.Reset();
				TestFalse(TEXT("A locked receipt for different artwork cannot satisfy the second launch"), Index.Save(Manifest, Collection));
			}
		}
		ei::GameData Warm;
		Warm.root = TCHAR_TO_UTF8(*Base);
		TestFalse(TEXT("The same inputs do not start a second preparation"), EIArtUpscale::Start(Warm, {Expansion}));
		EIArtUpscale::Shutdown();
		{
			// A repair is requested while another process has the complete receipt in memory.
			FArtIndex Concurrent;
			Concurrent.Load(Manifest);
			Concurrent.Sources = Concurrent.Previous;
			TArray<uint8> Damaged;
			Damaged.SetNumZeroed(32);
			TestTrue(TEXT("Damage one prepared variant"), FFileHelper::SaveArrayToFile(Damaged, *Path));
			AddExpectedErrorPlain(TEXT("appUncompressMemoryZLIB failed"), EAutomationExpectedErrorFlags::Contains, 0);
			AddExpectedErrorPlain(TEXT("FCompression::UncompressMemory - Failed to uncompress memory (32/560)"), EAutomationExpectedErrorFlags::Contains, 1);
			TestFalse(TEXT("Drawing uses the original when a prediction is damaged"), EIArtUpscale::Resolve(Source, false, 16).valid());
			TestTrue(TEXT("The concurrent writer completes"), Concurrent.Save(Manifest, Collection));
			TestFalse(TEXT("An outstanding repair survives a newly saved directory stamp"), CollectionReady(Manifest, Collection));
			FArtIndex Partial;
			Partial.Load(Manifest);
			TestTrue(TEXT("Resume must work even when only a checkpoint survives"), IFileManager::Get().Delete(*Manifest));
			TestTrue(TEXT("Cancel before processing the second campaign"), Partial.Save(Manifest, Collection, false));
			FArtIndex Resume;
			Resume.Load(Manifest);
			TestEqual(TEXT("Cancel kept both unvisited source records"), Resume.Previous.Num(), 2);
		}
		if (!TestTrue(TEXT("The next menu schedules repair"), EIArtUpscale::Start(Warm, {Expansion}))) return true;
		ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Source, Other, Path, Fixture, Manifest, Collection, Deadline]()
		{
			const auto Repair = EIArtUpscale::Progress();
			if (Repair.bRunning && FPlatformTime::Seconds() < Deadline) return false;
			EIArtUpscale::Shutdown();
			TestFalse(TEXT("Repair finished in time"), Repair.bRunning);
			TestEqual(TEXT("Only the damaged image was decoded"), Repair.Decoded, 1);
			TestEqual(TEXT("Only the damaged sampler variant was regenerated"), Repair.Generated, 1);
			TestEqual(TEXT("Repair succeeded"), Repair.Failed, 0);
			TestTrue(TEXT("Repair cleared the pending marker and checkpoint"), CollectionReady(Manifest, Collection)
				&& !IFileManager::Get().FileExists(*(Manifest + TEXT(".partial"))));
			const ei::Image Restored = ReadCache(Path, Source.width * 2, Source.height * 2);
			if (!TestTrue(TEXT("The restored file decodes"), Restored.valid())) return true;
			{
				TUniquePtr<IFileHandle> ArtReader(FPlatformFileManager::Get().GetPlatformFile().OpenRead(*Path));
				TestTrue(TEXT("The second launch can use the first launch's completed artwork"), WriteCache(Path, Restored));
			}
			IFileManager& Files = IFileManager::Get();
			// A matching collection-2 receipt from a stock release can be adopted
			// without opening the archives, looking up each file or running inference.
			Files.Delete(*Manifest);
			const FString Legacy = CacheDirectory() / (TEXT("prepared-") + Collection + TEXT(".txt"));
			TArray<FString> LegacyKeys;
			for (const ei::Image* Input : {&Source, &Other})
				for (bool bWrap : {false, true}) LegacyKeys.Add(CacheKey(*Input, bWrap));
			TestTrue(TEXT("Write a previous release's key list"), EIAtomicFile::WriteString(Legacy, FString::Join(LegacyKeys, TEXT("\n"))));
			FArtIndex Adopt;
			Adopt.Load(Manifest);
			TestTrue(TEXT("Adopt all four cached variants"), Adopt.AdoptLegacy(Collection) && Adopt.Ready.Num() == 4);
			TestTrue(TEXT("An adopted collection survives restart"), Adopt.Save(Manifest, Collection) && CollectionReady(Manifest, Collection));
			Files.Delete(*Path);
			if (PLATFORM_WINDOWS) TestFalse(TEXT("Immediate deletion invalidates the directory stamp"), CollectionReady(Manifest, Collection));
			Files.Delete(*Legacy);
			FArtIndex Race;
			Race.Load(Manifest);
			TestTrue(TEXT("A concurrent launch finishes after the directory walk"), WriteCache(Path, Restored));
			TestTrue(TEXT("Skip inference for the concurrent write"), Race.Available(CacheDirectory(), CacheKey(Source, false)));
			for (const ei::Image* Input : {&Source, &Other})
				for (bool bWrap : {false, true})
					Files.Delete(*(CacheDirectory() / (CacheKey(*Input, bWrap) + TEXT(".z"))));
			Files.Delete(*Manifest);
			Files.DeleteDirectory(*Fixture, false, true);
			return true;
		}));
		return true;
	}));
	return true;
}
#endif
