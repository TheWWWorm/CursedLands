#include "EIModPanel.h"
#include "EIFormats_rule_profiles.h"

#include "EIFormats_campaignprofile.h"
#include "EIGameData.h"
#include "EIOptions.h"
#include "EIRulesProfiles.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "EIRulesProfilesPanel.h"
#include "EIStoneButton.h"
#include "EIText.h"
#include "EIUIFont.h"
#include "Framework/Application/SlateApplication.h"
#include "Styling/CoreStyle.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SComboBox.h"
#include "Widgets/Input/SSpinBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SWrapBox.h"
#include "Widgets/Notifications/SProgressBar.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Text/STextBlock.h"

namespace
{
namespace ModPanelNs = ei::modstore;
const FLinearColor ModPanelGold(FColor(0xe4, 0xd7, 0xa7));
const FLinearColor ModPanelMuted(.72f, .72f, .68f);
FString ModPanelHumanSize(uint64 Bytes)
{
	// String.humanize_size: MiB / GiB, three digits cut (not rounded): 2.00 GiB, 272.6 MiB.
	const double Mb = double(Bytes) / 1048576.0;
	const bool bGib = Mb >= 1024.0;
	const double Value = bGib ? Mb / 1024.0 : Mb;
	const int32 Digits = Value < 100.0 ? 2 : Value < 1000.0 ? 1 : 0;
	const double Scale = FMath::Pow(10.0, double(Digits));
	return FString::Printf(TEXT("%.*f %s"), Digits, FMath::FloorToDouble(Value * Scale) / Scale, bGib ? TEXT("GiB") : TEXT("MiB"));
}
// CampaignChoices.title.
FString ModPanelCampaign()
{
	const UWorld* World = GEngine && GEngine->GameViewport ? GEngine->GameViewport->GetWorld() : nullptr;
	const UEIGameDataSubsystem* Data = World ? UEIGameDataSubsystem::Get(World) : nullptr;
	const bool bAstral = Data && Data->CampaignId() == UTF8_TO_TCHAR(std::string(ei::campaignprofile::name(ei::campaignprofile::Id::Astral)).c_str());
	return EIText::T(bAstral ? TEXT("Expansion — Lost in Astral") : TEXT("Main game — Evil Islands"));
}
FString ModPanelFill(FString Text, std::initializer_list<FString> Args)
{
	for (const FString& Arg : Args)
	{
		const int32 At = Text.Find(TEXT("%s"), ESearchCase::CaseSensitive);
		if (At == INDEX_NONE) break;
		Text = Text.Left(At) + Arg + Text.Mid(At + 2);
	}
	return Text;
}
}

namespace
{
UWorld* ModPanelGameWorld()
{
	if (!GEngine) return nullptr;
	for (const FWorldContext& Context : GEngine->GetWorldContexts())
	{
		if (Context.WorldType == EWorldType::Game || Context.WorldType == EWorldType::PIE) return Context.World();
	}
	return nullptr;
}
}

