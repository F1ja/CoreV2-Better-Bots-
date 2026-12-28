#pragma once

// Local change (v13). The bots' brain, apart from the game: what an action is worth (Utility), where an unseen enemy may be
// (FBelief), how dangerous each place is and the safer way through (FDangerMap), and a journal of the decisions (FJournal).
// Plain C++, no engine types, so it is tested on its own.

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <queue>
#include <string>
#include <utility>
#include <vector>

namespace BotBrain
{
    // Each bot's own small generator.
    struct FRng
    {
        uint32_t State = 2463534242u;
        void Seed(uint32_t Value) { State = Value * 2654435761u + 1u; State = State ? State : 1u; }
        float Unit()
        {
            State ^= State << 13;
            State ^= State >> 17;
            State ^= State << 5;
            return static_cast<float>(State & 0xFFFFFFu) / 16777216.0f;
        }
        float Range(float Low, float High) { return Low + (High - Low) * Unit(); }
    };

    inline float Clamp01(float Value) { return Value < 0.0f ? 0.0f : Value > 1.0f ? 1.0f : Value; }

    // ---- What an action is worth ---------------------------------------------------------------------------------------

    enum class EAction : uint8_t { Heal, LootHealing, Bunker, Noise, Spoils, Chest, FloorLoot, Chase, Harvest, HoldHeight, LookAbout, FarSearch, FarLoot, FarHarvest, Hunt, Travel, Count };

    inline const wchar_t* NameOfAction(EAction Action)
    {
        static const wchar_t* const Names[] = { L"heal", L"loot healing", L"bunker", L"noise", L"spoils", L"chest", L"floor loot", L"chase", L"harvest", L"hold height", L"look about", L"far search", L"far loot", L"far harvest",
            L"hunt", L"travel" };
        return Action < EAction::Count ? Names[static_cast<int>(Action)] : L"none";
    }

    // All an action's worth depends on, gathered by the bot a few times a second.
    struct FSituation
    {
        float Health = 100.0f;
        float Shield = 0.0f;
        bool bHasUsefulHeal = false;
        bool bHealing = false;
        bool bArmed = false;
        bool bGeared = false;
        int GunCount = 0;
        float Materials = 0.0f;
        // Below 0: none.
        float ChestDistance = -1.0f;
        bool bChestOpening = false;
        bool bChestIsAmmo = false;
        // Near enough to hear it.
        bool bChestHeard = false;
        float LootDistance = -1.0f;
        // Loot's own weight: 0.4 a first gun, 0.45 one its loadout lacks, 0.5 healing it needs, 1 ammo, 1.6 odds and ends.
        float LootWeight = 1.0f;
        float DangerHere = 0.0f;
        float DangerAtChest = 0.0f;
        float DangerAtLoot = 0.0f;
        bool bBunkering = false;
        bool bNoise = false;
        bool bReactingToNoise = false;
        bool bSpoils = false;
        float SinceLostSight = 1e6f;
        bool bLateHeight = false;
        bool bHarvesting = false;
        float SinceLanded = 1e6f;
        // 0 to 1.
        float SafeTimeShort = 0.0f;
        // -1 to 1.
        float Aggression = 0.0f;
        float Skill = 0.5f;
    };

    // Nearer is better, half at Half.
    inline float Nearness(float Distance, float Half) { return Distance < 0.0f ? 0.0f : 1.0f / (1.0f + (Distance / Half) * (Distance / Half)); }

    inline float DangerFactor(float Danger, float Aggression) { return 1.0f - Clamp01(Danger / 6.0f) * (0.55f - 0.3f * Aggression); }

    // From 0 (no reason to) to about 1 (nothing else matters).
    inline void Score(const FSituation& S, float (&Out)[static_cast<int>(EAction::Count)])
    {
        const auto Set = [&Out](EAction Action, float Value) { Out[static_cast<int>(Action)] = Clamp01(Value); };
        for (float& Value : Out)
        {
            Value = 0.0f;
        }
        const float LackHealth = Clamp01((100.0f - S.Health) / 100.0f);
        const float LackShield = Clamp01((100.0f - S.Shield) / 100.0f);
        // Health matters more the less there is; shield about evenly.
        const float Need = Clamp01(1.25f * std::sqrt(LackHealth) * LackHealth + 0.42f * LackHealth + 0.38f * LackShield);
        const float Gap = S.bGeared ? 0.0f : S.GunCount >= 3 ? 0.35f : S.GunCount == 2 ? 0.55f : S.GunCount == 1 ? 0.8f : 1.0f;
        const float Hurry = 1.0f - 0.5f * Clamp01(S.SafeTimeShort);

        Set(EAction::Heal, S.bHealing ? 1.0f : S.bHasUsefulHeal ? 0.42f + 0.62f * Need - 0.1f * S.Aggression : 0.0f);
        Set(EAction::LootHealing, S.bHasUsefulHeal || !S.bArmed ? (S.Health < 50.0f && !S.bHasUsefulHeal ? 0.7f : 0.0f) : 0.3f + 0.6f * Need);
        Set(EAction::Bunker, S.bBunkering ? 0.74f : 0.0f);
        Set(EAction::Noise, S.bReactingToNoise ? 0.7f : S.bNoise && S.bArmed ? 0.55f + 0.18f * S.Aggression - 0.35f * Need : 0.0f);
        Set(EAction::Spoils, S.bSpoils ? (0.78f - 0.15f * Clamp01(S.DangerHere / 6.0f)) : 0.0f);
        // A chest gives a gun, ammo, materials and healing: worth less the better it is off.
        const float ChestWorth = S.bChestIsAmmo ? 0.42f : 0.55f + 0.33f * Gap + 0.16f * LackShield + (S.bChestHeard ? 0.14f : 0.0f);
        Set(EAction::Chest, S.bChestOpening ? 1.0f : S.ChestDistance < 0.0f ? 0.0f : ChestWorth * (0.5f + 0.5f * Nearness(S.ChestDistance, 1800.0f)) * DangerFactor(S.DangerAtChest, S.Aggression) * Hurry);
        const float LootWorth = S.LootWeight <= 0.42f ? 1.0f : S.LootWeight <= 0.47f ? 0.82f : S.LootWeight <= 0.62f ? 0.72f : S.LootWeight <= 0.85f ? 0.6f : S.LootWeight <= 1.05f ? 0.48f : 0.32f;
        Set(EAction::FloorLoot, S.LootDistance < 0.0f ? 0.0f : LootWorth * (0.5f + 0.65f * Nearness(S.LootDistance, 1300.0f)) * DangerFactor(S.DangerAtLoot, S.Aggression) * Hurry);
        Set(EAction::Chase, S.bArmed && S.SinceLostSight < 6.0f ? (0.72f + 0.2f * S.Aggression - 0.45f * Need) * (1.0f - S.SinceLostSight / 9.0f) : 0.0f);
        const float LackMaterials = Clamp01(1.0f - S.Materials / 450.0f);
        const float Harvest = !S.bArmed ? 0.0f : (0.29f + 0.26f * LackMaterials * LackMaterials + (S.Materials < 60.0f ? 0.1f : 0.0f) - (S.SinceLanded < 60.0f ? 0.15f : 0.0f)) * DangerFactor(S.DangerHere, S.Aggression) * Hurry;
        Set(EAction::Harvest, S.bHarvesting ? Harvest + 0.12f : Harvest);
        Set(EAction::HoldHeight, S.bLateHeight ? 0.52f - 0.1f * S.Aggression : 0.0f);
        // Not with the storm coming.
        Set(EAction::LookAbout, S.SafeTimeShort > 0.25f ? 0.0f : 0.36f);
        // The ones that take it somewhere, tried in this order when nothing near is worth it.
        Set(EAction::FarSearch, (0.24f + 0.2f * Gap + 0.06f * LackShield) * Hurry);
        Set(EAction::FarLoot, (0.2f + 0.2f * Gap) * Hurry);
        Set(EAction::FarHarvest, S.bArmed ? (0.1f + 0.22f * LackMaterials) * Hurry : 0.0f);
        Set(EAction::Hunt, S.bArmed ? (S.bGeared ? 0.3f + 0.12f * S.Aggression : 0.1f + 0.08f * S.Aggression) - 0.15f * Need : 0.0f);
        Set(EAction::Travel, 0.2f + 0.05f * Gap);
    }

