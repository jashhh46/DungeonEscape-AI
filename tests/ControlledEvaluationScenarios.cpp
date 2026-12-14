#include "ai/behaviour_tree/BehaviourTree.hpp"
#include "ai/enemies/ArcherCombat.hpp"
#include "ai/enemies/ArcherDecision.hpp"
#include "ai/enemies/ArcherPathfinding.hpp"
#include "ai/enemies/OgreCombat.hpp"
#include "ai/enemies/OgreDecision.hpp"
#include "ai/enemies/OgrePathfinding.hpp"
#include "ai/enemies/OgrePhase.hpp"
#include "ai/enemies/OgreSummoning.hpp"
#include "ai/enemies/SkeletonCombat.hpp"
#include "ai/enemies/SkeletonDecision.hpp"
#include "ai/enemies/SkeletonPathfinding.hpp"
#include "ai/enemies/SummonedGoblinAI.hpp"
#include "ai/navigation/GridCollision.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <map>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

namespace
{
    constexpr float tileSize = 128.f;
    constexpr float deltaTime = 0.05f;
    constexpr int trialsPerScenario = 10;
    constexpr int maximumSteps = 1800;
    using Grid = std::vector<std::vector<int>>;

    enum class Scenario
    {
        SkeletonOpen,
        SkeletonObstacle,
        ArcherApproach,
        ArcherRetreat,
        ArcherRangedAttack,
        ArcherReposition,
        OgreOpen,
        OgreObstacle,
        OgreAttackHit,
        OgreAttackMiss,
        OgreRecovery,
        OgrePhaseTwoSummon,
        MeleeGoblinA,
        MeleeGoblinB,
        CasterPredictiveAim
    };

    struct ScenarioSpec
    {
        Scenario id;
        const char* enemy;
        const char* name;
        const char* criterion;
    };

    constexpr std::array<ScenarioSpec, 15> scenarioSpecs{{
        { Scenario::SkeletonOpen, "Skeleton Guard", "skeleton_open_chase",
          "Tree selects Attack at 60 units or less with clear line of sight." },
        { Scenario::SkeletonObstacle, "Skeleton Guard", "skeleton_obstacle_chase",
          "Tree reaches Attack range with clear line of sight after the fixed wall detour." },
        { Scenario::ArcherApproach, "Goblin Archer", "archer_approach",
          "Starts in Approach and reaches RangedAttack at 180-450 units with clear line of sight." },
        { Scenario::ArcherRetreat, "Goblin Archer", "archer_retreat",
          "Starts in Retreat, moves away, then reaches RangedAttack at 180-450 units." },
        { Scenario::ArcherRangedAttack, "Goblin Archer", "archer_ranged_attack",
          "Tree selects RangedAttack at 180-450 units with clear line of sight and no movement." },
        { Scenario::ArcherReposition, "Goblin Archer", "archer_reposition",
          "Starts with blocked sight in preferred range, moves to clear sight, then selects RangedAttack." },
        { Scenario::OgreOpen, "Dungeon Ogre", "ogre_open_pursuit",
          "Tree reaches HeavyAttack range at 85 units or less with clear line of sight." },
        { Scenario::OgreObstacle, "Dungeon Ogre", "ogre_obstacle_pursuit",
          "Tree reaches HeavyAttack range with clear line of sight after the fixed wall detour." },
        { Scenario::OgreAttackHit, "Dungeon Ogre", "ogre_attack_hit",
          "The actual impact applies 20 damage while the Player is within 85 units and visible." },
        { Scenario::OgreAttackMiss, "Dungeon Ogre", "ogre_attack_miss",
          "Player leaves 85-unit range before impact and takes no damage." },
        { Scenario::OgreRecovery, "Dungeon Ogre", "ogre_recovery_completion",
          "Recovery lasts at least 1.5 seconds; Chase begins only after Recovery completes." },
        { Scenario::OgrePhaseTwoSummon, "Dungeon Ogre", "ogre_phase_two_summon",
          "At 55 HP, the real tree selects Summon after an active attack cycle, spawns exactly three safe Goblins, then resumes Phase 2 Chase." },
        { Scenario::MeleeGoblinA, "Melee Goblin A", "melee_goblin_a_chase_attack",
          "Independent Goblin A tree and A* movement reach and land a real 5-damage melee hit." },
        { Scenario::MeleeGoblinB, "Melee Goblin B", "melee_goblin_b_attack",
          "Independent Goblin B tree selects Attack in range and its real combat update applies one 5-damage hit." },
        { Scenario::CasterPredictiveAim, "Goblin Caster", "goblin_caster_predictive_fireball",
          "Real Caster tree selects RangedAttack, estimates Player velocity, releases one predicted fireball and applies one real hit." }
    }};

    struct SearchCounts
    {
        std::uint64_t calls = 0;
        std::uint64_t successes = 0;
        std::uint64_t failures = 0;
        std::uint64_t cpuMicroseconds = 0;
    };

    struct TrialResult
    {
        std::string sessionId;
        int trial = 0;
        std::string enemy;
        std::string scenario;
        std::string criterion;
        std::string initialAction;
        std::string finalAction;
        bool success = false;
        bool initialLineOfSight = false;
        bool finalLineOfSight = false;
        double elapsedSeconds = 0.0;
        float initialDistance = 0.f;
        float finalDistance = 0.f;
        float movementDistance = 0.f;
        SearchCounts searches;
        std::uint64_t behaviourTreeTicks = 0;
        std::uint64_t behaviourTreeCpuNanoseconds = 0;
        std::uint64_t behaviourTreeMaxNanoseconds = 0;
        int attackAttempts = 0;
        int hits = 0;
        int misses = 0;
        int recoveries = 0;
        double recoveryDurationSeconds = 0.0;
        std::string actionTrace;
        int actionChanges = 0;
        int summonActivations = 0;
        int goblinsSpawned = 0;
        int projectilesReleased = 0;
        float predictionError = 0.f;
        float knockbackDistance = 0.f;
        std::string lastObservedAction;
    };

