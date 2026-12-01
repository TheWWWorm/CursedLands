// The vendored Lua 5.1.5 (ThirdParty/lua-5.1.5, from Godot's mod_lua vendor, its execution meter
// in lstrlib.c kept) as one C++ translation unit for EIFormats_modlua: errors
// unwind as C++ exceptions. The standalone interpreter, compiler, dynamic
// loading and the io / os / debug libraries are left out, as the original.
#include <cstdio>  // declare libc getline before Lua defines its getline macro

#include "../ThirdParty/lua-5.1.5/lapi.c"
#include "../ThirdParty/lua-5.1.5/lcode.c"
#include "../ThirdParty/lua-5.1.5/ldebug.c"
#include "../ThirdParty/lua-5.1.5/ldo.c"
#include "../ThirdParty/lua-5.1.5/ldump.c"
#include "../ThirdParty/lua-5.1.5/lfunc.c"
#include "../ThirdParty/lua-5.1.5/lgc.c"
#include "../ThirdParty/lua-5.1.5/llex.c"
#include "../ThirdParty/lua-5.1.5/lmem.c"
#include "../ThirdParty/lua-5.1.5/lobject.c"
#include "../ThirdParty/lua-5.1.5/lopcodes.c"
#include "../ThirdParty/lua-5.1.5/lparser.c"
#include "../ThirdParty/lua-5.1.5/lstate.c"
#include "../ThirdParty/lua-5.1.5/lstring.c"
#include "../ThirdParty/lua-5.1.5/ltable.c"
#include "../ThirdParty/lua-5.1.5/ltm.c"
#include "../ThirdParty/lua-5.1.5/lundump.c"
#include "../ThirdParty/lua-5.1.5/lvm.c"
#include "../ThirdParty/lua-5.1.5/lzio.c"
#include "../ThirdParty/lua-5.1.5/lauxlib.c"
#include "../ThirdParty/lua-5.1.5/lbaselib.c"
#include "../ThirdParty/lua-5.1.5/lmathlib.c"
#include "../ThirdParty/lua-5.1.5/lstrlib.c"
#include "../ThirdParty/lua-5.1.5/ltablib.c"
