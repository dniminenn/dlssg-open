// ngx_probe: headless NGX DLSS Frame Generation check on native Linux Vulkan.
// Usage: ngx_probe <runtime dir> [eval]
// Reports what NGX says about DLSS-G on this GPU, creates the feature, and with "eval" runs one evaluation.
#include <vulkan/vulkan.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "nvsdk_ngx_vk.h"
#include "nvsdk_ngx_helpers_vk.h"
#include "nvsdk_ngx_helpers_dlssg_vk.h"

static const char* kProjectId = "7d4c2f0e-5b1a-4c38-9e61-2f8a6b3d9c10";

static void NVSDK_CONV ngx_log(const char* msg, NVSDK_NGX_Logging_Level, NVSDK_NGX_Feature) {
    fputs("ngx: ", stdout), fputs(msg, stdout);
    size_t n = strlen(msg);
    if (!n || msg[n - 1] != '\n') fputc('\n', stdout);
}

#define CHECK(x) do { VkResult r_ = (x); if (r_ != VK_SUCCESS) { printf("FAIL %s = %d\n", #x, r_); return 1; } } while (0)

struct Image {
    VkImage image = VK_NULL_HANDLE;
    VkDeviceMemory mem = VK_NULL_HANDLE;
    VkImageView view = VK_NULL_HANDLE;
    NVSDK_NGX_Resource_VK res{};
};

static uint32_t mem_type(VkPhysicalDevice pd, uint32_t bits, VkMemoryPropertyFlags want) {
    VkPhysicalDeviceMemoryProperties mp;
    vkGetPhysicalDeviceMemoryProperties(pd, &mp);
    for (uint32_t i = 0; i < mp.memoryTypeCount; i++)
        if ((bits & (1u << i)) && (mp.memoryTypes[i].propertyFlags & want) == want) return i;
    return 0;
}

