#include "pch.h"

#include "vk_texture.h"
#include "vk_utils.h"


namespace vkn
{
    TextureView::TextureView(const TextureViewCreateInfo& info)
    {
        Create(info);
    }


    TextureView::~TextureView()
    {
        Destroy();
    }


    TextureView::TextureView(TextureView&& view) noexcept
    {
        *this = std::move(view);
    }


    TextureView& TextureView::operator=(TextureView&& view) noexcept
    {
        if (this == &view) {
            return *this;
        }

        Destroy();

        std::swap(m_type, view.m_type);
        std::swap(m_format, view.m_format);
        std::swap(m_subresRange, view.m_subresRange);

        m_pOwner = std::exchange(view.m_pOwner, nullptr);
        m_pPrevSibling = std::exchange(view.m_pPrevSibling, nullptr);
        m_pNextSibling = std::exchange(view.m_pNextSibling, nullptr);

        if (m_pPrevSibling) {
            m_pPrevSibling->m_pNextSibling = this;
        } else if (m_pOwner) {
            m_pOwner->m_pFirstView = this;
        }

        if (m_pNextSibling) {
            m_pNextSibling->m_pPrevSibling = this;
        }

        Base::operator=(std::move(view));

        return *this;
    }


    TextureView& TextureView::Create(const TextureViewCreateInfo& info)
    {
        if (IsCreated()) {
            VK_LOG_WARN("Recreation of texture view %s", GetDebugName().data());
            Destroy();
        }

        const Texture* pOwner = info.pOwner;

        VK_ASSERT(pOwner && pOwner->IsCreated());

        VkImageSubresourceRange subresourceRange = info.subresourceRange;

        if (subresourceRange.levelCount == VK_REMAINING_MIP_LEVELS) {
            subresourceRange.levelCount = pOwner->GetMipCount();    
        }

        if (subresourceRange.layerCount == VK_REMAINING_ARRAY_LAYERS) {
            subresourceRange.layerCount = pOwner->GetLayerCount();    
        }

        VK_ASSERT(subresourceRange.baseMipLevel < std::numeric_limits<decltype(m_subresRange.baseMipLevel)>::max());
        VK_ASSERT(subresourceRange.levelCount < std::numeric_limits<decltype(m_subresRange.levelCount)>::max());
        VK_ASSERT(subresourceRange.baseArrayLayer < std::numeric_limits<decltype(m_subresRange.baseArrayLayer)>::max());
        VK_ASSERT(subresourceRange.layerCount < std::numeric_limits<decltype(m_subresRange.layerCount)>::max());

        VkImageViewCreateInfo imageViewCreateInfo = {};
        imageViewCreateInfo.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
        imageViewCreateInfo.image = pOwner->Get();
        imageViewCreateInfo.viewType = info.type;
        imageViewCreateInfo.format = info.format;
        imageViewCreateInfo.components = info.components;
        imageViewCreateInfo.subresourceRange = subresourceRange;

        Base::Create(&pOwner->GetDevice(), [pOwner, &imageViewCreateInfo](VkImageView& view) {
            VK_CHECK(vkCreateImageView(pOwner->GetDevice().Get(), &imageViewCreateInfo, nullptr, &view));
            return view != VK_NULL_HANDLE;
        });

        VK_ASSERT(IsCreated());

        LinkToOwner(pOwner);

        m_type = info.type;
        m_format = info.format;
        m_subresRange.baseMipLevel = subresourceRange.baseMipLevel;
        m_subresRange.levelCount = subresourceRange.levelCount;
        m_subresRange.baseArrayLayer = subresourceRange.baseArrayLayer;
        m_subresRange.layerCount = subresourceRange.layerCount;

        return *this;
    }


    TextureView& TextureView::Create(const Texture& texture, const VkComponentMapping mapping, const VkImageSubresourceRange& subresourceRange)
    {
        VK_ASSERT(texture.IsCreated());

        TextureViewCreateInfo createInfo = {};
        createInfo.pOwner = &texture;
        createInfo.type = utils::ImageTypeToViewType(texture.GetType());
        createInfo.format = texture.GetFormat();
        createInfo.components = mapping;
        createInfo.subresourceRange = subresourceRange;

        return Create(createInfo);
    }


    TextureView& TextureView::Destroy()
    {
        if (!IsCreated()) {
            return *this;
        }

        Base::Destroy([device = GetDevice().Get()](VkImageView& view) {
            vkDestroyImageView(device, view, nullptr);
        });

        UnlinkFromOwner();
        m_type = {};
        m_format = {};
        m_subresRange = {};

        return *this;
    }


