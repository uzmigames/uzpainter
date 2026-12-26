// Modified by UzmiGames for UzPainter — see thirdparty/uzengine-render-core/MODIFICATIONS.md UZP-MOD-007, UZP-MOD-012, UZP-MOD-013, UZP-MOD-014. Original: UzEngine runtime/engine/rhi/vulkan/vulkan_device.cpp at 380c142e481d56fe16b045f63315b42359e86a7d. Licensed under the Apache License, Version 2.0.

/// Vulkan Device Implementation
///
/// Initializes the Vulkan 1.2+ stack: instance, validation layer, physical device,
/// logical device, VMA allocator, descriptor pool, pipeline layout.
/// All resource Create/Destroy methods are implemented here.
///
/// Uses volk for dynamic function loading (no static Vulkan loader needed).
/// Uses VMA for GPU memory management with volk function pointers.

#define VK_NO_PROTOTYPES
#ifdef _WIN32
#define VK_USE_PLATFORM_WIN32_KHR
#elif defined(__linux__)
#define VK_USE_PLATFORM_XLIB_KHR
#include "platform/linux/xlib.h"
#endif

// volk must be included before vulkan.h and defines all function pointers
#define VOLK_IMPLEMENTATION
#include <volk.h>

// VMA with dynamic vulkan functions (volk provides them)
#define VMA_STATIC_VULKAN_FUNCTIONS 0
#define VMA_DYNAMIC_VULKAN_FUNCTIONS 1
#define VMA_IMPLEMENTATION
#include <vk_mem_alloc.h>

#include "vulkan_device.h"
#include "vulkan_format_helpers.h"
#include "vulkan_swapchain.h"
#include "vulkan_fence.h"
#include "vulkan_command_list.h"

#include <tracy/TracyVulkan.hpp>

#include "log.h"
#include "profiler.h"

#include <algorithm>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

