cmake_minimum_required(VERSION 3.15)
project(BeatLock LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# ---- Tes engine + OSC (bisa dijalankan di OS apa pun, tanpa SDK) -------------------------
add_executable(test_engine tests/test_engine.cpp)
add_executable(test_osc tests/test_osc.cpp)
add_executable(test_ui tests/test_ui.cpp)
target_include_directories(test_ui PRIVATE src tests)
add_executable(test_settings tests/test_settings.cpp)
target_include_directories(test_settings PRIVATE src tests)
if(WIN32)
  target_link_libraries(test_osc PRIVATE ws2_32)
endif()
enable_testing()
add_test(NAME engine COMMAND test_engine)
add_test(NAME ui COMMAND test_ui ${CMAKE_CURRENT_BINARY_DIR})
add_test(NAME settings COMMAND test_settings ${CMAKE_CURRENT_BINARY_DIR})
if(NOT WIN32)
  add_test(NAME osc COMMAND test_osc)
endif()

# ---- Plugin FFGL (hanya Windows) ---------------------------------------------------------
# Butuh FFGL SDK dari Resolume:  git clone https://github.com/resolume/ffgl
#   cmake -B build -DFFGL_SDK_DIR=C:/path/ke/ffgl
if(WIN32)
  set(FFGL_SDK_DIR "" CACHE PATH "Folder root FFGL SDK (berisi source/lib/ffgl)")
  if(NOT FFGL_SDK_DIR)
    message(STATUS "FFGL_SDK_DIR belum diisi: plugin BeatLock.dll tidak dibangun (tes tetap dibangun).")
  else()
    file(GLOB FFGL_SRC
      ${FFGL_SDK_DIR}/source/lib/ffgl/*.cpp
      ${FFGL_SDK_DIR}/source/lib/ffglex/*.cpp)

    add_library(BeatLock SHARED src/BeatLockPlugin.cpp ${FFGL_SRC})
    target_include_directories(BeatLock PRIVATE
      src
      ${FFGL_SDK_DIR}/source/lib
      ${FFGL_SDK_DIR}/source/lib/ffgl
      ${FFGL_SDK_DIR}/source/lib/ffglex)
    target_compile_definitions(BeatLock PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN _USE_MATH_DEFINES)
    target_link_libraries(BeatLock PRIVATE opengl32 ws2_32 ole32)
    # GLEW statis dari FFGL SDK di-link dengan runtime /MT (LIBCMT), sedangkan plugin memakai
    # /MD. Tanpa ini muncul LNK4098. Aman: runtime yang dipakai tetap /MD.
    if(MSVC)
      target_link_options(BeatLock PRIVATE /NODEFAULTLIB:LIBCMT)
    endif()
    set_target_properties(BeatLock PROPERTIES PREFIX "" OUTPUT_NAME "BeatLock")
  endif()
endif()

# ---- Ableton Link: tes bridge (semua OS) + BeatLockLink.exe (Windows) ----------------------
# Butuh Link SDK:  git clone --recursive https://github.com/Ableton/link
#   cmake -B build -DBEATLOCK_LINK_DIR=C:/path/ke/link
# Catatan lisensi: Link SDK berlisensi GPL v2+ (atau lisensi komersial dari Ableton).
set(BEATLOCK_LINK_DIR "" CACHE PATH "Folder root Ableton Link SDK (berisi AbletonLinkConfig.cmake)")
if(BEATLOCK_LINK_DIR)
  include(${BEATLOCK_LINK_DIR}/AbletonLinkConfig.cmake)

  add_executable(test_link tests/test_link.cpp)
  target_include_directories(test_link PRIVATE src)
  target_link_libraries(test_link PRIVATE Ableton::Link)
  link_pin_win32_winnt(test_link)
  if(WIN32)
    target_link_libraries(test_link PRIVATE ws2_32 iphlpapi winmm)
    target_compile_definitions(test_link PRIVATE NOMINMAX)
  endif()
  add_test(NAME link COMMAND test_link)

  if(WIN32)
    add_executable(BeatLockLink WIN32 src/BeatLockLink.cpp)
    target_include_directories(BeatLockLink PRIVATE src)
    target_link_libraries(BeatLockLink PRIVATE Ableton::Link ws2_32 iphlpapi winmm ole32 gdiplus gdi32 user32)
    target_compile_definitions(BeatLockLink PRIVATE NOMINMAX _USE_MATH_DEFINES)
    link_pin_win32_winnt(BeatLockLink)
    # Runtime statis: EXE jalan tanpa Visual C++ Redistributable.
    set_property(TARGET BeatLockLink PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded")
  endif()
endif()
