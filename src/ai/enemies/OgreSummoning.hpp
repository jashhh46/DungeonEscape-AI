#pragma once

#include "../navigation/AStarPathfinder.hpp"

#include <SFML/System/Vector2.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <utility>
#include <vector>

namespace ai
{
    inline constexpr int summonedGoblinHealth = 30;
    inline constexpr float ogreSummonSequenceSeconds = 2.f;
    inline constexpr float ogreSummonCircleLingerSeconds = 1.5f;
    inline constexpr float ogreSummonRetrySeconds = 0.5f;
    inline constexpr float ogreSummonKnockbackRange = 160.f;
    inline constexpr float ogreSummonKnockbackDistance = 223.2f;
    inline constexpr float ogreSummonSearchRadius = 4.f * 128.f;
    inline constexpr float ogreSummonCircleMargin = 64.f;
    inline constexpr float ogreSummonCircleRadius = 128.f;

    struct OgreSummonState
    {
        bool sequenceActive = false;
        bool completed = false;
        bool circleVisible = false;
        float elapsed = 0.f;
        float retryRemaining = 0.f;
        float circleRemaining = 0.f;
    };

    struct OgreSummonCircleLayout
    {
        sf::Vector2f center{};
        sf::Vector2f size{};
    };

    inline OgreSummonCircleLayout makeOgreSummonCircleLayout(
        sf::Vector2f ogreGround,
        const std::array<sf::Vector2f, 3>& goblinGround,
        float margin = ogreSummonCircleMargin)
    {
        float minX = ogreGround.x;
        float maxX = ogreGround.x;
        float minY = ogreGround.y;
        float maxY = ogreGround.y;
        for (const sf::Vector2f& position : goblinGround)
        {
            minX = std::min(minX, position.x);
            maxX = std::max(maxX, position.x);
            minY = std::min(minY, position.y);
            maxY = std::max(maxY, position.y);
        }

        const sf::Vector2f center{ (minX + maxX) * 0.5f,
            (minY + maxY) * 0.5f };
        float radius = 0.f;
        const auto include = [&](sf::Vector2f position)
        {
            const sf::Vector2f offset = position - center;
            radius = std::max(radius, std::sqrt(offset.x * offset.x +
                offset.y * offset.y));
        };
        include(ogreGround);
        for (const sf::Vector2f& position : goblinGround)
            include(position);

        const float diameter = (radius + margin) * 2.f;
        return { center, { diameter, diameter } };
    }

    struct OgreSummonPositionSearch
    {
        std::optional<std::array<sf::Vector2f, 3>> positions;
        int walkableCells = 0;
        int nearbyWalkableCells = 0;
        int safeNearbyCells = 0;
    };

    inline bool beginOgreSummon(OgreSummonState& state)
    {
        if (state.sequenceActive || state.completed)
            return false;
        state.sequenceActive = true;
        state.elapsed = 0.f;
        state.retryRemaining = 0.f;
        return true;
    }

    inline bool updateOgreSummon(OgreSummonState& state, float deltaTime)
    {
        if (!state.sequenceActive || state.completed || deltaTime <= 0.f)
            return false;
        state.elapsed += deltaTime;
        state.retryRemaining = std::max(0.f, state.retryRemaining - deltaTime);
        return state.elapsed >= ogreSummonSequenceSeconds && state.retryRemaining <= 0.f;
    }

    inline void failOgreSummonSpawn(OgreSummonState& state)
    {
        state.retryRemaining = ogreSummonRetrySeconds;
    }

    inline void completeOgreSummon(OgreSummonState& state)
    {
        state.sequenceActive = false;
        state.completed = true;
        state.circleVisible = true;
        state.circleRemaining = ogreSummonCircleLingerSeconds;
    }

    inline bool updateOgreSummonCircle(OgreSummonState& state, float deltaTime)
    {
        if (!state.circleVisible || deltaTime <= 0.f)
            return false;

        state.circleRemaining = std::max(0.f, state.circleRemaining - deltaTime);
        if (state.circleRemaining <= 0.f)
        {
            state.circleVisible = false;
            return true;
        }
        return false;
    }

    template <typename IsWalkable, typename CanSpawn>
    OgreSummonPositionSearch findOgreSummonPositions(
        sf::Vector2f ogreGround, int columns, int rows, float tileSize,
        IsWalkable isWalkable, CanSpawn canSpawn)
    {
        OgreSummonPositionSearch result;
        struct Candidate
        {
            sf::Vector2f position;
            float distanceSquared;
        };
        std::vector<Candidate> candidates;
        const float radiusSquared = ogreSummonSearchRadius * ogreSummonSearchRadius;

        for (int row = 0; row < rows; ++row)
        {
            for (int column = 0; column < columns; ++column)
            {
                const GridCell cell{ column, row };
                if (!isWalkable(cell))
                    continue;
                ++result.walkableCells;
                const sf::Vector2f position{
                    (static_cast<float>(column) + 0.5f) * tileSize,
                    static_cast<float>(row) * tileSize + 104.f
                };
                const sf::Vector2f difference = position - ogreGround;
                const float distanceSquared = difference.x * difference.x +
                    difference.y * difference.y;
                if (distanceSquared > radiusSquared)
                    continue;
                ++result.nearbyWalkableCells;
                if (!canSpawn(position))
                    continue;
                ++result.safeNearbyCells;
                candidates.push_back({ position, distanceSquared });
            }
        }

        std::sort(candidates.begin(), candidates.end(),
            [](const Candidate& left, const Candidate& right)
            {
                return left.distanceSquared < right.distanceSquared;
            });
        if (candidates.size() < 3)
            return result;

        result.positions = std::array<sf::Vector2f, 3>{
            candidates[0].position, candidates[1].position, candidates[2].position };
        return result;
    }

    template <typename CanOccupy>
    sf::Vector2f applyOgreSummonKnockback(sf::Vector2f playerPosition,
        sf::Vector2f playerGround, sf::Vector2f ogreGround, CanOccupy canOccupy)
    {
        const sf::Vector2f away = playerGround - ogreGround;
        const float distance = std::sqrt(away.x * away.x + away.y * away.y);
        if (distance <= 0.001f || distance > ogreSummonKnockbackRange)
            return { 0.f, 0.f };

        const float totalDistance = ogreSummonKnockbackDistance;
        const sf::Vector2f direction = away / distance;
        const int steps = std::max(1, static_cast<int>(std::ceil(totalDistance / 4.f)));
        const float stepDistance = totalDistance / static_cast<float>(steps);
        sf::Vector2f moved{};
        for (int step = 0; step < steps; ++step)
        {
            const sf::Vector2f intended = direction * stepDistance;
            if (canOccupy(playerPosition + moved + intended))
            {
                moved += intended;
                continue;
            }

            const sf::Vector2f horizontal{ intended.x, 0.f };
            const sf::Vector2f vertical{ 0.f, intended.y };
            bool movedThisStep = false;
            if (std::abs(horizontal.x) > 0.001f &&
                canOccupy(playerPosition + moved + horizontal))
            {
                moved += horizontal;
                movedThisStep = true;
            }
            if (std::abs(vertical.y) > 0.001f &&
                canOccupy(playerPosition + moved + vertical))
            {
                moved += vertical;
                movedThisStep = true;
            }
            if (!movedThisStep)
                break;
        }
        return moved;
    }
}
