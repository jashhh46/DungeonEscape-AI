#pragma once

#include "../behaviour_tree/EnemyContext.hpp"
#include "../navigation/AStarPathfinder.hpp"
#include "SkeletonPathfinding.hpp"

#include <algorithm>
#include <cmath>
#include <vector>

namespace ai
{
    inline constexpr float patrolPauseSeconds = 0.5f;

    struct PatrolState
    {
        std::vector<GridCell> route;
        std::size_t nextPoint = 0;
        float pauseRemaining = 0.f;
        bool pausing = false;
        std::vector<GridCell> path;
        std::size_t nextPathPoint = 0;
        GridCell destination{ -1, -1 };
        GridCell lastStart{ -1, -1 };
        bool hasPath = false;
        bool pathFailed = false;
        float stuckTime = 0.f;
    };

    template <typename Grid, typename IsCellWalkable, typename CanOccupy,
              typename OnAStarSearch = IgnoreAStarObserver>
    sf::Vector2f followPatrolRoute(EnemyContext& context, PatrolState& state,
        float deltaTime, const Grid& grid, float tileSize,
        IsCellWalkable isCellWalkable, CanOccupy canOccupy,
        float groundOffset, OnAStarSearch onAStarSearch = {})
    {
        if (context.currentAction != EnemyContext::Action::Patrol)
        {
            state.path.clear();
            state.hasPath = false;
            state.pathFailed = false;
            state.stuckTime = 0.f;
            context.moveDirection = { 0.f, 0.f };
            return { 0.f, 0.f };
        }
        if (deltaTime <= 0.f || grid.empty() || grid[0].empty() || state.route.empty())
            return { 0.f, 0.f };

        state.nextPoint %= state.route.size();
        const GridCell targetCell = state.route[state.nextPoint];
        if (!isCellWalkable(targetCell))
        {
            state.path.clear();
            state.pathFailed = true;
            context.moveDirection = { 0.f, 0.f };
            return { 0.f, 0.f };
        }
        const sf::Vector2f target = gridCellWaypoint(targetCell, tileSize, groundOffset);
        const sf::Vector2f toTarget = target - context.enemyPosition;
        const float targetDistance = std::sqrt(toTarget.x * toTarget.x + toTarget.y * toTarget.y);
        if (targetDistance <= 3.f)
        {
            context.moveDirection = { 0.f, 0.f };
            if (!state.pausing)
            {
                state.pausing = true;
                state.pauseRemaining = patrolPauseSeconds;
            }
            state.pauseRemaining = std::max(0.f, state.pauseRemaining - deltaTime);
            if (state.pauseRemaining == 0.f)
            {
                state.nextPoint = (state.nextPoint + 1) % state.route.size();
                state.pausing = false;
                state.path.clear();
                state.hasPath = false;
                state.pathFailed = false;
            }
            return { 0.f, 0.f };
        }
        if (state.pausing)
        {
            state.pauseRemaining = std::max(0.f, state.pauseRemaining - deltaTime);
            context.moveDirection = { 0.f, 0.f };
            if (state.pauseRemaining == 0.f)
            {
                state.nextPoint = (state.nextPoint + 1) % state.route.size();
                state.pausing = false;
                state.path.clear();
                state.hasPath = false;
            }
            return { 0.f, 0.f };
        }

        GridCell startCell;
        const int rows = static_cast<int>(grid.size());
        const int columns = static_cast<int>(grid[0].size());
        if (!worldToGridCell(context.enemyPosition, tileSize, columns, rows, startCell))
        {
            state.path.clear();
            state.pathFailed = true;
            context.moveDirection = { 0.f, 0.f };
            return { 0.f, 0.f };
        }
        const bool destinationChanged = !state.hasPath || state.destination != targetCell;
        const bool retryAfterFailure = state.pathFailed && state.lastStart != startCell;
        if (destinationChanged || retryAfterFailure || state.stuckTime >= 0.5f)
        {
            state.path = findAStarPathMeasured(startCell, targetCell, grid,
                isCellWalkable, onAStarSearch);
            state.destination = targetCell;
            state.lastStart = startCell;
            state.hasPath = true;
            state.pathFailed = state.path.empty();
            state.nextPathPoint = state.path.size() > 1 ? 1 : 0;
            state.stuckTime = 0.f;
        }
        if (state.pathFailed)
        {
            context.moveDirection = { 0.f, 0.f };
            return { 0.f, 0.f };
        }

        while (state.nextPathPoint < state.path.size())
        {
            const sf::Vector2f waypoint = gridCellWaypoint(
                state.path[state.nextPathPoint], tileSize, groundOffset);
            const sf::Vector2f difference = waypoint - context.enemyPosition;
            if (difference.x * difference.x + difference.y * difference.y > 9.f)
                break;
            ++state.nextPathPoint;
        }
        const sf::Vector2f waypoint = state.nextPathPoint < state.path.size()
            ? gridCellWaypoint(state.path[state.nextPathPoint], tileSize, groundOffset)
            : target;
        const sf::Vector2f difference = waypoint - context.enemyPosition;
        const float distance = std::sqrt(difference.x * difference.x + difference.y * difference.y);
        if (distance <= 0.001f)
            return { 0.f, 0.f };
        sf::Vector2f direction = difference / distance;
        if (state.nextPathPoint < state.path.size() &&
            std::abs(difference.x) > 0.001f && std::abs(difference.y) > 0.001f)
            direction = std::abs(difference.x) >= std::abs(difference.y)
                ? sf::Vector2f{ difference.x > 0.f ? 1.f : -1.f, 0.f }
                : sf::Vector2f{ 0.f, difference.y > 0.f ? 1.f : -1.f };
        const sf::Vector2f movement = direction * std::min(context.moveSpeed * deltaTime, distance);
        if (canOccupy(context.enemyPosition + movement))
        {
            context.enemyPosition += movement;
            context.moveDirection = direction;
            state.stuckTime = 0.f;
            return movement;
        }
        context.moveDirection = { 0.f, 0.f };
        state.stuckTime += deltaTime;
        return { 0.f, 0.f };
    }
}
