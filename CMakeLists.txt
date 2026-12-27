cmake_minimum_required(VERSION 3.22)

include(cmake/SelectCompiler.cmake)

project(usb-swiss-knife
  VERSION 1.0.0
  HOMEPAGE_URL "https://github.com/thierryg/usb-swiss-knife"
  DESCRIPTION "Toolbox for USB devices: inventory, storage, media, telephones, security and forensics"
  LANGUAGES CXX)

option(USK_BUILD_TESTS "Build the unit, GUI and script tests" ON)
option(USK_WARNINGS_AS_ERRORS "Treat compiler warnings as errors" OFF)
option(USK_SANITIZERS "Enable AddressSanitizer and UndefinedBehaviorSanitizer" OFF)
option(USK_COVERAGE "Instrument the code for gcov/lcov" OFF)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

include(GNUInstallDirs)
include(CheckCXXSourceCompiles)

set(CMAKE_REQUIRED_FLAGS "${CMAKE_CXX23_STANDARD_COMPILE_OPTION}")
check_cxx_source_compiles("
  #include <expected>
  int main() { std::expected<int, int> v = 0; return *v; }" USK_HAS_EXPECTED)
unset(CMAKE_REQUIRED_FLAGS)
if(NOT USK_HAS_EXPECTED)
  message(FATAL_ERROR
    "The C++ compiler does not provide std::expected. Use GCC 12 or later "
    "(for example: cmake -DCMAKE_CXX_COMPILER=g++-12).")
endif()

find_package(Qt6 6.2 REQUIRED COMPONENTS Core DBus Gui Widgets Network Svg LinguistTools)
find_package(LibArchive REQUIRED)
find_package(OpenSSL REQUIRED COMPONENTS Crypto)
find_package(Threads REQUIRED)
find_package(PkgConfig REQUIRED)
pkg_check_modules(UDEV REQUIRED IMPORTED_TARGET libudev)

set(USK_HELPER_PATH ${CMAKE_INSTALL_FULL_LIBEXECDIR}/usb-swiss-knife-helper)

add_library(usk_options INTERFACE)
target_compile_options(usk_options INTERFACE
  -Wall -Wextra -Wpedantic -Wshadow -Wconversion -Wnon-virtual-dtor -Woverloaded-virtual
  -Wno-missing-field-initializers
  $<$<BOOL:${USK_WARNINGS_AS_ERRORS}>:-Werror>
  $<$<BOOL:${USK_SANITIZERS}>:-fsanitize=address,undefined -fno-omit-frame-pointer>
  $<$<BOOL:${USK_COVERAGE}>:--coverage -O0>
  -fstack-protector-strong)
target_compile_definitions(usk_options INTERFACE
  USK_VERSION="${PROJECT_VERSION}" USK_HOMEPAGE="${PROJECT_HOMEPAGE_URL}" USK_HELPER_PATH="${USK_HELPER_PATH}" QT_NO_CAST_TO_ASCII
  $<$<AND:$<CONFIG:Release>,$<NOT:$<BOOL:${USK_SANITIZERS}>>>:_FORTIFY_SOURCE=2>)
target_link_options(usk_options INTERFACE
  -Wl,-z,relro,-z,now
  $<$<BOOL:${USK_SANITIZERS}>:-fsanitize=address,undefined>
  $<$<BOOL:${USK_COVERAGE}>:--coverage>)

add_subdirectory(src)

if(USK_BUILD_TESTS)
  enable_testing()
  add_subdirectory(tests)
endif()

install(FILES data/usb-swiss-knife.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
install(FILES data/icons/usb-swiss-knife.svg
  DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps)
install(FILES data/io.github.thierryg.usb-swiss-knife.metainfo.xml
  DESTINATION ${CMAKE_INSTALL_DATADIR}/metainfo)
install(FILES LICENSE README.md DESTINATION ${CMAKE_INSTALL_DATADIR}/doc/usb-swiss-knife)

# polkit only reads this directory, so the path does not depend on the prefix.
configure_file(data/integration/io.github.thierryg.usbswissknife.policy.in
  ${CMAKE_BINARY_DIR}/integration/io.github.thierryg.usbswissknife.policy @ONLY)
install(FILES ${CMAKE_BINARY_DIR}/integration/io.github.thierryg.usbswissknife.policy
  DESTINATION /usr/share/polkit-1/actions)
