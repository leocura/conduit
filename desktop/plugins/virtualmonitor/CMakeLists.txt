conduit_add_plugin(conduit_virtualmonitor SOURCES virtualmonitorplugin.cpp)
target_link_libraries(conduit_virtualmonitor
    conduitcore
    Qt::Core
    Qt::Multimedia
    Qt::DBus
    KF6::I18n
)
