#pragma once

#include "vk_device.h"

#include "core/core.h"

#include <span>
#include <variant>


namespace vkn
{
    class CmdPool;
    class QueryPool;
    class Buffer;
    class Sampler;
    class Texture;
    class TextureView;
    class SCTexture;
    class SCTextureView;
    class DescriptorBuffer;
    class PSOLayout;
    class PSO;


    class BarrierList
    {
        friend class CmdBuffer;

    private:
        enum StateFlags
        {
            FLAG_IS_STARTED,
            FLAG_COUNT,
        };

        struct BufferBarrierData
        {
            Buffer*               pBuffer;
            VkPipelineStageFlags2 dstStageMask;
            VkAccessFlags2        dstAccessMask;
            VkDeviceSize          offset;
            VkDeviceSize          size;
        };

        struct TextureBarrierDataBase
        {
            VkImageLayout         dstLayout;
            VkPipelineStageFlags2 dstStageMask;
            VkAccessFlags2        dstAccessMask;
            VkImageAspectFlags    dstAspectMask;
        };

        struct TextureBarrierData : TextureBarrierDataBase
        {
            uint32_t baseMip;
            uint32_t mipCount;
            uint32_t baseLayer;
            uint32_t layerCount;
            Texture* pTexture;
        };

        struct SCTextureBarrierData : TextureBarrierDataBase
        {
            SCTexture* pTexture;
        };

    public:
        ENG_DECL_CLASS_NO_COPIABLE(BarrierList);

        BarrierList() = default;

        BarrierList& Begin();
        BarrierList& Push();

        BarrierList& AddBufferBarrier(
            Buffer& buffer,
            VkPipelineStageFlags2 dstStageMask,
            VkAccessFlags2 dstAccessMask, 
            VkDeviceSize offset = 0,
            VkDeviceSize size = VK_WHOLE_SIZE);

        BarrierList& AddTextureBarrier(
            Texture& texture,
            VkImageLayout dstLayout,
            VkPipelineStageFlags2 dstStageMask,
            VkAccessFlags2 dstAccessMask, 
            VkImageAspectFlags aspectMask, 
            uint32_t baseMip = 0, 
            uint32_t mipCount = VK_REMAINING_MIP_LEVELS,
            uint32_t baseLayer = 0, 
            uint32_t layerCount = VK_REMAINING_ARRAY_LAYERS);

        BarrierList& AddTextureBarrier(
            SCTexture& texture,
            VkImageLayout dstLayout,
            VkPipelineStageFlags2 dstStageMask,
            VkAccessFlags2 dstAccessMask, 
            VkImageAspectFlags aspectMask);

        size_t GetBufferBarriersCount() const { return m_bufferBarriers.size(); }
        size_t GetTextureBarriersCount() const { return m_textureBarriers.size(); }
        size_t GetSCTextureBarriersCount() const { return m_scTextureBarriers.size(); }
        
        bool IsStarted() const { return m_state.test(FLAG_IS_STARTED); }

    private:
        BarrierList(BarrierList&& list) noexcept = default;
        BarrierList& operator=(BarrierList&& list) noexcept = default;

        BarrierList& Reset();
        BarrierList& End();

        const BufferBarrierData& GetBufferBarrierByIdx(size_t i) const;
        const TextureBarrierData& GetTextureBarrierByIdx(size_t i) const;
        const SCTextureBarrierData& GetSCTextureBarrierByIdx(size_t i) const;

        BarrierList& Swap(BarrierList& list) noexcept;

        bool IsValidOwner() const;

    private:
        CmdBuffer* m_pCmdBufferOwner = nullptr;

        std::vector<BufferBarrierData> m_bufferBarriers;
        std::vector<TextureBarrierData> m_textureBarriers;
        std::vector<SCTextureBarrierData> m_scTextureBarriers;

        std::bitset<FLAG_COUNT> m_state = {};
    };


    struct TextureBlitInfo
    {
        VkImageSubresourceLayers srcSubresource;
        VkOffset3D               srcOffsets[2];
        VkImageSubresourceLayers dstSubresource;
        VkOffset3D               dstOffsets[2];
    };


    struct BufferToTextureCopyInfo
    {
        VkDeviceSize             bufOffset;
        uint32_t                 bufRowLength;
        uint32_t                 bufImageHeight;
        VkImageSubresourceLayers texSubresource;
        VkOffset3D               texOffset;
        VkExtent3D               texExtent;
    };


    struct TextureClearInfo
    {
        float    r, g, b, a;
        float    depth;
        uint32_t stencil;
    };


    struct TextureClearRange
    {
        uint32_t baseMipLevel;
        uint32_t levelCount;
        uint32_t baseArrayLayer;
        uint32_t layerCount;
    };


