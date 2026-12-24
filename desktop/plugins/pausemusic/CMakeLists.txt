conduit_add_plugin(conduit_pausemusic)

if(WIN32)
    target_sources(conduit_pausemusic PRIVATE pausemusicplugin-win.cpp)
else()
    target_sources(conduit_pausemusic PRIVATE pausemusicplugin.cpp)
endif()

target_link_libraries(conduit_pausemusic
    conduitcore
    conduitdbusinterfaces
    Qt::Core
    Qt::DBus
)
if (WIN32)
    target_link_libraries(conduit_pausemusic windowsapp)
else()
    target_link_libraries(conduit_pausemusic KF6::PulseAudioQt)
endif()

install(FILES "conduit_pausemusic_config.qml" DESTINATION ${KDE_INSTALL_DATADIR}/conduit)
