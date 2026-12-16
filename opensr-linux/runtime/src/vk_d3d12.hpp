// SPDX-License-Identifier: GPL-3.0-or-later
// Vulkan compute backend for D3D12 games running on vkd3d-proton (Wine/Proton). The Windows D3D12 path hands the
// AMD driver's pipeline ELF to IAmdExtD3DDevice5; under vkd3d-proton there is no ELF (RADV exposes none) and no AMD
// D3D12 extension, so the same SPIR-V kernels run as Vulkan compute pipelines on the game's own VkDevice, recorded
// into the game's VkCommandBuffer through vkd3d-proton's ID3D12DXVKInteropDevice1 interop interfaces. Buffers are
// reached by 64-bit device addresses (VK_KHR_buffer_device_address, GL_EXT_buffer_reference as in the SPIR-V); game
// textures are transferred with vkCmdCopyImageToBuffer / vkCmdCopyBufferToImage (the runtime's copy path) or bound
// as descriptors (views).
#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <d3d12.h>
#include <vulkan/vulkan.h>

#include "gpu.hpp"

#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <tuple>
#include <vector>

namespace osr {

// vkd3d-proton interop interfaces (transcribed from include/vkd3d_device_vkd3d_ext.idl, ABI-exact).
struct OsrDxvkInteropDevice : IUnknown {
    virtual HRESULT STDMETHODCALLTYPE GetDXGIAdapter(REFIID, void**) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetInstanceExtensions(UINT*, const char***) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetDeviceExtensions(UINT*, const char***) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetDeviceFeatures(const VkPhysicalDeviceFeatures2**) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetVulkanHandles(VkInstance*, VkPhysicalDevice*, VkDevice*) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetVulkanQueueInfo(ID3D12CommandQueue*, VkQueue*, UINT32*) = 0;
    virtual void STDMETHODCALLTYPE GetVulkanImageLayout(ID3D12Resource*, D3D12_RESOURCE_STATES, VkImageLayout*) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetVulkanResourceInfo(ID3D12Resource*, UINT64*, UINT64*) = 0;
    virtual HRESULT STDMETHODCALLTYPE LockCommandQueue(ID3D12CommandQueue*) = 0;
    virtual HRESULT STDMETHODCALLTYPE UnlockCommandQueue(ID3D12CommandQueue*) = 0;
};
struct OsrDxvkInteropDevice1 : OsrDxvkInteropDevice {
    virtual HRESULT STDMETHODCALLTYPE GetVulkanResourceInfo1(ID3D12Resource*, UINT64*, UINT64*, VkFormat*) = 0;
    virtual HRESULT STDMETHODCALLTYPE CreateInteropCommandQueue(const D3D12_COMMAND_QUEUE_DESC*, UINT32, ID3D12CommandQueue**) = 0;
    virtual HRESULT STDMETHODCALLTYPE CreateInteropCommandAllocator(D3D12_COMMAND_LIST_TYPE, UINT32,
                                                                    ID3D12CommandAllocator**) = 0;
    virtual HRESULT STDMETHODCALLTYPE BeginVkCommandBufferInterop(ID3D12CommandList*, VkCommandBuffer*) = 0;
    virtual HRESULT STDMETHODCALLTYPE EndVkCommandBufferInterop(ID3D12CommandList*) = 0;
};

struct VkGpu {
    VkGpu();
    ~VkGpu();

    bool init(ID3D12Device* dev, OsrDxvkInteropDevice1* interop, std::string& err);

    // recording into the game's command list (vkd3d-proton's VkCommandBuffer), or an own D3D12 list for create-time work
    void bind(ID3D12GraphicsCommandList* cl, uint32_t slot);
    void unbind();
    void begin_own();
    void submit_own();

    Buffer create(uint64_t size);
    Buffer create_upload(uint64_t size);
    void destroy(Buffer& b);
    void upload_batch(const std::vector<D3dGpu::UploadItem>& items);
    void download(const Buffer& b, void* dst, uint64_t size, uint64_t off);

    Kernel load(const std::string& spv_path, uint32_t subgroup);
    void destroy(Kernel& k);
    void dispatch(const Kernel& k, const void* push, uint32_t push_size, uint32_t gx, uint32_t gy, uint32_t gz);
    void barrier();
    void stamp();
    bool read_stamps(uint32_t slot, std::vector<uint64_t>& ts);
    uint64_t timestamp_frequency() const { return ts_freq_; }
    void buffer_usage(uint64_t& device, uint64_t& host) const { device = dev_bytes_; host = host_bytes_; }

