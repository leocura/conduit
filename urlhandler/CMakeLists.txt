add_definitions(-DTRANSLATION_DOMAIN="kdeconnect-urlhandler")

ki18n_wrap_ui(telhandler_SRCS dialog.ui)

qt_add_resources(kdeconnect_custom_icons_SRCS ${CMAKE_SOURCE_DIR}/icons/custom_icons.qrc)

add_executable(conduit-handler conduit-handler.cpp ${telhandler_SRCS} ${kdeconnect_custom_icons_SRCS})

target_link_libraries(conduit-handler
    kdeconnectdbusinterfaces
    kdeconnectmodels
    kdeconnectcore
    kdeconnectversion
    Qt::Widgets
    Qt::QuickControls2
    KF6::CoreAddons
    KF6::ColorScheme
    KF6::DBusAddons
    KF6::I18n
    KF6::KIOCore
    KF6::KIOFileWidgets
    KF6::KIOWidgets
    KF6::Crash
)

set_target_properties(conduit-handler PROPERTIES MACOSX_BUNDLE FALSE)
install(TARGETS conduit-handler ${KDECONNECT_INSTALL_TARGETS_DEFAULT_ARGS})
install(PROGRAMS io.github.leocura.conduit.handler.desktop DESTINATION ${KDE_INSTALL_APPDIR} )
