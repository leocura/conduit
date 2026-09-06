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

add_library(kdeconnect_audiostream_codec STATIC
    codec/bitratecontroller.cpp
    codec/driftcompensator.cpp
    codec/jitterbuffer.cpp
    codec/opuscodec.cpp
    codec/rtp.cpp
)
target_include_directories(kdeconnect_audiostream_codec PUBLIC codec)
target_link_libraries(kdeconnect_audiostream_codec PUBLIC Qt::Core PkgConfig::Opus PkgConfig::Soxr)
set_target_properties(kdeconnect_audiostream_codec PROPERTIES POSITION_INDEPENDENT_CODE ON)

kdeconnect_add_plugin(kdeconnect_audiostream
    SOURCES
        audiostreamplugin.cpp
        session.cpp
        transport/mediatransport.cpp
        transport/dtlstransport.cpp
        transport/tlstransport.cpp
)
target_link_libraries(kdeconnect_audiostream
    kdeconnectcore
    kdeconnect_audiostream_codec
    kdeconnect_audiostream_engine
    KF6::I18n
    KF6::Notifications
    Qt::Core
    Qt::DBus
    Qt::Network
)

install(FILES "kdeconnect_audiostream_config.qml" DESTINATION ${KDE_INSTALL_DATADIR}/kdeconnect)

if(BUILD_TESTING)
    add_executable(audiostream-selftest audiostream-selftest.cpp)
    target_link_libraries(audiostream-selftest Qt::Core kdeconnect_audiostream_engine)
endif()
