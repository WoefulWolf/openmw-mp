set(OPENMW_SERVER_SOURCES
    main.cpp
    crashtrace.cpp
    asynclog.cpp
    serverengine.cpp
    cellownership.cpp
    remoteplayers.cpp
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
    tickstats.hpp
    testwalker.hpp
    headless/headlesscontext.hpp
    headless/nullinputmanager.hpp
    headless/nullwindowmanager.hpp
)

source_group(apps/openmw_server FILES ${OPENMW_SERVER_SOURCES} ${OPENMW_SERVER_HEADERS})

# Console app: no window, logs to stdout
add_executable(openmw-server ${OPENMW_SERVER_SOURCES} ${OPENMW_SERVER_HEADERS})

target_link_libraries(openmw-server openmw-lib)

if (MSVC)
    target_compile_options(openmw-server PRIVATE /bigobj)
    # Map file to read crash trace offsets without a debugger
    target_link_options(openmw-server PRIVATE /MAP)
endif()

if (BUILD_WITH_CODE_COVERAGE)
    target_compile_options(openmw-server PRIVATE --coverage)
    target_link_libraries(openmw-server gcov)
endif()
