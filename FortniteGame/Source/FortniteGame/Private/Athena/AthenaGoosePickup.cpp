#include "pch.h"
#include "Athena/AthenaGoosePickup.h"
#include "Athena/FortAthenaVehicle.h"
#include "Athena/Mutators/FortAthenaMutator_Goose.h"
#include "Containers/Set.h"
#include "Engine/World.h"
#include "Items/FortItemDefinition.h"
#include "Kismet/GameplayStatics.h"
#include "Logging/LogMacros.h"
#include "Math/Transform.h"
#include "Pawns/FortPawn.h"
#include "ReflectionParams.h"
#include "Templates/Casts.h"
#include "TimerManager.h"
#include "UObject/Class.h"

DEFINE_LOG_CATEGORY_STATIC(LogGoosePickup, Log, All);

// The constructor's height over the ground (8.40 0xE89120: mov dword ptr [rbx+8ECh], 447A0000h).
static constexpr float ConstructorDeployAltitude = 1000.0f;

static const uint8_t* PickupDefault()
{
    UClass* Class = AAthenaGoosePickup::StaticClass();
    return Class ? reinterpret_cast<const uint8_t*>(Class->GetDefaultObject(false)) : nullptr;
}

bool AAthenaGoosePickup::IsHealth() const
{
    if (!HasSpawnMembers())
    {
        return false;
    }
    TStructArray<FGooseDisplayData>& Displays = GetMember_DisplayData();
    const int32_t Index = DisplayIndex;
    return Index >= 0 && Index < Displays.Num() && static_cast<FName>(Displays[Index].LootTableName) == FName(L"GooseHealth");
}

ptrdiff_t AAthenaGoosePickup::LootTableNameOffset()
{
    static ptrdiff_t Offset = -2;
    if (Offset == -2)
    {
        Offset = -1;
        const uint8_t* Default = HasSpawnMembers() ? PickupDefault() : nullptr;
        const ptrdiff_t Candidate = Default ? Member_DisplayIndex.GetOffsetChecked() + static_cast<ptrdiff_t>(sizeof(int32_t)) : -1;
        uint64_t Bits = ~0ull;
        if (Candidate > 0)
        {
            FMemory::Memcpy(&Bits, Default + Candidate, sizeof(Bits));
        }
        if (Bits == 0)
        {
            Offset = Candidate;
        }
    }
    return Offset;
}

ptrdiff_t AAthenaGoosePickup::DeployAltitudeOffset()
{
    static ptrdiff_t Offset = -2;
    if (Offset == -2)
    {
        Offset = -1;
        const uint8_t* Default = HasSpawnMembers() ? PickupDefault() : nullptr;
        const ptrdiff_t Candidate = Default ? Member_DeployHeight.GetOffsetChecked() + static_cast<ptrdiff_t>(sizeof(float)) : -1;
        float Value = 0.0f;
        if (Candidate > 0)
        {
            FMemory::Memcpy(&Value, Default + Candidate, sizeof(Value));
        }
        if (Value == ConstructorDeployAltitude)
        {
            Offset = Candidate;
        }
    }
    return Offset;
}