    Grid makeFloor()
    {
        constexpr int columns = 16;
        constexpr int rows = 10;
        Grid grid(rows, std::vector<int>(columns, 0));
        for (int row = 0; row < rows; ++row)
        {
            grid[row][0] = 1;
            grid[row][columns - 1] = 1;
        }
        for (int column = 0; column < columns; ++column)
        {
            grid[0][column] = 1;
            grid[rows - 1][column] = 1;
        }
        return grid;
    }

    void addDetourWall(Grid& grid)
    {
        // A short vertical barrier leaves a walkable route above and below it.
        for (int row = 4; row <= 6; ++row)
            grid[row][5] = 1;
    }

    void addArcherSightWall(Grid& grid)
    {
        grid[5][6] = 1;
    }

    bool isWalkable(const Grid& grid, ai::GridCell cell)
    {
        return cell.row >= 0 && cell.row < static_cast<int>(grid.size()) &&
            cell.column >= 0 && cell.column < static_cast<int>(grid[0].size()) &&
            grid[cell.row][cell.column] == 0;
    }

    sf::Vector2f groundAt(int column, int row)
    {
        return { (static_cast<float>(column) + 0.5f) * tileSize,
            static_cast<float>(row) * tileSize + ai::ogreNavigationGroundOffset };
    }

    template <typename Walkable>
    bool canOccupy(sf::Vector2f ground, float width, float height,
        const Grid& grid, Walkable walkable)
    {
        return ai::isFootprintClear(ground, width, height, grid, tileSize, walkable);
    }

    template <typename CanOccupy>
    bool clearSight(sf::Vector2f from, sf::Vector2f to, CanOccupy canOccupyPoint)
    {
        return ai::hasClearLineOfSight(from, to, canOccupyPoint, 12.f);
    }

    std::string actionName(ai::EnemyContext::Action action)
    {
        using Action = ai::EnemyContext::Action;
        switch (action)
        {
        case Action::Idle: return "Idle";
        case Action::Chase: return "Chase";
        case Action::Attack: return "Attack";
        case Action::Retreat: return "Retreat";
        case Action::Approach: return "Approach";
        case Action::RangedAttack: return "RangedAttack";
        case Action::Reposition: return "Reposition";
        case Action::HeavyAttack: return "HeavyAttack";
        case Action::Recovery: return "Recovery";
        case Action::Summon: return "Summon";
        default: return "Other";
        }
    }

    template <typename Tick>
    void measuredTick(TrialResult& result, Tick tick)
    {
        const auto start = std::chrono::steady_clock::now();
        tick();
        const auto duration = static_cast<std::uint64_t>(
            std::chrono::duration_cast<std::chrono::nanoseconds>(
                std::chrono::steady_clock::now() - start).count());
        ++result.behaviourTreeTicks;
        result.behaviourTreeCpuNanoseconds += duration;
        result.behaviourTreeMaxNanoseconds = std::max(
            result.behaviourTreeMaxNanoseconds, duration);
    }

    void observeAction(TrialResult& result, ai::EnemyContext::Action action)
    {
        const std::string name = actionName(action);
        if (name == result.lastObservedAction)
            return;
        if (!result.actionTrace.empty())
            result.actionTrace += ">";
        result.actionTrace += name;
        result.lastObservedAction = name;
        ++result.actionChanges;
    }

    auto searchObserver(TrialResult& result)
    {
        return [&result](bool found, std::uint64_t cpuMicroseconds)
        {
            ++result.searches.calls;
            if (found)
                ++result.searches.successes;
            else
                ++result.searches.failures;
            result.searches.cpuMicroseconds += cpuMicroseconds;
        };
    }

    TrialResult makeResult(const ScenarioSpec& spec, int trial)
    {
        TrialResult result;
        result.trial = trial;
        result.enemy = spec.enemy;
        result.scenario = spec.name;
        result.criterion = spec.criterion;
        return result;
    }

    TrialResult runSkeletonPursuit(const ScenarioSpec& spec, int trial, bool obstacle)
    {
        TrialResult result = makeResult(spec, trial);
        Grid grid = makeFloor();
        if (obstacle)
            addDetourWall(grid);
        const auto footprintClear = [&grid](sf::Vector2f position)
        {
            return canOccupy(position, 28.f, 18.f, grid,
                [&grid](int tile) { return tile == 0; });
        };
        const auto cellWalkable = [&grid, &footprintClear](ai::GridCell cell)
        {
            return isWalkable(grid, cell) && footprintClear(ai::gridCellWaypoint(
                cell, tileSize, 104.f));
        };
        const auto rayClear = [&grid](sf::Vector2f point)
        {
            return canOccupy(point, 1.f, 1.f, grid,
                [&grid](int tile) { return tile == 0; });
        };

        ai::EnemyContext context;
        context.enemyPosition = obstacle ? sf::Vector2f{ 576.f, 744.f }
                                         : sf::Vector2f{ 448.f, 744.f };
        context.playerPosition = obstacle ? sf::Vector2f{ 820.f, 744.f }
                                          : sf::Vector2f{ 750.f, 744.f };
        context.detectionRange = 375.f;
        context.attackRange = 60.f;
        context.attackRangeBuffer = 10.f;
        context.moveSpeed = ai::skeletonMoveSpeed;
        result.initialDistance = ai::distanceBetween(context.enemyPosition, context.playerPosition);
        result.initialLineOfSight = clearSight(context.enemyPosition, context.playerPosition, rayClear);
        const sf::Vector2f start = context.enemyPosition;
        ai::BehaviourTree tree;
        ai::buildSkeletonBehaviourTree(tree);
        ai::SkeletonPathState path;

        for (int step = 0; step < maximumSteps; ++step)
        {
            ai::updateSkeletonVisibility(context);
            context.hasLineOfSight = clearSight(context.enemyPosition,
                context.playerPosition, rayClear);
            measuredTick(result, [&] { tree.tick(context, deltaTime); });
            observeAction(result, context.currentAction);
            if (result.initialAction.empty())
                result.initialAction = actionName(context.currentAction);

            const float distance = ai::distanceBetween(context.enemyPosition,
                context.playerPosition);
            if (context.currentAction == ai::EnemyContext::Action::Attack &&
                distance <= context.attackRange && context.hasLineOfSight)
            {
                result.success = true;
                result.elapsedSeconds = (step + 1) * deltaTime;
                break;
            }

            ai::followSkeletonPath(context, path, deltaTime, grid, tileSize,
                cellWalkable, footprintClear, 104.f, searchObserver(result));
            result.elapsedSeconds = (step + 1) * deltaTime;
        }
        result.finalAction = actionName(context.currentAction);
        result.finalDistance = ai::distanceBetween(context.enemyPosition, context.playerPosition);
        result.finalLineOfSight = clearSight(context.enemyPosition,
            context.playerPosition, rayClear);
        result.movementDistance = ai::distanceBetween(start, context.enemyPosition);
        return result;
    }

