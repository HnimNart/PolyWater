#pragma once

#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <vector>

namespace vkb
{
class ShaderCache
{
public:
  explicit ShaderCache(std::filesystem::path directory);

  bool load(const std::string& key, std::vector<uint32_t>& spirv) const;
  bool store(const std::string& key,
             const std::vector<std::filesystem::path>& dependencies,
             std::span<const uint32_t> spirv) const;

private:
  std::filesystem::path pathForKey(const std::string& key) const;
  std::filesystem::path m_directory;
};
}  // namespace vkb
