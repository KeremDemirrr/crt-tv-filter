cmake_minimum_required(VERSION 3.16)
project(crt CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

find_package(PkgConfig REQUIRED)
pkg_check_modules(DEPS REQUIRED gtk+-3.0 x11 xcomposite xdamage xfixes xext xrandr gl)
# Tepsi simgesi (AppIndicator) çalışma anında dlopen ile yüklenir: derlemede gerekmez

# Ortak shader çekirdeği C++ dizgesine gömülür (GNOME eklentisi aynı dosyayı kullanır)
file(READ ${CMAKE_SOURCE_DIR}/shared/crt_core.glsl CRT_CORE)
configure_file(${CMAKE_SOURCE_DIR}/src/shader_core.h.in ${CMAKE_BINARY_DIR}/gen/shader_core.h @ONLY)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${CMAKE_SOURCE_DIR}/shared/crt_core.glsl)

add_executable(crt
  src/main.cpp src/settings_ui.cpp src/tray.cpp src/x11_backend.cpp src/hyprland_backend.cpp)
target_include_directories(crt PRIVATE ${CMAKE_BINARY_DIR}/gen ${DEPS_INCLUDE_DIRS})
target_compile_options(crt PRIVATE ${DEPS_CFLAGS_OTHER} -Wall -Wno-unused-parameter)
target_link_libraries(crt PRIVATE ${DEPS_LIBRARIES} pthread)
target_link_directories(crt PRIVATE ${DEPS_LIBRARY_DIRS})
target_link_libraries(crt PRIVATE ${CMAKE_DL_LIBS})

install(TARGETS crt DESTINATION bin)
