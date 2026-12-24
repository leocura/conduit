conduit_add_plugin(conduit_remotesystemvolume SOURCES remotesystemvolumeplugin.cpp)
target_link_libraries(conduit_remotesystemvolume
    conduitcore
    Qt::DBus
    KF6::I18n
)
