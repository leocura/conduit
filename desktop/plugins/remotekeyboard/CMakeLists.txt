conduit_add_plugin(conduit_remotekeyboard SOURCES remotekeyboardplugin.cpp)
target_link_libraries(conduit_remotekeyboard
    conduitcore
    Qt::DBus
)
