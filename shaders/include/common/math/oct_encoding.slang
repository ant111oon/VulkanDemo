#ifndef MATH_OCT_ENCODING_H
#define MATH_OCT_ENCODING_H

#include "constants.slang"


float2 SignNotZero(in float2 v)
{
    return float2(v.x >= 0.f ? 1.f : -1.f, v.y >= 0.f ? 1.f : -1.f);
}


float2 EncodeOct(in float3 v)
{
    float2 p = v.xy * rcp(abs(v.x) + abs(v.y) + abs(v.z));

    return (v.z <= 0.f) ? ((ONEF2 - abs(p.yx)) * SignNotZero(p)) : p;
}


float3 DecodeOct(in float2 e)
{
    float3 v = float3(e.xy, 1.f - abs(e.x) - abs(e.y));

    if (v.z < 0.f) {
        v.xy = (ONEF2 - abs(v.yx)) * SignNotZero(v.xy);
    }

    return normalize(v);
}

#endif