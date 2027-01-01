#include "shader_manager.hpp"

#include <cassert>
#include <stdexcept>

#include "core/string_utils.hpp"

/**********************************************************/
ShaderManager::ShaderManager()
/**********************************************************/
{
}

/**********************************************************/
void ShaderManager::registerRaygen(const std::string& prettyName,
                                   const std::string& baseName)
/**********************************************************/
{
  assert(m_raygens.find(prettyName) == m_raygens.end() &&
         "Raygen shader name already registered!");
  m_raygens.emplace(prettyName, RaygenEntry{.prettyName = prettyName,
                                            .filename = baseName + ".slang",
                                            .entryPoint = baseName,
                                            .spirv = {}});
}

/**********************************************************/
void ShaderManager::registerMiss(const std::string& prettyName,
                                 const std::string& baseName)
/**********************************************************/
{
  assert(m_misses.find(prettyName) == m_misses.end() &&
         "Miss shader name already registered!");
  m_misses.emplace(prettyName, MissEntry{.prettyName = prettyName,
                                         .filename = baseName + ".slang",
                                         .entryPoint = baseName,
                                         .spirv = {}});
}

/**********************************************************/
void ShaderManager::registerAnyHit(const std::string& prettyName,
                                   const std::string& baseName)
/**********************************************************/
{
  assert(m_anyHits.find(prettyName) == m_anyHits.end() &&
         "Any-hit shader name already registered!");
  m_anyHits.emplace(prettyName, AnyHitEntry{.prettyName = prettyName,
                                            .filename = baseName + ".slang",
                                            .entryPoint = "rahit_" + baseName,
                                            .spirv = {}});
}

/**********************************************************/
void ShaderManager::registerMaterial(MaterialType type,
                                     const std::string& baseName,
                                     std::span<const uint32_t> spirv)
/**********************************************************/
{
  assert(m_registry.find(type) == m_registry.end() &&
         "MaterialType already registered!");

  m_registry[type] = MaterialEntry{.type = type,
                                   .prettyName = core::capitalize(baseName),
                                   .filename = baseName + ".slang",
                                   .entryPoint = "rchit_" + baseName,
                                   .sbtIndex = 0,
                                   .spirv = spirv};
}

/**********************************************************/
uint32_t ShaderManager::getSbtOffset(MaterialType type) const
/**********************************************************/
{
  auto it = m_registry.find(type);
  return (it != m_registry.end()) ? it->second.sbtIndex : 0;
}

/**********************************************************/
std::map<MaterialType, MaterialEntry>& ShaderManager::getRegistry()
/**********************************************************/
{
  return m_registry;
}

/**********************************************************/
const std::map<MaterialType, MaterialEntry>& ShaderManager::getRegistry() const
/**********************************************************/
{
  return m_registry;
}

/**********************************************************/
const RaygenEntry& ShaderManager::getRaygen(const std::string& name) const
/**********************************************************/
{
  auto it = m_raygens.find(name);
  if (it == m_raygens.end())
    throw std::out_of_range("Raygen shader not registered: " + name);
  return it->second;
}

/**********************************************************/
const MissEntry& ShaderManager::getMiss(const std::string& name) const
/**********************************************************/
{
  auto it = m_misses.find(name);
  if (it == m_misses.end())
    throw std::out_of_range("Miss shader not registered: " + name);
  return it->second;
}

/**********************************************************/
const AnyHitEntry& ShaderManager::getAnyHit(const std::string& name) const
/**********************************************************/
{
  auto it = m_anyHits.find(name);
  if (it == m_anyHits.end())
    throw std::out_of_range("Any-hit shader not registered: " + name);
  return it->second;
}
