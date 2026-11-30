#pragma once

#include "EnemyHealth.hpp"
#include "../ai/enemies/SkeletonCombat.hpp"

#include <array>
#include <algorithm>

namespace ai
{
    struct GameSessionState
    {
        bool gameOver = false;
        bool victory = false;

        template <std::size_t EnemyCount>
        void update(const PlayerHealth& player,
            const std::array<EnemyHealth, EnemyCount>& enemies)
        {
            if (gameOver || victory)
                return;

            if (player.current <= 0)
            {
                gameOver = true;
                return;
            }

            victory = std::all_of(enemies.begin(), enemies.end(),
                [](const EnemyHealth& enemy) { return enemy.isDefeated(); });
        }

        template <std::size_t EnemyCount, std::size_t SummonCount>
        void update(const PlayerHealth& player,
            const std::array<EnemyHealth, EnemyCount>& enemies,
            const std::array<EnemyHealth, SummonCount>& summonedEnemies)
        {
            if (gameOver || victory)
                return;

            if (player.current <= 0)
            {
                gameOver = true;
                return;
            }

            const bool originalsDefeated = std::all_of(enemies.begin(), enemies.end(),
                [](const EnemyHealth& enemy) { return enemy.isDefeated(); });
            const bool summonsDefeated = std::all_of(summonedEnemies.begin(),
                summonedEnemies.end(),
                [](const EnemyHealth& enemy) { return enemy.isDefeated(); });
            victory = originalsDefeated && summonsDefeated;
        }

        bool isPaused() const
        {
            return gameOver || victory;
        }

        bool canRestart(bool restartPressed) const
        {
            return isPaused() && restartPressed;
        }

        void restart(PlayerHealth& player,
            std::array<EnemyHealth, 3>& enemies)
        {
            player.current = PlayerHealth::maximum;
            enemies = { EnemyHealth{ 45 }, EnemyHealth{ 35 }, EnemyHealth{ 100 } };
            gameOver = false;
            victory = false;
        }

        template <std::size_t SummonCount>
        void restart(PlayerHealth& player, std::array<EnemyHealth, 3>& enemies,
            std::array<EnemyHealth, SummonCount>& summonedEnemies)
        {
            restart(player, enemies);
            for (EnemyHealth& enemy : summonedEnemies)
                enemy = EnemyHealth{ 0 };
        }
    };
}
