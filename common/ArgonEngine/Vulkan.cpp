#include "Vulkan.h"
#include <cctype>
#include <cstdint>
#include <deque>
#include <memory>
#include <ranges>
#include <algorithm>
#include <shaderc/env.h>
#include <shaderc/shaderc.h>
#include <spirv-tools/libspirv.h>
#include <sstream>
#include <vector>
#include "ArgonEngine/ArgonInit.h"
#include "ArgonEngine/RenderSystemConstants.h"
#include "ArgonEngine/TypeInfo.h"
#include "SPIRV-Reflect/spirv_reflect.h"
#include "plog/Log.h"
#include "plog/Severity.h"
#include "vulkan/vulkan_core.h"
#ifdef USE_VULKAN
#include "VirtualResourceImage.h"

namespace Argon {

  ///////////////////////////////////////
 // INSTANCE ///////////////////////////
///////////////////////////////////////
void Vulkan::Instance::create_instance(const std::vector<const char*>& required_extensions) {
    if(_validation)
        check_validation_support();

    VkApplicationInfo appInfo{.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO,
                              .pApplicationName = "Argon Test",
                              .applicationVersion = VK_MAKE_VERSION(1,0,0),
                              .pEngineName = "Argon Engine",
                              .engineVersion = VK_MAKE_VERSION(1, 0, 0),
                              .apiVersion = VK_API_VERSION_1_3}; // TODO: Dynamic API version

    VkInstanceCreateInfo createInfo{
        .sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO,
        .pApplicationInfo = &appInfo
    };

    std::vector<const char*> extensions = required_extensions;

    #ifdef APPLE
        createInfo.flags = VkInstanceCreateFlagBits::VK_INSTANCE_CREATE_ENUMERATE_PORTABILITY_BIT_KHR;
        extensions.push_back(VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME);
    #endif

    if(_validation) {
        extensions.push_back(VK_EXT_DEBUG_UTILS_EXTENSION_NAME);
    }

    createInfo.enabledExtensionCount = static_cast<uint32_t>(extensions.size());
    createInfo.ppEnabledExtensionNames = extensions.data();

    VkDebugUtilsMessengerCreateInfoEXT debugCreateInfo{};
    if (_validation) {
        createInfo.enabledLayerCount = static_cast<uint32_t>(_validation_layers.size());
        createInfo.ppEnabledLayerNames = _validation_layers.data();

        // Set up debug messenger for instance creation/destruction messages
        populate_debug_messenger_info(debugCreateInfo);
        createInfo.pNext = &debugCreateInfo;
    } else {
        createInfo.enabledLayerCount = 0;
        createInfo.pNext = nullptr;
    }

    VkResult result = vkCreateInstance(&createInfo, nullptr, &_instance);
    if(result != VK_SUCCESS) {
        PLOGF << "Failed to create vulkan instance";
        terminate_engine();
    }
    if(_validation)
        create_debug_messenger(debugCreateInfo);
}

void Vulkan::Instance::check_validation_support() {
    uint32_t layer_count;
    vkEnumerateInstanceLayerProperties(&layer_count, nullptr);
    std::vector<VkLayerProperties> layer_properties(layer_count);
    vkEnumerateInstanceLayerProperties(&layer_count, layer_properties.data());
    auto unsupported_layers = std::ranges::find_if(
        _validation_layers,
        [&layer_properties](auto const &validation_layer) {
            return std::ranges::none_of(
                layer_properties,
                [validation_layer](auto const &layer_property) {
                    return strcmp(layer_property.layerName, validation_layer) == 0;
                }
            );
        }
    );

    if(unsupported_layers != _validation_layers.end()) {
        PLOGF << "Validation layers were requested but not available";
        terminate_engine();
    }
}

void Vulkan::Instance::populate_debug_messenger_info(VkDebugUtilsMessengerCreateInfoEXT& createInfo) {
    createInfo = {
        .sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT,
        .messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_VERBOSE_BIT_EXT |
                           VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT |
                           VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT |
                           VK_DEBUG_UTILS_MESSAGE_SEVERITY_INFO_BIT_EXT,
        .messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT |
                       VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT |
                       VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT,
        .pfnUserCallback = debugCallback,
        .pUserData = nullptr,
    };
}

void Vulkan::Instance::create_debug_messenger(VkDebugUtilsMessengerCreateInfoEXT& createInfo) {
    auto func = (PFN_vkCreateDebugUtilsMessengerEXT)vkGetInstanceProcAddr(
        _instance, "vkCreateDebugUtilsMessengerEXT"
    );

    if(func != nullptr) {
        VkResult result = func(_instance, &createInfo, nullptr, &debug_messenger);
        if(result != VK_SUCCESS) {
            PLOGF << "Failed to set up debug messenger";
            terminate_engine();
        }
    } else {
        PLOGF << "Failed to load vkCreateDebugUtilsMessengerEXT function";
        terminate_engine();
    }
}

VKAPI_ATTR VkBool32 VKAPI_CALL Vulkan::Instance::debugCallback(VkDebugUtilsMessageSeverityFlagBitsEXT severity,
                                                               VkDebugUtilsMessageTypeFlagsEXT type,
                                                               const VkDebugUtilsMessengerCallbackDataEXT* pCallbackData,
                                                               void* pUserData) {
    plog::Severity plogsev;
    switch(severity) {
        case VK_DEBUG_UTILS_MESSAGE_SEVERITY_VERBOSE_BIT_EXT:
            plogsev = plog::verbose;
            break;
        case VK_DEBUG_UTILS_MESSAGE_SEVERITY_INFO_BIT_EXT:
            plogsev = plog::info;
            break;
        case VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT:
            plogsev = plog::warning;
            break;
        case VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT:
            plogsev = plog::error;
            break;
        default:
            plogsev = plog::fatal;
            break;
    }

    std::string sType;
    switch(type) {
        case VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT:
            sType += "VULKAN GENERAL MESSAGE: ";
            break;
        case VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT:
            sType += "VULKAN VALIDATION MESSAGE: ";
            break;
        case VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT:
            sType += "VULKAN PERFORMANCE MESSAGE: ";
            break;
        default:
            sType += "VULKAN MESSAGE: ";
            break;
    }

    PLOG(plogsev) << sType << pCallbackData->pMessage;

    return VK_FALSE;
}

void Vulkan::Instance::clean() {
    if(debug_messenger != VK_NULL_HANDLE) {
        auto func = (PFN_vkDestroyDebugUtilsMessengerEXT)vkGetInstanceProcAddr(
            _instance, "vkDestroyDebugUtilsMessengerEXT"
        );
        if(func!=nullptr) {
            func(_instance, debug_messenger, nullptr);
        }
    }

    if(_instance != VK_NULL_HANDLE) {
        vkDestroyInstance(_instance, nullptr);
        _instance = VK_NULL_HANDLE;
    }
}

  ///////////////////////////////////////
 // DEVICE /////////////////////////////
///////////////////////////////////////
void Vulkan::Device::pick_physical_device(VkInstance instance, VkSurfaceKHR surface) {
    uint32_t device_count = 0;
    vkEnumeratePhysicalDevices(instance, &device_count, nullptr);

    if(device_count == 0) {
        PLOGF << "No available GPU(s) found";
        terminate_engine();
    }

    std::vector<VkPhysicalDevice> devices(device_count);
    vkEnumeratePhysicalDevices(instance, &device_count, devices.data());

    std::multimap<uint32_t, VkPhysicalDevice> candidates;

    for(const auto& device : devices) {
        uint32_t score = score_physical_device(device, surface);
        candidates.insert(std::make_pair(score, device));
    }

    if(candidates.rbegin()->first > 0) {
        _physical_device = candidates.rbegin()->second;
    } else {
        PLOGF << "Failed to find a suitable GPU; No devices met the minimum requirements";
        terminate_engine();
    }
}

void Vulkan::Device::create_logical_device(VkSurfaceKHR surface) {
    _queue_families = find_queue_families(_physical_device, surface);

    std::vector<VkDeviceQueueCreateInfo> queueCreateInfos;
    std::set<uint32_t> unique_queue_families = _queue_families.unique_queue_families();

    float queue_priority = 1.0f; //TODO: determine if this should be settable by the user or developer

    for(uint32_t queue_family : unique_queue_families) {
        VkDeviceQueueCreateInfo queueCreateInfo{
            .sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,
            .queueFamilyIndex = queue_family,
            .queueCount = 1, //TODO: determine if this is the best best value
            .pQueuePriorities = &queue_priority
        };
        queueCreateInfos.push_back(queueCreateInfo);
    }

    VkPhysicalDeviceFeatures device_features{
        //TODO: create a way for devs to set required features for their applications and come up with a sane default
    };

    VkDeviceCreateInfo createInfo{
        .sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,
        .queueCreateInfoCount = static_cast<uint32_t>(queueCreateInfos.size()),
        .pQueueCreateInfos = queueCreateInfos.data(),
        .enabledExtensionCount = static_cast<uint32_t>(_extensions.size()),
        .ppEnabledExtensionNames = _extensions.data(),
        .pEnabledFeatures = &device_features,
    };

    VkResult result = vkCreateDevice(_physical_device, &createInfo, nullptr, &_device);
    if(result != VK_SUCCESS) {
        PLOGF << "Vulkan: Failed to create logical device!";
        terminate_engine();
    }
}

void Vulkan::Device::create_swap_chain(VkSurfaceKHR surface, uint32_t width, uint32_t height) {
    if(!_swapchain_support.queried)
        _swapchain_support = query_swapchain_details(_physical_device, surface);

    if(!_swapchain_support.is_adequate()) {
        PLOGF << "Vulkan: Swapchain support is inadequate for this device";
        terminate_engine();
    }

    VkSurfaceFormatKHR surface_format = choose_surface_format(_swapchain_support.formats);
    VkPresentModeKHR present_mode = choose_present_mode(_swapchain_support.presentModes);
    VkExtent2D extent = choose_swap_extent(_swapchain_support.capabilities, width, height);
    uint32_t image_count = choose_image_count(_swapchain_support.capabilities);

    _image_format = surface_format.format;
    _extent = extent;

    VkSwapchainCreateInfoKHR createInfo{
        .sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR,
        .surface = surface,
        .minImageCount = image_count,
        .imageFormat = _image_format,
        .imageColorSpace = surface_format.colorSpace,
        .imageExtent = extent,
        .imageArrayLayers = 1, //TODO: come up with a sane method of letting a user control this value
                               // as it is required for stereoscopic 3d applications
        .imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT,
    };

    uint32_t queue_array[] = {
        _queue_families.graphics.value(),
        _queue_families.present.value(),
    };

    if(_queue_families.graphics != _queue_families.present) {
        createInfo.imageSharingMode = VK_SHARING_MODE_CONCURRENT;
        createInfo.queueFamilyIndexCount = 2;
        createInfo.pQueueFamilyIndices = queue_array;
    } else {
        createInfo.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
    }

    createInfo.preTransform = _swapchain_support.capabilities.currentTransform; // No transform
    createInfo.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR; // Ignore alpha channel

    createInfo.presentMode = present_mode;
    createInfo.clipped = VK_TRUE;

    createInfo.oldSwapchain = VK_NULL_HANDLE;
    
    {
        VkResult result = vkCreateSwapchainKHR(_device, &createInfo, nullptr, &_swapchain);

        if(result != VK_SUCCESS) {
            PLOGF << "Vulkan: Failed to create swapchain: " << result;
            PLOGD << "Swapchain extent was: " << extent.width << ", " << extent.height;
            PLOGD << "Swapchain image count was: Min: " << 
                      image_count << ", Max: " << _swapchain_support.capabilities.maxImageCount; 
            const auto& caps =
                _swapchain_support.capabilities;

            PLOGD << "supportedCompositeAlpha: 0x"
                  << std::hex << caps.supportedCompositeAlpha;

            PLOGD << "supportedTransforms: 0x"
                  << std::hex << caps.supportedTransforms;

            PLOGD << "currentTransform: 0x"
                  << std::hex << caps.currentTransform;

            terminate_engine();
        }
    }
    uint32_t actual_image_count;
    {
        VkResult result = vkGetSwapchainImagesKHR(_device, _swapchain, &actual_image_count, nullptr);

        if(result != VK_SUCCESS) {
            PLOGF << "Vulkan: Failed to get swapchain image count";
            terminate_engine();
        }
    }
    _images.resize(actual_image_count);
    {
        VkResult result = vkGetSwapchainImagesKHR(_device, _swapchain, &actual_image_count, _images.data());    
    }

    create_image_views();
}

void Vulkan::Device::create_image_views() {
    _image_views.resize(_images.size());

    for(size_t i = 0; i < _images.size(); ++i) {
        VkImageViewCreateInfo createInfo{
            .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
            .image = _images[i],
            .viewType = VK_IMAGE_VIEW_TYPE_2D, //TODO: determine if the needs to be settable by the user
            .format = _image_format,
            .components = {
                .r = VK_COMPONENT_SWIZZLE_IDENTITY,
                .g = VK_COMPONENT_SWIZZLE_IDENTITY,
                .b = VK_COMPONENT_SWIZZLE_IDENTITY,
                .a = VK_COMPONENT_SWIZZLE_IDENTITY,
            },
            .subresourceRange = {
                 .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT, // color data
                 .baseMipLevel = 0,
                 .levelCount = 1,
                 .baseArrayLayer = 0,
                 .layerCount = 1,
            },
        };

        VkResult result = vkCreateImageView(_device, &createInfo, nullptr, &_image_views[i]);

        if(result != VK_SUCCESS) {
            PLOGE << "Vulkan: Failed to create image view " + std::to_string(i);
        }
    }
}

void Vulkan::Device::destroy_image_views() {
    for(auto image_view : _image_views) {
        if(image_view != VK_NULL_HANDLE) {
            vkDestroyImageView(_device, image_view, nullptr);
        }
    }
    _image_views.clear();
}

uint32_t Vulkan::Device::score_physical_device(VkPhysicalDevice device, VkSurfaceKHR surface) {
    Queue_family_indices indices = find_queue_families(device, surface);
    if(!_swapchain_support.queried)
        _swapchain_support = query_swapchain_details(device, surface);

    if(!(indices.is_complete() && check_device_extensions(device) && _swapchain_support.is_adequate())) {
        return 0;
    }


    VkPhysicalDeviceProperties props;
    VkPhysicalDeviceFeatures feats;
    vkGetPhysicalDeviceProperties(device, &props);
    vkGetPhysicalDeviceFeatures(device, &feats);

    uint32_t score = 0;

    if(props.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU) {
        score += 1000;
    } else  if(props.deviceType == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU) {
        score += 500;
    }

    score += props.limits.maxImageDimension2D / 1000;

    if(feats.geometryShader) score += 100;

    if(feats.tessellationShader) score += 50;

    if(feats.samplerAnisotropy) score += 25;

    VkPhysicalDeviceMemoryProperties memprops;
    vkGetPhysicalDeviceMemoryProperties(device, &memprops);

    uint64_t total_memory = 0;
    for(int i = 0; i < memprops.memoryHeapCount; ++i) {
        if(memprops.memoryHeaps[i].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) {
            total_memory += memprops.memoryHeaps[i].size;
        }
    }

    uint32_t memGB = static_cast<uint32_t>(total_memory / (1024*1024*1024));
    score += memGB*10;

    return score;
}

Vulkan::Device::Queue_family_indices Vulkan::Device::find_queue_families(VkPhysicalDevice device, VkSurfaceKHR surface) {
    Queue_family_indices indices;

    uint32_t count;
    vkGetPhysicalDeviceQueueFamilyProperties(device, &count, nullptr);

    std::vector<VkQueueFamilyProperties> queue_families(count);
    vkGetPhysicalDeviceQueueFamilyProperties(device, &count, queue_families.data());

    for(int i = 0; i < queue_families.size(); ++i) {
        const auto family = queue_families[i];

        if(family.queueFlags & VK_QUEUE_GRAPHICS_BIT) indices.graphics = i;
        if(family.queueFlags & VK_QUEUE_COMPUTE_BIT) indices.compute = i;
        if(family.queueFlags & VK_QUEUE_TRANSFER_BIT) indices.transfer = i;

        VkBool32 present_support = false;
        vkGetPhysicalDeviceSurfaceSupportKHR(device, i, surface, &present_support);
        if(present_support) indices.present = i;

        if(indices.is_complete()) break;
    }

    return indices;
}

bool Vulkan::Device::check_device_extensions(VkPhysicalDevice device) {
    uint32_t count;
    vkEnumerateDeviceExtensionProperties(device, nullptr, &count, nullptr);

    std::vector<VkExtensionProperties> available_extensions(count);
    vkEnumerateDeviceExtensionProperties(device, nullptr, &count, available_extensions.data());

    std::set<std::string> required_extensions(_extensions.begin(), _extensions.end());

    for(const auto& extension : available_extensions) {
        required_extensions.erase(extension.extensionName);
    }

    return required_extensions.empty();
}

Vulkan::Device::Swapchain_details Vulkan::Device::query_swapchain_details(VkPhysicalDevice device, VkSurfaceKHR surface) const {
    Swapchain_details details;

    vkGetPhysicalDeviceSurfaceCapabilitiesKHR(device, surface, &details.capabilities);

    uint32_t format_count;
    vkGetPhysicalDeviceSurfaceFormatsKHR(device, surface, &format_count, nullptr);
    if(format_count != 0) {
        details.formats.resize(format_count);
        vkGetPhysicalDeviceSurfaceFormatsKHR(device, surface, &format_count, details.formats.data());
    }

    uint32_t present_mode_count;
    vkGetPhysicalDeviceSurfacePresentModesKHR(device, surface, &present_mode_count, nullptr);

    if(present_mode_count != 0) {
        details.presentModes.resize(present_mode_count);
        vkGetPhysicalDeviceSurfacePresentModesKHR(device, surface, &present_mode_count, details.presentModes.data());
    }

    details.queried = true;

    return details;
}

void Vulkan::Device::retrieve_queue_handles() {
    vkGetDeviceQueue(_device, _queue_families.graphics.value(), 0, &_graphicsQ);
    vkGetDeviceQueue(_device, _queue_families.present.value(), 0, &_presentQ);
    vkGetDeviceQueue(_device, _queue_families.compute.value(), 0, &_computeQ);
    vkGetDeviceQueue(_device, _queue_families.transfer.value(), 0, &_transferQ);
}

VkSurfaceFormatKHR Vulkan::Device::choose_surface_format(const std::vector<VkSurfaceFormatKHR>& available_formats) {
    //TODO: HDR support with sane user-settable flag
    for(const auto& a : available_formats) {
        if(a.format == VK_FORMAT_B8G8R8A8_SRGB &&
           a.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR)
                return a;
    }

    for(const auto& a : available_formats) {
        if(a.format == VK_FORMAT_R8G8B8_SRGB &&
           a.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR)
                return a;
    }

    PLOGW << "Vulkan: surface format unknown: " << available_formats[0].format
          << " with color space: " << available_formats[0].colorSpace;
    return available_formats[0];
}

VkPresentModeKHR Vulkan::Device::choose_present_mode(const std::vector<VkPresentModeKHR>& available_present_modes) {
    //TODO: Allow this to be user-settable

    //Triple buffering
    for(const auto& a : available_present_modes) {
        if(a == VK_PRESENT_MODE_MAILBOX_KHR) return a;
    }

    //Vsync off
    for(const auto& a : available_present_modes) {
        if(a == VK_PRESENT_MODE_IMMEDIATE_KHR) return a;
    }

    // For now we use regular vsync as a fallback as it is guaranteed to be supported.
    return VK_PRESENT_MODE_FIFO_KHR;
}

VkExtent2D Vulkan::Device::choose_swap_extent(const VkSurfaceCapabilitiesKHR& capabilities, uint32_t width, uint32_t height) {
    VkExtent2D actual_extent = {width, height};
    actual_extent.width = std::clamp(actual_extent.width,
                                     capabilities.minImageExtent.width,
                                     capabilities.maxImageExtent.width);
    actual_extent.height = std::clamp(actual_extent.height,
                                      capabilities.minImageExtent.height,
                                      capabilities.maxImageExtent.height);
    return actual_extent;
}

uint32_t Vulkan::Device::choose_image_count(const VkSurfaceCapabilitiesKHR& capabilities) {
    uint32_t image_count = capabilities.minImageCount + 1;
    uint32_t max_count = capabilities.maxImageCount;

    // Make sure image_count doesn't exceed the maximum (0 means no limit)
    if(max_count > 0 && image_count > max_count)
        image_count = max_count;

    return image_count;
}

void Vulkan::Device::clean() {
    clean_swapchain();

    if(_device != VK_NULL_HANDLE) {
        vkDeviceWaitIdle(_device);
        vkDestroyDevice(_device, nullptr);
        _device = nullptr;
        _graphicsQ = _presentQ = _computeQ = _transferQ = nullptr;
    }

    _physical_device = nullptr; //doesn't need to be destroyed
}

void Vulkan::Device::clean_swapchain() {
    if(_device != VK_NULL_HANDLE) {
        destroy_image_views();

        if(_swapchain != VK_NULL_HANDLE) {
            vkDestroySwapchainKHR(_device, _swapchain, nullptr);
            _swapchain = VK_NULL_HANDLE;
        }
    }

    _images.clear();

    _image_format = VK_FORMAT_UNDEFINED;
    _extent = {0,0};
    _swapchain_support.queried = false;
}

