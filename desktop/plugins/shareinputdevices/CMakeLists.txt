conduit_add_plugin(conduit_shareinputdevices SOURCES shareinputdevicesplugin.cpp inputcapturesession.cpp)

pkg_check_modules(PKG_libei REQUIRED IMPORTED_TARGET libei-1.0)

target_link_libraries(conduit_shareinputdevices
    conduitcore
    conduitdbusinterfaces
    KF6::I18n
    Qt::GuiPrivate
    PkgConfig::PKG_libei
)

install(FILES "conduit_shareinputdevices_config.qml" DESTINATION ${KDE_INSTALL_DATADIR}/conduit)
