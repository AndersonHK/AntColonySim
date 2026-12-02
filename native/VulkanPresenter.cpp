#define VK_NO_PROTOTYPES
#include "VulkanPresenter.h"

#include "IndexedCompositeFrame.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <functional>
#include <limits>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string_view>
#include <thread>
#include <utility>
#include <variant>
#include <vector>

namespace antcolonysim {
namespace {

constexpr auto frameWidth = static_cast<std::uint32_t>(IndexedCompositeFrame::width);
constexpr auto frameHeight = static_cast<std::uint32_t>(IndexedCompositeFrame::height);
constexpr std::size_t framePixels = IndexedCompositeFrame::pixelCount;
constexpr std::size_t frameBytes = framePixels * sizeof(std::uint32_t);
constexpr std::size_t paletteOffset = framePixels + frameBytes;
constexpr std::size_t compositeBytes = paletteOffset + 256 * sizeof(std::uint32_t);
constexpr std::uint32_t compositeGroupSize = 128;
constexpr std::uint32_t compositeGroupCount =
    (frameWidth * frameHeight + compositeGroupSize - 1) / compositeGroupSize;
constexpr VkImageSubresourceRange colorRange{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
constexpr VkImageSubresourceLayers colorLayer{VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};

// Shared with the shader's std430 input layout and local workgroup dimensions.
static_assert(frameWidth == 640 && frameHeight == 480 && framePixels % 4 == 0);
static_assert(std::endian::native == std::endian::little);
constexpr std::uint32_t compositeSpirv[] =
#include "IndexedCompositeSpirv.inc"
    ;

constexpr std::uint32_t depthVertexSpirv[] =
#include "IndexedDepthVertexSpirv.inc"
    ;
constexpr std::uint32_t depthFragmentSpirv[] =
#include "IndexedDepthFragmentSpirv.inc"
    ;
constexpr auto depthFormat = VK_FORMAT_D16_UNORM;
constexpr VkShaderStageFlags depthStages = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;

struct CompositePlacement {
    std::int32_t worldLeft;
    std::int32_t worldTop;
    std::uint32_t worldIndex;
    std::uint32_t alpha;
};

struct DepthPlacement {
    CompositePlacement mapping;
    std::uint32_t reverseOrder;
};

struct QueueChoice {
    std::uint32_t family;
    bool compute;
};

class VulkanFailure : public std::runtime_error {
public:
    VulkanFailure(VkResult result, const char* operation)
        : std::runtime_error(std::string(operation) + " failed (VkResult " +
                             std::to_string(static_cast<int>(result)) + ")"), result(result) {}

    VkResult result;
};

void check(VkResult result, const char* operation)
{
    if (result != VK_SUCCESS) {
        throw VulkanFailure(result, operation);
    }
}

template<typename Info>
Info structure(VkStructureType type)
{
    Info value{};
    value.sType = type;
    return value;
}

template<typename Function, typename Loader>
Function load(Loader loader, const char* name)
{
    const auto address = loader(name);
    if (address == nullptr) {
        throw std::runtime_error(std::string("Missing Vulkan entry point ") + name);
    }
    return std::bit_cast<Function>(address);
}

constexpr std::uint64_t extentKey(VkExtent2D extent) noexcept {
    return (std::uint64_t{extent.width} << 32) | extent.height;
}

template<typename T, typename Query>
std::vector<T> enumerate(Query query, const char* operation)
{
    for (int attempt = 0; attempt < 4; ++attempt) {
        std::uint32_t count = 0;
        check(query(&count, nullptr), operation);
        if (count == 0) {
            return {};
        }
        std::vector<T> entries(count);
        const VkResult result = query(&count, entries.data());
        if (result != VK_INCOMPLETE) {
            check(result, operation);
            entries.resize(count);
            return entries;
        }
    }
    throw std::runtime_error(std::string(operation) + " changed during enumeration");
}

struct AxisSlice {
    std::int32_t sourceBegin;
    std::int32_t sourceEnd;
    std::int32_t destinationBegin;
    std::int32_t destinationEnd;
};

// A partially cropped edge texel must retain its original integer-scale
// alignment. Split off each edge before blitting the complete texels.
std::uint32_t splitAxis(std::array<AxisSlice, 3>& slices, int sourceSize,
                        int offset, int scale, std::uint32_t extent)
{
    const auto origin = static_cast<std::int64_t>(offset);
    auto first = std::max<std::int64_t>(0, -origin);
    const auto last = std::min(static_cast<std::int64_t>(sourceSize) * scale,
                               static_cast<std::int64_t>(extent) - origin);
    if (first >= last) {
        return 0;
    }

    std::uint32_t count = 0;
    const auto append = [&](std::int64_t end) {
        const auto lastSource = (end + scale - 1) / scale;
        slices[count++] = {static_cast<std::int32_t>(first / scale), static_cast<std::int32_t>(lastSource),
                           static_cast<std::int32_t>(origin + first), static_cast<std::int32_t>(origin + end)};
        first = end;
    };
    if (first % scale != 0) {
        append(std::min(last, first + scale - first % scale));
    }
    if (const auto alignedEnd = last - last % scale; first < alignedEnd) {
        append(alignedEnd);
    }
    if (first < last) {
        append(last);
    }
    return count;
}

int deviceScore(VkPhysicalDeviceType type)
{
    switch (type) {
    case VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU: return 4;
    case VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU: return 3;
    case VK_PHYSICAL_DEVICE_TYPE_VIRTUAL_GPU: return 2;
    case VK_PHYSICAL_DEVICE_TYPE_OTHER: return 1;
    default: return 0;
    }
}

constexpr auto surfaceFormats = std::array{
    VK_FORMAT_B8G8R8A8_UNORM, VK_FORMAT_R8G8B8A8_UNORM,
    VK_FORMAT_B8G8R8A8_SRGB, VK_FORMAT_R8G8B8A8_SRGB,
};

bool srgb(VkFormat format)
{
    return format == VK_FORMAT_B8G8R8A8_SRGB || format == VK_FORMAT_R8G8B8A8_SRGB;
}

VkCompositeAlphaFlagBitsKHR chooseAlpha(VkCompositeAlphaFlagsKHR supported)
{
    for (const auto mode : {VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR, VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR,
                            VK_COMPOSITE_ALPHA_PRE_MULTIPLIED_BIT_KHR, VK_COMPOSITE_ALPHA_POST_MULTIPLIED_BIT_KHR}) {
        if ((supported & mode) != 0) {
            return mode;
        }
    }
    throw std::runtime_error("No supported Vulkan swapchain alpha mode");
}

} // namespace

#define INSTANCE_FUNCTIONS(X) \
    X(vkDestroyInstance) X(vkGetDeviceProcAddr) X(vkDestroySurfaceKHR) \
    X(vkEnumeratePhysicalDevices) X(vkGetPhysicalDeviceProperties) X(vkEnumerateDeviceExtensionProperties) \
    X(vkGetPhysicalDeviceQueueFamilyProperties) X(vkGetPhysicalDeviceSurfaceSupportKHR) \
    X(vkGetPhysicalDeviceSurfaceCapabilitiesKHR) X(vkGetPhysicalDeviceSurfaceFormatsKHR) \
    X(vkGetPhysicalDeviceFormatProperties) X(vkGetPhysicalDeviceImageFormatProperties) \
    X(vkGetPhysicalDeviceMemoryProperties) X(vkCreateDevice)

#define DEVICE_FUNCTIONS(X)                                                                        \
    X(vkDestroyDevice)                                                                             \
    X(vkDeviceWaitIdle) X(vkGetDeviceQueue) X(vkCreateSwapchainKHR) X(vkDestroySwapchainKHR) X(    \
        vkGetSwapchainImagesKHR) X(vkAcquireNextImageKHR) X(vkQueuePresentKHR)                     \
        X(vkCreateSemaphore) X(vkDestroySemaphore) X(vkCreateFence) X(vkDestroyFence) X(           \
            vkWaitForFences) X(vkResetFences) X(vkCreateCommandPool) X(vkDestroyCommandPool)       \
            X(vkAllocateCommandBuffers) X(vkResetCommandBuffer) X(vkBeginCommandBuffer) X(         \
                vkEndCommandBuffer) X(vkQueueSubmit) X(vkCreateBuffer) X(vkDestroyBuffer)          \
                X(vkGetBufferMemoryRequirements) X(vkAllocateMemory) X(vkFreeMemory) X(            \
                    vkBindBufferMemory) X(vkMapMemory) X(vkUnmapMemory)                            \
                    X(vkFlushMappedMemoryRanges) X(vkCreateImage) X(vkDestroyImage) X(             \
                        vkGetImageMemoryRequirements) X(vkBindImageMemory) X(vkCmdPipelineBarrier) \
                        X(vkCmdCopyBufferToImage) X(vkCmdClearColorImage) X(vkCmdBlitImage)        \
                            X(vkCreateDescriptorSetLayout) X(vkDestroyDescriptorSetLayout)         \
                                X(vkCreateDescriptorPool) X(vkDestroyDescriptorPool)               \
                                    X(vkAllocateDescriptorSets) X(vkUpdateDescriptorSets)          \
                                        X(vkCreatePipelineLayout) X(vkDestroyPipelineLayout)       \
                                            X(vkCreateShaderModule) X(vkDestroyShaderModule)       \
                                                X(vkCreateComputePipelines) X(vkDestroyPipeline)   \
                                                    X(vkCmdBindPipeline)                           \
                                                        X(vkCmdBindDescriptorSets)                 \
                                                            X(vkCmdPushConstants) X(vkCmdDispatch)          \
    X(vkCreateImageView) X(vkDestroyImageView) X(vkCreateRenderPass) X(vkDestroyRenderPass)          \
    X(vkCreateFramebuffer) X(vkDestroyFramebuffer) X(vkCreateGraphicsPipelines)                     \
    X(vkCmdBeginRenderPass) X(vkCmdEndRenderPass) X(vkCmdDraw) \
    X(vkCmdCopyImageToBuffer) X(vkInvalidateMappedMemoryRanges)

struct VulkanPresenter::State {
    std::unique_ptr<VulkanSurface> platform;
    std::atomic<std::uint64_t> desiredExtent{};
    bool supportsProperties2 = false;
    bool portabilitySubset = false;
    VkInstance instance = VK_NULL_HANDLE;
    VkSurfaceKHR surface = VK_NULL_HANDLE;
    VkPhysicalDevice physicalDevice = VK_NULL_HANDLE;
    VkDevice device = VK_NULL_HANDLE;
    VkQueue queue = VK_NULL_HANDLE;
    std::uint32_t queueFamily = 0;
    bool computeQueue = false;
    std::string name;
    VkFormat sourceFormat = VK_FORMAT_UNDEFINED;
    VkPhysicalDeviceMemoryProperties memoryProperties{};

