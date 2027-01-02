cmake_minimum_required(VERSION 3.22)
project(StudioSpace VERSION 0.7.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)

# libobs: either installed on the system (Linux) or the install prefix of the
# obs-studio build made by CI (macOS / Windows), passed with CMAKE_PREFIX_PATH.
find_package(libobs REQUIRED)
find_package(Qt6 REQUIRED COMPONENTS Widgets Network Qml)

set(SOURCES
  src/main.cpp
  src/core/engine.cpp src/core/engine.h
  src/core/studio.cpp src/core/studio.h
  src/core/bench.cpp src/core/bench.h
  src/core/sourcecatalog.cpp src/core/sourcecatalog.h
  src/core/audiomixer.cpp src/core/audiomixer.h
  src/core/transitions.cpp src/core/transitions.h
  src/core/broadcaster.cpp src/core/broadcaster.h
  src/core/isorecorder.cpp src/core/isorecorder.h
  src/core/replay.cpp src/core/replay.h
  src/core/nettest.cpp src/core/nettest.h
  src/core/camfinder.cpp src/core/camfinder.h
  src/core/overlaysource.cpp src/core/overlaysource.h
  src/core/habillage.cpp src/core/habillagestyles.h src/core/habillagestyles.cpp src/core/versedesigns.cpp src/core/versedesigns2.cpp src/core/vertical.h src/core/vertical.cpp src/core/moments.h src/core/moments.cpp src/core/habillage.h
  src/core/modes.cpp src/core/modes.h
  src/core/deskinput.cpp src/core/deskinput.h src/core/miniaudio_impl.c
  src/core/ndi.cpp src/core/ndi.h src/core/ptz.cpp src/core/ptz.h
  src/core/transcriber.cpp src/core/transcriber.h src/core/autodirector.cpp src/core/autodirector.h
  src/core/guests.cpp src/core/guests.h src/core/guestpeer.cpp src/core/guestpeer.h
  src/core/montage.cpp src/core/montage.h src/core/cinelut.cpp src/core/camlook.h src/core/camlook.cpp src/core/facetrack.h src/core/facetrack.cpp src/core/subjecttrack.h src/core/subjecttrack.cpp src/ui/subjectdialog.h src/ui/subjectdialog.cpp src/core/clapsync.h src/core/clapsync.cpp src/core/usbhints.h src/core/usbhints.cpp src/core/phonecam.h src/core/phonecam.cpp src/ui/clapsyncdialog.h src/ui/clapsyncdialog.cpp src/core/globalhotkeys.h src/core/globalhotkeys.cpp src/ui/hotkeysdialog.h src/ui/hotkeysdialog.cpp src/core/edit/editproject.h src/core/edit/editproject.cpp src/core/edit/mediareader.h src/core/edit/mediareader.cpp src/core/edit/editrender.h src/core/edit/editrender.cpp src/core/edit/editexport.h src/core/edit/editexport.cpp src/core/edit/editdemo.h src/core/edit/editdemo.cpp src/core/edit/editbridge.h src/core/edit/editbridge.cpp src/core/edit/edittests.cpp src/core/edit/edittrack.h src/core/edit/edittrack.cpp src/core/edit/editaudio.h src/core/edit/editaudio.cpp src/core/edit/editai.h src/core/edit/editai.cpp src/core/edit/editaidemo.cpp src/core/cinelut.h src/core/livegrade.h src/core/livegrade.cpp src/ui/camerascolordialog.h src/ui/camerascolordialog.cpp
  src/ui/montagedialog.cpp src/ui/montagedialog.h
  src/core/appsettings.h
  src/core/platform.h
  src/ui/theme.cpp src/ui/theme.h
  src/ui/sourcedisplay.cpp src/ui/sourcedisplay.h
  src/ui/vumeter.cpp src/ui/vumeter.h
  src/ui/shotbar.cpp src/ui/shotbar.h
  src/ui/railbutton.cpp src/ui/railbutton.h
  src/ui/sourcetunedialog.cpp src/ui/sourcetunedialog.h
  src/core/camformat.cpp src/core/camformat.h src/ui/cameraformatdialog.cpp src/ui/cameraformatdialog.h
  src/core/virtualcam.cpp src/core/virtualcam.h
  src/core/sdiout.cpp src/core/sdiout.h
  src/core/remote.cpp src/core/remote.h src/core/remotelink.cpp src/core/remotelink.h
  src/core/undo.cpp src/core/undo.h
  src/core/scripts.cpp src/core/scripts.h src/ui/scriptsdialog.cpp src/ui/scriptsdialog.h
  src/core/livechat.cpp src/core/livechat.h src/ui/chatdialog.cpp src/ui/chatdialog.h
  src/core/gradefilter.cpp src/core/gradefilter.h
  src/core/framesource.cpp src/core/framesource.h
  src/core/elementsource.cpp src/core/elementsource.h
  src/ui/elementdialog.cpp src/ui/elementdialog.h
  src/ui/filtersdialog.cpp src/ui/filtersdialog.h
  src/ui/sceneeditor.cpp src/ui/sceneeditor.h
  src/ui/scenecanvas.cpp src/ui/scenecanvas.h
  src/ui/transitionsdialog.cpp src/ui/transitionsdialog.h
  src/ui/sourcesdialog.cpp src/ui/sourcesdialog.h
  src/ui/sourcespanel.cpp src/ui/sourcespanel.h
  src/ui/sourceicon.cpp src/ui/sourceicon.h
  src/ui/phonemonitor.cpp src/ui/phonemonitor.h
  src/ui/regiewindow.cpp src/ui/regiewindow.h
  src/ui/addsourcedialog.cpp src/ui/addsourcedialog.h
  src/ui/audioconsole.cpp src/ui/audioconsole.h
  src/ui/scenedialogs.cpp src/ui/scenedialogs.h
  src/ui/diffusiondialog.cpp src/ui/diffusiondialog.h
  src/ui/habillagedialog.cpp src/ui/habillagedialog.h
  src/ui/projection.cpp src/ui/projection.h src/ui/catalogue.cpp src/ui/catalogue.h
  src/ui/multiview.cpp src/ui/multiview.h
  src/ui/modesdialog.cpp src/ui/modesdialog.h
  src/ui/settingsdialog.cpp src/ui/verticaldialog.h src/ui/verticaldialog.cpp src/ui/momentsdialog.h src/ui/momentsdialog.cpp src/ui/reperesdialog.h src/ui/reperesdialog.cpp src/ui/welcome.h src/ui/welcome.cpp src/ui/updater.h src/ui/updater.cpp src/ui/ptzdialog.h src/ui/ptzdialog.cpp src/ui/aidialogs.h src/ui/aidialogs.cpp src/ui/facemarkdialog.h src/ui/facemarkdialog.cpp src/core/facefind.h src/core/facefind.cpp src/ui/camerabar.h src/ui/camerabar.cpp src/core/camcontrol.h src/core/camcontrol.cpp src/ui/guestsdialog.h src/ui/guestsdialog.cpp src/ui/qr.h src/ui/qr.cpp third_party/qrcodegen/qrcodegen.cpp src/ui/settingsdialog.h
  src/ui/i18n.cpp src/ui/i18n.h
  src/ui/studiomontage.h src/ui/studiomontage.cpp src/ui/studiotimeline.cpp src/ui/colorwheel.h src/ui/colorwheel.cpp
  resources/resources.qrc)

