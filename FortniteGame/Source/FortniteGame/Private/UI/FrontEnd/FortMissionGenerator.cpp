#include "pch.h"
#include "UI/FrontEnd/FortMissionGenerator.h"
#include "Configuration.h"
#include "Engine/World.h"
#include "FortGameInstance.h"
#include "GameThread.h"
#include "Kismet/KismetTextLibrary.h"
#include "Log.h"
#include "Natives.h"
#include "Packed.h"
#include "UObject/UObjectIterator.h"
#include "UObject/UnrealType.h"
#include "UObject/WeakObjectPtr.h"

// Two of the lobby's eight event queues have no mode on 1.11 (Shooting Test #1 came with 2.4, Blitz with 2.4.2): they are
// Core's Playground (AFortGameModeAthena::PlaygroundPlaylistId) and Lategame (LategamePlaylistId). A tile is a mission
// generator's default object, whose texts the tile's widget shows: the matchmaking widget's Event<N>MissionGen, N the
// queue's number, which isn't the generator's (2.1's queue 1 has MissionGen_AthenaEvent4_ShootingTest). 🟡 1.11's paks
// weren't read: the widget's own answer comes first, then the generator's name as 2.1 has it, and what is there is logged.
struct FModeTile
{
    const wchar_t* Mode;
    const wchar_t* MissionGen;
    const wchar_t* GeneratorName;
    const wchar_t* QueueSwitch;
    const wchar_t* Title;
    const wchar_t* Description;
    FWeakObjectPtr Generator;
};
static FModeTile ModeTiles[] =
{
    { L"Playground", L"Event1MissionGen", L"MissionGen_AthenaEvent4", L"bBattleRoyaleEvent1QueueEnabled", L"Terrain de jeu",
        L"Chacun pour soi, avec r\u00e9apparition : gardez votre inventaire, r\u00e9coltez 3 fois plus vite et profitez d'un meilleur butin. Mourir dans la temp\u00eate vous \u00e9limine." },
    { L"Lategame", L"Event8MissionGen", L"MissionGen_AthenaEvent8", L"bBattleRoyaleEvent8QueueEnabled", L"Lategame",
        L"25 joueurs, une seule vie : sautez directement dans une petite zone, d\u00e9j\u00e0 tout \u00e9quip\u00e9, et survivez \u00e0 la fin de partie." },
};
static constexpr const wchar_t* AnyEventTileName = L"MissionGen_AthenaEvent";
static constexpr const wchar_t* AnyMissionGenEnd = L"MissionGen";
// A text longer than any tile's title is its description.
static constexpr int32_t LongestTitle = 30;
static constexpr int32_t TicksBetweenLooks = 60;
static constexpr int32_t LooksBeforeReport = 20;

static void SetTileTexts(const FModeTile& ModeTile, UObject* Tile)
{
    int32_t Texts = 0;
    for (TFieldIterator<UTextProperty> It(Tile->GetClass()); It; ++It)
    {
        FText& Text = *It->ContainerPtrToValuePtr<FText>(Tile);
        const FString Old = UKismetTextLibrary::Conv_TextToString(Text);
        if (Old.IsEmpty())
        {
            continue;
        }
        const bool bTitle = Old.Len() <= LongestTitle;
        FText New = UKismetTextLibrary::Conv_StringToText(FString(bTitle ? ModeTile.Title : ModeTile.Description));
        if (!New.HasTextData())
        {
            Log::Error(L"{} tile: the engine made no text for {}", ModeTile.Mode, It->GetName().ToStdString());
            continue;
        }
        Log::Info(L"{} tile: {}'s {} was '{}', now the {}", ModeTile.Mode, Tile->GetName().ToStdString(), It->GetName().ToStdString(), Old.ToStdString(), bTitle ? L"title" : L"description");
        Text = std::move(New);
        ++Texts;
    }
    if (Texts == 0)
    {
        Log::Error(L"{} tile: {} has no text of its own", ModeTile.Mode, Tile->GetName().ToStdString());
    }
}

// The queue's own switch, which 1.11's config may leave off. The backend's region state (its admin panel's Shooting Test #1
// and Blitz) has to have it on as well.
static void EnableQueue(const FModeTile& ModeTile)
{
    for (TObjectIterator<UFortGameInstance> It; It; ++It)
    {
        UObject* const GameInstance = reinterpret_cast<UObject*>(*It);
        for (TFieldIterator<UBoolProperty> Property(GameInstance->GetClass()); Property; ++Property)
        {
            if (Property->GetName().Equals(ModeTile.QueueSwitch))
            {
                Log::Info(L"{} tile: {} was {}, now on", ModeTile.Mode, ModeTile.QueueSwitch, Property->GetPropertyValue_InContainer(GameInstance) ? L"on" : L"off");
                Property->SetPropertyValue_InContainer(GameInstance, true);
                return;
            }
        }
    }
    Log::Error(L"{} tile: the game instance has no {}", ModeTile.Mode, ModeTile.QueueSwitch);
}

