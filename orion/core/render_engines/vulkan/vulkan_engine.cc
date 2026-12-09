// Copyright 2025 Max Morgan

#include "orion/core/render_engines/vulkan/vulkan_engine.h"

#include <SDL.h>
#include <SDL_vulkan.h>
#include <VkBootstrap.h>
#include <fmt/printf.h>
#include <vulkan/vulkan_core.h>

#include <algorithm>
#include <cstdio>
#include <glm/gtx/transform.hpp>
#include <memory>
#include <numeric>
#include <string>
#include <utility>
#include <vector>

#include "orion/entity/components/transform.h"
#define GLM_ENABLE_EXPERIMENTAL
#include <glm/gtx/euler_angles.hpp>
#include <glm/gtx/matrix_decompose.hpp>

#include "SDL_video.h"
#include "orion/core/engine_types.h"
#include "orion/core/render_engines/vulkan/vulkan_descriptors.h"
#include "orion/core/render_engines/vulkan/vulkan_images.h"
#include "orion/core/render_engines/vulkan/vulkan_initializers.h"
#include "orion/core/render_engines/vulkan/vulkan_loaders.h"
#include "orion/core/render_engines/vulkan/vulkan_pipelines.h"
#include "orion/core/render_engines/vulkan/vulkan_types.h"
#include "orion/util/logger.h"

#define VMA_IMPLEMENTATION
#define VMA_ASSERT_LEAK
#include "third_party/vma/vk_mem_alloc.h"

VulkanEngine* loadedEngine = nullptr;

// TODO: Implement
void VulkanEngine::loadObject(engine::MeshAsset mesh) {
  std::shared_ptr<MeshAsset> newmesh = std::make_shared<MeshAsset>();
  for (auto s : mesh.surfaces) {
    newmesh->meshBuffers = this->uploadMesh(mesh.meshBuffers.indexBuffer,
                                            mesh.meshBuffers.vertexBuffer);
  }

  // mainDrawContext.OpaqueSurfaces.push_back(newmesh);
};

bool VulkanEngine::init(AppState& state) {
  this->state.shadersPath = state.assetsPath + "/shaders/";

  // We initialize SDL and create a window with it.
  SDL_Init(SDL_INIT_VIDEO);

  SDL_WindowFlags window_flags =
      (SDL_WindowFlags)(SDL_WINDOW_VULKAN | SDL_WINDOW_RESIZABLE);

  _window = SDL_CreateWindow(state.appName.c_str(), SDL_WINDOWPOS_UNDEFINED,
                             SDL_WINDOWPOS_UNDEFINED, _windowExtent.width,
                             _windowExtent.height, window_flags);
  init_vulkan(state);
  init_swapchain();
  init_commands();
  init_sync_structures();
  init_descriptors();
  init_pipelines();
  init_default_data();
  _isInitialized = true;
  return true;
}

void VulkanEngine::set_camera(Camera* camera) { mainCamera = camera; }

void VulkanEngine::cleanup() {
  if (_isInitialized) {
    vkDeviceWaitIdle(_device);

    metalRoughMaterial.clear_resources(_device);

    loadedScenes.clear();

    for (int i = 0; i < MAX_CONCURRENT_FRAMES; i++) {
      _frames[i]._deletionQueue.flush();
      vkDestroyCommandPool(_device, _frames[i]._commandPool, nullptr);

      // destroy sync objects
      vkDestroyFence(_device, _frames[i]._renderFence, nullptr);
    }
    for (size_t i = 0; i < presentCompleteSemaphores.size(); i++) {
      vkDestroySemaphore(_device, presentCompleteSemaphores[i], nullptr);
    }
    for (size_t i = 0; i < renderCompleteSemaphores.size(); i++) {
      vkDestroySemaphore(_device, renderCompleteSemaphores[i], nullptr);
    }
    // TODO: Seems like a duplicate now
    for (auto& mesh : meshes) {
      destroy_buffer(mesh->meshBuffers.indexBuffer);
      destroy_buffer(mesh->meshBuffers.vertexBuffer);
    }
    for (auto& buffers : uploadedMeshBuffers) {
      destroy_buffer(buffers.vertexBuffer);
      destroy_buffer(buffers.indexBuffer);
    }
    uploadedMeshBuffers.clear();

    _mainDeletionQueue.flush();

    destroy_swapchain();
    vkDestroySurfaceKHR(_instance, _surface, nullptr);
    vkDestroyDevice(_device, nullptr);

    vkb::destroy_debug_utils_messenger(_instance, _debug_messenger);
    vkDestroyInstance(_instance, nullptr);
    SDL_DestroyWindow(_window);
  }

  // clear engine pointer
  loadedEngine = nullptr;
}

void VulkanEngine::loadScene(std::string_view fileName) {
  // Based on filetype :q
  std::string structurePath = {fileName.data()};
  auto structureFile = vkutil::loadGltfBinary(this, structurePath);

  assert(structureFile.has_value());

  loadedScenes["structure"] = *structureFile;
}

//> Draw calls
void VulkanEngine::draw_background(VkCommandBuffer cmd) {
  // bind the gradient drawing compute pipeline
  vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, _gradientPipeline);

  // bind the descriptor set containing the draw image for the compute pipeline
  vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE,
                          _gradientPipelineLayout, 0, 1, &_drawImageDescriptors,
                          0, nullptr);

  // execute the compute pipeline dispatch. We are using 16x16 workgroup size so
  // we need to divide by it
  vkCmdDispatch(cmd, std::ceil(_drawImage.imageExtent.width / 16.0),
                std::ceil(_drawImage.imageExtent.height / 16.0), 1);
}

