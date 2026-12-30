#include "pch.h"
#include "Athena/Mutators/FortAthenaMutator_Goose.h"
#include "Athena/AI/CoreAthenaBotManager.h"
#include "Athena/AthenaGoosePickup.h"
#include "Athena/FortAthenaVehicle.h"
#include "Athena/FortGameModeAthena.h"
#include "Athena/FortGameStateAthena.h"
#include "Athena/FortPlayerPawnAthena.h"
#include "Athena/FortPlayerStateAthena.h"
#include "Containers/Set.h"
#include "Engine/World.h"
#include "Finder.h"
#include "FortKismetLibrary.h"
#include "Hooks.h"
#include "Items/FortInventory.h"
#include "Items/FortItem.h"
#include "Items/FortItemDefinition.h"
#include "Kismet/GameplayStatics.h"
#include "Log.h"
#include "Logging/LogMacros.h"
#include "Math/Transform.h"
#include "Math/UnrealMathUtility.h"
#include "Player/FortPlayerController.h"
#include "Templates/Casts.h"
#include "UObject/Class.h"
#include "UObject/UnrealType.h"
#include "Weapons/FortWeapon.h"

DEFINE_LOG_CATEGORY_STATIC(LogFort, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFort)

DEFINE_LOG_CATEGORY_STATIC(LogGooseMutator, Log, All);

AFortAthenaVehicle* AFortAthenaMutator_Goose::SpawnPlane()
{
#if WITH_SERVER_CODE
    UClass* PlaneClass = VehicleClass;
    UWorld* World = PlaneClass ? GetWorld() : nullptr;
    if (!World || Role != ROLE_Authority)
    {
        return nullptr;
    }

    // As the build's remnant does: from PlaneSpawnLocation, the sleeping plane furthest along X; the new one is parked
    // past it (Core's spacing).
    FVector SpawnLocation = Member_PlaneSpawnZHeight.IsAvailable() ? FVector(0.0f, 0.0f, PlaneSpawnZHeight.GetValueAtLevel(0.0f)) : PlaneSpawnLocation;
    bool bAnySleeping = false;
    TArray<AFortAthenaVehicle*>& Vehicles = SpawnedVehicles;
    for (int32_t Index = 0; Index < Vehicles.Num(); ++Index)
    {
        AFortAthenaVehicle* Vehicle = Vehicles[Index];
        if (Vehicle && !Vehicle->IsPendingKill() && Vehicle->IsAsleep())
        {
            const FVector Location = Vehicle->GetTransform().GetLocation();
            if (Location.X > SpawnLocation.X)
            {
                SpawnLocation = Location;
            }
            bAnySleeping = true;
        }
    }
    if (bAnySleeping)
    {
        const FVector Offset = PlaneSpawnOffsetFromPreviouslySpawnedPlane;
        SpawnLocation = SpawnLocation + (Offset.X > 0.0f ? Offset : FVector(SleepingPlaneSpacing, 0.0f, 0.0f));
    }

    FTransform SpawnTransform;
    SpawnTransform.SetLocation(SpawnLocation);
    FActorSpawnParameters SpawnInfo;
    SpawnInfo.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    AFortAthenaVehicle* Plane = Cast<AFortAthenaVehicle>(World->SpawnActor(PlaneClass, &SpawnTransform, SpawnInfo));
    if (!Plane)
    {
        UE_LOG(LogGooseMutator, Error, TEXT("SpawnPlane: %s couldn't spawn a %s"), *GetName(), *PlaneClass->GetName());
        return nullptr;
    }

    // OnVehicleDied unbinds both (RemoveAll on each) when the plane dies.
    FMulticastScriptDelegate& OnOutOfHealth = Plane->OnHandleOutOfHealthDelegate;
    OnOutOfHealth.AddUniqueDynamic(this, StaticFunction_OnVehicleDied()->GetFName());
    FMulticastScriptDelegate& OnSquadChanged = Plane->OnVehicleSquadChanged;
    OnSquadChanged.AddUniqueDynamic(this, StaticFunction_OnVehicleStolen()->GetFName());
    Vehicles.Add(Plane);
    UE_LOG(LogGooseMutator, Log, TEXT("SpawnPlane: %s parked %s at (%.0f, %.0f, %.0f), %d planes"), *GetName(), *Plane->GetName(), SpawnLocation.X, SpawnLocation.Y, SpawnLocation.Z,
        Vehicles.Num());
    return Plane;
#else
    return nullptr;
#endif
}

