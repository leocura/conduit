install (FILES "conduit.contract" DESTINATION ${KDE_INSTALL_DATADIR}/contractor/)
install (FILES "conduit-thunar.desktop" DESTINATION ${KDE_INSTALL_DATADIR}/Thunar/sendto/)
install (FILES "conduit-dde.desktop" DESTINATION ${KDE_INSTALL_DATADIR}/deepin/dde-file-manager/oem-menuextensions/)

install(FILES io.github.leocura.conduit.metainfo.xml DESTINATION ${KDE_INSTALL_METAINFODIR})

if(INSTALL_UFW_APPLICATION_RULE)
    install(FILES conduit.ufw DESTINATION "${KDE_INSTALL_FULL_SYSCONFDIR}/ufw/applications.d" RENAME conduit)
endif()
