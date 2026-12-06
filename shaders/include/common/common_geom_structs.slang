#ifndef COMMON_GEOM_STRUCTS_H
#define COMMON_GEOM_STRUCTS_H

#include "common/math/bits.slang"
#include "common/math/geom_primitives.slang"


static const uint GEOM_CULL_CS_GROUP_SIZE = 1024;
static const uint GEOM_SORT_CS_GROUP_SIZE = 256;
static const uint GEOM_BATCH_CS_GROUP_SIZE = 512;


static const uint GEOM_SORT_RADIX_BITS = 8u;
static const uint GEOM_SORT_RADIX_BUCKET_COUNT = 1u << GEOM_SORT_RADIX_BITS;
static const uint GEOM_SORT_PASS_COUNT = GPU_GeomSortKey::GEOM_SORT_KEY_TOTAL_BITS / GEOM_SORT_RADIX_BITS;

static const uint GEOM_SORT_RADIX_MASK_WORD_BITS = 32;
static const uint GEOM_SORT_RADIX_MASK_WORD_COUNT = GEOM_SORT_CS_GROUP_SIZE / GEOM_SORT_RADIX_MASK_WORD_BITS;

static const uint GEOM_SORT_RADIX_MASK_COUNT = GEOM_SORT_RADIX_BUCKET_COUNT * GEOM_SORT_RADIX_MASK_WORD_COUNT;


static const uint GEOM_MAX_LOD_COUNT = 6;

static const float3 GEOM_LOD_VIS_COLORS[GEOM_MAX_LOD_COUNT] = {
    float3(0.00f, 1.00f, 0.20f), // LOD 0 - Green
    float3(0.40f, 1.00f, 0.00f), // LOD 1 - Lime
    float3(1.00f, 1.00f, 0.00f), // LOD 2 - Yellow
    float3(1.00f, 0.55f, 0.00f), // LOD 3 - Orange
    float3(1.00f, 0.10f, 0.00f), // LOD 4 - Red
    float3(0.75f, 0.00f, 0.75f), // LOD 5 - Purple
};


enum GPU_GeomStreamID : uint
{
    POSITION,
    NORMAL,
    UV,
    TANGENT,
    COUNT
};


static const uint GEOM_STREAM_POSITION_VERT_SIZE = 8; // half3 + 16 bit padding
static const uint GEOM_STREAM_NORMAL_VERT_SIZE   = 4; // snorm4x8, w unused
static const uint GEOM_STREAM_UV_VERT_SIZE       = 4; // half2
static const uint GEOM_STREAM_TANGENT_VERT_SIZE  = 4; // snorm4x8, w is the bitangent sign


enum GPU_GeomMatType : uint
{
    OPAQUE,
    OPAQUE_DS, // Double sided opaque
    AKILL,
    AKILL_DS, // Double sided akill
    COUNT
};


#define GPU_GEOM_MAT_BITS_PER_TEX_ID 26u
#define GPU_GEOM_MAT_BITS_PER_SAMPLER 6u

struct GPU_GeomMatTex
{
    __init()
    {
        static_assert(sizeof(GPU_GeomMatTex) == sizeof(uint), "Invalid struct size");
        static_assert(GPU_GEOM_MAT_BITS_PER_TEX_ID + GPU_GEOM_MAT_BITS_PER_SAMPLER == 32u, "Geom mat bit overflow");
        
        ID = INVALID_TEX_ID;
        samplerID = 0;
    }

    bool IsValid() { return ID != INVALID_TEX_ID; }

    private static const uint INVALID_TEX_ID = (1u << GPU_GEOM_MAT_BITS_PER_TEX_ID) - 1u;
    private static const uint MAX_SMP_COUNT = (1u << GPU_GEOM_MAT_BITS_PER_SAMPLER);

    private static const uint DEFAULT_SMP_ID = MAX_SMP_COUNT - 1u;

    uint ID        : GPU_GEOM_MAT_BITS_PER_TEX_ID;
    uint samplerID : GPU_GEOM_MAT_BITS_PER_SAMPLER;
};

bool operator==(in GPU_GeomMatTex left, in GPU_GeomMatTex right)
{
    return left.ID == right.ID && left.samplerID == right.samplerID;
}


struct GPU_GeomMaterial
{
    property bool isOpaque
    {
        get { return type == GPU_GeomMatType::OPAQUE || type == GPU_GeomMatType::OPAQUE_DS; }
    }

    property bool isAlphaKill
    {
        get { return type == GPU_GeomMatType::AKILL || type == GPU_GeomMatType::AKILL_DS; }
    }

    property bool isDoubleSided
    {
        get { return type == GPU_GeomMatType::OPAQUE_DS || type == GPU_GeomMatType::AKILL_DS; }
    }

    float4 albedoMult;

    float3 emissiveMult;
    float  alphaRef;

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
    
    private uint2 padding;
};


struct GPU_MeshLOD
{
    uint firstIndex;
    uint indexCount;
};


struct GPU_Mesh
{
    property float3 minPosLCS
    {
        get { return float3(unpackHalf2x16ToFloat(aabbMinMaxLCS.x), unpackHalf2x16ToFloat(aabbMinMaxLCS.y).x); }
    }

