find_package(Qt6 ${QT_MIN_VERSION} REQUIRED COMPONENTS Test)

set(kdeconnect_libraries
    kdeconnectcore
    kdeconnectdbusinterfaces
    kdeconnectmodels
    kdeconnectsmshelper
    kdeconnectversion
    KF6::GuiAddons
    KF6::I18n
    KF6::KIOWidgets
    KF6::Notifications
    Qt::DBus
    Qt::Network
    KF6::People
    Qt::Qml
    Qt::Test
)

ecm_add_test(notificationstest.cpp LINK_LIBRARIES ${kdeconnect_libraries})
ecm_add_test(pluginloadtest.cpp LINK_LIBRARIES ${kdeconnect_libraries})
ecm_add_test(sendfiletest.cpp LINK_LIBRARIES ${kdeconnect_libraries})
target_sources(sendfiletest PRIVATE testdevice.cpp)
ecm_add_test(uploadjobtest.cpp LINK_LIBRARIES ${kdeconnect_libraries})
ecm_add_test(albumartrequeststest.cpp LINK_LIBRARIES ${kdeconnect_libraries})
ecm_add_test(sessionintenttest.cpp LINK_LIBRARIES ${kdeconnect_libraries})

# Compiles the mprisremote sources straight into the test: the plugin is a MODULE, so there is
# nothing to link against, and the cache is where the dedup has to be observed.
ecm_add_test(albumartcachetest.cpp LINK_LIBRARIES ${kdeconnect_libraries})
target_sources(albumartcachetest PRIVATE
    testdevice.cpp
    ${CMAKE_SOURCE_DIR}/plugins/mprisremote/albumart_cache.cpp
    ${CMAKE_SOURCE_DIR}/plugins/mprisremote/mprisremoteplugin.cpp
    ${CMAKE_SOURCE_DIR}/plugins/mprisremote/mprisremoteplayer.cpp
    ${CMAKE_SOURCE_DIR}/plugins/mprisremote/mprisremoteplayermediaplayer2.cpp
    ${CMAKE_SOURCE_DIR}/plugins/mprisremote/mprisremoteplayermediaplayer2player.cpp
)
target_include_directories(albumartcachetest PRIVATE ${CMAKE_SOURCE_DIR}/plugins/mprisremote)
ecm_qt_declare_logging_category(albumartcachetest
    HEADER plugin_mprisremote_debug.h
    IDENTIFIER KDECONNECT_PLUGIN_MPRISREMOTE
    CATEGORY_NAME conduit.plugin.mprisremote
    DEFAULT_SEVERITY Warning)
ecm_add_test(smshelpertest.cpp LINK_LIBRARIES ${kdeconnect_libraries})
if(TARGET kdeconnect_audiostream_codec)
    ecm_add_test(audiostreamcodectest.cpp LINK_LIBRARIES Qt::Test kdeconnect_audiostream_codec)
endif()
if (WIN32 OR APPLE)
    ecm_add_test(mdnstest.cpp LINK_LIBRARIES ${kdeconnect_libraries})
endif()
