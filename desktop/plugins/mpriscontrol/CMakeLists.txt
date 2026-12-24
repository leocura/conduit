if(WIN32)
    set(conduit_mpriscontrol_SRCS
        mpriscontrolplugin-win.cpp
    )
else()
   set(conduit_mpriscontrol_SRCS
       mpriscontrolplugin.cpp
   )
endif()

conduit_add_plugin(conduit_mpriscontrol SOURCES  ${conduit_mpriscontrol_SRCS})

if(WIN32)
   target_link_libraries(conduit_mpriscontrol conduitcore windowsapp KF6::I18n)
else()
   target_link_libraries(conduit_mpriscontrol Qt::DBus conduitcore conduitdbusinterfaces  conduitmodels)
endif()