void VulkanEngine::draw_geometry(VkCommandBuffer cmd, engine::DrawContext ctx) {
  VkRenderingAttachmentInfo colorAttachment = vkinit::attachment_info(
      _drawImage.imageView, nullptr, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
  VkRenderingAttachmentInfo depthAttachment = vkinit::depth_attachment_info(
      _depthImage.imageView, VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL);

  VkRenderingInfo renderInfo =
      vkinit::rendering_info(_drawExtent, &colorAttachment, &depthAttachment);
  vkCmdBeginRendering(cmd, &renderInfo);

  // set dynamic viewport and scissor
  VkViewport viewport = {};
  viewport.x = 0;
  viewport.y = 0;
  viewport.width = _drawExtent.width;
  viewport.height = _drawExtent.height;
  viewport.minDepth = 0.f;
  viewport.maxDepth = 1.f;

  vkCmdSetViewport(cmd, 0, 1, &viewport);

  VkRect2D scissor = {};
  scissor.offset.x = 0;
  scissor.offset.y = 0;
  scissor.extent.width = viewport.width;
  scissor.extent.height = viewport.height;

  vkCmdSetScissor(cmd, 0, 1, &scissor);

  // Allocate descriptor sets for this frame
  AllocatedBuffer gpuSceneDataBuffer =
      create_buffer(sizeof(GPUSceneData), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
                    VMA_MEMORY_USAGE_CPU_TO_GPU);

  // add it to the deletion queue of this frame so it gets deleted once its been
  // used
  get_current_frame()._deletionQueue.push_function(
      [=, this]() { destroy_buffer(gpuSceneDataBuffer); });

  // write the buffer
  GPUSceneData* sceneUniformData = reinterpret_cast<GPUSceneData*>(
      gpuSceneDataBuffer.allocation->GetMappedData());
  *sceneUniformData = sceneData;

  // create a descriptor set that binds that buffer and update it
  VkDescriptorSet globalDescriptor =
      get_current_frame()._frameDescriptors.allocate(
          _device, _gpuSceneDataDescriptorLayout);

  DescriptorWriter writer;
  writer.write_buffer(0, gpuSceneDataBuffer.buffer, sizeof(GPUSceneData), 0,
                      VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER);
  writer.update_set(_device, globalDescriptor);

  auto draw = [&](const RenderObject& draw) {
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
                      draw.material->pipeline->pipeline);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
                            draw.material->pipeline->layout, 0, 1,
                            &globalDescriptor, 0, nullptr);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
                            draw.material->pipeline->layout, 1, 1,
                            &draw.material->materialSet, 0, nullptr);

    vkCmdBindIndexBuffer(cmd, draw.indexBuffer, 0, VK_INDEX_TYPE_UINT32);

    GPUDrawPushConstants pushConstants;
    pushConstants.vertexBuffer = draw.vertexBufferAddress;
    pushConstants.worldMatrix = draw.transform->worldMatrix;
    vkCmdPushConstants(cmd, draw.material->pipeline->layout,
                       VK_SHADER_STAGE_VERTEX_BIT, 0,
                       sizeof(GPUDrawPushConstants), &pushConstants);

    vkCmdDrawIndexed(cmd, draw.indexCount, 1, draw.firstIndex, 0, 0);
  };

  // TODO: Hardcoded to one opaque pass and one transparent pass. Should at some
  // point support multiple materials
  for (auto& r : ctx.OpaqueSurfaces) {
    draw(*r);
  }

  for (auto& r : ctx.TransparentSurfaces) {
    draw(*r);
  }
  // end TODO

  vkCmdEndRendering(cmd);
  // we delete the draw commands now that we processed them
  mainDrawContext.OpaqueSurfaces.clear();
  mainDrawContext.TransparentSurfaces.clear();
}

