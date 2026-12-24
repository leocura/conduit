conduit_add_plugin(conduit_connectivity_report SOURCES connectivity_reportplugin.cpp)
target_link_libraries(conduit_connectivity_report
    conduitcore
    Qt::DBus
    KF6::Solid
    KF6::I18n
)
