
include_directories(
  ${CMAKE_CURRENT_SOURCE_DIR}/..
  ${CMAKE_CURRENT_BINARY_DIR}/../
)

# okular

set(okular_SRCS
   main.cpp
   okular_main.cpp
   shell.cpp
   shellutils.cpp
   welcomescreen.cpp

   ../gui/recentitemsmodel.cpp

   shell.qrc
   ../icons/okularink.qrc # OkularInk
)

ki18n_wrap_ui(okular_SRCS
    welcomescreen.ui)

file(GLOB ICONS_SRCS "${CMAKE_CURRENT_SOURCE_DIR}/../icons/*-apps-okularink.png") # OkularInk
ecm_add_app_icon(okular_SRCS ICONS ${ICONS_SRCS})

add_executable(okular ${okular_SRCS})
# OkularInk: only the file name changes, the target stays "okular" (used by autotests)
set_target_properties(okular PROPERTIES OUTPUT_NAME okularink)
if(WIN32)
    target_link_libraries(okular shell32) # OkularInk: SetCurrentProcessExplicitAppUserModelID
endif()

target_link_libraries(okular okularinkcanvas KF6::I18n KF6::Parts KF6::WindowSystem KF6::Crash KF6::IconThemes KF6::KIOGui)
if (TARGET Qt6::DBus)
    target_link_libraries(okular Qt6::DBus)
endif()
if (HAVE_X11)
    target_link_libraries(okular Qt6::GuiPrivate)
endif()

install(TARGETS okular ${KDE_INSTALL_TARGETS_DEFAULT_ARGS})

if(APPLE)
    set_target_properties(okular PROPERTIES
        MACOSX_BUNDLE_DISPLAY_NAME "OkularInk" # OkularInk
        MACOSX_BUNDLE_BUNDLE_NAME "OkularInk" # OkularInk
        MACOSX_BUNDLE_ICON_FILE "okular_SRCS"
        MACOSX_BUNDLE_LONG_VERSION_STRING "Okular ${RELEASE_SERVICE_VERSION}"
        MACOSX_BUNDLE_SHORT_VERSION_STRING "${RELEASE_SERVICE_VERSION_MAJOR}.${RELEASE_SERVICE_VERSION_MINOR}"
        MACOSX_BUNDLE_BUNDLE_VERSION "${RELEASE_SERVICE_VERSION}"
        MACOSX_BUNDLE_INFO_PLIST "${CMAKE_CURRENT_SOURCE_DIR}/MacOSXBundleInfo.plist.in"
        MACOSX_BUNDLE_GUI_IDENTIFIER "org.okularink.OkularInk" # OkularInk
        MACOSX_BUNDLE_COPYRIGHT "2002-2026 The Okular Developers")
endif()

# okular shell data files

# OkularInk: installed under own names, so that the files of an installed Okular stay untouched
install( PROGRAMS org.kde.okular.desktop  DESTINATION  ${KDE_INSTALL_APPDIR} RENAME org.okularink.OkularInk.desktop )
install( FILES org.kde.okular.appdata.xml DESTINATION  ${KDE_INSTALL_METAINFODIR} RENAME org.okularink.OkularInk.metainfo.xml )
