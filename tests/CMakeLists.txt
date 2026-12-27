# GoogleTest and GoogleMock: installed package, distribution sources, then download.
find_package(GTest QUIET)
if(NOT TARGET GTest::gmock)
  if(EXISTS /usr/src/googletest/CMakeLists.txt)
    set(INSTALL_GTEST OFF CACHE BOOL "" FORCE)
    add_subdirectory(/usr/src/googletest ${CMAKE_BINARY_DIR}/googletest EXCLUDE_FROM_ALL)
  else()
    include(FetchContent)
    set(INSTALL_GTEST OFF CACHE BOOL "" FORCE)
    FetchContent_Declare(googletest
      URL https://github.com/google/googletest/archive/refs/tags/v1.14.0.tar.gz)
    FetchContent_MakeAvailable(googletest)
  endif()
  set(USK_GMOCK gmock)
else()
  set(USK_GMOCK GTest::gmock)
endif()

find_package(Qt6 REQUIRED COMPONENTS Test)

add_library(usk_fakes STATIC support/Fakes.cpp support/Fakes.h)
target_include_directories(usk_fakes PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_definitions(usk_fakes PUBLIC
  USK_FAKE_HELPER="${CMAKE_CURRENT_SOURCE_DIR}/support/fake_helper.py")
target_link_libraries(usk_fakes PUBLIC usk_core ${USK_GMOCK})

# A test suite can be cut in parts that run at the same time.
function(usk_add_test name)
  cmake_parse_arguments(ARG "" "SHARDS" "SOURCES;LIBRARIES" ${ARGN})
  if(NOT ARG_SHARDS)
    set(ARG_SHARDS 1)
  endif()
  add_executable(${name} ${ARG_SOURCES})
  target_link_libraries(${name} PRIVATE usk_fakes ${ARG_LIBRARIES})
  math(EXPR last "${ARG_SHARDS} - 1")
  foreach(shard RANGE ${last})
    add_test(NAME ${name}.${shard} COMMAND ${name} --gtest_brief=1)
    set_tests_properties(${name}.${shard} PROPERTIES TIMEOUT 60
      ENVIRONMENT "QT_QPA_PLATFORM=offscreen;GTEST_TOTAL_SHARDS=${ARG_SHARDS};GTEST_SHARD_INDEX=${shard}")
  endforeach()
endfunction()

foreach(suite common usb storage executor blockio media devices forensics security)
  usk_add_test(test_${suite} SOURCES unit/test_${suite}.cpp support/main.cpp)
endforeach()
target_link_libraries(test_blockio PRIVATE LibArchive::LibArchive)
target_link_libraries(test_devices PRIVATE util)

usk_add_test(test_gui SHARDS 4 SOURCES gui/test_gui.cpp gui/main.cpp LIBRARIES usk_gui Qt6::Test)

# Images of the documentation: "make screenshots".
add_executable(screenshots EXCLUDE_FROM_ALL gui/screenshots.cpp)
target_link_libraries(screenshots PRIVATE usk_gui usk_fakes Qt6::Test)

add_test(NAME cli COMMAND bash ${CMAKE_CURRENT_SOURCE_DIR}/scripts/test_cli.sh $<TARGET_FILE:usb-swiss-knife-cli>)
add_test(NAME scripts COMMAND bash ${CMAKE_CURRENT_SOURCE_DIR}/scripts/test_scripts.sh ${PROJECT_SOURCE_DIR})
find_package(Python3 COMPONENTS Interpreter)
if(Python3_FOUND)
  add_test(NAME translations COMMAND ${Python3_EXECUTABLE} ${PROJECT_SOURCE_DIR}/tools/translations.py check)
endif()
