#pragma once

#include "Reflection.h"

// The driver's input from 8.50 on, kept on the driver's pawn (8.51 CL-6165369): the axes go to the server unreliably and
// are replicated (VehicleInputStateUnreliable), the buttons go reliably and on to everyone by a multicast.
struct FFortAthenaVehicleInputStateUnreliable
{
    DefineUnrealStruct(FFortAthenaVehicleInputStateUnreliable, FortniteGame)
    DefineOptionalUProperty(float, ForwardAlpha)
    DefineOptionalUProperty(float, RightAlpha)
    DefineOptionalUProperty(float, PitchAlpha)
    DefineOptionalUProperty(float, SteerAlpha)
};

struct FFortAthenaVehicleInputStateReliable
{
    DefineUnrealStruct(FFortAthenaVehicleInputStateReliable, FortniteGame)
    DefineBitfieldUProperty(bIsSprinting)
    static bool HasSprinting() { return StaticStruct() && Member_bIsSprinting.IsAvailable(); }
};