    // ---- What it means to do in a fight ----------------------------------------------------------------------------------

    // One at a time, for some seconds: it chooses which of the fight's gestures come and which don't.
    enum class EPlan : uint8_t { Trade, Cover, Push, Flank, Height, Breach, Reset, Leave, Count };

    inline const wchar_t* NameOfPlan(EPlan Plan)
    {
        static const wchar_t* const Names[] = { L"echanger", L"couvert", L"pousser", L"contourner", L"hauteur", L"percer", L"recharger", L"fuir" };
        return Plan < EPlan::Count ? Names[static_cast<int>(Plan)] : L"aucun";
    }

    // Only what a player in its place would know: the enemy's health is a guess from its own hits.
    struct FFight
    {
        float Own = 100.0f;
        float TheirGuess = 130.0f;
        float Distance = 2000.0f;
        // The enemy's height over it.
        float Above = 0.0f;
        bool bSeen = true;
        // Behind a wall it could break.
        bool bWall = false;
        bool bInCover = false;
        bool bShotgun = false;
        bool bSnipers = false;
        bool bHeal = false;
        // 0 to 1.
        float Loaded = 1.0f;
        float Materials = 0.0f;
        float SinceHurt = 1e6f;
        bool bReeling = false;
        // It just did a lot of damage.
        bool bOpening = false;
        // Shots about: others may join.
        float Heat = 0.0f;
        float SafeTimeShort = 0.0f;
        float Aggression = 0.0f;
        float Skill = 0.5f;
    };

    inline void ScorePlans(const FFight& F, float (&Out)[static_cast<int>(EPlan::Count)])
    {
        const auto Set = [&Out](EPlan Plan, float Value) { Out[static_cast<int>(Plan)] = Value < 0.0f ? 0.0f : Value; };
        const float Lead = (std::max)(-1.0f, (std::min)(1.0f, (F.Own - F.TheirGuess) / 100.0f));
        const float Close = 1.0f / (1.0f + (F.Distance / 1500.0f) * (F.Distance / 1500.0f));
        const float Hurt = F.SinceHurt < 2.0f ? 1.0f : 0.0f;
        const float Empty = Clamp01(1.0f - F.Loaded / 0.4f);
        const float Weak = Clamp01((90.0f - F.Own) / 60.0f);
        const bool bHigh = F.Above > 250.0f;

        Set(EPlan::Trade, !F.bSeen ? 0.0f : 0.48f + 0.12f * Lead + 0.15f * Close - 0.14f * Hurt - 0.35f * Empty - 0.2f * Weak - (F.bSnipers ? 0.2f : 0.0f) - (bHigh ? 0.12f : 0.0f));
        Set(EPlan::Cover, F.Distance < 900.0f ? 0.08f : (F.bSeen ? 0.37f : 0.3f) - 0.18f * F.Aggression + 0.16f * Hurt + (F.bSnipers ? 0.2f : 0.0f) + (F.Distance > 3000.0f ? 0.1f : 0.0f) + (F.bInCover ? 0.08f : 0.0f) - (F.bOpening ? 0.12f : 0.0f));
        Set(EPlan::Push, F.Distance > 5000.0f || Empty > 0.5f ? 0.0f : 0.26f + 0.32f * Lead + 0.22f * F.Aggression + (F.bShotgun ? 0.2f * Close : 0.0f) + (F.bOpening ? 0.2f : 0.0f) + (F.TheirGuess < 35.0f ? 0.24f : 0.0f) - (F.Distance > 3000.0f ? 0.22f : 0.0f)
            - (F.Materials < 30.0f ? 0.08f : 0.0f) - 0.35f * Weak - 0.04f * (std::min)(F.Heat, 5.0f) - (bHigh ? 0.15f : 0.0f));
        Set(EPlan::Flank, F.Distance < 900.0f || F.Distance > 4500.0f ? 0.0f : (F.bSeen ? 0.24f : 0.5f) + 0.06f * F.Aggression + (bHigh ? 0.1f : 0.0f) - 0.3f * F.SafeTimeShort - 0.25f * Weak - 0.15f * Hurt);
        Set(EPlan::Height, F.Materials < 40.0f || F.Distance < 1300.0f || F.Distance > (bHigh ? 6000.0f : 3500.0f) || (!F.bSeen && !bHigh) ? 0.0f
            : 0.2f + (bHigh ? 0.25f : 0.0f) + 0.22f * F.Skill + 0.12f * Clamp01(F.Materials / 400.0f) - 0.35f * Weak - (F.bSnipers ? 0.15f : 0.0f));
        Set(EPlan::Breach, !F.bWall || F.Distance > 4000.0f ? 0.0f : 0.58f + 0.18f * F.Aggression + 0.15f * Lead - 0.35f * Weak - 0.35f * Empty);
        const float Heal = F.bHeal ? Clamp01((110.0f - F.Own) / 60.0f) : 0.0f;
        Set(EPlan::Reset, ((0.3f + 0.5f * Heal) * (Heal > 0.0f ? 1.0f : 0.0f) + 0.5f * Empty * (Heal > 0.0f ? 0.4f : 1.0f) + 0.22f * Weak + (F.bReeling ? 0.25f : 0.0f)) * (F.Distance < 800.0f ? 0.6f : 1.0f));
        Set(EPlan::Leave, F.Own > 50.0f || Lead > -0.35f ? 0.0f : 0.14f - 0.3f * Lead - 0.3f * F.Aggression + 0.05f * (std::min)(F.Heat, 4.0f) - (F.bHeal ? 0.12f : 0.0f) - (F.Distance < 800.0f ? 0.15f : 0.0f));
    }

