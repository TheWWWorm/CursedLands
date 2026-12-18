// Lua's lua_error has a deliberately unreachable return after raising an error.
// Limit the warning suppression to this translation unit.
#if defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable: 4702)
#endif
#if defined(__clang__)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-enum-enum-conversion"
#pragma clang diagnostic ignored "-Wempty-body"
#pragma clang diagnostic ignored "-Wmisleading-indentation"
#pragma clang diagnostic ignored "-Wstring-plus-int"  // lundump.c: LUA_SIGNATURE + 1 skips the first character
#endif
#include "EIFormats_missionvm.cpp"
#if defined(__clang__)
#pragma clang diagnostic pop
#endif
#if defined(_MSC_VER)
#pragma warning(pop)
#endif