    property float3 maxPosLCS
    {
        get { return float3(unpackHalf2x16ToFloat(aabbMinMaxLCS.y).y, unpackHalf2x16ToFloat(aabbMinMaxLCS.z)); }
    }

    property GPU_AABB aabbLCS
    {
        get { return GPU_AABB(minPosLCS, maxPosLCS); }
    }

    uint firstVertex;
    uint vertexCount;

    uint firstLOD; // Index of mesh LOD 0 inside LOD buffer
    uint lodCount;

    private uint3 aabbMinMaxLCS; // x - MIN.xy, y - MIN.z and MAX.x, z - MAX.yz
    private uint padding;
};


struct GPU_GeomInst
{
    __init()
    {
        matrWCS = M3D_IDENTITY_3X4;
        aabbMinWCS = ZEROF3;
        aabbMaxWCS = ZEROF3;
        meshID = 0u;
        materialID = 0u;
    }

    property GPU_AABB aabbWCS
    {
        get { return GPU_AABB(aabbMinWCS, aabbMaxWCS); }
    }

    row_major float3x4 matrWCS;

    private float3 aabbMinWCS;
    uint meshID;

    private float3 aabbMaxWCS;
    uint materialID;
};


struct GPU_GeomSortKey
{
    __init()
    {
        key = ZEROU2;
    }

    __init(in uint matID, in GPU_GeomMatType matType, in uint meshID, in uint lodID, in float depth)
    {
        Construct(matID, matType, meshID, lodID, depth);
    }

    [mutating]
    void Construct(in uint matID, in GPU_GeomMatType matType, in uint meshID, in uint lodID, in float depth)
    {
        static_assert(GPU_GeomMatType::COUNT <= (1 << GEOM_SORT_MAT_TYPE_BITS), "GPU_GeomMatType is out of bit bounds");

        key = ZEROU2;

        this.depth = depth;
        this.lodID = lodID;
        this.meshID = meshID;
        this.materialID = matID;
        this.matType = matType;
    }

    uint GetDigits(in uint offset, in uint bits)
    {
        if (offset >= 32) {
            return bitfieldExtract(key.y, offset - 32, bits);
        }

        if (offset + bits <= 32) {
            return bitfieldExtract(key.x, offset, bits);
        }

        // Digit crosses from key.x into key.y
        const uint loBits = 32 - offset;
        const uint hiBits = bits - loBits;

        const uint lo = bitfieldExtract(key.x, offset, loBits);
        const uint hi = bitfieldExtract(key.y, 0, hiBits);

        return lo | (hi << loBits);
    }

    property GPU_GeomMatType matType
    {
        set { key.y = bitfieldInsert(key.y, (uint)newValue, GEOM_SORT_MAT_TYPE_OFFSET, GEOM_SORT_MAT_TYPE_BITS); }
        get { return GPU_GeomMatType(bitfieldExtract(key.y, GEOM_SORT_MAT_TYPE_OFFSET, GEOM_SORT_MAT_TYPE_BITS)); }
    }

    property uint materialID
    {
        set { key.y = bitfieldInsert(key.y, newValue, GEOM_SORT_MAT_ID_OFFSET, GEOM_SORT_MAT_ID_BITS); }
        get { return bitfieldExtract(key.y, GEOM_SORT_MAT_ID_OFFSET, GEOM_SORT_MAT_ID_BITS); }
    }

    property uint meshID
    {
        set { key.y = bitfieldInsert(key.y, newValue, GEOM_SORT_MESH_OFFSET, GEOM_SORT_MESH_BITS); }
        get { return bitfieldExtract(key.y, GEOM_SORT_MESH_OFFSET, GEOM_SORT_MESH_BITS); }
    }

    property uint lodID
    {
        set { key.y = bitfieldInsert(key.y, newValue, GEOM_SORT_LOD_OFFSET, GEOM_SORT_LOD_BITS); }
        get { return bitfieldExtract(key.y, GEOM_SORT_LOD_OFFSET, GEOM_SORT_LOD_BITS); }
    }

    property float depth
    {
        set { key.x = FloatToSortableUint(newValue); }
        get { return SortableUintToFloat(key.x); }
    }

    static const uint GEOM_SORT_KEY_TOTAL_BITS = 64;

    private static const uint GEOM_SORT_MAT_ID_OFFSET = 0;
    private static const uint GEOM_SORT_MAT_ID_BITS = 11;

    private static const uint GEOM_SORT_LOD_OFFSET = 11;
    private static const uint GEOM_SORT_LOD_BITS = 3;

    private static const uint GEOM_SORT_MESH_OFFSET = 14;
    private static const uint GEOM_SORT_MESH_BITS = 16;

    private static const uint GEOM_SORT_MAT_TYPE_OFFSET = 30;
    private static const uint GEOM_SORT_MAT_TYPE_BITS = 2;

    private uint2 key;
};


struct GPU_DbgCullInstData
{
    uint meshID : 16;
    uint lodID : 3;
    uint matType : 2;
    uint padding : 11;
};

#endif