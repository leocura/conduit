conduit_add_plugin(conduit_mprisremote)

target_sources(conduit_mprisremote PRIVATE
    mprisremoteplugin.cpp
    albumart_cache.cpp
    mprisremoteplayer.cpp
    mprisremoteplayermediaplayer2.cpp
    mprisremoteplayermediaplayer2player.cpp
)
target_link_libraries(conduit_mprisremote
    conduitcore
    Qt::DBus
    Qt::Core # for hash
)
