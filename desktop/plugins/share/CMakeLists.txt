conduit_add_plugin(conduit_share SOURCES shareplugin.cpp)
target_link_libraries(conduit_share
    conduitcore
    Qt::DBus
    KF6::Notifications
    KF6::I18n
    KF6::GuiAddons
    KF6::KIOWidgets
    KF6::Service
)

install(FILES "conduit_share_config.qml" DESTINATION ${KDE_INSTALL_DATADIR}/conduit)
