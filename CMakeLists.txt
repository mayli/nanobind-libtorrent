cmake_minimum_required(VERSION 3.28)
project(nanobind_libtorrent LANGUAGES CXX)

find_package(Python 3.10 REQUIRED COMPONENTS Interpreter Development.Module)
execute_process(
    COMMAND "${Python_EXECUTABLE}" -m nanobind --cmake_dir
    OUTPUT_VARIABLE nanobind_ROOT
    OUTPUT_STRIP_TRAILING_WHITESPACE
    COMMAND_ERROR_IS_FATAL ANY
)
find_package(nanobind CONFIG REQUIRED)

include(FetchContent)
set(BUILD_SHARED_LIBS OFF)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
# libtorrent v1.2.20
FetchContent_Declare(libtorrent
    URL https://codeload.github.com/arvidn/libtorrent/tar.gz/2e537ee7afcfa92d02862d81c53db2a363bfdd1e
    URL_HASH SHA256=f55516f86b211cd3ccd7e6549068934cffce8e050574f2c19e02b04f9fa0879f
    EXCLUDE_FROM_ALL
)
FetchContent_MakeAvailable(libtorrent)

nanobind_add_module(libtorrent
    src/module.cpp
    src/bencode.cpp
    src/session.cpp
    src/torrent.cpp
    src/torrent_handle.cpp
    src/alerts.cpp
    src/misc.cpp
)
target_link_libraries(libtorrent PRIVATE torrent-rasterbar)
install(TARGETS libtorrent LIBRARY DESTINATION . RUNTIME DESTINATION .)
