include(AppVersion)

if(APPLE)
    add_subdirectory(apples)
else()
    add_subdirectory(new_world)
endif()
