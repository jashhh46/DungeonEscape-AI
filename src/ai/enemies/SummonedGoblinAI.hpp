#pragma once

#include "../behaviour_tree/BehaviourTree.hpp"
#include "../behaviour_tree/CompositeNodes.hpp"
#include "../behaviour_tree/EnemyContext.hpp"
#include "../behaviour_tree/LeafNodes.hpp"
#include "../navigation/GridCollision.hpp"
#include "SkeletonCombat.hpp"

#include <SFML/System/Vector2.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>
#include <vector>

namespace ai
{
    inline constexpr float summonedMeleeGoblinSpeed = 210.f;
    inline constexpr float summonedMeleeGoblinRange = 55.f;
    inline constexpr int summonedMeleeGoblinDamage = 5;
    inline constexpr float summonedMeleeGoblinCooldown = 1.f;
    inline constexpr float summonedCasterSpeed = 145.f;
    inline constexpr int summonedCasterDamage = 6;
    inline constexpr float summonedCasterCooldown = 2.f;
    inline constexpr float summonedCasterChargeSeconds = 0.6f;
    inline constexpr float summonedCasterReleaseTime = 0.45f;
    inline constexpr float summonedCasterHurtSeconds = 0.36f;
    inline constexpr float summonedFireballSpeed = 450.f;
    inline constexpr float summonedCasterRetreatRange = 150.f;
    inline constexpr float summonedCasterRetreatExitRange = 165.f;
    inline constexpr float summonedCasterAttackMinimum = 150.f;
    inline constexpr float summonedCasterAttackMaximum = 650.f;
    inline constexpr float summonedCasterAttackBuffer = 10.f;
    inline constexpr float summonedCasterApproachExitRange = 635.f;
    inline constexpr float summonedCasterDesiredDistance = 500.f;
    inline constexpr float summonedGoblinDetectionRange = 600.f;
    inline constexpr float summonedCasterDetectionRange = 750.f;
    inline constexpr float summonedGoblinFootWidth = 22.f;
    inline constexpr float summonedGoblinFootHeight = 14.f;
    inline constexpr float summonedGoblinAttackRange = 55.f;

    inline float summonedGoblinDistance(const EnemyContext& context)
    {
        const sf::Vector2f difference = context.playerPosition - context.enemyPosition;
        return std::sqrt(difference.x * difference.x + difference.y * difference.y);
    }

    inline void updateSummonedGoblinVisibility(EnemyContext& context)
    {
        context.playerVisible = summonedGoblinDistance(context) <= context.detectionRange;
    }

    inline void buildSummonedMeleeGoblinTree(BehaviourTree& tree)
    {
        auto root = std::make_unique<Selector>();
        auto attack = std::make_unique<Sequence>();
        attack->addChild(std::make_unique<ConditionNode>([](EnemyContext& c)
        {
            return c.playerVisible && c.hasLineOfSight &&
                summonedGoblinDistance(c) <= summonedGoblinAttackRange;
        }));
        attack->addChild(std::make_unique<ActionNode>([](EnemyContext& c, float)
        {
            c.currentAction = EnemyContext::Action::Attack;
            return NodeStatus::Success;
        }));
        root->addChild(std::move(attack));
        auto chase = std::make_unique<Sequence>();
        chase->addChild(std::make_unique<ConditionNode>([](EnemyContext& c)
        {
            return c.playerVisible;
        }));
        chase->addChild(std::make_unique<ActionNode>([](EnemyContext& c, float)
        {
            c.currentAction = EnemyContext::Action::Chase;
            return NodeStatus::Success;
        }));
        root->addChild(std::move(chase));
        root->addChild(std::make_unique<ActionNode>([](EnemyContext& c, float)
        {
            c.currentAction = EnemyContext::Action::Idle;
            return NodeStatus::Success;
        }));
        tree.setRoot(std::move(root));
    }

