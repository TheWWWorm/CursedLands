#if WITH_DEV_AUTOMATION_TESTS
#include "EIWikiConstructor.h"
#include "EIWikiCampaign.h"
#include "EIWikiLibraryJson.h"
#include "EIWikiLibraryText.h"
#include "EIText.h"
#include "EIWikiReference.h"
#include "EISideQuests.h"
#include "EIGameData.h"
#include "EIFormats_wiki.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Widgets/Input/SComboBox.h"

// AUD-7999664: the wiki item constructor listed only base spells, so a saved rune combination could be opened as a
// spell or put in a plan but not chosen as the enchantment of the item being edited. Godot's wiki_camp_constructor.gd
// lists the campaign's valid saved spells with their whole rune list; the port now does the same through
// ei::wiki::constructor::savedSpells. This saves a real recipe of the running campaign (and one of another campaign),
// opens the constructor on a craftable item, picks the recipe from the spell selector and compares the draft.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIWikiConstructorSavedSpellsTest, "CursedLands.Wiki.Constructor.SavedSpells",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::CommandletContext) |
    EAutomationTestFlags::EngineFilter)
bool FEIWikiConstructorSavedSpellsTest::RunTest(const FString& Parameters)
{
    namespace C = ei::wiki::constructor;
    UWorld* World = nullptr;
    if (GEngine)
        for (const FWorldContext& Context : GEngine->GetWorldContexts())
            if (UWorld* W = Context.World(); W && W->GetGameInstance())
            {
                World = W;
                break;
            }
    if (!TestNotNull(TEXT("game world"), World)) return false;
    UEIGameDataSubsystem* Data = World->GetGameInstance()->GetSubsystem<UEIGameDataSubsystem>();
    if (!TestTrue(TEXT("game data open"), Data && Data->IsOpen())) return false;
    const auto Reference = EIWikiReference::Create(EIWikiCampaign::Source(*Data));
    if (!TestTrue(TEXT("wiki reference"), Reference.View != nullptr)) return false;
    const ei::GameData& Game = *Reference.View;
    const std::string Campaign = EIWikiReference::Campaign(EIWikiCampaign::Source(*Data));
    // As the wiki builds its pages (SEIWiki::Open).
    const ei::wiki::Catalog Pages = ei::wiki::build(Game, EIWikiCampaign::Selected(*Data) == Data->CampaignId()
        ? EISideQuests::All(World) : EISideQuests::ReadAll(EIWikiCampaign::Source(*Data)));

    // A real recipe: a craftable item and a spell that fits it once one rune is added.
    std::string ItemKey, Variant, Code, Rune;
    for (const auto& [Key, Page] : Pages)
    {
        if (Key.rfind("item/", 0) != 0 || !C::craftable(Game, Key)) continue;
        const C::Draft Base = C::open(Game, Key);
        if (Base.mode != C::Mode::Item) continue;
        for (const auto& Spell : C::spells(Pages, Game))
        {
            C::Draft Draft = Base;
            if (C::selectSpell(Game, Draft, Spell.id) != C::Result::Applied) continue;
            for (const auto& Choice : C::runes(Pages, Game, Draft))
            {
                C::Draft With = Draft;
                if (Choice.enabled && C::addRune(Game, With, Choice.id) == C::Result::Applied && C::inspect(Game, With).applicable)
                {
                    ItemKey = Key; Variant = Base.item; Code = Spell.id; Rune = Choice.id;
                    break;
                }
            }
            if (!Rune.empty()) break;
        }
        if (!Rune.empty()) break;
    }
    if (!TestFalse(TEXT("a craftable item and a fitting one-rune spell"), Rune.empty())) return false;
    const std::string Magic = Code + "{" + Rune + "}";
    AddInfo(FString::Printf(TEXT("item %hs (%hs), recipe %hs"), ItemKey.c_str(), Variant.c_str(), Magic.c_str()));

    auto Recipe = [&](const std::string& InCampaign)
    {
        ei::wiki::plan::Plan Plan = ei::wiki::plan::blank(InCampaign);
        ei::wiki::plan::Entry Entry;
        Entry.key = "spell/" + Code;
        Entry.spell = Code;
        Entry.runes = {Rune};
        Plan.entries.push_back(Entry);
        return Plan;
    };
    const FString Name = TEXT("AUD-7999664 saved recipe"), Foreign = TEXT("AUD-7999664 other campaign");
    TestTrue(TEXT("the recipe is a valid plan row"), ei::wiki::plan::totals(Game, Pages, Recipe(Campaign)).rows[0].valid);
    const auto Saved = EIWikiLibrary::Save(Name, TEXT("spell"), Recipe(Campaign));
    const auto Other = EIWikiLibrary::Save(Foreign, TEXT("spell"), Recipe(Campaign == "lost_in_astral" ? "cursed_lands" : "lost_in_astral"));
    ON_SCOPE_EXIT
    {
        if (Saved.record) EIWikiLibrary::Remove(UTF8_TO_TCHAR(Saved.record->id.c_str()));
        if (Other.record) EIWikiLibrary::Remove(UTF8_TO_TCHAR(Other.record->id.c_str()));
    };
    if (!TestTrue(TEXT("both recipes saved"), Saved.record.has_value() && Other.record.has_value())) return false;

    TSharedRef<SEIWikiConstructor> Constructor = SNew(SEIWikiConstructor);
    ON_SCOPE_EXIT { Constructor->ReleaseControls(); };
    if (!TestTrue(TEXT("the item constructor opens"), Constructor->Setup(World, Pages, UTF8_TO_TCHAR(ItemKey.c_str()), UTF8_TO_TCHAR(Variant.c_str())))) return false;
    int32 Index = INDEX_NONE, Foreigners = 0;
    for (int32 At = 0; At < Constructor->SpellChoices.Num(); ++At)
    {
        const auto& Choice = Constructor->SpellChoices[At];
        if (Choice->Title.EndsWith(Name)) Index = At;
        Foreigners += Choice->Title.EndsWith(Foreign);
    }
    // Before: only "No enchantment" and the base spells were listed.
    if (!TestTrue(TEXT("the saved recipe is in the spell selector"), Index != INDEX_NONE)) return false;
    TestEqual(TEXT("its choice carries the whole rune list"), Constructor->SpellChoices[Index]->Id, FString(UTF8_TO_TCHAR(Magic.c_str())));
    TestEqual(TEXT("another campaign's recipe is not offered"), Foreigners, 0);
    TestTrue(TEXT("saved recipes follow No enchantment"), Index >= 1 && Constructor->SpellChoices[0]->Id.IsEmpty());

    Constructor->SpellBox->SetSelectedItem(Constructor->SpellChoices[Index]);
    TestEqual(TEXT("the item draft takes the recipe's spell and runes"), FString(UTF8_TO_TCHAR(Constructor->DraftState().spell.c_str())), FString(UTF8_TO_TCHAR(Magic.c_str())));
    C::Draft Expected = C::open(Game, ItemKey, Variant);
    C::selectSpell(Game, Expected, Code);
    C::addRune(Game, Expected, Rune);
    const auto Want = C::inspect(Game, Expected);
    const auto& Got = Constructor->Values();
    TestTrue(TEXT("it fits the item"), Got.applicable);
    TestEqual(TEXT("the same enchanted item as the rune added by hand"), FString(UTF8_TO_TCHAR(Got.result.c_str())), FString(UTF8_TO_TCHAR(Want.result.c_str())));
    TestEqual(TEXT("the same value"), Got.value, Want.value);
    TestEqual(TEXT("the same construction cost"), Got.construction, Want.construction);
    const auto Shown = Constructor->SpellBox->GetSelectedItem();
    TestTrue(TEXT("the selector keeps showing the saved recipe"), Shown.IsValid() && Shown->Title.EndsWith(Name));

    // PAR-8f3f23f: the recipe's label "Saved creations" read the planner's table, which has no such row, so it stayed
    // English under RU / DE. It is the library's row (RemakeText's), translated.
    const FString WasLanguage = EIText::Language();
    ON_SCOPE_EXIT { EIText::SetLanguage(WasLanguage); };
    for (const TCHAR* Lang : {TEXT("ru"), TEXT("de")})
    {
        EIText::SetLanguage(Lang);
        TSharedRef<SEIWikiConstructor> Local = SNew(SEIWikiConstructor);
        ON_SCOPE_EXIT { Local->ReleaseControls(); };
        if (!TestTrue(TEXT("the constructor opens in the language"), Local->Setup(World, Pages, UTF8_TO_TCHAR(ItemKey.c_str()), UTF8_TO_TCHAR(Variant.c_str())))) continue;
        bool bFound = false;
        for (const auto& Choice : Local->SpellChoices)
        {
            if (!Choice->Title.EndsWith(Name)) continue;
            bFound = true;
            TestEqual(FString::Printf(TEXT("%s: the saved recipe's label is translated"), Lang), Choice->Title,
                EIWikiLibraryText::T(TEXT("Saved creations")) + TEXT(" \u00B7 ") + Name);
            TestFalse(FString::Printf(TEXT("%s: not left in English (before)"), Lang), Choice->Title.StartsWith(TEXT("Saved creations")));
        }
        TestTrue(FString::Printf(TEXT("%s: the recipe is still listed"), Lang), bFound);
    }
    return true;
}
#endif
