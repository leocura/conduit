if(NOT WIN32)
target_sources(conduit_sendnotifications PRIVATE
    notification.cpp
)
endif()
