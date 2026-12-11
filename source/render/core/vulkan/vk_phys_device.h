#pragma once

#include "vk_instance.h"

#include <string_view>
#include <vector>


namespace vkn
{
    struct PhysicalDevicePropertiesRequirenments
    {
        VkPhysicalDeviceType deviceType;
    };


    struct PhysicalDeviceCreateInfo
    {
        Instance* pInstance;
        const PhysicalDevicePropertiesRequirenments* pPropertiesRequirenments;
    };


    class PhysicalDevice final : public Handle<VkPhysicalDevice>
    {
    public:
        static PhysicalDevice& Inst();

    public:
        ENG_DECL_CLASS_NO_COPIABLE(PhysicalDevice);
        ENG_DECL_CLASS_NO_MOVABLE(PhysicalDevice);

        ~PhysicalDevice();

        PhysicalDevice& Create(const PhysicalDeviceCreateInfo& info);
        PhysicalDevice& Destroy();

        const VkPhysicalDeviceMemoryProperties& GetMemoryProperties() const;

        const VkPhysicalDeviceProperties2& GetProperties() const;

        const VkPhysicalDeviceDescriptorBufferPropertiesEXT& GetDescBufferProperties() const;

        const VkPhysicalDeviceVulkan11Features& GetFeatures11() const;
        const VkPhysicalDeviceVulkan12Features& GetFeatures12() const;
        const VkPhysicalDeviceVulkan13Features& GetFeatures13() const;
        const VkPhysicalDeviceFeatures2& GetFeatures2() const;

        bool IsExtensionSupported(std::string_view extensionName) const;

        const Instance& GetInstance() const;
        Instance& GetInstance();

    private:
        PhysicalDevice() = default;

    private:
        using Base = Handle<VkPhysicalDevice>;

    private:
        Instance* m_pInstance = nullptr;

        VkPhysicalDeviceMemoryProperties m_memoryProps = {};
        VkPhysicalDeviceProperties2 m_deviceProps = {};
        VkPhysicalDeviceDescriptorBufferPropertiesEXT m_deviceDescBufferProps = {};

        VkPhysicalDeviceExtendedDynamicState3FeaturesEXT m_extendedDynStateFeatures = {};
        VkPhysicalDeviceVulkan13Features m_features13 = {};
        VkPhysicalDeviceVulkan12Features m_features12 = {};
        VkPhysicalDeviceVulkan11Features m_features11 = {};
        VkPhysicalDeviceFeatures2 m_features2 = {};

        std::vector<VkExtensionProperties> m_extensionProps;
    };
}