    struct DescriptorBufferSetBindingInfo
    {
        uint32_t elemIndex; // index of set inside bound descriptor buffer
        uint32_t shaderSetIdx; // index of set in shader
    };


    using RenderAttachmentTexureView = std::variant<TextureView*, SCTextureView*>;

    struct RenderAttachmentInfo
    {
        const void*                pNext       = nullptr;
        RenderAttachmentTexureView view        = (TextureView*)(nullptr);
        RenderAttachmentTexureView resolveView = (TextureView*)(nullptr);
        VkResolveModeFlagBits      resolveMode = VK_RESOLVE_MODE_NONE;
        VkAttachmentLoadOp         loadOp      = VK_ATTACHMENT_LOAD_OP_LOAD;
        VkAttachmentStoreOp        storeOp     = VK_ATTACHMENT_STORE_OP_STORE;
        VkClearValue               clearValue  = {};
    };

    struct RenderInfo
    {
        bool HasDepthAttachment() const;
        bool HasStencilAttachment() const;
        
        uint32_t GetColorAttachmentsCount() const { return colorAttachments.size(); }

        const void*                           pNext = nullptr;
        VkRect2D                              renderArea = {};
        VkRenderingFlags                      flags = 0;
        uint32_t                              layerCount = 1;
        uint32_t                              viewMask = 0;
        std::span<const RenderAttachmentInfo> colorAttachments = {};
        RenderAttachmentInfo                  depthAttachment = {};   // If depthAttachment.view is nullptr than it assumes that there is no depth attachment
        RenderAttachmentInfo                  stencilAttachment = {}; // If stencilAttachment.view is nullptr than it assumes that there is no stencil attachment
    };


    class PushDescriptor
    {
    public:
        static PushDescriptor ConstantBuffer(
            uint32_t binding,
            uint32_t arrayElement,
            const Buffer& buffer,
            VkDeviceSize offset = 0,
            VkDeviceSize size = VK_WHOLE_SIZE);

        static PushDescriptor StorageBuffer(
            uint32_t binding,
            uint32_t arrayElement,
            const Buffer& buffer,
            VkDeviceSize offset = 0,
            VkDeviceSize size = VK_WHOLE_SIZE);

        static PushDescriptor SampledTexture(uint32_t binding, uint32_t arrayElement, const TextureView& view, VkImageLayout layout);
        static PushDescriptor StorageTexture(uint32_t binding, uint32_t arrayElement, const TextureView& view, VkImageLayout layout);
        static PushDescriptor Sampler(uint32_t binding, uint32_t arrayElement, const vkn::Sampler& sampler);

    public:
        PushDescriptor() = default;
        
        void Fill(VkWriteDescriptorSet& write, VkDescriptorBufferInfo& bufferInfoCache, VkDescriptorImageInfo& imageInfoCache) const;

    private:
        PushDescriptor(uint32_t binding, uint32_t arrayElement);

    private:
        struct ConstantBufferRes
        {
            const Buffer* pBuffer = nullptr;
            VkDeviceSize offset = 0;
            VkDeviceSize size = VK_WHOLE_SIZE;
        };

        struct StorageBufferRes
        {
            const Buffer* pBuffer = nullptr;
            VkDeviceSize offset = 0;
            VkDeviceSize size = VK_WHOLE_SIZE;
        };

        struct SampledTextureRes
        {
            const TextureView* pView = nullptr;
            VkImageLayout layout = VK_IMAGE_LAYOUT_UNDEFINED;
        };

        struct StorageTextureRes
        {
            const TextureView* pView = nullptr;
            VkImageLayout layout = VK_IMAGE_LAYOUT_UNDEFINED;
        };

        struct SamplerRes
        {
            const vkn::Sampler* pSampler = nullptr;
        };

        using Resource = std::variant<ConstantBufferRes, StorageBufferRes, SampledTextureRes, StorageTextureRes, SamplerRes>;

        uint32_t m_binding = 0;
        uint32_t m_arrayElement = 0;

        Resource m_resource = ConstantBufferRes{};
    };


    class CmdBuffer final : public DeviceResource<VkCommandBuffer>
    {
        friend class CmdPool;

    public:
        ENG_DECL_CLASS_NO_COPIABLE(CmdBuffer);

        CmdBuffer();
        ~CmdBuffer();
    
        CmdBuffer(CmdBuffer&& cmdBuffer) noexcept;
        CmdBuffer& operator=(CmdBuffer&& cmdBuffer) noexcept;

        CmdBuffer& Reset(VkCommandBufferResetFlags flags = 0);

        CmdBuffer& Begin(VkCommandBufferUsageFlags flags = 0);
        CmdBuffer& End();