namespace uz {

namespace {
// UZP-MOD-007: extensions the next Init treats as not exposed (HideDeviceExtensionsForNextInit).
std::vector<std::string> g_hiddenDeviceExtensionsForNextInit;
}  // namespace

void VulkanDevice::HideDeviceExtensionsForNextInit(std::vector<std::string> names) {
    g_hiddenDeviceExtensionsForNextInit = std::move(names);
}

using namespace uz::vk; // Format/state conversion helpers from vulkan_format_helpers.h

// ─────────────────────────────────────────────────────────────────────────────
// Helpers
// ─────────────────────────────────────────────────────────────────────────────

/// Debug messenger callback — routes validation messages to engine logging.
static VKAPI_ATTR VkBool32 VKAPI_CALL DebugMessengerCallback(
    VkDebugUtilsMessageSeverityFlagBitsEXT severity,
    VkDebugUtilsMessageTypeFlagsEXT /*type*/,
    const VkDebugUtilsMessengerCallbackDataEXT* callbackData,
    void* /*userData*/)
{
    if (severity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT) {
        UZ_LOG(RHI, Error, "Vulkan validation: {}", callbackData->pMessage);
    } else if (severity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT) {
        UZ_LOG(RHI, Warning, "Vulkan validation: {}", callbackData->pMessage);
    } else {
        UZ_LOG(RHI, Debug, "Vulkan validation: {}", callbackData->pMessage);
    }
    return VK_FALSE;
}

// ─────────────────────────────────────────────────────────────────────────────
// Lifecycle
// ─────────────────────────────────────────────────────────────────────────────

VulkanDevice::~VulkanDevice() {
    WaitIdle();

    // Release all pooled resources
    for (auto& buf : m_bufferPool.Slots()) {
        if (buf.bufferView != VK_NULL_HANDLE) vkDestroyBufferView(m_device, buf.bufferView, nullptr);
        if (buf.buffer != VK_NULL_HANDLE) vmaDestroyBuffer(m_allocator, buf.buffer, buf.allocation);
    }
    for (auto& tex : m_texturePool.Slots()) {
        if (tex.imageView != VK_NULL_HANDLE) vkDestroyImageView(m_device, tex.imageView, nullptr);
        if (tex.ownsImage && tex.image != VK_NULL_HANDLE) {
            vmaDestroyImage(m_allocator, tex.image, tex.allocation);
        }
    }
    for (auto& shader : m_shaderPool.Slots()) {
        if (shader.module != VK_NULL_HANDLE) vkDestroyShaderModule(m_device, shader.module, nullptr);
    }
    for (auto& sampler : m_samplerPool.Slots()) {
        if (sampler.sampler != VK_NULL_HANDLE) vkDestroySampler(m_device, sampler.sampler, nullptr);
    }
    for (auto& pipeline : m_pipelinePool.Slots()) {
        if (pipeline.pipeline != VK_NULL_HANDLE) vkDestroyPipeline(m_device, pipeline.pipeline, nullptr);
    }
    // UZP-MOD-007: acceleration structures before their buffers, both before the allocator.
    for (auto& blas : m_blasPool.Slots()) {
        if (blas.handle != VK_NULL_HANDLE) vkDestroyAccelerationStructureKHR(m_device, blas.handle, nullptr);
        if (blas.resultBuffer != VK_NULL_HANDLE) vmaDestroyBuffer(m_allocator, blas.resultBuffer, blas.resultAllocation);
        if (blas.scratchBuffer != VK_NULL_HANDLE) vmaDestroyBuffer(m_allocator, blas.scratchBuffer, blas.scratchAllocation);
    }
    for (auto& tlas : m_tlasPool.Slots()) {
        if (tlas.handle != VK_NULL_HANDLE) vkDestroyAccelerationStructureKHR(m_device, tlas.handle, nullptr);
        if (tlas.resultBuffer != VK_NULL_HANDLE) vmaDestroyBuffer(m_allocator, tlas.resultBuffer, tlas.resultAllocation);
        if (tlas.scratchBuffer != VK_NULL_HANDLE) vmaDestroyBuffer(m_allocator, tlas.scratchBuffer, tlas.scratchAllocation);
    }

    // Destroy timeline semaphores for async queue synchronization
    if (m_copyTimelineSemaphore != VK_NULL_HANDLE)     vkDestroySemaphore(m_device, m_copyTimelineSemaphore, nullptr);
    if (m_computeTimelineSemaphore != VK_NULL_HANDLE)  vkDestroySemaphore(m_device, m_computeTimelineSemaphore, nullptr);
    if (m_graphicsTimelineSemaphore != VK_NULL_HANDLE) vkDestroySemaphore(m_device, m_graphicsTimelineSemaphore, nullptr);

    if (m_pipelineLayout != VK_NULL_HANDLE)       vkDestroyPipelineLayout(m_device, m_pipelineLayout, nullptr);
    if (m_descriptorSetLayout != VK_NULL_HANDLE) vkDestroyDescriptorSetLayout(m_device, m_descriptorSetLayout, nullptr);
    if (m_staticSamplerLinear != VK_NULL_HANDLE) vkDestroySampler(m_device, m_staticSamplerLinear, nullptr);
    if (m_staticSamplerShadow != VK_NULL_HANDLE) vkDestroySampler(m_device, m_staticSamplerShadow, nullptr);
    if (m_staticSamplerBilinearClamp != VK_NULL_HANDLE) vkDestroySampler(m_device, m_staticSamplerBilinearClamp, nullptr);
    if (m_staticSamplerBilinearWrap != VK_NULL_HANDLE) vkDestroySampler(m_device, m_staticSamplerBilinearWrap, nullptr);
    if (m_descriptorPool != VK_NULL_HANDLE)      vkDestroyDescriptorPool(m_device, m_descriptorPool, nullptr);
    // UZP-MOD-007: the bindless set goes with its pool.
    if (m_bindlessPool != VK_NULL_HANDLE)        vkDestroyDescriptorPool(m_device, m_bindlessPool, nullptr);
    if (m_bindlessSetLayout != VK_NULL_HANDLE)   vkDestroyDescriptorSetLayout(m_device, m_bindlessSetLayout, nullptr);
    if (m_tracyVkCtx) TracyVkDestroy(m_tracyVkCtx);
    if (m_allocator)                          vmaDestroyAllocator(m_allocator);
    if (m_device != VK_NULL_HANDLE)          vkDestroyDevice(m_device, nullptr);

    if (m_debugMessenger != VK_NULL_HANDLE && vkDestroyDebugUtilsMessengerEXT) {
        vkDestroyDebugUtilsMessengerEXT(m_instance, m_debugMessenger, nullptr);
    }
    if (m_instance != VK_NULL_HANDLE) vkDestroyInstance(m_instance, nullptr);

    UZ_LOG(RHI, Info, "VulkanDevice destroyed");
}

bool VulkanDevice::Init(const RHIDeviceDesc& desc) {
    UZ_PROFILE_FUNCTION();
    m_validationEnabled = desc.enableValidation;
    // UZP-MOD-007: the test hook's hidden extensions apply to this Init only.
    m_hiddenDeviceExtensions = std::move(g_hiddenDeviceExtensionsForNextInit);
    g_hiddenDeviceExtensionsForNextInit.clear();

    if (!CreateInstance(desc.enableValidation))        return false;
    if (desc.enableValidation) SetupDebugMessenger();
    if (!SelectPhysicalDevice(desc.adapterIndex))      return false;
    if (!CreateLogicalDevice())                         return false;
    if (!CreateAllocator())                             return false;
    if (!CreateDescriptorPool())                        return false;
    if (!CreateDescriptorSetLayout())                   return false;
    if (!CreateBindlessTextureSet())                    return false;  // UZP-MOD-007
    if (!CreatePipelineLayout())                        return false;

    // Build root layout mapping rootParamIndex → HLSL register.
    // Must match DX12 root signature exactly so SetRootCBV binds to the correct
    // descriptor binding (32 + shaderRegister due to -fvk-b-shift 32 0).
    {
        m_rootLayout.paramCount = 0;
        auto& p0 = m_rootLayout.params[m_rootLayout.paramCount++];
        p0.type = RHIRootParamDesc::Type::Constants;
        p0.shaderRegister = 0;   // b0
        p0.registerSpace = 0;
        p0.num32BitValues = 4;

        auto& p1 = m_rootLayout.params[m_rootLayout.paramCount++];
        p1.type = RHIRootParamDesc::Type::CBV;
        p1.shaderRegister = 1;   // b1 — PerFrame
        p1.registerSpace = 0;

        auto& p2 = m_rootLayout.params[m_rootLayout.paramCount++];
        p2.type = RHIRootParamDesc::Type::CBV;
        p2.shaderRegister = 2;   // b2 — PerObject
        p2.registerSpace = 0;

        auto& p3 = m_rootLayout.params[m_rootLayout.paramCount++];
        p3.type = RHIRootParamDesc::Type::CBV;
        p3.shaderRegister = 4;   // b4 — Shadow (NOT b3!)
        p3.registerSpace = 0;

        auto& p4 = m_rootLayout.params[m_rootLayout.paramCount++];
        p4.type = RHIRootParamDesc::Type::UAV_Table;
        p4.shaderRegister = 0;   // u0
        p4.registerSpace = 0;

        auto& p5 = m_rootLayout.params[m_rootLayout.paramCount++];
        p5.type = RHIRootParamDesc::Type::SRV_Table;
        p5.shaderRegister = 0;   // t0 — SRV table
        p5.registerSpace = 0;
    }

    // Vulkan maps to SM6.6 equivalent (bindless via descriptor indexing)
    m_shaderModel = ShaderModel::SM6_6;
    if (desc.forceShaderModel.has_value() && *desc.forceShaderModel < m_shaderModel) {
        UZ_LOG(RHI, Warning, "Shader model forced: {} -> {}",
               ShaderModelToString(m_shaderModel), ShaderModelToString(*desc.forceShaderModel));
        m_shaderModel = *desc.forceShaderModel;
    }

    // Tracy GPU context disabled — TracyVkContext triggers a VMA assert when
    // VMA_ALLOCATION_CREATE_MAPPED_BIT is used (persistent mapping conflicts with
    // Tracy's internal buffer tracking). Disabling until Tracy 0.12+ resolves the
    // VMA interop issue (TracyVulkan.hpp assumes non-persistently-mapped buffers).
    m_tracyVkCtx = nullptr;

    RHIMemoryBudget budget = GetMemoryBudget();
    UZ_LOG(RHI, Info, "VulkanDevice initialized: adapter='{}', api={}, SM={}, VRAM={:.0f}MB",
           m_adapterName, m_apiVersionStr, ShaderModelToString(m_shaderModel),
           static_cast<double>(budget.budgetBytes) / (1024.0 * 1024.0));

    return true;
}

// ─────────────────────────────────────────────────────────────────────────────
// Initialization Steps
// ─────────────────────────────────────────────────────────────────────────────

bool VulkanDevice::CreateInstance(bool enableValidation) {
    UZ_PROFILE_FUNCTION();

    VkResult result = volkInitialize();
    if (result != VK_SUCCESS) {
        UZ_LOG(RHI, Error, "volkInitialize failed (Vulkan loader not found), result={}",
               static_cast<int>(result));
        return false;
    }

    // Query the highest Vulkan instance version the loader supports.
    uint32_t instanceVersion = VK_API_VERSION_1_0;
    if (vkEnumerateInstanceVersion) {
        vkEnumerateInstanceVersion(&instanceVersion);
    }
    UZ_LOG(RHI, Info, "Vulkan loader supports instance version {}.{}.{}",
           VK_API_VERSION_MAJOR(instanceVersion),
           VK_API_VERSION_MINOR(instanceVersion),
           VK_API_VERSION_PATCH(instanceVersion));

    // Request 1.2 if supported, otherwise fall back to what the loader offers.
    uint32_t requestedVersion = VK_API_VERSION_1_2;
    if (instanceVersion < VK_API_VERSION_1_2) {
        UZ_LOG(RHI, Warning, "Loader does not support Vulkan 1.2, requesting {}.{} instead",
               VK_API_VERSION_MAJOR(instanceVersion), VK_API_VERSION_MINOR(instanceVersion));
        requestedVersion = instanceVersion;
    }

    VkApplicationInfo appInfo = {};
    appInfo.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
    appInfo.pApplicationName = "UzEngine";
    appInfo.applicationVersion = VK_MAKE_API_VERSION(0, 0, 2, 0);
    appInfo.pEngineName = "UzEngine";
    appInfo.engineVersion = VK_MAKE_API_VERSION(0, 0, 2, 0);
    appInfo.apiVersion = requestedVersion;

    // Required extensions
    std::vector<const char*> instanceExtensions = {
        VK_KHR_SURFACE_EXTENSION_NAME,
#ifdef _WIN32
        VK_KHR_WIN32_SURFACE_EXTENSION_NAME,
#elif defined(__linux__)
        VK_KHR_XLIB_SURFACE_EXTENSION_NAME,
#endif
    };

    std::vector<const char*> layers;
    if (enableValidation) {
        // Check if the validation layer is actually available before requesting it.
        uint32_t layerCount = 0;
        vkEnumerateInstanceLayerProperties(&layerCount, nullptr);
        std::vector<VkLayerProperties> availableLayers(layerCount);
        vkEnumerateInstanceLayerProperties(&layerCount, availableLayers.data());

        bool validationLayerFound = false;
        for (const auto& layer : availableLayers) {
            if (std::strcmp(layer.layerName, "VK_LAYER_KHRONOS_validation") == 0) {
                validationLayerFound = true;
                break;
            }
        }

        if (validationLayerFound) {
            instanceExtensions.push_back(VK_EXT_DEBUG_UTILS_EXTENSION_NAME);
            layers.push_back("VK_LAYER_KHRONOS_validation");
        } else {
            UZ_LOG(RHI, Warning, "Validation requested but VK_LAYER_KHRONOS_validation not available "
                   "(install Vulkan SDK for validation). Continuing without validation.");
        }
    }

    VkInstanceCreateInfo createInfo = {};
    createInfo.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    createInfo.pApplicationInfo = &appInfo;
    createInfo.enabledExtensionCount = static_cast<uint32_t>(instanceExtensions.size());
    createInfo.ppEnabledExtensionNames = instanceExtensions.data();
    createInfo.enabledLayerCount = static_cast<uint32_t>(layers.size());
    createInfo.ppEnabledLayerNames = layers.data();

    result = vkCreateInstance(&createInfo, nullptr, &m_instance);
    if (result != VK_SUCCESS) {
        UZ_LOG(RHI, Error, "vkCreateInstance failed, result={}", static_cast<int>(result));
        return false;
    }

    // Load instance-level function pointers via volk
    volkLoadInstance(m_instance);

    UZ_LOG(RHI, Info, "Vulkan instance created (validation={})", enableValidation);
    return true;
}

bool VulkanDevice::SetupDebugMessenger() {
    if (!vkCreateDebugUtilsMessengerEXT) {
        UZ_LOG(RHI, Warning, "VK_EXT_debug_utils not available — skipping debug messenger");
        return false;
    }

    VkDebugUtilsMessengerCreateInfoEXT ci = {};
    ci.sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT;
    ci.messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT
                       | VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;
    ci.messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT
                   | VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT
                   | VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT;
    ci.pfnUserCallback = DebugMessengerCallback;

    VkResult result = vkCreateDebugUtilsMessengerEXT(m_instance, &ci, nullptr, &m_debugMessenger);
    if (result != VK_SUCCESS) {
        UZ_LOG(RHI, Warning, "vkCreateDebugUtilsMessengerEXT failed, result={}", static_cast<int>(result));
        return false;
    }

    UZ_LOG(RHI, Info, "Vulkan debug messenger installed");
    return true;
}

bool VulkanDevice::SelectPhysicalDevice(uint32_t adapterIndex) {
    UZ_PROFILE_FUNCTION();

    uint32_t deviceCount = 0;
    vkEnumeratePhysicalDevices(m_instance, &deviceCount, nullptr);
    if (deviceCount == 0) {
        UZ_LOG(RHI, Error, "No Vulkan-capable GPUs found");
        return false;
    }

    std::vector<VkPhysicalDevice> devices(deviceCount);
    vkEnumeratePhysicalDevices(m_instance, &deviceCount, devices.data());

    // Sort: discrete GPUs first, then integrated
    std::vector<std::pair<VkPhysicalDevice, VkPhysicalDeviceProperties>> candidates;
    candidates.reserve(deviceCount);
    for (auto dev : devices) {
        VkPhysicalDeviceProperties props = {};
        vkGetPhysicalDeviceProperties(dev, &props);
        candidates.push_back({dev, props});
    }
    std::stable_sort(candidates.begin(), candidates.end(),
        [](const auto& a, const auto& b) {
            // Prefer discrete > integrated > virtual > cpu > other
            auto priority = [](VkPhysicalDeviceType type) -> int {
                switch (type) {
                    case VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU:   return 4;
                    case VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU: return 3;
                    case VK_PHYSICAL_DEVICE_TYPE_VIRTUAL_GPU:    return 2;
                    case VK_PHYSICAL_DEVICE_TYPE_CPU:            return 1;
                    default:                                      return 0;
                }
            };
            return priority(a.second.deviceType) > priority(b.second.deviceType);
        });

    if (adapterIndex >= static_cast<uint32_t>(candidates.size())) {
        UZ_LOG(RHI, Error, "GPU adapter index {} out of range (found {})", adapterIndex, candidates.size());
        return false;
    }

    m_physicalDevice = candidates[adapterIndex].first;
    const auto& props = candidates[adapterIndex].second;
    m_adapterName = props.deviceName;

    uint32_t apiMajor = VK_API_VERSION_MAJOR(props.apiVersion);
    uint32_t apiMinor = VK_API_VERSION_MINOR(props.apiVersion);
    uint32_t apiPatch = VK_API_VERSION_PATCH(props.apiVersion);
    m_apiVersionStr = std::to_string(apiMajor) + "." + std::to_string(apiMinor) + "." + std::to_string(apiPatch);

    UZ_LOG(RHI, Info, "Selected GPU [{}]: '{}' (Vulkan {})", adapterIndex, m_adapterName, m_apiVersionStr);
    return true;
}

bool VulkanDevice::CreateLogicalDevice() {
    UZ_PROFILE_FUNCTION();

    // Find queue families
    uint32_t queueFamilyCount = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(m_physicalDevice, &queueFamilyCount, nullptr);
    std::vector<VkQueueFamilyProperties> queueFamilies(queueFamilyCount);
    vkGetPhysicalDeviceQueueFamilyProperties(m_physicalDevice, &queueFamilyCount, queueFamilies.data());

    m_graphicsQueueFamily = UINT32_MAX;
    m_transferQueueFamily = UINT32_MAX;
    m_computeQueueFamily = UINT32_MAX;

    for (uint32_t i = 0; i < queueFamilyCount; ++i) {
        if ((queueFamilies[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) && m_graphicsQueueFamily == UINT32_MAX) {
            m_graphicsQueueFamily = i;
        }
        // Prefer a dedicated transfer queue (transfer but not graphics)
        if ((queueFamilies[i].queueFlags & VK_QUEUE_TRANSFER_BIT)
            && !(queueFamilies[i].queueFlags & VK_QUEUE_GRAPHICS_BIT)
            && m_transferQueueFamily == UINT32_MAX) {
            m_transferQueueFamily = i;
        }
        // Prefer a dedicated compute queue (compute but not graphics)
        if ((queueFamilies[i].queueFlags & VK_QUEUE_COMPUTE_BIT)
            && !(queueFamilies[i].queueFlags & VK_QUEUE_GRAPHICS_BIT)
            && m_computeQueueFamily == UINT32_MAX) {
            m_computeQueueFamily = i;
        }
    }

    if (m_graphicsQueueFamily == UINT32_MAX) {
        UZ_LOG(RHI, Error, "No graphics queue family found");
        return false;
    }

    // Fall back to graphics queue for transfers if no dedicated transfer queue
    if (m_transferQueueFamily == UINT32_MAX) {
        m_transferQueueFamily = m_graphicsQueueFamily;
        UZ_LOG(RHI, Info, "No dedicated transfer queue family — transfers will use graphics queue");
    } else {
        UZ_LOG(RHI, Info, "Found dedicated transfer queue family={}", m_transferQueueFamily);
    }

    // Log compute queue discovery result
    if (m_computeQueueFamily == UINT32_MAX) {
        UZ_LOG(RHI, Info, "No dedicated compute queue family — async compute will use graphics queue");
    } else {
        UZ_LOG(RHI, Info, "Found dedicated compute queue family={}", m_computeQueueFamily);
    }

    float queuePriority = 1.0f;
    std::vector<VkDeviceQueueCreateInfo> queueCreateInfos;

    VkDeviceQueueCreateInfo graphicsQueueCI = {};
    graphicsQueueCI.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
    graphicsQueueCI.queueFamilyIndex = m_graphicsQueueFamily;
    graphicsQueueCI.queueCount = 1;
    graphicsQueueCI.pQueuePriorities = &queuePriority;
    queueCreateInfos.push_back(graphicsQueueCI);

    if (m_transferQueueFamily != m_graphicsQueueFamily) {
        VkDeviceQueueCreateInfo transferQueueCI = {};
        transferQueueCI.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
        transferQueueCI.queueFamilyIndex = m_transferQueueFamily;
        transferQueueCI.queueCount = 1;
        transferQueueCI.pQueuePriorities = &queuePriority;
        queueCreateInfos.push_back(transferQueueCI);
    }

    // Create dedicated compute queue if found and distinct from graphics/transfer
    if (m_computeQueueFamily != UINT32_MAX
        && m_computeQueueFamily != m_graphicsQueueFamily
        && m_computeQueueFamily != m_transferQueueFamily) {
        VkDeviceQueueCreateInfo computeQueueCI = {};
        computeQueueCI.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
        computeQueueCI.queueFamilyIndex = m_computeQueueFamily;
        computeQueueCI.queueCount = 1;
        computeQueueCI.pQueuePriorities = &queuePriority;
        queueCreateInfos.push_back(computeQueueCI);
    }

    // Required device extensions
    std::vector<const char*> deviceExtensions = {
        VK_KHR_SWAPCHAIN_EXTENSION_NAME,
        VK_KHR_DYNAMIC_RENDERING_EXTENSION_NAME,
        VK_KHR_SYNCHRONIZATION_2_EXTENSION_NAME,
        VK_KHR_TIMELINE_SEMAPHORE_EXTENSION_NAME,
    };

    // Optional: VK_EXT_memory_budget for accurate VRAM usage/budget queries.
    // Enumerate available device extensions and add if present.
    {
        uint32_t extCount = 0;
        vkEnumerateDeviceExtensionProperties(m_physicalDevice, nullptr, &extCount, nullptr);
        std::vector<VkExtensionProperties> availableExts(extCount);
        vkEnumerateDeviceExtensionProperties(m_physicalDevice, nullptr, &extCount, availableExts.data());
        for (const auto& ext : availableExts) {
            if (std::strcmp(ext.extensionName, VK_EXT_MEMORY_BUDGET_EXTENSION_NAME) == 0 &&
                std::find(m_hiddenDeviceExtensions.begin(), m_hiddenDeviceExtensions.end(),
                          VK_EXT_MEMORY_BUDGET_EXTENSION_NAME) == m_hiddenDeviceExtensions.end()) {  // UZP-MOD-007
                deviceExtensions.push_back(VK_EXT_MEMORY_BUDGET_EXTENSION_NAME);
                m_memoryBudgetSupported = true;
                UZ_LOG(RHI, Info, "VK_EXT_memory_budget available — enabling accurate VRAM budget queries");
                break;
            }
        }
    }

    // UZP-MOD-007: acceleration structures (VK_KHR_acceleration_structure with its required
    // VK_KHR_deferred_host_operations, feature accelerationStructure) and inline ray queries
    // (VK_KHR_ray_query, feature rayQuery) when the device exposes them. Feature structures are
    // queried only for exposed extensions; every absent item is recorded by name, nothing falls
    // back. bufferDeviceAddress and descriptor indexing (the other prerequisites) are core 1.2
    // features enabled below.
    VkPhysicalDeviceAccelerationStructureFeaturesKHR asFeatures = {};
    asFeatures.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_FEATURES_KHR;
    VkPhysicalDeviceRayQueryFeaturesKHR rayQueryFeatures = {};
    rayQueryFeatures.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_QUERY_FEATURES_KHR;
    m_rayQueryMissing.clear();
    {
        uint32_t extCount = 0;
        vkEnumerateDeviceExtensionProperties(m_physicalDevice, nullptr, &extCount, nullptr);
        std::vector<VkExtensionProperties> availableExts(extCount);
        vkEnumerateDeviceExtensionProperties(m_physicalDevice, nullptr, &extCount, availableExts.data());
        const auto exposed = [&](const char* name) {
            // UZP-MOD-007 test hook: a hidden extension counts as not exposed.
            if (std::find(m_hiddenDeviceExtensions.begin(), m_hiddenDeviceExtensions.end(), name) !=
                m_hiddenDeviceExtensions.end()) {
                return false;
            }
            for (const auto& ext : availableExts) {
                if (std::strcmp(ext.extensionName, name) == 0) return true;
            }
            return false;
        };
        const bool hasAS = exposed(VK_KHR_ACCELERATION_STRUCTURE_EXTENSION_NAME);
        const bool hasDeferred = exposed(VK_KHR_DEFERRED_HOST_OPERATIONS_EXTENSION_NAME);
        const bool hasRayQuery = exposed(VK_KHR_RAY_QUERY_EXTENSION_NAME);

        VkPhysicalDeviceAccelerationStructureFeaturesKHR supportedAS = {};
        supportedAS.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_FEATURES_KHR;
        VkPhysicalDeviceRayQueryFeaturesKHR supportedRayQuery = {};
        supportedRayQuery.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_QUERY_FEATURES_KHR;
        VkPhysicalDeviceFeatures2 query = {};
        query.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
        void** next = &query.pNext;
        if (hasAS) { *next = &supportedAS; next = &supportedAS.pNext; }
        if (hasRayQuery) { *next = &supportedRayQuery; next = &supportedRayQuery.pNext; }
        vkGetPhysicalDeviceFeatures2(m_physicalDevice, &query);

        if (!hasAS) m_rayQueryMissing.emplace_back(VK_KHR_ACCELERATION_STRUCTURE_EXTENSION_NAME);
        if (!hasDeferred) m_rayQueryMissing.emplace_back(VK_KHR_DEFERRED_HOST_OPERATIONS_EXTENSION_NAME);
        if (!hasRayQuery) m_rayQueryMissing.emplace_back(VK_KHR_RAY_QUERY_EXTENSION_NAME);
        if (hasAS && supportedAS.accelerationStructure != VK_TRUE) m_rayQueryMissing.emplace_back("accelerationStructure");
        if (hasRayQuery && supportedRayQuery.rayQuery != VK_TRUE) m_rayQueryMissing.emplace_back("rayQuery");

        m_supportsAccelerationStructures = hasAS && hasDeferred && supportedAS.accelerationStructure == VK_TRUE;
        m_supportsInlineRayQuery = m_supportsAccelerationStructures && hasRayQuery &&
                                   supportedRayQuery.rayQuery == VK_TRUE;
        if (m_supportsAccelerationStructures) {
            deviceExtensions.push_back(VK_KHR_ACCELERATION_STRUCTURE_EXTENSION_NAME);
            deviceExtensions.push_back(VK_KHR_DEFERRED_HOST_OPERATIONS_EXTENSION_NAME);
            asFeatures.accelerationStructure = VK_TRUE;
        }
        if (m_supportsInlineRayQuery) {
            deviceExtensions.push_back(VK_KHR_RAY_QUERY_EXTENSION_NAME);
            rayQueryFeatures.rayQuery = VK_TRUE;
        }
    }

    // UZP-MOD-007: the bindless texture set writes new slots while other work is pending, which
    // needs descriptorBindingUpdateUnusedWhilePending; enabled when supported (part of the
    // descriptorIndexing feature set), its absence recorded below.
    VkPhysicalDeviceVulkan12Features supportedBindless12 = {};
    supportedBindless12.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES;
    {
        VkPhysicalDeviceFeatures2 query = {};
        query.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
        query.pNext = &supportedBindless12;
        vkGetPhysicalDeviceFeatures2(m_physicalDevice, &query);
        supportedBindless12.pNext = nullptr;
    }

    // Enable Vulkan 1.2 features (timeline semaphores, descriptor indexing, bindless)
    VkPhysicalDeviceVulkan12Features vk12Features = {};
    vk12Features.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES;
    vk12Features.descriptorBindingUpdateUnusedWhilePending =
        supportedBindless12.descriptorBindingUpdateUnusedWhilePending;  // UZP-MOD-007
    vk12Features.timelineSemaphore = VK_TRUE;
    vk12Features.descriptorIndexing = VK_TRUE;
    vk12Features.bufferDeviceAddress = VK_TRUE;
    // Bindless descriptor features — equivalent to DX12 SM6.6 ResourceDescriptorHeap
    vk12Features.runtimeDescriptorArray = VK_TRUE;
    vk12Features.descriptorBindingPartiallyBound = VK_TRUE;
    vk12Features.shaderSampledImageArrayNonUniformIndexing = VK_TRUE;
    vk12Features.descriptorBindingVariableDescriptorCount = VK_TRUE;
    vk12Features.descriptorBindingSampledImageUpdateAfterBind = VK_TRUE;
    vk12Features.descriptorBindingStorageImageUpdateAfterBind = VK_TRUE;
    vk12Features.descriptorBindingUniformBufferUpdateAfterBind = VK_TRUE;

    // Enable dynamic rendering (VK_KHR_dynamic_rendering)
    VkPhysicalDeviceDynamicRenderingFeatures dynRenderingFeatures = {};
    dynRenderingFeatures.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DYNAMIC_RENDERING_FEATURES;
    dynRenderingFeatures.dynamicRendering = VK_TRUE;
    vk12Features.pNext = &dynRenderingFeatures;

    // Enable synchronization2 (VK_KHR_synchronization2)
    VkPhysicalDeviceSynchronization2Features sync2Features = {};
    sync2Features.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SYNCHRONIZATION_2_FEATURES;
    sync2Features.synchronization2 = VK_TRUE;
    dynRenderingFeatures.pNext = &sync2Features;

    // UZP-MOD-007: the acceleration-structure and ray-query features, only when enabled.
    if (m_supportsAccelerationStructures) {
        sync2Features.pNext = &asFeatures;
        if (m_supportsInlineRayQuery) asFeatures.pNext = &rayQueryFeatures;
    }

    VkPhysicalDeviceFeatures deviceFeatures = {};
    deviceFeatures.fillModeNonSolid = VK_TRUE; // Wireframe support
    deviceFeatures.samplerAnisotropy = VK_TRUE;
    // UZP-MOD-012: storage images of the extended formats (R16_SFLOAT, ...) when supported; a
    // shader declaring them needs the StorageImageExtendedFormats capability.
    {
        VkPhysicalDeviceFeatures supported = {};
        vkGetPhysicalDeviceFeatures(m_physicalDevice, &supported);
        deviceFeatures.shaderStorageImageExtendedFormats = supported.shaderStorageImageExtendedFormats;
        // UZP-MOD-013: 64-bit floats and integers in compute kernels (SPIR-V capabilities
        // Float64 and Int64) when supported.
        deviceFeatures.shaderFloat64 = supported.shaderFloat64;
        deviceFeatures.shaderInt64 = supported.shaderInt64;
    }

    VkDeviceCreateInfo createInfo = {};
    createInfo.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
    createInfo.pNext = &vk12Features;
    createInfo.queueCreateInfoCount = static_cast<uint32_t>(queueCreateInfos.size());
    createInfo.pQueueCreateInfos = queueCreateInfos.data();
    createInfo.enabledExtensionCount = static_cast<uint32_t>(deviceExtensions.size());
    createInfo.ppEnabledExtensionNames = deviceExtensions.data();
    createInfo.pEnabledFeatures = &deviceFeatures;

    VkResult result = vkCreateDevice(m_physicalDevice, &createInfo, nullptr, &m_device);
    if (result != VK_SUCCESS) {
        UZ_LOG(RHI, Error, "vkCreateDevice failed, result={}", static_cast<int>(result));
        return false;
    }

    // Load device-level function pointers via volk
    volkLoadDevice(m_device);

    vkGetDeviceQueue(m_device, m_graphicsQueueFamily, 0, &m_graphicsQueue);
    vkGetDeviceQueue(m_device, m_transferQueueFamily, 0, &m_transferQueue);

    if (m_computeQueueFamily != UINT32_MAX) {
        vkGetDeviceQueue(m_device, m_computeQueueFamily, 0, &m_computeQueue);
    }

    // UZP-MOD-007: the entry points of the enabled extensions must resolve (a feature bit alone
    // proves none), then the limits the builds are checked against.
    if (m_supportsAccelerationStructures) {
        const std::pair<const char*, bool> entryPoints[] = {
            {"vkGetAccelerationStructureBuildSizesKHR", vkGetAccelerationStructureBuildSizesKHR != nullptr},
            {"vkCreateAccelerationStructureKHR", vkCreateAccelerationStructureKHR != nullptr},
            {"vkDestroyAccelerationStructureKHR", vkDestroyAccelerationStructureKHR != nullptr},
            {"vkCmdBuildAccelerationStructuresKHR", vkCmdBuildAccelerationStructuresKHR != nullptr},
            {"vkGetAccelerationStructureDeviceAddressKHR", vkGetAccelerationStructureDeviceAddressKHR != nullptr},
        };
        for (const auto& [name, resolved] : entryPoints) {
            if (!resolved) {
                m_rayQueryMissing.push_back(std::string("entry point ") + name);
                m_supportsAccelerationStructures = false;
                m_supportsInlineRayQuery = false;
            }
        }
    }
    if (m_supportsAccelerationStructures) {
        VkPhysicalDeviceAccelerationStructurePropertiesKHR asProps = {};
        asProps.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_PROPERTIES_KHR;
        VkPhysicalDeviceProperties2 props2 = {};
        props2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2;
        props2.pNext = &asProps;
        vkGetPhysicalDeviceProperties2(m_physicalDevice, &props2);
        m_asScratchAlignment = asProps.minAccelerationStructureScratchOffsetAlignment;
        m_asMaxGeometryCount = static_cast<uint32_t>(std::min<uint64_t>(asProps.maxGeometryCount, UINT32_MAX));
        m_asMaxPrimitiveCount = asProps.maxPrimitiveCount;
        m_asMaxInstanceCount = asProps.maxInstanceCount;
    }
    UZ_LOG(RHI, Info, "Acceleration structures: {}; inline ray queries: {}{}{}",
           m_supportsAccelerationStructures ? "enabled" : "not enabled",
           m_supportsInlineRayQuery ? "enabled" : "not enabled",
           m_rayQueryMissing.empty() ? "" : "; missing: ",
           [&] {
               std::string names;
               for (const std::string& name : m_rayQueryMissing) names += (names.empty() ? "" : ", ") + name;
               return names;
           }());

    UZ_LOG(RHI, Info, "Vulkan device created (graphicsQueue={}, transferQueue={}, computeQueue={})",
           m_graphicsQueueFamily, m_transferQueueFamily,
           m_computeQueueFamily == UINT32_MAX ? -1 : static_cast<int>(m_computeQueueFamily));

    // Query and log descriptor indexing capabilities for future bindless support
    {
        VkPhysicalDeviceVulkan12Features supported12 = {};
        supported12.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES;

        VkPhysicalDeviceFeatures2 features2 = {};
        features2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
        features2.pNext = &supported12;
        vkGetPhysicalDeviceFeatures2(m_physicalDevice, &features2);

        UZ_LOG(RHI, Info, "Descriptor indexing capabilities: "
               "descriptorIndexing={}, "
               "runtimeDescriptorArray={}, "
               "descriptorBindingPartiallyBound={}, "
               "descriptorBindingVariableDescriptorCount={}, "
               "shaderSampledImageArrayNonUniformIndexing={}",
               supported12.descriptorIndexing ? "true" : "false",
               supported12.runtimeDescriptorArray ? "true" : "false",
               supported12.descriptorBindingPartiallyBound ? "true" : "false",
               supported12.descriptorBindingVariableDescriptorCount ? "true" : "false",
               supported12.shaderSampledImageArrayNonUniformIndexing ? "true" : "false");

        m_bindlessSupported = supported12.descriptorIndexing
                           && supported12.runtimeDescriptorArray
                           && supported12.descriptorBindingPartiallyBound
                           && supported12.shaderSampledImageArrayNonUniformIndexing;

        if (m_bindlessSupported) {
            UZ_LOG(RHI, Info, "Bindless descriptors: AVAILABLE (all required features supported)");
        } else {
            UZ_LOG(RHI, Warning, "Bindless descriptors: NOT AVAILABLE (missing required features)");
        }

        // UZP-MOD-007: what the bindless texture set (CreateBindlessTextureSet) needs, by name:
        // the features the device enabled above, then the update-after-bind limits of set 0
        // (the fixed layout's compute bindings) plus the set's capacity.
        m_bindlessMissing.clear();
        const std::pair<const char*, VkBool32> features[] = {
            {"descriptorIndexing", supported12.descriptorIndexing},
            {"runtimeDescriptorArray", supported12.runtimeDescriptorArray},
            {"descriptorBindingPartiallyBound", supported12.descriptorBindingPartiallyBound},
            {"shaderSampledImageArrayNonUniformIndexing", supported12.shaderSampledImageArrayNonUniformIndexing},
            {"descriptorBindingSampledImageUpdateAfterBind", supported12.descriptorBindingSampledImageUpdateAfterBind},
            {"descriptorBindingUpdateUnusedWhilePending", supported12.descriptorBindingUpdateUnusedWhilePending},
        };
        for (const auto& [name, on] : features) {
            if (on != VK_TRUE) m_bindlessMissing.emplace_back(name);
        }
        VkPhysicalDeviceVulkan12Properties props12 = {};
        props12.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_PROPERTIES;
        VkPhysicalDeviceProperties2 props2 = {};
        props2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2;
        props2.pNext = &props12;
        vkGetPhysicalDeviceProperties2(m_physicalDevice, &props2);
        // Set 0 in the compute stage: 16 sampled images, 16 uniform buffers, 16 storage images,
        // 16 storage buffers and, with inline ray queries, one acceleration structure.
        constexpr uint64_t kSet0SampledImages = 16;
        const uint64_t set0Resources = 64 + (m_supportsInlineRayQuery ? 1 : 0);
        // The set-0 pool (CreateDescriptorPool): every descriptor of its sizes.
        const uint64_t set0Pool = 16384 + 4096 + 4096 + 4096 + 2048 + 8192 + (m_supportsInlineRayQuery ? 4096 : 0);
        const uint64_t capacity = kBindlessTextureCapacity;
        const struct {
            const char* name;
            uint64_t found;
            uint64_t required;
        } limits[] = {
            {"maxPerStageDescriptorUpdateAfterBindSampledImages",
             props12.maxPerStageDescriptorUpdateAfterBindSampledImages, kSet0SampledImages + capacity},
            {"maxDescriptorSetUpdateAfterBindSampledImages", props12.maxDescriptorSetUpdateAfterBindSampledImages,
             kSet0SampledImages + capacity},
            {"maxPerStageUpdateAfterBindResources", props12.maxPerStageUpdateAfterBindResources,
             set0Resources + capacity},
            {"maxUpdateAfterBindDescriptorsInAllPools", props12.maxUpdateAfterBindDescriptorsInAllPools,
             set0Pool + capacity},
        };
        for (const auto& limit : limits) {
            if (limit.found < limit.required) {
                m_bindlessMissing.push_back(std::string(limit.name) + " >= " + std::to_string(limit.required) +
                                            " (found " + std::to_string(limit.found) + ")");
            }
        }
    }

    // Create timeline semaphores for async queue synchronization.
    // These mirror DX12's ID3D12Fence objects used for cross-queue waits.
    // Timeline semaphores are core in Vulkan 1.2 (VK_KHR_timeline_semaphore).
    {
        VkSemaphoreTypeCreateInfo timelineCI = {};
        timelineCI.sType = VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO;
        timelineCI.semaphoreType = VK_SEMAPHORE_TYPE_TIMELINE;
        timelineCI.initialValue = 0;

        VkSemaphoreCreateInfo semCI = {};
        semCI.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
        semCI.pNext = &timelineCI;

        VkResult semResult = vkCreateSemaphore(m_device, &semCI, nullptr, &m_copyTimelineSemaphore);
        if (semResult != VK_SUCCESS) {
            UZ_LOG(RHI, Error, "Failed to create copy timeline semaphore, result={}", static_cast<int>(semResult));
            return false;
        }

        semResult = vkCreateSemaphore(m_device, &semCI, nullptr, &m_computeTimelineSemaphore);
        if (semResult != VK_SUCCESS) {
            UZ_LOG(RHI, Error, "Failed to create compute timeline semaphore, result={}", static_cast<int>(semResult));
            return false;
        }

        semResult = vkCreateSemaphore(m_device, &semCI, nullptr, &m_graphicsTimelineSemaphore);
        if (semResult != VK_SUCCESS) {
            UZ_LOG(RHI, Error, "Failed to create graphics timeline semaphore, result={}", static_cast<int>(semResult));
            return false;
        }

        UZ_LOG(RHI, Info, "Created 3 timeline semaphores for async queue synchronization");
    }

    return true;
}

bool VulkanDevice::CreateAllocator() {
    UZ_PROFILE_FUNCTION();

    VmaVulkanFunctions vulkanFunctions = {};
    vulkanFunctions.vkGetInstanceProcAddr = vkGetInstanceProcAddr;
    vulkanFunctions.vkGetDeviceProcAddr = vkGetDeviceProcAddr;

    VmaAllocatorCreateInfo allocatorCI = {};
    allocatorCI.flags = VMA_ALLOCATOR_CREATE_BUFFER_DEVICE_ADDRESS_BIT;
    allocatorCI.physicalDevice = m_physicalDevice;
    allocatorCI.device = m_device;
    allocatorCI.instance = m_instance;
    allocatorCI.pVulkanFunctions = &vulkanFunctions;
    allocatorCI.vulkanApiVersion = VK_API_VERSION_1_2;

    VkResult result = vmaCreateAllocator(&allocatorCI, &m_allocator);
    if (result != VK_SUCCESS) {
        UZ_LOG(RHI, Error, "vmaCreateAllocator failed, result={}", static_cast<int>(result));
        return false;
    }

    UZ_LOG(RHI, Info, "VMA allocator created");
    return true;
}

bool VulkanDevice::CreateDescriptorPool() {
    UZ_PROFILE_FUNCTION();

    // Large pool sizes for the global descriptor heap
    VkDescriptorPoolSize poolSizes[] = {
        { VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 16384 },
        { VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 4096 },
        { VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 4096 },
        { VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 4096 },
        { VK_DESCRIPTOR_TYPE_SAMPLER, 2048 },
        { VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 8192 },
        // UZP-MOD-007: one acceleration structure per snapshot; only with inline ray queries
        // (the type needs VK_KHR_acceleration_structure), so it is the last entry.
        { VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR, 4096 },
    };
    const uint32_t poolSizeCount = static_cast<uint32_t>(std::size(poolSizes)) - (m_supportsInlineRayQuery ? 0u : 1u);

    VkDescriptorPoolCreateInfo poolCI = {};
    poolCI.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    poolCI.flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT
                 | VK_DESCRIPTOR_POOL_CREATE_UPDATE_AFTER_BIND_BIT;
    poolCI.maxSets = 32768;
    poolCI.poolSizeCount = poolSizeCount;  // UZP-MOD-007
    poolCI.pPoolSizes = poolSizes;

    VkResult result = vkCreateDescriptorPool(m_device, &poolCI, nullptr, &m_descriptorPool);
    if (result != VK_SUCCESS) {
        UZ_LOG(RHI, Error, "vkCreateDescriptorPool failed, result={}", static_cast<int>(result));
        return false;
    }

    UZ_LOG(RHI, Info, "Vulkan descriptor pool created");
    return true;
}

bool VulkanDevice::CreateDescriptorSetLayout() {
    UZ_PROFILE_FUNCTION();

    // ── Create static samplers (equivalent to DX12 static samplers) ─────────
    // s0 (binding 16): linear wrap — general texturing
    {
        VkSamplerCreateInfo ci = {};
        ci.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
        /// 16x anisotropic filtering — standard quality for material textures
        ci.magFilter = VK_FILTER_LINEAR;
        ci.minFilter = VK_FILTER_LINEAR;
        ci.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
        ci.addressModeU = VK_SAMPLER_ADDRESS_MODE_REPEAT;
        ci.addressModeV = VK_SAMPLER_ADDRESS_MODE_REPEAT;
        ci.addressModeW = VK_SAMPLER_ADDRESS_MODE_REPEAT;
        ci.anisotropyEnable = VK_TRUE;
        ci.maxAnisotropy = 16.0f;
        ci.minLod = 0.0f;
        ci.maxLod = VK_LOD_CLAMP_NONE;
        if (vkCreateSampler(m_device, &ci, nullptr, &m_staticSamplerLinear) != VK_SUCCESS) {
            UZ_LOG(RHI, Error, "Failed to create static linear sampler");
            return false;
        }
    }
    // s1 (binding 17): comparison LESS, border black — shadow PCF
    {
        VkSamplerCreateInfo ci = {};
        ci.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
        ci.magFilter = VK_FILTER_LINEAR;
        ci.minFilter = VK_FILTER_LINEAR;
        ci.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
        ci.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
        ci.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
        ci.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
        ci.borderColor = VK_BORDER_COLOR_FLOAT_OPAQUE_BLACK;
        ci.compareEnable = VK_TRUE;
        ci.compareOp = VK_COMPARE_OP_LESS; // Shadow maps use standard-Z (standard)
        ci.maxAnisotropy = 1.0f;
        ci.minLod = 0.0f;
        ci.maxLod = VK_LOD_CLAMP_NONE;
        if (vkCreateSampler(m_device, &ci, nullptr, &m_staticSamplerShadow) != VK_SUCCESS) {
            UZ_LOG(RHI, Error, "Failed to create static shadow comparison sampler");
            return false;
        }
    }

    // s2 (binding 18): bilinear clamp — post-process, LUT lookups, IBL BRDF
    {
        VkSamplerCreateInfo ci = {};
        ci.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
        ci.magFilter = VK_FILTER_LINEAR;
        ci.minFilter = VK_FILTER_LINEAR;
        ci.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
        ci.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        ci.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        ci.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        ci.maxAnisotropy = 1.0f;
        ci.minLod = 0.0f;
        ci.maxLod = VK_LOD_CLAMP_NONE;
        if (vkCreateSampler(m_device, &ci, nullptr, &m_staticSamplerBilinearClamp) != VK_SUCCESS) {
            UZ_LOG(RHI, Error, "Failed to create static bilinear clamp sampler");
            return false;
        }
    }
    // s3 (binding 19): bilinear wrap — 3D noise, weather maps
    {
        VkSamplerCreateInfo ci = {};
        ci.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
        ci.magFilter = VK_FILTER_LINEAR;
        ci.minFilter = VK_FILTER_LINEAR;
        ci.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
        ci.addressModeU = VK_SAMPLER_ADDRESS_MODE_REPEAT;
        ci.addressModeV = VK_SAMPLER_ADDRESS_MODE_REPEAT;
        ci.addressModeW = VK_SAMPLER_ADDRESS_MODE_REPEAT;
        ci.maxAnisotropy = 1.0f;
        ci.minLod = 0.0f;
        ci.maxLod = VK_LOD_CLAMP_NONE;
        if (vkCreateSampler(m_device, &ci, nullptr, &m_staticSamplerBilinearWrap) != VK_SUCCESS) {
            UZ_LOG(RHI, Error, "Failed to create static bilinear wrap sampler");
            return false;
        }
    }

    // ── Descriptor set layout ───────────────────────────────────────────────
    // Matches the DXC -fvk-*-shift flags in shader_compiler.cpp:
    //   binding 0..15  = SAMPLED_IMAGE  (t0..t15, via -fvk-t-shift 0 0)
    //   binding 16..31 = SAMPLER        (s0..s15, via -fvk-s-shift 16 0)
    //   binding 32..47 = UNIFORM_BUFFER (b0..b15, via -fvk-b-shift 32 0)
    //   binding 48..63 = STORAGE_IMAGE  (u0..u15, via -fvk-u-shift 48 0)
    //   binding 64..79 = STORAGE_BUFFER (UZP-MOD-013: [[vk::binding(64 + n, 0)]], compute)
    constexpr uint32_t kMaxTextureBindings = 16;
    constexpr uint32_t kSamplerBindingOffset = 16;
    constexpr uint32_t kMaxSamplerBindings = 16;
    constexpr uint32_t kCBBindingOffset = 32;
    constexpr uint32_t kMaxCBBindings = 16;
    constexpr uint32_t kUAVBindingOffset = 48;
    constexpr uint32_t kMaxUAVBindings = 16;

    constexpr uint32_t kTotalBindings = kMaxTextureBindings + kMaxSamplerBindings + kMaxCBBindings + kMaxUAVBindings
                                      + kMaxStorageBufferBindings;  // UZP-MOD-013
    // UZP-MOD-007: binding 80, the acceleration structure, follows when inline ray queries are on.
    VkDescriptorSetLayoutBinding bindings[kTotalBindings + 1] = {};

    for (uint32_t i = 0; i < kMaxTextureBindings; ++i) {
        bindings[i].binding = i;
        bindings[i].descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
        bindings[i].descriptorCount = 1;
        bindings[i].stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT
                               | VK_SHADER_STAGE_COMPUTE_BIT;
    }

    for (uint32_t i = 0; i < kMaxSamplerBindings; ++i) {
        auto& b = bindings[kMaxTextureBindings + i];
        b.binding = kSamplerBindingOffset + i;
        b.descriptorType = VK_DESCRIPTOR_TYPE_SAMPLER;
        b.descriptorCount = 1;
        b.stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT
                     | VK_SHADER_STAGE_COMPUTE_BIT;
    }

    // Make s0-s3 immutable samplers — equivalent to DX12 static samplers.
    // These are baked into the descriptor set layout and never need explicit binding.
    bindings[kMaxTextureBindings + 0].pImmutableSamplers = &m_staticSamplerLinear;        // s0: aniso wrap
    bindings[kMaxTextureBindings + 1].pImmutableSamplers = &m_staticSamplerShadow;        // s1: PCF comparison
    bindings[kMaxTextureBindings + 2].pImmutableSamplers = &m_staticSamplerBilinearClamp; // s2: bilinear clamp
    bindings[kMaxTextureBindings + 3].pImmutableSamplers = &m_staticSamplerBilinearWrap;  // s3: bilinear wrap

    // b registers (b0-b15) → bindings 32-47 as uniform buffers
    for (uint32_t i = 0; i < kMaxCBBindings; ++i) {
        auto& b = bindings[kMaxTextureBindings + kMaxSamplerBindings + i];
        b.binding = kCBBindingOffset + i;
        b.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
        b.descriptorCount = 1;
        b.stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT
                     | VK_SHADER_STAGE_COMPUTE_BIT;
    }

    // u registers (u0-u15) → bindings 48-63 as storage images (RWTexture2D / RWBuffer)
    for (uint32_t i = 0; i < kMaxUAVBindings; ++i) {
        auto& b = bindings[kMaxTextureBindings + kMaxSamplerBindings + kMaxCBBindings + i];
        b.binding = kUAVBindingOffset + i;
        b.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
        b.descriptorCount = 1;
        b.stageFlags = VK_SHADER_STAGE_COMPUTE_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
    }

    // UZP-MOD-013: structured buffers of compute kernels → bindings 64-79 as storage buffers
    for (uint32_t i = 0; i < kMaxStorageBufferBindings; ++i) {
        auto& b = bindings[kMaxTextureBindings + kMaxSamplerBindings + kMaxCBBindings + kMaxUAVBindings + i];
        b.binding = kStorageBufferBindingOffset + i;
        b.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        b.descriptorCount = 1;
        b.stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
    }

    // Mark all bindings as PARTIALLY_BOUND so unwritten bindings in a new
    // descriptor set snapshot are not accessed by the GPU (we only copy
    // bindings that were actually written via m_writtenBindingsMask).
    VkDescriptorBindingFlags bindingFlags[kTotalBindings + 1] = {};  // UZP-MOD-007: + binding 80
    for (uint32_t i = 0; i < kTotalBindings; ++i) {
        bindingFlags[i] = VK_DESCRIPTOR_BINDING_PARTIALLY_BOUND_BIT
                        | VK_DESCRIPTOR_BINDING_UPDATE_AFTER_BIND_BIT;
    }
    // UZP-MOD-013: the storage buffers are not update-after-bind (that needs
    // descriptorBindingStorageBufferUpdateAfterBind); a snapshot is written before it is bound.
    for (uint32_t i = kTotalBindings - kMaxStorageBufferBindings; i < kTotalBindings; ++i) {
        bindingFlags[i] = VK_DESCRIPTOR_BINDING_PARTIALLY_BOUND_BIT;
    }
    // UZP-MOD-007: the TLAS of an inline-ray-query kernel at binding 80 (compute, partially bound,
    // not update-after-bind, so descriptorBindingAccelerationStructureUpdateAfterBind is not
    // needed); a snapshot is written before it is bound, like the storage buffers.
    uint32_t layoutBindingCount = kTotalBindings;
    if (m_supportsInlineRayQuery) {
        auto& b = bindings[kTotalBindings];
        b.binding = kAccelerationStructureBinding;
        b.descriptorType = VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR;
        b.descriptorCount = 1;
        b.stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
        bindingFlags[kTotalBindings] = VK_DESCRIPTOR_BINDING_PARTIALLY_BOUND_BIT;
        layoutBindingCount = kTotalBindings + 1;
    }
    VkDescriptorSetLayoutBindingFlagsCreateInfo bindingFlagsCI = {};
    bindingFlagsCI.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_BINDING_FLAGS_CREATE_INFO;
    bindingFlagsCI.bindingCount  = layoutBindingCount;  // UZP-MOD-007
    bindingFlagsCI.pBindingFlags = bindingFlags;

    VkDescriptorSetLayoutCreateInfo layoutCI = {};
    layoutCI.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    layoutCI.flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_UPDATE_AFTER_BIND_POOL_BIT;
    layoutCI.pNext = &bindingFlagsCI;
    layoutCI.bindingCount = layoutBindingCount;  // UZP-MOD-007
    layoutCI.pBindings = bindings;

    VkResult result = vkCreateDescriptorSetLayout(m_device, &layoutCI, nullptr, &m_descriptorSetLayout);
    if (result != VK_SUCCESS) {
        UZ_LOG(RHI, Error, "vkCreateDescriptorSetLayout failed, result={}", static_cast<int>(result));
        return false;
    }

    UZ_LOG(RHI, Info, "Vulkan descriptor set layout created (16 textures + 16 samplers [s0=linear, s1=shadow] + 16 CBVs + 16 UAVs + 16 storage buffers)");
    return true;
}

bool VulkanDevice::CreatePipelineLayout() {
    UZ_PROFILE_FUNCTION();

    // 128 bytes of push constants — matches DX12 root constant space (32 uint32 values)
    VkPushConstantRange pushConstantRange = {};
    pushConstantRange.stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT
                                 | VK_SHADER_STAGE_COMPUTE_BIT;
    pushConstantRange.offset = 0;
    pushConstantRange.size = 128;

    VkPipelineLayoutCreateInfo layoutCI = {};
    layoutCI.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    layoutCI.pushConstantRangeCount = 1;
    layoutCI.pPushConstantRanges = &pushConstantRange;
    // UZP-MOD-007: set 1, the bindless texture set, when it exists.
    const VkDescriptorSetLayout setLayouts[2] = {m_descriptorSetLayout, m_bindlessSetLayout};
    layoutCI.setLayoutCount = m_bindlessTextures ? 2u : 1u;
    layoutCI.pSetLayouts = setLayouts;

    VkResult result = vkCreatePipelineLayout(m_device, &layoutCI, nullptr, &m_pipelineLayout);
    if (result != VK_SUCCESS) {
        UZ_LOG(RHI, Error, "vkCreatePipelineLayout failed, result={}", static_cast<int>(result));
        return false;
    }

    UZ_LOG(RHI, Info, "Vulkan pipeline layout created (128 bytes push constants + descriptor set 0{})",
           m_bindlessTextures ? " + bindless set 1" : "");
    return true;
}

// UZP-MOD-007: the bindless texture set. One set for the device's life: binding 0 holds
// kBindlessTextureCapacity sampled images (compute), partially bound (unwritten and released
// slots are never read), update-after-bind and update-unused-while-pending (a new texture's slot is
// written while earlier work that reads other slots is pending). Without every feature and limit
// it needs (m_bindlessMissing) the set is not created and the pipeline layout keeps set 0 only.
bool VulkanDevice::CreateBindlessTextureSet() {
    m_bindlessTextures = false;
    if (!m_bindlessMissing.empty()) {
        std::string names;
        for (const std::string& name : m_bindlessMissing) names += (names.empty() ? "" : ", ") + name;
        UZ_LOG(RHI, Warning, "Bindless texture set not created; missing: {}", names);
        return true;
    }
    VkDescriptorSetLayoutBinding binding = {};
    binding.binding = 0;
    binding.descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
    binding.descriptorCount = kBindlessTextureCapacity;
    binding.stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
    const VkDescriptorBindingFlags flags = VK_DESCRIPTOR_BINDING_PARTIALLY_BOUND_BIT |
                                           VK_DESCRIPTOR_BINDING_UPDATE_AFTER_BIND_BIT |
                                           VK_DESCRIPTOR_BINDING_UPDATE_UNUSED_WHILE_PENDING_BIT;
    VkDescriptorSetLayoutBindingFlagsCreateInfo flagsCI = {};
    flagsCI.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_BINDING_FLAGS_CREATE_INFO;
    flagsCI.bindingCount = 1;
    flagsCI.pBindingFlags = &flags;
    VkDescriptorSetLayoutCreateInfo layoutCI = {};
    layoutCI.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    layoutCI.flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_UPDATE_AFTER_BIND_POOL_BIT;
    layoutCI.pNext = &flagsCI;
    layoutCI.bindingCount = 1;
    layoutCI.pBindings = &binding;
    VkResult result = vkCreateDescriptorSetLayout(m_device, &layoutCI, nullptr, &m_bindlessSetLayout);
    if (result != VK_SUCCESS) {
        UZ_LOG(RHI, Error, "bindless set layout: vkCreateDescriptorSetLayout failed, result={}", static_cast<int>(result));
        return false;
    }
    const VkDescriptorPoolSize poolSize = {VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, kBindlessTextureCapacity};
    VkDescriptorPoolCreateInfo poolCI = {};
    poolCI.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    poolCI.flags = VK_DESCRIPTOR_POOL_CREATE_UPDATE_AFTER_BIND_BIT;
    poolCI.maxSets = 1;
    poolCI.poolSizeCount = 1;
    poolCI.pPoolSizes = &poolSize;
    result = vkCreateDescriptorPool(m_device, &poolCI, nullptr, &m_bindlessPool);
    if (result != VK_SUCCESS) {
        UZ_LOG(RHI, Error, "bindless set pool: vkCreateDescriptorPool failed, result={}", static_cast<int>(result));
        return false;
    }
    VkDescriptorSetAllocateInfo allocInfo = {};
    allocInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    allocInfo.descriptorPool = m_bindlessPool;
    allocInfo.descriptorSetCount = 1;
    allocInfo.pSetLayouts = &m_bindlessSetLayout;
    result = vkAllocateDescriptorSets(m_device, &allocInfo, &m_bindlessSet);
    if (result != VK_SUCCESS) {
        UZ_LOG(RHI, Error, "bindless set: vkAllocateDescriptorSets failed, result={}", static_cast<int>(result));
        return false;
    }
    m_bindlessTextures = true;
    UZ_LOG(RHI, Info, "Bindless texture set created ({} sampled images at set 1, binding 0)", kBindlessTextureCapacity);
    return true;
}

void VulkanDevice::AssignBindlessSlot(VulkanTexture& texture) {
    texture.bindlessIndex = UINT32_MAX;
    const RHITextureDesc& desc = texture.desc;
    if (!m_bindlessTextures || !HasFlag(desc.usage, RHITextureUsage::ShaderResource) || desc.is3D ||
        desc.depthOrArraySize != 1 || IsDepthFormat(desc.format) || texture.imageView == VK_NULL_HANDLE) {
        return;
    }
    uint32_t slot = UINT32_MAX;
    if (!m_bindlessFree.empty()) {
        slot = m_bindlessFree.front();
        m_bindlessFree.pop_front();
    } else if (m_bindlessNext < kBindlessTextureCapacity) {
        slot = m_bindlessNext++;
    } else {
        UZ_LOG(RHI, Warning, "Bindless texture set is full ({} slots); the texture has no bindless slot",
               kBindlessTextureCapacity);
        return;
    }
    VkDescriptorImageInfo imageInfo = {};
    imageInfo.imageView = texture.imageView;
    imageInfo.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    VkWriteDescriptorSet write = {};
    write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    write.dstSet = m_bindlessSet;
    write.dstBinding = 0;
    write.dstArrayElement = slot;
    write.descriptorCount = 1;
    write.descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
    write.pImageInfo = &imageInfo;
    vkUpdateDescriptorSets(m_device, 1, &write, 0, nullptr);
    texture.bindlessIndex = slot;
}


// ─────────────────────────────────────────────────────────────────────────────
// Swap Chain Operations
// ─────────────────────────────────────────────────────────────────────────────

IRHISwapChain* VulkanDevice::CreateSwapChain(const RHISwapChainDesc& desc) {
    auto* swapChain = new VulkanSwapChain();
    if (!swapChain->Init(this, desc)) {
        UZ_LOG(RHI, Error, "VulkanSwapChain::Init failed");
        delete swapChain;
        return nullptr;
    }
    return swapChain;
}

void VulkanDevice::DestroySwapChain(IRHISwapChain* swapChain) {
    delete swapChain;
}

// ─────────────────────────────────────────────────────────────────────────────
// Fence Operations
// ─────────────────────────────────────────────────────────────────────────────

IRHIFence* VulkanDevice::CreateFence() {
    auto* fence = new VulkanFence();
    if (!fence->Init(this)) {
        UZ_LOG(RHI, Error, "VulkanFence::Init failed");
        delete fence;
        return nullptr;
    }
    return fence;
}

void VulkanDevice::DestroyFence(IRHIFence* fence) {
    delete fence;
}

// ─────────────────────────────────────────────────────────────────────────────
// Command List Operations
// ─────────────────────────────────────────────────────────────────────────────

IRHICommandList* VulkanDevice::CreateCommandList(RHIQueueType queue) {
    auto* cmdList = new VulkanCommandList();
    if (!cmdList->Init(this, queue)) {
        UZ_LOG(RHI, Error, "VulkanCommandList::Init failed");
        delete cmdList;
        return nullptr;
    }
    return cmdList;
}

void VulkanDevice::DestroyCommandList(IRHICommandList* cmdList) {
    delete cmdList;
}

// ─────────────────────────────────────────────────────────────────────────────
// Synchronization
// ─────────────────────────────────────────────────────────────────────────────

void VulkanDevice::WaitIdle() {
    UZ_PROFILE_FUNCTION();
    if (m_device != VK_NULL_HANDLE) {
        vkDeviceWaitIdle(m_device);
    }
}

// ─────────────────────────────────────────────────────────────────────────────
// Device Queries
// ─────────────────────────────────────────────────────────────────────────────

const char* VulkanDevice::GetAdapterName() const {
    return m_adapterName.c_str();
}

const char* VulkanDevice::GetFeatureLevel() const {
    return m_apiVersionStr.c_str();
}

RHIMemoryBudget VulkanDevice::GetMemoryBudget() const {
    if (!m_physicalDevice) return {};

    RHIMemoryBudget budget = {};

    if (m_memoryBudgetSupported) {
        // VK_EXT_memory_budget provides accurate real-time VRAM budget and usage
        // via vkGetPhysicalDeviceMemoryProperties2. The driver reports per-heap
        // budget (how much the process can use) and usage (how much is currently
        // allocated), accounting for other processes sharing the GPU.
        VkPhysicalDeviceMemoryBudgetPropertiesEXT budgetProps = {};
        budgetProps.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_BUDGET_PROPERTIES_EXT;

        VkPhysicalDeviceMemoryProperties2 memProps2 = {};
        memProps2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_PROPERTIES_2;
        memProps2.pNext = &budgetProps;

        vkGetPhysicalDeviceMemoryProperties2(m_physicalDevice, &memProps2);

        for (uint32_t i = 0; i < memProps2.memoryProperties.memoryHeapCount; ++i) {
            if (memProps2.memoryProperties.memoryHeaps[i].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) {
                budget.budgetBytes += budgetProps.heapBudget[i];
                budget.usageBytes += budgetProps.heapUsage[i];
            }
        }
    } else {
        // Fallback: report heap size as budget, VMA allocation total as usage.
        // Less accurate — budget is the physical heap size (not accounting for
        // other processes), and usage is only what VMA tracks (not driver overhead).
        VkPhysicalDeviceMemoryProperties memProps = {};
        vkGetPhysicalDeviceMemoryProperties(m_physicalDevice, &memProps);

        for (uint32_t i = 0; i < memProps.memoryHeapCount; ++i) {
            if (memProps.memoryHeaps[i].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) {
                budget.budgetBytes += memProps.memoryHeaps[i].size;
            }
        }

        if (m_allocator) {
            VmaTotalStatistics stats = {};
            vmaCalculateStatistics(m_allocator, &stats);
            budget.usageBytes = stats.total.statistics.allocationBytes;
        }
    }

    return budget;
}

// ─────────────────────────────────────────────────────────────────────────────
// Resource Lookup by Logical Index
// ─────────────────────────────────────────────────────────────────────────────

VulkanTexture* VulkanDevice::FindTextureBySrvIndex(uint32_t srvIndex) {
    for (auto& tex : m_texturePool.Slots()) {
        if (tex.srvIndex == srvIndex && tex.image != VK_NULL_HANDLE) {
            return &tex;
        }
    }
    return nullptr;
}

VulkanTexture* VulkanDevice::FindTextureByPoolIndex(uint32_t poolIndex) {
    auto& slots = m_texturePool.Slots();
    if (poolIndex < slots.size()) {
        auto& tex = slots[poolIndex];
        if (tex.image != VK_NULL_HANDLE && tex.imageView != VK_NULL_HANDLE) {
            return &tex;
        }
    }
    return nullptr;
}

VulkanSampler* VulkanDevice::FindSamplerByIndex(uint32_t samplerIndex) {
    for (auto& sam : m_samplerPool.Slots()) {
        if (sam.samplerIndex == samplerIndex && sam.sampler != VK_NULL_HANDLE) {
            return &sam;
        }
    }
    return nullptr;
}

// ─────────────────────────────────────────────────────────────────────────────
// Copy Queue — Async upload synchronization via timeline semaphores
// ─────────────────────────────────────────────────────────────────────────────

uint64_t VulkanDevice::SignalCopyQueue()
{
    ++m_copyFenceValue;

    // Signal the copy timeline semaphore from the transfer queue.
    // This is the Vulkan equivalent of DX12's ID3D12CommandQueue::Signal(fence, value).
    VkTimelineSemaphoreSubmitInfo timelineInfo = {};
    timelineInfo.sType = VK_STRUCTURE_TYPE_TIMELINE_SEMAPHORE_SUBMIT_INFO;
    timelineInfo.signalSemaphoreValueCount = 1;
    timelineInfo.pSignalSemaphoreValues = &m_copyFenceValue;

    VkSubmitInfo submitInfo = {};
    submitInfo.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    submitInfo.pNext = &timelineInfo;
    submitInfo.signalSemaphoreCount = 1;
    submitInfo.pSignalSemaphores = &m_copyTimelineSemaphore;

    VkResult result = vkQueueSubmit(m_transferQueue, 1, &submitInfo, VK_NULL_HANDLE);
    if (result != VK_SUCCESS) {
        UZ_LOG(RHI, Error, "SignalCopyQueue failed: vkQueueSubmit result={}", static_cast<int>(result));
        return 0;
    }
    return m_copyFenceValue;
}

void VulkanDevice::GraphicsWaitForCopy(uint64_t value)
{
    // Insert a GPU-side wait on the graphics queue until the copy timeline
    // semaphore reaches the specified value. This is the Vulkan equivalent
    // of DX12's ID3D12CommandQueue::Wait(fence, value).
    VkTimelineSemaphoreSubmitInfo timelineInfo = {};
    timelineInfo.sType = VK_STRUCTURE_TYPE_TIMELINE_SEMAPHORE_SUBMIT_INFO;
    timelineInfo.waitSemaphoreValueCount = 1;
    timelineInfo.pWaitSemaphoreValues = &value;

    VkPipelineStageFlags waitStage = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;

    VkSubmitInfo submitInfo = {};
    submitInfo.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    submitInfo.pNext = &timelineInfo;
    submitInfo.waitSemaphoreCount = 1;
    submitInfo.pWaitSemaphores = &m_copyTimelineSemaphore;
    submitInfo.pWaitDstStageMask = &waitStage;

    VkResult result = vkQueueSubmit(m_graphicsQueue, 1, &submitInfo, VK_NULL_HANDLE);
    if (result != VK_SUCCESS) {
        UZ_LOG(RHI, Error, "GraphicsWaitForCopy failed: vkQueueSubmit result={}", static_cast<int>(result));
    }
}

// ─────────────────────────────────────────────────────────────────────────────
// Compute Queue — Async compute synchronization via timeline semaphores
// ─────────────────────────────────────────────────────────────────────────────

uint64_t VulkanDevice::SignalComputeQueue()
{
    ++m_computeFenceValue;

    // If no dedicated compute queue, submit signal on the graphics queue.
    // This matches the DX12 pattern where compute work runs on a separate queue.
    VkQueue targetQueue = (m_computeQueue != VK_NULL_HANDLE) ? m_computeQueue : m_graphicsQueue;

    VkTimelineSemaphoreSubmitInfo timelineInfo = {};
    timelineInfo.sType = VK_STRUCTURE_TYPE_TIMELINE_SEMAPHORE_SUBMIT_INFO;
    timelineInfo.signalSemaphoreValueCount = 1;
    timelineInfo.pSignalSemaphoreValues = &m_computeFenceValue;

    VkSubmitInfo submitInfo = {};
    submitInfo.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    submitInfo.pNext = &timelineInfo;
    submitInfo.signalSemaphoreCount = 1;
    submitInfo.pSignalSemaphores = &m_computeTimelineSemaphore;

    VkResult result = vkQueueSubmit(targetQueue, 1, &submitInfo, VK_NULL_HANDLE);
    if (result != VK_SUCCESS) {
        UZ_LOG(RHI, Error, "SignalComputeQueue failed: vkQueueSubmit result={}", static_cast<int>(result));
        return 0;
    }
    return m_computeFenceValue;
}

void VulkanDevice::GraphicsWaitForCompute(uint64_t value)
{
    VkTimelineSemaphoreSubmitInfo timelineInfo = {};
    timelineInfo.sType = VK_STRUCTURE_TYPE_TIMELINE_SEMAPHORE_SUBMIT_INFO;
    timelineInfo.waitSemaphoreValueCount = 1;
    timelineInfo.pWaitSemaphoreValues = &value;

    VkPipelineStageFlags waitStage = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;

    VkSubmitInfo submitInfo = {};
    submitInfo.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    submitInfo.pNext = &timelineInfo;
    submitInfo.waitSemaphoreCount = 1;
    submitInfo.pWaitSemaphores = &m_computeTimelineSemaphore;
    submitInfo.pWaitDstStageMask = &waitStage;

    VkResult result = vkQueueSubmit(m_graphicsQueue, 1, &submitInfo, VK_NULL_HANDLE);
    if (result != VK_SUCCESS) {
        UZ_LOG(RHI, Error, "GraphicsWaitForCompute failed: vkQueueSubmit result={}", static_cast<int>(result));
    }
}

void VulkanDevice::ComputeWaitForGraphics(uint64_t value)
{
    // The graphics queue signals its own timeline semaphore.
    // To make the compute queue wait, we first need to signal the graphics
    // timeline, then have the compute queue wait on it.
    // The caller is expected to have signaled a value on the graphics queue
    // (via frame fence or explicit signal). We use m_graphicsTimelineSemaphore
    // as the cross-queue wait target, matching DX12's pattern where
    // ComputeWaitForGraphics uses the direct queue's fence (m_idleFence).
    VkQueue targetQueue = (m_computeQueue != VK_NULL_HANDLE) ? m_computeQueue : m_graphicsQueue;

    // If compute and graphics are the same queue, a wait is a no-op since
    // commands execute in submission order on the same queue.
    if (targetQueue == m_graphicsQueue) return;

    VkTimelineSemaphoreSubmitInfo timelineInfo = {};
    timelineInfo.sType = VK_STRUCTURE_TYPE_TIMELINE_SEMAPHORE_SUBMIT_INFO;
    timelineInfo.waitSemaphoreValueCount = 1;
    timelineInfo.pWaitSemaphoreValues = &value;

    VkPipelineStageFlags waitStage = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;

    VkSubmitInfo submitInfo = {};
    submitInfo.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    submitInfo.pNext = &timelineInfo;
    submitInfo.waitSemaphoreCount = 1;
    submitInfo.pWaitSemaphores = &m_graphicsTimelineSemaphore;
    submitInfo.pWaitDstStageMask = &waitStage;

    VkResult result = vkQueueSubmit(targetQueue, 1, &submitInfo, VK_NULL_HANDLE);
    if (result != VK_SUCCESS) {
        UZ_LOG(RHI, Error, "ComputeWaitForGraphics failed: vkQueueSubmit result={}", static_cast<int>(result));
    }
}

} // namespace uz
