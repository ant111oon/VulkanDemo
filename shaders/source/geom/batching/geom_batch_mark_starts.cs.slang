#include "registers/geom_batching_registers.slang"
#include "registers/common_registers.slang"

#include "common/common_geom_structs.slang"


bool IsSameBatch(in GPU_GeomSortKey a, in GPU_GeomSortKey b)
{
    return
        a.matType == b.matType &&
        a.meshID  == b.meshID &&
        a.lodID   == b.lodID;
}


[shader("compute")]
[numthreads(GEOM_BATCH_CS_GROUP_SIZE, 1, 1)]
void main(SV_GROUP_ID(groupID), SV_DISPATCH_THREAD_ID(dispatchThreadID))
{
    const uint instID = dispatchThreadID.x;
    const uint viewIdx = groupID.y;

    const uint instCount = GEOM_BATCH_SORTED_VIS_INST_COUNT[viewIdx][0];

    if (instID >= instCount) {
        if (instID < COMMON_INST_COUNT) {
            GEOM_BATCH_START_FLAGS_UAV[viewIdx][instID] = 0;
        }
        return;
    }

    if (instID == 0) {
        GEOM_BATCH_START_FLAGS_UAV[viewIdx][instID] = 1;
        return;
    }

    const GPU_GeomSortKey currKey = GEOM_BATCH_SORTED_KEYS[viewIdx][instID];
    const GPU_GeomSortKey prevKey = GEOM_BATCH_SORTED_KEYS[viewIdx][instID - 1];

    GEOM_BATCH_START_FLAGS_UAV[viewIdx][instID] = IsSameBatch(currKey, prevKey) ? 0 : 1;
}