    struct FPlanner
    {
        EPlan Current = EPlan::Count;
        float Since = 0.0f;
        float Until = 0.0f;
        // What went badly in this fight is tried less.
        int Fails[static_cast<int>(EPlan::Count)] = {};
        float Weights[static_cast<int>(EPlan::Count)] = { 1, 1, 1, 1, 1, 1, 1, 1 };

        void NewFight()
        {
            Current = EPlan::Count;
            Until = 0.0f;
            for (int& Times : Fails)
            {
                Times = 0;
            }
        }
        // How a plan went: the damage given and taken while it lasted.
        void Ended(float Given, float Taken, bool bCould)
        {
            // Behind its cover with nothing happening: something else next.
            const bool bIdle = Current == EPlan::Cover && Given < 1.0f && Taken < 1.0f;
            if (Current < EPlan::Count && (!bCould || bIdle || Taken > Given + 25.0f))
            {
                int& Times = Fails[static_cast<int>(Current)];
                // What it can't do at all here is put off further than what went badly.
                Times = (std::min)(Times + (bCould ? 1 : 2), 3);
            }
        }
        EPlan Choose(const FFight& Fight, float Now, FRng& Rng)
        {
            float Scores[static_cast<int>(EPlan::Count)];
            ScorePlans(Fight, Scores);
            // Not the same one each time in the same place: a misjudgement now and then, more for the weaker bots.
            const float Noise = 0.1f + 0.08f * (1.0f - Fight.Skill);
            int Best = 0;
            float Most = -1.0f;
            for (int Index = 0; Index < static_cast<int>(EPlan::Count); ++Index)
            {
                if (Scores[Index] <= 0.0f)
                {
                    continue;
                }
                float Value = Scores[Index] * Weights[Index] + Rng.Range(-Noise, Noise);
                for (int Times = 0; Times < Fails[Index]; ++Times)
                {
                    Value *= 0.65f;
                }
                // A way round or a push just made isn't made again at once.
                Value *= Index != static_cast<int>(Current) ? 1.0f : Current == EPlan::Leave ? 0.4f : Current == EPlan::Flank || Current == EPlan::Height || Current == EPlan::Reset ? 0.6f : 1.0f;
                if (Value > Most)
                {
                    Most = Value;
                    Best = Index;
                }
            }
            // Out of sight with nothing that fits: it holds its angle.
            Current = Most < 0.0f ? EPlan::Cover : static_cast<EPlan>(Best);
            Since = Now;
            static const float Least[] = { 1.8f, 2.8f, 3.0f, 3.5f, 4.0f, 4.0f, 4.0f, 4.5f };
            static const float More[] = { 2.0f, 3.0f, 2.5f, 3.0f, 3.5f, 3.0f, 3.5f, 2.5f };
            Until = Now + Least[static_cast<int>(Current)] + Rng.Unit() * More[static_cast<int>(Current)];
            return Current;
        }
    };

    // ---- Settings from a file --------------------------------------------------------------------------------------------

    // What a group of bots changes in the scores, to compare groups in one match.
    struct FTuning
    {
        std::string Name = "normal";
        bool bOldBrain = false;
        // Fights by plans (FPlanner), else by each gesture's own odds.
        bool bPlans = false;
        float PlanWeights[static_cast<int>(EPlan::Count)] = { 1, 1, 1, 1, 1, 1, 1, 1 };
        float Weights[static_cast<int>(EAction::Count)] = { 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1 };
        float Aggression = 0.0f;
        float Steadiness = 1.0f;

        void Apply(float (&Scores)[static_cast<int>(EAction::Count)]) const
        {
            for (int Index = 0; Index < static_cast<int>(EAction::Count); ++Index)
            {
                // At 1 it is in the middle of it (healing, a chest opening): that stays first.
                if (Scores[Index] < 1.0f)
                {
                    Scores[Index] = (std::min)(Scores[Index] * Weights[Index], 0.99f);
                }
            }
        }
    };

    struct FSettings
    {
        static constexpr int MaxGroups = 8;
        bool bAutoMatches = false;
        int Matches = 10;
        std::vector<FTuning> Groups;
        // Words it doesn't know, for the log.
        std::string Unknown;

