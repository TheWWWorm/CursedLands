#include "../EIFormats_campaignprofile.h"
#include "ei_test.h"

EI_TEST_CASE(testCampaignIdentitySignals,"campaign identity requires installed story signals") {
    using namespace ei;
    using campaignprofile::Id;
    const auto check = [](const std::string& text) { return campaignprofile::detect(daylight::parseCampaign(text)); };
    CHECK(check("") == Id::Original);
    CHECK(check("#zone gz1g gipat game\n#res\nzone1\n#allod jigran\n") == Id::Original);
    CHECK(check("#zone gz1g gipat game\n#res\nzonezero\n") == Id::Original);
    CHECK(check("#zone gz1g gipat game\n#res\nzonezero\n#allod jigran\n") == Id::Astral);
    CHECK(check("// #allod jigran\n#zone gz1g gipat game\n#res\nzonezero\n") == Id::Original);
    CHECK(check("#ZONE GZ1G GIPAT GAME\n#RES\nZONEZERO\n#ALLOD JIGRAN\n") == Id::Astral);
    CHECK(check("#zone gz2g gipat game\n#res\nzonezero\n#allod jigran\n") == Id::Original);
    CHECK(campaignprofile::matches("cursed_lands", Id::Original));
    CHECK(campaignprofile::matches("lost_in_astral", Id::Astral));
    CHECK(!campaignprofile::matches("lost_in_astral", Id::Original));
    CHECK(!campaignprofile::matches("cursed_lands", Id::Astral));
    CHECK(!campaignprofile::matches("", Id::Original));
    CHECK(!campaignprofile::matches("unknown", Id::Original));
    CHECK(!campaignprofile::matches("LOST_IN_ASTRAL", Id::Astral));
    CHECK(campaignprofile::saveSubdirectory(Id::Original).empty());
    CHECK(campaignprofile::saveSubdirectory(Id::Astral) == "lost_in_astral");
}

EI_TEST_CASE(testCampaignStartUsesInstalledLogicalZone,"new campaign follows installed logical first zone") {
    using namespace ei;
    const auto base = daylight::parseCampaign("#zone gz1g gipat game\n#res\nzone1\n");
    const auto astral = daylight::parseCampaign("#zone gz1g gipat game\n#res\nzonezero\n#allod jigran\n");
    const auto b = campaignprofile::newCampaignStart(base), a = campaignprofile::newCampaignStart(astral);
    CHECK(b.valid() && b.zone == "gz1g" && b.map == "zone1" && b.mob == "zone1" && b.entrance == 1);
    CHECK(a.valid() && a.zone == "gz1g" && a.map == "zonezero" && a.mob == "zonezero" && a.entrance == 1);
    const auto custom = daylight::parseCampaign("#zone gz1g custom game\n#res\ncustom_intro custom_objects\n");
    const auto c = campaignprofile::newCampaignStart(custom);
    CHECK(c.valid() && c.map == "custom_intro" && c.mob == "custom_objects");
    CHECK(!campaignprofile::newCampaignStart(daylight::parseCampaign("")).valid());
    CHECK(!campaignprofile::newCampaignStart(daylight::parseCampaign("#zone gz2g gipat game\n#res\nzone1\n")).valid());
    CHECK(!campaignprofile::newCampaignStart(daylight::parseCampaign("#zone gz1g gipat game\n")).valid());
    CHECK(base.zone("gz1g")->mpr == "zone1" && astral.zone("gz1g")->mpr == "zonezero");
}

EI_TEST_CASE(testCampaignHeroTitle, "campaign hero title preserves source identity and localized defaults") {
    using namespace ei;
    using namespace ei::campaignprofile;
    for (const std::string title : {"Zak", "Зак", "Kiran"}) {
        const auto base=heroTitle(Id::Original,"Кир",title,"Kir","Zak");
        CHECK(base.shown==title && base.source.kind==unitview::NameKind::PrototypeTitle && base.source.value=="Human Hero");
    }
    for (const std::string title : {"Kir", "Кир", "Mod üЖ\nSecond line"}) {
        const auto astral=heroTitle(Id::Astral,title,"Zak","Kir","Zak");
        CHECK(astral.shown==title && astral.source.kind==unitview::NameKind::TextKey && astral.source.value=="pers Hero");
    }
    for (const std::string fallback : {"Kir", "Кир"}) {
        const auto empty=heroTitle(Id::Astral,"","Zak",fallback,"Zak");
        CHECK(empty.shown==fallback && empty.source.kind==unitview::NameKind::Literal && empty.source.value==fallback);
    }
    const auto missing=heroTitle(Id::Original,"Кир","","Kir","Zak");
    CHECK(missing.shown=="Zak" && missing.source.kind==unitview::NameKind::Literal && missing.source.value=="Zak");
}