AFortAthenaMutator_Goose* AFortAthenaMutator_Goose::GetCurrent(UWorld* World)
{
    AFortGameStateAthena* GameState = World && StaticClass() && HasPlaneSpawning() ? Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(World->GetGameState())) : nullptr;
    const TArray<UObject*>* Mutators = GameState ? GameState->GetGameplayMutatorList() : nullptr;
    for (int32_t Index = 0; Mutators && Index < Mutators->Num(); ++Index)
    {
        if (AFortAthenaMutator_Goose* Goose = Cast<AFortAthenaMutator_Goose>((*Mutators)[Index]))
        {
            return Goose;
        }
    }
    return nullptr;
}

void AFortAthenaMutator_Goose::AddSquad(uint8_t SquadId)
{
#if WITH_SERVER_CODE
    if (!SquadId || !FPlaneSquadInfo::StaticStruct() || !Member_SquadInfoArray.IsAvailable())
    {
        return;
    }
    FPlaneSquadInfoArray& Squads = SquadInfoArray;
    TStructArray<FPlaneSquadInfo>& SquadData = Squads.SquadData;
    for (int32_t Index = 0; Index < SquadData.Num(); ++Index)
    {
        if (static_cast<uint8_t>(SquadData[Index].SquadId) == SquadId)
        {
            return;
        }
    }
    // Three where the setting can't be read (the mode's announced number).
    const int32_t Planes = Member_NumberOfPlanesPerSquad.IsAvailable() ? static_cast<int32_t>(NumberOfPlanesPerSquad.GetValueAtLevel(0.0f)) : 0;
    FPlaneSquadInfo& Squad = SquadData.AddDefaulted();
    Squad.SquadId = SquadId;
    Squad.PlanesRemaining = Planes > 0 ? Planes : 3;
    Squads.MarkItemDirty(Squad);
    ForceNetUpdate();
    UE_LOG(LogGooseMutator, Log, TEXT("AddSquad: squad %d of bots has %d planes"), static_cast<int32_t>(SquadId), static_cast<int32_t>(Squad.PlanesRemaining));
#endif
}

AFortAthenaVehicle* AFortAthenaMutator_Goose::SpawnPlaneCall(AFortAthenaMutator_Goose* This)
{
    return This ? This->SpawnPlane() : nullptr;
}

FGoosePickupSpawnInfo* AFortAthenaMutator_Goose::GetPickupSpawnInfoCall(AFortAthenaMutator_Goose* This, FGoosePickupSpawnInfo* OutInfo)
{
    FGoosePickupSpawnInfo* const Info = GetPickupSpawnInfo(This, OutInfo);
#if WITH_SERVER_CODE
    UWorld* const World = Info && Info->PickupClass && This->Role == ROLE_Authority ? This->GetWorld() : nullptr;
    const AFortGameStateAthena* const GameState = World ? Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(World->GetGameState())) : nullptr;
    if (GameState)
    {
        // The timer's own level for the setting: the storm's phase.
        const int32_t MaxPickups = static_cast<int32_t>(This->MaxNumOfAlivePickups.GetValueAtLevel(static_cast<float>(GameState->SafeZonePhase)));
        if (UGameplayStatics::GetAllActorsOfClass(This, This->PickupClass).Num() < MaxPickups)
        {
            AAthenaGoosePickup::SpawnGoosePickup(World, *Info);
        }
    }
#endif
    return Info;
}

#if WITH_SERVER_CODE
// A player's weapon that a chest upgraded: the item it is now and what it was at first.
struct FChestWeapon
{
    TWeakObjectPtr<AFortPlayerController> Player;
    FGuid Item;
    UFortWeaponItemDefinition* First = nullptr;
};
static TArray<FChestWeapon> ChestWeapons;

