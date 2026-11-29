# The engine plus ClientHook, run from the frame hook
openmw_add_executable(openmw-mp
    ${CMAKE_SOURCE_DIR}/files/windows/openmw.rc
    ${CMAKE_SOURCE_DIR}/files/windows/openmw.exe.manifest
    main.cpp
    clienthook.cpp
    clienthook.hpp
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