    VkSwapchainKHR swapchain = VK_NULL_HANDLE;
    VkExtent2D extent{};
    VkExtent2D lastClientExtent{};
    bool dirty = true;
    bool surfaceLost = false;
    bool needsAlpha = false;
    std::vector<VkImage> backbuffers;
    std::vector<VkSemaphore> ready;

    VkBuffer stagingBuffer = VK_NULL_HANDLE;
    VkDeviceMemory stagingMemory = VK_NULL_HANDLE;
    void* staging = nullptr;
    bool coherentStaging = false;
    VkImage sourceImage = VK_NULL_HANDLE;
    VkDeviceMemory sourceMemory = VK_NULL_HANDLE;
    VkCommandPool commandPool = VK_NULL_HANDLE;
    VkCommandBuffer commands = VK_NULL_HANDLE;
    VkSemaphore available = VK_NULL_HANDLE;
    VkFence submitted = VK_NULL_HANDLE;

    VkBuffer compositedBuffer = VK_NULL_HANDLE;
    VkDeviceMemory compositedMemory = VK_NULL_HANDLE;
    VkDescriptorSetLayout compositeSetLayout = VK_NULL_HANDLE;
    VkDescriptorPool compositePool = VK_NULL_HANDLE;
    VkDescriptorSet compositeSet = VK_NULL_HANDLE;
    VkPipelineLayout compositeLayout = VK_NULL_HANDLE;
    VkPipeline compositePipeline = VK_NULL_HANDLE;
    bool depthSupported = false;
    unsigned checkedDepthFrames = 0;
    VkImage depthImage = VK_NULL_HANDLE;
    VkDeviceMemory depthMemory = VK_NULL_HANDLE;
    VkImageView depthView = VK_NULL_HANDLE, colorView = VK_NULL_HANDLE;
    VkRenderPass depthPass = VK_NULL_HANDLE;
    VkFramebuffer depthFramebuffer = VK_NULL_HANDLE;
    VkPipelineLayout depthLayout = VK_NULL_HANDLE;
    VkPipeline depthPipeline = VK_NULL_HANDLE;

#define DECLARE(name) PFN_##name name = nullptr;
    INSTANCE_FUNCTIONS(DECLARE)
    DEVICE_FUNCTIONS(DECLARE)
#undef DECLARE

