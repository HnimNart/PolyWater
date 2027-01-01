#pragma once

#include <cstdint>
#include <map>
#include <span>
#include <string>

#include "shaders/shared/structs.h"

struct MaterialEntry
{
  MaterialType type;
  std::string prettyName;  // "diffuse"
  std::string filename;    // e.g., "diffuse.slang"
  std::string entryPoint;  // e.g., "rchit_diffuse"
  uint32_t sbtIndex = 0;
  std::span<const uint32_t> spirv;
};

struct RaygenEntry
{
  std::string prettyName;  // "diffuse"
  std::string filename;
  std::string entryPoint;
  std::span<const uint32_t> spirv;
};

struct MissEntry
{
  std::string prettyName;  // "diffuse"
  std::string filename;
  std::string entryPoint;
  std::span<const uint32_t> spirv;
};

struct AnyHitEntry
{
  std::string prettyName;  // "cutout"
  std::string filename;
  std::string entryPoint;
  std::span<const uint32_t> spirv;
};

class ShaderManager
{
public:
  ShaderManager();

  /**
   * @brief Registers a material and its associated shader metadata.
   * @param baseName The base name of the shader (e.g., "glass" becomes
   * "glass.slang")
   */
  void registerMaterial(MaterialType type, const std::string& baseName,
                        std::span<const uint32_t> spirv = {});
  void registerRaygen(const std::string& prettyName,
                      const std::string& baseName);
  void registerMiss(const std::string& prettyName,
                    const std::string& baseName);
  void registerAnyHit(const std::string& prettyName,
                      const std::string& baseName);

  uint32_t getSbtOffset(MaterialType type) const;

  // Accessors
  std::map<MaterialType, MaterialEntry>& getRegistry();
  const std::map<MaterialType, MaterialEntry>& getRegistry() const;

  const RaygenEntry& getRaygen(const std::string& name) const;
  const MissEntry& getMiss(const std::string& name) const;
  const AnyHitEntry& getAnyHit(const std::string& name) const;

private:
  std::map<MaterialType, MaterialEntry> m_registry;
  std::map<std::string, RaygenEntry> m_raygens;
  std::map<std::string, MissEntry> m_misses;
  std::map<std::string, AnyHitEntry> m_anyHits;
};
