cmake_minimum_required(VERSION 3.22)

project(cutefish-mail
    VERSION 0.14
    DESCRIPTION "Cliente de correo nativo para Cutefish"
    LANGUAGES CXX
)

include(GNUInstallDirs)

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
    core/html.cpp
    core/log.cpp
    core/i18n.cpp
    core/i18n_es.cpp
    core/relaunch.cpp
    core/imap.cpp
    core/pop3.cpp
    core/smtp.cpp
    core/database.cpp
    core/account.cpp
    core/service.cpp
)
target_include_directories(mailcore PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/core)
target_compile_options(mailcore PRIVATE -Wall -Wextra -Wno-missing-field-initializers)
target_link_libraries(mailcore PUBLIC
    OpenSSL::SSL OpenSSL::Crypto SQLite::SQLite3 PkgConfig::LIBSECRET Threads::Threads)

# --- traducciones: todo tr("...") del codigo debe tener su version en espanol ---------
find_package(Python3 COMPONENTS Interpreter)
if(Python3_FOUND)
    enable_testing()
    add_test(NAME translations
             COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tools/check_translations.py
             WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR})
    # todo icono "mail-..." usado en el codigo debe existir en src/glyphs.cpp
    add_test(NAME glyphs
             COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tools/check_glyphs.py
             WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR})
endif()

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

    # Visor HTML: usa cutefish-webkit si esta instalado (pkg-config). Sin el, el
    # correo HTML se muestra como texto.
    set(CUTEFISH_MAIL_WITH_WEBKIT AUTO CACHE STRING "Visor HTML con cutefish-webkit: AUTO, ON u OFF")
    set_property(CACHE CUTEFISH_MAIL_WITH_WEBKIT PROPERTY STRINGS AUTO ON OFF)
    set(_mail_webkit OFF)
    if(NOT CUTEFISH_MAIL_WITH_WEBKIT STREQUAL "OFF")
        pkg_check_modules(CUTEFISH_WEBKIT IMPORTED_TARGET cutefish-webkit)
        if(CUTEFISH_WEBKIT_FOUND)
            set(_mail_webkit ON)
            message(STATUS "cutefish-webkit ${CUTEFISH_WEBKIT_VERSION}: el HTML se mostrara con WebKit")
        elseif(CUTEFISH_MAIL_WITH_WEBKIT STREQUAL "ON")
            message(FATAL_ERROR "cutefish-webkit no encontrado (CUTEFISH_MAIL_WITH_WEBKIT=ON)")
        else()
            message(STATUS "cutefish-webkit no encontrado: el HTML se mostrara como texto")
        endif()
    endif()

    add_executable(cutefish-mail
        src/main.cpp
        src/app_controller.cpp
        src/glyphs.cpp
    )
    target_include_directories(cutefish-mail PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(cutefish-mail PRIVATE mailcore Cutefish::Toolkit)
    # simbolos exportados: el rastreo de fallos muestra nombres de funcion en lugar de direcciones
    set_target_properties(cutefish-mail PROPERTIES ENABLE_EXPORTS ON)
    target_compile_options(cutefish-mail PRIVATE -g1 -fno-omit-frame-pointer)

    if(_mail_webkit)
        pkg_check_modules(GLIB REQUIRED IMPORTED_TARGET glib-2.0)
        target_sources(cutefish-mail PRIVATE src/html_view.cpp src/glib_bridge.cpp)
        target_compile_definitions(cutefish-mail PRIVATE CUTEFISH_MAIL_WEBKIT=1)
        target_include_directories(cutefish-mail PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
        target_link_libraries(cutefish-mail PRIVATE PkgConfig::CUTEFISH_WEBKIT PkgConfig::GLIB)

        if(CUTEFISH_MAIL_BUILD_TESTS)
            add_executable(glib_bridge_test tests/glib_bridge_test.cpp src/glib_bridge.cpp)
            target_include_directories(glib_bridge_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
            target_link_libraries(glib_bridge_test PRIVATE Cutefish::Toolkit PkgConfig::GLIB)
            add_test(NAME glib_bridge COMMAND glib_bridge_test)
        endif()
    endif()

    install(TARGETS cutefish-mail RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
    # El .desktop se genera con la ruta ABSOLUTA del ejecutable instalado (Exec=<prefijo>/bin/cutefish-mail),
    # asi el lanzador funciona aunque ~/.local/bin no este en el PATH de la sesion.
    configure_file(data/cutefish-mail.desktop.in ${CMAKE_CURRENT_BINARY_DIR}/cutefish-mail.desktop @ONLY)
    install(FILES ${CMAKE_CURRENT_BINARY_DIR}/cutefish-mail.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
    # icono (buzon con pecesito) en el tema hicolor, todos los tamanos
    install(DIRECTORY data/icons/hicolor DESTINATION ${CMAKE_INSTALL_DATADIR}/icons)

    set(CPACK_GENERATOR "DEB")
    set(CPACK_PACKAGE_NAME "cutefish-mail")
    set(CPACK_PACKAGE_VERSION "${PROJECT_VERSION}")
    set(CPACK_PACKAGE_CONTACT "JAcKFiDo <alfdelgadomtz@gmail.com>")
    set(CPACK_PACKAGE_DESCRIPTION_SUMMARY
        "Cutefish native simple email client"
    )
    set(CPACK_PACKAGING_INSTALL_PREFIX "/usr")


    set(CPACK_DEBIAN_PACKAGE_MAINTAINER "JAcKFiDo <alfdelgadomtz@gmail.com>")
    set(CPACK_DEBIAN_PACKAGE_SECTION "mail")
    set(CPACK_DEBIAN_PACKAGE_SHLIBDEPS ON)

    include(CPack)

endif()
