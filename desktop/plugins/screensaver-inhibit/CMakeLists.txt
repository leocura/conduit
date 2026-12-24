if(APPLE)
    set(conduit_screensaver_inhibit_SRCS
        screensaverinhibitplugin-macos.cpp
    )
elseif(WIN32)
    set(conduit_screensaver_inhibit_SRCS
        screensaverinhibitplugin-win.cpp
    )
else()
    set(conduit_screensaver_inhibit_SRCS
        screensaverinhibitplugin.cpp
    )
endif()


conduit_add_plugin(conduit_screensaver_inhibit SOURCES ${conduit_screensaver_inhibit_SRCS})
target_link_libraries(conduit_screensaver_inhibit conduitcore conduitdbusinterfaces)
if(NOT APPLE AND NOT WIN32)
    target_link_libraries(conduit_screensaver_inhibit
        Qt::DBus
        KF6::I18n
    )
endif()