        void Read(const std::string& Text)
        {
            static const char* const Names[] = { "soin", "soin_a_chercher", "abri", "bruit", "butin", "coffre", "sol", "poursuite", "recolte", "hauteur", "regarder", "coffre_loin", "sol_loin", "recolte_loin", "chasse", "voyage" };
            static_assert(sizeof(Names) / sizeof(Names[0]) == static_cast<size_t>(EAction::Count));
            const auto Trim = [](std::string Part)
            {
                const char* const Blank = " \t\r\xEF\xBB\xBF";
                const size_t First = Part.find_first_not_of(Blank);
                return First == std::string::npos ? std::string() : Part.substr(First, Part.find_last_not_of(Blank) - First + 1);
            };
            size_t At = 0;
            while (At < Text.size())
            {
                size_t End = Text.find('\n', At);
                End = End == std::string::npos ? Text.size() : End;
                std::string Line = Text.substr(At, End - At);
                At = End + 1;
                Line = Trim(Line.substr(0, Line.find('#')));
                if (Line.empty())
                {
                    continue;
                }
                const size_t Colon = Line.find(':');
                if (Line.compare(0, 7, "groupe ") == 0 && Colon != std::string::npos)
                {
                    if (Groups.size() >= static_cast<size_t>(MaxGroups))
                    {
                        Unknown += " [groupe en trop]";
                        continue;
                    }
                    FTuning Group;
                    Group.Name = Trim(Line.substr(7, Colon - 7)).substr(0, 23);
                    for (char& Letter : Group.Name)
                    {
                        Letter = Letter == ';' || static_cast<unsigned char>(Letter) < 32 || static_cast<unsigned char>(Letter) > 126 ? '_' : Letter;
                    }
                    std::string Rest = Line.substr(Colon + 1) + " ";
                    size_t Word = 0;
                    for (size_t Space = Rest.find_first_of(" \t", Word); Space != std::string::npos; Word = Space + 1, Space = Rest.find_first_of(" \t", Word))
                    {
                        const std::string Item = Rest.substr(Word, Space - Word);
                        if (Item.empty())
                        {
                            continue;
                        }
                        if (Item == "ancien_cerveau")
                        {
                            Group.bOldBrain = true;
                            continue;
                        }
                        if (Item == "plans")
                        {
                            Group.bPlans = true;
                            continue;
                        }
                        const size_t Equal = Item.find('=');
                        const std::string Key = Item.substr(0, Equal);
                        std::string Number = Equal == std::string::npos ? std::string() : Item.substr(Equal + 1);
                        std::replace(Number.begin(), Number.end(), ',', '.');
                        char* Stop = nullptr;
                        const float Value = std::strtof(Number.c_str(), &Stop);
                        bool bKnown = !Number.empty() && *Stop == 0 && std::isfinite(Value);
                        if (bKnown && Key == "agressivite")
                        {
                            Group.Aggression = (std::max)(-1.0f, (std::min)(1.0f, Value));
                        }
                        else if (bKnown && Key == "constance")
                        {
                            Group.Steadiness = (std::max)(0.0f, (std::min)(3.0f, Value));
                        }
                        else if (bKnown)
                        {
                            bKnown = false;
                            for (int Index = 0; Index < static_cast<int>(EAction::Count) && !bKnown; ++Index)
                            {
                                if (Key == Names[Index])
                                {
                                    Group.Weights[Index] = (std::max)(0.0f, (std::min)(3.0f, Value));
                                    bKnown = true;
                                }
                            }
                            for (int Index = 0; Index < static_cast<int>(EPlan::Count) && !bKnown; ++Index)
                            {
                                const std::wstring Name = NameOfPlan(static_cast<EPlan>(Index));
                                if (Key.size() == Name.size() && std::equal(Key.begin(), Key.end(), Name.begin(), [](char A, wchar_t B) { return static_cast<wchar_t>(A) == B; }))
                                {
                                    Group.PlanWeights[Index] = (std::max)(0.0f, (std::min)(3.0f, Value));
                                    bKnown = true;
                                }
                            }
                        }
                        if (!bKnown)
                        {
                            Unknown += " " + Item;
                        }
                    }
                    Groups.push_back(Group);
                    continue;
                }
                const size_t Equal = Line.find('=');
                const std::string Key = Trim(Line.substr(0, Equal));
                const std::string Value = Equal == std::string::npos ? std::string() : Trim(Line.substr(Equal + 1));
                if (Key == "parties_auto")
                {
                    bAutoMatches = Value == "oui";
                }
                else if (Key == "nombre_parties")
                {
                    Matches = (std::max)(1, (std::min)(1000, std::atoi(Value.c_str())));
                }
                else
                {
                    Unknown += " " + Key;
                }
            }
            if (Groups.empty())
            {
                Groups.push_back(FTuning());
            }
        }
    };

    // Keeps to what it is doing unless something is clearly better: the order to try the actions in.
    struct FChooser
    {
        EAction Current = EAction::Count;
        float Since = 0.0f;
        float Steadiness = 1.0f;
        // One that just turned out impossible isn't the first choice for a moment.
        float RefusedUntil[static_cast<int>(EAction::Count)] = {};
        // How many times running it was refused: asked less and less often.
        int Refusals[static_cast<int>(EAction::Count)] = {};

        void Order(const float (&Scores)[static_cast<int>(EAction::Count)], float Now, EAction (&Out)[static_cast<int>(EAction::Count)], float (&Final)[static_cast<int>(EAction::Count)]) const
        {
            constexpr int Count = static_cast<int>(EAction::Count);
            for (int Index = 0; Index < Count; ++Index)
            {
                Final[Index] = Scores[Index] * (Now < RefusedUntil[Index] ? 0.5f : 1.0f);
                if (Index == static_cast<int>(Current) && Scores[Index] > 0.0f)
                {
                    // Most in the first seconds, then a little.
                    Final[Index] += (Now - Since < 2.5f ? 0.16f : 0.07f) * Steadiness;
                }
                Out[Index] = static_cast<EAction>(Index);
            }
            std::stable_sort(Out, Out + Count, [&Final](EAction A, EAction B) { return Final[static_cast<int>(A)] > Final[static_cast<int>(B)]; });
        }
        void Took(EAction Action, float Now)
        {
            Refusals[static_cast<int>(Action)] = 0;
            if (Action != Current)
            {
                Current = Action;
                Since = Now;
            }
        }
        void Refused(EAction Action, float Now)
        {
            if (Action == Current)
            {
                Current = EAction::Count;
            }
            // A noise or a lost enemy doesn't wait: always soon again.
            int& Times = Refusals[static_cast<int>(Action)];
            const bool bBrief = Action == EAction::Noise || Action == EAction::Chase;
            RefusedUntil[static_cast<int>(Action)] = Now + (bBrief || Times == 0 ? 0.7f : Times == 1 ? 1.4f : 2.8f);
            Times = Times < 2 ? Times + 1 : 2;
        }
    };

    // ---- Where an enemy it doesn't see may be --------------------------------------------------------------------------

    struct FPoint
    {
        float X = 0.0f;
        float Y = 0.0f;
        float Z = 0.0f;
    };

    // 48 guesses, each a place and the way it moves. Those it would see are dropped, noises draw them.
    class FBelief
    {
    public:
        static constexpr int Count = 48;

        bool IsActive() const { return bActive; }
        void Stop() { bActive = false; }

