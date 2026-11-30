#pragma once

#include <algorithm>
#include <cmath>

namespace ai
{
    inline constexpr float ogreFacingMovementThreshold = 0.1f;
    inline constexpr int ogreLocomotionFrameCount = 4;

    struct OgreAnimationState
    {
        float elapsed = 0.f;
        int facingRow = 0;
        bool wasWalking = false;
        bool attackWasActive = false;
    };

    struct OgreLocomotionFrame
    {
        bool walking = false;
        int frame = 0;
        int facingRow = 0;
    };

    // Keep locomotion animation timing independent from the attack sheet.
    inline OgreLocomotionFrame updateOgreLocomotion(OgreAnimationState& state,
        float movementX, float movementY, float deltaTime, bool attackActive,
        float idleFramesPerSecond, float walkFramesPerSecond)
    {
        if (attackActive)
        {
            if (!state.attackWasActive)
                state.elapsed = 0.f;
            state.attackWasActive = true;
            return { false, 0, state.facingRow };
        }

        if (state.attackWasActive)
        {
            state.elapsed = 0.f;
            state.attackWasActive = false;
        }

        const bool walking = movementX * movementX + movementY * movementY >
            ogreFacingMovementThreshold * ogreFacingMovementThreshold;
        if (walking)
        {
            if (std::abs(movementX) > std::abs(movementY))
                state.facingRow = movementX > 0.f ? 3 : 2;
            else
                state.facingRow = movementY > 0.f ? 0 : 1;
        }

        if (walking != state.wasWalking)
            state.elapsed = 0.f;
        state.wasWalking = walking;
        state.elapsed += std::max(0.f, deltaTime);

        const float framesPerSecond = walking ? walkFramesPerSecond : idleFramesPerSecond;
        const int frame = static_cast<int>(state.elapsed * framesPerSecond) %
            ogreLocomotionFrameCount;
        return { walking, frame, state.facingRow };
    }
}
