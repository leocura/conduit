conduit_add_plugin(conduit_remotecommands SOURCES remotecommandsplugin.cpp)
target_link_libraries(conduit_remotecommands
    conduitcore
    Qt::DBus
)