    ~State();
    void initialize(std::unique_ptr<VulkanSurface> target);
    void createSurface();
    void chooseDevice();
    void createUploadResources();
    void createCompositeResources();
    void createDepthResources();
    void depthComposite(const IndexedCompositeFrame &frame, bool reverseOrder = false);
    void verifyDepth();
    [[nodiscard]] VkSemaphore createSemaphore();
    [[nodiscard]] std::optional<VkSurfaceFormatKHR> findFormat(VkPhysicalDevice candidate, bool useSrgb);
    [[nodiscard]] std::optional<QueueChoice> findQueue(VkPhysicalDevice candidate);
    [[nodiscard]] std::uint32_t memoryType(std::uint32_t types, VkMemoryPropertyFlags required,
                                           VkMemoryPropertyFlags preferred) const;
    [[nodiscard]] VkDeviceMemory allocate(VkMemoryRequirements requirements, std::uint32_t type);
    void destroySwapchain();
    [[nodiscard]] bool recreateSwapchain(VkExtent2D client);
    [[nodiscard]] bool recoverableSurfaceError(VkResult result);
    void upload(std::span<const std::uint32_t> pixels);
    void upload(const IndexedCompositeFrame &frame);
    void flushUpload();
    void transition(VkImage image, VkImageLayout from, VkImageLayout to,
                    VkAccessFlags srcAccess, VkAccessFlags dstAccess, VkPipelineStageFlags destinationStage);
    void composite(const IndexedCompositeFrame &frame);
    void record(VkImage backbuffer, const IndexedCompositeFrame *layers, int x, int y, int scale);
    [[nodiscard]] bool present(std::span<const std::uint32_t> pixels,
                               const IndexedCompositeFrame *layers, int x, int y, int scale,
                               VkExtent2D expectedClient);
};

void VulkanPresenter::State::initialize(std::unique_ptr<VulkanSurface> target)
{
    platform = std::move(target);
    if (!platform || !platform->loader())
        throw std::runtime_error("The Vulkan loader is unavailable");
    const auto getInstanceProc = platform->loader();
    const auto global = [getInstanceProc](const char* entry) { return getInstanceProc(VK_NULL_HANDLE, entry); };
    const auto createInstance = load<PFN_vkCreateInstance>(
        global, "vkCreateInstance");
    const auto enumerateExtensions = load<PFN_vkEnumerateInstanceExtensionProperties>(
        global, "vkEnumerateInstanceExtensionProperties");
    const auto provided = enumerate<VkExtensionProperties>([&](auto* count, VkExtensionProperties* values) {
        return enumerateExtensions(nullptr, count, values);
    }, "vkEnumerateInstanceExtensionProperties");
    const auto hasInstanceExtension = [&](std::string_view name) {
        return std::ranges::any_of(provided, [&](const auto& extension) { return extension.extensionName == name; });
    };
    auto app = structure<VkApplicationInfo>(VK_STRUCTURE_TYPE_APPLICATION_INFO);
    app.pApplicationName = "AntColonySim";
    app.apiVersion = VK_API_VERSION_1_0;
    auto extensions = platform->extensions();
    auto info = structure<VkInstanceCreateInfo>(VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO);
    supportsProperties2 = hasInstanceExtension(VK_KHR_GET_PHYSICAL_DEVICE_PROPERTIES_2_EXTENSION_NAME);
    if (supportsProperties2)
        extensions.push_back(VK_KHR_GET_PHYSICAL_DEVICE_PROPERTIES_2_EXTENSION_NAME);
    if (hasInstanceExtension(VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME)) {
        extensions.push_back(VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME);
        info.flags |= VK_INSTANCE_CREATE_ENUMERATE_PORTABILITY_BIT_KHR;
    }
    std::ranges::sort(extensions, std::less<std::string_view>{});
    const auto duplicates = std::ranges::unique(extensions, std::equal_to<std::string_view>{});
    extensions.erase(duplicates.begin(), duplicates.end());
    info.pApplicationInfo = &app;
    info.enabledExtensionCount = static_cast<std::uint32_t>(extensions.size());
    info.ppEnabledExtensionNames = extensions.data();
    check(createInstance(&info, nullptr, &instance), "vkCreateInstance");

    const auto instanceProc = [this, getInstanceProc](const char* entry) { return getInstanceProc(instance, entry); };
#define LOAD_INSTANCE(name) name = load<PFN_##name>(instanceProc, #name);
    INSTANCE_FUNCTIONS(LOAD_INSTANCE)
#undef LOAD_INSTANCE

    createSurface();
    chooseDevice();
    constexpr float priority = 1.0F;
    auto queueInfo = structure<VkDeviceQueueCreateInfo>(VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO);
    queueInfo.queueFamilyIndex = queueFamily;
    queueInfo.queueCount = 1;
    queueInfo.pQueuePriorities = &priority;
    constexpr std::array deviceExtensions{VK_KHR_SWAPCHAIN_EXTENSION_NAME, "VK_KHR_portability_subset"};
    auto deviceInfo = structure<VkDeviceCreateInfo>(VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO);
    deviceInfo.queueCreateInfoCount = 1;
    deviceInfo.pQueueCreateInfos = &queueInfo;
    deviceInfo.enabledExtensionCount = portabilitySubset ? 2u : 1u;
    deviceInfo.ppEnabledExtensionNames = deviceExtensions.data();
    check(vkCreateDevice(physicalDevice, &deviceInfo, nullptr, &device), "vkCreateDevice");

    const auto deviceProc = [this](const char* entry) { return vkGetDeviceProcAddr(device, entry); };
#define LOAD_DEVICE(name) name = load<PFN_##name>(deviceProc, #name);
    DEVICE_FUNCTIONS(LOAD_DEVICE)
#undef LOAD_DEVICE

    vkGetDeviceQueue(device, queueFamily, 0, &queue);
    vkGetPhysicalDeviceMemoryProperties(physicalDevice, &memoryProperties);
    VkImageFormatProperties color{}, depth{};
    depthSupported = computeQueue && sourceFormat == VK_FORMAT_B8G8R8A8_UNORM &&
        vkGetPhysicalDeviceImageFormatProperties(physicalDevice, sourceFormat, VK_IMAGE_TYPE_2D,
            VK_IMAGE_TILING_OPTIMAL, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT |
              VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, 0, &color) ==
            VK_SUCCESS &&
        vkGetPhysicalDeviceImageFormatProperties(physicalDevice, depthFormat, VK_IMAGE_TYPE_2D,
            VK_IMAGE_TILING_OPTIMAL, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT, 0, &depth) ==
            VK_SUCCESS && color.maxExtent.width >= frameWidth && color.maxExtent.height >= frameHeight &&
        depth.maxExtent.width >= frameWidth && depth.maxExtent.height >= frameHeight;
    createUploadResources();
    if (computeQueue) {
        createCompositeResources();
        if (depthSupported)
            createDepthResources();
    }
}

void VulkanPresenter::State::createSurface()
{
    surface = platform->create(instance);
}

std::optional<QueueChoice> VulkanPresenter::State::findQueue(VkPhysicalDevice candidate) {
    std::uint32_t count = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(candidate, &count, nullptr);
    std::vector<VkQueueFamilyProperties> families(count);
    vkGetPhysicalDeviceQueueFamilyProperties(candidate, &count, families.data());
    std::optional<QueueChoice> graphics;
    for (std::uint32_t index = 0; index < count; ++index) {
        VkBool32 support = VK_FALSE;
        if (families[index].queueCount != 0 && (families[index].queueFlags & VK_QUEUE_GRAPHICS_BIT) != 0 &&
            vkGetPhysicalDeviceSurfaceSupportKHR(candidate, index, surface, &support) == VK_SUCCESS && support) {
            if ((families[index].queueFlags & VK_QUEUE_COMPUTE_BIT) != 0) {
                return QueueChoice{index, true};
            }
            if (!graphics) {
                graphics = QueueChoice{index, false};
            }
        }
    }
    return graphics;
}

std::optional<VkSurfaceFormatKHR> VulkanPresenter::State::findFormat(VkPhysicalDevice candidate, bool useSrgb)
{
    const auto formats = enumerate<VkSurfaceFormatKHR>([&](auto* count, VkSurfaceFormatKHR* entries) {
        return vkGetPhysicalDeviceSurfaceFormatsKHR(candidate, surface, count, entries);
    }, "vkGetPhysicalDeviceSurfaceFormatsKHR");
    for (const VkFormat format : surfaceFormats) {
        if (srgb(format) != useSrgb) {
            continue;
        }
        const auto compatible = std::ranges::find_if(formats, [format](const VkSurfaceFormatKHR& entry) {
            return entry.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR &&
                   (entry.format == format || entry.format == VK_FORMAT_UNDEFINED);
        });
        if (compatible == formats.end()) {
            continue;
        }
        VkFormatProperties props{};
        vkGetPhysicalDeviceFormatProperties(candidate, format, &props);
        if ((props.optimalTilingFeatures & VK_FORMAT_FEATURE_BLIT_DST_BIT) != 0) {
            return VkSurfaceFormatKHR{format, compatible->colorSpace};
        }
    }
    return std::nullopt;
}

void VulkanPresenter::State::chooseDevice()
{
    const auto devices = enumerate<VkPhysicalDevice>([&](auto* count, VkPhysicalDevice* entries) {
        return vkEnumeratePhysicalDevices(instance, count, entries);
    }, "vkEnumeratePhysicalDevices");
    int best = -1;
    for (const auto candidate : devices) {
        VkPhysicalDeviceProperties props{};
        vkGetPhysicalDeviceProperties(candidate, &props);
        const int score = deviceScore(props.deviceType);
        if (score <= best) {
            continue;
        }
        const auto deviceExtensions = enumerate<VkExtensionProperties>([&](auto* count, VkExtensionProperties* entries) {
            return vkEnumerateDeviceExtensionProperties(candidate, nullptr, count, entries);
        }, "vkEnumerateDeviceExtensionProperties");
        const bool supportsSwapchain = std::ranges::any_of(deviceExtensions, [](const VkExtensionProperties& entry) {
            return std::string_view(entry.extensionName) == VK_KHR_SWAPCHAIN_EXTENSION_NAME;
        });
        const bool subset = std::ranges::any_of(deviceExtensions, [](const auto& entry) {
            return std::string_view(entry.extensionName) == "VK_KHR_portability_subset";
        });
        const auto family = findQueue(candidate);
        VkSurfaceCapabilitiesKHR capabilities{};
        if (!supportsSwapchain || (subset && !supportsProperties2) || !family ||
            vkGetPhysicalDeviceSurfaceCapabilitiesKHR(candidate, surface, &capabilities) != VK_SUCCESS ||
            (capabilities.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_DST_BIT) == 0) {
            continue;
        }

        for (const bool useSrgb : {false, true}) {
            const VkFormat format = useSrgb ? VK_FORMAT_B8G8R8A8_SRGB : VK_FORMAT_B8G8R8A8_UNORM;
            VkFormatProperties formatProps{};
            vkGetPhysicalDeviceFormatProperties(candidate, format, &formatProps);
            VkImageFormatProperties imageProps{};
            if ((formatProps.optimalTilingFeatures & VK_FORMAT_FEATURE_BLIT_SRC_BIT) == 0 ||
                vkGetPhysicalDeviceImageFormatProperties(candidate, format, VK_IMAGE_TYPE_2D,
                    VK_IMAGE_TILING_OPTIMAL, VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                    0, &imageProps) != VK_SUCCESS || imageProps.maxExtent.width < frameWidth ||
                imageProps.maxExtent.height < frameHeight || !findFormat(candidate, useSrgb)) {
                continue;
            }
            physicalDevice = candidate;
            queueFamily = family->family;
            computeQueue = family->compute;
            portabilitySubset = subset;
            sourceFormat = format;
            name = props.deviceName;
            best = score;
            break;
        }
    }
    if (physicalDevice == VK_NULL_HANDLE) {
        throw std::runtime_error("No Vulkan device supports a compatible transfer swapchain");
    }
}

std::uint32_t VulkanPresenter::State::memoryType(std::uint32_t types, VkMemoryPropertyFlags required,
                                                VkMemoryPropertyFlags preferred) const
{
    auto fallback = memoryProperties.memoryTypeCount;
    for (std::uint32_t i = 0; i < memoryProperties.memoryTypeCount; ++i) {
        const auto properties = memoryProperties.memoryTypes[i].propertyFlags;
        if ((types & (1U << i)) == 0 || (properties & required) != required) {
            continue;
        }
        if ((properties & preferred) == preferred) {
            return i;
        }
        fallback = i;
    }
    if (fallback == memoryProperties.memoryTypeCount) {
        throw std::runtime_error("No compatible Vulkan memory type");
    }
    return fallback;
}

VkDeviceMemory VulkanPresenter::State::allocate(VkMemoryRequirements requirements, std::uint32_t type)
{
    VkDeviceMemory memory = VK_NULL_HANDLE;
    auto info = structure<VkMemoryAllocateInfo>(VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO);
    info.allocationSize = requirements.size;
    info.memoryTypeIndex = type;
    check(vkAllocateMemory(device, &info, nullptr, &memory), "vkAllocateMemory");
    return memory;
}

VkSemaphore VulkanPresenter::State::createSemaphore()
{
    const auto info = structure<VkSemaphoreCreateInfo>(VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO);
    VkSemaphore semaphore = VK_NULL_HANDLE;
    check(vkCreateSemaphore(device, &info, nullptr, &semaphore), "vkCreateSemaphore");
    return semaphore;
}

void VulkanPresenter::State::createUploadResources()
{
    auto buffer = structure<VkBufferCreateInfo>(VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO);
    buffer.size = computeQueue ? compositeBytes : frameBytes;
    buffer.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
    if (computeQueue) {
        buffer.usage |= VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
    }
    buffer.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    check(vkCreateBuffer(device, &buffer, nullptr, &stagingBuffer), "vkCreateBuffer");

    VkMemoryRequirements requirements{};
    vkGetBufferMemoryRequirements(device, stagingBuffer, &requirements);
    const auto type = memoryType(requirements.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT,
                                 VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    coherentStaging = (memoryProperties.memoryTypes[type].propertyFlags & VK_MEMORY_PROPERTY_HOST_COHERENT_BIT) != 0;
    stagingMemory = allocate(requirements, type);
    check(vkBindBufferMemory(device, stagingBuffer, stagingMemory, 0), "vkBindBufferMemory");
    check(vkMapMemory(device, stagingMemory, 0, VK_WHOLE_SIZE, 0, &staging), "vkMapMemory");

    auto image = structure<VkImageCreateInfo>(VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO);
    image.imageType = VK_IMAGE_TYPE_2D;
    image.format = sourceFormat;
    image.extent = {frameWidth, frameHeight, 1};
    image.mipLevels = 1;
    image.arrayLayers = 1;
    image.samples = VK_SAMPLE_COUNT_1_BIT;
    image.tiling = VK_IMAGE_TILING_OPTIMAL;
    image.usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    if (depthSupported)
        image.usage |= VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    image.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    image.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    check(vkCreateImage(device, &image, nullptr, &sourceImage), "vkCreateImage");
    vkGetImageMemoryRequirements(device, sourceImage, &requirements);
    sourceMemory = allocate(requirements, memoryType(requirements.memoryTypeBits, 0, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT));
    check(vkBindImageMemory(device, sourceImage, sourceMemory, 0), "vkBindImageMemory");

    auto pool = structure<VkCommandPoolCreateInfo>(VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO);
    pool.queueFamilyIndex = queueFamily;
    pool.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    check(vkCreateCommandPool(device, &pool, nullptr, &commandPool), "vkCreateCommandPool");
    auto command = structure<VkCommandBufferAllocateInfo>(VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO);
    command.commandPool = commandPool;
    command.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    command.commandBufferCount = 1;
    check(vkAllocateCommandBuffers(device, &command, &commands), "vkAllocateCommandBuffers");
    available = createSemaphore();

    auto fence = structure<VkFenceCreateInfo>(VK_STRUCTURE_TYPE_FENCE_CREATE_INFO);
    fence.flags = VK_FENCE_CREATE_SIGNALED_BIT;
    check(vkCreateFence(device, &fence, nullptr, &submitted), "vkCreateFence");
}

void VulkanPresenter::State::createCompositeResources() {
    auto buffer = structure<VkBufferCreateInfo>(VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO);
    buffer.size = frameBytes;
    buffer.usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
    buffer.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    check(vkCreateBuffer(device, &buffer, nullptr, &compositedBuffer),
          "vkCreateBuffer composite output");
    VkMemoryRequirements requirements{};
    vkGetBufferMemoryRequirements(device, compositedBuffer, &requirements);
    compositedMemory = allocate(requirements, memoryType(requirements.memoryTypeBits, 0,
                                                         VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT));
    check(vkBindBufferMemory(device, compositedBuffer, compositedMemory, 0),
          "vkBindBufferMemory composite output");

    constexpr std::array bindings{
        VkDescriptorSetLayoutBinding{0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1,
                                     VK_SHADER_STAGE_COMPUTE_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
        VkDescriptorSetLayoutBinding{1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1,
                                     VK_SHADER_STAGE_COMPUTE_BIT, nullptr},
    };
    auto setLayout = structure<VkDescriptorSetLayoutCreateInfo>(
        VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO);
    setLayout.bindingCount = static_cast<std::uint32_t>(bindings.size());
    setLayout.pBindings = bindings.data();
    check(vkCreateDescriptorSetLayout(device, &setLayout, nullptr, &compositeSetLayout),
          "vkCreateDescriptorSetLayout composite");

    constexpr VkDescriptorPoolSize poolSize{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
                                            static_cast<std::uint32_t>(bindings.size())};
    auto pool =
        structure<VkDescriptorPoolCreateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO);
    pool.maxSets = 1;
    pool.poolSizeCount = 1;
    pool.pPoolSizes = &poolSize;
    check(vkCreateDescriptorPool(device, &pool, nullptr, &compositePool),
          "vkCreateDescriptorPool composite");

    auto set =
        structure<VkDescriptorSetAllocateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO);
    set.descriptorPool = compositePool;
    set.descriptorSetCount = 1;
    set.pSetLayouts = &compositeSetLayout;
    check(vkAllocateDescriptorSets(device, &set, &compositeSet),
          "vkAllocateDescriptorSets composite");

    const std::array buffers{VkDescriptorBufferInfo{stagingBuffer, 0, compositeBytes},
                             VkDescriptorBufferInfo{compositedBuffer, 0, frameBytes}};
    std::array<VkWriteDescriptorSet, buffers.size()> writes{};
    for (std::uint32_t i = 0; i < writes.size(); ++i) {
        auto &write = writes[i];
        write = structure<VkWriteDescriptorSet>(VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET);
        write.dstSet = compositeSet;
        write.dstBinding = i;
        write.descriptorCount = 1;
        write.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        write.pBufferInfo = &buffers[i];
    }
    vkUpdateDescriptorSets(device, static_cast<std::uint32_t>(writes.size()), writes.data(), 0,
                           nullptr);

    constexpr VkPushConstantRange constants{VK_SHADER_STAGE_COMPUTE_BIT, 0,
                                            sizeof(CompositePlacement)};
    auto layout =
        structure<VkPipelineLayoutCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO);
    layout.setLayoutCount = 1;
    layout.pSetLayouts = &compositeSetLayout;
    layout.pushConstantRangeCount = 1;
    layout.pPushConstantRanges = &constants;
    check(vkCreatePipelineLayout(device, &layout, nullptr, &compositeLayout),
          "vkCreatePipelineLayout composite");