void SEIModPanel::Construct(const FArguments&, float Scale, bool bInGameIn)
{
	Register();
	K = Scale;
	bInGame = bInGameIn;
	// SettingsDialog: a 22-unit serif at the dialog's scale.
	FontSize = FMath::Max(12, FMath::RoundToInt(22 * Scale));
	for (const std::string& Key : EIMods::Settings().of(EIMods::ToUtf8(EIRulesProfiles::SelectedId())).packages) Draft.Add(EIMods::ToF(Key));
	// The values in force: in play a loaded save's or this run's own, not the profile file's (AUD-1d1ed6d).
	DraftValues = EIMods::EffectiveValues();
	const auto Font = EIUIFont::Info(FontSize);
	auto Tabs = SNew(SWrapBox).UseAllottedSize(true);
	const auto Tab = [this, &Tabs, Font](const FString& Id, const FString& Label)
	{
		Tabs->AddSlot().Padding(4 * K, 1.5f * K)
		[
			EIStone::Button(Label, FName(TEXT("mod.tab.") + Id), K, FSimpleDelegate::CreateLambda([this, Id] { ShowPage(Id); }), true,
				TAttribute<bool>::CreateLambda([this, Id] { return Page == Id; }))
		];
	};
	Tab(TEXT("mods"), EIText::T(TEXT("Mods")));
	Tab(TEXT("rules"), EIText::T(TEXT("Game rules")));
	Tab(TEXT("profiles"), EIText::T(TEXT("Profiles")));
	// _show_page: the sandbox page only on a sandbox profile.
	if (EIRulesProfiles::SandboxProfile()) Tab(TEXT("sandbox"), EIText::T(TEXT("Sandbox")));
	// _show_page: only when a mod has options.
	if (!EIMods::ProfileOptions().empty()) Tab(TEXT("options"), EIText::T(TEXT("Mod options")));
	ChildSlot
	[
		SNew(SOverlay)
		+ SOverlay::Slot()[SNew(SEICarvedPanel).Scale(K)]
		+ SOverlay::Slot().Padding(24 * K)
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 16 * K)
			[SNew(STextBlock).Font(EIUIFont::Info(FMath::RoundToInt(32 * K))).ColorAndOpacity(EIUIFont::TextColor).Text(FText::FromString(EIText::T(TEXT("Mods and rules"))))]
			+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 13.5f * K)
			[SNew(STextBlock).Tag(TEXT("mod.summary")).Font(Font).ColorAndOpacity(FLinearColor(FColor(0xa0, 0xa0, 0xa0))).AutoWrapText(true).Text_Lambda([]
			{
				// _show_page: the campaign, whose saves, how many mods.
				const FString Saves = EIRulesProfiles::IsDefaultProfile() ? EIText::T(TEXT("Original saves")) : EIRulesProfiles::SelectedName();
				return FText::FromString(FString::Printf(TEXT("%s · %s · %s: %d"), *ModPanelCampaign(), *Saves, *EIText::T(TEXT("Mods")), int32(EIMods::Current().order.size())));
			})]
			+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 11 * K)[Tabs]
			// _fit_height: the dialog as tall as its page, 660 at most; the page scrolls past that.
			+ SVerticalBox::Slot().AutoHeight().MaxHeight(340 * K)
			[SAssignNew(Scroll, SScrollBox) + SScrollBox::Slot()[SAssignNew(BodyHost, SVerticalBox)]]
			+ SVerticalBox::Slot().AutoHeight().MaxHeight(90 * K).Padding(0, 10 * K, 0, 10 * K)
			[SAssignNew(StatusScroll, SScrollBox) + SScrollBox::Slot()
				[SNew(STextBlock).Tag(TEXT("mod.status")).Font(EIUIFont::Info(FMath::RoundToInt(18 * K))).ColorAndOpacity(EIUIFont::TextColor).AutoWrapText(true).Text_Lambda([this] { return FText::FromString(Status); })]]
			+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Right)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 12 * K, 0)[Button(EIText::T(TEXT("Back")), TEXT("mod.back"), [this] { Close(); })]
				+ SHorizontalBox::Slot().AutoWidth()
				[
					SNew(SBox).Visibility_Lambda([this] { return ApplyShown() ? EVisibility::SelfHitTestInvisible : EVisibility::Collapsed; })
					[
						EIStone::Button(TAttribute<FString>::CreateLambda([this] { return EIText::T(Page == TEXT("mods") ? TEXT("Apply & restart") : TEXT("Apply changes")); }),
							TEXT("mod.apply"), K, FSimpleDelegate::CreateLambda([this] { Apply(); }),
							TAttribute<bool>::CreateLambda([this] { return ApplyEnabled(); }))
					]
				]
			]
		]
	];
	ShowPage(bInGame ? TEXT("rules") : TEXT("mods"));
	if (!EIMods::StartupError().IsEmpty()) Status = EIMods::StartupError();
}

bool SEIModPanel::ApplyShown() const
{
	return !(Page == TEXT("profiles") || (bInGame && (Page == TEXT("mods") || Page == TEXT("rules"))));
}

bool SEIModPanel::ApplyEnabled() const
{
	if (Page == TEXT("options")) return !DraftValues.empty();
	if (Packages.Busy()) return false;
	TArray<FString> Now;
	for (const std::string& Key : EIMods::Settings().of(EIMods::ToUtf8(EIRulesProfiles::SelectedId())).packages) Now.Add(EIMods::ToF(Key));
	TArray<FString> A = Draft, B = Now;
	A.Sort();
	B.Sort();
	return A != B;
}

