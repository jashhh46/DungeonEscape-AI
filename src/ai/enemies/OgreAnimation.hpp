#pragma once

#include <SFML/System/Vector2.hpp>

#include <algorithm>
#include <array>
#include <cmath>

namespace ai
{
    inline constexpr float ogreFacingMovementThreshold = 0.1f;
    inline constexpr int ogreLocomotionFrameCount = 4;
    inline constexpr float ogreFrameCenter = 128.f;
    inline constexpr std::array<float, ogreLocomotionFrameCount> ogreIdleVisibleFootRows{
        243.f, 243.f, 247.f, 247.f
    };

    // Alpha bounds measured from the supplied Orc sheets. Walk and attack feet
    // end at row 243; two idle frames have four rows of extra transparent padding.
    inline float ogreVisibleFootRow(bool attackActive, bool walking, int frame)
    {
        if (!attackActive && !walking)
            return ogreIdleVisibleFootRows[static_cast<std::size_t>(frame) %
                ogreLocomotionFrameCount];
        return 243.f;
    }

    inline sf::Vector2f ogreSpritePositionForGround(sf::Vector2f ground,
        float scale, bool attackActive, bool walking, int frame)
    {
        const float visibleFootRow = ogreVisibleFootRow(attackActive, walking, frame);
        return { ground.x, ground.y - (visibleFootRow - ogreFrameCenter) * scale };
    }

    struct OgreFrameSample
    {
        sf::Vector2f ground{};
        sf::Vector2f sprite{};
        sf::Vector2f camera{};
    };

    struct OgreFrameMotion
    {
        sf::Vector2f groundDelta{};
        sf::Vector2f spriteDelta{};
        sf::Vector2f cameraDelta{};
        sf::Vector2f screenDelta{};
    };

    inline OgreFrameMotion measureOgreFrameMotion(const OgreFrameSample& previous,
        const OgreFrameSample& current)
    {
        const sf::Vector2f groundDelta = current.ground - previous.ground;
        const sf::Vector2f spriteDelta = current.sprite - previous.sprite;
        const sf::Vector2f cameraDelta = current.camera - previous.camera;
        return { groundDelta, spriteDelta, cameraDelta,
            spriteDelta - cameraDelta };
    }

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
        // Idle columns 0/1 are identical; columns 2/3 repeat them four pixels
        // lower in the cell, so cycling the whole row creates a false vertical bob.
        const int frame = walking ? static_cast<int>(state.elapsed * framesPerSecond) %
            ogreLocomotionFrameCount : 0;
        return { walking, frame, state.facingRow };
    }
}
