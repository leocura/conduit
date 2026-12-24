# Target conduit_findthisdevice_qmlhelper

ecm_add_qml_module(conduit_findthisdevice_qmlhelper
    URI "io.github.leocura.conduit.private.findthisdevice"
    GENERATE_PLUGIN_SOURCE
)

target_sources(conduit_findthisdevice_qmlhelper PRIVATE findthisdevicehelper.cpp)

target_link_libraries(conduit_findthisdevice_qmlhelper PRIVATE
    Qt::Qml
)

ecm_finalize_qml_module(conduit_findthisdevice_qmlhelper DESTINATION ${KDE_INSTALL_QMLDIR})

# Target conduit_findthisdevice

conduit_add_plugin(conduit_findthisdevice SOURCES findthisdeviceplugin.cpp findthisdevicehelper.cpp)

target_link_libraries(conduit_findthisdevice
    conduitcore
    Qt::Core
    Qt::Multimedia
    Qt::DBus
    Qt::Qml
)

if (NOT WIN32)
    target_link_libraries(conduit_findthisdevice
        KF6::PulseAudioQt
    )
endif()
