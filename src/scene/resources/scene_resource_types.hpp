#pragma once

#include <cstdint>
#include <string>

#include "core/image.hpp"
#include "models/optimizer.hpp"
#include "renderer/interfaces/device_assets_interface.hpp"

using InstanceID = uint32_t;
using MaterialID = uint32_t;
using MeshID = IDeviceAssets::MeshID;
using TextureID = IDeviceAssets::TextureID;

namespace scene
{

// Everything needed to put a removed instance back
struct InstanceEntry
{
  shaderio::Instance instance;
  std::string name;
  uint64_t lightmapRevision;  // Bake that the lightmap belongs to
};

}  // namespace scene