    auto shader = structure<VkShaderModuleCreateInfo>(VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO);
    shader.codeSize = sizeof(compositeSpirv);
    shader.pCode = compositeSpirv;
    VkShaderModule module = VK_NULL_HANDLE;
    check(vkCreateShaderModule(device, &shader, nullptr, &module),
          "vkCreateShaderModule composite");
    auto pipeline =
        structure<VkComputePipelineCreateInfo>(VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO);
    pipeline.layout = compositeLayout;
    pipeline.stage = structure<VkPipelineShaderStageCreateInfo>(
        VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO);
    pipeline.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
    pipeline.stage.module = module;
    pipeline.stage.pName = "main";
    const auto result =
        vkCreateComputePipelines(device, VK_NULL_HANDLE, 1, &pipeline, nullptr, &compositePipeline);
    vkDestroyShaderModule(device, module, nullptr);
    check(result, "vkCreateComputePipelines composite");
}

void VulkanPresenter::State::createDepthResources() {
    auto image = structure<VkImageCreateInfo>(VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO);
    image.imageType = VK_IMAGE_TYPE_2D;
    image.format = depthFormat;
    image.extent = {frameWidth, frameHeight, 1};
    image.mipLevels = image.arrayLayers = 1;
    image.samples = VK_SAMPLE_COUNT_1_BIT;
    image.tiling = VK_IMAGE_TILING_OPTIMAL;
    image.usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;
    check(vkCreateImage(device, &image, nullptr, &depthImage), "vkCreateImage for depth");
    VkMemoryRequirements requirements{};
    vkGetImageMemoryRequirements(device, depthImage, &requirements);
    depthMemory = allocate(requirements, memoryType(requirements.memoryTypeBits, 0,
                                                    VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT));
    check(vkBindImageMemory(device, depthImage, depthMemory, 0), "vkBindImageMemory for depth");
    auto view = structure<VkImageViewCreateInfo>(VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO);
    view.image = depthImage;
    view.viewType = VK_IMAGE_VIEW_TYPE_2D;
    view.format = depthFormat;
    view.subresourceRange = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, 1};
    check(vkCreateImageView(device, &view, nullptr, &depthView), "vkCreateImageView for depth");
    view.image = sourceImage;
    view.format = sourceFormat;
    view.subresourceRange = colorRange;
    check(vkCreateImageView(device, &view, nullptr, &colorView), "vkCreateImageView for world/UI");

