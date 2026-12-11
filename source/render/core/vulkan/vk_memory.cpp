#include "pch.h"

#define VMA_IMPLEMENTATION
#include "vk_memory.h"


namespace vkn
{
    Memory::~Memory()
    {
        Free();
    }


    Memory::Memory(Memory&& memory) noexcept
    {
        *this = std::move(memory);
    }


    Memory& Memory::operator=(Memory&& memory) noexcept
    {
        if (this == &memory) {
            return *this;
        }

        Free();

        m_allocation = std::exchange(memory.m_allocation, VK_NULL_HANDLE);
        m_info = std::exchange(memory.m_info, {});

        return *this;
    }


    Memory& Memory::Free()
    {
        if (!IsAllocated()) {
            return *this;
        }

        Allocator::Inst().FreeMemory(*this);

        return *this;
    }


    Memory& Memory::SetOwner(const void* pOwner)
    {
        if (IsAllocated()) {
            Allocator::Inst().UpdateMemoryOwner(m_allocation, pOwner);
        }

        return *this;
    }


    void* Memory::Map()
    {
        VK_ASSERT(IsAllocated());

        void* pData = nullptr;
        VK_CHECK(vmaMapMemory(Allocator::Inst().Get(), m_allocation, &pData));

        return pData;
    }


    Memory& Memory::Unmap()
    {
        VK_ASSERT(IsAllocated());
        vmaUnmapMemory(Allocator::Inst().Get(), m_allocation);

        return *this;
    }


    VkDeviceMemory Memory::GetDeviceMemory() const
    {
        VK_ASSERT(IsAllocated());
        return m_info.deviceMemory;
    }


    VkDeviceSize Memory::GetSize() const
    {
        VK_ASSERT(IsAllocated());
        return m_info.size;
    }


    uint32_t Memory::GetMemoryTypeIndex() const
    {
        VK_ASSERT(IsAllocated());
        return m_info.memoryType;
    }


    void* Memory::GetMappedData() const
    {
        VK_ASSERT(IsAllocated());
        return m_info.pMappedData;
    }


    Allocator& Allocator::Inst()
    {
        static Allocator allocator;
        return allocator;
    }

    Allocator::~Allocator()
    {
        Destroy();
    }


    Allocator& Allocator::Create(const AllocatorCreateInfo& info)
    {
        if (IsCreated()) {
            VK_LOG_WARN("Recreation of Vulan memory allocator");
            Destroy();
        }

        VK_ASSERT(info.pDevice != nullptr);
        VK_ASSERT(info.pDevice->IsCreated());

        VmaAllocatorCreateInfo createInfo = {};
        createInfo.flags = info.flags;
        createInfo.physicalDevice = info.pDevice->GetPhysDevice().Get();
        createInfo.device = info.pDevice->Get();
        createInfo.preferredLargeHeapBlockSize = info.preferredLargeHeapBlockSize;
        createInfo.instance = info.pDevice->GetPhysDevice().GetInstance().Get();
        createInfo.vulkanApiVersion = info.pDevice->GetPhysDevice().GetInstance().GetApiVersion();

        m_allocator = VK_NULL_HANDLE;
        VK_CHECK(vmaCreateAllocator(&createInfo, &m_allocator));
        VK_ASSERT(m_allocator != VK_NULL_HANDLE);

        m_pDevice = info.pDevice;
        
        return *this;
    }


    Allocator& Allocator::Destroy()
    {
        if (!IsCreated()) {
            return *this;
        }

    #ifdef ENG_PROFILING_ENABLED
        {
            std::scoped_lock lock(m_trackingMutex);
            VK_ASSERT_MSG(m_trackedMemory.empty(), "%zu allocations are still alive on allocator destruction", m_trackedMemory.size());
        }
    #endif

        vmaDestroyAllocator(m_allocator);
        m_allocator = VK_NULL_HANDLE;

        m_pDevice = nullptr;

        return *this;
    }


