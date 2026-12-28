# SPDX-FileCopyrightText: 2026 Stagelab Coop SCCL
# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileContributor: Ion Reguera <ion@stagelab.coop>

cmake_minimum_required(VERSION 3.10)
project(cuems-videocomposer VERSION 0.1.1 LANGUAGES C CXX)

# Set C++ standard
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Build type
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()

# Compiler flags
set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -Wall -g -O3 -pthread")
set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -Wall -g -O3 -pthread")

# Get git version
find_package(Git QUIET)
if(GIT_FOUND)
    execute_process(
        COMMAND ${GIT_EXECUTABLE} describe --always --tags HEAD
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
        OUTPUT_VARIABLE GIT_VERSION
        OUTPUT_STRIP_TRAILING_WHITESPACE
        ERROR_QUIET
    )
else()
    set(GIT_VERSION "unknown")
endif()

add_definitions(-DSUBVERSION="${GIT_VERSION}")

# Platform detection
if(APPLE)
    set(PLATFORM_OSX 1)
    add_definitions(-DPLATFORM_OSX)
    set(PLATFORM_NAME "OSX")
elseif(WIN32)
    set(PLATFORM_WINDOWS 1)
    add_definitions(-DPLATFORM_WINDOWS)
    set(PLATFORM_NAME "Windows")
elseif(UNIX)
    set(PLATFORM_LINUX 1)
    add_definitions(-DPLATFORM_LINUX)
    set(PLATFORM_NAME "Linux")
endif()

# Required dependencies
find_package(PkgConfig REQUIRED)
include(CheckIncludeFiles)

# Ensure pkg-config searches architecture-specific directories (Debian/Ubuntu multiarch)
if(NOT DEFINED ENV{PKG_CONFIG_PATH})
    set(ENV{PKG_CONFIG_PATH} "/usr/lib/x86_64-linux-gnu/pkgconfig:/usr/lib/pkgconfig:/usr/share/pkgconfig")
else()
    set(ENV{PKG_CONFIG_PATH} "/usr/lib/x86_64-linux-gnu/pkgconfig:/usr/lib/pkgconfig:/usr/share/pkgconfig:$ENV{PKG_CONFIG_PATH}")
endif()

# FFmpeg (required)
pkg_check_modules(FFMPEG REQUIRED 
    libavformat 
    libavcodec 
    libavutil 
    libswscale
)
add_definitions(${FFMPEG_CFLAGS})

# Optional dependencies with feature flags
option(ENABLE_XV "Enable Xvideo extension" ON)
option(ENABLE_OPENGL "Enable OpenGL display" ON)
option(ENABLE_IMLIB2 "Enable imlib2 display" ON)
option(ENABLE_SDL "Enable SDL display" OFF)
option(ENABLE_FREETYPE "Enable freetype OSD support" ON)
option(ENABLE_MQ "Enable POSIX message queue remote control" ON)
option(ENABLE_IPC "Enable IPC message queue remote control" ON)
option(ENABLE_OSC "Enable OSC remote control" ON)
option(ENABLE_LTC "Enable LTC sync support" ON)
option(ENABLE_MIDI "Enable MIDI support" ON)
option(ENABLE_PORTMIDI "Enable portmidi support" ON)
option(ENABLE_ALSAMIDI "Enable ALSA MIDI support" ON)
option(ENABLE_MIDI_TEST "Enable MIDI testing with libmtcmaster" OFF)
option(ENABLE_XINERAMA "Enable Xinerama support" OFF)
option(ENABLE_CUEMS "Enable CUEMS mode" OFF)
option(ENABLE_WARP "Enable projection warping" OFF)
option(ENABLE_TIMESCALE "Enable time scaling" OFF)
option(ENABLE_FRAMECROP "Enable frame cropping" OFF)
option(ENABLE_EMBED_FONT "Embed font in binary" OFF)

# X11 (required on Linux/Unix)
if(PLATFORM_LINUX)
    find_package(X11 REQUIRED)
    if(X11_FOUND)
        include_directories(${X11_INCLUDE_DIR})
        add_definitions(-DHAVE_X11)
    endif()
    
    pkg_check_modules(XPM REQUIRED xpm)
    add_definitions(${XPM_CFLAGS})
    set(XPM_LIBS ${XPM_LIBRARIES})
endif()

# OpenGL
if(ENABLE_OPENGL)
    # Prefer GLVND (OpenGL Vendor-Neutral Dispatch) over legacy GL library
    # GLVND allows multiple OpenGL implementations to coexist
    set(OpenGL_GL_PREFERENCE GLVND)
    find_package(OpenGL)
    if(OpenGL_FOUND)
        add_definitions(-DHAVE_GL)
        if(PLATFORM_OSX)
            set(GL_LIBS "-framework Cocoa -framework OpenGL")
        elseif(PLATFORM_WINDOWS)
            set(GL_LIBS "-lopengl32 -lgdi32")
        else()
            # GLU is deprecated and not used - only need OpenGL
            set(GL_LIBS "-lGL")
        endif()
        
        # GLEW for modern OpenGL extension loading (shaders, VBO/VAO)
        # Try pkg-config first, fallback to manual library search
        pkg_check_modules(GLEW glew)
        if(GLEW_FOUND)
            add_definitions(-DHAVE_GLEW)
            list(APPEND GL_LIBS ${GLEW_LIBRARIES})
            include_directories(${GLEW_INCLUDE_DIRS})
            message(STATUS "Found GLEW via pkg-config")
        else()
            # Fallback: try to find GLEW library directly
            find_library(GLEW_LIBRARY NAMES GLEW glew32 glew glew32s PATH_SUFFIXES lib64 lib)
            find_path(GLEW_INCLUDE_DIR GL/glew.h PATH_SUFFIXES include)
            
            if(GLEW_LIBRARY)
                add_definitions(-DHAVE_GLEW)
                list(APPEND GL_LIBS ${GLEW_LIBRARY})
                if(GLEW_INCLUDE_DIR)
                    include_directories(${GLEW_INCLUDE_DIR})
                endif()
                message(STATUS "Found GLEW library: ${GLEW_LIBRARY}")
            else()
                message(WARNING "GLEW not found - shader support will be limited. Install libglew-dev for full functionality.")
            endif()
        endif()
        
        # EGL for VAAPI zero-copy interop (Linux only)
        if(PLATFORM_LINUX)
            pkg_check_modules(EGL egl)
            pkg_check_modules(VAAPI libva libva-drm libva-x11)
            pkg_check_modules(DRM libdrm)
            pkg_check_modules(LIBSEAT libseat)

            # Always add DRM include dirs so transitive headers (e.g. from FFmpeg's
            # hwcontext_drm.h / xf86drm.h) can find <drm.h> regardless of whether
            # the full VAAPI interop stack is present.
            if(DRM_FOUND)
                include_directories(${DRM_INCLUDE_DIRS})
            endif()

            if(EGL_FOUND AND VAAPI_FOUND AND DRM_FOUND)
                add_definitions(-DHAVE_EGL)
                add_definitions(-DHAVE_VAAPI_INTEROP)
                include_directories(${EGL_INCLUDE_DIRS} ${VAAPI_INCLUDE_DIRS})
                list(APPEND GL_LIBS ${EGL_LIBRARIES} ${VAAPI_LIBRARIES} ${DRM_LIBRARIES})
                message(STATUS "VAAPI zero-copy interop enabled (EGL + VAAPI + DRM)")
                
                # libseat for DRM master access (optional but recommended)
                if(LIBSEAT_FOUND)
                    add_definitions(-DHAVE_LIBSEAT)
                    include_directories(${LIBSEAT_INCLUDE_DIRS})
                    list(APPEND GL_LIBS ${LIBSEAT_LIBRARIES})
                    message(STATUS "libseat enabled - DRM master access for regular users")
                else()
                    message(STATUS "libseat not found - DRM will require root or logind session")
                    message(STATUS "  Install libseat-dev for user-space DRM master access")
                endif()
            else()
                if(NOT EGL_FOUND)
                    message(STATUS "EGL not found - install libegl-dev for VAAPI zero-copy")
                endif()
                if(NOT VAAPI_FOUND)
                    message(STATUS "VAAPI not found - install libva-dev libva-drm-dev for VAAPI zero-copy")
                endif()
                if(NOT DRM_FOUND)
                    message(STATUS "DRM not found - install libdrm-dev for VAAPI zero-copy")
                endif()
                message(STATUS "VAAPI zero-copy interop disabled (missing dependencies)")
            endif()
            
            # Wayland support (optional, for Wayland display backend)
            pkg_check_modules(WAYLAND wayland-client)
            pkg_check_modules(WAYLAND_EGL wayland-egl)
            pkg_check_modules(WAYLAND_PROTOCOLS wayland-protocols)
            
            if(WAYLAND_FOUND AND WAYLAND_EGL_FOUND)
                set(HAVE_WAYLAND TRUE)
                add_definitions(-DHAVE_WAYLAND)
                include_directories(${WAYLAND_INCLUDE_DIRS} ${WAYLAND_EGL_INCLUDE_DIRS})
                list(APPEND GL_LIBS ${WAYLAND_LIBRARIES} ${WAYLAND_EGL_LIBRARIES})
                message(STATUS "Wayland display backend enabled")
                
                # Generate Wayland protocol headers (if wayland-protocols found)
                if(WAYLAND_PROTOCOLS_FOUND)
                    find_program(WAYLAND_SCANNER wayland-scanner)
                    if(WAYLAND_SCANNER)
                        # Get wayland-protocols directory
                        execute_process(
                            COMMAND ${PKG_CONFIG_EXECUTABLE} --variable=pkgdatadir wayland-protocols
                            OUTPUT_VARIABLE WAYLAND_PROTOCOLS_DIR
                            OUTPUT_STRIP_TRAILING_WHITESPACE
                        )
                        
                        if(WAYLAND_PROTOCOLS_DIR)
                            set(WAYLAND_PROTOCOLS_GEN_DIR "${CMAKE_CURRENT_BINARY_DIR}/wayland-protocols")
                            file(MAKE_DIRECTORY ${WAYLAND_PROTOCOLS_GEN_DIR})
                            
                            # xdg-shell protocol
                            set(XDG_SHELL_XML "${WAYLAND_PROTOCOLS_DIR}/stable/xdg-shell/xdg-shell.xml")
                            set(XDG_SHELL_CLIENT_HEADER "${WAYLAND_PROTOCOLS_GEN_DIR}/xdg-shell-client-protocol.h")
                            set(XDG_SHELL_CODE "${WAYLAND_PROTOCOLS_GEN_DIR}/xdg-shell-protocol.c")
                            
                            add_custom_command(
                                OUTPUT ${XDG_SHELL_CLIENT_HEADER}
                                COMMAND ${WAYLAND_SCANNER} client-header ${XDG_SHELL_XML} ${XDG_SHELL_CLIENT_HEADER}
                                DEPENDS ${XDG_SHELL_XML}
                            )
                            
                            add_custom_command(
                                OUTPUT ${XDG_SHELL_CODE}
                                COMMAND ${WAYLAND_SCANNER} private-code ${XDG_SHELL_XML} ${XDG_SHELL_CODE}
                                DEPENDS ${XDG_SHELL_XML}
                            )
                            
                            # linux-dmabuf protocol
                            set(DMABUF_XML "${WAYLAND_PROTOCOLS_DIR}/unstable/linux-dmabuf/linux-dmabuf-unstable-v1.xml")
                            set(DMABUF_CLIENT_HEADER "${WAYLAND_PROTOCOLS_GEN_DIR}/linux-dmabuf-unstable-v1-client-protocol.h")
                            set(DMABUF_CODE "${WAYLAND_PROTOCOLS_GEN_DIR}/linux-dmabuf-unstable-v1-protocol.c")
                            
                            add_custom_command(
                                OUTPUT ${DMABUF_CLIENT_HEADER}
                                COMMAND ${WAYLAND_SCANNER} client-header ${DMABUF_XML} ${DMABUF_CLIENT_HEADER}
                                DEPENDS ${DMABUF_XML}
                            )
                            
                            add_custom_command(
                                OUTPUT ${DMABUF_CODE}
                                COMMAND ${WAYLAND_SCANNER} private-code ${DMABUF_XML} ${DMABUF_CODE}
                                DEPENDS ${DMABUF_XML}
                            )
                            
                            set(WAYLAND_PROTOCOL_SOURCES
                                ${XDG_SHELL_CLIENT_HEADER}
                                ${XDG_SHELL_CODE}
                                ${DMABUF_CLIENT_HEADER}
                                ${DMABUF_CODE}
                            )
                            
                            # Mark headers as generated
                            set_source_files_properties(
                                ${XDG_SHELL_CLIENT_HEADER}
                                ${DMABUF_CLIENT_HEADER}
                                PROPERTIES GENERATED TRUE
                            )
                            
                            include_directories(${WAYLAND_PROTOCOLS_GEN_DIR})
                            message(STATUS "Wayland protocols will be generated from ${WAYLAND_PROTOCOLS_DIR}")
                        else()
                            message(WARNING "Could not determine wayland-protocols directory")
                        endif()
                    else()
                        message(WARNING "wayland-scanner not found - protocol headers will not be generated")
                    endif()
                else()
                    message(STATUS "wayland-protocols not found - some Wayland features may be limited")
                endif()
            else()
                if(NOT WAYLAND_FOUND)
                    message(STATUS "Wayland not found - install libwayland-dev for Wayland backend")
                endif()
                if(NOT WAYLAND_EGL_FOUND)
                    message(STATUS "Wayland EGL not found - install libwayland-egl-dev for Wayland backend")
                endif()
                message(STATUS "Wayland display backend disabled (missing dependencies)")
            endif()
        endif()
    endif()
