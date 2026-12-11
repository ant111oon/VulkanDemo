#pragma once

#include "vk_device.h"

#include <vk_mem_alloc.h>

#include <functional>

#ifdef ENG_PROFILING_ENABLED
#include <mutex>
#include <unordered_map>
#endif


namespace vkn
{
    struct AllocationInfo
    {
        VmaAllocationCreateFlags flags;
        VmaMemoryUsage           usage;
    };


    struct AllocatorCreateInfo
    {
        Device* pDevice;

        VmaAllocatorCreateFlags flags;

        // Preferred size of a single `VkDeviceMemory` block to be allocated from large heaps > 1 GiB. Optional.
        // Set to 0 to use default, which is currently 256 MiB.
        VkDeviceSize preferredLargeHeapBlockSize;
    };


    struct MemoryOwner
    {
        enum class Type : uint8_t { BUFFER, TEXTURE, COUNT };

        const void* pObject;
        Type type;
    };


    class Memory final
    {
        friend class Allocator;

    public:
        ENG_DECL_CLASS_NO_COPIABLE(Memory);

        Memory() = default;
        ~Memory();

        Memory(Memory&& memory) noexcept;
        Memory& operator=(Memory&& memory) noexcept;

        Memory& Free();
        Memory& SetOwner(const void* pOwner);

        void* Map();
        Memory& Unmap();

        VmaAllocation Get() const { return m_allocation; }

        VkDeviceMemory GetDeviceMemory() const;
        VkDeviceSize GetSize() const;
        uint32_t GetMemoryTypeIndex() const;

        // Pointer to persistently mapped memory (VMA_ALLOCATION_CREATE_MAPPED_BIT), null otherwise
        void* GetMappedData() const;

        bool IsAllocated() const { return m_allocation != VK_NULL_HANDLE; }

    private:
        VmaAllocation     m_allocation = VK_NULL_HANDLE;
        VmaAllocationInfo m_info = {};
    };


    class Allocator final
    {
        friend class Memory;

    public:
        static Allocator& Inst();

    public:
        ENG_DECL_CLASS_NO_COPIABLE(Allocator);
        ENG_DECL_CLASS_NO_MOVABLE(Allocator);

        ~Allocator();

        Allocator& Create(const AllocatorCreateInfo& info);
        Allocator& Destroy();

        Memory AllocateBuffer(const VkBufferCreateInfo& createInfo, const AllocationInfo& allocInfo, const MemoryOwner& owner, VkBuffer& outBuffer);
        Memory AllocateTexture(const VkImageCreateInfo& createInfo, const AllocationInfo& allocInfo, const MemoryOwner& owner, VkImage& outTexture);

    #ifdef ENG_PROFILING_ENABLED
        // Runs under the tracking lock: func must not allocate or free memory
        void ForEachTrackedMemory(const std::function<void(VmaAllocation allocation, const MemoryOwner& owner)>& func) const;
    #endif

        const VmaAllocator& Get() const;
        Device& GetDevice() const;

        bool IsCreated() const;

    private:
        Allocator() = default;

        void FreeMemory(Memory& memory);

        void TrackMemory(VmaAllocation allocation, const MemoryOwner& owner);
        void UntrackMemory(VmaAllocation allocation);
        void UpdateMemoryOwner(VmaAllocation allocation, const void* pOwner);

    private:
        Device* m_pDevice = nullptr;

        VmaAllocator m_allocator = VK_NULL_HANDLE;

    #ifdef ENG_PROFILING_ENABLED
        mutable std::mutex m_trackingMutex;
        std::unordered_map<VmaAllocation, MemoryOwner> m_trackedMemory;
    #endif
    };
}
