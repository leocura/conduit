add_definitions(-DTRANSLATION_DOMAIN=\"conduit-cli\")

add_executable(conduit-cli conduit-cli.cpp)
ecm_mark_nongui_executable(conduit-cli)

target_link_libraries(conduit-cli
    conduitdbusinterfaces
    conduitmodels
    conduitcore
    conduitversion
    KF6::CoreAddons
    KF6::I18n
    KF6::Crash
)

install(TARGETS conduit-cli ${CONDUIT_INSTALL_TARGETS_DEFAULT_ARGS} RUNTIME DESTINATION ${KDECONNECT_RUNTIME_DESTINATION})

install(FILES conduit.zsh RENAME _conduit DESTINATION ${KDE_INSTALL_ZSHAUTOCOMPLETEDIR})