endif()

# Xinerama
if(ENABLE_XINERAMA OR ENABLE_CUEMS)
    if(PLATFORM_LINUX)
        pkg_check_modules(DPY_XINERAMA xinerama)
        if(DPY_XINERAMA_FOUND)
            add_definitions(-DHAVE_LIBXINERAMA)
        else()
            # Fallback: try to find Xinerama library directly
            find_library(XINERAMA_LIB Xinerama)
            if(XINERAMA_LIB)
                set(DPY_XINERAMA_FOUND TRUE)
                set(DPY_XINERAMA_LIBS ${XINERAMA_LIB})
                add_definitions(-DHAVE_LIBXINERAMA)
                message(STATUS "Found Xinerama: ${XINERAMA_LIB}")
            endif()
        endif()
    endif()
endif()

# Xv
if(ENABLE_XV AND PLATFORM_LINUX)
    find_library(XV_LIB Xv)
    if(XV_LIB)
        add_definitions(-DHAVE_LIBXV)
        set(XV_LIBS ${XV_LIB})
    endif()
endif()

# SDL - Disabled (not used)
set(SDL_LIBS "")

# imlib2
if(ENABLE_IMLIB2 AND PLATFORM_LINUX)
    pkg_check_modules(IMLIB2 imlib2)
    if(IMLIB2_FOUND)
        add_definitions(-DHAVE_IMLIB2)
        add_definitions(-DIMLIB2RGBA)
        set(IMLIB2_LIBS ${IMLIB2_LIBRARIES})
    else()
        set(IMLIB2_LIBS "")
    endif()
else()
    set(IMLIB2_LIBS "")
endif()

# Freetype
if(ENABLE_FREETYPE)
    pkg_check_modules(FREETYPE freetype2)
    if(FREETYPE_FOUND)
        add_definitions(-DHAVE_FT)
        add_definitions(${FREETYPE_CFLAGS})
        set(FREETYPE_LIBS ${FREETYPE_LIBRARIES})
    else()
        # Fallback: try to find freetype directly
        find_library(FREETYPE_LIB freetype)
        if(FREETYPE_LIB)
            set(FREETYPE_LIBS ${FREETYPE_LIB})
        endif()
    endif()
endif()


# Message Queue
if(ENABLE_MQ)
    find_library(RT_LIB rt)
    if(RT_LIB)
        add_definitions(-DHAVE_MQ)
        if(NOT DEFINED MQ_LIBS)
            set(MQ_LIBS "")
        endif()
        list(APPEND MQ_LIBS ${RT_LIB})
    endif()
endif()

# IPC Message Queue
if(ENABLE_IPC AND NOT ENABLE_MQ)
    check_include_files("sys/ipc.h;sys/msg.h" HAVE_IPCMSG)
    if(HAVE_IPCMSG)
        add_definitions(-DHAVE_IPCMSG)
    endif()
endif()

# OSC (liblo)
if(ENABLE_OSC)
    pkg_check_modules(LIBLO liblo)
    if(LIBLO_FOUND)
        add_definitions(-DHAVE_LIBLO)
        set(LIBLO_LIBS ${LIBLO_LIBRARIES})
    else()
        # Fallback: try to find liblo directly
        find_library(LIBLO_LIB lo)
        if(LIBLO_LIB)
            set(LIBLO_LIBS ${LIBLO_LIB})
        endif()
    endif()
endif()

# LTC
if(ENABLE_LTC)
    pkg_check_modules(LTC libltc)
    if(LTC_FOUND)
        add_definitions(-DHAVE_LTC)
    endif()
endif()