    const std::array attachments{
        VkAttachmentDescription{0, sourceFormat, VK_SAMPLE_COUNT_1_BIT,
            VK_ATTACHMENT_LOAD_OP_CLEAR, VK_ATTACHMENT_STORE_OP_STORE,
            VK_ATTACHMENT_LOAD_OP_DONT_CARE, VK_ATTACHMENT_STORE_OP_DONT_CARE,
            VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL},
        VkAttachmentDescription{0, depthFormat, VK_SAMPLE_COUNT_1_BIT,
            VK_ATTACHMENT_LOAD_OP_CLEAR, VK_ATTACHMENT_STORE_OP_DONT_CARE,
            VK_ATTACHMENT_LOAD_OP_DONT_CARE, VK_ATTACHMENT_STORE_OP_DONT_CARE,
            VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL},
    };
    const VkAttachmentReference colorRef{0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
    const VkAttachmentReference depthRef{1, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL};
    VkSubpassDescription subpass{};
    subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    subpass.colorAttachmentCount = 1;
    subpass.pColorAttachments = &colorRef;
    subpass.pDepthStencilAttachment = &depthRef;
    const std::array dependencies{
        VkSubpassDependency{VK_SUBPASS_EXTERNAL, 0, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
            VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT,
            0, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT, 0},
        VkSubpassDependency{0, VK_SUBPASS_EXTERNAL, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
            VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
            VK_ACCESS_TRANSFER_READ_BIT, 0},
    };
    auto pass = structure<VkRenderPassCreateInfo>(VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO);
    pass.attachmentCount = static_cast<std::uint32_t>(attachments.size());
    pass.pAttachments = attachments.data();
    pass.subpassCount = 1;
    pass.pSubpasses = &subpass;
    pass.dependencyCount = static_cast<std::uint32_t>(dependencies.size());
    pass.pDependencies = dependencies.data();
    check(vkCreateRenderPass(device, &pass, nullptr, &depthPass), "vkCreateRenderPass world/UI");
    const std::array views{colorView, depthView};
    auto framebuffer = structure<VkFramebufferCreateInfo>(VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO);
    framebuffer.renderPass = depthPass;
    framebuffer.attachmentCount = static_cast<std::uint32_t>(views.size());
    framebuffer.pAttachments = views.data();
    framebuffer.width = frameWidth;
    framebuffer.height = frameHeight;
    framebuffer.layers = 1;
    check(vkCreateFramebuffer(device, &framebuffer, nullptr, &depthFramebuffer),
          "vkCreateFramebuffer world/UI");

    const VkPushConstantRange constants{depthStages, 0, sizeof(DepthPlacement)};
    auto layout = structure<VkPipelineLayoutCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO);
    layout.setLayoutCount = 1;
    layout.pSetLayouts = &compositeSetLayout;
    layout.pushConstantRangeCount = 1;
    layout.pPushConstantRanges = &constants;
    check(vkCreatePipelineLayout(device, &layout, nullptr, &depthLayout),
          "vkCreatePipelineLayout world/UI");
    std::array<VkPipelineShaderStageCreateInfo, 2> shaders{};
    const auto loadShader = [&](std::size_t index, VkShaderStageFlagBits stage,
                                std::span<const std::uint32_t> bytes) {
        auto shader = structure<VkShaderModuleCreateInfo>(VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO);
        shader.codeSize = bytes.size_bytes();
        shader.pCode = bytes.data();
        auto &info = shaders[index];
        info = structure<VkPipelineShaderStageCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO);
        info.stage = stage;
        info.pName = "main";
        check(vkCreateShaderModule(device, &shader, nullptr, &info.module),
              "vkCreateShaderModule world/UI");
    };
    auto vertex = structure<VkPipelineVertexInputStateCreateInfo>(
        VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO);
    auto assembler = structure<VkPipelineInputAssemblyStateCreateInfo>(
        VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO);
    assembler.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    const VkViewport viewport{0.0F, 0.0F, static_cast<float>(frameWidth),
                             static_cast<float>(frameHeight), 0.0F, 1.0F};
    const VkRect2D scissor{{0, 0}, {frameWidth, frameHeight}};
    auto viewState = structure<VkPipelineViewportStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO);
    viewState.viewportCount = viewState.scissorCount = 1;
    viewState.pViewports = &viewport;
    viewState.pScissors = &scissor;
    auto raster = structure<VkPipelineRasterizationStateCreateInfo>(
        VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO);
    raster.polygonMode = VK_POLYGON_MODE_FILL;
    raster.cullMode = VK_CULL_MODE_NONE;
    raster.frontFace = VK_FRONT_FACE_CLOCKWISE;
    raster.lineWidth = 1.0F;
    auto samples = structure<VkPipelineMultisampleStateCreateInfo>(
        VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO);
    samples.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    auto depth = structure<VkPipelineDepthStencilStateCreateInfo>(
        VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO);
    depth.depthTestEnable = depth.depthWriteEnable = VK_TRUE;
    depth.depthCompareOp = VK_COMPARE_OP_LESS;
    VkPipelineColorBlendAttachmentState output{};
    output.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                            VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
    auto blend = structure<VkPipelineColorBlendStateCreateInfo>(
        VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO);
    blend.attachmentCount = 1;
    blend.pAttachments = &output;
    auto pipeline = structure<VkGraphicsPipelineCreateInfo>(VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO);
    pipeline.stageCount = static_cast<std::uint32_t>(shaders.size());
    pipeline.pStages = shaders.data();
    pipeline.pVertexInputState = &vertex;
    pipeline.pInputAssemblyState = &assembler;
    pipeline.pViewportState = &viewState;
    pipeline.pRasterizationState = &raster;
    pipeline.pMultisampleState = &samples;
    pipeline.pDepthStencilState = &depth;
    pipeline.pColorBlendState = &blend;
    pipeline.layout = depthLayout;
    pipeline.renderPass = depthPass;
    const auto releaseShaders = [&] {
        for (const auto &shader : shaders)
            if (shader.module)
                vkDestroyShaderModule(device, shader.module, nullptr);
    };
    try {
        loadShader(0, VK_SHADER_STAGE_VERTEX_BIT, depthVertexSpirv);
        loadShader(1, VK_SHADER_STAGE_FRAGMENT_BIT, depthFragmentSpirv);
        check(vkCreateGraphicsPipelines(device, VK_NULL_HANDLE, 1, &pipeline, nullptr, &depthPipeline),
              "vkCreateGraphicsPipelines world/UI");
    } catch (...) {
        releaseShaders();
        throw;
    }
    releaseShaders();
}

void VulkanPresenter::State::depthComposite(const IndexedCompositeFrame &frame, bool reverseOrder) {
    const DepthPlacement placement{{frame.clippedWorldLeft(), frame.clippedWorldTop(),
                                    frame.worldIndex, needsAlpha ? 0xff000000U : 0U},
                                   reverseOrder ? 1u : 0u};
    std::array<VkClearValue, 2> clear{};
    clear[1].depthStencil.depth = 1.0F;
    auto begin = structure<VkRenderPassBeginInfo>(VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO);
    begin.renderPass = depthPass;
    begin.framebuffer = depthFramebuffer;
    begin.renderArea = {{0, 0}, {frameWidth, frameHeight}};
    begin.clearValueCount = static_cast<std::uint32_t>(clear.size());
    begin.pClearValues = clear.data();
    vkCmdBeginRenderPass(commands, &begin, VK_SUBPASS_CONTENTS_INLINE);
    vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, depthPipeline);
    vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, depthLayout, 0, 1,
                            &compositeSet, 0, nullptr);
    vkCmdPushConstants(commands, depthLayout, depthStages, 0, sizeof(placement), &placement);
    vkCmdDraw(commands, 3, 2, 0, 0);
    vkCmdEndRenderPass(commands);
}

