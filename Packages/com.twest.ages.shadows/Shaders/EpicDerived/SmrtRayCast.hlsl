// AGES: derived from Unreal Engine 5.9.0 source, release tag 5.9.0-release, commit 3eff67728f3af055923319b71972e86b39cc77bd
// Original: Engine/Shaders/Private/VirtualShadowMaps/VirtualShadowMapSMRTTemplate.ush
// Modified Code / Licensed Technology under the Unreal Engine EULA only
// (see LICENSE-UnrealEngine-EULA.md). Not covered by the AGES licence.
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// A "template" over the ray state type: define AGES_VSM_SMRT_RAY_STATE and
// implement AgesVsmSmrtSample AgesVsmSmrtFindSample(inout <type>, float time)
// before including. Included once per ray state type, so no include guard.

AgesVsmSmrtResult AgesVsmSmrtRayCast(inout AGES_VSM_SMRT_RAY_STATE rayState, int numSteps, float stepOffset)
{
    // A sentinel: depth history can be negative when crossing clipmap levels,
    // but only down to about -2.
    const float depthHistoryNotSet = -10000.0f;
    float depthHistory = depthHistoryNotSet;

    float depthHistoryTime = -1.0f;
    float depthSlope = 0.0f;

    const float timeScale = -1.0f / float(numSteps);
    const float timeBias = 1.0f + (1.0f - stepOffset) * timeScale;

    // Not read in the first iteration, so it is valid whenever it is used.
    float prevReferenceDepth = -1.0f;

    AgesVsmSmrtResult result;
    result.validHit = false;
    result.hitDepth = -1.0f;

    for (int i = 0; i <= numSteps; i++)
    {
        const float t = timeScale * float(i) + timeBias;
        const float sampleTime = (i == numSteps) ? 0.0f : t * t;

        const AgesVsmSmrtSample smrtSample = AgesVsmSmrtFindSample(rayState, sampleTime);
        const float referenceDepth = smrtSample.referenceDepth;

        if (smrtSample.resetExtrapolation)
            depthSlope = smrtSample.extrapolateSlope;

        if (smrtSample.valid)
        {
            const float sampleDepth = smrtSample.sampleDepth;
            if (depthHistory == depthHistoryNotSet)
            {
                // The first valid sample: a plain depth test.
                depthHistory = sampleDepth;
                depthHistoryTime = sampleTime;
                if (sampleDepth > referenceDepth)
                {
                    result.validHit = true;
                    result.hitDepth = sampleDepth;
                    return result;
                }
            }
            else
            {
                const float deltaReferenceDepth = referenceDepth - prevReferenceDepth;

                // A little slack, or numeric error shows as fireflies in full shadow.
                const float compareTolerance = abs(deltaReferenceDepth) * 1.05f;

                const bool behind = (sampleDepth - referenceDepth) > compareTolerance;
                float depthForComparison = sampleDepth;

                const float deltaHistoryTime = sampleTime - depthHistoryTime;

                if (behind)
                {
                    // Behind a surface: extrapolate it with its last slope.
                    depthForComparison = depthSlope * deltaHistoryTime + depthHistory;
                }
                else if (sampleDepth != depthHistory)
                {
                    const float slopeClamp = smrtSample.extrapolateSlope;
                    depthSlope = clamp((sampleDepth - depthHistory) / deltaHistoryTime, -slopeClamp, slopeClamp);
                    depthHistory = sampleDepth;
                    depthHistoryTime = sampleTime;
                }

                const float depthDiff = referenceDepth - depthForComparison;
                const float halfCompareTolerance = 0.5f * compareTolerance;
                if (abs(depthDiff + halfCompareTolerance) < halfCompareTolerance)
                {
                    result.validHit = true;
                    result.hitDepth = depthForComparison;
                    return result;
                }
            }

            prevReferenceDepth = referenceDepth;
        }
    }

    return result;
}
