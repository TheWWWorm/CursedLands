#pragma once
// GameData::open updates process-global play tuning. A detached test world
// must restore that state as well as preserving the playing GameInstance.
#include "EIFormats.h"
#include <tuple>

class FEITestTuningScope
{
public:
    explicit FEITestTuningScope(bool bInRestore=true):Before(ei::play::tuning()),bRestore(bInRestore){}
    ~FEITestTuningScope(){if(bRestore)ei::play::setTuning(Before);}
    FEITestTuningScope(const FEITestTuningScope&)=delete;
    FEITestTuningScope& operator=(const FEITestTuningScope&)=delete;
    static bool Equal(const ei::play::Tuning& A,const ei::play::Tuning& B)
    {
        return std::tie(A.backstabAdd,A.damageLevel2,A.damageLevel2Value,A.damageLevel1,A.damageLevel1Value,A.damageLevelRunLimit,
            A.itemDurabilityCritical,A.rotateSpeedMult,A.skillVal1,A.skillVal2,A.perkPowerBase,A.hpVal,A.mpVal,
            A.callForHelpRadius,A.callForHelpRadiusDefault,A.rangedAttackDist,A.rangedRunDist,A.followMinDist,A.followMaxDist,
            A.playerCallForHelp,A.swarmRadius,A.difficultyAttack,A.difficultyDefence,A.difficultyAbsorption)
            ==std::tie(B.backstabAdd,B.damageLevel2,B.damageLevel2Value,B.damageLevel1,B.damageLevel1Value,B.damageLevelRunLimit,
            B.itemDurabilityCritical,B.rotateSpeedMult,B.skillVal1,B.skillVal2,B.perkPowerBase,B.hpVal,B.mpVal,
            B.callForHelpRadius,B.callForHelpRadiusDefault,B.rangedAttackDist,B.rangedRunDist,B.followMinDist,B.followMaxDist,
            B.playerCallForHelp,B.swarmRadius,B.difficultyAttack,B.difficultyDefence,B.difficultyAbsorption);
    }
    static ei::play::Tuning Sentinel(const ei::play::Tuning& Original)
    {
        auto Value=Original;Value.backstabAdd=987.125f;Value.hpVal[0]=9123.25f;
        Value.difficultyAttack.push_back(17.125f);Value.difficultyDefence.push_back(19.25f);Value.difficultyAbsorption.push_back(23.5f);
        return Value;
    }
private:
    ei::play::Tuning Before;
    bool bRestore;
};
