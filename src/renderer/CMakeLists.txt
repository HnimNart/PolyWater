add_library(render_interfaces
    interfaces/renderer_interface.hpp
    interfaces/render_graph_interface.hpp
    interfaces/render_graph_interface.cpp
    interfaces/tone_mapper_interface.hpp

    camera_jitter.cpp
    camera_jitter.hpp
    graph_features.cpp
    graph_features.hpp
    pipeline_traits.hpp
    shader_manager.cpp
    shader_manager.hpp
)

# Also linked into the shared app_lib
set_target_properties(render_interfaces PROPERTIES POSITION_INDEPENDENT_CODE ON)

target_link_libraries(render_interfaces
    PUBLIC
        common
        core_lib
        scene_lib
        glm
    PRIVATE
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
