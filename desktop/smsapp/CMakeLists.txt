add_library(conduitsmshelper STATIC
    smshelper.cpp
    gsmasciimap.cpp
)

ecm_qt_declare_logging_category(conduitsmshelper
    HEADER smshelper_debug.h
    IDENTIFIER CONDUIT_SMS_SMSHELPER CATEGORY_NAME conduit.sms.smshelper
    EXPORT conduit DESCRIPTION "conduit (smshelper)")
ecm_qt_declare_logging_category(conduitsmshelper
    HEADER sms_conversation_debug.h
    IDENTIFIER CONDUIT_SMS_CONVERSATION_MODEL CATEGORY_NAME conduit.sms.conversation
    EXPORT conduit DESCRIPTION "conduit (sms conversation model)")
ecm_qt_declare_logging_category(conduitsmshelper
    HEADER sms_conversations_list_debug.h
    IDENTIFIER CONDUIT_SMS_CONVERSATIONS_LIST_MODEL CATEGORY_NAME conduit.sms.conversations_list
    EXPORT conduit DESCRIPTION "conduit (sms conversations list)")


target_include_directories(conduitsmshelper PUBLIC ${CMAKE_SOURCE_DIR})

target_link_libraries(conduitsmshelper
    PUBLIC
    Qt::Core
    Qt::DBus
    KF6::People
    Qt::Qml
    conduitdbusinterfaces
    conduitmodels
)

qt_add_resources(conduit_custom_icons_SRCS ${CMAKE_SOURCE_DIR}/icons/custom_icons.qrc)

add_executable(conduit-sms
    main.cpp
    conversationlistmodel.cpp
    conversationmodel.cpp
    conversationssortfilterproxymodel.cpp
    thumbnailsprovider.cpp
    attachmentinfo.cpp
    attachmentshelper.cpp
    ${conduit_custom_icons_SRCS}
)

ecm_add_qml_module(conduit-sms URI io.github.leocura.conduit.sms)

ecm_target_qml_sources(conduit-sms SOURCES
    qml/Main.qml
    qml/ConversationList.qml
    qml/ConversationDisplay.qml
    qml/ChatMessage.qml
    qml/MessageAttachments.qml
    qml/AttachmentViewer.qml
    qml/SendingArea.qml
)

target_link_libraries(conduit-sms PRIVATE
    conduitsmshelper
    conduitdbusinterfaces
    conduitmodels
    conduitversion
    Qt::Quick
    Qt::QuickControls2
    Qt::Widgets
    KF6::CoreAddons
    KF6::DBusAddons
    KF6::I18n
    KF6::I18nQml
    KF6::People
    KF6::ColorScheme
    KF6::Crash
    KF6::WindowSystem
)

set_target_properties(conduit-sms PROPERTIES MACOSX_BUNDLE FALSE)
install(TARGETS conduit-sms ${CONDUIT_INSTALL_TARGETS_DEFAULT_ARGS})
install(PROGRAMS io.github.leocura.conduit.sms.desktop DESTINATION ${KDE_INSTALL_APPDIR})
