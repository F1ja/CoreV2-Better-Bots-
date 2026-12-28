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

// The lobby's event queue 3 sends playlist 14, Speedy Storm. Its tile is a mission generator's default object, whose texts
// the tile's widget shows (2.1's MissionGen_AthenaEvent3_SpeedyCircles). 🟡 1.11's paks weren't read: the generator is
// looked for by the start of its name, and every text it has is logged.
static constexpr const wchar_t* PlaygroundTileName = L"MissionGen_AthenaEvent3";
static constexpr const wchar_t* AnyEventTileName = L"MissionGen_AthenaEvent";
static constexpr const wchar_t* PlaygroundQueueSwitch = L"bBattleRoyaleEvent3QueueEnabled";
static constexpr const wchar_t* PlaygroundTitle = L"Terrain de jeu";
static constexpr const wchar_t* PlaygroundDescription = L"Chacun pour soi, avec r\u00e9apparition : gardez votre inventaire, r\u00e9coltez 3 fois plus vite et profitez d'un meilleur butin. Mourir dans la temp\u00eate vous \u00e9limine.";
// A text longer than any tile's title is its description.
static constexpr int32_t LongestTitle = 30;
static constexpr int32_t TicksBetweenLooks = 60;
static constexpr int32_t LooksBeforeReport = 20;

static FWeakObjectPtr PlaygroundTile;

static void SetTileTexts(UObject* Tile)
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
        FText New = UKismetTextLibrary::Conv_StringToText(FString(bTitle ? PlaygroundTitle : PlaygroundDescription));
        if (!New.HasTextData())
        {
            Log::Error(L"Playground tile: the engine made no text for {}", It->GetName().ToStdString());
            continue;
        }
        Log::Info(L"Playground tile: {}'s {} was '{}', now the {}", Tile->GetName().ToStdString(), It->GetName().ToStdString(), Old.ToStdString(), bTitle ? L"title" : L"description");
        Text = std::move(New);
        ++Texts;
    }
    if (Texts == 0)
    {
        Log::Error(L"Playground tile: {} has no text of its own", Tile->GetName().ToStdString());
    }
}

// The queue's own switch, which 1.11's config may leave off. The backend's region state (its admin panel's Speedy Storm)
// has to have it on as well.
static void EnableQueue()
{
    for (TObjectIterator<UFortGameInstance> It; It; ++It)
    {
        UObject* const GameInstance = reinterpret_cast<UObject*>(*It);
        for (TFieldIterator<UBoolProperty> Property(GameInstance->GetClass()); Property; ++Property)
        {
            if (Property->GetName().Equals(PlaygroundQueueSwitch))
            {
                Log::Info(L"Playground tile: {} was {}, now on", PlaygroundQueueSwitch, Property->GetPropertyValue_InContainer(GameInstance) ? L"on" : L"off");
                Property->SetPropertyValue_InContainer(GameInstance, true);
                return;
            }
        }
    }
    Log::Error(L"Playground tile: the game instance has no {}", PlaygroundQueueSwitch);
}

// The generator is loaded with the main menu's widgets and goes with them, so it is looked for whenever there is none.
static void FindPlaygroundTile()
{
    static int32_t Looks = 0;
    if (PlaygroundTile.Get())
    {
        return;
    }
    if (Looks == 0)
    {
        EnableQueue();
    }
    ++Looks;
    std::wstring Others;
    for (TObjectIterator<UFortMissionGenerator> It(static_cast<EObjectFlags>(0)); It; ++It)
    {
        UObject* const Generator = *It;
        const FString ClassName = Generator->GetClass()->GetName();
        if (!Generator->HasAnyFlags(RF_ClassDefaultObject) || !ClassName.StartsWith(AnyEventTileName))
        {
            continue;
        }
        if (ClassName.StartsWith(PlaygroundTileName))
        {
            PlaygroundTile = Generator;
            SetTileTexts(Generator);
            return;
        }
        Others += L" " + ClassName.ToStdString();
    }
    if (Looks == LooksBeforeReport)
    {
        Log::Error(L"Playground tile: no {} after {} looks; the other event tiles:{}", PlaygroundTileName, Looks, Others.empty() ? L" none" : Others);
    }
}

static void WatchPlaygroundTile(int32_t TicksLeft)
{
    GameThread::Enqueue([TicksLeft]()
    {
        if (TicksLeft > 0)
        {
            WatchPlaygroundTile(TicksLeft - 1);
            return;
        }
        UWorld* const World = Natives::GWorld ? static_cast<UWorld*>(GWorld) : nullptr;
        if (World && World->GetName().Equals(TEXT("Frontend")))
        {
            FindPlaygroundTile();
        }
        WatchPlaygroundTile(TicksBetweenLooks);
    });
}

void UFortMissionGenerator::StartPlaygroundTile()
{
    constexpr uint32_t PlaygroundChangelist = 3807424;
    if (Configuration::Get().bPlayground && Packed::Changelist() == PlaygroundChangelist)
    {
        Log::Info(L"Playground tile: the lobby's Speedy Storm queue is Terrain de jeu (-CorePlayground)");
        WatchPlaygroundTile(0);
    }
}
