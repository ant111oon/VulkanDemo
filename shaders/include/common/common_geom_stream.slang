#ifndef COMMON_GEOM_STREAM_H
#define COMMON_GEOM_STREAM_H

#include "registers/common_registers.slang"


float3 GeomStreamLoadPosition(in uint vertID)
{
    ByteAddressBuffer stream = COMMON_GEOM_STREAMS[GPU_GeomStreamID::POSITION];

    const uint2 data = stream.Load<uint2>(vertID * GEOM_STREAM_POSITION_VERT_SIZE);

    return float3(
        unpackHalf2x16ToFloat(data[0]),
        unpackHalf2x16ToFloat(data[1])[0]
    );
}


float3 GeomStreamLoadNormal(in uint vertID)
{
    ByteAddressBuffer stream = COMMON_GEOM_STREAMS[GPU_GeomStreamID::NORMAL];

    const float3 normal = unpackSnorm4x8ToFloat(
        stream.Load<uint>(vertID * GEOM_STREAM_NORMAL_VERT_SIZE)
    ).xyz;

    return normalize(normal);
}


float2 GeomStreamLoadUV(in uint vertID)
{
    ByteAddressBuffer stream = COMMON_GEOM_STREAMS[GPU_GeomStreamID::UV];

    return unpackHalf2x16ToFloat(
        stream.Load<uint>(vertID * GEOM_STREAM_UV_VERT_SIZE)
    );
}


float4 GeomStreamLoadTangent(in uint vertID)
{
    ByteAddressBuffer stream = COMMON_GEOM_STREAMS[GPU_GeomStreamID::TANGENT];

    const float4 tangent = unpackSnorm4x8ToFloat(
        stream.Load<uint>(vertID * GEOM_STREAM_TANGENT_VERT_SIZE)
    );

    return float4(normalize(tangent.xyz), sign(tangent.w));
}


#endif