        void Start(const FPoint& Place, float VelocityX, float VelocityY, float Spread, FRng& Rng)
        {
            bActive = true;
            bHasGuess = false;
            for (int Index = 0; Index < Count; ++Index)
            {
                FGuess& Guess = Guesses[Index];
                Guess.X = Place.X + Rng.Range(-Spread, Spread);
                Guess.Y = Place.Y + Rng.Range(-Spread, Spread);
                Guess.Z = Place.Z;
                Guess.Weight = 1.0f / Count;
                // Most stay behind what hid them or go on as they went.
                const float Roll = Rng.Unit();
                if (Roll < 0.4f)
                {
                    Guess.VX = 0.0f;
                    Guess.VY = 0.0f;
                }
                else if (Roll < 0.75f)
                {
                    Guess.VX = VelocityX;
                    Guess.VY = VelocityY;
                }
                else
                {
                    Turn(Guess, Rng);
                }
            }
        }

        // Blocked(From, To): something solid between. Seen(Point): it would see an enemy there.
        template <typename BlockedType, typename SeenType>
        void Update(float Seconds, FRng& Rng, BlockedType Blocked, SeenType Seen)
        {
            if (!bActive)
            {
                return;
            }
            float Total = 0.0f;
            for (FGuess& Guess : Guesses)
            {
                if (Rng.Unit() < Seconds / 2.5f)
                {
                    if (Rng.Unit() < 0.5f)
                    {
                        Guess.VX = 0.0f;
                        Guess.VY = 0.0f;
                    }
                    else
                    {
                        Turn(Guess, Rng);
                    }
                }
                const FPoint From{ Guess.X, Guess.Y, Guess.Z };
                const FPoint To{ Guess.X + Guess.VX * Seconds, Guess.Y + Guess.VY * Seconds, Guess.Z };
                if (std::fabs(Guess.VX) + std::fabs(Guess.VY) > 1.0f)
                {
                    if (Blocked(From, To))
                    {
                        Guess.VX = 0.0f;
                        Guess.VY = 0.0f;
                    }
                    else
                    {
                        Guess.X = To.X;
                        Guess.Y = To.Y;
                    }
                }
                // Not there, if it would see them; a glance misses one now and then.
                if (Seen(FPoint{ Guess.X, Guess.Y, Guess.Z }))
                {
                    Guess.Weight *= 0.12f;
                }
                Total += Guess.Weight;
            }
            if (Total < 0.04f)
            {
                // Nowhere it thought: farther off then, it can't say where.
                for (FGuess& Guess : Guesses)
                {
                    Guess.X += Rng.Range(-900.0f, 900.0f);
                    Guess.Y += Rng.Range(-900.0f, 900.0f);
                    Guess.Weight = 1.0f / Count;
                }
                bHasGuess = false;
                return;
            }
            Normalize(Total);
            Resample(Rng);
        }

        // Steps or a shot heard about there, Error off.
        void Hear(const FPoint& Place, float Error, FRng& Rng)
        {
            if (!bActive)
            {
                Start(Place, 0.0f, 0.0f, Error, Rng);
                return;
            }
            float Total = 0.0f;
            const float Two = 2.0f * Error * Error;
            for (int Index = 0; Index < Count; ++Index)
            {
                FGuess& Guess = Guesses[Index];
                // A third of them there outright: it may be somewhere it never thought of.
                if (Index % 3 == 0)
                {
                    Guess.X = Place.X + Rng.Range(-Error, Error);
                    Guess.Y = Place.Y + Rng.Range(-Error, Error);
                    Guess.Z = Place.Z;
                    Turn(Guess, Rng);
                    Guess.Weight = 1.0f / Count;
                }
                const float DX = Guess.X - Place.X;
                const float DY = Guess.Y - Place.Y;
                Guess.Weight *= std::exp(-(DX * DX + DY * DY) / Two) + 0.02f;
                Total += Guess.Weight;
            }
            Normalize(Total);
            Resample(Rng);
        }

        // The place it holds likeliest, kept until another is clearly likelier; how sure it is, 0 to 1.
        FPoint BestGuess(float* OutSureness = nullptr)
        {
            constexpr float Near = 450.0f;
            const auto Mass = [this](float X, float Y)
            {
                float Sum = 0.0f;
                for (const FGuess& Guess : Guesses)
                {
                    const float DX = Guess.X - X;
                    const float DY = Guess.Y - Y;
                    Sum += DX * DX + DY * DY < Near * Near ? Guess.Weight : 0.0f;
                }
                return Sum;
            };
            float BestMass = -1.0f;
            const FGuess* Best = &Guesses[0];
            for (const FGuess& Guess : Guesses)
            {
                if (const float Here = Mass(Guess.X, Guess.Y); Here > BestMass)
                {
                    BestMass = Here;
                    Best = &Guess;
                }
            }
            float X = Best->X;
            float Y = Best->Y;
            if (bHasGuess)
            {
                if (const float Kept = Mass(Last.X, Last.Y); Kept > 0.65f * BestMass)
                {
                    X = Last.X;
                    Y = Last.Y;
                    BestMass = Kept;
                }
            }
            // The middle of the guesses about it.
            float SumX = 0.0f;
            float SumY = 0.0f;
            float SumZ = 0.0f;
            float Sum = 0.0f;
            for (const FGuess& Guess : Guesses)
            {
                const float DX = Guess.X - X;
                const float DY = Guess.Y - Y;
                if (DX * DX + DY * DY < Near * Near)
                {
                    SumX += Guess.X * Guess.Weight;
                    SumY += Guess.Y * Guess.Weight;
                    SumZ += Guess.Z * Guess.Weight;
                    Sum += Guess.Weight;
                }
            }
            Last = Sum > 0.0f ? FPoint{ SumX / Sum, SumY / Sum, SumZ / Sum } : FPoint{ X, Y, Best->Z };
            bHasGuess = true;
            if (OutSureness)
            {
                *OutSureness = Clamp01(BestMass);
            }
            return Last;
        }

    private:
        struct FGuess
        {
            float X = 0.0f;
            float Y = 0.0f;
            float Z = 0.0f;
            float VX = 0.0f;
            float VY = 0.0f;
            float Weight = 0.0f;
        };

        static void Turn(FGuess& Guess, FRng& Rng)
        {
            const float Angle = Rng.Range(0.0f, 6.2831853f);
            const float Speed = Rng.Range(150.0f, 550.0f);
            Guess.VX = std::cos(Angle) * Speed;
            Guess.VY = std::sin(Angle) * Speed;
        }
        void Normalize(float Total)
        {
            for (FGuess& Guess : Guesses)
            {
                Guess.Weight = Total > 1e-9f ? Guess.Weight / Total : 1.0f / Count;
            }
        }
        void Resample(FRng& Rng)
        {
            float Squares = 0.0f;
            for (const FGuess& Guess : Guesses)
            {
                Squares += Guess.Weight * Guess.Weight;
            }
            if (Squares * Count < 2.0f)
            {
                return;
            }
            FGuess Old[Count];
            std::copy(Guesses, Guesses + Count, Old);
            float Mark = Rng.Unit() / Count;
            float Sum = Old[0].Weight;
            int From = 0;
            for (int Index = 0; Index < Count; ++Index)
            {
                while (Mark > Sum && From < Count - 1)
                {
                    Sum += Old[++From].Weight;
                }
                Guesses[Index] = Old[From];
                Guesses[Index].X += Rng.Range(-40.0f, 40.0f);
                Guesses[Index].Y += Rng.Range(-40.0f, 40.0f);
                Guesses[Index].Weight = 1.0f / Count;
                Mark += 1.0f / Count;
            }
        }