void VulkanPresenter::State::verifyDepth() {
    if (!depthPipeline)
        return;
    struct Readback {
        State &state;
        VkBuffer buffer = VK_NULL_HANDLE;
        VkDeviceMemory memory = VK_NULL_HANDLE;
        void *mapping = nullptr;
        ~Readback() {
            if (buffer)
                static_cast<void>(state.vkDeviceWaitIdle(state.device));
            if (mapping) state.vkUnmapMemory(state.device, memory);
            if (buffer) state.vkDestroyBuffer(state.device, buffer, nullptr);
            if (memory) state.vkFreeMemory(state.device, memory, nullptr);
        }
    } read{*this};
    auto buffer = structure<VkBufferCreateInfo>(VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO);
    buffer.size = frameBytes;
    buffer.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    buffer.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    check(vkCreateBuffer(device, &buffer, nullptr, &read.buffer), "vkCreateBuffer readback");
    VkMemoryRequirements bytes{};
    vkGetBufferMemoryRequirements(device, read.buffer, &bytes);
    const auto type = memoryType(bytes.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT,
                                 VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    read.memory = allocate(bytes, type);
    check(vkBindBufferMemory(device, read.buffer, read.memory, 0), "vkBindBufferMemory readback");
    check(vkMapMemory(device, read.memory, 0, VK_WHOLE_SIZE, 0, &read.mapping),
          "vkMapMemory readback");

    std::vector<std::uint8_t> ui(framePixels);
    std::vector<std::uint32_t> world(framePixels), expected(framePixels);
    std::array<std::uint32_t, 256> colors{};
    for (std::uint32_t i = 0; i < colors.size(); ++i)
        colors[i] = i * 0x010103u & 0x00ffffffu;
    constexpr std::uint8_t cutout = 255;
    for (std::size_t i = 0; i < world.size(); ++i) {
        const auto x = i % frameWidth, y = i / frameWidth;
        ui[i] = (x / 16 + y / 24) % 3 == 0 ? cutout : static_cast<std::uint8_t>(i % 255);
        world[i] = static_cast<std::uint32_t>((x * 0x4003 + y * 0x503) & 0x00ffffff);
    }
    const IndexedCompositeFrame frame{ui, world, colors, -37, 29, cutout};
    composeIndexedFrame(frame, expected);
    upload(frame);
    flushUpload();

    for (const bool reverse : {false, true}) {
        check(vkResetCommandBuffer(commands, 0), "vkResetCommandBuffer readback");
        auto begin = structure<VkCommandBufferBeginInfo>(VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO);
        begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        check(vkBeginCommandBuffer(commands, &begin), "vkBeginCommandBuffer readback");
        depthComposite(frame, reverse);
        VkBufferImageCopy copy{};
        copy.imageSubresource = colorLayer;
        copy.imageExtent = {frameWidth, frameHeight, 1};
        vkCmdCopyImageToBuffer(commands, sourceImage, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                               read.buffer, 1, &copy);
        auto barrier = structure<VkBufferMemoryBarrier>(VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER);
        barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        barrier.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
        barrier.srcQueueFamilyIndex = barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        barrier.buffer = read.buffer;
        barrier.size = VK_WHOLE_SIZE;
        vkCmdPipelineBarrier(commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT,
                             0, 0, nullptr, 1, &barrier, 0, nullptr);
        check(vkEndCommandBuffer(commands), "vkEndCommandBuffer readback");
        check(vkResetFences(device, 1, &submitted), "vkResetFences readback");
        auto submit = structure<VkSubmitInfo>(VK_STRUCTURE_TYPE_SUBMIT_INFO);
        submit.commandBufferCount = 1;
        submit.pCommandBuffers = &commands;
        check(vkQueueSubmit(queue, 1, &submit, submitted), "vkQueueSubmit readback");
        check(vkWaitForFences(device, 1, &submitted, VK_TRUE, 5'000'000'000ull),
              "vkWaitForFences readback");
        if ((memoryProperties.memoryTypes[type].propertyFlags &
             VK_MEMORY_PROPERTY_HOST_COHERENT_BIT) == 0) {
            auto range = structure<VkMappedMemoryRange>(VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE);
            range.memory = read.memory;
            range.size = VK_WHOLE_SIZE;
            check(vkInvalidateMappedMemoryRanges(device, 1, &range),
                  "vkInvalidateMappedMemoryRanges readback");
        }
        if (std::memcmp(read.mapping, expected.data(), frameBytes) != 0)
            throw std::runtime_error("Vulkan depth compositor disagrees with legacy reference pixels");
        ++checkedDepthFrames;
    }
}

void VulkanPresenter::State::destroySwapchain()
{
    for (const auto semaphore : ready) {
        vkDestroySemaphore(device, semaphore, nullptr);
    }
    ready.clear();
    backbuffers.clear();
    if (swapchain != VK_NULL_HANDLE) {
        vkDestroySwapchainKHR(device, swapchain, nullptr);
        swapchain = VK_NULL_HANDLE;
    }
}

bool VulkanPresenter::State::recoverableSurfaceError(VkResult result)
{
    if (result == VK_ERROR_SURFACE_LOST_KHR && !platform->canRecreateOnWorker())
        return false;
    if (result == VK_ERROR_SURFACE_LOST_KHR || result == VK_ERROR_OUT_OF_DATE_KHR) {
        dirty = true;
        surfaceLost = result == VK_ERROR_SURFACE_LOST_KHR;
        return true;
    }
    return false;
}

bool VulkanPresenter::State::recreateSwapchain(VkExtent2D client)
{
    if (surfaceLost) {
        check(vkDeviceWaitIdle(device), "vkDeviceWaitIdle");
        destroySwapchain();
        vkDestroySurfaceKHR(instance, surface, nullptr);
        surface = VK_NULL_HANDLE;
        createSurface();
        VkBool32 supported = VK_FALSE;
        check(vkGetPhysicalDeviceSurfaceSupportKHR(physicalDevice, queueFamily, surface, &supported),
              "vkGetPhysicalDeviceSurfaceSupportKHR");
        if (!supported) {
            throw std::runtime_error("The rebuilt Vulkan surface requires another presentation queue");
        }
        surfaceLost = false;
    }

    VkSurfaceCapabilitiesKHR capabilities{};
    const auto result = vkGetPhysicalDeviceSurfaceCapabilitiesKHR(physicalDevice, surface, &capabilities);
    if (recoverableSurfaceError(result)) {
        return false;
    }
    check(result, "vkGetPhysicalDeviceSurfaceCapabilitiesKHR");
    if (capabilities.currentExtent.width == std::numeric_limits<std::uint32_t>::max()) {
        extent.width = std::clamp(client.width, capabilities.minImageExtent.width, capabilities.maxImageExtent.width);
        extent.height = std::clamp(client.height, capabilities.minImageExtent.height, capabilities.maxImageExtent.height);
    } else {
        extent = capabilities.currentExtent;
    }
    if (!extent.width || !extent.height || extentKey(extent) != extentKey(client)) {
        return false;
    }
    const auto format = findFormat(physicalDevice, srgb(sourceFormat));
    if (!format || (capabilities.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_DST_BIT) == 0) {
        throw std::runtime_error("Vulkan surface no longer supports the chosen transfer format");
    }

    auto info = structure<VkSwapchainCreateInfoKHR>(VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR);
    info.surface = surface;
    info.minImageCount = capabilities.minImageCount + 1;
    if (capabilities.maxImageCount != 0) {
        info.minImageCount = std::min(info.minImageCount, capabilities.maxImageCount);
    }
    info.imageFormat = format->format;
    info.imageColorSpace = format->colorSpace;
    info.imageExtent = extent;
    info.imageArrayLayers = 1;
    info.imageUsage = VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    info.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
    info.preTransform = capabilities.currentTransform;
    info.compositeAlpha = chooseAlpha(capabilities.supportedCompositeAlpha);
    info.presentMode = VK_PRESENT_MODE_FIFO_KHR;
    info.clipped = VK_TRUE;

    if (swapchain != VK_NULL_HANDLE) {
        check(vkDeviceWaitIdle(device), "vkDeviceWaitIdle");
        destroySwapchain();
    }
    const auto created = vkCreateSwapchainKHR(device, &info, nullptr, &swapchain);
    if (recoverableSurfaceError(created)) {
        return false;
    }
    check(created, "vkCreateSwapchainKHR");
    backbuffers = enumerate<VkImage>([&](auto* count, VkImage* entries) {
        return vkGetSwapchainImagesKHR(device, swapchain, count, entries);
    }, "vkGetSwapchainImagesKHR");
    ready.reserve(backbuffers.size());
    for (std::size_t i = 0; i < backbuffers.size(); ++i) {
        ready.push_back(createSemaphore());
    }
    needsAlpha = info.compositeAlpha != VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
    lastClientExtent = client;
    dirty = false;
    return true;
}

void VulkanPresenter::State::upload(std::span<const std::uint32_t> pixels)
{
    if (needsAlpha) {
        std::ranges::transform(pixels, static_cast<std::uint32_t*>(staging),
                               [](std::uint32_t pixel) { return pixel | 0xff000000U; });
    } else {
        std::memcpy(staging, pixels.data(), frameBytes);
    }
}

void VulkanPresenter::State::upload(const IndexedCompositeFrame &frame) {
    auto *bytes = static_cast<std::byte *>(staging);
    std::memcpy(bytes, frame.ui.data(), frame.ui.size_bytes());
    std::memcpy(bytes + framePixels, frame.world.data(), frame.world.size_bytes());
    std::memcpy(bytes + paletteOffset, frame.palette.data(), frame.palette.size_bytes());
}

void VulkanPresenter::State::flushUpload() {
    if (!coherentStaging) {
        auto range = structure<VkMappedMemoryRange>(VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE);
        range.memory = stagingMemory;
        range.size = VK_WHOLE_SIZE;
        check(vkFlushMappedMemoryRanges(device, 1, &range), "vkFlushMappedMemoryRanges");
    }
}

void VulkanPresenter::State::transition(VkImage image, VkImageLayout from, VkImageLayout to,
                                        VkAccessFlags srcAccess, VkAccessFlags dstAccess,
                                        VkPipelineStageFlags destinationStage)
{
    auto barrier = structure<VkImageMemoryBarrier>(VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER);
    barrier.srcAccessMask = srcAccess;
    barrier.dstAccessMask = dstAccess;
    barrier.oldLayout = from;
    barrier.newLayout = to;
    barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.image = image;
    barrier.subresourceRange = colorRange;
    vkCmdPipelineBarrier(commands, VK_PIPELINE_STAGE_TRANSFER_BIT, destinationStage, 0,
                         0, nullptr, 0, nullptr, 1, &barrier);
}

void VulkanPresenter::State::composite(const IndexedCompositeFrame &frame) {
    const CompositePlacement placement{frame.clippedWorldLeft(), frame.clippedWorldTop(),
                                       frame.worldIndex, needsAlpha ? 0xff000000U : 0U};
    vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_COMPUTE, compositePipeline);
    vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_COMPUTE, compositeLayout, 0, 1,
                            &compositeSet, 0, nullptr);
    vkCmdPushConstants(commands, compositeLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(placement),
                       &placement);
    vkCmdDispatch(commands, compositeGroupCount, 1, 1);

    auto barrier = structure<VkBufferMemoryBarrier>(VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER);
    barrier.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
    barrier.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
    barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.buffer = compositedBuffer;
    barrier.size = VK_WHOLE_SIZE;
    vkCmdPipelineBarrier(commands, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                         VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 1, &barrier, 0, nullptr);
}

