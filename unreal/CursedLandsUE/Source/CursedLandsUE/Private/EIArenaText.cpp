#include "EIArenaText.h"
#include "EIFormats_arena_content.h"
#include "EIFormats_arena_icons.h"
#include "EIText.h"
namespace
{
struct FArenaTranslation { const TCHAR* En; const TCHAR* Ru; const TCHAR* De; };
const FArenaTranslation ArenaTranslations[] = {
#include "EIArenaText.inl"
};
struct FArenaCommanderName { const TCHAR* Id; const TCHAR* En; const TCHAR* Ru; const TCHAR* De; };
const FArenaCommanderName ArenaCommanderNames[] = {
#include "EIArenaNames.inl"
};
}
namespace
{
// Case-sensitive like the Strcmp scan it replaces (FString's own map keys ignore case).
struct FArenaKeyFuncs : BaseKeyFuncs<TPair<FString, int32>, FString, false>
{
	static const FString& GetSetKey(const TPair<FString, int32>& Element) { return Element.Key; }
	static bool Matches(const FString& A, const FString& B) { return A.Equals(B, ESearchCase::CaseSensitive); }
	static uint32 GetKeyHash(const FString& Key) { return FCrc::StrCrc32(*Key); }
};

// Load audit LDP: the Autochess screen asks for about 145 phrases per rebuild, each compared against every entry.
// The first entry for a phrase wins, as the scan's did.
const TMap<FString, int32, FDefaultSetAllocator, FArenaKeyFuncs>& ArenaIndex()
{
	static const TMap<FString, int32, FDefaultSetAllocator, FArenaKeyFuncs> Index = []
	{
		TMap<FString, int32, FDefaultSetAllocator, FArenaKeyFuncs> Out;
		Out.Reserve(UE_ARRAY_COUNT(ArenaTranslations));
		for (int32 I = 0; I < int32(UE_ARRAY_COUNT(ArenaTranslations)); ++I)
		{
			if (!Out.Contains(ArenaTranslations[I].En)) Out.Add(ArenaTranslations[I].En, I);
		}
		return Out;
	}();
	return Index;
}
}

