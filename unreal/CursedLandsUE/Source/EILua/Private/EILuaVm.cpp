// The vendored Lua 5.1.5 as one C++ unit (EIFormats_lua.cpp). No engine headers: Lua's
// own names stay in this file.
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
#include "EIFormats_lua.cpp"
#if defined(__clang__)
#pragma clang diagnostic pop
#endif
