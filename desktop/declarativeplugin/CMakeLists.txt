ecm_add_qml_module(conduitdeclarativeplugin URI "io.github.leocura.conduit" VERSION 1.0)

target_sources(conduitdeclarativeplugin PRIVATE
    conduitdeclarativeplugin.cpp
    responsewaiter.cpp
    objectfactory.cpp
    pointerlocker.cpp
)

ecm_target_qml_sources(conduitdeclarativeplugin
    SOURCES
    qml/DBusProperty.qml
    qml/PluginChecker.qml
    qml/RemoteKeyboard.qml
    VERSION 1.0)

if(UNIX AND NOT APPLE)
    if (Qt6_VERSION VERSION_GREATER_EQUAL "6.8.0")
        set(private_code_option  "PRIVATE_CODE")
    endif()
    qt6_generate_wayland_protocol_client_sources(conduitdeclarativeplugin FILES
        ${WaylandProtocols_DATADIR}/unstable/pointer-constraints/pointer-constraints-unstable-v1.xml
        ${private_code_option}
    )
    qt6_generate_wayland_protocol_client_sources(conduitdeclarativeplugin FILES
        ${WaylandProtocols_DATADIR}/unstable/relative-pointer/relative-pointer-unstable-v1.xml
        ${private_code_option}
    )

    target_sources(conduitdeclarativeplugin PRIVATE ${wayland_SRCS})
    target_link_libraries(conduitdeclarativeplugin PRIVATE Wayland::Client Qt::WaylandClient Qt::GuiPrivate)
    target_sources(conduitdeclarativeplugin PUBLIC pointerlockerwayland.cpp)
endif()

target_link_libraries(conduitdeclarativeplugin PRIVATE Qt::Quick conduitdbusinterfaces conduitmodels conduitcore)

ecm_finalize_qml_module(conduitdeclarativeplugin DESTINATION ${KDE_INSTALL_QMLDIR})