# MIDI
if(ENABLE_MIDI)
    add_definitions(-DHAVE_MIDI)
    
    
    # PortMidi
    if(ENABLE_PORTMIDI)
        find_library(PORTMIDI_LIB portmidi)
        if(PORTMIDI_LIB)
            add_definitions(-DHAVE_PORTMIDI)
        endif()
    endif()
    
    # ALSA MIDI (Sequencer only)
    if(ENABLE_ALSAMIDI AND PLATFORM_LINUX)
        pkg_check_modules(ALSA asound)
        if(ALSA_FOUND)
            add_definitions(-DALSA_SEQ_MIDI)
            # Note: ALSA Raw MIDI not being implemented
            set(ALSA_LIBS ${ALSA_LIBRARIES})
        else()
            # Fallback: try to find ALSA library directly
            find_library(ALSA_LIB asound PATHS /usr/lib /usr/local/lib)
            if(ALSA_LIB)
                set(ALSA_FOUND TRUE)
                set(ALSA_LIBS ${ALSA_LIB})
                add_definitions(-DALSA_SEQ_MIDI)
                message(STATUS "Found ALSA: ${ALSA_LIB}")
            endif()
        endif()
    endif()
    
    # RtMidi (required for mtcreceiver)
    if(PLATFORM_LINUX)
        # Try to find RtMidi
        find_path(RTMIDI_INCLUDE_DIR rtmidi/RtMidi.h
            PATHS
                /usr/include
                /usr/local/include
                /opt/local/include
        )
        find_library(RTMIDI_LIBRARY
            NAMES rtmidi librtmidi
            PATHS
                /usr/lib
                /usr/local/lib
                /opt/local/lib
        )
        if(RTMIDI_INCLUDE_DIR AND RTMIDI_LIBRARY)
            set(RTMIDI_FOUND TRUE)
            set(RTMIDI_INCLUDE_DIRS ${RTMIDI_INCLUDE_DIR})
            set(RTMIDI_LIBRARIES ${RTMIDI_LIBRARY})
            message(STATUS "Found RtMidi: ${RTMIDI_LIBRARY}")
        else()
            # Try pkg-config as fallback
            pkg_check_modules(RTMIDI rtmidi)
            if(RTMIDI_FOUND)
                set(RTMIDI_INCLUDE_DIRS ${RTMIDI_INCLUDE_DIRS})
                set(RTMIDI_LIBRARIES ${RTMIDI_LIBRARIES})
            endif()
        endif()
    endif()
    
    # libmtcmaster, for the MIDI test target only (cuems_videocomposer_midi_test, ENABLE_MIDI_TEST).
    # Its headers may come from a checkout NEXT TO this repository, so nothing found here may reach
    # another target: the include directory and HAVE_LIBMTCMASTER are set on that target below, never
    # with include_directories() / add_definitions(). (1amfwm7j9r7: the 0.1.2-14 package was compiled
    # with a sibling libmtcmaster checkout on the include path of the shipped binary.)
    if(ENABLE_MIDI_TEST AND ENABLE_ALSAMIDI AND PLATFORM_LINUX)
        # Try pkg-config first
        pkg_check_modules(MTCMASTER libmtcmaster)
        if(MTCMASTER_FOUND)
            set(MTCMASTER_LIBS ${MTCMASTER_LIBRARIES})
            set(MTCMASTER_TEST_INCLUDE_DIRS ${MTCMASTER_INCLUDE_DIRS})
        else()
            # Fallback: check if library exists directly
            # Try different library name variations
            find_library(MTCMASTER_LIB 
                NAMES mtcmaster libmtcmaster.so.0 libmtcmaster.so.0.1
                PATHS /usr/local/lib /usr/lib
            )
            if(MTCMASTER_LIB)
                # Find header directory (libmtcmaster repository location)
                # Check common locations: repository sibling, /usr/local/include, /usr/include
                find_path(MTCMASTER_INCLUDE_DIR interface.h 
                    PATHS 
                    ${CMAKE_SOURCE_DIR}/../libmtcmaster
                    ${CMAKE_SOURCE_DIR}/../../libmtcmaster
                    /usr/local/include
                    /usr/include
                )
                if(MTCMASTER_INCLUDE_DIR)
                    set(MTCMASTER_LIBS ${MTCMASTER_LIB})
                    set(MTCMASTER_TEST_INCLUDE_DIRS ${MTCMASTER_INCLUDE_DIR})
                    # Mark as found if both library and headers are available
                    set(MTCMASTER_FOUND TRUE)
                    message(STATUS "Found libmtcmaster: ${MTCMASTER_LIB}")
                    message(STATUS "  Headers: ${MTCMASTER_INCLUDE_DIR}")
                else()
                    message(WARNING "libmtcmaster library found but headers not found. Install headers or set MTCMASTER_INCLUDE_DIR")
                endif()
            endif()
        endif()
    endif()
endif()

# CUEMS mode
if(ENABLE_CUEMS)
    add_definitions(-DCUEMS)
    add_definitions(-DWARP)
    add_definitions(-DDISABLE_OSD)
    if(NOT ENABLE_XINERAMA)
        set(ENABLE_XINERAMA ON)
    endif()
endif()

# WARP
if(ENABLE_WARP)
    add_definitions(-DWARP)
endif()

# TIMESCALE
if(ENABLE_TIMESCALE)
    add_definitions(-DTIMEMAP)
endif()

# FRAMECROP
if(ENABLE_FRAMECROP)
    add_definitions(-DCROPIMG)
endif()

# Standard definitions
add_definitions(-DCFG_WARN_ONLY)
# add_definitions(-DDND)  # Drag and drop removed
add_definitions(-DWINMENU)
# add_definitions(-DXDLG)  # Menu removed
# add_definitions(-DXFIB)  # File browser removed (not used - files loaded via OSC)
add_definitions(-DCOLOREQ)

if(NOT ENABLE_CUEMS)
    add_definitions(-DDRAW_CROSS)
endif()

# Data directory
set(DATADIR "${CMAKE_INSTALL_PREFIX}/share")
add_definitions(-DSHAREDIR="${DATADIR}")

# Font file path
if(ENABLE_EMBED_FONT)
    add_definitions(-DWITH_EMBEDDED_FONT)
endif()

# Include directories.
# The source root and src/cuems_videocomposer are NOT on the include path, on purpose: a quoted
# include that does not resolve from its own directory is tried against every entry here, and
# `<source root>/../../x.h` is a file OUTSIDE the repository. With the root listed, the build took a
# sibling checkout's header without any error (1amfwm7j916); no include needs either entry
# (1amfwm7j9r7), so no target lists them. Do not add them back.
# This narrows the hazard, it does not close it: an include with enough `../` to climb above the
# source root through an entry that remains (four levels from src/cuems_videocomposer/cpp) would
# still leave the repository. Nothing checks that at build time.
include_directories(${CMAKE_SOURCE_DIR}/src/cuems_videocomposer/cpp)
include_directories(${CMAKE_SOURCE_DIR}/external/stb)
# cuems-mediadecoder includes (also propagated via PUBLIC interface)
include_directories(${CMAKE_SOURCE_DIR}/src/cuems-mediadecoder/include)

# Embed splash.png at build time (resources/splash.png -> generated/splash_png.h).
#
# CUEMS_PROBE_SPLASH (default OFF): when ON, embed resources/probe-1080p.png
# instead of the brand splash. Used for cold-boot mode-verification testing —
# the probe image (red border, four colored corners, "1920x1080" label) makes
# it visually unambiguous from a panel photograph whether the cold-boot
# 1080p modeset actually landed at 1080p (PASS) or got pinned to the top-left
# quadrant of a 4K signal (FAIL — i915 cold-boot race fired). The same
# splash_png[] symbol is generated, so StartupSplash needs no code change.
# Revert with -DCUEMS_PROBE_SPLASH=OFF and rebuild.
option(CUEMS_PROBE_SPLASH "Embed cold-boot probe image instead of brand splash" OFF)

if(CUEMS_PROBE_SPLASH)
    set(_SPLASH_SOURCE ${CMAKE_SOURCE_DIR}/resources/probe-1080p.png)
    add_compile_definitions(CUEMS_PROBE_SPLASH=1)
    message(STATUS "CUEMS_PROBE_SPLASH=ON — embedding cold-boot probe image (resources/probe-1080p.png), splash extended to 60s")
else()
    set(_SPLASH_SOURCE ${CMAKE_SOURCE_DIR}/resources/splash.png)
endif()

file(MAKE_DIRECTORY ${CMAKE_BINARY_DIR}/generated)
add_custom_command(
    OUTPUT ${CMAKE_BINARY_DIR}/generated/splash_png.h
    COMMAND python3 ${CMAKE_SOURCE_DIR}/cmake/embed_splash.py
        ${_SPLASH_SOURCE}
        ${CMAKE_BINARY_DIR}/generated/splash_png.h
    DEPENDS ${_SPLASH_SOURCE} ${CMAKE_SOURCE_DIR}/cmake/embed_splash.py
    COMMENT "Embedding ${_SPLASH_SOURCE} into splash_png.h"
)
add_custom_target(splash_png_embed ALL DEPENDS ${CMAKE_BINARY_DIR}/generated/splash_png.h)
include_directories(${CMAKE_BINARY_DIR}/generated)

# Source files for existing C code (will be gradually replaced)
# Note: main.c removed - using cpp/main.cpp instead
set(C_SOURCES
    # src/cuems_videocomposer/video_globals.c - Consolidated into common.c
    # src/cuems_videocomposer/xjadeo.c - Replaced by VideoFileInput, VideoComposerApplication, VideoLayer
    # src/cuems_videocomposer/remote.c - Replaced by RemoteControl/OSCRemoteControl
    # src/cuems_videocomposer/mqueue.c - Message queue remote control (not yet migrated)
    # src/cuems_videocomposer/xjosc.c - Replaced by OSCRemoteControl
    # src/cuems_videocomposer/configfile.c - Replaced by ConfigurationManager
    src/cuems_videocomposer/common.c
    # src/cuems_videocomposer/ltc-jack.c - Removed (JACK support removed, not used by C++ codebase)
    # src/cuems_videocomposer/midi.c - Removed (C++ version complete and tested, not used by C++ codebase)
    src/cuems_videocomposer/freetype.c
    # src/cuems_videocomposer/smpte.c - Replaced by cpp/utils/SMPTEUtils.cpp + SMPTEWrapper.cpp
    # smpte.c removed - C code now uses C++ implementation via SMPTEWrapper
    src/cuems_videocomposer/display.c
    # src/cuems_videocomposer/display_x_dnd.c - Removed (drag and drop functionality removed)
    # src/cuems_videocomposer/display_x_dialog.c - Removed (menu functionality removed)
    # src/cuems_videocomposer/libsofd.c - Removed (file browser not used - files loaded via OSC)
    # src/cuems_videocomposer/display_mac.c - Removed (Linux-only project, macOS not supported)
    src/cuems_videocomposer/display_x11.c
    # src/cuems_videocomposer/display_sdl.c - Removed (SDL display not being migrated, Linux-only project)
    # src/cuems_videocomposer/gtime.c - Replaced by cpp/utils/TimeUtils.cpp
)

# Platform-specific C sources
if(PLATFORM_LINUX OR PLATFORM_NETBSD)
    list(APPEND C_SOURCES src/cuems_videocomposer/display_glx.c)