    TrialResult runArcherScenario(const ScenarioSpec& spec, int trial, Scenario scenario)
    {
        TrialResult result = makeResult(spec, trial);
        Grid grid = makeFloor();
        if (scenario == Scenario::ArcherReposition)
            addArcherSightWall(grid);
        const auto footprintClear = [&grid](sf::Vector2f position)
        {
            return canOccupy(position, ai::archerFootWidth, ai::archerFootHeight,
                grid, [&grid](int tile) { return tile == 0; });
        };
        const auto cellWalkable = [&grid, &footprintClear](ai::GridCell cell)
        {
            return isWalkable(grid, cell) && footprintClear(ai::gridCellWaypoint(
                cell, tileSize, ai::archerNavigationGroundOffset));
        };
        const auto rayClear = [&grid](sf::Vector2f point)
        {
            return canOccupy(point, 1.f, 1.f, grid,
                [&grid](int tile) { return tile == 0; });
        };

        ai::EnemyContext context;
        context.detectionRange = 600.f;
        context.moveSpeed = 120.f;
        switch (scenario)
        {
        case Scenario::ArcherApproach:
            context.enemyPosition = { 704.f, 744.f };
            context.playerPosition = { 1260.f, 744.f };
            break;
        case Scenario::ArcherRetreat:
            context.enemyPosition = { 768.f, 744.f };
            context.playerPosition = { 668.f, 744.f };
            break;
        case Scenario::ArcherRangedAttack:
            context.enemyPosition = { 768.f, 744.f };
            context.playerPosition = { 1068.f, 744.f };
            break;
        case Scenario::ArcherReposition:
            context.enemyPosition = { 576.f, 744.f };
            context.playerPosition = { 1000.f, 744.f };
            break;
        default: break;
        }
        const sf::Vector2f start = context.enemyPosition;
        result.initialDistance = ai::archerDistance(context);
        ai::updateArcherVisibility(context);
        context.hasLineOfSight = clearSight(context.enemyPosition,
            context.playerPosition, rayClear);
        result.initialLineOfSight = context.hasLineOfSight;

        ai::BehaviourTree tree;
        ai::buildArcherBehaviourTree(tree);
        ai::ArcherPathState path;
        const auto lineBetween = [&rayClear](const sf::Vector2f& from,
            const sf::Vector2f& to)
        {
            return clearSight(from, to, rayClear);
        };

        for (int step = 0; step < maximumSteps; ++step)
        {
            ai::updateArcherVisibility(context);
            context.hasLineOfSight = clearSight(context.enemyPosition,
                context.playerPosition, rayClear);
            measuredTick(result, [&] { tree.tick(context, deltaTime); });
            observeAction(result, context.currentAction);
            if (result.initialAction.empty())
                result.initialAction = actionName(context.currentAction);

            const float distance = ai::archerDistance(context);
            const bool inPreferredRange = distance >= ai::archerRetreatRange &&
                distance <= ai::archerPreferredAttackRange;
            if (scenario == Scenario::ArcherRangedAttack)
            {
                ai::moveArcher(context, path, deltaTime, grid, tileSize,
                    cellWalkable, footprintClear, lineBetween, searchObserver(result));
                result.success = context.currentAction == ai::EnemyContext::Action::RangedAttack &&
                    inPreferredRange && context.hasLineOfSight;
                result.elapsedSeconds = 0.0;
                break;
            }
            if (context.currentAction == ai::EnemyContext::Action::RangedAttack &&
                inPreferredRange && context.hasLineOfSight)
            {
                result.success = scenario == Scenario::ArcherApproach
                    ? result.initialAction == "Approach"
                    : scenario == Scenario::ArcherRetreat
                        ? result.initialAction == "Retreat" && distance >= ai::archerRetreatRange
                        : result.initialAction == "Reposition" && !result.initialLineOfSight;
                result.elapsedSeconds = (step + 1) * deltaTime;
                break;
            }

            ai::moveArcher(context, path, deltaTime, grid, tileSize,
                cellWalkable, footprintClear, lineBetween, searchObserver(result));
            result.elapsedSeconds = (step + 1) * deltaTime;
        }
        result.finalAction = actionName(context.currentAction);
        result.finalDistance = ai::archerDistance(context);
        result.finalLineOfSight = clearSight(context.enemyPosition,
            context.playerPosition, rayClear);
        result.movementDistance = ai::distanceBetween(start, context.enemyPosition);
        if (scenario == Scenario::ArcherRangedAttack)
            result.success = result.success && result.movementDistance == 0.f;
        return result;
    }

