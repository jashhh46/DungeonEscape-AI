#pragma once

#include "../behaviour_tree/EnemyContext.hpp"

namespace ai
{
    inline constexpr int ogrePhaseTwoHealthThreshold = 60;
    inline constexpr float ogrePhaseOneSpeed = 65.f;
    inline constexpr float ogrePhaseTwoSpeedMultiplier = 1.10f;
    inline constexpr float ogrePhaseTwoSpeed =
        ogrePhaseOneSpeed * ogrePhaseTwoSpeedMultiplier;
    inline constexpr float ogrePhaseOneDetectionRange = 450.f;

    struct OgrePhaseState
    {
        bool phaseTwoActive = false;
    };

    inline bool activateOgrePhaseTwo(OgrePhaseState& state,
        EnemyContext& context, int currentHealth)
    {
        if (state.phaseTwoActive || currentHealth >= ogrePhaseTwoHealthThreshold)
            return false;

        state.phaseTwoActive = true;
        context.patrolAllowed = false;
        context.moveSpeed = ogrePhaseTwoSpeed;
        return true;
    }

    inline void resetOgrePhase(OgrePhaseState& state, EnemyContext& context)
    {
        state = {};
        context.patrolAllowed = true;
        context.moveSpeed = ogrePhaseOneSpeed;
        context.detectionRange = ogrePhaseOneDetectionRange;
    }
}