if(APPLE)
  enable_language(OBJC) # .m files of ggml (Metal) are Objective-C, not Objective-C++
  enable_language(OBJCXX)
  list(APPEND SOURCES src/core/platform_mac.mm)
elseif(WIN32)
  list(APPEND SOURCES src/core/platform_win.cpp)
else()
  list(APPEND SOURCES src/core/platform_linux.cpp)
endif()

# Speech to text for live subtitles (whisper.cpp, MIT). The model is downloaded
# by the app on first use. Point FETCHCONTENT_SOURCE_DIR_WHISPER at a local copy
# to build without network.
option(STUDIOSPACE_WHISPER "Live subtitles with whisper.cpp" ON)
if(STUDIOSPACE_WHISPER)
  include(FetchContent)
  set(_ss_shared ${BUILD_SHARED_LIBS})
  set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
  set(WHISPER_BUILD_TESTS OFF CACHE BOOL "" FORCE)
  set(WHISPER_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
  set(WHISPER_BUILD_SERVER OFF CACHE BOOL "" FORCE)
  set(GGML_NATIVE OFF CACHE BOOL "" FORCE) # the app runs on other machines than the build one
  if(CMAKE_SYSTEM_PROCESSOR MATCHES "AMD64|x86_64|amd64")
    foreach(_f AVX AVX2 FMA F16C)
      set(GGML_${_f} ON CACHE BOOL "" FORCE)
    endforeach()
  endif()
  if(APPLE)
    set(GGML_METAL_EMBED_LIBRARY ON CACHE BOOL "" FORCE)
  endif()
  FetchContent_Declare(whisper
    URL https://github.com/ggml-org/whisper.cpp/archive/refs/tags/v1.8.5.tar.gz
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
  FetchContent_MakeAvailable(whisper)
  set(BUILD_SHARED_LIBS ${_ss_shared} CACHE BOOL "" FORCE)
endif()

add_executable(studiospace ${SOURCES})
# Build id (git commit on the CI), compared with the published one for « Nouvelle version ».
set(STUDIOSPACE_BUILD "dev" CACHE STRING "Identifiant de la compilation")
target_compile_definitions(studiospace PRIVATE STUDIOSPACE_BUILD="${STUDIOSPACE_BUILD}")
if(STUDIOSPACE_WHISPER)
  target_link_libraries(studiospace PRIVATE whisper)
  target_compile_definitions(studiospace PRIVATE STUDIOSPACE_WHISPER=1)
endif()
target_include_directories(studiospace PRIVATE src third_party/miniaudio third_party/ndi third_party/qrcodegen)
find_package(Threads REQUIRED)
target_link_libraries(studiospace PRIVATE Threads::Threads ${CMAKE_DL_LIBS})
target_link_libraries(studiospace PRIVATE OBS::libobs Qt6::Widgets Qt6::Network Qt6::Qml)

# Remote guests: WebRTC (libdatachannel, MPL 2.0) and FFmpeg (H.264 / Opus),
# both shipped with obs-deps on macOS and Windows.
find_package(LibDataChannel REQUIRED CONFIG)
target_link_libraries(studiospace PRIVATE LibDataChannel::LibDataChannel)
find_path(FFMPEG_INCLUDE_DIR libavcodec/avcodec.h REQUIRED)
find_library(AVCODEC_LIBRARY avcodec REQUIRED)
find_library(AVUTIL_LIBRARY avutil REQUIRED)
find_library(AVFORMAT_LIBRARY avformat REQUIRED) # editing studio: lossless fast export
find_library(SWSCALE_LIBRARY swscale REQUIRED)       # editing studio: picture conversion
find_library(SWRESAMPLE_LIBRARY swresample REQUIRED) # editing studio: sound conversion
target_include_directories(studiospace PRIVATE ${FFMPEG_INCLUDE_DIR})
target_link_libraries(studiospace PRIVATE ${AVFORMAT_LIBRARY} ${AVCODEC_LIBRARY} ${SWSCALE_LIBRARY} ${SWRESAMPLE_LIBRARY}
  ${AVUTIL_LIBRARY})

if(APPLE)
  set_source_files_properties(resources/StudioSpace.icns PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
  target_sources(studiospace PRIVATE resources/StudioSpace.icns)
  set_target_properties(studiospace PROPERTIES MACOSX_BUNDLE ON OUTPUT_NAME "StudioSpace"
    MACOSX_BUNDLE_INFO_PLIST "${CMAKE_SOURCE_DIR}/resources/Info.plist.in"
    INSTALL_RPATH "@executable_path/../Frameworks" BUILD_WITH_INSTALL_RPATH OFF)
  target_link_libraries(studiospace PRIVATE "-framework AppKit" "-framework CoreAudio" "-framework AudioToolbox"
    "-framework CoreFoundation" "-framework Carbon" "-framework AVFoundation" "-framework CoreMedia"
    "-framework CoreMediaIO" "-framework IOKit")
  set_source_files_properties(src/core/platform_mac.mm PROPERTIES COMPILE_FLAGS "-fobjc-arc")
elseif(WIN32)
  target_sources(studiospace PRIVATE resources/studiospace.rc)
  set_target_properties(studiospace PROPERTIES WIN32_EXECUTABLE ON OUTPUT_NAME "StudioSpace")
  target_link_libraries(studiospace PRIVATE setupapi)
else()
  find_package(X11 REQUIRED)
  target_link_libraries(studiospace PRIVATE X11::X11)
endif()

install(TARGETS studiospace BUNDLE DESTINATION . RUNTIME DESTINATION bin)
