#pragma once

#include "Athena/FortAthenaVehicle.h"
#include "Math/Vector.h"

// Where the pilot points the plane and whether its engine runs (8.51 CL-6165369, 0x1C bytes). The pilot's client sends
// it with ServerUpdateControlState.
struct FReplicatedControlState
{
    DefineUnrealStruct(FReplicatedControlState, FortniteGame)
    // FVector_NetQuantizeNormal
    DefineUProperty(FVector, Up)
    DefineUProperty(FVector, Forward)
    DefineBitfieldUProperty(bIsEngineOn)
    static bool HasMembers() { return StaticStruct() && Member_Up.IsAvailable() && Member_Forward.IsAvailable() && Member_bIsEngineOn.IsAvailable(); }
};

struct FFlightParams
{
    DefineUnrealStruct(FFlightParams, FortniteGame)
    DefineOptionalUProperty(float, TopSpeedKmh)
};

// What flies: the X-4 Stormwing's base.
class AFortAthenaDoghouseVehicle : public AFortAthenaVehicle
{
    DefineUnrealClass(AFortAthenaDoghouseVehicle, FortniteGame)
    DefineUFunction(OnRep_ControlState)
    DefineUFunction(IsEngineOn)

public:
    DefineUStructProperty(FReplicatedControlState, ControlState)
    DefineUStructProperty(FFlightParams, BaseFlightParams)
    DefineOptionalUProperty(float, BoostTopSpeedKmh)
    static bool HasControlState() { return StaticClass() && Member_ControlState.IsAvailable() && FReplicatedControlState::HasMembers(); }
    // 0 where the build doesn't reflect it.
    float GetTopSpeedKmh() const;
    bool IsEngineOn() const;
    void OnRep_ControlState();
};
