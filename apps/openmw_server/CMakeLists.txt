set(OPENMW_SERVER_SOURCES
    main.cpp
    crashtrace.cpp
    asynclog.cpp
    serverengine.cpp
    cellownership.cpp
    remoteplayers.cpp
    respawn.cpp
    netserver.cpp
    storage.cpp
    accounts.cpp
    story.cpp
    serverconsole.cpp
    characterstore.cpp
    savefile.cpp
    createdrecords.cpp
    worldstore.cpp
    containers.cpp
    lootrules.cpp
    presentation.cpp
    sharedscripts.cpp
    towns.cpp
    doortest.cpp
    tickstats.cpp
    testwalker.cpp
    headless/headlesscontext.cpp
    headless/nullwindowmanager.cpp
)

set(OPENMW_SERVER_HEADERS
    serverengine.hpp
    crashtrace.hpp
    asynclog.hpp
    cellownership.hpp
    remoteplayers.hpp
    netserver.hpp
    storage.hpp
    accounts.hpp
    story.hpp
    serverconsole.hpp
    characterstore.hpp
    savefile.hpp
    createdrecords.hpp
    worldstore.hpp
    containers.hpp
    presentation.hpp
    sharedscripts.hpp
    towns.hpp
    doortest.hpp
    tickstats.hpp
    testwalker.hpp
    headless/headlesscontext.hpp
    headless/nullinputmanager.hpp
    headless/nullwindowmanager.hpp
)

source_group(apps/openmw_server FILES ${OPENMW_SERVER_SOURCES} ${OPENMW_SERVER_HEADERS})

# Console app: no window, logs to stdout
add_executable(openmw-server ${OPENMW_SERVER_SOURCES} ${OPENMW_SERVER_HEADERS})

target_link_libraries(openmw-server openmw-lib openmw_multiplayer)

if (MSVC)
    target_compile_options(openmw-server PRIVATE /bigobj)
    # Map file to read crash trace offsets without a debugger
    target_link_options(openmw-server PRIVATE /MAP)
endif()

if (BUILD_WITH_CODE_COVERAGE)
    target_compile_options(openmw-server PRIVATE --coverage)
    target_link_libraries(openmw-server gcov)
endif()

# Test client; links only the multiplayer library
add_executable(openmw-testclient testclient.cpp)
target_link_libraries(openmw-testclient PRIVATE openmw_multiplayer)

if (NOT APPLE)
    install(TARGETS openmw-server ${runtime_dependency_arguments})
endif()
