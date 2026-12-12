#pragma once

#ifndef ENG_GFX_API_VULKAN
    #error Invalid graphics API
#endif

#include "core/core.h" 

#include "render/core/vulkan/vk_device.h"
#include "render/core/vulkan/vk_cmd.h"

#include "render/core/vulkan/vk_texture.h"

#include "core/platform/window/window.h"


#ifdef ENG_ENABLE_DBG_DRAW
    #include <imgui.h>
    #include <backends/imgui_impl_vulkan.h>
    #include <backends/imgui_impl_win32.h>

    #include <implot/implot.h>
    #include <ImGuizmo.h>

    #include <unordered_map>
    #include <bitset>
#endif


namespace eng::dbg
{
    class UI
    {
    public:
    #ifdef ENG_ENABLE_DBG_DRAW
        using TexID = ImTextureID;
    #else
        using TexID = uint64_t;
    #endif

    public:
        ENG_DECL_CLASS_NO_COPIABLE(UI);
        ENG_DECL_CLASS_NO_MOVABLE(UI);
    
        UI() = default;
        ~UI();
    
        UI& Create(Window& window, vkn::Device& device, VkFormat rtFormat);
        UI& Destroy();
    
        UI& ProcessEvent(const WndEvent& event);
    
        UI& BeginFrame(float dt);
        UI& EndFrame();
    
        UI& Render(vkn::CmdBuffer& cmdBuffer);
    
        TexID AddTexture(const vkn::TextureView& view);
        UI& AddTexture(const vkn::TextureView& view, TexID& outID);

        UI& RemoveTexture(TexID ID);

        bool IsAnyWindowFocused() const;
    
        bool IsCreated() const;
    
    #ifdef ENG_ENABLE_DBG_DRAW
    private:
        enum StateBits
        {
            BIT_IS_CREATED,
            BIT_COUNT,
        };

        using TextureHash = uint64_t;

        struct Hasher0
        {
            constexpr uint64_t operator()(TextureHash texHash) const { return texHash; }
        };

        struct Hasher1
        {
            constexpr uint64_t operator()(TexID ID) const { return ID; }
        };
    
    private:
        Window* m_pWindow = nullptr;
    
        ImGuiContext* m_pContext = nullptr;
        ImGuiIO* m_pIO = nullptr;

        std::unordered_map<TextureHash, TexID, Hasher0> m_hashToTextureID;
        std::unordered_map<TexID, TextureHash, Hasher1> m_textureIDToHash;

        std::bitset<BIT_COUNT> m_state = {};
    #endif
    };
}