endif()

# Platform-specific files removed (Linux-only project)
# if(PLATFORM_WINDOWS)
#     list(APPEND C_SOURCES src/cuems_videocomposer/display_gl_win.c src/cuems_videocomposer/windows.rc)
# endif()
# 
# if(PLATFORM_OSX)
#     list(APPEND C_SOURCES src/cuems_videocomposer/display_gl_osx.m)
# endif()

# C++ sources
set(CPP_SOURCES
    src/cuems_videocomposer/cpp/main.cpp
    src/cuems_videocomposer/cpp/VideoComposerApplication.cpp
    src/cuems_videocomposer/cpp/config/ConfigurationManager.cpp
    src/cuems_videocomposer/cpp/input/VideoFileInput.cpp
    src/cuems_videocomposer/cpp/input/AsyncDecodeQueue.cpp
    src/cuems_videocomposer/cpp/input/PacketReserve.cpp
    src/cuems_videocomposer/cpp/input/AsyncHapDecoder.cpp
    src/cuems_videocomposer/cpp/input/AsyncVideoLoader.cpp
    src/cuems_videocomposer/cpp/input/HAPVideoInput.cpp
    src/cuems_videocomposer/cpp/input/LiveInputSource.cpp
    src/cuems_videocomposer/cpp/input/NDIDiscovery.cpp
    src/cuems_videocomposer/cpp/input/FFmpegLiveInput.cpp
    src/cuems_videocomposer/cpp/input/HardwareDecoder.cpp
    src/cuems_videocomposer/cpp/video/GPUTextureFrameBuffer.cpp
    src/cuems_videocomposer/cpp/sync/MIDISyncSource.cpp
    src/cuems_videocomposer/cpp/sync/FramerateConverterSyncSource.cpp
    src/cuems_videocomposer/cpp/sync/PresentTick.cpp
    src/cuems_videocomposer/cpp/sync/CadenceAdvice.cpp
    src/cuems_videocomposer/cpp/display/DisplayBackendChoice.cpp
    src/cuems_videocomposer/cpp/display/CpuUploadPolicy.cpp
    src/cuems_videocomposer/cpp/sync/MIDIDriver.cpp
    src/cuems_videocomposer/cpp/sync/MTCDecoder.cpp
    src/cuems_videocomposer/cpp/sync/ALSASeqMIDIDriver.cpp
    src/cuems_videocomposer/cpp/video/FrameBuffer.cpp
    src/cuems_videocomposer/cpp/layer/VideoLayer.cpp
    src/cuems_videocomposer/cpp/layer/LayerPlayback.cpp
    src/cuems_videocomposer/cpp/layer/LayerDisplay.cpp
    src/cuems_videocomposer/cpp/layer/LayerManager.cpp
    src/cuems_videocomposer/cpp/display/GPUImageProcessor.cpp
    src/cuems_videocomposer/cpp/display/CPUImageProcessor.cpp
    src/cuems_videocomposer/cpp/display/X11Display.cpp
    src/cuems_videocomposer/cpp/display/OpenGLRenderer.cpp
    src/cuems_videocomposer/cpp/display/ShaderProgram.cpp
    src/cuems_videocomposer/cpp/display/DisplayManager.cpp
    src/cuems_videocomposer/cpp/display/DisplayConfigurationManager.cpp
    src/cuems_videocomposer/cpp/display/MultiOutputRenderer.cpp
    src/cuems_videocomposer/cpp/display/OutputSnapshot.cpp
    src/cuems_videocomposer/cpp/display/VirtualCanvas.cpp
    src/cuems_videocomposer/cpp/display/OutputBlitShader.cpp
    src/cuems_videocomposer/cpp/display/OutputLutTexture.cpp
    src/cuems_videocomposer/cpp/display/CubeLut.cpp
    src/cuems_videocomposer/cpp/display/HeadlessDisplay.cpp
    # Wayland backend (conditional compilation via #ifdef HAVE_WAYLAND)
    src/cuems_videocomposer/cpp/display/WaylandDisplay.cpp
    src/cuems_videocomposer/cpp/display/XineramaHelper.cpp
    src/cuems_videocomposer/cpp/display/StartupSplash.cpp
    # Output capture and virtual outputs
    src/cuems_videocomposer/cpp/output/FrameCapture.cpp
    src/cuems_videocomposer/cpp/output/OutputSinkManager.cpp
    src/cuems_videocomposer/cpp/remote/OSCRemoteControl.cpp
    src/cuems_videocomposer/cpp/remote/RemoteCommandRouter.cpp
    src/cuems_videocomposer/cpp/remote/OutputColorCommands.cpp
    src/cuems_videocomposer/cpp/osd/OSDManager.cpp
    src/cuems_videocomposer/cpp/osd/OSDRenderer.cpp
    src/cuems_videocomposer/cpp/utils/SMPTEUtils.cpp
    src/cuems_videocomposer/cpp/utils/SMPTEWrapper.cpp
    src/cuems_videocomposer/cpp/utils/TimeUtils.cpp
    src/cuems_videocomposer/cpp/utils/ExitReporter.cpp
    # Hang guard + saturation monitor (G12)
    src/cuems_videocomposer/cpp/guard/MachineProfile.cpp
    src/cuems_videocomposer/cpp/guard/HangGuard.cpp
    src/cuems_videocomposer/cpp/guard/SaturationSignals.cpp
    src/cuems_videocomposer/cpp/guard/SaturationMonitor.cpp
    # src/cuems_videocomposer/cpp/utils/MIDIBridge.cpp - Removed (using MIDISyncSource directly)
    # Note: Logger.h is header-only, no .cpp needed
)

# Add VAAPI interop source if available
if(VAAPI_FOUND AND EGL_FOUND AND DRM_FOUND)
    list(APPEND CPP_SOURCES
        src/cuems_videocomposer/cpp/hwdec/VaapiInterop.cpp
    )
endif()

# DRM/KMS multi-display backend (requires libdrm, gbm, EGL)
option(ENABLE_DRM_BACKEND "Enable DRM/KMS direct rendering backend" ON)

if(ENABLE_DRM_BACKEND AND DRM_FOUND AND EGL_FOUND)
    # Check for GBM
    pkg_check_modules(GBM gbm)
    if(GBM_FOUND)
        add_definitions(-DHAVE_DRM_BACKEND)
        include_directories(${GBM_INCLUDE_DIRS})
        list(APPEND GL_LIBS ${GBM_LIBRARIES})
        
        list(APPEND CPP_SOURCES
            src/cuems_videocomposer/cpp/display/drm/DRMOutputManager.cpp
            src/cuems_videocomposer/cpp/display/drm/DRMSurface.cpp
            src/cuems_videocomposer/cpp/display/drm/SeatManager.cpp
            src/cuems_videocomposer/cpp/display/drm/DRMBackend.cpp
            src/cuems_videocomposer/cpp/display/drm/PresentationTiming.cpp
        src/cuems_videocomposer/cpp/display/CadenceStats.cpp
        )
        
        message(STATUS "DRM/KMS backend enabled (GBM + EGL)")

        # Hardware-configuration contract (docs/contract-v1.md): NNG + JSON,
        # report-only in phase 2a. Optional so builds without nng/nlohmann work.
        option(CUEMS_CONTRACT "Serve the hardware-configuration contract (NNG + JSON)" ON)
        if(CUEMS_CONTRACT)
            find_package(nng CONFIG QUIET)
            find_package(nlohmann_json 3.2 CONFIG QUIET)
            if(nng_FOUND AND nlohmann_json_FOUND)
                add_definitions(-DHAVE_CONTRACT)
                set(CUEMS_CONTRACT_ACTIVE ON)
                # Static nng by default: the nodes are provisioned offline and do not
                # carry libnng1. The archive needs mbedtls: libmbedtls14 and libmbedx509-1
                # are not on the nodes either, so those two are static too. libmbedcrypto7
                # is (ffmpeg depends on it through librist4) and stays shared: a second,
                # static copy next to librist's would be two versions of one library.
                option(CUEMS_NNG_STATIC "Link nng statically" ON)
                find_library(CUEMS_NNG_ARCHIVE NAMES libnng.a)
                if(CUEMS_NNG_STATIC AND CUEMS_NNG_ARCHIVE)
                    find_library(MBEDTLS_LIB NAMES libmbedtls.a mbedtls)
                    find_library(MBEDX509_LIB NAMES libmbedx509.a mbedx509)
                    find_library(MBEDCRYPTO_LIB mbedcrypto)
                    set(CUEMS_NNG_LINK ${CUEMS_NNG_ARCHIVE} ${MBEDTLS_LIB} ${MBEDX509_LIB} ${MBEDCRYPTO_LIB} Threads::Threads)
                    find_package(Threads REQUIRED)
                    message(STATUS "nng linked statically: ${CUEMS_NNG_ARCHIVE}")
                else()
                    set(CUEMS_NNG_LINK nng::nng)
                endif()
                list(APPEND CPP_SOURCES
                    src/cuems_videocomposer/cpp/remote/ContractTypes.cpp
                    src/cuems_videocomposer/cpp/remote/ContractProtocol.cpp
                    src/cuems_videocomposer/cpp/remote/ContractServer.cpp
                )
                message(STATUS "Hardware-configuration contract enabled (nng ${nng_VERSION}, nlohmann_json ${nlohmann_json_VERSION})")
            else()
                message(STATUS "Hardware-configuration contract disabled (nng or nlohmann_json not found)")
            endif()
        endif()
    else()
        message(STATUS "DRM/KMS backend disabled (GBM not found)")
    endif()