namespace EIArenaText
{
FString T(const TCHAR* Key)
{
	if (!Key) return FString();
	if (const int32* At = ArenaIndex().Find(Key))
	{
		const FString Lang = EIText::Language();
		const FArenaTranslation& E = ArenaTranslations[*At];
		return Lang == TEXT("ru") ? E.Ru : Lang == TEXT("de") ? E.De : E.En;
	}
	return EIText::T(Key);
}
// Authored arena number patterns contain only %d and escaped %%. Avoid
// runtime varargs (and UE5.8's compile-time-only checked Printf interface).
static FString ArenaNumbers(const TCHAR* Key,TConstArrayView<int32> Values)
{
    const FString Pattern=T(Key);FString Out;int32 Value=0;
    for(int32 I=0;I<Pattern.Len();++I){
        if(Pattern[I]==TCHAR('%')&&I+1<Pattern.Len()){
            if(Pattern[I+1]==TCHAR('%')){Out.AppendChar(TCHAR('%'));++I;continue;}
            if(Pattern[I+1]==TCHAR('d')&&Value<Values.Num()){Out+=FString::FromInt(Values[Value++]);++I;continue;}
        }
        Out.AppendChar(Pattern[I]);
    }
    return Out;
}
FString Format(const TCHAR* Key,int32 A){const int32 Values[]{A};return ArenaNumbers(Key,MakeArrayView(Values));}
FString Format(const TCHAR* Key,int32 A,int32 B){const int32 Values[]{A,B};return ArenaNumbers(Key,MakeArrayView(Values));}
FString T(const std::string& Key)
{
    const FString Value=UTF8_TO_TCHAR(Key.c_str());
    if(Value.StartsWith(TEXT("Collect "))&&Value.EndsWith(TEXT(" copies of this form to evolve."))){
        const FString Digits=Value.Mid(8,Value.Len()-8-FString(TEXT(" copies of this form to evolve.")).Len());
        int32 Count=0;if(LexTryParseString(Count,*Digits)&&Count>0&&Count<100)return EIArenaText::Format(TEXT("Collect %d copies of this form to evolve."),Count);
    }
    return T(*Value);
}
bool Has(const TCHAR* Key)
{
	for (const auto& E : ArenaTranslations) if (FCString::Strcmp(Key, E.En) == 0) return E.Ru && *E.Ru && E.De && *E.De;
	return false;
}
int32 Count() { return UE_ARRAY_COUNT(ArenaTranslations); }
FString Commander(const std::string& Id)
{
	const FString Who = FString(UTF8_TO_TCHAR(Id.c_str())).LeftChop(0);
	FString Base, Skin; if (!Who.Split(TEXT(":"), &Base, &Skin)) Base = Who;
	const FString Lang = EIText::Language();
	for (const auto& E : ArenaCommanderNames) if (Base == E.Id) return Lang == TEXT("ru") ? E.Ru : Lang == TEXT("de") ? E.De : E.En;
	return T(TEXT("Creature"));
}

FString Skin(const std::string& Id)
{
    const auto Valid=ei::arena::validCommander(Id);
    return T(Valid=="hero:jun"?TEXT("Joon appearance"):Valid=="lia_hero"?TEXT("Transformed"):
        Valid=="lia_hero:wrapped"?TEXT("Face wrap"):TEXT("Original appearance"));
}
FString ItemHelp(const std::string& Kind)
{
    const auto* R=ei::arena::itemRule(Kind);if(!R)return FString();
    TArray<FString> Lines;Lines.Add(EIArenaText::Format(TEXT("Tier %d"),R->tier));
    auto Add=[&](const char* Key,const TCHAR* Format,double Scale=1){
        if(R->values.count(Key))Lines.Add(EIArenaText::Format(Format,FMath::RoundToInt32(R->get(Key)*Scale)));
    };
    Add("health",TEXT("+%d health."));Add("damage",TEXT("+%d attack damage."));Add("actions",TEXT("+%d action speed."));
    Add("physical_armor",TEXT("+%d physical armor."));Add("elemental_armor",TEXT("+%d fire, acid and lightning armor."));Add("spell",TEXT("+%d spell damage."));
    if(R->effect=="fang")Add("leech",TEXT("Attacks restore %d health."));
    else if(R->effect=="storm"){
        if(R->get("storm_targets")==1)Add("storm_damage",TEXT("Every third hit deals %d lightning damage to another enemy within 4 m."));
        else Lines.Add(EIArenaText::Format(TEXT("Every third hit deals %d lightning damage to %d other enemies within 4 m."),FMath::RoundToInt32(R->get("storm_damage")),FMath::RoundToInt32(R->get("storm_targets"))));
    }
    else if(R->effect=="venom")Add("healing_reduction",TEXT("Attacks reduce healing received by %d%% for 5 s."),100);
    else if(R->effect=="ward")Add("shield",TEXT("Below 35%% health: gain a %d-point shield for 5 s. Once per battle."));
    else if(R->effect=="guardian")Add("shield",TEXT("An ally within 5 m falls below 35%% health: shield it for %d damage for 5 s. Once per battle."));
    else if(R->effect=="echo")Lines.Add(EIArenaText::Format(TEXT("Every %d offensive spells: deal %d extra damage in the spell's element."),FMath::RoundToInt32(R->get("echo_every")),FMath::RoundToInt32(R->get("echo_damage"))));
    else if(R->effect=="thorn")Add("reflect",TEXT("Retaliate for %d damage against melee hits. Once per second."));
    else if(R->effect=="berserker")Add("frenzy",TEXT("+%d action speed. Cannot cast spells."));
    return FString::Join(Lines,TEXT("\n"));
}
FString AllianceHelp(const std::string& Key)
{
    if(Key=="beast")return T(TEXT("Beasts gain 10/20/30% attack damage at 2/4/6 different Beasts."));
    if(Key=="horde")return T(TEXT("Horde members gain 15/30% maximum health at 2/4 different Horde members."));
    if(Key=="warrior")return T(TEXT("Warriors gain 30/60% armor against physical damage at 2/4 different Warriors."));
    if(Key=="hunter")return T(TEXT("An enemy completing a spell is marked for 3 seconds. Hunters prioritize the marked enemy when it is in reach. At 4 Hunters, all allies follow the mark."));
    if(Key=="mage")return T(TEXT("Mages deal 15/30% more spell damage at 2/4 different Mages."));
    if(Key=="spirit")return T(TEXT("The first Spirit death heals the nearest 1/2 wounded allies within 5 m for 12% of the fallen Spirit's maximum health. At 4 Spirits, it also leaves one wisp with 20% health for 6 seconds. Echoes carry no items and cannot trigger death effects."));
    return FString();
}
FString Fill(const TCHAR* Key, std::initializer_list<int32> Values)
{
    return ArenaNumbers(Key, MakeArrayView(Values.begin(), int32(Values.size())));
}
FString AllianceEffect(const std::string& Key, int32 Level)
{
    if (Level <= 0) return T(TEXT("No bonus yet."));
    static const TMap<FString, TArray<const TCHAR*>> Effects = {
        {TEXT("beast"), {TEXT("+10% attack damage"), TEXT("+20% attack damage"), TEXT("+30% attack damage")}},
        {TEXT("horde"), {TEXT("+15% maximum health"), TEXT("+30% maximum health")}},
        {TEXT("warrior"), {TEXT("+30% physical armor"), TEXT("+60% physical armor")}},
        {TEXT("hunter"), {TEXT("Hunters pursue marked casters"), TEXT("All allies pursue marked casters")}},
        {TEXT("mage"), {TEXT("+15% spell damage"), TEXT("+30% spell damage")}},
        {TEXT("spirit"), {TEXT("One spirit aid per battle"), TEXT("Spirit aid and one temporary echo")}}};
    const auto* Row = Effects.Find(UTF8_TO_TCHAR(Key.c_str()));
    return Row && !Row->IsEmpty() ? T((*Row)[FMath::Clamp(Level - 1, 0, Row->Num() - 1)]) : FString();
}
FString Hook(int32 Family)
{
    return Family >= 0 && Family < ei::arena::icons::familyHookCount ? T(std::string(ei::arena::icons::familyHooks[Family])) : FString();
}
FString Boon(const std::string& Kind, bool bDescription)
{
    static const TMap<FString, TPair<const TCHAR*, const TCHAR*>> Rows = {
        {TEXT("merchant"), {TEXT("Quartermaster"), TEXT("Shop refreshes cost 1 gold instead of 2.")}},
        {TEXT("reserve"), {TEXT("Pack train"), TEXT("Three more reserve slots.")}},
        {TEXT("purse"), {TEXT("War chest"), TEXT("8 gold for your company.")}},
        {TEXT("life"), {TEXT("Second wind"), TEXT("Recover one life, up to three.")}},
        {TEXT("scout"), {TEXT("Well connected"), TEXT("Every new shop has a sixth recruit offer.")}},
        {TEXT("companion"), {TEXT("A new ally"), TEXT("A spellcaster joins your reserves.")}},
        {TEXT("experience"), {TEXT("Field experience"), TEXT("Gain 10 experience toward your next company level.")}},
        {TEXT("supplies"), {TEXT("Travel supplies"), TEXT("Gain 6 gold for your next recruits.")}}};
    const auto* Row = Rows.Find(UTF8_TO_TCHAR(Kind.c_str()));
    return Row ? T(bDescription ? Row->Value : Row->Key) : FString();
}
FString BoonArt(const std::string& Kind)
{
    if (Kind == "experience") return TEXT("dcbook");
    if (Kind == "scout") return TEXT("map00");
    if (Kind == "merchant") return TEXT("rangersign00");
    if (Kind == "reserve") return TEXT("thiefsack");
    if (Kind == "purse") return TEXT("sackofgold");
    if (Kind == "supplies") return TEXT("govenorchest00");
    if (Kind == "life") return TEXT("driadidol01");
    return FString();
}
FString ItemRole(const std::string& Kind)
{
    const auto* R = ei::arena::itemRule(Kind);
    if (!R) return FString();
    const std::string& E = R->effect;
    if (E == "fang") return T(TEXT("Life steal"));
    if (E == "storm") return T(TEXT("Chain lightning"));
    if (E == "venom") return T(TEXT("Healing suppression"));
    if (E == "ward") return T(TEXT("Personal shield"));
    if (E == "guardian") return T(TEXT("Ally protection"));
    if (E == "echo") return T(TEXT("Spell echo"));
    if (E == "thorn") return T(TEXT("Melee retaliation"));
    if (E == "berserker") return T(TEXT("Battle frenzy"));
    if (R->values.count("damage")) return T(TEXT("Attack damage"));
    if (R->values.count("spell")) return T(TEXT("Spell damage"));
    if (R->values.count("health")) return T(TEXT("Health bonus"));
    if (R->values.count("actions")) return T(TEXT("Action speed"));
    if (R->values.count("physical_armor")) return T(TEXT("Physical armor"));
    if (R->values.count("elemental_armor")) return T(TEXT("Elemental armor"));
    return FString();
}
FString ItemEffectMarkup(const std::string& Kind)
{
    // ArenaEquipmentReward._effect_text: the translated values in bold.
    FString Text = ItemHelp(Kind);
    int32 Break = INDEX_NONE;
    if (Text.FindChar(TCHAR('\n'), Break)) Text = Text.Mid(Break + 1);
    FString Out;
    for (int32 I = 0; I < Text.Len();)
    {
        if (FChar::IsDigit(Text[I]))
        {
            int32 End = I;
            while (End < Text.Len() && (FChar::IsDigit(Text[End]) || ((Text[End] == TCHAR('.') || Text[End] == TCHAR(',')) && End + 1 < Text.Len() && FChar::IsDigit(Text[End + 1])))) ++End;
            if (End < Text.Len() && Text[End] == TCHAR('%')) ++End;
            Out += TEXT("<b>") + Text.Mid(I, End - I) + TEXT("</>");
            I = End;
            continue;
        }
        Out.AppendChar(Text[I++]);
    }
    return Out;
}
}
