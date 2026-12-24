conduit_add_plugin(conduit_findmyphone SOURCES findmyphoneplugin.cpp)
target_link_libraries(conduit_findmyphone conduitcore Qt::Core Qt::DBus)

