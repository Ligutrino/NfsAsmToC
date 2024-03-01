cmake_minimum_required(VERSION 3.16)
project(NfsAsmToC)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

set(CMAKE_AUTORCC ON)

find_package(Qt6 COMPONENTS Core REQUIRED)

add_executable(${PROJECT_NAME}
    Consts.cpp
    Consts.hpp
    Instruction.cpp
    Instruction.hpp
    Utils.cpp
    Utils.hpp
    NfsAsmToC.cpp
    NfsAsmToC.qrc
)

target_link_libraries(${PROJECT_NAME}
    PRIVATE
    Qt::Core
)
