if(WIN32)
    set(conduit_systemvolume_SRCS
        systemvolumeplugin-win.cpp
    )
elseif(APPLE)
    set(conduit_systemvolume_SRCS
        systemvolumeplugin-macos.cpp
    )
else()
    set(conduit_systemvolume_SRCS
        systemvolumeplugin-pulse.cpp
    )
endif()

conduit_add_plugin(conduit_systemvolume SOURCES ${conduit_systemvolume_SRCS})

if(WIN32)
    target_link_libraries(conduit_systemvolume
        conduitcore
        Qt::Core
        ole32
    )
elseif(APPLE)
    target_link_libraries(conduit_systemvolume
        conduitcore
        Qt::Core
        "-framework CoreAudio"
        "-framework CoreFoundation"
    )
else()
    target_link_libraries(conduit_systemvolume
        conduitcore
        Qt::Core
        KF6::PulseAudioQt
    )
endif()
