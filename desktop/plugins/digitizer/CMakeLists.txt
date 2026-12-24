# SPDX-FileCopyrightText: 2025 Martin Sh <hemisputnik@proton.me>
# SPDX-License-Identifier: BSD-2-Clause

if(UNIX AND NOT APPLE)
    pkg_check_modules(Evdev IMPORTED_TARGET libevdev)

    if (Evdev_FOUND)
        set(HAS_DEPS 1)
    endif()
endif()

if(HAS_DEPS)
    conduit_add_plugin(conduit_digitizer SOURCES digitizerplugin.cpp abstractdigitizerimpl.cpp)

    target_link_libraries(conduit_digitizer
        conduitcore
        KF6::I18n
        KF6::WidgetsAddons
    )

    if(UNIX AND NOT APPLE)
        target_link_libraries(conduit_digitizer PkgConfig::Evdev)

        target_sources(conduit_digitizer PUBLIC linuxdigitizerimpl.cpp)
    endif()

    install(FILES 40-conduit-uinput.rules DESTINATION ${KDE_INSTALL_LIBDIR}/udev/rules.d)

    message(STATUS "digitizer: Dependencies met, compiling.")
else()
    message(WARNING "digitizer: Dependencies missing, not compiling.")
endif()