    bool TextureView::CheckLayoutConsistency() const
    {
        const SubresourceRange& range = GetSubresourceRange();
        return GetOwner().CheckLayoutConsistency(range.baseArrayLayer, range.layerCount, range.baseMipLevel, range.levelCount);
    }


    const Texture& TextureView::GetOwner() const
    {
        VK_ASSERT(IsCreated());
        VK_ASSERT_MSG(m_pOwner, "Owner texture object of view %s was destroyed", GetDebugName().data());
        return *m_pOwner;
    }


    VkImageViewType TextureView::GetType() const
    {
        VK_ASSERT(IsValid());
        return m_type;
    }


    VkFormat TextureView::GetFormat() const
    {
        VK_ASSERT(IsValid());
        return m_format;
    }


    const TextureView::SubresourceRange& TextureView::GetSubresourceRange() const
    {
        VK_ASSERT(IsValid());
        return m_subresRange;
    }


    uint32_t TextureView::GetViewBaseMip() const
    {
        return GetSubresourceRange().baseMipLevel; 
    }


    uint32_t TextureView::GetViewMipCount() const
    {
        return GetSubresourceRange().levelCount; 
    }


    uint32_t TextureView::GetViewBaseArrayLayer() const
    {
        return GetSubresourceRange().baseArrayLayer; 
    }


    uint32_t TextureView::GetViewLayerCount() const
    {
        return GetSubresourceRange().layerCount; 
    }


    bool TextureView::IsValid() const
    {
        return IsCreated() && m_pOwner && m_pOwner->IsCreated();
    }


    void TextureView::LinkToOwner(const Texture* pOwner) noexcept
    {
        VK_ASSERT(pOwner);
        VK_ASSERT(!m_pOwner && !m_pPrevSibling && !m_pNextSibling);

        m_pOwner = pOwner;
        m_pNextSibling = pOwner->m_pFirstView;

        if (m_pNextSibling) {
            m_pNextSibling->m_pPrevSibling = this;
        }

        pOwner->m_pFirstView = this;
    }


    void TextureView::UnlinkFromOwner() noexcept
    {
        if (m_pPrevSibling) {
            m_pPrevSibling->m_pNextSibling = m_pNextSibling;
        } else if (m_pOwner) {
            VK_ASSERT(m_pOwner->m_pFirstView == this);
            m_pOwner->m_pFirstView = m_pNextSibling;
        }

        if (m_pNextSibling) {
            m_pNextSibling->m_pPrevSibling = m_pPrevSibling;
        }

        m_pOwner = nullptr;
        m_pPrevSibling = nullptr;
        m_pNextSibling = nullptr;
    }


    Texture::Texture(const TextureCreateInfo& info)
    {
        Create(info);
    }


    Texture::Texture(Texture&& image) noexcept
    {
        *this = std::move(image);
    }


    Texture::~Texture()
    {
        Destroy();
        DetachViews();
    }


    Texture& Texture::operator=(Texture&& image) noexcept
    {
        if (this == &image) {
            return *this;
        }

        Destroy();

        m_memory = std::move(image.m_memory);
        m_memory.SetOwner(this);

        std::swap(m_type, image.m_type);
        std::swap(m_extent, image.m_extent);
        std::swap(m_format, image.m_format);
        std::swap(m_mipCount, image.m_mipCount);
        std::swap(m_layersCount, image.m_layersCount);

        std::swap(m_accessTracker, image.m_accessTracker);

        AdoptViews(image);

        Base::operator=(std::move(image));

        return *this;
    }


