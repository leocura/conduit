
set(backends_conduit_SRCS
    ${backends_conduit_SRCS}
    backends/lan/server.cpp
    backends/lan/lanlinkprovider.cpp
    backends/lan/landevicelink.cpp
    backends/lan/compositeuploadjob.cpp
    backends/lan/uploadjob.cpp
    backends/lan/mdnshdiscovery.cpp
    backends/lan/mdnsh_wrapper.cpp
)

if(NOT APPLE AND NOT WIN32)
    set(backends_conduit_SRCS
        ${backends_conduit_SRCS}
        backends/lan/avahidiscovery.cpp
    )
endif()

set(backends_conduit_SRCS
    ${backends_conduit_SRCS}
    PARENT_SCOPE
)
