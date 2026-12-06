#include "registers/gbuffer_registers.slang"
#include "pass/gbuffer/vsout.slang"

#include "common/common_geom.slang"
#include "common/math/common_matr.slang"
#include "common/math/oct_encoding.slang"


void GBufferDebugVis(in uint instID, inout float4 albedo)
{
#ifdef ENV_DEBUG
    if (COMMON_DBG_IS_GEOM_LOD_VISUALIZATION_ENABLED) {
        const uint lodID = GBUFFER_DBG_CULL_INST_DATA[instID].lodID;
        albedo = float4(GEOM_LOD_VIS_COLORS[lodID], 1.f);
    }
#endif
}


struct GPU_GBufferPsOutput
{
    [[vk::location(0)]] float4 rt0;
    [[vk::location(1)]] float2 rt1;
    [[vk::location(2)]] float4 rt2;
    [[vk::location(3)]] float4 rt3;
};


[shader("fragment")]
GPU_GBufferPsOutput main(GPU_GBufferVsOutput input, bool isFrontFace : SV_IsFrontFace)
{
    GPU_GBufferPsOutput result = (GPU_GBufferPsOutput)0;

    input.data.lnorm       = normalize(input.data.lnorm);
    input.data.tangent.xyz = normalize(input.data.tangent.xyz);

    const GPU_GeomInst inst = COMMON_INST_BUFFER[input.flatData.instID];

    const float3x3 TBN = CalcTBN(input.data.tangent, input.data.lnorm);
    GPU_SampledGeomMaterial mtl = SampleGeomMaterial(COMMON_MATERIALS[inst.materialID], TBN, input.data.uv);

    if (GBUFFER_IS_DS_GEOM_PASS && !isFrontFace) {
        mtl.lnorm = -mtl.lnorm;
    }

    const float3 wnorm = normalize(mul(NormalMatrix(inst.matrWCS), mtl.lnorm));

    GBufferDebugVis(input.flatData.instID, mtl.albedo);

    result.rt0 = mtl.albedo;
    result.rt1 = EncodeOct(wnorm);
    result.rt2 = float4(mtl.metalness, mtl.roughness, mtl.ao, 0.f);
    result.rt3 = float4(mtl.emissive, 0.f);

    return result;
}