    TrialResult runOgrePursuit(const ScenarioSpec& spec, int trial, bool obstacle)
    {
        TrialResult result = makeResult(spec, trial);
        Grid grid = makeFloor();
        if (obstacle)
            addDetourWall(grid);
        const auto footprintClear = [&grid](sf::Vector2f position)
        {
            return canOccupy(position, ai::ogreFootWidth, ai::ogreFootHeight,
                grid, [&grid](int tile) { return tile == 0; });
        };
        const auto cellWalkable = [&grid, &footprintClear](ai::GridCell cell)
        {
            return isWalkable(grid, cell) && footprintClear(ai::gridCellWaypoint(
                cell, tileSize, ai::ogreNavigationGroundOffset));
        };
        const auto rayClear = [&grid](sf::Vector2f point)
        {
            return canOccupy(point, 1.f, 1.f, grid,
                [&grid](int tile) { return tile == 0; });
        };

        ai::EnemyContext context;
        context.enemyPosition = obstacle ? sf::Vector2f{ 576.f, 744.f }
                                         : sf::Vector2f{ 448.f, 744.f };
        context.playerPosition = obstacle ? sf::Vector2f{ 930.f, 744.f }
                                          : sf::Vector2f{ 750.f, 744.f };
        context.detectionRange = 450.f;
        context.attackRange = 85.f;
        context.moveSpeed = 65.f;
        result.initialDistance = ai::ogreDistance(context);
        result.initialLineOfSight = clearSight(context.enemyPosition,
            context.playerPosition, rayClear);
        const sf::Vector2f start = context.enemyPosition;
        ai::BehaviourTree tree;
        ai::buildOgreBehaviourTree(tree);
        ai::OgrePathState path;

        for (int step = 0; step < maximumSteps; ++step)
        {
            ai::updateOgreVisibility(context);
            context.hasLineOfSight = clearSight(context.enemyPosition,
                context.playerPosition, rayClear);
            measuredTick(result, [&] { tree.tick(context, deltaTime); });
            observeAction(result, context.currentAction);
            if (result.initialAction.empty())
                result.initialAction = actionName(context.currentAction);
            const float distance = ai::ogreDistance(context);
            if (context.currentAction == ai::EnemyContext::Action::HeavyAttack &&
                distance <= context.attackRange && context.hasLineOfSight)
            {
                result.success = true;
                result.elapsedSeconds = (step + 1) * deltaTime;
                break;
            }
            ai::followOgrePath(context, path, deltaTime, grid, tileSize,
                cellWalkable, footprintClear, ai::ogreNavigationGroundOffset,
                searchObserver(result));
            result.elapsedSeconds = (step + 1) * deltaTime;
        }
        result.finalAction = actionName(context.currentAction);
        result.finalDistance = ai::ogreDistance(context);
        result.finalLineOfSight = clearSight(context.enemyPosition,
            context.playerPosition, rayClear);
        result.movementDistance = ai::distanceBetween(start, context.enemyPosition);
        return result;
    }

    TrialResult runOgreAttack(const ScenarioSpec& spec, int trial, bool escapePlayer,
        bool evaluateRecovery)
    {
        TrialResult result = makeResult(spec, trial);
        Grid grid = makeFloor();
        const auto rayClear = [&grid](sf::Vector2f point)
        {
            return canOccupy(point, 1.f, 1.f, grid,
                [&grid](int tile) { return tile == 0; });
        };
        ai::EnemyContext context;
        context.enemyPosition = { 768.f, 744.f };
        context.playerPosition = { 848.f, 744.f };
        context.detectionRange = 450.f;
        context.attackRange = 85.f;
        context.moveSpeed = 65.f;
        ai::PlayerHealth player;
        ai::OgreCombatState combat;
        ai::BehaviourTree tree;
        ai::buildOgreBehaviourTree(tree);
        result.initialDistance = ai::ogreDistance(context);
        result.initialLineOfSight = clearSight(context.enemyPosition,
            context.playerPosition, rayClear);
        bool sawRecovery = false;
        bool chasedTooSoon = false;
        double recoveryStartTime = 0.0;

        for (int step = 0; step < maximumSteps; ++step)
        {
            if (escapePlayer && combat.phase == ai::OgreCombatState::Phase::Windup &&
                combat.elapsed + deltaTime >= ai::ogreHeavyAttackWindup)
                context.playerPosition = { 1080.f, 744.f };

            ai::updateOgreVisibility(context);
            context.hasLineOfSight = clearSight(context.enemyPosition,
                context.playerPosition, rayClear);
            measuredTick(result, [&] { tree.tick(context, deltaTime); });
            observeAction(result, context.currentAction);
            if (result.initialAction.empty())
                result.initialAction = actionName(context.currentAction);

            const auto update = ai::updateOgreCombat(combat, context, player, deltaTime);
            if (update.attackStarted)
                ++result.attackAttempts;
            if (update.damageApplied)
                ++result.hits;
            if (combat.hitApplied && !update.damageApplied &&
                result.attackAttempts > result.hits + result.misses)
                ++result.misses;

            if (combat.phase == ai::OgreCombatState::Phase::Recovery && !sawRecovery)
            {
                sawRecovery = true;
                ++result.recoveries;
                recoveryStartTime = (step + 1) * deltaTime;
            }
            if (evaluateRecovery && update.damageApplied)
                context.playerPosition = { 1080.f, 744.f };
            if (evaluateRecovery && sawRecovery)
            {
                if (combat.recoveryRemaining > 0.f &&
                    context.currentAction != ai::EnemyContext::Action::Recovery)
                    chasedTooSoon = true;
                if (combat.phase == ai::OgreCombatState::Phase::None &&
                    !context.attackCycleActive)
                {
                    // The tree gets the next tick to select Chase after the timer expires.
                    ai::updateOgreVisibility(context);
                    context.hasLineOfSight = clearSight(context.enemyPosition,
                        context.playerPosition, rayClear);
                    measuredTick(result, [&] { tree.tick(context, deltaTime); });
                    observeAction(result, context.currentAction);
                    result.finalAction = actionName(context.currentAction);
                    result.elapsedSeconds = (step + 1) * deltaTime;
                    result.recoveryDurationSeconds = result.elapsedSeconds - recoveryStartTime;
                    result.success = !chasedTooSoon &&
                        context.currentAction == ai::EnemyContext::Action::Chase &&
                        result.recoveryDurationSeconds >= ai::ogreRecoveryDuration;
                    break;
                }
            }

            result.elapsedSeconds = (step + 1) * deltaTime;
            if (!evaluateRecovery && update.damageApplied)
            {
                result.success = !escapePlayer && player.current == 80;
                break;
            }
            if (escapePlayer && combat.hitApplied && !update.damageApplied)
            {
                result.success = player.current == ai::PlayerHealth::maximum &&
                    result.misses == 1;
                break;
            }
        }
        if (result.finalAction.empty())
            result.finalAction = actionName(context.currentAction);
        result.finalDistance = ai::ogreDistance(context);
        result.finalLineOfSight = clearSight(context.enemyPosition,
            context.playerPosition, rayClear);
        return result;
    }

