# The engine plus ClientHook, run from the frame hook
openmw_add_executable(openmw-mp
    ${CMAKE_SOURCE_DIR}/files/windows/openmw.rc
    ${CMAKE_SOURCE_DIR}/files/windows/openmw.exe.manifest
    main.cpp
    clienthook.cpp
    clienthook.hpp
    joinwindow.cpp
    joinwindow.hpp
    remotedialogue.cpp
    remotedialogue.hpp
    interpolation.hpp
    # Created records come as small saves, read as the server writes them
    ${CMAKE_SOURCE_DIR}/apps/openmw_server/savefile.cpp
    ${CMAKE_SOURCE_DIR}/apps/openmw_server/createdrecords.cpp
)
target_link_libraries(openmw-mp openmw-lib openmw_multiplayer)
if (MSVC)
    target_compile_options(openmw-mp PRIVATE /bigobj)
endif()

# The join window and menu button, read from resources/vfs-mp
if (DEFINED OPENMW_RESOURCES_ROOT)
    file(GLOB_RECURSE OPENMW_MP_DATA_FILES RELATIVE "${CMAKE_CURRENT_SOURCE_DIR}/data" CONFIGURE_DEPENDS
        "${CMAKE_CURRENT_SOURCE_DIR}/data/*")
    foreach (f ${OPENMW_MP_DATA_FILES})
        copy_resource_file("${CMAKE_CURRENT_SOURCE_DIR}/data/${f}" "${OPENMW_RESOURCES_ROOT}" "resources/vfs-mp/${f}")
    endforeach (f)
endif()

if (NOT APPLE)
    install(TARGETS openmw-mp ${runtime_dependency_arguments})
endif()
