cmake_minimum_required(VERSION 3.22)

project(cutefish-mail
    VERSION 0.2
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

option(CUTEFISH_MAIL_BUILD_APP "Compilar la interfaz (requiere cutefish-toolkit)" ON)
option(CUTEFISH_MAIL_BUILD_TESTS "Compilar las pruebas de la capa core" ON)

find_package(PkgConfig REQUIRED)
find_package(OpenSSL REQUIRED)
find_package(SQLite3 REQUIRED)
find_package(Threads REQUIRED)
pkg_check_modules(LIBSECRET REQUIRED IMPORTED_TARGET libsecret-1)

# --- capa core: IMAP, SMTP, MIME, SQLite, llavero (sin dependencias de UI) ---
add_library(mailcore STATIC
    core/net.cpp
    core/mime.cpp
    core/imap.cpp
    core/smtp.cpp
    core/database.cpp
    core/account.cpp
    core/service.cpp
)
target_include_directories(mailcore PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/core)
target_compile_options(mailcore PRIVATE -Wall -Wextra -Wno-missing-field-initializers)
target_link_libraries(mailcore PUBLIC
    OpenSSL::SSL OpenSSL::Crypto SQLite::SQLite3 PkgConfig::LIBSECRET Threads::Threads)

# --- pruebas -------------------------------------------------------------------
if(CUTEFISH_MAIL_BUILD_TESTS)
    enable_testing()
    add_executable(core_test tests/core_test.cpp)
    target_link_libraries(core_test PRIVATE mailcore)
    add_test(NAME core_unit COMMAND core_test)
endif()

# --- aplicacion ------------------------------------------------------------------
if(CUTEFISH_MAIL_BUILD_APP)
    find_package(CutefishToolkit REQUIRED)

    add_executable(cutefish-mail
        src/main.cpp
        src/app_controller.cpp
    )
    target_include_directories(cutefish-mail PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(cutefish-mail PRIVATE mailcore Cutefish::Toolkit)

    install(TARGETS cutefish-mail RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
    install(FILES data/cutefish-mail.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
endif()
