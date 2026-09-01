kdeconnect_add_plugin(kdeconnect_audiostream SOURCES audiostreamplugin.cpp session.cpp)
target_link_libraries(kdeconnect_audiostream
    kdeconnectcore
    Qt::Core
    Qt::DBus
    Qt::Network
)
