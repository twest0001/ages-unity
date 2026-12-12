// Diagnostics only: writes Vulkan timestamps into Unity's command buffer from plugin events, because Unity's own
// GPU timers (Recorder, ProfilerRecorder, FrameTimingManager, editor GPU profiler) report 0 on Vulkan in batch mode.
#define VK_NO_PROTOTYPES
#include <vulkan/vulkan.h>
#include "IUnityInterface.h"
#include "IUnityGraphics.h"
#include "IUnityGraphicsVulkan.h"

#define EXPORT extern "C" __attribute__((visibility("default")))

static const int kSlots = 256;

static IUnityGraphics* s_Graphics;
static IUnityGraphicsVulkan* s_Vulkan;
static VkDevice s_Device;
static VkQueryPool s_Pool;
static int s_EventBase;
static float s_Period; // nanoseconds per tick

static PFN_vkCmdResetQueryPool s_Reset;
static PFN_vkCmdWriteTimestamp s_Write;
static PFN_vkGetQueryPoolResults s_Results;

EXPORT void UNITY_INTERFACE_API UnityPluginLoad(IUnityInterfaces* interfaces)
{
    s_Graphics = interfaces->Get<IUnityGraphics>();
    s_Vulkan = interfaces->Get<IUnityGraphicsVulkan>();
}

static void UNITY_INTERFACE_API OnEvent(int eventId)
{
    int slot = eventId - s_EventBase;
    UnityVulkanRecordingState state;
    if (slot < 0 || slot >= kSlots || !s_Vulkan->CommandRecordingState(&state, kUnityVulkanGraphicsQueueAccess_DontCare)) return;
    s_Reset(state.commandBuffer, s_Pool, (uint32_t)slot, 1);
    s_Write(state.commandBuffer, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, s_Pool, (uint32_t)slot);
}

// Returns the first event id of the 256 timestamp slots, or -1 if Vulkan timestamps are unavailable.
EXPORT int VGTimingInit()
{
    if (s_Pool) return s_EventBase;
    if (!s_Graphics || !s_Vulkan || s_Graphics->GetRenderer() != kUnityGfxRendererVulkan) return -1;
    UnityVulkanInstance vk = s_Vulkan->Instance();
    auto gipa = vk.getInstanceProcAddr;
    auto gdpa = (PFN_vkGetDeviceProcAddr)gipa(vk.instance, "vkGetDeviceProcAddr");
    auto properties = (PFN_vkGetPhysicalDeviceProperties)gipa(vk.instance, "vkGetPhysicalDeviceProperties");
    auto create = (PFN_vkCreateQueryPool)gdpa(vk.device, "vkCreateQueryPool");
    s_Reset = (PFN_vkCmdResetQueryPool)gdpa(vk.device, "vkCmdResetQueryPool");
    s_Write = (PFN_vkCmdWriteTimestamp)gdpa(vk.device, "vkCmdWriteTimestamp");
    s_Results = (PFN_vkGetQueryPoolResults)gdpa(vk.device, "vkGetQueryPoolResults");

    VkPhysicalDeviceProperties p;
    properties(vk.physicalDevice, &p);
    s_Period = p.limits.timestampPeriod;
    if (!p.limits.timestampComputeAndGraphics) return -1;

    VkQueryPoolCreateInfo info = { VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO };
    info.queryType = VK_QUERY_TYPE_TIMESTAMP;
    info.queryCount = kSlots;
    s_Device = vk.device;
    if (create(s_Device, &info, nullptr, &s_Pool) != VK_SUCCESS) return -1;

    s_EventBase = s_Graphics->ReserveEventIDRange(kSlots);
    UnityVulkanPluginEventConfig config = {};
    config.renderPassPrecondition = kUnityVulkanRenderPass_EnsureOutside;
    config.graphicsQueueAccess = kUnityVulkanGraphicsQueueAccess_DontCare;
    for (int i = 0; i < kSlots; i++) s_Vulkan->ConfigureEvent(s_EventBase + i, &config);
    return s_EventBase;
}

EXPORT float VGTimingPeriodNs() { return s_Period; }
EXPORT UnityRenderingEvent VGTimingEventFunc() { return OnEvent; }

// Reads the first `count` slots. Call only after the GPU has finished them. Returns 1 if all were available.
EXPORT int VGTimingRead(uint64_t* ticks, int count)
{
    if (!s_Pool || count <= 0 || count > kSlots) return 0;
    uint64_t data[kSlots * 2];
    VkResult r = s_Results(s_Device, s_Pool, 0, (uint32_t)count, sizeof(data), data, 2 * sizeof(uint64_t),
                           VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WITH_AVAILABILITY_BIT);
    if (r != VK_SUCCESS) return 0;
    for (int i = 0; i < count; i++)
    {
        if (!data[i * 2 + 1]) return 0;
        ticks[i] = data[i * 2];
    }
    return 1;
}