TSharedRef<SWidget> SEIModPanel::Button(const FString& Label, FName ButtonTag, TFunction<void()> Action, TAttribute<bool> Enabled)
{
	return EIStone::Button(Label, ButtonTag, K, FSimpleDelegate::CreateLambda([Action = MoveTemp(Action)] { Action(); }), Enabled);
}

TSharedRef<SWidget> SEIModPanel::Line(const FString& Text, bool bMuted)
{
	return SNew(STextBlock).Font(EIUIFont::Info(FontSize)).AutoWrapText(true).Text(FText::FromString(Text))
		.ColorAndOpacity(bMuted ? FSlateColor(FLinearColor(FColor(0xa0, 0xa0, 0xa0))) : FSlateColor(EIUIFont::TextColor));
}

void SEIModPanel::Close()
{
	if (OnClose) OnClose();
}

void SEIModPanel::ShowPage(const FString& Name)
{
	Page = Name;
	BodyHost->ClearChildren();
	const TSharedRef<SVerticalBox> Body = BodyHost.ToSharedRef();
	if (Page == TEXT("options")) BuildOptions(Body);
	else if (Page == TEXT("profiles") || Page == TEXT("rules") || Page == TEXT("sandbox")) BuildProfiles(Body);
	else BuildMods(Body);
	if (Scroll) Scroll->ScrollToStart();
}