// The default object of the class (or the object) the matchmaking widget's class has in its Name. Found also gets every
// Event<N>MissionGen it has, for the log.
static UObject* FindWidgetMissionGen(const wchar_t* Name, std::wstring& Found)
{
    // Nobody has a member of a name the engine doesn't know.
    const FName PropertyFName(Name, FNAME_Find);
    if (PropertyFName.IsNone())
    {
        return nullptr;
    }
    for (TObjectIterator<UClass> It(static_cast<EObjectFlags>(0)); It; ++It)
    {
        UClass* const Class = *It;
        if (!Class->FindPropertyByName(PropertyFName))
        {
            continue;
        }
        UObject* const Default = Class->GetDefaultObject(false);
        if (!Default)
        {
            continue;
        }
        UObject* Result = nullptr;
        for (TFieldIterator<UObjectProperty> Property(Class); Property; ++Property)
        {
            const FString PropertyName = Property->GetName();
            if (!PropertyName.EndsWith(AnyMissionGenEnd))
            {
                continue;
            }
            UObject* const Value = Property->GetObjectPropertyValue(Property->ContainerPtrToValuePtr<void>(Default));
            Found += L" " + PropertyName.ToStdString() + L"=" + (Value ? Value->GetName().ToStdString() : std::wstring(L"none"));
            if (PropertyName.Equals(Name) && Value)
            {
                UClass* const ValueClass = Cast<UClass>(Value);
                Result = ValueClass ? ValueClass->GetDefaultObject(false) : Value;
            }
        }
        if (Result)
        {
            return Result;
        }
    }
    return nullptr;
}

static UObject* FindNamedMissionGen(const wchar_t* Name, std::wstring& Found)
{
    UObject* Result = nullptr;
    for (TObjectIterator<UFortMissionGenerator> It(static_cast<EObjectFlags>(0)); It; ++It)
    {
        UObject* const Generator = *It;
        const FString ClassName = Generator->GetClass()->GetName();
        if (!Generator->HasAnyFlags(RF_ClassDefaultObject) || !ClassName.StartsWith(AnyEventTileName))
        {
            continue;
        }
        Found += L" " + ClassName.ToStdString();
        if (ClassName.StartsWith(Name))
        {
            Result = Generator;
        }
    }
    return Result;
}

// How many times this visit to the main menu looked for its tiles.
static int32_t Looks = 0;

// The generators are loaded with the main menu's widgets and go with them, so one is looked for whenever there is none:
// less often once it seems this build doesn't have it.
static void FindModeTiles()
{
    if (Looks == 0)
    {
        for (const FModeTile& ModeTile : ModeTiles)
        {
            EnableQueue(ModeTile);
        }
    }
    ++Looks;
    constexpr int32_t LateLooks = 10;
    if (Looks > LooksBeforeReport && Looks % LateLooks != 0)
    {
        return;
    }
    for (FModeTile& ModeTile : ModeTiles)
    {
        if (ModeTile.Generator.Get())
        {
            continue;
        }
        std::wstring Widget;
        std::wstring Named;
        UObject* Tile = FindWidgetMissionGen(ModeTile.MissionGen, Widget);
        if (!Tile)
        {
            Tile = FindNamedMissionGen(ModeTile.GeneratorName, Named);
        }
        if (Tile)
        {
            ModeTile.Generator = Tile;
            Log::Info(L"{} tile: it is {} ({})", ModeTile.Mode, Tile->GetName().ToStdString(), Named.empty() ? L"the matchmaking widget's " + std::wstring(ModeTile.MissionGen) : std::wstring(L"by its name"));
            SetTileTexts(ModeTile, Tile);
        }
        else if (Looks == LooksBeforeReport)
        {
            Log::Error(L"{} tile: neither {} nor {} after {} looks; the matchmaking widget has:{}; the event tiles:{}", ModeTile.Mode, ModeTile.MissionGen, ModeTile.GeneratorName, Looks,
                Widget.empty() ? L" none" : Widget, Named.empty() ? L" none" : Named);
        }
    }
}

static void WatchModeTiles(int32_t TicksLeft)
{
    GameThread::Enqueue([TicksLeft]()
    {
        if (TicksLeft > 0)
        {
            WatchModeTiles(TicksLeft - 1);
            return;
        }
        UWorld* const World = Natives::GWorld ? static_cast<UWorld*>(GWorld) : nullptr;
        if (World && World->GetName().Equals(TEXT("Frontend")))
        {
            FindModeTiles();
        }
        else
        {
            Looks = 0;
        }
        WatchModeTiles(TicksBetweenLooks);
    });
}

void UFortMissionGenerator::StartModeTiles()
{
    constexpr uint32_t ModesChangelist = 3807424;
    if (Configuration::Get().bPlayground && Packed::Changelist() == ModesChangelist)
    {
        Log::Info(L"Core's modes: the lobby's Shooting Test #1 queue is Terrain de jeu, its Blitz queue Lategame (-CorePlayground)");
        WatchModeTiles(0);
    }
}
