add_definitions(-DTRANSLATION_DOMAIN=\"conduit-interfaces\")

set(models_SRC
    devicesmodel.cpp
    notificationsmodel.cpp
    devicessortproxymodel.cpp
    conversationmessage.cpp
    remotecommandsmodel.cpp
    remotesinksmodel.cpp
    devicespluginfilterproxymodel.cpp
    pluginmodel.cpp
    commandsmodel.cpp
)

add_library(conduitmodels STATIC)
set_property(TARGET conduitmodels PROPERTY POSITION_INDEPENDENT_CODE ON)

qt_extract_metatypes(conduitmodels)

target_sources(conduitmodels PRIVATE ${models_SRC})

ecm_qt_declare_logging_category(conduitmodels
    HEADER models_debug.h
    IDENTIFIER CONDUIT_MODELS CATEGORY_NAME conduit.models
    EXPORT conduit DESCRIPTION "conduit (models)")


set_target_properties(conduitmodels PROPERTIES
    VERSION ${CONDUIT_VERSION}
    SOVERSION ${CONDUIT_VERSION_MAJOR}
)

generate_export_header(conduitmodels EXPORT_FILE_NAME ${CMAKE_CURRENT_BINARY_DIR}/conduitmodels_export.h BASE_NAME conduitmodels)

target_link_libraries(conduitmodels
LINK_PUBLIC
    Qt::Gui
    Qt::DBus
    KF6::ConfigCore
LINK_PRIVATE
    KF6::I18n
    conduitcore
    conduitdbusinterfaces
    KF6::CoreAddons
)
