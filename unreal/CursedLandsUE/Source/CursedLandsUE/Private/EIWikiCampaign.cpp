#include "EIWikiCampaign.h"
#include "EIFormats_campaignprofile.h"
#include "EIGameData.h"
#include "EIMods.h"
#include "EIText.h"
#include "EIWikiBrowseText.h"
#include "EIWikiReference.h"
#include "EIFormats_wikicampaigncache.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/Parse.h"
#include <memory>

namespace
{
struct FWikiCampaignState
{
	ei::wiki::CampaignCache<ei::GameData> Open;  // the other campaign's archives, kept per folder while browsing
	FString Selected;  // empty: the running game's
};
FWikiCampaignState GWikiCampaign;

FString RootsFile()
{
	return FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("Config"), TEXT("EIWikiRoots.txt"));
}

// "<campaign>=<folder>" lines; a test run's -EIWikiRoots win.
TMap<FString, FString> KnownRoots()
{
	TMap<FString, FString> Out;
	TArray<FString> Lines;
	FFileHelper::LoadFileToStringArray(Lines, *RootsFile());
	FString Given;
	if (FParse::Value(FCommandLine::Get(), TEXT("EIWikiRoots="), Given))
	{
		Given.ParseIntoArray(Lines, TEXT(";"), true);
	}
	for (const FString& Line : Lines)
	{
		FString Campaign, Folder;
		if (Line.Split(TEXT("="), &Campaign, &Folder))
		{
			Out.Add(Campaign.TrimStartAndEnd(), Folder.TrimStartAndEnd());
		}
	}
	return Out;
}
}

const TArray<FString>& EIWikiCampaign::Campaigns()
{
	static const TArray<FString> Rows{TEXT("cursed_lands"), TEXT("lost_in_astral")};
	return Rows;
}

const ei::GameData& EIWikiCampaign::Source(UEIGameDataSubsystem& Data)
{
	if (!GWikiCampaign.Selected.IsEmpty() && GWikiCampaign.Selected != Data.CampaignId())
	{
		if (const std::shared_ptr<ei::GameData> Other = GWikiCampaign.Open.find(TCHAR_TO_UTF8(*GWikiCampaign.Selected)))
		{
			return *Other;
		}
	}
	return Data.Game();
}

FString EIWikiCampaign::Selected(UEIGameDataSubsystem& Data)
{
	return GWikiCampaign.Selected.IsEmpty() ? Data.CampaignId() : GWikiCampaign.Selected;
}

bool EIWikiCampaign::Available(UEIGameDataSubsystem& Data, const FString& Campaign)
{
	return Campaign == Data.CampaignId() || KnownRoots().Contains(Campaign);
}

bool EIWikiCampaign::Select(UEIGameDataSubsystem& Data, const FString& Campaign, FString* Error)
{
	if (Campaign == Data.CampaignId())
	{
		GWikiCampaign.Selected.Reset();
		return true;
	}
	const auto Refuse = [Error](const TCHAR* Text)
	{
		if (Error)
		{
			*Error = EIWikiBrowseText::T(Text);
		}
		return false;
	};
	const TMap<FString, FString> Roots = KnownRoots();
	const FString* Root = Roots.Find(Campaign);
	if (!Root)
	{
		return Refuse(TEXT("Install this campaign through Game files to browse its wiki."));
	}
	// The copy opened from the campaign's current folder, or that folder opened now (AUD-c8aa3f1).
	bool bUnreadable = false;
	const auto Opened = GWikiCampaign.Open.get(TCHAR_TO_UTF8(*Campaign), TCHAR_TO_UTF8(**Root), [&Data, &Campaign, &bUnreadable](const std::string& Folder)
	{
		auto Other = std::make_shared<ei::GameData>();
		std::string Why;
		// Browsing another campaign's wiki keeps the open game's ai.reg tuning (AUD-8046d1d).
		const ei::play::Tuning Kept = ei::play::tuning();
		const bool bOpened = Other->open(Folder, &Why);
		ei::play::setTuning(Kept);
		if (!bOpened || !Other->texts || !Other->db
			|| FString(UTF8_TO_TCHAR(EIWikiReference::Campaign(*Other).c_str())) != Campaign)
		{
			return std::shared_ptr<ei::GameData>();
		}
		Other->remakeText = Data.Game().remakeText;
		// The campaign's own profile packages, as its game would mount them (AUD-2267e38).
		if (!EIMods::MountCopy(Campaign, *Other))
		{
			bUnreadable = true;
			return std::shared_ptr<ei::GameData>();
		}
		return Other;
	});
	if (!Opened)
	{
		return Refuse(bUnreadable ? TEXT("The installed campaign data could not be read.") : TEXT("Install this campaign through Game files to browse its wiki."));
	}
	GWikiCampaign.Selected = Campaign;
	return true;
}

void EIWikiCampaign::Reset()
{
	GWikiCampaign.Selected.Reset();
	GWikiCampaign.Open.clear();
}

void EIWikiCampaign::Remember(const FString& Campaign, const FString& Root)
{
	// Another installation of this campaign: a copy from its old folder is not browsed again (AUD-c8aa3f1).
	if (GWikiCampaign.Open.remember(TCHAR_TO_UTF8(*Campaign), TCHAR_TO_UTF8(*Root)) && GWikiCampaign.Selected == Campaign)
	{
		GWikiCampaign.Selected.Reset();
	}
	TMap<FString, FString> Roots;
	TArray<FString> Lines;
	FFileHelper::LoadFileToStringArray(Lines, *RootsFile());
	for (const FString& Line : Lines)
	{
		FString Name, Folder;
		if (Line.Split(TEXT("="), &Name, &Folder))
		{
			Roots.Add(Name, Folder);
		}
	}
	if (const FString* Known = Roots.Find(Campaign); Known && *Known == Root)
	{
		return;
	}
	Roots.Add(Campaign, Root);
	Lines.Reset();
	for (const TPair<FString, FString>& Row : Roots)
	{
		Lines.Add(Row.Key + TEXT("=") + Row.Value);
	}
	FFileHelper::SaveStringArrayToFile(Lines, *RootsFile(), FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
}

FString EIWikiCampaign::Asset(UEIGameDataSubsystem& Data, const FString& Name)
{
	const bool bOther = Data.IsOpen() && Selected(Data) != Data.CampaignId();
	return bOther && !Name.IsEmpty() ? UEIGameDataSubsystem::WikiAssetPrefix + Name : Name;
}