void SEIModPanel::BuildMods(TSharedRef<SVerticalBox> Body)
{
	const auto Add = [&Body, this](TSharedRef<SWidget> Widget, float Gap = 4.0f) { Body->AddSlot().AutoHeight().Padding(0, Gap * K)[Widget]; };
	if (Packages.Busy())
	{
		const bool bImport = Packages.Importing();
		auto Card = SNew(SVerticalBox);
		Card->AddSlot().AutoHeight().Padding(4 * K)[SNew(STextBlock).Tag(TEXT("mod.package.title")).Font(EIUIFont::Info(FontSize)).AutoWrapText(true).Text_Lambda([this] { return FText::FromString(Packages.Title()); })];
		Card->AddSlot().AutoHeight().Padding(4 * K)[SNew(STextBlock).Tag(bImport ? TEXT("mod.import.status") : TEXT("mod.download.status")).Font(EIUIFont::Info(FontSize)).AutoWrapText(true).Text_Lambda([this] { return FText::FromString(Packages.Status()); })];
		Card->AddSlot().AutoHeight().Padding(4 * K)[SNew(SBox).HeightOverride(24 * K)[SNew(SProgressBar).Percent_Lambda([this] { return Packages.Progress(); })]];
		Card->AddSlot().AutoHeight().Padding(4 * K).HAlign(HAlign_Left)[Button(EIText::T(bImport ? TEXT("Cancel import") : TEXT("Cancel download")), bImport ? TEXT("mod.import.cancel") : TEXT("mod.download.cancel"), [this] { Packages.Cancel(); })];
		Add(SNew(SBorder).Padding(8 * K)[Card]);
	}
	if (bInGame)
	{
		Body->AddSlot().AutoHeight().Padding(0, 0, 0, 12 * K)[Line(EIText::T(TEXT("Return to the main menu to install or enable mods.")), true)];
		return;
	}
	const bool bDefault = EIRulesProfiles::SelectedId() == TEXT("default");
	Body->AddSlot().AutoHeight().Padding(0, 0, 0, 12 * K)[Line(EIText::T(bDefault ? TEXT("Texture, sound and film mods keep your saves. Gameplay mods create a separate game profile, and your existing saves stay unchanged.") : TEXT("Choose mods for this profile, then apply and restart.")), true)];
	const ModPanelNs::Catalog& Installed = EIMods::Store().catalog();
	const std::string Language = EIMods::Language();
	const std::string Campaign = EIMods::ToUtf8(EIMods::MountedCampaign());
	for (const auto& [Key, Package] : Installed)
	{
		const FString KeyF = EIMods::ToF(Key);
		auto Card = SNew(SVerticalBox);
		bool bForCampaign = false;
		if (const ModPanelNs::Json* Campaigns = Package.manifest.get("campaigns"))
			for (const ModPanelNs::Json& C : Campaigns->array) bForCampaign = bForCampaign || C.string == Campaign;
		Card->AddSlot().AutoHeight().Padding(2 * K)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center)
			[SNew(STextBlock).Font(EIUIFont::Info(FontSize + 2)).ColorAndOpacity(ModPanelGold).AutoWrapText(true)
				.Text(FText::FromString(EIMods::ToF(ModPanelNs::text(Package.manifest, "title", Language)) + TEXT("  ") + EIMods::ToF(Package.version)))]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
			[
				SNew(SCheckBox).Tag(FName(TEXT("mod.toggle.") + KeyF)).IsEnabled_Lambda([this, bForCampaign] { return bForCampaign && !Packages.Busy(); })
				.IsChecked_Lambda([this, KeyF] { return Draft.Contains(KeyF) ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
				.OnCheckStateChanged_Lambda([this, KeyF](ECheckBoxState State)
				{
					if (State == ECheckBoxState::Checked) Draft.AddUnique(KeyF);
					else Draft.Remove(KeyF);
				})
				[SNew(SBox).MinDesiredWidth(90 * K)[SNew(STextBlock).Font(EIUIFont::Info(FontSize)).Text_Lambda([this, KeyF] { return FText::FromString(EIText::T(Draft.Contains(KeyF) ? TEXT("On") : TEXT("Off"))); })]]
			]
		];
		const FString Description = EIMods::ToF(ModPanelNs::text(Package.manifest, "description", Language));
		if (!Description.IsEmpty()) Card->AddSlot().AutoHeight().Padding(2 * K)[Line(Description)];
		if (!bForCampaign) Card->AddSlot().AutoHeight().Padding(2 * K)[Line(EIText::T(TEXT("This mod is for a different campaign.")), true)];
		for (const char* Relation : {"requires", "conflicts"})
		{
			const ModPanelNs::Json* Ids = Package.manifest.get(Relation);
			if (!Ids) continue;
			TArray<FString> Titles;
			const bool bRequires = std::string(Relation) == "requires";
			for (const ModPanelNs::Json& Id : Ids->array)
			{
				bool bFound = false;
				for (const auto& [OtherKey, Other] : Installed)
				{
					if (Other.id == Id.string)
					{
						Titles.Add(EIMods::ToF(ModPanelNs::text(Other.manifest, "title", Language)));
						bFound = true;
						break;
					}
				}
				if (!bFound && bRequires) Titles.Add(EIMods::ToF(Id.string));
			}
			if (!Titles.IsEmpty())
				Card->AddSlot().AutoHeight().Padding(2 * K)[Line(EIText::T(bRequires ? TEXT("Requires: %s") : TEXT("Cannot use together with: %s")).Replace(TEXT("%s"), *FString::Join(Titles, TEXT(", "))), true)];
		}
		// Godot leaves removal to the file manager; here a package off in every profile can go.
		Card->AddSlot().AutoHeight().Padding(2 * K).HAlign(HAlign_Left)
		[
			Button(EIText::T(TEXT("Remove package")), FName(TEXT("mod.remove.") + KeyF), [this, KeyF]
			{
				for (const auto& [Id, Mods] : EIMods::Settings().data().profiles)
				{
					if (std::find(Mods.packages.begin(), Mods.packages.end(), EIMods::ToUtf8(KeyF)) != Mods.packages.end())
					{
						Status = EIText::T(TEXT("Turn this mod off in every profile before removing it."));
						return;
					}
				}
				const ModPanelNs::Msg Problem = EIMods::Store().remove(EIMods::ToUtf8(KeyF));
				Draft.Remove(KeyF);
				Status = Problem ? EIMods::Text(Problem) : EIText::T(TEXT("Package removed."));
				ShowPage(TEXT("mods"));
			}, TAttribute<bool>::CreateLambda([this] { return !Packages.Busy(); }))
		];
		Add(SNew(SBorder).Padding(8 * K)[Card]);
	}
	for (const ModPanelNs::CatalogEntry& Item : EIMods::CatalogEntries())
	{
		if (Installed.count(Item.key())) continue;
		const FString Id = EIMods::ToF(Item.id);
		auto Card = SNew(SVerticalBox);
		Card->AddSlot().AutoHeight().Padding(2 * K, 2 * K, 2 * K, 8 * K)[SNew(STextBlock).Font(EIUIFont::Info(FontSize)).ColorAndOpacity(ModPanelGold).AutoWrapText(true).Text(FText::FromString(EIText::T(*EIMods::ToF(Item.title)) + TEXT("  ") + EIMods::ToF(Item.version)))];
		Card->AddSlot().AutoHeight().Padding(2 * K)[Line(EIText::T(*EIMods::ToF(Item.description)), true)];
		const ModPanelNs::Msg Problem = ModPanelNs::unavailable(Item, Campaign, EIMods::HttpAvailable());
		const FString Source = EIMods::ToF(Item.source);
		auto Actions = SNew(SWrapBox).UseAllottedSize(true);
		Actions->AddSlot().Padding(3 * K)
		[
			Button(EIText::T(TEXT("Download & install")), FName(TEXT("mod.download.") + Id), [this, Id] { StartDownload(Id); },
				TAttribute<bool>::CreateLambda([this, bBlocked = bool(Problem)] { return !Packages.Busy() && !bBlocked; }))
		];
		if (!Source.IsEmpty())
			Actions->AddSlot().Padding(3 * K)[Button(EIText::T(TEXT("Source page")), FName(TEXT("mod.source.") + Id), [Source] { FPlatformProcess::LaunchURL(*Source, nullptr, nullptr); })];
		Card->AddSlot().AutoHeight().Padding(2 * K, 14 * K, 2 * K, 0)[Actions];
		if (Problem) Card->AddSlot().AutoHeight().Padding(2 * K)[Line(EIMods::Text(Problem), true)];
		Card->AddSlot().AutoHeight().Padding(2 * K)[Line(ModPanelFill(EIText::T(TEXT("By %s · Download %s · Allow %s free space")),
			{EIMods::ToF(Item.author), ModPanelHumanSize(Item.bytes), ModPanelHumanSize(Item.space ? Item.space : Item.bytes * 3)}), true)];
		// The addresses this button contacts, plainly: nothing is fetched until it is pressed.
		Add(SNew(SBorder).Padding(13.5f * K, 8 * K)[Card]);
	}
	auto Actions = SNew(SWrapBox).UseAllottedSize(true);
	Actions->AddSlot().Padding(3 * K)[Button(EIText::T(TEXT("Import mod package…")), TEXT("mod.import"), [this] { ImportPackage(); },
		TAttribute<bool>::CreateLambda([this] { return !Packages.Busy(); }))];
	Actions->AddSlot().Padding(3 * K)[Button(EIText::T(TEXT("Open mods folder")), TEXT("mod.folder"), []
	{
		IFileManager::Get().MakeDirectory(*EIMods::RootFolder(), true);
		FPlatformProcess::ExploreFolder(*EIMods::RootFolder());
	})];
	Add(Actions, 15.0f);
	for (const ModPanelNs::Msg& Problem : EIMods::Store().errors()) Add(Line(EIMods::Text(Problem)));
	// _copy_page: a save from the original profile; the original is kept.
	if (!bDefault)
	{
		Slots.Reset();
		for (const FString& Slot : EIMods::DefaultSaveSlots()) Slots.Add(MakeShared<FString>(Slot));
		if (!Slots.IsEmpty())
		{
			SelectedSlot = Slots[0];
			Add(Line(EIText::T(TEXT("Copy a save from the original profile. The original is kept."))));
			const auto Font = EIUIFont::Info(FontSize);
			Add(SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().FillWidth(1.0f).Padding(3 * K)
				[
					SNew(SComboBox<TSharedPtr<FString>>).OptionsSource(&Slots)
					.OnGenerateWidget_Lambda([Font](TSharedPtr<FString> V) { return SNew(STextBlock).Font(Font).Text(FText::FromString(*V)); })
					.OnSelectionChanged_Lambda([this](TSharedPtr<FString> V, ESelectInfo::Type) { if (V) SelectedSlot = V; })
					[SNew(STextBlock).Font(Font).Text_Lambda([this] { return FText::FromString(SelectedSlot ? *SelectedSlot : FString()); })]
				]
				+ SHorizontalBox::Slot().AutoWidth().Padding(3 * K)
				[Button(EIText::T(TEXT("Copy selected save")), TEXT("mod.copysave"), [this] { if (SelectedSlot) Status = EIMods::CopyDefaultSave(*SelectedSlot); })]);
		}
	}
}