    void copy_texture_to_buffer(ID3D12Resource* tex, uint32_t state, const Buffer& dst, uint64_t off, uint32_t pitch,
                                uint32_t w, uint32_t h, uint32_t x0, uint32_t y0);
    void copy_buffer_to_texture(const Buffer& src, uint32_t pitch, ID3D12Resource* tex, uint32_t state, uint32_t w,
                                uint32_t h, uint32_t x0, uint32_t y0);

    bool init_views(std::string& why);
    void srv(ID3D12Resource* r, uint32_t index, uint32_t dxgi_format);
    void uav(ID3D12Resource* r, uint32_t index, uint32_t dxgi_format);
    bool format_supports_storage(uint32_t dxgi_format);
    uint32_t compute_units();

    uint32_t pipelines_built() const { return built_; }

private:
    struct VkBuf {
        VkBuffer buf = VK_NULL_HANDLE;
        VkDeviceMemory mem = VK_NULL_HANDLE;
        void* map = nullptr;
        uint64_t size = 0;
        uint64_t alloc_size = 0;
        bool host = false;
        bool dead = false;
    };
    struct SlotViews {
        VkImageView srv[kViewSrvs] = {};
        VkImageLayout srv_layout[kViewSrvs] = {};
        VkImageView uav[kViewUavs] = {};
        VkImageLayout uav_layout[kViewUavs] = {};
    };

    void barrier_all();
    void begin_record(ID3D12GraphicsCommandList* cl);
    void end_record();
    VkBuf* make_buf(uint64_t size, bool host, bool bda, bool map);
    void free_buf(VkBuf* b);
    void wait_own();
    VkImageLayout layout_of(ID3D12Resource* r, uint32_t state);
    void image_info(ID3D12Resource* r, VkImage& image, VkFormat& fmt);
    VkImageView get_view(VkImage image, VkFormat fmt, uint32_t aspect, bool storage);
    VkFormat view_format_for(ID3D12Resource* r, VkFormat actual, uint32_t dxgi_fmt, VkImageAspectFlags& aspect);
    VkDescriptorSet view_set_for(const Kernel& k);

    ID3D12Device* dev_ = nullptr;
    OsrDxvkInteropDevice1* interop_ = nullptr;
    VkInstance inst_ = VK_NULL_HANDLE;
    VkPhysicalDevice phys_ = VK_NULL_HANDLE;
    VkDevice vk_ = VK_NULL_HANDLE;
    VkPhysicalDeviceMemoryProperties memp_{};
    uint32_t api_ver_ = VK_API_VERSION_1_3;
    bool views_enabled_ = false;

    VkPipelineLayout layout_ = VK_NULL_HANDLE;
    VkDescriptorSetLayout vset_ = VK_NULL_HANDLE;
    VkPipelineLayout vlayout_ = VK_NULL_HANDLE;
    VkDescriptorSetLayout vset_tex_ = VK_NULL_HANDLE;
    VkPipelineLayout vlayout_tex_ = VK_NULL_HANDLE;
    VkSampler sampler_ = VK_NULL_HANDLE;
    VkDescriptorPool dpool_ = VK_NULL_HANDLE;
    VkImage dummy_img_ = VK_NULL_HANDLE;
    VkDeviceMemory dummy_mem_ = VK_NULL_HANDLE;
    VkImageView dummy_view_ = VK_NULL_HANDLE;

    ID3D12CommandQueue* own_q_ = nullptr;
    ID3D12CommandAllocator* own_ca_ = nullptr;
    ID3D12GraphicsCommandList* own_list_ = nullptr;
    ID3D12Fence* own_fence_ = nullptr;
    uint64_t own_fv_ = 0;
    HANDLE own_event_ = nullptr;
    std::mutex own_m_;

    ID3D12GraphicsCommandList* cl_ = nullptr;
    VkCommandBuffer cmd_ = VK_NULL_HANDLE;
    uint32_t slot_ = 0;
    bool in_interop_ = false;
    bool own_active_ = false;
    const Kernel* bound_ = nullptr;
    VkDescriptorSet bound_set_ = VK_NULL_HANDLE;
    bool dirty_ = false;
    uint32_t built_ = 0;
    VkQueryPool ts_pool_ = VK_NULL_HANDLE;
    uint32_t ts_n_ = 0;
    uint64_t ts_freq_ = 1;
    uint64_t dev_bytes_ = 0, host_bytes_ = 0;

    std::vector<VkBuf*> bufs_;
    std::vector<VkBuf*> trash_;
    std::vector<VkPipeline> trash_pipes_;
    std::map<std::tuple<uint64_t, uint32_t, uint32_t, uint32_t>, VkImageView> view_cache_;
    std::map<std::pair<uint64_t, uint64_t>, VkDescriptorSet> view_sets_;
    SlotViews slots_[D3dGpu::kSlots];
    uint64_t view_res_[D3dGpu::kSlots][kViewSrvs + kViewUavs] = {};
};

}  // namespace osr
