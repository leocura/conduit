add_definitions(-DTRANSLATION_DOMAIN=\"conduit-core\")

add_subdirectory(backends/lan)
add_subdirectory(backends/loopback)

option(BLUETOOTH_ENABLED "Bluetooth support for kdeconnect" ON)
if(BLUETOOTH_ENABLED)
    find_package(Qt6 ${QT_MIN_VERSION} REQUIRED COMPONENTS Bluetooth)
    add_subdirectory(backends/bluetooth)
endif()

option(LOOPBACK_ENABLED "Loopback backend enabled" OFF)

add_library(conduitcore)

qt_extract_metatypes(conduitcore)

target_sources(conduitcore PRIVATE
    ${backends_conduit_SRCS}

    backends/linkprovider.cpp
    backends/devicelink.cpp
    backends/pairinghandler.cpp

    conduitplugin.cpp
    conduitpluginconfig.cpp
    pluginloader.cpp

    conduitconfig.cpp
    dbushelper.cpp
    networkpacket.cpp
    filetransferjob.cpp
    compositefiletransferjob.cpp
    daemon.cpp
    device.cpp
    sslhelper.cpp
    core_debug.cpp
    notificationserverinfo.cpp
    openconfig.cpp
)
ecm_qt_declare_logging_category(conduitcore
    HEADER conduit_debug.h
    IDENTIFIER CONDUIT_CORE CATEGORY_NAME conduit.core
    EXPORT conduit DESCRIPTION "conduit (core)")


target_include_directories(conduitcore PUBLIC ${PROJECT_SOURCE_DIR})

find_package(OpenSSL REQUIRED COMPONENTS Crypto)

target_link_libraries(conduitcore
PUBLIC
    Qt::Network
    KF6::CoreAddons
    KF6::KIOCore
    KF6::KIOGui
    OpenSSL::Crypto
PRIVATE
    Qt::DBus
    KF6::I18n
    KF6::ConfigCore
)

if(WIN32)
    target_link_libraries(conduitcore PRIVATE ws2_32.lib) # winsock2
endif()

if (BLUETOOTH_ENABLED)
    target_compile_definitions(conduitcore PRIVATE -DCONDUIT_BLUETOOTH)
    target_link_libraries(conduitcore PRIVATE Qt6::Bluetooth)
endif()

if (LOOPBACK_ENABLED)
    target_compile_definitions(conduitcore PRIVATE -DCONDUIT_LOOPBACK)
endif()

if(NOT APPLE AND NOT WIN32)
    target_link_libraries(conduitcore PRIVATE conduitdbusinterfaces)
    target_compile_definitions(conduitcore PRIVATE -DCONDUIT_USE_AVAHI)
endif()

set_target_properties(conduitcore PROPERTIES
    VERSION ${CONDUIT_VERSION}
    SOVERSION ${CONDUIT_VERSION_MAJOR}
)

generate_export_header(conduitcore EXPORT_FILE_NAME conduitcore_export.h BASE_NAME ConduitCore)

install(TARGETS conduitcore EXPORT conduitLibraryTargets ${CONDUIT_INSTALL_TARGETS_DEFAULT_ARGS} LIBRARY NAMELINK_SKIP)