    inline void buildSummonedCasterTree(BehaviourTree& tree)
    {
        auto root = std::make_unique<Selector>();
        const auto addBranch = [&](EnemyContext::Action action,
            auto condition)
        {
            auto branch = std::make_unique<Sequence>();
            branch->addChild(std::make_unique<ConditionNode>(condition));
            branch->addChild(std::make_unique<ActionNode>([action](EnemyContext& c, float)
            {
                c.currentAction = action;
                return NodeStatus::Success;
            }));
            root->addChild(std::move(branch));
        };
        addBranch(EnemyContext::Action::Retreat, [](EnemyContext& c)
        {
            const float d = summonedGoblinDistance(c);
            return c.playerVisible && (d < summonedCasterRetreatRange ||
                (c.currentAction == EnemyContext::Action::Retreat &&
                 d < summonedCasterRetreatExitRange));
        });
        addBranch(EnemyContext::Action::RangedAttack, [](EnemyContext& c)
        {
            const float d = summonedGoblinDistance(c);
            const bool holdingApproach = c.currentAction == EnemyContext::Action::Approach &&
                d > summonedCasterApproachExitRange;
            const bool inRange = d >= summonedCasterAttackMinimum &&
                d <= summonedCasterAttackMaximum;
            const bool attackState = c.currentAction == EnemyContext::Action::RangedAttack ||
                c.currentAction == EnemyContext::Action::Reposition;
            const bool buffered = attackState &&
                d >= summonedCasterAttackMinimum - summonedCasterAttackBuffer &&
                d <= summonedCasterAttackMaximum + summonedCasterAttackBuffer;
            return c.playerVisible && c.hasLineOfSight && !holdingApproach &&
                (inRange || buffered);
        });
        addBranch(EnemyContext::Action::Reposition, [](EnemyContext& c)
        {
            const float d = summonedGoblinDistance(c);
            const bool holdingApproach = c.currentAction == EnemyContext::Action::Approach &&
                d > summonedCasterApproachExitRange;
            const bool inRange = d >= summonedCasterAttackMinimum &&
                d <= summonedCasterAttackMaximum;
            const bool attackState = c.currentAction == EnemyContext::Action::RangedAttack ||
                c.currentAction == EnemyContext::Action::Reposition;
            const bool buffered = attackState &&
                d >= summonedCasterAttackMinimum - summonedCasterAttackBuffer &&
                d <= summonedCasterAttackMaximum + summonedCasterAttackBuffer;
            return c.playerVisible && !c.hasLineOfSight && !holdingApproach &&
                (inRange || buffered);
        });
        addBranch(EnemyContext::Action::Approach, [](EnemyContext& c)
        {
            const float d = summonedGoblinDistance(c);
            return c.playerVisible && (d > summonedCasterAttackMaximum ||
                (c.currentAction == EnemyContext::Action::Approach &&
                 d > summonedCasterApproachExitRange));
        });
        root->addChild(std::make_unique<ActionNode>([](EnemyContext& c, float)
        {
            c.currentAction = EnemyContext::Action::Idle;
            return NodeStatus::Success;
        }));
        tree.setRoot(std::move(root));
    }

    struct SummonedMeleeAttackState
    {
        float cooldownRemaining = 0.f;
        float animationTime = 0.f;
        bool active = false;
        bool hitApplied = false;
        int frame = 0;
    };

    struct SummonedMeleeAttackUpdate
    {
        bool active = false;
        bool damageApplied = false;
        bool started = false;
        bool missed = false;
        int frame = 0;
    };

    template <typename CanOccupy>
    SummonedMeleeAttackUpdate updateSummonedMeleeAttack(
        SummonedMeleeAttackState& state, bool attackSelected,
        const EnemyContext& context, PlayerHealth& player, float deltaTime,
        CanOccupy canOccupy)
    {
        if (deltaTime > 0.f)
            state.cooldownRemaining = std::max(0.f, state.cooldownRemaining - deltaTime);
        if (!attackSelected)
        {
            state.active = false;
            state.animationTime = 0.f;
            state.hitApplied = false;
            state.frame = 0;
            return {};
        }
        bool started = false;
        if (!state.active && state.cooldownRemaining <= 0.f)
        {
            state.active = true;
            state.hitApplied = false;
            state.animationTime = 0.f;
            state.cooldownRemaining = summonedMeleeGoblinCooldown;
            started = true;
        }
        if (!state.active)
            return {};

        state.animationTime += std::max(0.f, deltaTime);
        state.frame = std::min(static_cast<int>(state.animationTime * 8.f), 3);
        bool damage = false;
        bool missed = false;
        if (state.frame >= 2 && !state.hitApplied)
        {
            state.hitApplied = true;
            damage = summonedGoblinDistance(context) <= summonedMeleeGoblinRange &&
                context.hasLineOfSight && hasClearLineOfSight(context.enemyPosition,
                    context.playerPosition, canOccupy, 8.f) &&
                player.takeDamage(summonedMeleeGoblinDamage);
            missed = !damage;
        }
        if (state.animationTime >= 0.5f)
        {
            state.active = false;
            state.animationTime = 0.f;
            state.frame = 0;
        }
        return { state.active, damage, started, missed, state.frame };
    }

