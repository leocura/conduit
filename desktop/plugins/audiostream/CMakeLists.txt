add_library(conduit_audiostream_engine STATIC engine/pipewireengine.cpp)
ecm_qt_declare_logging_category(conduit_audiostream_engine
    HEADER audiostream_engine_debug.h
    IDENTIFIER CONDUIT_AUDIOSTREAM_ENGINE CATEGORY_NAME conduit.plugin.audiostream.engine
    DEFAULT_SEVERITY Warning
    EXPORT conduit DESCRIPTION "conduit (audiostream engine)"
)
target_include_directories(conduit_audiostream_engine PUBLIC engine ${CMAKE_CURRENT_BINARY_DIR})
target_link_libraries(conduit_audiostream_engine PUBLIC Qt::Core PkgConfig::PipeWire)
set_target_properties(conduit_audiostream_engine PROPERTIES POSITION_INDEPENDENT_CODE ON)

add_library(conduit_audiostream_codec STATIC
    codec/bitratecontroller.cpp
    codec/driftcompensator.cpp
    codec/jitterbuffer.cpp
    codec/opuscodec.cpp
    codec/rtp.cpp
)
target_include_directories(conduit_audiostream_codec PUBLIC codec)
target_link_libraries(conduit_audiostream_codec PUBLIC Qt::Core PkgConfig::Opus PkgConfig::Soxr)
set_target_properties(conduit_audiostream_codec PROPERTIES POSITION_INDEPENDENT_CODE ON)

conduit_add_plugin(conduit_audiostream
    SOURCES
        audiostreamplugin.cpp
        session.cpp
        transport/mediatransport.cpp
        transport/dtlstransport.cpp
        transport/tlstransport.cpp
)
target_link_libraries(conduit_audiostream
    conduitcore
    conduit_audiostream_codec
    conduit_audiostream_engine
    KF6::I18n
    KF6::Notifications
    Qt::Core
    Qt::DBus
    Qt::Network
)

install(FILES "conduit_audiostream_config.qml" DESTINATION ${KDE_INSTALL_DATADIR}/conduit)

if(BUILD_TESTING)
    add_executable(audiostream-selftest audiostream-selftest.cpp)
    target_link_libraries(audiostream-selftest Qt::Core conduit_audiostream_engine)
endif()