void VulkanEngine::draw(engine::DrawContext ctx) {
  update_scene();
  //> draw_1
  // wait until the gpu has finished rendering the last frame. Timeout of 1
  // second
  VK_CHECK(vkWaitForFences(_device, 1, &get_current_frame()._renderFence, true,
                           1000000000));

  // Flush previous descriptor sets
  get_current_frame()._deletionQueue.flush();
  get_current_frame()._frameDescriptors.clear_pools(_device);

  VK_CHECK(vkResetFences(_device, 1, &get_current_frame()._renderFence));
  get_current_frame()._deletionQueue.flush();  // Clean up any per-frame objects
                                               // created last frame.
  //< draw_1

  //> draw_2
  // request image from the swapchain
  uint32_t swapchainImageIndex;

  VkResult e =
      vkAcquireNextImageKHR(_device, _swapchain, 1000000000,
                            presentCompleteSemaphores[currentSemaphore],
                            nullptr, &swapchainImageIndex);
  if (e == VK_ERROR_OUT_OF_DATE_KHR) {
    resize_requested = true;
    return;
  }  // Set our draw image size based on the image we obtained
  _drawExtent.height =
      std::min(_swapchainExtent.height, _drawImage.imageExtent.height);
  _drawExtent.width =
      std::min(_swapchainExtent.width, _drawImage.imageExtent.width);
  //< draw_2

  //> draw_3
  // naming it cmd for shorter writing
  VkCommandBuffer cmd = get_current_frame()._mainCommandBuffer;

  // now that we are sure that the commands finished executing, we can safely
  // reset the command buffer to begin recording again.
  VK_CHECK(vkResetCommandBuffer(cmd, 0));

  // begin the command buffer recording. We will use this command buffer exactly
  // once, so we want to let vulkan know that
  VkCommandBufferBeginInfo cmdBeginInfo = vkinit::command_buffer_begin_info(
      VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT);

  VK_CHECK(vkBeginCommandBuffer(cmd, &cmdBeginInfo));

  // transition our main draw image into general layout so we can write into it
  // we will overwrite it all so we dont care about what was the older layout
  vkutil::transition_image(cmd, _drawImage.image, VK_IMAGE_LAYOUT_UNDEFINED,
                           VK_IMAGE_LAYOUT_GENERAL);

  draw_background(cmd);

  // prepare images for drawing geometry
  vkutil::transition_image(cmd, _drawImage.image, VK_IMAGE_LAYOUT_GENERAL,
                           VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);

  vkutil::transition_image(cmd, _depthImage.image, VK_IMAGE_LAYOUT_UNDEFINED,
                           VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL);
  draw_geometry(cmd, ctx);

  // transition the draw image and the swapchain image into their correct
  // transfer layouts
  vkutil::transition_image(cmd, _drawImage.image,
                           VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                           VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
  vkutil::transition_image(cmd, _swapchainImages[swapchainImageIndex],
                           VK_IMAGE_LAYOUT_UNDEFINED,
                           VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);

  // execute a copy from the draw image into the swapchain
  vkutil::copy_image_to_image(cmd, _drawImage.image,
                              _swapchainImages[swapchainImageIndex],
                              _drawExtent, _swapchainExtent);

  // set swapchain image layout to Present so we can show it on the screen
  vkutil::transition_image(cmd, _swapchainImages[swapchainImageIndex],
                           VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                           VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);

  // finalize the command buffer (we can no longer add commands, but it can now
  // be executed)
  VK_CHECK(vkEndCommandBuffer(cmd));  //< draw_4

  //> draw_5
  // prepare the submission to the queue.
  // we want to wait on the _presentSemaphore, as that semaphore is signaled
  // when the swapchain is ready we will signal the _renderSemaphore, to signal
  // that rendering has finished

  VkCommandBufferSubmitInfo cmdinfo = vkinit::command_buffer_submit_info(cmd);

  VkSemaphoreSubmitInfo waitInfo = vkinit::semaphore_submit_info(
      VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT_KHR,
      presentCompleteSemaphores[currentSemaphore]);
  VkSemaphoreSubmitInfo signalInfo =
      vkinit::semaphore_submit_info(VK_PIPELINE_STAGE_2_ALL_GRAPHICS_BIT,
                                    renderCompleteSemaphores[currentSemaphore]);

  VkSubmitInfo2 submit = vkinit::submit_info(&cmdinfo, &signalInfo, &waitInfo);

  // submit command buffer to the queue and execute it.
  //  _renderFence will now block until the graphic commands finish execution
  VK_CHECK(vkQueueSubmit2(_graphicsQueue, 1, &submit,
                          get_current_frame()._renderFence));
  //< draw_5
  //
  //> draw_6
  // prepare present
  // this will put the image we just rendered to into the visible window.
  // we want to wait on the _renderSemaphore for that,
  // as its necessary that drawing commands have finished before the image is
  // displayed to the user
  VkPresentInfoKHR presentInfo = {};
  presentInfo.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR;
  presentInfo.pNext = nullptr;
  presentInfo.pSwapchains = &_swapchain;
  presentInfo.swapchainCount = 1;

  presentInfo.pWaitSemaphores = &renderCompleteSemaphores[currentSemaphore];
  presentInfo.waitSemaphoreCount = 1;

  presentInfo.pImageIndices = &swapchainImageIndex;

  VkResult presentResult = vkQueuePresentKHR(_graphicsQueue, &presentInfo);
  if (presentResult == VK_ERROR_OUT_OF_DATE_KHR) {
    resize_requested = true;
  }

  // increase the number of frames drawn
  _frameNumber++;
  //< draw_6
  // Select the next frame to render to, based on the max. no. of concurrent
  // frames
  currentFrame = (currentFrame + 1) % MAX_CONCURRENT_FRAMES;
  // Similar for the semaphores, which need to be unique to the swapchain images
  currentSemaphore = (currentSemaphore + 1) % _swapchainImages.size();
}
//> Draw calls

//< Buffer management
AllocatedBuffer VulkanEngine::create_buffer(size_t allocSize,
                                            VkBufferUsageFlags usage,
                                            VmaMemoryUsage memoryUsage) {
  // allocate buffer
  VkBufferCreateInfo bufferInfo = {.sType =
                                       VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
  bufferInfo.pNext = nullptr;
  bufferInfo.size = allocSize;

  bufferInfo.usage = usage;

  VmaAllocationCreateInfo vmaallocInfo = {};
  vmaallocInfo.usage = memoryUsage;
  if (memoryUsage == VMA_MEMORY_USAGE_CPU_ONLY ||
      memoryUsage == VMA_MEMORY_USAGE_CPU_TO_GPU) {
    vmaallocInfo.flags = VMA_ALLOCATION_CREATE_MAPPED_BIT;
  }
  AllocatedBuffer newBuffer;

  // allocate the buffer
  VK_CHECK(vmaCreateBuffer(_allocator, &bufferInfo, &vmaallocInfo,
                           &newBuffer.buffer, &newBuffer.allocation,
                           &newBuffer.info));

  return newBuffer;
}

void VulkanEngine::destroy_buffer(const AllocatedBuffer& buffer) {
  vmaDestroyBuffer(_allocator, buffer.buffer, buffer.allocation);
}
//> Buffer management

//< Image management
AllocatedImage VulkanEngine::create_image(VkExtent3D size, VkFormat format,
                                          VkImageUsageFlags usage,
                                          bool mipmapped) {
  AllocatedImage newImage;
  newImage.imageFormat = format;
  newImage.imageExtent = size;

  VkImageCreateInfo img_info = vkinit::image_create_info(format, usage, size);
  if (mipmapped) {
    img_info.mipLevels = static_cast<uint32_t>(std::floor(
                             std::log2(std::max(size.width, size.height)))) +
                         1;
  }

  // always allocate images on dedicated GPU memory
  VmaAllocationCreateInfo allocinfo = {};
  allocinfo.usage = VMA_MEMORY_USAGE_GPU_ONLY;
  allocinfo.requiredFlags =
      VkMemoryPropertyFlags(VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);

  // allocate and create the image
  VK_CHECK(vmaCreateImage(_allocator, &img_info, &allocinfo, &newImage.image,
                          &newImage.allocation, nullptr));

  // if the format is a depth format, we will need to have it use the correct
  // aspect flag
  VkImageAspectFlags aspectFlag = VK_IMAGE_ASPECT_COLOR_BIT;
  if (format == VK_FORMAT_D32_SFLOAT) {
    aspectFlag = VK_IMAGE_ASPECT_DEPTH_BIT;
  }

  // build a image-view for the image
  VkImageViewCreateInfo view_info =
      vkinit::imageview_create_info(format, newImage.image, aspectFlag);
  view_info.subresourceRange.levelCount = img_info.mipLevels;

  VK_CHECK(
      vkCreateImageView(_device, &view_info, nullptr, &newImage.imageView));

  return newImage;
}

AllocatedImage VulkanEngine::create_image(void* data, VkExtent3D size,
                                          VkFormat format,
                                          VkImageUsageFlags usage,
                                          bool mipmapped) {
  size_t data_size = size.depth * size.width * size.height * 4;
  AllocatedBuffer uploadbuffer = create_buffer(
      data_size, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, VMA_MEMORY_USAGE_CPU_TO_GPU);

  memcpy(uploadbuffer.info.pMappedData, data, data_size);

  AllocatedImage new_image = create_image(
      size, format,
      usage | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
      mipmapped);

  immediate_submit([&](VkCommandBuffer cmd) {
    vkutil::transition_image(cmd, new_image.image, VK_IMAGE_LAYOUT_UNDEFINED,
                             VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);

    VkBufferImageCopy copyRegion = {};
    copyRegion.bufferOffset = 0;
    copyRegion.bufferRowLength = 0;
    copyRegion.bufferImageHeight = 0;

    copyRegion.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    copyRegion.imageSubresource.mipLevel = 0;
    copyRegion.imageSubresource.baseArrayLayer = 0;
    copyRegion.imageSubresource.layerCount = 1;
    copyRegion.imageExtent = size;

    // copy the buffer into the image
    vkCmdCopyBufferToImage(cmd, uploadbuffer.buffer, new_image.image,
                           VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1,
                           &copyRegion);

    vkutil::transition_image(cmd, new_image.image,
                             VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                             VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
  });

  destroy_buffer(uploadbuffer);

  return new_image;
}

void VulkanEngine::destroy_image(const AllocatedImage& img) {
  vkDestroyImageView(_device, img.imageView, nullptr);
  vmaDestroyImage(_allocator, img.image, img.allocation);
}
//> Image management

GPUMeshBuffers VulkanEngine::uploadMesh(std::span<uint32_t> indices,
                                        std::span<Vertex> vertices) {
  OE_LOG(VULKAN_ENGINE, INFO, "Calling upload mesh!");
  const size_t vertexBufferSize = vertices.size() * sizeof(Vertex);
  const size_t indexBufferSize = indices.size() * sizeof(uint32_t);

  GPUMeshBuffers newSurface;

  // create vertex buffer
  newSurface.vertexBuffer = create_buffer(
      vertexBufferSize,
      VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT |
          VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT,
      VMA_MEMORY_USAGE_GPU_ONLY);

  // find the adress of the vertex buffer
  VkBufferDeviceAddressInfo deviceAdressInfo{
      .sType = VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO,
      .buffer = newSurface.vertexBuffer.buffer};
  newSurface.vertexBufferAddress =
      vkGetBufferDeviceAddress(_device, &deviceAdressInfo);

  // create index buffer
  newSurface.indexBuffer = create_buffer(
      indexBufferSize,
      VK_BUFFER_USAGE_INDEX_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
      VMA_MEMORY_USAGE_GPU_ONLY);
  AllocatedBuffer staging = create_buffer(vertexBufferSize + indexBufferSize,
                                          VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                                          VMA_MEMORY_USAGE_CPU_ONLY);

  void* data = staging.allocation->GetMappedData();

  // copy vertex buffer
  memcpy(data, vertices.data(), vertexBufferSize);
  // copy index buffer
  memcpy(reinterpret_cast<char*>(data) + vertexBufferSize, indices.data(),
         indexBufferSize);

  immediate_submit([&](VkCommandBuffer cmd) {
    VkBufferCopy vertexCopy{0};
    vertexCopy.dstOffset = 0;
    vertexCopy.srcOffset = 0;
    vertexCopy.size = vertexBufferSize;

    vkCmdCopyBuffer(cmd, staging.buffer, newSurface.vertexBuffer.buffer, 1,
                    &vertexCopy);

    VkBufferCopy indexCopy{0};
    indexCopy.dstOffset = 0;
    indexCopy.srcOffset = vertexBufferSize;
    indexCopy.size = indexBufferSize;

    vkCmdCopyBuffer(cmd, staging.buffer, newSurface.indexBuffer.buffer, 1,
                    &indexCopy);
  });

  destroy_buffer(staging);

  return newSurface;
}
//> Buffer management

//< Initializations
void VulkanEngine::init_vulkan(AppState& state) {
  vkb::InstanceBuilder builder;
  DECLARE_LOG_CATEGORY(VULKAN_INIT);
  OE_LOG(VULKAN_INIT, INFO, "Initializing vulkan....");
  // make the vulkan instance, with basic debug features
  auto inst_ret = builder
                      .set_app_name(state.appName.c_str())
#ifdef NDEBUG
                      .request_validation_layers(false)
#else
                      .request_validation_layers(true)
#endif

                      .use_default_debug_messenger()
                      .require_api_version(1, 3, 0)
                      .build();

  vkb::Instance vkb_inst = inst_ret.value();

  OE_LOG(VULKAN_INIT, INFO, "Instance created");

  // grab the instance
  _instance = vkb_inst.instance;
  _debug_messenger = vkb_inst.debug_messenger;

  SDL_Vulkan_CreateSurface(_window, _instance, &_surface);
  OE_LOG(VULKAN_INIT, INFO, "Surface created");

  // vulkan 1.3 features
  VkPhysicalDeviceVulkan13Features features{
      .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};
  features.dynamicRendering = true;
  features.synchronization2 = true;

  // vulkan 1.2 features
  VkPhysicalDeviceVulkan12Features features12{
      .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES};
  features12.bufferDeviceAddress = true;
  features12.descriptorIndexing = true;

  // use vkbootstrap to select a gpu.
  // We want a gpu that can write to the SDL surface and supports vulkan 1.3
  // with the correct features
  vkb::PhysicalDeviceSelector selector{vkb_inst};
  vkb::PhysicalDevice physicalDevice = selector.set_minimum_version(1, 3)
                                           .set_required_features_13(features)
                                           .set_required_features_12(features12)
                                           .set_surface(_surface)
                                           .select()
                                           .value();

  // create the final vulkan device
  vkb::DeviceBuilder deviceBuilder{physicalDevice};

  vkb::Device vkbDevice = deviceBuilder.build().value();

  OE_LOG(VULKAN_INIT, INFO, "Device selected for 1.3 support {}",
         vkbDevice.physical_device.name);

  // Get the VkDevice handle used in the rest of a vulkan application
  _device = vkbDevice.device;
  _chosenGPU = physicalDevice.physical_device;
  // use vkbootstrap to get a Graphics queue
  _graphicsQueue = vkbDevice.get_queue(vkb::QueueType::graphics).value();
  _graphicsQueueFamily =
      vkbDevice.get_queue_index(vkb::QueueType::graphics).value();

  VmaAllocatorCreateInfo allocatorInfo = {};
  allocatorInfo.physicalDevice = _chosenGPU;
  allocatorInfo.device = _device;
  allocatorInfo.instance = _instance;
  allocatorInfo.vulkanApiVersion = VK_API_VERSION_1_3;
  allocatorInfo.flags = VMA_ALLOCATOR_CREATE_BUFFER_DEVICE_ADDRESS_BIT;

  VK_CHECK(vmaCreateAllocator(&allocatorInfo, &_allocator));

  OE_LOG(VULKAN_INIT, INFO, "VMA Allocator created");

  _mainDeletionQueue.push_function([&]() { vmaDestroyAllocator(_allocator); });

  loadedEngine = this;
}

void VulkanEngine::init_commands() {
  // create a command pool for commands submitted to the graphics queue.
  // we also want the pool to allow for resetting of individual command buffers
  OE_LOG(VULKAN_ENGINE, INFO, "Initializing command buffers");
  VkCommandPoolCreateInfo commandPoolInfo = {};
  commandPoolInfo.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
  commandPoolInfo.pNext = nullptr;
  commandPoolInfo.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
  commandPoolInfo.queueFamilyIndex = _graphicsQueueFamily;

  for (int i = 0; i < MAX_CONCURRENT_FRAMES; i++) {
    VK_CHECK(vkCreateCommandPool(_device, &commandPoolInfo, nullptr,
                                 &_frames[i]._commandPool));

    // allocate the default command buffer that we will use for rendering
    VkCommandBufferAllocateInfo cmdAllocInfo =
        vkinit::command_buffer_allocate_info(_frames[i]._commandPool, 1);

    VK_CHECK(vkAllocateCommandBuffers(_device, &cmdAllocInfo,
                                      &_frames[i]._mainCommandBuffer));
  }
  // Immediate submit resources
  VK_CHECK(vkCreateCommandPool(_device, &commandPoolInfo, nullptr,
                               &_immCommandPool));
  VkCommandBufferAllocateInfo cmdAllocInfo =
      vkinit::command_buffer_allocate_info(_immCommandPool, 1);
  VK_CHECK(
      vkAllocateCommandBuffers(_device, &cmdAllocInfo, &_immCommandBuffer));
  _mainDeletionQueue.push_function(
      [this]() { vkDestroyCommandPool(_device, _immCommandPool, nullptr); });
}
void VulkanEngine::init_sync_structures() {
  VkFenceCreateInfo fenceCreateInfo =
      vkinit::fence_create_info(VK_FENCE_CREATE_SIGNALED_BIT);
  VkSemaphoreCreateInfo semaphoreCreateInfo = vkinit::semaphore_create_info(0);

  for (int i = 0; i < MAX_CONCURRENT_FRAMES; i++) {
    VK_CHECK(vkCreateFence(_device, &fenceCreateInfo, nullptr,
                           &_frames[i]._renderFence));
  }
  presentCompleteSemaphores.resize(_swapchainImages.size());
  renderCompleteSemaphores.resize(_swapchainImages.size());

  for (int i = 0; i < _swapchainImages.size(); i++) {
    // Semaphore used to ensure that image presentation is complete before
    // starting to submit again
    VK_CHECK(vkCreateSemaphore(_device, &semaphoreCreateInfo, nullptr,
                               &presentCompleteSemaphores[i]));
    // Semaphore used to ensure that all commands submitted have been finished
    // before submitting the image to the queue
    VK_CHECK(vkCreateSemaphore(_device, &semaphoreCreateInfo, nullptr,
                               &renderCompleteSemaphores[i]));
  }
  // Immediates now
  VK_CHECK(vkCreateFence(_device, &fenceCreateInfo, nullptr, &_immFence));
  _mainDeletionQueue.push_function(
      [this]() { vkDestroyFence(_device, _immFence, nullptr); });
}

void VulkanEngine::init_descriptors() {
  // create a descriptor pool that will hold 10 sets with 1 image each
  std::vector<DynamicDescriptorAllocator::PoolSizeRatio> sizes = {
      {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1},
      {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1},
      {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1},
  };

  globalDescriptorAllocator.init(_device, 10, sizes);

  // make the descriptor set layout for our compute draw
  {
    DescriptorLayoutBuilder builder;
    builder.add_binding(0, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE);
    _drawImageDescriptorLayout =
        builder.build(_device, VK_SHADER_STAGE_COMPUTE_BIT);
  }
  {
    DescriptorLayoutBuilder builder;
    builder.add_binding(0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER);
    _singleImageDescriptorLayout =
        builder.build(_device, VK_SHADER_STAGE_FRAGMENT_BIT);
  }
  {
    DescriptorLayoutBuilder builder;
    builder.add_binding(0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER);
    _gpuSceneDataDescriptorLayout = builder.build(
        _device, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT);
  }
  // allocate a descriptor set for our draw image
  _drawImageDescriptors =
      globalDescriptorAllocator.allocate(_device, _drawImageDescriptorLayout);

  {
    DescriptorWriter writer;
    writer.write_image(0, _drawImage.imageView, VK_NULL_HANDLE,
                       VK_IMAGE_LAYOUT_GENERAL,
                       VK_DESCRIPTOR_TYPE_STORAGE_IMAGE);

    writer.update_set(_device, _drawImageDescriptors);
  }

  // make sure both the descriptor allocator and the new layout get cleaned up
  // properly
  _mainDeletionQueue.push_function([&]() {
    globalDescriptorAllocator.destroy_pools(_device);

    vkDestroyDescriptorSetLayout(_device, _drawImageDescriptorLayout, nullptr);
    vkDestroyDescriptorSetLayout(_device, _singleImageDescriptorLayout,
                                 nullptr);
    vkDestroyDescriptorSetLayout(_device, _gpuSceneDataDescriptorLayout,
                                 nullptr);
  });

  //> frame_desc
  for (int i = 0; i < MAX_CONCURRENT_FRAMES; i++) {
    // create a descriptor pool
    std::vector<DynamicDescriptorAllocator::PoolSizeRatio> frame_sizes = {
        {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 3},
        {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 3},
        {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 3},
        {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 4},
    };

    _frames[i]._frameDescriptors = DynamicDescriptorAllocator{};
    _frames[i]._frameDescriptors.init(_device, 1000, frame_sizes);

    _mainDeletionQueue.push_function(
        [&, i]() { _frames[i]._frameDescriptors.destroy_pools(_device); });
  }
  //< frame_desc
}

void VulkanEngine::init_pipelines() {
  init_background_pipeline();
  init_default_pipeline();
  metalRoughMaterial.build_pipelines(this);
}

void VulkanEngine::init_default_pipeline() {
  //> mesh_shader
  VkShaderModule triangleFragShader;
  if (!vkutil::load_shader_module(
          std::string(this->state.shadersPath + "/default.frag.spv").c_str(),
          _device, &triangleFragShader)) {
    fmt::print("Error when building the fragment shader \n");
  } else {
    fmt::print("Triangle fragment shader succesfully loaded \n");
  }

  VkShaderModule triangleVertexShader;
  if (!vkutil::load_shader_module(
          std::string(this->state.shadersPath + "/default_mesh.vert.spv")
              .c_str(),
          _device, &triangleVertexShader)) {
    fmt::print("Error when building the vertex shader \n");
  } else {
    fmt::print("Triangle vertex shader succesfully loaded \n");
  }

  VkPushConstantRange bufferRange{};
  bufferRange.offset = 0;
  bufferRange.size = sizeof(GPUDrawPushConstants);
  bufferRange.stageFlags = VK_SHADER_STAGE_VERTEX_BIT;

  VkPipelineLayoutCreateInfo pipeline_layout_info =
      vkinit::pipeline_layout_create_info();
  pipeline_layout_info.pPushConstantRanges = &bufferRange;
  pipeline_layout_info.pushConstantRangeCount = 1;
  pipeline_layout_info.pSetLayouts = &_singleImageDescriptorLayout;
  pipeline_layout_info.setLayoutCount = 1;
  VK_CHECK(vkCreatePipelineLayout(_device, &pipeline_layout_info, nullptr,
                                  &_defaultPipelineLayout));

  //< mesh_shader

  PipelineBuilder pipelineBuilder;

  // use the triangle layout we created
  pipelineBuilder._pipelineLayout = _defaultPipelineLayout;
  // connecting the vertex and pixel shaders to the pipeline
  pipelineBuilder.set_shaders(triangleVertexShader, triangleFragShader);
  // it will draw triangles
  pipelineBuilder.set_input_topology(VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST);
  // filled triangles
  pipelineBuilder.set_polygon_mode(VK_POLYGON_MODE_FILL);
  // no backface culling
  pipelineBuilder.set_cull_mode(VK_CULL_MODE_NONE, VK_FRONT_FACE_CLOCKWISE);
  // no multisampling
  pipelineBuilder.set_multisampling_none();
  // no blending
  // pipelineBuilder.disable_blending();
  pipelineBuilder.disable_blending();
  // pipelineBuilder.enable_blending_additive();
  // no depth testing
  pipelineBuilder.enable_depthtest(true, VK_COMPARE_OP_GREATER_OR_EQUAL);

  // connect the image format we will draw into, from draw image
  pipelineBuilder.set_color_attachment_format(_drawImage.imageFormat);
  pipelineBuilder.set_depth_format(_depthImage.imageFormat);

  // finally build the pipeline
  _defaultPipeline = pipelineBuilder.build_pipeline(_device);

  // clean structures
  vkDestroyShaderModule(_device, triangleFragShader, nullptr);
  vkDestroyShaderModule(_device, triangleVertexShader, nullptr);

  _mainDeletionQueue.push_function([&]() {
    vkDestroyPipelineLayout(_device, _defaultPipelineLayout, nullptr);
    vkDestroyPipeline(_device, _defaultPipeline, nullptr);
  });
}

void VulkanEngine::init_background_pipeline() {
  // build layout first.
  VkPipelineLayoutCreateInfo computeLayout{};
  computeLayout.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
  computeLayout.pNext = nullptr;
  computeLayout.pSetLayouts = &_drawImageDescriptorLayout;
  computeLayout.setLayoutCount = 1;

  VK_CHECK(vkCreatePipelineLayout(_device, &computeLayout, nullptr,
                                  &_gradientPipelineLayout));

  VkShaderModule computeDrawShader;
  // TODO: Load this properly?
  if (!vkutil::load_shader_module(
          std::string(this->state.shadersPath + "gradient.comp.spv").c_str(),
          _device, &computeDrawShader)) {
    fmt::print("Error when building the compute shader \n");
  }

  VkPipelineShaderStageCreateInfo stageinfo{};
  stageinfo.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
  stageinfo.pNext = nullptr;
  stageinfo.stage = VK_SHADER_STAGE_COMPUTE_BIT;
  stageinfo.module = computeDrawShader;
  stageinfo.pName = "main";

  VkComputePipelineCreateInfo computePipelineCreateInfo{};
  computePipelineCreateInfo.sType =
      VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO;
  computePipelineCreateInfo.pNext = nullptr;
  computePipelineCreateInfo.layout = _gradientPipelineLayout;
  computePipelineCreateInfo.stage = stageinfo;

  VK_CHECK(vkCreateComputePipelines(_device, VK_NULL_HANDLE, 1,
                                    &computePipelineCreateInfo, nullptr,
                                    &_gradientPipeline));

  vkDestroyShaderModule(_device, computeDrawShader, nullptr);

  _mainDeletionQueue.push_function([&]() {
    vkDestroyPipelineLayout(_device, _gradientPipelineLayout, nullptr);
    vkDestroyPipeline(_device, _gradientPipeline, nullptr);
  });
}

RenderObject* VulkanEngine::uploadMesh(engine::MeshAsset mesh) {
  OE_LOG(VULKAN_ENGINE, DEBUG, "Uploading static mesh: {}", mesh.name);

  if (mesh.meshBuffers.vertexBuffer.empty() ||
      mesh.meshBuffers.indexBuffer.empty()) {
    OE_LOG(VULKAN_ENGINE, ERROR, "Attempted to upload mesh with no data!");
    return nullptr;
  }

  std::span<Vertex> vertices = mesh.meshBuffers.vertexBuffer;
  std::span<uint32_t> indices = mesh.meshBuffers.indexBuffer;
  // Actually upload the VBOs to GPU
  GPUMeshBuffers gpuBuffers = uploadMesh(indices, vertices);

  // Validate GPU upload succeeded
  if (gpuBuffers.indexBuffer.buffer == VK_NULL_HANDLE) {
    OE_LOG(VULKAN_ENGINE, ERROR, "GPU upload returned null index buffer!");
    return nullptr;
  }

  uploadedMeshBuffers.push_back(gpuBuffers);

  // Calculate total index count
  uint32_t totalIndexCount = std::accumulate(
      mesh.surfaces.begin(), mesh.surfaces.end(), 0u,
      [](uint32_t sum, const auto& s) { return sum + s.count; });
  // Create RenderObject with valid GPU resources
  RenderObject* robj = new RenderObject{
      .indexCount = totalIndexCount,
      .firstIndex = 0,  // TODO: Fine for now, but probably will break later if
                        // 'packing' occurs
      .indexBuffer = gpuBuffers.indexBuffer.buffer,  // VkBuffer handle
      .transform = new TransformComponent(),
      .material = &defaultData,  // Fallback material
      .vertexBufferAddress = gpuBuffers.vertexBufferAddress,
  };

  return robj;
}
// /**
//  * @detail Creates a new object and registers it as a top level node in the
//  * current scene graph.
//  */
// std::shared_ptr<RenderCompINFOonent> VulkanEngine::loadObject() {
//   // Load from file
//   OE_LOG(VULKAN_ENGINE, INFO, "Loading object");
//   // TODO: Needs to not be just an equals, but building nodes into a graph
//   meshes =
//       vkutil::loadMeshGLB(loadedEngine,
//       "../../assets/basicmesh.glb").value();

//   auto rc = std::make_shared<RenderComponent>(this);
//   return rc;
// }

void VulkanEngine::init_default_data() {
  // 3 default textures, white, grey, black. 1 pixel each
  uint32_t white = glm::packUnorm4x8(glm::vec4(1, 1, 1, 1));
  _whiteImage =
      create_image(reinterpret_cast<void*>(&white), VkExtent3D{1, 1, 1},
                   VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_USAGE_SAMPLED_BIT);

  uint32_t grey = glm::packUnorm4x8(glm::vec4(0.66f, 0.66f, 0.66f, 1));
  _greyImage =
      create_image(reinterpret_cast<void*>(&grey), VkExtent3D{1, 1, 1},
                   VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_USAGE_SAMPLED_BIT);

  uint32_t black = glm::packUnorm4x8(glm::vec4(0, 0, 0, 0));
  _blackImage =
      create_image(reinterpret_cast<void*>(&black), VkExtent3D{1, 1, 1},
                   VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_USAGE_SAMPLED_BIT);

  // checkerboard image
  uint32_t magenta = glm::packUnorm4x8(glm::vec4(1, 0, 1, 1));
  std::array<uint32_t, 16 * 16> pixels;  // for 16x16 checkerboard texture
  for (int x = 0; x < 16; x++) {
    for (int y = 0; y < 16; y++) {
      pixels[y * 16 + x] = ((x % 2) ^ (y % 2)) ? grey : magenta;
    }
  }
  _errorCheckerboardImage =
      create_image(pixels.data(), VkExtent3D{16, 16, 1},
                   VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_USAGE_SAMPLED_BIT);

  VkSamplerCreateInfo sampl = {.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};

  sampl.magFilter = VK_FILTER_NEAREST;
  sampl.minFilter = VK_FILTER_NEAREST;

  vkCreateSampler(_device, &sampl, nullptr, &_defaultSamplerNearest);

  sampl.magFilter = VK_FILTER_LINEAR;
  sampl.minFilter = VK_FILTER_LINEAR;
  vkCreateSampler(_device, &sampl, nullptr, &_defaultSamplerLinear);

  _mainDeletionQueue.push_function([&]() {
    vkDestroySampler(_device, _defaultSamplerNearest, nullptr);
    vkDestroySampler(_device, _defaultSamplerLinear, nullptr);

    destroy_image(_whiteImage);
    destroy_image(_greyImage);
    destroy_image(_blackImage);
    destroy_image(_errorCheckerboardImage);
  });

  GLTFMetallic_Roughness::MaterialResources materialResources;
  // default the material textures
  materialResources.colorImage = _whiteImage;
  materialResources.colorSampler = _defaultSamplerLinear;
  materialResources.metalRoughImage = _whiteImage;
  materialResources.metalRoughSampler = _defaultSamplerLinear;

  // set the uniform buffer for the material data
  AllocatedBuffer materialConstants = create_buffer(
      sizeof(GLTFMetallic_Roughness::MaterialConstants),
      VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT, VMA_MEMORY_USAGE_CPU_TO_GPU);

  // write the buffer
  GLTFMetallic_Roughness::MaterialConstants* sceneUniformData =
      static_cast<GLTFMetallic_Roughness::MaterialConstants*>(
          materialConstants.allocation->GetMappedData());
  sceneUniformData->colorFactors = glm::vec4{1, 1, 1, 1};
  sceneUniformData->metal_rough_factors = glm::vec4{1, 0.5, 0, 0};

  _mainDeletionQueue.push_function(
      [=, this]() { destroy_buffer(materialConstants); });

  materialResources.dataBuffer = materialConstants.buffer;
  materialResources.dataBufferOffset = 0;

  defaultData = metalRoughMaterial.write_material(
      _device, MaterialPass::MainColor, materialResources,
      globalDescriptorAllocator);
}

void LoadedGLTF::Draw(const glm::mat4& topMatrix, engine::DrawContext& ctx) {
  // create renderables from the scenenodes
  for (auto& n : topNodes) {
    n->Draw(topMatrix, ctx);
  }
}

void LoadedGLTF::clearAll() {
  VkDevice dv = creator->_device;

  descriptorPool.destroy_pools(dv);
  creator->destroy_buffer(materialDataBuffer);

  for (auto& [k, v] : meshes) {
    creator->destroy_buffer(v->meshBuffers.indexBuffer);
    creator->destroy_buffer(v->meshBuffers.vertexBuffer);
  }

  for (auto& [k, v] : images) {
    if (v.image == creator->_errorCheckerboardImage.image) {
      // dont destroy the default images
      continue;
    }
    creator->destroy_image(v);
  }

  for (auto& sampler : samplers) {
    vkDestroySampler(dv, sampler, nullptr);
  }
}

void MeshNode::Draw(const glm::mat4& topMatrix, engine::DrawContext& ctx) {
  glm::mat4 nodeMatrix = topMatrix * worldTransform;

  for (auto& s : mesh->surfaces) {
    RenderObject def;
    def.indexCount = s.count;
    def.firstIndex = s.startIndex;
    def.indexBuffer = mesh->meshBuffers.indexBuffer.buffer;
    def.material = &s.material->data;
    // glm::vec3 scale;
    // glm::vec3 translation;
    // glm::vec3 _skew;
    // glm::quat orientation;
    // glm::vec4 _perspective;
    // glm::decompose(nodeMatrix, scale, orientation, translation, _skew,
    //                _perspective);
    // glm::vec3 euler = glm::eulerAngles(orientation);
    // def.transform->worldrotation = euler;
    // def.transform->worldposition = translation;
    // def.transform->worldscale = scale;
    def.vertexBufferAddress = mesh->meshBuffers.vertexBufferAddress;

    ctx.OpaqueSurfaces.push_back(&def);
  }

  // recurse down
  Node::Draw(topMatrix, ctx);
}

void VulkanEngine::update_scene() {
  mainCamera->update();

  mainDrawContext.OpaqueSurfaces.clear();
  vkDeviceWaitIdle(_device);

  if (loadedScenes["structure"]) {
    loadedScenes["structure"]->Draw(glm::mat4{1.f}, mainDrawContext);
  }

  sceneData.view = mainCamera->getViewMatrix();
  // camera projection
  sceneData.proj =
      glm::perspective(glm::radians(70.f),
                       static_cast<float>(_windowExtent.width) /
                           static_cast<float>(_windowExtent.height),
                       10000.f, 0.1f);

  // invert the Y direction on projection matrix so that we are more similar
  // to opengl and gltf axis
  sceneData.proj[1][1] *= -1;
  sceneData.viewproj = sceneData.proj * sceneData.view;

  // some default lighting parameters
  sceneData.ambientColor = glm::vec4(.1f);
  sceneData.sunlightColor = glm::vec4(1.f);
  sceneData.sunlightDirection = glm::vec4(0, 1, 0.5, 1.f);
}

void VulkanEngine::create_swapchain(uint32_t width, uint32_t height) {
  vkb::SwapchainBuilder swapchainBuilder{_chosenGPU, _device, _surface};

  _swapchainImageFormat = VK_FORMAT_B8G8R8A8_UNORM;

  vkb::Swapchain vkbSwapchain =
      swapchainBuilder
          .set_desired_format(VkSurfaceFormatKHR{
              .format = _swapchainImageFormat,
              .colorSpace = VK_COLOR_SPACE_SRGB_NONLINEAR_KHR})
          // use vsync present mode
          .set_desired_present_mode(VK_PRESENT_MODE_FIFO_KHR)
          .set_desired_extent(width, height)
          .add_image_usage_flags(VK_IMAGE_USAGE_TRANSFER_DST_BIT)
          .build()
          .value();

  _swapchainExtent = vkbSwapchain.extent;
  // store swapchain and its related images
  _swapchain = vkbSwapchain.swapchain;
  _swapchainImages = vkbSwapchain.get_images().value();
  _swapchainImageViews = vkbSwapchain.get_image_views().value();
}

// Correlates to swapchain
void VulkanEngine::resize_window() { resize_swapchain(); }
void VulkanEngine::resize_swapchain() {
  vkDeviceWaitIdle(_device);
  destroy_swapchain();

  int w, h;
  SDL_GetWindowSize(_window, &w, &h);
  _windowExtent.width = w;
  _windowExtent.height = h;

  create_swapchain(_windowExtent.width, _windowExtent.height);

  loadedEngine->resize_requested = false;
}
void VulkanEngine::init_swapchain() {
  create_swapchain(_windowExtent.width, _windowExtent.height);

  // Draw image creation
  VkExtent3D drawImageExtent = {_windowExtent.width, _windowExtent.height, 1};

  // hardcoding the draw format to 32 bit float
  _drawImage.imageFormat = VK_FORMAT_R16G16B16A16_SFLOAT;
  _drawImage.imageExtent = drawImageExtent;

  VkImageUsageFlags drawImageUsages{};
  drawImageUsages |= VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
  drawImageUsages |= VK_IMAGE_USAGE_TRANSFER_DST_BIT;
  drawImageUsages |= VK_IMAGE_USAGE_STORAGE_BIT;
  drawImageUsages |= VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;

  VkImageCreateInfo rimg_info = vkinit::image_create_info(
      _drawImage.imageFormat, drawImageUsages, drawImageExtent);

  // for the draw image, we want to allocate it from gpu local memory
  VmaAllocationCreateInfo rimg_allocinfo = {};
  rimg_allocinfo.usage = VMA_MEMORY_USAGE_GPU_ONLY;
  rimg_allocinfo.requiredFlags =
      VkMemoryPropertyFlags(VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);

  // allocate and create the image
  vmaCreateImage(_allocator, &rimg_info, &rimg_allocinfo, &_drawImage.image,
                 &_drawImage.allocation, nullptr);

  // build a image-view for the draw image to use for rendering
  VkImageViewCreateInfo rview_info = vkinit::imageview_create_info(
      _drawImage.imageFormat, _drawImage.image, VK_IMAGE_ASPECT_COLOR_BIT);

  VK_CHECK(
      vkCreateImageView(_device, &rview_info, nullptr, &_drawImage.imageView));

  // depth image creation
  _depthImage.imageFormat = VK_FORMAT_D32_SFLOAT;
  _depthImage.imageExtent = drawImageExtent;
  VkImageUsageFlags depthImageUsages{};
  depthImageUsages |= VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;

  VkImageCreateInfo dimg_info = vkinit::image_create_info(
      _depthImage.imageFormat, depthImageUsages, drawImageExtent);

  // allocate and create the image
  vmaCreateImage(_allocator, &dimg_info, &rimg_allocinfo, &_depthImage.image,
                 &_depthImage.allocation, nullptr);

  // build a image-view for the draw image to use for rendering
  VkImageViewCreateInfo dview_info = vkinit::imageview_create_info(
      _depthImage.imageFormat, _depthImage.image, VK_IMAGE_ASPECT_DEPTH_BIT);

  VK_CHECK(
      vkCreateImageView(_device, &dview_info, nullptr, &_depthImage.imageView));

  // add to deletion queues
  _mainDeletionQueue.push_function([this]() {
    vkDestroyImageView(_device, _drawImage.imageView, nullptr);
    vmaDestroyImage(_allocator, _drawImage.image, _drawImage.allocation);

    vkDestroyImageView(_device, _depthImage.imageView, nullptr);
    vmaDestroyImage(_allocator, _depthImage.image, _depthImage.allocation);
  });
}

void VulkanEngine::destroy_swapchain() {
  vkDestroySwapchainKHR(_device, _swapchain, nullptr);

  // destroy swapchain resources
  for (int i = 0; i < _swapchainImageViews.size(); i++) {
    vkDestroyImageView(_device, _swapchainImageViews[i], nullptr);
  }
}

//> Initializations

void VulkanEngine::immediate_submit(
    std::function<void(VkCommandBuffer cmd)>&& function) {
  VK_CHECK(vkResetFences(_device, 1, &_immFence));
  VK_CHECK(vkResetCommandBuffer(_immCommandBuffer, 0));

  VkCommandBuffer cmd = _immCommandBuffer;

  VkCommandBufferBeginInfo cmdBeginInfo = vkinit::command_buffer_begin_info(
      VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT);

  VK_CHECK(vkBeginCommandBuffer(cmd, &cmdBeginInfo));

  function(cmd);

  VK_CHECK(vkEndCommandBuffer(cmd));

  VkCommandBufferSubmitInfo cmdinfo = vkinit::command_buffer_submit_info(cmd);
  VkSubmitInfo2 submit = vkinit::submit_info(&cmdinfo, nullptr, nullptr);

  // submit command buffer to the queue and execute it.
  //  _renderFence will now block until the graphic commands finish
  //  execution
  VK_CHECK(vkQueueSubmit2(_graphicsQueue, 1, &submit, _immFence));

  VK_CHECK(vkWaitForFences(_device, 1, &_immFence, true, 9999999999));
}

//< GLTFMetallic_Roughness
void GLTFMetallic_Roughness::build_pipelines(VulkanEngine* engine) {
  VkShaderModule meshFragShader;
  if (!vkutil::load_shader_module(
          std::string(engine->state.shadersPath + "/mesh.frag.spv").c_str(),
          engine->_device, &meshFragShader)) {
    fmt::println("Error when building the mesh fragment shader module");
  }

  VkShaderModule meshVertexShader;
  if (!vkutil::load_shader_module(
          std::string(engine->state.shadersPath + "/mesh.vert.spv").c_str(),
          engine->_device, &meshVertexShader)) {
    fmt::println("Error when building the mesh vertex shader module");
  }

  VkPushConstantRange matrixRange{};
  matrixRange.offset = 0;
  matrixRange.size = sizeof(GPUDrawPushConstants);
  matrixRange.stageFlags = VK_SHADER_STAGE_VERTEX_BIT;

  DescriptorLayoutBuilder layoutBuilder;
  layoutBuilder.add_binding(0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER);
  layoutBuilder.add_binding(1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER);
  layoutBuilder.add_binding(2, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER);

  materialLayout =
      layoutBuilder.build(engine->_device, VK_SHADER_STAGE_VERTEX_BIT |
                                               VK_SHADER_STAGE_FRAGMENT_BIT);

  // One layout for scene/camera data, one for material data
  VkDescriptorSetLayout layouts[] = {engine->_gpuSceneDataDescriptorLayout,
                                     materialLayout};

  VkPipelineLayoutCreateInfo mesh_layout_info =
      vkinit::pipeline_layout_create_info();
  mesh_layout_info.setLayoutCount = 2;
  mesh_layout_info.pSetLayouts = layouts;
  mesh_layout_info.pPushConstantRanges = &matrixRange;
  mesh_layout_info.pushConstantRangeCount = 1;

  VkPipelineLayout newLayout;
  VK_CHECK(vkCreatePipelineLayout(engine->_device, &mesh_layout_info, nullptr,
                                  &newLayout));

  opaquePipeline.layout = newLayout;
  transparentPipeline.layout = newLayout;

  // build the stage-create-info for both vertex and fragment stages. This
  // lets the pipeline know the shader modules per stage
  PipelineBuilder pipelineBuilder;
  pipelineBuilder.set_shaders(meshVertexShader, meshFragShader);
  pipelineBuilder.set_input_topology(VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST);
  pipelineBuilder.set_polygon_mode(VK_POLYGON_MODE_FILL);
  pipelineBuilder.set_cull_mode(VK_CULL_MODE_NONE, VK_FRONT_FACE_CLOCKWISE);
  pipelineBuilder.set_multisampling_none();
  pipelineBuilder.disable_blending();
  pipelineBuilder.enable_depthtest(true, VK_COMPARE_OP_GREATER_OR_EQUAL);

  // render format
  pipelineBuilder.set_color_attachment_format(engine->_drawImage.imageFormat);
  pipelineBuilder.set_depth_format(engine->_depthImage.imageFormat);

  // use the triangle layout we created
  pipelineBuilder._pipelineLayout = newLayout;

  // finally build the pipeline
  opaquePipeline.pipeline = pipelineBuilder.build_pipeline(engine->_device);

  // create the transparent variant
  pipelineBuilder.enable_blending_additive();

  pipelineBuilder.enable_depthtest(false, VK_COMPARE_OP_GREATER_OR_EQUAL);

  transparentPipeline.pipeline =
      pipelineBuilder.build_pipeline(engine->_device);

  vkDestroyShaderModule(engine->_device, meshFragShader, nullptr);
  vkDestroyShaderModule(engine->_device, meshVertexShader, nullptr);
}

MaterialInstance GLTFMetallic_Roughness::write_material(
    VkDevice device, MaterialPass pass, const MaterialResources& resources,
    DynamicDescriptorAllocator& descriptorAllocator) {
  MaterialInstance matData;
  matData.passType = pass;
  if (pass == MaterialPass::Transparent) {
    matData.pipeline = &transparentPipeline;
  } else {
    matData.pipeline = &opaquePipeline;
  }

  matData.materialSet = descriptorAllocator.allocate(device, materialLayout);

  writer.clear();
  writer.write_buffer(0, resources.dataBuffer, sizeof(MaterialConstants),
                      resources.dataBufferOffset,
                      VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER);
  writer.write_image(1, resources.colorImage.imageView, resources.colorSampler,
                     VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                     VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER);
  writer.write_image(2, resources.metalRoughImage.imageView,
                     resources.metalRoughSampler,
                     VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                     VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER);

  writer.update_set(device, matData.materialSet);

  return matData;
}

void GLTFMetallic_Roughness::clear_resources(VkDevice Device) {
  vkDestroyPipeline(Device, opaquePipeline.pipeline, nullptr);
  vkDestroyPipeline(Device, transparentPipeline.pipeline, nullptr);
  vkDestroyPipelineLayout(Device, opaquePipeline.layout, nullptr);
  vkDestroyDescriptorSetLayout(Device, materialLayout, nullptr);
}

//