void SEIModPanel::BuildOptions(TSharedRef<SVerticalBox> Body)
{
	const std::vector<ModPanelNs::OptionDef> Definitions = EIMods::ProfileOptions();
	if (Definitions.empty())
	{
		Body->AddSlot().AutoHeight().Padding(6 * K)[Line(EIText::T(TEXT("No enabled mods provide configurable options.")))];
		return;
	}
	for (const ModPanelNs::OptionDef& Def : Definitions)
	{
		const std::string Key = Def.key;
		const double Default = Def.def;
		auto Card = SNew(SVerticalBox);
		Card->AddSlot().AutoHeight().Padding(2 * K)[SNew(STextBlock).Font(EIUIFont::Info(FontSize + 2)).ColorAndOpacity(ModPanelGold).AutoWrapText(true)
			.Text(FText::FromString(EIMods::ToF(Def.title) + TEXT(" · ") + EIMods::ToF(Def.label)))];
		if (!Def.help.empty()) Card->AddSlot().AutoHeight().Padding(2 * K)[Line(EIMods::ToF(Def.help))];
		Card->AddSlot().AutoHeight().Padding(2 * K)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(1.0f).Padding(0, 0, 8 * K, 0)
			[
				SNew(SSpinBox<float>).Tag(FName(TEXT("mod.option.") + EIMods::ToF(Key))).Font(EIUIFont::Info(FontSize))
				.MinValue(float(Def.min)).MaxValue(float(Def.max)).MinSliderValue(float(Def.min)).MaxSliderValue(float(Def.max)).Delta(float(Def.step))
				.Value_Lambda([this, Key] { const auto It = DraftValues.find(Key); return It == DraftValues.end() ? 0.0f : float(It->second); })
				.OnValueChanged_Lambda([this, Key](float Value) { DraftValues[Key] = Value; })
				.OnValueCommitted_Lambda([this, Key](float Value, ETextCommit::Type) { DraftValues[Key] = Value; })
			]
			+ SHorizontalBox::Slot().AutoWidth()
			[Button(EIText::T(TEXT("Reset to %s")).Replace(TEXT("%s"), *FString::SanitizeFloat(Default)), FName(TEXT("mod.reset.") + EIMods::ToF(Key)), [this, Key, Default] { DraftValues[Key] = Default; })]
		];
		Body->AddSlot().AutoHeight().Padding(6 * K, 4 * K)[SNew(SBorder).Padding(8 * K)[Card]];
	}
}

