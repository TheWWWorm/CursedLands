#include "EIUnitView.h"
#include "EIUnit.h"
#include "EISaveGame.h"
#include "EIGameData.h"
#include "EIArenaText.h"
#include "EIText.h"
#include "EIFormats_campaignprofile.h"

void AEIUnit::SetNameSource(const FString& Shown,const ei::unitview::Name& Source)
{
    DisplayName=NameAnchor=Shown;
    NameSource=Source;
}
ei::unitview::Name AEIUnit::ReadNameSource() const
{
    if(DisplayName!=NameAnchor)return {ei::unitview::NameKind::Literal,TCHAR_TO_UTF8(*DisplayName)};
    return NameSource;
}
namespace EIUnitView
{
namespace {
bool CampaignHeroTitle(const UObject* Context, ei::campaignprofile::HeroTitle& Title)
{
    auto Data=UEIGameDataSubsystem::Get(Context);
    if(!Data || !Data->IsOpen())return false;
    const std::string Id=TCHAR_TO_UTF8(*Data->CampaignId());
    const bool Astral=ei::campaignprofile::matches(Id,ei::campaignprofile::Id::Astral);
    if(!Astral && !ei::campaignprofile::matches(Id,ei::campaignprofile::Id::Original))return false;
    FString Text=UTF8_TO_TCHAR(Data->Game().text("pers Hero").c_str());Text.TrimStartAndEndInline();
    Title=ei::campaignprofile::heroTitle(Astral?ei::campaignprofile::Id::Astral:ei::campaignprofile::Id::Original,
        TCHAR_TO_UTF8(*Text),TCHAR_TO_UTF8(*Data->UnitTitle(TEXT("Human Hero"))),
        TCHAR_TO_UTF8(*EIText::T(TEXT("Kir"))),"Zak");
    return true;
}
}
FString CampaignHeroName(const UObject* Context)
{
    ei::campaignprofile::HeroTitle Title;
    return CampaignHeroTitle(Context,Title)?FString(UTF8_TO_TCHAR(Title.shown.c_str())):FString();
}
bool SetCampaignHeroName(AEIUnit& Unit,const UObject* Context)
{
    ei::campaignprofile::HeroTitle Title;if(!CampaignHeroTitle(Context,Title))return false;
    Unit.SetNameSource(UTF8_TO_TCHAR(Title.shown.c_str()),Title.source);return true;
}
bool SetCampaignHeroName(FEISavedUnit& Record,const UObject* Context)
{
    // Explicit saved/custom names always win; no translated-name guessing.
    if(Record.bHasNameSource || !Record.DisplayName.IsEmpty())return false;
    ei::campaignprofile::HeroTitle Title;if(!CampaignHeroTitle(Context,Title))return false;
    SetSavedName(Record,UTF8_TO_TCHAR(Title.shown.c_str()),Title.source);return true;
}
ei::unitview::Name SavedName(const FEISavedUnit& Record)
{
    if(Record.bHasNameSource && Record.NameSourceKind<=uint8(ei::unitview::NameKind::Literal))
        return {ei::unitview::NameKind(Record.NameSourceKind),TCHAR_TO_UTF8(*Record.NameSourceValue)};
    if(Record.DisplayName.IsEmpty())return {ei::unitview::NameKind::PrototypeTitle,TCHAR_TO_UTF8(*Record.Prototype)};
    return {ei::unitview::NameKind::Literal,TCHAR_TO_UTF8(*Record.DisplayName)};
}
void SetSavedName(FEISavedUnit& Record,const FString& Shown,const ei::unitview::Name& Name)
{
    Record.DisplayName=Shown;Record.bHasNameSource=true;
    Record.NameSourceKind=uint8(Name.kind);Record.NameSourceValue=UTF8_TO_TCHAR(Name.value.c_str());
}
void RestoreName(AEIUnit& Unit,const FEISavedUnit& Record)
{
    if(Record.bHasNameSource || !Record.DisplayName.IsEmpty())Unit.SetNameSource(Record.DisplayName,SavedName(Record));
}
// GH-364. Keep the script and save names intact. Both seats qualify the story actor in their own language.
FString StoryLabel(FString Name, int32 Skin)
{
    if (Skin == ei::gear::PlainSkin) Name += TEXT(" (") + EIText::T(TEXT("NPC")) + TEXT(")");
    return Name;
}
FString LocalizedName(const AEIUnit& Unit)
{
    return StoryLabel(Unit.DisplayName, Unit.SpawnRecord.Skin);
}
FString LocalizedName(const ei::unitview::Record& View,const UObject* Context)
{
    const auto Data=UEIGameDataSubsystem::Get(Context);
    const std::string Unknown=TCHAR_TO_UTF8(*EIArenaText::T(TEXT("Creature")));
    const auto Text=[Data](const std::string& Key){
        if(!Data || !Data->IsOpen())return std::string();
        // CampaignState.hero_name strips edges of the entire pers Hero entry.
        if(Key=="pers Hero"){FString Value=UTF8_TO_TCHAR(Data->Game().text(Key).c_str());Value.TrimStartAndEndInline();return std::string(TCHAR_TO_UTF8(*Value));}
        return std::string(TCHAR_TO_UTF8(*Data->TextLine(UTF8_TO_TCHAR(Key.c_str()))));
    };
    const auto Prototype=[Data](const std::string& Key){return Data && Data->IsOpen()?std::string(TCHAR_TO_UTF8(*Data->UnitTitle(UTF8_TO_TCHAR(Key.c_str())))):std::string();};
    return StoryLabel(UTF8_TO_TCHAR(ei::unitview::localizedName(View,Text,Prototype,Unknown).c_str()), View.appearance.skin);
}
}
