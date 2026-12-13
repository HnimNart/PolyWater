#include "shader_cache.hpp"

#include <fstream>
#include <iomanip>
#include <random>
#include <sstream>
#include <system_error>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

namespace vkb
{
namespace
{
constexpr uint64_t offset = 14695981039346656037ULL;
constexpr uint64_t prime = 1099511628211ULL;
constexpr size_t maxWords = 16 * 1024 * 1024;
constexpr size_t maxDependencies = 16384;

uint64_t hashBytes(const char* data, size_t size, uint64_t hash = offset)
{
  for (size_t i = 0; i < size; ++i)
    hash = (hash ^ static_cast<unsigned char>(data[i])) * prime;
  return hash;
}

bool hashFile(const std::filesystem::path& path, uint64_t& hash)
{
  std::ifstream input(path, std::ios::binary);
  if (!input)
    return false;
  hash = offset;
  char buffer[8192];
  while (input.read(buffer, sizeof(buffer)) || input.gcount() > 0)
    hash = hashBytes(buffer, static_cast<size_t>(input.gcount()), hash);
  return input.eof() && !input.bad();
}
}  // namespace

ShaderCache::ShaderCache(std::filesystem::path directory) :
    m_directory(std::move(directory))
{
}

std::filesystem::path ShaderCache::pathForKey(const std::string& key) const
{
  std::ostringstream name;
  name << std::hex << hashBytes(key.data(), key.size()) << ".spvcache";
  return m_directory / name.str();
}

bool ShaderCache::load(const std::string& key,
                       std::vector<uint32_t>& spirv) const
{
  std::ifstream input(pathForKey(key), std::ios::binary);
  std::string magic, storedKey;
  size_t count = 0, words = 0;
  uint64_t expectedCodeHash = 0;
  if (!(input >> magic >> std::quoted(storedKey) >> count >> words >>
        expectedCodeHash) ||
      magic != "PWSHADER1" || storedKey != key || count == 0 ||
      count > maxDependencies || words < 5 || words > maxWords)
    return false;

  for (size_t i = 0; i < count; ++i)
  {
    std::string path;
    uint64_t expectedHash = 0, actualHash = 0;
    if (!(input >> std::quoted(path) >> expectedHash) ||
        !hashFile(std::filesystem::path(path), actualHash) ||
        actualHash != expectedHash)
      return false;
  }
  if (input.get() != '\n')
    return false;
  std::vector<uint32_t> code(words);
  const size_t size = words * sizeof(uint32_t);
  if (!input.read(reinterpret_cast<char*>(code.data()), size) ||
      input.peek() != std::char_traits<char>::eof() || code[0] != 0x07230203 ||
      hashBytes(reinterpret_cast<const char*>(code.data()), size) !=
          expectedCodeHash)
    return false;
  spirv = std::move(code);
  return true;
}

bool ShaderCache::store(const std::string& key,
                        const std::vector<std::filesystem::path>& dependencies,
                        std::span<const uint32_t> spirv) const
{
  if (dependencies.empty() || dependencies.size() > maxDependencies ||
      spirv.size() < 5 || spirv.size() > maxWords || spirv[0] != 0x07230203)
    return false;

  std::ostringstream metadata;
  metadata << "PWSHADER1\n"
           << std::quoted(key) << '\n'
           << dependencies.size() << ' ' << spirv.size() << ' '
           << hashBytes(reinterpret_cast<const char*>(spirv.data()),
                        spirv.size_bytes())
           << '\n';
  for (const auto& path : dependencies)
  {
    uint64_t hash = 0;
    if (!hashFile(path, hash))
      return false;
    metadata << std::quoted(path.string()) << ' ' << hash << '\n';
  }

  std::error_code error;
  std::filesystem::create_directories(m_directory, error);
  if (error)
    return false;

  std::random_device random;
  auto destination = pathForKey(key);
  auto temporary = destination;
  temporary += "." + std::to_string(random()) + ".tmp";
  std::ofstream output(temporary, std::ios::binary | std::ios::trunc);
  output << metadata.str();
  output.write(reinterpret_cast<const char*>(spirv.data()), spirv.size_bytes());
  output.close();
  if (!output)
  {
    std::filesystem::remove(temporary, error);
    return false;
  }
#ifdef _WIN32
  const bool renamed = MoveFileExW(temporary.c_str(), destination.c_str(),
                                   MOVEFILE_REPLACE_EXISTING) != 0;
#else
  std::filesystem::rename(temporary, destination, error);
  const bool renamed = !error;
#endif
  if (!renamed)
  {
    std::filesystem::remove(temporary, error);
    return false;
  }
  return true;
}
}  // namespace vkb
