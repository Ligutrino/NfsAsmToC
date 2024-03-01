cmake_minimum_required(VERSION 3.16)
project(Code1Test)

set(CMAKE_CXX_STANDARD 14)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_executable(${PROJECT_NAME}
    "main.cpp"
)

target_compile_options(${PROJECT_NAME}
    PRIVATE
    -Wextra
    -fno-exceptions
    -fno-rtti
    # -fsanitize=address
    -m32
)
target_link_options(${PROJECT_NAME}
    PRIVATE
    # -fsanitize=address
    -m32
)
