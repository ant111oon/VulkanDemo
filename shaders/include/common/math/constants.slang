#ifndef MATH_CONSTANTS_H
#define MATH_CONSTANTS_H


static const float M3D_EPS     = 0.000001f;
static const float M3D_PI      = 3.14159265359f;
static const float M3D_2_PI    = 2.0f * M3D_PI;
static const float M3D_HALF_PI = 0.5f * M3D_PI;

static const float M3D_FLT_MAX = 3.40282347e+37F;
static const float M3D_FLT_MIN = 1.17549435e-37F;
static const float M3D_FLT_LOWEST = -M3D_FLT_MAX;

static const int M3D_INT8_MIN = -128;
static const int M3D_INT8_MAX = 127;
static const int M3D_INT16_MIN = -32768;
static const int M3D_INT16_MAX = 32767;
static const int M3D_INT32_MIN = -2147483648;
static const int M3D_INT32_MAX = 2147483647;

static const uint M3D_UINT8_MAX = 0xffu;
static const uint M3D_UINT16_MAX = 0xffffu;
static const uint M3D_UINT32_MAX = 0xffffffffu;


#define FLOAT2(x) float2(x, x)
#define FLOAT3(x) float3(x, x, x)
#define FLOAT4(x) float4(x, x, x, x)

#define UINT2(x) uint2(x, x)
#define UINT3(x) uint3(x, x, x)
#define UINT4(x) uint4(x, x, x, x)

#define INT2(x) int2(x, x)
#define INT3(x) int3(x, x, x)
#define INT4(x) int4(x, x, x, x)

static const float2 ZEROF2 = FLOAT2(0.f);
static const float3 ZEROF3 = FLOAT3(0.f);
static const float4 ZEROF4 = FLOAT4(0.f);
static const float2 EPSF2  = FLOAT2(M3D_EPS);
static const float3 EPSF3  = FLOAT3(M3D_EPS);
static const float4 EPSF4  = FLOAT4(M3D_EPS);
static const float2 ONEF2  = FLOAT2(1.f);
static const float3 ONEF3  = FLOAT3(1.f);
static const float4 ONEF4  = FLOAT4(1.f);

static const uint2 ZEROU2 = UINT2(0u);
static const uint3 ZEROU3 = UINT3(0u);
static const uint4 ZEROU4 = UINT4(0u);
static const uint2 ONEU2  = UINT2(1u);
static const uint3 ONEU3  = UINT3(1u);
static const uint4 ONEU4  = UINT4(1u);

static const int2 ZEROI2 = INT2(0);
static const int3 ZEROI3 = INT3(0);
static const int4 ZEROI4 = INT4(0);
static const int2 ONEI2 = INT2(1);
static const int3 ONEI3 = INT3(1);
static const int4 ONEI4 = INT4(1);

static const float3 M3D_AXIS_X = float3(1.f, 0.f, 0.f);
static const float3 M3D_AXIS_Y = float3(0.f, 1.f, 0.f);
static const float3 M3D_AXIS_Z = float3(0.f, 0.f, 1.f);

static const float3x3 M3D_IDENTITY_3X3 = float3x3(
    1.f, 0.f, 0.f,
    0.f, 1.f, 0.f,
    0.f, 0.f, 1.f
);

static const float4x4 M3D_IDENTITY_4X4 = float4x4(
    1.f, 0.f, 0.f, 0.f,
    0.f, 1.f, 0.f, 0.f,
    0.f, 0.f, 1.f, 0.f,
    0.f, 0.f, 0.f, 1.f
);

static const float3x4 M3D_IDENTITY_3X4 = float3x4(
    1.f, 0.f, 0.f, 0.f,
    0.f, 1.f, 0.f, 0.f,
    0.f, 0.f, 1.f, 0.f,
);

static const float4x3 M3D_IDENTITY_4X3 = float4x3(
    1.f, 0.f, 0.f,
    0.f, 1.f, 0.f,
    0.f, 0.f, 1.f,
    0.f, 0.f, 0.f
);


static const uint M3D_CUBEMAP_FACE_COUNT = 6;


#ifdef ENV_REVERSED_Z
    static const float M3D_NEAR_Z = 1.f;
    static const float M3D_FAR_Z = 0.f;
#else
    static const float M3D_NEAR_Z = 0.f;
    static const float M3D_FAR_Z = 1.f;
#endif


#endif