// The item for one of Weapon, loaded, as the upgrade bench swaps it (ABuildingItemWeaponUpgradeActor). False where the old
// one stays.
static bool SwapPlayerWeapon(AFortPlayerController* PlayerController, const FGuid& Item, UFortWeaponItemDefinition* Weapon, bool bHeld, FGuid& OutItem)
{
    AFortInventory* const Inventory = PlayerController->WorldInventory;
    if (!Inventory || UFortKismetLibrary::K2_RemoveItemFromPlayerByGuid(PlayerController, Item, -1, true) <= 0)
    {
        return false;
    }
    TArray<UFortWorldItem*>& Instances = static_cast<FFortItemList&>(Inventory->Inventory).ItemInstances;
    const TArray<UFortWorldItem*> Before = Instances;
    UFortKismetLibrary::K2_GiveItemToPlayer(PlayerController, Weapon, 1, true, 1, true);
    for (int32_t Index = 0; Index < Instances.Num(); ++Index)
    {
        const FFortItemEntry* const Entry = Instances[Index] && !Before.Contains(Instances[Index]) ? &static_cast<const FFortItemEntry&>(Instances[Index]->ItemEntry) : nullptr;
        if (Entry && static_cast<UFortItemDefinition*>(Entry->ItemDefinition) == Weapon)
        {
            OutItem = Entry->ItemGuid;
            // The client's focus leaves the taken weapon's slot: a weapon in hand is followed by its upgrade.
            if (bHeld && AFortPlayerController::FindStaticFunction_ClientEquipItem())
            {
                PlayerController->ClientEquipItem(OutItem, true);
            }
            break;
        }
    }
    return true;
}
#endif

void AFortAthenaMutator_Goose::UpgradePlayerWeapon(AFortPlayerController* PlayerController, AFortPawn* Pawn, AAthenaGoosePickup* Chest, uint8_t Rarity)
{
#if WITH_SERVER_CODE
    AFortInventory* const Inventory = PlayerController->WorldInventory;
    if (!Inventory)
    {
        return;
    }
    struct FCarried
    {
        FGuid Item;
        UFortWeaponItemDefinition* Weapon = nullptr;
        UFortWeaponItemDefinition* Upgraded = nullptr;
        // Ties go to any of them.
        float Order = 0.0f;
    };
    FCarried Chosen;
    FCarried Weakest;
    TArray<UFortWorldItem*>& Instances = static_cast<FFortItemList&>(Inventory->Inventory).ItemInstances;
    for (int32_t Index = 0; Index < Instances.Num(); ++Index)
    {
        const FFortItemEntry* const Entry = Instances[Index] ? &static_cast<const FFortItemEntry&>(Instances[Index]->ItemEntry) : nullptr;
        UFortWeaponRangedItemDefinition* const Weapon = Entry ? Cast<UFortWeaponRangedItemDefinition>(static_cast<UFortItemDefinition*>(Entry->ItemDefinition)) : nullptr;
        // Not the plane's guns, which are in the pilot's inventory too.
        if (!Weapon || Weapon->GetName().Find(L"WID_") != 0)
        {
            continue;
        }
        FCarried Carried;
        Carried.Item = Entry->ItemGuid;
        Carried.Weapon = Weapon;
        Carried.Upgraded = Chest->GetUpgradedWeapon(Weapon, Rarity);
        Carried.Order = static_cast<float>(Weapon->GetRarity()) + 0.9f * FMath::FRand();
        if (!Weakest.Weapon || Carried.Order < Weakest.Order)
        {
            Weakest = Carried;
        }
        if (Carried.Upgraded && (!Chosen.Weapon || Carried.Order < Chosen.Order))
        {
            Chosen = Carried;
        }
    }
    bool bUpgraded = false;
    if (Chosen.Weapon)
    {
        AFortWeapon* const Held = Pawn ? static_cast<AFortWeapon*>(Pawn->CurrentWeapon) : nullptr;
        const bool bHeld = Held && static_cast<FGuid>(Held->ItemEntryGuid) == Chosen.Item;
        FGuid NewItem;
        bUpgraded = SwapPlayerWeapon(PlayerController, Chosen.Item, Chosen.Upgraded, bHeld, NewItem);
        if (bUpgraded)
        {
            FChestWeapon* Known = nullptr;
            ChestWeapons.RemoveAll([](const FChestWeapon& Entry) { return !Entry.Player.Get(); });
            for (FChestWeapon& Entry : ChestWeapons)
            {
                Known = Entry.Player.Get() == PlayerController && Entry.Item == Chosen.Item ? &Entry : Known;
            }
            if (Known)
            {
                Known->Item = NewItem;
            }
            else
            {
                FChestWeapon Entry;
                Entry.Player = PlayerController;
                Entry.Item = NewItem;
                Entry.First = Chosen.Weapon;
                ChestWeapons.Add(Entry);
            }
        }
    }
    UFortWeaponItemDefinition* const ForAmmo = bUpgraded ? Chosen.Upgraded : Weakest.Weapon;
    UFortWorldItemDefinition* const Ammo = ForAmmo ? static_cast<TAssetPtr<UFortWorldItemDefinition>&>(ForAmmo->AmmoData).LoadSynchronous() : nullptr;
    if (Ammo)
    {
        UFortKismetLibrary::K2_GiveItemToPlayer(PlayerController, Ammo, ChestAmmo, true);
    }
    UE_LOG(LogGooseMutator, Log, TEXT("UpgradeWeapons: %s's chest of rarity %d: %s -> %s, %d %s"), *PlayerController->GetName(), static_cast<int32_t>(Rarity), Weakest.Weapon ? *(Chosen.Weapon ? Chosen.Weapon : Weakest.Weapon)->GetName() : L"no weapon",
        bUpgraded ? *Chosen.Upgraded->GetName() : L"as it is", Ammo ? ChestAmmo : 0, Ammo ? *Ammo->GetName() : L"rounds");
#endif
}