  ///////////////////////////////////////
 // PIPELINE ///////////////////////////
///////////////////////////////////////

void Vulkan::Pipeline::create_graphics_pipeline(Required_Pipeline_State state) {
    _current_blend = state._current_blend;
    _current_blend_enabled = state._current_blend_enabled;
    _current_topology = state._current_topology;
    _current_cull_mode = state._current_cull_mode;
    _current_front_face = state._current_front_face;
    _current_min_depth = state._current_min_depth;
    _current_max_depth = state._current_max_depth;
    _current_render_flags = state._current_render_flags;
    _current_clear_value = state._current_clear_value;
    _viewport = state._current_viewport;
    _extent = state._extent;

    _current_shader = state._current_shader;
    _vertex_array = state._vertex_array;

    _current_render_pass = state._current_render_pass;
    _device = state._device;
    _physical_device = state._physical_device;

    create_graphics_pipeline();
}

void Vulkan::Pipeline::create_graphics_pipeline() {
    if(_device == VK_NULL_HANDLE) {
        PLOGF << "Vulkan: Invalid device handle provided to graphics pipeline";
        terminate_engine();
    }
    if(_current_render_pass == VK_NULL_HANDLE) {
        PLOGF << "Vulkan: Invalid render pass handle provided to graphics pipeline";
        terminate_engine();
    }

    std::vector<VkPipelineShaderStageCreateInfo> shader_stages;
    if(_current_shader == nullptr) {
        PLOGF << "Vulkan: Pipeline shaders were null";
        terminate_engine();
    }


    shader_stages.reserve(_current_shader->stages.size());
    for(auto& stage : _current_shader->stages) {
        shader_stages.push_back(
            VkPipelineShaderStageCreateInfo{
                .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
                .stage = stage.stage,
                .module = stage.module,
                .pName = "main", // Should this always be main? Is there a way to determine if it isn't main?
            }
        );
    }

    auto vertex_input_info = create_vertex_input_info();
    auto input_assembly_info = create_input_assembly_info();
    auto viewport_info = create_viewport_info();
    auto rasterization_info = create_rasterization_info();
    auto multisample_info = create_multisample_info();
    auto depth_stencil_info = create_depth_stencil_info();
    auto color_blend_info = create_color_blend_info();
    auto dynamic_state_info = create_dynamic_state_info();

    VkGraphicsPipelineCreateInfo pipeline_createInfo{
        .sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO,
        .stageCount = static_cast<uint32_t>(shader_stages.size()),
        .pStages = shader_stages.data(),
        .pVertexInputState = &vertex_input_info,
        .pInputAssemblyState = &input_assembly_info,
        .pViewportState = &viewport_info,
        .pRasterizationState = &rasterization_info,
        .pMultisampleState = &multisample_info,
        .pDepthStencilState = &depth_stencil_info,
        .pColorBlendState = &color_blend_info,
        .pDynamicState = &dynamic_state_info,
        .layout = _current_shader->pipeline_layout,
        .renderPass = _current_render_pass,
        .subpass = 0,
        .basePipelineHandle = VK_NULL_HANDLE, //TODO: Implement base pipelines if feasible for better performance
        .basePipelineIndex = -1,
    };

    VkResult result = vkCreateGraphicsPipelines(_device,
                                                VK_NULL_HANDLE,
                                                1,
                                                &pipeline_createInfo,
                                                VK_NULL_HANDLE,
                                                &_pipeline);

    if(result != VK_SUCCESS) {
        PLOGF << "Vulkan: Failed to create graphics pipeline";
        terminate_engine();
    }
}

void Vulkan::Pipeline::update_desc_sets(shader_data& shader) {
    PLOGI << "Updating desc sets";

    std::unique_ptr<std::vector<VkDescriptorSet>>& desc_sets = shader.get_desc_sets();

    std::vector<VkWriteDescriptorSet> descriptor_writes;
    descriptor_writes.reserve(desc_sets->size());
    IF_PLOG(plog::debug) {
        if(shader._reflected_sets.size() != desc_sets->size()) {
            PLOGF << "Vulkan: Reflected sets does not match the size of desc sets";
            terminate_engine();
        }
    }

    auto type_translate = [](SpvReflectDescriptorType flag)-> VkDescriptorType {
        switch(flag) {
            case 0: return VK_DESCRIPTOR_TYPE_SAMPLER;
            case 1: return VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
            case 2: return VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
            case 3: return VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
            case 4: return VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER;
            case 5: return VK_DESCRIPTOR_TYPE_STORAGE_TEXEL_BUFFER;
            case 6: return VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC;
            case 7: return VK_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC;
            case 8: return VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC;
            case 9: return VK_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC;
            case 10: return VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT;
            case SPV_REFLECT_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR:
                     return VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR;
            default:
                return VK_DESCRIPTOR_TYPE_MAX_ENUM;
        }
    };

    std::deque<std::vector<VkDescriptorImageInfo>> imageInfos;
    std::deque<VkDescriptorBufferInfo> bufferInfos;

    for(int i = 0; i < shader._reflected_sets.size(); ++i) {
        for(int x = 0; x < shader._reflected_sets[i].size(); ++x) {
            VkDescriptorType type = type_translate(shader._reflected_sets[i][x]->descriptor_type);

            uint32_t desc_count = 0;

            VkWriteDescriptorSet write = {
                .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
                .pNext = nullptr,
                .dstSet = desc_sets->at(i),
                .dstBinding = shader._reflected_sets[i][x]->binding,
                .dstArrayElement = 0,
                .descriptorCount = 0,
                .descriptorType = type,
                .pImageInfo = nullptr,
                .pBufferInfo = nullptr,
                .pTexelBufferView = nullptr,
            };

            switch(type) {
                case VK_DESCRIPTOR_TYPE_SAMPLER:
                case VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER:
                case VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE:
                {
                    uint64_t key = uniform_binding_key(
                            shader._reflected_sets[i][x]->set, 
                            shader._reflected_sets[i][x]->binding
                    );

                    auto tex_it= shader.texture_bindings.find(key);
                    if(tex_it == shader.texture_bindings.end() || tex_it->second.empty()) {
                        PLOGW << "Missing texture binding:" << shader._reflected_sets[i][x]->name;
                    }

                    imageInfos.emplace_back();
                    auto& info = imageInfos.back();

                    bool looped = false;
                    for(auto tex : tex_it->second) {
                        if(type != VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE && tex->_sampler == VK_NULL_HANDLE) {
                            tex->create_sampler(_physical_device);
                        }
                        info.push_back({
                            .sampler = type == VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE ? VK_NULL_HANDLE : tex->_sampler,
                            .imageView = tex->_view,
                            .imageLayout = tex->_layout,
                        });
                        looped = true;
                    }
                    if(!looped) {
                        auto tex = shader.FALLBACK_TEX;
                        if(tex == nullptr) {
                            PLOGE << "Vulkan: Fallback texture was null";
                        } else {
                            if(type != VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE && tex->_sampler == VK_NULL_HANDLE) {
                                tex->create_sampler(_physical_device);
                            }
                            info.push_back({
                                .sampler = type == VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE ? VK_NULL_HANDLE : tex->_sampler,
                                .imageView = tex->_view,
                                .imageLayout = tex->_layout,
                            });
                        }
                    }
                    if(shader._reflected_sets[i][x]->count != info.size()) {
                        PLOGW << "Vulkan: Supplied texture count does not match descriptor count" <<
                                 " Textures Supplied: " << info.size() <<
                                 " Descriptor count: " << shader._reflected_sets[i][x]->count;
                    }

                    write.pImageInfo = info.data();

                    desc_count = std::min(static_cast<uint32_t>(info.size()), shader._reflected_sets[i][x]->count);
                    break;
                }
                case VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER:
                case VK_DESCRIPTOR_TYPE_STORAGE_TEXEL_BUFFER:
                    // TODO: make texel buffer view
                    break;
                case VK_DESCRIPTOR_TYPE_STORAGE_BUFFER:
                case VK_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC:
                    bufferInfos.push_back({
                        .buffer = shader.storage_buffer._buffer,
                        .offset = shader._reflected_sets[i][x]->block.offset,
                        .range = shader._reflected_sets[i][x]->block.size,
                    });
                    desc_count = 1;

                    write.pBufferInfo = &bufferInfos.back();
                    break;
                case VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER:
                case VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC:
                    bufferInfos.push_back({
                        .buffer = shader.uniform_buffer._buffer,
                        .offset = shader._reflected_sets[i][x]->block.offset,
                        .range = shader._reflected_sets[i][x]->block.size,
                    }); 
                    desc_count = 1;

                    write.pBufferInfo = &bufferInfos.back();
                    break;
                default: break; // Do nothing
            };
            write.descriptorCount = desc_count;
            descriptor_writes.push_back(write);
        }
    }

    vkUpdateDescriptorSets(_device, descriptor_writes.size(), descriptor_writes.data(), 0, nullptr);
    PLOGI << "Updated desc sets";
}

VkPipelineVertexInputStateCreateInfo Vulkan::Pipeline::create_vertex_input_info() {
    _binding_desc = {
        .binding = 0,
        .stride = static_cast<uint32_t>(_vertex_array->stride),
        .inputRate = VK_VERTEX_INPUT_RATE_VERTEX,
    };

    _attribs.clear();
    _attribs.reserve(_vertex_array->attributes.size());

    auto attrib_location = [&](const VertexAttribPair& pair) -> uint32_t {
        auto it = _current_shader->attribs.find(pair.attribute);

        if (it == _current_shader->attribs.end()) {
            PLOGD << "Vulkan: Attribute location unknown";
            return UINT32_MAX;
        }

        return it->second;
    };

    auto render_format = [](int type, int components)->VkFormat {
        switch(type) {
            case kRenderTypeFloat:
                switch(components) {
                    case 1: return VK_FORMAT_R32_SFLOAT;
                    case 2: return VK_FORMAT_R32G32_SFLOAT;
                    case 3: return VK_FORMAT_R32G32B32_SFLOAT;
                    case 4: return VK_FORMAT_R32G32B32A32_SFLOAT;
                }
            break;
            case kRenderTypeByte:
                switch (components) {
                    case 1: return VK_FORMAT_R8_SSCALED;
                    case 2: return VK_FORMAT_R8G8_SSCALED;
                    case 3: return VK_FORMAT_R8G8B8_SSCALED;
                    case 4: return VK_FORMAT_R8G8B8A8_SSCALED;
                }
            break;
            case kRenderTypeUByte:
                switch (components) {
                    case 1: return VK_FORMAT_R8_USCALED;
                    case 2: return VK_FORMAT_R8G8_USCALED;
                    case 3: return VK_FORMAT_R8G8B8_USCALED;
                    case 4: return VK_FORMAT_R8G8B8A8_USCALED;
                }
            break;
            case kRenderTypeShort:
                switch (components) {
                    case 1: return VK_FORMAT_R16_SSCALED;
                    case 2: return VK_FORMAT_R16G16_SSCALED;
                    case 3: return VK_FORMAT_R16G16B16_SSCALED;
                    case 4: return VK_FORMAT_R16G16B16A16_SSCALED;
                }
            break;
        }
        PLOGE << "Vulkan: Unsupported vertex attribute format";
        return VK_FORMAT_UNDEFINED;
    };

    for(const auto& a : _vertex_array->attributes) {
        uint32_t location = attrib_location(a);
        if(location==UINT32_MAX)continue;
        VkVertexInputAttributeDescription attrib{
            .location = location,
            .binding = 0,
            .format = render_format(a.type, a.components),
            .offset = static_cast<uint32_t>(a.offset),
        };
        _attribs.push_back(attrib);
    }

    VkPipelineVertexInputStateCreateInfo vertex_input_info{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO,
        .vertexBindingDescriptionCount = 1,
        .pVertexBindingDescriptions = &_binding_desc,
        .vertexAttributeDescriptionCount = static_cast<uint32_t>(_attribs.size()),
        .pVertexAttributeDescriptions = _attribs.data(),
    };

    return vertex_input_info;
}

VkPipelineInputAssemblyStateCreateInfo Vulkan::Pipeline::create_input_assembly_info() {
    VkPipelineInputAssemblyStateCreateInfo input_assembly_info{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO,
        .topology = _current_topology,
        .primitiveRestartEnable = VK_FALSE,
    };

    return input_assembly_info;
}

VkPipelineViewportStateCreateInfo Vulkan::Pipeline::create_viewport_info() {
    _scissor.offset = {0,0};
    _scissor.extent = _extent;

    VkPipelineViewportStateCreateInfo viewport_info {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO,
        .viewportCount = 1,
        .pViewports = &_viewport,
        .scissorCount = 1,
        .pScissors = &_scissor,
    };

    return viewport_info;
}

VkPipelineRasterizationStateCreateInfo Vulkan::Pipeline::create_rasterization_info() {
    VkPipelineRasterizationStateCreateInfo rasterization_info {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO,
        .depthClampEnable = VK_FALSE,
        .rasterizerDiscardEnable = VK_FALSE,
        .polygonMode = VK_POLYGON_MODE_FILL,
        .cullMode = VK_CULL_MODE_NONE, //_current_cull_mode,
        .frontFace = _current_front_face,
        .depthBiasEnable = VK_FALSE, //TODO: detemine if we need depth bias
        .depthBiasConstantFactor = 0.0f,
        .depthBiasClamp = 0.0f,
        .depthBiasSlopeFactor = 0.0f,
        .lineWidth = 1.0f,
    };

    return rasterization_info;
}

VkPipelineMultisampleStateCreateInfo Vulkan::Pipeline::create_multisample_info() {
    VkPipelineMultisampleStateCreateInfo multisample_info{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO,
        //TODO: make this user-settable
        .rasterizationSamples = VK_SAMPLE_COUNT_1_BIT,
        .sampleShadingEnable = VK_FALSE,
        .minSampleShading = 1.0f,
        .pSampleMask = VK_NULL_HANDLE,
        .alphaToCoverageEnable = VK_FALSE,
        .alphaToOneEnable = VK_FALSE,
    };
    return multisample_info;
}

VkBlendFactor Vulkan::Pipeline::blend_converter(unsigned int b) {
    switch (b & kSrcColorMask) {
        case kZero       & kSrcColorMask: return VK_BLEND_FACTOR_ZERO;
        case kOne        & kSrcColorMask: return VK_BLEND_FACTOR_ONE;

        case kDstColor   & kSrcColorMask: return VK_BLEND_FACTOR_DST_COLOR;
        case kDstAlpha   & kSrcColorMask: return VK_BLEND_FACTOR_DST_ALPHA;
        case kOneMinusDstColor & kSrcColorMask:
            return VK_BLEND_FACTOR_ONE_MINUS_DST_COLOR;
        case kOneMinusDstAlpha & kSrcColorMask:
            return VK_BLEND_FACTOR_ONE_MINUS_DST_ALPHA;

        case kSrcColor   & kSrcColorMask: return VK_BLEND_FACTOR_SRC_COLOR;
        case kSrcAlpha   & kSrcColorMask: return VK_BLEND_FACTOR_SRC_ALPHA;
        case kOneMinusSrcColor & kSrcColorMask:
            return VK_BLEND_FACTOR_ONE_MINUS_SRC_COLOR;
        case kOneMinusSrcAlpha & kSrcColorMask:
            return VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;

        case kConstantColor & kSrcColorMask:
            return VK_BLEND_FACTOR_CONSTANT_COLOR;
        case kOneMinusConstantColor & kSrcColorMask:
            return VK_BLEND_FACTOR_ONE_MINUS_CONSTANT_COLOR;
        case kConstantAlpha & kSrcColorMask:
            return VK_BLEND_FACTOR_CONSTANT_ALPHA;
        case kOneMinusConstantAlpha & kSrcColorMask:
            return VK_BLEND_FACTOR_ONE_MINUS_CONSTANT_ALPHA;

        case kSrcAlphaSaturate & kSrcColorMask:
            return VK_BLEND_FACTOR_SRC_ALPHA_SATURATE;

        default:
            return VK_BLEND_FACTOR_ZERO;
    }
}

VkPipelineColorBlendStateCreateInfo Vulkan::Pipeline::create_color_blend_info() {
    _color_blend_attachment = {
        .blendEnable = false,//_current_blend_enabled,
        .srcColorBlendFactor = blend_converter(_current_blend>>kSrcColorOffset),
        .dstColorBlendFactor = blend_converter(_current_blend>>kDstColorOffset),
        .colorBlendOp = VK_BLEND_OP_ADD,
        .srcAlphaBlendFactor = blend_converter(_current_blend>>kSrcAlphaOffset),
        .dstAlphaBlendFactor = blend_converter(_current_blend>>kDstAlphaOffset),
        .alphaBlendOp = VK_BLEND_OP_ADD,
        .colorWriteMask = (_current_render_flags&kRenderRedMask ? VK_COLOR_COMPONENT_R_BIT : 0u) |
                          (_current_render_flags&kRenderGreenMask ? VK_COLOR_COMPONENT_G_BIT : 0u) |
                          (_current_render_flags&kRenderBlueMask ? VK_COLOR_COMPONENT_B_BIT : 0u) |
                          (_current_render_flags&kRenderAlphaMask ? VK_COLOR_COMPONENT_A_BIT : 0u),
    };

    VkPipelineColorBlendStateCreateInfo color_blend_info{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO,
        .logicOpEnable = VK_FALSE, //TODO: determine if this should be enabled
        .logicOp = VK_LOGIC_OP_COPY,
        .attachmentCount = 1,
        .pAttachments = &_color_blend_attachment,
        .blendConstants = {0.0f, 0.0f, 0.0f, 0.0f},
    };
    return color_blend_info;
}

VkPipelineDepthStencilStateCreateInfo Vulkan::Pipeline::create_depth_stencil_info() {
    VkPipelineDepthStencilStateCreateInfo depth_stencil_info{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO,
        .depthTestEnable = VK_FALSE,
        .depthWriteEnable = VK_FALSE, //needed for depthTest
        .depthCompareOp = VK_COMPARE_OP_LESS,
        .depthBoundsTestEnable = VK_FALSE,
        .stencilTestEnable = VK_FALSE, //TODO: determine if this should be implemented
        .front = {}, //TODO: make this user-settable
        .back = {}, //TODO: make this user-settable
        .minDepthBounds = 0.0f,
        .maxDepthBounds = 1.0f,
    };

    return depth_stencil_info;
}

VkPipelineDynamicStateCreateInfo Vulkan::Pipeline::create_dynamic_state_info() {
    _dynamic_states = {
        VK_DYNAMIC_STATE_PRIMITIVE_TOPOLOGY,
    };

    VkPipelineDynamicStateCreateInfo dynamicInfo{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO,
        .dynamicStateCount = static_cast<uint32_t>(_dynamic_states.size()),
        .pDynamicStates = _dynamic_states.data()
    };

    return dynamicInfo;
}

void Vulkan::Pipeline::clean() {
    if(_device != VK_NULL_HANDLE) {
        if(_pipeline != VK_NULL_HANDLE) {
            vkDestroyPipeline(_device, _pipeline, nullptr);
            _pipeline = VK_NULL_HANDLE;
        }

        _binding_desc = {};
        _attribs.clear();
    }
}