    TrialResult runOgreSummon(const ScenarioSpec& spec, int trial)
    {
        TrialResult result = makeResult(spec, trial);
        Grid grid = makeFloor();
        const auto walkable = [&grid](ai::GridCell cell) { return isWalkable(grid, cell); };
        const auto clearFoot = [&grid](sf::Vector2f point)
        {
            return canOccupy(point, 40.f, 30.f, grid,
                [&grid](int tile) { return tile == 0; });
        };
        ai::EnemyContext context;
        context.enemyPosition = { 768.f, 744.f };
        context.playerPosition = { 848.f, 744.f };
        context.detectionRange = ai::ogrePhaseOneDetectionRange;
        context.attackRange = 85.f;
        context.moveSpeed = ai::ogrePhaseOneSpeed;
        ai::OgrePhaseState phase;
        ai::OgreCombatState combat;
        ai::OgreSummonState summon;
        ai::PlayerHealth player;
        ai::BehaviourTree tree;
        ai::buildOgreBehaviourTree(tree);

        // Finish a genuine attack/recovery cycle before making Summon available.
        bool phaseTriggered = false;
        for (int step = 0; step < 100; ++step)
        {
            ai::updateOgreVisibility(context, phase.phaseTwoActive);
            context.hasLineOfSight = clearSight(context.enemyPosition,
                context.playerPosition, [&clearFoot](sf::Vector2f point)
                { return clearFoot(point); });
            measuredTick(result, [&] { tree.tick(context, deltaTime); });
            observeAction(result, context.currentAction);
            const auto update = ai::updateOgreCombat(combat, context, player, deltaTime);
            result.attackAttempts += update.attackStarted ? 1 : 0;
            result.hits += update.damageApplied ? 1 : 0;
            if (!phaseTriggered && step == 2)
            {
                phaseTriggered = ai::activateOgrePhaseTwo(phase, context, 55);
                context.summonAvailable = phaseTriggered;
            }
            result.elapsedSeconds += deltaTime;
            if (phaseTriggered && combat.phase == ai::OgreCombatState::Phase::None &&
                !context.attackCycleActive)
            {
                // Tick after recovery completes: the real selector must choose Summon.
                measuredTick(result, [&] { tree.tick(context, deltaTime); });
                observeAction(result, context.currentAction);
                if (context.currentAction == ai::EnemyContext::Action::Summon)
                    break;
            }
        }
        result.initialAction = "HeavyAttack";
        result.initialDistance = 80.f;
        result.initialLineOfSight = true;
        if (context.currentAction != ai::EnemyContext::Action::Summon)
        {
            result.finalAction = actionName(context.currentAction);
            return result;
        }
        ++result.summonActivations;
        const sf::Vector2f playerBeforeKnockback = context.playerPosition;
        const sf::Vector2f playerGround = playerBeforeKnockback + sf::Vector2f{ 0.f, 24.f };
        const sf::Vector2f knockback = ai::applyOgreSummonKnockback(
            playerBeforeKnockback, playerGround, context.enemyPosition,
            [&clearFoot](sf::Vector2f point) { return clearFoot(point); });
        context.playerPosition += knockback;
        result.knockbackDistance = ai::distanceBetween({}, knockback);
        ai::beginOgreSummon(summon);
        std::optional<std::array<sf::Vector2f, 3>> positions;
        for (int step = 0; step < 100 && !positions; ++step)
        {
            if (ai::updateOgreSummon(summon, deltaTime))
            {
                const auto search = ai::findOgreSummonPositions(context.enemyPosition,
                    static_cast<int>(grid[0].size()), static_cast<int>(grid.size()),
                    tileSize, walkable, [&](sf::Vector2f point)
                    {
                        return clearFoot(point) &&
                            ai::distanceBetween(point, context.playerPosition) > 60.f &&
                            ai::distanceBetween(point, context.enemyPosition) > 40.f;
                    });
                positions = search.positions;
            }
            ai::updateOgreSummonCircle(summon, deltaTime);
            result.elapsedSeconds += deltaTime;
        }
        if (positions)
        {
            ai::completeOgreSummon(summon);
            result.goblinsSpawned = static_cast<int>(positions->size());
            context.summonAvailable = false;
            // Phase 2 pursuit is unlimited; move the Player outside attack distance.
            context.playerPosition = { 1216.f, 744.f };
            ai::updateOgreVisibility(context, phase.phaseTwoActive);
            measuredTick(result, [&] { tree.tick(context, deltaTime); });
            observeAction(result, context.currentAction);
            const auto footprintClear = [&grid](sf::Vector2f point)
            {
                return canOccupy(point, ai::ogreFootWidth, ai::ogreFootHeight,
                    grid, [&grid](int tile) { return tile == 0; });
            };
            const auto cellWalkable = [&grid, &footprintClear](ai::GridCell cell)
            {
                return isWalkable(grid, cell) && footprintClear(
                    ai::gridCellWaypoint(cell, tileSize, ai::ogreNavigationGroundOffset));
            };
            ai::OgrePathState path;
            ai::followOgrePath(context, path, deltaTime, grid, tileSize,
                cellWalkable, footprintClear, ai::ogreNavigationGroundOffset,
                searchObserver(result));
        }
        result.finalAction = actionName(context.currentAction);
        result.success = phaseTriggered && result.summonActivations == 1 && positions &&
            result.goblinsSpawned == 3 && phase.phaseTwoActive &&
            result.knockbackDistance > 0.f &&
            result.knockbackDistance <= ai::ogreSummonKnockbackDistance + 0.1f &&
            context.moveSpeed == ai::ogrePhaseTwoSpeed &&
            context.currentAction == ai::EnemyContext::Action::Chase &&
            result.searches.successes > 0;
        result.finalDistance = ai::ogreDistance(context);
        result.finalLineOfSight = true;
        return result;
    }