void AFortAthenaMutator_Goose::ResetPlayerWeapons(AFortPlayerController* PlayerController)
{
#if WITH_SERVER_CODE
    for (int32_t Index = ChestWeapons.Num() - 1; PlayerController && Index >= 0; --Index)
    {
        if (ChestWeapons[Index].Player.Get() != PlayerController)
        {
            continue;
        }
        const FChestWeapon Entry = ChestWeapons[Index];
        ChestWeapons.RemoveAt(Index);
        FGuid NewItem;
        // One that was dropped isn't theirs any more.
        const bool bSwapped = SwapPlayerWeapon(PlayerController, Entry.Item, Entry.First, false, NewItem);
        UE_LOG(LogGooseMutator, Log, TEXT("ResetPlayerWeapons: %s died, %s is %s"), *PlayerController->GetName(), *Entry.First->GetName(), bSwapped ? L"back" : L"not given back, its upgrade is gone");
    }
#endif
}

void AFortAthenaMutator_Goose::UpgradeWeapons(const TArray<TWeakObjectPtr<AFortPawn>>& Riders, uint8_t Rarity)
{
#if WITH_SERVER_CODE
    UClass* const ChestClass = PickupClass;
    AAthenaGoosePickup* const Chest = ChestClass ? Cast<AAthenaGoosePickup>(ChestClass->GetDefaultObject()) : nullptr;
    FCoreAthenaBotManager* const Bots = FCoreAthenaBotManager::Get();
    for (const TWeakObjectPtr<AFortPawn>& Entry : Riders)
    {
        AFortPawn* const Pawn = Entry.Get();
        if (!Chest || !Pawn || Pawn->bIsDying)
        {
            continue;
        }
        if (FCoreAthenaBotController* const Bot = Bots ? Bots->FindBot(reinterpret_cast<UObject*>(Pawn)) : nullptr)
        {
            Bot->UpgradeWeakestWeapon([Chest, Rarity](UFortWeaponItemDefinition* Weapon) { return Chest->GetUpgradedWeapon(Weapon, Rarity); }, ChestAmmo);
        }
        else if (AFortPlayerController* const PlayerController = Cast<AFortPlayerController>(reinterpret_cast<UObject*>(static_cast<AController*>(Pawn->Controller))))
        {
            UpgradePlayerWeapon(PlayerController, Pawn, Chest, Rarity);
        }
    }
#endif
}

void AFortAthenaMutator_Goose::OnPawnDied(AFortPlayerPawnAthena* PlayerPawn)
{
#if WITH_SERVER_CODE
    if (NativeOnPawnDied)
    {
        NativeOnPawnDied(this, PlayerPawn);
    }
    if (!PlayerPawn)
    {
        UE_LOG(LogGooseMutator, Warning, TEXT("[AFortAthenaMutator_Goose::OnPawnDied()] Player Pawn is Null! Not sure what to do!"));
        return;
    }
    if (Role != ROLE_Authority)
    {
        return;
    }
    // Once per pawn: SeatPlayer adds the binding without checking for one.
    FMulticastScriptDelegate& OnFortPlayerDied = PlayerPawn->OnFortPlayerDied;
    OnFortPlayerDied.RemoveDynamic(this, StaticFunction_OnPawnDied()->GetFName());

    AFortPlayerStateAthena* PlayerState = Cast<AFortPlayerStateAthena>(reinterpret_cast<UObject*>(static_cast<APlayerState*>(PlayerPawn->PlayerState)));
    ResetPlayerWeapons(PlayerState ? Cast<AFortPlayerController>(reinterpret_cast<UObject*>(PlayerState->GetOwner())) : nullptr);
    const uint8_t SquadId = PlayerState ? static_cast<uint8_t>(PlayerState->SquadId) : 0;
    if (!SquadId)
    {
        return;
    }
    TakePlane(SquadId, PlayerPawn->GetName());
#endif
}

