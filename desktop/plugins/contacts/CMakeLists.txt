conduit_add_plugin(conduit_contacts SOURCES contactsplugin.cpp)
target_link_libraries(conduit_contacts
    conduitcore
    Qt::DBus
)
