#include "../EIFormats_rule_profiles.h"
#include "ei_test.h"

EI_TEST_CASE(testRulesProfileUnicodePath,"rules profiles filesystem UTF8 bytes survive C++17 and C++20 char8 paths") {
 const std::string text="Profiles üЖ/path with spaces/Мой профиль";
 const auto path=std::filesystem::u8path(text);
 CHECK(ei::ruleprofiles::pathUtf8(path)==text);
 CHECK(ei::ruleprofiles::pathUtf8(std::filesystem::u8path(ei::ruleprofiles::pathUtf8(path)))==text);
 CHECK(ei::ruleprofiles::pathUtf8(std::filesystem::path()).empty());
}
