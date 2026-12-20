cmake_minimum_required(VERSION 3.22)

project(cutefish-mail
    VERSION 0.1
    DESCRIPTION "Cliente de correo nativo para Cutefish"
    LANGUAGES CXX
)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON) # para clangd / el IDE

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

# Requiere el toolkit compilado e instalado (cmake --install), o pasa
# -DCMAKE_PREFIX_PATH=/ruta/donde/lo/instalaste
find_package(CutefishToolkit REQUIRED)

add_executable(cutefish-mail
    src/main.cpp
)
target_link_libraries(cutefish-mail PRIVATE Cutefish::Toolkit)

install(TARGETS cutefish-mail RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
