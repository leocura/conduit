conduit_add_plugin(conduit_remotecontrol SOURCES remotecontrolplugin.cpp)
target_link_libraries(conduit_remotecontrol
    conduitcore
    Qt::DBus
    KF6::I18n
)
