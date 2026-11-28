#ifndef COMMON_FUNCS_H
#define COMMON_FUNCS_H

#include "math/common.slang"


float3 GetScreenQuadVertNDC(in uint vertID)
{
#ifdef ENV_API_VULKAN
    static const float BOTTOM_SCREEN_NDC_Y = 1.f;
    static const float TOP_SCREEN_NDC_Y = -1.f;
#else
    static const float BOTTOM_SCREEN_NDC_Y = -1.f;
    static const float TOP_SCREEN_NDC_Y = 1.f;
#endif

    static const float2 QUAD_VERTS_XY[] =
    {
        float2(-1.f, BOTTOM_SCREEN_NDC_Y),
        float2(1.f,  TOP_SCREEN_NDC_Y),
        float2(-1.f, TOP_SCREEN_NDC_Y),

        float2(-1.f, BOTTOM_SCREEN_NDC_Y),
        float2(1.f,  BOTTOM_SCREEN_NDC_Y),
        float2(1.f,  TOP_SCREEN_NDC_Y)
    };

    return float3(QUAD_VERTS_XY[vertID], M3D_FAR_Z);
}


bool IsBackgroundDepth(in float depth)
{
    return IS_EQUAL(depth, M3D_FAR_Z);
}

#endif