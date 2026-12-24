conduit_add_plugin(conduit_lockdevice)

if (WIN32)
    target_sources(conduit_lockdevice PRIVATE lockdeviceplugin-win.cpp)
else ()
    target_sources(conduit_lockdevice PRIVATE lockdeviceplugin.cpp)
endif()
target_link_libraries(conduit_lockdevice
    conduitcore
    conduitdbusinterfaces
    Qt::DBus
    KF6::I18n
)
