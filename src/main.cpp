#define GLFW_INCLUDE_VULKAN
#include <GLFW/glfw3.h>
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>
#include <imgui.h>
#include <imgui_impl_glfw.h>
#include <imgui_impl_vulkan.h>
#define STB_IMAGE_IMPLEMENTATION
#include "stb_image.h"

#include <cstdio>
#include <cassert>

#include "arena.h"
#include "base.h"
#include "camera.h"

using glm::mat4;
using glm::vec4;
using glm::vec3;
using glm::vec2;

i32 window_width    = 1600;
i32 window_height   = 900;
f32 delta_time      = 0.0f;
f32 last_frame      = 0.0f;
f32 last_x          = window_width / 2.0f;
f32 last_y          = window_height / 2.0f;
bool first_mouse    = true;

Arena* arena;
Camera camera;

const u32 max_frames_in_flight      =  2;
const u32 max_queue_family_count    = 16;
const u32 max_physical_device_count = 16;
const u32 max_swapchain_image_count = 16;

struct ShaderDataBuffer {
    VkBuffer        buffer      = VK_NULL_HANDLE;
    VkDeviceMemory  memory      = VK_NULL_HANDLE;
    VkDeviceAddress address     = 0;
    void*           mappedPtr   = nullptr;
};

struct Texture {
    VkImage         image       = VK_NULL_HANDLE;
    VkImageView     imageView   = VK_NULL_HANDLE;
    VkSampler       sampler     = VK_NULL_HANDLE;
    VkDeviceMemory  memory      = VK_NULL_HANDLE;
};

struct ShaderData {
    mat4 projection;
    mat4 view;
    mat4 model;
    vec4 lightPos = { 5.0f, 10.0f, 5.0f, 0.0f };
};

struct Vertex {
    vec3 pos;
    vec3 normal;
    vec2 uv;
};

void process_input(GLFWwindow *window);
void mouse_callback(GLFWwindow* window, double xpos, double ypos);
void load_obj_file(const char* filename, Array* vertices, Array* indices);
void create_shader_module(VkDevice device, const char* spirv_filename, VkShaderModule* shader_module);
u32 get_mem_type_index(VkPhysicalDevice physicalDevice, VkMemoryRequirements memReq, VkMemoryPropertyFlags flags);