    struct SummonedFireball
    {
        sf::Vector2f position{};
        sf::Vector2f velocity{};
        float lifetime = 4.f;
        float elapsed = 0.f;
        bool active = false;
        bool hitPlayer = false;
        bool blockedByWorld = false;
        bool expired = false;
        bool outcomeReported = false;
        std::uint64_t attackId = 0;
        int damageApplied = 0;
    };

    inline constexpr float summonedFireballMaximumLeadSeconds = 0.35f;
    inline constexpr float summonedPlayerMaximumReliableSpeed = 400.f;

    struct SummonedPlayerVelocityState
    {
        sf::Vector2f previousPosition{};
        sf::Vector2f velocity{};
        bool hasPreviousPosition = false;
        bool reliable = false;
    };

    inline bool updateSummonedPlayerVelocity(SummonedPlayerVelocityState& state,
        sf::Vector2f playerPosition, float deltaTime)
    {
        if (!state.hasPreviousPosition || deltaTime <= 0.f || deltaTime > 0.25f)
        {
            state.previousPosition = playerPosition;
            state.hasPreviousPosition = true;
            state.velocity = {};
            state.reliable = false;
            return false;
        }
        const sf::Vector2f displacement = playerPosition - state.previousPosition;
        const float speed = std::sqrt(displacement.x * displacement.x +
            displacement.y * displacement.y) / deltaTime;
        state.previousPosition = playerPosition;
        state.reliable = speed <= summonedPlayerMaximumReliableSpeed;
        state.velocity = state.reliable ? displacement / deltaTime : sf::Vector2f{};
        return state.reliable;
    }

    inline sf::Vector2f predictSummonedPlayerPosition(sf::Vector2f origin,
        sf::Vector2f playerPosition, sf::Vector2f playerVelocity,
        bool velocityReliable, float projectileSpeed = summonedFireballSpeed,
        float maximumLeadSeconds = summonedFireballMaximumLeadSeconds)
    {
        if (!velocityReliable || projectileSpeed <= 0.f)
            return playerPosition;
        const sf::Vector2f difference = playerPosition - origin;
        const float distance = std::sqrt(difference.x * difference.x +
            difference.y * difference.y);
        const float travelTime = std::clamp(distance / projectileSpeed,
            0.f, maximumLeadSeconds);
        return playerPosition + playerVelocity * travelTime;
    }

    struct SummonedCasterState
    {
        float cooldownRemaining = 0.f;
        float chargeTime = 0.f;
        bool charging = false;
        bool projectileReleased = false;
        int chargeFrame = 0;
        float animationTime = 0.f;
        int frame = 0;
    };

    struct SummonedCasterAttackUpdate
    {
        bool charging = false;
        bool released = false;
        int chargeFrame = 0;
        int attackFrame = 0;
    };

    struct SummonedCasterHurtState
    {
        bool active = false;
        float elapsed = 0.f;
        int facingRow = 0;
    };

    inline int summonedCasterFacingRow(sf::Vector2f casterGround,
        sf::Vector2f playerGround)
    {
        const sf::Vector2f towardPlayer = playerGround - casterGround;
        if (std::abs(towardPlayer.x) > std::abs(towardPlayer.y))
            return towardPlayer.x > 0.f ? 3 : 2;
        return towardPlayer.y > 0.f ? 0 : 1;
    }

    inline void beginSummonedCasterHurt(SummonedCasterHurtState& state,
        sf::Vector2f casterGround, sf::Vector2f playerGround)
    {
        state.active = true;
        state.elapsed = 0.f;
        state.facingRow = summonedCasterFacingRow(casterGround, playerGround);
    }