    TrialResult runMeleeGoblin(const ScenarioSpec& spec, int trial, bool obstacle)
    {
        TrialResult result = makeResult(spec, trial);
        Grid grid = makeFloor();
        if (obstacle)
            addDetourWall(grid);
        const auto footprintClear = [&grid](sf::Vector2f point)
        {
            return canOccupy(point, ai::summonedGoblinFootWidth,
                ai::summonedGoblinFootHeight, grid,
                [&grid](int tile) { return tile == 0; });
        };
        const auto cellWalkable = [&grid, &footprintClear](ai::GridCell cell)
        {
            return isWalkable(grid, cell) && footprintClear(
                ai::gridCellWaypoint(cell, tileSize, 104.f));
        };
        const auto rayClear = [&grid](sf::Vector2f point)
        {
            return canOccupy(point, 1.f, 1.f, grid,
                [&grid](int tile) { return tile == 0; });
        };
        ai::EnemyContext context;
        context.enemyPosition = obstacle ? sf::Vector2f{ 576.f, 744.f }
                                         : sf::Vector2f{ 448.f, 744.f };
        context.playerPosition = obstacle ? sf::Vector2f{ 620.f, 744.f }
                                          : sf::Vector2f{ 700.f, 744.f };
        context.detectionRange = ai::summonedGoblinDetectionRange;
        context.attackRange = ai::summonedMeleeGoblinRange;
        context.moveSpeed = ai::summonedMeleeGoblinSpeed;
        result.initialDistance = ai::summonedGoblinDistance(context);
        const sf::Vector2f start = context.enemyPosition;
        ai::BehaviourTree tree;
        ai::buildSummonedMeleeGoblinTree(tree);
        ai::SkeletonPathState path;
        ai::SummonedMeleeAttackState attack;
        ai::PlayerHealth player;
        for (int step = 0; step < maximumSteps; ++step)
        {
            ai::updateSummonedGoblinVisibility(context);
            context.hasLineOfSight = clearSight(context.enemyPosition,
                context.playerPosition, rayClear);
            measuredTick(result, [&] { tree.tick(context, deltaTime); });
            observeAction(result, context.currentAction);
            if (result.initialAction.empty())
                result.initialAction = actionName(context.currentAction);
            ai::followSkeletonPath(context, path, deltaTime, grid, tileSize,
                cellWalkable, footprintClear, 104.f, searchObserver(result));
            const auto update = ai::updateSummonedMeleeAttack(attack,
                context.currentAction == ai::EnemyContext::Action::Attack,
                context, player, deltaTime, rayClear);
            result.attackAttempts += update.started ? 1 : 0;
            result.hits += update.damageApplied ? 1 : 0;
            result.misses += update.missed ? 1 : 0;
            result.elapsedSeconds = (step + 1) * deltaTime;
            if (update.damageApplied)
            {
                result.success = player.current == 95;
                break;
            }
        }
        result.finalAction = actionName(context.currentAction);
        result.finalDistance = ai::summonedGoblinDistance(context);
        result.movementDistance = ai::distanceBetween(start, context.enemyPosition);
        result.finalLineOfSight = clearSight(context.enemyPosition,
            context.playerPosition, rayClear);
        return result;
    }

    TrialResult runCasterPredictiveAim(const ScenarioSpec& spec, int trial)
    {
        TrialResult result = makeResult(spec, trial);
        Grid grid = makeFloor();
        const auto walkable = [&grid](sf::Vector2f point)
        {
            return canOccupy(point, 1.f, 1.f, grid,
                [&grid](int tile) { return tile == 0; });
        };
        ai::EnemyContext context;
        context.enemyPosition = { 448.f, 744.f };
        context.playerPosition = { 748.f, 744.f };
        context.detectionRange = ai::summonedCasterDetectionRange;
        ai::updateSummonedGoblinVisibility(context);
        context.hasLineOfSight = clearSight(context.enemyPosition,
            context.playerPosition, walkable);
        result.initialDistance = ai::summonedGoblinDistance(context);
        result.initialLineOfSight = context.hasLineOfSight;
        ai::BehaviourTree tree;
        ai::buildSummonedCasterTree(tree);
        ai::SummonedCasterState attack;
        ai::SummonedPlayerVelocityState velocity;
        ai::PlayerHealth player;
        std::vector<ai::SummonedFireball> fireballs;
        sf::Vector2f aim{};
        bool released = false;
        for (int step = 0; step < 100 && !released; ++step)
        {
            context.playerPosition.y += 3.f;
            ai::updateSummonedPlayerVelocity(velocity, context.playerPosition, deltaTime);
            ai::updateSummonedGoblinVisibility(context);
            context.hasLineOfSight = clearSight(context.enemyPosition,
                context.playerPosition, walkable);
            measuredTick(result, [&] { tree.tick(context, deltaTime); });
            observeAction(result, context.currentAction);
            if (result.initialAction.empty())
                result.initialAction = actionName(context.currentAction);
            const auto update = ai::updateSummonedCasterAttack(attack,
                context.currentAction == ai::EnemyContext::Action::RangedAttack,
                deltaTime);
            result.attackAttempts += update.released ? 1 : 0;
            if (update.released)
            {
                released = true;
                ++result.projectilesReleased;
                const sf::Vector2f origin = context.enemyPosition + sf::Vector2f{ 0.f, -35.f };
                aim = ai::predictSummonedPlayerPosition(origin, context.playerPosition,
                    velocity.velocity, velocity.reliable);
                const sf::Vector2f shot = ai::makeSummonedFireballVelocity(origin, aim);
                const float travel = ai::distanceBetween(origin, aim) /
                    ai::summonedFireballSpeed;
                const sf::Vector2f predictedAtArrival = context.playerPosition +
                    velocity.velocity * travel;
                result.predictionError = ai::distanceBetween(aim, predictedAtArrival);
                fireballs.push_back({ origin, shot, 4.f, 0.f, true, false });
            }
            result.elapsedSeconds = (step + 1) * deltaTime;
        }
        for (int step = 0; released && step < 100 && player.current == 100; ++step)
        {
            context.playerPosition.y += 3.f;
            result.hits += ai::updateSummonedFireballs(fireballs, deltaTime,
                context.playerPosition, 40.f, 30.f, player, walkable);
            result.elapsedSeconds += deltaTime;
        }
        result.finalAction = actionName(context.currentAction);
        result.finalDistance = ai::summonedGoblinDistance(context);
        result.success = released && result.projectilesReleased == 1 && result.hits == 1 &&
            player.current == 100 - ai::summonedCasterDamage &&
            result.finalAction == "RangedAttack" && velocity.reliable;
        return result;
    }

