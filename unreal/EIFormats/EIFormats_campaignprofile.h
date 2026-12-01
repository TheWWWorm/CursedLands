#pragma once
// CampaignProfile.gd: installed story identity, independent of language/path.
#include "EIFormats.h"
#include "EIFormats_unit_view.h"
#include <string_view>

namespace ei::campaignprofile {
enum class Id { Original, Astral };
// Session.new_campaign: enter logical gz1g at entrance1, using the selected
// installed campaign's #res pair rather than a base-game physical filename.
struct StartPlan {
	std::string zone, map, mob;
	int entrance = 1;
	bool valid() const { return !zone.empty() && !map.empty() && !mob.empty(); }
};
inline StartPlan newCampaignStart(const daylight::Campaign& campaign) {
	const auto* first = campaign.zone("gz1g");
	return first && !first->mpr.empty() && !first->mob.empty()
		? StartPlan{first->id, first->mpr, first->mob, 1} : StartPlan{};
}
inline constexpr std::string_view name(Id id) {
	return id == Id::Astral ? "lost_in_astral" : "cursed_lands";
}
inline Id detect(const daylight::Campaign& campaign) {
	const auto* first = campaign.zone("gz1g");
	return first && first->mpr == "zonezero" && campaign.allods.count("jigran") != 0 ? Id::Astral : Id::Original;
}
inline bool matches(std::string_view stored, Id expected) {
	return stored == name(expected);  // unknown/empty IDs are never compatible
}
// CampaignState.hero_name: the Astral primary character uses pers Hero;
// the original campaign keeps the edition's Human Hero title. Inputs are
// already edge-trimmed/localized by the caller, never IDs shown as names.
struct HeroTitle { std::string shown; unitview::Name source; };
inline HeroTitle heroTitle(Id id, const std::string& astralText, const std::string& originalTitle,
                           const std::string& astralFallback, const std::string& originalFallback) {
    if (id == Id::Astral) return astralText.empty()
        ? HeroTitle{astralFallback, {unitview::NameKind::Literal, astralFallback}}
        : HeroTitle{astralText, {unitview::NameKind::TextKey, "pers Hero"}};
    return originalTitle.empty()
        ? HeroTitle{originalFallback, {unitview::NameKind::Literal, originalFallback}}
        : HeroTitle{originalTitle, {unitview::NameKind::PrototypeTitle, "Human Hero"}};
}
inline constexpr std::string_view saveSubdirectory(Id id) {
	return id == Id::Astral ? "lost_in_astral" : "";
}
}