  ///////////////////////////////////////
 // COMMAND POOL ///////////////////////
///////////////////////////////////////
void Vulkan::CommandPool::create_command_pool(VkDevice device, uint32_t queue_family_index,
                                              bool allow_reset, bool transient) {
    _device = device;
    _queue_family_index = queue_family_index;
    _allow_reset = allow_reset;
    _transient = transient;

    VkCommandPoolCreateFlags flags = 0;

    if(allow_reset)
        flags |= VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;

    if(transient)
        flags |= VK_COMMAND_POOL_CREATE_TRANSIENT_BIT;

    VkCommandPoolCreateInfo poolInfo{
        .sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
        .flags = flags,
        .queueFamilyIndex = _queue_family_index,
    };

    VkResult result = vkCreateCommandPool(device, &poolInfo, nullptr, &_command_pool);

    if(result != VK_SUCCESS) {
        PLOGF << "Vulkan: Failed to create command pool";
        terminate_engine();
    }
}

std::vector<VkCommandBuffer> Vulkan::CommandPool::allocate_buffers(uint32_t count, VkCommandBufferLevel level) {
    if(_command_pool == VK_NULL_HANDLE) {
        PLOGF << "Vulkan: Cannot allocate buffers: command pool is null";
        terminate_engine();
    }

    VkCommandBufferAllocateInfo allocInfo{
        .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
        .commandPool = _command_pool,
        .level = level,
        .commandBufferCount = count,
    };

    std::vector<VkCommandBuffer> command_buffers(count);
    VkResult result = vkAllocateCommandBuffers(_device, &allocInfo, command_buffers.data());

    if(result != VK_SUCCESS) {
        PLOGF << "Vulkan: Failed to allocate command buffers";
        terminate_engine();
    }

    _allocated_buffers.insert(_allocated_buffers.end(), command_buffers.begin(), command_buffers.end());

    return command_buffers;
}

VkCommandBuffer Vulkan::CommandPool::allocate_buffer(VkCommandBufferLevel level) {
    auto buffers = allocate_buffers(1, level);
    return buffers[0];
}

void Vulkan::CommandPool::free_buffers(const std::vector<VkCommandBuffer>& buffers) {
    if(_command_pool == VK_NULL_HANDLE || buffers.empty()) return;

    vkFreeCommandBuffers(_device, _command_pool, static_cast<uint32_t>(buffers.size()), buffers.data());

    for(const auto& buffer : buffers) {
        auto it = std::find(_allocated_buffers.begin(), _allocated_buffers.end(), buffer);
        if(it!=_allocated_buffers.end())
            _allocated_buffers.erase(it);
    }
}

void Vulkan::CommandPool::free_buffer(VkCommandBuffer buffer) {
    free_buffers({buffer});
}

void Vulkan::CommandPool::reset(bool release_resources) {
    if(_command_pool == VK_NULL_HANDLE) return;

    VkCommandPoolResetFlags flags = 0;
    if(release_resources)
        flags |= VK_COMMAND_POOL_RESET_RELEASE_RESOURCES_BIT;

    VkResult result = vkResetCommandPool(_device, _command_pool, flags);

    if(result != VK_SUCCESS) {
        PLOGF << "Vulkan: Failed to reset command pool";
        terminate_engine();
    }
}

void Vulkan::CommandPool::begin_buffer(VkCommandBuffer buffer, VkCommandBufferUsageFlags usage,
                                       const VkCommandBufferInheritanceInfo* inheritance_info) {
    VkCommandBufferBeginInfo beginInfo{
        .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
        .flags = usage,
        .pInheritanceInfo = inheritance_info, // Only used for secondary command buffers
    };
    
    VkResult result = vkBeginCommandBuffer(buffer, & beginInfo);

    if(result != VK_SUCCESS) {
        PLOGF << "Vulkan: Failed to begin recording command buffer";
        terminate_engine();
    }
}

void Vulkan::CommandPool::end_buffer(VkCommandBuffer buffer) {
    VkResult result = vkEndCommandBuffer(buffer);

    if(result != VK_SUCCESS) {
        PLOGF << "Vulkan: Failed to end recording command buffer";
        terminate_engine();
    }
}

VkCommandBuffer Vulkan::CommandPool::begin_single_time_commands() {
    VkCommandBuffer buffer = allocate_buffer(VK_COMMAND_BUFFER_LEVEL_PRIMARY);
    begin_buffer(buffer, VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT);
    return buffer;
}

void Vulkan::CommandPool::end_single_time_commands(VkCommandBuffer buffer, VkQueue queue) {
    end_buffer(buffer);

    VkCommandBufferSubmitInfo buffer_submitInfo{
        .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO,
        .commandBuffer = buffer,
    };

    VkSubmitInfo2 submitInfo{
        .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2,
        .commandBufferInfoCount = 1,
        .pCommandBufferInfos = & buffer_submitInfo,
    };

    {
        VkResult result = vkQueueSubmit2(queue, 1, &submitInfo, VK_NULL_HANDLE);
        
        if(result != VK_SUCCESS) {
            PLOGF << "Vulkan: Failed to submit single-time command buffer";
            terminate_engine();
        }
    }
    {
        VkResult result = vkQueueWaitIdle(queue);

        if(result != VK_SUCCESS) {
            PLOGF << "Vulkan: Failed to wait for queue idle after single-time command";
            terminate_engine();
        }
    }

    free_buffer(buffer);
}
void Vulkan::CommandPool::begin_render_pass(VkCommandBuffer buffer, VkRenderPass render_pass,
                                            VkFramebuffer framebuffer, VkRect2D render_area,
                                            const std::vector<VkClearValue>& clear_values) {
    VkRenderPassBeginInfo render_passInfo{
        .sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO,
        .renderPass = render_pass,
        .framebuffer = framebuffer,
        .renderArea = render_area,
        .clearValueCount = static_cast<uint32_t>(clear_values.size()),
        .pClearValues = clear_values.data(),
    };

    VkSubpassContents subpassContents{
        VK_SUBPASS_CONTENTS_INLINE
    };

    vkCmdBeginRenderPass(buffer, &render_passInfo, subpassContents);

    render_pass_active = true;
}

void Vulkan::CommandPool::end_render_pass(VkCommandBuffer buffer) {
    vkCmdEndRenderPass(buffer);
    render_pass_active = false;
}

void Vulkan::CommandPool::bind_pipeline(VkCommandBuffer buffer, VkPipeline pipeline, VkPipelineBindPoint bind_point) {
    vkCmdBindPipeline(buffer, bind_point, pipeline);
}

void Vulkan::CommandPool::bind_vertex_buffers(VkCommandBuffer buffer, uint32_t first_binding,
                                              const std::vector<VkBuffer>& buffers,
                                              const std::vector<VkDeviceSize>& offsets) {
    if(buffers.size() != offsets.size()) {
        PLOGF << "Vulkan: Failed to bind vertex buffers: number of buffers must match number of offsets";
        terminate_engine();
    }

    vkCmdBindVertexBuffers(buffer, first_binding, static_cast<uint32_t>(buffers.size()), buffers.data(), offsets.data());
}

void Vulkan::CommandPool::bind_index_buffer(VkCommandBuffer buffer, VkBuffer index_buffer,
                                            VkDeviceSize offset, VkIndexType index_type) {
    vkCmdBindIndexBuffer(buffer, index_buffer, offset, index_type);
}

void Vulkan::CommandPool::bind_desc_sets(VkCommandBuffer buffer, VkPipelineLayout pipeline_layout,
                                         uint32_t first_set, const std::vector<VkDescriptorSet>& desc_sets,
                                         const std::vector<uint32_t>& dynamic_offsets) {
    vkCmdBindDescriptorSets(buffer, VK_PIPELINE_BIND_POINT_GRAPHICS,
                            pipeline_layout, first_set,
                            static_cast<uint32_t>(desc_sets.size()),
                            desc_sets.data(),
                            static_cast<uint32_t>(dynamic_offsets.size()),
                            dynamic_offsets.data());
}

void Vulkan::CommandPool::draw(VkCommandBuffer buffer, uint32_t vertex_count, uint32_t instance_count,
                               uint32_t first_vertex, uint32_t first_instance) {
    vkCmdDraw(buffer, vertex_count, instance_count, first_vertex, first_instance);
}

void Vulkan::CommandPool::draw_indexed(VkCommandBuffer buffer, uint32_t index_count, uint32_t instance_count,
                                       uint32_t first_index, int32_t vertex_offset, uint32_t first_instance) {
    vkCmdDrawIndexed(buffer, index_count, instance_count, first_index, vertex_offset, first_instance);
}

void Vulkan::CommandPool::set_viewport(VkCommandBuffer buffer, float x, float y, float width, float height,
                                       float min_depth, float max_depth) {
    VkViewport viewport{
        .x = x,
        .y = y,
        .width = width,
        .height = height,
        .minDepth = min_depth,
        .maxDepth = max_depth,
    };
    
    vkCmdSetViewport(buffer, 0, 1, &viewport);
}

void Vulkan::CommandPool::set_scissor(VkCommandBuffer buffer, int32_t x, int32_t y, uint32_t width, uint32_t height) {
    VkRect2D scissor{
        .offset = {x, y},
        .extent = {width, height},
    };

    vkCmdSetScissor(buffer, 0, 1, &scissor);
}

void Vulkan::CommandPool::copy_buffer(VkCommandBuffer buffer, VkBuffer src_buffer, VkBuffer dst_buffer,
                                      VkDeviceSize size, VkDeviceSize src_offset, VkDeviceSize dst_offset) {
    VkBufferCopy2 copy {
        .sType = VK_STRUCTURE_TYPE_BUFFER_COPY_2,
        .pNext = nullptr,
        .srcOffset = src_offset,
        .dstOffset = dst_offset,
        .size = size,
    };

    VkCopyBufferInfo2 copyInfo {
        .sType = VK_STRUCTURE_TYPE_COPY_BUFFER_INFO_2,
        .pNext = nullptr,
        .srcBuffer = src_buffer,
        .dstBuffer = dst_buffer,
        .regionCount = 1,
        .pRegions = &copy,
    };

    vkCmdCopyBuffer2(buffer, &copyInfo);
}
void Vulkan::CommandPool::pipeline_barrier(VkCommandBuffer buffer,
                                           const std::vector<VkMemoryBarrier>& memory_barriers,
                                           const std::vector<VkBufferMemoryBarrier>& buffer_barriers,
                                           const std::vector<VkImageMemoryBarrier>& image_barriers, 
                                           VkPipelineStageFlags srcStageMask,
                                           VkPipelineStageFlags dstStageMask,
                                           VkDependencyFlags dep_flags) {
    vkCmdPipelineBarrier(buffer, srcStageMask, dstStageMask, dep_flags,
                         static_cast<uint32_t>(memory_barriers.size()),
                         memory_barriers.data(),
                         static_cast<uint32_t>(buffer_barriers.size()),
                         buffer_barriers.data(),
                         static_cast<uint32_t>(image_barriers.size()),
                         image_barriers.data());
}

void Vulkan::CommandPool::push_constants(VkCommandBuffer buffer, VkPipelineLayout pipeline_layout,
                                         VkShaderStageFlags stage_flags, uint32_t offset, 
                                         uint32_t size, const void* data) {
    vkCmdPushConstants(buffer, pipeline_layout, stage_flags, offset, size, data);
}

void Vulkan::CommandPool::record_frame_commands(VkCommandBuffer buffer, VkRenderPass render_pass, 
                                                VkFramebuffer framebuffer, VkPipeline pipeline,
                                                VkPipelineLayout pipeline_layout, VkRect2D render_area,
                                                const std::vector<VkClearValue>& clear_values,
                                                const std::vector<VkBuffer>& vertex_buffers,
                                                const std::vector<VkDeviceSize>& vertex_offsets,
                                                VkBuffer index_buffer, VkDeviceSize index_offsets,
                                                const std::vector<VkDescriptorSet>& desc_sets,
                                                uint32_t vertex_count, uint32_t index_count,
                                                uint32_t instance_count) {
    begin_render_pass(buffer, render_pass, framebuffer, render_area, clear_values);

    bind_pipeline(buffer, pipeline, VK_PIPELINE_BIND_POINT_GRAPHICS);

    set_viewport(buffer,
                static_cast<float>(render_area.offset.x),
                static_cast<float>(render_area.offset.y),
                static_cast<float>(render_area.extent.width),
                static_cast<float>(render_area.extent.height));

    set_scissor(buffer, render_area.offset.x, render_area.offset.y,
                render_area.extent.width, render_area.extent.height);

    if(!vertex_buffers.empty())
        bind_vertex_buffers(buffer, 0, vertex_buffers, vertex_offsets);

    if(index_buffer != VK_NULL_HANDLE)
        bind_index_buffer(buffer, index_buffer);

    if(!desc_sets.empty())
        bind_desc_sets(buffer, pipeline_layout, 0, desc_sets);

    if(index_buffer != VK_NULL_HANDLE && index_count > 0)
        draw_indexed(buffer, index_count, instance_count);
    else if(vertex_count > 0)
        draw(buffer, vertex_count, instance_count);

    end_render_pass(buffer);
}

void Vulkan::CommandPool::set_primitive_topology(VkCommandBuffer buffer, VkPrimitiveTopology topology) {
    vkCmdSetPrimitiveTopology(buffer, topology);
}

void Vulkan::CommandPool::clean() {
    if(_device != VK_NULL_HANDLE) {
        if(!_allocated_buffers.empty()) {
            vkFreeCommandBuffers(_device, _command_pool,
                                 static_cast<uint32_t>(_allocated_buffers.size()),
                                 _allocated_buffers.data());

            _allocated_buffers.clear();
        }

        if(_command_pool != VK_NULL_HANDLE) {
            vkDestroyCommandPool(_device, _command_pool, nullptr);
            _command_pool = VK_NULL_HANDLE;
        }

        _device = VK_NULL_HANDLE;
    }
}

