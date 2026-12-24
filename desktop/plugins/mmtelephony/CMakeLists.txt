conduit_add_plugin(conduit_mmtelephony SOURCES mmtelephonyplugin.cpp)
target_link_libraries(conduit_mmtelephony
    conduitcore
    Qt::DBus
    KF6::ModemManagerQt
    KF6::I18n
)
