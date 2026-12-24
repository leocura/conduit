# Find fusermount -- otherwise fallback to umount
find_program(HAVE_FUSERMOUNT fusermount)
configure_file(config-sftp.h.cmake ${CMAKE_CURRENT_BINARY_DIR}/config-sftp.h )

if(WIN32)
    set(conduit_sftp_SRCS
        sftpplugin-win.cpp
    )
else()
    set(conduit_sftp_SRCS
        mounter.cpp
        mountloop.cpp
        sftpplugin.cpp
    )
endif()

conduit_add_plugin(conduit_sftp SOURCES ${conduit_sftp_SRCS})
target_link_libraries(conduit_sftp
    conduitcore
    Qt::DBus
    KF6::I18n
    KF6::KIOFileWidgets
    KF6::KIOWidgets
    KF6::Notifications
    KF6::Solid
)
