# vk_oidn: Open Image Denoise as Vulkan compute shaders, by NVIDIA.
# A static library that contains the shaders and the network weights.
include(FetchContent)

set(VK_OIDN_VERSION "0.3.1")

if(WIN32)
    set(VK_OIDN_ARCHIVE "vk_oidn-${VK_OIDN_VERSION}-windows-x64.zip")
    set(VK_OIDN_SHA256 "7c1916cdc13d1209b0c42b5d98165cbcf0ce6ce5011c3641ff46c07aa5654e3e")
else()
    set(VK_OIDN_ARCHIVE "vk_oidn-${VK_OIDN_VERSION}-linux-x64.tar.gz")
    set(VK_OIDN_SHA256 "154219bfa3786343e0958a1992213cd25bbb6c799cc3e6da2369c9b3fa23cb41")
endif()

FetchContent_Declare(vk_oidn_sdk
    URL "https://github.com/nvpro-samples/vk_oidn/releases/download/v${VK_OIDN_VERSION}/${VK_OIDN_ARCHIVE}"
    URL_HASH SHA256=${VK_OIDN_SHA256}
)
FetchContent_MakeAvailable(vk_oidn_sdk)

# The API may still change between versions
find_package(vk_oidn ${VK_OIDN_VERSION} EXACT CONFIG REQUIRED
             PATHS "${vk_oidn_sdk_SOURCE_DIR}" NO_DEFAULT_PATH)
