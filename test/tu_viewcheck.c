/*
 * tu_viewcheck: correctness test for mutable-format images (VK_IMAGE_CREATE_MUTABLE_FORMAT_BIT).
 *
 * Written to clear (or reject) experimental patch 0008, which keeps tiling and UBWC on
 * mutable images on the A22 even when a view swaps channel order or uses a UBWC-incompatible
 * format. Upstream falls back to linear for those because, on tiled images, the CCU ignores
 * the component swap while the TP honours it (fd6_pipe2swap).
 *
 * Per case: create a mutable image M (base format, optional format list), render a test
 * pattern into it through view format W (render-pass clear of a corner plus a drawn pattern,
 * or vkCmdClearColorImage first), then sample M through view format R with texelFetch into a
 * plain RGBA32F/RGBA32UI target. Both the sampled result and a raw copy of M are read back.
 *
 * Two independent checks:
 *   self   for 8-bit RGBA/BGRA bases: the drawn pixels in the raw copy must equal the pattern
 *          encoded in W's channel order (write check), and the sampled values must equal the
 *          raw bytes reinterpreted as R (read check). Needs no reference driver.
 *   hash   FNV-1a of the sampled and raw buffers, to compare against the stock driver and
 *          against Turnip with the experiment off.
 * size= is the image's memory size, ref= the same image without MUTABLE_FORMAT: equal sizes
 * mean the mutable image kept its normal (compressed) layout.
 *
 * usage: tu_viewcheck <driver.so> [case-substring]
 * env:   VC_DUMP=<prefix> writes <prefix>-<case>-{read,raw}.bin
 */
#define VK_NO_PROTOTYPES
#include <vulkan/vulkan.h>
#include <dlfcn.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "vc_tri_vert.h"
#include "vc_pattern_frag.h"
#include "vc_fetch_frag.h"
#include "vc_fetchu_frag.h"

struct hw_module_t;
struct hw_device_t;
struct hw_module_methods_t {
   int (*open)(const struct hw_module_t *, const char *, struct hw_device_t **);
};
struct hw_module_t {
   uint32_t tag;
   uint16_t module_api_version, hal_api_version;
   const char *id, *name, *author;
   struct hw_module_methods_t *methods;
   void *dso;
   uint64_t reserved[32 - 7];
};
struct hw_device_t {
   uint32_t tag, version;
   struct hw_module_t *module;
   uint64_t reserved[12];
   int (*close)(struct hw_device_t *);
};
struct hwvulkan_device_t {
   struct hw_device_t common;
   PFN_vkEnumerateInstanceExtensionProperties EnumerateInstanceExtensionProperties;
   PFN_vkCreateInstance CreateInstance;
   PFN_vkGetInstanceProcAddr GetInstanceProcAddr;
};

typedef PFN_vkVoidFunction (VKAPI_PTR *gipa_t)(VkInstance, const char *);
static gipa_t gipa;
static VkInstance inst;