    TrialResult runScenario(const ScenarioSpec& spec, int trial)
    {
        switch (spec.id)
        {
        case Scenario::SkeletonOpen: return runSkeletonPursuit(spec, trial, false);
        case Scenario::SkeletonObstacle: return runSkeletonPursuit(spec, trial, true);
        case Scenario::ArcherApproach:
        case Scenario::ArcherRetreat:
        case Scenario::ArcherRangedAttack:
        case Scenario::ArcherReposition: return runArcherScenario(spec, trial, spec.id);
        case Scenario::OgreOpen: return runOgrePursuit(spec, trial, false);
        case Scenario::OgreObstacle: return runOgrePursuit(spec, trial, true);
        case Scenario::OgreAttackHit: return runOgreAttack(spec, trial, false, false);
        case Scenario::OgreAttackMiss: return runOgreAttack(spec, trial, true, false);
        case Scenario::OgreRecovery: return runOgreAttack(spec, trial, false, true);
        case Scenario::OgrePhaseTwoSummon: return runOgreSummon(spec, trial);
        case Scenario::MeleeGoblinA: return runMeleeGoblin(spec, trial, false);
        case Scenario::MeleeGoblinB: return runMeleeGoblin(spec, trial, true);
        case Scenario::CasterPredictiveAim: return runCasterPredictiveAim(spec, trial);
        }
        return makeResult(spec, trial);
    }

    std::string csv(const std::string& text)
    {
        std::string quoted = "\"";
        for (char character : text)
        {
            if (character == '\"')
                quoted += '\"';
            quoted += character;
        }
        quoted += '\"';
        return quoted;
    }

    void writeResult(std::ostream& output, const TrialResult& result)
    {
        output << csv(result.sessionId) << ',' << result.trial << ','
            << csv(result.enemy) << ',' << csv(result.scenario) << ','
            << (result.success ? 1 : 0) << ',' << csv(result.criterion) << ','
            << csv(result.initialAction) << ',' << csv(result.finalAction) << ','
            << std::fixed << std::setprecision(3) << result.elapsedSeconds << ','
            << std::setprecision(1) << result.initialDistance << ','
            << result.finalDistance << ',' << result.movementDistance << ','
            << (result.initialLineOfSight ? 1 : 0) << ','
            << (result.finalLineOfSight ? 1 : 0) << ','
            << result.searches.calls << ',' << result.searches.successes << ','
            << result.searches.failures << ',' << result.searches.cpuMicroseconds << ','
            << result.behaviourTreeTicks << ',' << std::setprecision(3)
            << result.behaviourTreeCpuNanoseconds / 1000.0 << ','
            << std::setprecision(2) << (result.behaviourTreeTicks == 0 ? 0.0 :
                static_cast<double>(result.behaviourTreeCpuNanoseconds) /
                    result.behaviourTreeTicks / 1000.0) << ','
            << std::setprecision(3) << result.behaviourTreeMaxNanoseconds / 1000.0
            << ',' << result.attackAttempts << ','
            << result.hits << ',' << result.misses << ',' << result.recoveries << ','
            << std::setprecision(3) << result.recoveryDurationSeconds << ','
            << result.actionChanges << ',' << csv(result.actionTrace) << ','
            << result.summonActivations << ',' << result.goblinsSpawned << ','
            << result.projectilesReleased << ',' << std::setprecision(2)
            << result.predictionError << ',' << std::setprecision(2)
            << result.knockbackDistance << '\n';
    }

    bool sameDeterministicResult(const TrialResult& first, const TrialResult& next)
    {
        return first.success == next.success && first.initialAction == next.initialAction &&
            first.finalAction == next.finalAction && first.elapsedSeconds == next.elapsedSeconds &&
            std::abs(first.finalDistance - next.finalDistance) < 0.001f &&
            std::abs(first.movementDistance - next.movementDistance) < 0.001f &&
            first.searches.calls == next.searches.calls &&
            first.searches.successes == next.searches.successes &&
            first.searches.failures == next.searches.failures &&
            first.attackAttempts == next.attackAttempts && first.hits == next.hits &&
            first.misses == next.misses && first.recoveries == next.recoveries &&
            first.actionChanges == next.actionChanges && first.actionTrace == next.actionTrace &&
            first.summonActivations == next.summonActivations &&
            first.goblinsSpawned == next.goblinsSpawned &&
            first.projectilesReleased == next.projectilesReleased &&
            std::abs(first.predictionError - next.predictionError) < 0.001f &&
            std::abs(first.knockbackDistance - next.knockbackDistance) < 0.001f &&
            std::abs(first.recoveryDurationSeconds - next.recoveryDurationSeconds) < 0.001;
    }