    inline int updateSummonedCasterHurt(SummonedCasterHurtState& state,
        float deltaTime)
    {
        if (!state.active)
            return 0;
        state.elapsed += std::max(0.f, deltaTime);
        if (state.elapsed >= summonedCasterHurtSeconds)
        {
            state.active = false;
            return 0;
        }
        // Frame 1 is recoil; frame 2 is the low hurt pose.
        return state.elapsed < summonedCasterHurtSeconds * 0.5f ? 1 : 2;
    }

    inline SummonedCasterAttackUpdate updateSummonedCasterAttack(
        SummonedCasterState& state, bool attackSelected, float deltaTime)
    {
        state.cooldownRemaining = std::max(0.f, state.cooldownRemaining -
            std::max(0.f, deltaTime));
        if (!attackSelected)
        {
            state.charging = false;
            state.chargeTime = 0.f;
            state.projectileReleased = false;
            return {};
        }
        if (!state.charging && state.cooldownRemaining <= 0.f)
        {
            state.charging = true;
            state.chargeTime = 0.f;
            state.projectileReleased = false;
            state.cooldownRemaining = summonedCasterCooldown;
        }
        if (!state.charging)
            return {};

        state.chargeTime += std::max(0.f, deltaTime);
        state.chargeFrame = std::clamp(static_cast<int>(
            state.chargeTime / summonedCasterChargeSeconds * 3.f), 0, 2);
        state.frame = std::min(3, static_cast<int>(
            state.chargeTime / summonedCasterChargeSeconds * 4.f));
        const bool releaseNow = !state.projectileReleased &&
            state.chargeTime >= summonedCasterReleaseTime;
        if (releaseNow)
            state.projectileReleased = true;
        if (state.chargeTime >= summonedCasterChargeSeconds)
        {
            state.charging = false;
            state.chargeTime = 0.f;
            return { releaseNow, releaseNow, state.chargeFrame,
                releaseNow ? 2 : 3 };
        }
        return { true, releaseNow, state.chargeFrame,
            releaseNow ? 2 : state.frame };
    }

    inline sf::Vector2f makeSummonedFireballVelocity(sf::Vector2f origin,
        sf::Vector2f playerPosition)
    {
        const sf::Vector2f offset = playerPosition - origin;
        const float length = std::sqrt(offset.x * offset.x + offset.y * offset.y);
        return length > 0.001f ? offset / length * summonedFireballSpeed : sf::Vector2f{};
    }

    template <typename CanOccupy>
    int updateSummonedFireballs(std::vector<SummonedFireball>& fireballs,
        float deltaTime, sf::Vector2f playerGround, float playerWidth,
        float playerHeight, PlayerHealth& player, CanOccupy canOccupy)
    {
        int hits = 0;
        for (auto& fireball : fireballs)
        {
            if (!fireball.active)
                continue;
            fireball.elapsed += std::max(0.f, deltaTime);
            const float activeTime = std::min(deltaTime, fireball.lifetime);
            const float distance = std::sqrt(fireball.velocity.x * fireball.velocity.x +
                fireball.velocity.y * fireball.velocity.y) * activeTime;
            const int steps = std::max(1, static_cast<int>(std::ceil(distance / 8.f)));
            const float stepTime = activeTime / static_cast<float>(steps);
            for (int i = 0; i < steps && fireball.active; ++i)
            {
                const sf::Vector2f next = fireball.position + fireball.velocity * stepTime;
                if (!canOccupy(next))
                {
                    fireball.active = false;
                    fireball.blockedByWorld = true;
                    break;
                }
                fireball.position = next;
                const float left = playerGround.x - playerWidth * 0.5f;
                const float right = left + playerWidth;
                const float top = playerGround.y - playerHeight;
                const float bottom = playerGround.y;
                if (next.x >= left && next.x <= right && next.y >= top && next.y <= bottom)
                {
                    const int healthBefore = player.current;
                    if (player.takeDamage(summonedCasterDamage))
                    {
                        ++hits;
                        fireball.hitPlayer = true;
                        fireball.damageApplied = healthBefore - player.current;
                    }
                    fireball.active = false;
                }
            }
            fireball.lifetime -= deltaTime;
            if (fireball.lifetime <= 0.f && fireball.active)
            {
                fireball.active = false;
                fireball.expired = true;
            }
        }
        return hits;
    }
}
