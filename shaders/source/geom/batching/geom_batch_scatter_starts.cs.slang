#include "registers/geom_batching_registers.slang"
#include "registers/common_registers.slang"

#include "common/common_geom_structs.slang"


[shader("compute")]
[numthreads(GEOM_BATCH_CS_GROUP_SIZE, 1, 1)]
void main(SV_GROUP_ID(groupID), SV_DISPATCH_THREAD_ID(dispatchThreadID))
{
    const uint index = dispatchThreadID.x;
    const uint viewIdx = groupID.y;

    const uint visibleCount = GEOM_BATCH_SORTED_VIS_INST_COUNT[viewIdx][0];

    if (index == 0 && visibleCount == 0) {
        GEOM_BATCH_COUNT[viewIdx][0] = 0;
        return;
    }

    if (index >= visibleCount) {
        return;
    }

    const bool isBatchStart = GEOM_BATCH_START_FLAGS_UAV[viewIdx][index] != 0;
    const uint prefix = GEOM_BATCH_PREFIX[viewIdx][index];

    if (isBatchStart) {
        const uint batchID = prefix;

        GEOM_BATCH_FIRST_INST[viewIdx][batchID] = index;

        const GPU_GeomMatType matType = GEOM_BATCH_SORTED_KEYS[viewIdx][index].matType;
        bool firstBatchOfMatType = index == 0;

        if (index > 0) {
            const GPU_GeomMatType prevMatType = GEOM_BATCH_SORTED_KEYS[viewIdx][index - 1].matType;

            firstBatchOfMatType = prevMatType != matType;
        }

        if (firstBatchOfMatType) {
            GEOM_MAT_TYPE_FIRST_BATCH[viewIdx][(uint)matType] = batchID;
        }
    }

    if (index == visibleCount - 1) {
        GEOM_BATCH_COUNT[viewIdx][0] = prefix + isBatchStart;
    }
}