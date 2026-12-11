#include "core/platform/window/window.h"

#ifdef ENG_OS_WINDOWS
    #include "core/platform/native/win32/window/win32_window.h"
#else
    #error Unsupported OS type!
#endif

#ifdef ENG_ENABLE_DBG_DRAW
    #define ENG_DEBUG_DRAW_ENABLED
#endif


#include "core/platform/file/file.h"
#include "core/utils/timer.h"

#include "core/math/transform.h"
#include "core/math/random.h"

#include "render/core/vulkan/vk_instance.h"
#include "render/core/vulkan/vk_surface.h"
#include "render/core/vulkan/vk_phys_device.h"
#include "render/core/vulkan/vk_device.h"
#include "render/core/vulkan/vk_swapchain.h"
#include "render/core/vulkan/vk_fence.h"
#include "render/core/vulkan/vk_semaphore.h"
#include "render/core/vulkan/vk_cmd.h"
#include "render/core/vulkan/vk_buffer.h"
#include "render/core/vulkan/vk_texture.h"
#include "render/core/vulkan/vk_pso.h"
#include "render/core/vulkan/vk_descriptor.h"
#include "render/core/vulkan/vk_query.h"

#include "render/core/vulkan/vk_memory.h"

#include "core/utils/hash.h"

#include "core/engine/camera/camera.h"
#include "core/engine/profiler/profiler.h"

#include "render/debug/dbg_ui.h"

#define STB_IMAGE_IMPLEMENTATION
#include <stb_image.h>

#include <fastgltf/core.hpp>
#include <fastgltf/tools.hpp>
#include <fastgltf/glm_element_traits.hpp>

#include <meshoptimizer.h>


namespace gltf = fastgltf;
namespace fs   = std::filesystem;

using IndexType = uint32_t;
using float2 = glm::float2;
using float3 = glm::float3;
using float4 = glm::float4;
using uint   = glm::uint;
using uint2  = glm::uvec2;
using uint3  = glm::uvec3;
using uint4  = glm::uvec4;
using int2   = glm::ivec2;
using int3   = glm::ivec3;
using int4   = glm::ivec4;
using float4x4 = glm::float4x4;
using float3x4 = glm::float3x4;
using float4x3 = glm::float4x3;
using float3x3 = glm::float3x3;
using float2x2 = glm::float2x2;


enum GPU_SamplerID : uint32_t
{
    SMP_ID_LINEAR_CLAMP_TO_EDGE,
    SMP_ID_LINEAR_CLAMP_TO_BORDER,
    SMP_ID_LINEAR_REPEAT,
    SMP_ID_LINEAR_MIRROR_REPEAT,
    SMP_ID_LINEAR_MIRROR_CLAMP_TO_EDGE,

    SMP_ID_NEAREST_CLAMP_TO_EDGE,
    SMP_ID_NEAREST_CLAMP_TO_BORDER,
    SMP_ID_NEAREST_REPEAT,
    SMP_ID_NEAREST_MIRROR_REPEAT,
    SMP_ID_NEAREST_MIRROR_CLAMP_TO_EDGE,

    SMP_ID_ANISO_4X_LINEAR_CLAMP_TO_EDGE,
    SMP_ID_ANISO_4X_LINEAR_CLAMP_TO_BORDER,
    SMP_ID_ANISO_4X_LINEAR_REPEAT,
    SMP_ID_ANISO_4X_LINEAR_MIRROR_REPEAT,
    SMP_ID_ANISO_4X_LINEAR_MIRROR_CLAMP_TO_EDGE,

    SMP_ID_ANISO_4X_NEAREST_CLAMP_TO_EDGE,
    SMP_ID_ANISO_4X_NEAREST_CLAMP_TO_BORDER,
    SMP_ID_ANISO_4X_NEAREST_REPEAT,
    SMP_ID_ANISO_4X_NEAREST_MIRROR_REPEAT,
    SMP_ID_ANISO_4X_NEAREST_MIRROR_CLAMP_TO_EDGE,

    SMP_ID_ANISO_8X_LINEAR_CLAMP_TO_EDGE,
    SMP_ID_ANISO_8X_LINEAR_CLAMP_TO_BORDER,
    SMP_ID_ANISO_8X_LINEAR_REPEAT,
    SMP_ID_ANISO_8X_LINEAR_MIRROR_REPEAT,
    SMP_ID_ANISO_8X_LINEAR_MIRROR_CLAMP_TO_EDGE,

    SMP_ID_ANISO_8X_NEAREST_CLAMP_TO_EDGE,
    SMP_ID_ANISO_8X_NEAREST_CLAMP_TO_BORDER,
    SMP_ID_ANISO_8X_NEAREST_REPEAT,
    SMP_ID_ANISO_8X_NEAREST_MIRROR_REPEAT,
    SMP_ID_ANISO_8X_NEAREST_MIRROR_CLAMP_TO_EDGE,

    SMP_ID_COUNT
};


enum GPU_CmpSamplerID : uint32_t
{
    CMP_SMP_ID_LINEAR_CLAMP_TO_BORDER_LESS,
    CMP_SMP_ID_LINEAR_CLAMP_TO_BORDER_LESS_OR_EQUAL,

    CMP_SMP_ID_LINEAR_CLAMP_TO_BORDER_GREATER,
    CMP_SMP_ID_LINEAR_CLAMP_TO_BORDER_GREATER_OR_EQUAL,

    CMP_SMP_ID_COUNT
};


struct GPU_Plane
{
    float3 normal;
    float distance;
};
static_assert(offsetof(GPU_Plane, normal)   == 0);
static_assert(offsetof(GPU_Plane, distance) == 12);
static_assert(sizeof(GPU_Plane) == 16);


struct GPU_Frustum
{
    GPU_Plane planes[6];
};
static_assert(offsetof(GPU_Frustum, planes) == 0);
static_assert(sizeof(GPU_Frustum) == 96);


struct GPU_SBox
{
    float3 minXYZ;
    float3 maxXYZ;
};


enum GPU_GeomMatType : uint
{
    GEOM_MAT_TYPE_OPAQUE,
    GEOM_MAT_TYPE_OPAQUE_DS,
    GEOM_MAT_TYPE_AKILL,
    GEOM_MAT_TYPE_AKILL_DS,
    GEOM_MAT_TYPE_COUNT
};


#define GPU_GEOM_MAT_BITS_PER_TEX_ID 26u
#define GPU_GEOM_MAT_BITS_PER_SAMPLER 6u

struct GPU_GeomMatTex
{
    GPU_GeomMatTex()
    {
        ID = INVALID_TEX_ID;
        samplerID = DEFAULT_SMP_ID;
    }

    static constexpr uint INVALID_TEX_ID = (1u << GPU_GEOM_MAT_BITS_PER_TEX_ID) - 1u;
    static constexpr uint MAX_SMP_COUNT  = (1u << GPU_GEOM_MAT_BITS_PER_SAMPLER);
    static constexpr uint DEFAULT_SMP_ID = MAX_SMP_COUNT - 1;

    uint ID        : GPU_GEOM_MAT_BITS_PER_TEX_ID;
    uint samplerID : GPU_GEOM_MAT_BITS_PER_SAMPLER;
};
static_assert(sizeof(GPU_GeomMatTex) == sizeof(uint32_t));


struct GPU_GeomMaterial
{
    float4 albedoMult;

    float3 emissiveMult;
    float alphaRef;

    float normalScale;
    float metalnessScale;
    float roughnessScale;
    float aoCoef;

    GPU_GeomMatTex albedoTex;
    GPU_GeomMatTex normalTex;
    GPU_GeomMatTex metalRoughTex;
    GPU_GeomMatTex aoTex;
    GPU_GeomMatTex emissiveTex;
    
    GPU_GeomMatType type;

    uint2 padding;
};
static_assert(offsetof(GPU_GeomMaterial, albedoMult)     == 0);
static_assert(offsetof(GPU_GeomMaterial, emissiveMult)   == 16);
static_assert(offsetof(GPU_GeomMaterial, alphaRef)       == 28);
static_assert(offsetof(GPU_GeomMaterial, normalScale)    == 32);
static_assert(offsetof(GPU_GeomMaterial, metalnessScale) == 36);
static_assert(offsetof(GPU_GeomMaterial, roughnessScale) == 40);
static_assert(offsetof(GPU_GeomMaterial, aoCoef)         == 44);
static_assert(offsetof(GPU_GeomMaterial, albedoTex)      == 48);
static_assert(offsetof(GPU_GeomMaterial, normalTex)      == 52);
static_assert(offsetof(GPU_GeomMaterial, metalRoughTex)  == 56);
static_assert(offsetof(GPU_GeomMaterial, aoTex)          == 60);
static_assert(offsetof(GPU_GeomMaterial, emissiveTex)    == 64);
static_assert(offsetof(GPU_GeomMaterial, type)           == 68);
static_assert(offsetof(GPU_GeomMaterial, padding)        == 72);
static_assert(sizeof(GPU_GeomMaterial) == 80);


struct GPU_MeshLOD
{
    uint firstIndex;
    uint indexCount;
};
static_assert(offsetof(GPU_MeshLOD, firstIndex) == 0);
static_assert(offsetof(GPU_MeshLOD, indexCount) == 4);
static_assert(sizeof(GPU_MeshLOD) == 8);


struct GPU_Mesh
{
    void PackAABB_LCS(const float3& min, const float3& max)
    {
        aabbMinMaxLCS.x = glm::packHalf2x16(float2(min.x, min.y));
        aabbMinMaxLCS.y = glm::packHalf2x16(float2(min.z, max.x));
        aabbMinMaxLCS.z = glm::packHalf2x16(float2(max.y, max.z));
    }

    math::AABB GetAABB_LCS() const
    {
        return math::AABB(
            float3(glm::unpackHalf2x16(aabbMinMaxLCS.x), glm::unpackHalf2x16(aabbMinMaxLCS.y).x),
            float3(glm::unpackHalf2x16(aabbMinMaxLCS.y).y, glm::unpackHalf2x16(aabbMinMaxLCS.z))
        );
    }

    uint firstVertex;
    uint vertexCount;

    uint firstLOD; // Index of mesh LOD 0 inside LOD buffer
    uint lodCount;

    uint3 aabbMinMaxLCS; // x - MIN.xy, y - MIN.z and MAX.x, z - MAX.yz
    uint  padding;
};
static_assert(offsetof(GPU_Mesh, firstVertex)   == 0);
static_assert(offsetof(GPU_Mesh, vertexCount)   == 4);
static_assert(offsetof(GPU_Mesh, firstLOD)      == 8);
static_assert(offsetof(GPU_Mesh, lodCount)      == 12);
static_assert(offsetof(GPU_Mesh, aabbMinMaxLCS) == 16);
static_assert(offsetof(GPU_Mesh, padding)       == 28);
static_assert(sizeof(GPU_Mesh) == 32);


struct GPU_GeomInst
{
    math::AABB GetAABB_WCS() const { return math::AABB(aabbMinWCS, aabbMaxWCS); }
    
    void SetAABB_WCS(const math::AABB& aabb)
    {
        aabbMinWCS = aabb.min;
        aabbMaxWCS = aabb.max;
    }

    float3x4 matrWCS;

    float3 aabbMinWCS;
    uint meshID;

    float3 aabbMaxWCS;
    uint materialID;
};
static_assert(offsetof(GPU_GeomInst, matrWCS)    == 0);
static_assert(offsetof(GPU_GeomInst, aabbMinWCS) == 48);
static_assert(offsetof(GPU_GeomInst, meshID)     == 60);
static_assert(offsetof(GPU_GeomInst, aabbMaxWCS) == 64);
static_assert(offsetof(GPU_GeomInst, materialID) == 76);
static_assert(sizeof(GPU_GeomInst) == 80);


struct GPU_CmdDrawIndexedIndirect
{
    // NOTE: Don't change order of this variables!!!
    uint indexCount;
    uint instanceCount;
    uint firstIndex;
    int  vertexOffset;
    uint firstInstance;
};
static_assert(offsetof(GPU_CmdDrawIndexedIndirect, indexCount)    == offsetof(VkDrawIndexedIndirectCommand, indexCount));
static_assert(offsetof(GPU_CmdDrawIndexedIndirect, instanceCount) == offsetof(VkDrawIndexedIndirectCommand, instanceCount));
static_assert(offsetof(GPU_CmdDrawIndexedIndirect, firstIndex)    == offsetof(VkDrawIndexedIndirectCommand, firstIndex));
static_assert(offsetof(GPU_CmdDrawIndexedIndirect, vertexOffset)  == offsetof(VkDrawIndexedIndirectCommand, vertexOffset));
static_assert(offsetof(GPU_CmdDrawIndexedIndirect, firstInstance) == offsetof(VkDrawIndexedIndirectCommand, firstInstance));
static_assert(sizeof(GPU_CmdDrawIndexedIndirect) == sizeof(VkDrawIndexedIndirectCommand));


struct GPU_CmdDispatchIndirect
{
    // NOTE: Don't change order of this variables!!!
    uint groupSizeX;
    uint groupSizeY;
    uint groupSizeZ;
};
static_assert(offsetof(GPU_CmdDispatchIndirect, groupSizeX) == offsetof(VkDispatchIndirectCommand, x));
static_assert(offsetof(GPU_CmdDispatchIndirect, groupSizeY) == offsetof(VkDispatchIndirectCommand, y));
static_assert(offsetof(GPU_CmdDispatchIndirect, groupSizeZ) == offsetof(VkDispatchIndirectCommand, z));
static_assert(sizeof(GPU_CmdDispatchIndirect) == sizeof(VkDispatchIndirectCommand));


enum GPU_GeomStreamID
{
    COMMON_GEOM_STREAM_POSITION,
    COMMON_GEOM_STREAM_NORMAL,
    COMMON_GEOM_STREAM_UV,
    COMMON_GEOM_STREAM_TANGENT,
    COMMON_GEOM_STREAM_COUNT
};

static constexpr uint32_t GEOM_STREAM_POSITION_VERT_SIZE = 8; // half3 + 16 bit padding
static constexpr uint32_t GEOM_STREAM_NORMAL_VERT_SIZE   = 4; // snorm4x8, w unused
static constexpr uint32_t GEOM_STREAM_UV_VERT_SIZE       = 4; // half2
static constexpr uint32_t GEOM_STREAM_TANGENT_VERT_SIZE  = 4; // snorm4x8, w is the bitangent sign


enum GPU_DbgRTViewType : uint32_t
{
    DBG_RT_VIEW_TYPE_NONE,
    DBG_RT_VIEW_TYPE_COMMON_DEPTH,
    DBG_RT_VIEW_TYPE_COMMON_HZB,
    DBG_RT_VIEW_TYPE_GBUFFER_ALBEDO,
    DBG_RT_VIEW_TYPE_GBUFFER_NORMAL,
    DBG_RT_VIEW_TYPE_GBUFFER_ROUGHNESS,
    DBG_RT_VIEW_TYPE_GBUFFER_METALNESS,
    DBG_RT_VIEW_TYPE_GBUFFER_AO,
    DBG_RT_VIEW_TYPE_GBUFFER_EMISSIVE,
    DBG_RT_VIEW_TYPE_IRRADIANCE_MAP,
    DBG_RT_VIEW_TYPE_PREFILTERED_ENV_MAP,
    DBG_RT_VIEW_TYPE_BRDF_LUT,
    DBG_RT_VIEW_TYPE_SKYBOX,
    DBG_RT_VIEW_TYPE_CSM_DEPTH,
    DBG_RT_VIEW_TYPE_CSM_HZB,

    DBG_RT_VIEW_TYPE_COUNT
};


enum GPU_TonemapPreset : uint32_t
{
    DBG_TONEMAP_PRESET_ACES,
    DBG_TONEMAP_PRESET_REINHARD,
    DBG_TONEMAP_PRESET_PARTIAL_UNCHARTED_2,
    DBG_TONEMAP_PRESET_UNCHARTED_2,

    DBG_TONEMAP_PRESET_COUNT
};


struct GPU_SunData
{
    float3 direction;
    uint colorU32;

    uint3 padding;
    float distance;
};
static_assert(offsetof(GPU_SunData, direction) == 0);
static_assert(offsetof(GPU_SunData, colorU32)  == 12);
static_assert(offsetof(GPU_SunData, padding)   == 16);
static_assert(offsetof(GPU_SunData, distance)  == 28);
static_assert(sizeof(GPU_SunData) == 32);


struct GPU_CommonCameraData
{
    GPU_Frustum frustum;

    float4x4 viewMatr;
    float4x4 viewMatrPrev;

    float4x4 projMatr;
    float4x4 projMatrPrev;

    float4x4 viewProjMatr;
    float4x4 viewProjMatrPrev;

    float4x4 invViewMatr;
    float4x4 invViewMatrPrev;

    float4x4 invProjMatr;
    float4x4 invProjMatrPrev;

    float4x4 invViewProjMatr;
    float4x4 invViewProjMatrPrev;

    float3 wPos;
    float zNear;
    
    float3 viewDir;
    float zFar;

    float3 upDir;
    uint padding;
};
static_assert(offsetof(GPU_CommonCameraData, frustum)             == 0);
static_assert(offsetof(GPU_CommonCameraData, viewMatr)            == 96);
static_assert(offsetof(GPU_CommonCameraData, viewMatrPrev)        == 160);
static_assert(offsetof(GPU_CommonCameraData, projMatr)            == 224);
static_assert(offsetof(GPU_CommonCameraData, projMatrPrev)        == 288);
static_assert(offsetof(GPU_CommonCameraData, viewProjMatr)        == 352);
static_assert(offsetof(GPU_CommonCameraData, viewProjMatrPrev)    == 416);
static_assert(offsetof(GPU_CommonCameraData, invViewMatr)         == 480);
static_assert(offsetof(GPU_CommonCameraData, invViewMatrPrev)     == 544);
static_assert(offsetof(GPU_CommonCameraData, invProjMatr)         == 608);
static_assert(offsetof(GPU_CommonCameraData, invProjMatrPrev)     == 672);
static_assert(offsetof(GPU_CommonCameraData, invViewProjMatr)     == 736);
static_assert(offsetof(GPU_CommonCameraData, invViewProjMatrPrev) == 800);
static_assert(offsetof(GPU_CommonCameraData, wPos)                == 864);
static_assert(offsetof(GPU_CommonCameraData, zNear)               == 876);
static_assert(offsetof(GPU_CommonCameraData, viewDir)             == 880);
static_assert(offsetof(GPU_CommonCameraData, zFar)                == 892);
static_assert(offsetof(GPU_CommonCameraData, upDir)               == 896);
static_assert(offsetof(GPU_CommonCameraData, padding)             == 908);
static_assert(sizeof(GPU_CommonCameraData) == 912);


struct GPU_CommonCBData
{
    GPU_SunData sunData;

    uint2 screenSize;
    GPU_TonemapPreset tonemapPreset;
    uint padding;
};
static_assert(offsetof(GPU_CommonCBData, sunData)       == 0);
static_assert(offsetof(GPU_CommonCBData, screenSize)    == 32);
static_assert(offsetof(GPU_CommonCBData, tonemapPreset) == 40);
static_assert(offsetof(GPU_CommonCBData, padding)       == 44);
static_assert(sizeof(GPU_CommonCBData) == 48);


struct GPU_CommonDbgCBData
{
    GPU_DbgRTViewType rtViewType;
    int forcedGeomLOD;
    
    uint csmVisualizationEnabled : 1;
    uint geomLodVisualizationEnabled : 1;
    uint bitPadding : 30;

    uint padding;
};
static_assert(offsetof(GPU_CommonDbgCBData, rtViewType)    == 0);
static_assert(offsetof(GPU_CommonDbgCBData, forcedGeomLOD) == 4);
static_assert(offsetof(GPU_CommonDbgCBData, padding)       == 12);
static_assert(sizeof(GPU_CommonDbgCBData) == 16);


static constexpr uint CSM_SPLIT_COUNT = 3;


struct GPU_CsmSplitData
{
    GPU_CommonCameraData camData;

    float2 zBounds;
    uint2  rtSize;

    float2 worldUnitsPerPixel;
    uint2  padding;
};
static_assert(offsetof(GPU_CsmSplitData, camData)            == 0);
static_assert(offsetof(GPU_CsmSplitData, zBounds)            == 912);
static_assert(offsetof(GPU_CsmSplitData, rtSize)             == 920);
static_assert(offsetof(GPU_CsmSplitData, worldUnitsPerPixel) == 928);
static_assert(offsetof(GPU_CsmSplitData, padding)            == 936);
static_assert(sizeof(GPU_CsmSplitData) == 944);


enum GPU_PCFType : uint32_t
{
    PCF_TYPE_NONE,
    PCF_TYPE_GRID,
    PCF_TYPE_POISSON_DISK,
    PCF_TYPE_VOGEL_DISK,

    PCF_TYPE_COUNT
};


struct GPU_ShadowFilterData
{
    GPU_PCFType pcfType;
    float radius;         // grid half size if pcfType - GRID
                        // disk radius if pcfType - POISSON_DISK or VOGEL_DISK
    uint samplesCount;

    uint randRotationEnabled : 1;
    uint bitPadding : 31;
};
static_assert(offsetof(GPU_ShadowFilterData, pcfType)      == 0);
static_assert(offsetof(GPU_ShadowFilterData, radius)       == 4);
static_assert(offsetof(GPU_ShadowFilterData, samplesCount) == 8);
static_assert(sizeof(GPU_ShadowFilterData) == 16);


struct GPU_PcssData
{
    float penumbraGrowth;
    float maxPenumbraRadius;
    float maxSearchRadius;
    float minPenumbraRadiusInTexels;

    uint2 padding;
    uint searchSamplesCount;

    uint enabled : 1;
    uint bitPadding : 31;
};
static_assert(offsetof(GPU_PcssData, penumbraGrowth)            == 0);
static_assert(offsetof(GPU_PcssData, maxPenumbraRadius)         == 4);
static_assert(offsetof(GPU_PcssData, maxSearchRadius)           == 8);
static_assert(offsetof(GPU_PcssData, minPenumbraRadiusInTexels) == 12);
static_assert(offsetof(GPU_PcssData, padding)                   == 16);
static_assert(offsetof(GPU_PcssData, searchSamplesCount)        == 24);
static_assert(sizeof(GPU_PcssData) == 32);


struct GPU_CommonCsmData
{
    GPU_PcssData pcssData;
    GPU_ShadowFilterData filterData;

    float blendThresholdCoef;
    float constantBiasTexels;
    float slopeBiasTexels;

    uint enabled : 1;
    uint splitBlendEnabled : 1;
    uint bitPadding : 30;
};
static_assert(offsetof(GPU_CommonCsmData, pcssData)           == 0);
static_assert(offsetof(GPU_CommonCsmData, filterData)         == 32);
static_assert(offsetof(GPU_CommonCsmData, blendThresholdCoef) == 48);
static_assert(offsetof(GPU_CommonCsmData, constantBiasTexels) == 52);
static_assert(offsetof(GPU_CommonCsmData, slopeBiasTexels)    == 56);
static_assert(sizeof(GPU_CommonCsmData) == 64);


struct GPU_CommonLightingData
{
    GPU_CommonCsmData csm;

    uint3 padding;

    uint IBLEnabled : 1;
    uint bitPadding : 31;
};
static_assert(offsetof(GPU_CommonLightingData, csm)     == 0);
static_assert(offsetof(GPU_CommonLightingData, padding) == 64);
static_assert(sizeof(GPU_CommonLightingData) == 80);


struct GPU_DbgLineData
{
    uint color;
};
static_assert(offsetof(GPU_DbgLineData, color) == 0);
static_assert(sizeof(GPU_DbgLineData) == 4);


struct GPU_SdsmSplitViewBounds
{
    uint3 minXYZUint;
    uint3 maxXYZUint;
};
static_assert(offsetof(GPU_SdsmSplitViewBounds, minXYZUint) == 0);
static_assert(offsetof(GPU_SdsmSplitViewBounds, maxXYZUint) == 12);
static_assert(sizeof(GPU_SdsmSplitViewBounds) == 24);


struct GPU_DbgTriangleData
{
    uint color;
};
static_assert(offsetof(GPU_DbgTriangleData, color) == 0);
static_assert(sizeof(GPU_DbgTriangleData) == 4);


struct GPU_GeomSortKey
{
    static constexpr uint GEOM_SORT_MAT_ID_OFFSET = 0;
    static constexpr uint GEOM_SORT_MAT_ID_BITS = 11;

    static constexpr uint GEOM_SORT_LOD_OFFSET = 11;
    static constexpr uint GEOM_SORT_LOD_BITS = 3;

    static constexpr uint GEOM_SORT_MESH_OFFSET = 14;
    static constexpr uint GEOM_SORT_MESH_BITS = 16;

    static constexpr uint GEOM_SORT_MAT_TYPE_OFFSET = 30;
    static constexpr uint GEOM_SORT_MAT_TYPE_BITS = 2;

    static constexpr uint GEOM_SORT_KEY_TOTAL_BITS = 64;

    uint2 key;
};
static_assert(offsetof(GPU_GeomSortKey, key) == 0);
static_assert(sizeof(GPU_GeomSortKey) == 8);


struct GPU_DbgCullInstData
{
    uint meshID : 16;
    uint lodID : 3;
    uint matType : 2;
    uint padding : 11;
};
static_assert(sizeof(GPU_DbgCullInstData) == 4);


struct GPU_GeomCullPushConst
{
    static constexpr uint32_t HZB_SIZE_X_MIP_0_BITS_COUNT = 12;
    static constexpr uint32_t HZB_SIZE_Y_MIP_0_BITS_COUNT = 12;
    static constexpr uint32_t HZB_MIPS_BITS_COUNT = 4;

    float coverageThreshold;

    uint hzbSizeXMip0 : 12;
    uint hzbSizeYMip0 : 12;
    uint hzbMipsCount : 4;
    
    uint frustumCullingEnabled : 1;
    uint hzbCullingEnabled : 1;
    uint coverageCullingEnabled : 1;

    uint padding : 1;
};
static_assert(offsetof(GPU_GeomCullPushConst, coverageThreshold) == 0);
static_assert(sizeof(GPU_GeomCullPushConst) <= 256);
static_assert(sizeof(GPU_GeomCullPushConst) == 8);


struct GPU_GeomSortPushConst
{
    uint bitOffset;
    uint groupCount;
};
static_assert(offsetof(GPU_GeomSortPushConst, bitOffset)  == 0);
static_assert(offsetof(GPU_GeomSortPushConst, groupCount) == 4);
static_assert(sizeof(GPU_GeomSortPushConst) == 8);


struct GPU_GeomBatchPushConst
{
    uint cmdWriteOffsets[GEOM_MAT_TYPE_COUNT];
};
static_assert(offsetof(GPU_GeomBatchPushConst, cmdWriteOffsets) == 0);
static_assert(sizeof(GPU_GeomBatchPushConst) == 4 * GEOM_MAT_TYPE_COUNT);


struct GPU_DepthPushConst
{
    GPU_GeomMatType pass;
};
static_assert(offsetof(GPU_DepthPushConst, pass) == 0);
static_assert(sizeof(GPU_DepthPushConst) == 4);


struct GPU_HzbGenPushConst
{
    uint2 srcSize;
    uint2 dstBaseMipSize;

    uint dstMipCount;
};
static_assert(offsetof(GPU_HzbGenPushConst, srcSize)        == 0);
static_assert(offsetof(GPU_HzbGenPushConst, dstBaseMipSize) == 8);
static_assert(offsetof(GPU_HzbGenPushConst, dstMipCount)    == 16);
static_assert(sizeof(GPU_HzbGenPushConst) == 20);


struct GPU_DepthReductionPushConst
{
    uint2 srcTexSize;
    uint  srcBufSize;

    float zNear;
    float zFar;

    uint useTexSrc : 1;
    uint padding : 31;
};
static_assert(offsetof(GPU_DepthReductionPushConst, srcTexSize) == 0);
static_assert(offsetof(GPU_DepthReductionPushConst, srcBufSize) == 8);
static_assert(offsetof(GPU_DepthReductionPushConst, zNear)      == 12);
static_assert(offsetof(GPU_DepthReductionPushConst, zFar)       == 16);
static_assert(sizeof(GPU_DepthReductionPushConst) == 24);


enum GPU_SdsmPass
{
    SDSM_PASS_PREPARE_SPLITS,
    SDSM_PASS_BUILD_VIEW_BOUNDS,
    SDSM_PASS_FILL_SPLITS_PROJ_DATA,
};

struct GPU_SdsmPushConst
{
    GPU_SdsmPass pass;
    float splitZExtension; // 100
    float splitXYExtensionCoef; // 0.15
    alignas(8) uint2 splitRTSize[CSM_SPLIT_COUNT];
};
static_assert(offsetof(GPU_SdsmPushConst, pass)                 == 0);
static_assert(offsetof(GPU_SdsmPushConst, splitZExtension)      == 4);
static_assert(offsetof(GPU_SdsmPushConst, splitXYExtensionCoef) == 8);
static_assert(offsetof(GPU_SdsmPushConst, splitRTSize)          == 16);
static_assert(sizeof(GPU_SdsmPushConst) == 40);


struct GPU_GBufferPushConst
{
    GPU_GeomMatType pass;
};
static_assert(offsetof(GPU_GBufferPushConst, pass) == 0);
static_assert(sizeof(GPU_GBufferPushConst) == 4);


struct GPU_PrefixSumPushConst
{
    uint maxElemCount;
};
static_assert(offsetof(GPU_PrefixSumPushConst, maxElemCount) == 0);
static_assert(sizeof(GPU_PrefixSumPushConst) == 4);


struct GPU_IrradianceMapPushConst
{
    uint2 envMapFaceSize;
};
static_assert(offsetof(GPU_IrradianceMapPushConst, envMapFaceSize) == 0);
static_assert(sizeof(GPU_IrradianceMapPushConst) == 8);


struct GPU_PrefilteredEnvMapPushConst
{
    uint2 envMapFaceSize;
    uint  mip;
};
static_assert(offsetof(GPU_PrefilteredEnvMapPushConst, envMapFaceSize) == 0);
static_assert(offsetof(GPU_PrefilteredEnvMapPushConst, mip)            == 8);
static_assert(sizeof(GPU_PrefilteredEnvMapPushConst) == 12);


struct GPU_DbgPrimPushConst
{
    uint linePass : 1;
    uint padding : 31;
};
static_assert(sizeof(GPU_DbgPrimPushConst) == 4);


struct GPU_DbgRTViewPushConst
{
    uint  mip;
    uint  face;
    uint  csmSplitIdx;
    float depthZNear;
    float depthZFar;
};
static_assert(offsetof(GPU_DbgRTViewPushConst, mip)         == 0);
static_assert(offsetof(GPU_DbgRTViewPushConst, face)        == 4);
static_assert(offsetof(GPU_DbgRTViewPushConst, csmSplitIdx) == 8);
static_assert(offsetof(GPU_DbgRTViewPushConst, depthZNear)  == 12);
static_assert(offsetof(GPU_DbgRTViewPushConst, depthZFar)   == 16);
static_assert(sizeof(GPU_DbgRTViewPushConst) == 20);


static constexpr const char* DBG_RT_OUTPUT_NAMES[] = {
    "NONE",
    "COMMON DEPTH",
    "COMMON HZB",
    "GBUFFER ALBEDO",
    "GBUFFER NORMAL",
    "GBUFFER ROUGHNESS",
    "GBUFFER METALNESS",
    "GBUFFER AO",
    "GBUFFER EMISSIVE",
    "IRRADIANCE MAP",
    "PREFILTERED ENV MAP",
    "BRDF LUT",
    "SKYBOX",
    "CSM DEPTH",
    "CSM HZB",
};

static_assert(DBG_RT_VIEW_TYPE_COUNT == _countof(DBG_RT_OUTPUT_NAMES));


static constexpr const char* DBG_GEOM_MAT_TYPE_NAMES[] =
{
    "OPAQUE",
    "OPAQUE(2_SIDED)",
    "AKILL",
    "AKILL(2_SIDED)",
};

static_assert(GEOM_MAT_TYPE_COUNT == _countof(DBG_GEOM_MAT_TYPE_NAMES));


static constexpr const char* DBG_TONEMAPPING_NAMES[] = {
    "ACES",
    "REINHARD",
    "PARTIAL UNCHARTED 2",
    "UNCHARTED 2",
};

static_assert(DBG_TONEMAP_PRESET_COUNT == _countof(DBG_TONEMAPPING_NAMES));


static constexpr const char* DBG_CSM_PCF_NAMES[] = {
    "NONE",
    "GRID",
    "POISSON DISK",
    "VOGEL DISK",
};

static_assert(PCF_TYPE_COUNT == _countof(DBG_CSM_PCF_NAMES));


static constexpr const char* COMMON_GEOM_STREAM_DBG_NAMES[] = {
    "POSITION",
    "NORMAL",
    "UV",
    "TANGENT",
};

static_assert(COMMON_GEOM_STREAM_COUNT == _countof(COMMON_GEOM_STREAM_DBG_NAMES));


static constexpr const char* COMMON_SAMPLERS_DBG_NAMES[] = {
    "LINEAR_CLAMP_TO_EDGE",
    "LINEAR_CLAMP_TO_BORDER",
    "LINEAR_REPEAT",
    "LINEAR_MIRROR_REPEAT",
    "LINEAR_MIRROR_CLAMP_TO_EDGE",

    "NEAREST_CLAMP_TO_EDGE",
    "NEAREST_CLAMP_TO_BORDER",
    "NEAREST_REPEAT",
    "NEAREST_MIRROR_REPEAT",
    "NEAREST_MIRROR_CLAMP_TO_EDGE",

    "ANISO_4X_LINEAR_CLAMP_TO_EDGE",
    "ANISO_4X_LINEAR_CLAMP_TO_BORDER",
    "ANISO_4X_LINEAR_REPEAT",
    "ANISO_4X_LINEAR_MIRROR_REPEAT",
    "ANISO_4X_LINEAR_MIRROR_CLAMP_TO_EDGE",

    "ANISO_4X_NEAREST_CLAMP_TO_EDGE",
    "ANISO_4X_NEAREST_CLAMP_TO_BORDER",
    "ANISO_4X_NEAREST_REPEAT",
    "ANISO_4X_NEAREST_MIRROR_REPEAT",
    "ANISO_4X_NEAREST_MIRROR_CLAMP_TO_EDGE",

    "ANISO_8X_LINEAR_CLAMP_TO_EDGE",
    "ANISO_8X_LINEAR_CLAMP_TO_BORDER",
    "ANISO_8X_LINEAR_REPEAT",
    "ANISO_8X_LINEAR_MIRROR_REPEAT",
    "ANISO_8X_LINEAR_MIRROR_CLAMP_TO_EDGE",

    "ANISO_8X_NEAREST_CLAMP_TO_EDGE",
    "ANISO_8X_NEAREST_CLAMP_TO_BORDER",
    "ANISO_8X_NEAREST_REPEAT",
    "ANISO_8X_NEAREST_MIRROR_REPEAT",
    "ANISO_8X_NEAREST_MIRROR_CLAMP_TO_EDGE",
};

static_assert(SMP_ID_COUNT == _countof(COMMON_SAMPLERS_DBG_NAMES));


static constexpr const char* COMMON_CMP_SAMPLERS_DBG_NAMES[] = {
    "LINEAR_CLAMP_TO_BORDER_LESS",
    "LINEAR_CLAMP_TO_BORDER_LESS_OR_EQUAL",

    "LINEAR_CLAMP_TO_BORDER_GREATER",
    "LINEAR_CLAMP_TO_BORDER_GREATER_OR_EQUAL",
};

static_assert(CMP_SMP_ID_COUNT == _countof(COMMON_CMP_SAMPLERS_DBG_NAMES));


enum DescSetLayoutID : uint32_t
{
    DESC_SET_LAYOUT_ID_COMMON,

    DESC_SET_LAYOUT_ID_GEOM_CULLING,
    DESC_SET_LAYOUT_ID_GEOM_SORTING,
    DESC_SET_LAYOUT_ID_GEOM_BATCHING,    
    
    DESC_SET_LAYOUT_ID_DEPTH,
    
    DESC_SET_LAYOUT_ID_HZB_GEN,
    
    DESC_SET_LAYOUT_ID_GBUFFER,
    
    DESC_SET_LAYOUT_ID_DEFERRED_LIGHTING,
    
    DESC_SET_LAYOUT_ID_SKYBOX,
    
    DESC_SET_LAYOUT_ID_POST_PROCESSING,
    
    DESC_SET_LAYOUT_ID_BACKBUFFER,
    
    DESC_SET_LAYOUT_ID_PREFIX_SUM,

    DESC_SET_LAYOUT_ID_DEPTH_REDUCTION,

    DESC_SET_LAYOUT_ID_SDSM,

    DESC_SET_LAYOUT_ID_IRRADIANCE_MAP_GEN,
    DESC_SET_LAYOUT_ID_BRDF_LUT_GEN,
    DESC_SET_LAYOUT_ID_PREFILT_ENV_MAP_GEN,

#ifdef ENG_DEBUG_DRAW_ENABLED
    DESC_SET_LAYOUT_ID_DBG_DRAW_PRIMITIVES,
    DESC_SET_LAYOUT_ID_DBG_RT_VIEW,
#endif

    DESC_SET_LAYOUT_ID_COUNT,
};


static constexpr const char* DESC_SET_LAYOUT_DBG_NAME[] = {
    "COMMON",

    "GEOM_CULLING",
    "GEOM_SORTING",
    "GEOM_BATCHING",
    
    "DEPTH",
    
    "HZB_GEN",
    
    "GBUFFER",
    
    "DEFERRED_LIGHTING",
    
    "SKYBOX",
    
    "POST_PROCESSING",
    
    "BACKBUFFER",
    
    "PREFIX_SUM",

    "DEPTH_REDUCTION",
    
    "SDSM",

    "IRRADIANCE_MAP_GEN",
    "BRDF_LUT_GEN",
    "PREFILT_ENV_MAP_GEN",

#ifdef ENG_DEBUG_DRAW_ENABLED
    "DBG_DRAW_PRIMITIVES",
    "DBG_RT_VIEW",
#endif
};

static_assert(DESC_SET_LAYOUT_ID_COUNT == _countof(DESC_SET_LAYOUT_DBG_NAME));


enum PassID : uint32_t
{
    PASS_ID_GEOM_CULL,

    PASS_ID_GEOM_SORT_HISTOGRAM,
    PASS_ID_GEOM_SORT_PREFIX,
    PASS_ID_GEOM_SORT_SCATTER,

    PASS_ID_GEOM_BATCH_MARK_STARTS,
    PASS_ID_GEOM_BATCH_SCATTER_STARTS,
    PASS_ID_GEOM_BATCH_GENERATE_CMDS,
    
    PASS_ID_DEPTH,
    
    PASS_ID_HZB_GEN,
    
    PASS_ID_GBUFFER,
    
    PASS_ID_DEFERRED_LIGHTING,
    
    PASS_ID_SKYBOX,
    
    PASS_ID_POST_PROCESSING,
    
    PASS_ID_BACKBUFFER,
    
    PASS_ID_PREFIX_SUM_SCAN_BLOCKS,
    PASS_ID_PREFIX_SUM_ADD_OFFSETS,
    
    PASS_ID_DEPTH_REDUCTION,

    PASS_ID_SDSM_FILL_SPLIT_DATA,
    PASS_ID_SDSM_BUILD_SPLIT_VIEW_BOUNDS,

    PASS_ID_IRRADIANCE_MAP_GEN,
    PASS_ID_BRDF_LUT_GEN,
    PASS_ID_PREFILT_ENV_MAP_GEN,

#ifdef ENG_DEBUG_DRAW_ENABLED
    PASS_ID_DBG_DRAW_PRIMITIVES,
    PASS_ID_DBG_RT_VIEW,
#endif

    PASS_ID_COUNT,
};


static constexpr const char* PASS_DBG_NAME[] = {
    "GEOM_CULL",

    "GEOM_SORT_HISTOGRAM",
    "GEOM_SORT_PREFIX",
    "GEOM_SORT_SCATTER",
    
    "GEOM_BATCH_MARK_STARTS",
    "GEOM_BATCH_SCATTER_STARTS",
    "GEOM_BATCH_GENERATE_CMDS",

    "DEPTH",
    
    "HZB_GEN",
    
    "GBUFFER",
    
    "DEFERRED_LIGHTING",
    
    "SKYBOX",
    
    "POST_PROCESSING",
    
    "BACKBUFFER",
    
    "PREFIX_SUM_SCAN_BLOCKS",
    "PREFIX_SUM_ADD_OFFSETS",

    "DEPTH_REDUCTION",

    "SDSM_FILL_SPLIT_DATA",
    "SDSM_BUILD_SPLIT_VIEW_BOUNDS",

    "IRRADIANCE_MAP_GEN",
    "BRDF_LUT_GEN",
    "PREFILT_ENV_MAP_GEN",

#ifdef ENG_DEBUG_DRAW_ENABLED
    "DBG_DRAW_PRIMITIVES",
    "DBG_RT_VIEW",
#endif
};

static_assert(PASS_ID_COUNT == _countof(PASS_DBG_NAME));


template <DescSetLayoutID ID>
class DescriptorSetDescBase
{
public:
    static constexpr DescSetLayoutID LAYOUT_ID = ID;
};


#define BEGIN_DESCRIPTOR_SET_DESC(NAME, LAYOUT_ID)          \
    struct NAME : public DescriptorSetDescBase<LAYOUT_ID>   \
    {                                                       \
        using Base = DescriptorSetDescBase<LAYOUT_ID>;

#define END_DESCRIPTOR_SET_DESC \
    }


#define BEGIN_DESCRIPTOR_SET_HASH_FUNC()    \
    uint64_t Hash() const                   \
    {                                       \
        eng::HashBuilder hasher;            \
        hasher.AddValue(LAYOUT_ID);

#define DESCRIPTOR_SET_HASH_VALUE(VALUE) \
        hasher.AddValue(VALUE)

#define END_DESCRIPTOR_SET_HASH_FUNC \
        return hasher.Value();       \
    }


BEGIN_DESCRIPTOR_SET_DESC(CommonDescSetDesc, DESC_SET_LAYOUT_ID_COMMON)
    BEGIN_DESCRIPTOR_SET_HASH_FUNC()
    END_DESCRIPTOR_SET_HASH_FUNC;
END_DESCRIPTOR_SET_DESC;


static constexpr size_t COMMON_SAMPLERS_DESCRIPTOR_SLOT = 0;
static constexpr size_t COMMON_CMP_SAMPLERS_DESCRIPTOR_SLOT = 1;
static constexpr size_t COMMON_NAIN_CAM_DATA_CB_DESCRIPTOR_SLOT = 2;
static constexpr size_t COMMON_CB_DESCRIPTOR_SLOT = 3;
static constexpr size_t COMMON_DBG_CB_DESCRIPTOR_SLOT = 4;
static constexpr size_t COMMON_GEOM_STREAMS_DESCRIPTOR_SLOT = 5;
static constexpr size_t COMMON_MESH_LOD_BUFFER_DESCRIPTOR_SLOT = 6;
static constexpr size_t COMMON_MESH_BUFFER_DESCRIPTOR_SLOT = 7;
static constexpr size_t COMMON_MATERIALS_DESCRIPTOR_SLOT = 8;
static constexpr size_t COMMON_MTL_TEXTURES_DESCRIPTOR_SLOT = 9;
static constexpr size_t COMMON_MTL_SAMPLERS_DESCRIPTOR_SLOT = 10;
static constexpr size_t COMMON_INST_BUFFER_DESCRIPTOR_SLOT = 11;
static constexpr size_t COMMON_DEPTH_DESCRIPTOR_SLOT = 12;
static constexpr size_t COMMON_HZB_DESCRIPTOR_SLOT = 13;

static constexpr size_t GEOM_CULL_CAM_DATA_CB_DESCRIPTOR_SLOT = 0;
static constexpr size_t GEOM_CULL_HZB_DESCRIPTOR_SLOT = 1;
static constexpr size_t GEOM_CULL_VIS_INST_SORT_KEYS_DESCRIPTOR_SLOT = 2;
static constexpr size_t GEOM_CULL_VIS_INST_IDS_DESCRIPTOR_SLOT = 3;
static constexpr size_t GEOM_CULL_VIS_INST_COUNTER_DESCRIPTOR_SLOT = 4;
static constexpr size_t GEOM_CULL_DBG_CULL_INST_DATA_DESCRIPTOR_SLOT = 5;

static constexpr size_t GEOM_SORT_KEY_BUFFER_SRC_DESCRIPTOR_SLOT = 0;
static constexpr size_t GEOM_SORT_KEY_BUFFER_DST_DESCRIPTOR_SLOT = 1;
static constexpr size_t GEOM_SORT_INST_ID_BUFFER_SRC_DESCRIPTOR_SLOT = 2;
static constexpr size_t GEOM_SORT_INST_ID_BUFFER_DST_DESCRIPTOR_SLOT = 3;
static constexpr size_t GEOM_SORT_VIS_INST_COUNT_DESCRIPTOR_SLOT = 4;
static constexpr size_t GEOM_SORT_BUCKET_OFFSETS_DESCRIPTOR_SLOT = 5;
static constexpr size_t GEOM_SORT_BUCKET_BASES_DESCRIPTOR_SLOT = 6;

static constexpr size_t GEOM_BATCH_SORTED_KEYS_DESCRIPTOR_SLOT = 0;
static constexpr size_t GEOM_BATCH_SORTED_VIS_INST_COUNT_DESCRIPTOR_SLOT = 1;
static constexpr size_t GEOM_BATCH_START_FLAGS_UAV_DESCRIPTOR_SLOT = 2;
static constexpr size_t GEOM_BATCH_PREFIX_DESCRIPTOR_SLOT = 3;
static constexpr size_t GEOM_BATCH_FIRST_INST_DESCRIPTOR_SLOT = 4;
static constexpr size_t GEOM_MAT_TYPE_FIRST_BATCH_DESCRIPTOR_SLOT = 5;
static constexpr size_t GEOM_BATCH_COUNT_DESCRIPTOR_SLOT = 6;
static constexpr size_t GEOM_BATCH_DRAW_CMDS_UAV_DESCRIPTOR_SLOT = 7;
static constexpr size_t GEOM_BATCH_DRAW_CMD_COUNTS_UAV_DESCRIPTOR_SLOT = 8;

static constexpr size_t DEPTH_CAM_DATA_CB_DESCRIPTOR_SLOT = 0;
static constexpr size_t DEPTH_INST_ID_QUEUE_DESCRIPTOR_SLOT = 1;

static constexpr size_t HZB_SRC_MIP_DESCRIPTOR_SLOT = 0;
static constexpr size_t HZB_DST_MIP_UAVS_DESCRIPTOR_SLOT = 1;

static constexpr size_t GBUFFER_CAM_DATA_CB_DESCRIPTOR_SLOT = 0;
static constexpr size_t GBUFFER_INST_ID_QUEUE_DESCRIPTOR_SLOT = 1;
static constexpr size_t GBUFFER_DBG_CULL_INST_DATA_DESCRIPTOR_SLOT = 2;

static constexpr size_t DEFERRED_LIGHTING_COMMON_CB_DESCRIPTOR_SLOT = 0;
static constexpr size_t DEFERRED_LIGHTING_GBUFFER_0_DESCRIPTOR_SLOT = 1;
static constexpr size_t DEFERRED_LIGHTING_GBUFFER_1_DESCRIPTOR_SLOT = 2;
static constexpr size_t DEFERRED_LIGHTING_GBUFFER_2_DESCRIPTOR_SLOT = 3;
static constexpr size_t DEFERRED_LIGHTING_GBUFFER_3_DESCRIPTOR_SLOT = 4;
static constexpr size_t DEFERRED_LIGHTING_DEPTH_DESCRIPTOR_SLOT = 5;
static constexpr size_t DEFERRED_LIGHTING_IRRADIANCE_MAP_DESCRIPTOR_SLOT = 6;
static constexpr size_t DEFERRED_LIGHTING_PREFILTERED_ENV_MAP_DESCRIPTOR_SLOT = 7;
static constexpr size_t DEFERRED_LIGHTING_BRDF_LUT_DESCRIPTOR_SLOT = 8;
static constexpr size_t DEFERRED_LIGHTING_CSM_SPLITS_DATA_DESCRIPTOR_SLOT = 9;
static constexpr size_t DEFERRED_LIGHTING_CSM_DESCRIPTOR_SLOT = 10;

static constexpr size_t POST_PROCESSING_INPUT_COLOR_DESCRIPTOR_SLOT = 0;

static constexpr size_t BACKBUFFER_INPUT_COLOR_DESCRIPTOR_SLOT = 0;

static constexpr size_t SKYBOX_TEXTURE_DESCRIPTOR_SLOT = 0;

static constexpr size_t PREFIX_SUM_INPUT_DESCRIPTOR_SLOT = 0;
static constexpr size_t PREFIX_SUM_OUTPUT_DESCRIPTOR_SLOT = 1;
static constexpr size_t PREFIX_SUM_BLOCK_SUMS_DESCRIPTOR_SLOT = 2;
static constexpr size_t PREFIX_SUM_BLOCK_OFFSETS_DESCRIPTOR_SLOT = 3;

static constexpr size_t DEPTH_REDUCTION_SRC_TEX_DESCRIPTOR_SLOT = 0;
static constexpr size_t DEPTH_REDUCTION_SRC_BUF_DESCRIPTOR_SLOT = 1;
static constexpr size_t DEPTH_REDUCTION_DST_DESCRIPTOR_SLOT = 2;

static constexpr size_t SDSM_DEPTH_DESCRIPTOR_SLOT = 0;
static constexpr size_t SDSM_VIEW_Z_RANGE_DESCRIPTOR_SLOT = 1;
static constexpr size_t SDSM_SPLIT_VIEW_BOUNDS_DESCRIPTOR_SLOT = 2;
static constexpr size_t SDSM_SPLITS_DESCRIPTOR_SLOT = 3;

static constexpr size_t IRRADIANCE_MAP_GEN_ENV_MAP_DESCRIPTOR_SLOT = 0;
static constexpr size_t IRRADIANCE_MAP_GEN_OUTPUT_UAV_DESCRIPTOR_SLOT = 1;

static constexpr size_t PREFILTERED_ENV_MAP_GEN_ENV_MAP_DESCRIPTOR_SLOT = 0;
static constexpr size_t PREFILTERED_ENV_MAP_GEN_OUTPUT_UAV_DESCRIPTOR_SLOT = 1;

static constexpr size_t BRDF_INTEGRATION_GEN_OUTPUT_UAV_DESCRIPTOR_SLOT = 0;

static constexpr size_t DBG_DRAW_TRIANGLES_VERTEX_BUFFER_DESCRIPTOR_SLOT = 0;
static constexpr size_t DBG_DRAW_TRIANGLES_DATA_DESCRIPTOR_SLOT = 1;
static constexpr size_t DBG_DRAW_LINES_VERTEX_BUFFER_DESCRIPTOR_SLOT = 2;
static constexpr size_t DBG_DRAW_LINES_DATA_DESCRIPTOR_SLOT = 3;

static constexpr size_t DBG_RT_VIEW_COMMON_DEPTH_DESCRIPTOR_SLOT = 0;
static constexpr size_t DBG_RT_VIEW_COMMON_HZB_DESCRIPTOR_SLOT = 1;
static constexpr size_t DBG_RT_VIEW_GBUFFER_0_DESCRIPTOR_SLOT = 2;
static constexpr size_t DBG_RT_VIEW_GBUFFER_1_DESCRIPTOR_SLOT = 3;
static constexpr size_t DBG_RT_VIEW_GBUFFER_2_DESCRIPTOR_SLOT = 4;
static constexpr size_t DBG_RT_VIEW_GBUFFER_3_DESCRIPTOR_SLOT = 5;
static constexpr size_t DBG_RT_VIEW_IRRADIANCE_MAP_DESCRIPTOR_SLOT = 6;
static constexpr size_t DBG_RT_VIEW_PREFILTERED_ENV_MAP_DESCRIPTOR_SLOT = 7;
static constexpr size_t DBG_RT_VIEW_BRDF_LUT_DESCRIPTOR_SLOT = 8;
static constexpr size_t DBG_RT_VIEW_SKYBOX_DESCRIPTOR_SLOT = 9;
static constexpr size_t DBG_RT_VIEW_CSM_DESCRIPTOR_SLOT = 10;
static constexpr size_t DBG_RT_VIEW_CSM_HZB_DESCRIPTOR_SLOT = 11;


static constexpr uint32_t CSM_SPLIT_RT_SIZE = 2048;
static constexpr uint32_t CSM_SPLIT_HZB_SIZE = 1024;

static constexpr uint32_t COMMON_MATERIAL_TEXTURES_COUNT = 1024;

static constexpr uint32_t MAX_DBG_LINE_COUNT = 16384;
static constexpr uint32_t MAX_DBG_TRIANGLE_COUNT = 2048;

static constexpr uint32_t DBG_LINE_VERTEX_COUNT = 2;
static constexpr uint32_t DBG_TRIANGLE_VERTEX_COUNT = 3; 

static constexpr uint32_t DBG_LINE_VERTEX_DATA_SIZE_UI = 2;
static constexpr uint32_t DBG_TRIANGLE_VERTEX_DATA_SIZE_UI = 2;

static constexpr uint32_t DBG_LINE_VERTEX_BUFFER_SIZE_UI = MAX_DBG_LINE_COUNT * DBG_LINE_VERTEX_COUNT * DBG_LINE_VERTEX_DATA_SIZE_UI;
static constexpr uint32_t DBG_LINE_VERTEX_BUFFER_SIZE = DBG_LINE_VERTEX_BUFFER_SIZE_UI * sizeof(glm::uint);
static constexpr uint32_t DBG_TRIANGLE_VERTEX_BUFFER_SIZE_UI = MAX_DBG_TRIANGLE_COUNT * DBG_TRIANGLE_VERTEX_COUNT * DBG_TRIANGLE_VERTEX_DATA_SIZE_UI;
static constexpr uint32_t DBG_TRIANGLE_VERTEX_BUFFER_SIZE = DBG_TRIANGLE_VERTEX_BUFFER_SIZE_UI * sizeof(glm::uint);

static constexpr size_t GBUFFER_RT_COUNT = 4;
static constexpr size_t CUBEMAP_FACE_COUNT = 6;

static constexpr size_t STAGING_BUFFER_SIZE  = 256 * 1024 * 1024; // 256 MB

static constexpr glm::uint GEOM_MAX_LOD_COUNT = 6;

static constexpr glm::uint COMMON_PREFILTERED_ENV_MAP_MIPS_COUNT = 10;
static constexpr float     COMMON_PREFILTERED_ENV_MAP_MIP_ROUGHNESS_DELTA = 1.f / (COMMON_PREFILTERED_ENV_MAP_MIPS_COUNT - 1);

static constexpr glm::uvec2 COMMON_IRRADIANCE_MAP_SIZE       = glm::uvec2(32);
static constexpr glm::uvec2 COMMON_PREFILTERED_ENV_MAP_SIZE  = glm::uvec2(glm::uint(1) << (COMMON_PREFILTERED_ENV_MAP_MIPS_COUNT - 1));
static constexpr glm::uvec2 COMMON_BRDF_INTEGRATION_LUT_SIZE = glm::uvec2(512);

static constexpr uint32_t COMMON_HZB_MAX_MIP_COUNT = 12;

static constexpr uint32_t GEOM_SORT_RADIX_BITS = 8u;
static constexpr uint32_t GEOM_SORT_RADIX_BUCKET_COUNT = 1u << GEOM_SORT_RADIX_BITS;
static constexpr uint32_t GEOM_SORT_PASS_COUNT = GPU_GeomSortKey::GEOM_SORT_KEY_TOTAL_BITS / GEOM_SORT_RADIX_BITS;

static constexpr uint32_t GEOM_CULL_CS_GROUP_SIZE = 1024;
static constexpr uint32_t GEOM_SORT_CS_GROUP_SIZE = 256;
static constexpr uint32_t GEOM_BATCH_CS_GROUP_SIZE = 512;

static constexpr uint32_t HZB_BUILD_CS_GROUP_SIZE = 16;

static constexpr uint32_t HZB_GEN_MAX_MIPS_PER_DISPATCH = 5;
static_assert((1u << (HZB_GEN_MAX_MIPS_PER_DISPATCH - 1)) == HZB_BUILD_CS_GROUP_SIZE);

static constexpr uint32_t DEPTH_REDUCTION_CS_GROUP_SIZE = 256;

static constexpr uint32_t SDSM_FILL_SPLIT_BOUNDS_CS_GROUP_SIZE_X = 32;

static constexpr uint32_t PREFIX_SUM_GROUP_SIZE = 256;
static constexpr uint32_t PREFIX_SUM_BLOCK_SIZE = PREFIX_SUM_GROUP_SIZE * 2;

static constexpr uint32_t DESC_SET_PER_FRAME = 0;
static constexpr uint32_t DESC_SET_PER_DRAW = 1;
static constexpr uint32_t DESC_SET_TOTAL_COUNT = 2;

static constexpr float LOD_SIMPLIFICATION_COEF = 0.50f; // Means that the next LOD should has on 50% less indices than current
static constexpr float LOD_SIMPLIFICATION_ERROR = 0.01f; // Means that allowed deformation is 1%


static constexpr const char* APP_NAME = "Vulkan Demo";

#if defined(ENG_BUILD_DEBUG)
    constexpr const char* APP_BUILD_TYPE_STR = "DEBUG";
#elif defined(ENG_BUILD_PROFILE)
    constexpr const char* APP_BUILD_TYPE_STR = "PROFILE";
#else
    constexpr const char* APP_BUILD_TYPE_STR = "RELEASE";
#endif  

static constexpr bool VSYNC_ENABLED = false;

static constexpr float CAMERA_ZNEAR = 0.01f;
static constexpr float CAMERA_ZFAR = 1'000.f;

static const glm::float3 SUN_LIGHT_DIR = glm::normalize(M3D_AXIS_X - 6.5f * M3D_AXIS_Y + M3D_AXIS_Z);
static constexpr float SUN_DISTANCE = 100.f;

static constexpr std::array CSM_SPLIT_COLORS = {
    glm::float4(1.f, 0.f, 0.f, 0.45f),
    glm::float4(0.f, 1.f, 0.f, 0.45f),
    glm::float4(0.f, 0.f, 1.f, 0.45f),
};
static_assert(std::size(CSM_SPLIT_COLORS) == CSM_SPLIT_COUNT);


class TextureLoadData
{
public:
    enum class ComponentType : uint16_t
    {
        UINT8,
        UINT16,
        FLOAT,
        COUNT
    };

public:
    TextureLoadData() = default;
    
    TextureLoadData(const fs::path& filepath, bool sRGB)
    {
        Load(filepath, sRGB);
    }

    ~TextureLoadData()
    {
        Unload();
    }

    TextureLoadData(const TextureLoadData& other) = delete;
    TextureLoadData& operator=(const TextureLoadData& other) = delete;

    TextureLoadData(TextureLoadData&& other) noexcept
    {
        *this = std::move(other);
    }

    TextureLoadData& operator=(TextureLoadData&& other)
    {
        if (this == &other) {
            return *this;
        }

        Unload();

    #ifdef ENG_VK_OBJ_DEBUG_NAME_ENABLED
        m_name = std::move(other.m_name);
    #endif

        m_pData = std::exchange(other.m_pData, nullptr);
        m_format = std::exchange(other.m_format, VK_FORMAT_UNDEFINED);

        m_width = std::exchange(other.m_width, 0u);
        m_height = std::exchange(other.m_height, 0u);
        m_channels = std::exchange(other.m_channels, 0u);
        m_mipsCount = std::exchange(other.m_mipsCount, uint16_t{1});
        m_type = std::exchange(other.m_type, ComponentType::UINT8);

        return *this;
    }

    bool Load(const fs::path& filepath, bool sRGB)
    {
        if (IsLoaded()) {
            Unload();
        }

        const std::string strPath = filepath.string();

        int width = 0;
        int height = 0;
        int channels = 0;

        const int result = stbi_info(strPath.c_str(), &width, &height, &channels);
        if (result != 1) {
            CORE_LOG_WARN("Failed to read texture info: %s (%s)", strPath.c_str(), stbi_failure_reason());
            return false;
        }

        const bool isRGB = channels == 3;

        // There are no 16-bit sRGB formats, so sRGB images are always loaded as 8-bit (stb converts 16 -> 8 bits)
        if (!sRGB && stbi_is_16_bit(strPath.c_str())) {
            m_pData = stbi_load_16(strPath.c_str(), &width, &height, &channels, isRGB ? 4 : 0);
            m_type = ComponentType::UINT16;
        } else if (stbi_is_hdr(strPath.c_str())) {
            m_pData = stbi_loadf(strPath.c_str(), &width, &height, &channels, isRGB ? 4 : 0);
            m_type = ComponentType::FLOAT;
        } else {
            m_pData = stbi_load(strPath.c_str(), &width, &height, &channels, isRGB ? 4 : 0);
            m_type = ComponentType::UINT8;
        }

        if (!m_pData) {
            return false;
        }

        channels = isRGB ? 4 : channels;

        m_width = width;
        m_height = height;
        m_channels = channels;
        m_mipsCount = CalcMipsCount(m_width, m_height);

        m_format = EvaluateFormat(m_channels, m_type, sRGB);

        return true;
    }

    bool Load(const void* pMemory, size_t size, bool sRGB)
    {
        if (IsLoaded()) {
            Unload();
        }

        CORE_ASSERT(pMemory != nullptr);
        CORE_ASSERT(size > 0);

        int width = 0;
        int height = 0;
        int channels = 0;

        const int result = stbi_info_from_memory((const stbi_uc *)pMemory, size, &width, &height, &channels);
        if (result != 1) {
            CORE_LOG_WARN("Failed to read texture info from memory (%s)", stbi_failure_reason());
            return false;
        }

        const bool isRGB = channels == 3;

        // There are no 16-bit sRGB formats, so sRGB images are always loaded as 8-bit (stb converts 16 -> 8 bits)
        if (!sRGB && stbi_is_16_bit_from_memory((const stbi_uc*)pMemory, size)) {
            m_pData = stbi_load_16_from_memory((const stbi_uc*)pMemory, size, &width, &height, &channels, isRGB ? 4 : 0);
            m_type = ComponentType::UINT16;
        } else if (stbi_is_hdr_from_memory((const stbi_uc*)pMemory, size)) {
            m_pData = stbi_loadf_from_memory((const stbi_uc*)pMemory, size, &width, &height, &channels, isRGB ? 4 : 0);
            m_type = ComponentType::FLOAT;
        } else {
            m_pData = stbi_load_from_memory((const stbi_uc*)pMemory, size, &width, &height, &channels, isRGB ? 4 : 0);
            m_type = ComponentType::UINT8;
        }

        if (!m_pData) {
            return false;
        }

        channels = isRGB ? 4 : channels;

        m_width = width;
        m_height = height;
        m_channels = channels;
        m_mipsCount = CalcMipsCount(m_width, m_height);

        m_format = EvaluateFormat(m_channels, m_type, sRGB);

        return true;
    }

    void Unload()
    {
        if (!IsLoaded()) {
            return;
        }

    #ifdef ENG_VK_OBJ_DEBUG_NAME_ENABLED
        m_name = "";
    #endif

        stbi_image_free(m_pData);
        m_pData = nullptr;

        m_format = VK_FORMAT_UNDEFINED;

        m_width = 0;
        m_height = 0;
        m_channels = 0;
        m_mipsCount = 1;
        m_type = ComponentType::UINT8;
    }
    
    void SetName(std::string_view name)
    {
    #ifdef ENG_VK_OBJ_DEBUG_NAME_ENABLED
        m_name = name;
    #endif
    }

    const char* GetName() const
    {
    #ifdef ENG_VK_OBJ_DEBUG_NAME_ENABLED
        return m_name.c_str();
    #else
        return "TEXTURE";
    #endif
    }

    void* GetData() const { return m_pData; }
    VkFormat GetFormat() const { return m_format; }

    uint32_t GetWidth() const { return m_width; }
    uint32_t GetHeight() const { return m_height; }
    uint32_t GetChannels() const { return m_channels; }
    uint16_t GetMipsCount() const { return m_mipsCount; }

    ComponentType GetComponentType() const { return m_type; }
    
    size_t GetMemorySize() const { return size_t(m_width) * size_t(m_height) * size_t(m_channels) * COMP_TYPE_SIZE_IN_BYTES[static_cast<size_t>(m_type)]; }

    bool IsLoaded() const { return m_pData != nullptr; }

private:
    static VkFormat EvaluateFormat(uint32_t channels, ComponentType type, bool sRGB)
    {
        CORE_ASSERT_MSG(!(sRGB && type == ComponentType::UINT16), "16-bit sRGB textures must be loaded as 8-bit (no 16-bit sRGB formats)");

        switch (channels) {
            case 1:
                switch (type) {
                    case ComponentType::UINT8:  return sRGB ? VK_FORMAT_R8_SRGB : VK_FORMAT_R8_UNORM;
                    case ComponentType::UINT16: return VK_FORMAT_R16_UNORM;
                    case ComponentType::FLOAT:  return VK_FORMAT_R32_SFLOAT;
                    default:
                        CORE_ASSERT_FAIL("Invalid texture component type: %u", static_cast<uint32_t>(type));
                        return VK_FORMAT_UNDEFINED;
                }
                break;
            case 2:
                switch (type) {
                    case ComponentType::UINT8:  return sRGB ? VK_FORMAT_R8G8_SRGB : VK_FORMAT_R8G8_UNORM;
                    case ComponentType::UINT16: return VK_FORMAT_R16G16_UNORM;
                    case ComponentType::FLOAT:  return VK_FORMAT_R32G32_SFLOAT;
                    default:
                        CORE_ASSERT_FAIL("Invalid texture component type: %u", static_cast<uint32_t>(type));
                        return VK_FORMAT_UNDEFINED;
                }
                break;
            case 3:
                switch (type) {
                    case ComponentType::UINT8:  return sRGB ? VK_FORMAT_R8G8B8_SRGB : VK_FORMAT_R8G8B8_UNORM;
                    case ComponentType::UINT16: return VK_FORMAT_R16G16B16_UNORM;
                    case ComponentType::FLOAT:  return VK_FORMAT_R32G32B32_SFLOAT;
                    default:
                        CORE_ASSERT_FAIL("Invalid texture component type: %u", static_cast<uint32_t>(type));
                        return VK_FORMAT_UNDEFINED;
                }
                break;
            case 4:
                switch (type) {
                    case ComponentType::UINT8:  return sRGB ? VK_FORMAT_R8G8B8A8_SRGB : VK_FORMAT_R8G8B8A8_UNORM;
                    case ComponentType::UINT16: return VK_FORMAT_R16G16B16A16_UNORM;
                    case ComponentType::FLOAT:  return VK_FORMAT_R32G32B32A32_SFLOAT;
                    default:
                        CORE_ASSERT_FAIL("Invalid texture component type: %u", static_cast<uint32_t>(type));
                        return VK_FORMAT_UNDEFINED;
                }
                break;
            default:
                CORE_ASSERT_FAIL("Invalid texture channels count: %u", channels);
                return VK_FORMAT_UNDEFINED;
        }
    }

    static uint16_t CalcMipsCount(uint32_t width, uint32_t height)
    {
        return (uint16_t)glm::floor(glm::log2((float)glm::max(width, height))) + 1;
    }
    
private:
    static inline constexpr size_t COMP_TYPE_SIZE_IN_BYTES[] = { 1, 2, 4 };

    static_assert(_countof(COMP_TYPE_SIZE_IN_BYTES) == (size_t)ComponentType::COUNT);

private:
#ifdef ENG_VK_OBJ_DEBUG_NAME_ENABLED
    std::string m_name;
#endif

    void* m_pData = nullptr;
    VkFormat m_format = VK_FORMAT_UNDEFINED;

    uint32_t m_width = 0;
    uint32_t m_height = 0;
    uint32_t m_channels = 0;

    uint16_t m_mipsCount = 1;
    ComponentType m_type = ComponentType::UINT8;
};


using DescriptorSetHash = uint64_t;

struct DescriptorSetStorageItem
{
    uint32_t index;
    DescSetLayoutID layoutID;
};


#pragma region GEOM CULLING SYSTEM DATA
struct GeomPrefixSumLevelResources
{
    vkn::Buffer blockSums;
    vkn::Buffer blockOffsets;
};

struct CameraGeomCullResources
{
    vkn::Buffer& GetCullVisInstSortKeysBuffer() { return cullVisInstSortKeysPingPongBuffers[0]; }
    vkn::Buffer& GetCullVisInstIDsBuffer() { return cullVisInstIDsPingPongBuffers[0]; }

    std::array<vkn::Buffer, 2> cullVisInstSortKeysPingPongBuffers;
    std::array<vkn::Buffer, 2> cullVisInstIDsPingPongBuffers;
    vkn::Buffer cullVisInstCountBuffer;

    vkn::Buffer sortGroupOffsetsBuffer;
    vkn::Buffer sortBucketBasesBuffer;

    std::vector<GeomPrefixSumLevelResources> prefixSumLevelResources;
    uint32_t prefixSumMaxElementCount = 0;

    vkn::Buffer batchStartFlagsBuffer;
    vkn::Buffer batchPrefixBuffer;
    vkn::Buffer batchFirstInstBuffer;

    // Number of batches across ALL mat types.
    vkn::Buffer batchCountBuffer;

    // Global batch ID where each matType begins.
    vkn::Buffer matTypeFirstBatchBuffer;

    vkn::Buffer drawCmdBuffer;
    // Actual draw count for every matType.
    vkn::Buffer drawCmdCountsBuffer;

    vkn::Texture hzb;
    vkn::TextureView hzbView;
    std::vector<vkn::TextureView> hzbMipViews;

#ifdef ENG_BUILD_DEBUG
    vkn::Buffer dbgCullInstDataBuffer;
#endif
};
#pragma endregion

struct MainCamResources
{
    CameraGeomCullResources cullResources;

    vkn::Buffer camDataBuffer;

#ifdef ENG_DEBUG_DRAW_ENABLED
    vkn::Buffer dbgCullCamDataBuffer;
#endif
};

struct CSMCamResources
{
    CameraGeomCullResources cullResources;

    vkn::Buffer splitDataBuffer;
    vkn::Buffer splitViewBoundsBuffer;

    vkn::Texture     rt;
    vkn::TextureView rtView;
};


struct GeomMatSamplerDesc
{
    VkFilter magFilter = VK_FILTER_LINEAR;
    VkFilter minFilter = VK_FILTER_LINEAR;

    VkSamplerMipmapMode mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;

    VkSamplerAddressMode wrapU = VK_SAMPLER_ADDRESS_MODE_REPEAT;
    VkSamplerAddressMode wrapV = VK_SAMPLER_ADDRESS_MODE_REPEAT;

    bool useMipmaps = true;

    uint32_t index = GPU_GeomMatTex::DEFAULT_SMP_ID;
};


static std::unique_ptr<eng::Window> s_pWnd = nullptr;

static vkn::Instance& s_vkInstance = vkn::Instance::Inst();
static vkn::Surface& s_vkSurface = vkn::Surface::Inst();

static vkn::PhysicalDevice& s_vkPhysDevice = vkn::PhysicalDevice::Inst();
static vkn::Device& s_vkDevice = vkn::Device::Inst();

static vkn::Allocator& s_vkAllocator = vkn::Allocator::Inst();

static vkn::Swapchain& s_vkSwapchain = vkn::Swapchain::Inst();

static vkn::CmdPool s_commonCmdPool;

static vkn::CmdBuffer* s_pImmediateSubmitCmdBuffer;
static vkn::Fence      s_immediateSubmitFinishedFence;

static std::vector<vkn::Semaphore> s_renderFinishedSemaphores;
static vkn::Semaphore  s_presentFinishedSemaphore;
static vkn::Fence      s_renderFinishedFence;
static vkn::CmdBuffer* s_pRenderCmdBuffer;

static vkn::Buffer s_commonStagingBuffer;


static std::array<vkn::DescriptorSetLayout, DESC_SET_LAYOUT_ID_COUNT> s_passDescSetLayouts;

static std::unordered_map<DescriptorSetHash, DescriptorSetStorageItem> s_descSetHashToInfoMap;
static uint32_t s_descSetCount = 0;

static vkn::DescriptorBuffer s_descriptorBuffer;


static std::array<vkn::PSOLayout, PASS_ID_COUNT> s_PSOLayouts;
static std::array<vkn::PSO,       PASS_ID_COUNT> s_PSOs;

static std::array<vkn::Buffer, COMMON_GEOM_STREAM_COUNT> s_geomStreamBuffers;
static vkn::Buffer s_geomIndexBuffer;

static vkn::Buffer s_commonConstBuffer;
static vkn::Buffer s_commonDbgConstBuffer;

static vkn::Buffer s_commonLightingConstBuffer;

static vkn::Buffer s_commonMeshLODBuffer;
static vkn::Buffer s_commonMeshBuffer;
static vkn::Buffer s_commonMaterialBuffer;
static vkn::Buffer s_commonInstBuffer;


static MainCamResources                             s_mainCamResources;
static std::array<CSMCamResources, CSM_SPLIT_COUNT> s_csmCamsResources;

static std::array<vkn::Buffer, 2> s_depthReductionBuffers;

static std::vector<vkn::Texture>     s_commonMaterialTextures;
static std::vector<vkn::TextureView> s_commonMaterialTextureViews;
static std::vector<vkn::Sampler>     s_commonMaterialSamplers;

static std::vector<vkn::Sampler> s_commonSamplers;
static std::vector<vkn::Sampler> s_commonCmpSamplers;

static std::array<std::vector<uint32_t>, COMMON_GEOM_STREAM_COUNT> s_cpuGeomStreamBuffers;
static std::vector<IndexType> s_cpuGeomIndexBuffer;


static std::vector<bool>               s_cpuMatTexSrgbFlags;
static std::vector<TextureLoadData>    s_cpuMatTexLoadData;
static std::vector<GeomMatSamplerDesc> s_cpuGeomMatSamplerDescs;

static std::vector<GPU_MeshLOD>      s_cpuMeshLODData;
static std::vector<GPU_Mesh>         s_cpuMeshData;
static std::vector<GPU_GeomMaterial> s_cpuMaterialData;
static std::vector<GPU_GeomInst>     s_cpuInstData;


static std::vector<GPU_DbgLineData>     s_dbgLineDataCPU;
static std::vector<GPU_DbgTriangleData> s_dbgTriangleDataCPU;

static std::vector<glm::uint> s_dbgLineVertexDataCPU;
static std::vector<glm::uint> s_dbgTriangleVertexDataCPU;

static vkn::Buffer s_dbgLineDataGPU;
static vkn::Buffer s_dbgTriangleDataGPU;
static vkn::Buffer s_dbgLineVertexDataGPU;
static vkn::Buffer s_dbgTriangleVertexDataGPU;


static vkn::Texture     s_skyboxTexture;
static vkn::TextureView s_skyboxTextureView;

static vkn::Texture     s_irradianceMapTexture;
static vkn::TextureView s_irradianceMapTextureView;
static vkn::TextureView s_irradianceMapTextureViewRW;

static vkn::Texture     s_prefilteredEnvMapTexture;
static vkn::TextureView s_prefilteredEnvMapTextureView;
static std::array<std::array<vkn::TextureView, CUBEMAP_FACE_COUNT>, COMMON_PREFILTERED_ENV_MAP_MIPS_COUNT> s_prefilteredEnvMapTextureViewRWs;

static vkn::Texture     s_brdfLUTTexture;
static vkn::TextureView s_brdfLUTTextureView;
static vkn::TextureView s_brdfLUTTextureViewRW;

static std::array<vkn::Texture, GBUFFER_RT_COUNT>     s_gbufferRTs;
static std::array<vkn::TextureView, GBUFFER_RT_COUNT> s_gbufferRTViews;

static vkn::Texture     s_depthRT;
static vkn::TextureView s_depthRTView;
static vkn::TextureView s_depthRTColorView;

static vkn::Texture     s_colorRT8U;
static vkn::TextureView s_colorRTView8U;

static vkn::Texture     s_colorRT16F;
static vkn::TextureView s_colorRTView16F;

static vkn::ComputePSOBuilder  s_computePSOBuilder;
static vkn::GraphicsPSOBuilder s_graphicsPSOBuilder;
static std::vector<uint8_t> s_shaderCodeBuffer;

static eng::DbgUI s_dbgUI;

static eng::Camera s_mainCamera;
static glm::float3 s_mainCamMovingDir = ZEROF3;
static bool s_mainCameraLoaded = false;

// static std::array<eng::Camera, CSM_SPLIT_COUNT> s_csmCameras;
// static std::array<float, CSM_SPLIT_COUNT> s_csmSplitWorldUnitsPerTexel;

// static std::array<glm::float4x4, CSM_SPLIT_COUNT> s_fixedCamCsmInvViewProjMatr;

static std::array<uint32_t, GEOM_MAT_TYPE_COUNT> s_geomPerMatTypeCounts;
static std::array<uint32_t, GEOM_MAT_TYPE_COUNT> s_geomPerMatTypeOffsets;


static GPU_DbgRTViewType s_dbgOutputRTType = DBG_RT_VIEW_TYPE_NONE;
static float s_dbgDepthOutputRTZNear = 0.01f;
static float s_dbgDepthOutputRTZFar = 100.0f;

static int32_t s_dbgOutputRTMip = 0;
static int32_t s_dbgOutputRTFace = 0;
static int32_t s_dbgOutputRTSplitIndex = 0;

static uint32_t s_nextImageIdx = 0;

static int32_t s_forcedGeomLOD = -1;

static size_t s_frameNumber = 0;
static float s_frameTime = M3D_EPS;

#ifdef ENG_PROFILING_ENABLED
static bool s_isMemoryBudgetExtEnabled = false;
#endif
static bool s_swapchainRecreateRequired = false;
static bool s_flyCameraMode = false;
// static bool s_csmTestMode = false;
static bool s_geomWireframeMode = false;

static bool s_skipRender = false;

static float s_geomCoverageCullingThresholdPercentage = 0.1f;

static glm::float3 s_sunColor = ONEF3;

static std::array<float, CSM_SPLIT_COUNT> s_csmSplitDistances = { 15.f, 55.f, 200.f };

static float   s_csmSplitBlendThresholdCoef = 5.f;
static float   s_csmConstantBiasTexels = 0.35f;
static float   s_csmSlopeBiasTexels = 1.0f;

static int32_t s_csmFilterDiskSampleCount = 32;
static int32_t s_csmFilterGridHalfSize = 3;
static float   s_csmFilterDiskRadius = 1.5f;

static float   s_sdsmSplitZExtension = 100.f;
static float   s_sdsmSplitXYExtensionCoef = 15.f;

static eng::Camera s_fixedCullCamera;

struct CsmPcssSettings
{
    // Artistic appearance
    float penumbraGrowth = 0.003f;
    float maxPenumbraRadius = 0.15f;
    float maxSearchRadius = 0.02f;
    float minPenumbraRadiusInTexels = 1.f;

    int32_t searchSamplesCount = 32u;
    int32_t filterSamplesCount = 64u;

    bool randomRotationEnabled = true;
} s_csmPcssSettings;

static float s_mainCameraSpeed = 0.025f;

#ifdef ENG_DEBUG_DRAW_ENABLED
    static bool s_useMeshCulling = true;
    static bool s_useMeshFrustumCulling = true;
    static bool s_useMeshHZBCulling = true;
    static bool s_isGeomLODVisualizationEnabled = false;
    static bool s_isIBLEnabled = false;
    static bool s_drawInstAABBs = false;
    static bool s_isCsmEnabled = true;
    static bool s_useCsmMeshFrustumCulling = true;
    static bool s_useCsmMeshHZBCulling = true;
    static bool s_useCsmMeshCoverageCulling = true;
    static bool s_isCsmVisualizationEnabled = false;
    static bool s_isCsmSplitBlendEnabled = true;
    static bool s_isCsmFilterRandomOffsetEnabled = false;
    static bool s_isCsmPcssEnabled = true;

    static bool s_cullingTestMode = false;
    static bool s_cullingTestHzbFrozen = false;

    static GPU_TonemapPreset s_tonemapPreset = DBG_TONEMAP_PRESET_ACES;
    static GPU_PCFType s_csmPCFType = PCF_TYPE_POISSON_DISK;

    // Uses for debug purposes during CPU frustum culling
    static size_t s_dbgDrawnOpaqueMeshCount = 0;
    static size_t s_dbgDrawnAkillMeshCount = 0;
    static size_t s_dbgDrawnTranspMeshCount = 0;
#else
    static constexpr bool s_useMeshCulling = true;
    static constexpr bool s_useMeshFrustumCulling = true;
    static constexpr bool s_useMeshHZBCulling = true;
    static constexpr bool s_isGeomLODVisualizationEnabled = false;
    static constexpr bool s_isIBLEnabled = false;
    static constexpr bool s_drawInstAABBs = false;
    static constexpr bool s_isCsmEnabled = true;
    static constexpr bool s_useCsmMeshFrustumCulling = true;
    static constexpr bool s_useCsmMeshHZBCulling = true;
    static constexpr bool s_useCsmMeshCoverageCulling = true;
    static constexpr bool s_isCsmVisualizationEnabled = false;
    static constexpr bool s_isCsmSplitBlendEnabled = true;
    static constexpr bool s_isCsmFilterRandomOffsetEnabled = false;
    static constexpr bool s_isCsmPcssEnabled = true;
    static constexpr bool s_isCsmSdsmEnabled = true;

    static constexpr bool s_cullingTestMode = false;

    static constexpr GPU_TonemapPreset s_tonemapPreset = DBG_TONEMAP_PRESET_ACES;
    static constexpr GPU_PCFType s_csmPCFType = PCF_TYPE_POISSON_DISK;
#endif


static math::AABB GetWorldAABB(const math::AABB& aabbLCS, const glm::float4x4& wMatr)
{
    const glm::float3 aabbMin = aabbLCS.min;
    const glm::float3 aabbMax = aabbLCS.max;

    glm::float3 corners[8] = {
        glm::float3(aabbMin.x, aabbMin.y, aabbMin.z),
        glm::float3(aabbMax.x, aabbMin.y, aabbMin.z),
        glm::float3(aabbMin.x, aabbMax.y, aabbMin.z),
        glm::float3(aabbMax.x, aabbMax.y, aabbMin.z),
        glm::float3(aabbMin.x, aabbMin.y, aabbMax.z),
        glm::float3(aabbMax.x, aabbMin.y, aabbMax.z),
        glm::float3(aabbMin.x, aabbMax.y, aabbMax.z),
        glm::float3(aabbMax.x, aabbMax.y, aabbMax.z)
    };

    glm::float3 newMin = glm::float3(std::numeric_limits<float>::max());
    glm::float3 newMax = glm::float3(std::numeric_limits<float>::lowest());

    for (int i = 0; i < 8; i++) {
        const glm::float3 p = glm::float3(wMatr * glm::float4(corners[i], 1.f));

        newMin = glm::min(newMin, p);
        newMax = glm::max(newMax, p);
    }

    return math::AABB(newMin, newMax);
}


static bool IsInstFrustumVisible(const GPU_GeomInst& inst)
{
    TM_TRANSIENT_MARKER_C(0x9b30ff, "IsInstFrustumVisible");

    const math::Frustum& frustum = s_mainCamera.GetFrustum();

    return frustum.IsIntersect(inst.GetAABB_WCS()); 
}


static void ClearDebugDrawData()
{
#ifdef ENG_DEBUG_DRAW_ENABLED
    s_dbgLineDataCPU.clear();
    s_dbgLineVertexDataCPU.clear();

    s_dbgTriangleDataCPU.clear();
    s_dbgTriangleVertexDataCPU.clear();
#endif
}


static bool IsDebugLinesBufferFull()
{
    return s_dbgLineDataCPU.size() == MAX_DBG_LINE_COUNT;
}


static bool IsDebugTrianglesBufferFull()
{
    return s_dbgTriangleDataCPU.size() == MAX_DBG_TRIANGLE_COUNT;
}


static void RenderDebugLine(const glm::float3& wPos0, const glm::float3& wPos1, const glm::float4& color)
{
#ifdef ENG_DEBUG_DRAW_ENABLED
    if (IsDebugLinesBufferFull()) {
        CORE_LOG_WARN("Debug lines buffer is full");
        return;
    }

    GPU_DbgLineData data = {};
    data.color = glm::packUnorm4x8(color);

    s_dbgLineDataCPU.emplace_back(data);

    glm::uint wPos0XY = glm::packHalf2x16(glm::float2(wPos0.x, wPos0.y));
    glm::uint wPos0Z = glm::packHalf2x16(glm::float2(wPos0.z, 0.f));

    s_dbgLineVertexDataCPU.emplace_back(wPos0XY);
    s_dbgLineVertexDataCPU.emplace_back(wPos0Z);

    glm::uint wPos1XY = glm::packHalf2x16(glm::float2(wPos1.x, wPos1.y));
    glm::uint wPos1Z = glm::packHalf2x16(glm::float2(wPos1.z, 0.f));

    s_dbgLineVertexDataCPU.emplace_back(wPos1XY);
    s_dbgLineVertexDataCPU.emplace_back(wPos1Z);
#endif
}


static void RenderDebugTriangleWire(const glm::float3& wPos0, const glm::float3& wPos1, const glm::float3& wPos2, const glm::float4& color)
{
    RenderDebugLine(wPos0, wPos1, color);
    RenderDebugLine(wPos1, wPos2, color);
    RenderDebugLine(wPos2, wPos0, color);
}


static void RenderDebugTriangleFilled(const glm::float3& wPos0, const glm::float3& wPos1, const glm::float3& wPos2, const glm::float4& color)
{
#ifdef ENG_DEBUG_DRAW_ENABLED
    if (IsDebugTrianglesBufferFull()) {
        CORE_LOG_WARN("Debug triangles buffer is full");
        return;
    }

    GPU_DbgTriangleData data = {};
    data.color = glm::packUnorm4x8(color);

    s_dbgTriangleDataCPU.emplace_back(data);

    glm::uint wPos0XY = glm::packHalf2x16(glm::float2(wPos0.x, wPos0.y));
    glm::uint wPos0Z = glm::packHalf2x16(glm::float2(wPos0.z, 0.f));

    s_dbgTriangleVertexDataCPU.emplace_back(wPos0XY);
    s_dbgTriangleVertexDataCPU.emplace_back(wPos0Z);

    glm::uint wPos1XY = glm::packHalf2x16(glm::float2(wPos1.x, wPos1.y));
    glm::uint wPos1Z = glm::packHalf2x16(glm::float2(wPos1.z, 0.f));

    s_dbgTriangleVertexDataCPU.emplace_back(wPos1XY);
    s_dbgTriangleVertexDataCPU.emplace_back(wPos1Z);

    glm::uint wPos2XY = glm::packHalf2x16(glm::float2(wPos2.x, wPos2.y));
    glm::uint wPos2Z = glm::packHalf2x16(glm::float2(wPos2.z, 0.f));

    s_dbgTriangleVertexDataCPU.emplace_back(wPos2XY);
    s_dbgTriangleVertexDataCPU.emplace_back(wPos2Z);
#endif
}


static void RenderDebugQuadWire(const glm::float3& wPos0, const glm::float3& wPos1, const glm::float3& wPos2, const glm::float3& wPos3, const glm::float4& color)
{
    RenderDebugLine(wPos0, wPos1, color);
    RenderDebugLine(wPos1, wPos2, color);
    RenderDebugLine(wPos2, wPos3, color);
    RenderDebugLine(wPos3, wPos0, color);
}


static void RenderDebugQuadFilled(const glm::float3& wPos0, const glm::float3& wPos1, const glm::float3& wPos2, const glm::float3& wPos3, const glm::float4& color)
{
    RenderDebugTriangleFilled(wPos0, wPos1, wPos2, color);
    RenderDebugTriangleFilled(wPos0, wPos2, wPos3, color);
}


template <typename Func>
static void RenderDebugOBBInternal(const Func& func, const glm::float4x4& trs, const glm::float4& color)
{    
#ifdef ENG_DEBUG_DRAW_ENABLED
    glm::float3 centerWPos;
    glm::quat rotation;
    glm::float3 size;

    math::GetTRSComponents(trs, centerWPos, rotation, size);

    const glm::float3 axisX = glm::normalize(rotation * M3D_AXIS_X);
    const glm::float3 axisY = glm::normalize(rotation * M3D_AXIS_Y);
    const glm::float3 axisZ = glm::normalize(rotation * M3D_AXIS_Z);

    CORE_ASSERT(math::IsZero(glm::dot(axisX, axisY)));
    CORE_ASSERT(math::IsZero(glm::dot(axisZ, axisY)));
    CORE_ASSERT(math::IsZero(glm::dot(axisZ, axisX)));

    const glm::float3 halfSize = size * 0.5f;
    const glm::float3 origin = centerWPos - halfSize.x * axisX - halfSize.y * axisY + halfSize.z * axisZ;

    const glm::float3 bln = origin;
    const glm::float3 brn = bln + axisX * size.x;
    const glm::float3 urn = brn + axisY * size.y;
    const glm::float3 uln = bln + axisY * size.y;

    const glm::float3 blf = bln - axisZ * size.z;
    const glm::float3 brf = brn - axisZ * size.z;
    const glm::float3 urf = urn - axisZ * size.z;
    const glm::float3 ulf = uln - axisZ * size.z;

    func(bln, brn, urn, uln, color);
    func(brn, brf, urf, urn, color);
    func(brf, blf, ulf, urf, color);
    func(blf, bln, uln, ulf, color);
    func(uln, urn, urf, ulf, color);
    func(blf, brf, brn, bln, color);
#endif
}


template <typename Func>
static void RenderDebugAABBInternal(const Func& func, const glm::float4x4& ts, const glm::float4& color)
{
    RenderDebugOBBInternal(func, math::MakeTRS(math::GetTranslation(ts), M3D_QUAT_IDENTITY, math::GetScale(ts)), color);
}


static void RenderDebugAABBWired(const glm::float4x4& ts, const glm::float4& color)
{
    RenderDebugAABBInternal(RenderDebugQuadWire, ts, color);
}


static void RenderDebugAABBFilled(const glm::float4x4& ts, const glm::float4& color)
{
    RenderDebugAABBInternal(RenderDebugQuadFilled, ts, color);
}


static void RenderDebugOBBWired(const glm::float4x4& trs, const glm::float4& color)
{
    RenderDebugOBBInternal(RenderDebugQuadWire, trs, color);
}


static void RenderDebugOBBFilled(const glm::float4x4& trs, const glm::float4& color)
{
    RenderDebugOBBInternal(RenderDebugQuadFilled, trs, color);
}


template <typename Func>
static void RenderDebugFrustumInternal(const Func& func, const glm::float4x4& invViewProj, const glm::float4& color)
{    
#ifdef ENG_DEBUG_DRAW_ENABLED
    #ifdef ENG_GFX_API_VULKAN
        static constexpr float BOTTOM_NDC_Y = 1.f;
        static constexpr float TOP_NDC_Y = -1.f;
    #else
        static constexpr float BOTTOM_NDC_Y = -1.f;
        static constexpr float TOP_NDC_Y = 1.f;
    #endif

    #ifdef ENG_REVERSED_Z
        static constexpr float NEAR_NDC_Z = 1.f;
        static constexpr float FAR_NDC_Z = 0.f;
    #else
        static constexpr float NEAR_NDC_Z = 0.f;
        static constexpr float FAR_NDC_Z = 1.f;
    #endif

    glm::float4 bln = invViewProj * glm::float4(-1.f, BOTTOM_NDC_Y, NEAR_NDC_Z, 1.f);
    bln /= bln.w;
    
    glm::float4 brn = invViewProj * glm::float4(1.f, BOTTOM_NDC_Y, NEAR_NDC_Z, 1.f);
    brn /= brn.w;

    glm::float4 urn = invViewProj * glm::float4(1.f, TOP_NDC_Y, NEAR_NDC_Z, 1.f);
    urn /= urn.w;

    glm::float4 uln = invViewProj * glm::float4(-1.f, TOP_NDC_Y, NEAR_NDC_Z, 1.f);
    uln /= uln.w;

    glm::float4 blf = invViewProj * glm::float4(-1.f, BOTTOM_NDC_Y, FAR_NDC_Z, 1.f);
    blf /= blf.w;

    glm::float4 brf = invViewProj * glm::float4(1.f, BOTTOM_NDC_Y, FAR_NDC_Z, 1.f);
    brf /= brf.w;

    glm::float4 urf = invViewProj * glm::float4(1.f, TOP_NDC_Y, FAR_NDC_Z, 1.f);
    urf /= urf.w;

    glm::float4 ulf = invViewProj * glm::float4(-1.f, TOP_NDC_Y, FAR_NDC_Z, 1.f);
    ulf /= ulf.w;

    func(bln, brn, urn, uln, color);
    func(brn, brf, urf, urn, color);
    func(brf, blf, ulf, urf, color);
    func(blf, bln, uln, ulf, color);
    func(uln, urn, urf, ulf, color);
    func(blf, brf, brn, bln, color);
#endif
}


static void RenderDebugFrustumWired(const glm::float4x4& invViewProj, const glm::float4& color)
{
    RenderDebugFrustumInternal(RenderDebugQuadWire, invViewProj, color);
}


static void RenderDebugFrustumFilled(const glm::float4x4& invViewProj, const glm::float4& color)
{
    RenderDebugFrustumInternal(RenderDebugQuadFilled, invViewProj, color);
}


static bool IsAlphaKillMatType(GPU_GeomMatType matType)
{
    return matType == GEOM_MAT_TYPE_AKILL || matType == GEOM_MAT_TYPE_AKILL_DS;
}


static bool IsDoubleSidedMatType(GPU_GeomMatType matType)
{
    return matType == GEOM_MAT_TYPE_OPAQUE_DS || matType == GEOM_MAT_TYPE_AKILL_DS;
}


static bool IsFirstDrawnMatType(GPU_GeomMatType matType)
{
    for (uint32_t type = 0; type < GEOM_MAT_TYPE_COUNT; ++type) {
        if (s_geomPerMatTypeCounts[type] > 0) {
            return type == matType;
        }
    }

    return false;
}


static constexpr VkIndexType GetVkIndexType()
{
    static_assert(std::is_same_v<IndexType, uint8_t> || std::is_same_v<IndexType, uint16_t> || std::is_same_v<IndexType, uint32_t>);

    if constexpr (std::is_same_v<IndexType, uint8_t>) {
        return VK_INDEX_TYPE_UINT8;
    } else if constexpr (std::is_same_v<IndexType, uint16_t>) {
        return VK_INDEX_TYPE_UINT16;
    } else {
        return VK_INDEX_TYPE_UINT32;
    }
}


static GPU_Frustum CopyCPUFrustumToGPU(const math::Frustum& cpuFrustum)
{
    GPU_Frustum gpuFrustum = {};

    for (size_t i = 0; i <  M3D_FRUSTUM_PLANE_COUNT; ++i) {
        const math::Plane& srcPlane = cpuFrustum.GetPlane(i);
        
        gpuFrustum.planes[i].normal = srcPlane.normal;
        gpuFrustum.planes[i].distance = srcPlane.distance;
    }

    return gpuFrustum;
}


static void FillCameraDataGPU(GPU_CommonCameraData& data, const eng::Camera& camera)
{
    data.frustum = CopyCPUFrustumToGPU(camera.GetFrustum());

    data.viewMatr = camera.GetViewMatrix();
    data.viewMatrPrev = camera.GetViewMatrixPrev();

    data.projMatr = camera.GetProjMatrix();
    data.projMatrPrev = camera.GetProjMatrixPrev();

    data.viewProjMatr = camera.GetViewProjMatrix();
    data.viewProjMatrPrev = camera.GetViewProjMatrixPrev();

    data.invViewMatr = camera.GetInvViewMatrix();
    data.invViewMatrPrev = camera.GetInvViewMatrixPrev();

    data.invProjMatr = camera.GetInvProjMatrix();
    data.invProjMatrPrev = camera.GetInvProjMatrixPrev();

    data.invViewProjMatr = camera.GetInvViewProjMatrix();
    data.invViewProjMatrPrev = camera.GetInvViewProjMatrixPrev();
    
    data.wPos = camera.GetPosition();

    data.zNear = camera.GetZNear();
    data.zFar = camera.GetZFar();

    data.viewDir = camera.GetForwardDir();
    data.upDir = camera.GetYDir();
}


static void SetWireframeMode(vkn::CmdBuffer& cmdBuffer, bool isWireframed)
{
    cmdBuffer.CmdSetPolygonMode(isWireframed ? VK_POLYGON_MODE_LINE : VK_POLYGON_MODE_FILL);
}


template <typename Func, typename... Args>
static void ImmediateSubmitQueue(vkn::Queue& queue, Func func, Args&&... args)
{   
    s_immediateSubmitFinishedFence.Reset();
    s_pImmediateSubmitCmdBuffer->Reset();

    s_pImmediateSubmitCmdBuffer->Begin(VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT);
        func(*s_pImmediateSubmitCmdBuffer, std::forward<Args>(args)...);
    s_pImmediateSubmitCmdBuffer->End();

    queue.Submit(*s_pImmediateSubmitCmdBuffer, &s_immediateSubmitFinishedFence);

    s_immediateSubmitFinishedFence.WaitFor(10'000'000'000);
}


template <typename Func>
static void UploadViaStaging(const void* pData, size_t size, Func func)
{
    CORE_ASSERT_MSG(size <= s_commonStagingBuffer.GetMemorySize(), "Upload size %zu is greater than staging buffer size %zu", 
        size, size_t(s_commonStagingBuffer.GetMemorySize()));

    void* pStagingData = s_commonStagingBuffer.Map();
    memcpy(pStagingData, pData, size);
    s_commonStagingBuffer.Unmap();

    ImmediateSubmitQueue(s_vkDevice.GetQueue(), func);
}


static void UploadBuffer(vkn::Buffer& dstBuffer, const void* pData, size_t size)
{
    const size_t maxChunkSize = s_commonStagingBuffer.GetMemorySize();

    for (size_t dstOffset = 0; dstOffset < size; dstOffset += maxChunkSize) {
        const size_t chunkSize = glm::min(maxChunkSize, size - dstOffset);
        const void* pChunkData = static_cast<const uint8_t*>(pData) + dstOffset;

        UploadViaStaging(pChunkData, chunkSize, [&](vkn::CmdBuffer& cmdBuffer) {
            cmdBuffer.CmdCopyBuffer(s_commonStagingBuffer, dstBuffer, chunkSize, 0, dstOffset);
        });
    }
}


static void InitWindow()
{
    eng::WindowInitInfo wndInitInfo = {};
    wndInitInfo.pTitle = APP_NAME;
    wndInitInfo.width = 1280;
    wndInitInfo.height = 720;
    wndInitInfo.isVisible = false;

    s_pWnd = std::make_unique<eng::Win32Window>(wndInitInfo);
    ENG_ASSERT(s_pWnd && s_pWnd->IsCreated());

    s_pWnd->SetTitle("%s | Build Type: %s", APP_NAME, APP_BUILD_TYPE_STR);
}


#ifdef ENG_VK_VALIDATION_LAYERS_ENABLED
static VkBool32 VKAPI_PTR DbgVkMessageCallback(
    VkDebugUtilsMessageSeverityFlagBitsEXT messageSeverity, 
    VkDebugUtilsMessageTypeFlagsEXT messageTypeFlags,
    const VkDebugUtilsMessengerCallbackDataEXT* pCallbackData,
    void* pUserData
) {
    if (messageSeverity <= VK_DEBUG_UTILS_MESSAGE_SEVERITY_INFO_BIT_EXT) {
        return VK_FALSE;
    }

    std::string type = messageTypeFlags == 0 ? "UNKNOWN TYPE" : "";

    if (messageTypeFlags & VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT) {
        type += "GENERAL";
    }

    if (messageTypeFlags & VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT) {
        type += (type.empty() ? std::string("") : std::string("|")) + "VALIDATION";
    }

    if (messageTypeFlags & VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT) {
        type += (type.empty() ? std::string("") : std::string("|")) + "PERFORMANCE";
    }

    if (messageTypeFlags & VK_DEBUG_UTILS_MESSAGE_TYPE_DEVICE_ADDRESS_BINDING_BIT_EXT) {
        type += (type.empty() ? std::string("") : std::string("|")) + "DEVICE ADDR BINDING";
    }

    switch(messageSeverity) {
        case VK_DEBUG_UTILS_MESSAGE_SEVERITY_VERBOSE_BIT_EXT:
            ENG_LOG_TRACE("VULKAN", "[%s]: %s", type.c_str(), pCallbackData->pMessage);
            break;
        case VK_DEBUG_UTILS_MESSAGE_SEVERITY_INFO_BIT_EXT:
            ENG_LOG_INFO("VULKAN", "[%s]: %s", type.c_str(), pCallbackData->pMessage);
            break;
        case VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT:
            ENG_LOG_WARN("VULKAN", "[%s]: %s", type.c_str(), pCallbackData->pMessage);
            break;
        case VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT:
            VK_ASSERT_MSG(false, "[%s]: %s", type.c_str(), pCallbackData->pMessage);
            break;
        default:
            VK_ASSERT_FAIL("Invalid message severity");
            break;
    }

    return VK_FALSE;
}
#endif


static void CreateVkInstance()
{
#ifdef ENG_VK_VALIDATION_LAYERS_ENABLED
    vkn::InstanceDebugMessengerCreateInfo dbgMessengerCreateInfo = {};
    dbgMessengerCreateInfo.messageType = 
        VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT |
        VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT |
        VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT;
    dbgMessengerCreateInfo.messageSeverity = 
        VK_DEBUG_UTILS_MESSAGE_SEVERITY_VERBOSE_BIT_EXT |
        VK_DEBUG_UTILS_MESSAGE_SEVERITY_INFO_BIT_EXT |
        VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT |
        VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;
    dbgMessengerCreateInfo.pMessageCallback = DbgVkMessageCallback;

    constexpr std::array instLayers = {
        "VK_LAYER_KHRONOS_validation",
    };
#endif

    constexpr std::array instExtensions = {
    #ifdef ENG_VK_DEBUG_UTILS_ENABLED
        VK_EXT_DEBUG_UTILS_EXTENSION_NAME,
    #endif

        VK_KHR_SURFACE_EXTENSION_NAME,
    #ifdef ENG_OS_WINDOWS
        VK_KHR_WIN32_SURFACE_EXTENSION_NAME
    #endif
    };

    vkn::InstanceCreateInfo instCreateInfo = {};
    instCreateInfo.pApplicationName = APP_NAME;
    instCreateInfo.applicationVersion = VK_MAKE_VERSION(1, 0, 0);
    instCreateInfo.pEngineName = "VkEngine";
    instCreateInfo.engineVersion = VK_MAKE_VERSION(1, 0, 0);
    instCreateInfo.apiVersion = VK_API_VERSION_1_4;
    instCreateInfo.extensions = instExtensions;
#ifdef ENG_VK_VALIDATION_LAYERS_ENABLED
    instCreateInfo.layers = instLayers;
    instCreateInfo.pDbgMessengerCreateInfo = &dbgMessengerCreateInfo;
#endif

    s_vkInstance.Create(instCreateInfo); 
    CORE_ASSERT(s_vkInstance.IsCreated());
}


static void CreateVkSurface()
{
    vkn::SurfaceCreateInfo surfCreateInfo = {};
    surfCreateInfo.pInstance = &s_vkInstance;
    surfCreateInfo.pWndHandle = s_pWnd->GetNativeHandle();

    s_vkSurface.Create(surfCreateInfo);
    CORE_ASSERT(s_vkSurface.IsCreated());
}


static void CreateVkSwapchain()
{
    vkn::SwapchainCreateInfo swapchainCreateInfo = {};
    swapchainCreateInfo.pDevice = &s_vkDevice;
    swapchainCreateInfo.pSurface = &s_vkSurface;

    swapchainCreateInfo.width = s_pWnd->GetWidth();
    swapchainCreateInfo.height = s_pWnd->GetHeight();

    swapchainCreateInfo.minImageCount    = 3;
    swapchainCreateInfo.imageFormat      = VK_FORMAT_R8G8B8A8_SRGB;
    swapchainCreateInfo.imageColorSpace  = VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
    swapchainCreateInfo.imageArrayLayers = 1u;
    swapchainCreateInfo.imageUsage       = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    swapchainCreateInfo.transform        = VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR;
    swapchainCreateInfo.compositeAlpha   = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
    swapchainCreateInfo.presentMode      = VSYNC_ENABLED ? VK_PRESENT_MODE_FIFO_KHR : VK_PRESENT_MODE_IMMEDIATE_KHR;

    bool succeded;
    s_vkSwapchain.Create(swapchainCreateInfo, succeded).SetDebugName("COMMON_SWAPCHAIN");

    CORE_ASSERT(succeded && s_vkSwapchain.IsCreated());
}


static void CreateVkMemoryAllocator()
{
    vkn::AllocatorCreateInfo vkAllocatorCreateInfo = {}; 
    vkAllocatorCreateInfo.pDevice = &s_vkDevice;
    // RenderDoc doesn't work with buffer device address if you use VMA :(
    vkAllocatorCreateInfo.flags = VMA_ALLOCATOR_CREATE_BUFFER_DEVICE_ADDRESS_BIT;

#ifdef ENG_PROFILING_ENABLED
    if (s_isMemoryBudgetExtEnabled) {
        vkAllocatorCreateInfo.flags |= VMA_ALLOCATOR_CREATE_EXT_MEMORY_BUDGET_BIT;
    }
#endif

    vkn::Allocator::Inst().Create(vkAllocatorCreateInfo);
    CORE_ASSERT(vkn::Allocator::Inst().IsCreated());
}


static void CreateCommonCmdPool()
{
    vkn::CmdPoolCreateInfo cmdPoolCreateInfo = {};
    cmdPoolCreateInfo.pDevice = &s_vkDevice;
    cmdPoolCreateInfo.queueFamilyIndex = s_vkDevice.GetQueue().GetFamilyIndex();
    cmdPoolCreateInfo.flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT | VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    cmdPoolCreateInfo.size = 2;
    
    s_commonCmdPool.Create(cmdPoolCreateInfo).SetDebugName("COMMON_CMD_POOL");
}


static void CreateImmediateSubmitObjects()
{
    s_pImmediateSubmitCmdBuffer = s_commonCmdPool.AllocCmdBuffer(VK_COMMAND_BUFFER_LEVEL_PRIMARY);
    s_pImmediateSubmitCmdBuffer->SetDebugName("IMMEDIATE_CMD_BUFFER");

    s_immediateSubmitFinishedFence.Create(&s_vkDevice).SetDebugName("IMMEDIATE_SUBMIT_FINISH_FENCE");
}


static void CreateVkPhysAndLogicalDevices()
{
    vkn::PhysicalDevicePropertiesRequirenments physDevicePropsReq = {};
    physDevicePropsReq.deviceType = VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU;

    vkn::PhysicalDeviceCreateInfo physDeviceCreateInfo = {};
    physDeviceCreateInfo.pInstance = &s_vkInstance;
    physDeviceCreateInfo.pPropertiesRequirenments = &physDevicePropsReq;

    s_vkPhysDevice.Create(physDeviceCreateInfo);
    CORE_ASSERT(s_vkPhysDevice.IsCreated()); 

    std::vector<const char*> deviceExtensions = {
        VK_KHR_SWAPCHAIN_EXTENSION_NAME,
        VK_EXT_DESCRIPTOR_BUFFER_EXTENSION_NAME,
        VK_EXT_EXTENDED_DYNAMIC_STATE_3_EXTENSION_NAME,
        VK_KHR_MAINTENANCE_8_EXTENSION_NAME,
        VK_KHR_PUSH_DESCRIPTOR_EXTENSION_NAME,
    };

#ifdef ENG_PROFILING_ENABLED
    s_isMemoryBudgetExtEnabled = s_vkPhysDevice.IsExtensionSupported(VK_EXT_MEMORY_BUDGET_EXTENSION_NAME);

    if (s_isMemoryBudgetExtEnabled) {
        deviceExtensions.push_back(VK_EXT_MEMORY_BUDGET_EXTENSION_NAME);
    }
#endif

    VkPhysicalDeviceMaintenance8FeaturesKHR maintenance8Features = {};
    maintenance8Features.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MAINTENANCE_8_FEATURES_KHR;
    maintenance8Features.maintenance8 = VK_TRUE;

    VkPhysicalDeviceExtendedDynamicState3FeaturesEXT extendedDynStateFeatures = {};
    extendedDynStateFeatures.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTENDED_DYNAMIC_STATE_3_FEATURES_EXT;
    extendedDynStateFeatures.pNext = &maintenance8Features;
    extendedDynStateFeatures.extendedDynamicState3PolygonMode = VK_TRUE;

    VkPhysicalDeviceDescriptorBufferFeaturesEXT descBuffFeatures = {};
    descBuffFeatures.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DESCRIPTOR_BUFFER_FEATURES_EXT;
    descBuffFeatures.pNext = &extendedDynStateFeatures;
    descBuffFeatures.descriptorBuffer = VK_TRUE;
    descBuffFeatures.descriptorBufferPushDescriptors = VK_TRUE;

#ifndef ENG_BUILD_RELEASE
    descBuffFeatures.descriptorBufferCaptureReplay = VK_TRUE;
#endif

    VkPhysicalDeviceVulkan13Features features13 = {};
    features13.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES;
    features13.dynamicRendering = VK_TRUE;
    features13.synchronization2 = VK_TRUE;

    features13.pNext = &descBuffFeatures;

    VkPhysicalDeviceVulkan12Features features12 = {};
    features12.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES;
    features12.pNext = &features13;
    
    features12.samplerMirrorClampToEdge = VK_TRUE;
    features12.scalarBlockLayout = VK_TRUE;
    
    features12.bufferDeviceAddress = VK_TRUE;
#ifndef ENG_BUILD_RELEASE
    features12.bufferDeviceAddressCaptureReplay = VK_TRUE;
#endif

    features12.drawIndirectCount = VK_TRUE;

    features12.descriptorIndexing = VK_TRUE;
    features12.descriptorBindingPartiallyBound = VK_TRUE;
    features12.runtimeDescriptorArray = VK_TRUE;
    // Required by NonUniformResourceIndex in shaders: material textures/samplers, CSM maps, CSM/SDSM split buffers
    features12.shaderSampledImageArrayNonUniformIndexing = VK_TRUE;
    features12.shaderStorageBufferArrayNonUniformIndexing = VK_TRUE;

    VkPhysicalDeviceVulkan11Features features11 = {};
    features11.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES;
    features11.pNext = &features12;
    features11.shaderDrawParameters = VK_TRUE; // Enables slang internal shader variables like "SV_VertexID" etc.

    VkPhysicalDeviceFeatures2 features2 = {};
    features2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
    features2.pNext = &features11;
    features2.features.samplerAnisotropy = VK_TRUE;
    features2.features.vertexPipelineStoresAndAtomics = VK_TRUE;
    features2.features.wideLines = VK_TRUE;
    features2.features.fillModeNonSolid = VK_TRUE;
    features2.features.shaderInt64 = VK_TRUE;
    features2.features.depthBounds = VK_TRUE;
#ifdef ENG_PROFILING_ENABLED
    features2.features.pipelineStatisticsQuery = s_vkPhysDevice.GetFeatures2().features.pipelineStatisticsQuery;
#endif

    vkn::DeviceCreateInfo deviceCreateInfo = {};
    deviceCreateInfo.pPhysDevice = &s_vkPhysDevice;
    deviceCreateInfo.pSurface = &s_vkSurface;
    deviceCreateInfo.queuePriority = 1.f;
    deviceCreateInfo.extensions = deviceExtensions;
    deviceCreateInfo.pFeatures2 = &features2;

    s_vkDevice.Create(deviceCreateInfo);
    CORE_ASSERT(s_vkDevice.IsCreated());
}


static void CreateCommonStagingBuffer()
{
    vkn::AllocationInfo stagingBufAllocInfo = {};
    stagingBufAllocInfo.flags = VMA_ALLOCATION_CREATE_STRATEGY_MIN_MEMORY_BIT | VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT;
    stagingBufAllocInfo.usage = VMA_MEMORY_USAGE_AUTO_PREFER_HOST;

    vkn::BufferCreateInfo stagingBufCreateInfo = {};
    stagingBufCreateInfo.pDevice = &s_vkDevice;
    stagingBufCreateInfo.size = STAGING_BUFFER_SIZE;
    stagingBufCreateInfo.usage = VK_BUFFER_USAGE_2_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_2_TRANSFER_SRC_BIT;
    stagingBufCreateInfo.pAllocInfo = &stagingBufAllocInfo;

    s_commonStagingBuffer.Create(stagingBufCreateInfo).SetDebugName("COMMON_STAGING_BUFFER");
}


static void CreateGBufferRTs()
{
    vkn::AllocationInfo rtAllocInfo = {};
    rtAllocInfo.flags = VMA_ALLOCATION_CREATE_STRATEGY_MIN_MEMORY_BIT;
    rtAllocInfo.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;

    vkn::TextureCreateInfo rtCreateInfo = {};
    rtCreateInfo.pDevice = &s_vkDevice;
    rtCreateInfo.type = VK_IMAGE_TYPE_2D;
    rtCreateInfo.extent = VkExtent3D{s_pWnd->GetWidth(), s_pWnd->GetHeight(), 1};
    rtCreateInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    rtCreateInfo.flags = 0;
    rtCreateInfo.mipLevels = 1;
    rtCreateInfo.arrayLayers = 1;
    rtCreateInfo.samples = VK_SAMPLE_COUNT_1_BIT;
    rtCreateInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
    rtCreateInfo.pAllocInfo = &rtAllocInfo;

    VkComponentMapping mapping = { VK_COMPONENT_SWIZZLE_R, VK_COMPONENT_SWIZZLE_G, VK_COMPONENT_SWIZZLE_B, VK_COMPONENT_SWIZZLE_A };
    
    VkImageSubresourceRange subresourceRange = {};
    subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    subresourceRange.baseMipLevel = 0;
    subresourceRange.levelCount = VK_REMAINING_MIP_LEVELS;
    subresourceRange.baseArrayLayer = 0;
    subresourceRange.layerCount = VK_REMAINING_ARRAY_LAYERS;


    vkn::Texture& gbuffRT0 = s_gbufferRTs[0];
    vkn::TextureView& gbuffRT0View = s_gbufferRTViews[0];

    rtCreateInfo.format = VK_FORMAT_R8G8B8A8_SRGB;
    rtCreateInfo.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;

    gbuffRT0.Create(rtCreateInfo).SetDebugName("COMMON_GBUFFER_0");
    gbuffRT0View.Create(gbuffRT0, mapping, subresourceRange).SetDebugName("COMMON_GBUFFER_0_VIEW");


    vkn::Texture& gbuffRT1 = s_gbufferRTs[1];
    vkn::TextureView& gbuffRT1View = s_gbufferRTViews[1];

    rtCreateInfo.format = VK_FORMAT_R16G16_SFLOAT;
    rtCreateInfo.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;

    gbuffRT1.Create(rtCreateInfo).SetDebugName("COMMON_GBUFFER_1");
    gbuffRT1View.Create(gbuffRT1, mapping, subresourceRange).SetDebugName("COMMON_GBUFFER_1_VIEW");


    vkn::Texture& gbuffRT2 = s_gbufferRTs[2];
    vkn::TextureView& gbuffRT2View = s_gbufferRTViews[2];

    rtCreateInfo.format = VK_FORMAT_R8G8B8A8_UNORM;
    rtCreateInfo.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;

    gbuffRT2.Create(rtCreateInfo).SetDebugName("COMMON_GBUFFER_2");
    gbuffRT2View.Create(gbuffRT2, mapping, subresourceRange).SetDebugName("COMMON_GBUFFER_2_VIEW");


    vkn::Texture& gbuffRT3 = s_gbufferRTs[3];
    vkn::TextureView& gbuffRT3View = s_gbufferRTViews[3];

    rtCreateInfo.format = VK_FORMAT_B10G11R11_UFLOAT_PACK32;
    rtCreateInfo.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;

    gbuffRT3.Create(rtCreateInfo).SetDebugName("COMMON_GBUFFER_3");
    gbuffRT3View.Create(gbuffRT3, mapping, subresourceRange).SetDebugName("COMMON_GBUFFER_3_VIEW");
}


static void CreateColorRTs()
{
    vkn::AllocationInfo rtAllocInfo = {};
    rtAllocInfo.flags = VMA_ALLOCATION_CREATE_STRATEGY_MIN_MEMORY_BIT;
    rtAllocInfo.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;

    vkn::TextureCreateInfo rtCreateInfo = {};
    rtCreateInfo.pDevice = &s_vkDevice;
    rtCreateInfo.type = VK_IMAGE_TYPE_2D;
    rtCreateInfo.extent = VkExtent3D{s_pWnd->GetWidth(), s_pWnd->GetHeight(), 1};
    rtCreateInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    rtCreateInfo.flags = 0;
    rtCreateInfo.mipLevels = 1;
    rtCreateInfo.arrayLayers = 1;
    rtCreateInfo.samples = VK_SAMPLE_COUNT_1_BIT;
    rtCreateInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
    rtCreateInfo.pAllocInfo = &rtAllocInfo;

    VkComponentMapping mapping = { VK_COMPONENT_SWIZZLE_R, VK_COMPONENT_SWIZZLE_G, VK_COMPONENT_SWIZZLE_B, VK_COMPONENT_SWIZZLE_A };
    
    VkImageSubresourceRange subresourceRange = {};
    subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    subresourceRange.baseMipLevel = 0;
    subresourceRange.levelCount = VK_REMAINING_MIP_LEVELS;
    subresourceRange.baseArrayLayer = 0;
    subresourceRange.layerCount = VK_REMAINING_ARRAY_LAYERS;

    rtCreateInfo.format = VK_FORMAT_R8G8B8A8_UNORM;
    rtCreateInfo.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;

    s_colorRT8U.Create(rtCreateInfo).SetDebugName("COMMON_COLOR_RT_U8");
    s_colorRTView8U.Create(s_colorRT8U, mapping, subresourceRange).SetDebugName("COMMON_COLOR_RT_VIEW_U8");


    rtCreateInfo.format = VK_FORMAT_R16G16B16A16_SFLOAT;
    rtCreateInfo.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;

    s_colorRT16F.Create(rtCreateInfo).SetDebugName("COMMON_COLOR_RT_16F");
    s_colorRTView16F.Create(s_colorRT16F, mapping, subresourceRange).SetDebugName("COMMON_COLOR_RT_VIEW_16F");


    ImmediateSubmitQueue(s_vkDevice.GetQueue(), [&](vkn::CmdBuffer& cmdBuffer){
        cmdBuffer.BeginBarrierList()
            .AddTextureBarrier(
                s_colorRT16F, 
                VK_IMAGE_LAYOUT_GENERAL, 
                VK_PIPELINE_STAGE_2_NONE, 
                VK_ACCESS_2_NONE, 
                VK_IMAGE_ASPECT_COLOR_BIT)
        .Push();
    });
}


static void CreateDepthRT()
{
    vkn::AllocationInfo rtAllocInfo = {};
    rtAllocInfo.flags = VMA_ALLOCATION_CREATE_STRATEGY_MIN_MEMORY_BIT;
    rtAllocInfo.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;

    vkn::TextureCreateInfo rtCreateInfo = {};
    rtCreateInfo.pDevice = &s_vkDevice;
    rtCreateInfo.type = VK_IMAGE_TYPE_2D;
    rtCreateInfo.extent = VkExtent3D{s_pWnd->GetWidth(), s_pWnd->GetHeight(), 1};
    rtCreateInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    rtCreateInfo.flags = 0;
    rtCreateInfo.mipLevels = 1;
    rtCreateInfo.arrayLayers = 1;
    rtCreateInfo.samples = VK_SAMPLE_COUNT_1_BIT;
    rtCreateInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
    rtCreateInfo.pAllocInfo = &rtAllocInfo;

    VkComponentMapping mapping = { VK_COMPONENT_SWIZZLE_R, VK_COMPONENT_SWIZZLE_G, VK_COMPONENT_SWIZZLE_B, VK_COMPONENT_SWIZZLE_A };
    
    VkImageSubresourceRange subresourceRange = {};
    subresourceRange.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
    subresourceRange.baseMipLevel = 0;
    subresourceRange.levelCount = VK_REMAINING_MIP_LEVELS;
    subresourceRange.baseArrayLayer = 0;
    subresourceRange.layerCount = VK_REMAINING_ARRAY_LAYERS;

    rtCreateInfo.format = VK_FORMAT_D32_SFLOAT;
    rtCreateInfo.usage = 
        VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | 
        VK_IMAGE_USAGE_SAMPLED_BIT | 
        VK_IMAGE_USAGE_TRANSFER_SRC_BIT | 
        VK_IMAGE_USAGE_TRANSFER_DST_BIT;

    s_depthRT.Create(rtCreateInfo).SetDebugName("COMMON_DEPTH_RT");    
    s_depthRTView.Create(s_depthRT, mapping, subresourceRange).SetDebugName("COMMON_DEPTH_RT_VIEW");


    vkn::TextureViewCreateInfo depthColorViewCreateInfo = {};
    depthColorViewCreateInfo.pOwner = &s_depthRT;
    depthColorViewCreateInfo.type = s_depthRTView.GetType();
    depthColorViewCreateInfo.format = rtCreateInfo.format;
    depthColorViewCreateInfo.components = { VK_COMPONENT_SWIZZLE_R, VK_COMPONENT_SWIZZLE_G, VK_COMPONENT_SWIZZLE_B, VK_COMPONENT_SWIZZLE_A };
    depthColorViewCreateInfo.subresourceRange.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
    depthColorViewCreateInfo.subresourceRange.baseMipLevel = 0;
    depthColorViewCreateInfo.subresourceRange.levelCount = VK_REMAINING_MIP_LEVELS;
    depthColorViewCreateInfo.subresourceRange.baseArrayLayer = 0;
    depthColorViewCreateInfo.subresourceRange.layerCount = VK_REMAINING_ARRAY_LAYERS;

    s_depthRTColorView.Create(depthColorViewCreateInfo).SetDebugName("COMMON_DEPTH_RT_COLOR_VIEW");

    ImmediateSubmitQueue(s_vkDevice.GetQueue(), [&](vkn::CmdBuffer& cmdBuffer) {
        cmdBuffer
            .BeginBarrierList()
                .AddTextureBarrier(
                    s_depthRT, 
                    VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 
                    VK_PIPELINE_STAGE_2_TRANSFER_BIT, 
                    VK_ACCESS_2_TRANSFER_WRITE_BIT, 
                    VK_IMAGE_ASPECT_DEPTH_BIT)
            .Push();

        vkn::TextureClearInfo clear = {};

    #ifdef ENG_REVERSED_Z
        clear.depth = 0.f;
    #else
        clear.depth = 1.f;
    #endif

        vkn::TextureClearRange range = {};
        range.baseMipLevel = 0;
        range.levelCount = 1;
        range.baseArrayLayer = 0;
        range.layerCount = 1;

        cmdBuffer.CmdClearTexture(s_depthRT, clear, range);
    });
}


static void CreateHZB(
    uint32_t width, uint32_t height,
    std::string_view name,
    vkn::Texture& hzb, 
    vkn::TextureView& hzbView, 
    std::vector<vkn::TextureView>& hzbMipViews
) {
    const VkExtent3D extent = {width, height, 1};

    const uint32_t mipsCount = glm::floor(glm::log2((float)glm::max(extent.width, extent.height))) + 1;
    CORE_ASSERT(mipsCount <= COMMON_HZB_MAX_MIP_COUNT);

    vkn::AllocationInfo rtAllocInfo = {};
    rtAllocInfo.flags = VMA_ALLOCATION_CREATE_STRATEGY_MIN_MEMORY_BIT;
    rtAllocInfo.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;

    vkn::TextureCreateInfo rtCreateInfo = {};
    rtCreateInfo.pDevice = &s_vkDevice;
    rtCreateInfo.type = VK_IMAGE_TYPE_2D;
    rtCreateInfo.extent = extent;
    rtCreateInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    rtCreateInfo.flags = 0;
    rtCreateInfo.arrayLayers = 1;
    rtCreateInfo.samples = VK_SAMPLE_COUNT_1_BIT;
    rtCreateInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
    rtCreateInfo.pAllocInfo = &rtAllocInfo;

    rtCreateInfo.format = VK_FORMAT_R32_SFLOAT;
    rtCreateInfo.usage = 
        VK_IMAGE_USAGE_SAMPLED_BIT | 
        VK_IMAGE_USAGE_STORAGE_BIT |
        VK_IMAGE_USAGE_TRANSFER_SRC_BIT | 
        VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    rtCreateInfo.mipLevels = mipsCount;

    hzb.Create(rtCreateInfo).SetDebugName(name);

    VkComponentMapping mapping = { VK_COMPONENT_SWIZZLE_R, VK_COMPONENT_SWIZZLE_G, VK_COMPONENT_SWIZZLE_B, VK_COMPONENT_SWIZZLE_A };

    VkImageSubresourceRange subresourceRange = {};
    subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    subresourceRange.baseMipLevel = 0;
    subresourceRange.levelCount = VK_REMAINING_MIP_LEVELS;
    subresourceRange.baseArrayLayer = 0;
    subresourceRange.layerCount = VK_REMAINING_ARRAY_LAYERS;

    hzbView.Create(hzb, mapping, subresourceRange).SetDebugName("%s_VIEW", name.data());
    
    hzbMipViews.resize(mipsCount);

    subresourceRange.levelCount = 1;
    
    for (uint32_t mip = 0; mip < mipsCount; ++mip) {
        subresourceRange.baseMipLevel = mip;

        hzbMipViews[mip].Create(hzb, mapping, subresourceRange).SetDebugName("%s_MIP_VIEW_%u", name.data(), mip);
    }
}


static void CreateDepthReductionBuffers(const vkn::Texture& depthTexture)
{
    const uint32_t pixCount = depthTexture.GetSizeX() * depthTexture.GetSizeY();
    const uint32_t buffSize0 = glm::max(math::CeilDiv(pixCount, DEPTH_REDUCTION_CS_GROUP_SIZE), 1u);

    s_depthReductionBuffers[0]
        .CreateStorageBuffer<glm::float2>(&s_vkDevice, buffSize0, VK_BUFFER_USAGE_2_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_2_TRANSFER_DST_BIT)
        .SetDebugName("DEPTH_REDUCTION_PRIMARY_BUFFER");
    
    if (buffSize0 > 1) {
        const uint32_t buffSize1 = math::CeilDiv(buffSize0, DEPTH_REDUCTION_CS_GROUP_SIZE);

        s_depthReductionBuffers[1]
            .CreateStorageBuffer<glm::float2>(&s_vkDevice, buffSize1, VK_BUFFER_USAGE_2_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_2_TRANSFER_DST_BIT)
            .SetDebugName("DEPTH_REDUCTION_SCRATCH_BUFFER");
    }
}


static void CreateDynamicRenderTargets()
{
    CreateGBufferRTs();
    CreateColorRTs();
    CreateDepthRT();

    CreateHZB(
        std::bit_floor(s_pWnd->GetWidth()),
        std::bit_floor(s_pWnd->GetHeight()),
        "COMMON_HZB",
        s_mainCamResources.cullResources.hzb, 
        s_mainCamResources.cullResources.hzbView, 
        s_mainCamResources.cullResources.hzbMipViews
    );

    CreateDepthReductionBuffers(s_depthRT);
}


static void DestroyDynamicRenderTargets()
{
    for (size_t i = 0; i < GBUFFER_RT_COUNT; ++i) {
        s_gbufferRTViews[i].Destroy();
        s_gbufferRTs[i].Destroy();
    }

    s_depthRTColorView.Destroy();
    s_depthRTView.Destroy();
    s_depthRT.Destroy();

    s_colorRTView16F.Destroy();
    s_colorRT16F.Destroy();

    s_colorRTView8U.Destroy();
    s_colorRT8U.Destroy();

    for (vkn::TextureView& mip : s_mainCamResources.cullResources.hzbMipViews) {
        mip.Destroy();
    }
    s_mainCamResources.cullResources.hzbView.Destroy();
    s_mainCamResources.cullResources.hzb.Destroy();

    for (vkn::Buffer& buffer : s_depthReductionBuffers) {
        buffer.Destroy();
    }
}


static void ResizeDynamicRenderTargets()
{
    DestroyDynamicRenderTargets();
    CreateDynamicRenderTargets();
}


static void GenerateTextureMipmaps(vkn::CmdBuffer& cmdBuffer, vkn::Texture& texture, uint32_t layerIdx = 0, VkFilter filter = VK_FILTER_LINEAR)
{
    const uint32_t mipCount = texture.GetMipCount();

    if (mipCount <= 1) {
        return;
    }

    static constexpr uint32_t passColor = 0x0;

    const std::string_view texName = texture.GetDebugName();

    TM_MARKER_C_FMT(passColor, "\'%s\' Mip Gen (Layer: %u)", texName.data(), layerIdx);
    TM_GPU_MARKER_C_FMT(cmdBuffer, passColor, "\'%s\' Mip Gen (Layer: %u)", texName.data(), layerIdx);

    CORE_ASSERT(layerIdx < texture.GetLayerCount());

    int32_t mipWidth  = texture.GetSizeX();
    int32_t mipHeight = texture.GetSizeY();

    for (uint32_t mip = 1; mip < mipCount; ++mip) {
        TM_MARKER_C_FMT(passColor, "Mip_%u", mip);
        TM_GPU_MARKER_C_FMT(cmdBuffer, passColor, "Mip_%u", mip);

        cmdBuffer.BeginBarrierList()
            .AddTextureBarrier(
                texture, 
                VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, 
                VK_PIPELINE_STAGE_2_TRANSFER_BIT, 
                VK_ACCESS_2_TRANSFER_READ_BIT, 
                VK_IMAGE_ASPECT_COLOR_BIT, 
                mip - 1, 
                1, 
                layerIdx, 
                1)
            .AddTextureBarrier(
                texture, 
                VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 
                VK_PIPELINE_STAGE_2_TRANSFER_BIT, 
                VK_ACCESS_2_TRANSFER_WRITE_BIT, 
                VK_IMAGE_ASPECT_COLOR_BIT, 
                mip, 
                1, 
                layerIdx, 
                1)
        .Push();

        vkn::TextureBlitInfo blit = {};
        blit.srcSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        blit.srcSubresource.mipLevel = mip - 1;
        blit.srcSubresource.baseArrayLayer = layerIdx;
        blit.srcSubresource.layerCount = 1;
        blit.srcOffsets[1] = { mipWidth, mipHeight, 1 };

        blit.dstSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        blit.dstSubresource.mipLevel = mip;
        blit.dstSubresource.baseArrayLayer = layerIdx;
        blit.dstSubresource.layerCount = 1;
        blit.dstOffsets[1] = { mipWidth  > 1 ? mipWidth  / 2 : 1, mipHeight > 1 ? mipHeight / 2 : 1, 1 };

        cmdBuffer.CmdBlitTexture(texture, texture, blit, filter);

        if (mipWidth > 1) {
            mipWidth /= 2;
        }

        if (mipHeight > 1) {
            mipHeight /= 2;
        }
    }

    // Add this barrier to get all mips in same VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL layout
    cmdBuffer
        .BeginBarrierList()
            .AddTextureBarrier(
                texture, 
                VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, 
                VK_PIPELINE_STAGE_2_TRANSFER_BIT, 
                VK_ACCESS_2_TRANSFER_READ_BIT, 
                VK_IMAGE_ASPECT_COLOR_BIT, 
                mipCount - 1, 
                1, 
                layerIdx, 
                1)
        .Push();
}


using SkyboxFacesLoadData = std::array<TextureLoadData, CUBEMAP_FACE_COUNT>;

static SkyboxFacesLoadData LoadSkyboxFaces(std::span<const fs::path> faceDataPaths)
{
    TM_MARKER_C(0x8b008b, "LoadSkyboxFaces");

    eng::Timer timer;

    CORE_ASSERT(faceDataPaths.size() == CUBEMAP_FACE_COUNT);

    SkyboxFacesLoadData faceLoadDatas = {};

    std::transform(std::execution::par, faceDataPaths.begin(), faceDataPaths.end(), faceLoadDatas.begin(), [](const fs::path& path) {
        TextureLoadData faceData = {};
        faceData.Load(path, false);
        faceData.SetName(path.filename().string());

        CORE_ASSERT_MSG(faceData.IsLoaded(), "Skybox face \'%s\' data is not loaded", path.string().c_str());

        return faceData;
    });

    CORE_LOG_INFO("Skybox faces loading finished: %f ms", timer.End().GetDuration<float, std::milli>());

    return faceLoadDatas;
}


static void CreateSkybox(const SkyboxFacesLoadData& faceLoadDatas)
{
    TM_MARKER_C(0x8b008b, "CreateSkybox");

    eng::Timer timer;

    const uint32_t faceWidth = faceLoadDatas[0].GetWidth();
    const uint32_t faceHeight = faceLoadDatas[0].GetHeight();
    const uint32_t mipsCount = faceLoadDatas[0].GetMipsCount();
    const VkFormat format = faceLoadDatas[0].GetFormat();

#ifdef ENG_ASSERT_ENABLED
    for (const TextureLoadData& data : faceLoadDatas) {
        CORE_ASSERT_MSG(faceWidth == data.GetWidth(), "Skybox face \'%s\' width is not the same as others", data.GetName());
        CORE_ASSERT_MSG(faceHeight == data.GetHeight(), "Skybox face \'%s\' height is not the same as others", data.GetName());
        CORE_ASSERT_MSG(format == data.GetFormat(), "Skybox face \'%s\' format is not the same as others", data.GetName());
        CORE_ASSERT_MSG(mipsCount == data.GetMipsCount(), "Skybox face \'%s\' mip count is not the same as others", data.GetName());
    }
#endif

    vkn::AllocationInfo allocInfo = {};
    allocInfo.flags = VMA_ALLOCATION_CREATE_STRATEGY_MIN_MEMORY_BIT;
    allocInfo.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;

    vkn::TextureCreateInfo createInfo = {};
    createInfo.pDevice = &s_vkDevice;
    createInfo.type = VK_IMAGE_TYPE_2D;
    createInfo.extent = { faceWidth, faceHeight, 1 };
    createInfo.format = format;
    createInfo.usage = VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_STORAGE_BIT; 
    createInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    createInfo.flags = VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT;
    createInfo.mipLevels = mipsCount;
    createInfo.arrayLayers = CUBEMAP_FACE_COUNT;
    createInfo.samples = VK_SAMPLE_COUNT_1_BIT;
    createInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
    createInfo.pAllocInfo = &allocInfo;

    s_skyboxTexture.Create(createInfo).SetDebugName("COMMON_SKY_BOX");
    
    vkn::TextureViewCreateInfo viewCreateInfo = {};
    viewCreateInfo.pOwner = &s_skyboxTexture;
    viewCreateInfo.type = VK_IMAGE_VIEW_TYPE_CUBE;
    viewCreateInfo.format = format;
    viewCreateInfo.components = { VK_COMPONENT_SWIZZLE_R, VK_COMPONENT_SWIZZLE_G, VK_COMPONENT_SWIZZLE_B, VK_COMPONENT_SWIZZLE_A };
    viewCreateInfo.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    viewCreateInfo.subresourceRange.baseMipLevel = 0;
    viewCreateInfo.subresourceRange.levelCount = VK_REMAINING_MIP_LEVELS;
    viewCreateInfo.subresourceRange.baseArrayLayer = 0;
    viewCreateInfo.subresourceRange.layerCount = VK_REMAINING_ARRAY_LAYERS;

    s_skyboxTextureView.Create(viewCreateInfo).SetDebugName("COMMON_SKY_BOX_VIEW");

    for (size_t i = 0; i < CUBEMAP_FACE_COUNT; ++i) {
        const TextureLoadData& loadData = faceLoadDatas[i];

        UploadViaStaging(loadData.GetData(), loadData.GetMemorySize(), [&](vkn::CmdBuffer& cmdBuffer) {
            cmdBuffer
                .BeginBarrierList()
                    .AddTextureBarrier(
                        s_skyboxTexture, 
                        VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 
                        VK_PIPELINE_STAGE_2_TRANSFER_BIT, 
                        VK_ACCESS_2_TRANSFER_WRITE_BIT, 
                        VK_IMAGE_ASPECT_COLOR_BIT, 
                        0, 
                        1)
                .Push();

            const uint32_t faceIdx = i;

            vkn::BufferToTextureCopyInfo copyInfo = {};
            copyInfo.texSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
            copyInfo.texSubresource.mipLevel = 0;
            copyInfo.texSubresource.baseArrayLayer = faceIdx;
            copyInfo.texSubresource.layerCount = 1;
            copyInfo.texExtent = s_skyboxTexture.GetSize();

            cmdBuffer.CmdCopyBuffer(s_commonStagingBuffer, s_skyboxTexture, copyInfo);
        });
    }

    ImmediateSubmitQueue(s_vkDevice.GetQueue(), [&](vkn::CmdBuffer& cmdBuffer) {
        for (uint32_t layerIdx = 0; layerIdx < s_skyboxTexture.GetLayerCount(); ++layerIdx) {
            GenerateTextureMipmaps(cmdBuffer, s_skyboxTexture, layerIdx);
        }

        cmdBuffer
            .BeginBarrierList()
                .AddTextureBarrier(
                    s_skyboxTexture, 
                    VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, 
                    VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, 
                    VK_ACCESS_2_SHADER_READ_BIT,
                    VK_IMAGE_ASPECT_COLOR_BIT)
            .Push();
    });

    CORE_LOG_INFO("Skybox GPU upload finished: %f ms", timer.End().GetDuration<float, std::milli>());
}


static void CreateSyncObjects()
{
    const uint32_t swapchainImageCount = s_vkSwapchain.GetTextureCount();

    s_renderFinishedSemaphores.resize(swapchainImageCount);
    for (uint32_t i = 0; i < swapchainImageCount; ++i) {
        s_renderFinishedSemaphores[i].Create(&s_vkDevice).SetDebugName("RND_FINISH_SEMAPHORE_%u", i);
    }
    s_presentFinishedSemaphore.Create(&s_vkDevice).SetDebugName("PRESENT_FINISH_SEMAPHORE");

    s_renderFinishedFence.Create(&s_vkDevice).SetDebugName("RND_FINISH_FENCE");
}


static void CreateIBLResources()
{
    vkn::AllocationInfo allocInfo = {};
    allocInfo.flags = VMA_ALLOCATION_CREATE_STRATEGY_MIN_MEMORY_BIT;
    allocInfo.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;

    {
        vkn::TextureCreateInfo createInfo = {};
        createInfo.pDevice = &s_vkDevice;
        createInfo.type = VK_IMAGE_TYPE_2D;
        createInfo.extent = { COMMON_IRRADIANCE_MAP_SIZE.x, COMMON_IRRADIANCE_MAP_SIZE.y, 1 };
        createInfo.format = s_skyboxTexture.GetFormat();
        createInfo.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_STORAGE_BIT; 
        createInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        createInfo.flags = VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT;
        createInfo.mipLevels = 1;
        createInfo.arrayLayers = CUBEMAP_FACE_COUNT;
        createInfo.samples = VK_SAMPLE_COUNT_1_BIT;
        createInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
        createInfo.pAllocInfo = &allocInfo;
    
        s_irradianceMapTexture.Create(createInfo).SetDebugName("COMMON_IRRADIANCE_MAP");
    }

    {
        vkn::TextureCreateInfo createInfo = {};
        createInfo.pDevice = &s_vkDevice;
        createInfo.type = VK_IMAGE_TYPE_2D;
        createInfo.extent = { COMMON_PREFILTERED_ENV_MAP_SIZE.x, COMMON_PREFILTERED_ENV_MAP_SIZE.y, 1 };
        createInfo.format = s_skyboxTexture.GetFormat();
        createInfo.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_STORAGE_BIT; 
        createInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        createInfo.flags = VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT;
        createInfo.mipLevels = COMMON_PREFILTERED_ENV_MAP_MIPS_COUNT;
        createInfo.arrayLayers = CUBEMAP_FACE_COUNT;
        createInfo.samples = VK_SAMPLE_COUNT_1_BIT;
        createInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
        createInfo.pAllocInfo = &allocInfo;
        
        s_prefilteredEnvMapTexture.Create(createInfo).SetDebugName("COMMON_PREFILTERED_ENV_MAP");
    }

    {
        vkn::TextureCreateInfo createInfo = {};
        createInfo.pDevice = &s_vkDevice;
        createInfo.type = VK_IMAGE_TYPE_2D;
        createInfo.extent = { COMMON_BRDF_INTEGRATION_LUT_SIZE.x, COMMON_BRDF_INTEGRATION_LUT_SIZE.y, 1 };
        createInfo.format = VK_FORMAT_R16G16_SFLOAT;
        createInfo.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_STORAGE_BIT;
        createInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        createInfo.mipLevels = 1;
        createInfo.arrayLayers = 1;
        createInfo.samples = VK_SAMPLE_COUNT_1_BIT;
        createInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
        createInfo.pAllocInfo = &allocInfo;

        s_brdfLUTTexture.Create(createInfo).SetDebugName("COMMON_BRDF_LUT");
    }

    {
        vkn::TextureViewCreateInfo viewCreateInfo = {};
        viewCreateInfo.pOwner = &s_irradianceMapTexture;
        viewCreateInfo.type = VK_IMAGE_VIEW_TYPE_CUBE;
        viewCreateInfo.format = s_skyboxTexture.GetFormat();
        viewCreateInfo.components = { VK_COMPONENT_SWIZZLE_R, VK_COMPONENT_SWIZZLE_G, VK_COMPONENT_SWIZZLE_B, VK_COMPONENT_SWIZZLE_A };
        viewCreateInfo.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        viewCreateInfo.subresourceRange.baseMipLevel = 0;
        viewCreateInfo.subresourceRange.levelCount = VK_REMAINING_MIP_LEVELS;
        viewCreateInfo.subresourceRange.baseArrayLayer = 0;
        viewCreateInfo.subresourceRange.layerCount = VK_REMAINING_ARRAY_LAYERS;
    
        s_irradianceMapTextureView.Create(viewCreateInfo).SetDebugName("COMMON_IRRADIANCE_MAP_VIEW");
    }

    {
        vkn::TextureViewCreateInfo viewCreateInfo = {};
        viewCreateInfo.pOwner = &s_irradianceMapTexture;
        viewCreateInfo.type = VK_IMAGE_VIEW_TYPE_2D_ARRAY;
        viewCreateInfo.format = s_skyboxTexture.GetFormat();
        viewCreateInfo.components = { VK_COMPONENT_SWIZZLE_R, VK_COMPONENT_SWIZZLE_G, VK_COMPONENT_SWIZZLE_B, VK_COMPONENT_SWIZZLE_A };
        viewCreateInfo.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        viewCreateInfo.subresourceRange.baseMipLevel = 0;
        viewCreateInfo.subresourceRange.levelCount = VK_REMAINING_MIP_LEVELS;
        viewCreateInfo.subresourceRange.baseArrayLayer = 0;
        viewCreateInfo.subresourceRange.layerCount = VK_REMAINING_ARRAY_LAYERS;
        
        s_irradianceMapTextureViewRW.Create(viewCreateInfo).SetDebugName("COMMON_IRRADIANCE_MAP_VIEW_RW");
    }

    {
        vkn::TextureViewCreateInfo viewCreateInfo = {};
        viewCreateInfo.pOwner = &s_prefilteredEnvMapTexture;
        viewCreateInfo.type = VK_IMAGE_VIEW_TYPE_CUBE;
        viewCreateInfo.format = s_skyboxTexture.GetFormat();
        viewCreateInfo.components = { VK_COMPONENT_SWIZZLE_R, VK_COMPONENT_SWIZZLE_G, VK_COMPONENT_SWIZZLE_B, VK_COMPONENT_SWIZZLE_A };
        viewCreateInfo.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        viewCreateInfo.subresourceRange.baseMipLevel = 0;
        viewCreateInfo.subresourceRange.levelCount = COMMON_PREFILTERED_ENV_MAP_MIPS_COUNT;
        viewCreateInfo.subresourceRange.baseArrayLayer = 0;
        viewCreateInfo.subresourceRange.layerCount = CUBEMAP_FACE_COUNT;
        
        s_prefilteredEnvMapTextureView.Create(viewCreateInfo).SetDebugName("COMMON_PREFILTERED_ENV_MAP_VIEW");
    }
    
    {
        vkn::TextureViewCreateInfo viewCreateInfo = {};
        viewCreateInfo.pOwner = &s_prefilteredEnvMapTexture;
        viewCreateInfo.type = VK_IMAGE_VIEW_TYPE_2D;
        viewCreateInfo.format = s_skyboxTexture.GetFormat();
        viewCreateInfo.components = { VK_COMPONENT_SWIZZLE_R, VK_COMPONENT_SWIZZLE_G, VK_COMPONENT_SWIZZLE_B, VK_COMPONENT_SWIZZLE_A };
        viewCreateInfo.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;

        for (uint32_t mip = 0; mip < COMMON_PREFILTERED_ENV_MAP_MIPS_COUNT; ++mip) {
            viewCreateInfo.subresourceRange.baseMipLevel = mip;
            viewCreateInfo.subresourceRange.levelCount = 1;

            for (uint32_t layer = 0; layer < CUBEMAP_FACE_COUNT; ++layer) {
                viewCreateInfo.subresourceRange.baseArrayLayer = layer;
                viewCreateInfo.subresourceRange.layerCount = 1;

                vkn::TextureView& mipView = s_prefilteredEnvMapTextureViewRWs[mip][layer];
                mipView.Create(viewCreateInfo).SetDebugName("COMMON_PREFILTERED_ENV_MAP_VIEW_RW_LAYER_%u_MIP_%u", layer, mip);
            }
        }
    }

    {
        vkn::TextureViewCreateInfo viewCreateInfo = {};
        viewCreateInfo.pOwner = &s_brdfLUTTexture;
        viewCreateInfo.type = VK_IMAGE_VIEW_TYPE_2D;
        viewCreateInfo.format = s_brdfLUTTexture.GetFormat();
        viewCreateInfo.components = { VK_COMPONENT_SWIZZLE_R, VK_COMPONENT_SWIZZLE_G, VK_COMPONENT_SWIZZLE_B, VK_COMPONENT_SWIZZLE_A };
        viewCreateInfo.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        viewCreateInfo.subresourceRange.baseMipLevel = 0;
        viewCreateInfo.subresourceRange.levelCount = VK_REMAINING_MIP_LEVELS;
        viewCreateInfo.subresourceRange.baseArrayLayer = 0;
        viewCreateInfo.subresourceRange.layerCount = VK_REMAINING_ARRAY_LAYERS;
        
        s_brdfLUTTextureView.Create(viewCreateInfo).SetDebugName("COMMON_BRDF_LUT_VIEW");
    }

    {
        vkn::TextureViewCreateInfo viewCreateInfo = {};
        viewCreateInfo.pOwner = &s_brdfLUTTexture;
        viewCreateInfo.type = VK_IMAGE_VIEW_TYPE_2D;
        viewCreateInfo.format = s_brdfLUTTexture.GetFormat();
        viewCreateInfo.components = { VK_COMPONENT_SWIZZLE_R, VK_COMPONENT_SWIZZLE_G, VK_COMPONENT_SWIZZLE_B, VK_COMPONENT_SWIZZLE_A };
        viewCreateInfo.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        viewCreateInfo.subresourceRange.baseMipLevel = 0;
        viewCreateInfo.subresourceRange.levelCount = VK_REMAINING_MIP_LEVELS;
        viewCreateInfo.subresourceRange.baseArrayLayer = 0;
        viewCreateInfo.subresourceRange.layerCount = VK_REMAINING_ARRAY_LAYERS;
        
        s_brdfLUTTextureViewRW.Create(viewCreateInfo).SetDebugName("COMMON_BRDF_LUT_VIEW_RW");
    }
}


static void CreateDbgDrawResources()
{
#ifdef ENG_DEBUG_DRAW_ENABLED
    s_dbgLineDataCPU.reserve(MAX_DBG_LINE_COUNT);
    s_dbgLineDataGPU
        .CreateStorageBuffer<GPU_DbgLineData>(&s_vkDevice, MAX_DBG_LINE_COUNT, 0u, VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT)
        .SetDebugName("DBG_DRAW_LINE_DATA_BUFFER");


    s_dbgLineVertexDataCPU.reserve(DBG_LINE_VERTEX_BUFFER_SIZE_UI);
    s_dbgLineVertexDataGPU
        .CreateStorageBuffer(&s_vkDevice, DBG_LINE_VERTEX_BUFFER_SIZE, 0u, VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT)
        .SetDebugName("DBG_DRAW_LINE_VERT_BUFFER");
    

    s_dbgTriangleDataCPU.reserve(MAX_DBG_TRIANGLE_COUNT);
    s_dbgTriangleDataGPU
        .CreateStorageBuffer<GPU_DbgTriangleData>(&s_vkDevice, MAX_DBG_TRIANGLE_COUNT, 0u, VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT)
        .SetDebugName("DBG_DRAW_TRIANGLE_DATA_BUFFER");
    

    s_dbgTriangleVertexDataCPU.reserve(DBG_TRIANGLE_VERTEX_BUFFER_SIZE_UI);
    s_dbgTriangleVertexDataGPU
        .CreateStorageBuffer(&s_vkDevice, DBG_TRIANGLE_VERTEX_BUFFER_SIZE, 0u, VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT)
        .SetDebugName("DBG_DRAW_TRIANGLE_VERT_BUFFER");
#endif
}


static bool LoadShaderSpirVCode(const fs::path& path, std::vector<uint8_t>& buffer)
{
    const fs::path fullPath = fs::absolute(path);

    if (!eng::ReadFile(buffer, fullPath)) {
        return false;
    }

    VK_ASSERT_MSG(buffer.size() % sizeof(uint32_t) == 0, "Size of SPIR-V byte code of %s must be multiple of %zu", fullPath.string().c_str(), sizeof(uint32_t));

    return true;
}


static vkn::DescriptorSetLayout& GetDescriptorSetLayout(DescSetLayoutID ID)
{
    return s_passDescSetLayouts[ID];
}


static vkn::PSOLayout& GetPSOLayout(PassID ID)
{
    return s_PSOLayouts[ID];
}


static vkn::PSO& GetPSO(PassID ID)
{
    return s_PSOs[ID];
}


static void CreateCommonDescriptorSetLayout()
{
    vkn::DescriptorSetLayoutCreateInfo createInfo = {};

    createInfo.pDevice = &s_vkDevice;
    createInfo.flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_DESCRIPTOR_BUFFER_BIT_EXT;

    std::array descriptors = {
        vkn::DescriptorInfo::Create(COMMON_SAMPLERS_DESCRIPTOR_SLOT, VK_DESCRIPTOR_TYPE_SAMPLER, SMP_ID_COUNT, VK_SHADER_STAGE_ALL),
        vkn::DescriptorInfo::Create(COMMON_CMP_SAMPLERS_DESCRIPTOR_SLOT, VK_DESCRIPTOR_TYPE_SAMPLER, CMP_SMP_ID_COUNT, VK_SHADER_STAGE_ALL),
        vkn::DescriptorInfo::Create(COMMON_NAIN_CAM_DATA_CB_DESCRIPTOR_SLOT, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, VK_SHADER_STAGE_ALL),
        vkn::DescriptorInfo::Create(COMMON_CB_DESCRIPTOR_SLOT, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, VK_SHADER_STAGE_ALL),
        vkn::DescriptorInfo::Create(COMMON_DBG_CB_DESCRIPTOR_SLOT, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, VK_SHADER_STAGE_ALL),
        vkn::DescriptorInfo::Create(COMMON_GEOM_STREAMS_DESCRIPTOR_SLOT, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, COMMON_GEOM_STREAM_COUNT, VK_SHADER_STAGE_VERTEX_BIT),
        vkn::DescriptorInfo::Create(COMMON_MESH_LOD_BUFFER_DESCRIPTOR_SLOT, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_ALL),
        vkn::DescriptorInfo::Create(COMMON_MESH_BUFFER_DESCRIPTOR_SLOT, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_ALL),
        vkn::DescriptorInfo::Create(COMMON_MATERIALS_DESCRIPTOR_SLOT, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_ALL),
        vkn::DescriptorInfo::Create(COMMON_MTL_TEXTURES_DESCRIPTOR_SLOT, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, COMMON_MATERIAL_TEXTURES_COUNT, VK_SHADER_STAGE_FRAGMENT_BIT),
        vkn::DescriptorInfo::Create(COMMON_MTL_SAMPLERS_DESCRIPTOR_SLOT, VK_DESCRIPTOR_TYPE_SAMPLER, GPU_GeomMatTex::MAX_SMP_COUNT, VK_SHADER_STAGE_FRAGMENT_BIT),
        vkn::DescriptorInfo::Create(COMMON_INST_BUFFER_DESCRIPTOR_SLOT, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_ALL),
        vkn::DescriptorInfo::Create(COMMON_DEPTH_DESCRIPTOR_SLOT, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1, VK_SHADER_STAGE_ALL),
        vkn::DescriptorInfo::Create(COMMON_HZB_DESCRIPTOR_SLOT, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1, VK_SHADER_STAGE_ALL),
    };

    createInfo.descriptorInfos = descriptors;

    vkn::DescriptorSetLayout& layout = GetDescriptorSetLayout(DESC_SET_LAYOUT_ID_COMMON);

    layout.Create(createInfo).SetDebugName("DESC_SET_LAYOUT_%s", DESC_SET_LAYOUT_DBG_NAME[DESC_SET_LAYOUT_ID_COMMON]);
}


static void CreateGeomCullingDescriptorSetLayout()
{
    vkn::DescriptorSetLayoutCreateInfo createInfo = {};

    createInfo.pDevice = &s_vkDevice;
    createInfo.flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_DESCRIPTOR_BUFFER_BIT_EXT | VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT;

    std::array descriptors = {
        vkn::DescriptorInfo::Create(GEOM_CULL_CAM_DATA_CB_DESCRIPTOR_SLOT, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT),
        vkn::DescriptorInfo::Create(GEOM_CULL_HZB_DESCRIPTOR_SLOT, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT),
        vkn::DescriptorInfo::Create(GEOM_CULL_VIS_INST_SORT_KEYS_DESCRIPTOR_SLOT, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT),
        vkn::DescriptorInfo::Create(GEOM_CULL_VIS_INST_IDS_DESCRIPTOR_SLOT, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT),
        vkn::DescriptorInfo::Create(GEOM_CULL_VIS_INST_COUNTER_DESCRIPTOR_SLOT, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT),
    #ifdef ENG_BUILD_DEBUG
        vkn::DescriptorInfo::Create(GEOM_CULL_DBG_CULL_INST_DATA_DESCRIPTOR_SLOT, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT),
    #endif
    };

    createInfo.descriptorInfos = descriptors;

    vkn::DescriptorSetLayout& layout = GetDescriptorSetLayout(DESC_SET_LAYOUT_ID_GEOM_CULLING);

    layout.Create(createInfo).SetDebugName("DESC_SET_LAYOUT_%s", DESC_SET_LAYOUT_DBG_NAME[DESC_SET_LAYOUT_ID_GEOM_CULLING]);
}


static void CreateGeomSortingDescriptorSetLayout()
{
    vkn::DescriptorSetLayoutCreateInfo createInfo = {};

    createInfo.pDevice = &s_vkDevice;
    createInfo.flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_DESCRIPTOR_BUFFER_BIT_EXT | VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT;

    std::array descriptors = {
        vkn::DescriptorInfo::Create(GEOM_SORT_KEY_BUFFER_SRC_DESCRIPTOR_SLOT, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT),
        vkn::DescriptorInfo::Create(GEOM_SORT_KEY_BUFFER_DST_DESCRIPTOR_SLOT, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT),
        vkn::DescriptorInfo::Create(GEOM_SORT_INST_ID_BUFFER_SRC_DESCRIPTOR_SLOT, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT),
        vkn::DescriptorInfo::Create(GEOM_SORT_INST_ID_BUFFER_DST_DESCRIPTOR_SLOT, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT),
        vkn::DescriptorInfo::Create(GEOM_SORT_VIS_INST_COUNT_DESCRIPTOR_SLOT, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT),
        vkn::DescriptorInfo::Create(GEOM_SORT_BUCKET_OFFSETS_DESCRIPTOR_SLOT, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT),
        vkn::DescriptorInfo::Create(GEOM_SORT_BUCKET_BASES_DESCRIPTOR_SLOT, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT),
    };

    createInfo.descriptorInfos = descriptors;

    vkn::DescriptorSetLayout& layout = GetDescriptorSetLayout(DESC_SET_LAYOUT_ID_GEOM_SORTING);

    layout.Create(createInfo).SetDebugName("DESC_SET_LAYOUT_%s", DESC_SET_LAYOUT_DBG_NAME[DESC_SET_LAYOUT_ID_GEOM_SORTING]);
}


static void CreateGeomBatchingDescriptorSetLayout()
{
    vkn::DescriptorSetLayoutCreateInfo createInfo = {};

    createInfo.pDevice = &s_vkDevice;
    createInfo.flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_DESCRIPTOR_BUFFER_BIT_EXT | VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT;

    std::array descriptors = {
        vkn::DescriptorInfo::Create(GEOM_BATCH_SORTED_KEYS_DESCRIPTOR_SLOT, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT),
        vkn::DescriptorInfo::Create(GEOM_BATCH_SORTED_VIS_INST_COUNT_DESCRIPTOR_SLOT, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT),
        vkn::DescriptorInfo::Create(GEOM_BATCH_START_FLAGS_UAV_DESCRIPTOR_SLOT, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT),
        vkn::DescriptorInfo::Create(GEOM_BATCH_PREFIX_DESCRIPTOR_SLOT, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT),
        vkn::DescriptorInfo::Create(GEOM_BATCH_FIRST_INST_DESCRIPTOR_SLOT, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT),
        vkn::DescriptorInfo::Create(GEOM_MAT_TYPE_FIRST_BATCH_DESCRIPTOR_SLOT, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT),
        vkn::DescriptorInfo::Create(GEOM_BATCH_COUNT_DESCRIPTOR_SLOT, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT),
        vkn::DescriptorInfo::Create(GEOM_BATCH_DRAW_CMDS_UAV_DESCRIPTOR_SLOT, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT),
        vkn::DescriptorInfo::Create(GEOM_BATCH_DRAW_CMD_COUNTS_UAV_DESCRIPTOR_SLOT, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT),
    };

    createInfo.descriptorInfos = descriptors;

    vkn::DescriptorSetLayout& layout = GetDescriptorSetLayout(DESC_SET_LAYOUT_ID_GEOM_BATCHING);

    layout.Create(createInfo).SetDebugName("DESC_SET_LAYOUT_%s", DESC_SET_LAYOUT_DBG_NAME[DESC_SET_LAYOUT_ID_GEOM_BATCHING]);
}


static void CreateDepthDescriptorSetLayout()
{
    vkn::DescriptorSetLayoutCreateInfo createInfo = {};

    createInfo.pDevice = &s_vkDevice;
    createInfo.flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_DESCRIPTOR_BUFFER_BIT_EXT | VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT;

    std::array descriptors = {
        vkn::DescriptorInfo::Create(DEPTH_CAM_DATA_CB_DESCRIPTOR_SLOT, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT),
        vkn::DescriptorInfo::Create(DEPTH_INST_ID_QUEUE_DESCRIPTOR_SLOT, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT),
    };

    createInfo.descriptorInfos = descriptors;

    vkn::DescriptorSetLayout& layout = GetDescriptorSetLayout(DESC_SET_LAYOUT_ID_DEPTH);

    layout.Create(createInfo).SetDebugName("DESC_SET_LAYOUT_%s", DESC_SET_LAYOUT_DBG_NAME[DESC_SET_LAYOUT_ID_DEPTH]);
}


static void CreateHZBGenDescriptorSetLayout()
{
    vkn::DescriptorSetLayoutCreateInfo createInfo = {};

    createInfo.pDevice = &s_vkDevice;
    createInfo.flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_DESCRIPTOR_BUFFER_BIT_EXT | VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT;

    std::array descriptors = {
        vkn::DescriptorInfo::Create(HZB_SRC_MIP_DESCRIPTOR_SLOT, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT),
        vkn::DescriptorInfo::Create(HZB_DST_MIP_UAVS_DESCRIPTOR_SLOT, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, HZB_GEN_MAX_MIPS_PER_DISPATCH, VK_SHADER_STAGE_COMPUTE_BIT),
    };

    createInfo.descriptorInfos = descriptors;

    vkn::DescriptorSetLayout& layout = GetDescriptorSetLayout(DESC_SET_LAYOUT_ID_HZB_GEN);

    layout.Create(createInfo).SetDebugName("DESC_SET_LAYOUT_%s", DESC_SET_LAYOUT_DBG_NAME[DESC_SET_LAYOUT_ID_HZB_GEN]);
}


static void CreateGBufferDescriptorSetLayout()
{
    vkn::DescriptorSetLayoutCreateInfo createInfo = {};

    createInfo.pDevice = &s_vkDevice;
    createInfo.flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_DESCRIPTOR_BUFFER_BIT_EXT | VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT;

    std::array descriptors = {
        vkn::DescriptorInfo::Create(GBUFFER_CAM_DATA_CB_DESCRIPTOR_SLOT, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT),
        vkn::DescriptorInfo::Create(GBUFFER_INST_ID_QUEUE_DESCRIPTOR_SLOT, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT),
    #ifdef ENG_BUILD_DEBUG
        vkn::DescriptorInfo::Create(GBUFFER_DBG_CULL_INST_DATA_DESCRIPTOR_SLOT, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT),
    #endif
    };

    createInfo.descriptorInfos = descriptors;

    vkn::DescriptorSetLayout& layout = GetDescriptorSetLayout(DESC_SET_LAYOUT_ID_GBUFFER);

    layout.Create(createInfo).SetDebugName("DESC_SET_LAYOUT_%s", DESC_SET_LAYOUT_DBG_NAME[DESC_SET_LAYOUT_ID_GBUFFER]);
}


static void CreateDeferredLightingDescriptorSetLayout()
{
    vkn::DescriptorSetLayoutCreateInfo createInfo = {};

    createInfo.pDevice = &s_vkDevice;
    createInfo.flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_DESCRIPTOR_BUFFER_BIT_EXT | VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT;

    std::array descriptors = {
        vkn::DescriptorInfo::Create(DEFERRED_LIGHTING_COMMON_CB_DESCRIPTOR_SLOT, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, VK_SHADER_STAGE_FRAGMENT_BIT),
        vkn::DescriptorInfo::Create(DEFERRED_LIGHTING_CSM_SPLITS_DATA_DESCRIPTOR_SLOT, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, CSM_SPLIT_COUNT, VK_SHADER_STAGE_FRAGMENT_BIT),
        vkn::DescriptorInfo::Create(DEFERRED_LIGHTING_GBUFFER_0_DESCRIPTOR_SLOT, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1, VK_SHADER_STAGE_FRAGMENT_BIT),
        vkn::DescriptorInfo::Create(DEFERRED_LIGHTING_GBUFFER_1_DESCRIPTOR_SLOT, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1, VK_SHADER_STAGE_FRAGMENT_BIT),
        vkn::DescriptorInfo::Create(DEFERRED_LIGHTING_GBUFFER_2_DESCRIPTOR_SLOT, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1, VK_SHADER_STAGE_FRAGMENT_BIT),
        vkn::DescriptorInfo::Create(DEFERRED_LIGHTING_GBUFFER_3_DESCRIPTOR_SLOT, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1, VK_SHADER_STAGE_FRAGMENT_BIT),
        vkn::DescriptorInfo::Create(DEFERRED_LIGHTING_DEPTH_DESCRIPTOR_SLOT, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1, VK_SHADER_STAGE_FRAGMENT_BIT),
        vkn::DescriptorInfo::Create(DEFERRED_LIGHTING_IRRADIANCE_MAP_DESCRIPTOR_SLOT, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1, VK_SHADER_STAGE_FRAGMENT_BIT),
        vkn::DescriptorInfo::Create(DEFERRED_LIGHTING_PREFILTERED_ENV_MAP_DESCRIPTOR_SLOT, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1, VK_SHADER_STAGE_FRAGMENT_BIT),
        vkn::DescriptorInfo::Create(DEFERRED_LIGHTING_BRDF_LUT_DESCRIPTOR_SLOT, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1, VK_SHADER_STAGE_FRAGMENT_BIT),
        vkn::DescriptorInfo::Create(DEFERRED_LIGHTING_CSM_DESCRIPTOR_SLOT, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, CSM_SPLIT_COUNT, VK_SHADER_STAGE_FRAGMENT_BIT),
    };

    createInfo.descriptorInfos = descriptors;

    vkn::DescriptorSetLayout& layout = GetDescriptorSetLayout(DESC_SET_LAYOUT_ID_DEFERRED_LIGHTING);

    layout.Create(createInfo).SetDebugName("DESC_SET_LAYOUT_%s", DESC_SET_LAYOUT_DBG_NAME[DESC_SET_LAYOUT_ID_DEFERRED_LIGHTING]);
}


static void CreatePostProcessingDescriptorSetLayout()
{
    vkn::DescriptorSetLayoutCreateInfo createInfo = {};

    createInfo.pDevice = &s_vkDevice;
    createInfo.flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_DESCRIPTOR_BUFFER_BIT_EXT | VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT;

    std::array descriptors = {
        vkn::DescriptorInfo::Create(POST_PROCESSING_INPUT_COLOR_DESCRIPTOR_SLOT, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1, VK_SHADER_STAGE_FRAGMENT_BIT),
    };

    createInfo.descriptorInfos = descriptors;

    vkn::DescriptorSetLayout& layout = GetDescriptorSetLayout(DESC_SET_LAYOUT_ID_POST_PROCESSING);

    layout.Create(createInfo).SetDebugName("DESC_SET_LAYOUT_%s", DESC_SET_LAYOUT_DBG_NAME[DESC_SET_LAYOUT_ID_POST_PROCESSING]);
}


static void CreateBackbufferPassDescriptorSetLayout()
{
    vkn::DescriptorSetLayoutCreateInfo createInfo = {};

    createInfo.pDevice = &s_vkDevice;
    createInfo.flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_DESCRIPTOR_BUFFER_BIT_EXT | VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT;

    std::array descriptors = {
        vkn::DescriptorInfo::Create(BACKBUFFER_INPUT_COLOR_DESCRIPTOR_SLOT, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1, VK_SHADER_STAGE_FRAGMENT_BIT),
    };

    createInfo.descriptorInfos = descriptors;

    vkn::DescriptorSetLayout& layout = GetDescriptorSetLayout(DESC_SET_LAYOUT_ID_BACKBUFFER);

    layout.Create(createInfo).SetDebugName("DESC_SET_LAYOUT_%s", DESC_SET_LAYOUT_DBG_NAME[DESC_SET_LAYOUT_ID_BACKBUFFER]);
}


static void CreateSkyboxDescriptorSetLayout()
{
    vkn::DescriptorSetLayoutCreateInfo createInfo = {};

    createInfo.pDevice = &s_vkDevice;
    createInfo.flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_DESCRIPTOR_BUFFER_BIT_EXT | VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT;

    std::array descriptors = {
        vkn::DescriptorInfo::Create(SKYBOX_TEXTURE_DESCRIPTOR_SLOT, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1, VK_SHADER_STAGE_FRAGMENT_BIT),
    };

    createInfo.descriptorInfos = descriptors;

    vkn::DescriptorSetLayout& layout = GetDescriptorSetLayout(DESC_SET_LAYOUT_ID_SKYBOX);

    layout.Create(createInfo).SetDebugName("DESC_SET_LAYOUT_%s", DESC_SET_LAYOUT_DBG_NAME[DESC_SET_LAYOUT_ID_SKYBOX]);
}


static void CreatePrefixSumDescriptorSetLayout()
{
    vkn::DescriptorSetLayoutCreateInfo createInfo = {};

    createInfo.pDevice = &s_vkDevice;
    createInfo.flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_DESCRIPTOR_BUFFER_BIT_EXT | VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT;

    std::array descriptors = {
        vkn::DescriptorInfo::Create(PREFIX_SUM_INPUT_DESCRIPTOR_SLOT, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT),
        vkn::DescriptorInfo::Create(PREFIX_SUM_OUTPUT_DESCRIPTOR_SLOT, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT),
        vkn::DescriptorInfo::Create(PREFIX_SUM_BLOCK_SUMS_DESCRIPTOR_SLOT, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT),
        vkn::DescriptorInfo::Create(PREFIX_SUM_BLOCK_OFFSETS_DESCRIPTOR_SLOT, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT),
    };

    createInfo.descriptorInfos = descriptors;

    vkn::DescriptorSetLayout& layout = GetDescriptorSetLayout(DESC_SET_LAYOUT_ID_PREFIX_SUM);

    layout.Create(createInfo).SetDebugName("DESC_SET_LAYOUT_%s", DESC_SET_LAYOUT_DBG_NAME[DESC_SET_LAYOUT_ID_PREFIX_SUM]);
}


static void CreateDepthReductionDescriptorSetLayout()
{
    vkn::DescriptorSetLayoutCreateInfo createInfo = {};

    createInfo.pDevice = &s_vkDevice;
    createInfo.flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_DESCRIPTOR_BUFFER_BIT_EXT | VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT;

    std::array descriptors = {
        vkn::DescriptorInfo::Create(DEPTH_REDUCTION_SRC_TEX_DESCRIPTOR_SLOT, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT),
        vkn::DescriptorInfo::Create(DEPTH_REDUCTION_SRC_BUF_DESCRIPTOR_SLOT, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT),
        vkn::DescriptorInfo::Create(DEPTH_REDUCTION_DST_DESCRIPTOR_SLOT, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT),
    };

    createInfo.descriptorInfos = descriptors;

    vkn::DescriptorSetLayout& layout = GetDescriptorSetLayout(DESC_SET_LAYOUT_ID_DEPTH_REDUCTION);

    layout.Create(createInfo).SetDebugName("DESC_SET_LAYOUT_%s", DESC_SET_LAYOUT_DBG_NAME[DESC_SET_LAYOUT_ID_DEPTH_REDUCTION]);
}


static void CreateSdsmDescriptorSetLayout()
{
    vkn::DescriptorSetLayoutCreateInfo createInfo = {};

    createInfo.pDevice = &s_vkDevice;
    createInfo.flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_DESCRIPTOR_BUFFER_BIT_EXT | VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT;

    std::array descriptors = {
        vkn::DescriptorInfo::Create(SDSM_DEPTH_DESCRIPTOR_SLOT, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT),
        vkn::DescriptorInfo::Create(SDSM_VIEW_Z_RANGE_DESCRIPTOR_SLOT, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT),
        vkn::DescriptorInfo::Create(SDSM_SPLIT_VIEW_BOUNDS_DESCRIPTOR_SLOT, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, CSM_SPLIT_COUNT, VK_SHADER_STAGE_COMPUTE_BIT),
        vkn::DescriptorInfo::Create(SDSM_SPLITS_DESCRIPTOR_SLOT, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, CSM_SPLIT_COUNT, VK_SHADER_STAGE_COMPUTE_BIT),
    };

    createInfo.descriptorInfos = descriptors;

    vkn::DescriptorSetLayout& layout = GetDescriptorSetLayout(DESC_SET_LAYOUT_ID_SDSM);

    layout.Create(createInfo).SetDebugName("DESC_SET_LAYOUT_%s", DESC_SET_LAYOUT_DBG_NAME[DESC_SET_LAYOUT_ID_SDSM]);
}


static void CreateIrradianceMapGenDescriptorSetLayout()
{
    vkn::DescriptorSetLayoutCreateInfo createInfo = {};

    createInfo.pDevice = &s_vkDevice;
    createInfo.flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_DESCRIPTOR_BUFFER_BIT_EXT | VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT;

    std::array descriptors = {
        vkn::DescriptorInfo::Create(IRRADIANCE_MAP_GEN_ENV_MAP_DESCRIPTOR_SLOT, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT),
        vkn::DescriptorInfo::Create(IRRADIANCE_MAP_GEN_OUTPUT_UAV_DESCRIPTOR_SLOT, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT),
    };

    createInfo.descriptorInfos = descriptors;

    vkn::DescriptorSetLayout& layout = GetDescriptorSetLayout(DESC_SET_LAYOUT_ID_IRRADIANCE_MAP_GEN);

    layout.Create(createInfo).SetDebugName("DESC_SET_LAYOUT_%s", DESC_SET_LAYOUT_DBG_NAME[DESC_SET_LAYOUT_ID_IRRADIANCE_MAP_GEN]);
}


static void CreatePrefilteredEnvMapGenDescriptorSetLayout()
{
    vkn::DescriptorSetLayoutCreateInfo createInfo = {};

    createInfo.pDevice = &s_vkDevice;
    createInfo.flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_DESCRIPTOR_BUFFER_BIT_EXT | VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT;

    std::array descriptors = {
        vkn::DescriptorInfo::Create(PREFILTERED_ENV_MAP_GEN_ENV_MAP_DESCRIPTOR_SLOT, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 
            1, VK_SHADER_STAGE_COMPUTE_BIT),
        vkn::DescriptorInfo::Create(PREFILTERED_ENV_MAP_GEN_OUTPUT_UAV_DESCRIPTOR_SLOT, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,
            CUBEMAP_FACE_COUNT, VK_SHADER_STAGE_COMPUTE_BIT),
    };

    createInfo.descriptorInfos = descriptors;

    vkn::DescriptorSetLayout& layout = GetDescriptorSetLayout(DESC_SET_LAYOUT_ID_PREFILT_ENV_MAP_GEN);

    layout.Create(createInfo).SetDebugName("DESC_SET_LAYOUT_%s", DESC_SET_LAYOUT_DBG_NAME[DESC_SET_LAYOUT_ID_PREFILT_ENV_MAP_GEN]);
}


static void CreateBRDFIntegrationLUTGenDescriptorSetLayout()
{
    vkn::DescriptorSetLayoutCreateInfo createInfo = {};

    createInfo.pDevice = &s_vkDevice;
    createInfo.flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_DESCRIPTOR_BUFFER_BIT_EXT | VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT;

    std::array descriptors = {
        vkn::DescriptorInfo::Create(BRDF_INTEGRATION_GEN_OUTPUT_UAV_DESCRIPTOR_SLOT, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT),
    };

    createInfo.descriptorInfos = descriptors;

    vkn::DescriptorSetLayout& layout = GetDescriptorSetLayout(DESC_SET_LAYOUT_ID_BRDF_LUT_GEN);

    layout.Create(createInfo).SetDebugName("DESC_SET_LAYOUT_%s", DESC_SET_LAYOUT_DBG_NAME[DESC_SET_LAYOUT_ID_BRDF_LUT_GEN]);
}


static void CreateDbgDrawPrimitivesDescriptorSetLayout()
{
#ifdef ENG_DEBUG_DRAW_ENABLED
    vkn::DescriptorSetLayoutCreateInfo createInfo = {};

    createInfo.pDevice = &s_vkDevice;
    createInfo.flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_DESCRIPTOR_BUFFER_BIT_EXT | VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT;

    std::array descriptors = {
        vkn::DescriptorInfo::Create(DBG_DRAW_TRIANGLES_VERTEX_BUFFER_DESCRIPTOR_SLOT, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT),
        vkn::DescriptorInfo::Create(DBG_DRAW_TRIANGLES_DATA_DESCRIPTOR_SLOT, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_VERTEX_BIT),
        vkn::DescriptorInfo::Create(DBG_DRAW_LINES_VERTEX_BUFFER_DESCRIPTOR_SLOT, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT),
        vkn::DescriptorInfo::Create(DBG_DRAW_LINES_DATA_DESCRIPTOR_SLOT, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_VERTEX_BIT),
    };

    createInfo.descriptorInfos = descriptors;

    vkn::DescriptorSetLayout& layout = GetDescriptorSetLayout(DESC_SET_LAYOUT_ID_DBG_DRAW_PRIMITIVES);

    layout.Create(createInfo).SetDebugName("DESC_SET_LAYOUT_%s", DESC_SET_LAYOUT_DBG_NAME[DESC_SET_LAYOUT_ID_DBG_DRAW_PRIMITIVES]);
#endif
}


static void CreateDbgRTViewDescriptorSetLayout()
{
#ifdef ENG_DEBUG_DRAW_ENABLED
    vkn::DescriptorSetLayoutCreateInfo createInfo = {};

    createInfo.pDevice = &s_vkDevice;
    createInfo.flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_DESCRIPTOR_BUFFER_BIT_EXT | VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT;

    std::array descriptors = {
        vkn::DescriptorInfo::Create(DBG_RT_VIEW_COMMON_DEPTH_DESCRIPTOR_SLOT, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1, VK_SHADER_STAGE_FRAGMENT_BIT),
        vkn::DescriptorInfo::Create(DBG_RT_VIEW_COMMON_HZB_DESCRIPTOR_SLOT, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1, VK_SHADER_STAGE_FRAGMENT_BIT),
        vkn::DescriptorInfo::Create(DBG_RT_VIEW_GBUFFER_0_DESCRIPTOR_SLOT, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1, VK_SHADER_STAGE_FRAGMENT_BIT),
        vkn::DescriptorInfo::Create(DBG_RT_VIEW_GBUFFER_1_DESCRIPTOR_SLOT, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1, VK_SHADER_STAGE_FRAGMENT_BIT),
        vkn::DescriptorInfo::Create(DBG_RT_VIEW_GBUFFER_2_DESCRIPTOR_SLOT, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1, VK_SHADER_STAGE_FRAGMENT_BIT),
        vkn::DescriptorInfo::Create(DBG_RT_VIEW_GBUFFER_3_DESCRIPTOR_SLOT, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1, VK_SHADER_STAGE_FRAGMENT_BIT),
        vkn::DescriptorInfo::Create(DBG_RT_VIEW_IRRADIANCE_MAP_DESCRIPTOR_SLOT, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1, VK_SHADER_STAGE_FRAGMENT_BIT),
        vkn::DescriptorInfo::Create(DBG_RT_VIEW_PREFILTERED_ENV_MAP_DESCRIPTOR_SLOT, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1, VK_SHADER_STAGE_FRAGMENT_BIT),
        vkn::DescriptorInfo::Create(DBG_RT_VIEW_BRDF_LUT_DESCRIPTOR_SLOT, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1, VK_SHADER_STAGE_FRAGMENT_BIT),
        vkn::DescriptorInfo::Create(DBG_RT_VIEW_SKYBOX_DESCRIPTOR_SLOT, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1, VK_SHADER_STAGE_FRAGMENT_BIT),
        vkn::DescriptorInfo::Create(DBG_RT_VIEW_CSM_DESCRIPTOR_SLOT, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1, VK_SHADER_STAGE_FRAGMENT_BIT),
        vkn::DescriptorInfo::Create(DBG_RT_VIEW_CSM_HZB_DESCRIPTOR_SLOT, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1, VK_SHADER_STAGE_FRAGMENT_BIT),
    };

    createInfo.descriptorInfos = descriptors;

    vkn::DescriptorSetLayout& layout = GetDescriptorSetLayout(DESC_SET_LAYOUT_ID_DBG_RT_VIEW);

    layout.Create(createInfo).SetDebugName("DESC_SET_LAYOUT_%s", DESC_SET_LAYOUT_DBG_NAME[DESC_SET_LAYOUT_ID_DBG_RT_VIEW]);
#endif
}


static void CreateDescriptorSetLayouts()
{
    CreateCommonDescriptorSetLayout();

    CreateGeomCullingDescriptorSetLayout();
    CreateGeomSortingDescriptorSetLayout();
    CreateGeomBatchingDescriptorSetLayout();
    
    CreateDepthDescriptorSetLayout();
    
    CreateHZBGenDescriptorSetLayout();
    
    CreateGBufferDescriptorSetLayout();
    
    CreateDeferredLightingDescriptorSetLayout();
    
    CreatePostProcessingDescriptorSetLayout();
    
    CreateBackbufferPassDescriptorSetLayout();
    
    CreateSkyboxDescriptorSetLayout();
    
    CreatePrefixSumDescriptorSetLayout();

    CreateDepthReductionDescriptorSetLayout();

    CreateSdsmDescriptorSetLayout();

    CreateIrradianceMapGenDescriptorSetLayout();
    CreatePrefilteredEnvMapGenDescriptorSetLayout();
    CreateBRDFIntegrationLUTGenDescriptorSetLayout();
    
    CreateDbgDrawPrimitivesDescriptorSetLayout();
    CreateDbgRTViewDescriptorSetLayout();
}


template <typename DESC>
std::optional<uint32_t> FindDescriptorSetIndex(const DESC& desc)
{
    const uint64_t hash = desc.Hash();
    
    const auto it = s_descSetHashToInfoMap.find(hash);

    if (it == s_descSetHashToInfoMap.cend()) {
        return std::nullopt;
    }

    return it->second.index;
}


template <typename DESC>
uint32_t GetDescriptorSetIndex(const DESC& desc)
{
    TM_TRANSIENT_MARKER_C(0x9b30ff, "GetDescriptorSetIndex");

    const auto index = FindDescriptorSetIndex(desc);
    CORE_ASSERT(index.has_value());

    return index.value();
}


template <typename DESC>
uint32_t AddDescriptorSet(const DESC& desc)
{
    CORE_ASSERT_MSG(!FindDescriptorSetIndex(desc).has_value(),
        "Descriptor set with such description for layout %s is already exist", DESC_SET_LAYOUT_DBG_NAME[DESC::LAYOUT_ID]);

    const uint32_t index = s_descSetCount++;
    const uint64_t hash = desc.Hash();

    DescriptorSetStorageItem info = {};
    info.index = index;
    info.layoutID = DESC::LAYOUT_ID;

    s_descSetHashToInfoMap[hash] = info;

    return index;
}


size_t GetDescriptorSetsCount()
{
    return s_descSetCount;
}


static void ReserveCommonDescriptorSetIndex()
{
    AddDescriptorSet(CommonDescSetDesc{});
}


static void ReserveDescriptorSetIndices()
{
    ReserveCommonDescriptorSetIndex();
}


static void CreateDescriptorBuffer()
{
    std::vector<vkn::DescriptorSetLayout*> layouts(GetDescriptorSetsCount());

    for (const auto& [hash, info] : s_descSetHashToInfoMap) {
        layouts[info.index] = &GetDescriptorSetLayout(info.layoutID);

        CORE_ASSERT_MSG(layouts[info.index] && layouts[info.index]->IsCreated(), 
            "Descriptor Set Layout %s is not created", DESC_SET_LAYOUT_DBG_NAME[info.layoutID]);
    }

    s_descriptorBuffer.Create(&s_vkDevice, layouts).SetDebugName("COMMON_DESCRIPTOR_BUFFER");
}


static void CreateDescriptors()
{
    CreateDescriptorSetLayouts();
    ReserveDescriptorSetIndices();
    CreateDescriptorBuffer();
}


static void CreatePSOLayout(PassID passID, DescSetLayoutID descSetLayoutID, std::span<const VkPushConstantRange> pushConstRanges = {})
{
    const vkn::DescriptorSetLayout* layoutPtrs[DESC_SET_TOTAL_COUNT] = {};
    layoutPtrs[DESC_SET_PER_FRAME] = &GetDescriptorSetLayout(DESC_SET_LAYOUT_ID_COMMON);
    layoutPtrs[DESC_SET_PER_DRAW] = &GetDescriptorSetLayout(descSetLayoutID);

    vkn::PSOLayout& layout = GetPSOLayout(passID);
    
    layout.Create(&s_vkDevice, layoutPtrs, pushConstRanges).SetDebugName("%s_PSO_LAYOUT", PASS_DBG_NAME[passID]);
}


static void CreatePSOLayout(PassID passID, DescSetLayoutID descSetLayoutID, const VkPushConstantRange& pushConstRange)
{
    CreatePSOLayout(passID, descSetLayoutID, std::span(&pushConstRange, 1));
}


static void CreateGeomCullingPSOLayout()
{
    CreatePSOLayout(PASS_ID_GEOM_CULL, DESC_SET_LAYOUT_ID_GEOM_CULLING, VkPushConstantRange {
        .stageFlags = VK_SHADER_STAGE_COMPUTE_BIT,
        .offset = 0,
        .size = sizeof(GPU_GeomCullPushConst)
    });
}


static void CreateGeomSortingHistogramPSOLayout()
{
    CreatePSOLayout(PASS_ID_GEOM_SORT_HISTOGRAM, DESC_SET_LAYOUT_ID_GEOM_SORTING, VkPushConstantRange {
        .stageFlags = VK_SHADER_STAGE_COMPUTE_BIT,
        .offset = 0,
        .size = sizeof(GPU_GeomSortPushConst)
    });
}


static void CreateGeomSortingPrefixPSOLayout()
{
    CreatePSOLayout(PASS_ID_GEOM_SORT_PREFIX, DESC_SET_LAYOUT_ID_GEOM_SORTING, VkPushConstantRange {
        .stageFlags = VK_SHADER_STAGE_COMPUTE_BIT,
        .offset = 0,
        .size = sizeof(GPU_GeomSortPushConst)
    });
}


static void CreateGeomSortingScatterPSOLayout()
{
    CreatePSOLayout(PASS_ID_GEOM_SORT_SCATTER, DESC_SET_LAYOUT_ID_GEOM_SORTING, VkPushConstantRange {
        .stageFlags = VK_SHADER_STAGE_COMPUTE_BIT,
        .offset = 0,
        .size = sizeof(GPU_GeomSortPushConst)
    });
}


static void CreateGeomBatchMarkStartsPSOLayout()
{
    CreatePSOLayout(PASS_ID_GEOM_BATCH_MARK_STARTS, DESC_SET_LAYOUT_ID_GEOM_BATCHING, VkPushConstantRange {
        .stageFlags = VK_SHADER_STAGE_COMPUTE_BIT,
        .offset = 0,
        .size = sizeof(GPU_GeomBatchPushConst)
    });
}


static void CreateGeomBatchScatterStartsPSOLayout()
{
    CreatePSOLayout(PASS_ID_GEOM_BATCH_SCATTER_STARTS, DESC_SET_LAYOUT_ID_GEOM_BATCHING, VkPushConstantRange {
        .stageFlags = VK_SHADER_STAGE_COMPUTE_BIT,
        .offset = 0,
        .size = sizeof(GPU_GeomBatchPushConst)
    });
}


static void CreateGeomBatchGenerateCmdsPSOLayout()
{
    CreatePSOLayout(PASS_ID_GEOM_BATCH_GENERATE_CMDS, DESC_SET_LAYOUT_ID_GEOM_BATCHING, VkPushConstantRange {
        .stageFlags = VK_SHADER_STAGE_COMPUTE_BIT,
        .offset = 0,
        .size = sizeof(GPU_GeomBatchPushConst)
    });
}


static void CreateDepthPSOLayout()
{
    CreatePSOLayout(PASS_ID_DEPTH, DESC_SET_LAYOUT_ID_DEPTH, VkPushConstantRange {
        .stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
        .offset = 0,
        .size = sizeof(GPU_DepthPushConst)
    });
}


static void CreateHZBGenPSOLayout()
{
    CreatePSOLayout(PASS_ID_HZB_GEN, DESC_SET_LAYOUT_ID_HZB_GEN, VkPushConstantRange {
        .stageFlags = VK_SHADER_STAGE_COMPUTE_BIT,
        .offset = 0,
        .size = sizeof(GPU_HzbGenPushConst)
    });
}


static void CreateGBufferPSOLayout()
{
    CreatePSOLayout(PASS_ID_GBUFFER, DESC_SET_LAYOUT_ID_GBUFFER, VkPushConstantRange {
        .stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
        .offset = 0,
        .size = sizeof(GPU_GBufferPushConst)
    });
}


static void CreateDeferredLightingPSOLayout()
{
    CreatePSOLayout(PASS_ID_DEFERRED_LIGHTING, DESC_SET_LAYOUT_ID_DEFERRED_LIGHTING);
}


static void CreatePostProcessingPSOLayout()
{
    CreatePSOLayout(PASS_ID_POST_PROCESSING, DESC_SET_LAYOUT_ID_POST_PROCESSING);
}


static void CreateBackbufferPassPSOLayout()
{
    CreatePSOLayout(PASS_ID_BACKBUFFER, DESC_SET_LAYOUT_ID_BACKBUFFER);
}


static void CreateSkyboxPSOLayout()
{
    CreatePSOLayout(PASS_ID_SKYBOX, DESC_SET_LAYOUT_ID_SKYBOX);
}


static void CreatePrefixSumScanBlocksPSOLayout()
{
    CreatePSOLayout(PASS_ID_PREFIX_SUM_SCAN_BLOCKS, DESC_SET_LAYOUT_ID_PREFIX_SUM, VkPushConstantRange {
        .stageFlags = VK_SHADER_STAGE_COMPUTE_BIT,
        .offset = 0,
        .size = sizeof(GPU_PrefixSumPushConst)
    });
}


static void CreatePrefixSumAddOffsetsPSOLayout()
{
    CreatePSOLayout(PASS_ID_PREFIX_SUM_ADD_OFFSETS, DESC_SET_LAYOUT_ID_PREFIX_SUM, VkPushConstantRange {
        .stageFlags = VK_SHADER_STAGE_COMPUTE_BIT,
        .offset = 0,
        .size = sizeof(GPU_PrefixSumPushConst)
    });
}


static void CreateDepthReductionPSOLayout()
{
    CreatePSOLayout(PASS_ID_DEPTH_REDUCTION, DESC_SET_LAYOUT_ID_DEPTH_REDUCTION, VkPushConstantRange {
        .stageFlags = VK_SHADER_STAGE_COMPUTE_BIT,
        .offset = 0,
        .size = sizeof(GPU_DepthReductionPushConst)
    });
}


static void CreateSdsmFillSplitDataPSOLayout()
{
    CreatePSOLayout(PASS_ID_SDSM_FILL_SPLIT_DATA, DESC_SET_LAYOUT_ID_SDSM, VkPushConstantRange {
        .stageFlags = VK_SHADER_STAGE_COMPUTE_BIT,
        .offset = 0,
        .size = sizeof(GPU_SdsmPushConst)
    });
}


static void CreateSdsmBuildSplitBoundsPSOLayout()
{
    CreatePSOLayout(PASS_ID_SDSM_BUILD_SPLIT_VIEW_BOUNDS, DESC_SET_LAYOUT_ID_SDSM, VkPushConstantRange {
        .stageFlags = VK_SHADER_STAGE_COMPUTE_BIT,
        .offset = 0,
        .size = sizeof(GPU_SdsmPushConst)
    });
}


static void CreateIrradianceMapGenPSOLayout()
{
    CreatePSOLayout(PASS_ID_IRRADIANCE_MAP_GEN, DESC_SET_LAYOUT_ID_IRRADIANCE_MAP_GEN, VkPushConstantRange {
        .stageFlags = VK_SHADER_STAGE_COMPUTE_BIT,
        .offset = 0,
        .size = sizeof(GPU_IrradianceMapPushConst)
    });
}


static void CreatePrefilteredEnvMapGenPSOLayout()
{
    CreatePSOLayout(PASS_ID_PREFILT_ENV_MAP_GEN, DESC_SET_LAYOUT_ID_PREFILT_ENV_MAP_GEN, VkPushConstantRange {
        .stageFlags = VK_SHADER_STAGE_COMPUTE_BIT,
        .offset = 0,
        .size = sizeof(GPU_PrefilteredEnvMapPushConst)
    });
}


static void CreateBRDFIntegrationLUTGenPSOLayout()
{
    CreatePSOLayout(PASS_ID_BRDF_LUT_GEN, DESC_SET_LAYOUT_ID_BRDF_LUT_GEN);
}


static void CreateDbgDrawPrimitivesPSOLayout()
{
#ifdef ENG_DEBUG_DRAW_ENABLED
    CreatePSOLayout(PASS_ID_DBG_DRAW_PRIMITIVES, DESC_SET_LAYOUT_ID_DBG_DRAW_PRIMITIVES, VkPushConstantRange {
        .stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
        .offset = 0,
        .size = sizeof(GPU_DbgPrimPushConst)
    });
#endif
}


static void CreateDbgRTViewPSOLayout()
{
#ifdef ENG_DEBUG_DRAW_ENABLED
    CreatePSOLayout(PASS_ID_DBG_RT_VIEW, DESC_SET_LAYOUT_ID_DBG_RT_VIEW, VkPushConstantRange {
        .stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
        .offset = 0,
        .size = sizeof(GPU_DbgRTViewPushConst)
    });
#endif
}


template<typename... Args>
static vkn::Shader CreateShader(const fs::path& shaderPath, VkShaderStageFlagBits stage, std::string_view nameFmt, Args&&... args)
{
    if (!LoadShaderSpirVCode(shaderPath, s_shaderCodeBuffer)) {
        CORE_ASSERT_FAIL("Failed to load shader: %s", shaderPath.string().c_str());
    }
    
    vkn::Shader shader;
    shader.Create(&s_vkDevice, stage, s_shaderCodeBuffer).SetDebugName(nameFmt.data(), std::forward<Args>(args)...);

    return shader;
}


static vkn::Shader CreateComputeShader(const fs::path& shaderPath, PassID passID)
{
    return CreateShader(shaderPath, VK_SHADER_STAGE_COMPUTE_BIT, "%s_COMPUTE_SHADER", PASS_DBG_NAME[passID]);
}


static vkn::Shader CreateVertexShader(const fs::path& shaderPath, PassID passID)
{
    return CreateShader(shaderPath, VK_SHADER_STAGE_VERTEX_BIT, "%s_VERTEX_SHADER", PASS_DBG_NAME[passID]);
}


static vkn::Shader CreatePixelShader(const fs::path& shaderPath, PassID passID)
{
    return CreateShader(shaderPath, VK_SHADER_STAGE_FRAGMENT_BIT, "%s_PIXEL_SHADER", PASS_DBG_NAME[passID]);
}


static void CreateComputePSO(const fs::path& shaderPath, PassID passID)
{    
    vkn::Shader shader = CreateComputeShader(shaderPath, passID);

    vkn::PSO& pso = GetPSO(passID);

    pso = s_computePSOBuilder.Reset()
        .SetFlags(VK_PIPELINE_CREATE_DESCRIPTOR_BUFFER_BIT_EXT)
        .SetShader(shader)
        .SetLayout(GetPSOLayout(passID))
        .Build();

    pso.SetDebugName("%s_PSO", PASS_DBG_NAME[passID]);
}


static void CreateHZBGenPSO(const fs::path& shaderPath)
{
    CreateComputePSO(shaderPath, PASS_ID_HZB_GEN);
}


static void CreateGeomCullingPSO(const fs::path& shaderPath)
{
    CreateComputePSO(shaderPath, PASS_ID_GEOM_CULL);
}


static void CreateGeomSortingHistogramPSO(const fs::path& shaderPath)
{
    CreateComputePSO(shaderPath, PASS_ID_GEOM_SORT_HISTOGRAM);
}


static void CreateGeomSortingPrefixPSO(const fs::path& shaderPath)
{
    CreateComputePSO(shaderPath, PASS_ID_GEOM_SORT_PREFIX);
}


static void CreateGeomSortingScatterPSO(const fs::path& shaderPath)
{
    CreateComputePSO(shaderPath, PASS_ID_GEOM_SORT_SCATTER);
}


static void CreateGeomBatchMarkStartsPSO(const fs::path& shaderPath)
{
    CreateComputePSO(shaderPath, PASS_ID_GEOM_BATCH_MARK_STARTS);
}


static void CreateGeomBatchScatterStartsPSO(const fs::path& shaderPath)
{
    CreateComputePSO(shaderPath, PASS_ID_GEOM_BATCH_SCATTER_STARTS);
}


static void CreateGeomBatchGenerateCmdsPSO(const fs::path& shaderPath)
{
    CreateComputePSO(shaderPath, PASS_ID_GEOM_BATCH_GENERATE_CMDS);
}


static void CreatePrefixSumScanBlocksPSO(const fs::path& shaderPath)
{
    CreateComputePSO(shaderPath, PASS_ID_PREFIX_SUM_SCAN_BLOCKS);
}


static void CreatePrefixSumAddOffsetsPSO(const fs::path& shaderPath)
{
    CreateComputePSO(shaderPath, PASS_ID_PREFIX_SUM_ADD_OFFSETS);
}


static void CreateDepthReductionPSO(const fs::path& shaderPath)
{
    CreateComputePSO(shaderPath, PASS_ID_DEPTH_REDUCTION);
}


static void CreateSdsmFillSplitDataPSO(const fs::path& shaderPath)
{
    CreateComputePSO(shaderPath, PASS_ID_SDSM_FILL_SPLIT_DATA);
}


static void CreateSdsmBuildSplitBoundsPSO(const fs::path& shaderPath)
{
    CreateComputePSO(shaderPath, PASS_ID_SDSM_BUILD_SPLIT_VIEW_BOUNDS);
}


static void CreateIrradianceMapGenPSO(const fs::path& shaderPath)
{
    CreateComputePSO(shaderPath, PASS_ID_IRRADIANCE_MAP_GEN);
}


static void CreatePrefilteredEnvMapGenPSO(const fs::path& shaderPath)
{
    CreateComputePSO(shaderPath, PASS_ID_PREFILT_ENV_MAP_GEN);
}


static void CreateBRDFIntegrationLUTGenPSO(const fs::path& shaderPath)
{
    CreateComputePSO(shaderPath, PASS_ID_BRDF_LUT_GEN);
}


static void CreateDepthPSO(const fs::path& vsPath, const fs::path& psPath)
{
    vkn::Shader vsShader = CreateVertexShader(vsPath, PASS_ID_DEPTH);
    vkn::Shader psShader = CreatePixelShader(psPath, PASS_ID_DEPTH);
    
    vkn::PSO& pso = GetPSO(PASS_ID_DEPTH);

    s_graphicsPSOBuilder.Reset()
        .SetFlags(VK_PIPELINE_CREATE_DESCRIPTOR_BUFFER_BIT_EXT)
        .AddShader(vsShader)
        .AddShader(psShader)
        .SetLayout(GetPSOLayout(PASS_ID_DEPTH))
        .SetInputAssemblyState(VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST)
        .SetRasterizerPolygonMode(VK_POLYGON_MODE_FILL)
        .SetRasterizerCullMode(VK_CULL_MODE_BACK_BIT)
        .SetRasterizerFrontFace(VK_FRONT_FACE_COUNTER_CLOCKWISE)
        .SetRasterizerLineWidth(1.f)
    #ifdef ENG_REVERSED_Z
        .SetDepthTestState(VK_TRUE, VK_COMPARE_OP_GREATER_OR_EQUAL)
    #else
        .SetDepthTestState(VK_TRUE, VK_COMPARE_OP_LESS_OR_EQUAL)
    #endif
        .SetDepthWriteState(VK_TRUE)
        .SetDepthBoundsTestState(VK_TRUE, 0.f, 1.f)
        .AddDynamicState(std::array{
            VK_DYNAMIC_STATE_VIEWPORT, 
            VK_DYNAMIC_STATE_SCISSOR,
            VK_DYNAMIC_STATE_CULL_MODE,
        #ifdef ENG_BUILD_DEBUG
            VK_DYNAMIC_STATE_POLYGON_MODE_EXT
        #endif
        })
        .SetDepthAttachment(s_depthRT.GetFormat());
    
    pso = s_graphicsPSOBuilder.Build();
    pso.SetDebugName("%s_PSO", PASS_DBG_NAME[PASS_ID_DEPTH]);
}
    

static void CreateGBufferRenderPSO(const fs::path& vsPath, const fs::path& psPath)
{
    vkn::Shader vsShader = CreateVertexShader(vsPath, PASS_ID_GBUFFER);
    vkn::Shader psShader = CreatePixelShader(psPath, PASS_ID_GBUFFER);

    vkn::PSO& pso = GetPSO(PASS_ID_GBUFFER);

    s_graphicsPSOBuilder.Reset()
        .SetFlags(VK_PIPELINE_CREATE_DESCRIPTOR_BUFFER_BIT_EXT)
        .AddShader(vsShader)
        .AddShader(psShader)
        .SetLayout(GetPSOLayout(PASS_ID_GBUFFER))
        .SetInputAssemblyState(VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST)
        .SetRasterizerPolygonMode(VK_POLYGON_MODE_FILL)
        .SetRasterizerCullMode(VK_CULL_MODE_BACK_BIT)
        .SetRasterizerFrontFace(VK_FRONT_FACE_COUNTER_CLOCKWISE)
        .SetRasterizerLineWidth(1.f)
        .SetDepthTestState(VK_TRUE, VK_COMPARE_OP_EQUAL)
        .SetDepthWriteState(VK_FALSE)
        .SetDepthBoundsTestState(VK_TRUE, 0.f, 1.f)
        .AddDynamicState(std::array{
            VK_DYNAMIC_STATE_VIEWPORT,
            VK_DYNAMIC_STATE_SCISSOR,
            VK_DYNAMIC_STATE_CULL_MODE,
        #ifdef ENG_BUILD_DEBUG
            VK_DYNAMIC_STATE_POLYGON_MODE_EXT,
        #endif
        });

    for (const vkn::Texture& colorRT : s_gbufferRTs) {
        s_graphicsPSOBuilder.AddColorAttachment(colorRT.GetFormat()); 
    }
    s_graphicsPSOBuilder.SetDepthAttachment(s_depthRT.GetFormat());
    
    pso = s_graphicsPSOBuilder.Build();
    pso.SetDebugName("%s_PSO", PASS_DBG_NAME[PASS_ID_GBUFFER]);
}


static void CreateDeferredLightingPSO(const fs::path& vsPath, const fs::path& psPath)
{
    vkn::Shader vsShader = CreateVertexShader(vsPath, PASS_ID_DEFERRED_LIGHTING);
    vkn::Shader psShader = CreatePixelShader(psPath, PASS_ID_DEFERRED_LIGHTING);

    vkn::PSO& pso = GetPSO(PASS_ID_DEFERRED_LIGHTING);

    s_graphicsPSOBuilder.Reset()
        .SetFlags(VK_PIPELINE_CREATE_DESCRIPTOR_BUFFER_BIT_EXT)
        .AddShader(vsShader)
        .AddShader(psShader)
        .SetLayout(GetPSOLayout(PASS_ID_DEFERRED_LIGHTING))
        .SetInputAssemblyState(VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST)
        .SetRasterizerPolygonMode(VK_POLYGON_MODE_FILL)
        .SetRasterizerCullMode(VK_CULL_MODE_BACK_BIT)
        .SetRasterizerFrontFace(VK_FRONT_FACE_COUNTER_CLOCKWISE)
        .SetRasterizerLineWidth(1.f)
        .AddDynamicState(std::array{ VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR })
        .AddColorAttachment(s_colorRT16F.GetFormat());
    
    pso = s_graphicsPSOBuilder.Build();
    pso.SetDebugName("%s_PSO", PASS_DBG_NAME[PASS_ID_DEFERRED_LIGHTING]);
}


static void CreatePostProcessingPSO(const fs::path& vsPath, const fs::path& psPath)
{
    vkn::Shader vsShader = CreateVertexShader(vsPath, PASS_ID_POST_PROCESSING);
    vkn::Shader psShader = CreatePixelShader(psPath, PASS_ID_POST_PROCESSING);

    vkn::PSO& pso = GetPSO(PASS_ID_POST_PROCESSING);

    s_graphicsPSOBuilder.Reset()
        .SetFlags(VK_PIPELINE_CREATE_DESCRIPTOR_BUFFER_BIT_EXT)
        .AddShader(vsShader)
        .AddShader(psShader)
        .SetLayout(GetPSOLayout(PASS_ID_POST_PROCESSING))
        .SetInputAssemblyState(VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST)
        .SetRasterizerPolygonMode(VK_POLYGON_MODE_FILL)
        .SetRasterizerCullMode(VK_CULL_MODE_BACK_BIT)
        .SetRasterizerFrontFace(VK_FRONT_FACE_COUNTER_CLOCKWISE)
        .SetRasterizerLineWidth(1.f)
        .AddDynamicState(std::array{ VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR })
        .AddColorAttachment(s_colorRT8U.GetFormat());
    
    pso = s_graphicsPSOBuilder.Build();
    pso.SetDebugName("%s_PSO", PASS_DBG_NAME[PASS_ID_POST_PROCESSING]);
}


static void CreateBackbufferPassPSO(const fs::path& vsPath, const fs::path& psPath)
{
    vkn::Shader vsShader = CreateVertexShader(vsPath, PASS_ID_BACKBUFFER);
    vkn::Shader psShader = CreatePixelShader(psPath, PASS_ID_BACKBUFFER);

    vkn::PSO& pso = GetPSO(PASS_ID_BACKBUFFER);

    s_graphicsPSOBuilder.Reset()
        .SetFlags(VK_PIPELINE_CREATE_DESCRIPTOR_BUFFER_BIT_EXT)
        .AddShader(vsShader)
        .AddShader(psShader)
        .SetLayout(GetPSOLayout(PASS_ID_BACKBUFFER))
        .SetInputAssemblyState(VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST)
        .SetRasterizerPolygonMode(VK_POLYGON_MODE_FILL)
        .SetRasterizerCullMode(VK_CULL_MODE_BACK_BIT)
        .SetRasterizerFrontFace(VK_FRONT_FACE_COUNTER_CLOCKWISE)
        .SetRasterizerLineWidth(1.f)
        .AddDynamicState(std::array{ VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR })
        .AddColorAttachment(s_vkSwapchain.GetTextureFormat());
    
    pso = s_graphicsPSOBuilder.Build();
    pso.SetDebugName("%s_PSO", PASS_DBG_NAME[PASS_ID_BACKBUFFER]);
}


static void CreateSkyboxPSO(const fs::path& vsPath, const fs::path& psPath)
{
    vkn::Shader vsShader = CreateVertexShader(vsPath, PASS_ID_SKYBOX);
    vkn::Shader psShader = CreatePixelShader(psPath, PASS_ID_SKYBOX);

    vkn::PSO& pso = GetPSO(PASS_ID_SKYBOX);

    s_graphicsPSOBuilder.Reset()
        .SetFlags(VK_PIPELINE_CREATE_DESCRIPTOR_BUFFER_BIT_EXT)
        .AddShader(vsShader)
        .AddShader(psShader)
        .SetLayout(GetPSOLayout(PASS_ID_SKYBOX))
        .SetInputAssemblyState(VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST)
        .SetRasterizerPolygonMode(VK_POLYGON_MODE_FILL)
        .SetRasterizerCullMode(VK_CULL_MODE_NONE)
        .SetRasterizerFrontFace(VK_FRONT_FACE_COUNTER_CLOCKWISE)
        .SetRasterizerLineWidth(1.f)
    #ifdef ENG_REVERSED_Z
        .SetDepthTestState(VK_TRUE, VK_COMPARE_OP_GREATER_OR_EQUAL)
    #else
        .SetDepthTestState(VK_TRUE, VK_COMPARE_OP_LESS_OR_EQUAL)
    #endif
        .SetDepthWriteState(VK_FALSE)
        .AddDynamicState(std::array{ VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR })
        .AddColorAttachment(s_colorRT16F.GetFormat())
        .SetDepthAttachment(s_depthRT.GetFormat());
    
    pso = s_graphicsPSOBuilder.Build();
    pso.SetDebugName("%s_PSO", PASS_DBG_NAME[PASS_ID_SKYBOX]);
}


static void CreateDbgDrawPrimitivesPSO(const fs::path& vsPath, const fs::path& psPath)
{
#ifdef ENG_DEBUG_DRAW_ENABLED
    vkn::Shader vsShader = CreateVertexShader(vsPath, PASS_ID_DBG_DRAW_PRIMITIVES);
    vkn::Shader psShader = CreatePixelShader(psPath, PASS_ID_DBG_DRAW_PRIMITIVES);

    vkn::PSO& pso = GetPSO(PASS_ID_DBG_DRAW_PRIMITIVES);

    s_graphicsPSOBuilder.Reset()
        .SetFlags(VK_PIPELINE_CREATE_DESCRIPTOR_BUFFER_BIT_EXT)
        .AddShader(vsShader)
        .AddShader(psShader)
        .SetLayout(GetPSOLayout(PASS_ID_DBG_DRAW_PRIMITIVES))
        .SetRasterizerPolygonMode(VK_POLYGON_MODE_FILL)
        .SetRasterizerCullMode(VK_CULL_MODE_BACK_BIT)
        .SetRasterizerFrontFace(VK_FRONT_FACE_COUNTER_CLOCKWISE)
        .SetRasterizerLineWidth(2.f)
    #ifdef ENG_REVERSED_Z
        .SetDepthTestState(VK_TRUE, VK_COMPARE_OP_GREATER_OR_EQUAL)
    #else
        .SetDepthTestState(VK_TRUE, VK_COMPARE_OP_LESS_OR_EQUAL)
    #endif
        .SetDepthWriteState(VK_FALSE)
        .SetDepthBoundsTestState(VK_TRUE, 0.f, 1.f)
        .AddDynamicState(std::array{ VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR, VK_DYNAMIC_STATE_PRIMITIVE_TOPOLOGY })
        .AddColorAttachment(
            s_colorRT8U.GetFormat(), 
            VK_COLOR_COMPONENT_R_BIT | 
            VK_COLOR_COMPONENT_G_BIT | 
            VK_COLOR_COMPONENT_B_BIT | 
            VK_COLOR_COMPONENT_A_BIT, 
            VK_TRUE)
        .SetDepthAttachment(s_depthRT.GetFormat());
    
    pso = s_graphicsPSOBuilder.Build();
    pso.SetDebugName("%s_PSO", PASS_DBG_NAME[PASS_ID_DBG_DRAW_PRIMITIVES]);
#endif
}


static void CreateDbgRTViewPSO(const fs::path& vsPath, const fs::path& psPath)
{
#ifdef ENG_DEBUG_DRAW_ENABLED
    vkn::Shader vsShader = CreateVertexShader(vsPath, PASS_ID_DBG_RT_VIEW);
    vkn::Shader psShader = CreatePixelShader(psPath, PASS_ID_DBG_RT_VIEW);

    vkn::PSO& pso = GetPSO(PASS_ID_DBG_RT_VIEW);

    s_graphicsPSOBuilder.Reset()
        .SetFlags(VK_PIPELINE_CREATE_DESCRIPTOR_BUFFER_BIT_EXT)
        .AddShader(vsShader)
        .AddShader(psShader)
        .SetLayout(GetPSOLayout(PASS_ID_DBG_RT_VIEW))
        .SetInputAssemblyState(VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST)
        .SetRasterizerPolygonMode(VK_POLYGON_MODE_FILL)
        .SetRasterizerCullMode(VK_CULL_MODE_BACK_BIT)
        .SetRasterizerFrontFace(VK_FRONT_FACE_COUNTER_CLOCKWISE)
        .SetRasterizerLineWidth(1.f)
        .AddDynamicState(std::array{ VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR })
        .AddColorAttachment(s_colorRT8U.GetFormat());
    
    pso = s_graphicsPSOBuilder.Build();
    pso.SetDebugName("%s_PSO", PASS_DBG_NAME[PASS_ID_DBG_RT_VIEW]);
#endif
}


static void CreatePipelines()
{
    CreateGeomCullingPSOLayout();

    CreateGeomSortingHistogramPSOLayout();
    CreateGeomSortingPrefixPSOLayout();
    CreateGeomSortingScatterPSOLayout();

    CreateGeomBatchMarkStartsPSOLayout();
    CreateGeomBatchScatterStartsPSOLayout();
    CreateGeomBatchGenerateCmdsPSOLayout();

    CreateDepthPSOLayout();
    
    CreateHZBGenPSOLayout();
    
    CreateGBufferPSOLayout();
    
    CreateDeferredLightingPSOLayout();
    
    CreatePostProcessingPSOLayout();
    
    CreateBackbufferPassPSOLayout();
    
    CreateSkyboxPSOLayout();

    CreatePrefixSumScanBlocksPSOLayout();
    CreatePrefixSumAddOffsetsPSOLayout();

    CreateDepthReductionPSOLayout();

    CreateSdsmFillSplitDataPSOLayout();
    CreateSdsmBuildSplitBoundsPSOLayout();
    
    CreateIrradianceMapGenPSOLayout();
    CreatePrefilteredEnvMapGenPSOLayout();
    CreateBRDFIntegrationLUTGenPSOLayout();
    
    CreateDbgDrawPrimitivesPSOLayout();
    CreateDbgRTViewPSOLayout();


    CreateGeomCullingPSO(RND_SHADER_SPIRV_FULL_PATH("geom/culling/geom_cull.cs.spv"));

    CreateGeomSortingHistogramPSO(RND_SHADER_SPIRV_FULL_PATH("geom/sorting/geom_sort_histogram.cs.spv"));
    CreateGeomSortingPrefixPSO(RND_SHADER_SPIRV_FULL_PATH("geom/sorting/geom_sort_prefix.cs.spv"));
    CreateGeomSortingScatterPSO(RND_SHADER_SPIRV_FULL_PATH("geom/sorting/geom_sort_scatter.cs.spv"));

    CreateGeomBatchMarkStartsPSO(RND_SHADER_SPIRV_FULL_PATH("geom/batching/geom_batch_mark_starts.cs.spv"));
    CreateGeomBatchScatterStartsPSO(RND_SHADER_SPIRV_FULL_PATH("geom/batching/geom_batch_scatter_starts.cs.spv"));
    CreateGeomBatchGenerateCmdsPSO(RND_SHADER_SPIRV_FULL_PATH("geom/batching/geom_batch_generate_cmds.cs.spv"));
    
    
    CreateDepthPSO(
        RND_SHADER_SPIRV_FULL_PATH("depth/depth.vs.spv"),
        RND_SHADER_SPIRV_FULL_PATH("depth/depth.ps.spv")
    );
    
    CreateHZBGenPSO(RND_SHADER_SPIRV_FULL_PATH("hzb/hzb.cs.spv"));
    
    CreateGBufferRenderPSO(
        RND_SHADER_SPIRV_FULL_PATH("gbuffer/gbuffer.vs.spv"),
        RND_SHADER_SPIRV_FULL_PATH("gbuffer/gbuffer.ps.spv")
    );
    
    CreateDeferredLightingPSO(
        RND_SHADER_SPIRV_FULL_PATH("deferred_lighting/deferred_lighting.vs.spv"), 
        RND_SHADER_SPIRV_FULL_PATH("deferred_lighting/deferred_lighting.ps.spv")
    );
    
    CreatePostProcessingPSO(
        RND_SHADER_SPIRV_FULL_PATH("post_processing/post_processing.vs.spv"),
        RND_SHADER_SPIRV_FULL_PATH("post_processing/post_processing.ps.spv")
    );
    
    CreateBackbufferPassPSO(
        RND_SHADER_SPIRV_FULL_PATH("backbuffer/backbuffer.vs.spv"),
        RND_SHADER_SPIRV_FULL_PATH("backbuffer/backbuffer.ps.spv")
    );
    
    CreateSkyboxPSO(
        RND_SHADER_SPIRV_FULL_PATH("skybox/skybox.vs.spv"),
        RND_SHADER_SPIRV_FULL_PATH("skybox/skybox.ps.spv")
    );

    CreatePrefixSumScanBlocksPSO(RND_SHADER_SPIRV_FULL_PATH("utils/prefix_sum/prefix_sum_scan_blocks.cs.spv"));
    CreatePrefixSumAddOffsetsPSO(RND_SHADER_SPIRV_FULL_PATH("utils/prefix_sum/prefix_sum_add_offsets.cs.spv"));

    CreateDepthReductionPSO(RND_SHADER_SPIRV_FULL_PATH("utils/depth_reduction/depth_reduction.cs.spv"));

    CreateSdsmFillSplitDataPSO(RND_SHADER_SPIRV_FULL_PATH("sdsm/sdsm_fill_split_data.cs.spv"));
    CreateSdsmBuildSplitBoundsPSO(RND_SHADER_SPIRV_FULL_PATH("sdsm/sdsm_build_split_view_bounds.cs.spv"));
    
    CreateIrradianceMapGenPSO(RND_SHADER_SPIRV_FULL_PATH("utils/IBL/irradiance_map_gen.cs.spv"));
    CreatePrefilteredEnvMapGenPSO(RND_SHADER_SPIRV_FULL_PATH("utils/IBL/prefiltered_env_map_gen.cs.spv"));
    CreateBRDFIntegrationLUTGenPSO(RND_SHADER_SPIRV_FULL_PATH("utils/IBL/brdf_integration_gen.cs.spv"));
    
    CreateDbgDrawPrimitivesPSO(
        RND_SHADER_SPIRV_FULL_PATH("debug/primitives/primitives.vs.spv"),
        RND_SHADER_SPIRV_FULL_PATH("debug/primitives/primitives.ps.spv")
    );

    CreateDbgRTViewPSO(
        RND_SHADER_SPIRV_FULL_PATH("debug/rt_view/rt_view.vs.spv"),
        RND_SHADER_SPIRV_FULL_PATH("debug/rt_view/rt_view.ps.spv")
    );
}


static void CreateCamGeomCullPrefixSumResources(CameraGeomCullResources& resources, std::string_view camPrefix, uint32_t maxElemCount)
{
    resources.prefixSumMaxElementCount = maxElemCount;

    uint32_t elementCount = maxElemCount;
    uint32_t level = 0;

    while (true) {
        const uint32_t blockCount = math::CeilDiv(elementCount, PREFIX_SUM_BLOCK_SIZE);

        GeomPrefixSumLevelResources& levelRes = resources.prefixSumLevelResources.emplace_back();

        levelRes.blockSums
            .CreateStorageBuffer<uint32_t>(&s_vkDevice, blockCount)
            .SetDebugName("%s_GEOM_PREFIX_SUM_BLOCK_SUMS_BUFFER_LEVEL_%u", camPrefix.data(), level);

        levelRes.blockOffsets
            .CreateStorageBuffer<uint32_t>(&s_vkDevice, blockCount)
            .SetDebugName("%s_GEOM_PREFIX_SUM_BLOCK_OFFSETS_BUFFER_LEVEL_%u", camPrefix.data(), level);

        if (blockCount <= 1) {
            break;
        }

        elementCount = blockCount;
        ++level;
    }
}


static void CreateCamGeomCullResources(CameraGeomCullResources& resources, std::string_view camPrefix)
{
    const uint32_t maxInstCount = s_cpuInstData.size();
    const uint32_t totalBucketCount = math::CeilDiv(maxInstCount, GEOM_SORT_CS_GROUP_SIZE) * GEOM_SORT_RADIX_BUCKET_COUNT;
    const uint32_t prefixSumMaxElementCount = glm::max(static_cast<uint32_t>(s_cpuInstData.size()), totalBucketCount);
        
    CreateCamGeomCullPrefixSumResources(resources, camPrefix, prefixSumMaxElementCount);

    for (uint32_t i = 0; i < resources.cullVisInstSortKeysPingPongBuffers.size(); ++i) {
        resources.cullVisInstSortKeysPingPongBuffers[i]
            .CreateStorageBuffer<GPU_GeomSortKey>(&s_vkDevice, maxInstCount)
            .SetDebugName("%s_GEOM_VIS_INST_SORT_KEYS_BUFFER_%u", camPrefix.data(), i);
    
        resources.cullVisInstIDsPingPongBuffers[i]
            .CreateStorageBuffer<glm::uint>(&s_vkDevice, maxInstCount)
            .SetDebugName("%s_GEOM_VIS_INST_IDS_BUFFER_%u", camPrefix.data(), i);
    }
    
    resources.cullVisInstCountBuffer
        .CreateStorageBuffer<glm::uint>(&s_vkDevice, 1, VK_BUFFER_USAGE_2_TRANSFER_DST_BIT) 
        .SetDebugName("%s_GEOM_CULL_VIS_INST_COUNT_BUFFER", camPrefix.data());
    
    resources.sortGroupOffsetsBuffer
        .CreateStorageBuffer<glm::uint>(&s_vkDevice, totalBucketCount)
        .SetDebugName("%s_GEOM_SORT_BUCKET_OFFSETS_BUFFER", camPrefix.data());
    
    resources.sortBucketBasesBuffer
        .CreateStorageBuffer<glm::uint>(&s_vkDevice, GEOM_SORT_RADIX_BUCKET_COUNT)
        .SetDebugName("%s_GEOM_SORT_BUCKET_BASES_BUFFER", camPrefix.data());

    resources.batchStartFlagsBuffer
        .CreateStorageBuffer<glm::uint>(&s_vkDevice, maxInstCount)
        .SetDebugName("%s_GEOM_BATCH_START_FLAGS_BUFFER", camPrefix.data());

    resources.batchPrefixBuffer
        .CreateStorageBuffer<uint32_t>(&s_vkDevice, maxInstCount)
        .SetDebugName("%s_GEOM_BATCH_CMD_PREFIX_BUFFER", camPrefix.data());

    resources.batchFirstInstBuffer
        .CreateStorageBuffer<uint32_t>(&s_vkDevice, maxInstCount)
        .SetDebugName("%s_GEOM_BATCH_CMD_FIRST_INST_BUFFER", camPrefix.data());

    resources.batchCountBuffer
        .CreateStorageBuffer<uint32_t>(&s_vkDevice, 1, VK_BUFFER_USAGE_2_TRANSFER_DST_BIT)
        .SetDebugName("%s_GEOM_BATCH_COUNT_BUFFER", camPrefix.data());

    resources.matTypeFirstBatchBuffer
        .CreateStorageBuffer<uint32_t>(&s_vkDevice, GEOM_MAT_TYPE_COUNT, VK_BUFFER_USAGE_2_TRANSFER_DST_BIT)
        .SetDebugName("%s_GEOM_MAT_TYPE_FIRST_BATCH_BUFFER", camPrefix.data());

    resources.drawCmdBuffer
        .CreateStorageBuffer<GPU_CmdDrawIndexedIndirect>(&s_vkDevice, maxInstCount, VK_BUFFER_USAGE_2_INDIRECT_BUFFER_BIT)
        .SetDebugName("%s_GEOM_DRAW_CMD_BUFFER", camPrefix.data());

    resources.drawCmdCountsBuffer
        .CreateStorageBuffer<uint32_t>(&s_vkDevice,  GEOM_MAT_TYPE_COUNT, VK_BUFFER_USAGE_2_TRANSFER_DST_BIT | VK_BUFFER_USAGE_2_INDIRECT_BUFFER_BIT)
        .SetDebugName("%s_GEOM_DRAW_CMD_COUNT_BUFFER", camPrefix.data());

#ifdef ENG_BUILD_DEBUG
    resources.dbgCullInstDataBuffer
        .CreateStorageBuffer<GPU_DbgCullInstData>(&s_vkDevice, maxInstCount)
        .SetDebugName("%s_DBG_CULL_INST_BUFFER", camPrefix.data());
#endif
}


static void CreateMainCameraData()
{
    CreateCamGeomCullResources(s_mainCamResources.cullResources, "MAIN_CAM");

    s_mainCamResources.camDataBuffer
        .CreateConstBuffer<GPU_CommonCameraData>(&s_vkDevice, 1)
        .SetDebugName("MAIN_CAM_DATA_CB");

#ifdef ENG_DEBUG_DRAW_ENABLED
    s_mainCamResources.dbgCullCamDataBuffer
        .CreateConstBuffer<GPU_CommonCameraData>(&s_vkDevice, 1)
        .SetDebugName("MAIN_CAM_DBG_CULL_DATA_CB");
#endif
}


static vkn::Buffer& GetMainCamCullDataBuffer()
{
#ifdef ENG_DEBUG_DRAW_ENABLED
    return s_mainCamResources.dbgCullCamDataBuffer;
#else
    return s_mainCamResources.camDataBuffer;
#endif
}


static void CreateCSMCamerasData()
{
    vkn::AllocationInfo allocInfo = {};
    allocInfo.flags = VMA_ALLOCATION_CREATE_STRATEGY_MIN_MEMORY_BIT;
    allocInfo.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;

    vkn::TextureCreateInfo rtCreateInfo = {};
    rtCreateInfo.pDevice = &s_vkDevice;
    rtCreateInfo.type = VK_IMAGE_TYPE_2D;
    rtCreateInfo.format = VK_FORMAT_D32_SFLOAT;
    rtCreateInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    rtCreateInfo.flags = 0;
    rtCreateInfo.mipLevels = 1;
    rtCreateInfo.arrayLayers = 1;
    rtCreateInfo.samples = VK_SAMPLE_COUNT_1_BIT;
    rtCreateInfo.usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    rtCreateInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
    rtCreateInfo.pAllocInfo = &allocInfo;

    VkComponentMapping mapping = { VK_COMPONENT_SWIZZLE_R, VK_COMPONENT_SWIZZLE_G, VK_COMPONENT_SWIZZLE_B, VK_COMPONENT_SWIZZLE_A };

    for (uint32_t i = 0; i < CSM_SPLIT_COUNT; ++i) {
        char prefix[64] = {0};

        CSMCamResources& camRes = s_csmCamsResources[i];
        CameraGeomCullResources& cullRes = camRes.cullResources;
        
        sprintf_s(prefix, "CSM_CAM_%u", i);
        CreateCamGeomCullResources(cullRes, prefix);

        sprintf_s(prefix, "CSM_HZB_%u", i);
        CreateHZB(CSM_SPLIT_HZB_SIZE, CSM_SPLIT_HZB_SIZE, prefix, cullRes.hzb, cullRes.hzbView, cullRes.hzbMipViews);

        camRes.splitDataBuffer
            .CreateStorageBuffer<GPU_CsmSplitData>(&s_vkDevice, 1, VK_BUFFER_USAGE_2_UNIFORM_BUFFER_BIT)
            .SetDebugName("CSM_SPLIT_DATA_BUFFER_%u", i);
            
        camRes.splitViewBoundsBuffer
            .CreateStorageBuffer<GPU_SdsmSplitViewBounds>(&s_vkDevice, 1)
            .SetDebugName("CSM_SPLIT_VIEW_BOUNDS_BUFFER_%u", i);

        rtCreateInfo.extent = VkExtent3D{ CSM_SPLIT_RT_SIZE, CSM_SPLIT_RT_SIZE, 1u };
        camRes.rt.Create(rtCreateInfo).SetDebugName("CSM_RT_%u", i);

        VkImageSubresourceRange subresourceRange = {};
        subresourceRange.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
        subresourceRange.baseMipLevel = 0;
        subresourceRange.levelCount = VK_REMAINING_MIP_LEVELS;
        subresourceRange.baseArrayLayer = 0;
        subresourceRange.layerCount = 1;

        camRes.rtView.Create(camRes.rt, mapping, subresourceRange).SetDebugName("CSM_RT_VIEW_%u", i);
    }
}


static void CreateCamerasData()
{
    CreateMainCameraData();
    CreateCSMCamerasData();
}


static void CreateCommonSamplers()
{
    s_commonSamplers.resize(SMP_ID_COUNT);

    std::vector<vkn::SamplerCreateInfo> samplerCreateInfo(SMP_ID_COUNT);

    samplerCreateInfo[SMP_ID_NEAREST_REPEAT].pDevice = &s_vkDevice;
    samplerCreateInfo[SMP_ID_NEAREST_REPEAT].magFilter = VK_FILTER_NEAREST;
    samplerCreateInfo[SMP_ID_NEAREST_REPEAT].minFilter = VK_FILTER_NEAREST;
    samplerCreateInfo[SMP_ID_NEAREST_REPEAT].mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
    samplerCreateInfo[SMP_ID_NEAREST_REPEAT].addressModeU = VK_SAMPLER_ADDRESS_MODE_REPEAT;
    samplerCreateInfo[SMP_ID_NEAREST_REPEAT].addressModeV = VK_SAMPLER_ADDRESS_MODE_REPEAT;
    samplerCreateInfo[SMP_ID_NEAREST_REPEAT].addressModeW = VK_SAMPLER_ADDRESS_MODE_REPEAT;
    samplerCreateInfo[SMP_ID_NEAREST_REPEAT].mipLodBias = 0.f;
    samplerCreateInfo[SMP_ID_NEAREST_REPEAT].anisotropyEnable = VK_FALSE;
    samplerCreateInfo[SMP_ID_NEAREST_REPEAT].compareEnable = VK_FALSE;
    samplerCreateInfo[SMP_ID_NEAREST_REPEAT].minLod = 0.f;
    samplerCreateInfo[SMP_ID_NEAREST_REPEAT].maxLod = VK_LOD_CLAMP_NONE;
    samplerCreateInfo[SMP_ID_NEAREST_REPEAT].unnormalizedCoordinates = VK_FALSE;

    samplerCreateInfo[SMP_ID_NEAREST_MIRROR_REPEAT] = samplerCreateInfo[SMP_ID_NEAREST_REPEAT];
    samplerCreateInfo[SMP_ID_NEAREST_MIRROR_REPEAT].addressModeU = VK_SAMPLER_ADDRESS_MODE_MIRRORED_REPEAT;
    samplerCreateInfo[SMP_ID_NEAREST_MIRROR_REPEAT].addressModeV = VK_SAMPLER_ADDRESS_MODE_MIRRORED_REPEAT;
    samplerCreateInfo[SMP_ID_NEAREST_MIRROR_REPEAT].addressModeW = VK_SAMPLER_ADDRESS_MODE_MIRRORED_REPEAT;

    samplerCreateInfo[SMP_ID_NEAREST_CLAMP_TO_EDGE] = samplerCreateInfo[SMP_ID_NEAREST_REPEAT];
    samplerCreateInfo[SMP_ID_NEAREST_CLAMP_TO_EDGE].addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    samplerCreateInfo[SMP_ID_NEAREST_CLAMP_TO_EDGE].addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    samplerCreateInfo[SMP_ID_NEAREST_CLAMP_TO_EDGE].addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;

    samplerCreateInfo[SMP_ID_NEAREST_CLAMP_TO_BORDER] = samplerCreateInfo[SMP_ID_NEAREST_REPEAT];
    samplerCreateInfo[SMP_ID_NEAREST_CLAMP_TO_BORDER].addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
    samplerCreateInfo[SMP_ID_NEAREST_CLAMP_TO_BORDER].addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
    samplerCreateInfo[SMP_ID_NEAREST_CLAMP_TO_BORDER].addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
    samplerCreateInfo[SMP_ID_NEAREST_CLAMP_TO_BORDER].borderColor = VK_BORDER_COLOR_FLOAT_OPAQUE_BLACK;

    samplerCreateInfo[SMP_ID_NEAREST_MIRROR_CLAMP_TO_EDGE] = samplerCreateInfo[SMP_ID_NEAREST_REPEAT];
    samplerCreateInfo[SMP_ID_NEAREST_MIRROR_CLAMP_TO_EDGE].addressModeU = VK_SAMPLER_ADDRESS_MODE_MIRROR_CLAMP_TO_EDGE;
    samplerCreateInfo[SMP_ID_NEAREST_MIRROR_CLAMP_TO_EDGE].addressModeV = VK_SAMPLER_ADDRESS_MODE_MIRROR_CLAMP_TO_EDGE;
    samplerCreateInfo[SMP_ID_NEAREST_MIRROR_CLAMP_TO_EDGE].addressModeW = VK_SAMPLER_ADDRESS_MODE_MIRROR_CLAMP_TO_EDGE;

    samplerCreateInfo[SMP_ID_LINEAR_REPEAT] = samplerCreateInfo[SMP_ID_NEAREST_REPEAT];
    samplerCreateInfo[SMP_ID_LINEAR_REPEAT].magFilter = VK_FILTER_LINEAR;
    samplerCreateInfo[SMP_ID_LINEAR_REPEAT].minFilter = VK_FILTER_LINEAR;
    samplerCreateInfo[SMP_ID_LINEAR_REPEAT].mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;

    samplerCreateInfo[SMP_ID_LINEAR_MIRROR_REPEAT] = samplerCreateInfo[SMP_ID_LINEAR_REPEAT];
    samplerCreateInfo[SMP_ID_LINEAR_MIRROR_REPEAT].addressModeU = VK_SAMPLER_ADDRESS_MODE_MIRRORED_REPEAT;
    samplerCreateInfo[SMP_ID_LINEAR_MIRROR_REPEAT].addressModeV = VK_SAMPLER_ADDRESS_MODE_MIRRORED_REPEAT;
    samplerCreateInfo[SMP_ID_LINEAR_MIRROR_REPEAT].addressModeW = VK_SAMPLER_ADDRESS_MODE_MIRRORED_REPEAT;

    samplerCreateInfo[SMP_ID_LINEAR_CLAMP_TO_EDGE] = samplerCreateInfo[SMP_ID_LINEAR_REPEAT];
    samplerCreateInfo[SMP_ID_LINEAR_CLAMP_TO_EDGE].addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    samplerCreateInfo[SMP_ID_LINEAR_CLAMP_TO_EDGE].addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    samplerCreateInfo[SMP_ID_LINEAR_CLAMP_TO_EDGE].addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    
    samplerCreateInfo[SMP_ID_LINEAR_CLAMP_TO_BORDER] = samplerCreateInfo[SMP_ID_LINEAR_REPEAT];
    samplerCreateInfo[SMP_ID_LINEAR_CLAMP_TO_BORDER].addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
    samplerCreateInfo[SMP_ID_LINEAR_CLAMP_TO_BORDER].addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
    samplerCreateInfo[SMP_ID_LINEAR_CLAMP_TO_BORDER].addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
    samplerCreateInfo[SMP_ID_LINEAR_CLAMP_TO_BORDER].borderColor = VK_BORDER_COLOR_FLOAT_OPAQUE_BLACK;
    
    samplerCreateInfo[SMP_ID_LINEAR_MIRROR_CLAMP_TO_EDGE] = samplerCreateInfo[SMP_ID_LINEAR_REPEAT];
    samplerCreateInfo[SMP_ID_LINEAR_MIRROR_CLAMP_TO_EDGE].addressModeU = VK_SAMPLER_ADDRESS_MODE_MIRROR_CLAMP_TO_EDGE;
    samplerCreateInfo[SMP_ID_LINEAR_MIRROR_CLAMP_TO_EDGE].addressModeV = VK_SAMPLER_ADDRESS_MODE_MIRROR_CLAMP_TO_EDGE;
    samplerCreateInfo[SMP_ID_LINEAR_MIRROR_CLAMP_TO_EDGE].addressModeW = VK_SAMPLER_ADDRESS_MODE_MIRROR_CLAMP_TO_EDGE;
    

    samplerCreateInfo[SMP_ID_ANISO_4X_NEAREST_REPEAT] = samplerCreateInfo[SMP_ID_NEAREST_REPEAT];
    samplerCreateInfo[SMP_ID_ANISO_4X_NEAREST_REPEAT].anisotropyEnable = VK_TRUE;
    samplerCreateInfo[SMP_ID_ANISO_4X_NEAREST_REPEAT].maxAnisotropy = 4.f;
    
    samplerCreateInfo[SMP_ID_ANISO_4X_NEAREST_MIRROR_REPEAT] = samplerCreateInfo[SMP_ID_NEAREST_MIRROR_REPEAT];
    samplerCreateInfo[SMP_ID_ANISO_4X_NEAREST_MIRROR_REPEAT].anisotropyEnable = VK_TRUE;
    samplerCreateInfo[SMP_ID_ANISO_4X_NEAREST_MIRROR_REPEAT].maxAnisotropy = 4.f;
    
    samplerCreateInfo[SMP_ID_ANISO_4X_NEAREST_CLAMP_TO_EDGE] = samplerCreateInfo[SMP_ID_NEAREST_CLAMP_TO_EDGE];
    samplerCreateInfo[SMP_ID_ANISO_4X_NEAREST_CLAMP_TO_EDGE].anisotropyEnable = VK_TRUE;
    samplerCreateInfo[SMP_ID_ANISO_4X_NEAREST_CLAMP_TO_EDGE].maxAnisotropy = 4.f;
    
    samplerCreateInfo[SMP_ID_ANISO_4X_NEAREST_CLAMP_TO_BORDER] = samplerCreateInfo[SMP_ID_NEAREST_CLAMP_TO_BORDER];
    samplerCreateInfo[SMP_ID_ANISO_4X_NEAREST_CLAMP_TO_BORDER].anisotropyEnable = VK_TRUE;
    samplerCreateInfo[SMP_ID_ANISO_4X_NEAREST_CLAMP_TO_BORDER].maxAnisotropy = 4.f;
    
    samplerCreateInfo[SMP_ID_ANISO_4X_NEAREST_MIRROR_CLAMP_TO_EDGE] = samplerCreateInfo[SMP_ID_NEAREST_MIRROR_CLAMP_TO_EDGE];
    samplerCreateInfo[SMP_ID_ANISO_4X_NEAREST_MIRROR_CLAMP_TO_EDGE].anisotropyEnable = VK_TRUE;
    samplerCreateInfo[SMP_ID_ANISO_4X_NEAREST_MIRROR_CLAMP_TO_EDGE].maxAnisotropy = 4.f;
    
    samplerCreateInfo[SMP_ID_ANISO_4X_LINEAR_REPEAT] = samplerCreateInfo[SMP_ID_LINEAR_REPEAT];
    samplerCreateInfo[SMP_ID_ANISO_4X_LINEAR_REPEAT].anisotropyEnable = VK_TRUE;
    samplerCreateInfo[SMP_ID_ANISO_4X_LINEAR_REPEAT].maxAnisotropy = 4.f;

    samplerCreateInfo[SMP_ID_ANISO_4X_LINEAR_MIRROR_REPEAT] = samplerCreateInfo[SMP_ID_LINEAR_MIRROR_REPEAT];
    samplerCreateInfo[SMP_ID_ANISO_4X_LINEAR_MIRROR_REPEAT].anisotropyEnable = VK_TRUE;
    samplerCreateInfo[SMP_ID_ANISO_4X_LINEAR_MIRROR_REPEAT].maxAnisotropy = 4.f;

    samplerCreateInfo[SMP_ID_ANISO_4X_LINEAR_CLAMP_TO_EDGE] = samplerCreateInfo[SMP_ID_LINEAR_CLAMP_TO_EDGE];
    samplerCreateInfo[SMP_ID_ANISO_4X_LINEAR_CLAMP_TO_EDGE].anisotropyEnable = VK_TRUE;
    samplerCreateInfo[SMP_ID_ANISO_4X_LINEAR_CLAMP_TO_EDGE].maxAnisotropy = 4.f;

    samplerCreateInfo[SMP_ID_ANISO_4X_LINEAR_CLAMP_TO_BORDER] = samplerCreateInfo[SMP_ID_LINEAR_CLAMP_TO_BORDER];
    samplerCreateInfo[SMP_ID_ANISO_4X_LINEAR_CLAMP_TO_BORDER].anisotropyEnable = VK_TRUE;
    samplerCreateInfo[SMP_ID_ANISO_4X_LINEAR_CLAMP_TO_BORDER].maxAnisotropy = 4.f;

    samplerCreateInfo[SMP_ID_ANISO_4X_LINEAR_MIRROR_CLAMP_TO_EDGE] = samplerCreateInfo[SMP_ID_LINEAR_MIRROR_CLAMP_TO_EDGE];
    samplerCreateInfo[SMP_ID_ANISO_4X_LINEAR_MIRROR_CLAMP_TO_EDGE].anisotropyEnable = VK_TRUE;
    samplerCreateInfo[SMP_ID_ANISO_4X_LINEAR_MIRROR_CLAMP_TO_EDGE].maxAnisotropy = 4.f;


    samplerCreateInfo[SMP_ID_ANISO_8X_NEAREST_REPEAT] = samplerCreateInfo[SMP_ID_NEAREST_REPEAT];
    samplerCreateInfo[SMP_ID_ANISO_8X_NEAREST_REPEAT].anisotropyEnable = VK_TRUE;
    samplerCreateInfo[SMP_ID_ANISO_8X_NEAREST_REPEAT].maxAnisotropy = 8.f;

    samplerCreateInfo[SMP_ID_ANISO_8X_NEAREST_MIRROR_REPEAT] = samplerCreateInfo[SMP_ID_NEAREST_MIRROR_REPEAT];
    samplerCreateInfo[SMP_ID_ANISO_8X_NEAREST_MIRROR_REPEAT].anisotropyEnable = VK_TRUE;
    samplerCreateInfo[SMP_ID_ANISO_8X_NEAREST_MIRROR_REPEAT].maxAnisotropy = 8.f;
    
    samplerCreateInfo[SMP_ID_ANISO_8X_NEAREST_CLAMP_TO_EDGE] = samplerCreateInfo[SMP_ID_NEAREST_CLAMP_TO_EDGE];
    samplerCreateInfo[SMP_ID_ANISO_8X_NEAREST_CLAMP_TO_EDGE].anisotropyEnable = VK_TRUE;
    samplerCreateInfo[SMP_ID_ANISO_8X_NEAREST_CLAMP_TO_EDGE].maxAnisotropy = 8.f;
    
    samplerCreateInfo[SMP_ID_ANISO_8X_NEAREST_CLAMP_TO_BORDER] = samplerCreateInfo[SMP_ID_NEAREST_CLAMP_TO_BORDER];
    samplerCreateInfo[SMP_ID_ANISO_8X_NEAREST_CLAMP_TO_BORDER].anisotropyEnable = VK_TRUE;
    samplerCreateInfo[SMP_ID_ANISO_8X_NEAREST_CLAMP_TO_BORDER].maxAnisotropy = 8.f;
    
    samplerCreateInfo[SMP_ID_ANISO_8X_NEAREST_MIRROR_CLAMP_TO_EDGE] = samplerCreateInfo[SMP_ID_NEAREST_MIRROR_CLAMP_TO_EDGE];
    samplerCreateInfo[SMP_ID_ANISO_8X_NEAREST_MIRROR_CLAMP_TO_EDGE].anisotropyEnable = VK_TRUE;
    samplerCreateInfo[SMP_ID_ANISO_8X_NEAREST_MIRROR_CLAMP_TO_EDGE].maxAnisotropy = 8.f;

    samplerCreateInfo[SMP_ID_ANISO_8X_LINEAR_REPEAT] = samplerCreateInfo[SMP_ID_LINEAR_REPEAT];
    samplerCreateInfo[SMP_ID_ANISO_8X_LINEAR_REPEAT].anisotropyEnable = VK_TRUE;
    samplerCreateInfo[SMP_ID_ANISO_8X_LINEAR_REPEAT].maxAnisotropy = 8.f;
    
    samplerCreateInfo[SMP_ID_ANISO_8X_LINEAR_MIRROR_REPEAT] = samplerCreateInfo[SMP_ID_LINEAR_MIRROR_REPEAT];
    samplerCreateInfo[SMP_ID_ANISO_8X_LINEAR_MIRROR_REPEAT].anisotropyEnable = VK_TRUE;
    samplerCreateInfo[SMP_ID_ANISO_8X_LINEAR_MIRROR_REPEAT].maxAnisotropy = 8.f;
    
    samplerCreateInfo[SMP_ID_ANISO_8X_LINEAR_CLAMP_TO_EDGE] = samplerCreateInfo[SMP_ID_LINEAR_CLAMP_TO_EDGE];
    samplerCreateInfo[SMP_ID_ANISO_8X_LINEAR_CLAMP_TO_EDGE].anisotropyEnable = VK_TRUE;
    samplerCreateInfo[SMP_ID_ANISO_8X_LINEAR_CLAMP_TO_EDGE].maxAnisotropy = 8.f;
    
    samplerCreateInfo[SMP_ID_ANISO_8X_LINEAR_CLAMP_TO_BORDER] = samplerCreateInfo[SMP_ID_LINEAR_CLAMP_TO_BORDER];
    samplerCreateInfo[SMP_ID_ANISO_8X_LINEAR_CLAMP_TO_BORDER].anisotropyEnable = VK_TRUE;
    samplerCreateInfo[SMP_ID_ANISO_8X_LINEAR_CLAMP_TO_BORDER].maxAnisotropy = 8.f;
    
    samplerCreateInfo[SMP_ID_ANISO_8X_LINEAR_MIRROR_CLAMP_TO_EDGE] = samplerCreateInfo[SMP_ID_LINEAR_MIRROR_CLAMP_TO_EDGE];
    samplerCreateInfo[SMP_ID_ANISO_8X_LINEAR_MIRROR_CLAMP_TO_EDGE].anisotropyEnable = VK_TRUE;
    samplerCreateInfo[SMP_ID_ANISO_8X_LINEAR_MIRROR_CLAMP_TO_EDGE].maxAnisotropy = 8.f;

    for (size_t i = 0; i < samplerCreateInfo.size(); ++i) {
        s_commonSamplers[i].Create(samplerCreateInfo[i]).SetDebugName(COMMON_SAMPLERS_DBG_NAMES[i]);
    }
}


static void CreateCommonSMSamplers()
{
    s_commonCmpSamplers.resize(CMP_SMP_ID_COUNT);

    std::vector<vkn::SamplerCreateInfo> samplerCreateInfo(CMP_SMP_ID_COUNT);

    samplerCreateInfo[CMP_SMP_ID_LINEAR_CLAMP_TO_BORDER_LESS].pDevice = &s_vkDevice;
    samplerCreateInfo[CMP_SMP_ID_LINEAR_CLAMP_TO_BORDER_LESS].magFilter = VK_FILTER_LINEAR;
    samplerCreateInfo[CMP_SMP_ID_LINEAR_CLAMP_TO_BORDER_LESS].minFilter = VK_FILTER_LINEAR;
    samplerCreateInfo[CMP_SMP_ID_LINEAR_CLAMP_TO_BORDER_LESS].mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
    samplerCreateInfo[CMP_SMP_ID_LINEAR_CLAMP_TO_BORDER_LESS].addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
    samplerCreateInfo[CMP_SMP_ID_LINEAR_CLAMP_TO_BORDER_LESS].addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
    samplerCreateInfo[CMP_SMP_ID_LINEAR_CLAMP_TO_BORDER_LESS].addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
    samplerCreateInfo[CMP_SMP_ID_LINEAR_CLAMP_TO_BORDER_LESS].borderColor = VK_BORDER_COLOR_FLOAT_OPAQUE_WHITE;
    samplerCreateInfo[CMP_SMP_ID_LINEAR_CLAMP_TO_BORDER_LESS].compareEnable = VK_TRUE;
    samplerCreateInfo[CMP_SMP_ID_LINEAR_CLAMP_TO_BORDER_LESS].compareOp = VK_COMPARE_OP_LESS;
    samplerCreateInfo[CMP_SMP_ID_LINEAR_CLAMP_TO_BORDER_LESS].mipLodBias = 0.f;
    samplerCreateInfo[CMP_SMP_ID_LINEAR_CLAMP_TO_BORDER_LESS].minLod = 0.f;
    samplerCreateInfo[CMP_SMP_ID_LINEAR_CLAMP_TO_BORDER_LESS].maxLod = VK_LOD_CLAMP_NONE;
    samplerCreateInfo[CMP_SMP_ID_LINEAR_CLAMP_TO_BORDER_LESS].anisotropyEnable = VK_FALSE;
    samplerCreateInfo[CMP_SMP_ID_LINEAR_CLAMP_TO_BORDER_LESS].unnormalizedCoordinates = VK_FALSE;

    samplerCreateInfo[CMP_SMP_ID_LINEAR_CLAMP_TO_BORDER_LESS_OR_EQUAL] = samplerCreateInfo[CMP_SMP_ID_LINEAR_CLAMP_TO_BORDER_LESS];
    samplerCreateInfo[CMP_SMP_ID_LINEAR_CLAMP_TO_BORDER_LESS_OR_EQUAL].compareOp = VK_COMPARE_OP_LESS_OR_EQUAL;

    samplerCreateInfo[CMP_SMP_ID_LINEAR_CLAMP_TO_BORDER_GREATER] = samplerCreateInfo[CMP_SMP_ID_LINEAR_CLAMP_TO_BORDER_LESS];
    samplerCreateInfo[CMP_SMP_ID_LINEAR_CLAMP_TO_BORDER_GREATER].compareOp = VK_COMPARE_OP_GREATER;
    samplerCreateInfo[CMP_SMP_ID_LINEAR_CLAMP_TO_BORDER_GREATER].borderColor = VK_BORDER_COLOR_FLOAT_OPAQUE_BLACK;

    samplerCreateInfo[CMP_SMP_ID_LINEAR_CLAMP_TO_BORDER_GREATER_OR_EQUAL] = samplerCreateInfo[CMP_SMP_ID_LINEAR_CLAMP_TO_BORDER_GREATER];
    samplerCreateInfo[CMP_SMP_ID_LINEAR_CLAMP_TO_BORDER_GREATER_OR_EQUAL].compareOp = VK_COMPARE_OP_GREATER_OR_EQUAL;

    for (size_t i = 0; i < samplerCreateInfo.size(); ++i) {
        s_commonCmpSamplers[i].Create(samplerCreateInfo[i]).SetDebugName(COMMON_CMP_SAMPLERS_DBG_NAMES[i]);
    }
}


static void WriteCommonDescriptorSet()
{
    const uint32_t setID = GetDescriptorSetIndex(CommonDescSetDesc{});

    for (size_t i = 0; i < s_commonSamplers.size(); ++i) {
        s_descriptorBuffer.WriteDescriptor(setID, COMMON_SAMPLERS_DESCRIPTOR_SLOT, i, s_commonSamplers[i]);
    }

    for (size_t i = 0; i < s_commonCmpSamplers.size(); ++i) {
        s_descriptorBuffer.WriteDescriptor(setID, COMMON_CMP_SAMPLERS_DESCRIPTOR_SLOT, i, s_commonCmpSamplers[i]);
    }

#ifdef ENG_BUILD_DEBUG
    s_descriptorBuffer.WriteDescriptor(setID, COMMON_DBG_CB_DESCRIPTOR_SLOT, 0, s_commonDbgConstBuffer);
#endif

    s_descriptorBuffer.WriteDescriptor(setID, COMMON_NAIN_CAM_DATA_CB_DESCRIPTOR_SLOT, 0, s_mainCamResources.camDataBuffer);
    s_descriptorBuffer.WriteDescriptor(setID, COMMON_CB_DESCRIPTOR_SLOT, 0, s_commonConstBuffer);
    
    for (size_t i = 0; i < COMMON_GEOM_STREAM_COUNT; ++i) {
        s_descriptorBuffer.WriteDescriptor(setID, COMMON_GEOM_STREAMS_DESCRIPTOR_SLOT, i, s_geomStreamBuffers[i]);
    }
    
    s_descriptorBuffer.WriteDescriptor(setID, COMMON_MESH_LOD_BUFFER_DESCRIPTOR_SLOT, 0, s_commonMeshLODBuffer);
    s_descriptorBuffer.WriteDescriptor(setID, COMMON_MESH_BUFFER_DESCRIPTOR_SLOT, 0, s_commonMeshBuffer);
    s_descriptorBuffer.WriteDescriptor(setID, COMMON_MATERIALS_DESCRIPTOR_SLOT, 0, s_commonMaterialBuffer);

    for (size_t i = 0; i < s_commonMaterialTextureViews.size(); ++i) {
        const vkn::TextureView& view = s_commonMaterialTextureViews[i];

        if (view.IsCreated()) {
            s_descriptorBuffer.WriteDescriptor(setID, COMMON_MTL_TEXTURES_DESCRIPTOR_SLOT, i, view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        }
    }

    for (size_t i = 0; i < s_commonMaterialSamplers.size(); ++i) {
        vkn::Sampler& sampler = s_commonMaterialSamplers[i];

        if (sampler.IsCreated()) {
            s_descriptorBuffer.WriteDescriptor(setID, COMMON_MTL_SAMPLERS_DESCRIPTOR_SLOT, i, sampler);
        }
    }

    s_descriptorBuffer.WriteDescriptor(setID, COMMON_INST_BUFFER_DESCRIPTOR_SLOT, 0, s_commonInstBuffer);

    s_descriptorBuffer.WriteDescriptor(setID, COMMON_DEPTH_DESCRIPTOR_SLOT, 0, s_depthRTView, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    s_descriptorBuffer.WriteDescriptor(setID, COMMON_HZB_DESCRIPTOR_SLOT, 0, s_mainCamResources.cullResources.hzbView, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
}


static void WriteDescriptorSets()
{
    WriteCommonDescriptorSet();
}


static glm::float3 CalcAnyTangent(const glm::float3& normal)
{
    const glm::float3 axis = glm::abs(normal.x) < 0.9f ? M3D_AXIS_X : M3D_AXIS_Y;
    return glm::normalize(axis - normal * glm::dot(normal, axis));
}


static std::vector<glm::float4> CalcMeshTangents(
    std::span<const IndexType> indices,
    std::span<const glm::float3> positions,
    std::span<const glm::float3> normals,
    std::span<const glm::float2> uvs
) {
    std::vector<glm::float3> uTangents(positions.size(), ZEROF3);
    std::vector<glm::float3> vTangents(positions.size(), ZEROF3);

    for (size_t tri = 0; tri + 2 < indices.size(); tri += 3) {
        const IndexType i0 = indices[tri + 0];
        const IndexType i1 = indices[tri + 1];
        const IndexType i2 = indices[tri + 2];

        const glm::float3 e1 = positions[i1] - positions[i0];
        const glm::float3 e2 = positions[i2] - positions[i0];

        const glm::float2 duv1 = uvs[i1] - uvs[i0];
        const glm::float2 duv2 = uvs[i2] - uvs[i0];

        const float det = duv1.x * duv2.y - duv2.x * duv1.y;

        if (glm::abs(det) < M3D_EPS) {
            // Degenerate UV mapping: this triangle has no meaningful tangent direction
            continue;
        }

        const float invDet = 1.f / det;

        const glm::float3 uDir = (e1 * duv2.y - e2 * duv1.y) * invDet;
        const glm::float3 vDir = (e2 * duv1.x - e1 * duv2.x) * invDet;

        for (const IndexType idx : { i0, i1, i2 }) {
            uTangents[idx] += uDir;
            vTangents[idx] += vDir;
        }
    }

    std::vector<glm::float4> tangents(positions.size());

    for (size_t i = 0; i < tangents.size(); ++i) {
        const float normalLength = glm::length(normals[i]);
        const glm::float3 normal = normalLength > M3D_EPS ? normals[i] / normalLength : M3D_AXIS_Z;

        glm::float3 tangent = uTangents[i] - normal * glm::dot(normal, uTangents[i]);
        const float tangentLength = glm::length(tangent);

        if (tangentLength > M3D_EPS) {
            tangent /= tangentLength;
        } else {
            tangent = CalcAnyTangent(normal);
        }

        // glTF V grows downwards while the normal map's +Y points up, so the expected bitangent is -dP/dv
        const float handedness = glm::dot(glm::cross(normal, tangent), -vTangents[i]) < 0.f ? -1.f : 1.f;

        tangents[i] = glm::float4(tangent, handedness);
    }

    return tangents;
}


struct SceneMeshLoadData
{
    GPU_Mesh                 mesh = {};
    std::vector<GPU_MeshLOD> lods;
    std::vector<IndexType>   indices; // All LODs, mesh-local vertex indices

    std::array<std::vector<uint32_t>, COMMON_GEOM_STREAM_COUNT> streams;
};


static SceneMeshLoadData LoadSceneMeshPrimitiveData(const gltf::Asset& asset, const gltf::Mesh& mesh, size_t primIdx)
{
    TM_MARKER_C_FMT(0x8b008b, "Mesh_%s_InstDataLoading", mesh.name.c_str());

    auto GetVertexAttribAccessor = [](const gltf::Asset& asset, const gltf::Primitive& primitive, std::string_view name) -> const gltf::Accessor*
    {
        const fastgltf::Attribute* pAttrib = primitive.findAttribute(name); 
        return pAttrib != primitive.attributes.cend() ? &asset.accessors[pAttrib->accessorIndex] : nullptr;
    }; 

    const gltf::Primitive& primitive = mesh.primitives[primIdx];

    CORE_ASSERT_MSG(primitive.indicesAccessor.has_value(), "%zu primitive of %s mesh doesn't contation index accessor", primIdx, mesh.name.c_str());
    const gltf::Accessor& indexAccessor = asset.accessors[primitive.indicesAccessor.value()];

    std::vector<IndexType> indices(indexAccessor.count);
    gltf::copyFromAccessor<IndexType>(asset, indexAccessor, indices.data());

    const gltf::Accessor* pPosAccessor = GetVertexAttribAccessor(asset, primitive, "POSITION");
    CORE_ASSERT_MSG(pPosAccessor != nullptr, "Failed to find POSITION vertex attribute accessor for %zu primitive of %s mesh", primIdx, mesh.name.c_str());

    std::vector<glm::float3> positions(pPosAccessor->count);
    gltf::copyFromAccessor<glm::float3>(asset, *pPosAccessor, positions.data());

    const gltf::Accessor* pNormAccessor = GetVertexAttribAccessor(asset, primitive, "NORMAL");
    CORE_ASSERT_MSG(pNormAccessor != nullptr, "Failed to find NORMAL vertex attribute accessor for %zu primitive of %s mesh", primIdx, mesh.name.c_str());
    CORE_ASSERT(pPosAccessor->count == pNormAccessor->count);
    
    std::vector<glm::float3> normals(pNormAccessor->count);
    gltf::copyFromAccessor<glm::float3>(asset, *pNormAccessor, normals.data());

    const gltf::Accessor* pUvAccessor = GetVertexAttribAccessor(asset, primitive, "TEXCOORD_0");
    CORE_ASSERT_MSG(pUvAccessor != nullptr, "Failed to find TEXCOORD_0 vertex attribute accessor for %zu primitive of %s mesh", primIdx, mesh.name.c_str());
    CORE_ASSERT(pPosAccessor->count == pUvAccessor->count);

    std::vector<glm::float2> uvs(pUvAccessor->count);
    gltf::copyFromAccessor<glm::float2>(asset, *pUvAccessor, uvs.data());

    const gltf::Accessor* pTangAccessor = GetVertexAttribAccessor(asset, primitive, "TANGENT");

    std::vector<glm::float4> tangents;

    if (pTangAccessor) {
        CORE_ASSERT(pPosAccessor->count == pTangAccessor->count);

        tangents.resize(pTangAccessor->count);
        gltf::copyFromAccessor<glm::float4>(asset, *pTangAccessor, tangents.data());
    } else {
        CORE_LOG_WARN("Failed to find TANGENT vertex attribute accessor for %zu primitive of %s mesh. Using runtime computed tangents", primIdx, mesh.name.c_str());

        tangents = CalcMeshTangents(indices, positions, normals, uvs);
    }

    CORE_ASSERT(pPosAccessor->min.has_value());
    const auto& aabbLCSMin = pPosAccessor->min.value();
    CORE_ASSERT(aabbLCSMin.size() == 3);

    CORE_ASSERT(pPosAccessor->max.has_value());
    const auto& aabbLCSMax = pPosAccessor->max.value();
    CORE_ASSERT(aabbLCSMax.size() == 3);

    glm::float3 minVert;
    if (aabbLCSMin.isType<std::int64_t>()) {
        minVert = glm::float3(aabbLCSMin.get<std::int64_t>(0), aabbLCSMin.get<std::int64_t>(1), aabbLCSMin.get<std::int64_t>(2));
    } else {
        minVert = glm::float3(aabbLCSMin.get<double>(0), aabbLCSMin.get<double>(1), aabbLCSMin.get<double>(2));
    }
    
    glm::float3 maxVert;
    if (aabbLCSMax.isType<std::int64_t>()) {
        maxVert = glm::float3(aabbLCSMax.get<std::int64_t>(0), aabbLCSMax.get<std::int64_t>(1), aabbLCSMax.get<std::int64_t>(2));
    } else {
        maxVert = glm::float3(aabbLCSMax.get<double>(0), aabbLCSMax.get<double>(1), aabbLCSMax.get<double>(2));
    }

    SceneMeshLoadData result = {};
    result.mesh.vertexCount = positions.size();

    {
        TM_MARKER_C_FMT(0x8b008b, "Mesh_%s_LODGeneration", mesh.name.c_str());

        std::vector<IndexType> currLodIndices = indices;
        std::vector<IndexType> nextLodIndices(currLodIndices.size());

        for (size_t i = 0; i < GEOM_MAX_LOD_COUNT; ++i) {
            GPU_MeshLOD lod = {};
            lod.firstIndex = result.indices.size();
            lod.indexCount = currLodIndices.size();

            CORE_LOG_TRACE("Mesh %s LOD %zu: index count: %u", mesh.name.c_str(), i, lod.indexCount);

            result.lods.emplace_back(lod);

            ++result.mesh.lodCount;

            result.indices.insert(result.indices.end(), currLodIndices.begin(), currLodIndices.end());
    
            const size_t nextLodIndexCountTarget = (size_t)(((float)currLodIndices.size() * LOD_SIMPLIFICATION_COEF) + 2) / 3 * 3;

            const float normalWeights[] = { 1.0f, 1.0f, 1.0f };

            const size_t nextLodIndexCount = meshopt_simplifyWithAttributes(
                nextLodIndices.data(),

                currLodIndices.data(),
                currLodIndices.size(),

                &positions[0].x,
                positions.size(),
                sizeof(glm::float3),

                &normals[0].x,
                sizeof(glm::float3),

                normalWeights,
                3,

                nullptr, // vertex_lock

                nextLodIndexCountTarget,
                LOD_SIMPLIFICATION_ERROR,

                0,
                nullptr
            );
    
            CORE_ASSERT_MSG(nextLodIndexCount <= currLodIndices.size(), "Mesh %s: LOD %zu has more indices %zu than previous %zu", mesh.name.c_str(), i, nextLodIndexCount, currLodIndices.size());
    
            if (nextLodIndexCount == 0 || nextLodIndexCount == currLodIndices.size()) {
                break;
            }
    
            nextLodIndices.resize(nextLodIndexCount);
            currLodIndices.swap(nextLodIndices);
        }
    }

    result.mesh.PackAABB_LCS(minVert, maxVert + M3D_EPS);

    static_assert(GEOM_STREAM_POSITION_VERT_SIZE == 2 * sizeof(uint32_t));
    static_assert(GEOM_STREAM_NORMAL_VERT_SIZE   == sizeof(uint32_t));
    static_assert(GEOM_STREAM_UV_VERT_SIZE       == sizeof(uint32_t));
    static_assert(GEOM_STREAM_TANGENT_VERT_SIZE  == sizeof(uint32_t));

    std::vector<uint32_t>& posStream = result.streams[COMMON_GEOM_STREAM_POSITION];
    posStream.reserve(positions.size() * GEOM_STREAM_POSITION_VERT_SIZE / sizeof(uint32_t));

    for (const glm::float3& pos : positions) {
        posStream.emplace_back(glm::packHalf2x16(glm::float2(pos.x, pos.y)));
        posStream.emplace_back(glm::packHalf2x16(glm::float2(pos.z, 0.f)));
    }

    std::vector<uint32_t>& normStream = result.streams[COMMON_GEOM_STREAM_NORMAL];
    normStream.reserve(normals.size() * GEOM_STREAM_NORMAL_VERT_SIZE / sizeof(uint32_t));

    for (const glm::float3& normal : normals) {
        normStream.emplace_back(glm::packSnorm4x8(glm::float4(normal.x, normal.y, normal.z, 0.f)));
    }

    std::vector<uint32_t>& uvStream = result.streams[COMMON_GEOM_STREAM_UV];
    uvStream.reserve(uvs.size() * GEOM_STREAM_UV_VERT_SIZE / sizeof(uint32_t));

    for (const glm::float2& uv : uvs) {
        uvStream.emplace_back(glm::packHalf2x16(uv));
    }

    std::vector<uint32_t>& tangStream = result.streams[COMMON_GEOM_STREAM_TANGENT];
    tangStream.reserve(tangents.size() * GEOM_STREAM_TANGENT_VERT_SIZE / sizeof(uint32_t));

    for (const glm::float4& tang : tangents) {
        tangStream.emplace_back(glm::packSnorm4x8(glm::float4(tang.x, tang.y, tang.z, tang.w > 0.f ? 1.f : -1.f)));
    }

    return result;
}


static void AppendSceneMeshData(const SceneMeshLoadData& data)
{
    GPU_Mesh mesh = data.mesh;
    mesh.firstVertex = s_cpuGeomStreamBuffers[COMMON_GEOM_STREAM_POSITION].size() * sizeof(uint32_t) / GEOM_STREAM_POSITION_VERT_SIZE;
    mesh.firstLOD = s_cpuMeshLODData.size();

    const size_t firstIndex = s_cpuGeomIndexBuffer.size();

    for (GPU_MeshLOD lod : data.lods) {
        lod.firstIndex += firstIndex;
        s_cpuMeshLODData.emplace_back(lod);
    }

    s_cpuGeomIndexBuffer.insert(s_cpuGeomIndexBuffer.end(), data.indices.begin(), data.indices.end());

    s_cpuMeshData.emplace_back(mesh);

    for (size_t i = 0; i < COMMON_GEOM_STREAM_COUNT; ++i) {
        s_cpuGeomStreamBuffers[i].insert(s_cpuGeomStreamBuffers[i].end(), data.streams[i].begin(), data.streams[i].end());
    }
}


static void LoadSceneMeshData(const gltf::Asset& asset)
{
    TM_MARKER_C(0x8b008b, "LoadSceneMeshData");

    eng::Timer timer;

    std::vector<std::pair<const gltf::Mesh*, size_t>> primitives;

    for (const gltf::Mesh& mesh : asset.meshes) {
        for (size_t primIdx = 0; primIdx < mesh.primitives.size(); ++primIdx) {
            primitives.emplace_back(&mesh, primIdx);
        }
    }

    std::vector<SceneMeshLoadData> meshLoadData(primitives.size());

    std::transform(std::execution::par, primitives.begin(), primitives.end(), meshLoadData.begin(), [&](const auto& primitive) {
        return LoadSceneMeshPrimitiveData(asset, *primitive.first, primitive.second);
    });

    for (SceneMeshLoadData& data : meshLoadData) {
        AppendSceneMeshData(data);
        data = {};
    }

    CORE_LOG_INFO("FastGLTF: Mesh loading finished: %f ms", timer.End().GetDuration<float, std::milli>());
}


static VkFilter ConvertGltfFilter(gltf::Filter filter)
{
    switch (filter) {
        case gltf::Filter::Nearest: return VK_FILTER_NEAREST;
        case gltf::Filter::Linear:  return VK_FILTER_LINEAR;
        case gltf::Filter::NearestMipMapNearest: return VK_FILTER_NEAREST;
        case gltf::Filter::LinearMipMapNearest:  return VK_FILTER_LINEAR;
        case gltf::Filter::NearestMipMapLinear:  return VK_FILTER_NEAREST;
        case gltf::Filter::LinearMipMapLinear:   return VK_FILTER_LINEAR;
        default:
            CORE_ASSERT_FAIL("Unsupported glTF filter");
            return {};
    }
}


static VkSamplerMipmapMode GetGltfFilterSamplerMipmapMode(gltf::Filter filter)
{
    switch (filter) {
        case gltf::Filter::Nearest: return VK_SAMPLER_MIPMAP_MODE_NEAREST;
        case gltf::Filter::Linear:  return VK_SAMPLER_MIPMAP_MODE_NEAREST;
        case gltf::Filter::NearestMipMapNearest: return VK_SAMPLER_MIPMAP_MODE_NEAREST;
        case gltf::Filter::LinearMipMapNearest:  return VK_SAMPLER_MIPMAP_MODE_NEAREST;
        case gltf::Filter::NearestMipMapLinear:  return VK_SAMPLER_MIPMAP_MODE_LINEAR;
        case gltf::Filter::LinearMipMapLinear:   return VK_SAMPLER_MIPMAP_MODE_LINEAR;
        default:
            CORE_ASSERT_FAIL("Unsupported glTF filter");
            return {};
    }
}


static bool IsGltfFilterMipmapped(gltf::Filter filter)
{
    switch (filter) {
        case gltf::Filter::Nearest:
        case gltf::Filter::Linear:
            return false;
        case gltf::Filter::NearestMipMapNearest:
        case gltf::Filter::LinearMipMapNearest: 
        case gltf::Filter::NearestMipMapLinear: 
        case gltf::Filter::LinearMipMapLinear:
            return true;
        default:
            CORE_ASSERT_FAIL("Unsupported glTF filter");
            return {};
    }
}


static VkSamplerAddressMode ConvertGltfWrap(gltf::Wrap wrap)
{
    switch (wrap) {
        case gltf::Wrap::ClampToEdge:    return VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        case gltf::Wrap::MirroredRepeat: return VK_SAMPLER_ADDRESS_MODE_MIRRORED_REPEAT;
        case gltf::Wrap::Repeat:         return VK_SAMPLER_ADDRESS_MODE_REPEAT;
        default:
            CORE_ASSERT_FAIL("Unsupported glTF wrap");
            return VK_SAMPLER_ADDRESS_MODE_REPEAT;
    }
}


static void LoadSceneSamplersData(const gltf::Asset& asset)
{
    TM_MARKER_C(0x8b008b, "LoadSceneSamplersData");
    
    eng::Timer timer;

    static constexpr uint32_t defaultSmpCount = 1u;
    static constexpr uint32_t maxSmpCount = GPU_GeomMatTex::MAX_SMP_COUNT;

    const uint32_t smpCount = defaultSmpCount + asset.samplers.size();

    CORE_ASSERT_MSG(asset.samplers.size() <= GPU_GeomMatTex::MAX_SMP_COUNT - defaultSmpCount,
        "Scene has more samplers (%zu) than maximum allowed (%u)", asset.samplers.size(), GPU_GeomMatTex::MAX_SMP_COUNT - defaultSmpCount);

    s_cpuGeomMatSamplerDescs.clear();
    s_cpuGeomMatSamplerDescs.reserve(smpCount);

    GeomMatSamplerDesc defaultSmpDesc = {};
    defaultSmpDesc.index = GPU_GeomMatTex::DEFAULT_SMP_ID;

    s_cpuGeomMatSamplerDescs.emplace_back(defaultSmpDesc);

    for (uint32_t i = 0; i < asset.samplers.size(); ++i) {
        const gltf::Sampler& sampler = asset.samplers[i];

        GeomMatSamplerDesc desc = {};

        if (sampler.minFilter.has_value()) {
            desc.minFilter  = ConvertGltfFilter(sampler.minFilter.value());
            desc.mipmapMode = GetGltfFilterSamplerMipmapMode(sampler.minFilter.value());
            desc.useMipmaps = IsGltfFilterMipmapped(sampler.minFilter.value());
        }

        if (sampler.magFilter.has_value()) {
            desc.magFilter = ConvertGltfFilter(sampler.magFilter.value());
        }

        desc.wrapU = ConvertGltfWrap(sampler.wrapS);
        desc.wrapV = ConvertGltfWrap(sampler.wrapT);

        desc.index = i;
        
        s_cpuGeomMatSamplerDescs.emplace_back(desc);
    }

    CORE_LOG_INFO("FastGLTF: Material samplers data loading finished: %f ms", timer.End().GetDuration<float, std::milli>());
}


static void LoadSceneMaterialData(const gltf::Asset& asset)
{
    TM_MARKER_C(0x8b008b, "LoadSceneMaterialData");

    eng::Timer timer;

    s_cpuMaterialData.reserve(asset.materials.size());
    s_cpuMaterialData.clear();

    s_cpuMatTexSrgbFlags.assign(asset.images.size(), false);

    for (const gltf::Material& material : asset.materials) {
        GPU_GeomMaterial mtl = {};

        const gltf::PBRData& pbrData = material.pbrData;
        
        mtl.albedoMult.x = pbrData.baseColorFactor.x();
        mtl.albedoMult.y = pbrData.baseColorFactor.y();
        mtl.albedoMult.z = pbrData.baseColorFactor.z();
        mtl.albedoMult.w = pbrData.baseColorFactor.w();
        mtl.metalnessScale = pbrData.metallicFactor;
        mtl.roughnessScale = pbrData.roughnessFactor;

        const auto& albedoTexOpt = pbrData.baseColorTexture;
        if (albedoTexOpt.has_value()) {
            const size_t textureIndex = albedoTexOpt.value().textureIndex;
            const gltf::Texture& tex = asset.textures[textureIndex];
            
            if (tex.imageIndex.has_value()) {
                const size_t imageIndex = tex.imageIndex.value();

                mtl.albedoTex.ID = imageIndex;
                s_cpuMatTexSrgbFlags[imageIndex] = true;

                mtl.albedoTex.samplerID = tex.samplerIndex.value_or(GPU_GeomMatTex::DEFAULT_SMP_ID);
            }
        }

        mtl.normalScale = 1.f;

        const auto& normalTexOpt = material.normalTexture;
        if (normalTexOpt.has_value()) {
            const gltf::Texture& tex = asset.textures[normalTexOpt.value().textureIndex];

            mtl.normalTex.ID = tex.imageIndex.value_or(GPU_GeomMatTex::INVALID_TEX_ID);
            mtl.normalTex.samplerID = tex.samplerIndex.value_or(GPU_GeomMatTex::DEFAULT_SMP_ID);;
        
            mtl.normalScale = normalTexOpt.value().scale;
        }

        const auto& mrTexOpt = material.pbrData.metallicRoughnessTexture;
        if (mrTexOpt.has_value()) {
            const gltf::Texture& tex = asset.textures[mrTexOpt.value().textureIndex];

            mtl.metalRoughTex.ID = tex.imageIndex.value_or(GPU_GeomMatTex::INVALID_TEX_ID);
            mtl.metalRoughTex.samplerID = tex.samplerIndex.value_or(GPU_GeomMatTex::DEFAULT_SMP_ID);;
        }

        mtl.aoCoef = 1.f;

        const auto& aoTexOpt = material.occlusionTexture;
        if (aoTexOpt.has_value()) {
            const gltf::Texture& tex = asset.textures[aoTexOpt.value().textureIndex];

            mtl.aoTex.ID = tex.imageIndex.value_or(GPU_GeomMatTex::INVALID_TEX_ID);
            mtl.aoTex.samplerID = tex.samplerIndex.value_or(GPU_GeomMatTex::DEFAULT_SMP_ID);;
        
            mtl.aoCoef = aoTexOpt.value().strength;
        }

        const auto& emissiveTexOpt = material.emissiveTexture;
        if (emissiveTexOpt.has_value()) {
            const size_t textureIndex = emissiveTexOpt.value().textureIndex;
            const gltf::Texture& tex = asset.textures[textureIndex];

            if (tex.imageIndex.has_value()) {
                const size_t imageIndex = tex.imageIndex.value();

                mtl.emissiveTex.ID = imageIndex;
                s_cpuMatTexSrgbFlags[imageIndex] = true;

                mtl.emissiveTex.samplerID = tex.samplerIndex.value_or(GPU_GeomMatTex::DEFAULT_SMP_ID);;
            }
        }

        mtl.emissiveMult.x = material.emissiveFactor.x() * material.emissiveStrength;
        mtl.emissiveMult.y = material.emissiveFactor.y() * material.emissiveStrength;
        mtl.emissiveMult.z = material.emissiveFactor.z() * material.emissiveStrength;
        
        switch(material.alphaMode) {
            case gltf::AlphaMode::Opaque:
                mtl.type = material.doubleSided ? GEOM_MAT_TYPE_OPAQUE_DS : GEOM_MAT_TYPE_OPAQUE;
                break;
            case gltf::AlphaMode::Mask:
                mtl.type = material.doubleSided ? GEOM_MAT_TYPE_AKILL_DS : GEOM_MAT_TYPE_AKILL;
                break;
            case gltf::AlphaMode::Blend:
                CORE_LOG_WARN("Materials %s is transparent which is not supported yet", material.name.c_str());
                mtl.type = material.doubleSided ? GEOM_MAT_TYPE_OPAQUE_DS : GEOM_MAT_TYPE_OPAQUE;
                break;
        }

        mtl.alphaRef = material.alphaCutoff;

        s_cpuMaterialData.emplace_back(mtl);
    }

    CORE_LOG_INFO("FastGLTF: Materials data loading finished: %f ms", timer.End().GetDuration<float, std::milli>());
}


template <typename Source>
static std::span<const std::byte> GetGltfSourceBytes(const Source& source)
{
    return std::span<const std::byte>(source.bytes.data(), source.bytes.size());
}


static void LoadSceneTexturesData(const gltf::Asset& asset, const fs::path& dirPath)
{
    TM_MARKER_C(0x8b008b, "LoadSceneTexturesData");

    eng::Timer timer;

    CORE_ASSERT_MSG(asset.images.size() <= COMMON_MATERIAL_TEXTURES_COUNT,
        "Scene texture buffer count overflow: %zu (max: %u)", asset.images.size(), COMMON_MATERIAL_TEXTURES_COUNT);

    const uint32_t texCount = glm::min((uint32_t)asset.images.size(), COMMON_MATERIAL_TEXTURES_COUNT);

    auto LoadTexture = [&](size_t i) -> TextureLoadData {
        TM_MARKER_C_FMT(0x8b008b, "Texture_%zu", i);

        const gltf::Image& image = asset.images[i];

        TextureLoadData texData = {};
        const bool sRGB = s_cpuMatTexSrgbFlags[i];

        auto LoadFromBytes = [&](std::span<const std::byte> bytes) {
            if (!bytes.empty()) {
                texData.Load(bytes.data(), bytes.size(), sRGB);
            }
        };

        std::visit(
            gltf::visitor {
                [](const auto& arg){},
                [&](const gltf::sources::URI& filePath) {
                    const fs::path path = filePath.uri.isLocalPath() ? fs::absolute(dirPath / filePath.uri.fspath()) : filePath.uri.fspath();
                    texData.Load(path, sRGB);
                },
                [&](const gltf::sources::Array& array) {
                    LoadFromBytes(GetGltfSourceBytes(array));
                },
                [&](const gltf::sources::Vector& vector) {
                    LoadFromBytes(GetGltfSourceBytes(vector));
                },
                [&](const gltf::sources::ByteView& view) {
                    LoadFromBytes(GetGltfSourceBytes(view));
                },
                [&](const gltf::sources::BufferView& view) {
                    const gltf::BufferView& bufferView = asset.bufferViews[view.bufferViewIndex];
                    const gltf::Buffer& buffer = asset.buffers[bufferView.bufferIndex];

                    const size_t offset = bufferView.byteOffset;
                    const size_t length = bufferView.byteLength;

                    const std::span<const std::byte> bufferBytes = std::visit(gltf::visitor {
                        [](const auto& arg) { return std::span<const std::byte>{}; },
                        [](const gltf::sources::Array& array) { return GetGltfSourceBytes(array); },
                        [](const gltf::sources::Vector& vector) { return GetGltfSourceBytes(vector); },
                        [](const gltf::sources::ByteView& view) { return GetGltfSourceBytes(view); },
                    },
                    buffer.data);

                    if (offset <= bufferBytes.size() && length <= bufferBytes.size() - offset) {
                        LoadFromBytes(bufferBytes.subspan(offset, length));
                    }
                },
            },
        image.data);

        if (!texData.IsLoaded()) {
            CORE_LOG_WARN("Failed to load image: %s", image.name.c_str());
        }

        texData.SetName(image.name);

        return texData;
    };

    s_cpuMatTexLoadData.clear();
    s_cpuMatTexLoadData.resize(texCount);

    const auto texIndices = std::views::iota(size_t(0), size_t(texCount));
    std::transform(std::execution::par, texIndices.begin(), texIndices.end(), s_cpuMatTexLoadData.begin(), LoadTexture);

    auto InvalidateIfNotLoaded = [](GPU_GeomMatTex& tex) {
        if (tex.ID != GPU_GeomMatTex::INVALID_TEX_ID && (tex.ID >= s_cpuMatTexLoadData.size() || !s_cpuMatTexLoadData[tex.ID].IsLoaded())) {
            tex.ID = GPU_GeomMatTex::INVALID_TEX_ID;
        }
    };

    for (GPU_GeomMaterial& material : s_cpuMaterialData) {
        InvalidateIfNotLoaded(material.albedoTex);
        InvalidateIfNotLoaded(material.normalTex);
        InvalidateIfNotLoaded(material.metalRoughTex);
        InvalidateIfNotLoaded(material.aoTex);
        InvalidateIfNotLoaded(material.emissiveTex);
    }

    CORE_LOG_INFO("FastGLTF: Textures data loading finished: %f ms", timer.End().GetDuration<float, std::milli>());
}


static void LoadSceneInstData(const gltf::Asset& asset)
{
    TM_MARKER_C(0x8b008b, "LoadSceneInstData");

    eng::Timer timer;

    size_t meshInstCount = 0;

    for (size_t sceneId = 0; sceneId < asset.scenes.size(); ++sceneId) {
        gltf::iterateSceneNodes(asset, sceneId, gltf::math::fmat4x4(1.f), [&meshInstCount, &asset](auto&& node, auto&& trs)
        {    
            if (node.meshIndex.has_value()) {
                const uint32_t meshIdx = node.meshIndex.value();
                meshInstCount += asset.meshes[meshIdx].primitives.size();
            }
        });
    }

    std::vector<uint32_t> meshBaseIdxOffsets(asset.meshes.size());
    for (size_t i = 1; i < meshBaseIdxOffsets.size(); ++i) {
        meshBaseIdxOffsets[i] = meshBaseIdxOffsets[i - 1] + asset.meshes[i - 1].primitives.size();
    }

    s_cpuInstData.reserve(meshInstCount);
    s_cpuInstData.clear();

    auto GetInstAABB = [&](uint32_t meshIdx, const glm::float4x4& wMatr) -> math::AABB
    {
        const GPU_Mesh& mesh = s_cpuMeshData[meshIdx];
        
        return GetWorldAABB(mesh.GetAABB_LCS(), wMatr);
    };

    for (size_t sceneId = 0; sceneId < asset.scenes.size(); ++sceneId) {
        gltf::iterateSceneNodes(asset, sceneId, gltf::math::fmat4x4(1.f), [&](auto&& node, auto&& trs)
        {
            static_assert(sizeof(trs) == sizeof(glm::float4x4));
    
            glm::float4x4 transform(1.f);
            memcpy(&transform, &trs, sizeof(transform));
    
            if (node.meshIndex.has_value()) {                
                const uint32_t meshIdx = node.meshIndex.value();
                const gltf::Mesh& mesh = asset.meshes[meshIdx];

                const uint32_t baseIdx = meshBaseIdxOffsets[meshIdx];

                for (uint32_t i = 0; i < mesh.primitives.size(); ++i) {
                    const gltf::Primitive& primitive = mesh.primitives[i];

                    GPU_GeomInst inst = {};

                    inst.meshID = baseIdx + i;

                    static constexpr uint32_t MAX_MESH_ID = (1u << GPU_GeomSortKey::GEOM_SORT_MESH_BITS) - 1;
                    CORE_ASSERT_MSG(inst.meshID <= MAX_MESH_ID, "For now GPU sort key supports only mesh IDs less or equal to %u", MAX_MESH_ID);

                    CORE_ASSERT_MSG(primitive.materialIndex.has_value(), "Some of mesh %s primitive doesn't have material", mesh.name.c_str());
                    inst.materialID = primitive.materialIndex.value();

                    s_geomPerMatTypeCounts[s_cpuMaterialData[inst.materialID].type] += 1;

                    static constexpr uint32_t MAX_MATERIAL_ID = (1u << GPU_GeomSortKey::GEOM_SORT_MAT_ID_BITS) - 1;
                    CORE_ASSERT_MSG(inst.materialID <= MAX_MATERIAL_ID, "For now GPU sort key supports only material IDs less or equal to %u", MAX_MATERIAL_ID);

                    inst.matrWCS = glm::transpose(transform);
                    inst.SetAABB_WCS(GetInstAABB(inst.meshID, transform));

                    s_cpuInstData.emplace_back(inst);
                }
            } else if (!s_mainCameraLoaded && node.cameraIndex.has_value()) {
                const gltf::Camera& camera = asset.cameras[node.cameraIndex.value()];

                s_mainCamera.SetTransform(transform);

                if (std::holds_alternative<gltf::Camera::Perspective>(camera.camera)) {
                    const gltf::Camera::Perspective& proj = std::get<gltf::Camera::Perspective>(camera.camera);

                    s_mainCamera.SetPerspProjection(proj.yfov, (float)s_pWnd->GetWidth() / s_pWnd->GetHeight(), proj.znear, 
                        proj.zfar.has_value() ? proj.zfar.value() : CAMERA_ZFAR);
                } else {
                    const gltf::Camera::Orthographic& proj = std::get<gltf::Camera::Orthographic>(camera.camera);

                    s_mainCamera.SetOrthoProjection(-proj.xmag, proj.xmag, -proj.ymag, proj.ymag, proj.znear, proj.zfar);
                }

                s_mainCameraLoaded = true;
            }
        });
    }

    uint32_t base = 0;
    for (uint32_t i = 0; i < GEOM_MAT_TYPE_COUNT; ++i) {
        s_geomPerMatTypeOffsets[i] = base;
        base += s_geomPerMatTypeCounts[i];
    }

    CORE_LOG_INFO("FastGLTF: Instance data loading finished: %f ms", timer.End().GetDuration<float, std::milli>());
}


static void UploadGPUGeomStream(GPU_GeomStreamID ID)
{
    const size_t gpuStreamSize = s_cpuGeomStreamBuffers[ID].size() * sizeof(uint32_t);

    vkn::AllocationInfo streamBufAllocInfo = {};
    streamBufAllocInfo.flags = VMA_ALLOCATION_CREATE_STRATEGY_MIN_MEMORY_BIT;
    streamBufAllocInfo.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;

    s_geomStreamBuffers[ID]
        .Create(&s_vkDevice, gpuStreamSize, VK_BUFFER_USAGE_2_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_2_TRANSFER_DST_BIT, streamBufAllocInfo)
        .SetDebugName("COMMON_GEOM_STREAM_%s", COMMON_GEOM_STREAM_DBG_NAMES[ID]);

    UploadBuffer(s_geomStreamBuffers[ID], s_cpuGeomStreamBuffers[ID].data(), gpuStreamSize);
}


static void UploadGPUMeshData()
{
    TM_MARKER_C(0x8b008b, "UploadGPUMeshData");

    eng::Timer timer;

    for (size_t i = 0; i < COMMON_GEOM_STREAM_COUNT; ++i) {
        UploadGPUGeomStream(static_cast<GPU_GeomStreamID>(i));
    }

    const size_t gpuIndexBufferSize = s_cpuGeomIndexBuffer.size() * sizeof(IndexType);

    vkn::AllocationInfo idxBufAllocInfo = {};
    idxBufAllocInfo.flags = VMA_ALLOCATION_CREATE_STRATEGY_MIN_MEMORY_BIT;
    idxBufAllocInfo.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;

    s_geomIndexBuffer
        .Create(&s_vkDevice, gpuIndexBufferSize, VK_BUFFER_USAGE_2_INDEX_BUFFER_BIT | VK_BUFFER_USAGE_2_TRANSFER_DST_BIT, idxBufAllocInfo)
        .SetDebugName("COMMON_IB");

    UploadBuffer(s_geomIndexBuffer, s_cpuGeomIndexBuffer.data(), gpuIndexBufferSize);


    s_commonMeshBuffer
        .CreateStorageBuffer<GPU_Mesh>(&s_vkDevice, s_cpuMeshData.size(), VK_BUFFER_USAGE_2_TRANSFER_DST_BIT)
        .SetDebugName("COMMON_MESH_BUFFER");

    UploadBuffer(s_commonMeshBuffer, s_cpuMeshData.data(), s_cpuMeshData.size() * sizeof(GPU_Mesh));


    s_commonMeshLODBuffer
        .CreateStorageBuffer<GPU_MeshLOD>(&s_vkDevice, s_cpuMeshLODData.size(), VK_BUFFER_USAGE_2_TRANSFER_DST_BIT)
        .SetDebugName("COMMON_MESH_LOD_BUFFER");

    UploadBuffer(s_commonMeshLODBuffer, s_cpuMeshLODData.data(), s_cpuMeshLODData.size() * sizeof(GPU_MeshLOD));

    CORE_LOG_INFO("FastGLTF: Mesh data GPU upload finished: %f ms", timer.End().GetDuration<float, std::milli>());
}


static void UploadGPUGeomMatSamplerData()
{
    TM_MARKER_C(0x8b008b, "UploadGPUGeomMatSamplerData");

    eng::Timer timer;

    s_commonMaterialSamplers.resize(GPU_GeomMatTex::MAX_SMP_COUNT);

    for (const GeomMatSamplerDesc& desc : s_cpuGeomMatSamplerDescs) {
        vkn::SamplerCreateInfo info = {};

        info.pDevice = &s_vkDevice;
        info.magFilter = desc.magFilter;
        info.minFilter = desc.minFilter;
        info.mipmapMode = desc.mipmapMode;
        info.addressModeU = desc.wrapU;
        info.addressModeV = desc.wrapV;
        info.addressModeW = VK_SAMPLER_ADDRESS_MODE_REPEAT;
        info.mipLodBias = 0.f;
        info.minLod = 0.f;
        info.maxLod = desc.useMipmaps ? VK_LOD_CLAMP_NONE : 0.f;
        info.anisotropyEnable = VK_FALSE;
        info.maxAnisotropy = 1.f;
        info.compareEnable = VK_FALSE;
        info.unnormalizedCoordinates = VK_FALSE;

        const uint32_t index = desc.index;

        s_commonMaterialSamplers[index].Create(info);

        if (index == GPU_GeomMatTex::DEFAULT_SMP_ID) {
            s_commonMaterialSamplers[index].SetDebugName("MTL_SMP_DEFAULT");
        } else {
            s_commonMaterialSamplers[index].SetDebugName("MTL_SMP_%u", index);
        }
    }

    CORE_LOG_INFO("FastGLTF: Material samplers GPU upload finished: %f ms", timer.End().GetDuration<float, std::milli>());
}


static void UploadGPUGeomMatTexData()
{
    TM_MARKER_C(0x8b008b, "UploadGPUGeomMatTexData");

    eng::Timer timer;

    s_commonMaterialTextures.resize(s_cpuMatTexLoadData.size());
    s_commonMaterialTextureViews.resize(s_cpuMatTexLoadData.size());

    for (size_t i = 0; i < s_cpuMatTexLoadData.size(); ++i) {
        const size_t textureIdx = i;

        const TextureLoadData& texData = s_cpuMatTexLoadData[textureIdx];

        if (!texData.IsLoaded()) {
            continue;
        }

        vkn::AllocationInfo imageAllocInfo = {};
        imageAllocInfo.flags = VMA_ALLOCATION_CREATE_STRATEGY_MIN_MEMORY_BIT;
        imageAllocInfo.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;

        vkn::TextureCreateInfo imageCreateInfo = {};

        imageCreateInfo.pDevice = &s_vkDevice;
        imageCreateInfo.type = VK_IMAGE_TYPE_2D;
        imageCreateInfo.extent.width = texData.GetWidth();
        imageCreateInfo.extent.height = texData.GetHeight();
        imageCreateInfo.extent.depth = 1;
        imageCreateInfo.format = texData.GetFormat();
        imageCreateInfo.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
        imageCreateInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        imageCreateInfo.mipLevels = texData.GetMipsCount();
        imageCreateInfo.arrayLayers = 1;
        imageCreateInfo.samples = VK_SAMPLE_COUNT_1_BIT;
        imageCreateInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
        imageCreateInfo.pAllocInfo = &imageAllocInfo;

        vkn::Texture& sceneImage = s_commonMaterialTextures[textureIdx];
        sceneImage.Create(imageCreateInfo).SetDebugName("COMMON_MTL_TEXTURE_%zu", textureIdx);

        VkComponentMapping mapping = { VK_COMPONENT_SWIZZLE_R, VK_COMPONENT_SWIZZLE_G, VK_COMPONENT_SWIZZLE_B, VK_COMPONENT_SWIZZLE_A };
        
        VkImageSubresourceRange subresourceRange = {};
        subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        subresourceRange.baseMipLevel = 0;
        subresourceRange.levelCount = VK_REMAINING_MIP_LEVELS;
        subresourceRange.baseArrayLayer = 0;
        subresourceRange.layerCount = VK_REMAINING_ARRAY_LAYERS;

        vkn::TextureView& sceneImageView = s_commonMaterialTextureViews[textureIdx];

        sceneImageView.Create(sceneImage, mapping, subresourceRange).SetDebugName("COMMON_MTL_TEXTURE_VIEW_%zu", textureIdx);

        UploadViaStaging(texData.GetData(), texData.GetMemorySize(), [&](vkn::CmdBuffer& cmdBuffer) {
            vkn::Texture& texture = s_commonMaterialTextures[textureIdx];

            cmdBuffer
                .BeginBarrierList()
                    .AddTextureBarrier(
                        texture,
                        VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                        VK_PIPELINE_STAGE_2_TRANSFER_BIT,
                        VK_ACCESS_2_TRANSFER_WRITE_BIT,
                        VK_IMAGE_ASPECT_COLOR_BIT,
                        0,
                        1)
                .Push();

            vkn::BufferToTextureCopyInfo copyInfo = {};
            copyInfo.texSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
            copyInfo.texSubresource.mipLevel = 0;
            copyInfo.texSubresource.baseArrayLayer = 0;
            copyInfo.texSubresource.layerCount = 1;
            copyInfo.texExtent = texture.GetSize();

            cmdBuffer.CmdCopyBuffer(s_commonStagingBuffer, texture, copyInfo);

            GenerateTextureMipmaps(cmdBuffer, texture);

            cmdBuffer
                .BeginBarrierList()
                    .AddTextureBarrier(
                        texture, 
                        VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, 
                        VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, 
                        VK_ACCESS_2_SHADER_READ_BIT, 
                        VK_IMAGE_ASPECT_COLOR_BIT)
                .Push();
        });
    }

    CORE_LOG_INFO("FastGLTF: Material textures GPU upload finished: %f ms", timer.End().GetDuration<float, std::milli>());
}


static void UploadGPUMaterialData()
{
    TM_MARKER_C(0x8b008b, "UploadGPUMaterialData");

    eng::Timer timer;

    s_commonMaterialBuffer
        .CreateStorageBuffer<GPU_GeomMaterial>(&s_vkDevice, s_cpuMaterialData.size(), VK_BUFFER_USAGE_2_TRANSFER_DST_BIT)
        .SetDebugName("COMMON_MATERIAL_DATA");

    UploadBuffer(s_commonMaterialBuffer, s_cpuMaterialData.data(), s_cpuMaterialData.size() * sizeof(GPU_GeomMaterial));

    CORE_LOG_INFO("FastGLTF: Material data GPU upload finished: %f ms", timer.End().GetDuration<float, std::milli>());
}


static void UploadGPUInstData()
{
    TM_MARKER_C(0x8b008b, "UploadGPUInstData");

    eng::Timer timer;

    s_commonInstBuffer
        .CreateStorageBuffer<GPU_GeomInst>(&s_vkDevice, s_cpuInstData.size(), VK_BUFFER_USAGE_2_TRANSFER_DST_BIT)
        .SetDebugName("COMMON_INSTANCE_BUFFER");

    UploadBuffer(s_commonInstBuffer, s_cpuInstData.data(), s_cpuInstData.size() * sizeof(GPU_GeomInst));

    CORE_LOG_INFO("FastGLTF: Instance data GPU upload finished: %f ms", timer.End().GetDuration<float, std::milli>());
}


static void UploadGPUResources()
{
    TM_MARKER_C(0x8b008b, "UploadGPUResources");

    eng::Timer timer;

    UploadGPUMeshData();
    UploadGPUInstData();
    UploadGPUGeomMatSamplerData();
    UploadGPUGeomMatTexData();
    UploadGPUMaterialData();

    CORE_LOG_INFO("GPU resources upload finished: %f ms", timer.End().GetDuration<float, std::milli>());
}


static void LoadScene(const fs::path& filepath)
{
    const std::string strPath = filepath.string();

    if (!fs::exists(filepath)) {
		CORE_ASSERT_FAIL("Unknown scene path: %s", strPath.c_str());
		return;
	}
    
    TM_MARKER_C(0x8b008b, "LoadScene");
    
    eng::Timer timer;

    static constexpr gltf::Extensions requiredExtensions =
        gltf::Extensions::KHR_mesh_quantization |
        gltf::Extensions::KHR_materials_ior |
        gltf::Extensions::KHR_materials_emissive_strength |
        gltf::Extensions::KHR_lights_punctual |
        gltf::Extensions::KHR_materials_transmission |
        gltf::Extensions::KHR_texture_transform |
        gltf::Extensions::KHR_materials_variants |
        gltf::Extensions::KHR_materials_specular;

    gltf::Parser parser(requiredExtensions);

    constexpr gltf::Options options =
        gltf::Options::DontRequireValidAssetMember |
        gltf::Options::LoadExternalBuffers |
        gltf::Options::GenerateMeshIndices;

    gltf::Expected<gltf::MappedGltfFile> gltfFile = gltf::MappedGltfFile::FromPath(filepath);
    if (!gltfFile) {
        CORE_ASSERT_FAIL("Failed to open glTF file: %s", gltf::getErrorMessage(gltfFile.error()).data());
        return;
    }

    gltf::Expected<gltf::Asset> asset = parser.loadGltf(gltfFile.get(), filepath.parent_path(), options);
    if (asset.error() != gltf::Error::None) {
        CORE_ASSERT_FAIL("Failed to load glTF: : %s", gltf::getErrorMessage(asset.error()).data());
        return;
    }

    LoadSceneMeshData(asset.get());
    LoadSceneMaterialData(asset.get());
    LoadSceneSamplersData(asset.get());
    LoadSceneTexturesData(asset.get(), filepath.parent_path());
    LoadSceneInstData(asset.get());

    if (!s_mainCameraLoaded) {
        s_mainCamera.SetPosition(glm::float3(0.f, 0.f, 16.f));
        s_mainCamera.SetRotation(glm::quatLookAt(-M3D_AXIS_Z, M3D_AXIS_Y));
        s_mainCamera.SetPerspProjection(glm::radians(90.f), (float)s_pWnd->GetWidth() / s_pWnd->GetHeight(), CAMERA_ZNEAR, CAMERA_ZFAR);
    }

    s_mainCamera.Update();

    CORE_LOG_INFO("\"%s\" loading finished: %f ms", filepath.filename().string().c_str(), timer.End().GetDuration<float, std::milli>());
}


static void CreateCommonConstBuffers()
{
    s_commonConstBuffer.CreateConstBuffer<GPU_CommonCBData>(&s_vkDevice, 1).SetDebugName("COMMON_CB");

#ifdef ENG_BUILD_DEBUG
    s_commonDbgConstBuffer.CreateConstBuffer<GPU_CommonDbgCBData>(&s_vkDevice, 1).SetDebugName("COMMON_DBG_CB");
#endif
}


static void CreateLightingCommonData()
{
    s_commonLightingConstBuffer.CreateConstBuffer<GPU_CommonLightingData>(&s_vkDevice, 1).SetDebugName("LIGHTING_COMMON_CB");
}


static void PrepareCommonConstBuffer()
{
    TM_MARKER_C(0x008b8b, "PrepareCommonConstBuffer");

    GPU_CommonCBData& constBuff = *reinterpret_cast<GPU_CommonCBData*>(s_commonConstBuffer.Map());

    constBuff.sunData.direction = SUN_LIGHT_DIR;
    constBuff.sunData.colorU32 = glm::packUnorm4x8(glm::float4(s_sunColor, 1.f));
    constBuff.sunData.distance = SUN_DISTANCE;

    constBuff.screenSize.x = s_pWnd->GetWidth();
    constBuff.screenSize.y = s_pWnd->GetHeight();

    constBuff.tonemapPreset = s_tonemapPreset;

    s_commonConstBuffer.Unmap();
}


static void PrepareMainCamConstBuffer()
{
    TM_MARKER_C(0x008b8b, "PrepareMainCamConstBuffer");

    GPU_CommonCameraData& constBuff = *reinterpret_cast<GPU_CommonCameraData*>(s_mainCamResources.camDataBuffer.Map());

    FillCameraDataGPU(constBuff, s_mainCamera);

    s_mainCamResources.camDataBuffer.Unmap();

#ifdef ENG_DEBUG_DRAW_ENABLED
    GPU_CommonCameraData& cullConstBuff = *reinterpret_cast<GPU_CommonCameraData*>(s_mainCamResources.dbgCullCamDataBuffer.Map());
    
    FillCameraDataGPU(cullConstBuff, s_cullingTestMode ? s_fixedCullCamera : s_mainCamera);
    
    s_mainCamResources.dbgCullCamDataBuffer.Unmap();
#endif
}


static void PrepareLightingData()
{
    TM_MARKER_C(0x008b8b, "PrepareLightingData");

    GPU_CommonLightingData constBuff = {};

    constBuff.csm.filterData.pcfType = s_csmPCFType;

    if (s_csmPCFType == PCF_TYPE_GRID) {
        constBuff.csm.filterData.radius = s_csmFilterGridHalfSize;
    } else {
        constBuff.csm.filterData.radius = s_csmFilterDiskRadius;
    }

    if (s_isCsmPcssEnabled) {
        constBuff.csm.filterData.samplesCount = s_csmPcssSettings.filterSamplesCount;
    } else {
        constBuff.csm.filterData.samplesCount = s_csmFilterDiskSampleCount;
    }

    const bool randRotationEnabled = s_isCsmPcssEnabled ? s_csmPcssSettings.randomRotationEnabled : s_isCsmFilterRandomOffsetEnabled;
    constBuff.csm.filterData.randRotationEnabled = s_isCsmEnabled && randRotationEnabled;

    constBuff.csm.blendThresholdCoef = s_csmSplitBlendThresholdCoef * 0.01f;
    constBuff.csm.constantBiasTexels = s_csmConstantBiasTexels;
    constBuff.csm.slopeBiasTexels = s_csmSlopeBiasTexels;

    constBuff.csm.pcssData.penumbraGrowth  = s_csmPcssSettings.penumbraGrowth;
    constBuff.csm.pcssData.maxPenumbraRadius = s_csmPcssSettings.maxPenumbraRadius;
    constBuff.csm.pcssData.maxSearchRadius = s_csmPcssSettings.maxSearchRadius;
    constBuff.csm.pcssData.minPenumbraRadiusInTexels = s_csmPcssSettings.minPenumbraRadiusInTexels;
    constBuff.csm.pcssData.searchSamplesCount = s_csmPcssSettings.searchSamplesCount;

    constBuff.IBLEnabled = s_isIBLEnabled;
    constBuff.csm.enabled = s_isCsmEnabled;
    constBuff.csm.splitBlendEnabled = s_isCsmEnabled && s_isCsmSplitBlendEnabled;

    constBuff.csm.pcssData.enabled = s_isCsmEnabled && s_isCsmPcssEnabled;

    memcpy(s_commonLightingConstBuffer.Map(), &constBuff, sizeof(constBuff));
    s_commonLightingConstBuffer.Unmap();
}


void PrepareDbgConstBuffer()
{
#ifdef ENG_BUILD_DEBUG
    TM_MARKER_C(0x008b8b, "PrepareDbgConstBuffer");

    GPU_CommonDbgCBData& constBuff = *reinterpret_cast<GPU_CommonDbgCBData*>(s_commonDbgConstBuffer.Map());

    constBuff.forcedGeomLOD = s_forcedGeomLOD;
    constBuff.rtViewType = s_dbgOutputRTType;

    constBuff.csmVisualizationEnabled = s_isCsmEnabled && s_isCsmVisualizationEnabled;
    constBuff.geomLodVisualizationEnabled = s_isGeomLODVisualizationEnabled;

    s_commonDbgConstBuffer.Unmap();
#endif
}


static void ResizeVkSwapchain(eng::Window& window)
{
    bool resizeSucceded;
    s_vkSwapchain.Resize(window.GetWidth(), window.GetHeight(), resizeSucceded);
    
    s_swapchainRecreateRequired = !resizeSucceded;
}


static void UpdateMainCamera()
{
    if (!math::IsZero(s_mainCamMovingDir)) {
        s_mainCamMovingDir = glm::normalize(s_mainCamMovingDir);
    }

    const float moveDist = glm::length(s_mainCamMovingDir * s_mainCameraSpeed * s_frameTime);

    if (!math::IsZero(moveDist)) {
        const glm::float3 moveDir = glm::normalize(s_mainCamera.GetRotation() * s_mainCamMovingDir);
        s_mainCamera.MoveAlongDir(moveDir, moveDist);
    }

    s_mainCamera.Update();
}


static void UpdateCSMDataCPU()
{
    // TM_MARKER_C(0x008b8b, "UpdateCSMDataCPU");

    // auto GetSplitSphereVolumeRadius = [](std::span<const glm::float3> points, const glm::float3& center) {
    //     float radius = 0.f;

    //     for (const glm::float3& point : points) {
    //         radius = glm::max(radius, glm::distance(point, center));
    //     }

    //     return radius;
    // };

    // eng::Camera splitCamera = s_mainCamera;

    // const glm::quat lightRotQuat = glm::quatLookAt(SUN_LIGHT_DIR, M3D_AXIS_Y);
    // const glm::float3x3 lightRot = glm::float3x3(glm::lookAt(ZEROF3, SUN_LIGHT_DIR, M3D_AXIS_Y));
    // const glm::float3x3 invLightRot = glm::inverse(lightRot);

    // for (uint32_t i = 0; i < CSM_SPLIT_COUNT; ++i) {
    //     const float zNear = i == 0 ? CAMERA_ZNEAR : s_csmSplitDistances[i - 1];
    //     const float zFar = s_csmSplitDistances[i];

    //     splitCamera.SetZNearFar(zNear, zFar);
    //     splitCamera.Update();

    //     const math::Frustum& splitFrustum = splitCamera.GetFrustum();
    //     std::span<const glm::float3> frCorners = splitFrustum.GetPoints();
    //     const glm::float3 frCenter = splitFrustum.GetCenter();

    //     const float frRadius = GetSplitSphereVolumeRadius(frCorners, frCenter);

    //     glm::float3 lightPos = frCenter - SUN_LIGHT_DIR * frRadius;

    //     const float orthoSize = 2.f * frRadius;
    //     const float texelSize = orthoSize / CSM_SPLIT_RT_SIZE;

    //     glm::float3 frCenterLS = lightRot * frCenter;
    //     frCenterLS.x = glm::round(frCenterLS.x / texelSize) * texelSize;
    //     frCenterLS.y = glm::round(frCenterLS.y / texelSize) * texelSize;

    //     const glm::float3 snappedCenter = invLightRot * frCenterLS;

    //     lightPos = snappedCenter - SUN_LIGHT_DIR * frRadius;

    //     eng::Camera& csmCamera = s_csmCameras[i];

    //     csmCamera.SetPosition(lightPos);
    //     csmCamera.SetRotation(lightRotQuat);
    //     csmCamera.SetOrthoProjection(-frRadius, frRadius, -frRadius, frRadius, -3.f * frRadius, 3.f * frRadius);
    
    //     csmCamera.Update();

    //     s_csmSplitWorldUnitsPerTexel[i] = texelSize;
    // }
}


static void UpdateScene()
{
    TM_MARKER_C(0x008b8b, "UpdateScene");

    ClearDebugDrawData();

    if (s_swapchainRecreateRequired) {
        s_vkDevice.WaitIdle();

        ResizeVkSwapchain(*s_pWnd);

        if (s_swapchainRecreateRequired) {
            s_skipRender = true;
        } else {
            ResizeDynamicRenderTargets();
            WriteDescriptorSets();

        #ifdef ENG_DEBUG_DRAW_ENABLED
            // The recreated HZB no longer holds the fixed camera's depth, so culling test mode can't continue
            s_cullingTestMode = false;
        #endif
        }
    }

    UpdateMainCamera();
    UpdateCSMDataCPU();

    if (s_drawInstAABBs) {
        const math::Frustum& frustum = s_mainCamera.GetFrustum();

        static constexpr glm::float4 COLOR = glm::float4(1.f, 1.f, 0.f, 1.f);

        for (const GPU_GeomInst& inst : s_cpuInstData) {
            const math::AABB aabb = inst.GetAABB_WCS(); 

            if (frustum.IsIntersect(aabb)) {
                RenderDebugAABBWired(math::MakeTS(aabb.GetCenter(), aabb.GetSize()), COLOR);
            }
        }
    }

    if (s_cullingTestMode) {
        RenderDebugFrustumFilled(s_fixedCullCamera.GetInvViewProjMatrix(), glm::float4(0.5f, 0.5f, 0.5f, 0.35f));
        RenderDebugFrustumWired(s_fixedCullCamera.GetInvViewProjMatrix(), glm::float4(1.f));
    }

    // if (s_csmTestMode) {
    //     for (size_t i = 0; i < CSM_SPLIT_COUNT; ++i) {
    //         RenderDebugFrustumFilled(s_fixedCamCsmInvViewProjMatr[i], CSM_SPLIT_COLORS[i]);
    //         RenderDebugFrustumWired(s_fixedCamCsmInvViewProjMatr[i], glm::float4(1.f));
    //     }
    // }
}


static void PresentImage(uint32_t imageIndex)
{
    TM_MARKER_C(0xcd2990, "PresentSwapchainImage");

    const VkResult presentResult = s_vkDevice.GetQueue().Present(s_vkSwapchain, imageIndex, &s_renderFinishedSemaphores[imageIndex]);

    if (presentResult != VK_SUBOPTIMAL_KHR && presentResult != VK_ERROR_OUT_OF_DATE_KHR) {
        VK_CHECK(presentResult);
    } else {
        s_swapchainRecreateRequired = !s_pWnd->IsMinimized() && s_pWnd->GetWidth() != 0 &&  s_pWnd->GetHeight() != 0;
    }
}


#pragma region PBR UTILITY PASSES
static void PrecomputeIBLIrradianceMap(vkn::CmdBuffer& cmdBuffer)
{
    TM_GPU_MARKER_C(cmdBuffer, 0xff4500, "PrecomputeIBLIrradianceMap");

    eng::Timer timer;

    cmdBuffer
        .BeginBarrierList()
            .AddTextureBarrier(
                s_irradianceMapTexture, 
                VK_IMAGE_LAYOUT_GENERAL, 
                VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, 
                VK_ACCESS_2_SHADER_WRITE_BIT, 
                VK_IMAGE_ASPECT_COLOR_BIT)
        .Push();

    vkn::PSO& pso = GetPSO(PASS_ID_IRRADIANCE_MAP_GEN);

    cmdBuffer.CmdBindPSO(pso);
    
    cmdBuffer.CmdBindDescriptorBufferSets(pso, {
        .elemIndex = GetDescriptorSetIndex(CommonDescSetDesc{}),
        .shaderSetIdx = DESC_SET_PER_FRAME
    });

    cmdBuffer.CmdPushDescriptors(pso, DESC_SET_PER_DRAW, std::array{
        vkn::PushDescriptor::SampledTexture(IRRADIANCE_MAP_GEN_ENV_MAP_DESCRIPTOR_SLOT, 0, s_skyboxTextureView, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL),
        vkn::PushDescriptor::StorageTexture(IRRADIANCE_MAP_GEN_OUTPUT_UAV_DESCRIPTOR_SLOT, 0, s_irradianceMapTextureViewRW, VK_IMAGE_LAYOUT_GENERAL),
    });

    cmdBuffer.CmdPushConstants(pso, VK_SHADER_STAGE_COMPUTE_BIT, GPU_IrradianceMapPushConst {
        .envMapFaceSize = uint2(s_skyboxTexture.GetSizeX(), s_skyboxTexture.GetSizeY())
    });

    cmdBuffer.CmdDispatch(math::CeilDiv(COMMON_IRRADIANCE_MAP_SIZE.x, 32u), math::CeilDiv(COMMON_IRRADIANCE_MAP_SIZE.y, 32u), 6);

    cmdBuffer
        .BeginBarrierList()
            .AddTextureBarrier(
                s_irradianceMapTexture, 
                VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, 
                VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                VK_ACCESS_2_SHADER_READ_BIT, 
                VK_IMAGE_ASPECT_COLOR_BIT)
        .Push();

    CORE_LOG_INFO("Irradiance map generation finished: %f ms", timer.End().GetDuration<float, std::milli>());
}


static void PrecomputeIBLPrefilteredEnvMap(vkn::CmdBuffer& cmdBuffer)
{
    TM_GPU_MARKER_C(cmdBuffer, 0xff4500, "PrecomputeIBLPrefilteredEnvMap");
    eng::Timer timer;

    vkn::PSO& pso = GetPSO(PASS_ID_PREFILT_ENV_MAP_GEN);

    cmdBuffer.CmdBindPSO(pso);

    GPU_PrefilteredEnvMapPushConst pushConsts = {};
    pushConsts.envMapFaceSize.x = s_skyboxTexture.GetSizeX();
    pushConsts.envMapFaceSize.y = s_skyboxTexture.GetSizeY();

    cmdBuffer
        .BeginBarrierList()
            .AddTextureBarrier(
                s_skyboxTexture,
                VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, 
                VK_ACCESS_2_SHADER_READ_BIT,
                VK_IMAGE_ASPECT_COLOR_BIT)
            .AddTextureBarrier(
                s_prefilteredEnvMapTexture,
                VK_IMAGE_LAYOUT_GENERAL,
                VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, 
                VK_ACCESS_2_SHADER_WRITE_BIT,
                VK_IMAGE_ASPECT_COLOR_BIT)
            .Push();

    cmdBuffer.CmdBindDescriptorBufferSets(pso, {
        .elemIndex = GetDescriptorSetIndex(CommonDescSetDesc{}),
        .shaderSetIdx = DESC_SET_PER_FRAME
    });

    cmdBuffer.CmdPushDescriptors(pso, DESC_SET_PER_DRAW, std::array{
        vkn::PushDescriptor::SampledTexture(PREFILTERED_ENV_MAP_GEN_ENV_MAP_DESCRIPTOR_SLOT, 0, s_skyboxTextureView, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL)
    });

    for (size_t mip = 0; mip < COMMON_PREFILTERED_ENV_MAP_MIPS_COUNT; ++mip) {
        std::array<vkn::PushDescriptor, CUBEMAP_FACE_COUNT> descSet;

        for (uint32_t face = 0; face < CUBEMAP_FACE_COUNT; ++face) {
            descSet[face] = vkn::PushDescriptor::StorageTexture(
                PREFILTERED_ENV_MAP_GEN_OUTPUT_UAV_DESCRIPTOR_SLOT,
                face,
                s_prefilteredEnvMapTextureViewRWs[mip][face],
                VK_IMAGE_LAYOUT_GENERAL
            );
        }

        cmdBuffer.CmdPushDescriptors(pso, DESC_SET_PER_DRAW, descSet);

        pushConsts.mip = mip;

        cmdBuffer.CmdPushConstants(pso, VK_SHADER_STAGE_COMPUTE_BIT, pushConsts);

        const uint32_t sizeX = COMMON_PREFILTERED_ENV_MAP_SIZE.x >> mip;
        const uint32_t sizeY = COMMON_PREFILTERED_ENV_MAP_SIZE.y >> mip;

        cmdBuffer.CmdDispatch(math::CeilDiv(sizeX, 32u), math::CeilDiv(sizeY, 32u), 6u);
    }

    cmdBuffer
        .BeginBarrierList()
            .AddTextureBarrier(
                s_prefilteredEnvMapTexture, 
                VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, 
                VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, 
                VK_ACCESS_2_SHADER_READ_BIT, 
                VK_IMAGE_ASPECT_COLOR_BIT)
        .Push();

    CORE_LOG_INFO("Prefiltered env map generation finished: %f ms", timer.End().GetDuration<float, std::milli>());
}


static void PrecomputeIBLBRDFIntergrationLUT(vkn::CmdBuffer& cmdBuffer)
{
    TM_GPU_MARKER_C(cmdBuffer, 0xff4500, "PrecomputeIBLBRDFIntergrationLUT");
    eng::Timer timer;

    vkn::PSO& pso = GetPSO(PASS_ID_BRDF_LUT_GEN);

    cmdBuffer.CmdBindPSO(pso);

    cmdBuffer
        .BeginBarrierList()
            .AddTextureBarrier(
                s_brdfLUTTexture, 
                VK_IMAGE_LAYOUT_GENERAL, 
                VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, 
                VK_ACCESS_2_SHADER_WRITE_BIT, 
                VK_IMAGE_ASPECT_COLOR_BIT)
        .Push();

    cmdBuffer.CmdBindDescriptorBufferSets(pso, {
        .elemIndex = GetDescriptorSetIndex(CommonDescSetDesc{}),
        .shaderSetIdx = DESC_SET_PER_FRAME
    });
    
    cmdBuffer.CmdPushDescriptors(pso, DESC_SET_PER_DRAW, 
        vkn::PushDescriptor::StorageTexture(BRDF_INTEGRATION_GEN_OUTPUT_UAV_DESCRIPTOR_SLOT, 0, s_brdfLUTTextureViewRW, VK_IMAGE_LAYOUT_GENERAL)
    );

    cmdBuffer.CmdDispatch(math::CeilDiv(COMMON_BRDF_INTEGRATION_LUT_SIZE.x, 32u), math::CeilDiv(COMMON_BRDF_INTEGRATION_LUT_SIZE.y, 32u), 1u);

    cmdBuffer
        .BeginBarrierList()
            .AddTextureBarrier(
                s_brdfLUTTexture, 
                VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, 
                VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, 
                VK_ACCESS_2_SHADER_READ_BIT, 
                VK_IMAGE_ASPECT_COLOR_BIT)
        .Push();

    CORE_LOG_INFO("BRDF LUT generation finished: %f ms", timer.End().GetDuration<float, std::milli>());
}

#pragma endregion PBR UTILITY PASSES


#pragma region GEOM PASSES
static void GenerateHzbPass(
    vkn::CmdBuffer& cmdBuffer, 
    vkn::Texture& srcDepthTex, 
    vkn::TextureView& srcDepthTexView,
    vkn::Texture& hzb,
    std::span<vkn::TextureView> hzbMipViews
) {
    vkn::PSO& pso = GetPSO(PASS_ID_HZB_GEN);
    
    cmdBuffer.CmdBindPSO(pso);

    cmdBuffer.CmdBindDescriptorBufferSets(pso, {
        .elemIndex = GetDescriptorSetIndex(CommonDescSetDesc{}),
        .shaderSetIdx = DESC_SET_PER_FRAME
    });

    const glm::uvec2 hzbSize = glm::uvec2(hzb.GetSizeX(), hzb.GetSizeY());
    const uint32_t hzbMipCount = hzb.GetMipCount();

    // The in-group reduction relies on every mip being exactly half of the previous one
    CORE_ASSERT(std::has_single_bit(hzbSize.x) && std::has_single_bit(hzbSize.y));
    CORE_ASSERT(hzbMipViews.size() == hzbMipCount);

    glm::uvec2 srcSize = glm::uvec2(srcDepthTex.GetSizeX(), srcDepthTex.GetSizeY());

    for (uint32_t baseMip = 0; baseMip < hzbMipCount; baseMip += HZB_GEN_MAX_MIPS_PER_DISPATCH) {
        const uint32_t mipCount = glm::min(HZB_GEN_MAX_MIPS_PER_DISPATCH, hzbMipCount - baseMip);
        const glm::uvec2 dstBaseMipSize = glm::max(hzbSize >> baseMip, ONEU2);

        vkn::BarrierList& barriers = cmdBuffer.BeginBarrierList();

        if (baseMip == 0) {
            barriers.AddTextureBarrier(
                srcDepthTex,
                VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                VK_ACCESS_2_SHADER_READ_BIT,
                VK_IMAGE_ASPECT_DEPTH_BIT,
                0, 1,
                0, 1);
        } else {
            // Mips of the previous dispatch are complete. Its last mip is the source of this one
            barriers.AddTextureBarrier(
                hzb,
                VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                VK_ACCESS_2_SHADER_READ_BIT,
                VK_IMAGE_ASPECT_COLOR_BIT,
                baseMip - HZB_GEN_MAX_MIPS_PER_DISPATCH, HZB_GEN_MAX_MIPS_PER_DISPATCH);
        }

        barriers.AddTextureBarrier(
            hzb,
            VK_IMAGE_LAYOUT_GENERAL,
            VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
            VK_ACCESS_2_SHADER_WRITE_BIT,
            VK_IMAGE_ASPECT_COLOR_BIT,
            baseMip, mipCount);

        barriers.Push();

        vkn::TextureView& srcMipView = baseMip == 0 ? srcDepthTexView : hzbMipViews[baseMip - 1];

        std::array<vkn::PushDescriptor, 1 + HZB_GEN_MAX_MIPS_PER_DISPATCH> descriptors;
        descriptors[0] = vkn::PushDescriptor::SampledTexture(HZB_SRC_MIP_DESCRIPTOR_SLOT, 0, srcMipView, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);

        for (uint32_t i = 0; i < HZB_GEN_MAX_MIPS_PER_DISPATCH; ++i) {
            // Elements past mipCount are never written, but each element of a used binding must hold a valid descriptor
            const uint32_t mip = baseMip + glm::min(i, mipCount - 1);
            descriptors[1 + i] = vkn::PushDescriptor::StorageTexture(HZB_DST_MIP_UAVS_DESCRIPTOR_SLOT, i, hzbMipViews[mip], VK_IMAGE_LAYOUT_GENERAL);
        }

        cmdBuffer.CmdPushDescriptors(pso, DESC_SET_PER_DRAW, descriptors);

        cmdBuffer.CmdPushConstants(pso, VK_SHADER_STAGE_COMPUTE_BIT, GPU_HzbGenPushConst {
            .srcSize = srcSize,
            .dstBaseMipSize = dstBaseMipSize,
            .dstMipCount = mipCount
        });

        cmdBuffer.CmdDispatch(
            math::CeilDiv(dstBaseMipSize.x, HZB_BUILD_CS_GROUP_SIZE),
            math::CeilDiv(dstBaseMipSize.y, HZB_BUILD_CS_GROUP_SIZE),
            1u
        );

        srcSize = glm::max(hzbSize >> (baseMip + mipCount - 1), ONEU2);
    }

    // To get all mips in same layout: only the mips of the last dispatch are still in GENERAL
    const uint32_t lastBaseMip = (hzbMipCount - 1) / HZB_GEN_MAX_MIPS_PER_DISPATCH * HZB_GEN_MAX_MIPS_PER_DISPATCH;

    cmdBuffer
        .BeginBarrierList()
            .AddTextureBarrier(
                hzb,
                VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                VK_ACCESS_2_SHADER_READ_BIT,
                VK_IMAGE_ASPECT_COLOR_BIT,
                lastBaseMip,
                hzbMipCount - lastBaseMip)
        .Push();
}


static void PrevFrameHzbPass(vkn::CmdBuffer& cmdBuffer)
{
    static constexpr const char* passName = "HZB (Prev Frame)";
    static constexpr uint32_t passColor = 0xff4500;

    TM_MARKER_C(passColor, passName);
    TM_GPU_MARKER_C(cmdBuffer, passColor, passName);

#ifdef ENG_DEBUG_DRAW_ENABLED
    // In culling test mode the HZB is built once more on the frame the mode is turned on (from the depth
    // rendered by the camera that was just frozen) and then kept, so it keeps matching the fixed cull camera.
    const bool needMainHzb = !s_cullingTestMode || !s_cullingTestHzbFrozen;
#else
    constexpr bool needMainHzb = true;
#endif

    if (needMainHzb) {
        static constexpr const char* subPassName = "MainCam";
        static constexpr uint32_t subPassColor = 0xFF6A33;

        TM_MARKER_C(subPassColor, subPassName);
        TM_GPU_MARKER_C(cmdBuffer, subPassColor, subPassName);

        GenerateHzbPass(cmdBuffer, s_depthRT, s_depthRTView, s_mainCamResources.cullResources.hzb, s_mainCamResources.cullResources.hzbMipViews);

    #ifdef ENG_DEBUG_DRAW_ENABLED
        s_cullingTestHzbFrozen = s_cullingTestMode;
    #endif
    }

    {
        static constexpr const char* subPassName = "CSM";
        static constexpr uint32_t subPassColor = 0xFF6A33;

        TM_MARKER_C(subPassColor, subPassName);
        TM_GPU_MARKER_C(cmdBuffer, subPassColor, subPassName);
    
        for (uint32_t split = 0; split < CSM_SPLIT_COUNT; ++split) {
            TM_MARKER_C_FMT(0xFFA07D, "Split_%u", split);
            TM_GPU_MARKER_C_FMT(cmdBuffer, 0xFFA07D, "Split_%u", split);
    
            CSMCamResources& res = s_csmCamsResources[split];

            GenerateHzbPass(cmdBuffer, res.rt, res.rtView, res.cullResources.hzb, res.cullResources.hzbMipViews);
        }
    }
}


static void GeomCullingPass(vkn::CmdBuffer& cmdBuffer, CameraGeomCullResources& resources, vkn::Buffer& camDataBuffer, uint32_t camDataOffset, bool coverageCulling, bool frustumCulling, bool hzbCulling)
{
    static constexpr const char* passName = "Culling";
    static constexpr uint32_t passColor = 0x84B7E1;

    TM_MARKER_C(passColor, passName);
    TM_GPU_MARKER_C(cmdBuffer, passColor, passName);

    vkn::BarrierList& barriers = cmdBuffer.BeginBarrierList();

    barriers.AddBufferBarrier(resources.GetCullVisInstSortKeysBuffer(), VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_WRITE_BIT);
    barriers.AddBufferBarrier(resources.GetCullVisInstIDsBuffer(), VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_WRITE_BIT);
    barriers.AddBufferBarrier(resources.cullVisInstCountBuffer, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_STORAGE_READ_BIT | VK_ACCESS_2_SHADER_WRITE_BIT);
#ifdef ENG_BUILD_DEBUG
    barriers.AddBufferBarrier(resources.dbgCullInstDataBuffer, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_WRITE_BIT);
#endif

    barriers.AddTextureBarrier(
        resources.hzb,
        VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, 
        VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, 
        VK_ACCESS_2_SHADER_SAMPLED_READ_BIT, 
        VK_IMAGE_ASPECT_COLOR_BIT);

    barriers.Push();

    vkn::PSO& pso = GetPSO(PASS_ID_GEOM_CULL);

    cmdBuffer.CmdBindPSO(pso);

    cmdBuffer.CmdBindDescriptorBufferSets(pso, {
        .elemIndex = GetDescriptorSetIndex(CommonDescSetDesc{}),
        .shaderSetIdx = DESC_SET_PER_FRAME
    });

    cmdBuffer.CmdPushDescriptors(pso, DESC_SET_PER_DRAW, std::array{
        vkn::PushDescriptor::ConstantBuffer(GEOM_CULL_CAM_DATA_CB_DESCRIPTOR_SLOT, 0, camDataBuffer, camDataOffset, sizeof(GPU_CommonCameraData)),
        vkn::PushDescriptor::SampledTexture(GEOM_CULL_HZB_DESCRIPTOR_SLOT, 0, resources.hzbView, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL),
        vkn::PushDescriptor::StorageBuffer(GEOM_CULL_VIS_INST_SORT_KEYS_DESCRIPTOR_SLOT, 0, resources.GetCullVisInstSortKeysBuffer()),
        vkn::PushDescriptor::StorageBuffer(GEOM_CULL_VIS_INST_IDS_DESCRIPTOR_SLOT, 0, resources.GetCullVisInstIDsBuffer()),
        vkn::PushDescriptor::StorageBuffer(GEOM_CULL_VIS_INST_COUNTER_DESCRIPTOR_SLOT, 0, resources.cullVisInstCountBuffer),
    #ifdef ENG_BUILD_DEBUG
        vkn::PushDescriptor::StorageBuffer(GEOM_CULL_DBG_CULL_INST_DATA_DESCRIPTOR_SLOT, 0, resources.dbgCullInstDataBuffer),
    #endif
    });
    
    GPU_GeomCullPushConst pushConst = {};

    pushConst.coverageThreshold = s_geomCoverageCullingThresholdPercentage / 100.f;

    pushConst.hzbSizeXMip0 = resources.hzb.GetSizeX();
    CORE_ASSERT(pushConst.hzbSizeXMip0 < (1u << GPU_GeomCullPushConst::HZB_SIZE_X_MIP_0_BITS_COUNT));
    
    pushConst.hzbSizeYMip0 = resources.hzb.GetSizeY();
    CORE_ASSERT(pushConst.hzbSizeYMip0 < (1u << GPU_GeomCullPushConst::HZB_SIZE_Y_MIP_0_BITS_COUNT));
    
    pushConst.hzbMipsCount = resources.hzb.GetMipCount();
    CORE_ASSERT(pushConst.hzbMipsCount < (1u << GPU_GeomCullPushConst::HZB_MIPS_BITS_COUNT));

    pushConst.frustumCullingEnabled = frustumCulling;
    pushConst.hzbCullingEnabled = hzbCulling; 
    pushConst.coverageCullingEnabled = coverageCulling; 

    cmdBuffer.CmdPushConstants(pso, VK_SHADER_STAGE_COMPUTE_BIT, pushConst);

    cmdBuffer.CmdDispatch(math::CeilDiv(s_cpuInstData.size(), GEOM_CULL_CS_GROUP_SIZE), 1, 1);
}


struct GeomSortPassData
{
    vkn::Buffer* pSrcKeyBuffer;
    vkn::Buffer* pDstKeyBuffer;
    vkn::Buffer* pSrcIDBuffer;
    vkn::Buffer* pDstIDBuffer;

    uint32_t groupCount;
};


static void GeomSortingHistogramPass(vkn::CmdBuffer& cmdBuffer, uint32_t passNmb, const GeomSortPassData& data, CameraGeomCullResources& resources)
{
    static constexpr const char* passName = "Histogram";
    static constexpr uint32_t passColor = 0x67A6D8;

    TM_MARKER_C(passColor, passName);
    TM_GPU_MARKER_C(cmdBuffer, passColor, passName);

    cmdBuffer.BeginBarrierList()
        .AddBufferBarrier(*data.pSrcKeyBuffer, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_READ_BIT)
        .AddBufferBarrier(resources.cullVisInstCountBuffer, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_READ_BIT)
        .AddBufferBarrier(resources.sortGroupOffsetsBuffer, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_WRITE_BIT)
    .Push();

    vkn::PSO& pso = GetPSO(PASS_ID_GEOM_SORT_HISTOGRAM);

    cmdBuffer.CmdBindPSO(pso);

    cmdBuffer.CmdBindDescriptorBufferSets(pso, {
        .elemIndex = GetDescriptorSetIndex(CommonDescSetDesc{}),
        .shaderSetIdx = DESC_SET_PER_FRAME
    });

    cmdBuffer.CmdPushDescriptors(pso, DESC_SET_PER_DRAW, std::array{
        vkn::PushDescriptor::StorageBuffer(GEOM_SORT_KEY_BUFFER_SRC_DESCRIPTOR_SLOT, 0, *data.pSrcKeyBuffer),
        vkn::PushDescriptor::StorageBuffer(GEOM_SORT_VIS_INST_COUNT_DESCRIPTOR_SLOT, 0, resources.cullVisInstCountBuffer),
        vkn::PushDescriptor::StorageBuffer(GEOM_SORT_BUCKET_OFFSETS_DESCRIPTOR_SLOT, 0, resources.sortGroupOffsetsBuffer),
    });

    GPU_GeomSortPushConst pushConst = {};
    pushConst.bitOffset = passNmb * GEOM_SORT_RADIX_BITS;
    pushConst.groupCount = data.groupCount;

    cmdBuffer.CmdPushConstants(pso, VK_SHADER_STAGE_COMPUTE_BIT, pushConst);

    cmdBuffer.CmdDispatch(data.groupCount, 1, 1);
}


static void GeomSortingPrefixPass(vkn::CmdBuffer& cmdBuffer, uint32_t passNmb, const GeomSortPassData& data, CameraGeomCullResources& resources)
{
    static constexpr const char* passName = "Prefix";
    static constexpr uint32_t passColor = 0x67A6D8;

    TM_MARKER_C(passColor, passName);
    TM_GPU_MARKER_C(cmdBuffer, passColor, passName);

    cmdBuffer.BeginBarrierList()
        .AddBufferBarrier(resources.sortGroupOffsetsBuffer, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_READ_BIT | VK_ACCESS_2_SHADER_WRITE_BIT)
        .AddBufferBarrier(resources.sortBucketBasesBuffer, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_WRITE_BIT)
    .Push();

    vkn::PSO& pso = GetPSO(PASS_ID_GEOM_SORT_PREFIX);

    cmdBuffer.CmdBindPSO(pso);

    cmdBuffer.CmdBindDescriptorBufferSets(pso, {
        .elemIndex = GetDescriptorSetIndex(CommonDescSetDesc{}),
        .shaderSetIdx = DESC_SET_PER_FRAME
    });

    cmdBuffer.CmdPushDescriptors(pso, DESC_SET_PER_DRAW, std::array{
        vkn::PushDescriptor::StorageBuffer(GEOM_SORT_BUCKET_OFFSETS_DESCRIPTOR_SLOT, 0, resources.sortGroupOffsetsBuffer),
        vkn::PushDescriptor::StorageBuffer(GEOM_SORT_BUCKET_BASES_DESCRIPTOR_SLOT, 0, resources.sortBucketBasesBuffer),
    });

    GPU_GeomSortPushConst pushConst = {};
    pushConst.bitOffset = passNmb * GEOM_SORT_RADIX_BITS;
    pushConst.groupCount = data.groupCount;

    cmdBuffer.CmdPushConstants(pso, VK_SHADER_STAGE_COMPUTE_BIT, pushConst);

    cmdBuffer.CmdDispatch(1, 1, 1);
}


static void GeomSortingScatterPass(vkn::CmdBuffer& cmdBuffer, uint32_t passNmb, const GeomSortPassData& data, CameraGeomCullResources& resources)
{
    static constexpr const char* passName = "Scatter";
    static constexpr uint32_t passColor = 0x67A6D8;

    TM_MARKER_C(passColor, passName);
    TM_GPU_MARKER_C(cmdBuffer, passColor, passName);

    cmdBuffer.BeginBarrierList()
        .AddBufferBarrier(*data.pSrcKeyBuffer, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_READ_BIT)
        .AddBufferBarrier(*data.pSrcIDBuffer, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_READ_BIT)
        .AddBufferBarrier(*data.pDstKeyBuffer, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_WRITE_BIT)
        .AddBufferBarrier(*data.pDstIDBuffer, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_WRITE_BIT)
        .AddBufferBarrier(resources.cullVisInstCountBuffer, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_READ_BIT)
        .AddBufferBarrier(resources.sortGroupOffsetsBuffer, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_READ_BIT)
        .AddBufferBarrier(resources.sortBucketBasesBuffer, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_READ_BIT)
    .Push();

    vkn::PSO& pso = GetPSO(PASS_ID_GEOM_SORT_SCATTER);

    cmdBuffer.CmdBindPSO(pso);

    cmdBuffer.CmdBindDescriptorBufferSets(pso, {
        .elemIndex = GetDescriptorSetIndex(CommonDescSetDesc{}),
        .shaderSetIdx = DESC_SET_PER_FRAME
    });

    cmdBuffer.CmdPushDescriptors(pso, DESC_SET_PER_DRAW, std::array{
        vkn::PushDescriptor::StorageBuffer(GEOM_SORT_KEY_BUFFER_SRC_DESCRIPTOR_SLOT, 0, *data.pSrcKeyBuffer),
        vkn::PushDescriptor::StorageBuffer(GEOM_SORT_KEY_BUFFER_DST_DESCRIPTOR_SLOT, 0, *data.pDstKeyBuffer),
        vkn::PushDescriptor::StorageBuffer(GEOM_SORT_INST_ID_BUFFER_SRC_DESCRIPTOR_SLOT, 0, *data.pSrcIDBuffer),
        vkn::PushDescriptor::StorageBuffer(GEOM_SORT_INST_ID_BUFFER_DST_DESCRIPTOR_SLOT, 0, *data.pDstIDBuffer),

        vkn::PushDescriptor::StorageBuffer(GEOM_SORT_VIS_INST_COUNT_DESCRIPTOR_SLOT, 0, resources.cullVisInstCountBuffer),
        vkn::PushDescriptor::StorageBuffer(GEOM_SORT_BUCKET_OFFSETS_DESCRIPTOR_SLOT, 0, resources.sortGroupOffsetsBuffer),
        vkn::PushDescriptor::StorageBuffer(GEOM_SORT_BUCKET_BASES_DESCRIPTOR_SLOT, 0, resources.sortBucketBasesBuffer),
    });

    GPU_GeomSortPushConst pushConst = {};
    pushConst.bitOffset = passNmb * GEOM_SORT_RADIX_BITS;
    pushConst.groupCount = data.groupCount;

    cmdBuffer.CmdPushConstants(pso, VK_SHADER_STAGE_COMPUTE_BIT, pushConst);

    cmdBuffer.CmdDispatch(data.groupCount, 1, 1);
}


static void GeomSortingPass(vkn::CmdBuffer& cmdBuffer, uint32_t passNmb, const GeomSortPassData& data, CameraGeomCullResources& resources)
{
    static constexpr const char* passName = "Bits_%u-%u";
    static constexpr uint32_t passColor = 0x67A6D8;

    const uint32_t bitsStart = passNmb * GEOM_SORT_RADIX_BITS;
    const uint32_t bitsEnd = bitsStart + GEOM_SORT_RADIX_BITS;

    TM_MARKER_C_FMT(passColor, passName, bitsStart, bitsEnd);
    TM_GPU_MARKER_C_FMT(cmdBuffer, passColor, passName, bitsStart, bitsEnd);

    GeomSortingHistogramPass(cmdBuffer, passNmb, data, resources);
    GeomSortingPrefixPass(cmdBuffer, passNmb, data, resources);
    GeomSortingScatterPass(cmdBuffer, passNmb, data, resources);
}


static void GeomSortingPass(vkn::CmdBuffer& cmdBuffer, CameraGeomCullResources& resources)
{
    static constexpr const char* passName = "Sorting";
    static constexpr uint32_t passColor = 0x84B7E1;

    TM_MARKER_C(passColor, passName);
    TM_GPU_MARKER_C(cmdBuffer, passColor, passName);

    GeomSortPassData data = {};
    data.groupCount = math::CeilDiv(s_cpuInstData.size(), GEOM_SORT_CS_GROUP_SIZE);

    data.pSrcKeyBuffer = &resources.cullVisInstSortKeysPingPongBuffers[0];
    data.pDstKeyBuffer = &resources.cullVisInstSortKeysPingPongBuffers[1];
    data.pSrcIDBuffer = &resources.cullVisInstIDsPingPongBuffers[0];
    data.pDstIDBuffer = &resources.cullVisInstIDsPingPongBuffers[1];

    for (uint32_t pass = 0; pass < GEOM_SORT_PASS_COUNT; ++pass) {
        GeomSortingPass(cmdBuffer, pass, data, resources);
        
        std::swap(data.pSrcKeyBuffer, data.pDstKeyBuffer);
        std::swap(data.pSrcIDBuffer, data.pDstIDBuffer);
    }

    if (&resources.GetCullVisInstSortKeysBuffer() == data.pDstKeyBuffer) {
        std::swap(*data.pSrcKeyBuffer, *data.pDstKeyBuffer);
        std::swap(*data.pSrcIDBuffer, *data.pDstIDBuffer);
    }
}


static void GeomBatchMarkStartsPass(vkn::CmdBuffer& cmdBuffer, CameraGeomCullResources& resources)
{
    static constexpr const char* passName = "MarkBatchStarts";
    static constexpr uint32_t passColor = 0x67A6D8;

    TM_MARKER_C(passColor, passName);
    TM_GPU_MARKER_C(cmdBuffer, passColor, passName);

    cmdBuffer
        .BeginBarrierList()
            .AddBufferBarrier(resources.GetCullVisInstSortKeysBuffer(), VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_STORAGE_READ_BIT)
            .AddBufferBarrier(resources.cullVisInstCountBuffer, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_STORAGE_READ_BIT)
            .AddBufferBarrier(resources.batchStartFlagsBuffer, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT)
        .Push();

    vkn::PSO& pso = GetPSO(PASS_ID_GEOM_BATCH_MARK_STARTS);

    cmdBuffer.CmdBindPSO(pso);
    
    cmdBuffer.CmdBindDescriptorBufferSets(pso, {
        .elemIndex = GetDescriptorSetIndex(CommonDescSetDesc{}),
        .shaderSetIdx = DESC_SET_PER_FRAME
    });

    cmdBuffer.CmdPushDescriptors(pso, DESC_SET_PER_DRAW, std::array{
        vkn::PushDescriptor::StorageBuffer(GEOM_BATCH_SORTED_KEYS_DESCRIPTOR_SLOT, 0, resources.GetCullVisInstSortKeysBuffer()),
        vkn::PushDescriptor::StorageBuffer(GEOM_BATCH_SORTED_VIS_INST_COUNT_DESCRIPTOR_SLOT, 0, resources.cullVisInstCountBuffer),
        vkn::PushDescriptor::StorageBuffer(GEOM_BATCH_START_FLAGS_UAV_DESCRIPTOR_SLOT, 0, resources.batchStartFlagsBuffer),
    });

    cmdBuffer.CmdDispatch(math::CeilDiv(s_cpuInstData.size(), GEOM_BATCH_CS_GROUP_SIZE), 1, 1);
}


static void GeomPrefixSumScanBlocksPass(
    vkn::CmdBuffer& cmdBuffer,
    vkn::Buffer& input,
    vkn::Buffer& output,
    vkn::Buffer& blockSums,
    uint32_t maxElemCount
) {
    static constexpr const char* passName = "PrefixSumScanBlocks";
    static constexpr uint32_t passColor = 0x67A6D8;

    TM_MARKER_C(passColor, passName);
    TM_GPU_MARKER_C(cmdBuffer, passColor, passName);

    vkn::BarrierList& barriers = cmdBuffer.BeginBarrierList();

    if (&input == &output) {
        barriers.AddBufferBarrier(input, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_READ_BIT | VK_ACCESS_2_SHADER_WRITE_BIT);
    } else {
        barriers
            .AddBufferBarrier(input, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_READ_BIT)
            .AddBufferBarrier(output, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_WRITE_BIT);
    }

    barriers
        .AddBufferBarrier(blockSums, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_WRITE_BIT)
    .Push();


    vkn::PSO& pso = GetPSO(PASS_ID_PREFIX_SUM_SCAN_BLOCKS);

    cmdBuffer.CmdBindPSO(pso);

    cmdBuffer.CmdBindDescriptorBufferSets(pso, {
        .elemIndex = GetDescriptorSetIndex(CommonDescSetDesc{}),
        .shaderSetIdx = DESC_SET_PER_FRAME
    });

    cmdBuffer.CmdPushDescriptors(pso, DESC_SET_PER_DRAW,
        std::array {
            vkn::PushDescriptor::StorageBuffer(PREFIX_SUM_INPUT_DESCRIPTOR_SLOT, 0, input),
            vkn::PushDescriptor::StorageBuffer(PREFIX_SUM_OUTPUT_DESCRIPTOR_SLOT, 0, output),
            vkn::PushDescriptor::StorageBuffer(PREFIX_SUM_BLOCK_SUMS_DESCRIPTOR_SLOT, 0, blockSums),
        });

    cmdBuffer.CmdPushConstants(pso, VK_SHADER_STAGE_COMPUTE_BIT, GPU_PrefixSumPushConst {
        .maxElemCount = maxElemCount
    });


    const uint32_t blockCount = math::CeilDiv(maxElemCount, PREFIX_SUM_BLOCK_SIZE);

    cmdBuffer.CmdDispatch(blockCount, 1, 1);
}


static void GeomPrefixSumAddBlockOffsetsPass(
    vkn::CmdBuffer& cmdBuffer,
    vkn::Buffer& output,
    vkn::Buffer& blockOffsets,
    uint32_t maxElemCount
) {
    static constexpr const char* passName = "PrefixSumAddBlockOffsets";
    static constexpr uint32_t passColor = 0x67A6D8;

    TM_MARKER_C(passColor, passName);
    TM_GPU_MARKER_C(cmdBuffer, passColor, passName);

    cmdBuffer
        .BeginBarrierList()
            .AddBufferBarrier(output, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_READ_BIT | VK_ACCESS_2_SHADER_WRITE_BIT)
            .AddBufferBarrier(blockOffsets, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_READ_BIT)
        .Push();


    vkn::PSO& pso = GetPSO(PASS_ID_PREFIX_SUM_ADD_OFFSETS);

    cmdBuffer.CmdBindPSO(pso);

    cmdBuffer.CmdBindDescriptorBufferSets(pso, {
        .elemIndex = GetDescriptorSetIndex(CommonDescSetDesc{}),
        .shaderSetIdx = DESC_SET_PER_FRAME
    });

    cmdBuffer.CmdPushDescriptors(pso, DESC_SET_PER_DRAW,
        std::array {
            vkn::PushDescriptor::StorageBuffer(PREFIX_SUM_OUTPUT_DESCRIPTOR_SLOT, 0, output),
            vkn::PushDescriptor::StorageBuffer(PREFIX_SUM_BLOCK_OFFSETS_DESCRIPTOR_SLOT, 0, blockOffsets),
        }
    );

    cmdBuffer.CmdPushConstants(pso, VK_SHADER_STAGE_COMPUTE_BIT, GPU_PrefixSumPushConst {
        .maxElemCount = maxElemCount
    });

    const uint32_t blockCount = math::CeilDiv(maxElemCount, PREFIX_SUM_BLOCK_SIZE);

    cmdBuffer.CmdDispatch(blockCount, 1, 1);
}


static void GeomPrefixSumPassInternal(
    vkn::CmdBuffer& cmdBuffer,
    vkn::Buffer& input,
    vkn::Buffer& output,
    uint32_t elementCount,
    uint32_t level,
    CameraGeomCullResources& resources
) {
    TM_MARKER_C_FMT(0x67A6D8, "Level_%u (elems: %u)", level, elementCount);
    TM_GPU_MARKER_C_FMT(cmdBuffer, 0x67A6D8, "Level_%u (elems: %u)", level, elementCount);

    CORE_ASSERT(elementCount > 0);
    CORE_ASSERT(level < resources.prefixSumLevelResources.size());

    GeomPrefixSumLevelResources& levelRes = resources.prefixSumLevelResources[level];

    const uint32_t blockCount = math::CeilDiv(elementCount, PREFIX_SUM_BLOCK_SIZE);

    GeomPrefixSumScanBlocksPass(cmdBuffer, input, output, levelRes.blockSums, elementCount);

    // There is only one block, therefore its local prefix sum is already the global prefix sum.
    if (blockCount <= 1) {
        return;
    }

    GeomPrefixSumPassInternal(cmdBuffer, levelRes.blockSums, levelRes.blockOffsets, blockCount, level + 1, resources);

    GeomPrefixSumAddBlockOffsetsPass(cmdBuffer, output, levelRes.blockOffsets, elementCount);
}


static void GeomPrefixSumPass(
    vkn::CmdBuffer& cmdBuffer,
    vkn::Buffer& input,
    vkn::Buffer& output,
    uint32_t elementCount,
    CameraGeomCullResources& resources
) {
    static constexpr const char* passName = "GeomPrefixSum";
    static constexpr uint32_t passColor = 0x67A6D8;

    TM_MARKER_C(passColor, passName);
    TM_GPU_MARKER_C(cmdBuffer, passColor, passName);

    if (elementCount == 0) {
        return;
    }

    CORE_ASSERT_MSG(elementCount <= resources.prefixSumMaxElementCount, "Geom prefix sum element count %u exceeds allocated maximum %u",
        elementCount, resources.prefixSumMaxElementCount);

    GeomPrefixSumPassInternal(cmdBuffer, input, output, elementCount, 0, resources);
}


static void GeomBatchScatterStartsPass(vkn::CmdBuffer& cmdBuffer, CameraGeomCullResources& resources)
{
    static constexpr const char* passName = "ScatterBatchStarts";
    static constexpr uint32_t passColor = 0x67A6D8;

    TM_MARKER_C(passColor, passName);
    TM_GPU_MARKER_C(cmdBuffer, passColor, passName);

    cmdBuffer
        .BeginBarrierList()
            .AddBufferBarrier(resources.GetCullVisInstSortKeysBuffer(), VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_STORAGE_READ_BIT)
            .AddBufferBarrier(resources.cullVisInstCountBuffer, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_STORAGE_READ_BIT)
            .AddBufferBarrier(resources.batchStartFlagsBuffer, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_STORAGE_READ_BIT)
            .AddBufferBarrier(resources.batchPrefixBuffer, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_STORAGE_READ_BIT)
            .AddBufferBarrier(resources.batchCountBuffer, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT)
            .AddBufferBarrier(resources.batchFirstInstBuffer, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT)
            .AddBufferBarrier(resources.matTypeFirstBatchBuffer, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT)
        .Push();

    vkn::PSO& pso = GetPSO(PASS_ID_GEOM_BATCH_SCATTER_STARTS);

    cmdBuffer.CmdBindPSO(pso);
    
    cmdBuffer.CmdBindDescriptorBufferSets(pso, {
        .elemIndex = GetDescriptorSetIndex(CommonDescSetDesc{}),
        .shaderSetIdx = DESC_SET_PER_FRAME
    });

    cmdBuffer.CmdPushDescriptors(pso, DESC_SET_PER_DRAW, std::array{
        vkn::PushDescriptor::StorageBuffer(GEOM_BATCH_SORTED_KEYS_DESCRIPTOR_SLOT, 0, resources.GetCullVisInstSortKeysBuffer()),
        vkn::PushDescriptor::StorageBuffer(GEOM_BATCH_SORTED_VIS_INST_COUNT_DESCRIPTOR_SLOT, 0, resources.cullVisInstCountBuffer),
        vkn::PushDescriptor::StorageBuffer(GEOM_BATCH_START_FLAGS_UAV_DESCRIPTOR_SLOT, 0, resources.batchStartFlagsBuffer),
        vkn::PushDescriptor::StorageBuffer(GEOM_BATCH_PREFIX_DESCRIPTOR_SLOT, 0, resources.batchPrefixBuffer),
        vkn::PushDescriptor::StorageBuffer(GEOM_BATCH_COUNT_DESCRIPTOR_SLOT, 0, resources.batchCountBuffer),
        vkn::PushDescriptor::StorageBuffer(GEOM_BATCH_FIRST_INST_DESCRIPTOR_SLOT, 0, resources.batchFirstInstBuffer),
        vkn::PushDescriptor::StorageBuffer(GEOM_MAT_TYPE_FIRST_BATCH_DESCRIPTOR_SLOT, 0, resources.matTypeFirstBatchBuffer),
    });

    cmdBuffer.CmdDispatch(math::CeilDiv(s_cpuInstData.size(), GEOM_BATCH_CS_GROUP_SIZE), 1, 1);
}


static void GeomBatchGenerateCmdsPass(vkn::CmdBuffer& cmdBuffer, CameraGeomCullResources& resources)
{
    static constexpr const char* passName = "GenerateCmds";
    static constexpr uint32_t passColor = 0x67A6D8;

    TM_MARKER_C(passColor, passName);
    TM_GPU_MARKER_C(cmdBuffer, passColor, passName);

    cmdBuffer
        .BeginBarrierList()
            .AddBufferBarrier(s_commonMeshLODBuffer, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_STORAGE_READ_BIT)
            .AddBufferBarrier(s_commonMeshBuffer, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_STORAGE_READ_BIT)
            .AddBufferBarrier(resources.batchCountBuffer, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_STORAGE_READ_BIT)
            .AddBufferBarrier(resources.batchFirstInstBuffer, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_STORAGE_READ_BIT)
            .AddBufferBarrier(resources.matTypeFirstBatchBuffer, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_STORAGE_READ_BIT)
            .AddBufferBarrier(resources.cullVisInstCountBuffer, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_STORAGE_READ_BIT)
            .AddBufferBarrier(resources.GetCullVisInstSortKeysBuffer(), VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_STORAGE_READ_BIT)
            .AddBufferBarrier(resources.drawCmdBuffer, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT)
            .AddBufferBarrier(resources.drawCmdCountsBuffer, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT)
        .Push();

    vkn::PSO& pso = GetPSO(PASS_ID_GEOM_BATCH_GENERATE_CMDS);

    cmdBuffer.CmdBindPSO(pso);
    
    cmdBuffer.CmdBindDescriptorBufferSets(pso, {
        .elemIndex = GetDescriptorSetIndex(CommonDescSetDesc{}),
        .shaderSetIdx = DESC_SET_PER_FRAME
    });

    cmdBuffer.CmdPushDescriptors(pso, DESC_SET_PER_DRAW, std::array{
        vkn::PushDescriptor::StorageBuffer(GEOM_BATCH_COUNT_DESCRIPTOR_SLOT, 0, resources.batchCountBuffer),
        vkn::PushDescriptor::StorageBuffer(GEOM_BATCH_FIRST_INST_DESCRIPTOR_SLOT, 0, resources.batchFirstInstBuffer),
        vkn::PushDescriptor::StorageBuffer(GEOM_MAT_TYPE_FIRST_BATCH_DESCRIPTOR_SLOT, 0, resources.matTypeFirstBatchBuffer),
        vkn::PushDescriptor::StorageBuffer(GEOM_BATCH_SORTED_VIS_INST_COUNT_DESCRIPTOR_SLOT, 0, resources.cullVisInstCountBuffer),
        vkn::PushDescriptor::StorageBuffer(GEOM_BATCH_SORTED_KEYS_DESCRIPTOR_SLOT, 0, resources.GetCullVisInstSortKeysBuffer()),
        vkn::PushDescriptor::StorageBuffer(GEOM_BATCH_DRAW_CMDS_UAV_DESCRIPTOR_SLOT, 0, resources.drawCmdBuffer),
        vkn::PushDescriptor::StorageBuffer(GEOM_BATCH_DRAW_CMD_COUNTS_UAV_DESCRIPTOR_SLOT, 0, resources.drawCmdCountsBuffer),
    });

    GPU_GeomBatchPushConst pushConst = {};

    for (uint32_t i = 0; i < GEOM_MAT_TYPE_COUNT; ++i) {
        pushConst.cmdWriteOffsets[i] = s_geomPerMatTypeOffsets[i];
    }

    cmdBuffer.CmdPushConstants(pso, VK_SHADER_STAGE_COMPUTE_BIT, pushConst);

    cmdBuffer.CmdDispatch(math::CeilDiv(s_cpuInstData.size(), GEOM_BATCH_CS_GROUP_SIZE), 1, 1);
}


static void GeomBatchingPass(vkn::CmdBuffer& cmdBuffer, CameraGeomCullResources& resources)
{
    static constexpr const char* passName = "Batching";
    static constexpr uint32_t passColor = 0x84B7E1;

    TM_MARKER_C(passColor, passName);
    TM_GPU_MARKER_C(cmdBuffer, passColor, passName);

    GeomBatchMarkStartsPass(cmdBuffer, resources);

    GeomPrefixSumPass(cmdBuffer, resources.batchStartFlagsBuffer, resources.batchPrefixBuffer, s_cpuInstData.size(), resources);

    GeomBatchScatterStartsPass(cmdBuffer, resources);
    GeomBatchGenerateCmdsPass(cmdBuffer, resources);
}


static void GeomPreparingPass(vkn::CmdBuffer& cmdBuffer, CameraGeomCullResources& resources, vkn::Buffer& camDataBuffer, uint32_t camDataOffset, bool coverageCulling, bool frustumCulling, bool hzbCulling)
{
    {
        static constexpr const char* passName = "ResetCounters";
        static constexpr uint32_t passColor = 0x84B7E1;

        TM_MARKER_C(passColor, passName);
        TM_GPU_MARKER_C(cmdBuffer, passColor, passName);
        
        vkn::BarrierList& barriers = cmdBuffer.BeginBarrierList();
    
        barriers.AddBufferBarrier(resources.cullVisInstCountBuffer, VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
        barriers.AddBufferBarrier(resources.batchCountBuffer, VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
        barriers.AddBufferBarrier(resources.drawCmdCountsBuffer, VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
        barriers.AddBufferBarrier(resources.matTypeFirstBatchBuffer, VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
        
        barriers.Push();
        
        cmdBuffer.CmdFillBuffer(resources.cullVisInstCountBuffer, 0);
        cmdBuffer.CmdFillBuffer(resources.batchCountBuffer, 0);
        cmdBuffer.CmdFillBuffer(resources.drawCmdCountsBuffer, 0);
        cmdBuffer.CmdFillBuffer(resources.matTypeFirstBatchBuffer, 0);
    }

    GeomCullingPass(cmdBuffer, resources, camDataBuffer, camDataOffset, coverageCulling, frustumCulling, hzbCulling);
    GeomSortingPass(cmdBuffer, resources);
    GeomBatchingPass(cmdBuffer, resources);
}


static void PrepareMainCamGeomPass(vkn::CmdBuffer& cmdBuffer)
{
    static constexpr const char* passName = "PrepareGeometry";
    static constexpr uint32_t passColor = 0x65A5D9;

    TM_MARKER_C(passColor, passName);
    TM_GPU_MARKER_C(cmdBuffer, passColor, passName);

    const bool frustumCulling = s_useMeshCulling && s_useMeshFrustumCulling;
    const bool hzbCulling = s_useMeshCulling && s_useMeshHZBCulling;
    const bool coverageCulling = false;

    GeomPreparingPass(cmdBuffer, s_mainCamResources.cullResources, GetMainCamCullDataBuffer(), 0, coverageCulling, frustumCulling, hzbCulling);
}
#pragma endregion GEOM


static void RenderPass_Depth(vkn::CmdBuffer& cmdBuffer, GPU_GeomMatType matType, CameraGeomCullResources& resources, vkn::Buffer& camDataBuffer, uint32_t camDataOffset, vkn::Texture& depthRT, vkn::TextureView& depthRTView)
{
    CORE_ASSERT(matType < GEOM_MAT_TYPE_COUNT);
    
    const bool isDoubleSided = IsDoubleSidedMatType(matType);
    const bool needClearDepth = IsFirstDrawnMatType(matType);

    vkn::Buffer& drawCmdBuffer = resources.drawCmdBuffer;
    vkn::Buffer& drawCmdCountBuffer = resources.drawCmdCountsBuffer;
    vkn::Buffer& visIDBuffer = resources.GetCullVisInstIDsBuffer();

    const uint32_t firstCmdOffset = s_geomPerMatTypeOffsets[matType] * sizeof(GPU_CmdDrawIndexedIndirect);
    const uint32_t cmdRangeSize = s_geomPerMatTypeCounts[matType] * sizeof(GPU_CmdDrawIndexedIndirect);

    const uint32_t cmdCountOffset = matType * sizeof(glm::uint);
    const uint32_t cmdCountRangeSize = 1 * sizeof(glm::uint);

    cmdBuffer
        .BeginBarrierList()
            .AddTextureBarrier(
                depthRT,
                VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL,
                VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
                VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
                VK_IMAGE_ASPECT_DEPTH_BIT,
                0,
                1,
                0,
                1)
            .AddBufferBarrier(
                drawCmdBuffer, 
                VK_PIPELINE_STAGE_2_DRAW_INDIRECT_BIT, 
                VK_ACCESS_2_INDIRECT_COMMAND_READ_BIT,
                firstCmdOffset,
                cmdRangeSize
            )
            .AddBufferBarrier(
                drawCmdCountBuffer,
                VK_PIPELINE_STAGE_2_DRAW_INDIRECT_BIT, 
                VK_ACCESS_2_INDIRECT_COMMAND_READ_BIT,
                cmdCountOffset,
                cmdCountRangeSize
            )
            .AddBufferBarrier(visIDBuffer, VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT, VK_ACCESS_2_SHADER_READ_BIT)
        .Push();

    const VkExtent2D extent = VkExtent2D { depthRT.GetSizeX(), depthRT.GetSizeY() };

    vkn::RenderInfo renderInfo = {};

    renderInfo.renderArea.extent = extent;
    renderInfo.depthAttachment.view = &depthRTView;
    renderInfo.depthAttachment.loadOp  = needClearDepth ? VK_ATTACHMENT_LOAD_OP_CLEAR : VK_ATTACHMENT_LOAD_OP_LOAD;
    renderInfo.depthAttachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
#ifdef ENG_REVERSED_Z
    renderInfo.depthAttachment.clearValue.depthStencil.depth = 0.f;
#else
    renderInfo.depthAttachment.clearValue.depthStencil.depth = 1.f;
#endif

    cmdBuffer.CmdBeginRendering(renderInfo);
        cmdBuffer.CmdSetViewport(0.f, 0.f, extent.width, extent.height);
        cmdBuffer.CmdSetScissor(0, 0, extent.width, extent.height);

        vkn::PSO& pso = GetPSO(PASS_ID_DEPTH);

        cmdBuffer.CmdBindPSO(pso);
        cmdBuffer.CmdBindIndexBuffer(s_geomIndexBuffer, 0, GetVkIndexType());
        
        cmdBuffer.CmdBindDescriptorBufferSets(pso, {
            .elemIndex = GetDescriptorSetIndex(CommonDescSetDesc{}),
            .shaderSetIdx = DESC_SET_PER_FRAME
        });

        cmdBuffer.CmdPushDescriptors(pso, DESC_SET_PER_DRAW, std::array {
            vkn::PushDescriptor::ConstantBuffer(DEPTH_CAM_DATA_CB_DESCRIPTOR_SLOT, 0, camDataBuffer, camDataOffset, sizeof(GPU_CommonCameraData)),
            vkn::PushDescriptor::StorageBuffer(DEPTH_INST_ID_QUEUE_DESCRIPTOR_SLOT, 0, visIDBuffer)
        });

        cmdBuffer.CmdSetCullMode(isDoubleSided ? VK_CULL_MODE_NONE : VK_CULL_MODE_BACK_BIT);

        cmdBuffer.CmdPushConstants(pso, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, GPU_DepthPushConst {
            .pass = matType,
        });

        cmdBuffer.CmdDrawIndexedIndirect(
            drawCmdBuffer, 
            firstCmdOffset,
            drawCmdCountBuffer,
            cmdCountOffset, 
            s_geomPerMatTypeCounts[matType], 
            sizeof(GPU_CmdDrawIndexedIndirect)
        );
    cmdBuffer.CmdEndRendering();
}


template <GPU_GeomMatType type>
static void MainViewTypedDepthPass(vkn::CmdBuffer& cmdBuffer)
{
    if (s_geomPerMatTypeCounts[type] > 0) {
        constexpr uint32_t passColor = 0x959DA3;
        constexpr const char* passName = DBG_GEOM_MAT_TYPE_NAMES[type];

        TM_MARKER_C(passColor, passName);
        TM_GPU_MARKER_C(cmdBuffer, passColor, passName);

        RenderPass_Depth(cmdBuffer, type, s_mainCamResources.cullResources, s_mainCamResources.camDataBuffer, 0, s_depthRT, s_depthRTView);
    }
}


void MainViewGeomDepthPass(vkn::CmdBuffer& cmdBuffer)
{
    static constexpr const char* passName = "GeomDepth";
    static constexpr uint32_t passColor = 0x777F85;

    TM_MARKER_C(passColor, passName);
    TM_GPU_MARKER_C(cmdBuffer, passColor, passName);

#ifdef ENG_BUILD_DEBUG
    SetWireframeMode(cmdBuffer, s_geomWireframeMode);
#endif

    MainViewTypedDepthPass<GEOM_MAT_TYPE_OPAQUE>(cmdBuffer);
    MainViewTypedDepthPass<GEOM_MAT_TYPE_OPAQUE_DS>(cmdBuffer);
    MainViewTypedDepthPass<GEOM_MAT_TYPE_AKILL>(cmdBuffer);
    MainViewTypedDepthPass<GEOM_MAT_TYPE_AKILL_DS>(cmdBuffer);

#ifdef ENG_BUILD_DEBUG
    SetWireframeMode(cmdBuffer, false);
#endif
}


static void MainViewPass(vkn::CmdBuffer& cmdBuffer)
{
    static constexpr const char* passName = "MainView";
    static constexpr uint32_t passColor = 0x3F8FCF;

    TM_MARKER_C(passColor, passName);
    TM_GPU_MARKER_C(cmdBuffer, passColor, passName);

    PrepareMainCamGeomPass(cmdBuffer);
    MainViewGeomDepthPass(cmdBuffer);
}


static void SdsmMainViewDepthReductionPass(vkn::CmdBuffer& cmdBuffer)
{
    static constexpr const char* passName = "DepthReduction";
    static constexpr uint32_t passColor = 0xDEDEDE;

    TM_MARKER_C(passColor, passName);
    TM_GPU_MARKER_C(cmdBuffer, passColor, passName);

    vkn::PSO& pso = GetPSO(PASS_ID_DEPTH_REDUCTION);
    
    cmdBuffer.CmdBindPSO(pso);

    cmdBuffer.CmdBindDescriptorBufferSets(pso, {
        .elemIndex = GetDescriptorSetIndex(CommonDescSetDesc{}),
        .shaderSetIdx = DESC_SET_PER_FRAME
    });

    vkn::Buffer* pSrcBuffer = &s_depthReductionBuffers[0];
    vkn::Buffer* pDstBuffer = &s_depthReductionBuffers[1];

    cmdBuffer
        .BeginBarrierList()
            .AddTextureBarrier(
                s_depthRT, 
                VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, 
                VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, 
                VK_ACCESS_2_SHADER_SAMPLED_READ_BIT, 
                VK_IMAGE_ASPECT_DEPTH_BIT)
            .AddBufferBarrier(
                *pSrcBuffer, 
                VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT)
        .Push();

    cmdBuffer.CmdPushDescriptors(pso, DESC_SET_PER_DRAW, std::array {
        vkn::PushDescriptor::SampledTexture(DEPTH_REDUCTION_SRC_TEX_DESCRIPTOR_SLOT, 0, s_depthRTColorView, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL),
        vkn::PushDescriptor::StorageBuffer(DEPTH_REDUCTION_DST_DESCRIPTOR_SLOT, 0, *pSrcBuffer),
    });

    cmdBuffer.CmdPushConstants(pso, VK_SHADER_STAGE_COMPUTE_BIT, GPU_DepthReductionPushConst {
        .srcTexSize = uint2(s_depthRT.GetSizeX(), s_depthRT.GetSizeY()),
        .zNear = s_mainCamera.GetZNear(),
        .zFar  = s_mainCamera.GetZFar(),
        .useTexSrc = true
    });

    uint32_t elemCount = math::CeilDiv(s_depthRT.GetSizeX() * s_depthRT.GetSizeY(), DEPTH_REDUCTION_CS_GROUP_SIZE);
    cmdBuffer.CmdDispatch(elemCount, 1u, 1u);

    while (elemCount > 1) {
        cmdBuffer
            .BeginBarrierList()
                .AddBufferBarrier(*pSrcBuffer, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_STORAGE_READ_BIT)
                .AddBufferBarrier(*pDstBuffer, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT)
            .Push();

        cmdBuffer.CmdPushDescriptors(pso, DESC_SET_PER_DRAW, std::array {
            vkn::PushDescriptor::StorageBuffer(DEPTH_REDUCTION_SRC_BUF_DESCRIPTOR_SLOT, 0, *pSrcBuffer),
            vkn::PushDescriptor::StorageBuffer(DEPTH_REDUCTION_DST_DESCRIPTOR_SLOT, 0, *pDstBuffer),
        });

        cmdBuffer.CmdPushConstants(pso, VK_SHADER_STAGE_COMPUTE_BIT, GPU_DepthReductionPushConst {
            .srcBufSize = elemCount
        });
        
        elemCount = math::CeilDiv(elemCount, DEPTH_REDUCTION_CS_GROUP_SIZE);

        cmdBuffer.CmdDispatch(elemCount, 1u, 1u);

        std::swap(pSrcBuffer, pDstBuffer);
    }

    if (pSrcBuffer != &s_depthReductionBuffers[0]) {
        cmdBuffer
            .BeginBarrierList()
                .AddBufferBarrier(*pSrcBuffer, VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_READ_BIT)
                .AddBufferBarrier(s_depthReductionBuffers[0], VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT)
            .Push();

        cmdBuffer.CmdCopyBuffer(*pSrcBuffer, s_depthReductionBuffers[0], sizeof(glm::float2));
    }
}


static void SdsmPushResources(vkn::CmdBuffer& cmdBuffer, vkn::PSO& pso, GPU_SdsmPass pass)
{
    vkn::BarrierList& barriers = cmdBuffer.BeginBarrierList();

    constexpr VkPipelineStageFlagBits2 stage = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT;

    if (pass == SDSM_PASS_BUILD_VIEW_BOUNDS) {
        barriers.AddTextureBarrier(
            s_depthRT, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, stage, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT, VK_IMAGE_ASPECT_DEPTH_BIT
        );
    }

    if (pass == SDSM_PASS_PREPARE_SPLITS) {
        barriers.AddBufferBarrier(s_depthReductionBuffers[0], stage, VK_ACCESS_2_SHADER_STORAGE_READ_BIT);
    }

    for (uint32_t i = 0; i < CSM_SPLIT_COUNT; ++i) {
        CSMCamResources& res = s_csmCamsResources[i];

        const VkAccessFlagBits2 splitDataAccess = VK_ACCESS_2_SHADER_READ_BIT | VK_ACCESS_2_SHADER_WRITE_BIT;
        
        VkAccessFlagBits2 splitViewBoundsAccess = VK_ACCESS_2_SHADER_READ_BIT;

        if (pass == SDSM_PASS_BUILD_VIEW_BOUNDS || pass == SDSM_PASS_PREPARE_SPLITS) {
            splitViewBoundsAccess |= VK_ACCESS_2_SHADER_WRITE_BIT;
        }

        barriers
            .AddBufferBarrier(res.splitDataBuffer, stage, splitDataAccess)
            .AddBufferBarrier(res.splitViewBoundsBuffer, stage, splitViewBoundsAccess);
    }

    barriers.Push();

    static std::vector<vkn::PushDescriptor> pushDescriptors;
    pushDescriptors.clear();

    if (pass == SDSM_PASS_BUILD_VIEW_BOUNDS) {
        pushDescriptors.emplace_back(
            vkn::PushDescriptor::SampledTexture(SDSM_DEPTH_DESCRIPTOR_SLOT, 0, s_depthRTView, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL)
        );
    }

    if (pass == SDSM_PASS_PREPARE_SPLITS) {
        pushDescriptors.emplace_back(
            vkn::PushDescriptor::StorageBuffer(SDSM_VIEW_Z_RANGE_DESCRIPTOR_SLOT, 0, s_depthReductionBuffers[0])
        );
    }

    for (uint32_t i = 0; i < CSM_SPLIT_COUNT; ++i) {
        CSMCamResources& res = s_csmCamsResources[i];

        pushDescriptors.emplace_back(vkn::PushDescriptor::StorageBuffer(SDSM_SPLIT_VIEW_BOUNDS_DESCRIPTOR_SLOT, i, res.splitViewBoundsBuffer));
        pushDescriptors.emplace_back(vkn::PushDescriptor::StorageBuffer(SDSM_SPLITS_DESCRIPTOR_SLOT, i, res.splitDataBuffer));        
    }

    cmdBuffer.CmdPushDescriptors(pso, DESC_SET_PER_DRAW, pushDescriptors);
}


static void SdsmPrepareSplitsPass(vkn::CmdBuffer& cmdBuffer)
{
    static constexpr const char* passName = "PrepareSplits";
    static constexpr uint32_t passColor = 0xDEDEDE;
    
    TM_MARKER_C(passColor, passName);
    TM_GPU_MARKER_C(cmdBuffer, passColor, passName);

    vkn::PSO& pso = GetPSO(PASS_ID_SDSM_FILL_SPLIT_DATA);
    
    cmdBuffer.CmdBindPSO(pso);

    cmdBuffer.CmdBindDescriptorBufferSets(pso, {
        .elemIndex = GetDescriptorSetIndex(CommonDescSetDesc{}),
        .shaderSetIdx = DESC_SET_PER_FRAME
    });

    SdsmPushResources(cmdBuffer, pso, SDSM_PASS_PREPARE_SPLITS);

    GPU_SdsmPushConst pushConsts = {};
    pushConsts.pass = SDSM_PASS_PREPARE_SPLITS;
    
    for (uint2& rtSize : pushConsts.splitRTSize) {
        rtSize = uint2(CSM_SPLIT_RT_SIZE);
    }

    pushConsts.splitZExtension = s_sdsmSplitZExtension;
    pushConsts.splitXYExtensionCoef = s_sdsmSplitXYExtensionCoef * 0.01f;

    cmdBuffer.CmdPushConstants(pso, VK_SHADER_STAGE_COMPUTE_BIT, pushConsts);

    cmdBuffer.CmdDispatch(1u, 1u, 1u);
}


static void SdsmBuildSplitViewBoundsPass(vkn::CmdBuffer& cmdBuffer)
{
    static constexpr const char* passName = "BuildSplitViewBounds";
    static constexpr uint32_t passColor = 0xDEDEDE;
    
    TM_MARKER_C(passColor, passName);
    TM_GPU_MARKER_C(cmdBuffer, passColor, passName);

    vkn::PSO& pso = GetPSO(PASS_ID_SDSM_BUILD_SPLIT_VIEW_BOUNDS);
    
    cmdBuffer.CmdBindPSO(pso);

    cmdBuffer.CmdBindDescriptorBufferSets(pso, {
        .elemIndex = GetDescriptorSetIndex(CommonDescSetDesc{}),
        .shaderSetIdx = DESC_SET_PER_FRAME
    });

    SdsmPushResources(cmdBuffer, pso, SDSM_PASS_BUILD_VIEW_BOUNDS);

    cmdBuffer.CmdPushConstants(pso, VK_SHADER_STAGE_COMPUTE_BIT, GPU_SdsmPushConst {
        .pass = SDSM_PASS_BUILD_VIEW_BOUNDS,
        .splitZExtension = s_sdsmSplitZExtension,
        .splitXYExtensionCoef = s_sdsmSplitXYExtensionCoef * 0.01f,
    });

    cmdBuffer.CmdDispatch(
        math::CeilDiv(s_depthRT.GetSizeX(), SDSM_FILL_SPLIT_BOUNDS_CS_GROUP_SIZE_X),
        math::CeilDiv(s_depthRT.GetSizeY(), SDSM_FILL_SPLIT_BOUNDS_CS_GROUP_SIZE_X),
        1u
    );
}


static void SdsmFillSplitProjDataPass(vkn::CmdBuffer& cmdBuffer)
{
    static constexpr const char* passName = "FillSplitsProjData";
    static constexpr uint32_t passColor = 0xDEDEDE;
    
    TM_MARKER_C(passColor, passName);
    TM_GPU_MARKER_C(cmdBuffer, passColor, passName);

    vkn::PSO& pso = GetPSO(PASS_ID_SDSM_FILL_SPLIT_DATA);
    
    cmdBuffer.CmdBindPSO(pso);

    cmdBuffer.CmdBindDescriptorBufferSets(pso, {
        .elemIndex = GetDescriptorSetIndex(CommonDescSetDesc{}),
        .shaderSetIdx = DESC_SET_PER_FRAME
    });

   SdsmPushResources(cmdBuffer, pso, SDSM_PASS_FILL_SPLITS_PROJ_DATA);

    cmdBuffer.CmdPushConstants(pso, VK_SHADER_STAGE_COMPUTE_BIT, GPU_SdsmPushConst {
        .pass = SDSM_PASS_FILL_SPLITS_PROJ_DATA,
        .splitZExtension = s_sdsmSplitZExtension,
        .splitXYExtensionCoef = s_sdsmSplitXYExtensionCoef * 0.01f,
    });

    cmdBuffer.CmdDispatch(1u, 1u, 1u);
}


static void SdsmPass(vkn::CmdBuffer& cmdBuffer)
{
    static constexpr const char* passName = "SDSM";
    static constexpr uint32_t passColor = 0xcccccc;

    TM_MARKER_C(passColor, passName);
    TM_GPU_MARKER_C(cmdBuffer, passColor, passName);

    SdsmMainViewDepthReductionPass(cmdBuffer);

    SdsmPrepareSplitsPass(cmdBuffer);
    SdsmBuildSplitViewBoundsPass(cmdBuffer);
    SdsmFillSplitProjDataPass(cmdBuffer);
}


static void PrepareCsmSplitsGeomPass(vkn::CmdBuffer& cmdBuffer)
{
    static constexpr const char* passName = "PrepareGeometry";
    static constexpr uint32_t passColor = 0x67A6D8;

    TM_MARKER_C(passColor, passName);
    TM_GPU_MARKER_C(cmdBuffer, passColor, passName);

    const bool frustumCulling = s_useMeshCulling && s_useCsmMeshFrustumCulling;
    const bool hzbCulling = s_useMeshCulling && s_useCsmMeshHZBCulling;
    const bool coverageCulling = s_useMeshCulling && s_useCsmMeshCoverageCulling;

    for (uint32_t i = 0; i < CSM_SPLIT_COUNT; ++i) {
        TM_MARKER_C_FMT(0x959DA3, "Split_%u", i);
        TM_GPU_MARKER_C_FMT(cmdBuffer, 0x959DA3, "Split_%u", i);
        
        GeomPreparingPass(cmdBuffer, s_csmCamsResources[i].cullResources, s_csmCamsResources[i].splitDataBuffer, 
            offsetof(GPU_CsmSplitData, camData), coverageCulling, frustumCulling, hzbCulling);
    }
}


template <GPU_GeomMatType type>
static void CsmTypedPass(vkn::CmdBuffer& cmdBuffer)
{
    if (s_geomPerMatTypeCounts[type] > 0) {
        constexpr uint32_t passColor = 0x959DA3;
        constexpr const char* passName = DBG_GEOM_MAT_TYPE_NAMES[type];

        TM_MARKER_C(passColor, passName);
        TM_GPU_MARKER_C(cmdBuffer, passColor, passName);

        for (uint32_t split = 0; split < CSM_SPLIT_COUNT; ++split) {
            TM_MARKER_C_FMT(passColor, "Split_%u", split);
            TM_GPU_MARKER_C_FMT(cmdBuffer, passColor, "Split_%u", split);

            CSMCamResources& res = s_csmCamsResources[split];

            RenderPass_Depth(cmdBuffer, type, res.cullResources,
                res.splitDataBuffer, offsetof(GPU_CsmSplitData, camData), res.rt, res.rtView);
        }
    }
}


void CsmRenderPass(vkn::CmdBuffer& cmdBuffer)
{
    static constexpr const char* passName = "CSM_Render";
    static constexpr uint32_t passColor = 0x777F85;

    TM_MARKER_C(passColor, passName);
    TM_GPU_MARKER_C(cmdBuffer, passColor, passName);

#ifdef ENG_BUILD_DEBUG
    SetWireframeMode(cmdBuffer, s_geomWireframeMode);
#endif

    CsmTypedPass<GEOM_MAT_TYPE_OPAQUE>(cmdBuffer);
    CsmTypedPass<GEOM_MAT_TYPE_OPAQUE_DS>(cmdBuffer);
    CsmTypedPass<GEOM_MAT_TYPE_AKILL>(cmdBuffer);
    CsmTypedPass<GEOM_MAT_TYPE_AKILL_DS>(cmdBuffer);

#ifdef ENG_BUILD_DEBUG
    SetWireframeMode(cmdBuffer, false);
#endif
}


static void CsmPass(vkn::CmdBuffer& cmdBuffer)
{
    if (!s_isCsmEnabled) {
        return;
    }

    static constexpr const char* passName = "CSM";
    static constexpr uint32_t passColor = 0x777F85;

    TM_MARKER_C(passColor, passName);
    TM_GPU_MARKER_C(cmdBuffer, passColor, passName);

    SdsmPass(cmdBuffer);
    PrepareCsmSplitsGeomPass(cmdBuffer);
    CsmRenderPass(cmdBuffer);
}


static void RenderPass_GBuffer(vkn::CmdBuffer& cmdBuffer, GPU_GeomMatType matType)
{
    CORE_ASSERT(matType < GEOM_MAT_TYPE_COUNT);

    const bool isDoubleSided = IsDoubleSidedMatType(matType);

    vkn::BarrierList& barrierList = cmdBuffer.BeginBarrierList();
 
    for (vkn::Texture& colorRT : s_gbufferRTs) {
        barrierList.AddTextureBarrier(
            colorRT,
            VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, 
            VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
            VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
            VK_IMAGE_ASPECT_COLOR_BIT);
    }

    barrierList.AddTextureBarrier(
        s_depthRT,
        VK_IMAGE_LAYOUT_DEPTH_READ_ONLY_OPTIMAL, 
        VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
        VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT,
        VK_IMAGE_ASPECT_DEPTH_BIT);

    vkn::Buffer& drawCmdBuffer = s_mainCamResources.cullResources.drawCmdBuffer;
    vkn::Buffer& drawCmdCountBuffer = s_mainCamResources.cullResources.drawCmdCountsBuffer;
    vkn::Buffer& visIDBuffer = s_mainCamResources.cullResources.GetCullVisInstIDsBuffer();

    const uint32_t firstCmdOffset = s_geomPerMatTypeOffsets[matType] * sizeof(GPU_CmdDrawIndexedIndirect);
    const uint32_t cmdRangeSize = s_geomPerMatTypeCounts[matType] * sizeof(GPU_CmdDrawIndexedIndirect);

    const uint32_t cmdCountOffset = matType * sizeof(glm::uint);
    const uint32_t cmdCountRangeSize = 1 * sizeof(glm::uint);

    barrierList.AddBufferBarrier(
        drawCmdBuffer, 
        VK_PIPELINE_STAGE_2_DRAW_INDIRECT_BIT, 
        VK_ACCESS_2_INDIRECT_COMMAND_READ_BIT,
        firstCmdOffset,
        cmdRangeSize
    );
    barrierList.AddBufferBarrier(
        drawCmdCountBuffer,
        VK_PIPELINE_STAGE_2_DRAW_INDIRECT_BIT, 
        VK_ACCESS_2_INDIRECT_COMMAND_READ_BIT,
        cmdCountOffset,
        cmdCountRangeSize
    );
    barrierList.AddBufferBarrier(visIDBuffer, VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT, VK_ACCESS_2_SHADER_READ_BIT);

    barrierList.Push();    

    const VkExtent2D extent = VkExtent2D { s_pWnd->GetWidth(), s_pWnd->GetHeight() };

    vkn::RenderInfo renderInfo = {};
    renderInfo.renderArea.extent = extent;
    
    renderInfo.depthAttachment.view = &s_depthRTView;
    renderInfo.depthAttachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    renderInfo.depthAttachment.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;

    std::array<vkn::RenderAttachmentInfo, GBUFFER_RT_COUNT> colorAttachments = {};

    const bool needClearColorAttachments = IsFirstDrawnMatType(matType);

    for (size_t i = 0; i < colorAttachments.size(); ++i) {
        vkn::RenderAttachmentInfo& attachment = colorAttachments[i];

        attachment.view = &s_gbufferRTViews[i];
        attachment.loadOp = needClearColorAttachments ? VK_ATTACHMENT_LOAD_OP_CLEAR : VK_ATTACHMENT_LOAD_OP_LOAD;
        attachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    }
    
    renderInfo.colorAttachments = colorAttachments;

    cmdBuffer.CmdBeginRendering(renderInfo);
        cmdBuffer.CmdSetViewport(0.f, 0.f, extent.width, extent.height);
        cmdBuffer.CmdSetScissor(0, 0, extent.width, extent.height);

        vkn::PSO& pso = GetPSO(PASS_ID_GBUFFER);

        cmdBuffer.CmdBindPSO(pso);
        
        cmdBuffer.CmdBindDescriptorBufferSets(pso, {
            .elemIndex = GetDescriptorSetIndex(CommonDescSetDesc{}),
            .shaderSetIdx = DESC_SET_PER_FRAME
        });
        
        cmdBuffer.CmdPushDescriptors(pso, DESC_SET_PER_DRAW, std::array {
            vkn::PushDescriptor::ConstantBuffer(GBUFFER_CAM_DATA_CB_DESCRIPTOR_SLOT, 0, s_mainCamResources.camDataBuffer),
            vkn::PushDescriptor::StorageBuffer(GBUFFER_INST_ID_QUEUE_DESCRIPTOR_SLOT, 0, visIDBuffer),
        #ifdef ENG_BUILD_DEBUG
            vkn::PushDescriptor::StorageBuffer(GBUFFER_DBG_CULL_INST_DATA_DESCRIPTOR_SLOT, 0, s_mainCamResources.cullResources.dbgCullInstDataBuffer),
        #endif
        });

        cmdBuffer.CmdBindIndexBuffer(s_geomIndexBuffer, 0, GetVkIndexType());

        cmdBuffer.CmdPushConstants(pso, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, GPU_GBufferPushConst {
            .pass = matType
        });

        cmdBuffer.CmdSetCullMode(isDoubleSided ? VK_CULL_MODE_NONE : VK_CULL_MODE_BACK_BIT);

        cmdBuffer.CmdDrawIndexedIndirect(
            drawCmdBuffer, 
            firstCmdOffset,
            drawCmdCountBuffer,
            cmdCountOffset, 
            s_geomPerMatTypeCounts[matType], 
            sizeof(GPU_CmdDrawIndexedIndirect)
        );
    cmdBuffer.CmdEndRendering();
}


template <GPU_GeomMatType type>
static void GBufferTypedPass(vkn::CmdBuffer& cmdBuffer)
{
    if (s_geomPerMatTypeCounts[type] > 0) {
        constexpr uint32_t passColor = 0x6DB981;
        constexpr const char* passName = DBG_GEOM_MAT_TYPE_NAMES[type];

        TM_MARKER_C(passColor, passName);
        TM_GPU_MARKER_C(cmdBuffer, passColor, passName);

        RenderPass_GBuffer(cmdBuffer, type);
    }
}


void GBufferRenderPass(vkn::CmdBuffer& cmdBuffer)
{
    static constexpr const char* passName = "GBuffer";
    static constexpr uint32_t passColor = 0x4FA66A;

    TM_MARKER_C(passColor, passName);
    TM_GPU_MARKER_C(cmdBuffer, passColor, passName);

#ifdef ENG_BUILD_DEBUG
    SetWireframeMode(cmdBuffer, s_geomWireframeMode);
#endif

    GBufferTypedPass<GEOM_MAT_TYPE_OPAQUE>(cmdBuffer);
    GBufferTypedPass<GEOM_MAT_TYPE_OPAQUE_DS>(cmdBuffer);
    GBufferTypedPass<GEOM_MAT_TYPE_AKILL>(cmdBuffer);
    GBufferTypedPass<GEOM_MAT_TYPE_AKILL_DS>(cmdBuffer);

#ifdef ENG_BUILD_DEBUG
    SetWireframeMode(cmdBuffer, false);
#endif
}


void DeferredLightingPass(vkn::CmdBuffer& cmdBuffer)
{
    static constexpr const char* passName = "DeferredLighting";
    static constexpr uint32_t passColor = 0xD7BC45;

    TM_MARKER_C(passColor, passName);
    TM_GPU_MARKER_C(cmdBuffer, passColor, passName);

    PrepareLightingData();

    vkn::BarrierList& barrierList = cmdBuffer.BeginBarrierList();

    for (vkn::Texture& gbufferRT : s_gbufferRTs) {
        barrierList.AddTextureBarrier(
            gbufferRT,
            VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, 
            VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
            VK_ACCESS_2_SHADER_SAMPLED_READ_BIT,
            VK_IMAGE_ASPECT_COLOR_BIT);
    }

    barrierList.AddTextureBarrier(
        s_colorRT16F,
        VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, 
        VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
        VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
        VK_IMAGE_ASPECT_COLOR_BIT);

    barrierList.AddTextureBarrier(
        s_depthRT,
        VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, 
        VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
        VK_ACCESS_2_SHADER_READ_BIT,
        VK_IMAGE_ASPECT_DEPTH_BIT);

    barrierList.AddTextureBarrier(
        s_irradianceMapTexture,
        VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, 
        VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
        VK_ACCESS_2_SHADER_SAMPLED_READ_BIT,
        VK_IMAGE_ASPECT_COLOR_BIT);
    
    barrierList.AddTextureBarrier(
        s_prefilteredEnvMapTexture,
        VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, 
        VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
        VK_ACCESS_2_SHADER_SAMPLED_READ_BIT,
        VK_IMAGE_ASPECT_COLOR_BIT);

    barrierList.AddTextureBarrier(
        s_brdfLUTTexture,
        VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, 
        VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
        VK_ACCESS_2_SHADER_SAMPLED_READ_BIT,
        VK_IMAGE_ASPECT_COLOR_BIT);

    for (CSMCamResources& res : s_csmCamsResources) {
        barrierList.AddTextureBarrier(
            res.rt,
            VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, 
            VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
            VK_ACCESS_2_SHADER_READ_BIT,
            VK_IMAGE_ASPECT_DEPTH_BIT
        );
    }

    barrierList.Push();
    
    const VkExtent2D extent = VkExtent2D { s_colorRT16F.GetSizeX(), s_colorRT16F.GetSizeY() };

    vkn::RenderInfo renderInfo = {};
    renderInfo.renderArea.extent = extent;
    
    vkn::RenderAttachmentInfo colorAttachment = {};
    colorAttachment.view = &s_colorRTView16F;
    colorAttachment.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    colorAttachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    
    renderInfo.colorAttachments = std::span(&colorAttachment, 1);

    cmdBuffer.CmdBeginRendering(renderInfo);
        cmdBuffer.CmdSetViewport(0.f, 0.f, extent.width, extent.height);
        cmdBuffer.CmdSetScissor(0, 0, extent.width, extent.height);

        vkn::PSO& pso = GetPSO(PASS_ID_DEFERRED_LIGHTING);

        cmdBuffer.CmdBindPSO(pso);
        
        cmdBuffer.CmdBindDescriptorBufferSets(pso, {
            .elemIndex = GetDescriptorSetIndex(CommonDescSetDesc{}),
            .shaderSetIdx = DESC_SET_PER_FRAME
        });

        static std::vector<vkn::PushDescriptor> pushDescriptors;
        pushDescriptors.clear();

        for (uint32_t split = 0; split < CSM_SPLIT_COUNT; ++split) {
            pushDescriptors.emplace_back(vkn::PushDescriptor::StorageBuffer(DEFERRED_LIGHTING_CSM_SPLITS_DATA_DESCRIPTOR_SLOT, split, s_csmCamsResources[split].splitDataBuffer));
        }

        pushDescriptors.emplace_back(vkn::PushDescriptor::ConstantBuffer(DEFERRED_LIGHTING_COMMON_CB_DESCRIPTOR_SLOT, 0, s_commonLightingConstBuffer));
        pushDescriptors.emplace_back(vkn::PushDescriptor::SampledTexture(DEFERRED_LIGHTING_GBUFFER_0_DESCRIPTOR_SLOT, 0, s_gbufferRTViews[0], VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL));
        pushDescriptors.emplace_back(vkn::PushDescriptor::SampledTexture(DEFERRED_LIGHTING_GBUFFER_1_DESCRIPTOR_SLOT, 0, s_gbufferRTViews[1], VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL));
        pushDescriptors.emplace_back(vkn::PushDescriptor::SampledTexture(DEFERRED_LIGHTING_GBUFFER_2_DESCRIPTOR_SLOT, 0, s_gbufferRTViews[2], VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL));
        pushDescriptors.emplace_back(vkn::PushDescriptor::SampledTexture(DEFERRED_LIGHTING_GBUFFER_3_DESCRIPTOR_SLOT, 0, s_gbufferRTViews[3], VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL));
        pushDescriptors.emplace_back(vkn::PushDescriptor::SampledTexture(DEFERRED_LIGHTING_DEPTH_DESCRIPTOR_SLOT, 0, s_depthRTView, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL));
        pushDescriptors.emplace_back(vkn::PushDescriptor::SampledTexture(DEFERRED_LIGHTING_IRRADIANCE_MAP_DESCRIPTOR_SLOT, 0, s_irradianceMapTextureView, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL));
        pushDescriptors.emplace_back(vkn::PushDescriptor::SampledTexture(DEFERRED_LIGHTING_PREFILTERED_ENV_MAP_DESCRIPTOR_SLOT, 0, s_prefilteredEnvMapTextureView, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL));
        pushDescriptors.emplace_back(vkn::PushDescriptor::SampledTexture(DEFERRED_LIGHTING_BRDF_LUT_DESCRIPTOR_SLOT, 0, s_brdfLUTTextureView, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL));

        for (uint32_t split = 0; split < CSM_SPLIT_COUNT; ++split) {
            CSMCamResources& res = s_csmCamsResources[split];

            pushDescriptors.emplace_back(vkn::PushDescriptor::SampledTexture(DEFERRED_LIGHTING_CSM_DESCRIPTOR_SLOT, split, res.rtView, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL));
        }

        cmdBuffer.CmdPushDescriptors(pso, DESC_SET_PER_DRAW, pushDescriptors);

        cmdBuffer.CmdDraw(6, 1, 0, 0);
    cmdBuffer.CmdEndRendering();
}


void SkyboxPass(vkn::CmdBuffer& cmdBuffer)
{
    static constexpr const char* passName = "Skybox";
    static constexpr uint32_t passColor = 0x67A6D8;

    TM_MARKER_C(passColor, passName);
    TM_GPU_MARKER_C(cmdBuffer, passColor, passName);

    cmdBuffer
        .BeginBarrierList()
            .AddTextureBarrier(
                s_skyboxTexture,
                VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, 
                VK_ACCESS_2_SHADER_READ_BIT,
                VK_IMAGE_ASPECT_COLOR_BIT)
            .AddTextureBarrier(
                s_colorRT16F,
                VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, 
                VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
                VK_IMAGE_ASPECT_COLOR_BIT)
            .AddTextureBarrier(
                s_depthRT,
                VK_IMAGE_LAYOUT_DEPTH_READ_ONLY_OPTIMAL,
                VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
                VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT,
                VK_IMAGE_ASPECT_DEPTH_BIT)
        .Push();

    const VkExtent2D extent = VkExtent2D { s_pWnd->GetWidth(), s_pWnd->GetHeight() };

    vkn::RenderInfo renderInfo = {};
    renderInfo.renderArea.extent = extent;
    
    vkn::RenderAttachmentInfo colorAttachment = {};
    colorAttachment.view = &s_colorRTView16F,
    colorAttachment.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
    colorAttachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    
    renderInfo.colorAttachments = std::span(&colorAttachment, 1);

    renderInfo.depthAttachment.view = &s_depthRTView;
    renderInfo.depthAttachment.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
    renderInfo.depthAttachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    
    cmdBuffer.CmdBeginRendering(renderInfo);
        cmdBuffer.CmdSetViewport(0.f, 0.f, extent.width, extent.height);
        cmdBuffer.CmdSetScissor(0, 0, extent.width, extent.height);

        vkn::PSO& pso = GetPSO(PASS_ID_SKYBOX);

        cmdBuffer.CmdBindPSO(pso);
        
        cmdBuffer.CmdBindDescriptorBufferSets(pso, {
            .elemIndex = GetDescriptorSetIndex(CommonDescSetDesc{}),
            .shaderSetIdx = DESC_SET_PER_FRAME
        });

        cmdBuffer.CmdPushDescriptors(pso, DESC_SET_PER_DRAW, std::array{
            vkn::PushDescriptor::SampledTexture(SKYBOX_TEXTURE_DESCRIPTOR_SLOT, 0, s_skyboxTextureView, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL),
        });

        cmdBuffer.CmdDraw(36, 1, 0, 0);        
    cmdBuffer.CmdEndRendering();
}


static void ForwardPass(vkn::CmdBuffer& cmdBuffer)
{
    static constexpr const char* passName = "ForwardPass";
    static constexpr uint32_t passColor = 0x3F8FCF;

    TM_MARKER_C(passColor, passName);
    TM_GPU_MARKER_C(cmdBuffer, passColor, passName);

    SkyboxPass(cmdBuffer);
}


void PostProcessingPass(vkn::CmdBuffer& cmdBuffer)
{
    static constexpr const char* passName = "PostProcessing";
    static constexpr uint32_t passColor = 0x8466B3;

    TM_MARKER_C(passColor, passName);
    TM_GPU_MARKER_C(cmdBuffer, passColor, passName);

    cmdBuffer
        .BeginBarrierList()
            .AddTextureBarrier(
                s_colorRT16F,
                VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, 
                VK_ACCESS_2_SHADER_SAMPLED_READ_BIT,
                VK_IMAGE_ASPECT_COLOR_BIT)
            .AddTextureBarrier(
                s_colorRT8U,
                VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, 
                VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
                VK_IMAGE_ASPECT_COLOR_BIT)
        .Push();

    const VkExtent2D extent = VkExtent2D { s_pWnd->GetWidth(), s_pWnd->GetHeight() };

    vkn::RenderInfo renderInfo = {};
    renderInfo.renderArea.extent = extent;
    
    vkn::RenderAttachmentInfo colorAttachment = {};
    colorAttachment.view = &s_colorRTView8U;
    colorAttachment.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    colorAttachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    
    renderInfo.colorAttachments = std::span(&colorAttachment, 1);

    cmdBuffer.CmdBeginRendering(renderInfo);
        cmdBuffer.CmdSetViewport(0.f, 0.f, extent.width, extent.height);
        cmdBuffer.CmdSetScissor(0, 0, extent.width, extent.height);

        vkn::PSO& pso = GetPSO(PASS_ID_POST_PROCESSING);

        cmdBuffer.CmdBindPSO(pso);
        
        cmdBuffer.CmdBindDescriptorBufferSets(pso, {
            .elemIndex = GetDescriptorSetIndex(CommonDescSetDesc{}),
            .shaderSetIdx = DESC_SET_PER_FRAME
        });

        cmdBuffer.CmdPushDescriptors(pso, DESC_SET_PER_DRAW, std::array {
            vkn::PushDescriptor::SampledTexture(POST_PROCESSING_INPUT_COLOR_DESCRIPTOR_SLOT, 0, s_colorRTView16F, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL)
        });

        cmdBuffer.CmdDraw(6, 1, 0, 0);        
    cmdBuffer.CmdEndRendering();
}


#ifdef ENG_DEBUG_DRAW_ENABLED
static void DbgRTViewPass(vkn::CmdBuffer& cmdBuffer)
{
    if (s_dbgOutputRTType == DBG_RT_VIEW_TYPE_NONE) {
        return;
    }

    static constexpr const char* passName = "DbgRTView";
    static constexpr uint32_t passColor = 0xD87878;

    TM_MARKER_C(passColor, passName);
    TM_GPU_MARKER_C(cmdBuffer, passColor, passName);

    vkn::Texture* pVisTex = nullptr;

    switch (s_dbgOutputRTType) {
        case DBG_RT_VIEW_TYPE_COMMON_DEPTH:
            pVisTex = &s_depthRT;
            break;
        case DBG_RT_VIEW_TYPE_COMMON_HZB:
            pVisTex = &s_mainCamResources.cullResources.hzb;
            break;
        case DBG_RT_VIEW_TYPE_GBUFFER_ALBEDO:
            pVisTex = &s_gbufferRTs[0];
            break;
        case DBG_RT_VIEW_TYPE_GBUFFER_NORMAL:
            pVisTex = &s_gbufferRTs[1];
            break;
        case DBG_RT_VIEW_TYPE_GBUFFER_ROUGHNESS:
            pVisTex = &s_gbufferRTs[2];
            break;
        case DBG_RT_VIEW_TYPE_GBUFFER_METALNESS:
            pVisTex = &s_gbufferRTs[2];
            break;
        case DBG_RT_VIEW_TYPE_GBUFFER_AO:
            pVisTex = &s_gbufferRTs[2];
            break;
        case DBG_RT_VIEW_TYPE_GBUFFER_EMISSIVE:
            pVisTex = &s_gbufferRTs[3];
            break;
        case DBG_RT_VIEW_TYPE_IRRADIANCE_MAP:
            pVisTex = &s_irradianceMapTexture;
            break;
        case DBG_RT_VIEW_TYPE_PREFILTERED_ENV_MAP:
            pVisTex = &s_prefilteredEnvMapTexture;
            break;
        case DBG_RT_VIEW_TYPE_BRDF_LUT:
            pVisTex = &s_brdfLUTTexture;
            break;
        case DBG_RT_VIEW_TYPE_SKYBOX:
            pVisTex = &s_skyboxTexture;
            break;
        case DBG_RT_VIEW_TYPE_CSM_DEPTH:
            pVisTex = &s_csmCamsResources[s_dbgOutputRTSplitIndex].rt;
            break;
        case DBG_RT_VIEW_TYPE_CSM_HZB:
            pVisTex = &s_csmCamsResources[s_dbgOutputRTSplitIndex].cullResources.hzb;
            break;
    }

    VkImageAspectFlagBits aspect;

    if (pVisTex == &s_depthRT || pVisTex == &s_csmCamsResources[s_dbgOutputRTSplitIndex].rt) {
        aspect = VK_IMAGE_ASPECT_DEPTH_BIT;
    } else {
        aspect = VK_IMAGE_ASPECT_COLOR_BIT;
    }

    cmdBuffer.BeginBarrierList()
        .AddTextureBarrier(
            *pVisTex,
            VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
            VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, 
            VK_ACCESS_2_SHADER_READ_BIT,
            aspect)
        .AddTextureBarrier(
            s_colorRT8U,
            VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
            VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, 
            VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
            VK_IMAGE_ASPECT_COLOR_BIT)
    .Push();

    const VkExtent2D extent = VkExtent2D { s_pWnd->GetWidth(), s_pWnd->GetHeight() };

    vkn::RenderInfo renderInfo = {};
    renderInfo.renderArea.extent = extent;
    
    vkn::RenderAttachmentInfo colorAttachment = {};
    colorAttachment.view = &s_colorRTView8U;
    colorAttachment.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
    colorAttachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    
    renderInfo.colorAttachments = std::span(&colorAttachment, 1);

    cmdBuffer.CmdBeginRendering(renderInfo);
        cmdBuffer.CmdSetViewport(0.f, 0.f, extent.width, extent.height);
        cmdBuffer.CmdSetScissor(0, 0, extent.width, extent.height);

        vkn::PSO& pso = GetPSO(PASS_ID_DBG_RT_VIEW);

        cmdBuffer.CmdBindPSO(pso);

        cmdBuffer.CmdBindDescriptorBufferSets(pso, {
            .elemIndex = GetDescriptorSetIndex(CommonDescSetDesc{}),
            .shaderSetIdx = DESC_SET_PER_FRAME
        });
        
        cmdBuffer.CmdPushDescriptors(pso, DESC_SET_PER_DRAW, std::array{
            vkn::PushDescriptor::SampledTexture(DBG_RT_VIEW_COMMON_DEPTH_DESCRIPTOR_SLOT, 0, s_depthRTColorView, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL),
            vkn::PushDescriptor::SampledTexture(DBG_RT_VIEW_COMMON_HZB_DESCRIPTOR_SLOT, 0, s_mainCamResources.cullResources.hzbView, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL),
            vkn::PushDescriptor::SampledTexture(DBG_RT_VIEW_GBUFFER_0_DESCRIPTOR_SLOT, 0, s_gbufferRTViews[0], VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL),
            vkn::PushDescriptor::SampledTexture(DBG_RT_VIEW_GBUFFER_1_DESCRIPTOR_SLOT, 0, s_gbufferRTViews[1], VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL),
            vkn::PushDescriptor::SampledTexture(DBG_RT_VIEW_GBUFFER_2_DESCRIPTOR_SLOT, 0, s_gbufferRTViews[2], VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL),
            vkn::PushDescriptor::SampledTexture(DBG_RT_VIEW_GBUFFER_3_DESCRIPTOR_SLOT, 0, s_gbufferRTViews[3], VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL),
            vkn::PushDescriptor::SampledTexture(DBG_RT_VIEW_IRRADIANCE_MAP_DESCRIPTOR_SLOT, 0, s_irradianceMapTextureView, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL),
            vkn::PushDescriptor::SampledTexture(DBG_RT_VIEW_PREFILTERED_ENV_MAP_DESCRIPTOR_SLOT, 0, s_prefilteredEnvMapTextureView, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL),
            vkn::PushDescriptor::SampledTexture(DBG_RT_VIEW_BRDF_LUT_DESCRIPTOR_SLOT, 0, s_brdfLUTTextureView, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL),
            vkn::PushDescriptor::SampledTexture(DBG_RT_VIEW_SKYBOX_DESCRIPTOR_SLOT, 0, s_skyboxTextureView, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL),
            vkn::PushDescriptor::SampledTexture(DBG_RT_VIEW_CSM_DESCRIPTOR_SLOT, 0, s_csmCamsResources[s_dbgOutputRTSplitIndex].rtView, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL),
            vkn::PushDescriptor::SampledTexture(DBG_RT_VIEW_CSM_HZB_DESCRIPTOR_SLOT, 0, s_csmCamsResources[s_dbgOutputRTSplitIndex].cullResources.hzbView, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL),
        });

        GPU_DbgRTViewPushConst pushConsts = {};
        pushConsts.mip = s_dbgOutputRTMip;
        pushConsts.face = s_dbgOutputRTFace;
        pushConsts.csmSplitIdx = s_dbgOutputRTSplitIndex;
        pushConsts.depthZNear = s_dbgDepthOutputRTZNear;
        pushConsts.depthZFar = s_dbgDepthOutputRTZFar;

        cmdBuffer.CmdPushConstants(pso, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, pushConsts);

        cmdBuffer.CmdDraw(6, 1, 0, 0);
    cmdBuffer.CmdEndRendering();
}


static void DbgDrawPass(vkn::CmdBuffer& cmdBuffer)
{
    const uint32_t lineInstCount = s_dbgLineDataCPU.size();
    const uint32_t triInstCount = s_dbgTriangleDataCPU.size();

    if (lineInstCount == 0 && triInstCount == 0) {
        return;
    }

    static constexpr const char* passName = "DbgPrimitives";
    static constexpr uint32_t passColor = 0xD87878;

    TM_MARKER_C(passColor, passName);
    TM_GPU_MARKER_C(cmdBuffer, passColor, passName);

    if (lineInstCount > 0) {
        void* pLineData = s_dbgLineDataGPU.Map();
        memcpy(pLineData, s_dbgLineDataCPU.data(), lineInstCount * sizeof(GPU_DbgLineData));
        s_dbgLineDataGPU.Unmap();

        void* pLineVertData = s_dbgLineVertexDataGPU.Map();
        memcpy(pLineVertData, s_dbgLineVertexDataCPU.data(), s_dbgLineVertexDataCPU.size() * sizeof(s_dbgLineVertexDataCPU[0]));
        s_dbgLineVertexDataGPU.Unmap();
    }

    if (triInstCount > 0) {
        void* pTriData = s_dbgTriangleDataGPU.Map();
        memcpy(pTriData, s_dbgTriangleDataCPU.data(), triInstCount * sizeof(GPU_DbgTriangleData));
        s_dbgTriangleDataGPU.Unmap();

        void* pTriVertData = s_dbgTriangleVertexDataGPU.Map();
        memcpy(pTriVertData, s_dbgTriangleVertexDataCPU.data(), s_dbgTriangleVertexDataCPU.size() * sizeof(s_dbgTriangleVertexDataCPU[0]));
        s_dbgTriangleVertexDataGPU.Unmap();
    }

    vkn::BarrierList& barriers = cmdBuffer.BeginBarrierList();

    barriers.AddTextureBarrier(
        s_colorRT8U,
        VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
        VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, 
        VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
        VK_IMAGE_ASPECT_COLOR_BIT);

    barriers.AddTextureBarrier(
        s_depthRT,
        VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL,
        VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
        VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
        VK_IMAGE_ASPECT_DEPTH_BIT);  

    if (lineInstCount > 0) {
        barriers.AddBufferBarrier(
            s_dbgLineDataGPU,
            VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
            VK_ACCESS_2_SHADER_READ_BIT
        );

        barriers.AddBufferBarrier(
            s_dbgLineVertexDataGPU, 
            VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT, 
            VK_ACCESS_2_SHADER_READ_BIT
        );
    }
    
    if (triInstCount > 0) {
        barriers.AddBufferBarrier(
            s_dbgTriangleDataGPU, 
            VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
            VK_ACCESS_2_SHADER_READ_BIT
        );

        barriers.AddBufferBarrier(
            s_dbgTriangleVertexDataGPU, 
            VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT, 
            VK_ACCESS_2_SHADER_READ_BIT
        );
    }
        
    barriers.Push();

    const VkExtent2D extent = VkExtent2D { s_pWnd->GetWidth(), s_pWnd->GetHeight() };

    vkn::RenderInfo renderInfo = {};
    renderInfo.renderArea.extent = extent;
    
    vkn::RenderAttachmentInfo colorAttachment = {};
    colorAttachment.view = &s_colorRTView8U;
    colorAttachment.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
    colorAttachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    
    renderInfo.colorAttachments = std::span(&colorAttachment, 1);

    renderInfo.depthAttachment.view = &s_depthRTView;
    renderInfo.depthAttachment.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
    renderInfo.depthAttachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;

    cmdBuffer.CmdBeginRendering(renderInfo);
        cmdBuffer.CmdSetViewport(0.f, 0.f, extent.width, extent.height);
        cmdBuffer.CmdSetScissor(0, 0, extent.width, extent.height);

        vkn::PSO& pso = GetPSO(PASS_ID_DBG_DRAW_PRIMITIVES);

        if (lineInstCount > 0 || triInstCount > 0) {
            cmdBuffer.CmdBindPSO(pso);

            cmdBuffer.CmdBindDescriptorBufferSets(pso, {
                .elemIndex = GetDescriptorSetIndex(CommonDescSetDesc{}),
                .shaderSetIdx = DESC_SET_PER_FRAME
            });
            
            cmdBuffer.CmdPushDescriptors(pso, DESC_SET_PER_DRAW, std::array{
                vkn::PushDescriptor::StorageBuffer(DBG_DRAW_TRIANGLES_VERTEX_BUFFER_DESCRIPTOR_SLOT, 0, s_dbgTriangleVertexDataGPU),
                vkn::PushDescriptor::StorageBuffer(DBG_DRAW_TRIANGLES_DATA_DESCRIPTOR_SLOT, 0, s_dbgTriangleDataGPU),
                vkn::PushDescriptor::StorageBuffer(DBG_DRAW_LINES_VERTEX_BUFFER_DESCRIPTOR_SLOT, 0, s_dbgLineVertexDataGPU),
                vkn::PushDescriptor::StorageBuffer(DBG_DRAW_LINES_DATA_DESCRIPTOR_SLOT, 0, s_dbgLineDataGPU),
            });
        }

        GPU_DbgPrimPushConst pushConsts = {};

        if (lineInstCount > 0) {
            TM_GPU_MARKER_C(cmdBuffer, 0xD87878, "Lines");

            pushConsts.linePass = true;
            cmdBuffer.CmdPushConstants(pso, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, pushConsts);

            cmdBuffer.CmdSetPrimitiveTopology(VK_PRIMITIVE_TOPOLOGY_LINE_LIST);

            cmdBuffer.CmdDraw(DBG_LINE_VERTEX_COUNT, lineInstCount, 0, 0);     
        }

        if (triInstCount > 0) {
            TM_GPU_MARKER_C(cmdBuffer, 0xD87878, "Triangles");
    
            pushConsts.linePass = false;
            cmdBuffer.CmdPushConstants(pso, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, pushConsts);

            cmdBuffer.CmdSetPrimitiveTopology(VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST);

            cmdBuffer.CmdDraw(DBG_TRIANGLE_VERTEX_COUNT, triInstCount, 0, 0);     
        }
    cmdBuffer.CmdEndRendering();
}
#endif


#ifdef ENG_DEBUG_DRAW_ENABLED
namespace DbgUI
{
#ifdef ENG_PROFILING_ENABLED
    enum PassStatsColumn : int32_t
    {
        PASS_STATS_COLUMN_NAME,
        PASS_STATS_COLUMN_SHARE,
        PASS_STATS_COLUMN_AVG,
        PASS_STATS_COLUMN_MAX,
        PASS_STATS_COLUMN_PERCENT,
        PASS_STATS_COLUMN_TREND,

        PASS_STATS_COLUMN_PRIMS,
        PASS_STATS_COLUMN_VS_INVOCATIONS,
        PASS_STATS_COLUMN_CLIP_PRIMS,
        PASS_STATS_COLUMN_PS_INVOCATIONS,
        PASS_STATS_COLUMN_PS_PER_PIXEL,
        PASS_STATS_COLUMN_CS_INVOCATIONS,

        PASS_STATS_COLUMN_COUNT,

        PASS_STATS_COLUMN_FIRST_PIPELINE_STAT = PASS_STATS_COLUMN_PRIMS,
    };

    enum PassStatsSortKey : uint32_t
    {
        PASS_STATS_SORT_KEY_EXECUTION_ORDER,
        PASS_STATS_SORT_KEY_NAME,
        PASS_STATS_SORT_KEY_AVG,
        PASS_STATS_SORT_KEY_MAX,

        PASS_STATS_SORT_KEY_COUNT,
    };


    struct StatsColumnDesc
    {
        const char* pName;
        const char* pTooltip;
        const char* pWidthSample;  // the widest expected cell text of a fixed column, nullptr if there is no such
        float minWidthInFontSizes; // the minimal width of a fixed column
        ImGuiTableColumnFlags flags;
        bool isSortable;           // a fixed sortable column gets room for the sort arrow
    };


    struct SortKeyDesc
    {
        const char* pName;
        bool isDescendingByDefault; // costs and sizes read best from the largest one
        bool hasColumn;             // whether a column header shows and flips the sort direction
    };


    struct SortSpec
    {
        uint32_t key = 0;
        bool isDescending = false;
    };


    struct PlotFitState
    {
        void Reset()
        {
            isAutoFit = true;
            hasRange = false;
        }

        float minValue = 0.f;
        float maxValue = 0.f;

        bool isAutoFit = true;
        bool hasRange = false;
    };


    struct HistoryPlotDesc
    {
        const char* pXAxisLabel;
        const char* pYAxisFormat;
        const char* pValueFormat; // a sample's value and unit in the hover tooltip
        const char* pAgeUnit;     // the unit of the sample ages on the X axis
        float sampleAge;          // the time between two samples in pAgeUnit
        double maxValue;          // zoom out limit of the Y axis
        double minFitPadding;     // keeps a constant value off the plot borders
    };


    static constexpr StatsColumnDesc PASS_STATS_COLUMNS[] = {
        { "Pass",       "Right-click a header to show or hide columns",                         nullptr,   12.f, ImGuiTableColumnFlags_WidthStretch | ImGuiTableColumnFlags_NoHide, true },
        { "Share",      "Average time relative to the frame's",                                 nullptr,    5.f, ImGuiTableColumnFlags_WidthFixed, false },
        { "ms",         "Average time over the plotted frames",                                 "000.00",   0.f, ImGuiTableColumnFlags_WidthFixed, true },
        { "Max",        "Highest time over the plotted frames",                                 "000.00",   0.f, ImGuiTableColumnFlags_WidthFixed, true },
        { "%",          "Average time relative to the frame's",                                 "100.0%",   0.f, ImGuiTableColumnFlags_WidthFixed, false },
        { "Trend",      "Time over the plotted frames",                                         nullptr,    5.f, ImGuiTableColumnFlags_WidthFixed, false },
        { "Prims",      "Input assembly primitives of the last frame",                          "000.00M",  0.f, ImGuiTableColumnFlags_WidthFixed, false },
        { "VS Inv",     "Vertex shader invocations of the last frame",                          "000.00M",  0.f, ImGuiTableColumnFlags_WidthFixed, false },
        { "Clip Prims", "Primitives output by the clipping stage in the last frame",            "000.00M",  0.f, ImGuiTableColumnFlags_WidthFixed, false },
        { "PS Inv",     "Fragment shader invocations of the last frame",                        "000.00M",  0.f, ImGuiTableColumnFlags_WidthFixed, false },
        { "PS/Px",      "Fragment shader invocations per screen pixel: overdraw of full resolution passes", "000.00", 0.f, ImGuiTableColumnFlags_WidthFixed, false },
        { "CS Inv",     "Compute shader invocations of the last frame",                         "000.00M",  0.f, ImGuiTableColumnFlags_WidthFixed, false },
    };
    static_assert(_countof(PASS_STATS_COLUMNS) == PASS_STATS_COLUMN_COUNT);


    static constexpr SortKeyDesc PASS_STATS_SORT_KEYS[] = {
        { "Frame order", false, false },
        { "Name",        false, true },
        { "By cost",     true,  true },
        { "By max",      true,  true },
    };
    static_assert(_countof(PASS_STATS_SORT_KEYS) == PASS_STATS_SORT_KEY_COUNT);


    static constexpr HistoryPlotDesc PASS_HISTORY_PLOT_DESC = {
        "dashed = avg | click a pass to plot it | double-click to re-fit", "%.2f", "%.3f ms", "frames", 1.f, 10'000.0, 0.001 };


    static constexpr ImVec4 PERF_GPU_FRAME_COLOR(0.4f, 0.7f, 1.f, 1.f);
    static constexpr ImVec4 PERF_CPU_FRAME_COLOR(0.55f, 0.85f, 0.55f, 1.f);
    static constexpr ImVec4 PERF_HOT_PASS_COLOR(1.f, 0.6f, 0.2f, 1.f);

    // Passes taking at least this share of the frame have their time highlighted
    static constexpr float PERF_HOT_PASS_SHARE = 0.1f;


    struct PassStatsTabState
    {
        void Select(uint64_t key)
        {
            selectedKey = key == selectedKey ? 0 : key;
            plotFit.Reset();
        }

        ImGuiTextFilter filter;

        SortSpec sortSpec = { PASS_STATS_SORT_KEY_EXECUTION_ORDER, false };
        PlotFitState plotFit;

        uint64_t selectedKey = 0;
    };


    struct PassFilterResult
    {
        std::unordered_set<uint64_t> visibleKeys;
        std::unordered_set<uint64_t> openKeys; // ancestors of the passes matching the filter
    };


    struct PassRowsContext
    {
        const eng::PassStats* pStats;
        PassStatsTabState* pState;
        const PassFilterResult* pFilterResult; // nullptr if the filter is empty

        double renderPixelCount;
        float frameMs;

        bool isGpu;
        bool hasPipelineStats;
    };


    struct PlotSeries
    {
        const char* pName;
        const eng::PassStats::History* pHistory;
        ImVec4 color;
    };


    static const eng::PassStats::History& GetPassHistory(const eng::PassStats::Node& node, bool isGpu)
    {
        return isGpu ? node.gpu : node.cpu;
    }


    static float GetFrameShare(float ms, float frameMs)
    {
        return frameMs > 0.f ? ms / frameMs : 0.f;
    }


    // Marker colors are 0xRRGGBB. Dark ones are lightened, keeping their hue, so they stay readable on the dark UI.
    static ImVec4 MarkerColorToImGui(uint32_t color)
    {
        static constexpr float MIN_LUMINANCE = 0.4f;

        glm::float3 rgb = glm::float3(
            static_cast<float>((color >> 16) & 0xFF),
            static_cast<float>((color >> 8) & 0xFF),
            static_cast<float>(color & 0xFF)) / 255.f;

        const float luminance = glm::dot(rgb, glm::float3(0.2126f, 0.7152f, 0.0722f));

        if (luminance < MIN_LUMINANCE) {
            rgb = glm::mix(rgb, ONEF3, (MIN_LUMINANCE - luminance) / (1.f - luminance));
        }

        return ImVec4(rgb.x, rgb.y, rgb.z, 1.f);
    }


    static ImU32 MarkerColorToU32(uint32_t color)
    {
        return ImGui::ColorConvertFloat4ToU32(MarkerColorToImGui(color));
    }


    static std::array<char, 16> FormatCount(uint64_t count)
    {
        std::array<char, 16> text = {};
        const double value = static_cast<double>(count);

        if (value >= 1e9) {
            snprintf(text.data(), text.size(), "%.2fG", value * 1e-9);
        } else if (value >= 1e6) {
            snprintf(text.data(), text.size(), "%.2fM", value * 1e-6);
        } else if (value >= 1e3) {
            snprintf(text.data(), text.size(), "%.1fK", value * 1e-3);
        } else {
            snprintf(text.data(), text.size(), "%llu", static_cast<unsigned long long>(count));
        }

        return text;
    }


    static void DrawCountText(uint64_t count)
    {
        if (count == 0) {
            ImGui::TextDisabled("-");
        } else {
            ImGui::TextUnformatted(FormatCount(count).data());
        }
    }


    static void DrawPerPixelText(uint64_t count, double pixelCount)
    {
        if (count == 0 || pixelCount <= 0.0) {
            ImGui::TextDisabled("-");
        } else {
            ImGui::Text("%.2f", static_cast<double>(count) / pixelCount);
        }
    }


    static void DrawMarkedText(const char* pText, ImU32 markerColor, bool isSquareMarker)
    {
        const float markerSize = ImGui::GetFontSize() * 0.55f;
        const float halfMarkerSize = markerSize * 0.5f;
        const float spacing = ImGui::GetStyle().ItemInnerSpacing.x;

        ImGui::Dummy(ImVec2(markerSize, 0.f));
        ImGui::SameLine(0.f, spacing);

        ImGui::TextUnformatted(pText);

        const ImVec2 textMin = ImGui::GetItemRectMin();
        const ImVec2 textMax = ImGui::GetItemRectMax();
        const ImVec2 center(textMin.x - spacing - halfMarkerSize, (textMin.y + textMax.y) * 0.5f);

        ImDrawList* pDrawList = ImGui::GetWindowDrawList();

        if (isSquareMarker) {
            pDrawList->AddRectFilled(ImVec2(center.x - halfMarkerSize, center.y - halfMarkerSize),
                ImVec2(center.x + halfMarkerSize, center.y + halfMarkerSize), markerColor, markerSize * 0.15f);
        } else {
            pDrawList->AddCircleFilled(center, halfMarkerSize, markerColor);
        }
    }


    static bool DrawToggleButton(const char* pLabel, bool isActive)
    {
        if (isActive) {
            ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));
        }

        const bool isPressed = ImGui::Button(pLabel);

        if (isActive) {
            ImGui::PopStyleColor();
        }

        return isPressed;
    }


    static std::span<const uint64_t> GetFrameLevelKeys(const eng::PassStats& stats)
    {
        std::span<const uint64_t> keys = stats.GetRootKeys();

        while (keys.size() == 1) {
            const eng::PassStats::Node* pNode = stats.FindNode(keys[0]);
            CORE_ASSERT(pNode != nullptr);

            if (pNode->children.empty()) {
                break;
            }

            keys = pNode->children;
        }

        return keys;
    }


    // A pass is visible if it, any of its ancestors or any of its descendants passes the filter. Returns whether the pass is visible.
    static bool CollectFilteredPasses(const eng::PassStats& stats, uint64_t key, const ImGuiTextFilter& filter, bool isAncestorMatched, PassFilterResult& result)
    {
        const eng::PassStats::Node* pNode = stats.FindNode(key);
        CORE_ASSERT(pNode != nullptr);

        const bool isMatched = isAncestorMatched || filter.PassFilter(pNode->name.c_str());

        bool hasVisibleChild = false;

        for (uint64_t childKey : pNode->children) {
            hasVisibleChild = CollectFilteredPasses(stats, childKey, filter, isMatched, result) || hasVisibleChild;
        }

        if (!isMatched && hasVisibleChild) {
            result.openKeys.insert(key);
        }

        const bool isVisible = isMatched || hasVisibleChild;

        if (isVisible) {
            result.visibleKeys.insert(key);
        }

        return isVisible;
    }


    static bool PassStatsLess(const eng::PassStats::Node& lhs, const eng::PassStats::Node& rhs, bool isGpu, uint32_t sortKey)
    {
        const eng::PassStats::History& lhsHistory = GetPassHistory(lhs, isGpu);
        const eng::PassStats::History& rhsHistory = GetPassHistory(rhs, isGpu);

        switch (sortKey) {
            case PASS_STATS_SORT_KEY_NAME: return lhs.name < rhs.name;
            case PASS_STATS_SORT_KEY_AVG:  return lhsHistory.avg < rhsHistory.avg;
            case PASS_STATS_SORT_KEY_MAX:  return lhsHistory.max < rhsHistory.max;
            default:
                CORE_ASSERT_FAIL("Invalid pass stats sort key: %u", sortKey);
                return false;
        }
    }


    static int32_t GetPassStatsSortColumn(uint32_t sortKey)
    {
        switch (sortKey) {
            case PASS_STATS_SORT_KEY_NAME: return PASS_STATS_COLUMN_NAME;
            case PASS_STATS_SORT_KEY_AVG:  return PASS_STATS_COLUMN_AVG;
            case PASS_STATS_SORT_KEY_MAX:  return PASS_STATS_COLUMN_MAX;
            default: return -1;
        }
    }


    static eng::PipelineStatID GetColumnPipelineStat(int32_t column)
    {
        switch (column) {
            case PASS_STATS_COLUMN_PRIMS:          return eng::PIPELINE_STAT_IA_PRIMITIVES;
            case PASS_STATS_COLUMN_VS_INVOCATIONS: return eng::PIPELINE_STAT_VS_INVOCATIONS;
            case PASS_STATS_COLUMN_CLIP_PRIMS:     return eng::PIPELINE_STAT_CLIPPING_PRIMITIVES;
            case PASS_STATS_COLUMN_PS_INVOCATIONS: return eng::PIPELINE_STAT_FS_INVOCATIONS;
            case PASS_STATS_COLUMN_PS_PER_PIXEL:   return eng::PIPELINE_STAT_FS_INVOCATIONS;
            case PASS_STATS_COLUMN_CS_INVOCATIONS: return eng::PIPELINE_STAT_CS_INVOCATIONS;
            default:
                CORE_ASSERT_FAIL("Column %d has no pipeline statistic", column);
                return eng::PIPELINE_STAT_COUNT;
        }
    }


    // Draws a sort direction arrow at the right side of a header cell: up for ascending, down for descending
    static void DrawSortArrow(const ImVec2& cellMin, const ImVec2& cellMax, bool isDescending)
    {
        const float halfWidth = ImGui::GetFontSize() * 0.3f;
        const float halfHeight = halfWidth * 0.6f;

        const ImVec2 center(cellMax.x - ImGui::GetStyle().CellPadding.x - halfWidth, (cellMin.y + cellMax.y) * 0.5f);

        // The up arrow is the down one rotated by 180 degrees, which keeps the clockwise winding ImGui's anti-aliasing needs
        const float dir = isDescending ? 1.f : -1.f;

        ImGui::GetWindowDrawList()->AddTriangleFilled(
            ImVec2(center.x - halfWidth * dir, center.y - halfHeight * dir),
            ImVec2(center.x + halfWidth * dir, center.y - halfHeight * dir),
            ImVec2(center.x, center.y + halfHeight * dir),
            ImGui::GetColorU32(ImGuiCol_Text));
    }


    static void DrawShareBar(float share, ImU32 color)
    {
        const float width = glm::max(ImGui::GetContentRegionAvail().x, 1.f);
        const float height = ImGui::GetTextLineHeight();
        const float barHeight = glm::max(height * 0.35f, 2.f);

        const ImVec2 pos = ImGui::GetCursorScreenPos();
        const float barY = pos.y + (height - barHeight) * 0.5f;

        ImDrawList* pDrawList = ImGui::GetWindowDrawList();
        pDrawList->AddRectFilled(ImVec2(pos.x, barY), ImVec2(pos.x + width, barY + barHeight), ImGui::GetColorU32(ImGuiCol_FrameBg));

        const float fillWidth = width * glm::clamp(share, 0.f, 1.f);

        if (fillWidth > 0.f) {
            pDrawList->AddRectFilled(ImVec2(pos.x, barY), ImVec2(pos.x + fillWidth, barY + barHeight), color);
        }

        ImGui::Dummy(ImVec2(width, height));
    }


    static void DrawSparkline(const eng::PassStats::History& history, ImU32 color)
    {
        const ImVec2 size(glm::max(ImGui::GetContentRegionAvail().x, 1.f), ImGui::GetTextLineHeight());
        const ImVec2 pos = ImGui::GetCursorScreenPos();

        ImGui::Dummy(size);

        if (history.count < 2 || !ImGui::IsItemVisible()) {
            return;
        }

        // The range is at least 5% of the highest time, so the noise of a steady pass stays flat
        float minMs = history.min;
        float maxMs = history.max;

        const float minRangeMs = glm::max(maxMs * 0.05f, 0.001f);

        if (maxMs - minMs < minRangeMs) {
            const float centerMs = (minMs + maxMs) * 0.5f;

            minMs = centerMs - minRangeMs * 0.5f;
            maxMs = centerMs + minRangeMs * 0.5f;
        }

        std::array<ImVec2, eng::PassStats::HISTORY_SIZE> points;

        const float stepX = size.x / static_cast<float>(history.count - 1);

        for (uint32_t i = 0; i < history.count; ++i) {
            const float t = (history.GetSample(i) - minMs) / (maxMs - minMs);
            points[i] = ImVec2(pos.x + stepX * static_cast<float>(i), pos.y + size.y - 1.f - t * (size.y - 2.f));
        }

        ImGui::GetWindowDrawList()->AddPolyline(points.data(), static_cast<int>(history.count), color, ImDrawFlags_None, 1.f);
    }


    static void DrawPlotDashedHLine(double y, ImU32 color)
    {
        static constexpr float DASH_LENGTH = 6.f;
        static constexpr float GAP_LENGTH = 4.f;

        const ImPlotRect limits = ImPlot::GetPlotLimits();

        const ImVec2 begin = ImPlot::PlotToPixels(limits.X.Min, y);
        const ImVec2 end = ImPlot::PlotToPixels(limits.X.Max, y);

        ImDrawList* pDrawList = ImPlot::GetPlotDrawList();

        ImPlot::PushPlotClipRect();

        for (float x = begin.x; x < end.x; x += DASH_LENGTH + GAP_LENGTH) {
            pDrawList->AddLine(ImVec2(x, begin.y), ImVec2(glm::min(x + DASH_LENGTH, end.x), begin.y), color, 1.f);
        }

        ImPlot::PopPlotClipRect();
    }


    static void DrawHistoryPlot(const PlotSeries& series, const HistoryPlotDesc& desc, PlotFitState& fit, float height)
    {
        static constexpr double X_MAX = static_cast<double>(eng::PassStats::HISTORY_SIZE - 1);
        static constexpr double FIT_PADDING = 0.1; // part of the fitted range added below and above it

        const eng::PassStats::History& history = *series.pHistory;

        // The fitted range only grows, so the plot isn't rescaled every frame
        if (fit.isAutoFit && history.count > 0) {
            if (fit.hasRange) {
                fit.minValue = glm::min(fit.minValue, history.min);
                fit.maxValue = glm::max(fit.maxValue, history.max);
            } else {
                fit.minValue = history.min;
                fit.maxValue = history.max;
                fit.hasRange = true;
            }
        }

        if (!ImPlot::BeginPlot("##History", ImVec2(-1.f, height), ImPlotFlags_NoMenus | ImPlotFlags_NoMouseText)) {
            return;
        }

        char oldestTickLabel[32] = {};
        snprintf(oldestTickLabel, sizeof(oldestTickLabel), "-%g %s",
            static_cast<double>(eng::PassStats::HISTORY_SIZE) * static_cast<double>(desc.sampleAge), desc.pAgeUnit);

        const double xTicks[] = { 0.0, X_MAX };
        const char* const xTickLabels[] = { oldestTickLabel, "now" };

        ImPlot::SetupAxis(ImAxis_X1, desc.pXAxisLabel);
        ImPlot::SetupAxisTicks(ImAxis_X1, xTicks, static_cast<int>(_countof(xTicks)), xTickLabels);
        ImPlot::SetupAxisLimitsConstraints(ImAxis_X1, 0.0, X_MAX);

        ImPlot::SetupAxis(ImAxis_Y1, nullptr);
        ImPlot::SetupAxisFormat(ImAxis_Y1, desc.pYAxisFormat);
        ImPlot::SetupAxisLimitsConstraints(ImAxis_Y1, 0.0, desc.maxValue);

        ImPlot::SetupLegend(ImPlotLocation_NorthWest, ImPlotLegendFlags_NoButtons);

        if (fit.isAutoFit && fit.hasRange) {
            const double fitMin = static_cast<double>(fit.minValue);
            const double fitMax = static_cast<double>(fit.maxValue);
            const double padding = glm::max((fitMax - fitMin) * FIT_PADDING, desc.minFitPadding);

            ImPlot::SetupAxisLimits(ImAxis_X1, 0.0, X_MAX, ImPlotCond_Always);
            ImPlot::SetupAxisLimits(ImAxis_Y1, glm::max(fitMin - padding, 0.0), fitMax + padding, ImPlotCond_Always);
        } else {
            ImPlot::SetupAxisLimits(ImAxis_X1, 0.0, X_MAX, ImPlotCond_Once);
        }

        // The newest sample is at X_MAX
        const double xStart = static_cast<double>(eng::PassStats::HISTORY_SIZE - history.count);
        const int32_t offset = history.count == eng::PassStats::HISTORY_SIZE ? static_cast<int32_t>(history.head) : 0;

        ImPlotSpec fillSpec;
        fillSpec.FillColor = series.color;
        fillSpec.FillAlpha = 0.15f;
        fillSpec.Offset = offset;
        fillSpec.Flags = ImPlotItemFlags_NoLegend;
        ImPlot::PlotShaded("##Fill", history.samples.data(), static_cast<int>(history.count), 0.0, 1.0, xStart, fillSpec);

        ImPlotSpec lineSpec;
        lineSpec.LineColor = series.color;
        lineSpec.Offset = offset;
        ImPlot::PlotLine(series.pName, history.samples.data(), static_cast<int>(history.count), 1.0, xStart, lineSpec);

        const ImU32 seriesColor = ImGui::ColorConvertFloat4ToU32(series.color);

        if (history.count > 0) {
            DrawPlotDashedHLine(static_cast<double>(history.avg), seriesColor);
        }

        const bool isPlotHovered = ImPlot::IsPlotHovered();

        if (isPlotHovered && history.count > 0) {
            const int64_t sampleIdx = std::llround(ImPlot::GetPlotMousePos().x - xStart);

            if (sampleIdx >= 0 && sampleIdx < static_cast<int64_t>(history.count)) {
                const float sampleValue = history.GetSample(static_cast<uint32_t>(sampleIdx));
                const double sampleAge = static_cast<double>(history.count - 1 - sampleIdx) * static_cast<double>(desc.sampleAge);

                ImPlot::PushPlotClipRect();
                ImPlot::GetPlotDrawList()->AddCircleFilled(ImPlot::PlotToPixels(xStart + static_cast<double>(sampleIdx), sampleValue), 3.f, seriesColor);
                ImPlot::PopPlotClipRect();

                std::array<char, 32> valueText = {};
                snprintf(valueText.data(), valueText.size(), desc.pValueFormat, sampleValue);

                ImGui::SetTooltip("%g %s ago: %s", sampleAge, desc.pAgeUnit, valueText.data());
            }
        }

        if (isPlotHovered || ImPlot::IsAxisHovered(ImAxis_X1) || ImPlot::IsAxisHovered(ImAxis_Y1)) {
            const bool isZooming = ImGui::GetIO().MouseWheel != 0.f;
            const bool isDragging = ImGui::IsMouseDragging(ImGuiMouseButton_Left) || ImGui::IsMouseDragging(ImGuiMouseButton_Right);

            if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
                fit.Reset();
            } else if (isZooming || isDragging) {
                fit.isAutoFit = false;
            }
        }

        ImPlot::EndPlot();
    }


    static void DrawPlottedSeriesSummary(const PlotSeries& series, bool isFrame, bool isGpu, float frameMs)
    {
        const eng::PassStats::History& history = *series.pHistory;

        ImGui::TextColored(series.color, "%s", series.pName);

        ImGui::PushFont(nullptr, ImGui::GetStyle().FontSizeBase * 2.f);
        ImGui::Text("%.2f ms", history.avg);
        ImGui::PopFont();

        ImGui::TextDisabled("min");
        ImGui::SameLine();
        ImGui::Text("%.2f", history.min);

        ImGui::TextDisabled("max");
        ImGui::SameLine();
        ImGui::Text("%.2f", history.max);

        if (!isFrame) {
            ImGui::TextDisabled("frame");
            ImGui::SameLine();
            ImGui::Text("%.1f%%", GetFrameShare(history.avg, frameMs) * 100.f);
        } else if (!isGpu) {
            ImGui::TextDisabled("fps");
            ImGui::SameLine();
            ImGui::Text("%.1f", history.avg > 0.f ? 1000.f / history.avg : 0.f);
        }
    }


    // The frame's passes as one bar. Hovering a pass shows its timing, clicking plots it.
    static void DrawFrameShareBar(const eng::PassStats& stats, bool isGpu, float frameMs, PassStatsTabState& state)
    {
        const float width = glm::max(ImGui::GetContentRegionAvail().x, 1.f);
        const float height = ImGui::GetFontSize() * 0.9f;
        const ImVec2 pos = ImGui::GetCursorScreenPos();

        const bool isPressed = ImGui::InvisibleButton("##FrameShare", ImVec2(width, height));
        const bool isHovered = ImGui::IsItemHovered();

        ImDrawList* pDrawList = ImGui::GetWindowDrawList();
        pDrawList->AddRectFilled(pos, ImVec2(pos.x + width, pos.y + height), ImGui::GetColorU32(ImGuiCol_FrameBg));

        if (frameMs <= 0.f) {
            return;
        }

        const float mouseX = ImGui::GetIO().MousePos.x;
        const float maxX = pos.x + width;

        uint64_t hoveredKey = 0;
        float x = pos.x;

        for (uint64_t key : GetFrameLevelKeys(stats)) {
            const eng::PassStats::Node* pNode = stats.FindNode(key);
            CORE_ASSERT(pNode != nullptr);

            const float segmentWidth = width * GetFrameShare(GetPassHistory(*pNode, isGpu).avg, frameMs);

            if (segmentWidth <= 0.f || x >= maxX) {
                continue;
            }

            const float segmentEndX = glm::min(x + segmentWidth, maxX);
            // A 1 pixel gap keeps neighbouring passes apart
            const float fillEndX = segmentEndX - x > 3.f ? segmentEndX - 1.f : segmentEndX;

            const ImVec2 segmentMin(x, pos.y);
            const ImVec2 segmentMax(fillEndX, pos.y + height);

            pDrawList->AddRectFilled(segmentMin, segmentMax, MarkerColorToU32(pNode->color));

            const bool isSegmentHovered = isHovered && mouseX >= x && mouseX < segmentEndX;

            if (isSegmentHovered) {
                hoveredKey = key;
            }

            if (isSegmentHovered || key == state.selectedKey) {
                pDrawList->AddRect(segmentMin, segmentMax, ImGui::GetColorU32(ImGuiCol_Text));
            }

            x = segmentEndX;
        }

        if (hoveredKey == 0) {
            return;
        }

        const eng::PassStats::Node* pHoveredNode = stats.FindNode(hoveredKey);
        const float hoveredMs = GetPassHistory(*pHoveredNode, isGpu).avg;

        ImGui::SetTooltip("%s\n%.2f ms | %.1f%% of frame\nClick to plot it", pHoveredNode->name.c_str(), hoveredMs,
            GetFrameShare(hoveredMs, frameMs) * 100.f);

        if (isPressed) {
            state.Select(hoveredKey);
        }
    }


    static void DrawFrameTotals(const eng::PipelineStats& stats, double renderPixelCount)
    {
        const ImGuiStyle& style = ImGui::GetStyle();
        const float rightX = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
        const float valueSpacing = style.ItemSpacing.x * 2.f;

        ImGui::TextDisabled("FRAME TOTALS");

        // Wraps to the next line if the value doesn't fit
        const auto DrawValue = [&](const char* pLabel, const char* pValue) {
            const float width = ImGui::CalcTextSize(pLabel).x + style.ItemInnerSpacing.x + ImGui::CalcTextSize(pValue).x;

            if (ImGui::GetItemRectMax().x + valueSpacing + width <= rightX) {
                ImGui::SameLine(0.f, valueSpacing);
            }

            ImGui::TextDisabled("%s", pLabel);
            ImGui::SameLine(0.f, style.ItemInnerSpacing.x);
            ImGui::TextUnformatted(pValue);
        };

        const auto FormatTotal = [](uint64_t count) {
            std::array<char, 16> text = FormatCount(count);

            if (count == 0) {
                snprintf(text.data(), text.size(), "-");
            }

            return text;
        };

        const uint64_t fsInvocations = stats[eng::PIPELINE_STAT_FS_INVOCATIONS];

        std::array<char, 16> psPerPixel = {};
        snprintf(psPerPixel.data(), psPerPixel.size(), "%.2f", renderPixelCount > 0.0 ? static_cast<double>(fsInvocations) / renderPixelCount : 0.0);

        DrawValue("prims",      FormatTotal(stats[eng::PIPELINE_STAT_IA_PRIMITIVES]).data());
        DrawValue("clip prims", FormatTotal(stats[eng::PIPELINE_STAT_CLIPPING_PRIMITIVES]).data());
        DrawValue("vs inv",     FormatTotal(stats[eng::PIPELINE_STAT_VS_INVOCATIONS]).data());
        DrawValue("ps inv",     FormatTotal(fsInvocations).data());
        DrawValue("ps/px",      fsInvocations != 0 ? psPerPixel.data() : "-");
        DrawValue("cs inv",     FormatTotal(stats[eng::PIPELINE_STAT_CS_INVOCATIONS]).data());
    }


    // The list title, the sort key buttons and the name filter
    static void DrawListControls(const char* pTitle, std::span<const SortKeyDesc> sortKeys, SortSpec& sortSpec, ImGuiTextFilter& filter,
        const char* pFilterHint, const char* pFilterTooltip)
    {
        const ImGuiStyle& style = ImGui::GetStyle();
        const float groupSpacing = style.ItemSpacing.x * 3.f;

        ImGui::AlignTextToFramePadding();
        ImGui::TextDisabled("%s", pTitle);

        ImGui::SameLine(0.f, groupSpacing);
        ImGui::TextDisabled("Sort");

        for (uint32_t key = 0; key < static_cast<uint32_t>(sortKeys.size()); ++key) {
            const SortKeyDesc& keyDesc = sortKeys[key];

            ImGui::SameLine();

            if (DrawToggleButton(keyDesc.pName, key == sortSpec.key) && key != sortSpec.key) {
                sortSpec.key = key;
                sortSpec.isDescending = keyDesc.isDescendingByDefault;
            }

            if (keyDesc.hasColumn) {
                ImGui::SetItemTooltip("Click the sorted column's header to flip the sort direction");
            }
        }

        // The filter goes to the next line if it doesn't fit
        const float clearButtonWidth = ImGui::CalcTextSize("Clear").x + style.FramePadding.x * 2.f;
        const float minFilterWidth = ImGui::GetFontSize() * 10.f;
        const float maxFilterWidth = ImGui::GetFontSize() * 20.f;

        ImGui::SameLine(0.f, groupSpacing);

        if (ImGui::GetContentRegionAvail().x < minFilterWidth + style.ItemSpacing.x + clearButtonWidth) {
            ImGui::NewLine();
        }

        const float filterWidth = ImGui::GetContentRegionAvail().x - style.ItemSpacing.x - clearButtonWidth;
        ImGui::SetNextItemWidth(glm::clamp(filterWidth, minFilterWidth, maxFilterWidth));

        if (ImGui::InputTextWithHint("##Filter", pFilterHint, filter.InputBuf, IM_ARRAYSIZE(filter.InputBuf))) {
            filter.Build();
        }

        ImGui::SetItemTooltip("%s", pFilterTooltip);

        ImGui::SameLine();
        ImGui::BeginDisabled(!filter.IsActive());

        if (ImGui::Button("Clear")) {
            filter.Clear();
        }

        ImGui::EndDisabled();
    }


    static void SetupStatsTableColumns(std::span<const StatsColumnDesc> columns)
    {
        const float fontSize = ImGui::GetFontSize();

        for (const StatsColumnDesc& desc : columns) {
            if (desc.flags & ImGuiTableColumnFlags_WidthStretch) {
                ImGui::TableSetupColumn(desc.pName, desc.flags);
                continue;
            }

            float width = glm::max(ImGui::CalcTextSize(desc.pName).x, desc.minWidthInFontSizes * fontSize);

            if (desc.pWidthSample != nullptr) {
                width = glm::max(width, ImGui::CalcTextSize(desc.pWidthSample).x);
            }

            // Room for the sort arrow
            if (desc.isSortable) {
                width += fontSize;
            }

            ImGui::TableSetupColumn(desc.pName, desc.flags, width);
        }
    }


    // Replaces ImGui::TableHeadersRow(): the sort key is chosen with the buttons, the sorted column's header flips its direction.
    // sortColumn is -1 if no column is sorted.
    static void DrawStatsHeaderRow(std::span<const StatsColumnDesc> columns, int32_t sortColumn, bool& isDescending)
    {
        ImGui::TableNextRow(ImGuiTableRowFlags_Headers);

        for (int32_t column = 0; column < static_cast<int32_t>(columns.size()); ++column) {
            if (!ImGui::TableSetColumnIndex(column)) {
                continue;
            }

            ImGui::PushID(column);
            ImGui::TableHeader(ImGui::TableGetColumnName(column));

            if (column == sortColumn) {
                if (ImGui::IsItemClicked()) {
                    isDescending = !isDescending;
                }

                ImGui::SetItemTooltip("%s\nClick to flip the sort direction", columns[column].pTooltip);

                DrawSortArrow(ImGui::GetItemRectMin(), ImGui::GetItemRectMax(), isDescending);
            } else {
                ImGui::SetItemTooltip("%s", columns[column].pTooltip);
            }

            ImGui::PopID();
        }
    }


    static void DrawPassPipelineStatsCells(const eng::PassStats::Node& node, double renderPixelCount)
    {
        for (int32_t column = PASS_STATS_COLUMN_FIRST_PIPELINE_STAT; column < PASS_STATS_COLUMN_COUNT; ++column) {
            if (!ImGui::TableNextColumn()) {
                continue;
            }

            if (!node.isPipelineStatsValid) {
                ImGui::TextDisabled("n/a");
                ImGui::SetItemTooltip("A boundary of the pass is inside a render pass, where pipeline statistics queries can't be split.\n"
                    "Its statistics are counted in its parent's.");
                continue;
            }

            const uint64_t count = node.pipelineStats[GetColumnPipelineStat(column)];

            if (column == PASS_STATS_COLUMN_PS_PER_PIXEL) {
                DrawPerPixelText(count, renderPixelCount);
            } else {
                DrawCountText(count);
            }
        }
    }


    static void DrawPassStatsRows(const PassRowsContext& ctx, std::span<const uint64_t> keys, uint32_t depth)
    {
        struct Row
        {
            uint64_t key;
            const eng::PassStats::Node* pNode;
        };

        PassStatsTabState& state = *ctx.pState;
        const SortSpec& sortSpec = state.sortSpec;

        std::vector<Row> rows;
        rows.reserve(keys.size());

        for (uint64_t key : keys) {
            if (ctx.pFilterResult != nullptr && !ctx.pFilterResult->visibleKeys.contains(key)) {
                continue;
            }

            const eng::PassStats::Node* pNode = ctx.pStats->FindNode(key);
            CORE_ASSERT(pNode != nullptr);

            rows.push_back(Row{ key, pNode });
        }

        if (sortSpec.key != PASS_STATS_SORT_KEY_EXECUTION_ORDER) {
            std::stable_sort(rows.begin(), rows.end(), [&](const Row& lhs, const Row& rhs) {
                return sortSpec.isDescending
                    ? PassStatsLess(*rhs.pNode, *lhs.pNode, ctx.isGpu, sortSpec.key)
                    : PassStatsLess(*lhs.pNode, *rhs.pNode, ctx.isGpu, sortSpec.key);
            });
        }

        for (const Row& row : rows) {
            const uint64_t key = row.key;
            const eng::PassStats::Node& node = *row.pNode;
            const eng::PassStats::History& history = GetPassHistory(node, ctx.isGpu);

            const ImU32 color = MarkerColorToU32(node.color);
            const float share = GetFrameShare(history.avg, ctx.frameMs);

            const bool isLeaf = node.children.empty();
            // Root passes wrap the frame: they would always be hot
            const bool isHot = depth > 0 && share >= PERF_HOT_PASS_SHARE;

            ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_SpanAllColumns | ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_OpenOnDoubleClick;
            flags |= depth == 0 ? ImGuiTreeNodeFlags_DefaultOpen : ImGuiTreeNodeFlags_None;
            flags |= isLeaf ? (ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen) : ImGuiTreeNodeFlags_None;
            flags |= key == state.selectedKey ? ImGuiTreeNodeFlags_Selected : ImGuiTreeNodeFlags_None;

            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex(PASS_STATS_COLUMN_NAME);

            if (ctx.pFilterResult != nullptr && ctx.pFilterResult->openKeys.contains(key)) {
                ImGui::SetNextItemOpen(true);
            }

            // The label is drawn after the node to put the pass marker before it
            const bool isOpen = ImGui::TreeNodeEx(reinterpret_cast<void*>(static_cast<uintptr_t>(key)), flags, "%s", "");

            if (ImGui::IsItemClicked() && !ImGui::IsItemToggledOpen()) {
                state.Select(key);
            }

            ImGui::SameLine(0.f, 0.f);
            DrawMarkedText(node.name.c_str(), color, !isLeaf);

            if (!isLeaf) {
                ImGui::SameLine();
                ImGui::TextDisabled("%zu", node.children.size());
            }

            if (ImGui::TableNextColumn()) {
                DrawShareBar(share, color);
            }

            if (ImGui::TableNextColumn()) {
                if (isHot) {
                    ImGui::TextColored(PERF_HOT_PASS_COLOR, "%.2f", history.avg);
                } else {
                    ImGui::Text("%.2f", history.avg);
                }
            }

            if (ImGui::TableNextColumn()) {
                ImGui::Text("%.2f", history.max);
            }

            if (ImGui::TableNextColumn()) {
                ImGui::Text("%.1f%%", share * 100.f);
            }

            if (ImGui::TableNextColumn()) {
                DrawSparkline(history, color);
            }

            if (ctx.hasPipelineStats) {
                DrawPassPipelineStatsCells(node, ctx.renderPixelCount);
            }

            if (isOpen && !isLeaf) {
                DrawPassStatsRows(ctx, node.children, depth + 1);
                ImGui::TreePop();
            }
        }
    }


    static void DrawPassStatsTable(const PassRowsContext& ctx)
    {
        static constexpr float TABLE_ROW_COUNT = 18.f;
        // No horizontal scrolling: columns shrink to stay visible when the window is narrow
        static constexpr ImGuiTableFlags TABLE_FLAGS = ImGuiTableFlags_Resizable | ImGuiTableFlags_Hideable | ImGuiTableFlags_RowBg |
            ImGuiTableFlags_BordersV | ImGuiTableFlags_BordersOuterH | ImGuiTableFlags_ScrollY;

        const int32_t columnCount = ctx.hasPipelineStats ? PASS_STATS_COLUMN_COUNT : PASS_STATS_COLUMN_FIRST_PIPELINE_STAT;
        const ImVec2 tableSize(0.f, ImGui::GetTextLineHeightWithSpacing() * TABLE_ROW_COUNT);

        if (!ImGui::BeginTable(ctx.isGpu ? "##GpuPasses" : "##CpuPasses", columnCount, TABLE_FLAGS, tableSize)) {
            return;
        }

        const std::span<const StatsColumnDesc> columns = std::span<const StatsColumnDesc>(PASS_STATS_COLUMNS).first(static_cast<size_t>(columnCount));

        SetupStatsTableColumns(columns);
        ImGui::TableSetupScrollFreeze(0, 1);

        SortSpec& sortSpec = ctx.pState->sortSpec;
        DrawStatsHeaderRow(columns, GetPassStatsSortColumn(sortSpec.key), sortSpec.isDescending);
        DrawPassStatsRows(ctx, ctx.pStats->GetRootKeys(), 0);

        ImGui::EndTable();
    }


    static void DrawPassStats(bool isGpu, PassStatsTabState& state)
    {
        static constexpr float PLOT_LINE_COUNT = 7.f;

        const eng::PassStats& stats = TM_PROFILER.GetPassStats();

        const eng::PassStats::History& frameHistory = isGpu ? stats.GetGpuFrameTimeHistory() : stats.GetCpuFrameTimeHistory();
        const float frameMs = frameHistory.avg;

        // Pipeline statistics are GPU work counts of the passes, so both tabs show them
        const bool hasPipelineStats = TM_PROFILER.IsPipelineStatsSupported();
        const double renderPixelCount = static_cast<double>(s_pWnd->GetWidth()) * static_cast<double>(s_pWnd->GetHeight());

        const eng::PassStats::Node* pSelectedNode = state.selectedKey != 0 ? stats.FindNode(state.selectedKey) : nullptr;

        if (pSelectedNode == nullptr) {
            state.selectedKey = 0;
        }

        PlotSeries series = {};

        if (pSelectedNode != nullptr) {
            series.pName = pSelectedNode->name.c_str();
            series.pHistory = &GetPassHistory(*pSelectedNode, isGpu);
            series.color = MarkerColorToImGui(pSelectedNode->color);
        } else {
            series.pName = isGpu ? "GPU frame" : "CPU frame";
            series.pHistory = &frameHistory;
            series.color = isGpu ? PERF_GPU_FRAME_COLOR : PERF_CPU_FRAME_COLOR;
        }

        if (ImGui::BeginTable("##Summary", 2, ImGuiTableFlags_SizingFixedFit)) {
            ImGui::TableSetupColumn("##Numbers", ImGuiTableColumnFlags_WidthFixed, ImGui::GetFontSize() * 10.f);
            ImGui::TableSetupColumn("##Plot", ImGuiTableColumnFlags_WidthStretch);

            ImGui::TableNextRow();

            ImGui::TableNextColumn();
            DrawPlottedSeriesSummary(series, pSelectedNode == nullptr, isGpu, frameMs);

            ImGui::TableNextColumn();
            DrawHistoryPlot(series, PASS_HISTORY_PLOT_DESC, state.plotFit, ImGui::GetTextLineHeightWithSpacing() * PLOT_LINE_COUNT);

            ImGui::EndTable();
        }

        DrawFrameShareBar(stats, isGpu, frameMs, state);

        if (hasPipelineStats && stats.IsFramePipelineStatsValid()) {
            DrawFrameTotals(stats.GetFramePipelineStats(), renderPixelCount);
        }

        ImGui::Spacing();

        DrawListControls("PASSES", PASS_STATS_SORT_KEYS, state.sortSpec, state.filter, "Filter passes...",
            "Comma separated names, '-' excludes: \"csm,-depth\"");

        PassFilterResult filterResult;

        if (state.filter.IsActive()) {
            for (uint64_t key : stats.GetRootKeys()) {
                CollectFilteredPasses(stats, key, state.filter, false, filterResult);
            }
        }

        PassRowsContext ctx = {};
        ctx.pStats = &stats;
        ctx.pState = &state;
        ctx.pFilterResult = state.filter.IsActive() ? &filterResult : nullptr;
        ctx.renderPixelCount = renderPixelCount;
        ctx.frameMs = frameMs;
        ctx.isGpu = isGpu;
        ctx.hasPipelineStats = hasPipelineStats;

        DrawPassStatsTable(ctx);
    }


    enum GpuResourceKind : uint32_t
    {
        GPU_RESOURCE_KIND_TEXTURE,
        GPU_RESOURCE_KIND_BUFFER,

        GPU_RESOURCE_KIND_COUNT,
    };

    enum GpuResourceColumn : int32_t
    {
        GPU_RESOURCE_COLUMN_NAME,
        GPU_RESOURCE_COLUMN_SHARE,
        GPU_RESOURCE_COLUMN_SIZE,
        GPU_RESOURCE_COLUMN_PERCENT,
        GPU_RESOURCE_COLUMN_MEMORY,
        GPU_RESOURCE_COLUMN_DETAILS,

        GPU_RESOURCE_COLUMN_COUNT,
    };

    enum GpuResourceSortKey : uint32_t
    {
        GPU_RESOURCE_SORT_KEY_SIZE,
        GPU_RESOURCE_SORT_KEY_NAME,

        GPU_RESOURCE_SORT_KEY_COUNT,
    };

    enum MemoryHeapColumn : int32_t
    {
        MEMORY_HEAP_COLUMN_NAME,
        MEMORY_HEAP_COLUMN_USAGE_BAR,
        MEMORY_HEAP_COLUMN_USAGE,
        MEMORY_HEAP_COLUMN_BUDGET,
        MEMORY_HEAP_COLUMN_PERCENT,
        MEMORY_HEAP_COLUMN_BLOCKS,
        MEMORY_HEAP_COLUMN_ALLOCATIONS,
        MEMORY_HEAP_COLUMN_ALLOCATED,
        MEMORY_HEAP_COLUMN_FREE_IN_BLOCKS,
        MEMORY_HEAP_COLUMN_OUTSIDE_ALLOCATOR,

        MEMORY_HEAP_COLUMN_COUNT,
    };


    static constexpr StatsColumnDesc GPU_RESOURCE_COLUMNS[] = {
        { "Resource", "Right-click a header to show or hide columns",             nullptr,           0.f, ImGuiTableColumnFlags_WidthStretch | ImGuiTableColumnFlags_NoHide, true },
        { "Share",    "Size relative to all the listed resources",                nullptr,           5.f, ImGuiTableColumnFlags_WidthFixed,   false },
        { "Size",     "Allocated memory",                                         "000.0 MB",        0.f, ImGuiTableColumnFlags_WidthFixed,   true },
        { "%",        "Size relative to all the listed resources",                "100.0%",          0.f, ImGuiTableColumnFlags_WidthFixed,   false },
        { "Memory",   "Memory type of the allocation",                            "System (cached)", 0.f, ImGuiTableColumnFlags_WidthFixed,   false },
        { "Details",  "Texture extent, format, mips and layers or buffer usage",  nullptr,           0.f, ImGuiTableColumnFlags_WidthStretch, false },
    };
    static_assert(_countof(GPU_RESOURCE_COLUMNS) == GPU_RESOURCE_COLUMN_COUNT);


    static constexpr StatsColumnDesc MEMORY_HEAP_COLUMNS[] = {
        { "Heap",              "Memory heap of the device, hover it for its size",                         "Heap 0: System", 0.f, ImGuiTableColumnFlags_WidthFixed, false },
        { "Usage",             "Used memory relative to the budget",                                       nullptr,          0.f, ImGuiTableColumnFlags_WidthStretch, false },
        { "Used",              "Memory the process uses in the heap",                                      "000.0 MB",       0.f, ImGuiTableColumnFlags_WidthFixed, false },
        { "Budget",            "Memory the process can use in the heap without hurting performance or stability", "000.00 GB", 0.f, ImGuiTableColumnFlags_WidthFixed, false },
        { "%",                 "Used memory relative to the budget",                                       "100.0%",         0.f, ImGuiTableColumnFlags_WidthFixed, false },
        { "Blocks",            "Device memory blocks of the allocator, dedicated allocations included",    "0000",           0.f, ImGuiTableColumnFlags_WidthFixed, false },
        { "Allocations",       "Allocations made by the allocator",                                        "0000",           0.f, ImGuiTableColumnFlags_WidthFixed, false },
        { "Allocated",         "Memory of the allocator's allocations",                                    "000.0 MB",       0.f, ImGuiTableColumnFlags_WidthFixed, false },
        { "Free in blocks",    "Memory of the allocator's blocks not taken by allocations",                "000.0 MB",       0.f, ImGuiTableColumnFlags_WidthFixed, false },
        { "Outside allocator", "Used memory not allocated by the allocator: swapchain images, ImGui and Tracy resources, driver internals",
                               "000.0 MB", 0.f, ImGuiTableColumnFlags_WidthFixed, false },
    };
    static_assert(_countof(MEMORY_HEAP_COLUMNS) == MEMORY_HEAP_COLUMN_COUNT);


    static constexpr SortKeyDesc GPU_RESOURCE_SORT_KEYS[] = {
        { "By size", true, true },
        { "Name",    false, true },
    };
    static_assert(_countof(GPU_RESOURCE_SORT_KEYS) == GPU_RESOURCE_SORT_KEY_COUNT);


    static constexpr const char* GPU_RESOURCE_KIND_NAMES[] = {
        "Textures",
        "Buffers",
    };
    static_assert(_countof(GPU_RESOURCE_KIND_NAMES) == GPU_RESOURCE_KIND_COUNT);


    static constexpr ImVec4 MEMORY_VRAM_USAGE_COLOR(0.75f, 0.55f, 1.f, 1.f);
    static constexpr ImVec4 MEMORY_TEXTURES_COLOR(0.95f, 0.6f, 0.3f, 1.f);
    static constexpr ImVec4 MEMORY_BUFFERS_COLOR(0.4f, 0.7f, 1.f, 1.f);
    static constexpr ImVec4 MEMORY_OTHER_ALLOCATIONS_COLOR(0.45f, 0.8f, 0.75f, 1.f);
    static constexpr ImVec4 MEMORY_FREE_IN_BLOCKS_COLOR(0.5f, 0.5f, 0.55f, 1.f);
    static constexpr ImVec4 MEMORY_OUTSIDE_ALLOCATOR_COLOR(0.85f, 0.4f, 0.6f, 1.f);
    static constexpr ImVec4 MEMORY_LOW_USAGE_COLOR(0.35f, 0.8f, 0.45f, 1.f);
    static constexpr ImVec4 MEMORY_HIGH_USAGE_COLOR(0.95f, 0.3f, 0.3f, 1.f);

    static constexpr ImVec4 GPU_RESOURCE_KIND_COLORS[] = {
        MEMORY_TEXTURES_COLOR,
        MEMORY_BUFFERS_COLOR,
    };
    static_assert(_countof(GPU_RESOURCE_KIND_COLORS) == GPU_RESOURCE_KIND_COUNT);

    // The VRAM usage is sampled at this period rather than every frame, so its plot covers a longer time
    static constexpr float MEMORY_SAMPLE_PERIOD_SEC = 0.25f;

    static constexpr HistoryPlotDesc MEMORY_HISTORY_PLOT_DESC = {
        "dashed = avg | double-click to re-fit", "%.0f", "%.1f MB", "s", MEMORY_SAMPLE_PERIOD_SEC, 1024.0 * 1024.0, 16.0 };

    static constexpr double BYTES_PER_KB = 1024.0;
    static constexpr double BYTES_PER_MB = 1024.0 * BYTES_PER_KB;
    static constexpr double BYTES_PER_GB = 1024.0 * BYTES_PER_MB;


    struct GpuResourceRow
    {
        std::string name;

        VkDeviceSize size;
        uint32_t memoryTypeIndex;

        // Textures only
        VkExtent3D extent;
        VkFormat format;
        uint32_t mipCount;
        uint32_t layerCount;

        // Buffers only
        bool isConstantBuffer;
        bool isStorageBuffer;
        bool isIndexBuffer;
        bool isDescriptorBuffer;
        bool isPersistentlyMapped;
    };


    struct MemoryTabState
    {
        ImGuiTextFilter filter;

        SortSpec sortSpec = { GPU_RESOURCE_SORT_KEY_SIZE, true };
        PlotFitState plotFit;

        // Rebuilt every frame the tab is drawn. Kept between frames to reuse their memory.
        std::array<std::vector<GpuResourceRow>, GPU_RESOURCE_KIND_COUNT> resources;
        std::array<std::vector<uint32_t>, GPU_RESOURCE_KIND_COUNT> visibleResourceIndices;
        std::array<VkDeviceSize, GPU_RESOURCE_KIND_COUNT> resourceBytes = {};
    };


    // Sampled all the time, so the history is there when the tab is opened
    struct MemoryHistory
    {
        eng::PassStats::History vramUsageMb;
        std::chrono::steady_clock::time_point lastSampleTime = {};
        float peakVramUsageMb = 0.f;
    };

    static MemoryHistory s_memoryHistory;


    struct MemoryBarSegment
    {
        const char* pName;
        VkDeviceSize bytes;
        ImVec4 color;
    };


    static float GetRatio(VkDeviceSize value, VkDeviceSize total)
    {
        return total > 0 ? static_cast<float>(static_cast<double>(value) / static_cast<double>(total)) : 0.f;
    }


    static VkDeviceSize GetPositiveDiff(VkDeviceSize lhs, VkDeviceSize rhs)
    {
        return lhs > rhs ? lhs - rhs : 0;
    }


    // 1234567 -> "1.2 MB"
    static std::array<char, 16> FormatBytes(VkDeviceSize bytes)
    {
        std::array<char, 16> text = {};
        const double value = static_cast<double>(bytes);

        if (value >= BYTES_PER_GB) {
            snprintf(text.data(), text.size(), "%.2f GB", value / BYTES_PER_GB);
        } else if (value >= BYTES_PER_MB) {
            snprintf(text.data(), text.size(), "%.1f MB", value / BYTES_PER_MB);
        } else if (value >= BYTES_PER_KB) {
            snprintf(text.data(), text.size(), "%.1f KB", value / BYTES_PER_KB);
        } else {
            snprintf(text.data(), text.size(), "%llu B", static_cast<unsigned long long>(bytes));
        }

        return text;
    }


    // Zero sizes are shown as a dimmed dash
    static void DrawBytesText(VkDeviceSize bytes)
    {
        if (bytes == 0) {
            ImGui::TextDisabled("-");
        } else {
            ImGui::TextUnformatted(FormatBytes(bytes).data());
        }
    }


    // The largest device local heap
    static uint32_t GetVramHeapIndex(const VkPhysicalDeviceMemoryProperties& memProps)
    {
        uint32_t vramHeapIdx = 0;
        VkDeviceSize vramHeapSize = 0;

        for (uint32_t i = 0; i < memProps.memoryHeapCount; ++i) {
            const VkMemoryHeap& heap = memProps.memoryHeaps[i];

            if ((heap.flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) != 0 && heap.size > vramHeapSize) {
                vramHeapIdx = i;
                vramHeapSize = heap.size;
            }
        }

        return vramHeapIdx;
    }


    static const char* GetMemoryHeapName(VkMemoryHeapFlags flags)
    {
        return (flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) != 0 ? "VRAM" : "System";
    }


    static const char* GetMemoryTypeName(VkMemoryPropertyFlags flags)
    {
        const bool isDeviceLocal = (flags & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT) != 0;
        const bool isHostVisible = (flags & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT) != 0;

        if (isDeviceLocal) {
            return isHostVisible ? "VRAM (mappable)" : "VRAM";
        }

        if (isHostVisible) {
            return (flags & VK_MEMORY_PROPERTY_HOST_CACHED_BIT) != 0 ? "System (cached)" : "System";
        }

        return "Other";
    }


    static ImU32 GetBudgetUsageColor(float usage)
    {
        if (usage < 0.75f) {
            return ImGui::ColorConvertFloat4ToU32(MEMORY_LOW_USAGE_COLOR);
        }

        return ImGui::ColorConvertFloat4ToU32(usage < 0.9f ? PERF_HOT_PASS_COLOR : MEMORY_HIGH_USAGE_COLOR);
    }


    static void UpdateMemoryHistory()
    {
        using Clock = std::chrono::steady_clock;

        const Clock::time_point now = Clock::now();
        const float secondsSinceSample = std::chrono::duration<float>(now - s_memoryHistory.lastSampleTime).count();

        if (s_memoryHistory.vramUsageMb.count > 0 && secondsSinceSample < MEMORY_SAMPLE_PERIOD_SEC) {
            return;
        }

        s_memoryHistory.lastSampleTime = now;

        const VmaAllocator allocator = vkn::Allocator::Inst().Get();

        // Makes the allocator refetch the heap budgets from VK_EXT_memory_budget
        vmaSetCurrentFrameIndex(allocator, static_cast<uint32_t>(s_frameNumber));

        std::array<VmaBudget, VK_MAX_MEMORY_HEAPS> budgets = {};
        vmaGetHeapBudgets(allocator, budgets.data());

        const VkDeviceSize vramUsage = budgets[GetVramHeapIndex(s_vkPhysDevice.GetMemoryProperties())].usage;
        const float vramUsageMb = static_cast<float>(static_cast<double>(vramUsage) / BYTES_PER_MB);

        s_memoryHistory.vramUsageMb.Push(vramUsageMb);
        s_memoryHistory.peakVramUsageMb = glm::max(s_memoryHistory.peakVramUsageMb, vramUsageMb);
    }


    static void CollectGpuResources(MemoryTabState& state)
    {
        for (std::vector<GpuResourceRow>& rows : state.resources) {
            rows.clear();
        }

        // The allocator knows each allocation's owner only as a tagged pointer: resource details come from the owner itself
        vkn::Allocator::Inst().ForEachTrackedMemory([&state](VmaAllocation allocation, const vkn::MemoryOwner& owner) {
            switch (owner.type) {
                case vkn::MemoryOwner::Type::TEXTURE:
                {
                    const vkn::Texture& texture = *static_cast<const vkn::Texture*>(owner.pObject);
                    const vkn::Memory& memory = texture.GetMemory();

                    CORE_ASSERT_MSG(memory.Get() == allocation, "Tracked memory owner is stale: texture was moved without Memory::SetOwner()");

                    GpuResourceRow& row = state.resources[GPU_RESOURCE_KIND_TEXTURE].emplace_back();
                    row.name = texture.GetDebugName();
                    row.size = memory.GetSize();
                    row.memoryTypeIndex = memory.GetMemoryTypeIndex();
                    row.extent = texture.GetSize();
                    row.format = texture.GetFormat();
                    row.mipCount = texture.GetMipCount();
                    row.layerCount = texture.GetLayerCount();
                    break;
                }
                case vkn::MemoryOwner::Type::BUFFER:
                {
                    const vkn::Buffer& buffer = *static_cast<const vkn::Buffer*>(owner.pObject);
                    const vkn::Memory& memory = buffer.GetMemory();

                    CORE_ASSERT_MSG(memory.Get() == allocation, "Tracked memory owner is stale: buffer was moved without Memory::SetOwner()");

                    GpuResourceRow& row = state.resources[GPU_RESOURCE_KIND_BUFFER].emplace_back();
                    row.name = buffer.GetDebugName();
                    row.size = memory.GetSize();
                    row.memoryTypeIndex = memory.GetMemoryTypeIndex();
                    row.isConstantBuffer = buffer.IsConstantBuffer();
                    row.isStorageBuffer = buffer.IsStorageBuffer();
                    row.isIndexBuffer = buffer.IsIndexBuffer();
                    row.isDescriptorBuffer = buffer.IsDescriptorBuffer();
                    row.isPersistentlyMapped = buffer.IsPersistentlyMapped();
                    break;
                }
                default:
                    CORE_ASSERT_FAIL("Unknown memory owner kind: %u", static_cast<uint32_t>(owner.type));
                    break;
            }
        });

        for (uint32_t kind = 0; kind < GPU_RESOURCE_KIND_COUNT; ++kind) {
            state.resourceBytes[kind] = 0;

            for (const GpuResourceRow& row : state.resources[kind]) {
                state.resourceBytes[kind] += row.size;
            }
        }
    }


    static void UpdateVisibleGpuResources(MemoryTabState& state)
    {
        const SortSpec& sortSpec = state.sortSpec;

        for (uint32_t kind = 0; kind < GPU_RESOURCE_KIND_COUNT; ++kind) {
            const std::vector<GpuResourceRow>& rows = state.resources[kind];
            std::vector<uint32_t>& indices = state.visibleResourceIndices[kind];

            indices.clear();

            for (uint32_t i = 0; i < static_cast<uint32_t>(rows.size()); ++i) {
                if (state.filter.PassFilter(rows[i].name.c_str())) {
                    indices.push_back(i);
                }
            }

            std::sort(indices.begin(), indices.end(), [&](uint32_t lhsIdx, uint32_t rhsIdx) {
                const GpuResourceRow& lhs = rows[sortSpec.isDescending ? rhsIdx : lhsIdx];
                const GpuResourceRow& rhs = rows[sortSpec.isDescending ? lhsIdx : rhsIdx];

                // Names keep the order of equal sizes stable: the tracked resources come in no particular order
                if (sortSpec.key == GPU_RESOURCE_SORT_KEY_SIZE && lhs.size != rhs.size) {
                    return lhs.size < rhs.size;
                }

                return lhs.name < rhs.name;
            });
        }
    }


    // The column whose header shows and flips the sort direction
    static int32_t GetGpuResourceSortColumn(uint32_t sortKey)
    {
        switch (sortKey) {
            case GPU_RESOURCE_SORT_KEY_SIZE: return GPU_RESOURCE_COLUMN_SIZE;
            case GPU_RESOURCE_SORT_KEY_NAME: return GPU_RESOURCE_COLUMN_NAME;
            default: return -1;
        }
    }


    // "2048x2048 BC7_SRGB_BLOCK, 12 mips" for textures, "Storage, mapped" for buffers
    static void FormatGpuResourceDetails(const GpuResourceRow& row, GpuResourceKind kind, std::span<char> outText)
    {
        CORE_ASSERT(!outText.empty());

        size_t length = 0;

        const auto Advance = [&](int writtenCount) {
            if (writtenCount > 0) {
                length = std::min(length + static_cast<size_t>(writtenCount), outText.size() - 1);
            }
        };

        outText[0] = '\0';

        if (kind == GPU_RESOURCE_KIND_TEXTURE) {
            static constexpr std::string_view FORMAT_PREFIX = "VK_FORMAT_";

            std::string_view format = string_VkFormat(row.format);

            if (format.starts_with(FORMAT_PREFIX)) {
                format.remove_prefix(FORMAT_PREFIX.size());
            }

            Advance(snprintf(outText.data(), outText.size(), "%ux%u", row.extent.width, row.extent.height));

            if (row.extent.depth > 1) {
                Advance(snprintf(outText.data() + length, outText.size() - length, "x%u", row.extent.depth));
            }

            Advance(snprintf(outText.data() + length, outText.size() - length, " %s", format.data()));

            if (row.mipCount > 1) {
                Advance(snprintf(outText.data() + length, outText.size() - length, ", %u mips", row.mipCount));
            }

            if (row.layerCount > 1) {
                Advance(snprintf(outText.data() + length, outText.size() - length, ", %u layers", row.layerCount));
            }

            return;
        }

        const std::pair<bool, const char*> usages[] = {
            { row.isConstantBuffer,     "Uniform" },
            { row.isStorageBuffer,      "Storage" },
            { row.isIndexBuffer,        "Index" },
            { row.isDescriptorBuffer,   "Descriptor" },
            { row.isPersistentlyMapped, "mapped" },
        };

        for (const auto& [hasUsage, pName] : usages) {
            if (hasUsage) {
                Advance(snprintf(outText.data() + length, outText.size() - length, "%s%s", length > 0 ? ", " : "", pName));
            }
        }
    }


    static void DrawMemorySummary(const VmaBudget& vramBudget)
    {
        ImGui::TextColored(MEMORY_VRAM_USAGE_COLOR, "VRAM usage");

        ImGui::PushFont(nullptr, ImGui::GetStyle().FontSizeBase * 2.f);
        ImGui::TextUnformatted(FormatBytes(vramBudget.usage).data());
        ImGui::PopFont();

        ImGui::TextDisabled("budget");
        ImGui::SameLine();
        ImGui::TextUnformatted(FormatBytes(vramBudget.budget).data());

        ImGui::TextDisabled("used");
        ImGui::SameLine();
        ImGui::Text("%.1f%%", GetRatio(vramBudget.usage, vramBudget.budget) * 100.f);

        ImGui::TextDisabled("peak");
        ImGui::SameLine();
        ImGui::TextUnformatted(FormatBytes(static_cast<VkDeviceSize>(static_cast<double>(s_memoryHistory.peakVramUsageMb) * BYTES_PER_MB)).data());
        ImGui::SetItemTooltip("Highest sampled usage since the start");

        if (!s_isMemoryBudgetExtEnabled) {
            ImGui::TextDisabled("(estimated)");
            ImGui::SetItemTooltip("VK_EXT_memory_budget isn't supported: the usage counts the allocator's blocks only "
                "and the budget is 80%% of the heap size");
        }
    }


    // The bar is the budget: segments fill it in order, the rest is the free budget. A legend with the sizes follows the bar.
    static void DrawMemoryBudgetBar(std::span<const MemoryBarSegment> segments, VkDeviceSize budgetBytes)
    {
        const ImGuiStyle& style = ImGui::GetStyle();

        const float width = glm::max(ImGui::GetContentRegionAvail().x, 1.f);
        const float height = ImGui::GetFontSize() * 0.9f;
        const ImVec2 pos = ImGui::GetCursorScreenPos();
        const float rightX = pos.x + width;

        ImGui::InvisibleButton("##MemoryBudget", ImVec2(width, height));
        const bool isHovered = ImGui::IsItemHovered();

        ImDrawList* pDrawList = ImGui::GetWindowDrawList();
        pDrawList->AddRectFilled(pos, ImVec2(rightX, pos.y + height), ImGui::GetColorU32(ImGuiCol_FrameBg));

        const float mouseX = ImGui::GetIO().MousePos.x;

        VkDeviceSize usedBytes = 0;
        float x = pos.x;

        for (const MemoryBarSegment& segment : segments) {
            usedBytes += segment.bytes;

            const float segmentWidth = width * GetRatio(segment.bytes, budgetBytes);

            if (segmentWidth <= 0.f || x >= rightX) {
                continue;
            }

            const float segmentEndX = glm::min(x + segmentWidth, rightX);
            // A 1 pixel gap keeps neighbouring segments apart
            const float fillEndX = segmentEndX - x > 3.f ? segmentEndX - 1.f : segmentEndX;

            const ImVec2 segmentMin(x, pos.y);
            const ImVec2 segmentMax(fillEndX, pos.y + height);

            pDrawList->AddRectFilled(segmentMin, segmentMax, ImGui::ColorConvertFloat4ToU32(segment.color));

            if (isHovered && mouseX >= x && mouseX < segmentEndX) {
                pDrawList->AddRect(segmentMin, segmentMax, ImGui::GetColorU32(ImGuiCol_Text));

                ImGui::SetTooltip("%s\n%s | %.1f%% of budget", segment.pName, FormatBytes(segment.bytes).data(),
                    GetRatio(segment.bytes, budgetBytes) * 100.f);
            }

            x = segmentEndX;
        }

        const VkDeviceSize freeBytes = GetPositiveDiff(budgetBytes, usedBytes);

        if (isHovered && mouseX >= x) {
            ImGui::SetTooltip("Free budget\n%s", FormatBytes(freeBytes).data());
        }

        // Legend items wrap to the next line if they don't fit
        const float markerWidth = ImGui::GetFontSize() * 0.55f + style.ItemInnerSpacing.x;
        const float itemSpacing = style.ItemSpacing.x * 2.f;

        const auto DrawLegendItem = [&](const char* pName, VkDeviceSize bytes, const ImVec4& color, bool isFirst) {
            const std::array<char, 16> bytesText = FormatBytes(bytes);
            const float itemWidth = markerWidth + ImGui::CalcTextSize(pName).x + style.ItemInnerSpacing.x + ImGui::CalcTextSize(bytesText.data()).x;

            if (!isFirst && ImGui::GetItemRectMax().x + itemSpacing + itemWidth <= rightX) {
                ImGui::SameLine(0.f, itemSpacing);
            }

            DrawMarkedText(pName, ImGui::ColorConvertFloat4ToU32(color), true);
            ImGui::SameLine(0.f, style.ItemInnerSpacing.x);
            ImGui::TextDisabled("%s", bytesText.data());
        };

        for (size_t i = 0; i < segments.size(); ++i) {
            DrawLegendItem(segments[i].pName, segments[i].bytes, segments[i].color, i == 0);
        }

        DrawLegendItem("Free budget", freeBytes, style.Colors[ImGuiCol_FrameBg], segments.empty());
    }


    static void DrawMemoryHeapsTable(const VkPhysicalDeviceMemoryProperties& memProps, std::span<const VmaBudget> budgets)
    {
        static constexpr ImGuiTableFlags TABLE_FLAGS = ImGuiTableFlags_Resizable | ImGuiTableFlags_Hideable | ImGuiTableFlags_RowBg |
            ImGuiTableFlags_BordersV | ImGuiTableFlags_BordersOuterH;

        if (!ImGui::BeginTable("##MemoryHeaps", MEMORY_HEAP_COLUMN_COUNT, TABLE_FLAGS)) {
            return;
        }

        SetupStatsTableColumns(MEMORY_HEAP_COLUMNS);

        bool isDescending = false; // the heaps aren't sorted
        DrawStatsHeaderRow(MEMORY_HEAP_COLUMNS, -1, isDescending);

        for (uint32_t heapIdx = 0; heapIdx < memProps.memoryHeapCount; ++heapIdx) {
            const VkMemoryHeap& heap = memProps.memoryHeaps[heapIdx];
            const VmaBudget& budget = budgets[heapIdx];
            const VmaStatistics& stats = budget.statistics;

            const float usage = GetRatio(budget.usage, budget.budget);

            ImGui::TableNextRow();

            if (ImGui::TableNextColumn()) {
                ImGui::Text("Heap %u: %s", heapIdx, GetMemoryHeapName(heap.flags));
                ImGui::SetItemTooltip("Size: %s", FormatBytes(heap.size).data());
            }

            if (ImGui::TableNextColumn()) {
                DrawShareBar(usage, GetBudgetUsageColor(usage));
            }

            if (ImGui::TableNextColumn()) {
                DrawBytesText(budget.usage);
            }

            if (ImGui::TableNextColumn()) {
                DrawBytesText(budget.budget);
            }

            if (ImGui::TableNextColumn()) {
                ImGui::Text("%.1f%%", usage * 100.f);
            }

            if (ImGui::TableNextColumn()) {
                ImGui::Text("%u", stats.blockCount);
            }

            if (ImGui::TableNextColumn()) {
                ImGui::Text("%u", stats.allocationCount);
            }

            if (ImGui::TableNextColumn()) {
                DrawBytesText(stats.allocationBytes);
            }

            if (ImGui::TableNextColumn()) {
                DrawBytesText(GetPositiveDiff(stats.blockBytes, stats.allocationBytes));
            }

            if (ImGui::TableNextColumn()) {
                DrawBytesText(GetPositiveDiff(budget.usage, stats.blockBytes));
            }
        }

        ImGui::EndTable();
    }


    static void DrawGpuResourceRow(const GpuResourceRow& row, GpuResourceKind kind, ImU32 color, VkDeviceSize totalBytes,
        const VkPhysicalDeviceMemoryProperties& memProps)
    {
        static constexpr ImGuiTreeNodeFlags ROW_FLAGS = ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen | ImGuiTreeNodeFlags_SpanAllColumns;

        const float share = GetRatio(row.size, totalBytes);

        ImGui::TableNextRow();
        ImGui::TableSetColumnIndex(GPU_RESOURCE_COLUMN_NAME);

        // The label is drawn after the node to put the marker before it
        ImGui::TreeNodeEx("##Resource", ROW_FLAGS, "%s", "");
        ImGui::SameLine(0.f, 0.f);
        DrawMarkedText(row.name.c_str(), color, false);

        if (ImGui::TableNextColumn()) {
            DrawShareBar(share, color);
        }

        if (ImGui::TableNextColumn()) {
            ImGui::TextUnformatted(FormatBytes(row.size).data());
        }

        if (ImGui::TableNextColumn()) {
            ImGui::Text("%.1f%%", share * 100.f);
        }

        if (ImGui::TableNextColumn()) {
            ImGui::TextUnformatted(GetMemoryTypeName(memProps.memoryTypes[row.memoryTypeIndex].propertyFlags));
        }

        if (ImGui::TableNextColumn()) {
            std::array<char, 128> details = {};
            FormatGpuResourceDetails(row, kind, details);

            ImGui::TextUnformatted(details.data());
        }
    }


    static void DrawGpuResourcesTable(MemoryTabState& state, const VkPhysicalDeviceMemoryProperties& memProps)
    {
        static constexpr float TABLE_ROW_COUNT = 18.f;
        // No horizontal scrolling: columns shrink to stay visible when the window is narrow
        static constexpr ImGuiTableFlags TABLE_FLAGS = ImGuiTableFlags_Resizable | ImGuiTableFlags_Hideable | ImGuiTableFlags_RowBg |
            ImGuiTableFlags_BordersV | ImGuiTableFlags_BordersOuterH | ImGuiTableFlags_ScrollY;
        static constexpr ImGuiTreeNodeFlags GROUP_FLAGS = ImGuiTreeNodeFlags_SpanAllColumns | ImGuiTreeNodeFlags_OpenOnArrow |
            ImGuiTreeNodeFlags_OpenOnDoubleClick | ImGuiTreeNodeFlags_DefaultOpen;

        const ImVec2 tableSize(0.f, ImGui::GetTextLineHeightWithSpacing() * TABLE_ROW_COUNT);

        if (!ImGui::BeginTable("##GpuResources", GPU_RESOURCE_COLUMN_COUNT, TABLE_FLAGS, tableSize)) {
            return;
        }

        SetupStatsTableColumns(GPU_RESOURCE_COLUMNS);
        ImGui::TableSetupScrollFreeze(0, 1);

        DrawStatsHeaderRow(GPU_RESOURCE_COLUMNS, GetGpuResourceSortColumn(state.sortSpec.key), state.sortSpec.isDescending);

        VkDeviceSize totalBytes = 0;

        for (VkDeviceSize bytes : state.resourceBytes) {
            totalBytes += bytes;
        }

        const bool isFilterActive = state.filter.IsActive();

        for (uint32_t kind = 0; kind < GPU_RESOURCE_KIND_COUNT; ++kind) {
            const std::vector<GpuResourceRow>& rows = state.resources[kind];
            const std::vector<uint32_t>& visibleIndices = state.visibleResourceIndices[kind];

            if (isFilterActive && visibleIndices.empty()) {
                continue;
            }

            const ImU32 color = ImGui::ColorConvertFloat4ToU32(GPU_RESOURCE_KIND_COLORS[kind]);
            const VkDeviceSize kindBytes = state.resourceBytes[kind];
            const float share = GetRatio(kindBytes, totalBytes);

            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex(GPU_RESOURCE_COLUMN_NAME);

            if (isFilterActive) {
                ImGui::SetNextItemOpen(true);
            }

            const bool isOpen = ImGui::TreeNodeEx(GPU_RESOURCE_KIND_NAMES[kind], GROUP_FLAGS, "%s", "");

            ImGui::SameLine(0.f, 0.f);
            DrawMarkedText(GPU_RESOURCE_KIND_NAMES[kind], color, true);
            ImGui::SameLine();
            ImGui::TextDisabled("%zu", rows.size());

            if (ImGui::TableNextColumn()) {
                DrawShareBar(share, color);
            }

            if (ImGui::TableNextColumn()) {
                ImGui::TextUnformatted(FormatBytes(kindBytes).data());
            }

            if (ImGui::TableNextColumn()) {
                ImGui::Text("%.1f%%", share * 100.f);
            }

            if (!isOpen) {
                continue;
            }

            // All the rows have the same height: only the visible ones are drawn
            ImGuiListClipper clipper;
            clipper.Begin(static_cast<int>(visibleIndices.size()));

            while (clipper.Step()) {
                for (int i = clipper.DisplayStart; i < clipper.DisplayEnd; ++i) {
                    const uint32_t rowIdx = visibleIndices[static_cast<size_t>(i)];

                    ImGui::PushID(static_cast<int>(rowIdx));
                    DrawGpuResourceRow(rows[rowIdx], static_cast<GpuResourceKind>(kind), color, totalBytes, memProps);
                    ImGui::PopID();
                }
            }

            ImGui::TreePop();
        }

        ImGui::EndTable();
    }


    static void DrawMemoryStats(MemoryTabState& state)
    {
        static constexpr float PLOT_LINE_COUNT = 7.f;

        const VkPhysicalDeviceMemoryProperties& memProps = s_vkPhysDevice.GetMemoryProperties();
        const uint32_t vramHeapIdx = GetVramHeapIndex(memProps);

        std::array<VmaBudget, VK_MAX_MEMORY_HEAPS> budgets = {};
        vmaGetHeapBudgets(vkn::Allocator::Inst().Get(), budgets.data());

        const VmaBudget& vramBudget = budgets[vramHeapIdx];

        CollectGpuResources(state);

        const PlotSeries series = { "VRAM usage", &s_memoryHistory.vramUsageMb, MEMORY_VRAM_USAGE_COLOR };

        if (ImGui::BeginTable("##MemorySummary", 2, ImGuiTableFlags_SizingFixedFit)) {
            ImGui::TableSetupColumn("##Numbers", ImGuiTableColumnFlags_WidthFixed, ImGui::GetFontSize() * 10.f);
            ImGui::TableSetupColumn("##Plot", ImGuiTableColumnFlags_WidthStretch);

            ImGui::TableNextRow();

            ImGui::TableNextColumn();
            DrawMemorySummary(vramBudget);

            ImGui::TableNextColumn();
            DrawHistoryPlot(series, MEMORY_HISTORY_PLOT_DESC, state.plotFit, ImGui::GetTextLineHeightWithSpacing() * PLOT_LINE_COUNT);

            ImGui::EndTable();
        }

        // What the VRAM budget is taken by
        std::array<VkDeviceSize, GPU_RESOURCE_KIND_COUNT> vramResourceBytes = {};

        for (uint32_t kind = 0; kind < GPU_RESOURCE_KIND_COUNT; ++kind) {
            for (const GpuResourceRow& row : state.resources[kind]) {
                if (memProps.memoryTypes[row.memoryTypeIndex].heapIndex == vramHeapIdx) {
                    vramResourceBytes[kind] += row.size;
                }
            }
        }

        const VmaStatistics& vramStats = vramBudget.statistics;
        const VkDeviceSize vramTrackedBytes = vramResourceBytes[GPU_RESOURCE_KIND_TEXTURE] + vramResourceBytes[GPU_RESOURCE_KIND_BUFFER];
        const VkDeviceSize vramOtherAllocationBytes = GetPositiveDiff(vramStats.allocationBytes, vramTrackedBytes);

        std::array<MemoryBarSegment, 5> vramSegments = {};
        size_t vramSegmentCount = 0;

        vramSegments[vramSegmentCount++] = { "Textures", vramResourceBytes[GPU_RESOURCE_KIND_TEXTURE], MEMORY_TEXTURES_COLOR };
        vramSegments[vramSegmentCount++] = { "Buffers",  vramResourceBytes[GPU_RESOURCE_KIND_BUFFER],  MEMORY_BUFFERS_COLOR };

        // Allocator memory not owned by a vkn::Buffer or vkn::Texture
        if (vramOtherAllocationBytes > 0) {
            vramSegments[vramSegmentCount++] = { "Other allocations", vramOtherAllocationBytes, MEMORY_OTHER_ALLOCATIONS_COLOR };
        }

        vramSegments[vramSegmentCount++] = { "Free in blocks",    GetPositiveDiff(vramStats.blockBytes, vramStats.allocationBytes), MEMORY_FREE_IN_BLOCKS_COLOR };
        vramSegments[vramSegmentCount++] = { "Outside allocator", GetPositiveDiff(vramBudget.usage, vramStats.blockBytes),          MEMORY_OUTSIDE_ALLOCATOR_COLOR };

        DrawMemoryBudgetBar(std::span<const MemoryBarSegment>(vramSegments.data(), vramSegmentCount), vramBudget.budget);

        ImGui::Spacing();

        ImGui::TextDisabled("HEAPS");
        DrawMemoryHeapsTable(memProps, std::span<const VmaBudget>(budgets.data(), memProps.memoryHeapCount));

        ImGui::Spacing();

        DrawListControls("RESOURCES", GPU_RESOURCE_SORT_KEYS, state.sortSpec, state.filter, "Filter resources...",
            "Comma separated names, '-' excludes: \"rt,-staging\"");

        UpdateVisibleGpuResources(state);
        DrawGpuResourcesTable(state, memProps);
    }


    static void DrawPerformanceStats()
    {
        static PassStatsTabState s_cpuTabState;
        static PassStatsTabState s_gpuTabState;
        static MemoryTabState s_memoryTabState;

        const eng::PassStats& stats = TM_PROFILER.GetPassStats();

        if (stats.GetDroppedScopeCount() > 0) {
            ImGui::TextColored(ImVec4(1.f, 0.f, 0.f, 1.f), "%u scopes are not profiled: the limit is %u per frame",
                stats.GetDroppedScopeCount(), eng::Profiler::MAX_SCOPES_PER_FRAME);
        }

        if (!ImGui::BeginTabBar("##PerformanceTabs")) {
            return;
        }

        if (ImGui::BeginTabItem("CPU")) {
            DrawPassStats(false, s_cpuTabState);
            ImGui::EndTabItem();
        }

        if (ImGui::BeginTabItem("GPU")) {
            if (TM_PROFILER.IsGpuTimingSupported()) {
                DrawPassStats(true, s_gpuTabState);
            } else {
                ImGui::TextDisabled("GPU timestamps are not supported by the graphics queue");
            }

            ImGui::EndTabItem();
        }

        if (ImGui::BeginTabItem("MEMORY")) {
            DrawMemoryStats(s_memoryTabState);
            ImGui::EndTabItem();
        }

        ImGui::EndTabBar();
    }
#endif


    static void FillData()
    {
        static constexpr ImVec4 IMGUI_RED_COLOR(1.f, 0.f, 0.f, 1.f);
        static constexpr ImVec4 IMGUI_GREEN_COLOR(0.f, 1.f, 0.f, 1.f);

    #ifdef ENG_PROFILING_ENABLED
        // Sampled while the memory tab is closed too, so it has a history when opened
        UpdateMemoryHistory();
    #endif

        if (ImGui::Begin("Debug")) {
            if (ImGui::CollapsingHeader("Camera", ImGuiTreeNodeFlags_DefaultOpen)) {
                ImGui::Text("Fly Camera Mode (F5):");
                ImGui::SameLine(); 
                ImGui::TextColored(s_flyCameraMode ? IMGUI_GREEN_COLOR : IMGUI_RED_COLOR, s_flyCameraMode ? "ON" : "OFF");

                ImGui::Text("Fixed Culling Camera (F6):");
                if (ImGui::IsItemHovered()) {
                    if (ImGui::BeginTooltip()) {
                        ImGui::Text("Perform culling from fixed pos frustum view");
                    } ImGui::EndTooltip();
                }
                ImGui::SameLine(); 
                ImGui::TextColored(s_cullingTestMode ? IMGUI_GREEN_COLOR : IMGUI_RED_COLOR, s_cullingTestMode ? "ON" : "OFF");
                
                // ImGui::Text("Fixed CSM Splits (F7):");
                // if (ImGui::IsItemHovered()) {
                //     if (ImGui::BeginTooltip()) {
                //         ImGui::Text("Show splits in moment of pressing F7");
                //     } ImGui::EndTooltip();
                // }
                // ImGui::SameLine(); 
                // ImGui::TextColored(s_csmTestMode ? IMGUI_GREEN_COLOR : IMGUI_RED_COLOR, s_csmTestMode ? "ON" : "OFF");

                ImGui::NewLine();

                const glm::float3 position = s_mainCamera.GetPosition();
                ImGui::Text("Position: [%.2f, %.2f, %.2f]", position.x, position.y, position.z);

                ImGui::DragFloat("Speed", &s_mainCameraSpeed, 0.001f, 0.f, 2.f);
                ImGui::NewLine();
            }

        #ifdef ENG_PROFILING_ENABLED
            if (ImGui::CollapsingHeader("Performance")) {
                DrawPerformanceStats();
                ImGui::NewLine();
            }
        #endif

        #ifdef ENG_BUILD_DEBUG            
            if (ImGui::CollapsingHeader("Geometry")) {
                ImGui::Checkbox("Wireframe mode", &s_geomWireframeMode);
                ImGui::Checkbox("Draw Instance AABB", &s_drawInstAABBs);
                
                if (ImGui::TreeNodeEx("LOD", ImGuiTreeNodeFlags_DefaultOpen)) {
                    ImGui::Checkbox("Visualize", &s_isGeomLODVisualizationEnabled);

                    ImGui::SliderInt("Force LOD", &s_forcedGeomLOD, -1, GEOM_MAX_LOD_COUNT);

                    if (ImGui::IsItemHovered()) {
                        if (ImGui::BeginTooltip()) {
                            ImGui::Text("Forced LOD -1 means \'Do not force any LOD\'");
                        } ImGui::EndTooltip();
                    }

                    ImGui::TreePop();
                }

                if (ImGui::TreeNodeEx("Culling", ImGuiTreeNodeFlags_DefaultOpen)) {
                    ImGui::Checkbox("##GeomCulling", &s_useMeshCulling);
                    ImGui::SameLine(); 
                    ImGui::TextColored(s_useMeshCulling ? IMGUI_GREEN_COLOR : IMGUI_RED_COLOR, "Enabled");
        
                    if (s_useMeshCulling) {
                        if (ImGui::TreeNodeEx("Frustum", ImGuiTreeNodeFlags_DefaultOpen)) {
                            ImGui::Checkbox("##FrustumCulling", &s_useMeshFrustumCulling);
                            ImGui::SameLine(); 
                            ImGui::TextColored(s_useMeshFrustumCulling ? IMGUI_GREEN_COLOR : IMGUI_RED_COLOR, "Enabled");

                            ImGui::TreePop();
                        }
                        
                        if (ImGui::TreeNodeEx("HZB", ImGuiTreeNodeFlags_DefaultOpen)) {
                            ImGui::Checkbox("##HZBCulling", &s_useMeshHZBCulling);
                            ImGui::SameLine(); 
                            ImGui::TextColored(s_useMeshHZBCulling ? IMGUI_GREEN_COLOR : IMGUI_RED_COLOR, "Enabled");

                            ImGui::TreePop();
                        }
                    }

                    ImGui::TreePop();
                }
            }
            
            if (ImGui::CollapsingHeader("Lighting")) {
                if (ImGui::TreeNodeEx("Sun")) {
                    ImGui::ColorEdit3("Color", &s_sunColor.x);
                    
                    ImGui::TreePop();
                }

                if (ImGui::TreeNodeEx("Shadows", ImGuiTreeNodeFlags_DefaultOpen)) {
                    if (ImGui::TreeNodeEx("CSM", ImGuiTreeNodeFlags_DefaultOpen)) {
                        ImGui::Checkbox("##CSMEnabled", &s_isCsmEnabled);
                        ImGui::SameLine();
                        ImGui::TextColored(s_isCsmEnabled ? IMGUI_GREEN_COLOR : IMGUI_RED_COLOR, "Enabled");

                        if (s_isCsmEnabled) {
                            
                            ImGui::Checkbox("Visualize Splits", &s_isCsmVisualizationEnabled);
    
                            if (ImGui::TreeNodeEx("SDSM")) {
                                ImGui::DragFloat("XY Extension Coef", &s_sdsmSplitXYExtensionCoef, 0.1f, 0.f, 100.f, "%.1f %%");                            
                                ImGui::DragFloat("Z Extension", &s_sdsmSplitZExtension, 0.1f, 0.f, 500.f, "%.1f"); 
                                
                                ImGui::TreePop();
                            }
    
                            if (ImGui::TreeNodeEx("PCSS")) {
                                ImGui::Checkbox("##CsmPcssEnabled", &s_isCsmPcssEnabled);
                                ImGui::SameLine();
                                ImGui::TextColored(s_isCsmPcssEnabled ? IMGUI_GREEN_COLOR : IMGUI_RED_COLOR, "Enabled");
                                
                                if (s_isCsmPcssEnabled) {
                                    ImGui::DragFloat("Penumbra Growth", &s_csmPcssSettings.penumbraGrowth, 0.001f, 0.0f, 0.2f);
                                    
                                    if (ImGui::IsItemHovered()) {
                                        if (ImGui::BeginTooltip()) {
                                            ImGui::Text("World-space penumbra radius per unit of blocker separation");
                                        } ImGui::EndTooltip();
                                    }
    
                                    ImGui::DragFloat("Max Search Radius", &s_csmPcssSettings.maxSearchRadius, 0.01f, 0.01f, 10.f, "%.2f units");
    
                                    if (ImGui::IsItemHovered()) {
                                        if (ImGui::BeginTooltip()) {
                                            ImGui::Text("Max World-Space Search Radius");
                                        } ImGui::EndTooltip();
                                    }
    
                                    ImGui::DragFloat("Max Penumbra Radius", &s_csmPcssSettings.maxPenumbraRadius, 0.01f, 0.01f, 10.f, "%.2f units");
    
                                    if (ImGui::IsItemHovered()) {
                                        if (ImGui::BeginTooltip()) {
                                            ImGui::Text("Max World-Space Penumbra Radius");
                                        } ImGui::EndTooltip();
                                    }
    
                                    ImGui::DragFloat("Min Penumbra Radius", &s_csmPcssSettings.minPenumbraRadiusInTexels, 0.1f, 0.f, 64.f, "%.1f texels");
    
                                    if (ImGui::IsItemHovered()) {
                                        if (ImGui::BeginTooltip()) {
                                            ImGui::Text("Min Penumbra Radius In Texels");
                                            ImGui::BulletText("Use one comparison sample instead of full PCF if less");
                                        } ImGui::EndTooltip();
                                    }                             
    
                                    ImGui::SliderInt("Search Samples Count", &s_csmPcssSettings.searchSamplesCount, 1, 64); 
                                    
                                    if (ImGui::IsItemHovered()) {
                                        if (ImGui::BeginTooltip()) {
                                            ImGui::Text("Search Samples Count");
                                        } ImGui::EndTooltip();
                                    }
                                    
                                    ImGui::SliderInt("Filter Samples Count", &s_csmPcssSettings.filterSamplesCount, 1, 128);
    
                                    if (ImGui::IsItemHovered()) {
                                        if (ImGui::BeginTooltip()) {
                                            ImGui::Text("Filter Samples Count");
                                        } ImGui::EndTooltip();
                                    }
    
                                    ImGui::Checkbox("Random Rotation", &s_csmPcssSettings.randomRotationEnabled);
    
                                    if (ImGui::IsItemHovered()) {
                                        if (ImGui::BeginTooltip()) {
                                            ImGui::Text("Random Rotation");
                                        } ImGui::EndTooltip();
                                    }
                                }
    
                                ImGui::TreePop();
                            }
    
                            if (!s_isCsmPcssEnabled && ImGui::TreeNodeEx("Filtering")) {
                                if (ImGui::BeginCombo("PCF Filter", DBG_CSM_PCF_NAMES[s_csmPCFType])) {
                                    for (size_t i = 0; i < _countof(DBG_CSM_PCF_NAMES); ++i) {
                                        const bool isSelected = (DBG_CSM_PCF_NAMES[i] == DBG_CSM_PCF_NAMES[s_csmPCFType]);
                                        
                                        if (ImGui::Selectable(DBG_CSM_PCF_NAMES[i], isSelected)) {
                                            s_csmPCFType = GPU_PCFType(i);
                                        }
                                        
                                        if (isSelected) {
                                            ImGui::SetItemDefaultFocus();
                                        }
                                    }
                                    ImGui::EndCombo();
                                }
    
                                const char* pPCFDiskParamsLabel = nullptr;
    
                                switch (s_csmPCFType) {
                                    case PCF_TYPE_POISSON_DISK:
                                        pPCFDiskParamsLabel = "Poisson Disk Params";
                                        break;
                                    case PCF_TYPE_VOGEL_DISK:
                                        pPCFDiskParamsLabel = "Vogel Disk Params";
                                        break;
                                }
    
                                if (pPCFDiskParamsLabel) {
                                    if (ImGui::TreeNodeEx(pPCFDiskParamsLabel, ImGuiTreeNodeFlags_DefaultOpen)) {
                                        ImGui::SliderInt("Samples Count", &s_csmFilterDiskSampleCount, 1, 64);
                                        ImGui::DragFloat("Radius", &s_csmFilterDiskRadius, 0.01f, 0.01f, 5.f, "%.2f");
    
                                        ImGui::Checkbox("Random Offsets", &s_isCsmFilterRandomOffsetEnabled);
    
                                        ImGui::TreePop();
                                    }
                                } else if (s_csmPCFType == PCF_TYPE_GRID) {
                                    if (ImGui::TreeNodeEx("Grid Params", ImGuiTreeNodeFlags_DefaultOpen)) {
                                        ImGui::SliderInt("Half Size", &s_csmFilterGridHalfSize, 0, 15);
    
                                        ImGui::TreePop();
                                    }
                                }
    
                                ImGui::TreePop();
                            }
    
                            // if (ImGui::TreeNodeEx("Partition")) {
                            //     for (uint32_t split = 0; split < CSM_SPLIT_COUNT; ++split) {
                            //         const float distMin = split == 0 ? CAMERA_ZNEAR  : s_csmSplitDistances[split - 1];
                            //         const float distMax = split == CSM_SPLIT_COUNT - 1 ? CAMERA_ZFAR : s_csmSplitDistances[split + 1];
    
                            //         char label[64] = {};
                            //         sprintf_s(label, "Split Distance %u##%u", split, split);
    
                            //         ImGui::DragFloat(label, &s_csmSplitDistances[split], 0.1f, distMin + 0.001f, distMax - 0.001f, "%.1f");                                
                            //     }
                                
                            //     ImGui::TreePop();
                            // }
    
                            if (ImGui::TreeNodeEx("Bias")) {
                                ImGui::DragFloat("Constant (Texels)", &s_csmConstantBiasTexels, 0.01f, 0.01f, 5.f, "%.2f");
                                ImGui::DragFloat("Slope (Texels)", &s_csmSlopeBiasTexels, 0.01f, 0.01f, 5.f, "%.2f");
                                
                                ImGui::TreePop();
                            }
    
                            if (ImGui::TreeNodeEx("Geom Culling")) {
                                ImGui::Checkbox("Frustum", &s_useCsmMeshFrustumCulling);
                                ImGui::Checkbox("HZB", &s_useCsmMeshHZBCulling);
                                ImGui::Checkbox("Coverage", &s_useCsmMeshCoverageCulling);
    
                                if (s_useCsmMeshCoverageCulling && ImGui::TreeNodeEx("Coverage Params", ImGuiTreeNodeFlags_DefaultOpen)) {
                                    ImGui::DragFloat("RT coverage", &s_geomCoverageCullingThresholdPercentage, 0.01f, 0.01f, 100.f, "%.2f%%");
    
                                    if (ImGui::IsItemHovered()) {
                                        if (ImGui::BeginTooltip()) {
                                            ImGui::Text("Percentage of max occupied space in one dimension by object");
                                        } ImGui::EndTooltip();
                                    }
    
                                    ImGui::TreePop();
                                }
    
                                ImGui::TreePop();
                            }
    
                            if (ImGui::TreeNodeEx("Split Blend")) {
                                ImGui::Checkbox("##CSMSplitBlendEnabled", &s_isCsmSplitBlendEnabled);
                                ImGui::SameLine();
                                ImGui::TextColored(s_isCsmSplitBlendEnabled ? IMGUI_GREEN_COLOR : IMGUI_RED_COLOR, "Enabled");
                                
                                if (s_isCsmSplitBlendEnabled) {
                                    ImGui::DragFloat("Blend Threshold Coef", &s_csmSplitBlendThresholdCoef, 0.1f, 0.1f, 100.f, "%.1f %%");
                                    
                                    if (ImGui::IsItemHovered()) {
                                        if (ImGui::BeginTooltip()) {
                                            ImGui::Text("Percentage size of split blending area");
                                        } ImGui::EndTooltip();
                                    }
                                }
    
                                ImGui::TreePop();
                            }
                        }

                        ImGui::TreePop();
                    }
                    
                    ImGui::TreePop();
                }

                if (ImGui::TreeNodeEx("Image Based Lighting")) {
                    ImGui::Checkbox("##UseIBL", &s_isIBLEnabled);
                    ImGui::SameLine(); 
                    ImGui::TextColored(s_isIBLEnabled ? IMGUI_GREEN_COLOR : IMGUI_RED_COLOR, "Enabled");

                    ImGui::TreePop();
                }
            }

            if (ImGui::CollapsingHeader("Tonemapping")) {
                if (ImGui::BeginCombo("Preset", DBG_TONEMAPPING_NAMES[s_tonemapPreset])) {
                    for (size_t i = 0; i < _countof(DBG_TONEMAPPING_NAMES); ++i) {
                        const bool isSelected = (DBG_TONEMAPPING_NAMES[i] == DBG_TONEMAPPING_NAMES[s_tonemapPreset]);
                        
                        if (ImGui::Selectable(DBG_TONEMAPPING_NAMES[i], isSelected)) {
                            s_tonemapPreset = GPU_TonemapPreset(i);
                        }
                        
                        if (isSelected) {
                            ImGui::SetItemDefaultFocus();
                        }
                    }
                    ImGui::EndCombo();
                }
            }

            if (ImGui::CollapsingHeader("Debug Vis")) {
                if (ImGui::BeginCombo("Render Target", DBG_RT_OUTPUT_NAMES[s_dbgOutputRTType])) {
                    for (size_t i = 0; i < _countof(DBG_RT_OUTPUT_NAMES); ++i) {
                        const bool isSelected = (DBG_RT_OUTPUT_NAMES[i] == DBG_RT_OUTPUT_NAMES[s_dbgOutputRTType]);
                        
                        if (ImGui::Selectable(DBG_RT_OUTPUT_NAMES[i], isSelected)) {
                            s_dbgOutputRTType = GPU_DbgRTViewType(i);
                        }
                        
                        if (isSelected) {
                            ImGui::SetItemDefaultFocus();
                        }
                    }
                    ImGui::EndCombo();
                }

                bool needExtraZNearFar = false;
                bool needExtraMip = false;
                bool needExtraFace = false;
                bool needExtraSplitIndex = false;

                switch (s_dbgOutputRTType) {
                    case DBG_RT_VIEW_TYPE_NONE:
                        break;
                    case DBG_RT_VIEW_TYPE_COMMON_DEPTH:
                        needExtraZNearFar = true;
                        break;
                    case DBG_RT_VIEW_TYPE_COMMON_HZB:
                        needExtraZNearFar = true;
                        needExtraMip = true;
                        break;
                    case DBG_RT_VIEW_TYPE_GBUFFER_ALBEDO:
                        break;
                    case DBG_RT_VIEW_TYPE_GBUFFER_NORMAL:
                        break;
                    case DBG_RT_VIEW_TYPE_GBUFFER_ROUGHNESS:
                        break;
                    case DBG_RT_VIEW_TYPE_GBUFFER_METALNESS:
                        break;
                    case DBG_RT_VIEW_TYPE_GBUFFER_AO:
                        break;
                    case DBG_RT_VIEW_TYPE_GBUFFER_EMISSIVE:
                        break;
                    case DBG_RT_VIEW_TYPE_IRRADIANCE_MAP:
                        needExtraFace = true;
                        break;
                    case DBG_RT_VIEW_TYPE_PREFILTERED_ENV_MAP:
                        needExtraMip = true;
                        needExtraFace = true;
                        break;
                    case DBG_RT_VIEW_TYPE_BRDF_LUT:
                        break;
                    case DBG_RT_VIEW_TYPE_SKYBOX:
                        needExtraFace = true;
                        needExtraMip = true;
                        break;
                    case DBG_RT_VIEW_TYPE_CSM_DEPTH:
                        needExtraSplitIndex = true;
                        break;
                    case DBG_RT_VIEW_TYPE_CSM_HZB:
                        needExtraMip = true;
                        needExtraSplitIndex = true;
                        break;
                }

                const bool needExtraParams = needExtraZNearFar || needExtraMip || needExtraFace || needExtraSplitIndex;

                if (needExtraParams && ImGui::TreeNodeEx("RT Vis Params", ImGuiTreeNodeFlags_DefaultOpen)) {
                    if (needExtraZNearFar) {
                        ImGui::SliderFloat("Z Near", &s_dbgDepthOutputRTZNear, s_mainCamera.GetZNear(), s_mainCamera.GetZFar(), "%.2f");
                        ImGui::SliderFloat("Z Far", &s_dbgDepthOutputRTZFar, s_mainCamera.GetZNear(), s_mainCamera.GetZFar(), "%.2f");
                        
                        if (s_dbgDepthOutputRTZFar <= s_dbgDepthOutputRTZNear) {
                            s_dbgDepthOutputRTZFar = s_dbgDepthOutputRTZNear + 0.1f;
                        }
                    }

                    if (needExtraMip) {
                        ImGui::SliderInt("Mip", &s_dbgOutputRTMip, 0, glm::min((int32_t)COMMON_HZB_MAX_MIP_COUNT - 1, 20));
                    }

                    if (needExtraFace) {
                        static constexpr const char* FACE_NAMES[M3D_CUBEMAP_FACE_COUNT] = { "+X", "-X", "+Y", "-Y", "+Z", "-Z" };

                        if (ImGui::BeginCombo("Face", FACE_NAMES[s_dbgOutputRTFace])) {
                            for (size_t i = 0; i < M3D_CUBEMAP_FACE_COUNT; ++i) {
                                const bool isSelected = (FACE_NAMES[i] == FACE_NAMES[s_dbgOutputRTFace]);
                                
                                if (ImGui::Selectable(FACE_NAMES[i], isSelected)) {
                                    s_dbgOutputRTFace = i;
                                }
                                
                                if (isSelected) {
                                    ImGui::SetItemDefaultFocus();
                                }
                            }
                            ImGui::EndCombo();
                        }
                    }

                    if (needExtraSplitIndex) {
                        ImGui::SliderInt("Split", &s_dbgOutputRTSplitIndex, 0, (int32_t)CSM_SPLIT_COUNT - 1);
                    }

                    ImGui::TreePop();
                }
            }
        #endif

            // if (ImGui::Begin("Viewport")) {
            //     ImTextureID ID = s_dbgUI.AddTexture(s_colorRTView16F, s_commonSamplers[(size_t)GPU_SamplerID::LINEAR_CLAMP_TO_EDGE]);
                
            //     ImVec2 size = ImGui::GetWindowSize();
            //     size.x = std::min((float)s_colorRT16F.GetSizeX(), size.x);
            //     size.x = std::min((float)s_colorRT16F.GetSizeY(), size.y);

            //     ImGui::Image(ID, size);
            // } ImGui::End();
        } ImGui::End();
    }
}


static void DbgUIPass(vkn::CmdBuffer& cmdBuffer)
{
    static constexpr const char* passName = "DbgUI";
    static constexpr uint32_t passColor = 0xD87878;

    TM_MARKER_C(passColor, passName);
    TM_GPU_MARKER_C(cmdBuffer, passColor, passName);

    s_dbgUI.BeginFrame(s_frameTime);

    DbgUI::FillData();

    cmdBuffer
        .BeginBarrierList()
            .AddTextureBarrier(
                s_colorRT8U,
                VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, 
                VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
                VK_IMAGE_ASPECT_COLOR_BIT)
        .Push();

    vkn::RenderInfo renderInfo = {};
    renderInfo.renderArea.extent = VkExtent2D { s_pWnd->GetWidth(), s_pWnd->GetHeight() };
    
    vkn::RenderAttachmentInfo colorAttachment = {};
    colorAttachment.view = &s_colorRTView8U;
    colorAttachment.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
    colorAttachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    
    renderInfo.colorAttachments = std::span(&colorAttachment, 1);

    cmdBuffer.CmdBeginRendering(renderInfo);
        s_dbgUI.Render(cmdBuffer);
    cmdBuffer.CmdEndRendering();

    // ImGui uses descriptor sets so we need to rebind descriptor buffer
    cmdBuffer.CmdBindDescriptorBuffer(s_descriptorBuffer);
}
#endif


static void DebugPass(vkn::CmdBuffer& cmdBuffer)
{
#ifdef ENG_DEBUG_DRAW_ENABLED
    static constexpr const char* passName = "DebugPass";
    static constexpr uint32_t passColor = 0xC85A5A;

    TM_MARKER_C(passColor, passName);
    TM_GPU_MARKER_C(cmdBuffer, passColor, passName);

    DbgRTViewPass(cmdBuffer);
    DbgDrawPass(cmdBuffer);
    
    DbgUIPass(cmdBuffer);
#endif
}


void ResolveToBackbufferPass(vkn::CmdBuffer& cmdBuffer)
{
    static constexpr const char* passName = "ResolveToBackbuffer";
    static constexpr uint32_t passColor = 0x5D6469;

    TM_MARKER_C(passColor, passName);
    TM_GPU_MARKER_C(cmdBuffer, passColor, passName);

    vkn::SCTexture& scTexture = s_vkSwapchain.GetTexture(s_nextImageIdx);
    vkn::SCTextureView& scTextureView = s_vkSwapchain.GetTextureView(s_nextImageIdx);

    cmdBuffer
        .BeginBarrierList()
            .AddTextureBarrier(
                s_colorRT8U, 
                VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, 
                VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, 
                VK_ACCESS_2_SHADER_SAMPLED_READ_BIT, 
                VK_IMAGE_ASPECT_COLOR_BIT)
            .AddTextureBarrier(
                scTexture, 
                VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, 
                VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, 
                VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT, 
                VK_IMAGE_ASPECT_COLOR_BIT)
        .Push();

    const VkExtent2D extent = VkExtent2D { s_pWnd->GetWidth(), s_pWnd->GetHeight() };

    vkn::RenderInfo renderInfo = {};
    renderInfo.renderArea.extent = extent;
    
    vkn::RenderAttachmentInfo colorAttachment = {};
    colorAttachment.view = &scTextureView;
    colorAttachment.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    colorAttachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    
    renderInfo.colorAttachments = std::span(&colorAttachment, 1);

    cmdBuffer.CmdBeginRendering(renderInfo);
        cmdBuffer.CmdSetViewport(0.f, 0.f, extent.width, extent.height);
        cmdBuffer.CmdSetScissor(0, 0, extent.width, extent.height);

        vkn::PSO& pso = GetPSO(PASS_ID_BACKBUFFER);

        cmdBuffer.CmdBindPSO(pso);

        cmdBuffer.CmdBindDescriptorBufferSets(pso, { 
            .elemIndex = GetDescriptorSetIndex(CommonDescSetDesc{}), 
            .shaderSetIdx = DESC_SET_PER_FRAME
        });
        
        cmdBuffer.CmdPushDescriptors(pso, DESC_SET_PER_DRAW, 
            vkn::PushDescriptor::SampledTexture(BACKBUFFER_INPUT_COLOR_DESCRIPTOR_SLOT, 0, s_colorRTView8U, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL)
        );

        cmdBuffer.CmdDraw(6, 1, 0, 0);        
    cmdBuffer.CmdEndRendering();

    cmdBuffer
        .BeginBarrierList()
            .AddTextureBarrier(
                scTexture,
                VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
                VK_PIPELINE_STAGE_2_BOTTOM_OF_PIPE_BIT, 
                VK_ACCESS_2_NONE,
                VK_IMAGE_ASPECT_COLOR_BIT)
        .Push();
}


static void RenderScene()
{
    TM_MARKER_C(0x696969, "RenderScene");

    // We have only one frame context, so make sure the previous
    // submission is completely finished before reusing its resources.
    s_renderFinishedFence.WaitFor(10'000'000'000);

    PrepareMainCamConstBuffer();

    PrepareCommonConstBuffer();
    PrepareDbgConstBuffer();

    const VkResult acquireResult = vkAcquireNextImageKHR(s_vkDevice.Get(), s_vkSwapchain.Get(), 10'000'000'000, s_presentFinishedSemaphore.Get(), VK_NULL_HANDLE, &s_nextImageIdx);
    
    if (acquireResult == VK_ERROR_OUT_OF_DATE_KHR) {
        // No image was acquired and the semaphore won't be signaled, so it's safe to skip the frame.
        s_swapchainRecreateRequired = !s_pWnd->IsMinimized() && s_pWnd->GetWidth() != 0 &&  s_pWnd->GetHeight() != 0;
        return;
    }

    if (acquireResult == VK_SUBOPTIMAL_KHR) {
        // The image IS acquired and the semaphore WILL be signaled: render and present this frame,
        // and recreate the swapchain on the next one.
        s_swapchainRecreateRequired = !s_pWnd->IsMinimized() && s_pWnd->GetWidth() != 0 &&  s_pWnd->GetHeight() != 0;
    } else {
        VK_CHECK(acquireResult);
    }

    vkn::Semaphore& renderingFinishedSemaphore = s_renderFinishedSemaphores[s_nextImageIdx];
    vkn::CmdBuffer& cmdBuffer = *s_pRenderCmdBuffer;

    cmdBuffer.Reset();

    cmdBuffer.Begin(VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT);

    TM_PROFILER_BEGIN_FRAME(cmdBuffer);
    {
        TM_GPU_MARKER_C(cmdBuffer, 0x1a1a1a, "RenderScene");

        cmdBuffer.CmdBindDescriptorBuffer(s_descriptorBuffer);

        PrevFrameHzbPass(cmdBuffer);

        MainViewPass(cmdBuffer);

        CsmPass(cmdBuffer);

        GBufferRenderPass(cmdBuffer);
        DeferredLightingPass(cmdBuffer);

        ForwardPass(cmdBuffer);

        PostProcessingPass(cmdBuffer);

        DebugPass(cmdBuffer);

        ResolveToBackbufferPass(cmdBuffer);
    }
    TM_PROFILER_END_FRAME(cmdBuffer);

    cmdBuffer.End();

    // Only reset once we know a submission WILL happen.
    s_renderFinishedFence.Reset();

    vkn::QueueSyncData waitData = { &s_presentFinishedSemaphore, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT };
    vkn::QueueSyncData signalData = { &renderingFinishedSemaphore, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT };

    s_vkDevice.GetQueue().Submit(cmdBuffer, &s_renderFinishedFence, &waitData, &signalData);

    PresentImage(s_nextImageIdx);
}


static void CameraProcessWndEvent(eng::Camera& camera, const eng::WndEvent& event)
{
    static bool firstEvent = true;

    if (event.Is<eng::WndKeyEvent>()) {
        const eng::WndKeyEvent& keyEvent = event.Get<eng::WndKeyEvent>();

        if (keyEvent.IsPressed()) {
            if (keyEvent.key == eng::WndKey::KEY_W) { 
                s_mainCamMovingDir.z = -1.f;
            }
            if (keyEvent.key == eng::WndKey::KEY_S) {
                s_mainCamMovingDir.z = 1.f;
            }
            if (keyEvent.key == eng::WndKey::KEY_A) {
                s_mainCamMovingDir.x = -1.f;
            }
            if (keyEvent.key == eng::WndKey::KEY_D) {
                s_mainCamMovingDir.x = 1.f;
            }
            if (keyEvent.key == eng::WndKey::KEY_E) {
                s_mainCamMovingDir.y = 1.f;
            }
            if (keyEvent.key == eng::WndKey::KEY_Q) {
                s_mainCamMovingDir.y = -1.f;
            }
            if (keyEvent.key == eng::WndKey::KEY_F5) {
                firstEvent = true;
            }
        }

        if (keyEvent.IsReleased()) {
            if (keyEvent.key == eng::WndKey::KEY_W) {
                s_mainCamMovingDir.z = 0;
            }
            if (keyEvent.key == eng::WndKey::KEY_S) {
                s_mainCamMovingDir.z = 0;
            }
            if (keyEvent.key == eng::WndKey::KEY_A) {
                s_mainCamMovingDir.x = 0;
            }
            if (keyEvent.key == eng::WndKey::KEY_D) {
                s_mainCamMovingDir.x = 0;
            }
            if (keyEvent.key == eng::WndKey::KEY_E) {
                s_mainCamMovingDir.y = 0;
            }
            if (keyEvent.key == eng::WndKey::KEY_Q) {
                s_mainCamMovingDir.y = 0;
            }
        }
    } else if (event.Is<eng::WndCursorEvent>()) {
        CORE_ASSERT(s_pWnd->IsCursorRelativeMode());

        static glm::float3 pitchYawRoll = s_mainCamera.GetPitchYawRollDegrees();

        if (firstEvent) {
            firstEvent = false;
        } else {
            const float yaw = s_pWnd->GetCursorDX() / 5.f;
            const float pitch = s_pWnd->GetCursorDY() / 5.f;
            
            pitchYawRoll.x -= pitch;
            pitchYawRoll.y -= yaw;
            
            pitchYawRoll.x = (pitchYawRoll.x > 89.0f) ? 89.0f : pitchYawRoll.x;
            pitchYawRoll.x = (pitchYawRoll.x < -89.0f) ? -89.0f : pitchYawRoll.x;

            pitchYawRoll.z = 0.f;

            glm::float3 cameraDir;
            cameraDir.x = -glm::cos(glm::radians(pitchYawRoll.x)) * glm::sin(glm::radians(pitchYawRoll.y));
            cameraDir.y =  glm::sin(glm::radians(pitchYawRoll.x));
            cameraDir.z = -glm::cos(glm::radians(pitchYawRoll.x)) * glm::cos(glm::radians(pitchYawRoll.y));
            cameraDir = glm::normalize(cameraDir);

            const glm::float3 cameraRight = glm::normalize(glm::cross(cameraDir, M3D_AXIS_Y));
			const glm::float3 cameraUp    = glm::cross(cameraRight, cameraDir);
            const glm::quat newRotation   = glm::normalize(glm::quatLookAt(cameraDir, cameraUp));

            camera.SetRotation(newRotation);
        }
    } else if (event.Is<eng::WndResizeEvent>()) {
        const eng::WndResizeEvent& resizeEvent = event.Get<eng::WndResizeEvent>();

        if (!resizeEvent.IsMinimized() && resizeEvent.height != 0) {
            camera.SetAspectRatio((float)resizeEvent.width / (float)resizeEvent.height);
        }
    }
}


void AppProcessWndEvent(const eng::WndEvent& event)
{
    s_dbgUI.ProcessEvent(event);

    if (event.Is<eng::WndKeyEvent>()) {
        const eng::WndKeyEvent& keyEvent = event.Get<eng::WndKeyEvent>();

        if (keyEvent.key == eng::WndKey::KEY_F5 && keyEvent.IsPressed()) {
            s_flyCameraMode = !s_flyCameraMode;
            s_pWnd->SetCursorRelativeMode(s_flyCameraMode);
        } else if (keyEvent.key == eng::WndKey::KEY_F6 && keyEvent.IsPressed()) {
        #ifdef ENG_DEBUG_DRAW_ENABLED
            s_cullingTestMode = !s_cullingTestMode;

            if (s_cullingTestMode) {
                s_fixedCullCamera = s_mainCamera;
                s_fixedCullCamera.PushPrevState();

                s_cullingTestHzbFrozen = false;
            }
        #endif
        } else if (keyEvent.key == eng::WndKey::KEY_F7 && keyEvent.IsPressed()) {
            // s_csmTestMode = !s_csmTestMode;

            // if (s_csmTestMode) {
            //     for (size_t i = 0; i < CSM_SPLIT_COUNT; ++i) {
            //         s_fixedCamCsmInvViewProjMatr[i] = s_csmCameras[i].GetInvViewProjMatrix();
            //     }
            // }
        }
    }

    if (s_flyCameraMode) {
        CameraProcessWndEvent(s_mainCamera, event);
    }

    if (event.Is<eng::WndResizeEvent>()) {
        const eng::WndResizeEvent& e = event.Get<eng::WndResizeEvent>();

        if (!e.IsMinimized() && e.width != 0 && e.height != 0) {
            s_swapchainRecreateRequired = true;
        }
    }
}


void ProcessFrame()
{
    TM_BEGIN_FRAME("Frame");

    static eng::Timer timer;
    timer.End().GetDuration<float, std::milli>(s_frameTime).Reset();

    s_mainCamera.PushPrevState();
    // for (eng::Camera& cam : s_csmCameras) {
    //     cam.PushPrevState();
    // }

    s_skipRender = false;

    s_pWnd->PullEvents();

    eng::WndEvent event;
    while(s_pWnd->PopEvent(event)) {
        AppProcessWndEvent(event);
    }

    UpdateScene();

    s_skipRender = s_skipRender || s_pWnd->IsMinimized() || s_pWnd->GetWidth() == 0 || s_pWnd->GetHeight() == 0;

    if (!s_skipRender) {
        RenderScene();
    }

    ++s_frameNumber;

    TM_END_FRAME("Frame");
}


int main(int argc, char* argv[])
{
    eng::Timer startupTimer;

    InitWindow();

    const fs::path scenePath = argc > 1 ? fs::path(argv[1]) : fs::path("../assets/LightSponza/Sponza.gltf");
    // const fs::path scenePath = argc > 1 ? fs::path(argv[1]) : fs::path("../assets/IntelSponza/Sponza.gltf");
    // const fs::path scenePath = argc > 1 ? fs::path(argv[1]) : fs::path("../assets/Dragon/Dragon.gltf");
    // const fs::path scenePath = argc > 1 ? fs::path(argv[1]) : fs::path("../assets/GPUOcclusionTest/Occlusion.gltf");
    // const fs::path scenePath = argc > 1 ? fs::path(argv[1]) : fs::path("../assets/ShadowTest/ShadowTest.gltf");

    const std::array skyBoxFaceFilepaths = {
        fs::path("../assets/SkyboxTextures/1024/px.hdr"),
        fs::path("../assets/SkyboxTextures/1024/nx.hdr"),
        fs::path("../assets/SkyboxTextures/1024/py.hdr"),
        fs::path("../assets/SkyboxTextures/1024/ny.hdr"),
        fs::path("../assets/SkyboxTextures/1024/pz.hdr"),
        fs::path("../assets/SkyboxTextures/1024/nz.hdr"),
    };

    std::future<void> sceneLoading = std::async(std::launch::async, LoadScene, scenePath);
    std::future<SkyboxFacesLoadData> skyboxLoading = std::async(std::launch::async, LoadSkyboxFaces, std::span<const fs::path>(skyBoxFaceFilepaths));

    CreateVkInstance();
    CreateVkSurface();    
    CreateVkPhysAndLogicalDevices();

#ifdef ENG_PROFILING_ENABLED
    TM_PROFILER.Create(&s_vkDevice, s_vkPhysDevice.GetFeatures2().features.pipelineStatisticsQuery == VK_TRUE);
    CORE_ASSERT(TM_PROFILER.IsCreated());
#endif

    CreateVkSwapchain();
    CreateVkMemoryAllocator();

    CreateCommonCmdPool();

    CreateImmediateSubmitObjects();

    CreateCommonStagingBuffer();

    CreateDynamicRenderTargets();

    CreateCommonSamplers();
    CreateCommonSMSamplers();
    CreateCommonConstBuffers();
    CreateLightingCommonData();
    CreateDbgDrawResources();
    CreateDescriptors();
    CreatePipelines();

    {
        TM_MARKER_C(0x8b008b, "WaitForSceneLoading");
        sceneLoading.get();
    }

    CreateCamerasData();

    CreateSkybox(skyboxLoading.get());

    s_dbgUI.Create(*s_pWnd, s_vkDevice, s_colorRT8U.GetFormat());

    CreateSyncObjects();
    
    s_pRenderCmdBuffer = s_commonCmdPool.AllocCmdBuffer(VK_COMMAND_BUFFER_LEVEL_PRIMARY);
    s_pRenderCmdBuffer->SetDebugName("RND_CMD_BUFFER");

    UploadGPUResources();
    CreateIBLResources();

    WriteDescriptorSets();

    ImmediateSubmitQueue(s_vkDevice.GetQueue(), [&](vkn::CmdBuffer& cmdBuffer) {
        cmdBuffer.CmdBindDescriptorBuffer(s_descriptorBuffer);

        PrecomputeIBLIrradianceMap(cmdBuffer);
        PrecomputeIBLPrefilteredEnvMap(cmdBuffer);
        PrecomputeIBLBRDFIntergrationLUT(cmdBuffer);
    });

    s_cpuMatTexLoadData.clear();

    CORE_LOG_INFO("Startup finished: %f ms", startupTimer.End().GetDuration<float, std::milli>());

    s_pWnd->SetVisible(true);

    while(!s_pWnd->IsClosed()) {
        ProcessFrame();
    }

    s_vkDevice.WaitIdle();

    return 0;
}