    Memory Allocator::AllocateBuffer(const VkBufferCreateInfo& createInfo, const AllocationInfo& allocInfo, const MemoryOwner& owner, VkBuffer& outBuffer)
    {
        VK_ASSERT(IsCreated());

        VmaAllocationCreateInfo allocCI = {};
        allocCI.usage = allocInfo.usage;
        allocCI.flags = allocInfo.flags;

        Memory memory;

        // vmaCreateBuffer binds buffer and memory unless VMA_ALLOCATION_CREATE_DONT_BIND_BIT is provided
        VK_CHECK(vmaCreateBuffer(m_allocator, &createInfo, &allocCI, &outBuffer, &memory.m_allocation, &memory.m_info));

        if (memory.IsAllocated()) {
            TrackMemory(memory.m_allocation, owner);
        }

        return memory;
    }


    Memory Allocator::AllocateTexture(const VkImageCreateInfo& createInfo, const AllocationInfo& allocInfo, const MemoryOwner& owner, VkImage& outTexture)
    {
        VK_ASSERT(IsCreated());

        VmaAllocationCreateInfo allocCI = {};
        allocCI.usage = allocInfo.usage;
        allocCI.flags = allocInfo.flags;

        Memory memory;

        // vmaCreateImage binds image and memory unless VMA_ALLOCATION_CREATE_DONT_BIND_BIT is provided
        VK_CHECK(vmaCreateImage(m_allocator, &createInfo, &allocCI, &outTexture, &memory.m_allocation, &memory.m_info));

        if (memory.IsAllocated()) {
            TrackMemory(memory.m_allocation, owner);
        }

        return memory;
    }


    void Allocator::FreeMemory(Memory& memory)
    {
        VK_ASSERT(IsCreated());
        VK_ASSERT(memory.IsAllocated());

        UntrackMemory(memory.m_allocation);

        vmaFreeMemory(m_allocator, memory.m_allocation);

        memory.m_allocation = VK_NULL_HANDLE;
        memory.m_info = {};
    }


#ifdef ENG_PROFILING_ENABLED
    void Allocator::ForEachTrackedMemory(const std::function<void(VmaAllocation allocation, const MemoryOwner& owner)>& func) const
    {
        std::scoped_lock lock(m_trackingMutex);

        for (const auto& [allocation, owner] : m_trackedMemory) {
            func(allocation, owner);
        }
    }
#endif


    void Allocator::TrackMemory(VmaAllocation allocation, const MemoryOwner& owner)
    {
    #ifdef ENG_PROFILING_ENABLED
        VK_ASSERT(owner.pObject);
        VK_ASSERT(owner.type < MemoryOwner::Type::COUNT);

        std::scoped_lock lock(m_trackingMutex);

        const bool isInserted = m_trackedMemory.emplace(allocation, owner).second;
        VK_ASSERT(isInserted);
        (void)isInserted;
    #else
        (void)allocation;
        (void)owner;
    #endif
    }


    void Allocator::UntrackMemory(VmaAllocation allocation)
    {
    #ifdef ENG_PROFILING_ENABLED
        std::scoped_lock lock(m_trackingMutex);

        const size_t erasedCount = m_trackedMemory.erase(allocation);
        VK_ASSERT(erasedCount == 1);
        (void)erasedCount;
    #else
        (void)allocation;
    #endif
    }


    void Allocator::UpdateMemoryOwner(VmaAllocation allocation, const void* pOwner)
    {
    #ifdef ENG_PROFILING_ENABLED
        VK_ASSERT(pOwner);

        std::scoped_lock lock(m_trackingMutex);

        auto it = m_trackedMemory.find(allocation);
        VK_ASSERT(it != m_trackedMemory.end());

        it->second.pObject = pOwner;
    #else
        (void)allocation;
        (void)pOwner;
    #endif
    }


    const VmaAllocator& Allocator::Get() const
    {
        VK_ASSERT(IsCreated());
        return m_allocator;
    }


    Device& Allocator::GetDevice() const
    {
        VK_ASSERT(IsCreated());
        return *m_pDevice;
    }


    bool Allocator::IsCreated() const
    {
        return m_allocator != VK_NULL_HANDLE;
    }
}
