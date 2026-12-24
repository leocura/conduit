conduit_add_plugin(conduit_battery SOURCES batteryplugin.cpp)
target_link_libraries(conduit_battery
    conduitcore
    Qt::DBus
    KF6::Solid
    KF6::I18n
)
