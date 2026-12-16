// SPDX-License-Identifier: GPL-3.0-or-later
// Vulkan compute backend for vkd3d-proton (see vk_d3d12.hpp).
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d12.h>
#include <vulkan/vulkan.h>

#include "gpu.hpp"
#include "path_u8.hpp"
#include "vk_d3d12.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <set>
#include <stdexcept>

#ifdef OPENSR_VK_LAZY
extern "C" void osr_vk_load(void);
extern "C" const char* osr_vk_source;
#endif

namespace osr {

namespace {

constexpr GUID kIID_Interop0 = {0x39da4e09, 0xbd1c, 0x4198, {0x9f, 0xae, 0x86, 0xbb, 0xe3, 0xbe, 0x41, 0xfd}};
constexpr GUID kIID_Interop1 = {0x902d8115, 0x59eb, 0x4406, {0x95, 0x18, 0xfe, 0x00, 0xf9, 0x91, 0xee, 0x65}};

void vk_check(VkResult r, const char* what) {
    if (r != VK_SUCCESS) {
        char b[160];
        snprintf(b, sizeof b, "%s failed (VkResult %d)", what, int(r));
        throw std::runtime_error(b);
    }
}
void hr_check(HRESULT hr, const char* what) {
    if (FAILED(hr)) {
        char b[160];
        snprintf(b, sizeof b, "%s failed (0x%08lx)", what, (unsigned long)hr);
        throw std::runtime_error(b);
    }
}
bool vk_dbg() {
    static int on = -1;
    if (on < 0) {
        char b[8] = {};
        on = GetEnvironmentVariableA("OSR_VK_DEBUG", b, sizeof b) > 0 ? 1 : 0;
    }
    return on == 1;
}

bool is_depth_vk(VkFormat f) {
    switch (f) {
    case VK_FORMAT_D16_UNORM:
    case VK_FORMAT_D32_SFLOAT:
    case VK_FORMAT_D24_UNORM_S8_UINT:
    case VK_FORMAT_D32_SFLOAT_S8_UINT:
    case VK_FORMAT_X8_D24_UNORM_PACK32:
        return true;
    default:
        return false;
    }
}

bool dxgi_looks_depth(DXGI_FORMAT f) {
    switch (f) {
    case DXGI_FORMAT_D32_FLOAT:
    case DXGI_FORMAT_D32_FLOAT_S8X24_UINT:
    case DXGI_FORMAT_D24_UNORM_S8_UINT:
    case DXGI_FORMAT_D16_UNORM:
    case DXGI_FORMAT_R32_TYPELESS:
    case DXGI_FORMAT_R32G8X24_TYPELESS:
    case DXGI_FORMAT_R32_FLOAT_X8X24_TYPELESS:
    case DXGI_FORMAT_R24G8_TYPELESS:
    case DXGI_FORMAT_R24_UNORM_X8_TYPELESS:
        return true;
    default:
        return false;
    }
}

VkFormat dxgi_to_vk(DXGI_FORMAT f) {
    switch (f) {
    case DXGI_FORMAT_R8G8B8A8_UNORM: case DXGI_FORMAT_R8G8B8A8_TYPELESS: return VK_FORMAT_R8G8B8A8_UNORM;
    case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB: return VK_FORMAT_R8G8B8A8_SRGB;
    case DXGI_FORMAT_B8G8R8A8_UNORM: case DXGI_FORMAT_B8G8R8A8_TYPELESS:
    case DXGI_FORMAT_B8G8R8X8_UNORM: case DXGI_FORMAT_B8G8R8X8_TYPELESS: return VK_FORMAT_B8G8R8A8_UNORM;
    case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB: case DXGI_FORMAT_B8G8R8X8_UNORM_SRGB: return VK_FORMAT_B8G8R8A8_SRGB;
    case DXGI_FORMAT_R10G10B10A2_UNORM: case DXGI_FORMAT_R10G10B10A2_TYPELESS: return VK_FORMAT_A2B10G10R10_UNORM_PACK32;
    case DXGI_FORMAT_R16G16B16A16_FLOAT: case DXGI_FORMAT_R16G16B16A16_TYPELESS: return VK_FORMAT_R16G16B16A16_SFLOAT;
    case DXGI_FORMAT_R16G16_FLOAT: case DXGI_FORMAT_R16G16_TYPELESS: return VK_FORMAT_R16G16_SFLOAT;
    case DXGI_FORMAT_R32G32_FLOAT: case DXGI_FORMAT_R32G32_TYPELESS: return VK_FORMAT_R32G32_SFLOAT;
    case DXGI_FORMAT_R32_FLOAT: case DXGI_FORMAT_R32_TYPELESS: return VK_FORMAT_R32_SFLOAT;
    case DXGI_FORMAT_D32_FLOAT: return VK_FORMAT_D32_SFLOAT;
    case DXGI_FORMAT_D32_FLOAT_S8X24_UINT: case DXGI_FORMAT_R32G8X24_TYPELESS:
    case DXGI_FORMAT_R32_FLOAT_X8X24_TYPELESS: return VK_FORMAT_D32_SFLOAT_S8_UINT;
    case DXGI_FORMAT_R16_FLOAT: return VK_FORMAT_R16_SFLOAT;
    case DXGI_FORMAT_R16_UNORM: case DXGI_FORMAT_R16_TYPELESS: return VK_FORMAT_R16_UNORM;
    case DXGI_FORMAT_D16_UNORM: return VK_FORMAT_D16_UNORM;
    case DXGI_FORMAT_R11G11B10_FLOAT: return VK_FORMAT_B10G11R11_UFLOAT_PACK32;
    case DXGI_FORMAT_R9G9B9E5_SHAREDEXP: return VK_FORMAT_E5B9G9R9_UFLOAT_PACK32;
    case DXGI_FORMAT_R32G32B32A32_FLOAT: case DXGI_FORMAT_R32G32B32A32_TYPELESS: return VK_FORMAT_R32G32B32A32_SFLOAT;
    case DXGI_FORMAT_D24_UNORM_S8_UINT: case DXGI_FORMAT_R24G8_TYPELESS:
    case DXGI_FORMAT_R24_UNORM_X8_TYPELESS: return VK_FORMAT_D24_UNORM_S8_UINT;
    default: return VK_FORMAT_UNDEFINED;
    }
}

uint32_t vk_texel_bytes(VkFormat f, bool depth_aspect) {
    switch (f) {
    case VK_FORMAT_R8_UNORM: case VK_FORMAT_R8_SNORM: case VK_FORMAT_R8_UINT: case VK_FORMAT_R8_SRGB: return 1;
    case VK_FORMAT_R8G8_UNORM: case VK_FORMAT_R8G8_SNORM: case VK_FORMAT_R16_SFLOAT: case VK_FORMAT_R16_UNORM:
    case VK_FORMAT_R16_SNORM: case VK_FORMAT_D16_UNORM: return 2;
    case VK_FORMAT_R16G16B16A16_SFLOAT: case VK_FORMAT_R16G16B16A16_UNORM: case VK_FORMAT_R32G32_SFLOAT:
    case VK_FORMAT_R32G32_UINT: case VK_FORMAT_R32G32_SINT: return 8;
    case VK_FORMAT_R32G32B32A32_SFLOAT: return 16;
    case VK_FORMAT_R32_SFLOAT: case VK_FORMAT_D32_SFLOAT: return 4;
    case VK_FORMAT_D32_SFLOAT_S8_UINT: case VK_FORMAT_D24_UNORM_S8_UINT: case VK_FORMAT_X8_D24_UNORM_PACK32:
        return depth_aspect ? 4 : 4;
    default: return 4;
    }
}

std::wstring reg_string(HKEY k, const wchar_t* name) {
    DWORD type = 0, sz = 0;
    if (RegQueryValueExW(k, name, nullptr, &type, nullptr, &sz) != ERROR_SUCCESS || !sz) return {};
    std::vector<uint8_t> buf(sz + 4, 0);
    if (RegQueryValueExW(k, name, nullptr, &type, buf.data(), &sz) != ERROR_SUCCESS) return {};
    if (type == REG_SZ || type == REG_EXPAND_SZ) return std::wstring(reinterpret_cast<wchar_t*>(buf.data()));
    if (type == REG_BINARY) {
        size_t n = sz / sizeof(wchar_t);
        auto* w = reinterpret_cast<wchar_t*>(buf.data());
        while (n && !w[n - 1]) --n;
        return std::wstring(w, n);
    }
    return {};
}

int amd_arch_from_device(uint32_t dev) {
    // RDNA4: Navi 48 / Navi 44
    switch (dev) {
    case 0x7550: case 0x7551: case 0x7590: return 2;
    // RDNA3: Navi 31 / 32 / 33 and the RDNA3 / 3.5 integrated parts
    case 0x7448: case 0x7449: case 0x744a: case 0x744b: case 0x744c: case 0x745e:
    case 0x7460: case 0x7461: case 0x7470: case 0x747e:
    case 0x73f0: case 0x7480: case 0x7481: case 0x7483: case 0x7487: case 0x7489: case 0x748b: case 0x7499: case 0x749f:
    case 0x15bf: case 0x15c8: case 0x1900: case 0x1901: case 0x1902: case 0x150e: case 0x1586: case 0x1114:
        return 1;
    default: return 0;
    }
}

}  // namespace

bool vk_interop_available(ID3D12Device* dev) {
    if (!dev) return false;
    OsrDxvkInteropDevice1* i1 = nullptr;
    if (FAILED(dev->QueryInterface(kIID_Interop1, reinterpret_cast<void**>(&i1))) || !i1) return false;
    VkInstance inst = VK_NULL_HANDLE;
    VkPhysicalDevice phys = VK_NULL_HANDLE;
    VkDevice vkdev = VK_NULL_HANDLE;
    const HRESULT hr = i1->GetVulkanHandles(&inst, &phys, &vkdev);
    i1->Release();
    return SUCCEEDED(hr) && inst && phys && vkdev;
}

// Real adapter identity of the AMD GPU from the Windows device registry (the keys Wine fills from the host PCI
// device). DXGI, D3DKMT and Vulkan can all be spoofed by the game's GPU spoofer; the class key is not.
AdapterInfo real_adapter_info(const std::wstring& cache_base) {
    AdapterInfo a;
    auto parse_ids = [](const std::wstring& mid, uint32_t& ven, uint32_t& dev) {
        std::wstring low = mid;
        std::transform(low.begin(), low.end(), low.begin(), [](wchar_t c) { return wchar_t(towlower(c)); });
        auto grab = [&](const wchar_t* key, uint32_t& out) {
            const size_t p = low.find(key);
            if (p == std::wstring::npos) return;
            const wchar_t* s = low.c_str() + p + wcslen(key);
            wchar_t tmp[5] = {};
            for (int i = 0; i < 4 && iswxdigit(s[i]); ++i) tmp[i] = s[i];
            if (tmp[0]) out = uint32_t(wcstoul(tmp, nullptr, 16));
        };
        grab(L"ven_", ven);
        grab(L"dev_", dev);
    };
    // PCI device ids of AMD adapters from the Enum tree (the class key usually has no MatchingDeviceId on Wine)
    std::vector<std::pair<uint32_t, std::wstring>> pci;
    {
        HKEY ep = nullptr;
        if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Enum\\PCI", 0, KEY_READ, &ep) == ERROR_SUCCESS && ep) {
            for (DWORD idx = 0;; ++idx) {
                wchar_t sub[256];
                DWORD n = DWORD(std::size(sub));
                const LSTATUS e = RegEnumKeyExW(ep, idx, sub, &n, nullptr, nullptr, nullptr, nullptr);
                if (e == ERROR_NO_MORE_ITEMS) break;
                if (e != ERROR_SUCCESS) continue;
                std::wstring s(sub, n);
                uint32_t ven = 0, dev = 0;
                parse_ids(s, ven, dev);
                if (ven != 0x1002 || !dev) continue;
                std::wstring desc;
                HKEY dk = nullptr;
                if (RegOpenKeyExW(ep, sub, 0, KEY_READ, &dk) == ERROR_SUCCESS && dk) {
                    desc = reg_string(dk, L"DeviceDesc");
                    if (desc.empty()) desc = reg_string(dk, L"DriverDesc");
                    RegCloseKey(dk);
                }
                pci.emplace_back(dev, desc);
                if (pci.size() > 16) break;
            }
            RegCloseKey(ep);
        }
    }
    uint32_t best_dev = 0;
    int best_arch = 0;
    std::wstring best_name;
    // display class keys carry the marketing name (HardwareInformation.AdapterString / DriverDesc)
    {
        HKEY root = nullptr;
        const wchar_t* class_path = L"SYSTEM\\CurrentControlSet\\Control\\Class\\{4d36e968-e325-11ce-bfc1-08002be10318}";
        if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, class_path, 0, KEY_READ, &root) == ERROR_SUCCESS && root) {
            for (DWORD idx = 0;; ++idx) {
                wchar_t sub[32];
                DWORD n = DWORD(std::size(sub));
                const LSTATUS e = RegEnumKeyExW(root, idx, sub, &n, nullptr, nullptr, nullptr, nullptr);
                if (e == ERROR_NO_MORE_ITEMS) break;
                if (e != ERROR_SUCCESS) continue;
                HKEY k = nullptr;
                if (RegOpenKeyExW(root, sub, 0, KEY_READ, &k) != ERROR_SUCCESS || !k) continue;
                std::wstring mid = reg_string(k, L"MatchingDeviceId");
                std::wstring name = reg_string(k, L"HardwareInformation.AdapterString");
                if (name.empty()) name = reg_string(k, L"DriverDesc");
                RegCloseKey(k);
                uint32_t ven = 0, dev = 0;
                parse_ids(mid, ven, dev);
                if (ven == 0x1002 && dev) {
                    best_dev = dev;
                    best_arch = amd_arch_from_device(dev);
                    best_name = name;
                    if (best_arch) break;
                } else if (name.find(L"AMD") != std::wstring::npos || name.find(L"Radeon") != std::wstring::npos) {
                    if (best_name.empty()) best_name = name;
                }
            }
            RegCloseKey(root);
        }
    }
    if (!best_dev) {
        for (const auto& [dev, desc] : pci) {
            const int arch = amd_arch_from_device(dev);
            if (!best_dev || (best_arch == 0 && arch != 0)) {
                best_dev = dev;
                best_arch = arch;
                if (best_name.empty()) best_name = desc;
            }
            if (best_arch) break;
        }
    }
    if (!best_dev) return a;
    if (best_name.empty())
        for (const auto& [dev, desc] : pci)
            if (dev == best_dev && !desc.empty()) best_name = desc;
    // strip a leading "@...," display-name indirection if present
    if (!best_name.empty() && best_name[0] == L'@') {
        const size_t comma = best_name.rfind(L',');
        if (comma != std::wstring::npos) best_name = best_name.substr(comma + 1);
    }
    if (best_name.empty()) best_name = L"AMD Radeon";
    a.ok = true;
    a.vendor = 0x1002;
    a.device_id = best_dev;
    a.arch = best_arch;
    a.vulkan = true;
    a.name = osr::u8::narrow(best_name);
    char key[64];
    snprintf(key, sizeof key, "vk-%04x", best_dev);
    if (!cache_base.empty()) a.cache = cache_base + L"\\" + osr::u8::wide(key);
    return a;
}