    Texture& Texture::Create(const TextureCreateInfo& info)
    {
        if (IsCreated()) {
            VK_LOG_WARN("Recreation of texture %s", GetDebugName().data());
            Destroy();
        }

        VK_ASSERT(info.pDevice && info.pDevice->IsCreated());
        VK_ASSERT(info.pAllocInfo);
        VK_ASSERT(info.mipLevels >= 1);
        VK_ASSERT(info.arrayLayers >= 1);
        VK_ASSERT(Allocator::Inst().IsCreated());

        VkImageCreateInfo ci = {};
        ci.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
        ci.flags = info.flags;
        ci.imageType = info.type;
        ci.format = info.format;
        ci.extent = info.extent;
        ci.mipLevels = info.mipLevels;
        ci.arrayLayers = info.arrayLayers;
        ci.samples = info.samples;
        ci.tiling = info.tiling;
        ci.usage = info.usage;
        ci.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        ci.queueFamilyIndexCount = 0;
        ci.pQueueFamilyIndices = nullptr;
        ci.initialLayout = info.initialLayout;

        Base::Create(info.pDevice, [this, &ci, pAllocInfo = info.pAllocInfo](VkImage& texture) {
            m_memory = Allocator::Inst().AllocateTexture(ci, *pAllocInfo, MemoryOwner{ this, MemoryOwner::Type::TEXTURE }, texture);
            return texture != VK_NULL_HANDLE && m_memory.IsAllocated();
        });

        VK_ASSERT_MSG(IsCreated(), "Failed to create Vulkan texture");
        VK_ASSERT_MSG(m_memory.IsAllocated(), "Failed to allocate Vulkan texture memory");

        m_type = info.type;
        m_extent = info.extent;
        m_format = info.format;
        m_mipCount = info.mipLevels;
        m_layersCount = info.arrayLayers;

        m_accessTracker.Create(info.initialLayout, info.arrayLayers, info.mipLevels);

        return *this;
    }


    Texture& Texture::Destroy()
    {
        if (!IsCreated()) {
            return *this;
        }

        Base::Destroy([vkDevice = GetDevice().Get()](VkImage& texture) {
            vkDestroyImage(vkDevice, texture, nullptr);
        });

        m_memory.Free();

        m_type = {};
        m_extent = {};
        m_format = {};
        m_mipCount = 1;
        m_layersCount = 1;

        m_accessTracker.Destroy();

        return *this;
    }


    TextureAccessTracker& Texture::GetAccessTracker()
    {
        VK_ASSERT(IsCreated());
        return m_accessTracker;
    }


    const TextureAccessTracker& Texture::GetAccessTracker() const
    {
        VK_ASSERT(IsCreated());
        return m_accessTracker;
    }


    void Texture::AdoptViews(Texture& other) noexcept
    {
        TextureView* pFirst = std::exchange(other.m_pFirstView, nullptr);

        if (!pFirst) {
            return;
        }

        TextureView* pLast = pFirst;

        for (TextureView* pView = pFirst; pView != nullptr; pView = pView->m_pNextSibling) {
            pView->m_pOwner = this;
            pLast = pView;
        }

        // Views this object already had (of the image destroyed on move) stay linked, after the adopted ones
        pLast->m_pNextSibling = m_pFirstView;

        if (m_pFirstView) {
            m_pFirstView->m_pPrevSibling = pLast;
        }

        m_pFirstView = pFirst;
    }


    void Texture::DetachViews() noexcept
    {
        TextureView* pView = std::exchange(m_pFirstView, nullptr);

        while (pView) {
            TextureView* pNext = pView->m_pNextSibling;

            pView->m_pOwner = nullptr;
            pView->m_pPrevSibling = nullptr;
            pView->m_pNextSibling = nullptr;

            pView = pNext;
        }
    }


    bool Texture::CheckLayoutConsistency(uint32_t baseLayer, uint32_t layerCount, uint32_t baseMip, uint32_t mipCount) const
    {
        const bool isConsistent = m_accessTracker.CheckLayoutConsistency(baseLayer, layerCount, baseMip, mipCount);

        VK_ASSERT_MSG(isConsistent,
            "Texture %s subresource range (baseLayer: %u, layerCount: %u, baseMip: %u, mipCount: %u) has inconsistent layout", 
            GetDebugName().data(), baseLayer, layerCount, baseMip, mipCount
        );

        return isConsistent;
    }


    bool Texture::CheckLayoutConsistency(uint32_t baseLayer, uint32_t layerCount, uint32_t baseMip, uint32_t mipCount, VkImageLayout layout) const
    {
        const bool isConsistent = m_accessTracker.CheckLayoutConsistency(baseLayer, layerCount, baseMip, mipCount, layout);

        VK_ASSERT_MSG(isConsistent,
            "Texture %s subresource range (baseLayer: %u, layerCount: %u, baseMip: %u, mipCount: %u, layout: %s) has inconsistent layout", 
            GetDebugName().data(), baseLayer, layerCount, baseMip, mipCount, string_VkImageLayout(layout)
        );

        return isConsistent;
    }


    bool Texture::IsColor() const
    {
        return !IsDepth() && !IsStencil() && !IsDepthStencil();
    }


