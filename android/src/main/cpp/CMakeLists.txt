# SPDX-FileCopyrightText: 2026 leocura <leonardodearaujoaugusto@gmail.com>
#
# SPDX-License-Identifier: GPL-2.0-only OR GPL-3.0-only OR LicenseRef-KDE-Accepted-GPL

cmake_minimum_required(VERSION 3.22.1)

project(kdeconnect_audiostream C)

# libopus is vendored unmodified under opus/. Only the decoder is used, but the library is not
# separable, so the whole thing is built static and linked into one .so.
set(OPUS_BUILD_SHARED_LIBRARY OFF CACHE BOOL "" FORCE)
set(OPUS_BUILD_PROGRAMS OFF CACHE BOOL "" FORCE)
set(OPUS_BUILD_TESTING OFF CACHE BOOL "" FORCE)
set(OPUS_INSTALL_PKG_CONFIG_MODULE OFF CACHE BOOL "" FORCE)
set(OPUS_INSTALL_CMAKE_CONFIG_MODULE OFF CACHE BOOL "" FORCE)

# The deep-PLC and DRED models are tens of megabytes of weights and are not what our packet loss
# concealment uses; classic PLC and inband FEC are core Opus and need neither.
set(OPUS_DRED OFF CACHE BOOL "" FORCE)
set(OPUS_OSCE OFF CACHE BOOL "" FORCE)

add_subdirectory(opus)

add_library(kdeconnect_audiostream SHARED opus_jni.c)
target_link_libraries(kdeconnect_audiostream opus log)