// ---- VkGpu ----

VkGpu::VkGpu() = default;

VkGpu::~VkGpu() {
    if (cmd_) {
        try { unbind(); } catch (...) {}
    }
    if (own_list_) own_list_->Release();
    if (own_ca_) own_ca_->Release();
    if (own_q_) own_q_->Release();
    if (own_fence_) own_fence_->Release();
    if (own_event_) CloseHandle(own_event_);
    own_list_ = nullptr;

    for (VkBuf* b : bufs_) {
        if (b->host) host_bytes_ -= b->alloc_size; else dev_bytes_ -= b->alloc_size;
        if (b->map && b->mem) vkUnmapMemory(vk_, b->mem);
        if (b->buf) vkDestroyBuffer(vk_, b->buf, nullptr);
        if (b->mem) vkFreeMemory(vk_, b->mem, nullptr);
        delete b;
    }
    bufs_.clear();
    if (ts_pool_) vkDestroyQueryPool(vk_, ts_pool_, nullptr);
    trash_.clear();
    for (VkPipeline p : trash_pipes_) vkDestroyPipeline(vk_, p, nullptr);
    trash_pipes_.clear();
    for (auto& [k, v] : view_cache_) vkDestroyImageView(vk_, v, nullptr);
    view_cache_.clear();
    if (dpool_) vkDestroyDescriptorPool(vk_, dpool_, nullptr);
    if (dummy_view_) vkDestroyImageView(vk_, dummy_view_, nullptr);
    if (dummy_img_) vkDestroyImage(vk_, dummy_img_, nullptr);
    if (dummy_mem_) vkFreeMemory(vk_, dummy_mem_, nullptr);
    if (sampler_) vkDestroySampler(vk_, sampler_, nullptr);
    if (vlayout_tex_) vkDestroyPipelineLayout(vk_, vlayout_tex_, nullptr);
    if (vset_tex_) vkDestroyDescriptorSetLayout(vk_, vset_tex_, nullptr);
    if (vlayout_) vkDestroyPipelineLayout(vk_, vlayout_, nullptr);
    if (vset_) vkDestroyDescriptorSetLayout(vk_, vset_, nullptr);
    if (layout_) vkDestroyPipelineLayout(vk_, layout_, nullptr);
    if (interop_) interop_->Release();
}

