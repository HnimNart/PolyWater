#include "vulkan_acceleration_structures.hpp"

#include <cstring>
#include <span>
#include <vector>

#include <nvvk/barriers.hpp>
#include <nvvk/check_error.hpp>
#include <nvvk/debug_util.hpp>

#include "backend/vulkan/core/vulkan_context_manager.hpp"
#include "core/logger.hpp"
#include "core/timers.hpp"
#include "renderer/shader_manager.hpp"
#include "scene/resources/scene_resources.hpp"

namespace vkb
{

namespace
{
constexpr VkBuildAccelerationStructureFlagsKHR kTlasFlags =
    VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT_KHR |
    VK_BUILD_ACCELERATION_STRUCTURE_ALLOW_UPDATE_BIT_KHR;

// Frames without instance changes before the shadow geometry is built again,
// so that dragging an object does not rebuild it every frame
constexpr uint32_t kShadowBuildDelay = 16;

// Merging copies a mesh for each of its instances. Skip it for scenes that
// would need more than this many times the triangles of their meshes.
constexpr uint64_t kMaxShadowDuplication = 2;
}  // namespace

/**********************************************************/
std::unique_ptr<VulkanAccelerationStructures>
VulkanAccelerationStructures::create(VulkanContextManager* core)
/**********************************************************/
{
  auto m_accel = std::unique_ptr<VulkanAccelerationStructures>(
      new VulkanAccelerationStructures());
  m_accel->init(core);
  return m_accel;
}

/**********************************************************/
void VulkanAccelerationStructures::clear()
/**********************************************************/
{
  // Only valid while the device is idle
  m_pendingInstances.reset();
  for (RetiredTlas& retired : m_retiredTlas)
  {
    destroyRetired(retired);
  }
  m_retiredTlas.clear();
  m_asBuilder.deinitAccelerationStructures();
  m_shadowBuilder.deinitAccelerationStructures();
  m_shadowOutdated = false;
}

/**********************************************************/
VulkanAccelerationStructures::~VulkanAccelerationStructures()
/**********************************************************/
{
  deinit();
}
/**********************************************************/
void VulkanAccelerationStructures::init(VulkanContextManager* coreManager)
/**********************************************************/
{
  m_context = coreManager;
  m_asBuilder.init(&coreManager->getAllocator(),
                   &coreManager->getStagingUploader(),
                   coreManager->getQueueInfo(0));
  m_shadowUploader.init(&coreManager->getAllocator());
  m_shadowBuilder.init(&coreManager->getAllocator(), &m_shadowUploader,
                       coreManager->getQueueInfo(0));
}

/**********************************************************/
void VulkanAccelerationStructures::build(
    const scene::SceneResourcesManager& scene,
    const ShaderManager& materialManager)
/**********************************************************/
{
  SCOPED_TIMER_FUNC();
  buildBLAS(scene);
  auto tlasInstances = buildTLAS(scene, materialManager);
  m_asBuilder.tlasSubmitBuildAndWait(tlasInstances, kTlasFlags);
  m_shadowOutdated = true;
  m_framesUntilShadowBuild = 0;
}

/**********************************************************/
void VulkanAccelerationStructures::updateInstances(
    const scene::SceneResourcesManager& scene,
    const ShaderManager& materialManager)
/**********************************************************/
{
  m_pendingInstances = buildTLAS(scene, materialManager);
  m_shadowOutdated = true;
  m_framesUntilShadowBuild = kShadowBuildDelay;
}

/**********************************************************/
void VulkanAccelerationStructures::recordUpdate(
    VkCommandBuffer cmd, const nvvk::SemaphoreState& uploadState)
/**********************************************************/
{
  if (!m_pendingInstances)
  {
    return;
  }

  // There is one TLAS for all frames, so the earlier frames have to finish
  // tracing before it changes
  nvvk::cmdMemoryBarrier(
      cmd, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
      VK_PIPELINE_STAGE_2_TRANSFER_BIT |
          VK_PIPELINE_STAGE_2_ACCELERATION_STRUCTURE_BUILD_BIT_KHR,
      VK_ACCESS_2_MEMORY_WRITE_BIT,
      VK_ACCESS_2_TRANSFER_WRITE_BIT |
          VK_ACCESS_2_ACCELERATION_STRUCTURE_READ_BIT_KHR |
          VK_ACCESS_2_ACCELERATION_STRUCTURE_WRITE_BIT_KHR);
  if (std::span(*m_pendingInstances).size_bytes() >
      m_asBuilder.tlasInstancesBuffer.bufferSize)
  {
    // Added instances need a larger TLAS
    retireTlas(uploadState);
    m_asBuilder.tlasCmdBuild(cmd, *m_pendingInstances, kTlasFlags, uploadState);
  }
  else
  {
    m_asBuilder.tlasCmdUpdate(cmd, *m_pendingInstances, uploadState);
  }
  nvvk::cmdMemoryBarrier(
      cmd, VK_PIPELINE_STAGE_2_ACCELERATION_STRUCTURE_BUILD_BIT_KHR,
      VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
      VK_ACCESS_2_ACCELERATION_STRUCTURE_WRITE_BIT_KHR,
      VK_ACCESS_2_MEMORY_READ_BIT);
  m_pendingInstances.reset();
}

/**********************************************************/
void VulkanAccelerationStructures::retireTlas(const nvvk::SemaphoreState& state)
/**********************************************************/
{
  m_retiredTlas.push_back({.tlas = m_asBuilder.tlas,
                           .instances = m_asBuilder.tlasInstancesBuffer,
                           .scratch = m_asBuilder.tlasScratchBuffer,
                           .state = state});
  m_asBuilder.tlas = {};
  m_asBuilder.tlasInstancesBuffer = {};
  m_asBuilder.tlasScratchBuffer = {};
}

/**********************************************************/
void VulkanAccelerationStructures::destroyRetired(RetiredTlas& retired)
/**********************************************************/
{
  auto& allocator = m_context->getAllocator();
  allocator.destroyAcceleration(retired.tlas);
  allocator.destroyBuffer(retired.instances);
  allocator.destroyBuffer(retired.scratch);
}

/**********************************************************/
void VulkanAccelerationStructures::releaseFinished()
/**********************************************************/
{
  std::erase_if(m_retiredTlas,
                [this](RetiredTlas& retired)
                {
                  if (!retired.state.testSignaled(m_context->getDevice()))
                  {
                    return false;
                  }
                  destroyRetired(retired);
                  return true;
                });
}

/**********************************************************/
void VulkanAccelerationStructures::deinit()
/**********************************************************/
{
  clear();
  m_asBuilder.deinit();
  m_shadowBuilder.deinit();
  m_shadowUploader.deinit();
}

/**********************************************************/
void VulkanAccelerationStructures::buildBLAS(
    const scene::SceneResourcesManager& scene)
/**********************************************************/
{
  SCOPED_TIMER_FUNC();

  const scene::Scene& scene_geometry = scene.data();
  if (scene_geometry.meshes.empty())
  {
    return;
  }
  // Prepare geometry information for all meshes
  std::vector<nvvk::AccelerationStructureGeometryInfo> geoInfos(
      scene_geometry.meshes.size());
  for (uint32_t p_idx = 0; p_idx < scene_geometry.meshes.size(); p_idx++)
  {
    geoInfos[p_idx] = primitiveToGeometry(scene_geometry.meshes[p_idx]);
  }

  // Build the bottom-level acceleration structures
  m_asBuilder.blasSubmitBuildAndWait(
      geoInfos, VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT_KHR);
}

/**********************************************************/
std::vector<VkAccelerationStructureInstanceKHR>
VulkanAccelerationStructures::buildTLAS(
    const scene::SceneResourcesManager& scene,
    const ShaderManager& shaderManager)
/**********************************************************/
{
  SCOPED_TIMER_FUNC();
  // Prepare instance data for TLAS
  const scene::Scene& sceneGeometry = scene.data();
  std::vector<VkAccelerationStructureInstanceKHR> tlasInstances;
  tlasInstances.reserve(sceneGeometry.instances.size());
  const VkGeometryInstanceFlagsKHR flags{
      VK_GEOMETRY_INSTANCE_TRIANGLE_CULL_DISABLE_BIT_NV};
  for (const shaderio::Instance& instance : sceneGeometry.instances)
  {
    VkAccelerationStructureInstanceKHR ray_inst{};
    ray_inst.transform = nvvk::toTransformMatrixKHR(
        instance.transform);  // Position of the instance
    ray_inst.instanceCustomIndex =
        instance.meshIndex;  // gl_InstanceCustomIndexEXT
    ray_inst.accelerationStructureReference =
        m_asBuilder.blasSet[instance.meshIndex].address;
    ray_inst.instanceShaderBindingTableRecordOffset =
        shaderManager.getSbtOffset(instance.hit_group);
    ray_inst.flags = flags;
    ray_inst.mask = RAY_MASK_OPAQUE;
    if (sceneGeometry.isCutout(instance))
    {
      // The any-hit shader finds the holes
      ray_inst.flags |= VK_GEOMETRY_INSTANCE_FORCE_NO_OPAQUE_BIT_KHR;
      ray_inst.mask = RAY_MASK_CUTOUT;
    }
    tlasInstances.emplace_back(ray_inst);
  }
  return tlasInstances;
}

/**********************************************************/
nvvk::AccelerationStructure VulkanAccelerationStructures::tlas() const
/**********************************************************/
{
  return m_asBuilder.tlas;
}

/**********************************************************/
nvvk::AccelerationStructure VulkanAccelerationStructures::shadowTlas() const
/**********************************************************/
{
  const bool usable =
      !m_shadowOutdated && m_shadowBuilder.tlas.accel != VK_NULL_HANDLE;
  return usable ? m_shadowBuilder.tlas : m_asBuilder.tlas;
}

/**********************************************************/
void VulkanAccelerationStructures::updateShadowGeometry(
    const scene::SceneResourcesManager& scene)
/**********************************************************/
{
  if (!m_shadowOutdated)
  {
    return;
  }
  if (m_framesUntilShadowBuild > 0)
  {
    --m_framesUntilShadowBuild;
    return;
  }
  // Earlier frames can still be tracing the old geometry
  m_context->waitForDeviceIdle();
  m_shadowBuilder.deinitAccelerationStructures();
  buildShadowGeometry(scene);
  m_shadowOutdated = false;
}

/**********************************************************/
void VulkanAccelerationStructures::buildShadowGeometry(
    const scene::SceneResourcesManager& scene)
/**********************************************************/
{
  SCOPED_TIMER_FUNC();

  const scene::Scene& sceneGeometry = scene.data();
  if (sceneGeometry.instances.size() < 2)
  {
    return;
  }

  uint64_t meshTriangles = 0;
  for (const shaderio::MeshPrimitive& mesh : sceneGeometry.meshes)
  {
    meshTriangles += mesh.triMesh.indices.count / 3U;
  }

  uint64_t mergedTriangles = 0;
  std::vector<nvvk::AccelerationStructureGeometryInfo> geometries;
  std::vector<VkTransformMatrixKHR> transforms;
  geometries.reserve(sceneGeometry.instances.size());
  transforms.reserve(sceneGeometry.instances.size());
  for (const shaderio::Instance& instance : sceneGeometry.instances)
  {
    if (sceneGeometry.isCutout(instance))
    {
      continue;
    }
    geometries.push_back(
        primitiveToGeometry(sceneGeometry.meshes[instance.meshIndex]));
    transforms.push_back(nvvk::toTransformMatrixKHR(instance.transform));
    mergedTriangles += geometries.back().rangeInfo.primitiveCount;
  }
  if (geometries.empty())
  {
    return;
  }
  if (mergedTriangles > kMaxShadowDuplication * meshTriangles)
  {
    LOGI("Shadow geometry: not merged, %zu instances share their meshes\n",
         sceneGeometry.instances.size());
    return;
  }

  // The build reads one transform for each geometry
  auto& allocator = m_context->getAllocator();
  constexpr VkDeviceSize transformAlignment = 16;
  nvvk::Buffer transformBuffer;
  NVVK_CHECK(allocator.createBuffer(
      transformBuffer, std::span(transforms).size_bytes(),
      VK_BUFFER_USAGE_2_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR |
          VK_BUFFER_USAGE_2_SHADER_DEVICE_ADDRESS_BIT,
      VMA_MEMORY_USAGE_AUTO,
      VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT |
          VMA_ALLOCATION_CREATE_MAPPED_BIT,
      transformAlignment));
  NVVK_DBG_NAME(transformBuffer.buffer);
  std::memcpy(transformBuffer.mapping, transforms.data(),
              std::span(transforms).size_bytes());
  NVVK_CHECK(vmaFlushAllocation(allocator, transformBuffer.allocation, 0,
                                VK_WHOLE_SIZE));
  for (size_t i = 0; i < geometries.size(); ++i)
  {
    geometries[i].geometry.geometry.triangles.transformData.deviceAddress =
        transformBuffer.address + i * sizeof(VkTransformMatrixKHR);
  }

  m_shadowBuilder.blasSubmitBuildMergedAndWait(
      geometries, VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT_KHR |
                      VK_BUILD_ACCELERATION_STRUCTURE_ALLOW_COMPACTION_BIT_KHR);
  allocator.destroyBuffer(transformBuffer);
  allocator.destroyBuffer(m_shadowBuilder.blasScratchBuffer);
  m_shadowBuilder.blasScratchBuffer = {};

  // The geometry is already in world space
  VkAccelerationStructureInstanceKHR instance{};
  instance.transform = nvvk::toTransformMatrixKHR(glm::mat4(1.0f));
  instance.mask = 0xFF;
  instance.flags = VK_GEOMETRY_INSTANCE_TRIANGLE_FACING_CULL_DISABLE_BIT_KHR;
  instance.accelerationStructureReference = m_shadowBuilder.blasSet[0].address;
  m_shadowBuilder.tlasSubmitBuildAndWait(
      {instance}, VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT_KHR);

  constexpr double bytesPerMiB = 1024.0 * 1024.0;
  const auto& stats = m_shadowBuilder.blasBuildStatistics;
  LOGI("Shadow geometry: merged %zu instances, %llu triangles, %.0f MiB "
       "(%.0f MiB before compaction)\n",
       geometries.size(),
       static_cast<unsigned long long>(mergedTriangles),
       double(stats.totalCompactSize) / bytesPerMiB,
       double(stats.totalOriginalSize) / bytesPerMiB);
}

//--------------------------------------------------------------------------------------------------
// Converting a PrimitiveMesh as input for BLAS
//

/**********************************************************/
nvvk::AccelerationStructureGeometryInfo
VulkanAccelerationStructures::primitiveToGeometry(
    const shaderio::MeshPrimitive& mesh)
/**********************************************************/
{
  nvvk::AccelerationStructureGeometryInfo result = {};

  const shaderio::TriangleMesh triMesh = mesh.triMesh;
  const auto triangleCount = static_cast<uint32_t>(triMesh.indices.count / 3U);

  // Describe buffer as array of VertexObj.
  VkAccelerationStructureGeometryTrianglesDataKHR triangles{
      .sType =
          VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_TRIANGLES_DATA_KHR,
      .vertexFormat = VK_FORMAT_R32G32B32_SFLOAT,  // vec3 vertex position data
      .vertexData = {.deviceAddress = VkDeviceAddress(mesh.buffer.address) +
                                      triMesh.positions.offset},
      .vertexStride = triMesh.positions.byteStride,
      .maxVertex = triMesh.positions.count - 1,
      .indexType = VkIndexType(mesh.indexType),
      .indexData = {.deviceAddress = VkDeviceAddress(mesh.buffer.address) +
                                     triMesh.indices.offset},
  };

  // Identify the above data as containing opaque triangles.
  result.geometry = VkAccelerationStructureGeometryKHR{
      .sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR,
      .geometryType = VK_GEOMETRY_TYPE_TRIANGLES_KHR,
      .geometry = {.triangles = triangles},
      .flags = VK_GEOMETRY_NO_DUPLICATE_ANY_HIT_INVOCATION_BIT_KHR |
               VK_GEOMETRY_OPAQUE_BIT_KHR,
  };

  result.rangeInfo =
      VkAccelerationStructureBuildRangeInfoKHR{.primitiveCount = triangleCount};

  return result;
}

}  // namespace vkb