        FGuess Guesses[Count];
        FPoint Last;
        bool bActive = false;
        bool bHasGuess = false;
    };

    // ---- How dangerous each place is -----------------------------------------------------------------------------------

    // The island in squares of 10 m, one map for all the bots: recent shots and hits (fading, half gone in 25 s), how open the
    // ground is and how high.
    class FDangerMap
    {
    public:
        static constexpr int Size = 300;
        static constexpr float CellSize = 1000.0f;

        FDangerMap() : Cells(static_cast<size_t>(Size) * Size) {}

        void Reset()
        {
            std::fill(Cells.begin(), Cells.end(), FCell());
            Wanted.clear();
        }
        size_t Bytes() const { return Cells.capacity() * sizeof(FCell); }

        void AddHeat(float X, float Y, float Amount, float Now)
        {
            int CX = 0;
            int CY = 0;
            if (!CellOf(X, Y, CX, CY))
            {
                return;
            }
            for (int DY = -2; DY <= 2; ++DY)
            {
                for (int DX = -2; DX <= 2; ++DX)
                {
                    if (FCell* const Cell = At(CX + DX, CY + DY))
                    {
                        const float Share = 1.0f / (1.0f + static_cast<float>(DX * DX + DY * DY));
                        Cell->Heat = (std::min)(HeatOf(*Cell, Now) + Amount * Share, 12.0f);
                        Cell->HeatTime = Now;
                    }
                }
            }
        }
        float Heat(float X, float Y, float Now) const
        {
            int CX = 0;
            int CY = 0;
            return CellOf(X, Y, CX, CY) ? HeatOf(Cells[Index(CX, CY)], Now) : 0.0f;
        }
        // Seen from all round (1) to closed in (0); not looked at yet: 0.5.
        float Openness(float X, float Y) const
        {
            int CX = 0;
            int CY = 0;
            const FCell* const Cell = CellOf(X, Y, CX, CY) ? &Cells[Index(CX, CY)] : nullptr;
            return Cell && Cell->bKnown ? static_cast<float>(Cell->Open) / 255.0f : 0.5f;
        }

        // The next square somebody asked about and that isn't known: its middle.
        bool NextToLookAt(float& OutX, float& OutY)
        {
            while (!Wanted.empty())
            {
                const int Next = Wanted.back();
                Wanted.pop_back();
                Cells[static_cast<size_t>(Next)].bAsked = false;
                if (!Cells[static_cast<size_t>(Next)].bKnown)
                {
                    OutX = MiddleOf(Next % Size);
                    OutY = MiddleOf(Next / Size);
                    return true;
                }
            }
            return false;
        }
        void SetLook(float X, float Y, float Open, float GroundZ, bool bGround)
        {
            int CX = 0;
            int CY = 0;
            if (CellOf(X, Y, CX, CY))
            {
                FCell& Cell = Cells[Index(CX, CY)];
                Cell.bKnown = true;
                Cell.bGround = bGround;
                Cell.Open = static_cast<uint8_t>(Clamp01(Open) * 255.0f);
                Cell.Ground = static_cast<int16_t>((std::max)(-32000.0f, (std::min)(32000.0f, GroundZ / 10.0f)));
            }
        }