else()
    if(ENABLE_DRM_BACKEND AND NOT DRM_FOUND)
        message(STATUS "DRM/KMS backend disabled (libdrm not found)")
    endif()
endif()

# The package must not ship without the contract: the hardware manager reads
# the node through it, and a VC built without it answers nothing. debian/rules
# sets this ON; a developer build leaves it OFF and only gets the STATUS line.
option(CUEMS_CONTRACT_REQUIRED "Fail configure if the contract cannot be built" OFF)
if(CUEMS_CONTRACT_REQUIRED AND NOT CUEMS_CONTRACT_ACTIVE)
    message(FATAL_ERROR "CUEMS_CONTRACT_REQUIRED is ON but the hardware-configuration contract "
                        "is off: it needs the DRM backend (libdrm, GBM, EGL), CUEMS_CONTRACT=ON, "
                        "nng (libnng-dev) and nlohmann_json (nlohmann-json3-dev)")
endif()

# HAP direct texture upload (optional, requires snappy)
option(ENABLE_HAP_DIRECT "Enable HAP direct texture upload (requires snappy)" ON)

if(ENABLE_HAP_DIRECT)
    # Find snappy library for HAP decompression
    pkg_check_modules(SNAPPY snappy)
    if(SNAPPY_FOUND)
        add_definitions(-DENABLE_HAP_DIRECT)
        add_definitions(${SNAPPY_CFLAGS})
        include_directories(${SNAPPY_INCLUDE_DIRS})
        set(SNAPPY_LIBS ${SNAPPY_LIBRARIES})
        
        # Determine HAP source location: prefer git submodule, fallback to backup
        set(HAP_SOURCE_DIR "")
        set(HAP_SOURCE_FILE "")
        
        # First, try git submodule location
        if(EXISTS "${CMAKE_SOURCE_DIR}/external/hap/source/hap.c")
            set(HAP_SOURCE_DIR "${CMAKE_SOURCE_DIR}/external/hap/source")
            set(HAP_SOURCE_FILE "${CMAKE_SOURCE_DIR}/external/hap/source/hap.c")
            message(STATUS "Using HAP sources from git submodule: external/hap")
        # Fallback to backup copy
        elseif(EXISTS "${CMAKE_SOURCE_DIR}/external/hap_backup/source/hap.c")
            set(HAP_SOURCE_DIR "${CMAKE_SOURCE_DIR}/external/hap_backup/source")
            set(HAP_SOURCE_FILE "${CMAKE_SOURCE_DIR}/external/hap_backup/source/hap.c")
            message(STATUS "Using HAP sources from backup: external/hap_backup (git submodule not available)")
        else()
            message(FATAL_ERROR "HAP source files not found. Expected locations:\n"
                "  - external/hap/source/hap.c (git submodule)\n"
                "  - external/hap_backup/source/hap.c (backup copy)\n"
                "Please initialize git submodules with: git submodule update --init --recursive")
        endif()
        
        # Add Vidvox hap source files
        list(APPEND C_SOURCES
            ${HAP_SOURCE_FILE}
        )
        include_directories(${HAP_SOURCE_DIR})
        
        # Add HapDecoder wrapper
        list(APPEND CPP_SOURCES
            src/cuems_videocomposer/cpp/hap/HapDecoder.cpp
        )
        
        message(STATUS "HAP direct texture upload enabled (with snappy)")
    else()
        message(WARNING "Snappy not found - HAP direct decode disabled, will use FFmpeg fallback")
        message(STATUS "Install libsnappy-dev to enable HAP direct texture upload")
    endif()
else()
    message(STATUS "HAP direct texture upload disabled (ENABLE_HAP_DIRECT=OFF)")
endif()

# OpenMP for parallel HAP chunk decompression (optional)
find_package(OpenMP)
if(OpenMP_CXX_FOUND)
    message(STATUS "OpenMP found - HAP parallel decompression enabled")
    set(OPENMP_LIBS OpenMP::OpenMP_CXX)
else()
    message(STATUS "OpenMP not found - HAP decode will use single thread")
    set(OPENMP_LIBS "")
endif()

# Add cuemslogger library (required by mtcreceiver)
add_subdirectory(src/cuemslogger)

# Add cuems-mediadecoder module (common FFmpeg operations)
add_subdirectory(src/cuems-mediadecoder)
add_definitions(-DHAVE_CUEMS_MEDIADECODER)

# Add mtcreceiver submodule
if(ENABLE_MIDI AND RTMIDI_FOUND)
    add_subdirectory(src/mtcreceiver)
    add_definitions(-DHAVE_MTCRECEIVER)
    # Arm the real CuemsLogger inside mtcreceiver, exactly like dmxplayer and
    # audioplayer do. Without the define mtcreceiver compiles its fallback
    # stub, whose namespace-scope inline getLogger() mangles IDENTICALLY to
    # the real class-static CuemsLogger::getLogger(); once anything else in
    # this binary pulls cuemslogger.a in (the Logger.h conversion does), the
    # linker rebinds the stub's weak call sites to the real strong symbol —
    # silent type confusion. Defining it everywhere keeps exactly one logger
    # class in the whole binary.
    target_compile_definitions(mtcreceiver PUBLIC HAVE_CUEMS_LOGGER)
    # No target_link_libraries(mtcreceiver cuemslogger) here: linking a
    # subdirectory target from the parent needs CMP0079 NEW (this project's
    # cmake_minimum_required predates it). Not needed either — mtcreceiver.h
    # reaches cuemslogger.h by relative include, and the final executable
    # links cuemslogger below, which resolves mtcreceiver.a's references.
    # Add mtcreceiver driver adapter
    list(APPEND CPP_SOURCES
        src/cuems_videocomposer/cpp/sync/MtcReceiverMIDIDriver.cpp
    )
endif()

# Add Wayland protocol sources if Wayland is enabled
if(HAVE_WAYLAND AND WAYLAND_PROTOCOL_SOURCES)
    list(APPEND CPP_SOURCES ${WAYLAND_PROTOCOL_SOURCES})
endif()

# NDI SDK detection
option(ENABLE_NDI "Enable NDI input/output support" ON)

if(ENABLE_NDI)
    # Find NDI SDK
    find_path(NDI_INCLUDE_DIR Processing.NDI.Lib.h
        PATHS 
            /usr/include
            /usr/local/include
            "/opt/NDI SDK for Linux/include"
            $ENV{NDI_SDK_DIR}/include
        PATH_SUFFIXES ndi)
    
    find_library(NDI_LIBRARY 
        NAMES ndi ProcessingNDI
        PATHS
            /usr/lib
            /usr/local/lib
            /usr/lib/x86_64-linux-gnu
            /usr/local/lib/x86_64-linux-gnu
            "/opt/NDI SDK for Linux/lib/x86_64-linux-gnu"
            "/opt/NDI SDK for Linux/lib"
            $ENV{NDI_SDK_DIR}/lib/x86_64-linux-gnu
            $ENV{NDI_SDK_DIR}/lib)
    
    if(NDI_INCLUDE_DIR AND NDI_LIBRARY)
        set(NDI_FOUND TRUE)
        add_definitions(-DHAVE_NDI_SDK)
        include_directories(${NDI_INCLUDE_DIR})
        message(STATUS "NDI SDK found: ${NDI_LIBRARY}")
        message(STATUS "  Include: ${NDI_INCLUDE_DIR}")
    else()
        set(NDI_FOUND FALSE)
        message(WARNING "NDI SDK not found - NDI support disabled")
        message(STATUS "  Set NDI_SDK_DIR environment variable to NDI SDK location")
        message(STATUS "  Or install NDI SDK to system paths")
    endif()
endif()

# Add NDI input source if NDI SDK is available
if(NDI_FOUND)
    list(APPEND CPP_SOURCES
        src/cuems_videocomposer/cpp/input/NDIVideoInput.cpp
    )
endif()

# ---------------------------------------------------------------------------
# cuems-videoindexer -- lightweight CLI to pre-build .idx sidecar files
# Only needs VideoFileInput + cuems-mediadecoder + FFmpeg (no display libs)
# ---------------------------------------------------------------------------
set(VIDEOINDEXER_SOURCES
    src/cuems-videoindexer/main.cpp
    src/cuems_videocomposer/cpp/input/VideoFileInput.cpp
    src/cuems_videocomposer/cpp/input/AsyncDecodeQueue.cpp
    src/cuems_videocomposer/cpp/input/PacketReserve.cpp
    src/cuems_videocomposer/cpp/input/HardwareDecoder.cpp
    src/cuems_videocomposer/cpp/video/FrameBuffer.cpp
    src/cuems_videocomposer/cpp/video/GPUTextureFrameBuffer.cpp
    src/cuems_videocomposer/cpp/utils/TimeUtils.cpp
    # The decode path keeps the live-decoder census; the indexer never installs
    # the reporter, so the counters simply go unread here.
    src/cuems_videocomposer/cpp/utils/ExitReporter.cpp
    # Same story for the hang guard: VideoFileInput classifies every file it
    # opens, so the symbols must be here, but the indexer never resolves a
    # machine profile - so its guard is the monitor-only fallback and refuses
    # nothing. That is the honest arrangement rather than an oversight: the
    # indexer is a separate process the guard could not account for anyway,
    # which is why it is named as a known bypass at startup.
    src/cuems_videocomposer/cpp/guard/MachineProfile.cpp
    src/cuems_videocomposer/cpp/guard/HangGuard.cpp
    src/cuems_videocomposer/cpp/guard/SaturationSignals.cpp
    src/cuems_videocomposer/cpp/guard/SaturationMonitor.cpp
)