AAthenaGoosePickup* AAthenaGoosePickup::SpawnGoosePickup(UWorld* World, const FGoosePickupSpawnInfo& Info)
{
#if WITH_SERVER_CODE
    const ptrdiff_t LootOffset = LootTableNameOffset();
    const ptrdiff_t AltitudeOffset = DeployAltitudeOffset();
    if (!World || !Info.PickupClass || LootOffset < 0 || AltitudeOffset < 0)
    {
        return nullptr;
    }

    FTransform SpawnTransform;
    SpawnTransform.Rotation = Info.Rotation.Quaternion();
    SpawnTransform.SetLocation(Info.Location);
    AAthenaGoosePickup* Pickup = Cast<AAthenaGoosePickup>(UGameplayStatics::BeginDeferredActorSpawnFromClass(World, Info.PickupClass, SpawnTransform, ESpawnActorCollisionHandlingMethod::AlwaysSpawn));
    if (!Pickup)
    {
        UE_LOG(LogGoosePickup, Error, TEXT("SpawnGoosePickup: couldn't spawn %s"), *Info.PickupClass->GetName());
        return nullptr;
    }

    const FName Forced = Pickup->ForcedLootTableName;
    const FName LootTableName = Forced.IsNone() ? Info.GetLootTableName() : Forced;
    uint8_t* const PickupBytes = reinterpret_cast<uint8_t*>(Pickup);
    FMemory::Memcpy(PickupBytes + LootOffset, &LootTableName, sizeof(LootTableName));
    FMemory::Memcpy(PickupBytes + AltitudeOffset, &Info.DeployAltitude, sizeof(Info.DeployAltitude));

    int32_t Display = -1;
    TStructArray<FGooseDisplayData>& Displays = Pickup->DisplayData;
    for (int32_t Index = 0; Index < Displays.Num() && Display < 0; ++Index)
    {
        if (static_cast<FName>(Displays[Index].LootTableName) == LootTableName)
        {
            Display = Index;
        }
    }
    Pickup->DisplayIndex = Display;
    Pickup->BindTouched();
    UGameplayStatics::FinishSpawningActor(Pickup, SpawnTransform);
    // The server's copy gets the look too (its OnRep only runs on clients).
    if (Display >= 0)
    {
        Pickup->OnRep_DisplayIndex();
    }

    UE_LOG(LogGoosePickup, Log, TEXT("SpawnGoosePickup: %s with %s at (%.0f, %.0f, %.0f), it stops %.0f over the ground"), *Pickup->GetName(), *LootTableName.ToString(),
        Info.Location.X, Info.Location.Y, Info.Location.Z, Info.DeployAltitude);
    return Pickup;
#else
    return nullptr;
#endif
}

int32_t AAthenaGoosePickup::GetChestRarity() const
{
    const ptrdiff_t Offset = LootTableNameOffset();
    if (Offset < 0)
    {
        return -1;
    }
    FName Table;
    FMemory::Memcpy(&Table, reinterpret_cast<const uint8_t*>(this) + Offset, sizeof(Table));
    static const wchar_t* const Tables[] = { L"Loot_SkyChest_C", L"Loot_SkyChest_UC", L"Loot_SkyChest_R", L"Loot_SkyChest_VR", L"Loot_SkyChest_SR" };
    for (int32_t Rarity = 0; Rarity < 5; ++Rarity)
    {
        if (Table == FName(Tables[Rarity]))
        {
            return Rarity;
        }
    }
    return -1;
}

void AAthenaGoosePickup::BindTouched()
{
#if WITH_SERVER_CODE
    static UFunction* const Function = []() -> UFunction*
    {
        const UFunction* const Signature = AActor::StaticClass()->FindDelegateSignature(L"OnActorBeginOverlap");
        UFunction* const Added = Signature ? StaticClass()->AddNativeFunction(L"CoreOnTouched", &AAthenaGoosePickup::execOnTouched, Signature) : nullptr;
        UE_LOG(LogGoosePickup, Log, TEXT("Air Royale: the chests' touch is %s"), Added ? TEXT("heard") : TEXT("not heard, only a rider's own"));
        return Added;
    }();
    if (Function && GetChestRarity() >= 0)
    {
        OnActorBeginOverlap.AddUniqueDynamic(this, Function->GetFName());
    }
#endif
}

DEFINE_FUNCTION(AAthenaGoosePickup::execOnTouched)
{
    P_GET_OBJECT(AActor, OverlappedActor);
    P_GET_OBJECT(AActor, OtherActor);
    P_FINISH;
    P_NATIVE_BEGIN;
    static_cast<AAthenaGoosePickup*>(Context)->NoteTouched(OtherActor);
    P_NATIVE_END;
}

