#pragma once

#include "GameFramework/Actor.h"

struct FSkyCapTargetData
{
    DefineUnrealStruct(FSkyCapTargetData, FortniteGame)
    DefineOptionalUProperty(float, TargetHeight)
    DefineOptionalUProperty(float, MoveTime)
};

// The storm's ceiling (Air Royale; 8.51 CL-6165369): AFortAthenaMutator_SkyCap's, which lowers it step by step.
class AAthenaSkyCap : public AActor
{
    DefineUnrealClass(AAthenaSkyCap, FortniteGame)

public:
    DefineUStructProperty(FSkyCapTargetData, TargetData)
    static bool HasTargetData() { return Member_TargetData.IsAvailable() && FSkyCapTargetData::StaticStruct(); }
};
