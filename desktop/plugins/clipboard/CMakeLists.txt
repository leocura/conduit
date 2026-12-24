conduit_add_plugin(conduit_clipboard SOURCES clipboardplugin.cpp clipboardlistener.cpp)

target_link_libraries(conduit_clipboard conduitcore
    Qt::DBus
    KF6::GuiAddons
    ${conduit_clipboard_WL_LINK_LIBS}
)

install(FILES "conduit_clipboard_config.qml" DESTINATION ${KDE_INSTALL_DATADIR}/conduit)
