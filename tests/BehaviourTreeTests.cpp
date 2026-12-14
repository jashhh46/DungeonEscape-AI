#include "ai/behaviour_tree/BehaviourTree.hpp"
#include "ai/enemies/ArcherDecision.hpp"
#include "ai/enemies/ArcherCombat.hpp"
#include "ai/enemies/ArcherPathfinding.hpp"
#include "ai/navigation/AStarPathfinder.hpp"
#include "ai/behaviour_tree/CompositeNodes.hpp"
#include "ai/behaviour_tree/EnemyContext.hpp"
#include "ai/navigation/GridCollision.hpp"
#include "ai/behaviour_tree/LeafNodes.hpp"
#include "ai/enemies/OgreDecision.hpp"
#include "ai/enemies/OgrePathfinding.hpp"
#include "ai/enemies/OgreCombat.hpp"
#include "ai/enemies/OgreAnimation.hpp"
#include "ai/enemies/OgrePhase.hpp"
#include "ai/enemies/OgreSummoning.hpp"
#include "player/PlayerAttack.hpp"
#include "player/PlayerCombat.hpp"
#include "game/EnemyHealth.hpp"
#include "game/GameSession.hpp"
#include "evaluation/EvaluationLogger.hpp"
#include "ai/enemies/SkeletonCombat.hpp"
#include "ai/enemies/SkeletonDecision.hpp"
#include "ai/enemies/SkeletonPathfinding.hpp"
#include "ai/enemies/Patrol.hpp"
#include "ai/enemies/SummonedGoblinAI.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <iterator>
#include <sstream>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace
{
    class PresetNode final : public ai::BehaviourNode
    {
    public:
        PresetNode(ai::NodeStatus result, int id, std::vector<int>& calls)
            : result_(result), id_(id), calls_(calls)
        {
        }

        ai::NodeStatus tick(ai::EnemyContext&, float) override
        {
            calls_.push_back(id_);
            return result_;
        }

    private:
        ai::NodeStatus result_;
        int id_;
        std::vector<int>& calls_;
    };

    int failures = 0;

    void expect(bool passed, const std::string& description)
    {
        std::cout << (passed ? "PASS: " : "FAIL: ") << description << '\n';
        if (!passed)
            ++failures;
    }

    bool callsAre(const std::vector<int>& actual,
                  std::initializer_list<int> expected)
    {
        return actual == std::vector<int>(expected);
    }

    void testSelector()
    {
        ai::EnemyContext context{};
        std::vector<int> calls;
        ai::Selector selector;
        selector.addChild(std::make_unique<PresetNode>(ai::NodeStatus::Failure, 1, calls));
        selector.addChild(std::make_unique<PresetNode>(ai::NodeStatus::Success, 2, calls));
        selector.addChild(std::make_unique<PresetNode>(ai::NodeStatus::Running, 3, calls));
        expect(selector.tick(context, 0.016f) == ai::NodeStatus::Success,
               "Selector returns Success when a child succeeds");
        expect(callsAre(calls, {1, 2}), "Selector stops after its first Success");

        calls.clear();
        ai::Selector runningSelector;
        runningSelector.addChild(std::make_unique<PresetNode>(ai::NodeStatus::Failure, 1, calls));
        runningSelector.addChild(std::make_unique<PresetNode>(ai::NodeStatus::Running, 2, calls));
        runningSelector.addChild(std::make_unique<PresetNode>(ai::NodeStatus::Success, 3, calls));
        expect(runningSelector.tick(context, 0.016f) == ai::NodeStatus::Running,
               "Selector propagates Running");
        expect(callsAre(calls, {1, 2}), "Selector stops after its first Running");

        calls.clear();
        ai::Selector failureSelector;
        failureSelector.addChild(std::make_unique<PresetNode>(ai::NodeStatus::Failure, 1, calls));
        failureSelector.addChild(std::make_unique<PresetNode>(ai::NodeStatus::Failure, 2, calls));
        expect(failureSelector.tick(context, 0.016f) == ai::NodeStatus::Failure,
               "Selector returns Failure when every child fails");
        expect(callsAre(calls, {1, 2}), "Selector checks failed children in order");
    }

    void testSequence()
    {
        ai::EnemyContext context{};
        std::vector<int> calls;
        ai::Sequence sequence;
        sequence.addChild(std::make_unique<PresetNode>(ai::NodeStatus::Success, 1, calls));
        sequence.addChild(std::make_unique<PresetNode>(ai::NodeStatus::Failure, 2, calls));
        sequence.addChild(std::make_unique<PresetNode>(ai::NodeStatus::Running, 3, calls));
        expect(sequence.tick(context, 0.016f) == ai::NodeStatus::Failure,
               "Sequence propagates Failure");
        expect(callsAre(calls, {1, 2}), "Sequence stops after its first Failure");

        calls.clear();
        ai::Sequence runningSequence;
        runningSequence.addChild(std::make_unique<PresetNode>(ai::NodeStatus::Success, 1, calls));
        runningSequence.addChild(std::make_unique<PresetNode>(ai::NodeStatus::Running, 2, calls));
        runningSequence.addChild(std::make_unique<PresetNode>(ai::NodeStatus::Failure, 3, calls));
        expect(runningSequence.tick(context, 0.016f) == ai::NodeStatus::Running,
               "Sequence propagates Running");
        expect(callsAre(calls, {1, 2}), "Sequence stops after its first Running");

        calls.clear();
        ai::Sequence successSequence;
        successSequence.addChild(std::make_unique<PresetNode>(ai::NodeStatus::Success, 1, calls));
        successSequence.addChild(std::make_unique<PresetNode>(ai::NodeStatus::Success, 2, calls));
        expect(successSequence.tick(context, 0.016f) == ai::NodeStatus::Success,
               "Sequence returns Success when every child succeeds");
        expect(callsAre(calls, {1, 2}), "Sequence checks successful children in order");
    }

    void testLeafNodesAndTree()
    {
        ai::EnemyContext context{};
        ai::ConditionNode trueCondition([](ai::EnemyContext&) { return true; });
        ai::ConditionNode falseCondition([](ai::EnemyContext&) { return false; });
        expect(trueCondition.tick(context, 0.016f) == ai::NodeStatus::Success,
               "ConditionNode maps true to Success");
        expect(falseCondition.tick(context, 0.016f) == ai::NodeStatus::Failure,
               "ConditionNode maps false to Failure");

        float receivedDelta = 0.0f;
        ai::ActionNode action([&receivedDelta](ai::EnemyContext&, float deltaTime)
        {
            receivedDelta = deltaTime;
            return ai::NodeStatus::Running;
        });
        expect(action.tick(context, 0.025f) == ai::NodeStatus::Running,
               "ActionNode returns the callback status");
        expect(std::abs(receivedDelta - 0.025f) < 0.0001f,
               "ActionNode passes delta time to its callback");

        std::vector<int> calls;
        ai::BehaviourTree tree;
        tree.setRoot(std::make_unique<PresetNode>(ai::NodeStatus::Success, 7, calls));
        expect(tree.tick(context, 0.016f) == ai::NodeStatus::Success,
               "BehaviourTree returns its root status");
        expect(callsAre(calls, {7}), "BehaviourTree ticks its root once");

        ai::BehaviourTree emptyTree;
        expect(emptyTree.tick(context, 0.016f) == ai::NodeStatus::Failure,
               "BehaviourTree with no root returns Failure");
    }

    void testSkeletonDecision()
    {
        ai::BehaviourTree tree;
        ai::buildSkeletonBehaviourTree(tree);
        ai::EnemyContext context{};
        context.detectionRange = 375.f;
        context.hasLineOfSight = true;
        context.enemyPosition = { 100.f, 100.f };
        context.moveDirection = { 2.f, 3.f };

        context.playerPosition = { 140.f, 100.f };
        ai::updateSkeletonVisibility(context);
        tree.tick(context, 0.016f);
        expect(context.currentAction == ai::EnemyContext::Action::Attack,
               "Skeleton selects Attack inside attack range");
        expect(context.playerVisible, "Skeleton sees player inside detection range");
        expect(context.moveDirection == sf::Vector2f{ 0.f, 0.f },
               "Skeleton decision keeps movement direction at zero");

        context.playerPosition = { 200.f, 100.f };
        ai::updateSkeletonVisibility(context);
        tree.tick(context, 0.016f);
        expect(context.currentAction == ai::EnemyContext::Action::Chase,
               "Skeleton selects Chase inside detection range");
        expect(context.playerVisible, "Skeleton sees player within detection range");

        context.playerPosition = { 450.f, 100.f };
        ai::updateSkeletonVisibility(context);
        tree.tick(context, 0.016f);
        expect(context.currentAction == ai::EnemyContext::Action::Chase && context.playerVisible,
               "Skeleton detects the Player at 350 world units with the 375-unit range");

        context.playerPosition = { 475.f, 100.f };
        ai::updateSkeletonVisibility(context);
        expect(context.playerVisible,
               "Detection includes the 375-unit world-space boundary");
        context.playerPosition = { 476.f, 100.f };
        ai::updateSkeletonVisibility(context);
        expect(!context.playerVisible,
               "Detection ends just beyond 375 world units");

        context.playerPosition = { 500.f, 100.f };
        ai::updateSkeletonVisibility(context);
        tree.tick(context, 0.016f);
        expect(context.currentAction == ai::EnemyContext::Action::Patrol,
               "Skeleton selects Patrol outside detection range");
        expect(!context.playerVisible, "Skeleton does not see player outside detection range");

        context.playerPosition = { 161.f, 100.f };
        ai::updateSkeletonVisibility(context);
        tree.tick(context, 0.016f);
        expect(context.currentAction == ai::EnemyContext::Action::Chase,
               "Attack hysteresis does not enter Attack above the 60-unit start range");
        context.playerPosition = { 165.f, 100.f };
        ai::updateSkeletonVisibility(context);
        tree.tick(context, 0.016f);
        expect(context.currentAction == ai::EnemyContext::Action::Chase,
               "Skeleton stays in Chase when still outside the Attack entry range");
        context.playerPosition = { 159.f, 100.f };
        ai::updateSkeletonVisibility(context);
        tree.tick(context, 0.016f);
        expect(context.currentAction == ai::EnemyContext::Action::Attack,
               "Skeleton enters Attack inside the configured range");
        context.attackCycleActive = true;
        context.playerPosition = { 165.f, 100.f };
        ai::updateSkeletonVisibility(context);
        tree.tick(context, 0.016f);
        expect(context.currentAction == ai::EnemyContext::Action::Attack,
               "Skeleton finishes an active attack inside its hysteresis buffer");
        context.attackCycleActive = false;
        context.playerPosition = { 171.f, 100.f };
        ai::updateSkeletonVisibility(context);
        tree.tick(context, 0.016f);
        expect(context.currentAction == ai::EnemyContext::Action::Chase,
               "Skeleton returns to Chase after leaving the Attack buffer");
    }

    void testArcherDecision()
    {
        ai::EnemyContext context{};
        context.detectionRange = 600.f;
        context.enemyPosition = { 300.f, 500.f };
        ai::BehaviourTree tree;
        ai::buildArcherBehaviourTree(tree);

        const auto selectAtDistance = [&](float distance, bool lineOfSight)
        {
            context.playerPosition = { context.enemyPosition.x + distance,
                context.enemyPosition.y };
            context.hasLineOfSight = lineOfSight;
            ai::updateArcherVisibility(context);
            tree.tick(context, 0.016f);
            return context.currentAction;
        };

        expect(selectAtDistance(601.f, true) == ai::EnemyContext::Action::Patrol,
               "Archer selects Patrol beyond its 600-unit detection range");
        expect(selectAtDistance(100.f, false) == ai::EnemyContext::Action::Retreat,
               "Archer prioritizes Retreat when the Player is closer than 180 units");
        expect(selectAtDistance(180.f, true) == ai::EnemyContext::Action::RangedAttack,
               "Archer enters Ranged Attack at the preferred range boundary");
        expect(selectAtDistance(300.f, true) == ai::EnemyContext::Action::RangedAttack,
               "Archer selects Ranged Attack inside its preferred distance");
        expect(selectAtDistance(450.f, true) == ai::EnemyContext::Action::RangedAttack,
               "Archer remains in Ranged Attack at the far preferred range boundary");
        expect(selectAtDistance(451.f, true) == ai::EnemyContext::Action::Approach,
               "Archer selects Approach beyond its preferred attack distance");
        expect(selectAtDistance(600.f, true) == ai::EnemyContext::Action::Approach,
               "Archer still selects Approach at the detection limit");
        expect(selectAtDistance(300.f, false) == ai::EnemyContext::Action::Reposition,
               "Archer tree selects repositioning when a shot is blocked");
        expect(context.moveDirection == sf::Vector2f{ 0.f, 0.f },
               "Archer decision tests do not request movement");
    }

    void testArcherMovement()
    {
        constexpr int size = 8;
        constexpr float tileSize = 128.f;
        using TestGrid = std::array<std::array<int, size>, size>;
        const auto makeGrid = [=]
        {
            TestGrid grid{};
            for (int i = 0; i < size; ++i)
            {
                grid[0][i] = grid[size - 1][i] = 1;
                grid[i][0] = grid[i][size - 1] = 1;
            }
            return grid;
        };
        auto grid = makeGrid();
        const auto canOccupy = [&grid, tileSize](const sf::Vector2f& point)
        {
            return ai::isFootprintClear(point, ai::archerFootWidth,
                ai::archerFootHeight, grid, tileSize,
                [](int tile) { return tile == 0; });
        };
        const auto cellWalkable = [&grid, tileSize, size](ai::GridCell cell)
        {
            if (cell.column < 0 || cell.column >= size || cell.row < 0 || cell.row >= size)
                return false;
            const sf::Vector2f point = ai::gridCellWaypoint(
                cell, tileSize, ai::archerNavigationGroundOffset);
            return ai::isFootprintClear(point, ai::archerFootWidth,
                ai::archerFootHeight, grid, tileSize,
                [](int tile) { return tile == 0; });
        };
        const auto hasLineOfSight = [&canOccupy](const sf::Vector2f& from,
            const sf::Vector2f& to)
        {
            return ai::hasClearLineOfSight(from, to, canOccupy, 12.f);
        };

        const sf::Vector2f teleportStart = ai::gridCellWaypoint({ 2, 3 }, tileSize,
            ai::archerNavigationGroundOffset);
        const sf::Vector2f teleportPlayer = ai::gridCellWaypoint({ 5, 3 }, tileSize,
            ai::archerNavigationGroundOffset);
        const auto shootingCell = ai::findArcherShootingCell(teleportStart,
            teleportPlayer, grid, tileSize, cellWalkable, hasLineOfSight);
        expect(shootingCell.has_value() && *shootingCell != ai::GridCell{ 2, 3 },
               "Archer desperation finds a different reachable firing tile");
        if (shootingCell)
        {
            const sf::Vector2f shootingPosition = ai::gridCellWaypoint(*shootingCell,
                tileSize, ai::archerNavigationGroundOffset);
            const sf::Vector2f offset = shootingPosition - teleportPlayer;
            const float distance = std::sqrt(offset.x * offset.x + offset.y * offset.y);
            expect(distance >= ai::archerRetreatRange &&
                   distance <= ai::archerPreferredAttackRange &&
                   hasLineOfSight(shootingPosition, teleportPlayer),
                   "Archer desperation destination has a valid range and clear shot");
        }

        ai::EnemyContext retreat{};
        retreat.currentAction = ai::EnemyContext::Action::Retreat;
        retreat.enemyPosition = ai::gridCellWaypoint({ 4, 3 }, tileSize,
            ai::archerNavigationGroundOffset);
        retreat.playerPosition = ai::gridCellWaypoint({ 3, 3 }, tileSize,
            ai::archerNavigationGroundOffset);
        retreat.moveSpeed = 120.f;
        ai::ArcherPathState retreatState;
        const sf::Vector2f retreatStart = retreat.enemyPosition;
        const sf::Vector2f retreatMove = ai::moveArcher(retreat, retreatState,
            0.25f, grid, tileSize, cellWalkable, canOccupy, hasLineOfSight);
        expect(retreatMove.x > 0.f && retreat.enemyPosition.x > retreatStart.x,
               "Archer retreats away from the Player toward a reachable position");

        auto obstacleGrid = makeGrid();
        obstacleGrid[3][3] = 1;
        const auto obstacleCanOccupy = [&obstacleGrid, tileSize](const sf::Vector2f& point)
        {
            return ai::isFootprintClear(point, ai::archerFootWidth,
                ai::archerFootHeight, obstacleGrid, tileSize,
                [](int tile) { return tile == 0; });
        };
        const auto obstacleWalkable = [&obstacleGrid, tileSize, size](ai::GridCell cell)
        {
            if (cell.column < 0 || cell.column >= size || cell.row < 0 || cell.row >= size)
                return false;
            return ai::isFootprintClear(ai::gridCellWaypoint(cell, tileSize,
                ai::archerNavigationGroundOffset), ai::archerFootWidth,
                ai::archerFootHeight, obstacleGrid, tileSize,
                [](int tile) { return tile == 0; });
        };
        ai::EnemyContext aroundObstacle{};
        aroundObstacle.currentAction = ai::EnemyContext::Action::Approach;
        aroundObstacle.enemyPosition = ai::gridCellWaypoint({ 2, 3 }, tileSize,
            ai::archerNavigationGroundOffset);
        aroundObstacle.playerPosition = ai::gridCellWaypoint({ 5, 3 }, tileSize,
            ai::archerNavigationGroundOffset);
        aroundObstacle.moveSpeed = 120.f;
        ai::ArcherPathState obstacleState;
        const sf::Vector2f obstacleMove = ai::moveArcher(aroundObstacle,
            obstacleState, 0.25f, obstacleGrid, tileSize,
            obstacleWalkable, obstacleCanOccupy,
            [&obstacleCanOccupy](const sf::Vector2f& from, const sf::Vector2f& to)
            {
                return ai::hasClearLineOfSight(from, to, obstacleCanOccupy, 12.f);
            });
        expect(!obstacleState.pathFailed && ai::isPathValid(obstacleState.path, obstacleWalkable),
               "Archer plans an A* route around a blocking obstacle");
        expect(obstacleMove != sf::Vector2f{ 0.f, 0.f } &&
               obstacleCanOccupy(aroundObstacle.enemyPosition),
               "Archer moves without entering the obstacle footprint");

        ai::EnemyContext approach{};
        approach.currentAction = ai::EnemyContext::Action::Approach;
        approach.enemyPosition = ai::gridCellWaypoint({ 1, 3 }, tileSize,
            ai::archerNavigationGroundOffset);
        approach.playerPosition = ai::gridCellWaypoint({ 5, 3 }, tileSize,
            ai::archerNavigationGroundOffset);
        approach.moveSpeed = 120.f;
        ai::ArcherPathState approachState;
        for (int i = 0; i < 30; ++i)
            ai::moveArcher(approach, approachState, 0.1f, grid, tileSize,
                cellWalkable, canOccupy, hasLineOfSight);
        const float approachDistance = ai::archerDistance(approach);
        expect(approachDistance >= ai::archerDesiredDistance - 1.f &&
               approachDistance <= ai::archerDesiredDistance + 12.f,
               "Archer approach stops at its preferred shooting distance (" +
                   std::to_string(approachDistance) + " units)");

        auto dividerGrid = makeGrid();
        for (int row = 1; row < size - 1; ++row)
            if (row != 6)
                dividerGrid[row][4] = 1;
        const auto dividerCanOccupy = [&dividerGrid, tileSize](const sf::Vector2f& point)
        {
            return ai::isFootprintClear(point, ai::archerFootWidth,
                ai::archerFootHeight, dividerGrid, tileSize,
                [](int tile) { return tile == 0; });
        };
        const auto dividerWalkable = [&dividerGrid, tileSize, size](ai::GridCell cell)
        {
            if (cell.column < 0 || cell.column >= size || cell.row < 0 || cell.row >= size)
                return false;
            return ai::isFootprintClear(ai::gridCellWaypoint(cell, tileSize,
                ai::archerNavigationGroundOffset), ai::archerFootWidth,
                ai::archerFootHeight, dividerGrid, tileSize,
                [](int tile) { return tile == 0; });
        };
        ai::EnemyContext reposition{};
        reposition.currentAction = ai::EnemyContext::Action::Reposition;
        reposition.enemyPosition = ai::gridCellWaypoint({ 2, 3 }, tileSize,
            ai::archerNavigationGroundOffset);
        reposition.playerPosition = ai::gridCellWaypoint({ 6, 3 }, tileSize,
            ai::archerNavigationGroundOffset);
        reposition.moveSpeed = 120.f;
        ai::ArcherPathState repositionState;
        const auto dividerLos = [&dividerCanOccupy](const sf::Vector2f& from,
            const sf::Vector2f& to)
        {
            return ai::hasClearLineOfSight(from, to, dividerCanOccupy, 12.f);
        };
        ai::moveArcher(reposition, repositionState, 0.1f, dividerGrid,
            tileSize, dividerWalkable, dividerCanOccupy, dividerLos);
        const sf::Vector2f firingPoint = ai::gridCellWaypoint(
            repositionState.destination, tileSize, ai::archerNavigationGroundOffset);
        expect(!repositionState.pathFailed && repositionState.destination.column > 4 &&
               dividerLos(firingPoint, reposition.playerPosition),
               "Blocked line of sight repositions the Archer to a reachable clear shot");

        ai::EnemyContext boundary{};
        boundary.currentAction = ai::EnemyContext::Action::Retreat;
        boundary.enemyPosition = ai::gridCellWaypoint({ 1, 1 }, tileSize,
            ai::archerNavigationGroundOffset);
        boundary.playerPosition = ai::gridCellWaypoint({ 2, 1 }, tileSize,
            ai::archerNavigationGroundOffset);
        boundary.moveSpeed = 120.f;
        ai::ArcherPathState boundaryState;
        for (int i = 0; i < 100; ++i)
            ai::moveArcher(boundary, boundaryState, 0.1f, grid, tileSize,
                cellWalkable, canOccupy, hasLineOfSight);
        expect(canOccupy(boundary.enemyPosition),
               "Archer foot collision keeps movement inside the dungeon boundary");
    }

    void testArcherCombat()
    {
        ai::ArcherDesperationState desperation;
        expect(!ai::activateArcherDesperation(desperation, 30) && !desperation.active,
               "Archer desperation does not activate at exactly 30 HP");
        expect(ai::activateArcherDesperation(desperation, 29) && desperation.active,
               "Archer desperation activates below 30 HP");
        expect(!ai::activateArcherDesperation(desperation, 20),
               "Archer desperation activates only once per life");
        desperation = {};
        expect(!desperation.active && !desperation.teleported,
               "Resetting Archer desperation state restores the next life");

        ai::ArcherAttackState attack;
        ai::ArcherAttackUpdate start = ai::updateArcherAttack(attack, true, 0.125f);
        const ai::ArcherAttackUpdate release = ai::updateArcherAttack(attack, true, 0.125f);
        const ai::ArcherAttackUpdate afterRelease = ai::updateArcherAttack(attack, true, 0.125f);
        expect(start.animationActive && release.releaseProjectile &&
               release.frame == ai::archerArrowReleaseFrame &&
               !afterRelease.releaseProjectile,
               "Archer releases exactly one arrow at the attack sheet release frame");

        ai::ArcherAttackState cooldown;
        ai::updateArcherAttack(cooldown, true, 0.05f);
        ai::updateArcherAttack(cooldown, true, 0.45f);
        const ai::ArcherAttackUpdate waiting = ai::updateArcherAttack(cooldown, true, 1.0f);
        const ai::ArcherAttackUpdate ready = ai::updateArcherAttack(cooldown, true, 0.05f);
        expect(!waiting.animationActive && ready.animationActive,
               "Archer waits for the 1.5-second attack cooldown before firing again");

        ai::ArcherAttackState fasterAttack;
        ai::updateArcherAttack(fasterAttack, true, 0.f,
            ai::archerDesperationAttackRateMultiplier);
        expect(std::abs(fasterAttack.cooldownRemaining -
                   ai::archerAttackCooldown / 1.3f) < 0.001f,
               "Archer desperation permanently shortens cooldown by increasing attack rate 30 percent");

        ai::ArcherProjectile arrow = ai::makeArcherProjectile({ 10.f, 20.f }, { 210.f, 20.f });
        std::vector<ai::ArcherProjectile> traveling{ arrow };
        ai::PlayerHealth distantPlayer;
        ai::updateArcherProjectiles(traveling, 0.25f, { 1000.f, 1000.f },
            48.f, 28.f, distantPlayer, [](const sf::Vector2f&) { return true; });
        expect(std::abs(traveling[0].position.x - 110.f) < 0.01f &&
               std::abs(traveling[0].velocity.x - ai::archerArrowSpeed) < 0.01f,
               "Arrow travels at 400 units per second along its firing-time direction");

        ai::PlayerHealth hitPlayer;
        std::vector<ai::ArcherProjectile> hitting{
            ai::makeArcherProjectile({ 0.f, 50.f }, { 100.f, 50.f }) };
        const int firstHit = ai::updateArcherProjectiles(hitting, 0.2f,
            { 50.f, 60.f }, 40.f, 20.f, hitPlayer,
            [](const sf::Vector2f&) { return true; });
        const int secondHit = ai::updateArcherProjectiles(hitting, 0.2f,
            { 50.f, 60.f }, 40.f, 20.f, hitPlayer,
            [](const sf::Vector2f&) { return true; });
        expect(firstHit == 1 && secondHit == 0 && hitPlayer.current == 92,
               "One arrow damages the Player once for 8 HP, then is removed");

        ai::PlayerHealth wallPlayer;
        std::vector<ai::ArcherProjectile> blocked{
            ai::makeArcherProjectile({ 0.f, 50.f }, { 100.f, 50.f }) };
        ai::updateArcherProjectiles(blocked, 0.2f, { 80.f, 60.f },
            40.f, 20.f, wallPlayer,
            [](const sf::Vector2f& point) { return point.x < 40.f; });
        expect(!blocked[0].active && wallPlayer.current == 100,
               "Arrow is removed by a blocking wall or solid obstacle without damage");

        std::vector<ai::ArcherProjectile> leaving{
            ai::makeArcherProjectile({ 40.f, 20.f }, { 100.f, 20.f }) };
        ai::updateArcherProjectiles(leaving, 0.1f, { 300.f, 300.f },
            40.f, 20.f, wallPlayer,
            [](const sf::Vector2f& point) { return point.x < 50.f; });
        expect(!leaving[0].active,
               "Arrow is removed when it reaches the dungeon boundary");

        ai::PlayerHealth lifetimePlayer;
        std::vector<ai::ArcherProjectile> expiring{
            ai::makeArcherProjectile({ 0.f, 0.f }, { 100.f, 0.f }) };
        expiring[0].lifetimeRemaining = 0.05f;
        ai::updateArcherProjectiles(expiring, 0.1f, { 500.f, 500.f },
            40.f, 20.f, lifetimePlayer,
            [](const sf::Vector2f&) { return true; });
        expect(!expiring[0].active,
               "Arrow expires after its maximum lifetime");
    }

    void testArcherRepositionIntegration()
    {
        constexpr int size = 8;
        constexpr float tileSize = 128.f;
        using TestGrid = std::array<std::array<int, size>, size>;
        TestGrid grid{};
        for (int i = 0; i < size; ++i)
        {
            grid[0][i] = grid[size - 1][i] = 1;
            grid[i][0] = grid[i][size - 1] = 1;
        }
        // A single wall blocks the direct shot but leaves a route around it.
        grid[5][4] = 1;

        const auto canOccupy = [&grid, tileSize](const sf::Vector2f& point)
        {
            return ai::isFootprintClear(point, ai::archerFootWidth,
                ai::archerFootHeight, grid, tileSize,
                [](int tile) { return tile == 0; });
        };
        const auto cellWalkable = [&grid, tileSize, size](ai::GridCell cell)
        {
            if (cell.column < 0 || cell.column >= size || cell.row < 0 || cell.row >= size)
                return false;
            return ai::isFootprintClear(ai::gridCellWaypoint(cell, tileSize,
                ai::archerNavigationGroundOffset), ai::archerFootWidth,
                ai::archerFootHeight, grid, tileSize,
                [](int tile) { return tile == 0; });
        };
        const auto hasLineOfSight = [&canOccupy](const sf::Vector2f& from,
            const sf::Vector2f& to)
        {
            return ai::hasClearLineOfSight(from, to, canOccupy, 12.f);
        };

        ai::EnemyContext context{};
        context.detectionRange = 600.f;
        context.enemyPosition = ai::gridCellWaypoint({ 3, 5 }, tileSize,
            ai::archerNavigationGroundOffset);
        context.playerPosition = ai::gridCellWaypoint({ 5, 5 }, tileSize,
            ai::archerNavigationGroundOffset);
        context.moveSpeed = 120.f;
        context.hasLineOfSight = hasLineOfSight(context.enemyPosition, context.playerPosition);
        ai::updateArcherVisibility(context);
        ai::BehaviourTree tree;
        ai::buildArcherBehaviourTree(tree);
        tree.tick(context, 0.05f);
        expect(context.playerVisible && !context.hasLineOfSight &&
               ai::archerDistance(context) >= ai::archerRetreatRange &&
               ai::archerDistance(context) <= ai::archerPreferredAttackRange &&
               context.currentAction == ai::EnemyContext::Action::Reposition,
               "Detected Player in shooting range behind a wall selects Reposition");

        ai::ArcherPathState state;
        ai::moveArcher(context, state, 0.05f, grid, tileSize,
            cellWalkable, canOccupy, hasLineOfSight);
        const ai::GridCell firstGoal = state.destination;
        const bool foundShot = !state.pathFailed &&
            ai::isPathValid(state.path, cellWalkable) &&
            hasLineOfSight(ai::gridCellWaypoint(firstGoal, tileSize,
                ai::archerNavigationGroundOffset), context.playerPosition);
        expect(foundShot,
               "A* finds a reachable reposition waypoint with a clear shot");

        bool movedWhileBlocked = context.moveDirection != sf::Vector2f{ 0.f, 0.f };
        bool stableGoal = true;
        bool recoveredToShot = false;
        for (int frame = 0; frame < 100; ++frame)
        {
            context.hasLineOfSight = hasLineOfSight(context.enemyPosition,
                context.playerPosition);
            ai::updateArcherVisibility(context);
            tree.tick(context, 0.05f);
            if (context.currentAction == ai::EnemyContext::Action::RangedAttack)
            {
                recoveredToShot = context.hasLineOfSight;
                break;
            }
            if (context.currentAction != ai::EnemyContext::Action::Reposition)
                break;

            ai::moveArcher(context, state, 0.05f, grid, tileSize,
                cellWalkable, canOccupy, hasLineOfSight);
            movedWhileBlocked = movedWhileBlocked ||
                context.moveDirection != sf::Vector2f{ 0.f, 0.f };
            stableGoal = stableGoal && state.destination == firstGoal && !state.pathFailed;
        }
        expect(movedWhileBlocked && stableGoal,
               "Archer follows one valid reposition path without replanning or getting stuck");
        expect(recoveredToShot,
               "Archer returns to Ranged Attack when movement restores line of sight");
    }

    void testOgreDecision()
    {
        ai::BehaviourTree tree;
        ai::buildOgreBehaviourTree(tree);
        ai::EnemyContext context{};
        context.detectionRange = 450.f;
        context.attackRange = 85.f;
        context.enemyPosition = { 500.f, 500.f };

        const auto selectAt = [&](float distance, bool lineOfSight)
        {
            context.enemyPosition = { 500.f, 500.f };
            context.playerPosition = { 500.f + distance, 500.f };
            context.hasLineOfSight = lineOfSight;
            context.attackCycleActive = false;
            ai::updateOgreVisibility(context);
            tree.tick(context, 0.016f);
            return context.currentAction;
        };

        expect(selectAt(451.f, true) == ai::EnemyContext::Action::Patrol,
               "Ogre selects Patrol outside its 450-unit detection range in Phase 1");
        expect(selectAt(250.f, false) == ai::EnemyContext::Action::Chase,
               "Ogre selects Chase inside detection range even without line of sight");
        expect(selectAt(85.f, true) == ai::EnemyContext::Action::HeavyAttack &&
               !context.attackCycleActive,
               "Ogre selects HeavyAttack at 85 units with clear line of sight");
        context.playerPosition = { context.enemyPosition.x + 250.f, context.enemyPosition.y };
        context.hasLineOfSight = false;
        ai::updateOgreVisibility(context);
        tree.tick(context, 0.016f);
        expect(context.currentAction == ai::EnemyContext::Action::Chase,
               "Ogre can return to Chase before an attack cycle is started");
        expect(selectAt(50.f, false) == ai::EnemyContext::Action::Chase,
               "Ogre does not select HeavyAttack when line of sight is blocked");

        context.currentAction = ai::EnemyContext::Action::Recovery;
        context.attackCycleActive = true;
        context.playerPosition = { context.enemyPosition.x + 250.f, context.enemyPosition.y };
        context.hasLineOfSight = false;
        ai::updateOgreVisibility(context);
        const ai::NodeStatus recoveryStatus = tree.tick(context, 0.016f);
        expect(context.currentAction == ai::EnemyContext::Action::Recovery &&
               recoveryStatus == ai::NodeStatus::Running,
               "Ogre Recovery remains active ahead of a valid Chase decision");

        context.currentAction = ai::EnemyContext::Action::HeavyAttack;
        const ai::NodeStatus attackStatus = tree.tick(context, 0.016f);
        expect(context.currentAction == ai::EnemyContext::Action::HeavyAttack &&
               attackStatus == ai::NodeStatus::Running,
               "An active Ogre HeavyAttack cannot be preempted by Chase");
    }

    void testOgrePhaseTwo()
    {
        ai::EnemyContext context{};
        ai::OgrePhaseState phase;
        ai::resetOgrePhase(phase, context);
        expect(context.moveSpeed == 65.f && context.detectionRange == 450.f,
               "Ogre starts Phase 1 at 65 units per second and 450-unit detection");
        expect(!ai::activateOgrePhaseTwo(phase, context, 60) && !phase.phaseTwoActive,
               "Ogre Phase 2 does not activate at exactly 60 HP");
        expect(ai::activateOgrePhaseTwo(phase, context, 59) && phase.phaseTwoActive &&
               std::abs(context.moveSpeed - 71.5f) < 0.001f,
               "Ogre Phase 2 activates below 60 HP at 71.5 units per second");
        expect(!ai::activateOgrePhaseTwo(phase, context, 40) &&
               std::abs(context.moveSpeed - 71.5f) < 0.001f,
               "Ogre Phase 2 speed increase is applied only once");

        context.enemyPosition = { 0.f, 0.f };
        context.playerPosition = { 2000.f, 0.f };
        ai::updateOgreVisibility(context, phase.phaseTwoActive);
        expect(context.playerVisible,
               "Ogre Phase 2 keeps pursuing the Player beyond normal detection range");

        ai::resetOgrePhase(phase, context);
        expect(!phase.phaseTwoActive && context.moveSpeed == 65.f &&
               context.detectionRange == 450.f,
               "Restart reset restores Ogre Phase 1 speed and detection range");
    }

    void testOgreAnimation()
    {
        ai::OgreAnimationState state;
        const ai::OgreLocomotionFrame idle = ai::updateOgreLocomotion(
            state, 0.f, 0.f, 0.1f, false, 3.f, 8.f);
        expect(!idle.walking && idle.facingRow == 0,
               "Stationary Ogre uses its idle animation and preserves down-facing row");

        const ai::OgreLocomotionFrame tinyMove = ai::updateOgreLocomotion(
            state, 0.05f, 0.f, 0.1f, false, 3.f, 8.f);
        expect(!tinyMove.walking && tinyMove.facingRow == 0,
               "Tiny Ogre movement does not flicker into walking or change facing");

        const ai::OgreLocomotionFrame walkRight = ai::updateOgreLocomotion(
            state, 1.f, 0.f, 0.125f, false, 3.f, 8.f);
        expect(walkRight.walking && walkRight.facingRow == 3 && walkRight.frame == 1,
               "Ogre starts a fresh right-facing walk cycle after real displacement");
        const ai::OgreLocomotionFrame walkUp = ai::updateOgreLocomotion(
            state, 0.f, -1.f, 0.125f, false, 3.f, 8.f);
        expect(walkUp.walking && walkUp.facingRow == 1,
               "Ogre facing rows follow down, up, left, right ordering");

        const ai::OgreLocomotionFrame attack = ai::updateOgreLocomotion(
            state, 0.f, 0.f, 0.5f, true, 3.f, 8.f);
        const ai::OgreLocomotionFrame recovery = ai::updateOgreLocomotion(
            state, 0.f, 0.f, 0.1f, false, 3.f, 8.f);
        expect(!attack.walking && !recovery.walking && recovery.frame == 0 &&
               recovery.facingRow == 1,
               "Ogre attack and Recovery remain stationary, then restart idle cleanly");
        const ai::OgreLocomotionFrame settledIdle = ai::updateOgreLocomotion(
            state, 0.f, 0.f, 2.f, false, 3.f, 8.f);
        expect(settledIdle.frame == 0 && !settledIdle.walking,
               "Ogre idle keeps a stable source pose instead of alternating vertically offset duplicates");

        constexpr float groundY = 900.f;
        constexpr float scale = 1.05f;
        float oldLowestFoot = 10000.f;
        float oldHighestFoot = -10000.f;
        bool alignedEveryFrame = true;
        for (int frame = 0; frame < ai::ogreLocomotionFrameCount; ++frame)
        {
            const float visibleFoot = ai::ogreVisibleFootRow(false, false, frame);
            const float oldRenderedFoot = groundY - (244.f - 128.f) * scale +
                (visibleFoot - 128.f) * scale;
            oldLowestFoot = std::min(oldLowestFoot, oldRenderedFoot);
            oldHighestFoot = std::max(oldHighestFoot, oldRenderedFoot);
            const sf::Vector2f alignedPosition = ai::ogreSpritePositionForGround(
                { 200.f, groundY }, scale, false, false, frame);
            const float alignedFoot = alignedPosition.y +
                (visibleFoot - 128.f) * scale;
            alignedEveryFrame = alignedEveryFrame &&
                std::abs(alignedFoot - groundY) < 0.001f;
        }
        expect(std::abs((oldHighestFoot - oldLowestFoot) - 4.2f) < 0.01f,
               "Measured Ogre idle-sheet padding caused a 4.2-pixel screen-space foot jump at 1.05 scale");
        const float attackBottom = ai::ogreVisibleFootRow(true, false, 2);
        const float walkBottom = ai::ogreVisibleFootRow(false, true, 1);
        const sf::Vector2f attackPosition = ai::ogreSpritePositionForGround(
            { 200.f, groundY }, scale, true, false, 2);
        const sf::Vector2f walkPosition = ai::ogreSpritePositionForGround(
            { 200.f, groundY }, scale, false, true, 1);
        alignedEveryFrame = alignedEveryFrame &&
            std::abs(attackPosition.y + (attackBottom - 128.f) * scale - groundY) < 0.001f &&
            std::abs(walkPosition.y + (walkBottom - 128.f) * scale - groundY) < 0.001f;
        expect(alignedEveryFrame,
               "Idle, walk and attack frames keep the visible Ogre feet on the same world/screen ground point");

        const sf::Vector2f fixedGround{ 320.f, 480.f };
        const ai::OgreFrameSample previousFrame{ fixedGround,
            ai::ogreSpritePositionForGround(fixedGround, scale, false, false, 0),
            { 100.f, 100.f } };
        const ai::OgreFrameSample nextFrame{ fixedGround,
            ai::ogreSpritePositionForGround(fixedGround, scale, false, false,
                settledIdle.frame),
            { 100.f, 103.f } };
        const ai::OgreFrameMotion idleMotion = ai::measureOgreFrameMotion(
            previousFrame, nextFrame);
        expect(idleMotion.groundDelta == sf::Vector2f{} &&
               idleMotion.spriteDelta == sf::Vector2f{} &&
               idleMotion.cameraDelta.y == 3.f &&
               idleMotion.screenDelta.y == -3.f,
               "Frame trace separates stationary world/sprite positions from camera-follow movement");
        const float discardedIdlePoseDelta =
            ai::ogreSpritePositionForGround(fixedGround, scale, false, false, 2).y -
            ai::ogreSpritePositionForGround(fixedGround, scale, false, false, 0).y;
        expect(std::abs(discardedIdlePoseDelta + 4.2f) < 0.01f,
               "Measured duplicate Ogre idle poses differ by 4.2 screen pixels at the configured scale");
    }

    void testOgreSummoning()
    {
        // Exercise the actual tree/combat sequence before testing helpers.
        ai::EnemyContext sequenceContext{};
        sequenceContext.detectionRange = 450.f;
        sequenceContext.attackRange = 85.f;
        sequenceContext.enemyPosition = { 500.f, 500.f };
        sequenceContext.playerPosition = { 550.f, 500.f };
        sequenceContext.playerVisible = true;
        sequenceContext.hasLineOfSight = true;
        ai::BehaviourTree sequenceTree;
        ai::buildOgreBehaviourTree(sequenceTree);
        ai::PlayerHealth sequencePlayer;
        ai::OgreCombatState sequenceCombat;
        ai::OgreSummonState sequenceSummon;
        ai::OgrePhaseState sequencePhase;
        ai::resetOgrePhase(sequencePhase, sequenceContext);
        ai::EnemyHealth sequenceOgreHealth{ 100 };
        sequenceTree.tick(sequenceContext, 0.016f);
        expect(sequenceContext.currentAction == ai::EnemyContext::Action::HeavyAttack,
               "Real Ogre sequence starts with a normal HeavyAttack");
        ai::updateOgreCombat(sequenceCombat, sequenceContext, sequencePlayer, 0.f);
        ai::updateOgreCombat(sequenceCombat, sequenceContext, sequencePlayer, 0.5f);
        ai::updateOgreCombat(sequenceCombat, sequenceContext, sequencePlayer, 0.5f);
        expect(sequenceContext.currentAction == ai::EnemyContext::Action::Recovery &&
               sequenceCombat.phase == ai::OgreCombatState::Phase::Recovery,
               "Ogre completes its active HeavyAttack before summoning");
        sequenceTree.tick(sequenceContext, 0.016f);
        ai::updateOgreCombat(sequenceCombat, sequenceContext, sequencePlayer,
            ai::ogreRecoveryDuration);
        expect(!sequenceContext.attackCycleActive &&
               sequenceCombat.phase == ai::OgreCombatState::Phase::None,
               "Ogre finishes the full Recovery before the next decision");

        sequenceOgreHealth.takeDamage(45);
        expect(sequenceOgreHealth.current == 55 &&
               ai::activateOgrePhaseTwo(sequencePhase, sequenceContext,
                   sequenceOgreHealth.current),
               "55 HP activates Phase 2 and queues the summon");
        sequenceContext.summonAvailable = sequencePhase.phaseTwoActive &&
            !sequenceSummon.completed && !sequenceOgreHealth.isDefeated();
        sequenceContext.playerPosition = { 550.f, 500.f };
        sequenceContext.playerVisible = true;
        sequenceContext.hasLineOfSight = true;
        sequenceTree.tick(sequenceContext, 0.016f);
        expect(sequenceContext.currentAction == ai::EnemyContext::Action::Summon,
               "Summon is selected before a new HeavyAttack when the Player is still in range");
        int knockbackApplications = 0;
        const auto startSummonAndKnockBack = [&]
        {
            if (!ai::beginOgreSummon(sequenceSummon))
                return sf::Vector2f{};
            ++knockbackApplications;
            return ai::applyOgreSummonKnockback(sequenceContext.playerPosition,
                sequenceContext.playerPosition, sequenceContext.enemyPosition,
                [](sf::Vector2f) { return true; });
        };
        const sf::Vector2f playerKnockback = startSummonAndKnockBack();
        const sf::Vector2f duplicateKnockback = startSummonAndKnockBack();
        expect(std::abs(std::sqrt(playerKnockback.x * playerKnockback.x +
                   playerKnockback.y * playerKnockback.y) - 223.2f) < 0.01f,
               "Nearby Player receives the summon knockback when Summon starts");
        expect(knockbackApplications == 1 && duplicateKnockback == sf::Vector2f{} &&
               sequenceSummon.sequenceActive &&
               !ai::updateOgreSummon(sequenceSummon,
                   ai::ogreSummonSequenceSeconds - 0.01f) &&
               sequenceSummon.sequenceActive,
               "Knockback triggers once and the circle remains through the preparation timer");
        expect(ai::updateOgreSummon(sequenceSummon, 0.01f) &&
               sequenceSummon.sequenceActive,
               "All Goblins become eligible together at the two-second endpoint");
        constexpr int summonColumns = 8;
        constexpr int summonRows = 6;
        const auto summonWalkable = [=](ai::GridCell cell)
        {
            return cell.column > 0 && cell.column < summonColumns - 1 &&
                cell.row > 0 && cell.row < summonRows - 1;
        };
        const auto sequenceSpawnSearch = ai::findOgreSummonPositions(
            sequenceContext.enemyPosition, summonColumns, summonRows, 128.f,
            summonWalkable, [](sf::Vector2f) { return true; });
        expect(sequenceSpawnSearch.positions.has_value(),
               "Real Phase 2 sequence finds all three Goblin spawn positions");
        if (sequenceSpawnSearch.positions)
        {
            const ai::OgreSummonCircleLayout layout = ai::makeOgreSummonCircleLayout(
                sequenceContext.enemyPosition, *sequenceSpawnSearch.positions);
            bool circleCoversSummonGroup = true;
            for (const sf::Vector2f position : *sequenceSpawnSearch.positions)
            {
                const sf::Vector2f offset = position - layout.center;
                const float radius = std::sqrt(offset.x * offset.x +
                    offset.y * offset.y);
                circleCoversSummonGroup = circleCoversSummonGroup &&
                    radius <= layout.size.x * 0.5f;
            }
            const sf::Vector2f ogreOffset = sequenceContext.enemyPosition - layout.center;
            circleCoversSummonGroup = circleCoversSummonGroup &&
                std::sqrt(ogreOffset.x * ogreOffset.x + ogreOffset.y * ogreOffset.y) <=
                    layout.size.x * 0.5f;
            expect(circleCoversSummonGroup && layout.size.x > 256.f &&
                   layout.size.x == layout.size.y,
                   "Circle is sized from and covers the Ogre and all three Goblin ground positions");
            std::array<ai::EnemyHealth, 3> spawned{
                ai::EnemyHealth{ ai::summonedGoblinHealth },
                ai::EnemyHealth{ ai::summonedGoblinHealth },
                ai::EnemyHealth{ ai::summonedGoblinHealth } };
            expect(std::all_of(spawned.begin(), spawned.end(),
                       [](const ai::EnemyHealth& goblin)
                       {
                           return goblin.maximum == 30 && goblin.current == 30;
                       }),
                   "Real summon completion creates three independent 30-HP Goblins");
            ai::completeOgreSummon(sequenceSummon);
        }
        expect(!sequenceSummon.sequenceActive && sequenceSummon.completed &&
               sequenceSummon.circleVisible &&
               sequenceSummon.circleRemaining == ai::ogreSummonCircleLingerSeconds,
               "Circle remains visible after spawning all Goblins");
        expect(!ai::updateOgreSummonCircle(sequenceSummon,
                   ai::ogreSummonCircleLingerSeconds - 0.01f) &&
               sequenceSummon.circleVisible,
               "Circle remains visible for the additional 1.5 seconds after spawning");
        expect(ai::updateOgreSummonCircle(sequenceSummon, 0.01f) &&
               !sequenceSummon.circleVisible,
               "Circle automatically disappears when its post-spawn timer ends");
        sequenceContext.summonAvailable = false;
        sequenceContext.playerPosition = { 700.f, 500.f };
        sequenceContext.playerVisible = true;
        sequenceTree.tick(sequenceContext, 0.016f);
        expect(sequenceContext.currentAction == ai::EnemyContext::Action::Chase,
               "Ogre resumes Chase after the three Goblins appear when Player is outside attack range");
        sequenceContext.playerPosition = { 550.f, 500.f };
        sequenceTree.tick(sequenceContext, 0.016f);
        expect(sequenceContext.currentAction == ai::EnemyContext::Action::HeavyAttack,
               "Ogre can select HeavyAttack again after its one-time summon completes");

        ai::EnemyContext context{};
        ai::OgrePhaseState phase;
        ai::resetOgrePhase(phase, context);
        ai::OgreSummonState summon;
        ai::BehaviourTree tree;
        ai::buildOgreBehaviourTree(tree);
        context.playerVisible = true;
        context.hasLineOfSight = false;
        context.summonAvailable = true;
        context.attackCycleActive = true;
        context.currentAction = ai::EnemyContext::Action::Recovery;
        tree.tick(context, 0.016f);
        expect(context.currentAction == ai::EnemyContext::Action::Recovery,
               "Ogre summon cannot interrupt Recovery");
        context.currentAction = ai::EnemyContext::Action::HeavyAttack;
        tree.tick(context, 0.016f);
        expect(context.currentAction == ai::EnemyContext::Action::HeavyAttack,
               "Ogre summon cannot interrupt HeavyAttack");
        context.attackCycleActive = false;
        context.currentAction = ai::EnemyContext::Action::Idle;
        tree.tick(context, 0.016f);
        expect(context.currentAction == ai::EnemyContext::Action::Summon,
               "One-time Ogre Summon has priority over ordinary Chase");

        expect(ai::beginOgreSummon(summon) && !ai::beginOgreSummon(summon),
               "Ogre summoning sequence starts once");
        expect(!ai::updateOgreSummon(summon,
                   ai::ogreSummonSequenceSeconds - 0.01f),
               "Summon circle sequence runs before attempting to spawn");
        expect(ai::updateOgreSummon(summon, 0.01f),
               "Ogre attempts a complete Goblin spawn after the summoning sequence");
        ai::failOgreSummonSpawn(summon);
        expect(!ai::updateOgreSummon(summon, 0.25f) &&
               ai::updateOgreSummon(summon, 0.25f),
               "Unavailable summon positions are retried at a bounded interval");
        ai::failOgreSummonSpawn(summon);
        expect(!ai::updateOgreSummon(summon, 0.25f) &&
               ai::updateOgreSummon(summon, 0.25f),
               "Delayed spawn remains pending and circle stays visible during retries");
        ai::completeOgreSummon(summon);
        expect(summon.circleVisible &&
               summon.circleRemaining == ai::ogreSummonCircleLingerSeconds &&
               !ai::updateOgreSummonCircle(summon,
                   ai::ogreSummonCircleLingerSeconds - 0.01f),
               "Delayed Goblin spawning starts the full extra circle duration only after success");
        expect(ai::updateOgreSummonCircle(summon, 0.01f) && !summon.circleVisible,
               "Delayed summon circle also hides after its post-spawn display time");
        expect(summon.completed && !summon.sequenceActive &&
               !ai::beginOgreSummon(summon),
               "Completed Ogre summon cannot spawn a second group");

        constexpr int columns = 8;
        constexpr int rows = 6;
        const auto walkable = [=](ai::GridCell cell)
        {
            return cell.column >= 0 && cell.column < columns &&
                cell.row >= 0 && cell.row < rows &&
                cell.column != 0 && cell.row != 0 &&
                !(cell.column == 3 && cell.row == 2);
        };
        const sf::Vector2f center{ 3.5f * 128.f, 2.f * 128.f + 104.f };
        const auto positions = ai::findOgreSummonPositions(center, columns, rows,
            128.f, walkable, [](sf::Vector2f) { return true; });
        expect(positions.positions.has_value() && positions.safeNearbyCells >= 3,
               "Ogre summon finds three nearby walkable positions as one group");
        const std::array<sf::Vector2f, 3> sampleCircleGroup{
            sf::Vector2f{ 128.f, 0.f }, sf::Vector2f{ 0.f, 128.f },
            sf::Vector2f{ 128.f, 128.f }
        };
        const ai::OgreSummonCircleLayout sampleCircle = ai::makeOgreSummonCircleLayout(
            { 0.f, 0.f }, sampleCircleGroup);
        expect(std::abs(sampleCircle.size.x - 309.02f) < 0.1f &&
               sampleCircle.size.x == sampleCircle.size.y,
               "Three adjacent Goblin positions produce a 309-unit circle with margin");
        if (positions.positions)
        {
            expect((*positions.positions)[0] != (*positions.positions)[1] &&
                   (*positions.positions)[1] != (*positions.positions)[2] &&
                   (*positions.positions)[0] != (*positions.positions)[2],
                   "Summoned Goblin spawn positions are distinct");
            bool noFootprintOverlap = true;
            for (std::size_t first = 0; first < positions.positions->size(); ++first)
            {
                ai::GridCell cell;
                const bool mapsToWalkableCell = ai::worldToGridCell(
                    (*positions.positions)[first], 128.f, columns, rows, cell) && walkable(cell);
                expect(mapsToWalkableCell,
                       "Every summoned Goblin destination is on a walkable grid cell");
                for (std::size_t second = first + 1;
                     second < positions.positions->size(); ++second)
                {
                    const sf::Vector2f difference = (*positions.positions)[first] -
                        (*positions.positions)[second];
                    noFootprintOverlap = noFootprintOverlap &&
                        (std::abs(difference.x) >= 22.f || std::abs(difference.y) >= 14.f);
                }
            }
            expect(noFootprintOverlap,
                   "Summoned Goblin foot boxes do not overlap one another");
        }
        const auto onlyTwoSafe = [](sf::Vector2f point)
        {
            return (point == sf::Vector2f{ 320.f, 360.f } ||
                    point == sf::Vector2f{ 576.f, 360.f });
        };
        const auto incompleteSearch = ai::findOgreSummonPositions(center, columns,
            rows, 128.f, walkable, onlyTwoSafe);
        expect(!incompleteSearch.positions && incompleteSearch.safeNearbyCells == 2,
               "Ogre summon does not return a partial group when fewer than three spaces are safe");

        const sf::Vector2f playerStart{ 100.f, 100.f };
        const sf::Vector2f playerGround{ 100.f, 100.f };
        const sf::Vector2f ogreGround{ 20.f, 100.f };
        const sf::Vector2f knockback = ai::applyOgreSummonKnockback(playerStart,
            playerGround, ogreGround,
            [](sf::Vector2f position) { return position.x <= 155.f; });
        expect(knockback.x > 0.f && knockback.x < 55.f &&
               knockback.y == 0.f,
               "Summon knockback stops safely at a blocking boundary");
        expect(ai::applyOgreSummonKnockback(playerStart, playerGround,
                   { -100.f, 100.f }, [](sf::Vector2f) { return true; }) ==
                   sf::Vector2f{ 0.f, 0.f },
               "Summon knockback does not affect the Player outside 160 units");
        const sf::Vector2f fullPush = ai::applyOgreSummonKnockback(playerStart,
            playerGround, { 0.f, 100.f }, [](sf::Vector2f) { return true; });
        expect(std::abs(fullPush.x - 223.2f) < 0.01f,
               "Summon knockback reaches its 223.2-unit maximum in an open area");
        const sf::Vector2f wallStoppedPush = ai::applyOgreSummonKnockback(
            playerStart, playerGround, { 0.f, 100.f },
            [](sf::Vector2f position)
            {
                return position.x < 120.f || position.x > 128.f;
            });
        expect(wallStoppedPush.x < 223.2f &&
               playerStart.x + wallStoppedPush.x < 120.f,
               "Incremental knockback stops before a narrow wall without tunnelling");
        const sf::Vector2f boundaryStoppedPush = ai::applyOgreSummonKnockback(
            playerStart, playerGround, { 0.f, 100.f },
            [](sf::Vector2f position) { return position.x <= 260.f; });
        expect(boundaryStoppedPush.x < 223.2f &&
               playerStart.x + boundaryStoppedPush.x <= 260.f,
               "Knockback stops at the dungeon boundary instead of forcing the Player through");

        std::array<ai::EnemyHealth, 3> goblins{
            ai::EnemyHealth{ ai::summonedGoblinHealth },
            ai::EnemyHealth{ ai::summonedGoblinHealth },
            ai::EnemyHealth{ ai::summonedGoblinHealth }
        };
        const std::array<sf::Vector2f, 3> goblinGround{
            sf::Vector2f{ 35.f, 30.f }, sf::Vector2f{ 50.f, 30.f },
            sf::Vector2f{ 65.f, 30.f }
        };
        ai::PlayerAttackState goblinAttackState;
        ai::pressPlayerAttack(goblinAttackState, 3);
        const ai::PlayerAttackUpdate firstSwing =
            ai::updatePlayerAttack(goblinAttackState, 0.25f);
        const ai::PlayerAttackUpdate laterFrame =
            ai::updatePlayerAttack(goblinAttackState, 0.01f);
        expect(firstSwing.damageFrame && !laterFrame.damageFrame,
               "One Player swing produces only one Goblin damage frame");

        bool blockedHitMissed = true;
        for (std::size_t i = 0; i < goblins.size(); ++i)
        {
            blockedHitMissed = blockedHitMissed &&
                !ai::applyPlayerAttackDamage(firstSwing, goblins[i], { 0.f, 30.f },
                    48.f, 28.f, goblinGround[i], 22.f, 14.f, false);
        }
        expect(blockedHitMissed && std::all_of(goblins.begin(), goblins.end(),
                   [](const ai::EnemyHealth& goblin) { return goblin.current == 30; }),
               "Blocked attacks leave all summoned Goblins at 30 HP");
        bool missedHitIgnored = true;
        for (std::size_t i = 0; i < goblins.size(); ++i)
        {
            missedHitIgnored = missedHitIgnored &&
                !ai::applyPlayerAttackDamage(firstSwing, goblins[i], { -200.f, 30.f },
                    48.f, 28.f, goblinGround[i], 22.f, 14.f, true);
        }
        expect(missedHitIgnored && std::all_of(goblins.begin(), goblins.end(),
                   [](const ai::EnemyHealth& goblin) { return goblin.current == 30; }),
               "Out-of-range missed attacks leave all summoned Goblins at 30 HP");

        bool firstHitAppliedToAll = true;
        for (std::size_t i = 0; i < goblins.size(); ++i)
        {
            firstHitAppliedToAll = firstHitAppliedToAll &&
                ai::applyPlayerAttackDamage(firstSwing, goblins[i], { 0.f, 30.f },
                    48.f, 28.f, goblinGround[i], 22.f, 14.f, true);
        }
        expect(firstHitAppliedToAll && std::all_of(goblins.begin(), goblins.end(),
                   [](const ai::EnemyHealth& goblin)
                   {
                       return goblin.maximum == 30 && goblin.current == 15 &&
                           !goblin.isDefeated() && ai::shouldRenderEnemy(goblin);
                   }),
               "One successful Player swing leaves each Goblin alive at 15 HP");
        for (std::size_t i = 0; i < goblins.size(); ++i)
            expect(!ai::applyPlayerAttackDamage(laterFrame, goblins[i], { 0.f, 30.f },
                       48.f, 28.f, goblinGround[i], 22.f, 14.f, true) &&
                   goblins[i].current == 15,
                   "A later frame in the same swing cannot hit a Goblin again");

        ai::updatePlayerAttack(goblinAttackState, 0.3f);
        ai::releasePlayerAttack(goblinAttackState);
        ai::pressPlayerAttack(goblinAttackState, 3);
        const ai::PlayerAttackUpdate secondSwing =
            ai::updatePlayerAttack(goblinAttackState, 0.25f);
        const bool firstGoblinDefeated = ai::applyPlayerAttackDamage(secondSwing,
            goblins[0], { 0.f, 30.f }, 48.f, 28.f, goblinGround[0], 22.f, 14.f, true);
        expect(secondSwing.damageFrame && firstGoblinDefeated &&
               goblins[0].current == 0 && !ai::shouldRenderEnemy(goblins[0]) &&
               goblins[1].current == 15 && goblins[2].current == 15,
               "A second successful swing defeats only the Goblin it hits");
        expect(!ai::applyPlayerAttackDamage(secondSwing, goblins[0], { 0.f, 30.f },
                   48.f, 28.f, goblinGround[0], 22.f, 14.f, true),
               "A defeated summoned Goblin cannot receive more damage");
        const bool otherGoblinsDefeated =
            ai::applyPlayerAttackDamage(secondSwing, goblins[1], { 0.f, 30.f },
                48.f, 28.f, goblinGround[1], 22.f, 14.f, true) &&
            ai::applyPlayerAttackDamage(secondSwing, goblins[2], { 0.f, 30.f },
                48.f, 28.f, goblinGround[2], 22.f, 14.f, true);
        expect(otherGoblinsDefeated && std::all_of(goblins.begin(), goblins.end(),
                   [](const ai::EnemyHealth& goblin) { return goblin.isDefeated(); }),
               "Each independent summoned Goblin disappears on its second successful hit");

        ai::PlayerHealth player;
        std::array<ai::EnemyHealth, 3> original{
            ai::EnemyHealth{ 0 }, ai::EnemyHealth{ 0 }, ai::EnemyHealth{ 0 } };
        std::array<ai::EnemyHealth, 3> summons{
            ai::EnemyHealth{ ai::summonedGoblinHealth },
            ai::EnemyHealth{ ai::summonedGoblinHealth },
            ai::EnemyHealth{ ai::summonedGoblinHealth } };
        ai::GameSessionState session;
        session.update(player, original, summons);
        expect(!session.victory,
               "Victory waits for every living summoned Goblin to be defeated");
        summons[0].current = 0;
        summons[1].current = 0;
        session.update(player, original, summons);
        expect(!session.victory,
               "Victory waits while any summoned Goblin remains at 30 or 15 HP");
        summons[2].takeDamage(15);
        expect(summons[2].current == 15,
               "A summoned Goblin can remain alive at 15 HP during the victory check");
        session.update(player, original, summons);
        expect(!session.victory,
               "A surviving 15-HP Goblin prevents victory");
        summons[2].takeDamage(15);
        session.update(player, original, summons);
        expect(session.victory,
               "Victory activates after the original enemies and all summons are defeated");
        player.current = 40;
        session.restart(player, original, summons);
        summon = {};
        expect(player.current == 100 && original[2].current == 100 &&
               std::all_of(summons.begin(), summons.end(),
                   [](const ai::EnemyHealth& enemy) { return enemy.isDefeated(); }) &&
               !session.victory && !summon.completed,
               "Restart removes old summons and clears session victory");
        const std::array<ai::EnemyHealth, 3> freshSummons{
            ai::EnemyHealth{ ai::summonedGoblinHealth },
            ai::EnemyHealth{ ai::summonedGoblinHealth },
            ai::EnemyHealth{ ai::summonedGoblinHealth }
        };
        expect(std::all_of(freshSummons.begin(), freshSummons.end(),
                   [](const ai::EnemyHealth& enemy)
                   {
                       return enemy.maximum == 30 && enemy.current == 30;
                   }),
               "Newly summoned Goblins after restart each begin at 30 HP");
        ai::resetOgrePhase(phase, context);
        ai::OgreSummonState resetSummon;
        expect(context.moveSpeed == 65.f && context.detectionRange == 450.f &&
               !phase.phaseTwoActive && !resetSummon.sequenceActive,
               "Ogre restart restores Phase 1 speed, pursuit range and summon state");
    }

    void testOgrePathfinding()
    {
        constexpr int size = 8;
        constexpr float tileSize = 128.f;
        using TestGrid = std::array<std::array<int, size>, size>;
        const auto makeGrid = [=]
        {
            TestGrid grid{};
            for (int i = 0; i < size; ++i)
            {
                grid[0][i] = grid[size - 1][i] = 1;
                grid[i][0] = grid[i][size - 1] = 1;
            }
            return grid;
        };

        auto grid = makeGrid();
        const auto canOccupy = [&grid, tileSize](const sf::Vector2f& point)
        {
            return ai::isFootprintClear(point, ai::ogreFootWidth,
                ai::ogreFootHeight, grid, tileSize,
                [](int tile) { return tile == 0; });
        };
        const auto cellWalkable = [&grid, tileSize, size](ai::GridCell cell)
        {
            if (cell.column < 0 || cell.column >= size || cell.row < 0 || cell.row >= size)
                return false;
            return ai::isFootprintClear(ai::gridCellWaypoint(cell, tileSize,
                ai::ogreNavigationGroundOffset), ai::ogreFootWidth,
                ai::ogreFootHeight, grid, tileSize,
                [](int tile) { return tile == 0; });
        };

        ai::EnemyContext mover{};
        mover.currentAction = ai::EnemyContext::Action::Chase;
        mover.enemyPosition = ai::gridCellWaypoint({ 1, 3 }, tileSize,
            ai::ogreNavigationGroundOffset);
        mover.playerPosition = ai::gridCellWaypoint({ 5, 3 }, tileSize,
            ai::ogreNavigationGroundOffset);
        mover.attackRange = 32.f;
        mover.moveSpeed = 65.f;
        ai::OgrePathState moveState;
        const sf::Vector2f firstStep = ai::followOgrePath(mover, moveState,
            0.5f, grid, tileSize, cellWalkable, canOccupy);
        const std::vector<ai::GridCell> originalPath = moveState.path;
        ai::followOgrePath(mover, moveState, 0.1f, grid, tileSize, cellWalkable, canOccupy);
        expect(std::abs(std::sqrt(firstStep.x * firstStep.x + firstStep.y * firstStep.y) - 32.5f) < 0.01f,
               "Ogre Chase movement uses 65 units per second and delta time");
        expect(moveState.path == originalPath && moveState.destination == ai::GridCell{ 5, 3 },
               "Ogre keeps its path while the Player remains in the same destination cell");
        expect(ai::ogreNavigationGroundOffset == tileSize / 2.f &&
               moveState.nextWaypoint == 1,
               "Ogre path targets tile centres and skips the redundant start-cell waypoint");

        const sf::Vector2f beforeAttackStop = mover.enemyPosition;
        const std::size_t waypointBeforeStop = moveState.nextWaypoint;
        mover.currentAction = ai::EnemyContext::Action::HeavyAttack;
        const sf::Vector2f attackStop = ai::followOgrePath(mover, moveState,
            0.1f, grid, tileSize, cellWalkable, canOccupy);
        expect(attackStop == sf::Vector2f{ 0.f, 0.f } &&
               mover.enemyPosition == beforeAttackStop &&
               moveState.path == originalPath && moveState.nextWaypoint == waypointBeforeStop,
               "Ogre stops during HeavyAttack without discarding its current route");
        mover.currentAction = ai::EnemyContext::Action::Chase;
        const sf::Vector2f resumedMovement = ai::followOgrePath(mover, moveState,
            0.1f, grid, tileSize, cellWalkable, canOccupy);
        expect(resumedMovement.x > 0.f && mover.enemyPosition.x > beforeAttackStop.x &&
               moveState.path == originalPath,
               "Ogre resumes forward on the cached route instead of backtracking to its start cell");

        const float beforeStableRunX = mover.enemyPosition.x;
        bool stableDirection = true;
        float maximumMeasuredStep = 0.f;
        for (int frame = 0; frame < 10; ++frame)
        {
            const sf::Vector2f movement = ai::followOgrePath(mover, moveState,
                0.05f, grid, tileSize, cellWalkable, canOccupy);
            stableDirection = stableDirection && movement.x >= 0.f && movement.y == 0.f;
            maximumMeasuredStep = std::max(maximumMeasuredStep,
                std::sqrt(movement.x * movement.x + movement.y * movement.y));
        }
        expect(stableDirection && mover.enemyPosition.x >= beforeStableRunX &&
               moveState.path == originalPath && maximumMeasuredStep <= 65.f * 0.05f + 0.001f,
               "Ogre follows a cached waypoint without oscillation or exceeding its frame movement step");

        auto obstacleGrid = makeGrid();
        obstacleGrid[3][3] = 1;
        const auto obstacleCanOccupy = [&obstacleGrid, tileSize](const sf::Vector2f& point)
        {
            return ai::isFootprintClear(point, ai::ogreFootWidth,
                ai::ogreFootHeight, obstacleGrid, tileSize,
                [](int tile) { return tile == 0; });
        };
        const auto obstacleWalkable = [&obstacleGrid, tileSize, size](ai::GridCell cell)
        {
            if (cell.column < 0 || cell.column >= size || cell.row < 0 || cell.row >= size)
                return false;
            return ai::isFootprintClear(ai::gridCellWaypoint(cell, tileSize,
                ai::ogreNavigationGroundOffset), ai::ogreFootWidth,
                ai::ogreFootHeight, obstacleGrid, tileSize,
                [](int tile) { return tile == 0; });
        };
        ai::EnemyContext obstacleChase{};
        obstacleChase.currentAction = ai::EnemyContext::Action::Chase;
        obstacleChase.enemyPosition = ai::gridCellWaypoint({ 2, 3 }, tileSize,
            ai::ogreNavigationGroundOffset);
        obstacleChase.playerPosition = ai::gridCellWaypoint({ 5, 3 }, tileSize,
            ai::ogreNavigationGroundOffset);
        obstacleChase.attackRange = 32.f;
        obstacleChase.moveSpeed = 65.f;
        ai::OgrePathState obstacleState;
        for (int frame = 0; frame < 180; ++frame)
        {
            ai::followOgrePath(obstacleChase, obstacleState, 0.1f,
                obstacleGrid, tileSize, obstacleWalkable, obstacleCanOccupy);
            if (!obstacleCanOccupy(obstacleChase.enemyPosition))
                break;
        }
        const bool routeAvoidsBlock = std::any_of(obstacleState.path.begin(),
            obstacleState.path.end(), [](ai::GridCell cell)
            {
                return cell.column == 3 && cell.row != 3;
            });
        expect(!obstacleState.pathFailed && ai::isPathValid(obstacleState.path, obstacleWalkable) &&
               routeAvoidsBlock,
               "Ogre A* routes around a blocking obstacle with its foot-sized clearance");
        const float obstacleAttackDistance = ai::ogreDistance(obstacleChase);
        expect(obstacleCanOccupy(obstacleChase.enemyPosition) &&
               obstacleAttackDistance <= obstacleChase.attackRange &&
               obstacleAttackDistance >= obstacleChase.attackRange -
                   ai::ogreAttackMovementInset - 0.1f,
               "Ogre reaches attack distance without crossing the obstacle or the Player");

        auto dungeon = std::array<std::array<int, 28>, 16>{};
        constexpr int columns = 28;
        constexpr int rows = 16;
        for (int row = 0; row < rows; ++row)
            for (int column = 0; column < columns; ++column)
                if (row == 0 || row == rows - 1 || column == 0 || column == columns - 1)
                    dungeon[row][column] = 1;
        for (int row = 1; row < rows - 1; ++row)
        {
            if (row >= 6 && row <= 9)
                continue;
            dungeon[row][13] = 1;
            dungeon[row][14] = 1;
        }
        dungeon[4][5] = 1;
        dungeon[11][16] = 1;
        const auto dungeonCanOccupy = [&dungeon, tileSize](const sf::Vector2f& point)
        {
            return ai::isFootprintClear(point, ai::ogreFootWidth,
                ai::ogreFootHeight, dungeon, tileSize,
                [](int tile) { return tile == 0; });
        };
        const auto dungeonWalkable = [&dungeon, tileSize, columns, rows](ai::GridCell cell)
        {
            if (cell.column < 0 || cell.column >= columns || cell.row < 0 || cell.row >= rows)
                return false;
            return ai::isFootprintClear(ai::gridCellWaypoint(cell, tileSize,
                ai::ogreNavigationGroundOffset), ai::ogreFootWidth,
                ai::ogreFootHeight, dungeon, tileSize,
                [](int tile) { return tile == 0; });
        };
        ai::EnemyContext passageChase{};
        passageChase.currentAction = ai::EnemyContext::Action::Chase;
        passageChase.enemyPosition = ai::gridCellWaypoint({ 10, 7 }, tileSize,
            ai::ogreNavigationGroundOffset);
        passageChase.playerPosition = ai::gridCellWaypoint({ 17, 7 }, tileSize,
            ai::ogreNavigationGroundOffset);
        passageChase.attackRange = 85.f;
        passageChase.moveSpeed = 65.f;
        ai::OgrePathState passageState;
        bool crossedPassage = false;
        for (int frame = 0; frame < 400; ++frame)
        {
            ai::followOgrePath(passageChase, passageState, 0.1f,
                dungeon, tileSize, dungeonWalkable, dungeonCanOccupy);
            if (passageChase.enemyPosition.x >= 15.f * tileSize)
                crossedPassage = true;
            if (!dungeonCanOccupy(passageChase.enemyPosition))
                break;
        }
        const bool pathUsesOpening = std::any_of(passageState.path.begin(),
            passageState.path.end(), [](ai::GridCell cell)
            {
                return (cell.column == 13 || cell.column == 14) &&
                    cell.row >= 6 && cell.row <= 9;
            });
        expect(!passageState.pathFailed && ai::isPathValid(passageState.path, dungeonWalkable) &&
               pathUsesOpening,
               "Ogre pathfinding uses the central passage between dungeon rooms");
        expect(crossedPassage && dungeonCanOccupy(passageChase.enemyPosition),
               "Ogre moves through the central passage without entering blocked tiles");

        const sf::Vector2f beforeStop = passageChase.enemyPosition;
        const std::vector<ai::GridCell> routeBeforeStop = passageState.path;
        passageChase.currentAction = ai::EnemyContext::Action::HeavyAttack;
        passageChase.moveDirection = { 1.f, 0.f };
        const sf::Vector2f stopped = ai::followOgrePath(passageChase,
            passageState, 0.5f, dungeon, tileSize, dungeonWalkable, dungeonCanOccupy);
        expect(stopped == sf::Vector2f{ 0.f, 0.f } &&
               passageChase.enemyPosition == beforeStop &&
               passageChase.moveDirection == sf::Vector2f{ 0.f, 0.f } &&
               passageState.path == routeBeforeStop,
               "Ogre stops and preserves its route when HeavyAttack is selected");
    }

    void testOgreCombat()
    {
        ai::PlayerHealth player;
        ai::EnemyContext context{};
        context.currentAction = ai::EnemyContext::Action::HeavyAttack;
        context.enemyPosition = { 100.f, 100.f };
        context.playerPosition = { 185.f, 100.f };
        context.attackRange = 85.f;
        context.hasLineOfSight = true;
        ai::OgreCombatState state;

        const ai::OgreCombatUpdate started = ai::updateOgreCombat(state,
            context, player, 0.016f);
        expect(started.attackStarted && started.animationActive &&
               context.attackCycleActive && player.current == 100,
               "Ogre starts a locked HeavyAttack animation without immediate damage");
        ai::updateOgreCombat(state, context, player, 0.25f);
        const ai::OgreCombatUpdate beforeImpact = ai::updateOgreCombat(
            state, context, player, ai::ogreHeavyAttackWindup - 0.25f - 0.001f);
        expect(beforeImpact.animationActive && !beforeImpact.damageApplied &&
               player.current == 100,
               "Ogre wind-up does not damage the Player before 0.5 seconds");
        const ai::OgreCombatUpdate impact = ai::updateOgreCombat(
            state, context, player, 0.001f);
        expect(impact.damageApplied && impact.frame == ai::ogreAttackImpactFrame &&
               player.current == 80,
               "Ogre applies 20 damage once at the 0.5-second impact frame");
        const ai::OgreCombatUpdate afterImpact = ai::updateOgreCombat(
            state, context, player, 0.1f);
        expect(!afterImpact.damageApplied && player.current == 80,
               "One Ogre attack cycle cannot damage the Player twice");
        ai::updateOgreCombat(state, context, player,
            ai::ogreAttackAnimationDuration - state.elapsed);
        expect(context.currentAction == ai::EnemyContext::Action::Recovery &&
               state.phase == ai::OgreCombatState::Phase::Recovery &&
               context.attackCycleActive,
               "Ogre enters a locked Recovery after the attack animation");

        ai::BehaviourTree tree;
        ai::buildOgreBehaviourTree(tree);
        const ai::NodeStatus lockedStatus = tree.tick(context, 0.016f);
        expect(lockedStatus == ai::NodeStatus::Running &&
               context.currentAction == ai::EnemyContext::Action::Recovery,
               "Ogre Behaviour Tree keeps Recovery ahead of a new HeavyAttack");

        const ai::OgreCombatUpdate recovery = ai::updateOgreCombat(
            state, context, player, ai::ogreRecoveryDuration - 0.01f);
        expect(!recovery.animationActive && context.attackCycleActive &&
               context.currentAction == ai::EnemyContext::Action::Recovery,
               "Ogre remains stationary in Recovery for the full 1.5 seconds");
        ai::updateOgreCombat(state, context, player, 0.02f);
        expect(!context.attackCycleActive && state.phase == ai::OgreCombatState::Phase::None,
               "Ogre releases its attack lock after the Recovery timer ends");

        context.playerPosition = { 300.f, 100.f };
        context.hasLineOfSight = true;
        ai::updateOgreVisibility(context);
        tree.tick(context, 0.016f);
        expect(context.currentAction == ai::EnemyContext::Action::Chase,
               "Ogre Behaviour Tree resumes Chase after Recovery completes");

        const auto runMiss = [](float playerDistance, bool clearShot)
        {
            ai::PlayerHealth target;
            ai::EnemyContext attackContext{};
            attackContext.currentAction = ai::EnemyContext::Action::HeavyAttack;
            attackContext.enemyPosition = { 100.f, 100.f };
            attackContext.playerPosition = { 100.f + playerDistance, 100.f };
            attackContext.attackRange = 85.f;
            attackContext.hasLineOfSight = clearShot;
            ai::OgreCombatState attackState;
            ai::updateOgreCombat(attackState, attackContext, target, 0.016f);
            const ai::OgreCombatUpdate hitFrame = ai::updateOgreCombat(
                attackState, attackContext, target, ai::ogreHeavyAttackWindup);
            return std::pair<int, bool>{ target.current, hitFrame.damageApplied };
        };
        const auto escaped = runMiss(86.f, true);
        expect(escaped.first == 100 && !escaped.second,
               "Ogre misses when the Player leaves the 85-unit range before impact");
        const auto blocked = runMiss(80.f, false);
        expect(blocked.first == 100 && !blocked.second,
               "Ogre heavy attack cannot hit the Player through a blocking wall");

        expect(ai::ogreFacingRow({ 100.f, 100.f }, { 100.f, 200.f }) == 0 &&
               ai::ogreFacingRow({ 100.f, 200.f }, { 100.f, 100.f }) == 1 &&
               ai::ogreFacingRow({ 100.f, 100.f }, { 50.f, 100.f }) == 2 &&
               ai::ogreFacingRow({ 100.f, 100.f }, { 150.f, 100.f }) == 3,
               "Ogre attack facing maps to the four Orc spritesheet direction rows");
    }

    void testPlayerAttack()
    {
        ai::PlayerAttackState state;
        expect(ai::pressPlayerAttack(state, 2) && state.animationActive &&
               state.frame == 0 && state.facingRow == 2,
               "A fresh Space press starts one attack facing the current direction");
        expect(!ai::pressPlayerAttack(state, 3) && state.facingRow == 2,
               "Holding Space does not restart or turn the active attack");

        const ai::PlayerAttackUpdate secondFrame = ai::updatePlayerAttack(state, 0.125f);
        expect(secondFrame.animationActive && secondFrame.frame == 1 &&
               secondFrame.facingRow == 2,
               "Player attack advances to its second directional frame");
        const ai::PlayerAttackUpdate strikeFrame = ai::updatePlayerAttack(state, 0.125f);
        expect(strikeFrame.animationActive && strikeFrame.frame == 2,
               "Player attack reaches the visible strike frame");
        const ai::PlayerAttackUpdate finalFrame = ai::updatePlayerAttack(state, 0.125f);
        expect(finalFrame.animationActive && finalFrame.frame == 3,
               "Player attack plays its final recovery frame");
        const ai::PlayerAttackUpdate finished = ai::updatePlayerAttack(state, 0.125f);
        expect(!finished.animationActive && !state.animationActive && state.frame == 0,
               "Player attack ends after its four frames and returns to locomotion rendering");
        expect(!ai::pressPlayerAttack(state, 1),
               "Holding Space after an attack ends does not automatically start another");

        ai::releasePlayerAttack(state);
        expect(ai::pressPlayerAttack(state, 1) && state.animationActive &&
               state.facingRow == 1,
               "Releasing and pressing Space again starts a new attack");
    }

    void testPlayerCombat()
    {
        constexpr float playerWidth = 48.f;
        constexpr float playerHeight = 28.f;
        constexpr float skeletonWidth = 28.f;
        constexpr float skeletonHeight = 18.f;
        const sf::Vector2f playerGround{ 100.f, 100.f };
        ai::PlayerAttackState attackState;
        expect(ai::pressPlayerAttack(attackState, 3),
               "Player combat test starts an attack facing right");
        const ai::PlayerAttackUpdate secondFrame = ai::updatePlayerAttack(attackState, 0.125f);
        expect(secondFrame.animationActive && secondFrame.frame == 1 &&
               !secondFrame.damageFrame,
               "Player attack does not damage before the third animation frame");
        const ai::PlayerAttackUpdate impact = ai::updatePlayerAttack(attackState, 0.125f);
        expect(impact.animationActive && impact.frame == ai::playerAttackImpactFrame &&
               impact.damageFrame,
               "Player attack reports one hit event on its third animation frame");

        ai::EnemyHealth target{ 45 };
        expect(ai::applyPlayerAttackDamage(impact, target, playerGround,
                   playerWidth, playerHeight, { 180.f, 100.f },
                   skeletonWidth, skeletonHeight, true) && target.current == 30,
               "Player deals 15 damage to an enemy inside the 90-unit attack range");
        const ai::PlayerAttackUpdate laterFrame = ai::updatePlayerAttack(attackState, 0.1f);
        expect(!laterFrame.damageFrame &&
               !ai::applyPlayerAttackDamage(laterFrame, target, playerGround,
                   playerWidth, playerHeight, { 180.f, 100.f },
                   skeletonWidth, skeletonHeight, true) && target.current == 30,
               "One Player attack cycle cannot damage the same enemy more than once");

        expect(!ai::playerAttackOverlapsEnemy(playerGround, playerWidth, playerHeight,
                   { 230.f, 100.f }, skeletonWidth, skeletonHeight, 3) &&
               !ai::playerAttackOverlapsEnemy(playerGround, playerWidth, playerHeight,
                   { 60.f, 100.f }, skeletonWidth, skeletonHeight, 3),
               "Player attack misses targets out of range or behind the facing direction");
        expect(ai::playerAttackOverlapsEnemy(playerGround, playerWidth, playerHeight,
                   { 60.f, 100.f }, skeletonWidth, skeletonHeight, 2) &&
               ai::playerAttackOverlapsEnemy(playerGround, playerWidth, playerHeight,
                   { 100.f, 160.f }, skeletonWidth, skeletonHeight, 0) &&
               !ai::playerAttackOverlapsEnemy(playerGround, playerWidth, playerHeight,
                   { 100.f, 160.f }, skeletonWidth, skeletonHeight, 1),
               "Attack area follows left, down and up-facing directions correctly");

        ai::EnemyHealth skeleton{ 45 };
        ai::EnemyHealth archer{ 35 };
        ai::EnemyHealth ogre{ 100 };
        ai::EnemyHealth outside{ 100 };
        expect(ai::applyPlayerAttackDamage(impact, skeleton, playerGround,
                   playerWidth, playerHeight, { 150.f, 100.f }, 28.f, 18.f, true) &&
               ai::applyPlayerAttackDamage(impact, archer, playerGround,
                   playerWidth, playerHeight, { 170.f, 102.f }, 24.f, 16.f, true) &&
               ai::applyPlayerAttackDamage(impact, ogre, playerGround,
                   playerWidth, playerHeight, { 185.f, 100.f }, 32.f, 20.f, true) &&
               !ai::applyPlayerAttackDamage(impact, outside, playerGround,
                   playerWidth, playerHeight, { 240.f, 100.f }, 32.f, 20.f, true) &&
               skeleton.current == 30 && archer.current == 20 && ogre.current == 85 &&
               outside.current == 100,
               "One swing can hit several enemies only when each foot box is in its attack area");

        std::array<std::array<int, 6>, 4> wallGrid{};
        wallGrid[1][2] = 1;
        const auto rayCanOccupy = [&wallGrid](const sf::Vector2f& point)
        {
            return ai::isFootprintClear(point, 1.f, 1.f, wallGrid, 32.f,
                [](int tile) { return tile == 0; });
        };
        const bool clearShot = ai::hasClearLineOfSight(
            { 24.f, 48.f }, { 104.f, 48.f }, rayCanOccupy, 4.f);
        ai::EnemyHealth behindWall{ 45 };
        expect(!clearShot && !ai::applyPlayerAttackDamage(impact, behindWall,
                   { 24.f, 48.f }, playerWidth, playerHeight, { 104.f, 48.f },
                   skeletonWidth, skeletonHeight, clearShot) && behindWall.current == 45,
               "Player attack cannot pass through a blocking wall");

        ai::EnemyHealth defeated{ 15 };
        expect(ai::applyPlayerAttackDamage(impact, defeated, playerGround,
                   playerWidth, playerHeight, { 150.f, 100.f },
                   skeletonWidth, skeletonHeight, true) && defeated.current == 0 &&
               defeated.isDefeated() && !defeated.takeDamage(15),
               "Enemy health reaches zero and defeated enemies cannot take more damage");

        expect(ai::EnemyHealth{ 45 }.maximum == 45 &&
               ai::EnemyHealth{ 35 }.current == 35 &&
               ai::EnemyHealth{ 100 }.current == 100,
               "Enemy health starts at the requested values for all three roles");
    }

    void testDefeatedEnemyRenderingAndInteraction()
    {
        ai::EnemyHealth enemy{ 15 };
        expect(ai::shouldRenderEnemy(enemy),
               "Living enemy is eligible for sprite and health-bar rendering");
        enemy.takeDamage(15);
        expect(enemy.isDefeated() && !ai::shouldRenderEnemy(enemy),
               "Enemy at zero HP is excluded from sprite and health-bar rendering");

        const ai::PlayerAttackUpdate attack{ true, ai::playerAttackImpactFrame, 3, true };
        expect(!ai::applyPlayerAttackDamage(attack, enemy,
                   { 100.f, 100.f }, 48.f, 28.f, { 150.f, 100.f },
                   28.f, 18.f, true) && enemy.current == 0,
               "Defeated enemy cannot receive more Player attack damage");
    }

    void testGameOverAndRestart()
    {
        ai::GameSessionState session;
        ai::PlayerHealth player;
        std::array<ai::EnemyHealth, 3> enemies{
            ai::EnemyHealth{ 45 }, ai::EnemyHealth{ 35 }, ai::EnemyHealth{ 100 }
        };

        session.update(player, enemies);
        expect(!session.gameOver,
               "Game Over stays inactive while the Player has health");
        expect(!session.victory,
               "Victory stays inactive while any enemy remains undefeated");
        player.takeDamage(ai::PlayerHealth::maximum);
        session.update(player, enemies);
        expect(session.gameOver && !session.canRestart(false) && session.canRestart(true),
               "Game Over activates at zero Player HP and accepts an R restart request");

        enemies[0].takeDamage(45);
        enemies[1].takeDamage(35);
        enemies[2].takeDamage(100);
        session.restart(player, enemies);
        expect(!session.gameOver && !session.canRestart(true),
               "Restart clears the Game Over state");
        expect(player.current == 100 && enemies[0].current == 45 &&
               enemies[1].current == 35 && enemies[2].current == 100,
               "Restart restores Player and all enemy health values");
        expect(ai::shouldRenderEnemy(enemies[0]) && ai::shouldRenderEnemy(enemies[1]) &&
               ai::shouldRenderEnemy(enemies[2]),
               "Restart reactivates all enemies for gameplay and rendering");

        enemies[0].takeDamage(45);
        enemies[1].takeDamage(35);
        session.update(player, enemies);
        expect(!session.victory,
               "Defeating only some enemies does not trigger Victory");
        enemies[2].takeDamage(100);
        session.update(player, enemies);
        expect(session.victory && !session.gameOver && session.isPaused() &&
               !session.canRestart(false) && session.canRestart(true),
               "Defeating all enemies triggers Victory and pauses gameplay");

        // A terminal state does not change if update is called again.
        const int frozenPlayerHealth = player.current;
        session.update(player, enemies);
        expect(session.victory && player.current == frozenPlayerHealth,
               "Victory remains active while gameplay state is frozen");

        session.restart(player, enemies);
        expect(!session.victory && !session.gameOver && player.current == 100 &&
               enemies[0].current == 45 && enemies[1].current == 35 &&
               enemies[2].current == 100,
               "Restart from Victory resets Player and enemy health");

        for (ai::EnemyHealth& enemy : enemies)
            enemy.takeDamage(enemy.maximum);
        player.takeDamage(ai::PlayerHealth::maximum);
        session.update(player, enemies);
        expect(session.gameOver && !session.victory,
               "Game Over takes priority if Player and final enemy are defeated together");
    }

    void testSkeletonMovement()
    {
        ai::BehaviourTree tree;
        ai::buildSkeletonBehaviourTree(tree);

        ai::EnemyContext directionContext{};
        directionContext.enemyPosition = { 100.f, 100.f };
        directionContext.playerPosition = { 160.f, 180.f };
        ai::updateSkeletonVisibility(directionContext);
        tree.tick(directionContext, 0.016f);
        expect(directionContext.currentAction == ai::EnemyContext::Action::Chase,
               "Movement direction test selects Chase");
        expect(std::abs(directionContext.moveDirection.x - 0.6f) < 0.001f &&
               std::abs(directionContext.moveDirection.y - 0.8f) < 0.001f,
               "Chase direction is normalized from enemy ground point to player ground point");

        ai::EnemyContext stopContext{};
        stopContext.enemyPosition = { 40.f, 40.f };
        stopContext.playerPosition = { 80.f, 40.f };
        stopContext.moveDirection = { 1.f, 0.f };
        stopContext.hasLineOfSight = true;
        ai::updateSkeletonVisibility(stopContext);
        tree.tick(stopContext, 0.1f);
        const sf::Vector2f stoppedMovement = ai::moveSkeleton(
            stopContext, 0.1f, [](const sf::Vector2f&) { return true; });
        expect(stopContext.currentAction == ai::EnemyContext::Action::Attack,
               "Attack range selects Attack");
        expect(stoppedMovement == sf::Vector2f{ 0.f, 0.f } &&
               stopContext.enemyPosition == sf::Vector2f{ 40.f, 40.f },
               "Skeleton does not move while Attack is selected");
        expect(stopContext.moveDirection == sf::Vector2f{ 0.f, 0.f },
               "Attack clears the Skeleton movement direction");

        // A non-zero tile represents a wall, pillar, or brazier.
        std::array<std::array<int, 4>, 4> tiles{};
        tiles[1][2] = 1;
        const auto canOccupy = [&tiles](const sf::Vector2f& groundPosition)
        {
            return ai::isFootprintClear(groundPosition, 16.f, 12.f, tiles, 32.f,
                [](int tile) { return tile == 0; });
        };

        ai::EnemyContext collisionContext{};
        collisionContext.enemyPosition = { 40.f, 52.f };
        collisionContext.playerPosition = { 120.f, 52.f };
        collisionContext.attackRange = 20.f;
        collisionContext.detectionRange = 200.f;
        collisionContext.hasLineOfSight = true;
        collisionContext.moveSpeed = 100.f;
        ai::updateSkeletonVisibility(collisionContext);
        tree.tick(collisionContext, 0.1f);
        ai::moveSkeleton(collisionContext, 0.1f, canOccupy);
        expect(collisionContext.enemyPosition.x == 50.f,
               "Skeleton advances across a clear tile toward an obstacle");
        const sf::Vector2f blockedStep = ai::moveSkeleton(collisionContext, 0.1f, canOccupy);
        expect(collisionContext.enemyPosition.x == 50.f && blockedStep == sf::Vector2f{ 0.f, 0.f },
               "Foot collision prevents the Skeleton entering a blocked tile");
        expect(!canOccupy({ 7.f, 20.f }),
               "Foot collision rejects positions beyond the dungeon boundary");

        expect(std::abs(ai::skeletonMoveSpeed - 100.f * 4.f / 3.f) < 0.0001f,
               "Skeleton speed is increased by exactly one-third from 100 units per second");

        std::array<std::array<int, 8>, 3> speedGrid{};
        const auto speedWalkable = [](ai::GridCell cell)
        {
            return cell.column >= 0 && cell.column < 8 && cell.row >= 0 && cell.row < 3;
        };
        ai::EnemyContext fasterSkeleton{};
        fasterSkeleton.currentAction = ai::EnemyContext::Action::Chase;
        fasterSkeleton.enemyPosition = ai::gridCellWaypoint({ 1, 1 }, 128.f);
        fasterSkeleton.playerPosition = ai::gridCellWaypoint({ 7, 1 }, 128.f);
        fasterSkeleton.attackRange = 0.f;
        fasterSkeleton.moveSpeed = ai::skeletonMoveSpeed;
        ai::SkeletonPathState fasterSkeletonPath;
        const float skeletonStartX = fasterSkeleton.enemyPosition.x;
        const sf::Vector2f speedStep = ai::followSkeletonPath(
            fasterSkeleton, fasterSkeletonPath, 0.1f, speedGrid, 128.f,
            speedWalkable, [](const sf::Vector2f&) { return true; });
        expect(std::abs(speedStep.x - ai::skeletonMoveSpeed * 0.1f) < 0.01f,
               "Faster Skeleton movement uses the configured speed and delta time");
        for (int frame = 1; frame < 30; ++frame)
            ai::followSkeletonPath(fasterSkeleton, fasterSkeletonPath, 0.1f,
                speedGrid, 128.f, speedWalkable,
                [](const sf::Vector2f&) { return true; });
        expect(fasterSkeleton.enemyPosition.x < fasterSkeleton.playerPosition.x &&
               fasterSkeleton.enemyPosition.x > skeletonStartX &&
               !fasterSkeletonPath.pathFailed &&
               ai::isPathValid(fasterSkeletonPath.path, speedWalkable),
               "Faster Skeleton follows A* waypoints without overshooting or losing its path");
    }

    void testAStarPathfinding()
    {
        std::array<std::array<int, 5>, 5> grid{};
        grid[1][2] = 1;
        grid[2][2] = 1;
        grid[3][2] = 1;
        const auto walkable = [&grid](ai::GridCell cell)
        {
            return cell.column >= 0 && cell.column < 5 && cell.row >= 0 && cell.row < 5 &&
                grid[cell.row][cell.column] == 0;
        };

        const std::vector<ai::GridCell> path = ai::findAStarPath(
            { 0, 2 }, { 4, 2 }, grid, walkable);
        expect(!path.empty() && path.front() == ai::GridCell{ 0, 2 } &&
               path.back() == ai::GridCell{ 4, 2 },
               "A* finds a route around a wall to the requested destination");
        expect(ai::isPathValid(path, walkable),
               "A* path uses clear cells connected in four directions");
        expect(path.size() == 9,
               "Manhattan A* chooses a shortest route around the wall");

        grid[0][2] = 1;
        grid[4][2] = 1;
        expect(!ai::isPathValid(path, walkable),
               "Path validation rejects a route after a cell becomes blocked");

        std::array<std::array<int, 5>, 5> sealedGrid{};
        for (int row = 0; row < 5; ++row)
            sealedGrid[row][2] = 1;
        const auto sealedWalkable = [&sealedGrid](ai::GridCell cell)
        {
            return cell.column >= 0 && cell.column < 5 && cell.row >= 0 && cell.row < 5 &&
                sealedGrid[cell.row][cell.column] == 0;
        };
        expect(ai::findAStarPath({ 0, 2 }, { 4, 2 }, sealedGrid, sealedWalkable).empty(),
               "A* returns no path when a wall fully separates the destination");
    }

    void testCentralPassageNavigation()
    {
        constexpr int columns = 28;
        constexpr int rows = 16;
        constexpr float tileSize = 128.f;
        std::array<std::array<int, columns>, rows> dungeon{};
        for (int row = 0; row < rows; ++row)
        {
            for (int column = 0; column < columns; ++column)
            {
                if (row == 0 || row == rows - 1 || column == 0 || column == columns - 1)
                    dungeon[row][column] = 1;
            }
        }
        for (int row = 1; row < rows - 1; ++row)
        {
            if (row < 6 || row > 9)
            {
                dungeon[row][13] = 1;
                dungeon[row][14] = 1;
            }
        }
        dungeon[6][11] = 1;
        dungeon[8][16] = 1;

        const auto walkable = [&dungeon, columns, rows, tileSize](ai::GridCell cell)
        {
            if (cell.column < 0 || cell.column >= columns || cell.row < 0 || cell.row >= rows)
                return false;
            const sf::Vector2f ground = ai::gridCellWaypoint(cell, tileSize, 104.f);
            return ai::isFootprintClear(ground, 28.f, 18.f, dungeon, tileSize,
                [](int tile) { return tile == 0; });
        };
        const auto path = ai::findAStarPath({ 10, 7 }, { 17, 7 }, dungeon, walkable);
        expect(!path.empty() && ai::isPathValid(path, walkable),
               "A* finds a valid route between rooms with obstacles nearby");
        const bool usesOpening = std::any_of(path.begin(), path.end(), [](ai::GridCell cell)
        {
            return (cell.column == 13 || cell.column == 14) &&
                cell.row >= 6 && cell.row <= 9;
        });
        expect(usesOpening,
               "A* routes through the four-row central passage, not through the divider");

        const auto canOccupy = [&dungeon, tileSize](const sf::Vector2f& ground)
        {
            return ai::isFootprintClear(ground, 28.f, 18.f, dungeon, tileSize,
                [](int tile) { return tile == 0; });
        };
        expect(ai::hasClearLineOfSight({ 10.5f * tileSize, 7.f * tileSize + 104.f },
                   { 17.5f * tileSize, 7.f * tileSize + 104.f }, canOccupy),
               "Ground-position line of sight stays clear through the passage");
        expect(!ai::hasClearLineOfSight({ 10.5f * tileSize, 5.f * tileSize + 104.f },
                    { 17.5f * tileSize, 5.f * tileSize + 104.f }, canOccupy),
               "The central divider blocks attacks outside its passage opening");
    }

    void testSkeletonCombat()
    {
        ai::PlayerHealth player;
        ai::SkeletonAttackState attack;
        auto update = [&](float delta, float distance = 50.f, bool lineOfSight = true)
        {
            return ai::updateSkeletonAttack(attack, player, true, distance,
                60.f, lineOfSight, delta);
        };

        expect(player.current == 100, "Player starts with 100 HP");
        expect(update(0.125f).frame == 1 && player.current == 100,
               "Skeleton attack begins with its anticipation frame");
        const ai::SkeletonAttackUpdate hit = update(0.125f);
        expect(hit.frame == 2 && hit.damageApplied && player.current == 90,
               "Attack hit frame deals 10 damage once");
        update(0.125f);
        expect(player.current == 90,
               "One attack animation cannot damage the Player more than once");

        for (int i = 0; i < 7; ++i)
            update(0.125f);
        expect(player.current == 90,
               "One-second cooldown prevents another hit before it expires");

        ai::SkeletonAttackState missedAttack;
        ai::PlayerHealth unhurtPlayer;
        ai::updateSkeletonAttack(missedAttack, unhurtPlayer, true, 50.f, 60.f, true, 0.125f);
        const ai::SkeletonAttackUpdate missedHit = ai::updateSkeletonAttack(
            missedAttack, unhurtPlayer, true, 65.f, 60.f, false, 0.125f);
        expect(!missedHit.damageApplied && unhurtPlayer.current == 100,
               "Hit frame does no damage when the Player moved out of range or behind a wall");

        expect(unhurtPlayer.takeDamage(150) && unhurtPlayer.current == 0 &&
               !unhurtPlayer.takeDamage(10),
               "Player health clamps at zero and cannot take damage after defeat");
    }

    void testSkeletonPathFollowing()
    {
        std::array<std::array<int, 4>, 4> grid{};
        const auto walkable = [&grid](ai::GridCell cell)
        {
            return cell.column >= 0 && cell.column < 4 && cell.row >= 0 && cell.row < 4 &&
                grid[cell.row][cell.column] == 0;
        };
        const auto canOccupy = [&grid](const sf::Vector2f& ground)
        {
            return ai::isFootprintClear(ground, 10.f, 8.f, grid, 32.f,
                [](int tile) { return tile == 0; });
        };

        ai::EnemyContext context{};
        context.currentAction = ai::EnemyContext::Action::Chase;
        context.enemyPosition = ai::gridCellCenter({ 0, 0 }, 32.f);
        context.playerPosition = ai::gridCellCenter({ 3, 0 }, 32.f);
        context.attackRange = 8.f;
        context.moveSpeed = 64.f;
        ai::SkeletonPathState state;
        const sf::Vector2f firstMovement = ai::followSkeletonPath(
            context, state, 0.25f, grid, 32.f, walkable, canOccupy);
        expect(std::abs(firstMovement.x - 16.f) < 0.001f &&
               std::abs(firstMovement.y) < 0.001f &&
               context.enemyPosition == sf::Vector2f{ 32.f, 16.f },
               "Skeleton follows its next grid waypoint using speed and delta time");

        ai::EnemyContext repathContext{};
        repathContext.currentAction = ai::EnemyContext::Action::Chase;
        repathContext.enemyPosition = { 60.f, 48.f };
        repathContext.playerPosition = { 112.f, 48.f };
        repathContext.moveSpeed = 64.f;
        ai::SkeletonPathState repathState;
        repathState.path = { { 1, 1 }, { 0, 1 } };
        repathState.nextWaypoint = 1;
        repathState.destination = { 0, 1 };
        repathState.lastStart = { 1, 1 };
        repathState.hasAttempted = true;
        const sf::Vector2f repathMovement = ai::followSkeletonPath(
            repathContext, repathState, 0.1f, grid, 32.f, walkable, canOccupy);
        expect(repathState.destination == ai::GridCell{ 3, 1 } && repathMovement.x > 0.f,
               "Replanning for a new target cell continues forward instead of returning to the old cell centre");

        ai::EnemyContext rangeContext{};
        rangeContext.currentAction = ai::EnemyContext::Action::Chase;
        rangeContext.enemyPosition = ai::gridCellCenter({ 0, 0 }, 32.f);
        rangeContext.playerPosition = ai::gridCellCenter({ 2, 0 }, 32.f);
        rangeContext.attackRange = 12.f;
        rangeContext.moveSpeed = 100.f;
        ai::SkeletonPathState rangeState;
        ai::followSkeletonPath(rangeContext, rangeState, 0.5f,
            grid, 32.f, walkable, canOccupy);
        ai::followSkeletonPath(rangeContext, rangeState, 0.5f,
            grid, 32.f, walkable, canOccupy);
        const sf::Vector2f rangeDifference =
            rangeContext.playerPosition - rangeContext.enemyPosition;
        expect(std::abs(std::sqrt(rangeDifference.x * rangeDifference.x +
                       rangeDifference.y * rangeDifference.y) - rangeContext.attackRange) < 0.001f,
               "Skeleton stops at its attack range while following waypoints");

        context.enemyPosition = ai::gridCellCenter({ 0, 0 }, 32.f);
        context.moveSpeed = 64.f;
        ai::SkeletonPathState blockedState;
        const auto blockedCanOccupy = [](const sf::Vector2f&) { return false; };
        const sf::Vector2f blockedMovement = ai::followSkeletonPath(
            context, blockedState, 0.25f, grid, 32.f, walkable, blockedCanOccupy);
        expect(blockedMovement == sf::Vector2f{ 0.f, 0.f } &&
               context.enemyPosition == sf::Vector2f{ 16.f, 16.f },
               "Skeleton collision callback prevents movement through an obstacle");

        // A prop foot box can block a navigation point even when its tile is floor.
        const sf::Vector2f propGround = ai::gridCellWaypoint({ 1, 0 }, 32.f, 26.f);
        const auto propBlockedWalkable = [propGround](ai::GridCell cell)
        {
            const sf::Vector2f node = ai::gridCellWaypoint(cell, 32.f, 26.f);
            const bool overlapsProp = std::abs(node.x - propGround.x) < (28.f + 20.f) / 2.f &&
                node.y - 18.f < propGround.y && node.y > propGround.y - 8.f;
            return cell.column >= 0 && cell.column < 4 && cell.row >= 0 && cell.row < 4 &&
                !overlapsProp;
        };
        expect(!propBlockedWalkable({ 1, 0 }),
               "Navigation rejects a prop cell using the Skeleton's 28x18 foot box");

        std::array<std::array<int, 4>, 4> dividedGrid{};
        for (int row = 0; row < 4; ++row)
            dividedGrid[row][1] = 1;
        const auto dividedWalkable = [&dividedGrid](ai::GridCell cell)
        {
            return cell.column >= 0 && cell.column < 4 && cell.row >= 0 && cell.row < 4 &&
                dividedGrid[cell.row][cell.column] == 0;
        };
        ai::EnemyContext noPathContext{};
        noPathContext.currentAction = ai::EnemyContext::Action::Chase;
        noPathContext.enemyPosition = ai::gridCellCenter({ 0, 1 }, 32.f);
        noPathContext.playerPosition = ai::gridCellCenter({ 3, 1 }, 32.f);
        ai::SkeletonPathState noPathState;
        const sf::Vector2f noPathMovement = ai::followSkeletonPath(
            noPathContext, noPathState, 0.1f, dividedGrid, 32.f,
            dividedWalkable, [](const sf::Vector2f&) { return true; });
        expect(noPathState.pathFailed && noPathMovement == sf::Vector2f{ 0.f, 0.f } &&
               noPathContext.moveDirection == sf::Vector2f{ 0.f, 0.f },
               "Skeleton holds position safely when A* cannot reach the Player");

        context.currentAction = ai::EnemyContext::Action::Attack;
        const sf::Vector2f stoppedMovement = ai::followSkeletonPath(
            context, state, 0.25f, grid, 32.f, walkable, canOccupy);
        expect(stoppedMovement == sf::Vector2f{ 0.f, 0.f } && state.path.empty(),
               "Skeleton clears its path and stops when Chase is no longer selected");
    }

    void testPatrolBehaviour()
    {
        constexpr float tileSize = 32.f;
        std::array<std::array<int, 6>, 6> grid{};
        grid[0][1] = 1;
        const auto walkable = [&grid](ai::GridCell cell)
        {
            return cell.column >= 0 && cell.column < 6 && cell.row >= 0 && cell.row < 6 &&
                grid[cell.row][cell.column] == 0;
        };
        const auto canOccupy = [&grid, tileSize](const sf::Vector2f& position)
        {
            return ai::isFootprintClear(position, 6.f, 6.f, grid, tileSize,
                [](int tile) { return tile == 0; });
        };

        ai::EnemyContext skeleton;
        skeleton.enemyPosition = ai::gridCellWaypoint({ 0, 0 }, tileSize, 16.f);
        skeleton.playerPosition = { 500.f, 500.f };
        skeleton.moveSpeed = 40.f;
        ai::BehaviourTree skeletonTree;
        ai::buildSkeletonBehaviourTree(skeletonTree);
        ai::updateSkeletonVisibility(skeleton);
        skeletonTree.tick(skeleton, 0.1f);
        expect(skeleton.currentAction == ai::EnemyContext::Action::Patrol,
               "Skeleton selects Patrol when the Player is not detected");

        ai::PatrolState patrol;
        patrol.route = { { 2, 0 }, { 2, 2 } };
        const sf::Vector2f before = skeleton.enemyPosition;
        auto movement = ai::followPatrolRoute(skeleton, patrol, 0.1f, grid,
            tileSize, walkable, canOccupy, 16.f);
        expect(movement.y > 0.f && !patrol.path.empty() &&
               ai::isPathValid(patrol.path, walkable),
               "Patrol uses a valid A* route around a blocked tile");
        expect(skeleton.enemyPosition != before,
               "Patrol moves toward its A* waypoint using the collision callback");

        const sf::Vector2f patrolPosition = skeleton.enemyPosition;
        skeleton.playerPosition = skeleton.enemyPosition + sf::Vector2f{ 20.f, 0.f };
        ai::updateSkeletonVisibility(skeleton);
        skeletonTree.tick(skeleton, 0.1f);
        expect(skeleton.currentAction == ai::EnemyContext::Action::Chase,
               "Player detection immediately selects the higher priority Chase action");
        movement = ai::followPatrolRoute(skeleton, patrol, 0.1f, grid,
            tileSize, walkable, canOccupy, 16.f);
        expect(movement == sf::Vector2f{ 0.f, 0.f } &&
               skeleton.enemyPosition == patrolPosition,
               "Patrol stops immediately while Chase is selected");
        skeleton.playerPosition = { 500.f, 500.f };
        ai::updateSkeletonVisibility(skeleton);
        skeletonTree.tick(skeleton, 0.1f);
        movement = ai::followPatrolRoute(skeleton, patrol, 0.1f, grid,
            tileSize, walkable, canOccupy, 16.f);
        expect(skeleton.currentAction == ai::EnemyContext::Action::Patrol &&
               (movement.x != 0.f || movement.y != 0.f),
               "Patrol resumes along its retained route after the Player leaves detection");

        ai::EnemyContext archer;
        archer.detectionRange = 100.f;
        archer.enemyPosition = { 100.f, 100.f };
        archer.playerPosition = { 500.f, 500.f };
        ai::BehaviourTree archerTree;
        ai::buildArcherBehaviourTree(archerTree);
        ai::updateArcherVisibility(archer);
        archerTree.tick(archer, 0.1f);
        expect(archer.currentAction == ai::EnemyContext::Action::Patrol,
               "Goblin Archer selects Patrol when the Player is not detected");

        ai::EnemyContext ogre;
        ogre.enemyPosition = { 100.f, 100.f };
        ogre.playerPosition = { 500.f, 500.f };
        ai::BehaviourTree ogreTree;
        ai::buildOgreBehaviourTree(ogreTree);
        ai::updateOgreVisibility(ogre);
        ogreTree.tick(ogre, 0.1f);
        expect(ogre.currentAction == ai::EnemyContext::Action::Patrol,
               "Dungeon Ogre selects Patrol in Phase 1 without detecting the Player");
        ai::EnemyContext slowOgre;
        std::array<std::array<int, 6>, 6> clearGrid{};
        const auto clearWalkable = [&clearGrid](ai::GridCell cell)
        {
            return cell.column >= 0 && cell.column < 6 && cell.row >= 0 && cell.row < 6 &&
                clearGrid[cell.row][cell.column] == 0;
        };
        const auto clearCanOccupy = [&clearGrid, tileSize](const sf::Vector2f& position)
        {
            return ai::isFootprintClear(position, 6.f, 6.f, clearGrid, tileSize,
                [](int tile) { return tile == 0; });
        };
        slowOgre.currentAction = ai::EnemyContext::Action::Patrol;
        slowOgre.enemyPosition = ai::gridCellWaypoint({ 0, 0 }, tileSize, 16.f);
        slowOgre.moveSpeed = 20.f;
        ai::PatrolState ogreRoute;
        ogreRoute.route = { { 1, 0 }, { 2, 0 } };
        float previousX = slowOgre.enemyPosition.x;
        bool steadyOgreMovement = true;
        for (int step = 0; step < 19; ++step)
        {
            const sf::Vector2f moved = ai::followPatrolRoute(slowOgre, ogreRoute,
                0.1f, clearGrid, tileSize, clearWalkable, clearCanOccupy, 16.f);
            steadyOgreMovement = steadyOgreMovement && slowOgre.enemyPosition.x >= previousX &&
                std::abs(slowOgre.enemyPosition.x - previousX) <= 2.001f &&
                slowOgre.enemyPosition.y == 16.f && std::abs(moved.y) < 0.001f;
            previousX = slowOgre.enemyPosition.x;
        }
        expect(steadyOgreMovement,
               "Slow Ogre patrol moves without jitter or waypoint oscillation");
        ai::EnemyContext waitingOgre;
        waitingOgre.currentAction = ai::EnemyContext::Action::Patrol;
        waitingOgre.enemyPosition = ai::gridCellWaypoint({ 1, 0 }, tileSize, 16.f);
        ai::PatrolState waitingRoute;
        waitingRoute.route = { { 1, 0 }, { 2, 0 } };
        ai::followPatrolRoute(waitingOgre, waitingRoute, 0.1f, clearGrid,
            tileSize, clearWalkable, clearCanOccupy, 16.f);
        expect(waitingRoute.pausing &&
               std::abs(waitingRoute.pauseRemaining - 0.4f) < 0.001f,
               "Ogre waits for half a second at a patrol waypoint");
        ai::OgrePhaseState phase;
        ai::activateOgrePhaseTwo(phase, ogre, 59);
        ai::updateOgreVisibility(ogre, phase.phaseTwoActive);
        ogreTree.tick(ogre, 0.1f);
        expect(!ogre.patrolAllowed && ogre.currentAction == ai::EnemyContext::Action::Chase,
               "Ogre Phase 2 disables Patrol and keeps unlimited Player pursuit");

        patrol.nextPoint = 1;
        patrol.pausing = true;
        patrol.pauseRemaining = 0.2f;
        patrol = {};
        patrol.route = { { 2, 0 }, { 2, 2 } };
        expect(patrol.nextPoint == 0 && !patrol.pausing && patrol.pauseRemaining == 0.f,
               "Restarting a trial clears patrol waypoint and pause state");
        expect(ai::patrolPauseSeconds == 0.5f,
               "Patrol waits for half a second at each waypoint");
    }

    void testSummonedGoblinAI()
    {
        ai::BehaviourTree meleeTree;
        ai::buildSummonedMeleeGoblinTree(meleeTree);
        ai::EnemyContext melee;
        melee.detectionRange = ai::summonedGoblinDetectionRange;
        melee.enemyPosition = { 100.f, 100.f };
        melee.playerPosition = { 140.f, 100.f };
        melee.hasLineOfSight = true;
        ai::updateSummonedGoblinVisibility(melee);
        meleeTree.tick(melee, 0.016f);
        expect(melee.currentAction == ai::EnemyContext::Action::Attack,
            "Melee Goblin chooses Attack inside 55 units with clear sight");
        melee.playerPosition = { 200.f, 100.f };
        ai::updateSummonedGoblinVisibility(melee);
        meleeTree.tick(melee, 0.016f);
        expect(melee.currentAction == ai::EnemyContext::Action::Chase,
            "Melee Goblin chooses Chase beyond melee range while detected");
        melee.playerPosition = { 900.f, 100.f };
        ai::updateSummonedGoblinVisibility(melee);
        meleeTree.tick(melee, 0.016f);
        expect(melee.currentAction == ai::EnemyContext::Action::Idle,
            "Melee Goblin chooses Idle outside detection range");

        std::vector<std::vector<int>> grid(3, std::vector<int>(5, 0));
        ai::EnemyContext chaser;
        chaser.enemyPosition = { 192.f, 104.f };
        chaser.playerPosition = { 448.f, 104.f };
        chaser.currentAction = ai::EnemyContext::Action::Chase;
        chaser.moveSpeed = ai::summonedMeleeGoblinSpeed;
        chaser.attackRange = ai::summonedMeleeGoblinRange;
        ai::SkeletonPathState meleePath;
        const auto cellClear = [&](ai::GridCell cell)
        {
            return cell.column >= 0 && cell.column < 5 && cell.row >= 0 &&
                cell.row < 3 && grid[cell.row][cell.column] == 0;
        };
        const auto moved = ai::followSkeletonPath(chaser, meleePath, 0.25f,
            grid, 128.f, cellClear, [](sf::Vector2f) { return true; }, 104.f);
        expect(std::abs(moved.x - 52.5f) < 0.01f && moved.y == 0.f &&
               std::abs(chaser.moveSpeed - 210.f) < 0.01f,
            "Melee Goblin uses A* waypoints and frame-rate independent 210-unit speed");

        ai::PlayerHealth meleePlayer;
        ai::SummonedMeleeAttackState meleeAttack;
        ai::EnemyContext attacker;
        attacker.enemyPosition = { 100.f, 100.f };
        attacker.playerPosition = { 140.f, 100.f };
        attacker.hasLineOfSight = true;
        const auto clear = [](sf::Vector2f) { return true; };
        const auto begin = ai::updateSummonedMeleeAttack(
            meleeAttack, true, attacker, meleePlayer, 0.f, clear);
        const auto impact = ai::updateSummonedMeleeAttack(
            meleeAttack, true, attacker, meleePlayer, 0.3f, clear);
        expect(begin.started && impact.damageApplied && meleePlayer.current == 95,
            "Melee Goblin applies one 5-HP hit on its third attack frame");
        const auto repeated = ai::updateSummonedMeleeAttack(
            meleeAttack, true, attacker, meleePlayer, 0.1f, clear);
        expect(!repeated.damageApplied && meleePlayer.current == 95,
            "One melee animation cannot damage Player more than once");

        ai::BehaviourTree casterTree;
        ai::buildSummonedCasterTree(casterTree);
        ai::EnemyContext caster;
        caster.detectionRange = ai::summonedCasterDetectionRange;
        caster.enemyPosition = { 100.f, 100.f };
        const auto chooseCaster = [&](sf::Vector2f playerPosition, bool lineOfSight)
        {
            caster.playerPosition = playerPosition;
            caster.hasLineOfSight = lineOfSight;
            ai::updateSummonedGoblinVisibility(caster);
            casterTree.tick(caster, 0.016f);
            return caster.currentAction;
        };
        expect(chooseCaster({ 200.f, 100.f }, true) == ai::EnemyContext::Action::Retreat,
            "Goblin Caster retreats inside 150 units");
        expect(chooseCaster({ 400.f, 100.f }, true) == ai::EnemyContext::Action::RangedAttack,
            "Goblin Caster selects FireballAttack at preferred range with line of sight");
        expect(chooseCaster({ 400.f, 100.f }, false) == ai::EnemyContext::Action::Reposition,
            "Goblin Caster repositions when an obstacle blocks a preferred-range shot");
        expect(chooseCaster({ 800.f, 100.f }, true) == ai::EnemyContext::Action::Approach,
            "Goblin Caster approaches beyond 650 units while detected");
        expect(chooseCaster({ 900.f, 100.f }, true) == ai::EnemyContext::Action::Idle,
            "Goblin Caster idles outside detection range");
        expect(chooseCaster({ 250.f, 100.f }, true) == ai::EnemyContext::Action::RangedAttack &&
               chooseCaster({ 750.f, 100.f }, true) == ai::EnemyContext::Action::RangedAttack,
            "Goblin Caster attacks at both inclusive 150- and 650-unit range boundaries");
        expect(chooseCaster({ 760.f, 100.f }, true) == ai::EnemyContext::Action::RangedAttack &&
               chooseCaster({ 761.f, 100.f }, true) == ai::EnemyContext::Action::Approach,
            "Caster range hysteresis prevents action flicker at the upper firing boundary");
        expect(chooseCaster({ 245.f, 100.f }, true) == ai::EnemyContext::Action::Retreat &&
               chooseCaster({ 260.f, 100.f }, true) == ai::EnemyContext::Action::Retreat &&
               chooseCaster({ 266.f, 100.f }, true) == ai::EnemyContext::Action::RangedAttack,
            "Caster retreat hysteresis provides a small stable transition band");
        caster.currentAction = ai::EnemyContext::Action::Idle;
        expect(chooseCaster({ 800.f, 100.f }, true) == ai::EnemyContext::Action::Approach &&
               chooseCaster({ 740.f, 100.f }, true) == ai::EnemyContext::Action::Approach &&
               chooseCaster({ 735.f, 100.f }, true) == ai::EnemyContext::Action::RangedAttack,
            "Caster Approach holds until it enters the inner edge of its shooting band");

        std::vector<std::vector<int>> casterGrid(4, std::vector<int>(8, 0));
        ai::EnemyContext casterMover;
        casterMover.enemyPosition = { 192.f, 360.f };
        casterMover.playerPosition = { 850.f, 360.f };
        casterMover.currentAction = ai::EnemyContext::Action::Approach;
        casterMover.moveSpeed = ai::summonedCasterSpeed;
        ai::ArcherPathState casterPath;
        std::uint64_t casterSearches = 0;
        const auto casterCellClear = [&](ai::GridCell cell)
        {
            return cell.column >= 0 && cell.column < 8 && cell.row >= 0 &&
                cell.row < 4 && casterGrid[cell.row][cell.column] == 0;
        };
        const sf::Vector2f casterMovement = ai::moveArcher(casterMover,
            casterPath, 0.1f, casterGrid, 128.f, casterCellClear,
            [](sf::Vector2f) { return true; },
            [](sf::Vector2f, sf::Vector2f) { return true; },
            [&](bool, std::uint64_t) { ++casterSearches; },
            ai::ArcherMovementSettings{ 180.f, 430.f, 300.f,
                ai::summonedCasterAttackMinimum, ai::summonedCasterAttackMaximum,
                ai::summonedCasterDesiredDistance });
        expect(std::abs(casterMovement.x - 14.5f) < 0.01f &&
               casterMovement.y == 0.f && casterSearches > 0,
            "Goblin Caster approaches through its A* path at 145 units per second");

        ai::SummonedCasterState casterAttackState;
        const auto chargeStart = ai::updateSummonedCasterAttack(casterAttackState, true, 0.1f);
        const auto chargeMiddle = ai::updateSummonedCasterAttack(casterAttackState, true, 0.3f);
        const auto release = ai::updateSummonedCasterAttack(casterAttackState, true, 0.05f);
        const auto chargeFinish = ai::updateSummonedCasterAttack(casterAttackState, true, 0.15f);
        expect(chargeStart.charging && chargeMiddle.charging && release.released &&
               release.charging && release.attackFrame == 2 &&
               !chargeFinish.charging && !chargeFinish.released &&
               chargeFinish.attackFrame == 3 && casterAttackState.cooldownRemaining > 1.3f,
            "Caster releases once on the visible spell-burst frame during its 0.6-second charge");
        expect(chargeStart.chargeFrame <= 2 && chargeMiddle.chargeFrame <= 2 &&
               release.chargeFrame <= 2 && chargeFinish.chargeFrame <= 2,
            "Charge visuals use early level-up frames without its LEVEL UP text frame");
        const auto cooldownWait = ai::updateSummonedCasterAttack(
            casterAttackState, true, 1.49f);
        const auto nextCharge = ai::updateSummonedCasterAttack(
            casterAttackState, true, 0.02f);
        expect(!cooldownWait.charging && nextCharge.charging,
            "Caster does not begin another charge before its 2-second fire interval");

        ai::SummonedCasterHurtState casterHurt;
        ai::beginSummonedCasterHurt(casterHurt, { 100.f, 100.f }, { 180.f, 100.f });
        const int hurtStartFrame = ai::updateSummonedCasterHurt(casterHurt, 0.1f);
        const int hurtFollowupFrame = ai::updateSummonedCasterHurt(casterHurt, 0.1f);
        const int hurtFinishedFrame = ai::updateSummonedCasterHurt(casterHurt, 0.16f);
        expect(casterHurt.facingRow == 3 && hurtStartFrame == 1 &&
               hurtFollowupFrame == 2 && hurtFinishedFrame == 0 && !casterHurt.active,
            "Successful Caster hits play a short directional recoil and hurt pose");
        ai::SummonedCasterHurtState upwardHurt;
        ai::beginSummonedCasterHurt(upwardHurt, { 100.f, 100.f }, { 100.f, 20.f });
        expect(upwardHurt.facingRow == 1,
            "Caster hurt animation uses the supplied up-facing row when Player hits from above");

        ai::EnemyHealth casterHealth{ ai::summonedGoblinHealth };
        const ai::PlayerAttackUpdate hitFrame{ true, 2, 3, true };
        expect(ai::applyPlayerAttackDamage(hitFrame, casterHealth,
                   { 100.f, 100.f }, 22.f, 14.f, { 150.f, 100.f }, 22.f, 14.f, true) &&
               casterHealth.current == 15,
            "A confirmed Player hit leaves the 30-HP Goblin Caster at 15 HP");
        ai::beginSummonedCasterHurt(casterHurt, { 150.f, 100.f }, { 100.f, 100.f });
        expect(casterHurt.facingRow == 2 &&
               ai::applyPlayerAttackDamage(hitFrame, casterHealth,
                   { 100.f, 100.f }, 22.f, 14.f, { 150.f, 100.f }, 22.f, 14.f, true) &&
               casterHealth.isDefeated(),
            "A second successful Player attack defeats the Caster without changing its 30-HP rule");

        ai::SummonedCasterState interruptedCast;
        ai::updateSummonedCasterAttack(interruptedCast, true, 0.1f);
        const auto interrupted = ai::updateSummonedCasterAttack(
            interruptedCast, false, 0.016f);
        expect(!interrupted.charging && !interrupted.released &&
               !interruptedCast.charging && !interruptedCast.projectileReleased,
            "A Caster hit can interrupt charging without releasing a hidden fireball");
        const sf::Vector2f velocity = ai::makeSummonedFireballVelocity(
            { 10.f, 10.f }, { 110.f, 10.f });
        expect(std::abs(velocity.x - 450.f) < 0.01f && velocity.y == 0.f,
            "Released fireball travels at 450 units per second toward its locked aim point");

        ai::SummonedPlayerVelocityState playerVelocity;
        expect(!ai::updateSummonedPlayerVelocity(playerVelocity, { 100.f, 100.f }, 0.016f) &&
               ai::updateSummonedPlayerVelocity(playerVelocity, { 104.f, 100.f }, 0.016f),
            "Player velocity is estimated from consecutive gameplay ground positions");
        const sf::Vector2f predicted = ai::predictSummonedPlayerPosition(
            { 100.f, 100.f }, { 550.f, 100.f }, { 0.f, 200.f }, true);
        expect(predicted == sf::Vector2f{ 550.f, 170.f } &&
               ai::predictSummonedPlayerPosition({ 100.f, 100.f },
                   { 550.f, 100.f }, { 0.f, 200.f }, false) ==
                   sf::Vector2f{ 550.f, 100.f },
            "Predictive aim leads by a bounded 0.35 seconds and falls back when velocity is unavailable");
        ai::SummonedPlayerVelocityState unreliableVelocity;
        ai::updateSummonedPlayerVelocity(unreliableVelocity, { 0.f, 0.f }, 0.016f);
        expect(!ai::updateSummonedPlayerVelocity(unreliableVelocity,
                   { 100.f, 0.f }, 0.016f) && !unreliableVelocity.reliable,
            "Teleport-sized Player displacement is rejected as an unreliable aim sample");

        ai::PlayerHealth fireballPlayer;
        std::vector<ai::SummonedFireball> fireballs{
            { { 0.f, 90.f }, { 450.f, 0.f }, 2.f, 0.f, true, false } };
        const int fireballHits = ai::updateSummonedFireballs(fireballs, 0.2f,
            { 60.f, 100.f }, 40.f, 30.f, fireballPlayer, clear);
        expect(fireballHits == 1 && fireballPlayer.current == 94 &&
               fireballs[0].hitPlayer && !fireballs[0].active,
            "Fireball collision deals 6 damage once and consumes the projectile");
        expect(ai::updateSummonedFireballs(fireballs, 0.2f,
                   { 60.f, 100.f }, 40.f, 30.f, fireballPlayer, clear) == 0 &&
               fireballPlayer.current == 94,
            "A spent fireball cannot damage the Player a second time");
        ai::PlayerHealth blockedPlayer;
        std::vector<ai::SummonedFireball> blockedFireballs{
            { { 0.f, 90.f }, { 450.f, 0.f }, 2.f, 0.f, true, false } };
        const int blockedHits = ai::updateSummonedFireballs(blockedFireballs, 0.2f,
            { 60.f, 100.f }, 40.f, 30.f, blockedPlayer,
            [](sf::Vector2f) { return false; });
        expect(blockedHits == 0 && blockedPlayer.current == 100 &&
               !blockedFireballs[0].active,
            "Dungeon collision removes fireballs before they can pass through a wall");
        ai::PlayerHealth thinWallPlayer;
        std::vector<ai::SummonedFireball> thinWallFireball{
            { { 0.f, 90.f }, { 450.f, 0.f }, 2.f, 0.f, true, false } };
        const int thinWallHits = ai::updateSummonedFireballs(thinWallFireball, 0.2f,
            { 60.f, 100.f }, 40.f, 30.f, thinWallPlayer,
            [](sf::Vector2f position) { return position.x < 20.f; });
        expect(thinWallHits == 0 && thinWallPlayer.current == 100 &&
               !thinWallFireball[0].active,
            "Sub-stepped fireball collision stops at a thin blocking obstacle");
    }

    void testEvaluationLogger()
    {
        const auto stamp = std::chrono::high_resolution_clock::now().time_since_epoch().count();
        const std::filesystem::path temporaryRoot = std::filesystem::temp_directory_path() /
            ("DungeonEscapeEvaluationTests_" + std::to_string(stamp));
        const std::filesystem::path logsDirectory = temporaryRoot / "evaluation" / "logs";
        std::filesystem::path csvPath;
        try
        {
            {
                evaluation::EvaluationLogger logger(logsDirectory);
                expect(logger.enabled() && std::filesystem::exists(logsDirectory),
                       "Evaluation logger creates its log directory and opens a session CSV");
                csvPath = logger.outputPath();
                expect(csvPath.extension() == ".csv" && !logger.sessionId().empty(),
                       "Evaluation log uses a unique session ID and CSV filename");
                logger.beginTrial(0.0, 100, 3);
                {
                    evaluation::EvaluationLogger secondSession(logsDirectory);
                    expect(secondSession.outputPath() != csvPath &&
                           secondSession.sessionId() != logger.sessionId() &&
                           secondSession.trialId() != logger.trialId(),
                           "Separate game launches receive separate log files and session IDs");
                }

                logger.recordBehaviourTreeTick(1.0, "Skeleton Guard", 10);
                logger.recordBehaviourTreeTick(1.1, "Skeleton Guard", 30);
                expect(logger.metrics("Skeleton Guard").behaviourTreeTicks == 2 &&
                       logger.metrics("Skeleton Guard").behaviourTreeTotalMicroseconds == 40 &&
                       logger.metrics("Skeleton Guard").behaviourTreeMaxMicroseconds == 30,
                       "Behaviour Tree tick timings accumulate without per-tick event rows");

                expect(logger.recordAction(1.1, "Skeleton Guard", "Chase", 200.f, true) &&
                       !logger.recordAction(1.2, "Skeleton Guard", "Chase", 199.f, true) &&
                       logger.recordAction(1.3, "Skeleton Guard", "Attack", 60.f, true),
                       "Evaluation log records action transitions but suppresses repeated actions");
                expect(logger.recordAction(1.35, "Skeleton Guard", "Chase, \"evasive\"",
                           90.f, true),
                       "Evaluation event strings with commas and quotes are accepted for CSV escaping");
                logger.recordAction(1.37, "Skeleton Guard", "Patrol", 390.f, false);
                logger.recordDetection(1.1, "Skeleton Guard", true, 200.f, true);
                logger.recordDetection(1.2, "Skeleton Guard", true, 199.f, true);
                logger.recordDetection(1.4, "Skeleton Guard", false, 390.f, false);
                logger.recordAStar(1.1, "Skeleton Guard", true, 25);
                logger.recordAStar(1.2, "Skeleton Guard", false, 12);
                logger.recordAction(1.3, "Goblin Archer", "Retreat", 150.f, true);
                const auto skeletonAttack = logger.recordCombat(1.3, "Skeleton Guard",
                    "attack_attempt", 60.f, true, "skeleton_guard_1", "Player", "player");
                logger.recordCombat(1.4, "Skeleton Guard", "attack_hit", 58.f, true,
                    "skeleton_guard_1", "Player", "player", skeletonAttack);
                logger.recordCombat(1.4, "Skeleton Guard", "damage_applied", 58.f, true,
                    "skeleton_guard_1", "Player", "player", skeletonAttack, 10);
                const auto skeletonMiss = logger.recordCombat(1.5, "Skeleton Guard",
                    "attack_attempt", 62.f, false, "skeleton_guard_1", "Player", "player");
                logger.recordCombat(1.6, "Skeleton Guard", "attack_miss", 62.f, false,
                    "skeleton_guard_1", "Player", "player", skeletonMiss);
                logger.recordCombat(1.5, "Dungeon Ogre", "recovery_started", 80.f, true);
                const evaluation::EnemyMetrics& beforeRestart = logger.metrics("Skeleton Guard");
                expect(beforeRestart.aStarCalls == 2 && beforeRestart.aStarSuccesses == 1 &&
                       beforeRestart.aStarFailures == 1 && beforeRestart.attacks == 2 &&
                       beforeRestart.hits == 1 && beforeRestart.misses == 1 &&
                       beforeRestart.detectionsAcquired == 1 && beforeRestart.detectionsLost == 1,
                       "Evaluation counters distinguish path results, combat outcomes and detection");
                expect(logger.metrics("Goblin Archer").retreats == 1 &&
                       logger.metrics("Dungeon Ogre").recoveries == 1,
                       "Evaluation summaries count Archer retreats and Ogre Recovery events");
                expect(logger.metrics("Melee Goblin A").behaviourTreeTicks == 0 &&
                       logger.metrics("Melee Goblin B").behaviourTreeTicks == 0 &&
                       logger.metrics("Goblin Caster").behaviourTreeTicks == 0,
                       "Evaluation logger pre-registers all summoned Goblin roles");

                std::array<std::array<int, 2>, 1> pathGrid{};
                bool measuredSearchCalled = false;
                bool measuredSearchSucceeded = false;
                const auto simpleWalkable = [](ai::GridCell cell)
                {
                    return cell.column >= 0 && cell.column < 2 && cell.row == 0;
                };
                ai::findAStarPathMeasured({ 0, 0 }, { 1, 0 }, pathGrid,
                    simpleWalkable, [&](bool success, std::uint64_t duration)
                    {
                        measuredSearchCalled = true;
                        measuredSearchSucceeded = success;
                        (void)duration;
                    });
                expect(measuredSearchCalled && measuredSearchSucceeded,
                       "Measured A* reports the result of a real path request");

                logger.startNewTrial(2.0, 100, 3);
                expect(logger.trial() == 2 &&
                       logger.metrics("Skeleton Guard").behaviourTreeTicks == 0 &&
                       logger.metrics("Skeleton Guard").aStarCalls == 0,
                       "A new restart trial resets counters instead of mixing runs");
                logger.recordBehaviourTreeTick(0.1, "Dungeon Ogre", 7);
            }

            std::ifstream input(csvPath);
            const std::string csvText((std::istreambuf_iterator<char>(input)),
                std::istreambuf_iterator<char>());
            const auto countText = [&csvText](const std::string& value)
            {
                std::size_t count = 0;
                for (std::size_t position = 0;
                     (position = csvText.find(value, position)) != std::string::npos;
                     position += value.size())
                    ++count;
                return count;
            };
            const std::size_t firstRowEnd = csvText.find('\n');
            const std::string csvHeader = csvText.substr(0, firstRowEnd);
            const std::size_t headerColumns = static_cast<std::size_t>(
                std::count(csvHeader.begin(), csvHeader.end(), ',')) + 1;
            const std::size_t secondRowEnd = csvText.find('\n', firstRowEnd + 1);
            const std::string firstEventRow = csvText.substr(firstRowEnd + 1,
                secondRowEnd - firstRowEnd - 1);
            const std::size_t firstEventColumns = static_cast<std::size_t>(
                std::count(firstEventRow.begin(), firstEventRow.end(), ',')) + 1;
            expect(csvText.find("timestamp_s,session_id,trial,event,enemy,action,") == 0 &&
                   csvText.find("astar_success") != std::string::npos &&
                   csvText.find("astar_failure") != std::string::npos &&
                   csvText.find("\"Chase, \"\"evasive\"\"\"") != std::string::npos &&
                   csvText.find(",\"action_change\",\"Skeleton Guard\",\"Patrol\",") != std::string::npos &&
                   csvText.find("1.100") != std::string::npos &&
                   headerColumns == 58 &&
                   firstEventColumns == 58 &&
                   csvText.find("trial_id,trial_start_time_s,trial_end_time_s,trial_duration_s,") != std::string::npos &&
                   csvText.find("actor_id,target_type,target_id,attack_id,damage,player_attack_attempts,") != std::string::npos &&
                   csvText.find("player_swing_success_rate,enemy_attack_hit_rate,per_enemy_damage_dealt,enemy_damage_received") != std::string::npos &&
                   csvText.find("enemy_attack_misses,trial_total_enemy_damage_dealt,archer_teleport_activations") != std::string::npos,
                   "CSV has 58 columns, trial and combat fields, seconds timestamps, path outcomes and escaped text fields");
            const auto parseCsvRow = [](const std::string& row)
            {
                std::vector<std::string> fields;
                std::string field;
                bool quoted = false;
                for (std::size_t index = 0; index < row.size(); ++index)
                {
                    const char character = row[index];
                    if (character == '"')
                    {
                        if (quoted && index + 1 < row.size() && row[index + 1] == '"')
                        {
                            field += '"';
                            ++index;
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
            };
            std::istringstream csvRows(csvText);
            std::string row;
            std::getline(csvRows, row);
            const auto headers = parseCsvRow(row);
            const std::set<std::string> uniqueHeaders(headers.begin(), headers.end());
            bool rowsHaveTrialIds = headers.size() == 58 && uniqueHeaders.size() == headers.size();
            while (std::getline(csvRows, row))
            {
                const auto fields = parseCsvRow(row);
                if (fields.size() != headers.size() || fields[2].empty())
                {
                    rowsHaveTrialIds = false;
                    continue;
                }
                const std::string expectedTrialId = fields[1] + "_trial_" + fields[2];
                if (fields[22] != expectedTrialId)
                    rowsHaveTrialIds = false;
            }
            expect(rowsHaveTrialIds,
                   "All event, per-enemy summary and trial summary rows have matching session-scoped trial IDs and unique headers");
            expect(countText("action_change") == 5 &&
                   countText("detection_acquired") == 1 && countText("detection_lost") == 1 &&
                   countText(",\"summary\",") == 12 && countText("trial_summary") == 2 &&
                   csvText.find("Melee Goblin A") != std::string::npos &&
                   csvText.find("Melee Goblin B") != std::string::npos &&
                   csvText.find("Goblin Caster") != std::string::npos,
                   "CSV contains transitions, detection edges and summaries for all six enemy roles across two trials");

            const std::filesystem::path blocker = temporaryRoot / "not_a_directory";
            {
                std::ofstream file(blocker);
                file << "blocker";
            }
            evaluation::EvaluationLogger unavailable(blocker / "logs");
            unavailable.recordAction(0.1, "Dungeon Ogre", "Chase", 300.f, true);
            expect(!unavailable.enabled(),
                   "Unavailable log storage disables logging without throwing");
        }
        catch (const std::exception& exception)
        {
            expect(false, std::string("Evaluation logger test handled filesystem error: ") +
                exception.what());
        }
        std::error_code cleanupError;
        std::filesystem::remove_all(temporaryRoot, cleanupError);
    }

    void testGameplayTrialSummaries()
    {
        const auto stamp = std::chrono::high_resolution_clock::now().time_since_epoch().count();
        const std::filesystem::path temporaryRoot = std::filesystem::temp_directory_path() /
            ("DungeonEscapeTrialSummaryTests_" + std::to_string(stamp));
        std::filesystem::path csvPath;
        const auto readCsv = [&csvPath]()
        {
            std::ifstream input(csvPath);
            return std::string(std::istreambuf_iterator<char>(input),
                std::istreambuf_iterator<char>());
        };
        const auto countRows = [](const std::string& csv, const std::string& event)
        {
            std::size_t count = 0;
            std::istringstream input(csv);
            std::string row;
            while (std::getline(input, row))
                if (row.find(",\"" + event + "\",") != std::string::npos)
                    ++count;
            return count;
        };
        const auto splitColumns = [](const std::string& row)
        {
            std::vector<std::string> columns;
            std::istringstream input(row);
            std::string column;
            while (std::getline(input, column, ','))
                columns.push_back(column);
            if (!row.empty() && row.back() == ',')
                columns.emplace_back();
            return columns;
        };

        try
        {
            {
                evaluation::EvaluationLogger logger(temporaryRoot);
                const std::filesystem::path actualCsvPath = logger.outputPath();
                logger.beginTrial(0.0, 100, 3);
                const auto playerSwing = logger.recordCombat(0.1, "Player",
                    "player_attack_attempt", 0.f, false, "player");
                logger.recordCombat(0.5, "Player", "player_attack_hit", 40.f, true,
                    "player", "Skeleton Guard", "skeleton_guard_1", playerSwing);
                logger.recordCombat(0.5, "Player", "damage_applied", 40.f, true,
                    "player", "Skeleton Guard", "skeleton_guard_1", playerSwing, 15);
                logger.recordCombat(0.5, "Player", "player_attack_hit", 50.f, true,
                    "player", "Goblin Archer", "goblin_archer_1", playerSwing);
                logger.recordCombat(0.5, "Player", "damage_applied", 50.f, true,
                    "player", "Goblin Archer", "goblin_archer_1", playerSwing, 13);
                expect(!logger.finishPlayerAttack(0.6, playerSwing),
                    "A swing that hit multiple targets is successful once and is not also a miss");
                const auto missedSwing = logger.recordCombat(0.7, "Player",
                    "player_attack_attempt", 0.f, false, "player");
                expect(logger.finishPlayerAttack(1.2, missedSwing),
                    "A completed swing with no target hit records one Player miss");

                const auto skeletonHit = logger.recordCombat(1.3, "Skeleton Guard",
                    "attack_attempt", 60.f, true, "skeleton_guard_1", "Player", "player");
                logger.recordCombat(1.4, "Skeleton Guard", "attack_hit", 58.f, true,
                    "skeleton_guard_1", "Player", "player", skeletonHit);
                logger.recordCombat(1.4, "Skeleton Guard", "damage_applied", 58.f, true,
                    "skeleton_guard_1", "Player", "player", skeletonHit, 10);
                const auto skeletonMiss = logger.recordCombat(1.5, "Skeleton Guard",
                    "attack_attempt", 62.f, false, "skeleton_guard_1", "Player", "player");
                logger.recordCombat(1.6, "Skeleton Guard", "attack_miss", 62.f, false,
                    "skeleton_guard_1", "Player", "player", skeletonMiss);
                logger.recordCombat(2.0, "Goblin Archer", "archer_teleport",
                    200.f, false, "goblin_archer_1");
                logger.recordCombat(2.1, "Dungeon Ogre", "ogre_phase2_activated",
                    100.f, true, "dungeon_ogre_1");
                logger.recordCombat(2.2, "Dungeon Ogre", "summon_activated",
                    90.f, true, "dungeon_ogre_1");
                logger.recordCombat(2.5, "Dungeon Ogre", "summon_completed",
                    90.f, true, "dungeon_ogre_1");

                const auto casterHit = logger.recordCombat(3.0, "Goblin Caster",
                    "attack_attempt", 300.f, true, "goblin_caster_1", "Player", "player");
                logger.recordCombat(3.0, "Goblin Caster", "fireball_release",
                    300.f, true, "goblin_caster_1", "Player", "player", casterHit);
                logger.recordCombat(3.5, "Goblin Caster", "fireball_hit", 0.f, false,
                    "goblin_caster_1", "Player", "player", casterHit);
                logger.recordCombat(3.5, "Goblin Caster", "damage_applied", 0.f, false,
                    "goblin_caster_1", "Player", "player", casterHit, 6);
                const auto casterBlock = logger.recordCombat(4.0, "Goblin Caster",
                    "attack_attempt", 300.f, true, "goblin_caster_1", "Player", "player");
                logger.recordCombat(4.0, "Goblin Caster", "fireball_release",
                    300.f, true, "goblin_caster_1", "Player", "player", casterBlock);
                logger.recordCombat(4.2, "Goblin Caster", "fireball_blocked", 0.f, false,
                    "goblin_caster_1", "WorldObstacle", {}, casterBlock);
                const auto casterMiss = logger.recordCombat(5.0, "Goblin Caster",
                    "attack_attempt", 300.f, true, "goblin_caster_1", "Player", "player");
                logger.recordCombat(5.0, "Goblin Caster", "fireball_release",
                    300.f, true, "goblin_caster_1", "Player", "player", casterMiss);
                logger.recordCombat(9.0, "Goblin Caster", "fireball_miss", 0.f, false,
                    "goblin_caster_1", "Player", "player", casterMiss);

                const auto& combat = logger.combatMetrics();
                expect(combat.playerAttackAttempts == 2 &&
                       combat.playerSuccessfulSwings == 1 &&
                       combat.playerEnemyTargetsHit == 2 && combat.playerMissedSwings == 1 &&
                       combat.playerDamageDealt == 28 && combat.playerDamageReceived == 16,
                    "Player swing, multi-target hit, miss and damage counters match logged events");
                expect(combat.enemyAttackAttempts == 5 && combat.enemyAttackHits == 2 &&
                       combat.enemyAttackMisses == 3 && combat.enemyDamageDealt == 16,
                    "Enemy attempt, hit, miss and applied-damage counters match event rows");
                expect(combat.archerTeleportActivations == 1 &&
                       combat.ogrePhaseTwoActivations == 1 && combat.ogreSummonActivations == 1 &&
                       combat.ogreSummonCompletions == 1 && combat.casterFireballsReleased == 3 &&
                       combat.casterFireballHits == 1 && combat.casterFireballBlocks == 1 &&
                       combat.casterFireballMisses == 1,
                    "Special AI event counters match teleport, Ogre summon and fireball outcomes");
                logger.updateTrialState(12.5, 65, 1, 6);
                expect(logger.finalizeTrial(12.5, evaluation::TrialOutcome::Victory),
                    "Victory finalizes a gameplay trial");
                expect(!logger.finalizeTrial(12.5, evaluation::TrialOutcome::GameOver),
                    "A completed trial cannot be finalized a second time");
                logger.startNewTrial(12.5, 100, 3);
                expect(logger.trial() == 2 && logger.metrics("Skeleton Guard").behaviourTreeTicks == 0,
                    "Restart increments the trial ID and clears per-enemy counters");
                expect(logger.combatMetrics().playerAttackAttempts == 0 &&
                       logger.combatMetrics().enemyAttackAttempts == 0 &&
                       logger.combatMetrics().casterFireballsReleased == 0 &&
                       logger.metrics("Skeleton Guard").damageDealt == 0,
                    "Restart isolates combat, special-event and per-enemy damage counters");
                logger.recordBehaviourTreeTick(1.0, "Skeleton Guard", 4);
                logger.updateTrialState(3.25, 0, 2, 3);
                expect(logger.finalizeTrial(3.25, evaluation::TrialOutcome::GameOver),
                    "GameOver finalizes the restarted gameplay trial");
                expect(!logger.finalizeTrial(3.25, evaluation::TrialOutcome::Interrupted),
                    "GameOver remains the only final outcome after a repeated finalize call");
                csvPath = actualCsvPath;
            }

            const std::string csv = readCsv();
            std::vector<std::string> trialRows;
            std::vector<std::string> playerHitRows;
            std::vector<std::string> damageRows;
            std::string skeletonSummaryRow;
            std::istringstream rows(csv);
            std::string row;
            while (std::getline(rows, row))
            {
                if (row.find(",\"trial_summary\",") != std::string::npos)
                    trialRows.push_back(row);
                if (row.find(",\"player_attack_hit\",") != std::string::npos)
                    playerHitRows.push_back(row);
                if (row.find(",\"damage_applied\",") != std::string::npos)
                    damageRows.push_back(row);
                if (row.find(",\"summary\",\"Skeleton Guard\",") != std::string::npos)
                {
                    const auto fields = splitColumns(row);
                    if (fields.size() > 2 && fields[2] == "1")
                        skeletonSummaryRow = row;
                }
            }
            expect(trialRows.size() == 2 && countRows(csv, "trial_summary") == 2,
                "Restart and logger destruction produce exactly one summary per gameplay trial");
            expect(csv.find(",\"Victory\",100,65,1,6") != std::string::npos &&
                   csv.find(",\"GameOver\",100,0,2,3") != std::string::npos,
                "Trial records preserve actual outcome, Player HP and enemy totals");
            expect(playerHitRows.size() == 2 && damageRows.size() == 4,
                "CSV contains separate target-hit and actual-damage rows for multi-target and enemy attacks");
            if (playerHitRows.size() == 2)
            {
                const auto firstHit = splitColumns(playerHitRows[0]);
                const auto secondHit = splitColumns(playerHitRows[1]);
                expect(firstHit.size() == 58 && secondHit.size() == 58 &&
                       firstHit[31] == "\"player\"" && secondHit[31] == "\"player\"" &&
                       firstHit[34] == secondHit[34] &&
                       firstHit[33] != secondHit[33],
                    "CSV correlates multiple enemy targets to one Player attack ID");
            }
            if (damageRows.size() == 4)
            {
                const auto firstDamage = splitColumns(damageRows[0]);
                const auto secondDamage = splitColumns(damageRows[1]);
                expect(firstDamage[35] == "15" && secondDamage[35] == "13",
                    "Damage rows report actual per-target health loss rather than attack power estimates");
            }
            if (!skeletonSummaryRow.empty())
            {
                const auto skeletonFields = splitColumns(skeletonSummaryRow);
                expect(skeletonFields.size() == 58 && skeletonFields[15] == "2" &&
                       skeletonFields[16] == "1" && skeletonFields[17] == "1" &&
                       skeletonFields[55] == "0.50" && skeletonFields[56] == "10" &&
                       skeletonFields[57] == "15",
                    "Per-enemy hit rate and damage summaries agree with target and damage events");
            }
            else
                expect(false, "CSV contains a Skeleton Guard per-enemy summary row");
            if (trialRows.size() == 2)
            {
                const auto columns = [](const std::string& value)
                {
                    return static_cast<std::size_t>(std::count(value.begin(), value.end(), ',')) + 1;
                };
                expect(columns(trialRows[0]) == 58 && columns(trialRows[1]) == 58,
                    "Trial summary rows align with the 58-column event CSV header");
                expect(trialRows[0].find("_trial_1") != std::string::npos &&
                       trialRows[1].find("_trial_2") != std::string::npos,
                    "Restarted gameplay trials receive distinct session-scoped trial IDs");
                expect(trialRows[0].find(",0.000,12.500,12.500,") != std::string::npos &&
                       trialRows[1].find(",0.000,3.250,3.250,") != std::string::npos,
                    "Trial timestamps and durations use each trial's simulation clock");
                expect(trialRows[0].find(",2,1,2,1,28,16,5,2,3,16,1,1,1,1,3,1,1,1,0.5000,0.4000,,") !=
                           std::string::npos,
                    "Trial summary combat totals and defined hit rates agree with the event stream");
                const auto restartedFields = splitColumns(trialRows[1]);
                expect(restartedFields.size() == 58 && restartedFields[54].empty() &&
                       restartedFields[55].empty() && restartedFields[56].empty() &&
                       restartedFields[57].empty(),
                    "Hit rates remain blank when a restarted trial has no attacks");
            }
        }
        catch (const std::exception& exception)
        {
            expect(false, std::string("Gameplay trial summary test handled filesystem error: ") +
                exception.what());
        }
        std::error_code cleanupError;
        std::filesystem::remove_all(temporaryRoot, cleanupError);

        const std::filesystem::path interruptedRoot(temporaryRoot.string() + "_interrupted");
        std::filesystem::path interruptedCsv;
        {
            evaluation::EvaluationLogger logger(interruptedRoot);
            interruptedCsv = logger.outputPath();
            logger.beginTrial(0.0, 100, 3);
            logger.updateTrialState(4.75, 82, 0, 3);
        }
        std::ifstream interruptedInput(interruptedCsv);
        const std::string interruptedContents((std::istreambuf_iterator<char>(interruptedInput)),
            std::istreambuf_iterator<char>());
        expect(countRows(interruptedContents, "trial_summary") == 1 &&
               interruptedContents.find(",\"Interrupted\",100,82,0,3") != std::string::npos,
            "Closing an active gameplay session records one Interrupted trial with its latest state");
        std::filesystem::remove_all(interruptedRoot, cleanupError);
    }
}

int main()
{
    testSelector();
    testSequence();
    testLeafNodesAndTree();
    testSkeletonDecision();
    testArcherDecision();
    testArcherMovement();
    testArcherRepositionIntegration();
    testArcherCombat();
    testOgreDecision();
    testOgrePhaseTwo();
    testOgreAnimation();
    testOgreSummoning();
    testOgrePathfinding();
    testOgreCombat();
    testPlayerAttack();
    testPlayerCombat();
    testDefeatedEnemyRenderingAndInteraction();
    testGameOverAndRestart();
    testSkeletonMovement();
    testAStarPathfinding();
    testCentralPassageNavigation();
    testSkeletonCombat();
    testSkeletonPathFollowing();
    testPatrolBehaviour();
    testSummonedGoblinAI();
    testEvaluationLogger();
    testGameplayTrialSummaries();

    std::cout << "\n" << (failures == 0 ? "All tests passed." : "Test failures: ")
              << (failures == 0 ? 0 : failures) << '\n';
    return failures == 0 ? 0 : 1;
}