        // A way From To that keeps off open ground and out of fights: its point some 40 m on. False when the straight way is
        // about as good (most often), or To is near or out of reach of the search.
        bool SaferLeg(const FPoint& From, const FPoint& To, float Care, float Now, FPoint& OutLeg)
        {
            constexpr int Half = 32;
            constexpr int Side = Half * 2 + 1;
            int FX = 0;
            int FY = 0;
            if (!CellOf(From.X, From.Y, FX, FY))
            {
                return false;
            }
            float DX = To.X - From.X;
            float DY = To.Y - From.Y;
            const float Length = std::sqrt(DX * DX + DY * DY);
            if (Length < 5000.0f)
            {
                return false;
            }
            // Towards it as far as the search goes.
            const float Reach = (std::min)(Length, 26000.0f);
            int TX = 0;
            int TY = 0;
            if (!CellOf(From.X + DX / Length * Reach, From.Y + DY / Length * Reach, TX, TY))
            {
                return false;
            }
            const auto Local = [&](int X, int Y) { return (Y - FY + Half) * Side + (X - FX + Half); };
            Best.assign(static_cast<size_t>(Side) * Side, 1e9f);
            Parent.assign(static_cast<size_t>(Side) * Side, -1);
            // The cost of a square to cross.
            const auto Cost = [&](int X, int Y) -> float
            {
                FCell* const Cell = At(X, Y);
                if (!Cell)
                {
                    return 50.0f;
                }
                Ask(X, Y);
                const float Open = Cell->bKnown ? static_cast<float>(Cell->Open) / 255.0f : 0.5f;
                return 1.0f + Care * (1.6f * Open * Open + 0.9f * (std::min)(HeatOf(*Cell, Now), 6.0f)) + (Cell->bKnown && !Cell->bGround ? 20.0f : 0.0f);
            };
            const auto Step = [&](int AX, int AY, int BX, int BY) -> float
            {
                const FCell* const A = At(AX, AY);
                const FCell* const B = At(BX, BY);
                // A cliff between two squares.
                const float Rise = A && B && A->bKnown && B->bKnown ? std::fabs(static_cast<float>(B->Ground) - static_cast<float>(A->Ground)) * 10.0f : 0.0f;
                return Cost(BX, BY) * (AX != BX && AY != BY ? 1.4142f : 1.0f) + (Rise > 900.0f ? 25.0f : Rise > 500.0f ? 2.0f : 0.0f);
            };
            using FNode = std::pair<float, int>;
            std::priority_queue<FNode, std::vector<FNode>, std::greater<FNode>> Open;
            const auto Left = [&](int X, int Y) { return std::sqrt(static_cast<float>((X - TX) * (X - TX) + (Y - TY) * (Y - TY))); };
            Best[static_cast<size_t>(Local(FX, FY))] = 0.0f;
            Open.push({ Left(FX, FY), Local(FX, FY) });
            const int Goal = Local(TX, TY);
            bool bFound = false;
            while (!Open.empty())
            {
                const FNode Node = Open.top();
                Open.pop();
                if (Node.second == Goal)
                {
                    bFound = true;
                    break;
                }
                const int X = Node.second % Side - Half + FX;
                const int Y = Node.second / Side - Half + FY;
                const float Here = Best[static_cast<size_t>(Node.second)];
                if (Node.first > Here + Left(X, Y) + 0.01f)
                {
                    continue;
                }
                for (int NY = Y - 1; NY <= Y + 1; ++NY)
                {
                    for (int NX = X - 1; NX <= X + 1; ++NX)
                    {
                        if ((NX == X && NY == Y) || std::abs(NX - FX) > Half || std::abs(NY - FY) > Half)
                        {
                            continue;
                        }
                        const float There = Here + Step(X, Y, NX, NY);
                        const size_t Next = static_cast<size_t>(Local(NX, NY));
                        if (There < Best[Next] - 1e-4f)
                        {
                            Best[Next] = There;
                            Parent[Next] = Node.second;
                            Open.push({ There + Left(NX, NY), static_cast<int>(Next) });
                        }
                    }
                }
            }
            if (!bFound)
            {
                return false;
            }
            // The straight way's cost, square by square.
            float Straight = 0.0f;
            {
                int X = FX;
                int Y = FY;
                while (X != TX || Y != TY)
                {
                    const int PX = X;
                    const int PY = Y;
                    const float Remaining = Left(X, Y);
                    X += static_cast<int>(std::lround(static_cast<float>(TX - X) / Remaining));
                    Y += static_cast<int>(std::lround(static_cast<float>(TY - Y) / Remaining));
                    if (X == PX && Y == PY)
                    {
                        break;
                    }
                    Straight += Step(PX, PY, X, Y);
                }
            }
            if (Best[static_cast<size_t>(Goal)] > 0.82f * Straight)
            {
                return false;
            }
            std::vector<int>& Way = Route;
            Way.clear();
            for (int Node = Goal; Node >= 0; Node = Parent[static_cast<size_t>(Node)])
            {
                Way.push_back(Node);
            }
            // Way runs from the goal back to the start.
            const int Leg = Way[Way.size() > 5 ? Way.size() - 5 : 0];
            OutLeg.X = MiddleOf(Leg % Side - Half + FX);
            OutLeg.Y = MiddleOf(Leg / Side - Half + FY);
            const FCell* const Cell = At(Leg % Side - Half + FX, Leg / Side - Half + FY);
            OutLeg.Z = Cell && Cell->bKnown && Cell->bGround ? static_cast<float>(Cell->Ground) * 10.0f + 96.0f : From.Z;
            return true;
        }

    private:
        struct FCell
        {
            float Heat = 0.0f;
            float HeatTime = 0.0f;
            int16_t Ground = 0;
            uint8_t Open = 128;
            bool bKnown : 1;
            bool bGround : 1;
            bool bAsked : 1;
            FCell() : bKnown(false), bGround(false), bAsked(false) {}
        };

        static size_t Index(int X, int Y) { return static_cast<size_t>(Y) * Size + static_cast<size_t>(X); }
        static float MiddleOf(int Cell) { return (static_cast<float>(Cell - Size / 2) + 0.5f) * CellSize; }
        static bool CellOf(float X, float Y, int& OutX, int& OutY)
        {
            OutX = static_cast<int>(std::floor(X / CellSize)) + Size / 2;
            OutY = static_cast<int>(std::floor(Y / CellSize)) + Size / 2;
            return OutX >= 0 && OutX < Size && OutY >= 0 && OutY < Size;
        }
        FCell* At(int X, int Y) { return X >= 0 && X < Size && Y >= 0 && Y < Size ? &Cells[Index(X, Y)] : nullptr; }
        static float HeatOf(const FCell& Cell, float Now) { return Cell.Heat <= 0.0f ? 0.0f : Cell.Heat * std::exp2(-(Now - Cell.HeatTime) / 25.0f); }
        void Ask(int X, int Y)
        {
            FCell& Cell = Cells[Index(X, Y)];
            if (!Cell.bKnown && !Cell.bAsked && Wanted.size() < 6000)
            {
                Cell.bAsked = true;
                Wanted.push_back(static_cast<int>(Index(X, Y)));
            }
        }

        std::vector<FCell> Cells;
        std::vector<int> Wanted;
        // The search's own, kept between searches.
        std::vector<float> Best;
        std::vector<int> Parent;
        std::vector<int> Route;
    };

    // ---- Round what stands in its way ----------------------------------------------------------------------------------

    // A short way round the furniture, an open door's leaf, a crate: a search over a 40 cm grid about the bot, whose steps are
    // only tried as the search comes to them. Walk(From, X, Y, OutZ): it can take that step, and the ground's height there.
    class FLocalRoute
    {
    public:
        static constexpr float Step = 40.0f;
        static constexpr int Reach = 24;
        static constexpr int Side = Reach * 2 + 1;

        int Walks = 0;

