qt_add_resources(kdeconnect_custom_icons_SRCS ${CMAKE_SOURCE_DIR}/icons/custom_icons.qrc)

ecm_setup_version(${PROJECT_VERSION}
    VARIABLE_PREFIX KDECONNECT
    VERSION_HEADER ${CMAKE_CURRENT_BINARY_DIR}/kdeconnect-version.h
)

if (WIN32)
    include(ECMAddAppIcon)
    ecm_add_app_icon(kdeconnect_SRCS ICONS
        ${CMAKE_SOURCE_DIR}/icons/app/sc-apps-conduit.svg
        ${CMAKE_SOURCE_DIR}/icons/windows/32-apps-conduit.png
        ${CMAKE_SOURCE_DIR}/icons/windows/48-apps-conduit.png
        ${CMAKE_SOURCE_DIR}/icons/windows/64-apps-conduit.png
        ${CMAKE_SOURCE_DIR}/icons/windows/128-apps-conduit.png
        ${CMAKE_SOURCE_DIR}/icons/windows/256-apps-conduit.png
        ${CMAKE_SOURCE_DIR}/icons/windows/512-apps-conduit.png
    )
endif()

add_executable(conduit-app
    main.cpp
    ${kdeconnect_SRCS}
    ${kdeconnect_custom_icons_SRCS}
)

if (APPLE)
    target_sources(conduit-app PRIVATE macosforegroundapp.mm)
endif()

ecm_add_qml_module(conduit-app URI io.github.leocura.conduit.app)

ecm_target_qml_sources(conduit-app SOURCES
    qml/audiostream.qml
    qml/Main.qml
    qml/mpris.qml
    qml/mousepad.qml
    qml/presentationRemote.qml
    qml/PluginItem.qml
    qml/BatteryInfo.qml
    qml/ConnectivityInfo.qml
    qml/DevicePage.qml
    qml/runcommand.qml
    qml/volume.qml
    qml/MprisSlider.qml
    qml/PluginSettings.qml
    qml/Settings.qml
    qml/WelcomePage.qml
    qml/NotificationPanel.qml
)

target_link_libraries(conduit-app PRIVATE
    Qt::Quick
    Qt::QuickControls2
    Qt::Widgets
    KF6::CoreAddons
    KF6::I18n
    KF6::I18nQml
    KF6::ColorScheme
    KF6::Crash
    KF6::ItemModels
    KF6::DBusAddons
    KF6::WindowSystem
)

if (APPLE)
    target_link_libraries(conduit-app PRIVATE "-framework AppKit")
endif()

set_target_properties(conduit-app PROPERTIES MACOSX_BUNDLE FALSE)
install(TARGETS conduit-app ${KDECONNECT_INSTALL_TARGETS_DEFAULT_ARGS_BUNDLE})
install(PROGRAMS io.github.leocura.conduit.app.desktop DESTINATION ${KDE_INSTALL_APPDIR})
