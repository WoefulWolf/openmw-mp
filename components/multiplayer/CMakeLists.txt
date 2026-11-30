# Transport and wire protocol for server and client. Keep it free of apps/openmw, OSG and SDL.

set(OPENMW_NETWORK_DEPS_DIR "${CMAKE_SOURCE_DIR}/deps/network" CACHE PATH
    "GameNetworkingSockets and c-ares sources, and static OpenSSL and protobuf/abseil installs")
# Without them, GameNetworkingSockets and OpenSSL are found as packages (vcpkg in CI)

if(EXISTS "${OPENMW_NETWORK_DEPS_DIR}/GameNetworkingSockets-1.6.0/CMakeLists.txt")
    foreach(required
            "GameNetworkingSockets-1.6.0/CMakeLists.txt"
            "c-ares-1.34.8/CMakeLists.txt"
            "openssl-install/include/openssl/ssl.h"
            "protobuf-install/lib/cmake/protobuf/protobuf-config.cmake"
            "protobuf-install/lib/cmake/absl/abslConfig.cmake"
            "utf8_range/utf8_range.h")
        if(NOT EXISTS "${OPENMW_NETWORK_DEPS_DIR}/${required}")
            message(FATAL_ERROR "Multiplayer networking needs ${OPENMW_NETWORK_DEPS_DIR}/${required}")
        endif()
    endforeach()

    enable_language(C)

    # GameNetworkingSockets: static, OpenSSL crypto, no WebRTC/ICE
    set(BUILD_SHARED_LIB OFF CACHE BOOL "" FORCE)
    set(BUILD_STATIC_LIB ON CACHE BOOL "" FORCE)
    set(BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
    set(BUILD_TESTS OFF CACHE BOOL "" FORCE)
    set(BUILD_TOOLS OFF CACHE BOOL "" FORCE)
    set(ENABLE_ICE OFF CACHE BOOL "" FORCE)
    set(USE_STEAMWEBRTC OFF CACHE BOOL "" FORCE)
    set(USE_CRYPTO OpenSSL CACHE STRING "" FORCE)
    set(Protobuf_USE_STATIC_LIBS ON CACHE BOOL "" FORCE)
    set(Protobuf_DIR "${OPENMW_NETWORK_DEPS_DIR}/protobuf-install/lib/cmake/protobuf" CACHE PATH "" FORCE)
    set(absl_DIR "${OPENMW_NETWORK_DEPS_DIR}/protobuf-install/lib/cmake/absl" CACHE PATH "" FORCE)
    set(OPENSSL_USE_STATIC_LIBS ON CACHE BOOL "" FORCE)
    set(OPENSSL_ROOT_DIR "${OPENMW_NETWORK_DEPS_DIR}/openssl-install" CACHE PATH "" FORCE)
    find_package(OpenSSL REQUIRED COMPONENTS Crypto)

    set(CARES_STATIC ON CACHE BOOL "" FORCE)
    set(CARES_SHARED OFF CACHE BOOL "" FORCE)
    set(CARES_INSTALL OFF CACHE BOOL "" FORCE)
    set(CARES_BUILD_TESTS OFF CACHE BOOL "" FORCE)
    set(CARES_BUILD_CONTAINER_TESTS OFF CACHE BOOL "" FORCE)
    set(CARES_BUILD_TOOLS OFF CACHE BOOL "" FORCE)
    set(CARES_WERROR OFF CACHE BOOL "" FORCE)
    if(MSVC)
        set(CARES_MSVC_STATIC_RUNTIME OFF CACHE BOOL "" FORCE)
    endif()

    find_package(absl CONFIG REQUIRED)
    foreach(lib utf8_range utf8_validity)
        find_library(OPENMW_NETWORK_${lib}_LIBRARY NAMES ${lib} lib${lib}
            PATHS "${OPENMW_NETWORK_DEPS_DIR}/protobuf-install/lib" NO_DEFAULT_PATH REQUIRED)
        if(NOT TARGET utf8_range::${lib})
            add_library(utf8_range::${lib} STATIC IMPORTED GLOBAL)
            set_target_properties(utf8_range::${lib} PROPERTIES
                IMPORTED_LOCATION "${OPENMW_NETWORK_${lib}_LIBRARY}"
                INTERFACE_INCLUDE_DIRECTORIES "${OPENMW_NETWORK_DEPS_DIR}/utf8_range")
        endif()
    endforeach()
    set_property(TARGET utf8_range::utf8_validity PROPERTY INTERFACE_LINK_LIBRARIES absl::strings)

    add_subdirectory("${OPENMW_NETWORK_DEPS_DIR}/c-ares-1.34.8" multiplayer-cares EXCLUDE_FROM_ALL)
    add_subdirectory("${OPENMW_NETWORK_DEPS_DIR}/GameNetworkingSockets-1.6.0" multiplayer-gns EXCLUDE_FROM_ALL)
    if(MSVC)
        # Lean Windows headers hide the timer API it uses
        target_compile_options(GameNetworkingSockets_s PRIVATE /FI${CMAKE_CURRENT_SOURCE_DIR}/net/windowsgnscompat.hpp)
    endif()
    set(OPENMW_NETWORK_LIBRARIES GameNetworkingSockets::static c-ares::cares_static OpenSSL::Crypto)
else()
    # A static GameNetworkingSockets package, as vcpkg's x64-windows-static-md triplet builds it; protobuf's own
    # config brings the abseil libraries it links, CMake's FindProtobuf doesn't
    set(CMAKE_FIND_PACKAGE_PREFER_CONFIG ON)
    find_package(GameNetworkingSockets CONFIG REQUIRED)
    find_package(OpenSSL REQUIRED COMPONENTS Crypto)
    if(TARGET GameNetworkingSockets::GameNetworkingSockets_s)
        set(OPENMW_NETWORK_LIBRARIES GameNetworkingSockets::GameNetworkingSockets_s OpenSSL::Crypto)
    else()
        set(OPENMW_NETWORK_LIBRARIES GameNetworkingSockets::GameNetworkingSockets OpenSSL::Crypto)
    endif()
    if(WIN32)
        # Static OpenSSL's system libraries
        list(APPEND OPENMW_NETWORK_LIBRARIES crypt32 ws2_32 advapi32 user32)
    endif()
endif()

add_library(openmw_multiplayer STATIC
    auth/password.hpp
    auth/password.cpp
    net/transport.hpp
    net/transport.cpp
    protocol/codec.hpp
    protocol/messages.hpp
    protocol/messages.cpp
)
target_compile_features(openmw_multiplayer PUBLIC cxx_std_20)
target_include_directories(openmw_multiplayer PUBLIC ${CMAKE_SOURCE_DIR})
target_compile_definitions(openmw_multiplayer PRIVATE STEAMNETWORKINGSOCKETS_OPENSOURCE)
target_link_libraries(openmw_multiplayer PRIVATE ${OPENMW_NETWORK_LIBRARIES})

add_executable(openmw-multiplayer-selftest selftest.cpp)
target_link_libraries(openmw-multiplayer-selftest PRIVATE openmw_multiplayer)