        template <typename WalkType>
        bool Find(const FPoint& Start, const FPoint& Goal, int MostWalks, WalkType Walk, std::vector<FPoint>& Out)
        {
            Out.clear();
            Walks = 0;
            Nodes.assign(static_cast<size_t>(Side * Side), FNode());
            struct FTry
            {
                float Total;
                float Cost;
                int Node;
                int From;
            };
            const auto Later = [](const FTry& A, const FTry& B) { return A.Total > B.Total; };
            std::priority_queue<FTry, std::vector<FTry>, decltype(Later)> Open(Later);
            const auto PlaceOf = [&](int Node) { return FPoint{ Start.X + static_cast<float>(Node % Side - Reach) * Step, Start.Y + static_cast<float>(Node / Side - Reach) * Step, Start.Z }; };
            const auto Left = [&](int Node)
            {
                const FPoint Place = PlaceOf(Node);
                return std::sqrt((Place.X - Goal.X) * (Place.X - Goal.X) + (Place.Y - Goal.Y) * (Place.Y - Goal.Y));
            };
            const int First = Reach * Side + Reach;
            const float Whole = Left(First);
            int Best = First;
            float BestLeft = Whole;
            Open.push({ Whole, 0.0f, First, -1 });
            while (!Open.empty() && Walks < MostWalks)
            {
                const FTry Try = Open.top();
                Open.pop();
                FNode& Node = Nodes[static_cast<size_t>(Try.Node)];
                if (Node.bDone)
                {
                    continue;
                }
                FPoint Place = PlaceOf(Try.Node);
                if (Try.From >= 0)
                {
                    FPoint From = PlaceOf(Try.From);
                    From.Z = Nodes[static_cast<size_t>(Try.From)].Z;
                    ++Walks;
                    float Ground = From.Z;
                    if (!Walk(From, Place.X, Place.Y, Ground))
                    {
                        continue;
                    }
                    Place.Z = Ground;
                }
                Node.bDone = true;
                Node.Z = Place.Z;
                Node.From = Try.From;
                const float Now = Left(Try.Node);
                if (Now < BestLeft)
                {
                    BestLeft = Now;
                    Best = Try.Node;
                }
                if (Now <= Step * 0.8f)
                {
                    break;
                }
                const int X = Try.Node % Side;
                const int Y = Try.Node / Side;
                for (int DY = -1; DY <= 1; ++DY)
                {
                    for (int DX = -1; DX <= 1; ++DX)
                    {
                        const int NX = X + DX;
                        const int NY = Y + DY;
                        if ((DX == 0 && DY == 0) || NX < 0 || NY < 0 || NX >= Side || NY >= Side)
                        {
                            continue;
                        }
                        const int Next = NY * Side + NX;
                        if (!Nodes[static_cast<size_t>(Next)].bDone)
                        {
                            const float Cost = Try.Cost + (DX != 0 && DY != 0 ? 1.4142f : 1.0f) * Step;
                            Open.push({ Cost + Left(Next) * 1.15f, Cost, Next, Try.Node });
                        }
                    }
                }
            }
            // There, or as near as the thing it stands by lets it.
            if (Best == First || (BestLeft > Step * 0.8f && (BestLeft > 170.0f || Whole - BestLeft < 90.0f)))
            {
                return false;
            }
            std::vector<FPoint> Way;
            for (int Node = Best; Node >= 0; Node = Nodes[static_cast<size_t>(Node)].From)
            {
                FPoint Place = PlaceOf(Node);
                Place.Z = Nodes[static_cast<size_t>(Node)].Z;
                Way.push_back(Place);
            }
            std::reverse(Way.begin(), Way.end());
            // Straight where it can: a player cuts the corners.
            const auto Straight = [&](const FPoint& A, const FPoint& B)
            {
                const float Length = std::sqrt((B.X - A.X) * (B.X - A.X) + (B.Y - A.Y) * (B.Y - A.Y));
                const int Steps = (std::max)(1, static_cast<int>(std::ceil(Length / 50.0f)));
                FPoint At = A;
                for (int Index = 1; Index <= Steps; ++Index)
                {
                    const float Share = static_cast<float>(Index) / static_cast<float>(Steps);
                    const float X = A.X + (B.X - A.X) * Share;
                    const float Y = A.Y + (B.Y - A.Y) * Share;
                    float Ground = At.Z;
                    ++Walks;
                    if (!Walk(At, X, Y, Ground))
                    {
                        return false;
                    }
                    At = FPoint{ X, Y, Ground };
                }
                return true;
            };
            size_t At = 0;
            int Tests = 0;
            while (At + 1 < Way.size())
            {
                size_t Next = At + 1;
                for (size_t Far = Way.size() - 1; Far > At + 1 && Tests < 14 && Walks < MostWalks + 70; Far = At + 1 + (Far - At - 1) / 2)
                {
                    ++Tests;
                    if (Straight(Way[At], Way[Far]))
                    {
                        Next = Far;
                        break;
                    }
                }
                Out.push_back(Way[Next]);
                At = Next;
            }
            return !Out.empty();
        }

    private:
        struct FNode
        {
            bool bDone = false;
            float Z = 0.0f;
            int From = -1;
        };
        std::vector<FNode> Nodes;
    };

    // ---- The journal ---------------------------------------------------------------------------------------------------

    // What the bots decided, for how long and why: a CSV file, and figures for the log. By group.
    class FJournal
    {
    public:
        struct FFigures
        {
            int Decisions = 0;
            // Back to what it did before the last change, within two seconds.
            int Flips = 0;
            float Seconds = 0.0f;
            int Kills = 0;
            int Out = 0;
            float PlaceSum = 0.0f;
            int Bots = 0;
            float Damage = 0.0f;
            // Of those in the match, every ten seconds.
            int Samples = 0;
            double Materials = 0.0;
            double Shield = 0.0;
            double Guns = 0.0;
            // Gave up on something it couldn't get to.
            int Stalls = 0;
            // Walls and things broken because they were in the way, doors taken on purpose, ways round furniture.
            int Breaks = 0;
            int Doors = 0;
            int Rounds = 0;
            int Containers = 0;
        };
        // One a group (FSettings::Groups).
        FFigures Figures[FSettings::MaxGroups];

        void Open(const std::wstring& Path)
        {
            Close();
            Written = 0;
#ifdef _WIN32
            if (_wfopen_s(&File, Path.c_str(), L"wb") != 0)
            {
                File = nullptr;
            }
#else
            File = std::fopen(std::string(Path.begin(), Path.end()).c_str(), "wb");
#endif
            Buffer.reserve(64 * 1024);
            Buffer = "temps;bot;groupe;action;duree;ensuite;vie;bouclier;armes;materiaux;danger;x;y;choix\n";
        }
        void Add(const char* Line, size_t Length)
        {
            // 20 MB at most a match.
            if (File && Written + Buffer.size() < 20u * 1024u * 1024u)
            {
                Buffer.append(Line, Length);
                if (Buffer.size() > 48u * 1024u)
                {
                    Flush();
                }
            }
        }
        void Flush()
        {
            if (File && !Buffer.empty())
            {
                std::fwrite(Buffer.data(), 1, Buffer.size(), File);
                std::fflush(File);
                Written += Buffer.size();
            }
            Buffer.clear();
        }
        void Close()
        {
            Flush();
            if (File)
            {
                std::fclose(File);
                File = nullptr;
            }
            for (FFigures& Figure : Figures)
            {
                Figure = FFigures();
            }
        }
        bool IsOpen() const { return File != nullptr; }
        ~FJournal() { Close(); }

    private:
        std::FILE* File = nullptr;
        std::string Buffer;
        size_t Written = 0;
    };
}
