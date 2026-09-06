add_definitions(-DTRANSLATION_DOMAIN=\"conduit-cli\")

add_executable(conduit-cli conduit-cli.cpp)
ecm_mark_nongui_executable(conduit-cli)

target_link_libraries(conduit-cli
    kdeconnectdbusinterfaces
    kdeconnectmodels
    kdeconnectcore
    kdeconnectversion
    KF6::CoreAddons
    KF6::I18n
    KF6::Crash
)

install(TARGETS conduit-cli ${KDECONNECT_INSTALL_TARGETS_DEFAULT_ARGS} RUNTIME DESTINATION ${KDECONNECT_RUNTIME_DESTINATION})

install(FILES kdeconnect.zsh RENAME _kdeconnect DESTINATION ${KDE_INSTALL_ZSHAUTOCOMPLETEDIR})