    std::vector<std::string> parseCsvRow(const std::string& line)
    {
        std::vector<std::string> fields;
        std::string field;
        bool quoted = false;
        for (std::size_t i = 0; i < line.size(); ++i)
        {
            const char character = line[i];
            if (character == '\"')
            {
                if (quoted && i + 1 < line.size() && line[i + 1] == '\"')
                {
                    field += '\"';
                    ++i;
                }
                else
                    quoted = !quoted;
            }
            else if (character == ',' && !quoted)
            {
                fields.push_back(field);
                field.clear();
            }
            else
                field += character;
        }
        fields.push_back(field);
        return fields;
    }

    int runHarness(const std::filesystem::path& resultsDirectory)
    {
        std::error_code error;
        std::filesystem::create_directories(resultsDirectory, error);
        if (error)
        {
            std::cerr << "Could not create controlled results directory: "
                << error.message() << '\n';
            return 1;
        }
        const auto now = std::chrono::system_clock::now().time_since_epoch();
        const auto stamp = std::chrono::duration_cast<std::chrono::microseconds>(now).count();
        const std::string baseSessionId = std::to_string(stamp);
        std::string sessionId = baseSessionId;
        auto outputPath = resultsDirectory / ("controlled_trials_" + sessionId + ".csv");
        unsigned int suffix = 1;
        while (std::filesystem::exists(outputPath, error) && !error)
        {
            sessionId = baseSessionId + "_" + std::to_string(suffix++);
            outputPath = resultsDirectory / ("controlled_trials_" + sessionId + ".csv");
        }
        if (error)
        {
            std::cerr << "Could not choose a unique results filename.\n";
            return 1;
        }
        std::ofstream output(outputPath, std::ios::out | std::ios::trunc);
        if (!output)
        {
            std::cerr << "Could not open controlled results CSV.\n";
            return 1;
        }

        output << "session_id,trial,enemy,scenario,success,success_criterion,initial_action,"
            "final_action,elapsed_time_s,initial_distance_world,final_distance_world,"
            "movement_distance_world,initial_line_of_sight,final_line_of_sight,astar_calls,"
            "astar_successes,astar_failures,astar_cpu_us,behaviour_tree_ticks,"
            "behaviour_tree_cpu_us,behaviour_tree_average_us,behaviour_tree_max_us,"
            "attack_attempts,hits,misses,recoveries,recovery_duration_s,action_changes,"
            "action_trace,summon_activations,goblins_spawned,projectiles_released,"
            "prediction_error_world,knockback_distance_world\n";

        int failures = 0;
        int rows = 0;
        for (const ScenarioSpec& spec : scenarioSpecs)
        {
            TrialResult firstTrial;
            int successes = 0;
            double elapsedTotal = 0.0;
            std::uint64_t pathCalls = 0;
            std::uint64_t pathFailures = 0;
            for (int trial = 1; trial <= trialsPerScenario; ++trial)
            {
                // runScenario creates fresh context, tree, movement and combat state per trial.
                TrialResult result = runScenario(spec, trial);
                result.sessionId = sessionId;
                writeResult(output, result);
                ++rows;
                successes += result.success ? 1 : 0;
                elapsedTotal += result.elapsedSeconds;
                pathCalls += result.searches.calls;
                pathFailures += result.searches.failures;
                if (!result.success)
                {
                    ++failures;
                    std::cerr << "FAIL: " << spec.name << " trial " << trial
                        << " did not meet: " << spec.criterion << '\n';
                }
                if (trial == 1)
                    firstTrial = result;
                else if (!sameDeterministicResult(firstTrial, result))
                {
                    ++failures;
                    std::cerr << "FAIL: " << spec.name
                        << " did not reset to the same deterministic trial state.\n";
                }
            }
            std::cout << spec.name << ": " << successes << '/' << trialsPerScenario
                << " passed; mean simulated time " << std::fixed << std::setprecision(3)
                << elapsedTotal / trialsPerScenario << " s; mean A* calls "
                << static_cast<double>(pathCalls) / trialsPerScenario
                << "; mean A* failures "
                << static_cast<double>(pathFailures) / trialsPerScenario << '\n';
        }
        output.close();

        std::ifstream input(outputPath);
        std::string line;
        int parsedRows = 0;
        std::map<std::string, std::array<bool, trialsPerScenario>> seenTrials;
        if (!std::getline(input, line) || parseCsvRow(line).size() != 34)
            ++failures;
        while (std::getline(input, line))
        {
            ++parsedRows;
            const std::vector<std::string> fields = parseCsvRow(line);
            if (fields.size() != 34)
            {
                ++failures;
                continue;
            }
            int trial = 0;
            try
            {
                trial = std::stoi(fields[1]);
            }
            catch (...)
            {
                ++failures;
                continue;
            }
            if (trial < 1 || trial > trialsPerScenario || fields[4] != "1")
            {
                ++failures;
                continue;
            }
            auto& trials = seenTrials[fields[3]];
            if (trials[static_cast<std::size_t>(trial - 1)])
                ++failures;
            trials[static_cast<std::size_t>(trial - 1)] = true;
        }
        if (rows != trialsPerScenario * static_cast<int>(scenarioSpecs.size()) ||
            parsedRows != rows)
            ++failures;
        for (const ScenarioSpec& spec : scenarioSpecs)
        {
            const auto found = seenTrials.find(spec.name);
            if (found == seenTrials.end() ||
                std::find(found->second.begin(), found->second.end(), false) !=
                    found->second.end())
                ++failures;
        }

        std::cout << "CSV: " << outputPath.string() << " (" << parsedRows
            << " trial rows; 34 columns per row)\n";
        std::cout << "Controlled scenario checks: " << (failures == 0 ? "PASS" : "FAIL")
            << " (" << failures << " failures)\n";
        return failures == 0 ? 0 : 1;
    }
}

int main(int argc, char** argv)
{
    if (argc != 2)
    {
        std::cerr << "Usage: ControlledEvaluationScenarios <results-directory>\n";
        return 2;
    }
    return runHarness(argv[1]);
}
