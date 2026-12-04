#include "registers/common_registers.slang"
#include "registers/hzb_registers.slang"

#include "common/math/common.slang"


#if defined(ENV_REVERSED_Z)
    #define HZB_GET_FAREST_DEPTH(VAL0, ...) Min(VAL0, __VA_ARGS__)
#else
    #define HZB_GET_FAREST_DEPTH(VAL0, ...) Max(VAL0, __VA_ARGS__)
#endif


groupshared float GROUP_SHARED_DEPTH[HZB_BUILD_CS_GROUP_SIZE][HZB_BUILD_CS_GROUP_SIZE];


float ReduceSrcFootprint(in uint2 dstPixCoord, in uint2 srcSize, in uint2 dstSize)
{
    const uint2 srcBegin = (dstPixCoord * srcSize) / dstSize;
    const uint2 srcEnd   = min(((dstPixCoord + ONEU2) * srcSize + dstSize - ONEU2) / dstSize, srcSize);

    float depth = M3D_NEAR_Z;

    for (uint y = srcBegin.y; y < srcEnd.y; ++y) {
        for (uint x = srcBegin.x; x < srcEnd.x; ++x) {
            depth = HZB_GET_FAREST_DEPTH(depth, LOAD_TEX(HZB_SRC_MIP, int3(x, y, 0)).r);
        }
    }

    return depth;
}


[shader("compute")]
[numthreads(HZB_BUILD_CS_GROUP_SIZE, HZB_BUILD_CS_GROUP_SIZE, 1)]
void main(SV_GROUP_THREAD_ID(groupThreadID), SV_DISPATCH_THREAD_ID(dispatchThreadID))
{
    const uint2 srcSize = max(HZB_GEN_SRC_SIZE, ONEU2);
    const uint2 dstBaseMipSize = max(HZB_GEN_DST_BASE_MIP_SIZE, ONEU2);
    const uint dstMipCount = min(HZB_GEN_DST_MIP_COUNT, HZB_GEN_MAX_MIPS_PER_DISPATCH);

    const uint2 localCoord = groupThreadID.xy;
    const uint2 dstPixCoord = dispatchThreadID.xy;

    float depth = M3D_NEAR_Z;

    if (all(dstPixCoord < dstBaseMipSize)) {
        depth = ReduceSrcFootprint(dstPixCoord, srcSize, dstBaseMipSize);
        HZB_DST_MIP_UAVS[0][dstPixCoord] = depth;
    }

    GROUP_SHARED_DEPTH[localCoord.y][localCoord.x] = depth;

    GroupMemoryBarrierWithGroupSync();

    [ForceUnroll]
    for (uint level = 1; level < HZB_GEN_MAX_MIPS_PER_DISPATCH; ++level) {
        // dstMipCount is uniform, so all threads skip the remaining barriers together
        if (level >= dstMipCount) {
            break;
        }

        const uint step = 1u << level;
        const uint halfStep = step >> 1u;

        // Only a slot's owner writes it, so "depth" already holds GROUP_SHARED_DEPTH[localCoord.y][localCoord.x]
        if (all((localCoord & (step - 1u)) == 0)) {
            depth = HZB_GET_FAREST_DEPTH(depth, GROUP_SHARED_DEPTH[localCoord.y][localCoord.x + halfStep]);
            depth = HZB_GET_FAREST_DEPTH(depth, GROUP_SHARED_DEPTH[localCoord.y + halfStep][localCoord.x]);
            depth = HZB_GET_FAREST_DEPTH(depth, GROUP_SHARED_DEPTH[localCoord.y + halfStep][localCoord.x + halfStep]);

            GROUP_SHARED_DEPTH[localCoord.y][localCoord.x] = depth;

            const uint2 levelPixCoord = dstPixCoord >> level;

            if (all(levelPixCoord < max(dstBaseMipSize >> level, ONEU2))) {
                HZB_DST_MIP_UAVS[level][levelPixCoord] = depth;
            }
        }

        GroupMemoryBarrierWithGroupSync();
    }
}
