add_definitions(-DTRANSLATION_DOMAIN="conduit-kio")

kcoreaddons_add_plugin(kio_conduit SOURCES kioconduit.cpp INSTALL_NAMESPACE "kf6/kio")

set_target_properties(kio_conduit PROPERTIES OUTPUT_NAME "conduit")
ecm_qt_declare_logging_category(kio_conduit
    HEADER conduitkio_debug.h
    IDENTIFIER CONDUIT_KIO CATEGORY_NAME conduit.kio
    EXPORT conduit DESCRIPTION "conduit (kio)")


target_link_libraries(kio_conduit
    conduitdbusinterfaces
    conduitmodels
    Qt::Core
    Qt::Network
    KF6::KIOCore
    KF6::I18n
)

install(FILES conduit-network.desktop  DESTINATION ${KDE_INSTALL_DATADIR}/remoteview)
install(FILES solid_conduit.desktop DESTINATION ${KDE_INSTALL_DATADIR}/solid/actions)
