#include "EIArenaProfile.h"
#include "EIArenaSave.h"
#include "EIAtomicFile.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include <cmath>

namespace
{
FString ArenaProfilePath(){return FPaths::Combine(FPaths::GetPath(EIArenaSave::Path(0)),TEXT("arena-profile.json"));}
}
namespace EIArenaProfile
{
ei::arena::Value Read(){using V=ei::arena::Value;V Clean=V::Object{{"best_wave",0},{"wins",0},{"challenge",0}},Candidate;FString Json;if(FFileHelper::LoadFileToString(Json,*ArenaProfilePath())&&EIArenaSave::Decode(Json,Candidate))for(auto Key:{"best_wave","wins","challenge"}){const auto& Value=Candidate.get(Key);const double N=Value.number(-1);const double Limit=FString(Key)==TEXT("best_wave")?30:FString(Key)==TEXT("challenge")?2:2147483647;if(Value.isNumber()&&std::isfinite(N)&&std::floor(N)==N&&N>=0&&N<=Limit)Clean[Key]=int64(N);}/* AUD-c7b6640 */if(Candidate.get("settled").isString())Clean["settled"]=Candidate.get("settled").text();return Clean;}
bool Settled(const ei::arena::Run& Run,ei::arena::Value* Written){/* AUD-c7b6640: each won run counts once */const auto Profile=ei::arena::settleProfile(Read(),Run);FString Json;if(!EIArenaSave::Encode(Profile,Json))return false;const bool bWritten=EIAtomicFile::WriteString(ArenaProfilePath(),Json);if(bWritten&&Written)*Written=Profile;return bWritten;}
}