int main() {
    arena = arena_create(8 * GB);

    // initialize GLFW

    GLFWwindow* window;
    {
        glfwInit();
        glfwWindowHint(GLFW_CLIENT_API, GLFW_NO_API);
        glfwWindowHint(GLFW_RESIZABLE, GLFW_FALSE);
        window = glfwCreateWindow(window_width, window_height, "model loader", nullptr, nullptr);
        if (window == nullptr) {
            fprintf(stderr, "Failed to create window");
            return 1;
        }
        glfwSetCursorPosCallback(window, mouse_callback);
        glfwSetInputMode(window, GLFW_CURSOR, GLFW_CURSOR_DISABLED);    
    }

    // initialize Vulkan

    VkInstance          instance        = VK_NULL_HANDLE;
    VkPhysicalDevice    physical_device = VK_NULL_HANDLE;
    VkQueue             queue           = VK_NULL_HANDLE;
    VkDevice            device          = VK_NULL_HANDLE;
    u32 queue_family = 0;

    {
        // create instance

        VkApplicationInfo app_info = {
            .sType              = VK_STRUCTURE_TYPE_APPLICATION_INFO,
            .pApplicationName   = "modl",
            .apiVersion         = VK_API_VERSION_1_3
        };
        u32 glfw_ext_count = 0;
        const char** glfw_exts = glfwGetRequiredInstanceExtensions(&glfw_ext_count);
        VkInstanceCreateInfo instance_info = {
            .sType                      = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO,
            .pApplicationInfo           = &app_info,
            .enabledExtensionCount      = glfw_ext_count,
            .ppEnabledExtensionNames    = glfw_exts
        };
        VK_CHECK(vkCreateInstance(&instance_info, nullptr, &instance));

        // pick physical device

        u32 physical_device_count = 0;
        VkPhysicalDevice physical_devices[max_physical_device_count];
        VK_CHECK(vkEnumeratePhysicalDevices(instance, &physical_device_count, nullptr));
        VK_CHECK(vkEnumeratePhysicalDevices(instance, &physical_device_count, physical_devices));
        VkPhysicalDeviceProperties2 physical_device_properties = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2 };
        for (u32 i = 0; i < physical_device_count; i++) {
            vkGetPhysicalDeviceProperties2(physical_devices[i], &physical_device_properties);
            if (physical_device_properties.properties.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU) {
                physical_device = physical_devices[i];
                printf("Selected physical device: %s\n", physical_device_properties.properties.deviceName);
                break;
            }
        }
        assert(physical_device != VK_NULL_HANDLE);

        // select queue family

        u32 queue_family_count = 0;
        VkQueueFamilyProperties queue_families[max_queue_family_count];
        vkGetPhysicalDeviceQueueFamilyProperties(physical_device, &queue_family_count, nullptr);
        vkGetPhysicalDeviceQueueFamilyProperties(physical_device, &queue_family_count, queue_families);

        for (u32 i = 0; i < queue_family_count; i++) {
            if ((queue_families[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) && glfwGetPhysicalDevicePresentationSupport(instance, physical_device, i)) {
                queue_family = i;
                break;
            }
        }
        const float qf_priorities = { 1.0f };
        VkDeviceQueueCreateInfo queue_info = {
            .sType              = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,
            .queueFamilyIndex   = queue_family,
            .queueCount         = 1,
            .pQueuePriorities   = &qf_priorities
        };

        // configure device extensions and features

        const char* device_exts[1] = { VK_KHR_SWAPCHAIN_EXTENSION_NAME };
        VkPhysicalDeviceVulkan12Features enabled_vk12_features = {
            .sType                                      = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES,
            .descriptorIndexing                         = true,
            .shaderSampledImageArrayNonUniformIndexing  = true,
            .descriptorBindingVariableDescriptorCount   = true,
            .runtimeDescriptorArray                     = true,
            .bufferDeviceAddress                        = true
        };
        VkPhysicalDeviceVulkan13Features enabled_vk13_features = {
            .sType              = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES,
            .pNext              = &enabled_vk12_features,
            .synchronization2   = true,
            .dynamicRendering   = true,
        };
        VkPhysicalDeviceFeatures enabled_vk10_features = {
            .samplerAnisotropy = VK_TRUE
        };

        // create logical device

        VkDeviceCreateInfo deviceCI = {
            .sType                      = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,
            .pNext                      = &enabled_vk13_features,
            .queueCreateInfoCount       = 1,
            .pQueueCreateInfos          = &queue_info,
            .enabledExtensionCount      = 1,
            .ppEnabledExtensionNames    = device_exts,
            .pEnabledFeatures           = &enabled_vk10_features
        };
        VK_CHECK(vkCreateDevice(physical_device, &deviceCI, nullptr, &device));
        vkGetDeviceQueue(device, queue_family, 0, &queue);   
    }

    // create surface, swapchain and swapchain images, swapchain image views

    const VkFormat  image_format    = VK_FORMAT_B8G8R8A8_SRGB;
    VkSurfaceKHR    surface         = VK_NULL_HANDLE;
    VkSwapchainKHR  swapchain       = VK_NULL_HANDLE;
    VkImage         swapchain_images[max_swapchain_image_count];
    VkImageView     swapchain_imageviews[max_swapchain_image_count];
    u32 swapchain_image_count = 0;

    {
        VK_CHECK(glfwCreateWindowSurface(instance, window, nullptr, &surface));
        VkSurfaceCapabilitiesKHR surface_caps = {};
        VK_CHECK(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(physical_device, surface, &surface_caps));

        VkExtent2D swapchain_extent = surface_caps.currentExtent;
        if (surface_caps.currentExtent.width == 0xFFFFFFFF) {
            swapchain_extent = { .width = (u32)window_width, .height = (u32)window_height };
        }
        
        VkSwapchainCreateInfoKHR swapchain_info = {
            .sType              = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR,
            .surface            = surface,
            .minImageCount      = surface_caps.minImageCount,
            .imageFormat        = image_format,
            .imageColorSpace    = VK_COLORSPACE_SRGB_NONLINEAR_KHR,
            .imageExtent        = { .width = swapchain_extent.width, .height = swapchain_extent.height },
            .imageArrayLayers   = 1,
            .imageUsage         = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT,
            .preTransform       = VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR,
            .compositeAlpha     = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR,
            .presentMode        = VK_PRESENT_MODE_FIFO_KHR
        };
        VK_CHECK(vkCreateSwapchainKHR(device, &swapchain_info, nullptr, &swapchain));
        VK_CHECK(vkGetSwapchainImagesKHR(device, swapchain, &swapchain_image_count, nullptr));
        VK_CHECK(vkGetSwapchainImagesKHR(device, swapchain, &swapchain_image_count, swapchain_images));

        for (u32 i = 0; i < swapchain_image_count; i++) {
            VkImageViewCreateInfo imageview_info = {
                .sType              = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
                .image              = swapchain_images[i],
                .viewType           = VK_IMAGE_VIEW_TYPE_2D,
                .format             = image_format,
                .subresourceRange   = { .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT, .levelCount = 1, .layerCount = 1 }
            };
            VK_CHECK(vkCreateImageView(device, &imageview_info, nullptr, &swapchain_imageviews[i]));
        }
    }

    // create depth attachment

    VkImage         depth_image         = VK_NULL_HANDLE;
    VkImageView     depth_imageview     = VK_NULL_HANDLE;
    VkDeviceMemory  depth_image_mem     = VK_NULL_HANDLE;
    VkFormat        depth_format_list[] = { VK_FORMAT_D32_SFLOAT_S8_UINT, VK_FORMAT_D24_UNORM_S8_UINT };
    VkFormat        depth_format        = VK_FORMAT_UNDEFINED;

    {
        for (u32 i = 0; i < 2; i++) {
            VkFormatProperties2 format_properties = { .sType = VK_STRUCTURE_TYPE_FORMAT_PROPERTIES_2 };
            vkGetPhysicalDeviceFormatProperties2(physical_device, depth_format_list[i], &format_properties);
            if (format_properties.formatProperties.optimalTilingFeatures & VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT) {
                depth_format = depth_format_list[i];
                break;
            }
        }

        VkImageCreateInfo depth_image_info = {
            .sType          = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
            .imageType      = VK_IMAGE_TYPE_2D,
            .format         = depth_format,
            .extent         = { .width = (u32)window_width, .height = (u32)window_height, .depth = 1 },
            .mipLevels      = 1,
            .arrayLayers    = 1,
            .samples        = VK_SAMPLE_COUNT_1_BIT,
            .tiling         = VK_IMAGE_TILING_OPTIMAL,
            .usage          = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT,
            .initialLayout  = VK_IMAGE_LAYOUT_UNDEFINED,
        };
        
        VK_CHECK(vkCreateImage(device, &depth_image_info, nullptr, &depth_image));

        VkMemoryRequirements mem_req;
        vkGetImageMemoryRequirements(device, depth_image, &mem_req);
        u32 mem_type_index = get_mem_type_index(physical_device, mem_req, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);

        VkMemoryAllocateInfo depth_alloc_info = {
            .sType              = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
            .allocationSize     = mem_req.size,
            .memoryTypeIndex    = mem_type_index
        };
        VK_CHECK(vkAllocateMemory(device, &depth_alloc_info, nullptr, &depth_image_mem));
        VK_CHECK(vkBindImageMemory(device, depth_image, depth_image_mem, 0));

        VkImageViewCreateInfo depth_imageview_info = {
            .sType              = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
            .image              = depth_image,
            .viewType           = VK_IMAGE_VIEW_TYPE_2D,
            .format             = depth_format,
            .subresourceRange   = { .aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT, .levelCount = 1, .layerCount = 1 }
        };
        VK_CHECK(vkCreateImageView(device, &depth_imageview_info, nullptr, &depth_imageview));
    }

    // load obj file

    Array           verts           = {};
    Array           indices         = {};
    VkBuffer        buffer          = VK_NULL_HANDLE;
    VkDeviceMemory  buffer_mem      = VK_NULL_HANDLE;
    VkDeviceSize    vbuffer_size    = 0;
    VkDeviceSize    ibuffer_size    = 0;

    {
        array_init(&verts, 8 * GB, sizeof(Vertex), alignof(Vertex));
        array_init(&indices, 8 * GB, sizeof(u32), alignof(u32));
        
        load_obj_file("assets/astronaut/astronaut-in-spacesuit.obj", &verts, &indices);
        
        vbuffer_size = sizeof(Vertex) * verts.count;
        ibuffer_size = sizeof(u32) * indices.count;
        VkBufferCreateInfo buffer_info = {
            .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
            .size = vbuffer_size + ibuffer_size,
            .usage = VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT
        };
        
        VK_CHECK(vkCreateBuffer(device, &buffer_info, nullptr, &buffer));
        VkMemoryRequirements mem_req;
        vkGetBufferMemoryRequirements(device, buffer, &mem_req);
        
        VkMemoryPropertyFlags mem_flags = (VK_MEMORY_PROPERTY_HOST_COHERENT_BIT | VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        u32 mem_type_index = get_mem_type_index(physical_device, mem_req, mem_flags);
        
        VkMemoryAllocateInfo buffer_alloc_info = {
            .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
            .allocationSize = mem_req.size,
            .memoryTypeIndex = mem_type_index
        };
        VK_CHECK(vkAllocateMemory(device, &buffer_alloc_info, nullptr, &buffer_mem));
        VK_CHECK(vkBindBufferMemory(device, buffer, buffer_mem, 0));
        
        void* mapped_data = nullptr;
        VK_CHECK(vkMapMemory(device, buffer_mem, 0, mem_req.size, 0, &mapped_data));
        assert(verts.stride == sizeof(Vertex));
        memcpy(mapped_data, verts.data, (u64)vbuffer_size);
        assert(indices.stride == sizeof(u32));
        u8* index_dst = (u8*)mapped_data + vbuffer_size;
        memcpy(index_dst, indices.data, (u64)ibuffer_size);
        vkUnmapMemory(device, buffer_mem);    
    }

    
    
    // create shader data buffers

    ShaderDataBuffer shader_data_buffers[max_frames_in_flight];

    {
        for (u32 i = 0; i < max_frames_in_flight; i++) {
            VkBufferCreateInfo buffer_info = {
                .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
                .size  = sizeof(ShaderData),
                .usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT
            };
            VK_CHECK(vkCreateBuffer(device, &buffer_info, nullptr, &shader_data_buffers[i].buffer));

            VkMemoryRequirements mem_req;
            vkGetBufferMemoryRequirements(device, shader_data_buffers[i].buffer, &mem_req);
            u32 mem_type_index = get_mem_type_index(physical_device, mem_req, VK_MEMORY_PROPERTY_HOST_COHERENT_BIT | VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT);

            VkMemoryAllocateFlagsInfo alloc_flags = {
                .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_FLAGS_INFO,
                .flags = VK_MEMORY_ALLOCATE_DEVICE_ADDRESS_BIT
            };
            VkMemoryAllocateInfo alloc_info = {
                .sType              = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
                .pNext              = &alloc_flags,
                .allocationSize     = mem_req.size,
                .memoryTypeIndex    = mem_type_index
            };
            VK_CHECK(vkAllocateMemory(device, &alloc_info, nullptr, &shader_data_buffers[i].memory));
            VK_CHECK(vkBindBufferMemory(device, shader_data_buffers[i].buffer, shader_data_buffers[i].memory, 0));
            VK_CHECK(vkMapMemory(device, shader_data_buffers[i].memory, 0, sizeof(ShaderData), 0, &shader_data_buffers[i].mappedPtr));

            VkBufferDeviceAddressInfo address_info = {
                .sType = VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO,
                .buffer = shader_data_buffers[i].buffer
            };
            shader_data_buffers[i].address = vkGetBufferDeviceAddress(device, &address_info);
        }        
    }


    // create sync objects

    VkFence     fences[max_frames_in_flight];
    VkSemaphore image_acquired_semaphores[max_frames_in_flight];
    VkSemaphore render_complete_semaphores[max_swapchain_image_count];
    
    {
        VkSemaphoreCreateInfo semaphore_info = {
            .sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO,
        };
        VkFenceCreateInfo fence_info = {
            .sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO,
            .flags = VK_FENCE_CREATE_SIGNALED_BIT
        };
        for (u32 i = 0; i < max_frames_in_flight; i++) {
            VK_CHECK(vkCreateFence(device, &fence_info, nullptr, &fences[i]));
            VK_CHECK(vkCreateSemaphore(device, &semaphore_info, nullptr, &image_acquired_semaphores[i]));
        }
        for (u32 i = 0; i < swapchain_image_count; i++) {
            VK_CHECK(vkCreateSemaphore(device, &semaphore_info, nullptr, &render_complete_semaphores[i]));
        }
    }

    
    // create command pool and allocate command buffers

    VkCommandPool   command_pool;
    VkCommandBuffer command_buffers[max_frames_in_flight];

    {
        VkCommandPoolCreateInfo command_pool_info = {
            .sType              = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
            .flags              = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT,
            .queueFamilyIndex   = queue_family
        };
        VK_CHECK(vkCreateCommandPool(device, &command_pool_info, nullptr, &command_pool));

        VkCommandBufferAllocateInfo cb_alloc_info = {
            .sType              = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
            .commandPool        = command_pool,
            .commandBufferCount = max_frames_in_flight
        };
        VK_CHECK(vkAllocateCommandBuffers(device, &cb_alloc_info, command_buffers));        
    }
    

    // load texture

    Texture tex;

    {
        int img_width, img_height, img_channels;
        stbi_uc* img_data = stbi_load("assets/astronaut/Image_0.jpg", &img_width, &img_height, &img_channels, STBI_rgb_alpha);
        if (img_data == nullptr) {
            printf("%s", stbi_failure_reason());
            return 1;
        }
        VkDeviceSize img_size = (VkDeviceSize)(img_width * img_height * 4);

        // create staging buffer

        VkBuffer img_src_buffer;
        VkBufferCreateInfo img_src_buffer_info = {
            .sType  = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
            .size   = img_size,
            .usage  = VK_BUFFER_USAGE_TRANSFER_SRC_BIT
        };
        VK_CHECK(vkCreateBuffer(device, &img_src_buffer_info, nullptr, &img_src_buffer));
        VkMemoryRequirements mem_req;
        vkGetBufferMemoryRequirements(device, img_src_buffer, &mem_req);
        u32 mem_type_index = get_mem_type_index(physical_device, mem_req, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
        VkDeviceMemory img_src_mem;
        VkMemoryAllocateInfo img_src_alloc = {
            .sType              = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
            .allocationSize     = mem_req.size,
            .memoryTypeIndex    = mem_type_index
        };

        void* img_mapped_data;
        VK_CHECK(vkAllocateMemory(device, &img_src_alloc, nullptr, &img_src_mem));
        VK_CHECK(vkBindBufferMemory(device, img_src_buffer, img_src_mem, 0));
        VK_CHECK(vkMapMemory(device, img_src_mem, 0, mem_req.size, 0, &img_mapped_data));
        memcpy(img_mapped_data, img_data, img_size);

        // create texture

        VkImageCreateInfo tex_info = {
            .sType          = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
            .imageType      = VK_IMAGE_TYPE_2D,
            .format         = VK_FORMAT_R8G8B8A8_SRGB,
            .extent         = { .width = (u32)img_width, .height = (u32)img_height, .depth = 1 },
            .mipLevels      = 1,
            .arrayLayers    = 1,
            .samples        = VK_SAMPLE_COUNT_1_BIT,
            .tiling         = VK_IMAGE_TILING_OPTIMAL,
            .usage          = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
            .sharingMode    = VK_SHARING_MODE_EXCLUSIVE,
            .initialLayout  = VK_IMAGE_LAYOUT_UNDEFINED
        };
        VK_CHECK(vkCreateImage(device, &tex_info, nullptr, &tex.image));
        vkGetImageMemoryRequirements(device, tex.image, &mem_req);
        mem_type_index = get_mem_type_index(physical_device, mem_req, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        VkMemoryAllocateInfo texAI = {
            .sType              = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
            .allocationSize     = mem_req.size,
            .memoryTypeIndex    = mem_type_index
        };
        VK_CHECK(vkAllocateMemory(device, &texAI, nullptr, &tex.memory));
        VK_CHECK(vkBindImageMemory(device, tex.image, tex.memory, 0));

        // create texture imageview

        VkImageViewCreateInfo texview_info = {
            .sType      = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
            .image      = tex.image,
            .viewType   = VK_IMAGE_VIEW_TYPE_2D,
            .format     = VK_FORMAT_R8G8B8A8_SRGB,
            .subresourceRange = {
                .aspectMask     = VK_IMAGE_ASPECT_COLOR_BIT,
                .baseMipLevel   = 0,
                .levelCount     = 1,
                .baseArrayLayer = 0,
                .layerCount     = 1
            }
        };
        VK_CHECK(vkCreateImageView(device, &texview_info, nullptr, &tex.imageView));

        // copy buffer to image

        VkFenceCreateInfo onetime_fence_info = { .sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO };
        VkFence onetime_fence;
        VK_CHECK(vkCreateFence(device, &onetime_fence_info, nullptr, &onetime_fence));

        VkCommandBufferAllocateInfo cb_info = {
            .sType              = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
            .commandPool        = command_pool,
            .commandBufferCount = 1
        };
        VkCommandBuffer cb;
        VK_CHECK(vkAllocateCommandBuffers(device, &cb_info, &cb));
        VkCommandBufferBeginInfo cb_begin_info = {
            .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
            .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT
        };
        VK_CHECK(vkBeginCommandBuffer(cb, &cb_begin_info));

        VkImageMemoryBarrier2 barrier_transfer = {
            .sType          = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2,
            .srcStageMask   = VK_PIPELINE_STAGE_2_NONE,
            .srcAccessMask  = VK_ACCESS_2_NONE,
            .dstStageMask   = VK_PIPELINE_STAGE_2_TRANSFER_BIT,
            .dstAccessMask  = VK_ACCESS_2_TRANSFER_WRITE_BIT,
            .oldLayout      = VK_IMAGE_LAYOUT_UNDEFINED,
            .newLayout      = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            .image          = tex.image,
            .subresourceRange = {
                .aspectMask     = VK_IMAGE_ASPECT_COLOR_BIT,
                .baseMipLevel   = 0,
                .levelCount     = 1,
                .baseArrayLayer = 0,
                .layerCount     = 1
            }
        };
        VkDependencyInfo dep_info_transfer = {
            .sType                      = VK_STRUCTURE_TYPE_DEPENDENCY_INFO,
            .imageMemoryBarrierCount    = 1,
            .pImageMemoryBarriers       = &barrier_transfer
        };

        vkCmdPipelineBarrier2(cb, &dep_info_transfer);
        VkBufferImageCopy copy_region = {
            .bufferOffset       = 0,
            .bufferRowLength    = 0,
            .bufferImageHeight  = 0,
            .imageSubresource = {
                .aspectMask     = VK_IMAGE_ASPECT_COLOR_BIT,
                .mipLevel       = 0,
                .baseArrayLayer = 0,
                .layerCount     = 1
            },
            .imageOffset = { 0, 0, 0 },
            .imageExtent = { .width = (u32)img_width, .height = (u32)img_height, .depth = 1 }
        };
        vkCmdCopyBufferToImage(cb, img_src_buffer, tex.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy_region);

        VkImageMemoryBarrier2 barrier_readable = {
            .sType          = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2,
            .srcStageMask   = VK_PIPELINE_STAGE_2_TRANSFER_BIT,
            .srcAccessMask  = VK_ACCESS_2_TRANSFER_WRITE_BIT,
            .dstStageMask   = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
            .dstAccessMask  = VK_ACCESS_2_SHADER_READ_BIT,
            .oldLayout      = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            .newLayout      = VK_IMAGE_LAYOUT_READ_ONLY_OPTIMAL,
            .image          = tex.image,
            .subresourceRange = {
                .aspectMask     = VK_IMAGE_ASPECT_COLOR_BIT,
                .baseMipLevel   = 0,
                .levelCount     = 1,
                .baseArrayLayer = 0,
                .layerCount     = 1
            }
        };
        VkDependencyInfo dep_info_readable = {
            .sType                      = VK_STRUCTURE_TYPE_DEPENDENCY_INFO,
            .imageMemoryBarrierCount    = 1,
            .pImageMemoryBarriers       = &barrier_readable
        };
        vkCmdPipelineBarrier2(cb, &dep_info_readable);
        VK_CHECK(vkEndCommandBuffer(cb));
        VkCommandBufferSubmitInfo cb_submit_info = {
            .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO,
            .commandBuffer = cb
        };
        VkSubmitInfo2 submit_info = {
            .sType                  = VK_STRUCTURE_TYPE_SUBMIT_INFO_2,
            .commandBufferInfoCount = 1,
            .pCommandBufferInfos    = &cb_submit_info
        };
        VK_CHECK(vkQueueSubmit2(queue, 1, &submit_info, onetime_fence));
        VK_CHECK(vkWaitForFences(device, 1, &onetime_fence, VK_TRUE, UINT64_MAX));
        vkDestroyFence(device, onetime_fence, nullptr);

        stbi_image_free(img_data);
        vkDestroyBuffer(device, img_src_buffer, nullptr);
        vkFreeMemory(device, img_src_mem, nullptr);
    
        // create sampler

        VkSamplerCreateInfo sampler_info = {
            .sType              = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO,
            .magFilter          = VK_FILTER_LINEAR,
            .minFilter          = VK_FILTER_LINEAR,
            .mipmapMode         = VK_SAMPLER_MIPMAP_MODE_LINEAR,
            .anisotropyEnable   = VK_TRUE,
            .maxAnisotropy      = 8.0f,
            .maxLod             = 0.0f
        };
        VK_CHECK(vkCreateSampler(device, &sampler_info, nullptr, &tex.sampler));
    }


    // create descriptor set

    VkDescriptorSetLayout   desc_set_layout = VK_NULL_HANDLE;
    VkDescriptorPool        desc_pool       = VK_NULL_HANDLE;
    VkDescriptorSet         desc_set        = VK_NULL_HANDLE;

    {
        VkDescriptorImageInfo tex_descriptor = {
            .sampler            = tex.sampler,
            .imageView          = tex.imageView,
            .imageLayout        = VK_IMAGE_LAYOUT_READ_ONLY_OPTIMAL
        };
        VkDescriptorBindingFlags desc_var_flags = { VK_DESCRIPTOR_BINDING_VARIABLE_DESCRIPTOR_COUNT_BIT };
        VkDescriptorSetLayoutBindingFlagsCreateInfo desc_binding_flags = {
            .sType              = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_BINDING_FLAGS_CREATE_INFO,
            .bindingCount       = 1,
            .pBindingFlags      = &desc_var_flags
        };
        VkDescriptorSetLayoutBinding desc_set_layout_binding = {
            .descriptorType     = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
            .descriptorCount    = 1,
            .stageFlags         = VK_SHADER_STAGE_FRAGMENT_BIT
        };
        VkDescriptorSetLayoutCreateInfo desc_set_layout_info = {
            .sType              = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
            .pNext              = &desc_binding_flags,
            .bindingCount       = 1,
            .pBindings          = &desc_set_layout_binding
        };
        VK_CHECK(vkCreateDescriptorSetLayout(device, &desc_set_layout_info, nullptr, &desc_set_layout));

        VkDescriptorPoolSize pool_size = {
            .type               = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
            .descriptorCount    = 1
        };
        VkDescriptorPoolCreateInfo desc_pool_info = {
            .sType              = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
            .maxSets            = 1,
            .poolSizeCount      = 1,
            .pPoolSizes         = &pool_size
        };
        VK_CHECK(vkCreateDescriptorPool(device, &desc_pool_info, nullptr, &desc_pool));

        u32 var_desc_set_count = 1;
        VkDescriptorSetVariableDescriptorCountAllocateInfo var_desc_set_count_alloc_info = {
            .sType              = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_VARIABLE_DESCRIPTOR_COUNT_ALLOCATE_INFO_EXT,
            .descriptorSetCount = 1,
            .pDescriptorCounts  = &var_desc_set_count
        };
        VkDescriptorSetAllocateInfo desc_set_alloc_info = {
            .sType              = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
            .pNext              = &var_desc_set_count_alloc_info,
            .descriptorPool     = desc_pool,
            .descriptorSetCount = 1,
            .pSetLayouts        = &desc_set_layout
        };
        VK_CHECK(vkAllocateDescriptorSets(device, &desc_set_alloc_info, &desc_set));
        VkWriteDescriptorSet write_desc_set = {
            .sType              = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
            .dstSet             = desc_set,
            .dstBinding         = 0,
            .descriptorCount    = 1,
            .descriptorType     = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
            .pImageInfo         = &tex_descriptor
        };
        vkUpdateDescriptorSets(device, 1, &write_desc_set, 0, nullptr);
    }


    // create shader modules
    
    VkShaderModule vert_shader_module, frag_shader_module;
    create_shader_module(device, "shaders/vert.spv", &vert_shader_module);
    create_shader_module(device, "shaders/frag.spv", &frag_shader_module);
    

    // create graphics pipeline

    VkPipelineLayout    pipeline_layout = VK_NULL_HANDLE;
    VkPipeline          pipeline        = VK_NULL_HANDLE;

    {
        VkPushConstantRange push_constant_range = {
            .stageFlags = VK_SHADER_STAGE_VERTEX_BIT,
            .size       = sizeof(VkDeviceAddress)
        };
        VkPipelineLayoutCreateInfo pipeline_layout_info = {
            .sType                  = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
            .setLayoutCount         = 1,
            .pSetLayouts            = &desc_set_layout,
            .pushConstantRangeCount = 1,
            .pPushConstantRanges    = &push_constant_range
        };
        VK_CHECK(vkCreatePipelineLayout(device, &pipeline_layout_info, nullptr, &pipeline_layout));

        VkVertexInputBindingDescription vertex_binding = {
            .binding    = 0,
            .stride     = (u32)verts.stride,
            .inputRate  = VK_VERTEX_INPUT_RATE_VERTEX
        };
        VkVertexInputAttributeDescription vertex_attributes[3] = {
            { .location = 0, .binding = 0, .format = VK_FORMAT_R32G32B32_SFLOAT },
            { .location = 1, .binding = 0, .format = VK_FORMAT_R32G32B32_SFLOAT, .offset = offsetof(Vertex, normal) },
            { .location = 2, .binding = 0, .format = VK_FORMAT_R32G32_SFLOAT, .offset = offsetof(Vertex, uv) }
        };
        
        VkPipelineVertexInputStateCreateInfo vertex_input_state = {
            .sType                              = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO,
            .vertexBindingDescriptionCount      = 1,
            .pVertexBindingDescriptions         = &vertex_binding,
            .vertexAttributeDescriptionCount    = 3,
            .pVertexAttributeDescriptions       = vertex_attributes
        };
        
        VkPipelineInputAssemblyStateCreateInfo input_assembly_state = {
            .sType      = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO,
            .topology   = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST
        };
        
        VkPipelineShaderStageCreateInfo shader_stages[2] = {
            {
                .sType  = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
                .stage  = VK_SHADER_STAGE_VERTEX_BIT,
                .module = vert_shader_module,
                .pName  = "main"
            },
            {
                .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
                .stage = VK_SHADER_STAGE_FRAGMENT_BIT,
                .module = frag_shader_module,
                .pName = "main"
            }
        };
        
        VkPipelineViewportStateCreateInfo viewport_state = {
            .sType              = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO,
            .viewportCount      = 1,
            .scissorCount       = 1
        };
        
        VkDynamicState dynamic_states[2] = { VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR };
        VkPipelineDynamicStateCreateInfo dynamic_state = {
            .sType              = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO,
            .dynamicStateCount  = 2,
            .pDynamicStates     = dynamic_states
        };
        
        VkPipelineDepthStencilStateCreateInfo depth_stencil_state = {
            .sType              = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO,
            .depthTestEnable    = VK_TRUE,
            .depthWriteEnable   = VK_TRUE,
            .depthCompareOp     = VK_COMPARE_OP_LESS_OR_EQUAL
        };
        
        VkPipelineRenderingCreateInfo pipeline_rendering_info = {
            .sType                      = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO,
            .colorAttachmentCount       = 1,
            .pColorAttachmentFormats    = &image_format,
            .depthAttachmentFormat      = depth_format
        };
        
        VkPipelineColorBlendAttachmentState blend_attachment = {
            .colorWriteMask = 0xF
        };
        VkPipelineColorBlendStateCreateInfo color_blend_state = {
            .sType                  = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO,
            .attachmentCount        = 1,
            .pAttachments           = &blend_attachment
        };

        VkPipelineRasterizationStateCreateInfo rasterization_state = {
            .sType                  = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO,
            .lineWidth              = 1.0f
        };

        VkPipelineMultisampleStateCreateInfo multisample_state = {
            .sType                  = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO,
            .rasterizationSamples   = VK_SAMPLE_COUNT_1_BIT
        };
        
        VkGraphicsPipelineCreateInfo pipeline_info = {
            .sType                  = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO,
            .pNext                  = &pipeline_rendering_info,
            .stageCount             = 2,
            .pStages                = shader_stages,
            .pVertexInputState      = &vertex_input_state,
            .pInputAssemblyState    = &input_assembly_state,
            .pViewportState         = &viewport_state,
            .pRasterizationState    = &rasterization_state,
            .pMultisampleState      = &multisample_state,
            .pDepthStencilState     = &depth_stencil_state,
            .pColorBlendState       = &color_blend_state,
            .pDynamicState          = &dynamic_state,
            .layout                 = pipeline_layout
        };
        VK_CHECK(vkCreateGraphicsPipelines(device, VK_NULL_HANDLE, 1, &pipeline_info, nullptr, &pipeline));
    }
    
    // render loop
    
    u32 frame_index = 0;
    u32 image_index = 0;
    bool update_swapchain = false;
    camera.pos = { 0.0f, 0.0f, 3.0f };

    while (!glfwWindowShouldClose(window)) {
        glfwPollEvents();

        float current_frame = glfwGetTime();
        delta_time = current_frame - last_frame;
        last_frame = current_frame;

        process_input(window);

        // wait on fence

        VK_CHECK(vkWaitForFences(device, 1, &fences[frame_index], true, UINT64_MAX));
        VK_CHECK(vkResetFences(device, 1, &fences[frame_index]));

        // acquire next image

        VK_CHECK_SWAPCHAIN(vkAcquireNextImageKHR(device, swapchain, UINT64_MAX, image_acquired_semaphores[frame_index], VK_NULL_HANDLE, &image_index));

        // update shader data

        ShaderData shader_data = {};
        shader_data.projection = glm::perspective(glm::radians(45.0f), (float)window_width / (float)window_height, 0.1f, 32.0f);
        shader_data.view = camera_view_mat(camera);
        shader_data.model = glm::translate(glm::mat4(1.0f), glm::vec3(0.0f));
        memcpy(shader_data_buffers[frame_index].mappedPtr, &shader_data, sizeof(shader_data));

        // record command buffer

        VkCommandBuffer cb = command_buffers[frame_index];
        VK_CHECK(vkResetCommandBuffer(cb, 0));

        VkCommandBufferBeginInfo cb_begin_info = {
            .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
            .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT
        };
        VK_CHECK(vkBeginCommandBuffer(cb, &cb_begin_info));

        VkImageMemoryBarrier2 output_barriers[2] = {
            {
                .sType              = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2,
                .srcStageMask       = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                .srcAccessMask      = 0,
                .dstStageMask       = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                .dstAccessMask      = VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
                .oldLayout          = VK_IMAGE_LAYOUT_UNDEFINED,
                .newLayout          = VK_IMAGE_LAYOUT_ATTACHMENT_OPTIMAL,
                .image              = swapchain_images[image_index],
                .subresourceRange   = { .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT, .levelCount = 1, .layerCount = 1 }
            },
            {
                .sType              = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2,
                .srcStageMask       = VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
                .srcAccessMask      = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
                .dstStageMask       = VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT,
                .dstAccessMask      = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
                .oldLayout          = VK_IMAGE_LAYOUT_UNDEFINED,
                .newLayout          = VK_IMAGE_LAYOUT_ATTACHMENT_OPTIMAL,
                .image              = depth_image,
                .subresourceRange   = { .aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT, .levelCount = 1, .layerCount = 1 }
            }
        };
        VkDependencyInfo barrier_dep_info = {
            .sType                      = VK_STRUCTURE_TYPE_DEPENDENCY_INFO,
            .imageMemoryBarrierCount    = 2,
            .pImageMemoryBarriers       = output_barriers
        };
        vkCmdPipelineBarrier2(cb, &barrier_dep_info);

        VkRenderingAttachmentInfo color_attachment_info = {
            .sType          = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
            .imageView      = swapchain_imageviews[image_index],
            .imageLayout    = VK_IMAGE_LAYOUT_ATTACHMENT_OPTIMAL,
            .loadOp         = VK_ATTACHMENT_LOAD_OP_CLEAR,
            .storeOp        = VK_ATTACHMENT_STORE_OP_STORE,
            .clearValue     = { .color = { 0.05f, 0.05f, 0.05f, 1.0f } }
        };
        VkRenderingAttachmentInfo depth_attachment_info = {
            .sType          = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
            .imageView      = depth_imageview,
            .imageLayout    = VK_IMAGE_LAYOUT_ATTACHMENT_OPTIMAL,
            .loadOp         = VK_ATTACHMENT_LOAD_OP_CLEAR,
            .storeOp        = VK_ATTACHMENT_STORE_OP_DONT_CARE,
            .clearValue     = { .depthStencil = {1.0f,  0} }
        };

        VkRenderingInfo rendering_info = {
            .sType                  = VK_STRUCTURE_TYPE_RENDERING_INFO,
            .renderArea             = { .extent = { .width = static_cast<u32>(window_width), .height = static_cast<u32>(window_height) } },
            .layerCount             = 1,
            .colorAttachmentCount   = 1,
            .pColorAttachments      = &color_attachment_info,
            .pDepthAttachment       = &depth_attachment_info
        };
        vkCmdBeginRendering(cb, &rendering_info);

        VkViewport vp = {
            .width      = (f32)window_width,
            .height     = (f32)window_height,
            .minDepth   = 0.0f,
            .maxDepth   = 1.0f
        };
        vkCmdSetViewport(cb, 0, 1, &vp);
        VkRect2D scissor = { .extent = { .width = (u32)window_width, .height = (u32)window_height } };
        vkCmdSetScissor(cb, 0, 1, &scissor);

        vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
        VkDeviceSize v_offset = 0;
        vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_layout, 0, 1, &desc_set, 0, nullptr);
        vkCmdBindVertexBuffers(cb, 0, 1, &buffer, &v_offset);
        vkCmdBindIndexBuffer(cb, buffer, vbuffer_size, VK_INDEX_TYPE_UINT32);
        vkCmdPushConstants(cb, pipeline_layout, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(VkDeviceAddress), &shader_data_buffers[frame_index].address);
        vkCmdDrawIndexed(cb, (u32)indices.count, 1, 0, 0, 0);
        vkCmdEndRendering(cb);

        VkImageMemoryBarrier2 barrier_present = {
            .sType              = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2,
            .srcStageMask       = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
            .srcAccessMask      = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
            .dstStageMask       = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
            .dstAccessMask      = 0,
            .oldLayout          = VK_IMAGE_LAYOUT_ATTACHMENT_OPTIMAL,
            .newLayout          = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
            .image              = swapchain_images[image_index],
            .subresourceRange   = { .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT, .levelCount = 1, .layerCount = 1 }
        };
        VkDependencyInfo barrier_present_dep_info = {
            .sType                      = VK_STRUCTURE_TYPE_DEPENDENCY_INFO,
            .imageMemoryBarrierCount    = 1,
            .pImageMemoryBarriers       = &barrier_present
        };
        vkCmdPipelineBarrier2(cb, &barrier_present_dep_info);
        vkEndCommandBuffer(cb);

        // submit command buffer    

        VkSemaphoreSubmitInfo wait_semaphore_info = {
            .sType      = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO,
            .semaphore  = image_acquired_semaphores[frame_index],
            .stageMask  = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
        };
        VkCommandBufferSubmitInfo cb_submit_info = {
            .sType          = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO,
            .commandBuffer  = cb
        };
        VkSemaphoreSubmitInfo signal_semaphore_info = {
            .sType          = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO,
            .semaphore      = render_complete_semaphores[image_index],
            .stageMask      = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
        };
        VkSubmitInfo2 submit_info = {
            .sType                      = VK_STRUCTURE_TYPE_SUBMIT_INFO_2,
            .waitSemaphoreInfoCount     = 1,
            .pWaitSemaphoreInfos        = &wait_semaphore_info,
            .commandBufferInfoCount     = 1,
            .pCommandBufferInfos        = &cb_submit_info,
            .signalSemaphoreInfoCount   = 1,
            .pSignalSemaphoreInfos      = &signal_semaphore_info,
        };
        VK_CHECK(vkQueueSubmit2(queue, 1, &submit_info, fences[frame_index]));

        frame_index = (frame_index + 1) % max_frames_in_flight;

        // present image

        VkPresentInfoKHR present_info = {
            .sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR,
            .waitSemaphoreCount = 1,
            .pWaitSemaphores = &render_complete_semaphores[image_index],
            .swapchainCount = 1,
            .pSwapchains = &swapchain,
            .pImageIndices = &image_index
        };
        VK_CHECK(vkQueuePresentKHR(queue, &present_info));
    }

    // clean up

    {
        VK_CHECK(vkDeviceWaitIdle(device));
        for (u32 i = 0; i < max_frames_in_flight; i++) {
            vkDestroyFence(device, fences[i], nullptr);
            vkDestroySemaphore(device, image_acquired_semaphores[i], nullptr);
            vkDestroyBuffer(device, shader_data_buffers[i].buffer, nullptr);
            vkFreeMemory(device, shader_data_buffers[i].memory, nullptr);
        }
        for (u64 i = 0; i < swapchain_image_count; i++) {
            vkDestroySemaphore(device, render_complete_semaphores[i], nullptr);
        }
        for (u64 i = 0; i < swapchain_image_count; i++) {
            vkDestroyImageView(device, swapchain_imageviews[i], nullptr);
        }

        vkDestroyBuffer(device, buffer, nullptr);
        vkFreeMemory(device, buffer_mem, nullptr);
        vkDestroyImageView(device, depth_imageview, nullptr);
        vkDestroyImage(device, depth_image, nullptr);
        vkFreeMemory(device, depth_image_mem, nullptr);
        vkDestroyImageView(device, tex.imageView, nullptr);
        vkDestroyImage(device, tex.image, nullptr);
        vkFreeMemory(device, tex.memory, nullptr);
        vkDestroySampler(device, tex.sampler, nullptr);
        vkDestroyDescriptorSetLayout(device, desc_set_layout, nullptr);
        vkDestroyDescriptorPool(device, desc_pool, nullptr);
        vkDestroyPipelineLayout(device, pipeline_layout, nullptr);
        vkDestroyPipeline(device, pipeline, nullptr);
        vkDestroySwapchainKHR(device, swapchain, nullptr);
        vkDestroyCommandPool(device, command_pool, nullptr);
        vkDestroyShaderModule(device, vert_shader_module, nullptr);
        vkDestroyShaderModule(device, frag_shader_module, nullptr);
        
        vkDestroyDevice(device, nullptr);
        vkDestroySurfaceKHR(instance, surface, nullptr);
        glfwDestroyWindow(window);
        vkDestroyInstance(instance, nullptr);
        glfwTerminate();
    }

}

void process_input(GLFWwindow *window) {
    if (glfwGetKey(window, GLFW_KEY_ESCAPE) == GLFW_PRESS)
        glfwSetWindowShouldClose(window, 1);
    if (glfwGetKey(window, GLFW_KEY_W) == GLFW_PRESS)
        camera_process_keyboard(camera, CAM_FORWARD, delta_time);
    if (glfwGetKey(window, GLFW_KEY_A) == GLFW_PRESS)
        camera_process_keyboard(camera, CAM_LEFT, delta_time);
    if (glfwGetKey(window, GLFW_KEY_S) == GLFW_PRESS)
        camera_process_keyboard(camera, CAM_BACKWARD, delta_time);
    if (glfwGetKey(window, GLFW_KEY_D) == GLFW_PRESS)
        camera_process_keyboard(camera, CAM_RIGHT, delta_time);
    if (glfwGetKey(window, GLFW_KEY_SPACE) == GLFW_PRESS)
        camera_process_keyboard(camera, CAM_UP, delta_time);
    if (glfwGetKey(window, GLFW_KEY_LEFT_CONTROL) == GLFW_PRESS)
        camera_process_keyboard(camera, CAM_DOWN, delta_time);
}

void mouse_callback(GLFWwindow* window, double xpos, double ypos) {
    float x = (float)xpos, y = (float)ypos;
    if (first_mouse) {
        last_x = x;
        last_y = y;
        first_mouse = false;
    }
    float xoffset = x - last_x;
    float yoffset = y - last_y;
    last_x = x;
    last_y = y;
    camera_process_mouse(camera, xoffset, yoffset);
}

static inline const char* parse_u32_fast(const char* p, u32* out) {
    u32 val = 0;
    while (*p >= '0' && *p <= '9') {
        val = val * 10u + (u32)(*p - '0');
        p++;
    }
    *out = val;
    return p;
}

static inline const char* parse_float_fast(const char* p, float* out) {
    while (*p == ' ' || *p == '\t') {
        p++;
    }

    const char* start = p;
    bool neg = false;
    if (*p == '-') {
        neg = true;
        p++;
    } else if (*p == '+') {
        p++;
    }

    bool has_digits = false;
    double value = 0.0;

    while (*p >= '0' && *p <= '9') {
        has_digits = true;
        value = value * 10.0 + (double)(*p - '0');
        p++;
    }

    if (*p == '.') {
        p++;
        double scale = 0.1;
        while (*p >= '0' && *p <= '9') {
            has_digits = true;
            value += (double)(*p - '0') * scale;
            scale *= 0.1;
            p++;
        }
    }

    // fallback
    if (!has_digits || *p == 'e' || *p == 'E' || *p == 'x' || *p == 'X' ||
        (*p != '\0' && *p != ' ' && *p != '\t' && *p != '\r' && *p != '\n')) {
        char *end_ptr = nullptr;
        *out = strtof(start, &end_ptr);
        return (end_ptr != start) ? end_ptr : start;
    }

    float result = (float)value;
    *out = neg ? -result : result;
    return p;
}

void load_obj_file(const char* filename, Array *vertices, Array* indices) {
    FILE *obj_file = fopen(filename, "r");
    assert(obj_file != nullptr);

    u64 file_size = get_file_size(obj_file);
    char* data = arena_push(arena, char, file_size + 1);
    u64 bytes_read = fread(data, 1, file_size, obj_file);
    assert(bytes_read > 0);

    const char* f_cur = data;
    const char* f_end = data + bytes_read;

    Array v = {}, vt = {}, vn = {};
    array_init(&v, 8 * GB, sizeof(vec3), alignof(vec3));
    array_init(&vt, 8 * GB, sizeof(vec2), alignof(vec2));
    array_init(&vn, 8 * GB, sizeof(vec3), alignof(vec3));

    u32 v_idx[32], vt_idx[32], vn_idx[32];
    Vertex tri[3];
    
    float x, y, z;
    vec3 zero3 = vec3(0.0f, 0.0f, 0.0f);
    vec2 zero2 = vec2(0.0f, 0.0f);

    while (f_cur < f_end) {
        const char* line_end = f_cur;
        while (line_end < f_end && *line_end != '\n') line_end++;

        char saved = '\0';
        if (line_end < f_end) { saved = *line_end; *(char*)line_end = '\0'; }

        if (f_cur[0] == 'v' && f_cur[1] == ' ') {
            const char *p = parse_float_fast(f_cur + 2, &x);
            p = parse_float_fast(p, &y);
            p = parse_float_fast(p, &z);
            vec3 pos = vec3(x, 1.0f - y, z);
            array_push(&v, &pos);
        } else if (f_cur[0] == 'v' && f_cur[1] == 't') {
            const char *p = parse_float_fast(f_cur + 2, &x);
            p = parse_float_fast(p, &y);
            vec2 uv = vec2(x, 1.0f - y);
            array_push(&vt, &uv);
        } else if (f_cur[0] == 'v' && f_cur[1] == 'n') {
            const char *p = parse_float_fast(f_cur + 2, &x);
            p = parse_float_fast(p, &y);
            p = parse_float_fast(p, &z);
            vec3 normal = vec3(x, y, z);
            array_push(&vn, &normal);
        } else if (f_cur[0] == 'f' && f_cur[1] == ' ') {
            const vec3 *v_ptr = (const vec3*)v.data;
            const vec2 *vt_ptr = (const vec2*)vt.data;
            const vec3 *vn_ptr = (const vec3*)vn.data;

            u32 faceCount = 0;
            const char *p = f_cur + 2;
            while (*p != '\0' && faceCount < 32) {
                while (*p == ' ' || *p == '\t' || *p == '\r') p++;
                if (*p == '\0') break;

                u32 vi = 0, vti = 0, vni = 0;
                p = parse_u32_fast(p, &vi);
                if (*p == '/') {
                    p++;
                    p = parse_u32_fast(p, &vti);
                    if (*p == '/') {
                        p++;
                        p = parse_u32_fast(p, &vni);
                    }
                }

                v_idx[faceCount] = (vi > 0 && vi <= v.count) ? (vi - 1) : 0;
                vt_idx[faceCount] = (vti > 0 && vti <= vt.count) ? (vti - 1) : 0;
                vn_idx[faceCount] = (vni > 0 && vni <= vn.count) ? (vni - 1) : 0;
                faceCount++;

                while (*p != '\0' && *p != ' ' && *p != '\t' && *p != '\r' && *p != '\n') p++;
            }

            for (u32 i = 0; i + 2 < faceCount; i++) {
                u32 idx[3] = { 0, i + 1, i + 2 };
                for (int c = 0; c < 3; c++) {
                    u32 k = idx[c];
                    tri[c].pos = (v.count > 0) ? v_ptr[v_idx[k]] : zero3;
                    tri[c].normal = (vn.count > 0) ? vn_ptr[vn_idx[k]] : zero3;
                    tri[c].uv = (vt.count > 0) ? vt_ptr[vt_idx[k]] : zero2;
                }
                array_push(vertices, &tri[0]);
                array_push(vertices, &tri[1]);
                array_push(vertices, &tri[2]);

                array_push(indices, &indices->count);
                array_push(indices, &indices->count);
                array_push(indices, &indices->count);
            }
        }

        if (line_end < f_end) *(char*)line_end = saved;
        f_cur = line_end + 1;
    }

    array_release(&v);
    array_release(&vt);
    array_release(&vn);

    arena_pop(arena, file_size + 1);

    printf("Loaded obj file.\n");
    fclose(obj_file);
}

void create_shader_module(VkDevice device, const char* spirv_filename, VkShaderModule* shader_module) {
    FILE* file = fopen(spirv_filename, "rb");
    assert(file != nullptr);

    u64 file_size = get_file_size(file);
    
    u32* buffer = arena_push(arena, u32, file_size / sizeof(u32));
    size_t bytes_read = fread(buffer, 1, file_size, file);
    assert(bytes_read == file_size);
    
    VkShaderModuleCreateInfo shader_info = {
        .sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
        .codeSize = file_size,
        .pCode = buffer
    };
    VK_CHECK(vkCreateShaderModule(device, &shader_info, nullptr, shader_module));
    
    arena_pop(arena, file_size);
    fclose(file);
}

u32 get_mem_type_index(VkPhysicalDevice physical_device, VkMemoryRequirements memReq, VkMemoryPropertyFlags flags) {
    VkPhysicalDeviceMemoryProperties mem_properties;
    vkGetPhysicalDeviceMemoryProperties(physical_device, &mem_properties);
    u32 index = UINT32_MAX;
    for (u32 i = 0; i < mem_properties.memoryTypeCount; i++) {
        bool is_compatible = ((memReq.memoryTypeBits & (1<<i)) != 0);
        bool has_flags     = ((mem_properties.memoryTypes[i].propertyFlags & flags) == flags);

        if (is_compatible && has_flags) {
            index = i;
            break;
        }
    }
    assert(index != UINT32_MAX);
    return index;
}