void AFortAthenaMutator_Goose::TakePlane(uint8_t SquadId, const FString& Who)
{
#if WITH_SERVER_CODE
    FPlaneSquadInfoArray& Squads = SquadInfoArray;
    TStructArray<FPlaneSquadInfo>& SquadData = Squads.SquadData;
    for (int32_t Index = 0; Index < SquadData.Num(); ++Index)
    {
        FPlaneSquadInfo& Squad = SquadData[Index];
        if (static_cast<uint8_t>(Squad.SquadId) != SquadId)
        {
            continue;
        }
        if (Squad.PlanesRemaining > 0)
        {
            Squad.PlanesRemaining = Squad.PlanesRemaining - 1;
            Squads.MarkItemDirty(Squad);
            ForceNetUpdate();
        }
        UE_LOG(LogGooseMutator, Log, TEXT("OnPawnDied: %s of squad %d died, %d planes left"), *Who, static_cast<int32_t>(SquadId), static_cast<int32_t>(Squad.PlanesRemaining));
        return;
    }
#endif
}

DEFINE_FUNCTION(AFortAthenaMutator_Goose::execOnPawnDied)
{
    P_GET_OBJECT(AFortPlayerPawnAthena, Z_Param_PlayerPawn);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AFortAthenaMutator_Goose*>(Context)->OnPawnDied(Z_Param_PlayerPawn);
    P_NATIVE_END;
}

void AFortAthenaMutator_Goose::HookOnPawnDied()
{
#if WITH_SERVER_CODE
    // 8.40's native (0xFE9AB0) is only the null check's log: one call (the log) and nothing after it.
    UFunction* Function = FindStaticFunction_OnPawnDied();
    uint8_t* NativeCall = Function ? Finder::ImplementationCall(Function) : nullptr;
    const uintptr_t Native = NativeCall ? Finder::RelativeTarget(reinterpret_cast<uintptr_t>(NativeCall), 1, 5) : 0;
    const bool bStripped = Native && Finder::FunctionStart(Native) == Native && Finder::FunctionEnd(Native) - Native < 0x50 && Finder::DecodedDirectCalls(Native).size() == 1;
    // 15.10's keeps the rest of its body and still never looks at the squads: a body that did would count the plane itself.
    const ptrdiff_t SquadDataOffset = Member_SquadInfoArray.IsAvailable() && FPlaneSquadInfoArray::SquadDataOffset() >= 0 ? Member_SquadInfoArray.GetOffsetChecked() + FPlaneSquadInfoArray::SquadDataOffset() : -1;
    const bool bKeepsBody = !bStripped && Native && Member_PlaneSpawnZHeight.IsAvailable() && SquadDataOffset > 0 && Finder::FunctionStart(Native) == Native && !Finder::ReadsMemberAt(Native, static_cast<int32_t>(SquadDataOffset));
    if ((!bStripped && !bKeepsBody) || !FPlaneSquadInfo::StaticStruct() || !FPlaneSquadInfoArray::StaticStruct() || !Member_SquadInfoArray.IsAvailable() || !AFortPlayerPawnAthena::HasOnFortPlayerDied()
        || !AFortPlayerStateAthena::HasSquadId())
    {
        UE_LOG(LogFort, Log, TEXT("Air Royale: OnPawnDied is not restored (native 0x%llX, stripped %s)"), Native ? Native - Finder::ImageBase() : 0, bStripped ? TEXT("true") : TEXT("false"));
        return;
    }
    NativeOnPawnDied = bKeepsBody ? reinterpret_cast<FOnPawnDied>(Native) : nullptr;
    Function->SetNativeFunc(&execOnPawnDied);
    UE_LOG(LogFort, Log, TEXT("Air Royale: OnPawnDied is stripped (0x%llX%s), restored: a seated player's death costs their squad a plane"), Native - Finder::ImageBase(), bKeepsBody ? TEXT(", the rest of its body kept") : TEXT(""));
#endif
}

