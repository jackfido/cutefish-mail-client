# Cutefish Mail

Cliente de correo nativo para Cutefish, escrito sobre `cutefish-toolkit`
(C++20, Wayland, Skia). Estado actual: interfaz de tres paneles con datos de prueba.

## Compilar

1. Compila e instala el toolkit (una sola vez):

   ```shell
   cd cutefish-toolkit
   scripts/fetch-skia.sh
   mkdir build && cd build
   cmake .. -DCMAKE_INSTALL_PREFIX=$HOME/.local
   make -j$(nproc)
   make install
   ```

2. Compila el correo:

   ```shell
   cd cutefish-mail
   cmake -B build -DCMAKE_PREFIX_PATH=$HOME/.local
   cmake --build build -j$(nproc)
   ./build/cutefish-mail          # o con --dark
   ```

Debe ejecutarse dentro de una sesion de cutefish-compositor (Wayland).

## IDE

Usa VS Code (clangd + CMake Tools), CLion o KDevelop. El proyecto genera
`compile_commands.json` en `build/`.

## Estructura

- `src/mail_data.h`    modelo y datos de prueba
- `src/sidebar.h`      panel de buzones
- `src/message_list.h` busqueda + lista de mensajes
- `src/reader.h`       lector de mensaje
- `src/main.cpp`       ventana y composicion

## Siguientes pasos

1. Cliente IMAP (sockets + TLS) en un hilo, publicando resultados con `EventLoop::post`.
2. Cache SQLite, reemplazando `sampleMailboxes()`.
3. Composer y envio SMTP; contrasenas con libsecret.
4. OAuth2 para Gmail/Outlook.
