conduit_add_plugin(conduit_telephony SOURCES telephonyplugin.cpp)
target_link_libraries(conduit_telephony
    conduitcore
    KF6::I18n
    KF6::Notifications
    Qt::DBus
)