void VulkanPresenter::State::record(VkImage backbuffer, const IndexedCompositeFrame *layers, int x,
                                    int y, int scale) {
    constexpr auto transfer = VK_PIPELINE_STAGE_TRANSFER_BIT;
    constexpr auto dst = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    constexpr auto src = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    constexpr auto write = VK_ACCESS_TRANSFER_WRITE_BIT;
    check(vkResetCommandBuffer(commands, 0), "vkResetCommandBuffer");
    auto begin = structure<VkCommandBufferBeginInfo>(VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO);
    begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    check(vkBeginCommandBuffer(commands, &begin), "vkBeginCommandBuffer");

    if (layers && depthPipeline) {
        depthComposite(*layers);
    } else {
        if (layers)
            composite(*layers);
        transition(sourceImage, VK_IMAGE_LAYOUT_UNDEFINED, dst, 0, write, transfer);
        VkBufferImageCopy copy{};
        copy.imageSubresource = colorLayer;
        copy.imageExtent = {frameWidth, frameHeight, 1};
        const auto uploadBuffer = layers ? compositedBuffer : stagingBuffer;
        vkCmdCopyBufferToImage(commands, uploadBuffer, sourceImage, dst, 1, &copy);
        transition(sourceImage, dst, src, write, VK_ACCESS_TRANSFER_READ_BIT, transfer);
    }

    transition(backbuffer, VK_IMAGE_LAYOUT_UNDEFINED, dst, 0, write, transfer);

    std::array<AxisSlice, 3> columns{};
    std::array<AxisSlice, 3> rows{};
    const auto columnCount = splitAxis(columns, Opening::width, x, scale, extent.width);
    const auto rowCount = splitAxis(rows, Opening::height, y, scale, extent.height);
    std::array<VkImageBlit, 9> regions{};
    std::uint32_t count = 0;
    for (std::uint32_t col = 0; col < columnCount; ++col) {
        for (std::uint32_t row = 0; row < rowCount; ++row) {
            const auto& horizontal = columns[col];
            const auto& vertical = rows[row];
            auto& region = regions[count++];
            region.srcSubresource = colorLayer;
            region.dstSubresource = colorLayer;
            region.srcOffsets[0] = {horizontal.sourceBegin, vertical.sourceBegin, 0};
            region.srcOffsets[1] = {horizontal.sourceEnd, vertical.sourceEnd, 1};
            region.dstOffsets[0] = {horizontal.destinationBegin, vertical.destinationBegin, 0};
            region.dstOffsets[1] = {horizontal.destinationEnd, vertical.destinationEnd, 1};
        }
    }
    const bool coversBackbuffer =
        count != 0 && columns[0].destinationBegin == 0 && rows[0].destinationBegin == 0 &&
        static_cast<std::uint32_t>(columns[columnCount - 1].destinationEnd) == extent.width &&
        static_cast<std::uint32_t>(rows[rowCount - 1].destinationEnd) == extent.height;
    if (!coversBackbuffer) {
        constexpr VkClearColorValue black{{0.0F, 0.0F, 0.0F, 1.0F}};
        vkCmdClearColorImage(commands, backbuffer, dst, &black, 1, &colorRange);
        if (count != 0) {
            transition(backbuffer, dst, dst, write, write, transfer);
        }
    }
    if (count != 0) {
        vkCmdBlitImage(commands, sourceImage, src, backbuffer, dst, count, regions.data(), VK_FILTER_NEAREST);
    }
    transition(backbuffer, dst, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, write, 0, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT);
    check(vkEndCommandBuffer(commands), "vkEndCommandBuffer");
}

bool VulkanPresenter::State::present(std::span<const std::uint32_t> pixels,
                                     const IndexedCompositeFrame *layers, int x, int y, int scale,
                                     VkExtent2D expectedClient) {
    if (!expectedClient.width || !expectedClient.height) {
        dirty = true;
        return false;
    }
    const auto key = extentKey(expectedClient);
    if (desiredExtent.load(std::memory_order_relaxed) != key)
        return false;
    if ((dirty || key != extentKey(lastClientExtent)) && !recreateSwapchain(expectedClient)) {
        return false;
    }

    // A busy presenter should yield to the host and use the next scene.
    const auto waited = vkWaitForFences(device, 1, &submitted, VK_TRUE, 0);
    if (waited == VK_TIMEOUT) {
        return false;
    }
    check(waited, "vkWaitForFences");

    std::uint32_t index = 0;
    const auto acquired =
        vkAcquireNextImageKHR(device, swapchain, 0, available, VK_NULL_HANDLE, &index);
    if (acquired == VK_TIMEOUT || acquired == VK_NOT_READY || recoverableSurfaceError(acquired)) {
        return false;
    }
    if (acquired != VK_SUBOPTIMAL_KHR) {
        check(acquired, "vkAcquireNextImageKHR");
    }
    if (layers) {
        upload(*layers);
    } else {
        upload(pixels);
    }
    flushUpload();
    record(backbuffers.at(index), layers, x, y, scale);
    check(vkResetFences(device, 1, &submitted), "vkResetFences");

    constexpr VkPipelineStageFlags waitStage = VK_PIPELINE_STAGE_TRANSFER_BIT;
    const auto semaphore = ready.at(index);
    auto submit = structure<VkSubmitInfo>(VK_STRUCTURE_TYPE_SUBMIT_INFO);
    submit.waitSemaphoreCount = 1;
    submit.pWaitSemaphores = &available;
    submit.pWaitDstStageMask = &waitStage;
    submit.commandBufferCount = 1;
    submit.pCommandBuffers = &commands;
    submit.signalSemaphoreCount = 1;
    submit.pSignalSemaphores = &semaphore;
    check(vkQueueSubmit(queue, 1, &submit, submitted), "vkQueueSubmit");

    auto present = structure<VkPresentInfoKHR>(VK_STRUCTURE_TYPE_PRESENT_INFO_KHR);
    present.waitSemaphoreCount = 1;
    present.pWaitSemaphores = &semaphore;
    present.swapchainCount = 1;
    present.pSwapchains = &swapchain;
    present.pImageIndices = &index;
    const auto presented = vkQueuePresentKHR(queue, &present);
    if (recoverableSurfaceError(presented)) {
        return false;
    }
    if (presented == VK_SUBOPTIMAL_KHR || acquired == VK_SUBOPTIMAL_KHR) {
        dirty = true;
    }
    if (presented != VK_SUBOPTIMAL_KHR) {
        check(presented, "vkQueuePresentKHR");
    }
    return true;
}

