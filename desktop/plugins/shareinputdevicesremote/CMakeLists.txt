conduit_add_plugin(conduit_shareinputdevicesremote SOURCES shareinputdevicesremoteplugin.cpp)

target_link_libraries(conduit_shareinputdevicesremote
    conduitcore
    Qt::Gui
    KF6::I18n
)