  ///////////////////////////////////////
 // MEMORY BUFFERS /////////////////////
///////////////////////////////////////
void Vulkan::Buffer::create_buffer(VkDevice device, VkPhysicalDevice physical_device, VkDeviceSize size,
                                   VkBufferUsageFlags usage, VkMemoryPropertyFlags memory_properties) {
    if(_buffer!=VK_NULL_HANDLE) {
        vkDestroyBuffer(_device, _buffer, nullptr);
        vkFreeMemory(_device, _memory, nullptr);
    }
    _device = device;
    _physical_device = physical_device;
    _size = size;
    _usage = usage;
    _memory_properties = memory_properties;

    VkBufferCreateInfo bufferInfo{
        .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
        .size = size,
        .usage = usage,
        .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
    };

    {
        VkResult result = vkCreateBuffer(device, &bufferInfo, nullptr, &_buffer);

        if(result != VK_SUCCESS) {
            PLOGF << "Vulkan: Failed to create buffer";
            terminate_engine();
        }
    }

    VkMemoryRequirements mem_reqs;
    vkGetBufferMemoryRequirements(device, _buffer, &mem_reqs);

    uint32_t mem_index = find_mem_type(physical_device, mem_reqs.memoryTypeBits, memory_properties);

    VkPhysicalDeviceMemoryProperties physical_mem_props;
    vkGetPhysicalDeviceMemoryProperties(physical_device, &physical_mem_props);
    _is_coherent = (physical_mem_props.memoryTypes[mem_index].propertyFlags & VK_MEMORY_PROPERTY_HOST_COHERENT_BIT) != 0;

    VkMemoryAllocateInfo allocInfo{
        .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
        .allocationSize = mem_reqs.size,
        .memoryTypeIndex = mem_index,
    };
    {
        VkResult result = vkAllocateMemory(device, &allocInfo, nullptr, &_memory);

        if(result != VK_SUCCESS) {
            PLOGF << "Vulkan: Failed to allocate buffer memory";
            terminate_engine();
        }
    }

    VkBindBufferMemoryInfo bind_bufferInfo{
        .sType = VK_STRUCTURE_TYPE_BIND_BUFFER_MEMORY_INFO,
        .buffer = _buffer,
        .memory = _memory,
        .memoryOffset = 0,
    };
    {
        VkResult result = vkBindBufferMemory2(device, 1, &bind_bufferInfo);

        if(result != VK_SUCCESS) {
            PLOGF << "Vulkan: Failed to bind buffer memory";
            terminate_engine();
        }
    }
}

void Vulkan::Buffer::create_buffer_with_data(VkDevice device, VkPhysicalDevice physical_device,
                                             const void * data, VkDeviceSize size, VkBufferUsageFlags usage,
                                             VkMemoryPropertyFlags memory_properties) {
    create_buffer(device, physical_device, size, usage, memory_properties);

    if(data != nullptr && size > 0) {
        if(memory_properties & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT) {
            upload_data(data, size);
        } else {
            PLOGF << "Vulkan: cannot upload directly to buffer without host visible memory";
            terminate_engine();
        }
    }
}

void* Vulkan::Buffer::map(VkDeviceSize offset, VkDeviceSize size) {
    if(_mapped_memory != nullptr) {
        return _mapped_memory;
    }

    if(!(_memory_properties & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT)) {
        PLOGF << "Vulkan: Buffer cannot map non-host-visible memory";
        terminate_engine();
    }

    VkResult result = vkMapMemory(_device, _memory, offset, size,
                                  0, &_mapped_memory);

    if(result != VK_SUCCESS) {
        PLOGF << "Vulkan: Failed to map buffer memory";
        terminate_engine();
    }

    return _mapped_memory;
}
    
void Vulkan::Buffer::unmap() {
    if(_mapped_memory != nullptr) {
        vkUnmapMemory(_device, _memory);
        _mapped_memory = nullptr;
    }
}

void Vulkan::Buffer::upload_data(const void* data, VkDeviceSize size, VkDeviceSize offset) {
    if(data == nullptr || size == 0) {
        return;
    }

    void* mapped_data = map(offset, size);
    std::memcpy(mapped_data, data, static_cast<size_t>(size));

    if(!_is_coherent) {
        flush(offset, size);
    }

    unmap();
}

void Vulkan::Buffer::copy_to(VkDevice device, VkCommandPool command_pool, VkQueue graphics_queue,
                             Buffer& dst_buffer, VkDeviceSize size, VkDeviceSize src_offset, 
                             VkDeviceSize dst_offset) {
    VkCommandBuffer buffer = begin_single_time_commands(device, command_pool);

    VkBufferCopy copy{
        .srcOffset = src_offset,
        .dstOffset = dst_offset,
        .size = size,
    };

    vkCmdCopyBuffer(buffer, _buffer, dst_buffer._buffer,
                    1, &copy);
    end_single_time_commands(device, command_pool, buffer, graphics_queue);
}

void Vulkan::Buffer::flush(VkDeviceSize offset, VkDeviceSize size) {
    if(_is_coherent) {
        return;
    }

    VkMappedMemoryRange mapped_range{
        .sType = VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE,
        .memory = _memory,
        .offset = offset,
        .size = size,
    };

    VkResult result = vkFlushMappedMemoryRanges(_device, 1, &mapped_range);

    if(result != VK_SUCCESS) {
        PLOGF << "Vulkan: Failed to flush mapped memory range";
        terminate_engine();
    }
}

void Vulkan::Buffer::invalidate(VkDeviceSize offset, VkDeviceSize size) {
    if(_is_coherent) {
        return;
    }

    VkMappedMemoryRange memory_range{
        .sType = VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE,
        .memory = _memory,
        .offset = offset,
        .size = size,
    };

    VkResult result = vkInvalidateMappedMemoryRanges(_device, 1, &memory_range);
    if(result != VK_SUCCESS) {
        PLOGF << "Vulkan: Failed to invalidate mapped memory range";
        terminate_engine();
    }
}

uint32_t Vulkan::find_mem_type(VkPhysicalDevice physical_device, uint32_t type_filter,
                       VkMemoryPropertyFlags properties) {
    VkPhysicalDeviceMemoryProperties mem_props;
    vkGetPhysicalDeviceMemoryProperties(physical_device, &mem_props);

    for(uint32_t i = 0; i < mem_props.memoryTypeCount; ++i) {
        bool type_supported = (type_filter & (1 << i)) != 0;

        bool has_required_props = (mem_props.memoryTypes[i].propertyFlags & properties) == 
                                   properties;

        if(type_supported && has_required_props) {
            return i;
        }
    }

    PLOGF << "Vulkan: Failed to find suitable memory type for buffer";
    terminate_engine();

    return -1; //For lsp
}

VkCommandBuffer Vulkan::Buffer::begin_single_time_commands(VkDevice device, VkCommandPool command_pool) const {
    VkCommandBufferAllocateInfo allocInfo{
        .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
        .commandPool = command_pool,
        .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY,
        .commandBufferCount = 1,
    };

    VkCommandBuffer buffer;
    {
        VkResult result = vkAllocateCommandBuffers(device, &allocInfo, &buffer);

        if(result != VK_SUCCESS) {
            PLOGF << "Vulkan: Failed to allocate single-time command buffer";
            terminate_engine();
        }
    }
    VkCommandBufferBeginInfo beginInfo{
        .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
        .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT,
    };
    VkResult result = vkBeginCommandBuffer(buffer, &beginInfo);

    if(result != VK_SUCCESS) {
        PLOGF << "Vulkan: Failed to begin recording single-time command buffer";
        terminate_engine();
    }
    return buffer;
}

void Vulkan::Buffer::end_single_time_commands(VkDevice device, VkCommandPool command_pool,
                                              VkCommandBuffer buffer, VkQueue queue) const {
    {
        VkResult result = vkEndCommandBuffer(buffer);

        if(result != VK_SUCCESS) {
            PLOGF << "Vulkan: Failed to end recording single-time command buffer";
            terminate_engine();
        }
    }

    VkSubmitInfo submitInfo{
        .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO,
        .commandBufferCount = 1,
        .pCommandBuffers = &buffer,
    };

    {
        VkResult result = vkQueueSubmit(queue, 1, &submitInfo, VK_NULL_HANDLE);

        if(result != VK_SUCCESS) {
            PLOGF << "Vulkan: Failed to submit single-time command buffer";
            terminate_engine();
        }
    }
    {
        VkResult result = vkQueueWaitIdle(queue);

        if(result != VK_SUCCESS) {
            PLOGF << "Vulkan: Failed to wait for idle queue after single-time command";
            terminate_engine();
        }
    }

    vkFreeCommandBuffers(device, command_pool, 1, &buffer);
}

Vulkan::Buffer Vulkan::Buffer::create_vertex_buffer(VkDevice device, VkPhysicalDevice physical_device,
                                                    VkCommandPool command_pool, VkQueue graphics_queue,
                                                    std::shared_ptr<VertexArray> vertex_array) {
    VkDeviceSize buffer_size = vertex_array->vertex_count()*vertex_array->stride;

    Buffer vertex_buffer;
    if(!vertex_array->updates_frequently) {
        Buffer staging_buffer;
        staging_buffer.create_buffer_with_data(device, physical_device, vertex_array->data_start(),
                                               buffer_size, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, 
                                               VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | 
                                               VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);

        vertex_buffer.create_buffer(device, physical_device, buffer_size,
                                    VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                                    VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);

        staging_buffer.copy_to(device, command_pool, graphics_queue, vertex_buffer, buffer_size);

        staging_buffer.clean();
    } else {
        vertex_buffer.create_buffer_with_data(device, physical_device, vertex_array->data_start(),
                                              buffer_size, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
                                              VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | 
                                              VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    }

    return vertex_buffer;
}

Vulkan::Buffer Vulkan::Buffer::create_index_buffer(VkDevice device, VkPhysicalDevice physical_device,
                                                   VkCommandPool command_pool, VkQueue graphics_queue, 
                                                   std::shared_ptr<VertexArray> vertex_array) {
    VkDeviceSize buffer_size = vertex_array->index_data.size()*sizeof(uint16_t);
    Buffer index_buffer;
    if(!vertex_array->updates_frequently) {
        Buffer staging_buffer;
        staging_buffer.create_buffer_with_data(device, physical_device, &vertex_array->index_data, buffer_size, 
                                               VK_BUFFER_USAGE_TRANSFER_SRC_BIT, 
                                               VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                                               VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);

        index_buffer.create_buffer(device, physical_device, buffer_size, 
                                   VK_BUFFER_USAGE_INDEX_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                                   VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);

        staging_buffer.copy_to(device, command_pool, graphics_queue, index_buffer, buffer_size);
        staging_buffer.clean();
    } else {
        index_buffer.create_buffer_with_data(device, physical_device, vertex_array->index_data.data(),
                                             buffer_size, VK_BUFFER_USAGE_INDEX_BUFFER_BIT,
                                             VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | 
                                             VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    }

    return index_buffer;
}

Vulkan::Buffer Vulkan::Buffer::create_uniform_buffer(VkDevice device, VkPhysicalDevice physical_device, VkDeviceSize size) {
    Buffer uniform_buffer;
    uniform_buffer.create_buffer(device, physical_device, size, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
                                 VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);

    return uniform_buffer;
}

Vulkan::Buffer Vulkan::Buffer::create_staging_buffer(VkDevice device, VkPhysicalDevice physical_device, 
                                                     VkDeviceSize size) {
    Buffer staging_buffer;
    staging_buffer.create_buffer(device, physical_device, size, 
                                 VK_BUFFER_USAGE_TRANSFER_SRC_BIT, 
                                 VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                                 VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);

    return staging_buffer;
}

std::vector<Vulkan::Buffer> Vulkan::Buffer::create_attrib_buffers(VkDevice device, VkPhysicalDevice physical_device,
                                                                  VkCommandPool command_pool, VkQueue graphics_queue,
                                                                  std::shared_ptr<VertexArray> vertex_array) {
    std::vector<Buffer> attrib_buffers;
    attrib_buffers.reserve(vertex_array->attributes.size());

    for(auto attrib : vertex_array->attributes) {
        VkDeviceSize attrib_buffer_size = attrib.stride * vertex_array->data.size();

        auto attrib_data = vertex_array->data_start() + attrib.offset;
        
        Buffer staging_buffer;
        staging_buffer.create_buffer_with_data(device, physical_device, &attrib_data,
                                               attrib_buffer_size, 
                                               VK_BUFFER_USAGE_TRANSFER_SRC_BIT, 
                                               VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                                               VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);

        Buffer vertex_buffer;
        vertex_buffer.create_buffer(device, physical_device, 
                                    attrib_buffer_size,
                                    VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                                    VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);

        staging_buffer.copy_to(device, command_pool, graphics_queue, vertex_buffer, attrib_buffer_size);
        staging_buffer.clean();

        attrib_buffers.push_back(std::move(vertex_buffer));
    }

    return attrib_buffers;
}

void Vulkan::Buffer::update_vertex_buffer(Buffer& buffer, VkDevice device, VkPhysicalDevice physical_device,
                                          VkCommandPool command_pool, VkQueue graphics_queue,
                                          std::shared_ptr<VertexArray> vertex_array, VkDeviceSize offset) {
    VkDeviceSize size = vertex_array->stride * vertex_array->vertex_count();

    if(offset + size > buffer._size) {
        PLOGF << "Vulkan: Vertex buffer update exceeds buffer size";
        terminate_engine();
    }

    if(buffer._memory_properties == VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT) {
        Buffer staging_buffer;
        staging_buffer.create_buffer_with_data(device, physical_device, vertex_array->data_start(), size,
                                               VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                                               VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                                               VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);

        staging_buffer.copy_to(device, command_pool, graphics_queue, buffer, size, 0, offset);
        staging_buffer.clean();
    } else {
        buffer.upload_data(vertex_array->data_start(), size);
    }
}

void Vulkan::Buffer::update_index_buffer(Buffer& buffer, VkDevice device, VkPhysicalDevice physical_device,
                                          VkCommandPool command_pool, VkQueue graphics_queue,
                                          std::shared_ptr<VertexArray> vertex_array, VkDeviceSize offset) {
    VkDeviceSize size = vertex_array->index_data.size()*sizeof(uint16_t);

    if(offset+size>buffer._size) {
        PLOGF << "Vulkan: Index buffer update exceeds buffer size";
        terminate_engine();
    }
    if(buffer._memory_properties == VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT) {
        Buffer staging_buffer;
        staging_buffer.create_buffer_with_data(device, physical_device, vertex_array->index_data.data(), size,
                                               VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                                               VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                                               VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);

        staging_buffer.copy_to(device, command_pool, graphics_queue, buffer, size, 0, offset);
        staging_buffer.clean();
    } else {
        buffer.upload_data(vertex_array->index_data.data(), size);
    }
}

Vulkan::Buffer Vulkan::Buffer::create_dynamic_uniform_buffer(VkDevice device, VkPhysicalDevice physical_device, VkDeviceSize size) {
    VkPhysicalDeviceProperties properties;
    if(physical_device==VK_NULL_HANDLE) {
        PLOGF << "Vulkan: physical device was null";
        terminate_engine();
    }
    vkGetPhysicalDeviceProperties(physical_device, &properties);

    Buffer buffer;

    size_t min_uniform_alignment = properties.limits.minUniformBufferOffsetAlignment;
    buffer._dynamic_alignment = min_uniform_alignment;

    buffer.create_buffer(device, physical_device, size,
                                 VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT | 
                                        VK_BUFFER_USAGE_TRANSFER_SRC_BIT |
                                        VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                                 VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | 
                                 VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);

    return buffer;
}

Vulkan::Buffer Vulkan::Buffer::create_dynamic_storage_buffer(VkDevice device, VkPhysicalDevice physical_device, VkDeviceSize size) {
    VkPhysicalDeviceProperties properties;
    if(physical_device==VK_NULL_HANDLE) {
        PLOGF << "Vulkan: physical device was null";
        terminate_engine();
    }
    vkGetPhysicalDeviceProperties(physical_device, &properties);
    Buffer buffer;
    buffer._dynamic_alignment = properties.limits.minUniformBufferOffsetAlignment;
    buffer.create_buffer(device, physical_device,
                  size, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT |
                               VK_BUFFER_USAGE_TRANSFER_SRC_BIT |
                               VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                  VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                  VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);

    return buffer;
}
void Vulkan::Buffer::update_dynamic_buffer(Buffer& dynamic_buffer, VkDeviceSize block_offset, 
                                           VkDeviceSize uniform_offset, const void* data, 
                                           VkDeviceSize data_size, VkCommandPool command_pool, 
                                           VkQueue graphics_queue, 
                                           Buffer(&createbuffer)(VkDevice device, 
                                                                 VkPhysicalDevice physical_device,
                                                                 VkDeviceSize size)) {

    VkDeviceSize dst_offset = block_offset + uniform_offset;

    if(dst_offset+data_size > dynamic_buffer._size) {
        resize_dynamic_buffer(&dynamic_buffer, dynamic_buffer._size*2, 
                              command_pool, graphics_queue, createbuffer);
    }

    dynamic_buffer.upload_data(data, data_size, dst_offset);
}

void Vulkan::Buffer::resize_dynamic_buffer(Buffer* dynamic_buffer, VkDeviceSize new_size, 
                                           VkCommandPool command_pool, VkQueue graphics_queue,
                                           Buffer(&createbuffer)(VkDevice device, 
                                                                 VkPhysicalDevice physical_device,
                                                                 VkDeviceSize size)) {
    Buffer new_buffer = createbuffer(dynamic_buffer->_device,
                                     dynamic_buffer->_physical_device,
                                     new_size);

    dynamic_buffer->copy_to(dynamic_buffer->_device, command_pool, graphics_queue, new_buffer, dynamic_buffer->_size);

    PLOGF << "RESIZING DYNAMIC BUFFER";
    dynamic_buffer->clean();
    new_buffer._current_uniform_offsets = std::move(dynamic_buffer->_current_uniform_offsets);
    new_buffer._current_uniform_buffer = dynamic_buffer->_current_uniform_buffer;

    *dynamic_buffer = std::move(new_buffer);
}

VkMemoryRequirements Vulkan::Buffer::get_mem_requirements(VkDevice device, VkDeviceSize size, 
                                                           VkBufferUsageFlags usage) {
    VkBufferCreateInfo bufferInfo{
        .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
        .size = size,
        .usage = usage,
        .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
    };

    VkBuffer temp_buffer;

    VkResult result = vkCreateBuffer(device, &bufferInfo, nullptr, &temp_buffer);

    if(result != VK_SUCCESS) {
        PLOGF << "Vulkan: Failed to create temporary buffer for memery requirements query";
        terminate_engine();
    }

    VkMemoryRequirements mem_reqs;
    vkGetBufferMemoryRequirements(device, temp_buffer, &mem_reqs);

    vkDestroyBuffer(device, temp_buffer, nullptr);

    return mem_reqs;
}

void Vulkan::Buffer::clean() {
    if(_device != VK_NULL_HANDLE) {
        unmap();
        
        if(_buffer != VK_NULL_HANDLE) {
            if(_buffer_fence != VK_NULL_HANDLE) {
                vkWaitForFences(_device, 1, &_buffer_fence, VK_TRUE, FENCE_TIMEOUT_10_FPS);
            }
            vkDestroyBuffer(_device, _buffer, nullptr);
            _buffer = VK_NULL_HANDLE;
        }

        if(_memory != VK_NULL_HANDLE) {
            vkFreeMemory(_device, _memory, nullptr);
            _memory = VK_NULL_HANDLE;
        }

        _device = VK_NULL_HANDLE; // the device is managed by the device struct and does not need to be destroyed
        _physical_device = VK_NULL_HANDLE;
    }
}

  ///////////////////////////////////////
 // RENDER PASS ////////////////////////
///////////////////////////////////////
void Vulkan::RenderPass::create_render_pass(VkDevice device, VkFormat color_format, VkFormat depth_format,
                                            VkSampleCountFlagBits msaa_samples) {
    _device = device;

    VkAttachmentDescription color_attachment {
        .flags = 0,
        .format = color_format,
        .samples = msaa_samples,
        .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
        .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
        .stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE,
        .stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE,
        .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
        .finalLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
    };

    VkAttachmentDescription depth_attachment {
        .flags = 0,
        .format = depth_format,
        .samples = msaa_samples,
        .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
        .storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE,
        .stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE,
        .stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE,
        .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
        .finalLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
    };

    VkAttachmentReference color_ref {
        .attachment = 0,
        .layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
    };

    VkAttachmentReference depth_ref {
        .attachment = 1,
        .layout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL,
    };

    std::array<VkAttachmentDescription, 2> attachments = {color_attachment, depth_attachment};

    VkSubpassDescription subpass {
        .flags = 0,
        .pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS,
        .inputAttachmentCount = 0,
        .pInputAttachments = VK_NULL_HANDLE,
        .colorAttachmentCount = 1,
        .pColorAttachments = &color_ref,
        .pResolveAttachments = VK_NULL_HANDLE,
        .pDepthStencilAttachment = &depth_ref,
        .preserveAttachmentCount = 0,
        .pPreserveAttachments = VK_NULL_HANDLE,
    };

    VkSubpassDependency subpass_dep {
        .srcSubpass = VK_SUBPASS_EXTERNAL,
        .dstSubpass = 0,
        .srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | 
                      VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT,
        .dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT |
                        VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT,
        .srcAccessMask = 0,
        .dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT |
                         VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
        .dependencyFlags = VK_DEPENDENCY_BY_REGION_BIT,
    };

    VkRenderPassCreateInfo renderpass_info {
        .sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO,
        .flags = 0,
        .attachmentCount = static_cast<uint32_t>(attachments.size()),
        .pAttachments = attachments.data(),
        .subpassCount = 1,
        .pSubpasses = &subpass,
        .dependencyCount = 1,
        .pDependencies = &subpass_dep, 
    };

    VkResult result = vkCreateRenderPass(device, &renderpass_info, nullptr, &_render_pass);
    if(result != VK_SUCCESS) {
        PLOGF << "Vulkan: Failed to create render pass";
        terminate_engine();
    }
}

void Vulkan::RenderPass::create_framebuffers(const std::vector<VkImageView>& swapchain_image_views,
                                             VkImageView depth_image_view, VkExtent2D extent) {
    _extent = extent;

    framebuffers.resize(swapchain_image_views.size());

    for(size_t i = 0; i < swapchain_image_views.size(); ++i) {
        std::array<VkImageView, 2> attachments = {
            swapchain_image_views[i],
            depth_image_view,
        };

        VkFramebufferCreateInfo framebufferInfo{
            .sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO,
            .renderPass = _render_pass,
            .attachmentCount = static_cast<uint32_t>(attachments.size()),
            .pAttachments = attachments.data(),
            .width = extent.width,
            .height = extent.height,
            .layers = 1,
        };

        VkResult result = vkCreateFramebuffer(_device, &framebufferInfo, nullptr, &framebuffers[i]);
        if(result != VK_SUCCESS) {
            PLOGF << "Vulkan: Failed to create framebuffer " << std::to_string(i);
            terminate_engine();
        }
    }
}

void Vulkan::RenderPass::recreate_framebuffers(const std::vector<VkImageView>& swapchain_image_views,
                                               VkImageView depth_image_view, VkExtent2D extent) {
    vkDeviceWaitIdle(_device);
    destroy_framebuffers();
    create_framebuffers(swapchain_image_views, depth_image_view, extent);
}

void Vulkan::RenderPass::destroy_framebuffers() {
    for(VkFramebuffer framebuffer : framebuffers) {
        if(framebuffer != VK_NULL_HANDLE) {
            vkDestroyFramebuffer(_device, framebuffer, nullptr);
        }
    }
    framebuffers.clear();
}

void Vulkan::RenderPass::clean() {
    if(_device != VK_NULL_HANDLE) {
        destroy_framebuffers();

        if(_render_pass != VK_NULL_HANDLE) {
            vkDestroyRenderPass(_device, _render_pass, nullptr);
            _render_pass = VK_NULL_HANDLE;
        }

        _device = VK_NULL_HANDLE;
    }
}

  ///////////////////////////////////////
 // SYNCRONIZAITON /////////////////////
///////////////////////////////////////
void Vulkan::Synchronization::create_sync(VkDevice device, size_t swapchain_image_count, uint32_t max_frames_in_flight) {
    _device = device;
    _max_frames_in_flight = max_frames_in_flight;

    _frame_sync_objects.resize(max_frames_in_flight);

    for(uint32_t i = 0; i < max_frames_in_flight; ++i) {
        _frame_sync_objects[i].image_available_semaphore = 
            create_semaphore(device);

        _frame_sync_objects[i].in_flight_fence =
            create_fence(device, true);
    }

    render_finished_semaphores.resize(swapchain_image_count);

    for(auto& semaphore : render_finished_semaphores) {
        semaphore = create_semaphore(device);
    }
}

bool Vulkan::Synchronization::wait_for_frame(uint32_t frame_index, uint64_t timeout) {
    if(frame_index >= _frame_sync_objects.size()) {
        PLOGF << "Vulkan: Frame index out of range";
        terminate_engine();
    }

    VkFence fence = _frame_sync_objects[frame_index].in_flight_fence;
    VkResult result = vkWaitForFences(_device, 1, &fence, VK_TRUE, timeout);

    if(result == VK_SUCCESS) {
        return true;
    } else if (result == VK_TIMEOUT) {
        PLOGW << "Vulkan: Timeout waiting for frame " << frame_index;
        return false;
    } else {
        PLOGF << "Vulkan: Failed to wait for frame fence";
        terminate_engine();
        return false;
    }
}

void Vulkan::Synchronization::reset_frame_fence(uint32_t frame_index) {
    if (frame_index >= _frame_sync_objects.size()) {
        PLOGF << "Vulkan: Frame index out of range";
        terminate_engine();
    }

    VkFence fence = _frame_sync_objects[frame_index].in_flight_fence;
    VkResult result = vkResetFences(_device, 1, &fence);

    if(result != VK_SUCCESS) {
        PLOGF << "Vulkan: Failed to reset fences";
        terminate_engine();
    }
}

bool Vulkan::Synchronization::wait_for_all_frames(uint64_t timeout) {
    if(_frame_sync_objects.empty()) {
        return true;
    }

    std::vector<VkFence> all_fences;
    all_fences.reserve(_frame_sync_objects.size());
    for (const auto& frame_sync : _frame_sync_objects) {
        all_fences.push_back(frame_sync.in_flight_fence);
    }

    VkResult result = vkWaitForFences(_device, static_cast<uint32_t>(all_fences.size()), 
                                      all_fences.data(), VK_TRUE, timeout);

    if(result == VK_SUCCESS) {
        return true;
    } else if (result == VK_TIMEOUT) {
        PLOGW << "Vulkan: Timed out waiting for frames";
        return false;
    } else {
        PLOGF << "Vulkan: Failed to wait for frames";
        terminate_engine();
        return false;
    }
}

VkSemaphore Vulkan::Synchronization::create_semaphore(VkDevice device) {
    VkSemaphoreCreateInfo semaphoreInfo{
        .sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO,
    };

    VkSemaphore semaphore;
    VkResult result = vkCreateSemaphore(device, &semaphoreInfo, nullptr, &semaphore);
    if(result != VK_SUCCESS) {
        PLOGF << "Vulkan: Failed to create semaphore";
        terminate_engine();
    }

    return semaphore;
}

VkFence Vulkan::Synchronization::create_fence(VkDevice device, bool signaled) {
    VkFenceCreateInfo fenceInfo{
        .sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO,
    };

    if(signaled)
        fenceInfo.flags = VK_FENCE_CREATE_SIGNALED_BIT;

    VkFence fence;
    VkResult result = vkCreateFence(device, &fenceInfo, nullptr, &fence);
    if(result != VK_SUCCESS) {
        PLOGF << "Vulkan: Failed to create fence";
        terminate_engine();
    }

    return fence;
}

void Vulkan::Synchronization::destroy_semaphore(VkDevice device, VkSemaphore semaphore) {
    if (semaphore != VK_NULL_HANDLE) {
        vkDestroySemaphore(device, semaphore, nullptr);

        auto it = std::find(_semaphores.begin(), _semaphores.end(), semaphore);
        if(it != _semaphores.end()) {
            _semaphores.erase(it);
        }
    }
}

void Vulkan::Synchronization::destroy_fence(VkDevice device, VkFence fence) {
    if (fence != VK_NULL_HANDLE) {
        vkDestroyFence(device, fence, nullptr);

        auto it = std::find(_fences.begin(), _fences.end(), fence);
        if(it != _fences.end()) {
            _fences.erase(it);
        }
    }
}

void Vulkan::Synchronization::submit_command_buffers(VkQueue queue,
                                                     const std::vector<VkCommandBuffer>& buffers,
                                                     const std::vector<VkSemaphore>& wait_semaphores,
                                                     const std::vector<VkPipelineStageFlags>& wait_stages,
                                                     const std::vector<VkSemaphore>& signal_semaphores,
                                                     VkFence fence) {
    if (wait_semaphores.size() != wait_stages.size()) {
        PLOGF << "Vulkan: Number of semaphores must match number of wait stages";
        terminate_engine();
    }

    VkSubmitInfo submitInfo{
        .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO,
        .waitSemaphoreCount = static_cast<uint32_t>(wait_semaphores.size()),
        .pWaitSemaphores = wait_semaphores.empty() ? nullptr : wait_semaphores.data(),
        .pWaitDstStageMask = wait_stages.empty() ? nullptr : wait_stages.data(),
        .commandBufferCount = static_cast<uint32_t>(buffers.size()),
        .pCommandBuffers = buffers.data(),
        .signalSemaphoreCount = static_cast<uint32_t>(signal_semaphores.size()),
        .pSignalSemaphores = signal_semaphores.empty() ? nullptr : signal_semaphores.data(),
    };

    VkResult result = vkQueueSubmit(queue, 1, &submitInfo, fence);
    if(result != VK_SUCCESS) {
        PLOGF << "Vulkan: Failed to submit buffers to queue";
        terminate_engine();
    }

    wait_for_fences(_device, {fence});

    for(auto& buffer : buffers) {
        VkResult result = vkResetCommandBuffer(buffer, VK_COMMAND_BUFFER_RESET_RELEASE_RESOURCES_BIT);
        if(result != VK_SUCCESS) {
            PLOGF << "Vulkan: Failed to reset command buffer";
            terminate_engine();
        }
    }
}

VkResult Vulkan::Synchronization::present_image(VkQueue present_queue, VkSwapchainKHR swapchain,
                                                uint32_t image_index, const std::vector<VkSemaphore>& wait_semaphores) {
    VkPresentInfoKHR presentInfo{
        .sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR,
        .waitSemaphoreCount = static_cast<uint32_t>(wait_semaphores.size()),
        .pWaitSemaphores = wait_semaphores.empty() ? nullptr : wait_semaphores.data(),
        .swapchainCount = 1,
        .pSwapchains = &swapchain,
        .pImageIndices = &image_index,
        .pResults = nullptr,
    };

    return vkQueuePresentKHR(present_queue, &presentInfo);
}

VkResult Vulkan::Synchronization::acquire_next_image(VkDevice device, VkSwapchainKHR swapchain,
                                                     uint64_t timeout, VkSemaphore semaphore,
                                                     VkFence fence, uint32_t* image_index) {
    VkAcquireNextImageInfoKHR next_imageInfo{
        .sType = VK_STRUCTURE_TYPE_ACQUIRE_NEXT_IMAGE_INFO_KHR,
        .swapchain = swapchain,
        .timeout = timeout,
        .semaphore = semaphore,
        .fence = fence,
        .deviceMask = 1, // TODO: don't hard code this
    };
    return vkAcquireNextImage2KHR(device, &next_imageInfo, image_index);
}

VkSubmitInfo Vulkan::Synchronization::create_submit_info(VkCommandBuffer buffer,
                                                         VkSemaphore wait_semaphore,
                                                         VkPipelineStageFlags wait_stage,
                                                         VkSemaphore signal_semaphores) {
    VkSubmitInfo submitInfo{
        .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO,
        .commandBufferCount = 1,
        .pCommandBuffers = &buffer,
    };

    if(wait_semaphore != VK_NULL_HANDLE) {
        submitInfo.waitSemaphoreCount = 1;
        submitInfo.pWaitSemaphores = &wait_semaphore;
        submitInfo.pWaitDstStageMask = &wait_stage;
    }

    if(signal_semaphores != VK_NULL_HANDLE) {
        submitInfo.signalSemaphoreCount = 1;
        submitInfo.pSignalSemaphores = &signal_semaphores;
    }

    return submitInfo;
}

VkPresentInfoKHR Vulkan::Synchronization::create_present_info(VkSwapchainKHR swapchain, uint32_t image_index,
                                                              VkSemaphore wait_semaphore) {
    VkPresentInfoKHR presentInfo{
        .sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR,
    };

    if(wait_semaphore != VK_NULL_HANDLE) {
        presentInfo.waitSemaphoreCount = 1;
        presentInfo.pWaitSemaphores = &wait_semaphore;
    }

    presentInfo.swapchainCount = 1;
    presentInfo.pSwapchains = &swapchain;
    presentInfo.pImageIndices = &image_index;

    return presentInfo;
}

VkResult Vulkan::Synchronization::wait_for_fences(VkDevice device, const std::vector<VkFence>& fences,
                         bool wait_all, uint64_t timeout) {
    if(fences.empty()) {
        return VK_SUCCESS;
    }

    return vkWaitForFences(device, static_cast<uint32_t>(fences.size()), fences.data(), wait_all, timeout);
}

void reset_fences(VkDevice device, const std::vector<VkFence>& fences) {
    if(!fences.empty()) {
        VkResult result = vkResetFences(device, static_cast<uint32_t>(fences.size()), fences.data());

        if(result != VK_SUCCESS) {
            PLOGF << "Vulkan: Failed to reset fences";
            terminate_engine();
        }
    }
}

void Vulkan::Synchronization::clean() {
    if(_device != VK_NULL_HANDLE) {
        wait_for_all_frames();

        for(auto& fs : _frame_sync_objects) {
            if(fs.image_available_semaphore != VK_NULL_HANDLE) {
                vkDestroySemaphore(_device, fs.image_available_semaphore, nullptr);
                fs.image_available_semaphore = VK_NULL_HANDLE;
            }

            if(fs.in_flight_fence != VK_NULL_HANDLE) {
                vkDestroyFence(_device, fs.in_flight_fence, nullptr);
                fs.in_flight_fence = VK_NULL_HANDLE;
            }
        }

        if(!_frame_sync_objects.empty()) {
            _frame_sync_objects.clear();
        }

        for(VkSemaphore sp : _semaphores) {
            if(sp != VK_NULL_HANDLE) {
                vkDestroySemaphore(_device, sp, nullptr);
            }
        }
        if(!_semaphores.empty()) {
            _semaphores.clear();
        }

        for(VkFence f : _fences) {
            if(f != VK_NULL_HANDLE) {
                vkDestroyFence(_device, f, nullptr);
            }
        }
        if(!_fences.empty()) {
            _fences.clear();
        }

        _device = VK_NULL_HANDLE;
        _max_frames_in_flight = 0;
    }
}

  ////////////////////////////////////////
 // TEXTUREPRIM /////////////////////////
////////////////////////////////////////

void Vulkan::TexturePrim::create_image(VkDevice device, VkPhysicalDevice physical_device,
                                       uint32_t width, uint32_t height, RealTexFormat format) {
    _device = device;
    _physical_device = physical_device;
    _width = width;
    _height = height;
    _layout = VK_IMAGE_LAYOUT_UNDEFINED;
    _format = format.actual_format;

    VkImageCreateInfo imageInfo{
        .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
        .imageType = VK_IMAGE_TYPE_2D,
        .format = format.actual_format,
        .extent = {
            .width = width,
            .height = height,
            .depth = 1,
        },
        .mipLevels = 1,
        .arrayLayers = 1,
        .samples = VK_SAMPLE_COUNT_1_BIT,
        .tiling = VK_IMAGE_TILING_OPTIMAL,
        .usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
        .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
        .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
    };

    VkResult result = vkCreateImage(_device, &imageInfo, nullptr, &_image);

    if(result != VK_SUCCESS) {
        PLOGE << "Vulkan: Failed to create texture image";
        return;
    }

    VkMemoryRequirements mem_reqs{};

    vkGetImageMemoryRequirements(_device, _image, &mem_reqs);

    uint32_t mem_type = find_mem_type(_physical_device, mem_reqs.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);

    VkMemoryAllocateInfo allocInfo{
        .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
        .allocationSize = mem_reqs.size,
        .memoryTypeIndex = mem_type,
    };

    result = vkAllocateMemory(_device, &allocInfo, nullptr, &_memory);
    
    if(result != VK_SUCCESS) {
        PLOGE << "Vulkan: Failed to allocate texture memory";
        vkDestroyImage(_device, _image, nullptr);
        _image = VK_NULL_HANDLE;
        return;
    }

    vkBindImageMemory(
        _device,
        _image,
        _memory,
        0
    );

    create_image_view();
}

void Vulkan::TexturePrim::create_image_view() {
    VkImageViewCreateInfo viewInfo = {
        .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
        .image = _image,
        .viewType = VK_IMAGE_VIEW_TYPE_2D,
        .format = _format,
        .subresourceRange = {
             .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
             .baseMipLevel = 0,
             .levelCount = 1,
             .baseArrayLayer = 0,
             .layerCount = 1,
        },
    };

    VkResult result = vkCreateImageView(_device, &viewInfo, nullptr, &_view);

    if(result != VK_SUCCESS) {
        PLOGE << "Vulkan: Failed to create texture image view";
        _view = VK_NULL_HANDLE;
    }
}

static const std::unordered_map<VkFormat, uint32_t> FORMAT_SIZES = {
    // 8-bit (1 byte)
    {VK_FORMAT_R8_UNORM, 1},
    {VK_FORMAT_R8_SNORM, 1},
    {VK_FORMAT_R8_UINT, 1},
    {VK_FORMAT_R8_SINT, 1},
    {VK_FORMAT_R8_SRGB, 1},

    // 16-bit (2 bytes)
    {VK_FORMAT_R4G4_UNORM_PACK8, 1},
    {VK_FORMAT_R8G8_UNORM, 2},
    {VK_FORMAT_R8G8_SNORM, 2},
    {VK_FORMAT_R8G8_UINT, 2},
    {VK_FORMAT_R8G8_SINT, 2},
    {VK_FORMAT_R16_UNORM, 2},
    {VK_FORMAT_R16_SNORM, 2},
    {VK_FORMAT_R16_UINT, 2},
    {VK_FORMAT_R16_SINT, 2},
    {VK_FORMAT_R16_SFLOAT, 2},
    {VK_FORMAT_R5G6B5_UNORM_PACK16, 2},
    {VK_FORMAT_R5G5B5A1_UNORM_PACK16, 2},
    {VK_FORMAT_B5G6R5_UNORM_PACK16, 2},
    {VK_FORMAT_B5G5R5A1_UNORM_PACK16, 2},
    {VK_FORMAT_R4G4B4A4_UNORM_PACK16, 2},
    {VK_FORMAT_B4G4R4A4_UNORM_PACK16, 2},

    // 24-bit (3 bytes)
    {VK_FORMAT_R8G8B8_UNORM, 3},
    {VK_FORMAT_R8G8B8_SNORM, 3},
    {VK_FORMAT_R8G8B8_UINT, 3},
    {VK_FORMAT_R8G8B8_SINT, 3},
    {VK_FORMAT_R8G8B8_SRGB, 3},
    {VK_FORMAT_B8G8R8_UNORM, 3},
    {VK_FORMAT_B8G8R8_SNORM, 3},
    {VK_FORMAT_B8G8R8_UINT, 3},
    {VK_FORMAT_B8G8R8_SINT, 3},
    {VK_FORMAT_B8G8R8_SRGB, 3},

    // 32-bit (4 bytes)
    {VK_FORMAT_R8G8B8A8_UNORM, 4},
    {VK_FORMAT_R8G8B8A8_SNORM, 4},
    {VK_FORMAT_R8G8B8A8_UINT, 4},
    {VK_FORMAT_R8G8B8A8_SINT, 4},
    {VK_FORMAT_R8G8B8A8_SRGB, 4},
    {VK_FORMAT_B8G8R8A8_UNORM, 4},
    {VK_FORMAT_B8G8R8A8_SNORM, 4},
    {VK_FORMAT_B8G8R8A8_UINT, 4},
    {VK_FORMAT_B8G8R8A8_SINT, 4},
    {VK_FORMAT_B8G8R8A8_SRGB, 4},
    {VK_FORMAT_A8B8G8R8_UNORM_PACK32, 4},
    {VK_FORMAT_A2R10G10B10_UNORM_PACK32, 4},
    {VK_FORMAT_A2B10G10R10_UNORM_PACK32, 4},
    {VK_FORMAT_R16G16_UNORM, 4},
    {VK_FORMAT_R16G16_SFLOAT, 4},
    {VK_FORMAT_R32_UINT, 4},
    {VK_FORMAT_R32_SINT, 4},
    {VK_FORMAT_R32_SFLOAT, 4},
    {VK_FORMAT_B10G11R11_UFLOAT_PACK32, 4},

    // 48-bit (6 bytes)
    {VK_FORMAT_R16G16B16_UNORM, 6},
    {VK_FORMAT_R16G16B16_SNORM, 6},
    {VK_FORMAT_R16G16B16_UINT, 6},
    {VK_FORMAT_R16G16B16_SINT, 6},
    {VK_FORMAT_R16G16B16_SFLOAT, 6},

    // 64-bit (8 bytes)
    {VK_FORMAT_R16G16B16A16_UNORM, 8},
    {VK_FORMAT_R16G16B16A16_SNORM, 8},
    {VK_FORMAT_R16G16B16A16_UINT, 8},
    {VK_FORMAT_R16G16B16A16_SINT, 8},
    {VK_FORMAT_R16G16B16A16_SFLOAT, 8},
    {VK_FORMAT_R32G32_UINT, 8},
    {VK_FORMAT_R32G32_SINT, 8},
    {VK_FORMAT_R32G32_SFLOAT, 8},
    {VK_FORMAT_R64_UINT, 8},
    {VK_FORMAT_R64_SINT, 8},
    {VK_FORMAT_R64_SFLOAT, 8},

    // 96-bit (12 bytes)
    {VK_FORMAT_R32G32B32_UINT, 12},
    {VK_FORMAT_R32G32B32_SINT, 12},
    {VK_FORMAT_R32G32B32_SFLOAT, 12},

    // 128-bit (16 bytes)
    {VK_FORMAT_R32G32B32A32_UINT, 16},
    {VK_FORMAT_R32G32B32A32_SINT, 16},
    {VK_FORMAT_R32G32B32A32_SFLOAT, 16},
    {VK_FORMAT_R64G64_UINT, 16},
    {VK_FORMAT_R64G64_SINT, 16},
    {VK_FORMAT_R64G64_SFLOAT, 16},

    // Depth/stencil
    {VK_FORMAT_D16_UNORM, 2},
    {VK_FORMAT_X8_D24_UNORM_PACK32, 4},
    {VK_FORMAT_D32_SFLOAT, 4},
    {VK_FORMAT_S8_UINT, 1},
    {VK_FORMAT_D16_UNORM_S8_UINT, 3},
    {VK_FORMAT_D24_UNORM_S8_UINT, 4},
    {VK_FORMAT_D32_SFLOAT_S8_UINT, 5},
};

void Vulkan::TexturePrim::upload_data(VkCommandBuffer buffer,
                                      const void* data,
                                      VkDeviceSize offset,
                                      VkFence fence) {
    if(!data){
        return;
    }

    auto format_size_it = FORMAT_SIZES.find(_format);
    
    VkDeviceSize image_size = 0;
    if(format_size_it != FORMAT_SIZES.end()) {
        image_size = format_size_it->second * _width * _height;
    }

    if(_image_buffer._buffer == VK_NULL_HANDLE || _image_buffer._size < image_size) {
        if(_image_buffer._buffer != VK_NULL_HANDLE) {
            _image_buffer._buffer_fence = fence;
            _image_buffer.clean();
        }
        _image_buffer = _image_buffer.create_staging_buffer(_device, _physical_device, image_size);
    }

    _image_buffer.upload_data(data, image_size);

    VkImageMemoryBarrier barrier1 {
        .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
        .pNext = nullptr,
        .srcAccessMask = 0,
        .dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
        .oldLayout = _layout,
        .newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
        .srcQueueFamilyIndex = 0,
        .dstQueueFamilyIndex = 0,
        .image = _image,
        .subresourceRange = {
            .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
            .baseMipLevel = 0,
            .levelCount = 1,
            .baseArrayLayer = 0,
            .layerCount = 1,
        },
    };
    
    CommandPool::pipeline_barrier(buffer, {}, {}, {barrier1},
                                  _layout == VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL
                                      ? VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT
                                      : VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
                                  VK_PIPELINE_STAGE_TRANSFER_BIT);

    VkBufferImageCopy region{
        .bufferOffset = 0,
        .bufferRowLength = 0,
        .bufferImageHeight = 0,
        .imageSubresource = {
	        .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
            .mipLevel = 0,
            .baseArrayLayer = 0,
            .layerCount = 1,
		},
        .imageOffset = {0,0,0},
        .imageExtent = {_width, _height, 1},
    }; 

    vkCmdCopyBufferToImage(buffer, _image_buffer._buffer, _image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);

    VkImageMemoryBarrier barrier2 {
        .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
        .pNext = nullptr,
        .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
        .dstAccessMask = VK_ACCESS_SHADER_READ_BIT,
        .oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
        .newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
        .srcQueueFamilyIndex = 0,
        .dstQueueFamilyIndex = 0,
        .image = _image,
        .subresourceRange = {
            .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
            .baseMipLevel = 0,
            .levelCount = 1,
            .baseArrayLayer = 0,
            .layerCount = 1,
        },
    };
    
    CommandPool::pipeline_barrier(buffer, {}, {}, {barrier2},
                                  VK_PIPELINE_STAGE_TRANSFER_BIT, 
                                  VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);

    _layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
}

void Vulkan::TexturePrim::create_sampler(VkPhysicalDevice physical_device) {
    VkPhysicalDeviceProperties props;
    vkGetPhysicalDeviceProperties(physical_device, &props);

    VkSamplerCreateInfo samplerInfo{
        .sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO,
        .magFilter = VK_FILTER_LINEAR,
        .minFilter = VK_FILTER_LINEAR,
        .mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR,
        .addressModeU = VK_SAMPLER_ADDRESS_MODE_REPEAT,
        .addressModeV = VK_SAMPLER_ADDRESS_MODE_REPEAT,
        .addressModeW = VK_SAMPLER_ADDRESS_MODE_REPEAT,
        .mipLodBias = 0.0f,
        .anisotropyEnable = VK_FALSE,
        .maxAnisotropy = props.limits.maxSamplerAnisotropy,
        .minLod = 0.0f,
        .maxLod = 0.0f
    };

    VkResult result = vkCreateSampler(_device, &samplerInfo, nullptr, &_sampler);


    if(result != VK_SUCCESS) {
        PLOGF << "Vulkan: Failed to create texture sampler";
        terminate_engine();
    }
}

void Vulkan::TexturePrim::clean() {
    if(_device!=VK_NULL_HANDLE) {
        if(_view != VK_NULL_HANDLE) {
            vkDestroyImageView(_device, _view, nullptr);
            _view = VK_NULL_HANDLE;
        }
        if(_image != VK_NULL_HANDLE) {
            vkDestroyImage(_device, _image, nullptr);
            _image = VK_NULL_HANDLE;
        }
        if(_memory != VK_NULL_HANDLE) {
            vkFreeMemory(_device, _memory, nullptr);
            _memory = VK_NULL_HANDLE;
        }
        if(_sampler != VK_NULL_HANDLE) {
            vkDestroySampler(_device, _sampler, nullptr);
            _sampler = VK_NULL_HANDLE;
        }
        _format = VK_FORMAT_UNDEFINED;
        _layout = VK_IMAGE_LAYOUT_UNDEFINED;
    }
}

void Vulkan::TexturePrim::create_fallback_tex(VkDevice _device, VkPhysicalDevice _physical_device, VkCommandBuffer cmd_buffer) {
    create_image(_device, _physical_device, 1, 1, {kTextureRGBA8, VK_FORMAT_R8G8B8A8_UNORM});
    const unsigned char fallbackPixel[] = {255, 0, 255, 255};
    upload_data(cmd_buffer, fallbackPixel, 0, VK_NULL_HANDLE);
    create_sampler(_physical_device);
}

  ///////////////////////////////////////
 // UTIL ///////////////////////////////
///////////////////////////////////////

void Vulkan::init_vulkan(std::vector<const char*>& required_extensions, SDL_Window* window,
                         uint32_t width, uint32_t height, VkSampleCountFlagBits msaa_samples, uint32_t max_frames_in_flight, 
                         bool allow_command_pool_reset, bool command_pool_transient) {
    bool val = false;
    IF_PLOG(plog::verbose) {
        val = true;
    }
    _instance = new Instance(required_extensions, val);
    
    VkSurfaceKHR surface;
    if(!SDL_Vulkan_CreateSurface(window, _instance->_instance, nullptr, &surface)) {
        PLOGF << "SDL_Vulkan_CreateSurface failed: " << SDL_GetError();
        terminate_engine();
    }

    _device = new Device(_instance->_instance, surface, width, height);

    state._device = _device->_device;
    state._physical_device = _device->_physical_device;

    VkFormat depth_formats[] = {VK_FORMAT_D32_SFLOAT, VK_FORMAT_D32_SFLOAT_S8_UINT, VK_FORMAT_D24_UNORM_S8_UINT};
    VkFormat chosen_depth_format;

    for (VkFormat format : depth_formats) {
        VkFormatProperties props;
        vkGetPhysicalDeviceFormatProperties(_device->_physical_device, format, &props);

        if((props.optimalTilingFeatures & VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT) == VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT) {
            chosen_depth_format = format;
            break;
        }
    }

    if(chosen_depth_format == VK_FORMAT_UNDEFINED) {
        PLOGF << "Vulkan: No suitable depth format found";
        terminate_engine();
    }

    _render_pass = new RenderPass(_device->_device,
                                  _device->choose_surface_format(
                                        _device->_swapchain_support.formats).format,
                                  chosen_depth_format);

    state._current_render_pass = _render_pass->_render_pass;

    VkImageCreateInfo imageInfo{
        .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
        .imageType = VK_IMAGE_TYPE_2D,
        .format = chosen_depth_format,
        .extent = {
            .width = _device->_extent.width,
            .height = _device->_extent.height,
            .depth = 1,
        },
        .mipLevels = 1,
        .arrayLayers = 1,
        .samples = VK_SAMPLE_COUNT_1_BIT,
        .tiling = VK_IMAGE_TILING_OPTIMAL,
        .usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
        .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
        .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
    };

    VkResult result = vkCreateImage(_device->_device, &imageInfo, nullptr, &_depth_image);

    if(result != VK_SUCCESS) {
        PLOGF << "Vulkan: Failed to create depth image";
        terminate_engine();
    }

    VkMemoryRequirements mem_reqs;
    vkGetImageMemoryRequirements(_device->_device, _depth_image,  &mem_reqs);

    VkPhysicalDeviceMemoryProperties mem_props;
    vkGetPhysicalDeviceMemoryProperties(_device->_physical_device, &mem_props);

    uint32_t memory_type_index = UINT32_MAX;
    for (uint32_t i = 0; i < mem_props.memoryTypeCount; ++i) {
        if ((mem_reqs.memoryTypeBits & (1 << i)) &&
            (mem_props.memoryTypes[i].propertyFlags & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT) ==
            VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT) {
            memory_type_index = i;
            break;
        }
    }

    if(memory_type_index == UINT32_MAX) {
        PLOGF << "Vulkan: Failed to find suitable memory type for depth buffer";
        terminate_engine();
    }

    VkMemoryAllocateInfo allocInfo{
        .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
        .allocationSize = mem_reqs.size,
        .memoryTypeIndex = memory_type_index,
    };

    VkDeviceMemory depth_image_mem;

    result = vkAllocateMemory(_device->_device, &allocInfo, nullptr, &depth_image_mem);
    
    if(result != VK_SUCCESS) {
        PLOGF << "Vulkan: Failed to allocate depth image memory";
        terminate_engine();
    }

    vkBindImageMemory(_device->_device, _depth_image, depth_image_mem, 0);

    VkImageViewCreateInfo viewInfo{
        .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
        .image = _depth_image,
        .viewType = VK_IMAGE_VIEW_TYPE_2D,
        .format = chosen_depth_format,
        .subresourceRange = {
            .aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT,
            .baseMipLevel = 0,
            .levelCount = 1,
            .baseArrayLayer = 0,
            .layerCount = 1,
        },
    };

    result = vkCreateImageView(_device->_device, &viewInfo, nullptr, &_depth_view);

    if(result != VK_SUCCESS) {
        PLOGF << "Vulkan: Failed to create depth image view";
        terminate_engine();
    }

    _render_pass->create_framebuffers(_device->_image_views, _depth_view, _device->_extent);
    _command_pool = new CommandPool(_device->_device, 
                                    _device->_queue_families.graphics.value());
    for(int i = 0; i < MAX_FRAMES_IN_FLIGHT; ++i) {
        _cmd_buffers[i] = _command_pool->allocate_buffer();
    }
    _sync = new Synchronization(_device->_device, _device->_image_views.size());
}

void Vulkan::ensure_recording() {
    if(cmdstate == CmdState::Recording)return;

    _command_pool->begin_buffer(_cmd_buffers[_current_frame]);

    cmdstate = CmdState::Recording;
}

void Vulkan::ensure_idle() {
    if(cmdstate == CmdState::Idle)return;

    _command_pool->end_buffer(_cmd_buffers[_current_frame]);

    cmdstate = CmdState::Idle;
}

uint32_t Vulkan::acquire_next_image() {
    VkResult result = _sync->wait_for_fences(_device->_device, _sync->_fences);
    if(result != VK_SUCCESS) {
        PLOGF << "Vulkan: Failed to wait for fences";
        terminate_engine();
    }
    uint32_t image_index;
    result = _sync->acquire_next_image(_device->_device, 
                                                _device->_swapchain, UINT64_MAX, 
                                                _sync->_frame_sync_objects[_current_frame].image_available_semaphore,
                                                VK_NULL_HANDLE, &image_index);

    if(result == VK_ERROR_OUT_OF_DATE_KHR) {
        _device->recreate_swapchain(_device->_surface, _device->_extent.width, _device->_extent.height);
        recreate_depth_image();
        _render_pass->recreate_framebuffers(_device->_image_views, _depth_view, _device->_extent);
        return acquire_next_image();
    } else if(result != VK_SUCCESS && result != VK_SUBOPTIMAL_KHR) {
        PLOGF << "Vulkan: Failed to acquire next frame";
        terminate_engine();
    }
    return image_index;
}

void Vulkan::recreate_depth_image() {
    vkDestroyImage(_device->_device, _depth_image, nullptr);
    vkDestroyImageView(_device->_device, _depth_view, nullptr);

    VkImageCreateInfo imageInfo{
        .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
        .imageType = VK_IMAGE_TYPE_2D,
        .format = _render_pass->_depth_format,
        .extent = {
            .width = _device->_extent.width,
            .height = _device->_extent.height,
            .depth = 1,
        },
        .mipLevels = 1,
        .arrayLayers = 1,
        .samples = VK_SAMPLE_COUNT_1_BIT,
        .tiling = VK_IMAGE_TILING_OPTIMAL,
        .usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
        .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
        .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
    };

    VkResult result = vkCreateImage(_device->_device, &imageInfo, nullptr, &_depth_image);

    if(result != VK_SUCCESS) {
        PLOGF << "Vulkan: Failed to create depth image";
        terminate_engine();
    }

    VkMemoryRequirements mem_reqs;
    vkGetImageMemoryRequirements(_device->_device, _depth_image,  &mem_reqs);

    VkPhysicalDeviceMemoryProperties mem_props;
    vkGetPhysicalDeviceMemoryProperties(_device->_physical_device, &mem_props);

    uint32_t memory_type_index = UINT32_MAX;
    for (uint32_t i = 0; i < mem_props.memoryTypeCount; ++i) {
        if ((mem_reqs.memoryTypeBits & (1 << i)) &&
            (mem_props.memoryTypes[i].propertyFlags & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT) ==
            VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT) {
            memory_type_index = i;
            break;
        }
    }

    if(memory_type_index == UINT32_MAX) {
        PLOGF << "Vulkan: Failed to find suitable memory type for depth buffer";
        terminate_engine();
    }

    VkMemoryAllocateInfo allocInfo{
        .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
        .allocationSize = mem_reqs.size,
        .memoryTypeIndex = memory_type_index,
    };

    VkDeviceMemory depth_image_mem;

    result = vkAllocateMemory(_device->_device, &allocInfo, nullptr, &depth_image_mem);
    
    if(result != VK_SUCCESS) {
        PLOGF << "Vulkan: Failed to allocate depth image memory";
        terminate_engine();
    }

    vkBindImageMemory(_device->_device, _depth_image, depth_image_mem, 0);

    VkImageViewCreateInfo viewInfo{
        .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
        .image = _depth_image,
        .viewType = VK_IMAGE_VIEW_TYPE_2D,
        .format = _render_pass->_depth_format,
        .subresourceRange = {
            .aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT,
            .baseMipLevel = 0,
            .levelCount = 1,
            .baseArrayLayer = 0,
            .layerCount = 1,
        },
    };

    result = vkCreateImageView(_device->_device, &viewInfo, nullptr, &_depth_view);

    if(result != VK_SUCCESS) {
        PLOGF << "Vulkan: Failed to create depth image view";
        terminate_engine();
    }
}

void Vulkan::begin_frame() {
    PLOGV << "BEGINNING FRAME!!!!!";
    if(!_sync->wait_for_frame(_current_frame)){
        PLOGW << "Vulkan: Failed to wait for frame";
        return;
    }
    for(auto& s : shaders) {
        s.second._textures_to_be_deleted.clear();
        s.second._textures_to_be_deleted = std::move(s.second._old_texture_bindings);
    }
    _image_index = acquire_next_image();

    if(_render_pass->_extent.width != _device->_extent.width ||
       _render_pass->_extent.height != _device->_extent.height) {
        recreate_depth_image();
        _render_pass->recreate_framebuffers(_device->_image_views,
                                            _depth_view, _device->_extent);
    }

    ensure_recording();
    if(FALLBACK_TEXTURE._image == VK_NULL_HANDLE) {
        FALLBACK_TEXTURE.create_fallback_tex(_device->_device, _device->_physical_device, _cmd_buffers[_current_frame]);
    }
    _sync->reset_frame_fence(_current_frame);
}

void Vulkan::end_frame() {
    PLOGV << "ENDING FRAME!!!!!!!";
    std::vector<VkSemaphore> wait_semaphores = {_sync->_frame_sync_objects[_current_frame].image_available_semaphore};
    std::vector<VkPipelineStageFlags> wait_stages = {VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT};

    ensure_idle();

    _sync->submit_command_buffers(_device->_graphicsQ, 
                                  {_cmd_buffers[_current_frame]},
                                  wait_semaphores,
                                  wait_stages,
                                  {_sync->render_finished_semaphores[_image_index]},
                                  _sync->_frame_sync_objects[_current_frame].in_flight_fence);

    VkResult result = _sync->present_image(_device->_presentQ, _device->_swapchain, _image_index, {_sync->render_finished_semaphores[_image_index]});
    if(result == VK_ERROR_OUT_OF_DATE_KHR || result == VK_SUBOPTIMAL_KHR) {
        _device->recreate_swapchain(_device->_surface, _device->_extent.width, _device->_extent.height);
        recreate_depth_image();
        _render_pass->recreate_framebuffers(_device->_image_views, _depth_view, _device->_extent);
    } else if (result != VK_SUCCESS) {
        PLOGF << "Vulkan: Failed to present swapchain image";
        terminate_engine();
    }

    _current_frame = (_current_frame + 1) % MAX_FRAMES_IN_FLIGHT;
}

void Vulkan::RealTexFormat::set_format(int flag) {
    argon_format_flag = flag;

    const int format = flag & kTextureFormatMask;
    switch(format) {
        case kTextureRGB565:
            actual_format = VK_FORMAT_R5G6B5_UNORM_PACK16;
            break;
        case kTextureRGB8:
            actual_format = VK_FORMAT_R8G8B8_UNORM;
            break;
        case(kTextureRGBF16):
            actual_format = VK_FORMAT_R16G16B16_SFLOAT;
            break;
        case kTextureRGBF32:
            actual_format = VK_FORMAT_R32G32B32_SFLOAT;
            break;
        case kTextureRGBF64:
            actual_format = VK_FORMAT_R64G64B64_SFLOAT;
            break;
        case kTextureRGBA5551:
            actual_format = VK_FORMAT_R5G5B5A1_UNORM_PACK16;
            break;
        case kTextureRGBA4:
            actual_format = VK_FORMAT_R4G4B4A4_UNORM_PACK16;
            break;
        case kTextureRGBA8:
            actual_format = VK_FORMAT_R8G8B8A8_UNORM;
            break;
        case kTextureRGBAF16:
            actual_format = VK_FORMAT_R16G16B16A16_SFLOAT;
            break;
        case kTextureRGBAF32:
            actual_format = VK_FORMAT_R32G32B32A32_SFLOAT;
            break;
        case kTextureRGBAF64:
            actual_format = VK_FORMAT_R64G64B64A64_SFLOAT;
            break;
        case kTextureDepth16:
            actual_format = VK_FORMAT_D16_UNORM;
            break;
        case kTextureDepth24:
            actual_format = VK_FORMAT_X8_D24_UNORM_PACK32;
            break;
        case kTextureDepth32:
            actual_format = VK_FORMAT_D32_SFLOAT;
            break;
        case kTextureStencil8:
            actual_format = VK_FORMAT_S8_UINT;
            break;
        case kTextureDepthStencil:
            actual_format = VK_FORMAT_D24_UNORM_S8_UINT;
            break;
        default:
            PLOGE << "Vulkan: No valid texture format provided";
            actual_format = VK_FORMAT_UNDEFINED;
            return;
    }
}

void Vulkan::clean() {
    if(current_shader){
        delete current_shader;
    };
    if(_sync)delete _sync;
    if(_render_pass)delete _render_pass;
    if(_command_pool)delete _command_pool;
    for(auto p : _pipelines) {
        p.second.clean();
    }
    _pipelines.clear();
    if(_instance)delete _instance;
    if(_device)delete _device;
}


  ///////////////////////////////////////
 // RENDER API /////////////////////////
///////////////////////////////////////

void Vulkan::draw_vertex_array(std::shared_ptr<VertexArray> array, int end_vert, int draw_mode) {
    PLOGI << "Drawing vertex array";
    if(!array)return;

    auto it = vertex_arrays.find(array);

    if(it == vertex_arrays.end())return;

    state._vertex_array = array;

    vert_data& vert_d = it->second;

    if(vert_d.vert_buffer._buffer == VK_NULL_HANDLE ||
       vert_d.index_buffer._buffer == VK_NULL_HANDLE) {
        PLOGE << "Vulkan: Buffers were null";
        PLOGD << "Index Buffer: " << vert_d.index_buffer._buffer;
        PLOGD << "Vertex Buffer: " << vert_d.vert_buffer._buffer;
        return;
    }

    VkCommandBuffer current_cmd_buffer = _cmd_buffers[_current_frame];

    if(current_cmd_buffer == VK_NULL_HANDLE) {
        PLOGE << "Vulkan: Command buffer is null";
        return;
    }

    Pipeline& pipe = _pipelines[state]; // creates a new pipeline if one does not already exist

    if(!pipe.is_valid()) {
        pipe.create_graphics_pipeline(state);
    };

    std::vector<uint32_t> dynamic_offsets;
    for(int set = 0; set < current_shader->_reflected_sets.size(); ++set) {
        for(int binding = 0; binding < current_shader->_reflected_sets[set].size(); ++binding) {
            switch(current_shader->_reflected_sets[set][binding]->descriptor_type) {
                case SPV_REFLECT_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC:
                case SPV_REFLECT_DESCRIPTOR_TYPE_UNIFORM_BUFFER:
                {
                    uint64_t key = uniform_binding_key(
                        current_shader->_reflected_sets[set][binding]->set, 
                        current_shader->_reflected_sets[set][binding]->binding
                    );
                    auto offset = current_shader->uniform_buffer._current_uniform_offsets.find(key);

                    if(offset==current_shader->uniform_buffer._current_uniform_offsets.end()) {
                        PLOGF << "Vulkan: dynamic offset for descriptor: " << 
                            current_shader->_reflected_sets[set][binding]->name << " unknown";
                        terminate_engine();
                    } else {
                        dynamic_offsets.push_back(offset->second);
                    }
                    break;
                }
                case SPV_REFLECT_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC:
                case SPV_REFLECT_DESCRIPTOR_TYPE_STORAGE_BUFFER:
                {
                    uint64_t key = uniform_binding_key(
                        current_shader->_reflected_sets[set][binding]->set, 
                        current_shader->_reflected_sets[set][binding]->binding
                    );
                    auto offset = current_shader->storage_buffer._current_uniform_offsets.find(key);
                    
                    if(offset==current_shader->storage_buffer._current_uniform_offsets.end()) {
                        PLOGF << "Vulkan: dynamic offset for descriptor: " << 
                            current_shader->_reflected_sets[set][binding]->name << " unknown";
                        terminate_engine();
                    } else {
                        dynamic_offsets.push_back(offset->second);
                    }
                    break;
                }
                default:
                    continue;
            }
        }
    }

    VkPrimitiveTopology& topology = pipe._current_topology;

    _command_pool->bind_pipeline(current_cmd_buffer, pipe._pipeline);
    _command_pool->set_primitive_topology(current_cmd_buffer, topology);
    pipe.update_desc_sets(*current_shader);

    auto& desc_sets = pipe._current_shader->desc_sets_map[pipe._current_shader->object_address].sets;

    if(desc_sets->empty()) {
        PLOGW << "Vulkan: Pipeline descriptor sets are empty";
    }

    _command_pool->bind_desc_sets(current_cmd_buffer, pipe._current_shader->pipeline_layout,
                                  0, *desc_sets.get(), dynamic_offsets);
    _command_pool->bind_vertex_buffers(current_cmd_buffer, 0, {vert_d.vert_buffer._buffer}, {0});
    _command_pool->bind_index_buffer(current_cmd_buffer, vert_d.index_buffer._buffer, 0, VK_INDEX_TYPE_UINT16);

    uint32_t index_count = end_vert < 0 ? static_cast<uint32_t>(array->index_data.size()) : static_cast<uint32_t>(end_vert);

    if(index_count == 0)return;

    PLOGI << "Drawing " << index_count << " indecies";

    _command_pool->draw_indexed(current_cmd_buffer, index_count, 1, 0, 0, 0); // Do we only draw indexed, or should we also draw()?
}

void Vulkan::update_resources() {
    std::map<VirtualResource, std::shared_ptr<TexturePrim>>::iterator it = textures.begin();
    while(it!=textures.end()){
        it->second->_last_frame++;
        if(it->second->_last_frame>300){
            it = textures.erase(it);
        }else ++it;
    }

    std::map<std::shared_ptr<VertexArray>, vert_data>::iterator it2 = vertex_arrays.begin();
    while(it2!=vertex_arrays.end()){
        it2->second._last_frame++;
        if(it2->second._last_frame>30){
            it2->second.index_buffer.clean();
            it2->second.vert_buffer.clean();
            it2 = vertex_arrays.erase(it2);
        }else ++it2;
    }

    std::map<VirtualResource, shader_data>::iterator it3 = shaders.begin();
    while(it3!=shaders.end()){
        it3->second._last_frame++;
        for(auto& i : it3->second.desc_sets_map) {
            i.second._last_frame++;
            if(i.second._last_frame > 30) {
                vkFreeDescriptorSets(_device->_device, i.second.pool, 
                                     static_cast<uint32_t>(i.second.sets->size()),
                                     i.second.sets->data());
            }
        }
        if(it3->second._last_frame>300){
            for(auto i : it3->second.stages) {
                vkDestroyShaderModule(_device->_device,
                                      i.module,
                                      nullptr);
            }
            it3 = shaders.erase(it3);
        }else ++it3;
    }

    std::unordered_map<Required_Pipeline_State, Pipeline, Required_Pipeline_State_Hash>::iterator it4 = _pipelines.begin();
    while(it4!=_pipelines.end()) {
        it4->second._last_frame++;
        if(it4->second._last_frame>30){
            it4->second.clean();
            it4 = _pipelines.erase(it4);
        }else ++it4;
    }
}

void Vulkan::set_blend(unsigned int blend) {
    if(state._current_blend != blend) {
        if(blend==kBlendReplace) {
            state._current_blend_enabled = false;
        }else{
            if(state._current_blend==kBlendReplace)
                state._current_blend_enabled = true;
        }
        state._current_blend = blend;
    }
}

void Vulkan::set_cull_face(int face) {
    if(state._current_cull_mode!=face) {
        switch(face) {
            case kCullNone: state._current_cull_mode = VK_CULL_MODE_NONE;break;
            case kCullBackFaceCounterClockWise: 
                state._current_cull_mode = VK_CULL_MODE_BACK_BIT;
                state._current_front_face = VK_FRONT_FACE_COUNTER_CLOCKWISE;
                break;
            case kCullBackFaceClockWise:
                state._current_cull_mode = VK_CULL_MODE_BACK_BIT;
                state._current_front_face = VK_FRONT_FACE_CLOCKWISE;
                break;
            case kCullFrontFaceCounterClockWise:
                state._current_cull_mode = VK_CULL_MODE_FRONT_BIT;
                state._current_front_face = VK_FRONT_FACE_COUNTER_CLOCKWISE;
                break;
            case kCullFrontFaceClockWise:
                state._current_cull_mode = VK_CULL_MODE_FRONT_BIT;
                state._current_front_face = VK_FRONT_FACE_CLOCKWISE;
                break;
        }
    }
}

void Vulkan::set_depth_range(float near, float far) {
    PLOGI << "Near: " << near << "Far: " << far;
    state._current_min_depth = near;
    state._current_max_depth = far;
}

void Vulkan::set_render_flags(unsigned int render_flags) {
    state._current_render_flags=render_flags;
}

void Vulkan::set_clear_color(Vector4f v) {
    PLOGI << "setting clear color to: " << v[0] << ", " << v[1] << ", " << v[2] << ", " << v[3];
    state._current_clear_value.color = {{v[0], v[1], v[2], v[3]}};
}

void Vulkan::set_viewport(int x, int y, int w, int h) {
    PLOGI << "setting viewport to: " << x << ", " << y << ", " << w << ", " << h;
    state._current_viewport = {
        static_cast<float>(x),
        static_cast<float>(y),
        static_cast<float>(w),
        static_cast<float>(h),
    };
}

void Vulkan::set_uniforms(Uniforms** all_uniforms, int size) {
    PLOGI << "setting uniforms";
    auto& buffer = current_shader->uniform_buffer;

    buffer._current_uniform_offsets.clear();
    buffer._buffer_fence = _sync->_frame_sync_objects[_current_frame].in_flight_fence;

    if(!current_shader->reflection_initialized) {
        PLOGE << "Vulkan: Shader reflection not initialized";
        return;
    }

    for(auto set : current_shader->_reflected_sets) {
        for(int i = 0; i < set.size(); ++i) {
            if(set[i]->descriptor_type == SPV_REFLECT_DESCRIPTOR_TYPE_SAMPLER ||
               set[i]->descriptor_type == SPV_REFLECT_DESCRIPTOR_TYPE_SAMPLED_IMAGE ||
               set[i]->descriptor_type == SPV_REFLECT_DESCRIPTOR_TYPE_STORAGE_IMAGE ||
               set[i]->descriptor_type == SPV_REFLECT_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER) {
                bool has_value = false;
                for(int x = 0; x < size; ++x) {
                    auto it2 = all_uniforms[x]->textures.find(set[i]->name);
                    if(it2 != all_uniforms[x]->textures.end()) {
                        has_value = true;
                        for(int s = 0; s < std::min(set[i]->count,
                                                    static_cast<uint32_t>(it2->second.size())); ++s) {
                            PLOGI << "Caching texture: " << it2->first << " index: " << s << " of " << std::min(set[i]->count, static_cast<uint32_t>(it2->second.size())-1);
                            uint64_t key = uniform_binding_key(set[i]->set, set[i]->binding);
                            current_shader->_old_texture_bindings.push_back(std::move(current_shader->texture_bindings[key]));
                            cache_texture(it2->second[s]);
                            current_shader->texture_bindings[key].push_back(textures[it2->second[s]]);
                        }
                        break;
                    }
                }
                if(!has_value)
                    PLOGW<<"No value was set for image: "<< set[i]->name 
                         <<" of type: "<< set[i]->descriptor_type << " and count: "<< set[i]->count;
                continue;
            }
            for(int member_num = 0; member_num < set[i]->block.member_count; ++member_num) {
                const SpvReflectBlockVariable& member = set[i]->block.members[member_num];

                if(!member.name)continue;

                if(set[i]->descriptor_type == SPV_REFLECT_DESCRIPTOR_TYPE_STORAGE_BUFFER ||
                   set[i]->descriptor_type == SPV_REFLECT_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC) {
                        upload_storage_data(all_uniforms, member.type_description,
                                            set[i], size,
                                            member.offset, member.name);
                } else {
                    upload_uniform_data(all_uniforms, member.type_description,
                                        set[i], size,
                                        member.offset, member.name);
                }
            }
        }
    }
}

void Vulkan::set_shader(Argon::Renderable* state, VirtualResource& shader, Uniforms** uniforms, int size) {
    if(!state->material)return;
    shader_data &s = shaders[shader];
    s._device = _device->_device;
    s.FALLBACK_TEX = &FALLBACK_TEXTURE;
    s._last_frame=0;
    if(s.stages.empty())make_shader(shader);
    if(s.stages.empty()) {
        PLOGE << "Vulkan: Shader has no successfully compiled stages";
        return; //avoid giving the pipeline an empty shader array
    }
    current_shader=&s;
    current_shader->uniform_buffer._current_uniform_buffer = 0;

    set_uniforms(uniforms, size);
    Vulkan::state._current_shader = current_shader;
    s.object_address = (uint64_t)state;
}

void Vulkan::make_shader(VirtualResource& shader) {
    shader_data& s = shaders[shader];
    std::string shader_code = shader.get_data_as_string();

    std::vector<shader_stage_info> stages = parse_shader_stages(shader_code);
    if(stages.empty()) {
        PLOGE << "Vulkan: Shader: has no valid stages";
        return;
    }

    for(const auto& stage : stages) {
        ShaderBinary spv = compile_shader(shader_code,
                                          stage.shaderc_kind,
                                          std::string(stage.define),
                                          "a shader");

        if(spv.data.empty()) {
            PLOGE << "Vulkan: Shader stage " << stage.define << " failed to compile";
            continue;
        }

        if(!validate_shader(spv)) {
            PLOGE << "Vulkan: Shader stage " << stage.define << " is invalid";
            continue;
        }

        reflect_shader(spv, stage.vk_stage, s);

        VkShaderModule module = create_shader_module(spv);

        s.stages.push_back({
            module,
            stage.vk_stage
        });
    }

    
    for(int i = 0; i < s._layout_bindings_set.size(); ++i) {
        VkDescriptorSetLayoutCreateInfo layout_info = {
            .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
            .pNext = nullptr,
            .bindingCount = static_cast<uint32_t>(s._layout_bindings_set[i].size()),
            .pBindings = s._layout_bindings_set[i].data(),
        };
        VkDescriptorSetLayout layout;
        VkResult result = vkCreateDescriptorSetLayout(_device->_device, &layout_info, nullptr, &layout);
        if(result != VK_SUCCESS) {
            PLOGF << "Vulkan: Failed to create descriptor set layout";
            terminate_engine();
        } 
        s.desc_set_layouts.push_back(layout);
    } 

    VkPipelineLayoutCreateInfo pipe_layout_info {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
        .setLayoutCount = static_cast<uint32_t>(s.desc_set_layouts.size()),
        .pSetLayouts = s.desc_set_layouts.data(),
        .pushConstantRangeCount = 0,
        .pPushConstantRanges = nullptr, // consider implementing this in future
    };

    vkCreatePipelineLayout(_device->_device, &pipe_layout_info, nullptr, &s.pipeline_layout);
}

const std::map<std::string_view, Vulkan::shader_stage_info> Vulkan::shader_stage_map = {
    {
        "VERTEX",
        {
            "VERTEX_SHADER",
            shaderc_vertex_shader,
            VK_SHADER_STAGE_VERTEX_BIT
        }
    },
    {
        "TESSELLATION_CONTROL",
        {
            "TESSELLATION_CONTROL_SHADER",
            shaderc_tess_control_shader,
            VK_SHADER_STAGE_TESSELLATION_CONTROL_BIT
        }
    },
    {
        "TESSELLATION_EVALUATION",
        {
            "TESSELLATION_EVALUATION_SHADER",
            shaderc_tess_evaluation_shader,
            VK_SHADER_STAGE_TESSELLATION_EVALUATION_BIT
        }
    },
    {
        "GEOMETRY",
        {
            "GEOMETRY_SHADER",
            shaderc_geometry_shader,
            VK_SHADER_STAGE_GEOMETRY_BIT
        }
    },
    {
        "FRAGMENT",
        {
            "FRAGMENT_SHADER",
            shaderc_fragment_shader,
            VK_SHADER_STAGE_FRAGMENT_BIT
        }
    },
};


std::vector<Vulkan::shader_stage_info> Vulkan::parse_shader_stages(std::string& source) {
    //
    // #stages VERTEX TESSELLATION_CONTROL TESSELLATION_EVALUATION GEOMETRY FRAGMENT
    //
    // TODO: Raytracing
    // #stages RAYGEN MISS CLOSEST_HIT ANY_HIT INTERSECTION CALLABLE
    
    std::vector<shader_stage_info> stages;

    size_t i = 0;
    while((i = source.find("#stages", i)) != std::string::npos) {
        size_t stages_end = source.find("\n", i);

        if(stages_end == std::string::npos)stages_end = source.size();

        std::string_view line(
            source.data()+i,
            stages_end - i
        );

        std::string prefix = "#stages";

        line.remove_prefix(prefix.size());

        size_t pos = 0;

        while(pos<line.size()) {
            // skipping white space
            while(pos<line.size() &&
                  std::isspace(static_cast<unsigned char>(line[pos]))) {
                ++pos;
            }

            if(pos>=line.size()) {
                break;
            }

            const size_t begin = pos;

            while(pos<line.size() &&
                  !std::isspace(static_cast<unsigned char>(line[pos]))) {
                ++pos;
            }

            const std::string_view name = line.substr(begin, pos - begin);

            const auto it = shader_stage_map.find(name);

            if(it==shader_stage_map.end()) {
                PLOGE << "Vulkan: Unknown shader stage: " + std::string(name);
                continue;
            };
            
            if(std::find(stages.begin(), stages.end(), it->second) == stages.end())
                stages.push_back(it->second);
        }

        source.erase(i, stages_end-i);
    }

    return stages;
}

Vulkan::ShaderBinary Vulkan::compile_shader(const std::string& source,
                                            shaderc_shader_kind kind,
                                            const std::string& defines,
                                            const std::string& filename) {
    shaderc_compiler_t compiler = shaderc_compiler_initialize();

    if(!compiler) {
        PLOGF << "Vulkan: Failed to initialize shaderc";
        terminate_engine();
    }

    shaderc_compile_options_t options = shaderc_compile_options_initialize();

    if(!options) {
        shaderc_compiler_release(compiler);
        PLOGF << "Vulkan: Failed to initialize shaderc options";
        terminate_engine();
    }

    std::istringstream stream(defines);
    std::string define;

    while(stream >> define) {
        shaderc_compile_options_add_macro_definition(options, 
                                                     define.c_str(),
                                                     define.size(),
                                                     nullptr,
                                                     0);
    }

    shaderc_compilation_result_t result = shaderc_compile_into_spv(compiler, 
                                                                   source.c_str(),
                                                                   source.size(), 
                                                                   kind,
                                                                   filename.c_str(),
                                                                   "main",
                                                                   options);

    if(!result) {
        shaderc_compile_options_release(options);
        shaderc_compiler_release(compiler);

        PLOGE << "Vulkan: Failed to compile shader stage: " << defines;
        return {};
    }

    const auto status = shaderc_result_get_compilation_status(result);

    if(status != shaderc_compilation_status_success) {
        const char* error = shaderc_result_get_error_message(result);

        std::string message = error ? error : "Unknown shader compilation error";

        shaderc_result_release(result);
        shaderc_compile_options_release(options);
        shaderc_compiler_release(compiler);

        PLOGE << "Vulkan: Failed to compile shader stage: " << defines << "\n" << message;
        return {};
    }

    const size_t byte_size = shaderc_result_get_length(result);
    const char* bytes = shaderc_result_get_bytes(result);

    const size_t word_count = byte_size/sizeof(uint32_t);

    ShaderBinary binary;
    binary.data.resize(word_count);
    memcpy(binary.data.data(), bytes, byte_size);

    shaderc_result_release(result);
    shaderc_compile_options_release(options);
    shaderc_compiler_release(compiler);

    return binary;
}

VkShaderModule Vulkan::create_shader_module(const ShaderBinary& shader_code) {
    VkShaderModuleCreateInfo createInfo{
        .sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
        .codeSize = shader_code.data.size() * sizeof(uint32_t),
        .pCode = shader_code.data.data(),
    };

    VkShaderModule mod;
    VkResult result = vkCreateShaderModule(_device->_device, 
                                           &createInfo,
                                           nullptr,
                                           &mod);
    if(result != VK_SUCCESS) {
        PLOGF << "Vulkan: Failed to create shader module";
        terminate_engine();
    }

    return mod;
}

bool Vulkan::validate_shader(const ShaderBinary& shader_code) {
    const spv_context context = spvContextCreate(SPV_ENV_VULKAN_1_3);
    if(!context) {
        PLOGF << "Vulkan: failed to create SPIR-V context";
        terminate_engine();
    }

    spv_diagnostic diagnostic = nullptr;

    spv_result_t result = spvValidateBinary(context,
                                            shader_code.data.data(),
                                            shader_code.data.size(),
                                            &diagnostic);

    if(result != SPV_SUCCESS) {
        std::string message = diagnostic ? diagnostic->error : "Unkown error";
        PLOGE << "Vulkan: SPIR-V Validation failed with error: " << message;
    }

    if(diagnostic != nullptr)
        spvDiagnosticDestroy(diagnostic);

    spvContextDestroy(context);

    return result == SPV_SUCCESS;
}

void Vulkan::upload_uniform_data(Uniforms** all_uniforms, const SpvReflectTypeDescription* type_description,
                                 const SpvReflectDescriptorBinding* binding,
                                 size_t size, size_t offset, const char* name) {
    UniformType type;

    //translate type
    if(!type_description) {
        PLOGE << "Vulkan: Reflect type description of variable member was null; defaulting to float.";
        type=kUniformFloat; 
        return;
    }
    auto& numeric = type_description->traits.numeric;
    const bool is_int = numeric.scalar.signedness != 0 && 
                        (type_description->type_flags & SPV_REFLECT_TYPE_FLAG_INT);

    if(type_description->type_flags & SPV_REFLECT_TYPE_FLAG_MATRIX) {
        const auto& matrix = numeric.matrix;
        if(is_int) {
            switch(matrix.column_count) {
                case 2: type = kUniformIMat2x2; break;
                case 3: type = kUniformIMat3x3; break;
                case 4: type = kUniformIMat4x4; break;
                default:
                    PLOGE << "Vulkan: Unknown IMat type";
                    type = kUniformInt;
            }
        } else {
            switch(matrix.column_count) {
                case 2:
                    switch(matrix.row_count) {
                        case 2: type = kUniformFMat2x2; break;
                        case 3: type = kUniformFMat2x3; break;
                        case 4: type = kUniformFMat2x4; break;
                        default:
                            PLOGE << "Vulkan: Unknown FMat type";
                            type = kUniformFloat;
                    } break;
                case 3:
                    switch(matrix.row_count) {
                        case 2: type = kUniformFMat3x2; break;
                        case 3: type = kUniformFMat3x3; break;
                        case 4: type = kUniformFMat3x4; break;
                        default: 
                            PLOGE << "Vulkan: Unknown FMat type";
                            type = kUniformFloat;
                    } break;
                case 4:
                    switch(matrix.row_count) {
                        case 2: type = kUniformFMat4x2; break;
                        case 3: type = kUniformFMat4x3; break;
                        case 4: type = kUniformFMat4x4; break;
                        default:
                            PLOGE << "Vulkan: Unknown FMat type";
                            type = kUniformFloat;
                    } break;
            }
        }
    } else if(type_description->type_flags & SPV_REFLECT_TYPE_FLAG_VECTOR) {
        switch(numeric.vector.component_count) {
            case 2:
                type = is_int ? kUniformIVec2 : kUniformFVec2; break;
            case 3:
                type = is_int ? kUniformIVec3 : kUniformFVec3; break;
            case 4:
                type = is_int ? kUniformIVec4 : kUniformFVec4; break;
        }
    } else if(type_description->type_flags & SPV_REFLECT_TYPE_FLAG_INT) {
        type = kUniformInt;
    } else if(type_description->type_flags & SPV_REFLECT_TYPE_FLAG_FLOAT) {
        type = kUniformFloat;
    }
    bool found = false;
    for(int x = 0; x < size; ++x) {
        switch(type) {
            case kUniformFloat:
                found = upload_uniform_data_piece(all_uniforms[x]->f, binding->set, 
                                                  binding->binding, binding->block.size,
                                                  offset, name);
                break;
            case kUniformFVec2:
                found = upload_uniform_data_piece(all_uniforms[x]->f2, binding->set,
                                                  binding->binding, binding->block.size,
                                                  offset, name);
                break;
            case kUniformFVec3:
                found = upload_uniform_data_piece(all_uniforms[x]->f3, binding->set,
                                                  binding->binding, binding->block.size,
                                                  offset, name);
                break;
            case kUniformFVec4:
                found = upload_uniform_data_piece(all_uniforms[x]->f4, binding->set,
                                                  binding->binding, binding->block.size,
                                                  offset, name);
                break;
            case kUniformFMat2x2:
            case kUniformFMat2x3:
            case kUniformFMat2x4:
                found = upload_uniform_data_piece(all_uniforms[x]->mat2, binding->set,
                                                  binding->binding, binding->block.size,
                                                  offset, name);
                break;
            case kUniformFMat3x2:
            case kUniformFMat3x3:
            case kUniformFMat3x4:
                found = upload_uniform_data_piece(all_uniforms[x]->mat3, binding->set,
                                                  binding->binding, binding->block.size,
                                                  offset, name);
                break;
            case kUniformFMat4x2:
            case kUniformFMat4x3:
            case kUniformFMat4x4:
                found = upload_uniform_data_piece(all_uniforms[x]->mat4, binding->set,
                                                  binding->binding, binding->block.size,
                                                  offset, name);
                break;
            case kUniformInt:
                found = upload_uniform_data_piece(all_uniforms[x]->f, binding->set,
                                                  binding->binding, binding->block.size,
                                                  offset, name, true);
                break;
            case kUniformIVec2:
                found = upload_uniform_data_piece(all_uniforms[x]->f2, binding->set,
                                                  binding->binding, binding->block.size,
                                                  offset, name, true);
                break;
            case kUniformIVec3:
                found = upload_uniform_data_piece(all_uniforms[x]->f3, binding->set,
                                                  binding->binding, binding->block.size,
                                                  offset, name, true);
                break;
            case kUniformIVec4:
                found = upload_uniform_data_piece(all_uniforms[x]->f4, binding->set,
                                                  binding->binding, binding->block.size,
                                                  offset, name, true);
                break;
            default: 
                PLOGE<<std::hex<<"Shader uniform: " << name << " uses unknown uniform type, or it was a uint: "
                     <<type<<std::dec<< "\n Currently, uints are unsupported";
                found = false;
                break;
        }
        if(found)break;
    }
    if(!found) {
        PLOGW << "No value was set for uniform: " << name << " of type: " << type <<
        " and size " << binding->block.size;
    }
}

void Vulkan::upload_storage_data(Uniforms** all_uniforms, const SpvReflectTypeDescription* type_description,
                                 const SpvReflectDescriptorBinding* binding,
                                 size_t size, size_t offset, const char* name) {
    UniformType type;

    //translate type
    if(!type_description) {
        PLOGE << "Vulkan: Reflect type description of variable member was null; defaulting to float.";
        type=kUniformFloat; 
        return;
    }
    auto& numeric = type_description->traits.numeric;
    const bool is_int = numeric.scalar.signedness != 0;

    if(type_description->type_flags & SPV_REFLECT_TYPE_FLAG_MATRIX) {
        const auto& matrix = numeric.matrix;
        if(is_int) {
            switch(matrix.column_count) {
                case 2: type = kUniformIMat2x2; break;
                case 3: type = kUniformIMat3x3; break;
                case 4: type = kUniformIMat4x4; break;
                default:
                    PLOGE << "Vulkan: Unknown IMat type";
                    type = kUniformInt;
            }
        } else {
            switch(matrix.column_count) {
                case 2:
                    switch(matrix.row_count) {
                        case 2: type = kUniformFMat2x2; break;
                        case 3: type = kUniformFMat2x3; break;
                        case 4: type = kUniformFMat2x4; break;
                        default:
                            PLOGE << "Vulkan: Unknown FMat type";
                            type = kUniformFloat;
                    } break;
                case 3:
                    switch(matrix.row_count) {
                        case 2: type = kUniformFMat3x2; break;
                        case 3: type = kUniformFMat3x3; break;
                        case 4: type = kUniformFMat3x4; break;
                        default: 
                            PLOGE << "Vulkan: Unknown FMat type";
                            type = kUniformFloat;
                    } break;
                case 4:
                    switch(matrix.row_count) {
                        case 2: type = kUniformFMat4x2; break;
                        case 3: type = kUniformFMat4x3; break;
                        case 4: type = kUniformFMat4x4; break;
                        default:
                            PLOGE << "Vulkan: Unknown FMat type";
                            type = kUniformFloat;
                    } break;
            }
        }
    } else if(type_description->type_flags & SPV_REFLECT_TYPE_FLAG_VECTOR) {
        switch(numeric.vector.component_count) {
            case 2:
                type = is_int ? kUniformIVec2 : kUniformFVec2; break;
            case 3:
                type = is_int ? kUniformIVec3 : kUniformFVec3; break;
            case 4:
                type = is_int ? kUniformIVec4 : kUniformFVec4; break;
        }
    } else if(type_description->type_flags & SPV_REFLECT_TYPE_FLAG_INT) {
        type = kUniformInt;
    } else if(type_description->type_flags & SPV_REFLECT_TYPE_FLAG_FLOAT) {
        type = kUniformFloat;
    }
    bool found = false;
    for(int x = 0; x < size; ++x) {
        found = false;
        switch(type) {
            case kUniformFloat:
                found = upload_storage_data_piece(all_uniforms[x]->f, binding->set, 
                                                  binding->binding, binding->block.size,
                                                  offset, name);
                break;
            case kUniformFVec2:
                found = upload_storage_data_piece(all_uniforms[x]->f2, binding->set,
                                                  binding->binding, binding->block.size,
                                                  offset, name);
                break;
            case kUniformFVec3:
                found = upload_storage_data_piece(all_uniforms[x]->f3, binding->set,
                                                  binding->binding, binding->block.size,
                                                  offset, name);
                break;
            case kUniformFVec4:
                found = upload_storage_data_piece(all_uniforms[x]->f4, binding->set,
                                                  binding->binding, binding->block.size,
                                                  offset, name);
                break;
            case kUniformFMat2x2:
            case kUniformFMat2x3:
            case kUniformFMat2x4:
                found = upload_storage_data_piece(all_uniforms[x]->mat2, binding->set,
                                                  binding->binding, binding->block.size,
                                                  offset, name);
                break;
            case kUniformFMat3x2:
            case kUniformFMat3x3:
            case kUniformFMat3x4:
                found = upload_storage_data_piece(all_uniforms[x]->mat3, binding->set,
                                                  binding->binding, binding->block.size,
                                                  offset, name);
                break;
            case kUniformFMat4x2:
            case kUniformFMat4x3:
            case kUniformFMat4x4:
                found = upload_storage_data_piece(all_uniforms[x]->mat4, binding->set,
                                                  binding->binding, binding->block.size,
                                                  offset, name);
                break;
            case kUniformInt:
                found = upload_storage_data_piece(all_uniforms[x]->f, binding->set, 
                                                  binding->binding, binding->block.size,
                                                  offset, name, true);
                break;
            case kUniformIVec2:
                found = upload_storage_data_piece(all_uniforms[x]->f2, binding->set,
                                                  binding->binding, binding->block.size,
                                                  offset, name, true);
                break;
            case kUniformIVec3:
                found = upload_storage_data_piece(all_uniforms[x]->f3, binding->set,
                                                  binding->binding, binding->block.size,
                                                  offset, name, true);
                break;
            case kUniformIVec4:
                found = upload_storage_data_piece(all_uniforms[x]->f4, binding->set,
                                                  binding->binding, binding->block.size,
                                                  offset, name, true);
                break;
            default: 
                PLOGE<<std::hex<<"Shader storage uniform: " << name << " uses unknown uniform type, or it was a uint: "
                     <<type<<std::dec<< "\n Currently, uints are unsupported";
                found = true;
                break;
        }
        if(found)break;
    }
    if(!found) {
        PLOGW << "No value was set for storage uniform: " << name << " of type: " << type <<
        " and size " << binding->block.size;
    }
}

void Vulkan::unwrap_reflected_arrays(Uniforms** all_uniforms,
                                     const SpvReflectTypeDescription* type_description,
                                     const SpvReflectDescriptorBinding* binding,
                                     uint32_t dimension,
                                     uint32_t size,
                                     uint32_t offset,
                                     const std::string& name) {
    const auto& array = type_description->traits.array;

    for(int i = 0; i < array.dims[dimension]; ++i) {
        std::string element_name = name + "[" + std::to_string(i) + "]";
        uint32_t element_offset = offset + i*array.stride;
        if(array.dims_count > dimension + 1) {
            unwrap_reflected_arrays(all_uniforms, type_description, binding,
                                    dimension+1, size, element_offset, element_name);
        } else {
            size_t element_count = 0;
            for(int x = 0; x < array.dims_count; ++x) {
                element_count += array.dims[x];
            }
            upload_uniform_data(all_uniforms, type_description, binding,
                                size/element_count, element_offset, element_name.c_str());
        }
    }
}

void Vulkan::unwrap_reflected_storage_arrays(Uniforms** all_uniforms,
                                             const SpvReflectTypeDescription* type_description,
                                             const SpvReflectDescriptorBinding* binding,
                                             uint32_t dimension,
                                             uint32_t size,
                                             uint32_t offset,
                                             const std::string& name) {
    const auto& array = type_description->traits.array;

    for(int i = 0; i < array.dims[dimension]; ++i) {
        std::string element_name = name + "[" + std::to_string(i) + "]";
        uint32_t element_offset = offset + i*array.stride;
        if(array.dims_count > dimension + 1) {
            unwrap_reflected_storage_arrays(all_uniforms, type_description, binding,
                                    dimension+1, size, element_offset, element_name);
        } else {
            size_t element_count = 0;
            for(int x = 0; x < array.dims_count; ++x) {
                element_count += array.dims[x];
            }
            upload_storage_data(all_uniforms, type_description, binding,
                                size/element_count, element_offset, element_name.c_str());
        }
    }
}

void Vulkan::reflect_shader(ShaderBinary& shader_code, VkShaderStageFlagBits stage, shader_data& data) {

    auto module = std::make_unique<SpvReflectShaderModule>();

    SpvReflectResult result = spvReflectCreateShaderModule(shader_code.data.size()*sizeof(uint32_t),
                                                           shader_code.data.data(),
                                                           module.get());
    if(result != SPV_REFLECT_RESULT_SUCCESS) {
        PLOGE << "Vulkan: Failed to reflect over shader";
        return;
    }

    data.reflection_initialized = true;
    
    /*
    * attribs
    * */ {
        uint32_t count = 0;

        spvReflectEnumerateInputVariables(module.get(), &count, nullptr);

        std::vector<SpvReflectInterfaceVariable*> vars(count);

        spvReflectEnumerateInputVariables(module.get(), &count, vars.data());

        for(auto* var : vars) {
            if(var->decoration_flags & SPV_REFLECT_DECORATION_BUILT_IN)continue;
            if(!var->name)continue;
            data.attribs[StringIntern(var->name)] = var->location;
        }
    }

    /*
    * uniforms
    * */ {
        uint32_t count = 0;

        spvReflectEnumerateDescriptorSets(module.get(), &count, nullptr);

        std::vector<SpvReflectDescriptorSet*> sets(count);

        spvReflectEnumerateDescriptorSets(module.get(), &count, sets.data());

        std::vector<std::vector<VkDescriptorSetLayoutBinding>> layout_bindings_set;
        layout_bindings_set.reserve(sets.size());

        for(int i = 0; i < sets.size(); ++i) {
            std::vector<SpvReflectDescriptorBinding*> reflected_bindings(sets[i]->bindings,
                                                                         sets[i]->bindings+sets[i]->binding_count);
            std::vector<VkDescriptorSetLayoutBinding> layout_bindings;
            layout_bindings.reserve(sets[i]->binding_count);

            bool skip_merge = false;
            if(i >= data._reflected_sets.size()) {
                data._reflected_sets.push_back(reflected_bindings);
                skip_merge = true;
            }
            for(uint32_t x = 0; x < sets[i]->binding_count; ++x) {
                VkDescriptorSetLayoutBinding layout_binding;
                auto* binding = sets[i]->bindings[x];

                VkDescriptorType type;

                switch(binding->descriptor_type) {
                    case SPV_REFLECT_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC:
                    case SPV_REFLECT_DESCRIPTOR_TYPE_UNIFORM_BUFFER:
                        type = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC;
                        break;
                    case SPV_REFLECT_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC:
                    case SPV_REFLECT_DESCRIPTOR_TYPE_STORAGE_BUFFER:
                        type = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC;
                        break;
                    case SPV_REFLECT_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER:
                        type = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
                        break;
                    case SPV_REFLECT_DESCRIPTOR_TYPE_SAMPLED_IMAGE:
                        type = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
                        break;
                    case SPV_REFLECT_DESCRIPTOR_TYPE_STORAGE_IMAGE:
                        type = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
                        break;
                    case SPV_REFLECT_DESCRIPTOR_TYPE_SAMPLER:
                        type = VK_DESCRIPTOR_TYPE_SAMPLER;
                        break;
                    default:
                        type = VK_DESCRIPTOR_TYPE_MAX_ENUM;
                        PLOGE << "Vulkan: Descriptor type unknown";
                        break;
                }

                layout_bindings.push_back({
                    .binding = binding->binding,
                    .descriptorType = type,
                    .descriptorCount = binding->count,
                    .stageFlags = (unsigned int)stage,
                    .pImmutableSamplers = nullptr,
                });

                auto it = std::find_if(
                    data._desc_pool_sizes.begin(),
                    data._desc_pool_sizes.end(),
                    [&](const VkDescriptorPoolSize& size) {
                        return size.type == type;
                    }
                );

                if (it == data._desc_pool_sizes.end()) {
                    data._desc_pool_sizes.push_back({
                        .type = type,
                        .descriptorCount = binding->count
                    });
                } else {
                    it->descriptorCount += binding->count;
                }

                if(!skip_merge) {
                    bool found = false;
                    for(auto _binding : data._reflected_sets[i]) {
                        if(_binding->binding == binding->binding) {
                            if(_binding->descriptor_type != binding->descriptor_type) {
                                PLOGE << "Vulkan: Shader binding collides";
                            }
                            found = true;
                            break;
                        }
                    }
                    if(found) continue;

                    data._reflected_sets[i].push_back(binding);
                }                
            }
            layout_bindings_set.push_back(layout_bindings);
        }

        for(int i = 0; i < layout_bindings_set.size(); ++i) {
            if(i >= data._layout_bindings_set.size()) {
                data._layout_bindings_set.push_back(layout_bindings_set[i]);
            } else {
                for(auto& binding : layout_bindings_set[i]) {
                    bool found = false;
                    for(auto& _binding : data._layout_bindings_set[i]) {
                        if(_binding.binding == binding.binding) {
                            if(_binding.descriptorType != binding.descriptorType) {
                                PLOGE << "Vulkan: Shader binding: " << binding.binding << " collision between stages: "
                                      << binding.stageFlags << " and " << _binding.stageFlags;
                            }
                            found = true;
                            _binding.stageFlags |= binding.stageFlags;
                            break;
                        }
                    }
                    if(found)continue;
                    
                    data._layout_bindings_set[i].push_back(binding);
                } 
            }
        }

        data.reflection_modules.push_back(std::move(module));
    }
}

void Vulkan::pre_draw() {
    if(!_command_pool->render_pass_active) {
        VkRect2D rect{
            .extent = _device->_extent,
        };
        _command_pool->begin_render_pass(_cmd_buffers[_current_frame], _render_pass->_render_pass,
                                         _render_pass->framebuffers[_image_index], rect,
                                         {state._current_clear_value, state._current_clear_value});

    }
}

void Vulkan::post_draw() {
    if(_command_pool->render_pass_active) {
        _command_pool->end_render_pass(_cmd_buffers[_current_frame]);
    }
}

void Vulkan::clear(bool color, bool depth, bool stencil) {
    // since there is no way to specify which image needs to be cleared with this function, it is left blank
    // as clearing is automatically performed at the start of a render pass
}

void Vulkan::cache_texture(VirtualResource tex) {
    PLOGI << "caching texture";
    VirtualResourceImage* image = tex.get_data<VirtualResourceImage*>();
    if(image){
        RealTexFormat format;
        format.set_format(image->get_format());
        std::shared_ptr<TexturePrim> p = std::make_shared<TexturePrim>();
        textures[tex] = p;
        p->_last_frame = 0;
        bool realloc = p->_width!=image->get_width()||p->_height!=image->get_height();
        if(realloc) {
            PLOGI << "Creating image in TexturePrim: " << &p;
            p->create_image(_device->_device, _device->_physical_device,
                       image->get_width(), image->get_height(), format);
        }

        if(p->_update_id!=image->update_id()||realloc) {
            if(!realloc) {
                p->_device = _device->_device;
                p->_physical_device = _device->_physical_device;
            }
            PLOGI << "Uploading image data in TexturePrim: " << &p;
            p->upload_data(_cmd_buffers[_current_frame], image->get_image_data(), 0, _sync->_frame_sync_objects[_current_frame].in_flight_fence);
            p->_update_id = image->update_id();
        }
    } else {
        PLOGE << tex.get_path_string() << " is not a valid texture.";
    }
}

void Vulkan::cache_array(std::shared_ptr<VertexArray> array) {
    vert_data &d = vertex_arrays[array]; // default constructs the array, if it doesn't already exist
    d._last_frame = 0;
    if(d.vert_buffer._buffer == VK_NULL_HANDLE){
        d.buff_size = 0;
        d.update_id = array->update_id-1;
    }
    if(d.update_id!=array->update_id){
        d.buff_size = array->vertex_count()*array->stride;
        d.vertices = array->vertex_count();
        d.index_size = array->index_data.size()*2;
        d.update_id = array->update_id;

        if(d.vert_buffer._buffer == VK_NULL_HANDLE || d.buff_size != d.vert_buffer._size) {
            d.vert_buffer = Buffer::create_vertex_buffer(_device->_device, 
                                                         _device->_physical_device,
                                                         _command_pool->_command_pool, 
                                                         _device->_graphicsQ, array);
        } else {
            Buffer::update_vertex_buffer(d.vert_buffer, _device->_device,
                                         _device->_physical_device, 
                                         _command_pool->_command_pool,
                                         _device->_graphicsQ, array);
        }

        if(d.index_buffer._buffer == VK_NULL_HANDLE || d.index_buffer._size != d.index_size) {
            d.index_buffer = Buffer::create_index_buffer(_device->_device, _device->_physical_device, 
                                               _command_pool->_command_pool,
                                               _device->_graphicsQ, array);
        } else {
            Buffer::update_index_buffer(d.index_buffer, _device->_device,
                                        _device->_physical_device,
                                        _command_pool->_command_pool,
                                        _device->_graphicsQ, array);
        }
    }
}

void Vulkan::cache_material(Material& material,const VirtualResource& shader) {
    // does nothing. . .
}

}

#endif