bool VkGpu::init(ID3D12Device* dev, OsrDxvkInteropDevice1* interop, std::string& err) {
    try {
#ifdef OPENSR_VK_LAZY
        osr_vk_load();
#endif
        dev_ = dev;
        interop_ = interop;
        if (interop_) interop_->AddRef();
        if (!interop_) throw std::runtime_error("vkd3d-proton interop is not available");
        VkInstance inst = VK_NULL_HANDLE;
        VkPhysicalDevice phys = VK_NULL_HANDLE;
        VkDevice vk = VK_NULL_HANDLE;
        hr_check(interop_->GetVulkanHandles(&inst, &phys, &vk), "GetVulkanHandles");
        if (!inst || !phys || !vk) throw std::runtime_error("vkd3d-proton returned no Vulkan device");
        inst_ = inst, phys_ = phys, vk_ = vk;
        vkGetPhysicalDeviceMemoryProperties(phys_, &memp_);
        VkPhysicalDeviceProperties props{};
        vkGetPhysicalDeviceProperties(phys_, &props);
        api_ver_ = props.apiVersion;
        if (props.limits.maxPushConstantsSize < 256)
            throw std::runtime_error("the Vulkan device has fewer than 256 bytes of push constants");
        if (props.limits.timestampPeriod > 0.0f) {
            VkQueryPoolCreateInfo qci{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
            qci.queryType = VK_QUERY_TYPE_TIMESTAMP;
            qci.queryCount = D3dGpu::kSlots * D3dGpu::kSlotQueries;
            if (vkCreateQueryPool(vk_, &qci, nullptr, &ts_pool_) == VK_SUCCESS) {
                ts_freq_ = uint64_t(std::llround(1e9 / double(props.limits.timestampPeriod)));
                if (!ts_freq_) ts_freq_ = 1;
            } else {
                ts_pool_ = VK_NULL_HANDLE;
            }
        }

        // pipeline layouts: push constants 0..255 as in the runtime's SPIR-V
        VkPushConstantRange pcr{VK_SHADER_STAGE_COMPUTE_BIT, 0, 256};
        VkPipelineLayoutCreateInfo lci{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        lci.pushConstantRangeCount = 1;
        lci.pPushConstantRanges = &pcr;
        vk_check(vkCreatePipelineLayout(vk_, &lci, nullptr, &layout_), "vkCreatePipelineLayout");

        // views layouts (as vkc.cpp): 16 sampled images + storage images (+ sampler for _tv kernels)
        VkDescriptorSetLayoutBinding db[2] = {
            {0, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, kViewSrvs, VK_SHADER_STAGE_COMPUTE_BIT, nullptr},
            {1, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 2u, VK_SHADER_STAGE_COMPUTE_BIT, nullptr}};
        VkDescriptorSetLayoutCreateInfo ddi{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
        ddi.bindingCount = 2;
        ddi.pBindings = db;
        vk_check(vkCreateDescriptorSetLayout(vk_, &ddi, nullptr, &vset_), "vkCreateDescriptorSetLayout");
        lci.setLayoutCount = 1;
        lci.pSetLayouts = &vset_;
        vk_check(vkCreatePipelineLayout(vk_, &lci, nullptr, &vlayout_), "vkCreatePipelineLayout(views)");

        VkSamplerCreateInfo sci{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
        sci.magFilter = VK_FILTER_LINEAR;
        sci.minFilter = VK_FILTER_LINEAR;
        sci.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
        sci.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        sci.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        sci.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        sci.maxLod = 0.0f;
        vk_check(vkCreateSampler(vk_, &sci, nullptr, &sampler_), "vkCreateSampler");
        VkDescriptorSetLayoutBinding db_tex[3] = {
            {0, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, kViewSrvs, VK_SHADER_STAGE_COMPUTE_BIT, nullptr},
            {1, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, kViewUavs, VK_SHADER_STAGE_COMPUTE_BIT, nullptr},
            {2, VK_DESCRIPTOR_TYPE_SAMPLER, 1u, VK_SHADER_STAGE_COMPUTE_BIT, &sampler_}};
        VkDescriptorSetLayoutCreateInfo ddi_tex{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
        ddi_tex.bindingCount = 3;
        ddi_tex.pBindings = db_tex;
        vk_check(vkCreateDescriptorSetLayout(vk_, &ddi_tex, nullptr, &vset_tex_), "vkCreateDescriptorSetLayout(tex)");
        lci.setLayoutCount = 1;
        lci.pSetLayouts = &vset_tex_;
        vk_check(vkCreatePipelineLayout(vk_, &lci, nullptr, &vlayout_tex_), "vkCreatePipelineLayout(tex)");

        // descriptor pool and a 1x1 dummy view for unbound slots
        VkDescriptorPoolSize sizes[3] = {
            {VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 16 * 512},
            {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 8 * 512},
            {VK_DESCRIPTOR_TYPE_SAMPLER, 512}};
        VkDescriptorPoolCreateInfo dpci{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
        dpci.maxSets = 512;
        dpci.poolSizeCount = 3;
        dpci.pPoolSizes = sizes;
        vk_check(vkCreateDescriptorPool(vk_, &dpci, nullptr, &dpool_), "vkCreateDescriptorPool");

        VkImageCreateInfo ici{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        ici.imageType = VK_IMAGE_TYPE_2D;
        ici.format = VK_FORMAT_R16G16B16A16_SFLOAT;
        ici.extent = {1, 1, 1};
        ici.mipLevels = 1;
        ici.arrayLayers = 1;
        ici.samples = VK_SAMPLE_COUNT_1_BIT;
        ici.tiling = VK_IMAGE_TILING_OPTIMAL;
        ici.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
        ici.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        vk_check(vkCreateImage(vk_, &ici, nullptr, &dummy_img_), "vkCreateImage(dummy)");
        VkMemoryRequirements mr{};
        vkGetImageMemoryRequirements(vk_, dummy_img_, &mr);
        uint32_t mti = ~0u;
        const VkMemoryPropertyFlags need = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
        for (uint32_t i = 0; i < memp_.memoryTypeCount; ++i)
            if ((mr.memoryTypeBits & (1u << i)) && (memp_.memoryTypes[i].propertyFlags & need) == need) { mti = i; break; }
        if (mti == ~0u) throw std::runtime_error("no device-local Vulkan memory type");
        VkMemoryAllocateInfo mai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        mai.allocationSize = mr.size;
        mai.memoryTypeIndex = mti;
        vk_check(vkAllocateMemory(vk_, &mai, nullptr, &dummy_mem_), "vkAllocateMemory(dummy)");
        vk_check(vkBindImageMemory(vk_, dummy_img_, dummy_mem_, 0), "vkBindImageMemory(dummy)");
        VkImageViewCreateInfo ivci{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        ivci.image = dummy_img_;
        ivci.viewType = VK_IMAGE_VIEW_TYPE_2D;
        ivci.format = VK_FORMAT_R16G16B16A16_SFLOAT;
        ivci.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        vk_check(vkCreateImageView(vk_, &ivci, nullptr, &dummy_view_), "vkCreateImageView(dummy)");

        // own D3D12 queue/list for create-time work (weights upload, downloads)
        D3D12_COMMAND_QUEUE_DESC qd{};
        qd.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
        if (FAILED(dev_->CreateCommandQueue(&qd, IID_PPV_ARGS(&own_q_))) || !own_q_)
            throw std::runtime_error("CreateCommandQueue failed");
        if (FAILED(dev_->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&own_ca_))) || !own_ca_)
            throw std::runtime_error("CreateCommandAllocator failed");
        if (FAILED(dev_->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, own_ca_, nullptr, IID_PPV_ARGS(&own_list_))) || !own_list_)
            throw std::runtime_error("CreateCommandList failed");
        own_list_->Close();
        if (FAILED(dev_->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&own_fence_))) || !own_fence_)
            throw std::runtime_error("CreateFence failed");
        own_event_ = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        views_enabled_ = env_flag_on("OSR_VK_VIEWS");
        return true;
    } catch (const std::exception& e) {
        err = e.what();
        return false;
    }
}

uint32_t VkGpu::compute_units() {
    uint32_t ne = 0;
    vkEnumerateDeviceExtensionProperties(phys_, nullptr, &ne, nullptr);
    std::vector<VkExtensionProperties> exts(ne);
    vkEnumerateDeviceExtensionProperties(phys_, nullptr, &ne, exts.data());
    auto has = [&](const char* name) {
        return std::any_of(exts.begin(), exts.end(), [&](const VkExtensionProperties& p) { return !strcmp(p.extensionName, name); });
    };
    const bool h1 = has(VK_AMD_SHADER_CORE_PROPERTIES_EXTENSION_NAME);
    const bool h2 = has(VK_AMD_SHADER_CORE_PROPERTIES_2_EXTENSION_NAME);
    VkPhysicalDeviceShaderCorePropertiesAMD c1{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_CORE_PROPERTIES_AMD};
    VkPhysicalDeviceShaderCoreProperties2AMD c2{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_CORE_PROPERTIES_2_AMD};
    VkPhysicalDeviceProperties2 p2{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2};
    if (h1) { c1.pNext = p2.pNext; p2.pNext = &c1; }
    if (h2) { c2.pNext = p2.pNext; p2.pNext = &c2; }
    vkGetPhysicalDeviceProperties2(phys_, &p2);
    if (h2 && c2.activeComputeUnitCount) return c2.activeComputeUnitCount;
    if (h1) return c1.shaderEngineCount * c1.shaderArraysPerEngineCount * c1.computeUnitsPerShaderArray;
    return 0;
}

bool VkGpu::format_supports_storage(uint32_t dxgi_format) {
    const VkFormat f = dxgi_to_vk(DXGI_FORMAT(dxgi_format));
    if (f == VK_FORMAT_UNDEFINED) return false;
    VkFormatProperties fp{};
    vkGetPhysicalDeviceFormatProperties(phys_, f, &fp);
    return (fp.optimalTilingFeatures & VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT) != 0;
}

VkGpu::VkBuf* VkGpu::make_buf(uint64_t size, bool host, bool bda, bool map) {
    auto* o = new VkBuf();
    try {
        VkBufferCreateInfo bi{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        bi.size = std::max<uint64_t>(size, 16);
        bi.usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
        if (bda) bi.usage |= VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT;
        bi.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        vk_check(vkCreateBuffer(vk_, &bi, nullptr, &o->buf), "vkCreateBuffer");
        VkMemoryRequirements mr{};
        vkGetBufferMemoryRequirements(vk_, o->buf, &mr);
        uint32_t mti = ~0u;
        if (host) {
            const VkMemoryPropertyFlags need = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
            const VkMemoryPropertyFlags pref = need | VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
            for (uint32_t i = 0; i < memp_.memoryTypeCount; ++i)
                if ((mr.memoryTypeBits & (1u << i)) && (memp_.memoryTypes[i].propertyFlags & pref) == pref) { mti = i; break; }
            if (mti == ~0u)
                for (uint32_t i = 0; i < memp_.memoryTypeCount; ++i)
                    if ((mr.memoryTypeBits & (1u << i)) && (memp_.memoryTypes[i].propertyFlags & need) == need) { mti = i; break; }
        } else {
            const VkMemoryPropertyFlags need = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
            for (uint32_t i = 0; i < memp_.memoryTypeCount; ++i)
                if ((mr.memoryTypeBits & (1u << i)) && (memp_.memoryTypes[i].propertyFlags & need) == need) { mti = i; break; }
        }
        if (mti == ~0u) throw std::runtime_error("no suitable Vulkan memory type for a buffer");
        VkMemoryAllocateFlagsInfo fi{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_FLAGS_INFO};
        if (bda) fi.flags = VK_MEMORY_ALLOCATE_DEVICE_ADDRESS_BIT;
        VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, bda ? &fi : nullptr};
        ai.allocationSize = mr.size;
        ai.memoryTypeIndex = mti;
        vk_check(vkAllocateMemory(vk_, &ai, nullptr, &o->mem), "vkAllocateMemory");
        vk_check(vkBindBufferMemory(vk_, o->buf, o->mem, 0), "vkBindBufferMemory");
        o->size = size;
        o->alloc_size = mr.size;
        o->host = host;
        if (host) host_bytes_ += mr.size; else dev_bytes_ += mr.size;
        if (map) vk_check(vkMapMemory(vk_, o->mem, 0, VK_WHOLE_SIZE, 0, &o->map), "vkMapMemory");
        bufs_.push_back(o);
        return o;
    } catch (...) {
        if (o->map && o->mem) vkUnmapMemory(vk_, o->mem);
        if (o->buf) vkDestroyBuffer(vk_, o->buf, nullptr);
        if (o->mem) vkFreeMemory(vk_, o->mem, nullptr);
        delete o;
        throw;
    }
}

void VkGpu::free_buf(VkBuf* b) {
    if (!b) return;
    if (b->host) host_bytes_ -= b->alloc_size; else dev_bytes_ -= b->alloc_size;
    auto it = std::find(bufs_.begin(), bufs_.end(), b);
    if (it != bufs_.end()) bufs_.erase(it);
    if (b->map && b->mem) vkUnmapMemory(vk_, b->mem);
    if (b->buf) vkDestroyBuffer(vk_, b->buf, nullptr);
    if (b->mem) vkFreeMemory(vk_, b->mem, nullptr);
    delete b;
}

Buffer VkGpu::create(uint64_t size) {
    Buffer b;
    VkBuf* v = make_buf(size, false, true, false);
    VkBufferDeviceAddressInfo dai{VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO};
    dai.buffer = v->buf;
    b.res = v;
    b.addr = vkGetBufferDeviceAddress(vk_, &dai);
    b.size = size;
    return b;
}

Buffer VkGpu::create_upload(uint64_t size) {
    Buffer b;
    VkBuf* v = make_buf(size, true, true, true);
    VkBufferDeviceAddressInfo dai{VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO};
    dai.buffer = v->buf;
    b.res = v;
    b.addr = vkGetBufferDeviceAddress(vk_, &dai);
    b.size = size;
    b.map = v->map;
    return b;
}

void VkGpu::destroy(Buffer& b) {
    if (!b.res) return;
    auto* v = static_cast<VkBuf*>(b.res);
    v->dead = true;   // freed in ~VkGpu: commands already recorded into a game list may still reference it
    b = Buffer{};
}

void VkGpu::wait_own() {
    if (!own_fence_ || own_fence_->GetCompletedValue() >= own_fv_) return;
    own_fence_->SetEventOnCompletion(own_fv_, own_event_);
    WaitForSingleObject(own_event_, 30000);
}

void VkGpu::begin_record(ID3D12GraphicsCommandList* cl) {
    VkCommandBuffer cmd = VK_NULL_HANDLE;
    const HRESULT hr = interop_->BeginVkCommandBufferInterop(reinterpret_cast<ID3D12CommandList*>(cl), &cmd);
    if (FAILED(hr) || !cmd) throw std::runtime_error("vkd3d-proton BeginVkCommandBufferInterop failed");
    cmd_ = cmd;
    in_interop_ = true;
    bound_ = nullptr;
    bound_set_ = VK_NULL_HANDLE;
    dirty_ = false;
    barrier_all();
}

void VkGpu::end_record() {
    if (cmd_) {
        barrier_all();
        if (in_interop_ && cl_) interop_->EndVkCommandBufferInterop(reinterpret_cast<ID3D12CommandList*>(cl_));
    }
    cmd_ = VK_NULL_HANDLE;
    in_interop_ = false;
    cl_ = nullptr;
    bound_ = nullptr;
    bound_set_ = VK_NULL_HANDLE;
    dirty_ = false;
}

void VkGpu::bind(ID3D12GraphicsCommandList* cl, uint32_t slot) {
    if (cmd_) end_record();
    cl_ = cl;
    slot_ = slot % D3dGpu::kSlots;
    begin_record(cl);
    // clear this slot's view bindings (the frame's plan_views() fills them again)
    memset(slots_[slot_].srv, 0, sizeof slots_[slot_].srv);
    memset(slots_[slot_].srv_layout, 0, sizeof slots_[slot_].srv_layout);
    memset(slots_[slot_].uav, 0, sizeof slots_[slot_].uav);
    memset(slots_[slot_].uav_layout, 0, sizeof slots_[slot_].uav_layout);
    ts_n_ = 0;
    if (ts_pool_) vkCmdResetQueryPool(cmd_, ts_pool_, slot_ * D3dGpu::kSlotQueries, D3dGpu::kSlotQueries);
}

void VkGpu::unbind() { end_record(); }

void VkGpu::begin_own() {
    own_m_.lock();
    try {
        const HRESULT hr1 = own_ca_->Reset();
        if (FAILED(hr1)) throw std::runtime_error("own CommandAllocator::Reset failed");
        const HRESULT hr2 = own_list_->Reset(own_ca_, nullptr);
        if (FAILED(hr2)) throw std::runtime_error("own CommandList::Reset failed");
        own_active_ = true;
        bind(own_list_, D3dGpu::kSlots - 1);
    } catch (...) {
        own_active_ = false;
        own_m_.unlock();
        throw;
    }
}

void VkGpu::submit_own() {
    end_record();
    HRESULT hr = own_list_->Close();
    if (SUCCEEDED(hr)) {
        ID3D12CommandList* l = own_list_;
        own_q_->ExecuteCommandLists(1, &l);
        hr = own_q_->Signal(own_fence_, ++own_fv_);
        if (SUCCEEDED(hr)) wait_own();
    }
    own_active_ = false;
    own_m_.unlock();
    if (FAILED(hr)) throw std::runtime_error("own Vulkan submission failed");
}

void VkGpu::barrier_all() {
    if (!cmd_) return;
    VkMemoryBarrier mb{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
    mb.srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT | VK_ACCESS_HOST_WRITE_BIT | VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT;
    mb.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT | VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT |
                       VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT;
    vkCmdPipelineBarrier(cmd_, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT | VK_PIPELINE_STAGE_HOST_BIT,
                         VK_PIPELINE_STAGE_ALL_COMMANDS_BIT | VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &mb, 0, nullptr, 0, nullptr);
    dirty_ = false;
}

void VkGpu::upload_batch(const std::vector<D3dGpu::UploadItem>& items) {
    uint64_t total = 0;
    std::vector<uint64_t> src_off;
    src_off.reserve(items.size());
    for (const auto& it : items) {
        if (!it.size || !it.dst.res || !it.src) { src_off.push_back(0); continue; }
        const uint64_t a = (total + 255ull) & ~255ull;
        src_off.push_back(a);
        total = a + it.size;
    }
    if (!total) return;
    if (vk_dbg()) fprintf(stderr, "[vk] upload_batch items=%zu total=%llu\n", items.size(), (unsigned long long)total);
    VkBuf* staging = make_buf(total, true, false, true);
    try {
        for (size_t i = 0; i < items.size(); ++i)
            if (items[i].size && items[i].dst.res && items[i].src)
                memcpy(static_cast<uint8_t*>(staging->map) + src_off[i], items[i].src, size_t(items[i].size));
        begin_own();
        for (size_t i = 0; i < items.size(); ++i) {
            if (!items[i].size || !items[i].dst.res || !items[i].src) continue;
            auto* dst = static_cast<VkBuf*>(items[i].dst.res);
            VkBufferCopy cp{src_off[i], items[i].dst_off, items[i].size};
            vkCmdCopyBuffer(cmd_, staging->buf, dst->buf, 1, &cp);
        }
        submit_own();
    } catch (...) {
        free_buf(staging);
        throw;
    }
    free_buf(staging);
    if (vk_dbg()) fprintf(stderr, "[vk] upload_batch done\n");
}

void VkGpu::download(const Buffer& b, void* dst, uint64_t size, uint64_t off) {
    if (!b.res || !size) return;
    auto* src = static_cast<VkBuf*>(b.res);
    VkBuf* staging = make_buf(size, true, false, true);
    try {
        begin_own();
        VkBufferCopy cp{off, 0, size};
        vkCmdCopyBuffer(cmd_, src->buf, staging->buf, 1, &cp);
        VkMemoryBarrier mb{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
        mb.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        mb.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
        vkCmdPipelineBarrier(cmd_, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &mb, 0, nullptr, 0, nullptr);
        submit_own();
    } catch (...) {
        free_buf(staging);
        throw;
    }
    memcpy(dst, staging->map, size_t(size));
    free_buf(staging);
}

Kernel VkGpu::load(const std::string& spv_path, uint32_t subgroup) {
    std::ifstream f(osr::u8::path(spv_path), std::ios::binary);
    if (!f) throw std::runtime_error("cannot open " + spv_path);
    std::vector<char> code((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    if (code.empty() || (code.size() % 4)) throw std::runtime_error("bad SPIR-V " + spv_path);
    Kernel k;
    k.name = osr::u8::text(std::filesystem::path(osr::u8::path(spv_path)).stem());
    k.views = views_kernel(k.name);
    if (k.views && !views_enabled_) throw std::runtime_error(k.name + ": views kernels are disabled on this Vulkan device");
    VkShaderModule mod = VK_NULL_HANDLE;
    VkShaderModuleCreateInfo smi{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    smi.codeSize = code.size();
    smi.pCode = reinterpret_cast<const uint32_t*>(code.data());
    vk_check(vkCreateShaderModule(vk_, &smi, nullptr, &mod), "vkCreateShaderModule");
    VkPipelineShaderStageRequiredSubgroupSizeCreateInfo rss{VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_REQUIRED_SUBGROUP_SIZE_CREATE_INFO};
    rss.requiredSubgroupSize = subgroup ? subgroup : 32;
    VkComputePipelineCreateInfo cpi{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
    cpi.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    cpi.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
    cpi.stage.module = mod;
    cpi.stage.pName = "main";
    cpi.stage.pNext = subgroup ? &rss : nullptr;
    cpi.stage.flags = subgroup ? VK_PIPELINE_SHADER_STAGE_CREATE_REQUIRE_FULL_SUBGROUPS_BIT : 0;
    cpi.layout = k.views ? (tex_views_kernel(k.name) ? vlayout_tex_ : vlayout_) : layout_;
    VkPipeline pipe = VK_NULL_HANDLE;
    const VkResult vr = vkCreateComputePipelines(vk_, VK_NULL_HANDLE, 1, &cpi, nullptr, &pipe);
    vkDestroyShaderModule(vk_, mod, nullptr);
    if (vr != VK_SUCCESS || !pipe) {
        char b[200];
        snprintf(b, sizeof b, "%s: vkCreateComputePipelines failed (%d)", k.name.c_str(), int(vr));
        throw std::runtime_error(b);
    }
    k.pso = reinterpret_cast<void*>(pipe);
    ++built_;
    return k;
}

void VkGpu::destroy(Kernel& k) {
    if (k.pso) trash_pipes_.push_back(reinterpret_cast<VkPipeline>(k.pso));
    k = Kernel{};
}

VkImageLayout VkGpu::layout_of(ID3D12Resource* r, uint32_t state) {
    VkImageLayout l = VK_IMAGE_LAYOUT_UNDEFINED;
    interop_->GetVulkanImageLayout(r, D3D12_RESOURCE_STATES(state), &l);
    return l;
}

void VkGpu::image_info(ID3D12Resource* r, VkImage& image, VkFormat& fmt) {
    UINT64 handle = 0, off = 0;
    fmt = VK_FORMAT_UNDEFINED;
    HRESULT hr = interop_->GetVulkanResourceInfo1(r, &handle, &off, &fmt);
    if (FAILED(hr)) hr = interop_->GetVulkanResourceInfo(r, &handle, &off);
    if (FAILED(hr) || !handle) throw std::runtime_error("vkd3d-proton: the resource has no Vulkan image");
    image = reinterpret_cast<VkImage>(static_cast<uintptr_t>(handle));
    if (fmt == VK_FORMAT_UNDEFINED) fmt = dxgi_to_vk(r->GetDesc().Format);
    if (fmt == VK_FORMAT_UNDEFINED) throw std::runtime_error("unsupported texture format");
}

void VkGpu::copy_texture_to_buffer(ID3D12Resource* tex, uint32_t state, const Buffer& dst, uint64_t off, uint32_t pitch,
                                   uint32_t w, uint32_t h, uint32_t x0, uint32_t y0) {
    if (!cmd_) throw std::runtime_error("VkGpu: copy_texture_to_buffer outside bind()");
    auto* d = static_cast<VkBuf*>(dst.res);
    VkImage image = VK_NULL_HANDLE;
    VkFormat vfmt = VK_FORMAT_UNDEFINED;
    image_info(tex, image, vfmt);
    const DXGI_FORMAT dxgi = tex->GetDesc().Format;
    const bool depth = is_depth_vk(vfmt) || dxgi_looks_depth(dxgi);
    const VkImageAspectFlags aspect = depth ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT;
    const uint32_t bpt = vk_texel_bytes(vfmt, depth);
    if (!bpt || (pitch % bpt)) throw std::runtime_error("texture copy pitch is not a multiple of the texel size");
    const VkImageLayout layout = layout_of(tex, state);
    const VkImageLayout old = layout == VK_IMAGE_LAYOUT_UNDEFINED ? VK_IMAGE_LAYOUT_GENERAL : layout;
    if (vk_dbg()) fprintf(stderr, "[vk] tex->buf img=%p fmt=%d bpt=%u pitch=%u w=%u h=%u layout=%d off=%llu\n", (void*)image, int(vfmt), bpt, pitch, w, h, int(old), (unsigned long long)off);
    barrier_all();
    VkImageMemoryBarrier ib{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    ib.oldLayout = old;
    ib.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    ib.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    ib.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    ib.image = image;
    ib.subresourceRange = {aspect, 0, 1, 0, 1};
    ib.srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT;
    ib.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
    vkCmdPipelineBarrier(cmd_, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &ib);
    VkBufferImageCopy reg{};
    reg.bufferOffset = off;
    reg.bufferRowLength = pitch / bpt;
    reg.bufferImageHeight = h;
    reg.imageSubresource = {aspect, 0, 0, 1};
    reg.imageOffset = {int32_t(x0), int32_t(y0), 0};
    reg.imageExtent = {w, h, 1};
    vkCmdCopyImageToBuffer(cmd_, image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, d->buf, 1, &reg);
    ib.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    ib.newLayout = old;
    ib.srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
    ib.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
    vkCmdPipelineBarrier(cmd_, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, nullptr, 0, nullptr, 1, &ib);
    dirty_ = true;
}

void VkGpu::copy_buffer_to_texture(const Buffer& src, uint32_t pitch, ID3D12Resource* tex, uint32_t state, uint32_t w,
                                   uint32_t h, uint32_t x0, uint32_t y0) {
    if (!cmd_) throw std::runtime_error("VkGpu: copy_buffer_to_texture outside bind()");
    auto* s = static_cast<VkBuf*>(src.res);
    VkImage image = VK_NULL_HANDLE;
    VkFormat vfmt = VK_FORMAT_UNDEFINED;
    image_info(tex, image, vfmt);
    const DXGI_FORMAT dxgi = tex->GetDesc().Format;
    const bool depth = is_depth_vk(vfmt) || dxgi_looks_depth(dxgi);
    const VkImageAspectFlags aspect = depth ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT;
    const uint32_t bpt = vk_texel_bytes(vfmt, depth);
    if (!bpt || (pitch % bpt)) throw std::runtime_error("texture copy pitch is not a multiple of the texel size");
    const VkImageLayout layout = layout_of(tex, state);
    const VkImageLayout old = layout == VK_IMAGE_LAYOUT_UNDEFINED ? VK_IMAGE_LAYOUT_GENERAL : layout;
    if (vk_dbg()) fprintf(stderr, "[vk] buf->tex img=%p fmt=%d bpt=%u pitch=%u w=%u h=%u layout=%d\n", (void*)image, int(vfmt), bpt, pitch, w, h, int(old));
    barrier_all();
    VkImageMemoryBarrier ib{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    ib.oldLayout = old;
    ib.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    ib.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    ib.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    ib.image = image;
    ib.subresourceRange = {aspect, 0, 1, 0, 1};
    ib.srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT;
    ib.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    vkCmdPipelineBarrier(cmd_, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &ib);
    VkBufferImageCopy reg{};
    reg.bufferOffset = 0;
    reg.bufferRowLength = pitch / bpt;
    reg.bufferImageHeight = h;
    reg.imageSubresource = {aspect, 0, 0, 1};
    reg.imageOffset = {int32_t(x0), int32_t(y0), 0};
    reg.imageExtent = {w, h, 1};
    vkCmdCopyBufferToImage(cmd_, s->buf, image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &reg);
    ib.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    ib.newLayout = old;
    ib.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    ib.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
    vkCmdPipelineBarrier(cmd_, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, nullptr, 0, nullptr, 1, &ib);
    dirty_ = true;
}

void VkGpu::dispatch(const Kernel& k, const void* push, uint32_t push_size, uint32_t gx, uint32_t gy, uint32_t gz) {
    if (!cmd_) throw std::runtime_error("VkGpu: recording outside bind()");
    if (push_size > 256) throw std::runtime_error("push constants past 256 bytes");
    barrier_all();
    const VkPipeline pipe = reinterpret_cast<VkPipeline>(k.pso);
    if (bound_ != &k) {
        vkCmdBindPipeline(cmd_, VK_PIPELINE_BIND_POINT_COMPUTE, pipe);
        bound_ = &k;
        bound_set_ = VK_NULL_HANDLE;
    }
    VkPipelineLayout pl = layout_;
    if (k.views) {
        if (!views_enabled_) throw std::runtime_error(k.name + ": views kernels are disabled");
        pl = tex_views_kernel(k.name) ? vlayout_tex_ : vlayout_;
        const VkDescriptorSet set = view_set_for(k);
        vkCmdBindDescriptorSets(cmd_, VK_PIPELINE_BIND_POINT_COMPUTE, pl, 0, 1, &set, 0, nullptr);
        bound_set_ = set;
    }
    uint8_t pcbuf[256] = {};
    if (push && push_size) memcpy(pcbuf, push, push_size);
    if (vk_dbg()) fprintf(stderr, "[vk] dispatch %s views=%d push=%u grid=%ux%ux%u\n", k.name.c_str(), int(k.views), push_size, gx, gy, gz);
    vkCmdPushConstants(cmd_, pl, VK_SHADER_STAGE_COMPUTE_BIT, 0, 256, pcbuf);
    if (gx && gy && gz) vkCmdDispatch(cmd_, gx, gy, gz);
    dirty_ = true;
}

void VkGpu::barrier() { barrier_all(); }

void VkGpu::stamp() {
    if (cmd_ && ts_pool_ && ts_n_ < D3dGpu::kSlotQueries)
        vkCmdWriteTimestamp(cmd_, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, ts_pool_, slot_ * D3dGpu::kSlotQueries + ts_n_++);
}

bool VkGpu::read_stamps(uint32_t slot, std::vector<uint64_t>& ts) {
    if (!ts_pool_ || ts.empty()) return false;
    const uint32_t n = uint32_t(std::min<size_t>(ts.size(), D3dGpu::kSlotQueries));
    slot %= D3dGpu::kSlots;
    const VkResult r = vkGetQueryPoolResults(vk_, ts_pool_, slot * D3dGpu::kSlotQueries, n, n * sizeof(uint64_t),
                                             ts.data(), sizeof(uint64_t), VK_QUERY_RESULT_64_BIT);
    if (r != VK_SUCCESS) return false;
    for (uint32_t i = 0; i < n; ++i) ts[i] &= (uint64_t(1) << 63) - 1;   // timestampValidBits may be 64
    return ts.front() && ts.back() && ts.back() >= ts.front();
}

// ---- views (textures as descriptors; off unless OSR_VK_VIEWS=1) ----

bool VkGpu::init_views(std::string& why) {
    if (!views_enabled_) return why = "the Vulkan view path is disabled (set OSR_VK_VIEWS=1 to test it)", false;
    return true;
}

VkFormat VkGpu::view_format_for(ID3D12Resource* r, VkFormat actual, uint32_t dxgi_fmt, VkImageAspectFlags& aspect) {
    (void)r;
    aspect = VK_IMAGE_ASPECT_COLOR_BIT;
    if (is_depth_vk(actual)) {
        aspect = VK_IMAGE_ASPECT_DEPTH_BIT;
        return actual;
    }
    const VkFormat want = dxgi_to_vk(DXGI_FORMAT(dxgi_fmt));
    if (dxgi_looks_depth(DXGI_FORMAT(dxgi_fmt))) {
        aspect = VK_IMAGE_ASPECT_DEPTH_BIT;
        return want == VK_FORMAT_UNDEFINED ? actual : want;
    }
    if (want != VK_FORMAT_UNDEFINED && want != actual && dxgi_fmt != 0) {
        // same-size colour reinterpretations are valid views; otherwise use the image's own format
        if (vk_texel_bytes(want, false) == vk_texel_bytes(actual, false)) return want;
    }
    return actual;
}

VkImageView VkGpu::get_view(VkImage image, VkFormat fmt, uint32_t aspect, bool storage) {
    const auto key = std::make_tuple(static_cast<uint64_t>(reinterpret_cast<uintptr_t>(image)), uint32_t(fmt), aspect,
                                     uint32_t(storage ? 1 : 0));
    auto it = view_cache_.find(key);
    if (it != view_cache_.end()) return it->second;
    VkImageViewCreateInfo ci{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    ci.image = image;
    ci.viewType = VK_IMAGE_VIEW_TYPE_2D;
    ci.format = fmt;
    ci.subresourceRange = {VkImageAspectFlags(aspect), 0, 1, 0, 1};
    VkImageView v = VK_NULL_HANDLE;
    if (vkCreateImageView(vk_, &ci, nullptr, &v) != VK_SUCCESS) return VK_NULL_HANDLE;
    view_cache_[key] = v;
    return v;
}

void VkGpu::srv(ID3D12Resource* r, uint32_t index, uint32_t dxgi_format) {
    if (index >= kViewSrvs) return;
    VkImage image = VK_NULL_HANDLE;
    VkFormat actual = VK_FORMAT_UNDEFINED;
    image_info(r, image, actual);
    VkImageAspectFlags aspect = VK_IMAGE_ASPECT_COLOR_BIT;
    const VkFormat vf = view_format_for(r, actual, dxgi_format, aspect);
    VkImageView v = get_view(image, vf, uint32_t(aspect), false);
    if (!v) v = dummy_view_;
    slots_[slot_].srv[index] = v;
    slots_[slot_].srv_layout[index] = layout_of(r, uint32_t(D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE));
    view_res_[slot_][index] = reinterpret_cast<uint64_t>(r);
    (void)image;
}

void VkGpu::uav(ID3D12Resource* r, uint32_t index, uint32_t dxgi_format) {
    if (index < kViewSrvs) return;
    const uint32_t slot = index - kViewSrvs;
    if (slot >= kViewUavs) return;
    VkImage image = VK_NULL_HANDLE;
    VkFormat actual = VK_FORMAT_UNDEFINED;
    image_info(r, image, actual);
    VkImageAspectFlags aspect = VK_IMAGE_ASPECT_COLOR_BIT;
    const VkFormat vf = view_format_for(r, actual, dxgi_format, aspect);
    VkImageView v = get_view(image, vf, uint32_t(aspect), true);
    if (!v) v = dummy_view_;
    slots_[slot_].uav[slot] = v;
    slots_[slot_].uav_layout[slot] = layout_of(r, uint32_t(D3D12_RESOURCE_STATE_UNORDERED_ACCESS));
    view_res_[slot_][kViewSrvs + slot] = reinterpret_cast<uint64_t>(r);
}

VkDescriptorSet VkGpu::view_set_for(const Kernel& k) {
    const auto key = std::make_pair(reinterpret_cast<uint64_t>(k.pso), uint64_t(slot_));
    auto it = view_sets_.find(key);
    VkDescriptorSet set = VK_NULL_HANDLE;
    if (it != view_sets_.end()) {
        set = it->second;
    } else {
        if (view_sets_.size() >= 512) throw std::runtime_error("Vulkan descriptor set pool exhausted");
        VkDescriptorSetLayout lay = tex_views_kernel(k.name) ? vset_tex_ : vset_;
        VkDescriptorSetAllocateInfo ai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        ai.descriptorPool = dpool_;
        ai.descriptorSetCount = 1;
        ai.pSetLayouts = &lay;
        vk_check(vkAllocateDescriptorSets(vk_, &ai, &set), "vkAllocateDescriptorSets");
        view_sets_[key] = set;
    }
    VkDescriptorImageInfo srvs[kViewSrvs];
    for (uint32_t i = 0; i < kViewSrvs; ++i) {
        const VkImageView v = slots_[slot_].srv[i] ? slots_[slot_].srv[i] : dummy_view_;
        const VkImageLayout l = slots_[slot_].srv[i] ? slots_[slot_].srv_layout[i] : VK_IMAGE_LAYOUT_GENERAL;
        srvs[i] = {VK_NULL_HANDLE, v, l == VK_IMAGE_LAYOUT_UNDEFINED ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL : l};
    }
    const uint32_t nuav = tex_views_kernel(k.name) ? kViewUavs : 2u;
    VkDescriptorImageInfo uavs[kViewUavs];
    for (uint32_t i = 0; i < kViewUavs; ++i) {
        const VkImageView v = slots_[slot_].uav[i] ? slots_[slot_].uav[i] : dummy_view_;
        const VkImageLayout l = slots_[slot_].uav[i] ? slots_[slot_].uav_layout[i] : VK_IMAGE_LAYOUT_GENERAL;
        uavs[i] = {VK_NULL_HANDLE, v, l == VK_IMAGE_LAYOUT_UNDEFINED ? VK_IMAGE_LAYOUT_GENERAL : l};
    }
    VkWriteDescriptorSet writes[3] = {};
    uint32_t nw = 0;
    writes[nw].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    writes[nw].dstSet = set;
    writes[nw].dstBinding = 0;
    writes[nw].descriptorCount = kViewSrvs;
    writes[nw].descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
    writes[nw].pImageInfo = srvs;
    ++nw;
    writes[nw].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    writes[nw].dstSet = set;
    writes[nw].dstBinding = 1;
    writes[nw].descriptorCount = nuav;
    writes[nw].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
    writes[nw].pImageInfo = uavs;
    ++nw;
    if (tex_views_kernel(k.name)) {
        static VkDescriptorImageInfo samp{VK_NULL_HANDLE, VK_NULL_HANDLE, VK_IMAGE_LAYOUT_UNDEFINED};
        samp.sampler = sampler_;
        writes[nw].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        writes[nw].dstSet = set;
        writes[nw].dstBinding = 2;
        writes[nw].descriptorCount = 1;
        writes[nw].descriptorType = VK_DESCRIPTOR_TYPE_SAMPLER;
        writes[nw].pImageInfo = &samp;
        ++nw;
    }
    vkUpdateDescriptorSets(vk_, nw, writes, 0, nullptr);
    return set;
}

}  // namespace osr
