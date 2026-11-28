#include "registers/sdsm_registers.slang"

#include "common/common_funcs.slang"
#include "common/math/bits.slang"


uint GetSdsmSplit(in float viewZ)
{
    for (uint split = 0; split < CSM_SPLIT_COUNT; ++split) {
        const float2 zBounds = SDSM_SPLIT(split).zBounds;

        if (viewZ >= zBounds.x && viewZ < zBounds.y) {
            return split;
        }
    }

    return CSM_SPLIT_COUNT;
}


[shader("compute")]
[numthreads(SDSM_FILL_SPLIT_BOUNDS_CS_GROUP_SIZE_X, SDSM_FILL_SPLIT_BOUNDS_CS_GROUP_SIZE_X, 1)]
void main(SV_GROUP_THREAD_FLAT_ID(groupThreadID), SV_DISPATCH_THREAD_ID(dispatchThreadID))
{
    const uint2 pixCoord = dispatchThreadID.xy;

    const float depth = all(pixCoord < COMMON_SCREEN_SIZE) ? LOAD_TEX(SDSM_DEPTH, int3(pixCoord, 0)).r : M3D_FAR_Z;

    uint split = CSM_SPLIT_COUNT;
    float3 lightSpaceVPos = ZEROF3;

    if (!IsBackgroundDepth(depth)) {
        const float2 uv = PixelCoordToUV(pixCoord, COMMON_SCREEN_SIZE);
        const float3 wpos = WorldPosFromDepth(uv, depth, COMMON_MAIN_CAM_INV_VIEW_PROJ_MATRIX);

        const float3 vpos = mul(COMMON_MAIN_CAM_VIEW_MATRIX, float4(wpos, 1.f)).xyz;
        const float viewZ = -vpos.z;

        split = GetSdsmSplit(viewZ);

        if (split < CSM_SPLIT_COUNT) {
            lightSpaceVPos = mul(SDSM_SPLIT(split).camData.viewMatr, float4(wpos, 1.f)).xyz;
            lightSpaceVPos.z = -lightSpaceVPos.z;
        }
    }

    const uint3 posUint = FloatToSortableUint(lightSpaceVPos);

    // Lanes of one wave can fall into different splits: reduce each split over its own lanes only (the lanes
    // active inside the branch), then the first of those lanes issues that split's 6 global atomics.
    [unroll]
    for (uint s = 0; s < CSM_SPLIT_COUNT; ++s) {
        if (split == s) {
            const uint3 waveMin = WaveActiveMin(posUint);
            const uint3 waveMax = WaveActiveMax(posUint);

            if (WaveIsFirstLane()) {
                SDSM_SPLIT_BOUNDS(s).Update<true>(SortableUintToFloat(waveMin), SortableUintToFloat(waveMax));
            }
        }
    }
}