static bool make_image(VkPhysicalDevice pd, VkDevice dev, VkFormat fmt, uint32_t w, uint32_t h, bool rw, Image& out) {
    VkImageCreateInfo ci{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    ci.imageType = VK_IMAGE_TYPE_2D, ci.format = fmt, ci.extent = {w, h, 1}, ci.mipLevels = 1, ci.arrayLayers = 1;
    ci.samples = VK_SAMPLE_COUNT_1_BIT, ci.tiling = VK_IMAGE_TILING_OPTIMAL;
    ci.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    if (vkCreateImage(dev, &ci, nullptr, &out.image) != VK_SUCCESS) return false;
    VkMemoryRequirements mr;
    vkGetImageMemoryRequirements(dev, out.image, &mr);
    VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    ai.allocationSize = mr.size, ai.memoryTypeIndex = mem_type(pd, mr.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (vkAllocateMemory(dev, &ai, nullptr, &out.mem) != VK_SUCCESS) return false;
    vkBindImageMemory(dev, out.image, out.mem, 0);
    VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    vi.image = out.image, vi.viewType = VK_IMAGE_VIEW_TYPE_2D, vi.format = fmt;
    vi.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    if (vkCreateImageView(dev, &vi, nullptr, &out.view) != VK_SUCCESS) return false;
    out.res = NVSDK_NGX_Create_ImageView_Resource_VK(out.view, out.image, vi.subresourceRange, fmt, w, h, rw);
    return true;
}

int main(int argc, char** argv) {
    setvbuf(stdout, nullptr, _IOLBF, 0);
    if (argc < 2) return printf("usage: %s <runtime dir> [eval]\n", argv[0]), 2;
    const bool eval = argc > 2 && !strcmp(argv[2], "eval");
    const uint32_t W = 1920, H = 1080;

    std::wstring wdir(argv[1], argv[1] + strlen(argv[1]));
    const wchar_t* paths[] = {wdir.c_str()};
    NVSDK_NGX_FeatureCommonInfo info{};
    info.PathListInfo.Path = paths, info.PathListInfo.Length = 1;
    info.LoggingInfo.LoggingCallback = ngx_log;
    info.LoggingInfo.MinimumLoggingLevel = NVSDK_NGX_LOGGING_LEVEL_VERBOSE;
    info.LoggingInfo.DisableOtherLoggingSinks = true;
    NVSDK_NGX_FeatureDiscoveryInfo d{};
    d.SDKVersion = NVSDK_NGX_Version_API;
    d.FeatureID = NVSDK_NGX_Feature_FrameGeneration;
    d.Identifier.IdentifierType = NVSDK_NGX_Application_Identifier_Type_Project_Id;
    d.Identifier.v.ProjectDesc.ProjectId = kProjectId;
    d.Identifier.v.ProjectDesc.EngineType = NVSDK_NGX_ENGINE_TYPE_CUSTOM;
    d.Identifier.v.ProjectDesc.EngineVersion = "1.0";
    d.ApplicationDataPath = wdir.c_str();
    d.FeatureInfo = &info;

    // instance
    std::vector<const char*> iext;
    {
        uint32_t n = 0;
        VkExtensionProperties* p = nullptr;
        NVSDK_NGX_Result r = NVSDK_NGX_VULKAN_GetFeatureInstanceExtensionRequirements(&d, &n, &p);
        printf("probe: instance extension requirements: %#x, %u\n", (unsigned)r, n);
        for (uint32_t i = 0; i < n && p; i++) printf("probe:   %s\n", p[i].extensionName), iext.push_back(p[i].extensionName);
    }
    VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
    app.pApplicationName = "ngx_probe", app.apiVersion = VK_API_VERSION_1_3;
    VkInstanceCreateInfo ici{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    ici.pApplicationInfo = &app, ici.enabledExtensionCount = (uint32_t)iext.size(), ici.ppEnabledExtensionNames = iext.data();
    VkInstance inst;
    CHECK(vkCreateInstance(&ici, nullptr, &inst));

    uint32_t npd = 8;
    VkPhysicalDevice pds[8], pd = VK_NULL_HANDLE;
    vkEnumeratePhysicalDevices(inst, &npd, pds);
    for (uint32_t i = 0; i < npd; i++) {
        VkPhysicalDeviceProperties pp;
        vkGetPhysicalDeviceProperties(pds[i], &pp);
        if (pp.vendorID == 0x10de && !pd) pd = pds[i], printf("probe: GPU %s (device %#x)\n", pp.deviceName, pp.deviceID);
    }
    if (!pd) return printf("FAIL no NVIDIA GPU\n"), 1;

    // device
    uint32_t nall = 0;
    vkEnumerateDeviceExtensionProperties(pd, nullptr, &nall, nullptr);
    std::vector<VkExtensionProperties> all(nall);
    vkEnumerateDeviceExtensionProperties(pd, nullptr, &nall, all.data());
    auto has = [&](const char* name) { for (auto& e : all) if (!strcmp(e.extensionName, name)) return true; return false; };
    std::vector<std::string> dext_s = {"VK_NVX_binary_import", "VK_NVX_image_view_handle", "VK_KHR_push_descriptor"};
    {
        uint32_t n = 0;
        VkExtensionProperties* p = nullptr;
        NVSDK_NGX_Result r = NVSDK_NGX_VULKAN_GetFeatureDeviceExtensionRequirements(inst, pd, &d, &n, &p);
        printf("probe: device extension requirements: %#x, %u\n", (unsigned)r, n);
        for (uint32_t i = 0; i < n && p; i++) {
            printf("probe:   %s%s\n", p[i].extensionName, has(p[i].extensionName) ? "" : " (device lacks it)");
            bool listed = false;
            for (auto& s : dext_s) listed |= s == p[i].extensionName;
            if (!listed && has(p[i].extensionName)) dext_s.push_back(p[i].extensionName);
        }
    }
    std::vector<const char*> dext;
    for (auto& s : dext_s) if (has(s.c_str())) dext.push_back(s.c_str());
    VkPhysicalDeviceVulkan13Features f13{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};
    VkPhysicalDeviceVulkan12Features f12{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES, &f13};
    VkPhysicalDeviceVulkan11Features f11{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES, &f12};
    VkPhysicalDeviceFeatures2 f2{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &f11};
    vkGetPhysicalDeviceFeatures2(pd, &f2);
    uint32_t nq = 0, qf = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(pd, &nq, nullptr);
    std::vector<VkQueueFamilyProperties> qs(nq);
    vkGetPhysicalDeviceQueueFamilyProperties(pd, &nq, qs.data());
    for (uint32_t i = 0; i < nq; i++)
        if ((qs[i].queueFlags & (VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT)) == (VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT)) { qf = i; break; }
    float prio = 1;
    VkDeviceQueueCreateInfo qci{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
    qci.queueFamilyIndex = qf, qci.queueCount = 1, qci.pQueuePriorities = &prio;
    VkDeviceCreateInfo dci{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, &f2};
    dci.queueCreateInfoCount = 1, dci.pQueueCreateInfos = &qci;
    dci.enabledExtensionCount = (uint32_t)dext.size(), dci.ppEnabledExtensionNames = dext.data();
    VkDevice dev;
    CHECK(vkCreateDevice(pd, &dci, nullptr, &dev));
    VkQueue queue;
    vkGetDeviceQueue(dev, qf, 0, &queue);

    // NGX
    NVSDK_NGX_Result r = NVSDK_NGX_VULKAN_Init_with_ProjectID(kProjectId, NVSDK_NGX_ENGINE_TYPE_CUSTOM, "1.0", wdir.c_str(), inst, pd, dev,
                                                              vkGetInstanceProcAddr, vkGetDeviceProcAddr, &info, NVSDK_NGX_Version_API);
    printf("probe: NGX init: %#x\n", (unsigned)r);
    if (NVSDK_NGX_FAILED(r)) return 1;
    NVSDK_NGX_Parameter* caps = nullptr;
    r = NVSDK_NGX_VULKAN_GetCapabilityParameters(&caps);
    if (NVSDK_NGX_FAILED(r) || !caps) return printf("FAIL capability parameters %#x\n", (unsigned)r), 1;
    int sr = 0, fg = 0, fg_drv = 0, fg_init = 0;
    unsigned most = 0;
    NVSDK_NGX_Parameter_GetI(caps, NVSDK_NGX_Parameter_SuperSampling_Available, &sr);
    NVSDK_NGX_Parameter_GetI(caps, NVSDK_NGX_Parameter_FrameGeneration_Available, &fg);
    NVSDK_NGX_Parameter_GetI(caps, NVSDK_NGX_Parameter_FrameGeneration_NeedsUpdatedDriver, &fg_drv);
    NVSDK_NGX_Parameter_GetI(caps, NVSDK_NGX_Parameter_FrameGeneration_FeatureInitResult, &fg_init);
    NVSDK_NGX_Parameter_GetUI(caps, NVSDK_NGX_DLSSG_Parameter_MultiFrameCountMax, &most);
    printf("probe: SuperSampling_Available=%d FrameGeneration_Available=%d NeedsUpdatedDriver=%d FeatureInitResult=%#x MultiFrameCountMax=%u\n",
           sr, fg, fg_drv, (unsigned)fg_init, most);

    // the feature
    VkCommandPoolCreateInfo pci{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    pci.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT, pci.queueFamilyIndex = qf;
    VkCommandPool pool;
    CHECK(vkCreateCommandPool(dev, &pci, nullptr, &pool));
    VkCommandBufferAllocateInfo cai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    cai.commandPool = pool, cai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY, cai.commandBufferCount = 1;
    VkCommandBuffer cmd;
    CHECK(vkAllocateCommandBuffers(dev, &cai, &cmd));
    VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    auto submit = [&]() -> VkResult {
        vkEndCommandBuffer(cmd);
        VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO};
        si.commandBufferCount = 1, si.pCommandBuffers = &cmd;
        VkResult s = vkQueueSubmit(queue, 1, &si, VK_NULL_HANDLE);
        if (s != VK_SUCCESS) return s;
        return vkQueueWaitIdle(queue);
    };

    NVSDK_NGX_Parameter* params = nullptr;
    r = NVSDK_NGX_VULKAN_AllocateParameters(&params);
    if (NVSDK_NGX_FAILED(r) || !params) return printf("FAIL allocate parameters %#x\n", (unsigned)r), 1;
    NVSDK_NGX_DLSSG_Create_Params cp{};
    cp.Width = W, cp.Height = H, cp.NativeBackbufferFormat = VK_FORMAT_R8G8B8A8_UNORM;
    cp.RenderWidth = W, cp.RenderHeight = H;
    NVSDK_NGX_Parameter_SetUI(params, NVSDK_NGX_DLSSG_Parameter_Width, W);
    NVSDK_NGX_Parameter_SetUI(params, NVSDK_NGX_DLSSG_Parameter_Height, H);
    NVSDK_NGX_Parameter_SetUI(params, NVSDK_NGX_DLSSG_Parameter_InternalWidth, W);
    NVSDK_NGX_Parameter_SetUI(params, NVSDK_NGX_DLSSG_Parameter_InternalHeight, H);
    NVSDK_NGX_Parameter_SetUI(params, NVSDK_NGX_DLSSG_Parameter_DynamicResolution, 0u);
    NVSDK_NGX_Handle* feature = nullptr;
    CHECK(vkBeginCommandBuffer(cmd, &bi));
    r = NGX_VK_CREATE_DLSSG(cmd, 1, 1, &feature, params, &cp);
    VkResult s = submit();
    printf("probe: create DLSS-G feature: %#x, handle %p, submit %d\n", (unsigned)r, (void*)feature, s);
    if (NVSDK_NGX_FAILED(r) || !feature) return 1;

    if (eval) {
        Image back, depth, mv, out;
        if (!make_image(pd, dev, VK_FORMAT_R8G8B8A8_UNORM, W, H, false, back) || !make_image(pd, dev, VK_FORMAT_R32_SFLOAT, W, H, false, depth) ||
            !make_image(pd, dev, VK_FORMAT_R16G16_SFLOAT, W, H, false, mv) || !make_image(pd, dev, VK_FORMAT_R8G8B8A8_UNORM, W, H, true, out))
            return printf("FAIL images\n"), 1;
        static float ident[4][4] = {{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}, {0, 0, 0, 1}};
        for (int frame = 0; frame < 3; frame++) {
            CHECK(vkBeginCommandBuffer(cmd, &bi));
            for (Image* im : {&back, &depth, &mv, &out}) {
                VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
                b.oldLayout = frame ? VK_IMAGE_LAYOUT_GENERAL : VK_IMAGE_LAYOUT_UNDEFINED, b.newLayout = VK_IMAGE_LAYOUT_GENERAL;
                b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
                b.image = im->image, b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
                b.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
                vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, nullptr, 0, nullptr, 1, &b);
                if (!frame) {
                    VkClearColorValue c{{0.2f, 0.4f, 0.6f, 1.0f}};
                    vkCmdClearColorImage(cmd, im->image, VK_IMAGE_LAYOUT_GENERAL, &c, 1, &b.subresourceRange);
                }
            }
            NVSDK_NGX_VK_DLSSG_Eval_Params ep{};
            ep.pBackbuffer = &back.res, ep.pDepth = &depth.res, ep.pMVecs = &mv.res, ep.pOutputInterpFrame = &out.res;
            NVSDK_NGX_DLSSG_Opt_Eval_Params o{};
            o.multiFrameCount = 1, o.multiFrameIndex = 1;
            memcpy(o.cameraViewToClip, ident, sizeof ident), memcpy(o.clipToCameraView, ident, sizeof ident);
            memcpy(o.clipToLensClip, ident, sizeof ident), memcpy(o.clipToPrevClip, ident, sizeof ident), memcpy(o.prevClipToClip, ident, sizeof ident);
            o.mvecScale[0] = o.mvecScale[1] = 1.0f;
            o.cameraUp[1] = 1, o.cameraRight[0] = 1, o.cameraFwd[2] = 1;
            o.cameraNear = 0.1f, o.cameraFar = 1000.0f, o.cameraFOV = 1.0f, o.cameraAspectRatio = (float)W / H;
            o.reset = frame == 0;
            o.mvecsSubrectSize = {W, H}, o.depthSubrectSize = {W, H}, o.backbufferSubrectSize = {W, H}, o.outputInterpSubrectSize = {W, H};
            NVSDK_NGX_Parameter_SetULL(params, NVSDK_NGX_DLSSG_Parameter_BackbufferFrameID, (unsigned long long)frame + 1);
            r = NGX_VK_EVALUATE_DLSSG(cmd, feature, params, &ep, &o);
            s = submit();
            printf("probe: evaluate frame %d: %#x, submit %d\n", frame, (unsigned)r, s);
            if (NVSDK_NGX_FAILED(r) || s != VK_SUCCESS) return 1;
        }
    }
    vkDeviceWaitIdle(dev);
    NVSDK_NGX_VULKAN_ReleaseFeature(feature);
    NVSDK_NGX_VULKAN_Shutdown1(dev);
    printf("probe: done\n");
    return 0;
}
