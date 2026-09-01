add_library(kdeconnect_audiostream_engine STATIC engine/pipewireengine.cpp)
ecm_qt_declare_logging_category(kdeconnect_audiostream_engine
    HEADER audiostream_engine_debug.h
    IDENTIFIER KDECONNECT_AUDIOSTREAM_ENGINE CATEGORY_NAME kdeconnect.plugin.audiostream.engine
    DEFAULT_SEVERITY Warning
    EXPORT kdeconnect-kde DESCRIPTION "kdeconnect (audiostream engine)"
)
target_include_directories(kdeconnect_audiostream_engine PUBLIC engine ${CMAKE_CURRENT_BINARY_DIR})
target_link_libraries(kdeconnect_audiostream_engine PUBLIC Qt::Core PkgConfig::PipeWire)
set_target_properties(kdeconnect_audiostream_engine PROPERTIES POSITION_INDEPENDENT_CODE ON)

kdeconnect_add_plugin(kdeconnect_audiostream SOURCES audiostreamplugin.cpp session.cpp)
target_link_libraries(kdeconnect_audiostream
    kdeconnectcore
    kdeconnect_audiostream_engine
    Qt::Core
    Qt::DBus
    Qt::Network
)

if(BUILD_TESTING)
    add_executable(audiostream-selftest audiostream-selftest.cpp)
    target_link_libraries(audiostream-selftest Qt::Core kdeconnect_audiostream_engine)
endif()
