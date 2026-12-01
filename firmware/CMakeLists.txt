find_package(Threads REQUIRED)
set(RADIO_INCLUDE ${PROJECT_SOURCE_DIR}/nano/include)   # radio_protocol.h, shared with the Nano sketches

# Watches the sensor radio link on its own (no GPIO needed, so it also builds on a Mac)
add_executable(radio_monitor
    src/radio/radio_monitor.cpp
    src/radio/RadioSensors.cpp
    src/radio/SerialLink.cpp
    src/radio/ClockFit.cpp
    src/sensors/SensorEvents.cpp
)
target_include_directories(radio_monitor PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src ${RADIO_INCLUDE})
target_link_libraries(radio_monitor PRIVATE Threads::Threads)

# Lights each light over the radio, or runs a mock start (no GPIO needed, so it also builds on a Mac)
add_executable(tree_test
    src/light_tree/TreeTest.cpp
    src/light_tree/LightTree.cpp
    src/radio/SerialLink.cpp
)
target_include_directories(tree_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src ${RADIO_INCLUDE})
target_link_libraries(tree_test PRIVATE Threads::Threads)

# libgpiod v2 C++ bindings (apt: libgpiod-dev, Debian 13+)
# Linux-only, so on macOS the hardware targets are skipped and the rest of the project still configures
find_package(PkgConfig)
if(PkgConfig_FOUND)
    pkg_check_modules(GPIOD IMPORTED_TARGET libgpiodcxx>=2.0)
endif()

if(NOT GPIOD_FOUND)
    message(WARNING "libgpiodcxx not found, skipping firmware and remote_test (build on the BeaglePlay)")
    return()
endif()

# Supabase upload (apt: libcurl4-openssl-dev)
find_package(CURL REQUIRED)

add_executable(firmware
    src/main.cpp
    src/gui_link/StatusSender.cpp
    src/sensors/SensorHealth.cpp
    src/system/SystemControl.cpp
    src/database/Database.cpp
    src/database/SupabaseSync.cpp
    src/light_tree/LightTree.cpp
    src/remote/Remote.cpp
    src/remote/VirtualRemote.cpp
    src/sensors/SensorEvents.cpp
    src/sensors/GpioSensors.cpp
    src/radio/RadioSensors.cpp
    src/radio/SerialLink.cpp
    src/radio/ClockFit.cpp
    src/state_machine/state_machine.cpp
    src/timer/Timer.cpp
)

target_include_directories(firmware PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src ${RADIO_INCLUDE})
target_link_libraries(firmware PRIVATE PkgConfig::GPIOD CURL::libcurl Threads::Threads common)

# Prints every judge-remote press; --lights also drives the tree with them
add_executable(remote_test
    src/remote/RemoteTest.cpp
    src/remote/Remote.cpp
    src/remote/VirtualRemote.cpp
    src/light_tree/LightTree.cpp
    src/radio/SerialLink.cpp
)
target_include_directories(remote_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src ${RADIO_INCLUDE})
target_link_libraries(remote_test PRIVATE PkgConfig::GPIOD Threads::Threads common)
