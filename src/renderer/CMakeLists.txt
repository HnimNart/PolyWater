add_library(render_interfaces
    interfaces/device_assets_interface.hpp
    interfaces/renderer_interface.hpp
    interfaces/render_graph_interface.hpp
    interfaces/render_graph_interface.cpp
    interfaces/tone_mapper_interface.hpp

    graph_features.cpp
    graph_features.hpp
    pipeline_traits.hpp
    shader_manager.cpp
    shader_manager.hpp
)

target_link_libraries(render_interfaces
    PUBLIC
        common
        glm
    PRIVATE
        core_lib    
        fmt
        Slang
)

target_include_directories(render_interfaces
    PRIVATE    
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/../>
        ${SHADER_OUTPUT_DIR}/../
        ${SHADER_OUTPUT_DIR}
    )

target_include_directories(render_interfaces PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}>
)


if(UNIX AND NOT APPLE)
    message(STATUS "Linux detected: adding Vulkan components")
    add_subdirectory(vulkan)
endif()
