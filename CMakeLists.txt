cmake_minimum_required(VERSION 3.20)
project(QtSyntaxEditor LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)

find_package(Qt6 REQUIRED COMPONENTS Widgets)

add_executable(QtSyntaxEditor
    main.cpp
    syntax_settings.h
    highlighter.h
    resources.qrc
)

target_link_libraries(QtSyntaxEditor PRIVATE Qt6::Widgets)

configure_file(${CMAKE_CURRENT_SOURCE_DIR}/settings.xml
               ${CMAKE_CURRENT_BINARY_DIR}/settings.xml COPYONLY)