        CmdBuffer& CmdResetQueryPool(QueryPool& queryPool, uint32_t firstQuery, uint32_t queryCount);
        CmdBuffer& CmdResetQueryPool(QueryPool& queryPool);
        CmdBuffer& CmdWriteTimestamp(QueryPool& queryPool, VkPipelineStageFlags2 stage, uint32_t queryIndex);
        CmdBuffer& CmdBeginQuery(QueryPool& queryPool, uint32_t queryIndex, VkQueryControlFlags flags = 0);
        CmdBuffer& CmdEndQuery(QueryPool& queryPool, uint32_t queryIndex);

        CmdBuffer& CmdBeginRendering(const RenderInfo& info);
        CmdBuffer& CmdEndRendering();

        CmdBuffer& CmdBindPSO(PSO& pso);

        CmdBuffer& CmdSetViewport(uint32_t firstViewport, uint32_t viewportCount, const VkViewport* pViewports);
        CmdBuffer& CmdSetViewport(float x, float y, float width, float height, float minDepth = 0.f, float maxDepth = 1.f);

        CmdBuffer& CmdSetScissor(uint32_t firstScissor, uint32_t scissorCount, const VkRect2D* pScissors);
        CmdBuffer& CmdSetScissor(int32_t x, int32_t y, uint32_t width, uint32_t height);

        CmdBuffer& CmdSetDepthCompareOp(VkCompareOp op);
        CmdBuffer& CmdSetDepthWriteEnable(VkBool32 enabled);

        CmdBuffer& CmdSetPrimitiveTopology(VkPrimitiveTopology topology);
        CmdBuffer& CmdSetPolygonMode(VkPolygonMode mode);
        CmdBuffer& CmdSetCullMode(VkCullModeFlags mode);

        CmdBuffer& CmdBlitTexture(const Texture& srcTexture, Texture& dstTexture, std::span<const TextureBlitInfo> regions, VkFilter filter);
        CmdBuffer& CmdBlitTexture(const Texture& srcTexture, Texture& dstTexture, const TextureBlitInfo& region, VkFilter filter);
        
        CmdBuffer& CmdFillBuffer(Buffer& buffer, uint32_t value, VkDeviceSize offset = 0, VkDeviceSize size = VK_WHOLE_SIZE);

        CmdBuffer& CmdClearTexture(Texture& texture, const TextureClearInfo& clear, std::span<const TextureClearRange> ranges);
        CmdBuffer& CmdClearTexture(Texture& texture, const TextureClearInfo& clear, const TextureClearRange& range);

        CmdBuffer& CmdCopyBuffer(const Buffer& srcBuffer, Buffer& dstBuffer, std::span<const VkBufferCopy> regions);
        CmdBuffer& CmdCopyBuffer(const Buffer& srcBuffer, Buffer& dstBuffer, const VkBufferCopy& region);
        CmdBuffer& CmdCopyBuffer(const Buffer& srcBuffer, Buffer& dstBuffer, VkDeviceSize size, VkDeviceSize srcOffset = 0, VkDeviceSize dstOffset = 0);
        CmdBuffer& CmdCopyBuffer(const Buffer& srcBuffer, Buffer& dstBuffer);

        CmdBuffer& CmdCopyBuffer(const Buffer& srcBuffer, Texture& dstTexture, std::span<const BufferToTextureCopyInfo> regions);
        CmdBuffer& CmdCopyBuffer(const Buffer& srcBuffer, Texture& dstTexture, const BufferToTextureCopyInfo& region);

        CmdBuffer& CmdCopyTexture(const Texture& srcTexture, Texture& dstTexture, std::span<const VkImageCopy> regions);
        CmdBuffer& CmdCopyTexture(const Texture& srcTexture, Texture& dstTexture, const VkImageCopy& region);

        CmdBuffer& CmdBindIndexBuffer(vkn::Buffer& idxBuffer, VkDeviceSize offset, VkIndexType idxType);

        CmdBuffer& CmdBindDescriptorBuffer(DescriptorBuffer& buffer);
        CmdBuffer& CmdBindDescriptorBufferSets(const PSO& pso, const DescriptorBufferSetBindingInfo& bindigInfo);
        CmdBuffer& CmdBindDescriptorBufferSets(const PSO& pso, std::span<const DescriptorBufferSetBindingInfo> bindigInfos);

        CmdBuffer& CmdPushConstants(PSO& pso, VkShaderStageFlags stagesMask, const void* pData, VkDeviceSize size, VkDeviceSize offset = 0);
        
