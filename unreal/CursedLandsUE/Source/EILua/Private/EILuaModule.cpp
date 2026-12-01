// The EILua module: no startup work; EIMods calls ei::modlua::transform and check.
#include "Modules/ModuleManager.h"

IMPLEMENT_MODULE(FDefaultModuleImpl, EILua)
