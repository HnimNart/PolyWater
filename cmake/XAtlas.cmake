include(FetchContent)

if(NOT TARGET xatlas)
    FetchContent_Declare(
        xatlas_source
        GIT_REPOSITORY https://github.com/jpcy/xatlas.git
        GIT_TAG f700c7790aaa030e794b52ba7791a05c085faf0c
    )
    FetchContent_GetProperties(xatlas_source)
    if(NOT xatlas_source_POPULATED)
        FetchContent_MakeAvailable(xatlas_source)
    endif()

    add_library(xatlas STATIC "${xatlas_source_SOURCE_DIR}/source/xatlas/xatlas.cpp")
    target_include_directories(xatlas PUBLIC "${xatlas_source_SOURCE_DIR}/source/xatlas")
    set_target_properties(xatlas PROPERTIES POSITION_INDEPENDENT_CODE ON)
endif()
