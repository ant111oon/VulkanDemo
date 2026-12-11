#pragma once

#include "vk_device.h"
#include "vk_memory.h"

#include "vk_resource_access_tracker.h"


namespace vkn
{
    class Texture;


    struct TextureViewCreateInfo
    {
        const Texture*          pOwner;

        VkImageViewType         type;
        VkFormat                format;
        VkComponentMapping      components;
        VkImageSubresourceRange subresourceRange;
    };


    class TextureView final : public DeviceResource<VkImageView>
    {
        friend class Texture;

    public:
        struct SubresourceRange
        {
            uint8_t baseMipLevel = 0;
            uint8_t levelCount = 0;
            uint8_t baseArrayLayer = 0;
            uint8_t layerCount = 0;
        };

    public:
        ENG_DECL_CLASS_NO_COPIABLE(TextureView);

        TextureView() = default;
        TextureView(const TextureViewCreateInfo& info);

        ~TextureView();

        TextureView(TextureView&& view) noexcept;
        TextureView& operator=(TextureView&& view) noexcept;

        TextureView& Create(const TextureViewCreateInfo& info);
        TextureView& Create(const Texture& texture, const VkComponentMapping mapping, const VkImageSubresourceRange& subresourceRange);
        
        TextureView& Destroy();

        bool CheckLayoutConsistency() const;

        const Texture& GetOwner() const;

        VkImageViewType GetType() const;
        VkFormat GetFormat() const;

        const SubresourceRange& GetSubresourceRange() const;

        uint32_t GetViewBaseMip() const;
        uint32_t GetViewMipCount() const;
        uint32_t GetViewBaseArrayLayer() const;
        uint32_t GetViewLayerCount() const;

        bool IsValid() const;

    private:
        using Base = DeviceResource<VkImageView>;

        void LinkToOwner(const Texture* pOwner) noexcept;
        void UnlinkFromOwner() noexcept;

    private:
        const Texture* m_pOwner = nullptr;

        TextureView* m_pPrevSibling = nullptr;
        TextureView* m_pNextSibling = nullptr;

        VkImageViewType m_type = {};
        VkFormat m_format = {};
        SubresourceRange m_subresRange = {};
    };


    struct TextureCreateInfo
    {
        Device* pDevice;

        VkImageType           type;
        VkExtent3D            extent;
        VkFormat              format;
        VkImageUsageFlags     usage; 
        VkImageLayout         initialLayout;
        VkImageCreateFlags    flags;
        uint32_t              mipLevels;
        uint32_t              arrayLayers;
        VkSampleCountFlagBits samples;
        VkImageTiling         tiling;
        
        const AllocationInfo* pAllocInfo;
    };


    class Texture final : public DeviceResource<VkImage>
    {
        friend class CmdBuffer;
        friend class DescriptorBuffer;
        friend class TextureView;

        struct AccessState;

    public:
        ENG_DECL_CLASS_NO_COPIABLE(Texture);

        Texture() = default;
        Texture(const TextureCreateInfo& info);

        ~Texture();

        Texture(Texture&& image) noexcept;
        Texture& operator=(Texture&& image) noexcept;

        Texture& Create(const TextureCreateInfo& info);
        Texture& Destroy();

        // Check if mips from baseMip to baseMip + mipCount - 1 in layers from baseLayer to baseLayer + layerCount - 1 have same layout
        bool CheckLayoutConsistency(uint32_t baseLayer, uint32_t layerCount, uint32_t baseMip, uint32_t mipCount) const;
        // Check if mips from baseMip to baseMip + mipCount - 1 in layers from baseLayer to baseLayer + layerCount - 1 have same layout - "layout"
        bool CheckLayoutConsistency(uint32_t baseLayer, uint32_t layerCount, uint32_t baseMip, uint32_t mipCount, VkImageLayout layout) const;

        bool IsColor() const;
        bool IsDepth() const;
        bool IsStencil() const;
        bool IsDepthStencil() const;

        const Memory& GetMemory() const;
        VkDeviceSize GetMemorySize() const;

        VkImageType GetType() const;
        VkFormat GetFormat() const;

        const VkExtent3D& GetSize() const;

        uint32_t GetMipCount() const;
        uint32_t GetLayerCount() const;

        uint32_t GetSizeX() const;
        uint32_t GetSizeY() const;
        uint32_t GetSizeZ() const;

        const TextureAccessTracker& GetAccessTracker() const;
        
    private:
        TextureAccessTracker& GetAccessTracker();

        void AdoptViews(Texture& other) noexcept;
        void DetachViews() noexcept;

    private:
        using Base = DeviceResource<VkImage>;

        // Head of the intrusive list of views created from this texture object (see TextureView::m_pPrevSibling).
        // Mutable: views reference their owner as const, and the list is bookkeeping, not texture state
        mutable TextureView* m_pFirstView = nullptr;

        Memory m_memory;

        VkImageType m_type = {};
        VkExtent3D m_extent = {};
        VkFormat m_format = {};

        uint32_t m_mipCount = 1;
        uint32_t m_layersCount = 1;
 
        TextureAccessTracker m_accessTracker = {};
    };


    struct SamplerCreateInfo
    {
        Device* pDevice;

        VkSamplerCreateFlags    flags;
        VkFilter                magFilter;
        VkFilter                minFilter;
        VkSamplerMipmapMode     mipmapMode;
        VkSamplerAddressMode    addressModeU;
        VkSamplerAddressMode    addressModeV;
        VkSamplerAddressMode    addressModeW;
        float                   mipLodBias;
        VkBool32                anisotropyEnable;
        float                   maxAnisotropy;
        VkBool32                compareEnable;
        VkCompareOp             compareOp;
        float                   minLod;
        float                   maxLod;
        VkBorderColor           borderColor;
        VkBool32                unnormalizedCoordinates;
    };


    class Sampler final : public DeviceResource<VkSampler>
    {
    public:
        ENG_DECL_CLASS_NO_COPIABLE(Sampler);

        Sampler() = default;
        Sampler(const SamplerCreateInfo& info);

        ~Sampler();

        Sampler(Sampler&& sampler) noexcept;
        Sampler& operator=(Sampler&& sampler) noexcept;

        Sampler& Create(const SamplerCreateInfo& info);
        Sampler& Destroy();

    private:
        using Base = DeviceResource<VkSampler>;
    };
}