# Mirror VAAPI interop inclusion from main executable
if(VAAPI_FOUND AND EGL_FOUND AND DRM_FOUND)
    list(APPEND VIDEOINDEXER_SOURCES
        src/cuems_videocomposer/cpp/hwdec/VaapiInterop.cpp
    )
endif()

add_executable(cuems-videoindexer ${VIDEOINDEXER_SOURCES})
target_include_directories(cuems-videoindexer PRIVATE
    src/cuems_videocomposer/cpp
    ${CMAKE_SOURCE_DIR}/src/cuems-mediadecoder/include
)
target_link_libraries(cuems-videoindexer
    cuems-mediadecoder
    ${FFMPEG_LIBRARIES}
    m
    pthread
)
# Link OpenGL if available (GPUTextureFrameBuffer may reference GL symbols)
if(PLATFORM_LINUX)
    if(X11_FOUND)
        target_link_libraries(cuems-videoindexer ${X11_LIBRARIES})
    endif()
    find_library(GL_LIBRARY_IDX GL)
    if(GL_LIBRARY_IDX)
        target_link_libraries(cuems-videoindexer ${GL_LIBRARY_IDX})
    endif()
    if(VAAPI_FOUND AND EGL_FOUND AND DRM_FOUND)
        target_link_libraries(cuems-videoindexer ${EGL_LIBRARIES} ${VAAPI_LIBRARIES} ${DRM_LIBRARIES})
    endif()
endif()
install(TARGETS cuems-videoindexer DESTINATION bin)

# Create executable
add_executable(cuems-videocomposer ${C_SOURCES} ${CPP_SOURCES})
if(CUEMS_CONTRACT_ACTIVE)
    target_link_libraries(cuems-videocomposer ${CUEMS_NNG_LINK} nlohmann_json::nlohmann_json)
endif()
add_dependencies(cuems-videocomposer splash_png_embed)

# Debian package version, logged at startup ("cuems-videocomposer <v> starting")
# so a tool reading the journal knows which build answered. debian/rules
# passes -DCUEMS_DEB_VERSION=$(DEB_VERSION); a plain cmake build says "unknown".
set(CUEMS_DEB_VERSION "unknown" CACHE STRING "Debian package version reported at startup")
target_compile_definitions(cuems-videocomposer PRIVATE CUEMS_DEB_VERSION="${CUEMS_DEB_VERSION}")

# NDI receive transport (plan 869ekxuez rev 9): the shipped config forces NDI's
# base TCP connection so a node can receive through the controller's relay.
# main() points NDI_CONFIG_DIR here unless the variable is already set.
set(CUEMS_NDI_CONFIG_DIR "${CMAKE_INSTALL_PREFIX}/share/cuems-videocomposer/ndi")
target_compile_definitions(cuems-videocomposer PRIVATE CUEMS_NDI_CONFIG_DIR="${CUEMS_NDI_CONFIG_DIR}")

# Build-time validation of the output blit GLSL (per-output color, programme
# phase 3). dump_blit_glsl is a GL-free host tool that writes the exact text the
# compositor compiles (display/OutputBlitGlsl.h: program A, program B assembled
# from it, and their vertex shader; since rev 4 also the layer and master shaders
# of display/VideoShaders.h, which share B's color text); glslangValidator then
# checks them all as part of ALL. Absent tool: a WARNING and no check, unless VC_REQUIRE_GLSLANG is
# ON (debian/rules and CI set it), which makes it a configure error.
option(VC_REQUIRE_GLSLANG "Fail configure if glslangValidator is missing" OFF)
add_executable(dump_blit_glsl tools/dump_blit_glsl.cpp)
target_include_directories(dump_blit_glsl PRIVATE src/cuems_videocomposer/cpp)
find_program(GLSLANG_VALIDATOR glslangValidator)
if(GLSLANG_VALIDATOR)
    set(BLIT_GLSL_DIR "${CMAKE_BINARY_DIR}/blit_glsl")
    add_custom_target(validate_blit_glsl ALL
        COMMAND ${CMAKE_COMMAND} -E make_directory "${BLIT_GLSL_DIR}"
        COMMAND $<TARGET_FILE:dump_blit_glsl> "${BLIT_GLSL_DIR}"
        COMMAND ${GLSLANG_VALIDATOR} -S vert "${BLIT_GLSL_DIR}/blit.vert"
        COMMAND ${GLSLANG_VALIDATOR} -S frag "${BLIT_GLSL_DIR}/A.frag"
        COMMAND ${GLSLANG_VALIDATOR} -S frag "${BLIT_GLSL_DIR}/B.frag"
        COMMAND ${GLSLANG_VALIDATOR} -S vert "${BLIT_GLSL_DIR}/layer.vert"
        COMMAND ${GLSLANG_VALIDATOR} -S frag "${BLIT_GLSL_DIR}/layer_rgba.frag"
        COMMAND ${GLSLANG_VALIDATOR} -S frag "${BLIT_GLSL_DIR}/layer_rgba_hq.frag"
        COMMAND ${GLSLANG_VALIDATOR} -S frag "${BLIT_GLSL_DIR}/layer_nv12.frag"
        COMMAND ${GLSLANG_VALIDATOR} -S frag "${BLIT_GLSL_DIR}/layer_yuv420p.frag"
        COMMAND ${GLSLANG_VALIDATOR} -S vert "${BLIT_GLSL_DIR}/master.vert"
        COMMAND ${GLSLANG_VALIDATOR} -S frag "${BLIT_GLSL_DIR}/master.frag"
        DEPENDS dump_blit_glsl
        COMMENT "Validating the output blit GLSL (programs A and B) and the layer and master shaders with glslangValidator"
        VERBATIM
    )
    message(STATUS "glslangValidator found: ${GLSLANG_VALIDATOR} - output blit GLSL validated at build time")
elseif(VC_REQUIRE_GLSLANG)
    message(FATAL_ERROR "glslangValidator not found and VC_REQUIRE_GLSLANG is ON "
                        "(install glslang-tools): the output blit GLSL must be validated at build time")
else()
    message(WARNING "glslangValidator not found - the output blit GLSL (programs A and B) "
                    "is NOT validated at build time. Install glslang-tools, or configure "
                    "with -DVC_REQUIRE_GLSLANG=ON to make this an error.")
endif()

# Test builds only, never in the deb: program B reports a link failure, so a rig
# can check the no-color path end to end (every output on A, applied=false in
# get_state, no output_color token in get_caps).
option(VC_TEST_FORCE_COLOR_PROGRAM_FAIL "TEST ONLY: force the per-output color program to fail" OFF)
if(VC_TEST_FORCE_COLOR_PROGRAM_FAIL)
    target_compile_definitions(cuems-videocomposer PRIVATE VC_TEST_FORCE_COLOR_PROGRAM_FAIL=1)
    message(WARNING "VC_TEST_FORCE_COLOR_PROGRAM_FAIL=ON - per-output color is disabled; test build only")
endif()

