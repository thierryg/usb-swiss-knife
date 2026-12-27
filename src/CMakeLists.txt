# Domain, access to the hardware, storage engine, forensics. No dependency on the interface.
file(GLOB_RECURSE USK_CORE_SOURCES CONFIGURE_DEPENDS core/*.cpp core/*.h)
add_library(usk_core STATIC ${USK_CORE_SOURCES})
target_include_directories(usk_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(usk_core PUBLIC Qt6::Core Qt6::Gui Qt6::DBus usk_options
  PRIVATE LibArchive::LibArchive OpenSSL::Crypto PkgConfig::UDEV)
target_precompile_headers(usk_core PRIVATE <QtCore> <expected> <memory>)

# The only program that runs as root.
add_executable(usb-swiss-knife-helper helper/main.cpp)
target_link_libraries(usb-swiss-knife-helper PRIVATE usk_core Threads::Threads)

add_executable(usb-swiss-knife-cli cli/main.cpp)
target_link_libraries(usb-swiss-knife-cli PRIVATE usk_core)

# Graphical interface. The translations and the icons are compiled into it.
file(GLOB USK_TRANSLATIONS CONFIGURE_DEPENDS ${CMAKE_SOURCE_DIR}/translations/*.ts)
set(USK_QM_ENTRIES "")
foreach(translation ${USK_TRANSLATIONS})
  get_filename_component(name ${translation} NAME_WE)
  string(APPEND USK_QM_ENTRIES
    "    <file alias=\"${name}.qm\">${CMAKE_CURRENT_BINARY_DIR}/${name}.qm</file>\n")
endforeach()
file(CONFIGURE OUTPUT translations.qrc CONTENT
  "<RCC>\n  <qresource prefix=\"/i18n\">\n@USK_QM_ENTRIES@  </qresource>\n</RCC>\n" @ONLY)
qt_add_translation(USK_QM_FILES ${USK_TRANSLATIONS} OPTIONS -silent)

file(GLOB_RECURSE USK_GUI_SOURCES CONFIGURE_DEPENDS gui/*.cpp gui/*.h)
add_library(usk_gui STATIC ${USK_GUI_SOURCES} ${USK_QM_FILES}
  ${CMAKE_CURRENT_BINARY_DIR}/translations.qrc ${CMAKE_SOURCE_DIR}/data/resources.qrc)
target_link_libraries(usk_gui PUBLIC usk_core Qt6::Widgets Qt6::Svg Qt6::Network)
target_precompile_headers(usk_gui PRIVATE <QtCore> <QtWidgets> <expected> <memory>)

add_executable(usb-swiss-knife app/main.cpp)
target_link_libraries(usb-swiss-knife PRIVATE usk_gui)

install(TARGETS usb-swiss-knife usb-swiss-knife-cli DESTINATION ${CMAKE_INSTALL_BINDIR})
install(TARGETS usb-swiss-knife-helper DESTINATION ${CMAKE_INSTALL_LIBEXECDIR})
