# Embeds the renderer version in an executable, where Windows and macOS look for
# it. Linux has no such place, so this does nothing there.
set(APP_VERSION_TEMPLATE_DIR "${CMAKE_CURRENT_LIST_DIR}/templates")

function(embed_app_version TARGET_NAME)
    set(APP_NAME ${TARGET_NAME})
    if(WIN32)
        set(VERSION_RC "${CMAKE_CURRENT_BINARY_DIR}/version.rc")
        configure_file("${APP_VERSION_TEMPLATE_DIR}/version.rc.in" "${VERSION_RC}" @ONLY)
        target_sources(${TARGET_NAME} PRIVATE "${VERSION_RC}")
    elseif(APPLE)
        set(INFO_PLIST "${CMAKE_CURRENT_BINARY_DIR}/Info.plist")
        configure_file("${APP_VERSION_TEMPLATE_DIR}/Info.plist.in" "${INFO_PLIST}" @ONLY)
        target_link_options(${TARGET_NAME} PRIVATE
            "LINKER:-sectcreate,__TEXT,__info_plist,${INFO_PLIST}")
        set_property(TARGET ${TARGET_NAME} APPEND PROPERTY LINK_DEPENDS "${INFO_PLIST}")
    endif()
endfunction()
