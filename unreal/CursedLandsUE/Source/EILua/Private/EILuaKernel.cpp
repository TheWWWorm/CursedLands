// ModLuaKernel and ModFormula.transform (EIFormats_modlua.cpp), exported for EIMods.
// Lua's ANSI configuration: luaconf.h defines LUA_ANSI (empty) itself under a strict
// standard (Android's clang); the same empty body here is no redefinition.
#ifndef LUA_ANSI
#define LUA_ANSI
#endif
// Vendored code, kept as released: clang's style warnings stay out of -Werror builds.
#if defined(__clang__)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wempty-body"
#pragma clang diagnostic ignored "-Wmisleading-indentation"
#pragma clang diagnostic ignored "-Wmacro-redefined"
#endif
#include "EIFormats_modlua.cpp"
#if defined(__clang__)
#pragma clang diagnostic pop
#endif
