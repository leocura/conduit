add_definitions(-DTRANSLATION_DOMAIN="conduit-kded")

add_executable(conduitd conduitd.cpp desktop_daemon.cpp ${CMAKE_SOURCE_DIR}/icons/custom_icons.qrc)
ecm_qt_declare_logging_category(conduitd
    HEADER conduitd_debug.h
    IDENTIFIER CONDUIT_DAEMON CATEGORY_NAME conduit.daemon
    EXPORT conduit DESCRIPTION "conduit (daemon)")
target_link_libraries(conduitd
    conduitcore
    conduitversion
    KF6::ColorScheme
    KF6::KIOWidgets
    KF6::DBusAddons
    KF6::Notifications
    KF6::I18n
    KF6::WindowSystem
    KF6::Crash
    Qt::QuickControls2
    Qt::Widgets)

ecm_mark_nongui_executable(conduitd)

configure_file(io.github.leocura.conduit.daemon.desktop.cmake ${CMAKE_CURRENT_BINARY_DIR}/io.github.leocura.conduit.daemon.desktop)

if (UNIX AND NOT APPLE)
    set(conduitd_prefix "${KDE_INSTALL_FULL_BINDIR}/")
endif()
configure_file(io.github.leocura.conduit.service.in ${CMAKE_CURRENT_BINARY_DIR}/io.github.leocura.conduit.service)

install(FILES ${CMAKE_CURRENT_BINARY_DIR}/io.github.leocura.conduit.daemon.desktop DESTINATION ${KDE_INSTALL_AUTOSTARTDIR})
install(FILES ${CMAKE_CURRENT_BINARY_DIR}/io.github.leocura.conduit.daemon.desktop DESTINATION ${KDE_INSTALL_APPDIR})
install(FILES ${CMAKE_CURRENT_BINARY_DIR}/io.github.leocura.conduit.service DESTINATION ${KDE_INSTALL_DBUSSERVICEDIR})
install(TARGETS conduitd ${CONDUIT_INSTALL_TARGETS_DEFAULT_ARGS})