void SEIModPanel::BuildProfiles(TSharedRef<SVerticalBox> Body)
{
	if (Packages.Busy() && Page == TEXT("profiles"))
	{
		Body->AddSlot().AutoHeight().Padding(6 * K)[Line(EIText::T(TEXT("Finish or cancel the installation before changing profiles.")))];
		return;
	}
	if (bInGame && Page == TEXT("profiles"))
	{
		Body->AddSlot().AutoHeight().Padding(6 * K)[Line(EIText::T(TEXT("Return to the main menu to change profiles or installed packages. Game rules and mod options remain available here.")))];
		return;
	}
	if (bInGame && Page == TEXT("rules"))
	{
		// The running game's rules (EIRulesProfiles::Capture), each changed where ChangeAllowed lets it.
		ei::ruleprofiles::Snapshot Running;
		const bool bRunning = ei::ruleprofiles::decode(EIMods::ToUtf8(EIRulesProfiles::Capture()), Running);
		UWorld* World = ModPanelGameWorld();
		TWeakObjectPtr<UWorld> WeakWorld(World);
		TSharedRef<SEIRulesProfilesPanel> Panel = SNew(SEIRulesProfilesPanel, bRunning ? Running.rules : EIRulesProfiles::PreferenceRules(), K, 2)
			.LockReason([WeakWorld, bRunning](const std::string& Key)
			{
				return bRunning && EIRulesProfiles::ChangeAllowed(Key.c_str(), WeakWorld.Get()) ? FString() : EIText::T(TEXT("Change this rule at the permitted place and time."));
			});
		Panel->OnClose = [this] { Close(); };
		Panel->OnApply = [this, WeakWorld](const EIRulesProfiles::Rules& Draft2)
		{
			Status = EIRulesProfiles::ApplyRules(Draft2, WeakWorld.Get()) ? EIText::T(TEXT("Settings applied.")) : EIText::T(TEXT("Change this rule at the permitted place and time."));
		};
		Body->AddSlot().AutoHeight().Padding(6 * K)[Panel];
		return;
	}
	if (Page == TEXT("profiles")) Body->AddSlot().AutoHeight().Padding(6 * K)[Line(EIText::T(TEXT("Profiles have separate saves and enabled mods. Switching profiles restarts the game.")))];
	// Every profile's rules are the player's settings (Q-4).
	const EIRulesProfiles::Rules Rules = EIRulesProfiles::PreferenceRules();
	TSharedRef<SEIRulesProfilesPanel> Panel = SNew(SEIRulesProfilesPanel, Rules, K, Page == TEXT("rules") ? 2 : Page == TEXT("sandbox") ? 3 : 1);
	Panel->OnClose = [this] { ShowPage(TEXT("mods")); };
	Panel->OnApply = [this](const EIRulesProfiles::Rules& Draft2)
	{
		// The rules are the player's options on every profile (AUD-23467e4; Q-4).
		ei::options::Values Values = EIOptions::Values();
		for (const auto& [Key, Value] : Draft2) Values[Key] = Value;
		Status = EIOptions::Commit(Values) ? EIText::T(TEXT("Settings applied.")) : EIOptions::CommitError();
	};
	Body->AddSlot().AutoHeight().Padding(6 * K)[Panel];
}