void AAthenaGoosePickup::NoteTouched(AActor* Other)
{
#if WITH_SERVER_CODE
    const int32_t Rarity = GetChestRarity();
    UWorld* const World = GetWorld();
    AFortAthenaMutator_Goose* const Goose = Rarity >= 0 && Other && World && Role == ROLE_Authority ? AFortAthenaMutator_Goose::GetCurrent(World) : nullptr;
    if (!Goose)
    {
        return;
    }
    // The riders at the touch: the plane may be gone a moment later.
    constexpr int32_t PlaneSeats = 5;
    TArray<TWeakObjectPtr<AFortPawn>> Riders;
    TArray<AFortAthenaVehicle*>& Planes = Goose->SpawnedVehicles;
    for (int32_t Index = 0; Index < Planes.Num() && Riders.Num() == 0; ++Index)
    {
        AFortAthenaVehicle* const Plane = Planes[Index];
        if (!Plane || Plane->IsPendingKill())
        {
            continue;
        }
        bool bThis = reinterpret_cast<AActor*>(Plane) == Other;
        TArray<TWeakObjectPtr<AFortPawn>> Seated;
        for (int32_t Seat = 0; Seat < PlaneSeats; ++Seat)
        {
            if (AFortPawn* const Rider = Plane->GetPawnAtSeat(Seat))
            {
                bThis = bThis || reinterpret_cast<AActor*>(Rider) == Other;
                Seated.Add(TWeakObjectPtr<AFortPawn>(Rider));
            }
        }
        if (bThis)
        {
            Riders = Seated;
        }
    }
    static TArray<TWeakObjectPtr<AAthenaGoosePickup>> Touched;
    Touched.RemoveAll([](const TWeakObjectPtr<AAthenaGoosePickup>& Entry) { return !Entry.Get(); });
    if (Riders.Num() == 0 || Touched.Contains(TWeakObjectPtr<AAthenaGoosePickup>(this)))
    {
        return;
    }
    Touched.Add(TWeakObjectPtr<AAthenaGoosePickup>(this));
    const TWeakObjectPtr<AAthenaGoosePickup> WeakThis(this);
    const TWeakObjectPtr<AFortAthenaMutator_Goose> WeakGoose(Goose);
    FTimerHandle Handle;
    World->GetTimerManager().SetTimer(Handle, FTimerDelegate::CreateLambda([WeakThis, WeakGoose, Riders, Rarity]()
    {
        // EGoosePickupState: 3, ImpactedByPlane.
        AAthenaGoosePickup* const Pickup = WeakThis.Get();
        const bool bTaken = !Pickup || !Member_PickupState.IsAvailable() || Pickup->PickupState == 3;
        AFortAthenaMutator_Goose* const Mutator = WeakGoose.Get();
        if (!bTaken)
        {
            Touched.RemoveAll([&WeakThis](const TWeakObjectPtr<AAthenaGoosePickup>& Entry) { return Entry == WeakThis; });
        }
        else if (Mutator)
        {
            Mutator->UpgradeWeapons(Riders, static_cast<uint8_t>(Rarity));
        }
    }), 0.15f, false);
#endif
}