void AFortAthenaMutator_Goose::HookOnVehicleDied()
{
#if WITH_SERVER_CODE
    uint8_t* Site = nullptr;
    int32_t NumSites = 0;
    TSet<uintptr_t> Functions;
    for (const uintptr_t Reference : Finder::StringRefs(L"Player was trying to respawn when their last plane died."))
    {
        const uintptr_t Function = Finder::FunctionStart(Reference);
        if (!Function || Functions.Contains(Function))
        {
            continue;
        }
        Functions.Add(Function);
        for (const auto& [Call, Target] : Finder::DecodedDirectCalls(Function))
        {
            // mov rdx, Controller; mov rcx, GameMode; call, right behind the call of ClientNotifyAbortRespawn(Controller).
            const uint8_t* const Code = reinterpret_cast<const uint8_t*>(Call) - 11;
            if (Call > Reference && Finder::IsStubFunction(Target) && Code[0] == 0xE8 && Code[6] == 0x8B && Code[9] == 0x8B)
            {
                Site = reinterpret_cast<uint8_t*>(Call);
                ++NumSites;
            }
        }
    }
    if (NumSites != 1)
    {
        UE_LOG(LogFort, Log, TEXT("Air Royale: no single stripped removal of who waits to respawn as the last plane dies (%d)"), NumSites);
        return;
    }
    Hooks::RedirectCall(L"AFortAthenaMutator_Goose::OnVehicleDied -> AFortGameModeAthena::CleanupLatePlayerRespawnAttempt", Site, reinterpret_cast<void*>(&AFortGameModeAthena::CleanupLatePlayerRespawnAttemptCall));
#endif
}

void AFortAthenaMutator_Goose::HookNatives()
{
#if WITH_SERVER_CODE
    if (!StaticClass())
    {
        return;
    }
    Finder::FGooseMutatorSites Sites;
    if (!HasPlaneSpawning() || !AFortAthenaVehicle::HasPlaneDelegates() || !Finder::ResolveGooseMutatorLive(Member_InitialNumOfSleepingPlanes.IsAvailable() ? Member_InitialNumOfSleepingPlanes.GetOffsetChecked() : -1,
        Member_HowOftenToUpdatePickupCount.IsAvailable() ? Member_HowOftenToUpdatePickupCount.GetOffsetChecked() : -1, Member_PickupClass.IsAvailable() ? Member_PickupClass.GetOffsetChecked() : -1, Sites))
    {
        UE_LOG(LogFort, Log, TEXT("Air Royale: the mutator's planes are not restored (members %s, vehicle delegates %s)"), HasPlaneSpawning() ? TEXT("true") : TEXT("false"), AFortAthenaVehicle::HasPlaneDelegates() ? TEXT("true") : TEXT("false"));
        return;
    }
    HookOnPawnDied();
    HookOnVehicleDied();
    for (int32_t Index = 0; Index < Sites.NumSpawnPlaneCalls; ++Index)
    {
        Hooks::RedirectCall(L"AFortAthenaMutator_Goose::SpawnPlane", Sites.SpawnPlaneCalls[Index], reinterpret_cast<void*>(&SpawnPlaneCall));
    }
    const bool bPickups = (Sites.SpawnPickupCall || (Sites.PickupSpawnInfoCall && Member_MaxNumOfAlivePickups.IsAvailable())) && AAthenaGoosePickup::LootTableNameOffset() >= 0
        && AAthenaGoosePickup::DeployAltitudeOffset() >= 0;
    if (bPickups && !Sites.SpawnPickupCall)
    {
        GetPickupSpawnInfo = reinterpret_cast<FGetPickupSpawnInfo>(Finder::RelativeTarget(reinterpret_cast<uintptr_t>(Sites.PickupSpawnInfoCall), 1, 5));
        Hooks::RedirectCall(L"AFortAthenaMutator_Goose pickup timer -> GetPickupSpawnInfo and AAthenaGoosePickup::SpawnGoosePickup", Sites.PickupSpawnInfoCall, reinterpret_cast<void*>(&GetPickupSpawnInfoCall));
    }
    else if (bPickups)
    {
        Hooks::RedirectCall(L"AFortAthenaMutator_Goose pickup timer -> AAthenaGoosePickup::SpawnGoosePickup", Sites.SpawnPickupCall, reinterpret_cast<void*>(&AAthenaGoosePickup::SpawnGoosePickup));
    }
    UE_LOG(LogFort, Log, TEXT("Air Royale: SpawnPlane is stripped, restored at %d calls; the floating upgrades' spawn %s (loot table +0x%llX, height +0x%llX)"), Sites.NumSpawnPlaneCalls,
        bPickups ? L"restored" : L"not restored", AAthenaGoosePickup::LootTableNameOffset(), AAthenaGoosePickup::DeployAltitudeOffset());
#endif
}
