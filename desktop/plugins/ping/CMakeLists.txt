conduit_add_plugin(conduit_ping SOURCES pingplugin.cpp)
target_link_libraries(conduit_ping
    conduitcore
    Qt::DBus
    KF6::I18n
)