UFortWeaponItemDefinition* AAthenaGoosePickup::GetUpgradedWeapon(UFortWeaponItemDefinition* Weapon, uint8_t Rarity)
{
#if WITH_SERVER_CODE
    if (!Weapon || !UFortItemDefinition::HasRarity() || Weapon->GetRarity() >= Rarity)
    {
        return nullptr;
    }
    static TMap<uint64_t, UFortWeaponItemDefinition*> Known;
    const uint64_t Key = (static_cast<uint64_t>(reinterpret_cast<uintptr_t>(Weapon)) << 3) | Rarity;
    if (UFortWeaponItemDefinition* const* const Found = Known.Find(Key))
    {
        return *Found;
    }
    UFortWeaponItemDefinition* Best = nullptr;
    const auto Consider = [&](UFortWeaponItemDefinition* Candidate)
    {
        const int32_t Tier = Candidate ? Candidate->GetRarity() : -1;
        if (Candidate && Tier <= Rarity && Tier > (Best ? Best->GetRarity() : Weapon->GetRarity()))
        {
            Best = Candidate;
        }
    };
    if (FGooseWeaponTierData::StaticStruct() && Member_WeaponTierData.IsAvailable())
    {
        TStructArray<FGooseWeaponTierData>& Tiers = WeaponTierData;
        static bool bLogged = false;
        for (int32_t Tier = 0; Tier < Tiers.Num(); ++Tier)
        {
            TArray<UFortWeaponItemDefinition*>& List = Tiers[Tier].WeaponItemDefinitions;
            bool bOneRarity = true;
            int32_t At = -1;
            FString Names;
            for (int32_t Index = 0; Index < List.Num(); ++Index)
            {
                At = List[Index] == Weapon ? Index : At;
                bOneRarity = bOneRarity && List[Index] && List[0] && List[Index]->GetRarity() == List[0]->GetRarity();
                Names += FString::Printf(L" %s", List[Index] ? *List[Index]->GetName() : L"None");
            }
            if (!bLogged)
            {
                UE_LOG(LogGoosePickup, Log, TEXT("Air Royale: the chests' weapons of tier %d:%s"), Tier, *Names);
            }
            // A list is one tier's weapons, each at its own place in all of them, or one weapon in all its tiers.
            for (int32_t Other = 0; At >= 0 && Other < (bOneRarity ? Tiers.Num() : List.Num()); ++Other)
            {
                TArray<UFortWeaponItemDefinition*>& OtherList = Tiers[bOneRarity ? Other : Tier].WeaponItemDefinitions;
                const int32_t Place = bOneRarity ? At : Other;
                Consider(Place < OtherList.Num() ? OtherList[Place] : nullptr);
            }
        }
        bLogged = true;
    }
    // Best guess where the lists don't have it: the same weapon by its asset's name, else its kind's epic and legendary.
    const FString Name = Weapon->GetName();
    const int32_t Mark = Name.Find(L"_Athena_");
    if (!Best && Mark > 0)
    {
        static const wchar_t* const Letters[] = { L"C", L"UC", L"R", L"VR", L"SR" };
        const FString Path = Weapon->GetPathName();
        const int32_t Slash = Path.Find(*Name);
        const FString Folder = Slash > 0 ? Path.Left(Slash) : FString(L"/Game/Athena/Items/Weapons/");
        TArray<FString> Families;
        Families.Add(Name.Left(Mark));
        if (Families[0] == L"WID_Pistol_SemiAuto")
        {
            Families.Add(L"WID_Pistol_HandCannon");
        }
        else if (Families[0] == L"WID_Pistol_AutoHeavySuppressed")
        {
            Families.Add(L"WID_Pistol_AutoHeavyPDW");
        }
        for (int32_t Tier = Rarity; Tier > Weapon->GetRarity() && !Best; --Tier)
        {
            for (const FString& Family : Families)
            {
                for (const wchar_t* const Ore : { L"T03", L"T04", L"T02" })
                {
                    if (!Best)
                    {
                        const FString Asset = FString::Printf(L"%s_Athena_%s_Ore_%s", *Family, Letters[Tier], Ore);
                        Consider(LoadObject<UFortWeaponItemDefinition>(nullptr, *FString::Printf(L"%s%s.%s", *Folder, *Asset, *Asset), nullptr, LOAD_NoWarn | LOAD_Quiet));
                    }
                }
            }
        }
    }
    if (Best)
    {
        // Nothing of the game's refers to one loaded here.
        Best->AddToRoot();
    }
    Known.Add(Key, Best);
    UE_LOG(LogGoosePickup, Log, TEXT("Air Royale: a chest of rarity %d makes %s %s"), static_cast<int32_t>(Rarity), *Name, Best ? *Best->GetName() : L"nothing better");
    return Best;
#else
    return nullptr;
#endif
}

void AAthenaGoosePickup::OnRep_DisplayIndex()
{
    Reflection::FParams Params(StaticFunction_OnRep_DisplayIndex());
    Params.Call(this);
}
