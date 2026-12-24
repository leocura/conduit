conduit_add_plugin(conduit_runcommand SOURCES runcommandplugin.cpp)
target_link_libraries(conduit_runcommand
    conduitcore
    Qt::DBus
    KF6::I18n)

install(FILES "conduit_runcommand_config.qml" DESTINATION ${KDE_INSTALL_DATADIR}/conduit)
