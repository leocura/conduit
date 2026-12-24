conduit_add_plugin(conduit_sendnotifications)

target_sources(conduit_sendnotifications PRIVATE
    sendnotificationsplugin.cpp
    notificationslistener.cpp
    notifyingapplication.cpp
)

add_subdirectory(pw_libnotificationmanager)

target_link_libraries(conduit_sendnotifications
    conduitcore
    KF6::I18n
    Qt::Gui
    KF6::IconThemes
    KF6::ConfigCore
)


if(WIN32)
target_sources(conduit_sendnotifications PRIVATE windowsnotificationslistener.cpp)
target_link_libraries(conduit_sendnotifications runtimeobject windowsapp)
else()
target_sources(conduit_sendnotifications PRIVATE dbusnotificationslistener.cpp)
target_link_libraries(conduit_sendnotifications PkgConfig::DBus)
endif()

install(FILES "conduit_sendnotifications_config.qml" DESTINATION ${KDE_INSTALL_DATADIR}/conduit)
