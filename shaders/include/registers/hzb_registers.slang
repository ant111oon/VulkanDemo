#ifndef HZB_REGISTERS_H
#define HZB_REGISTERS_H

#include "common/system/sys_constants.slang"


static const uint HZB_BUILD_CS_GROUP_SIZE = 16;
static const uint HZB_GEN_MAX_MIPS_PER_DISPATCH = 5;


struct GPU_HzbGenPushConst
{
    uint2 srcSize;
    uint2 dstBaseMipSize;

    uint dstMipCount;
};

[[vk::push_constant]] GPU_HzbGenPushConst HZB_GEN_CONST;

#define HZB_GEN_SRC_SIZE          HZB_GEN_CONST.srcSize
#define HZB_GEN_DST_BASE_MIP_SIZE HZB_GEN_CONST.dstBaseMipSize
#define HZB_GEN_DST_MIP_COUNT     HZB_GEN_CONST.dstMipCount


[vk::binding(0, DESC_SET_PER_DRAW)] Texture2D HZB_SRC_MIP;
[vk::binding(1, DESC_SET_PER_DRAW)] RWTexture2D HZB_DST_MIP_UAVS[HZB_GEN_MAX_MIPS_PER_DISPATCH];

#endif
