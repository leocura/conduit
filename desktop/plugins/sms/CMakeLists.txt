conduit_add_plugin(conduit_sms SOURCES ${conduit_sms_SRCS})

target_sources(conduit_sms PRIVATE
    smsplugin.cpp
    conversationsdbusinterface.cpp
    requestconversationworker.cpp
)
ecm_qt_declare_logging_category(conduit_sms
    HEADER conduit_conversations_debug.h
    IDENTIFIER KDECONNECT_CONVERSATIONS CATEGORY_NAME conduit.conversations
    EXPORT conduit DESCRIPTION "conduit (conversations)")

target_link_libraries(conduit_sms
    conduitcore
    conduitmodels
    conduitdbusinterfaces
    Qt::DBus
    KF6::I18n
    KF6::Notifications
    KF6::ColorScheme
    Qt::Widgets
)