        template <typename T>
        CmdBuffer& CmdPushConstants(PSO& pso, VkShaderStageFlags stagesMask, const T& data, VkDeviceSize offset = 0)
        {
            static_assert(std::is_trivially_copyable_v<T>, "T must be a trivially copyable type");
            return CmdPushConstants(pso, stagesMask, &data, sizeof(T), offset);
        }

        CmdBuffer& CmdPushDescriptors(const PSO& pso, uint32_t set, std::span<const PushDescriptor> descriptors);
        CmdBuffer& CmdPushDescriptors(const PSO& pso, uint32_t set, const PushDescriptor& descriptor);

        CmdBuffer& CmdDispatch(uint32_t groupCountX, uint32_t groupCountY, uint32_t groupCountZ);
        CmdBuffer& CmdDispatchIndirect(Buffer& argBuffer, VkDeviceSize offset = 0);

        CmdBuffer& CmdDraw(uint32_t vertexCount, uint32_t instanceCount, uint32_t firstVertex, uint32_t firstInstance);
        CmdBuffer& CmdDrawIndexed(uint32_t indexCount, uint32_t instanceCount, uint32_t firstIndex, int32_t vertexOffset, uint32_t firstInstance);
        CmdBuffer& CmdDrawIndexedIndirect(Buffer& argBuffer, VkDeviceSize argBufferOffset, Buffer& countBuffer, VkDeviceSize countBufferOffset, uint32_t maxDrawCount, uint32_t argStride);

        BarrierList& GetBarrierList();
        BarrierList& BeginBarrierList();
        CmdBuffer& CmdPushBarrierList(); // Post list of barriers to command buffer

        Device& GetDevice() const;

        CmdPool& GetOwnerPool() const;

        bool IsStarted() const;
        bool IsRenderingStarted() const;

        bool IsValid() const;

    private:
        enum StateFlags
        {
            FLAG_IS_STARTED,
            FLAG_IS_RENDERING_STARTED,
            FLAG_COUNT,
        };

        using Base = DeviceResource<VkCommandBuffer>;
        using ID = uint16_t;

    private:
        static inline bool IsValidID(ID id) { return id != INVALID_ID; }

    private:
        CmdBuffer(CmdPool* pOwnerPool, VkCommandBufferLevel level, ID id);

        CmdBuffer& Allocate(CmdPool* pOwnerPool, VkCommandBufferLevel level, ID id);
        CmdBuffer& Free();

        CmdBuffer& ResetCache();

        ID GetID() const { return m_ID; }

    private:
        static constexpr ID INVALID_ID = static_cast<ID>(-1);

    private:
        struct PushDescriptorsCache
        {
            void Reserve(size_t capacity);
            void Clear();

            std::vector<VkWriteDescriptorSet>   writes;
            std::vector<VkDescriptorBufferInfo> bufferInfos;
            std::vector<VkDescriptorImageInfo>  imageInfos;
        };

        CmdPool* m_pOwner = nullptr;

        BarrierList m_barrierList;

        PushDescriptorsCache m_pushDescriptorsCache;
        std::vector<VkImageBlit2> m_blitCache;
        std::vector<VkBufferImageCopy2> m_bufImageCopyCache;
        std::vector<VkImageSubresourceRange> m_texSubresCache;
        DescriptorBuffer* m_pDescrBufferBindingCache;
        PSO* m_pPSOCache;
        Buffer* m_pIndexBufferCache;

        ID m_ID = INVALID_ID;

        std::bitset<FLAG_COUNT> m_state = {};
    };


    struct CmdPoolCreateInfo
    {
        Device* pDevice;

        VkCommandPoolCreateFlags flags;
        uint32_t queueFamilyIndex;
        
        uint16_t size;
    };


    class CmdPool final : public DeviceResource<VkCommandPool>
    {
    public:
        ENG_DECL_CLASS_NO_COPIABLE(CmdPool);

        CmdPool() = default;
        CmdPool(const CmdPoolCreateInfo& info);

        ~CmdPool();

        CmdPool(CmdPool&& pool) noexcept;
        CmdPool& operator=(CmdPool&& pool) noexcept;

        CmdPool& Create(const CmdPoolCreateInfo& info);
        CmdPool& Destroy();

        CmdPool& Reset(VkCommandPoolResetFlags flags = 0);

        CmdBuffer* AllocCmdBuffer(VkCommandBufferLevel level);
        CmdPool& FreeCmdBuffer(CmdBuffer& cmdBuffer);

    private:
        using BufferID = CmdBuffer::ID;
        using Base = DeviceResource<VkCommandPool>;

    private:
        BufferID AllocCmdBufferID();
        void FreeCmdBufferID(BufferID id);

    private:
        std::vector<CmdBuffer> m_allocatedBuffers;
        std::vector<BufferID> m_freeIds;
    };
}