# Test executable (optional)
option(BUILD_TESTS "Build test suite" ON)
if(BUILD_TESTS)
    # Test source files
    set(TEST_SOURCES
        src/cuems_videocomposer/cpp/test/TestFramework.h
        src/cuems_videocomposer/cpp/test/TestMain.cpp
        src/cuems_videocomposer/cpp/test/TestLayerManager.cpp
        src/cuems_videocomposer/cpp/test/TestVideoLayer.cpp
        src/cuems_videocomposer/cpp/test/TestConfigurationManager.cpp
        src/cuems_videocomposer/cpp/test/TestIntegration.cpp
        src/cuems_videocomposer/cpp/test/TestFramerateConverter.cpp
        src/cuems_videocomposer/cpp/test/TestMTCDecoder.cpp
        src/cuems_videocomposer/cpp/test/TestPresentationTiming.cpp
        src/cuems_videocomposer/cpp/test/TestModeSelect.cpp
        src/cuems_videocomposer/cpp/test/TestOutputSnapshot.cpp
        src/cuems_videocomposer/cpp/test/TestCadenceStats.cpp
        src/cuems_videocomposer/cpp/test/TestContract.cpp
        src/cuems_videocomposer/cpp/test/TestSMPTEUtils.cpp
        src/cuems_videocomposer/cpp/test/TestLayerPathId.cpp
        src/cuems_videocomposer/cpp/test/TestExitReporter.cpp
        src/cuems_videocomposer/cpp/test/TestRecoveryPolicy.cpp
        src/cuems_videocomposer/cpp/test/TestHangGuard.cpp
        src/cuems_videocomposer/cpp/test/TestNdiPreview.cpp
        src/cuems_videocomposer/cpp/test/TestOutputColor.cpp
        src/cuems_videocomposer/cpp/test/TestDisplayConfigColor.cpp
        src/cuems_videocomposer/cpp/test/TestOutputColorCommands.cpp
        src/cuems_videocomposer/cpp/test/TestDayAlign.cpp
        src/cuems_videocomposer/cpp/test/TestLoopPeriod.cpp
        src/cuems_videocomposer/cpp/test/TestCadenceAdvice.cpp
        src/cuems_videocomposer/cpp/test/TestVisibleAt.cpp
        src/cuems_videocomposer/cpp/test/TestPrimeDecode.cpp
        src/cuems_videocomposer/cpp/test/TestSoftwareDecodeLeak.cpp
        src/cuems_videocomposer/cpp/test/TestSwsColor.cpp
        src/cuems_videocomposer/cpp/test/TestDisplayBackend.cpp
        src/cuems_videocomposer/cpp/test/TestCanvasSize.cpp
        src/cuems_videocomposer/cpp/test/TestCpuUpload.cpp
        src/cuems_videocomposer/cpp/test/TestSharedPromotion.cpp
        src/cuems_videocomposer/cpp/test/TestExportedSurface.cpp
        src/cuems_videocomposer/cpp/test/TestAsyncQueueExport.cpp
        src/cuems_videocomposer/cpp/test/TestPacketReserve.cpp
        src/cuems_videocomposer/cpp/test/TestDiskReserve.cpp
        src/cuems_videocomposer/cpp/test/TestSoftwareReserve.cpp
        src/cuems_videocomposer/cpp/test/TestDecodeJump.cpp
        src/cuems_videocomposer/cpp/test/TestVariableRate.cpp
    )
    
    # C++ implementation files needed by tests
    set(TEST_CPP_SOURCES
        src/cuems_videocomposer/cpp/config/ConfigurationManager.cpp
        src/cuems_videocomposer/cpp/display/drm/PresentationTiming.cpp
        src/cuems_videocomposer/cpp/display/OutputSnapshot.cpp
        src/cuems_videocomposer/cpp/display/CadenceStats.cpp
        src/cuems_videocomposer/cpp/layer/VideoLayer.cpp
        src/cuems_videocomposer/cpp/layer/LayerPlayback.cpp
        src/cuems_videocomposer/cpp/layer/LayerDisplay.cpp
        src/cuems_videocomposer/cpp/layer/LayerManager.cpp
        src/cuems_videocomposer/cpp/sync/MTCDecoder.cpp
        src/cuems_videocomposer/cpp/sync/MIDISyncSource.cpp
        src/cuems_videocomposer/cpp/sync/FramerateConverterSyncSource.cpp
        src/cuems_videocomposer/cpp/sync/PresentTick.cpp
        src/cuems_videocomposer/cpp/sync/CadenceAdvice.cpp
        src/cuems_videocomposer/cpp/display/DisplayBackendChoice.cpp
        src/cuems_videocomposer/cpp/display/CpuUploadPolicy.cpp
        src/cuems_videocomposer/cpp/sync/MIDIDriver.cpp
        src/cuems_videocomposer/cpp/sync/ALSASeqMIDIDriver.cpp
        src/cuems_videocomposer/cpp/video/FrameBuffer.cpp
        src/cuems_videocomposer/cpp/video/GPUTextureFrameBuffer.cpp
        src/cuems_videocomposer/cpp/display/GPUImageProcessor.cpp
        src/cuems_videocomposer/cpp/display/CPUImageProcessor.cpp
        src/cuems_videocomposer/cpp/input/VideoFileInput.cpp
        src/cuems_videocomposer/cpp/input/AsyncDecodeQueue.cpp
        src/cuems_videocomposer/cpp/input/PacketReserve.cpp
        src/cuems_videocomposer/cpp/input/AsyncHapDecoder.cpp
        src/cuems_videocomposer/cpp/input/AsyncVideoLoader.cpp
        src/cuems_videocomposer/cpp/input/HAPVideoInput.cpp
        src/cuems_videocomposer/cpp/input/HardwareDecoder.cpp
        src/cuems_videocomposer/cpp/input/LiveInputSource.cpp
        src/cuems_videocomposer/cpp/utils/TimeUtils.cpp
        src/cuems_videocomposer/cpp/utils/SMPTEUtils.cpp
        src/cuems_videocomposer/cpp/utils/ExitReporter.cpp
        src/cuems_videocomposer/cpp/guard/MachineProfile.cpp
        src/cuems_videocomposer/cpp/guard/HangGuard.cpp
        src/cuems_videocomposer/cpp/guard/SaturationSignals.cpp
        src/cuems_videocomposer/cpp/guard/SaturationMonitor.cpp
        src/cuems_videocomposer/cpp/display/CubeLut.cpp
        src/cuems_videocomposer/cpp/display/DisplayConfigurationManager.cpp
        src/cuems_videocomposer/cpp/remote/OutputColorCommands.cpp
    )

    # AsyncVideoLoader opens ndi:// sources when the SDK is there
    if(NDI_FOUND)
        list(APPEND TEST_CPP_SOURCES
            src/cuems_videocomposer/cpp/input/NDIVideoInput.cpp
        )
    endif()
    
    # Add mtcreceiver driver if MIDI is enabled
    if(ENABLE_MIDI AND RTMIDI_FOUND)
        list(APPEND TEST_CPP_SOURCES
            src/cuems_videocomposer/cpp/sync/MtcReceiverMIDIDriver.cpp
        )
    endif()
    
    # Add VAAPI interop if available
    if(VAAPI_FOUND AND EGL_FOUND AND DRM_FOUND)
        list(APPEND TEST_CPP_SOURCES
            src/cuems_videocomposer/cpp/hwdec/VaapiInterop.cpp
        )
    endif()
    
    # Add HAP decoder if enabled
    set(TEST_HAP_SOURCES "")
    if(ENABLE_HAP_DIRECT AND SNAPPY_FOUND)
        list(APPEND TEST_CPP_SOURCES
            src/cuems_videocomposer/cpp/hap/HapDecoder.cpp
        )
        # Use same HAP source location as main build
        if(EXISTS "${CMAKE_SOURCE_DIR}/external/hap/source/hap.c")
            list(APPEND TEST_HAP_SOURCES
                external/hap/source/hap.c
            )
        elseif(EXISTS "${CMAKE_SOURCE_DIR}/external/hap_backup/source/hap.c")
            list(APPEND TEST_HAP_SOURCES
                external/hap_backup/source/hap.c
            )
        endif()
    endif()
    
    if(CUEMS_CONTRACT_ACTIVE)
        list(APPEND TEST_CPP_SOURCES
            src/cuems_videocomposer/cpp/remote/ContractTypes.cpp
            src/cuems_videocomposer/cpp/remote/ContractProtocol.cpp
            src/cuems_videocomposer/cpp/remote/ContractServer.cpp
        )
    endif()
    add_executable(cuems_videocomposer_test ${TEST_SOURCES} ${TEST_CPP_SOURCES} ${TEST_HAP_SOURCES} src/cuems_videocomposer/common.c)
    target_compile_definitions(cuems_videocomposer_test PRIVATE VC_TEST_FIXTURE_DIR="${CMAKE_SOURCE_DIR}/src/cuems_videocomposer/cpp/test/fixtures")
    # Test-only seams in production sources (e.g. VideoFileInput::failNextPrimeForTesting, 1amfwm7hk6j)
    target_compile_definitions(cuems_videocomposer_test PRIVATE CUEMS_VC_TESTING)
    if(CUEMS_CONTRACT_ACTIVE)
        target_compile_definitions(cuems_videocomposer_test PRIVATE HAVE_CONTRACT_TESTS)
        target_link_libraries(cuems_videocomposer_test ${CUEMS_NNG_LINK} nlohmann_json::nlohmann_json)
    endif()
    target_include_directories(cuems_videocomposer_test PRIVATE
        src/cuems_videocomposer/cpp
    )
    # Add HAP include directory for tests (use same logic as main build)
    if(ENABLE_HAP_DIRECT AND SNAPPY_FOUND)
        if(EXISTS "${CMAKE_SOURCE_DIR}/external/hap/source/hap.c")
            target_include_directories(cuems_videocomposer_test PRIVATE external/hap/source)
        elseif(EXISTS "${CMAKE_SOURCE_DIR}/external/hap_backup/source/hap.c")
            target_include_directories(cuems_videocomposer_test PRIVATE external/hap_backup/source)
        endif()
    endif()
    target_link_libraries(cuems_videocomposer_test
        cuems-mediadecoder
        ${FFMPEG_LIBRARIES}
        ${ALSA_LIBS}
        ${RTMIDI_LIBRARIES}
        ${SNAPPY_LIBS}
        ${OPENMP_LIBS}
        m
        pthread
    )
    
    # Link OpenGL if available
    if(PLATFORM_LINUX)
        # Link X11 libraries (needed for HardwareDecoder VAAPI detection)
        if(X11_FOUND)
            target_link_libraries(cuems_videocomposer_test ${X11_LIBRARIES})
        endif()
        
        find_library(GL_LIBRARY GL)
        if(GL_LIBRARY)
            target_link_libraries(cuems_videocomposer_test ${GL_LIBRARY})
        endif()
        
        # Link VAAPI/EGL/DRM if available
        if(VAAPI_FOUND AND EGL_FOUND AND DRM_FOUND)
            target_link_libraries(cuems_videocomposer_test ${EGL_LIBRARIES} ${VAAPI_LIBRARIES} ${DRM_LIBRARIES})
        endif()
    endif()
    
    # Link mtcreceiver and cuemslogger if MIDI is enabled. The test binary gets
    # its own build of mtcreceiver with MTCRECV_TESTING (the day-alignment tests
    # drive MtcReceiver::toLocalDay through setHeadAuthoritativeForTesting); the
    # define is PUBLIC so every test TU sees the same class. The shipped binary
    # keeps linking the plain `mtcreceiver` target.
    if(ENABLE_MIDI AND RTMIDI_FOUND)
        add_library(mtcreceiver_testing STATIC src/mtcreceiver/mtcreceiver.cpp)
        target_include_directories(mtcreceiver_testing PUBLIC src/mtcreceiver ${RTMIDI_INCLUDE_DIRS})
        target_compile_definitions(mtcreceiver_testing PUBLIC MTCRECV_TESTING HAVE_CUEMS_LOGGER)
        target_link_libraries(mtcreceiver_testing ${RTMIDI_LIBRARIES})
        target_link_libraries(cuems_videocomposer_test mtcreceiver_testing cuemslogger)
        target_include_directories(cuems_videocomposer_test PRIVATE
            src/mtcreceiver
            src/cuemslogger
            ${RTMIDI_INCLUDE_DIRS}
        )
    endif()
    
    if(NDI_FOUND)
        target_link_libraries(cuems_videocomposer_test "${NDI_LIBRARY}")
    endif()

    # Add test to CTest
    enable_testing()
    add_test(NAME cuems_videocomposer_unit_tests COMMAND cuems_videocomposer_test)
    
    # MIDI test with libmtcmaster (if available and enabled)
    if(ENABLE_MIDI_TEST AND MTCMASTER_FOUND AND ALSA_FOUND)
        set(MIDI_TEST_SOURCES
            src/cuems_videocomposer/cpp/test/TestMIDI.cpp
        )
        
        # C++ implementation files needed by MIDI test
        set(MIDI_TEST_CPP_SOURCES
            src/cuems_videocomposer/cpp/sync/MTCDecoder.cpp
            src/cuems_videocomposer/cpp/sync/ALSASeqMIDIDriver.cpp
            src/cuems_videocomposer/cpp/sync/MIDIDriver.cpp
            src/cuems_videocomposer/cpp/utils/TimeUtils.cpp
        )
        
        add_executable(cuems_videocomposer_midi_test ${MIDI_TEST_SOURCES} ${MIDI_TEST_CPP_SOURCES})
        target_include_directories(cuems_videocomposer_midi_test PRIVATE
            src/cuems_videocomposer/cpp
            ${MTCMASTER_TEST_INCLUDE_DIRS}
        )
        target_compile_definitions(cuems_videocomposer_midi_test PRIVATE HAVE_LIBMTCMASTER)
        target_link_libraries(cuems_videocomposer_midi_test
            ${ALSA_LIBS}
            ${MTCMASTER_LIBS}
            m
            pthread
        )
        
        # Add test to CTest
        add_test(NAME cuems_videocomposer_midi_test COMMAND cuems_videocomposer_midi_test)
    endif()
