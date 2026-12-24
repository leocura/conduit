add_definitions(-DTRANSLATION_DOMAIN="conduit-fileitemaction")

add_library(conduitfileitemaction MODULE sendfileitemaction.cpp deviceactionjob.cpp)

ecm_qt_declare_logging_category(conduitfileitemaction
    HEADER conduit_fileitemaction_debug.h
    IDENTIFIER CONDUIT_FILEITEMACTION CATEGORY_NAME conduit.fileitemaction
    EXPORT conduit DESCRIPTION "conduit (fileitemaction)")
target_link_libraries(
    conduitfileitemaction
    KF6::KIOWidgets
    KF6::I18n
    conduitdbusinterfaces
    conduitmodels
    conduitcore
)
install(TARGETS conduitfileitemaction DESTINATION ${KDE_INSTALL_PLUGINDIR}/kf6/kfileitemaction)