    bool Texture::IsDepth() const
    {
        switch (GetFormat()) {
            case VK_FORMAT_D16_UNORM:
            case VK_FORMAT_X8_D24_UNORM_PACK32:
            case VK_FORMAT_D32_SFLOAT:
                return true;
            default:
                return false;
        }
    }


    bool Texture::IsStencil() const
    {
        switch(GetFormat()) {
            case VK_FORMAT_S8_UINT:
            case VK_FORMAT_D16_UNORM_S8_UINT:
            case VK_FORMAT_D24_UNORM_S8_UINT:
            case VK_FORMAT_D32_SFLOAT_S8_UINT:
                return true;
            default:
                return false;
        }
    }


    bool Texture::IsDepthStencil() const
    {
        switch (GetFormat()) {
            case VK_FORMAT_D16_UNORM_S8_UINT:
            case VK_FORMAT_D24_UNORM_S8_UINT:
            case VK_FORMAT_D32_SFLOAT_S8_UINT:
                return true;
            default:
                return false;
        }
    }


    const Memory& Texture::GetMemory() const
    {
        VK_ASSERT(IsCreated());
        return m_memory;
    }


    VkDeviceSize Texture::GetMemorySize() const
    {
        VK_ASSERT(IsCreated());
        return m_memory.GetSize();
    }


    VkImageType Texture::GetType() const
    {
        VK_ASSERT(IsCreated());
        return m_type;
    }


    VkFormat Texture::GetFormat() const
    {
        VK_ASSERT(IsCreated());
        return m_format;    
    }


    const VkExtent3D& Texture::GetSize() const
    {
        VK_ASSERT(IsCreated());
        return m_extent;    
    }


    uint32_t Texture::GetMipCount() const
    {
        VK_ASSERT(IsCreated());
        return m_mipCount;
    }


    uint32_t Texture::GetLayerCount() const
    {
        VK_ASSERT(IsCreated());
        return m_layersCount;
    }


    uint32_t Texture::GetSizeX() const
    {
        return GetSize().width;
    }


    uint32_t Texture::GetSizeY() const
    {
        return GetSize().height;
    }


    uint32_t Texture::GetSizeZ() const
    {
        return GetSize().depth;
    }


    Sampler::Sampler(const SamplerCreateInfo& info)
    {
        Create(info);
    }


    Sampler::Sampler(Sampler&& sampler) noexcept
    {
        *this = std::move(sampler);
    }


    Sampler::~Sampler()
    {
        Destroy();
    }


    Sampler& Sampler::operator=(Sampler&& sampler) noexcept
    {
        if (this == &sampler) {
            return *this;
        }

        Destroy();

        Base::operator=(std::move(sampler));

        return *this;
    }


    Sampler& Sampler::Create(const SamplerCreateInfo& info)
    {
        if (IsCreated()) {
            VK_LOG_WARN("Recreation of sampler %s", GetDebugName().data());
            Destroy();
        }

        VK_ASSERT(info.pDevice && info.pDevice->IsCreated());

        VkSamplerCreateInfo createInfo = {};

        createInfo.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
        createInfo.magFilter = info.magFilter;
        createInfo.minFilter = info.minFilter;
        createInfo.mipmapMode = info.mipmapMode;
        createInfo.addressModeU = info.addressModeU;
        createInfo.addressModeV = info.addressModeV;
        createInfo.addressModeW = info.addressModeW;
        createInfo.mipLodBias = info.mipLodBias;
        createInfo.anisotropyEnable = info.anisotropyEnable;
        createInfo.maxAnisotropy = info.maxAnisotropy;
        createInfo.compareEnable = info.compareEnable;
        createInfo.compareOp = info.compareOp;
        createInfo.minLod = info.minLod;
        createInfo.maxLod = info.maxLod;
        createInfo.borderColor = info.borderColor;
        createInfo.unnormalizedCoordinates = info.unnormalizedCoordinates;

        Base::Create(info.pDevice, [vkDevice = info.pDevice->Get(), &createInfo](VkSampler& sampler) {
            VK_CHECK(vkCreateSampler(vkDevice, &createInfo, nullptr, &sampler));
            return sampler != VK_NULL_HANDLE;
        });

        VK_ASSERT_MSG(IsCreated(), "Failed to create Vulkan sampler");

        return *this;
    }


    Sampler& Sampler::Destroy()
    {
        if (!IsCreated()) {
            return *this;
        }

        Base::Destroy([device = GetDevice().Get()](VkSampler& sampler) {
            vkDestroySampler(device, sampler, nullptr);
        });

        return *this;
    }
}