void SEIModPanel::Apply()
{
	FString Error;
	if (Page == TEXT("options"))
	{
		// In play the run takes the edit (at camp); from the menu the profile does.
		const bool bApplied = EIRulesProfiles::Running() ? EIMods::ApplyRunValues(DraftValues, ModPanelGameWorld(), Error) : EIMods::ApplyValues(DraftValues, Error);
		Status = bApplied ? EIText::T(TEXT("Settings applied.")) : Error;
		return;
	}
	if (Packages.Busy()) return;
	if (!EIMods::ApplyPackages(Draft, Error))
	{
		Status = Error;
		return;
	}
	EIMods::Restart();
}

void SEIModPanel::ImportPackage()
{
	TArray<FString> Files = EIMods::PickFiles(EIText::T(TEXT("Cursed Lands mods")), TEXT("*.eimod;*.zip"), true);
	if (Files.IsEmpty()) return;
	Status = Packages.StartImport(MoveTemp(Files));
	ShowPage(TEXT("mods"));
}

void SEIModPanel::StartDownload(const FString& Id)
{
	Status = Packages.StartDownload(Id);
	ShowPage(TEXT("mods"));
}

FReply SEIModPanel::OnKeyDown(const FGeometry&, const FKeyEvent& Event)
{
	if (Event.GetKey() == EKeys::Escape)
	{
		Close();
		return FReply::Handled();
	}
	return FReply::Unhandled();
}

void SEIModPanel::Tick(const FGeometry& Geometry, const double Time, const float Delta)
{
	SCompoundWidget::Tick(Geometry, Time, Delta);
	if (!bInGame || Page == TEXT("mods"))
	{
		FString Result = Packages.TakeResult();
		if (!Result.IsEmpty())
		{
			if (Page == TEXT("mods") || Page == TEXT("profiles")) ShowPage(Page);
			Status = MoveTemp(Result);
			StatusScroll->ScrollToStart();
		}
	}
}

bool SEIModPanel::PadPress(const FString& Action, bool bDown)
{
	if (Action == TEXT("cancel") || Action == TEXT("menu"))
	{
		if (bDown) Close();
		return true;
	}
	if (Action == TEXT("pause"))
	{
		if (bDown && ApplyShown() && ApplyEnabled()) Apply();  // PAR-53ffd64: the button's own rule (mod_panel.gd)
		return true;
	}
	return false;
}
