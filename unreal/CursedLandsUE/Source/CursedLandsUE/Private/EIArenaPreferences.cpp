#include "EIArenaPreferences.h"
#include "EIAtomicFile.h"
#include "EIArenaSave.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"

namespace
{
FString ArenaViewPath(){return FPaths::Combine(FPaths::GetPath(EIArenaSave::Path(0)),TEXT("arena-view.json"));}
}
namespace EIArenaPreferences
{
FView Read(){FView View;FString Json;ei::arena::Value Data;if(FFileHelper::LoadFileToString(Json,*ArenaViewPath())&&EIArenaSave::Decode(Json,Data)){const auto& Speed=Data.get("speed");if(Speed.isNumber()&&(Speed.number()==1||Speed.number()==2))View.Speed=int32(Speed.integer());const auto& Commander=Data.get("commander");if(Commander.isString())View.Commander=UTF8_TO_TCHAR(ei::arena::validCommander(Commander.text(),true).c_str());const auto& Mode=Data.get("mode");if(Mode.isNumber())View.Mode=FMath::Clamp(int32(Mode.integer()),0,2);}return View;}
bool Remember(int32 Speed,const FString& Commander,int32 Mode){const auto Name=ei::arena::validCommander(TCHAR_TO_UTF8(*Commander),true);const ei::arena::Value Data=ei::arena::Value::Object{{"speed",Speed==2?2:1},{"commander",Name},{"mode",FMath::Clamp(Mode,0,2)}};FString Json;if(!EIArenaSave::Encode(Data,Json))return false;return EIAtomicFile::WriteString(ArenaViewPath(),Json);}
}