VulkanPresenter::State::~State()
{
    if (device != VK_NULL_HANDLE && vkDestroyDevice != nullptr) {
        if (vkDeviceWaitIdle != nullptr) {
            static_cast<void>(vkDeviceWaitIdle(device));
        }
        destroySwapchain();
        if (submitted) vkDestroyFence(device, submitted, nullptr);
        if (available) vkDestroySemaphore(device, available, nullptr);
        if (commandPool) vkDestroyCommandPool(device, commandPool, nullptr);
        if (depthPipeline) vkDestroyPipeline(device, depthPipeline, nullptr);
        if (depthLayout) vkDestroyPipelineLayout(device, depthLayout, nullptr);
        if (depthFramebuffer) vkDestroyFramebuffer(device, depthFramebuffer, nullptr);
        if (depthPass) vkDestroyRenderPass(device, depthPass, nullptr);
        if (colorView) vkDestroyImageView(device, colorView, nullptr);
        if (depthView) vkDestroyImageView(device, depthView, nullptr);
        if (depthImage) vkDestroyImage(device, depthImage, nullptr);
        if (depthMemory) vkFreeMemory(device, depthMemory, nullptr);
        if (compositePipeline)
            vkDestroyPipeline(device, compositePipeline, nullptr);
        if (compositeLayout)
            vkDestroyPipelineLayout(device, compositeLayout, nullptr);
        if (compositePool)
            vkDestroyDescriptorPool(device, compositePool, nullptr);
        if (compositeSetLayout)
            vkDestroyDescriptorSetLayout(device, compositeSetLayout, nullptr);
        if (compositedBuffer)
            vkDestroyBuffer(device, compositedBuffer, nullptr);
        if (compositedMemory)
            vkFreeMemory(device, compositedMemory, nullptr);
        if (sourceImage) vkDestroyImage(device, sourceImage, nullptr);
        if (sourceMemory) vkFreeMemory(device, sourceMemory, nullptr);
        if (staging) vkUnmapMemory(device, stagingMemory);
        if (stagingBuffer) vkDestroyBuffer(device, stagingBuffer, nullptr);
        if (stagingMemory) vkFreeMemory(device, stagingMemory, nullptr);
        vkDestroyDevice(device, nullptr);
    }
    if (surface) vkDestroySurfaceKHR(instance, surface, nullptr);
    if (instance && vkDestroyInstance) vkDestroyInstance(instance, nullptr);
}

struct VulkanPresenter::Worker {
    using Pixels = std::vector<std::uint32_t>;
    struct Frame {
        std::variant<Pixels, IndexedFrameSnapshot> pixels;
        int x, y, scale;
        bool maximized, fullscreen;
        VkExtent2D client{};
        std::uint64_t generation{};
    };

    explicit Worker(State &target) : target_(target), thread_([this] { run(); }) {}
    ~Worker() { finish(); }

    void submit(Frame frame, VkExtent2D client) {
        {
            const std::scoped_lock lock(mutex_);
            const auto desired = extentKey(client);
            if (target_.desiredExtent.exchange(desired, std::memory_order_relaxed) != desired)
                ++generation_;
            if (!client.width || !client.height) {
                pending_.reset();
                return;
            }
            frame.client = client;
            frame.generation = generation_;
            pending_ = std::move(frame);
        }
        wake_.notify_one();
    }

    void invalidate(VkExtent2D client) {
        {
            const std::scoped_lock lock(mutex_);
            ++generation_;
            target_.desiredExtent.store(extentKey(client), std::memory_order_relaxed);
            pending_.reset();
        }
        wake_.notify_one();
    }

    void finish() noexcept {
        {
            const std::scoped_lock lock(mutex_);
            stopping_ = true;
            pending_.reset();
        }
        wake_.notify_one();
        if (thread_.joinable())
            thread_.join();
    }

    VulkanPresentation takePresentation() {
        const std::scoped_lock lock(mutex_);
        return std::exchange(report_, {});
    }

  private:
    bool present(const Frame &frame) {
        try {
            if (const auto *indexed = std::get_if<IndexedFrameSnapshot>(&frame.pixels)) {
                const auto layers = indexed->view();
                return target_.present({}, &layers, frame.x, frame.y, frame.scale, frame.client);
            }
            return target_.present(std::get<Pixels>(frame.pixels), nullptr, frame.x, frame.y,
                                   frame.scale, frame.client);
        } catch (const VulkanFailure &failure) {
            if (target_.recoverableSurfaceError(failure.result))
                return false;
            throw;
        }
    }

    void run() {
        std::unique_lock lock(mutex_);
        while (!stopping_) {
            wake_.wait(lock, [&] { return stopping_ || pending_.has_value(); });
            if (stopping_)
                break;
            auto frame = std::move(*pending_);
            pending_.reset();
            bool shown = false;
            lock.unlock();
            try {
                shown = present(frame);
            } catch (const std::exception &error) {
                lock.lock();
                report_.error = error.what();
                pending_.reset();
                return;
            }
            lock.lock();
            if (frame.generation != generation_)
                continue;
            if (shown) {
                ++report_.frames;
                report_.indexed += std::holds_alternative<IndexedFrameSnapshot>(frame.pixels);
                report_.maximized += frame.maximized;
                report_.fullscreen += frame.fullscreen;
            } else if (!pending_ && !stopping_) {
                wake_.wait_for(lock, std::chrono::milliseconds{2}, [&] {
                    return stopping_ || pending_ || frame.generation != generation_;
                });
                if (!pending_ && !stopping_ && frame.generation == generation_)
                    pending_ = std::move(frame);
            }
        }
    }

    State &target_;
    std::mutex mutex_;
    std::condition_variable wake_;
    std::optional<Frame> pending_;
    VulkanPresentation report_;
    std::uint64_t generation_{};
    bool stopping_{};
    std::thread thread_;
};

VulkanPresenter::VulkanPresenter(std::unique_ptr<VulkanSurface> surface, bool verifyDepth)
    : state_(std::make_unique<State>()) {
    state_->initialize(std::move(surface));
    if (verifyDepth)
        state_->verifyDepth();
    worker_ = std::make_unique<Worker>(*state_);
}

VulkanPresenter::~VulkanPresenter() = default;

void VulkanPresenter::submit(std::span<const std::uint32_t> pixels, int x, int y, int scale,
                             bool maximized, bool fullscreen) {
    if (pixels.size() != framePixels || scale < 1)
        throw std::invalid_argument("Vulkan presentation requires a 640x480 frame and positive scale");
    worker_->submit({Worker::Pixels(pixels.begin(), pixels.end()), x, y, scale, maximized, fullscreen},
                    state_->platform->drawableExtent());
}

void VulkanPresenter::submit(IndexedFrameSnapshot frame, int x, int y, int scale, bool maximized,
                             bool fullscreen) {
    if (!supportsIndexedComposite() || scale < 1)
        throw std::invalid_argument("Vulkan compositing is invalid for the current device or scale");
    worker_->submit({std::move(frame), x, y, scale, maximized, fullscreen},
                    state_->platform->drawableExtent());
}

void VulkanPresenter::invalidate() {
    worker_->invalidate(state_->platform->drawableExtent());
}

void VulkanPresenter::finish() noexcept {
    worker_->finish();
}

VulkanPresentation VulkanPresenter::takePresentation() {
    return worker_->takePresentation();
}

bool VulkanPresenter::supportsIndexedComposite() const noexcept {
    return state_->compositePipeline != VK_NULL_HANDLE;
}

unsigned VulkanPresenter::verifiedDepthFrames() const noexcept {
    return state_->checkedDepthFrames;
}

const std::string& VulkanPresenter::deviceName() const noexcept
{
    return state_->name;
}

#undef DEVICE_FUNCTIONS
#undef INSTANCE_FUNCTIONS

} // namespace antcolonysim