endif()

# Initialize ALSA_LIBS if not set
if(NOT DEFINED ALSA_LIBS)
    set(ALSA_LIBS "")
endif()

# Link libraries
target_link_libraries(cuems-videocomposer
    ${FFMPEG_LIBRARIES}
    ${ALSA_LIBS}
    ${XV_LIBS}
    ${FREETYPE_LIBS}
    ${IMLIB2_LIBS}
    ${XPM_LIBS}
    ${LIBLO_LIBS}
    ${SDL_LIBS}
    ${LTC_LIBS}
    ${GL_LIBS}
    ${MQ_LIBS}
    ${DPY_XINERAMA_LIBRARIES}
    ${RTMIDI_LIBRARIES}
    ${SNAPPY_LIBS}
    ${OPENMP_LIBS}
    m
    pthread
)

# Link cuems-mediadecoder (always available)
target_link_libraries(cuems-videocomposer cuems-mediadecoder)
# Include directories are automatically added via PUBLIC interface of cuems-mediadecoder

# CuemsLogger for the main binary (always: its add_subdirectory above is
# unconditional). Routes utils/Logger.h's five emit bodies through syslog
# under systemd, so LOG_ERROR/LOG_WARNING carry a real journal PRIORITY
# instead of the flat 6 that stdout lines get. Deliberately NOT gated on
# ENABLE_MIDI — utils/Logger.h is included nearly everywhere, so gating the
# include dir would break an ENABLE_MIDI=OFF build that compiles fine today.
# Per-target, and the three targets differ — state it exactly, because the
# earlier wording here claimed the test binary never links cuemslogger, which
# is false and would mislead anyone debugging test log output:
#   cuems-videocomposer  always links cuemslogger + defines HAVE_CUEMS_LOGGER
#                        (this block) -> journal with real priorities.
#   cuems-videoindexer   links neither mtcreceiver nor cuemslogger and never
#                        gets the define -> plain-stream fallback, always.
#   the test binary      under ENABLE_MIDI links cuemslogger explicitly AND
#                        inherits HAVE_CUEMS_LOGGER from mtcreceiver's PUBLIC
#                        compile definition above, so it logs through syslog
#                        too; with ENABLE_MIDI=OFF it does neither. Its
#                        behaviour follows that switch, it is not a decision
#                        taken here.
target_compile_definitions(cuems-videocomposer PRIVATE HAVE_CUEMS_LOGGER)
target_link_libraries(cuems-videocomposer cuemslogger)
target_include_directories(cuems-videocomposer PRIVATE src/cuemslogger)

# Link mtcreceiver if available
if(ENABLE_MIDI AND RTMIDI_FOUND)
    target_link_libraries(cuems-videocomposer mtcreceiver)
    target_include_directories(cuems-videocomposer PRIVATE
        src/mtcreceiver
        ${RTMIDI_INCLUDE_DIRS}
    )
endif()

# Link NDI SDK if available
if(NDI_FOUND)
    target_link_libraries(cuems-videocomposer ${NDI_LIBRARY})
    # Set rpath for NDI libraries when installed to private directory
    # This allows the application to find NDI libraries in /usr/lib/cuems-videocomposer/
    # at runtime without requiring LD_LIBRARY_PATH
    set_target_properties(cuems-videocomposer PROPERTIES
        INSTALL_RPATH "/usr/lib/cuems-videocomposer"
        BUILD_WITH_INSTALL_RPATH TRUE
    )
endif()

if(PLATFORM_LINUX)
    target_link_libraries(cuems-videocomposer ${X11_LIBRARIES})
    # GLX is part of libGL, but we need to ensure it's linked
    find_library(GL_LIBRARY GL)
    if(GL_LIBRARY)
        target_link_libraries(cuems-videocomposer ${GL_LIBRARY})
    endif()
endif()

if(PLATFORM_WINDOWS)
    target_link_libraries(cuems-videocomposer ws2_32 winmm comdlg32)
endif()

if(PLATFORM_OSX)
    target_link_libraries(cuems-videocomposer dl)
endif()

# Install
install(TARGETS cuems-videocomposer DESTINATION bin)
install(FILES src/cuems_videocomposer/fonts/ArdourMono.ttf DESTINATION share/cuems-videocomposer)
install(FILES resources/ndi/ndi-config.v1.json resources/ndi/ndi-config.v1.json.license
        DESTINATION share/cuems-videocomposer/ndi)

# Clean targets
# Standard CMake clean: 'make clean' removes build artifacts (objects, executables) but keeps CMake cache
# Distclean: 'make distclean' removes both build artifacts and CMake cache for a completely fresh build
add_custom_target(distclean
    COMMAND ${CMAKE_BUILD_TOOL} clean
    COMMAND ${CMAKE_COMMAND} -E remove_directory ${CMAKE_BINARY_DIR}/CMakeFiles
    COMMAND ${CMAKE_COMMAND} -E remove ${CMAKE_BINARY_DIR}/CMakeCache.txt
    COMMAND ${CMAKE_COMMAND} -E remove ${CMAKE_BINARY_DIR}/cmake_install.cmake
    COMMAND ${CMAKE_COMMAND} -E remove ${CMAKE_BINARY_DIR}/Makefile
    COMMAND ${CMAKE_COMMAND} -E remove ${CMAKE_BINARY_DIR}/CTestTestfile.cmake
    COMMAND ${CMAKE_COMMAND} -E remove_directory ${CMAKE_BINARY_DIR}/Testing
    COMMENT "Removing CMake cache and all build artifacts"
)

# Extended unit tests: one program with every source of the compositor except main(), and the tests under
# cpp/test/unit/. OFF by default: it needs OpenGL through EGL (Mesa software rendering is enough), and the package
# build and CI run whatever is registered with CTest.
option(BUILD_UNIT_EXTENDED "Build the extended unit tests" OFF)
if(BUILD_TESTS AND BUILD_UNIT_EXTENDED)
    file(GLOB_RECURSE VC_UNIT_TEST_SOURCES CONFIGURE_DEPENDS src/cuems_videocomposer/cpp/test/unit/*.cpp)
    set(VC_UNIT_PROGRAM_SOURCES ${C_SOURCES} ${CPP_SOURCES})
    list(REMOVE_ITEM VC_UNIT_PROGRAM_SOURCES src/cuems_videocomposer/cpp/main.cpp)
    add_executable(cuems_videocomposer_unit ${VC_UNIT_PROGRAM_SOURCES} ${VC_UNIT_TEST_SOURCES})
    add_dependencies(cuems_videocomposer_unit splash_png_embed)
    # build it exactly as the program is built
    foreach(_prop INCLUDE_DIRECTORIES COMPILE_DEFINITIONS COMPILE_OPTIONS LINK_LIBRARIES)
        get_target_property(_value cuems-videocomposer ${_prop})
        if(_value)
            set_property(TARGET cuems_videocomposer_unit PROPERTY ${_prop} ${_value})
        endif()
    endforeach()
    target_compile_definitions(cuems_videocomposer_unit PRIVATE CUEMS_VC_TESTING)
    target_include_directories(cuems_videocomposer_unit PRIVATE src/cuems_videocomposer/cpp)
    find_library(VC_UNIT_EGL_LIBRARY EGL REQUIRED)
    target_link_libraries(cuems_videocomposer_unit ${VC_UNIT_EGL_LIBRARY})
    add_test(NAME cuems_videocomposer_extended_unit_tests COMMAND cuems_videocomposer_unit)
endif()