#define CHECK(x)                                                              \
   do {                                                                       \
      VkResult _r = (x);                                                      \
      if (_r != VK_SUCCESS) {                                                 \
         printf("FAIL %s -> %d (line %d)\n", #x, _r, __LINE__);               \
         fflush(stdout);                                                      \
         _exit(3);                                                            \
      }                                                                       \
   } while (0)

#define FUNCS(X)                                                              \
   X(vkEnumeratePhysicalDevices) X(vkGetPhysicalDeviceProperties)             \
   X(vkGetPhysicalDeviceMemoryProperties) X(vkGetPhysicalDeviceFormatProperties) \
   X(vkGetPhysicalDeviceImageFormatProperties)                                \
   X(vkGetPhysicalDeviceQueueFamilyProperties) X(vkCreateDevice)              \
   X(vkGetDeviceQueue) X(vkCreateImage) X(vkDestroyImage)                     \
   X(vkGetImageMemoryRequirements) X(vkAllocateMemory) X(vkBindImageMemory)   \
   X(vkCreateImageView) X(vkCreateRenderPass) X(vkCreateFramebuffer)          \
   X(vkCreateShaderModule) X(vkCreatePipelineLayout)                          \
   X(vkCreateGraphicsPipelines) X(vkCreateCommandPool)                        \
   X(vkAllocateCommandBuffers) X(vkBeginCommandBuffer) X(vkEndCommandBuffer)  \
   X(vkResetCommandBuffer) X(vkCmdBeginRenderPass) X(vkCmdEndRenderPass)      \
   X(vkCmdBindPipeline) X(vkCmdDraw) X(vkCmdPushConstants)                    \
   X(vkCmdBindDescriptorSets) X(vkCmdPipelineBarrier) X(vkCmdClearColorImage) \
   X(vkQueueSubmit) X(vkQueueWaitIdle) X(vkCreateDescriptorSetLayout)         \
   X(vkCreateDescriptorPool) X(vkAllocateDescriptorSets)                      \
   X(vkUpdateDescriptorSets) X(vkCreateSampler) X(vkCreateBuffer)             \
   X(vkGetBufferMemoryRequirements) X(vkBindBufferMemory) X(vkMapMemory)      \
   X(vkCmdCopyImageToBuffer)
#define DECL(n) static PFN_##n n;
FUNCS(DECL)
#define LOAD(n)                                                               \
   n = (PFN_##n)gipa(inst, #n);                                               \
   if (!n) {                                                                  \
      printf("FAIL missing entrypoint %s\n", #n);                             \
      _exit(2);                                                               \
   }

enum { IW = 264, IH = 200, CORNER = 96, FLAT_Y = 160 };

static VkPhysicalDevice pd;
static VkDevice dev;
static VkQueue queue;
static VkCommandBuffer cb;
static VkPhysicalDeviceMemoryProperties mp;
static VkDescriptorSetLayout dsl;
static VkPipelineLayout pl;
static VkDescriptorPool dpool;
static VkSampler sampler;
static VkShaderModule m_vert, m_pattern, m_fetch, m_fetchu;

#define U8 VK_FORMAT_R8G8B8A8_UNORM
#define B8 VK_FORMAT_B8G8R8A8_UNORM
#define S8 VK_FORMAT_R8G8B8A8_SRGB
#define BS8 VK_FORMAT_B8G8R8A8_SRGB
#define N8 VK_FORMAT_R8G8B8A8_SNORM
#define I8 VK_FORMAT_R8G8B8A8_UINT
#define R32U VK_FORMAT_R32_UINT
#define R32F VK_FORMAT_R32_SFLOAT
#define A2B10 VK_FORMAT_A2B10G10R10_UNORM_PACK32
#define A2R10 VK_FORMAT_A2R10G10B10_UNORM_PACK32
#define RG16F VK_FORMAT_R16G16_SFLOAT
#define R11 VK_FORMAT_B10G11R11_UFLOAT_PACK32
#define H16 VK_FORMAT_R16G16B16A16_SFLOAT
#define H16U VK_FORMAT_R16G16B16A16_UINT
#define RG32U VK_FORMAT_R32G32_UINT

struct vc_case {
   const char *name;
   VkFormat base;
   int mutable_;
   int clear_img; /* vkCmdClearColorImage + LOAD instead of a render-pass clear */
   VkFormat w, r;
   int nlist;
   VkFormat list[12];
};

#define LIST(...) (int)(sizeof((VkFormat[]){__VA_ARGS__}) / sizeof(VkFormat)), {__VA_ARGS__}
#define WIDE U8, S8, B8, BS8, N8, I8, A2B10, RG16F, R32U, R32F, R11

static const struct vc_case cases[] = {
   {"plain_rgba",               U8,    0, 0, U8,    U8,    0, {0}},
   {"rgba_nolist_readbgra",     U8,    1, 0, U8,    B8,    0, {0}},
   {"rgba_nolist_writebgra",    U8,    1, 0, B8,    U8,    0, {0}},
   {"rgba_list_readbgra",       U8,    1, 0, U8,    B8,    LIST(U8, B8)},
   {"rgba_list_writebgra",      U8,    1, 0, B8,    U8,    LIST(U8, B8)},
   {"bgra_nolist_readrgba",     B8,    1, 0, B8,    U8,    0, {0}},
   {"rgba_nolist_clearimg_bgra", U8,   1, 1, U8,    B8,    0, {0}},
   {"rgba_srgb_read",           U8,    1, 0, U8,    S8,    LIST(U8, S8)},
   {"rgba_srgb_write",          U8,    1, 0, S8,    U8,    LIST(U8, S8)},
   {"rgba_snorm_read",          U8,    1, 0, U8,    N8,    LIST(U8, N8)},
   {"rgba_uint_read",           U8,    1, 0, U8,    R32U,  LIST(U8, R32U)},
   {"rgba_wide_readbgra",       U8,    1, 0, U8,    B8,    LIST(WIDE)},
   {"rgba_wide_readbgrasrgb",   U8,    1, 0, U8,    BS8,   LIST(WIDE)},
   {"rgba_wide_writebgra",      U8,    1, 0, B8,    U8,    LIST(WIDE)},
   {"a2b10_list_reada2r10",     A2B10, 1, 0, A2B10, A2R10, LIST(A2B10, A2R10)},
   {"a2b10_nolist_readrgba8",   A2B10, 1, 0, A2B10, U8,    0, {0}},
   {"r11_list_readuint",        R11,   1, 0, R11,   R32U,  LIST(R11, R32U)},
   {"rgba16f_list_readuint",    H16,   1, 0, H16,   H16U,  LIST(H16, H16U)},
   {"rgba16f_nolist_readrg32u", H16,   1, 0, H16,   RG32U, 0, {0}},
};

static int is_uint(VkFormat f)
{
   return f == I8 || f == R32U || f == H16U || f == RG32U;
}

static uint32_t bpp(VkFormat f)
{
   return (f == H16 || f == H16U || f == RG32U) ? 8 : 4;
}

static uint32_t find_mem(uint32_t bits, VkMemoryPropertyFlags want)
{
   for (uint32_t i = 0; i < mp.memoryTypeCount; i++)
      if ((bits & (1u << i)) && (mp.memoryTypes[i].propertyFlags & want) == want)
         return i;
   printf("FAIL no memory type\n");
   _exit(3);
}

static VkDeviceMemory bind_image(VkImage img, VkDeviceSize *size)
{
   VkMemoryRequirements mr;
   vkGetImageMemoryRequirements(dev, img, &mr);
   if (size)
      *size = mr.size;
   VkMemoryAllocateInfo ai = {.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
                              .allocationSize = mr.size,
                              .memoryTypeIndex =
                                 find_mem(mr.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)};
   VkDeviceMemory mem;
   CHECK(vkAllocateMemory(dev, &ai, NULL, &mem));
   CHECK(vkBindImageMemory(dev, img, mem, 0));
   return mem;
}

static VkBuffer make_buffer(VkDeviceSize size, void **map)
{
   VkBufferCreateInfo bci = {.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = size,
                             .usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT};
   VkBuffer buf;
   CHECK(vkCreateBuffer(dev, &bci, NULL, &buf));
   VkMemoryRequirements mr;
   vkGetBufferMemoryRequirements(dev, buf, &mr);
   VkMemoryAllocateInfo ai = {.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
                              .allocationSize = mr.size,
                              .memoryTypeIndex = find_mem(mr.memoryTypeBits,
                                                          VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                                                          VK_MEMORY_PROPERTY_HOST_COHERENT_BIT)};
   VkDeviceMemory mem;
   CHECK(vkAllocateMemory(dev, &ai, NULL, &mem));
   CHECK(vkBindBufferMemory(dev, buf, mem, 0));
   CHECK(vkMapMemory(dev, mem, 0, size, 0, map));
   return buf;
}

static VkImageView make_view(VkImage img, VkFormat f)
{
   VkImageViewCreateInfo vi = {.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
                               .image = img, .viewType = VK_IMAGE_VIEW_TYPE_2D, .format = f,
                               .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
   VkImageView v;
   CHECK(vkCreateImageView(dev, &vi, NULL, &v));
   return v;
}

static VkRenderPass make_pass(VkFormat f, VkAttachmentLoadOp load, VkImageLayout initial)
{
   VkAttachmentDescription a = {.format = f, .samples = VK_SAMPLE_COUNT_1_BIT,
                                .loadOp = load, .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
                                .stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE,
                                .stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE,
                                .initialLayout = initial,
                                .finalLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
   VkAttachmentReference ref = {0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
   VkSubpassDescription sp = {.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS,
                              .colorAttachmentCount = 1, .pColorAttachments = &ref};
   VkRenderPassCreateInfo rci = {.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO,
                                 .attachmentCount = 1, .pAttachments = &a,
                                 .subpassCount = 1, .pSubpasses = &sp};
   VkRenderPass rp;
   CHECK(vkCreateRenderPass(dev, &rci, NULL, &rp));
   return rp;
}

static VkFramebuffer make_fb(VkRenderPass rp, VkImageView v)
{
   VkFramebufferCreateInfo fci = {.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO,
                                  .renderPass = rp, .attachmentCount = 1, .pAttachments = &v,
                                  .width = IW, .height = IH, .layers = 1};
   VkFramebuffer fb;
   CHECK(vkCreateFramebuffer(dev, &fci, NULL, &fb));
   return fb;
}

static VkPipeline make_pipeline(VkRenderPass rp, VkShaderModule fs)
{
   VkPipelineShaderStageCreateInfo st[2] = {
      {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
       .stage = VK_SHADER_STAGE_VERTEX_BIT, .module = m_vert, .pName = "main"},
      {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
       .stage = VK_SHADER_STAGE_FRAGMENT_BIT, .module = fs, .pName = "main"}};
   VkPipelineVertexInputStateCreateInfo vi = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
   VkPipelineInputAssemblyStateCreateInfo ia = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO,
      .topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST};
   VkViewport vp = {0, 0, IW, IH, 0, 1};
   VkRect2D sc = {{0, 0}, {IW, IH}};
   VkPipelineViewportStateCreateInfo vps = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO,
      .viewportCount = 1, .pViewports = &vp, .scissorCount = 1, .pScissors = &sc};
   VkPipelineRasterizationStateCreateInfo rs = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO,
      .polygonMode = VK_POLYGON_MODE_FILL, .cullMode = VK_CULL_MODE_NONE, .lineWidth = 1.0f};
   VkPipelineMultisampleStateCreateInfo ms = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO,
      .rasterizationSamples = VK_SAMPLE_COUNT_1_BIT};
   VkPipelineDepthStencilStateCreateInfo ds = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
   VkPipelineColorBlendAttachmentState cba = {.colorWriteMask = 0xf};
   VkPipelineColorBlendStateCreateInfo cbs = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO,
      .attachmentCount = 1, .pAttachments = &cba};
   VkGraphicsPipelineCreateInfo gpi = {
      .sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, .stageCount = 2, .pStages = st,
      .pVertexInputState = &vi, .pInputAssemblyState = &ia, .pViewportState = &vps,
      .pRasterizationState = &rs, .pMultisampleState = &ms, .pDepthStencilState = &ds,
      .pColorBlendState = &cbs, .layout = pl, .renderPass = rp};
   VkPipeline p;
   CHECK(vkCreateGraphicsPipelines(dev, VK_NULL_HANDLE, 1, &gpi, NULL, &p));
   return p;
}

static VkShaderModule make_module(const uint32_t *code, size_t size)
{
   VkShaderModuleCreateInfo ci = {.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
                                  .codeSize = size, .pCode = code};
   VkShaderModule m;
   CHECK(vkCreateShaderModule(dev, &ci, NULL, &m));
   return m;
}

static void barrier(VkImage img, VkImageLayout from, VkImageLayout to, VkAccessFlags src_access,
                    VkAccessFlags dst_access, VkPipelineStageFlags src_stage,
                    VkPipelineStageFlags dst_stage)
{
   VkImageMemoryBarrier b = {.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
                             .srcAccessMask = src_access, .dstAccessMask = dst_access,
                             .oldLayout = from, .newLayout = to,
                             .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                             .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .image = img,
                             .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
   vkCmdPipelineBarrier(cb, src_stage, dst_stage, 0, 0, NULL, 0, NULL, 1, &b);
}

/* The pattern drawn by vc_pattern.frag at pixel (x, y), as 8-bit codes R, G, B, A. */
static int pattern_px(uint32_t x, uint32_t y, uint8_t out[4])
{
   if (x < CORNER && y < CORNER)
      return 0;
   if (y >= FLAT_Y) {
      x &= ~15u;
      y &= ~15u;
   }
   out[0] = (x * 7u + y * 3u) & 255u;
   out[1] = (x ^ y) & 255u;
   out[2] = (y * 5u + (x >> 2)) & 255u;
   out[3] = ((x >> 3) * 29u + (y >> 3) * 13u) & 255u;
   return 1;
}

static uint64_t fnv(const uint8_t *p, size_t n)
{
   uint64_t h = 1469598103934665603ull;
   for (size_t i = 0; i < n; i++)
      h = (h ^ p[i]) * 1099511628211ull;
   return h;
}

/* Memory byte position of the R, G, B, A channels for 8-bit 4-channel formats, or NULL. */
static const int *byte_order(VkFormat f)
{
   static const int rgba[4] = {0, 1, 2, 3}, bgra[4] = {2, 1, 0, 3};
   if (f == U8 || f == S8 || f == N8 || f == I8)
      return rgba;
   if (f == B8 || f == BS8)
      return bgra;
   return NULL;
}

/* Expected sampled value of raw memory bytes m[4] through view format f (self check). */
static int expect_read(VkFormat f, const uint8_t m[4], float ef[4], uint32_t eu[4])
{
   const int *o = byte_order(f);
   if (f == U8 || f == B8) {
      for (int c = 0; c < 4; c++)
         ef[c] = m[o[c]] / 255.0f;
      return 1;
   }
   if (f == N8) {
      for (int c = 0; c < 4; c++) {
         float v = (int8_t)m[o[c]] / 127.0f;
         ef[c] = v < -1.0f ? -1.0f : v;
      }
      return 1;
   }
   if (f == R32U) {
      eu[0] = m[0] | m[1] << 8 | m[2] << 16 | (uint32_t)m[3] << 24;
      eu[1] = 0;
      eu[2] = 0;
      eu[3] = 1;
      return 1;
   }
   return 0;
}

static void dump(const char *name, const char *what, const void *p, size_t n)
{
   const char *prefix = getenv("VC_DUMP");
   if (!prefix)
      return;
   char path[512];
   snprintf(path, sizeof(path), "%s-%s-%s.bin", prefix, name, what);
   FILE *f = fopen(path, "wb");
   if (!f || fwrite(p, 1, n, f) != n)
      printf("FAIL writing %s\n", path);
   if (f)
      fclose(f);
}

static int supported(const struct vc_case *c, VkImageUsageFlags usage)
{
   VkFormatProperties fw, fr;
   vkGetPhysicalDeviceFormatProperties(pd, c->w, &fw);
   vkGetPhysicalDeviceFormatProperties(pd, c->r, &fr);
   if (!(fw.optimalTilingFeatures & VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT))
      return 0;
   if (!(fr.optimalTilingFeatures & VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT))
      return 0;
   VkImageFormatProperties ifp;
   return vkGetPhysicalDeviceImageFormatProperties(
             pd, c->base, VK_IMAGE_TYPE_2D, VK_IMAGE_TILING_OPTIMAL, usage,
             c->mutable_ ? VK_IMAGE_CREATE_MUTABLE_FORMAT_BIT : 0, &ifp) == VK_SUCCESS;
}

static int run_case(const struct vc_case *c)
{
   const VkImageUsageFlags usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT |
                                   VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
                                   VK_IMAGE_USAGE_TRANSFER_DST_BIT;
   if (!supported(c, usage)) {
      printf("CASE %-26s SKIP unsupported\n", c->name);
      return 0;
   }
   VkImageFormatListCreateInfo list = {.sType = VK_STRUCTURE_TYPE_IMAGE_FORMAT_LIST_CREATE_INFO,
                                       .viewFormatCount = (uint32_t)c->nlist,
                                       .pViewFormats = c->list};
   VkImageCreateInfo ci = {.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
                           .pNext = c->nlist ? &list : NULL,
                           .flags = c->mutable_ ? VK_IMAGE_CREATE_MUTABLE_FORMAT_BIT : 0,
                           .imageType = VK_IMAGE_TYPE_2D, .format = c->base,
                           .extent = {IW, IH, 1}, .mipLevels = 1, .arrayLayers = 1,
                           .samples = VK_SAMPLE_COUNT_1_BIT, .tiling = VK_IMAGE_TILING_OPTIMAL,
                           .usage = usage};
   /* Reference size: the same image without MUTABLE_FORMAT. */
   VkImageCreateInfo ref_ci = ci;
   ref_ci.pNext = NULL;
   ref_ci.flags = 0;
   VkImage ref_img;
   CHECK(vkCreateImage(dev, &ref_ci, NULL, &ref_img));
   VkMemoryRequirements ref_mr;
   vkGetImageMemoryRequirements(dev, ref_img, &ref_mr);
   vkDestroyImage(dev, ref_img, NULL);

   VkImage m;
   CHECK(vkCreateImage(dev, &ci, NULL, &m));
   VkDeviceSize m_size;
   bind_image(m, &m_size);
   VkImageView wv = make_view(m, c->w), rv = make_view(m, c->r);

   const int ru = is_uint(c->r);
   VkFormat out_fmt = ru ? VK_FORMAT_R32G32B32A32_UINT : VK_FORMAT_R32G32B32A32_SFLOAT;
   VkImageCreateInfo oci = {.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
                            .imageType = VK_IMAGE_TYPE_2D, .format = out_fmt,
                            .extent = {IW, IH, 1}, .mipLevels = 1, .arrayLayers = 1,
                            .samples = VK_SAMPLE_COUNT_1_BIT, .tiling = VK_IMAGE_TILING_OPTIMAL,
                            .usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT |
                                     VK_IMAGE_USAGE_TRANSFER_SRC_BIT};
   VkImage out;
   CHECK(vkCreateImage(dev, &oci, NULL, &out));
   bind_image(out, NULL);
   VkImageView ov = make_view(out, out_fmt);

   VkRenderPass rp_w = make_pass(c->w, c->clear_img ? VK_ATTACHMENT_LOAD_OP_LOAD
                                                    : VK_ATTACHMENT_LOAD_OP_CLEAR,
                                 c->clear_img ? VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL
                                              : VK_IMAGE_LAYOUT_UNDEFINED);
   VkRenderPass rp_o = make_pass(out_fmt, VK_ATTACHMENT_LOAD_OP_DONT_CARE,
                                 VK_IMAGE_LAYOUT_UNDEFINED);
   VkFramebuffer fb_w = make_fb(rp_w, wv), fb_o = make_fb(rp_o, ov);
   VkPipeline p_w = make_pipeline(rp_w, m_pattern);
   VkPipeline p_o = make_pipeline(rp_o, ru ? m_fetchu : m_fetch);

   VkDescriptorSet set;
   VkDescriptorSetAllocateInfo dai = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
                                      .descriptorPool = dpool, .descriptorSetCount = 1,
                                      .pSetLayouts = &dsl};
   CHECK(vkAllocateDescriptorSets(dev, &dai, &set));
   VkDescriptorImageInfo dii = {sampler, rv, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
   VkWriteDescriptorSet wds = {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = set,
                               .descriptorCount = 1,
                               .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                               .pImageInfo = &dii};
   vkUpdateDescriptorSets(dev, 1, &wds, 0, NULL);

   const size_t out_bytes = (size_t)IW * IH * 16, raw_bytes = (size_t)IW * IH * bpp(c->base);
   void *out_map, *raw_map;
   VkBuffer out_buf = make_buffer(out_bytes, &out_map);
   VkBuffer raw_buf = make_buffer(raw_bytes, &raw_map);

   VkClearColorValue clear = {.float32 = {0.1f, 0.4f, 0.7f, 0.9f}};
   VkCommandBufferBeginInfo cbi = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
   CHECK(vkResetCommandBuffer(cb, 0));
   CHECK(vkBeginCommandBuffer(cb, &cbi));
   if (c->clear_img) {
      barrier(m, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 0,
              VK_ACCESS_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
              VK_PIPELINE_STAGE_TRANSFER_BIT);
      VkImageSubresourceRange range = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
      vkCmdClearColorImage(cb, m, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &clear, 1, &range);
      barrier(m, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
              VK_ACCESS_TRANSFER_WRITE_BIT,
              VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
              VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT);
   }
   VkClearValue cv = {.color = clear};
   VkRenderPassBeginInfo bi = {.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO,
                               .renderPass = rp_w, .framebuffer = fb_w,
                               .renderArea = {{0, 0}, {IW, IH}},
                               .clearValueCount = 1, .pClearValues = &cv};
   vkCmdBeginRenderPass(cb, &bi, VK_SUBPASS_CONTENTS_INLINE);
   vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, p_w);
   float pc[8] = {1, 1, 1, 1, 0, 0, 0, 0};
   vkCmdPushConstants(cb, pl, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(pc), pc);
   vkCmdDraw(cb, 3, 1, 0, 0);
   vkCmdEndRenderPass(cb);
   barrier(m, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
           VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT,
           VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);

   bi.renderPass = rp_o;
   bi.framebuffer = fb_o;
   bi.clearValueCount = 0;
   vkCmdBeginRenderPass(cb, &bi, VK_SUBPASS_CONTENTS_INLINE);
   vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, p_o);
   vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pl, 0, 1, &set, 0, NULL);
   vkCmdDraw(cb, 3, 1, 0, 0);
   vkCmdEndRenderPass(cb);

   barrier(out, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
           VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT,
           VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
   barrier(m, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
           VK_ACCESS_SHADER_READ_BIT, VK_ACCESS_TRANSFER_READ_BIT,
           VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
   VkBufferImageCopy reg = {.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
                            .imageExtent = {IW, IH, 1}};
   vkCmdCopyImageToBuffer(cb, out, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, out_buf, 1, &reg);
   vkCmdCopyImageToBuffer(cb, m, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, raw_buf, 1, &reg);
   CHECK(vkEndCommandBuffer(cb));
   VkSubmitInfo si = {.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .commandBufferCount = 1,
                      .pCommandBuffers = &cb};
   CHECK(vkQueueSubmit(queue, 1, &si, VK_NULL_HANDLE));
   CHECK(vkQueueWaitIdle(queue));

   const uint8_t *raw = raw_map;
   const float *of = out_map;
   const uint32_t *ou = out_map;

   /* Self checks (8-bit RGBA/BGRA bases only). */
   long wbad = -1, rbad = -1;
   char wfirst[96] = "", rfirst[128] = "";
   const int *wo = byte_order(c->w), *bo = byte_order(c->base);
   if (bpp(c->base) == 4 && bo && wo && (c->w == U8 || c->w == B8)) {
      /* The drawn pixel's channel ch lands in memory byte wo[ch]. */
      wbad = 0;
      for (uint32_t y = 0; y < IH; y++)
         for (uint32_t x = 0; x < IW; x++) {
            uint8_t p[4];
            if (!pattern_px(x, y, p))
               continue;
            const uint8_t *m4 = raw + ((size_t)y * IW + x) * 4;
            for (int ch = 0; ch < 4; ch++)
               if (m4[wo[ch]] != p[ch]) {
                  if (!wbad++)
                     snprintf(wfirst, sizeof(wfirst),
                              " first(%u,%u) mem=%02x%02x%02x%02x drawn=%02x%02x%02x%02x", x, y,
                              m4[0], m4[1], m4[2], m4[3], p[0], p[1], p[2], p[3]);
                  break;
               }
         }
   }
   if (bpp(c->base) == 4 && bo) {
      float ef[4];
      uint32_t eu[4];
      if (expect_read(c->r, raw, ef, eu)) {
         rbad = 0;
         for (size_t i = 0; i < (size_t)IW * IH; i++) {
            expect_read(c->r, raw + i * 4, ef, eu);
            int bad = 0;
            for (int ch = 0; ch < 4; ch++)
               bad |= ru ? ou[i * 4 + ch] != eu[ch]
                         : fabsf(of[i * 4 + ch] - ef[ch]) > 1e-5f;
            if (bad && !rbad++) {
               if (ru)
                  snprintf(rfirst, sizeof(rfirst), " first(%zu,%zu) got=%08x want=%08x",
                           i % IW, i / IW, ou[i * 4], eu[0]);
               else
                  snprintf(rfirst, sizeof(rfirst),
                           " first(%zu,%zu) got=%.3f,%.3f,%.3f,%.3f want=%.3f,%.3f,%.3f,%.3f",
                           i % IW, i / IW, of[i * 4], of[i * 4 + 1], of[i * 4 + 2],
                           of[i * 4 + 3], ef[0], ef[1], ef[2], ef[3]);
            }
         }
      }
   }

   char wres[16], rres[16];
   if (wbad < 0) strcpy(wres, "n/a"); else snprintf(wres, sizeof(wres), "%ld", wbad);
   if (rbad < 0) strcpy(rres, "n/a"); else snprintf(rres, sizeof(rres), "%ld", rbad);
   int fail = wbad > 0 || rbad > 0;
   printf("CASE %-26s %s size=%llu ref=%llu wbad=%s rbad=%s read=%016llx raw=%016llx%s%s\n",
          c->name, fail ? "FAIL" : "ok", (unsigned long long)m_size,
          (unsigned long long)ref_mr.size, wres, rres,
          (unsigned long long)fnv(out_map, out_bytes), (unsigned long long)fnv(raw, raw_bytes),
          wfirst, rfirst);
   fflush(stdout);
   dump(c->name, "read", out_map, out_bytes);
   dump(c->name, "raw", raw, raw_bytes);
   return fail;
}

int main(int argc, char **argv)
{
   if (argc < 2) {
      printf("usage: %s driver.so [case-substring]\n", argv[0]);
      return 1;
   }
   const char *only = argc > 2 ? argv[2] : NULL;
   void *h = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL);
   if (!h) {
      printf("FAIL dlopen: %s\n", dlerror());
      return 2;
   }
   PFN_vkCreateInstance create_instance = NULL;
   gipa = (gipa_t)dlsym(h, "vk_icdGetInstanceProcAddr");
   if (gipa) {
      create_instance = (PFN_vkCreateInstance)gipa(NULL, "vkCreateInstance");
   } else {
      struct hw_module_t *hmi = dlsym(h, "HMI");
      struct hw_device_t *hd = NULL;
      if (!hmi || hmi->methods->open(hmi, "vk0", &hd) || !hd) {
         printf("FAIL no usable driver entrypoint\n");
         return 2;
      }
      struct hwvulkan_device_t *hv = (struct hwvulkan_device_t *)hd;
      gipa = (gipa_t)hv->GetInstanceProcAddr;
      create_instance = hv->CreateInstance;
   }
   VkApplicationInfo app = {.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO,
                            .pApplicationName = "tu_viewcheck", .apiVersion = VK_API_VERSION_1_2};
   VkInstanceCreateInfo ici = {.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO,
                               .pApplicationInfo = &app};
   CHECK(create_instance(&ici, NULL, &inst));
   FUNCS(LOAD)

   uint32_t n = 1;
   vkEnumeratePhysicalDevices(inst, &n, &pd);
   if (!n) {
      printf("FAIL no physical device\n");
      return 3;
   }
   VkPhysicalDeviceProperties props;
   vkGetPhysicalDeviceProperties(pd, &props);
   printf("DRIVER %s (driverVersion 0x%x)\n", props.deviceName, props.driverVersion);
   vkGetPhysicalDeviceMemoryProperties(pd, &mp);
   uint32_t nq = 8, qfi = 0;
   VkQueueFamilyProperties qf[8];
   vkGetPhysicalDeviceQueueFamilyProperties(pd, &nq, qf);
   for (uint32_t i = 0; i < nq; i++)
      if (qf[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) {
         qfi = i;
         break;
      }
   float prio = 1.0f;
   VkDeviceQueueCreateInfo qci = {.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,
                                  .queueFamilyIndex = qfi, .queueCount = 1,
                                  .pQueuePriorities = &prio};
   VkDeviceCreateInfo dci = {.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,
                             .queueCreateInfoCount = 1, .pQueueCreateInfos = &qci};
   CHECK(vkCreateDevice(pd, &dci, NULL, &dev));
   vkGetDeviceQueue(dev, qfi, 0, &queue);
   VkCommandPoolCreateInfo cpi = {.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
                                  .flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT,
                                  .queueFamilyIndex = qfi};
   VkCommandPool pool;
   CHECK(vkCreateCommandPool(dev, &cpi, NULL, &pool));
   VkCommandBufferAllocateInfo cai = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
                                      .commandPool = pool,
                                      .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY,
                                      .commandBufferCount = 1};
   CHECK(vkAllocateCommandBuffers(dev, &cai, &cb));

   VkDescriptorSetLayoutBinding b = {0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1,
                                     VK_SHADER_STAGE_FRAGMENT_BIT, NULL};
   VkDescriptorSetLayoutCreateInfo dlci = {
      .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, .bindingCount = 1,
      .pBindings = &b};
   CHECK(vkCreateDescriptorSetLayout(dev, &dlci, NULL, &dsl));
   VkPushConstantRange pcr = {VK_SHADER_STAGE_FRAGMENT_BIT, 0, 32};
   VkPipelineLayoutCreateInfo plci = {.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
                                      .setLayoutCount = 1, .pSetLayouts = &dsl,
                                      .pushConstantRangeCount = 1, .pPushConstantRanges = &pcr};
   CHECK(vkCreatePipelineLayout(dev, &plci, NULL, &pl));
   VkDescriptorPoolSize ps = {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 64};
   VkDescriptorPoolCreateInfo dpci = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
                                      .maxSets = 64, .poolSizeCount = 1, .pPoolSizes = &ps};
   CHECK(vkCreateDescriptorPool(dev, &dpci, NULL, &dpool));
   VkSamplerCreateInfo sci = {.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO,
                              .magFilter = VK_FILTER_NEAREST, .minFilter = VK_FILTER_NEAREST,
                              .addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
                              .addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
                              .addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE};
   CHECK(vkCreateSampler(dev, &sci, NULL, &sampler));
   m_vert = make_module(vc_tri_vert, sizeof(vc_tri_vert));
   m_pattern = make_module(vc_pattern_frag, sizeof(vc_pattern_frag));
   m_fetch = make_module(vc_fetch_frag, sizeof(vc_fetch_frag));
   m_fetchu = make_module(vc_fetchu_frag, sizeof(vc_fetchu_frag));

   int fails = 0, ran = 0;
   for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
      if (only && !strstr(cases[i].name, only))
         continue;
      fails += run_case(&cases[i]);
      ran++;
   }
   printf("SUMMARY cases=%d self_check_failures=%d\n", ran, fails);
   return fails ? 1 : 0;
}
