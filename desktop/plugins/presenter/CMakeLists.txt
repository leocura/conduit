qt_add_resources(presenter_SRCS assets.qrc)

conduit_add_plugin(conduit_presenter SOURCES presenterplugin.cpp ${presenter_SRCS})

target_link_libraries(conduit_presenter
    conduitcore
    Qt::DBus
    Qt::Quick
    KF6::I18n
)

install(FILES "conduit_presenter_config.qml" DESTINATION ${KDE_INSTALL_DATADIR}/conduit)
