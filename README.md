# Cutefish Mail

Cliente de correo nativo para Cutefish, sobre `cutefish-toolkit` (C++20, Wayland, Skia).

## Arquitectura

```
core/   (sin dependencias de UI; se prueba aparte)
  net        sockets + TLS (OpenSSL), STARTTLS, verificacion de certificado y hostname
  mime       parseo/construccion RFC 5322/2047/2231, multipart, adjuntos, HTML->texto
  imap       cliente IMAP: LIST, SELECT, FETCH, STORE, MOVE/COPY, EXPUNGE, APPEND, UTF-7
  smtp       envio con STARTTLS/TLS, AUTH PLAIN/LOGIN, dot-stuffing
  database   cache SQLite (carpetas, cabeceras, cuerpos, adjuntos, banderas)
  account    cuentas (~/.config/cutefish/mail/accounts.conf, modo 0600) + llavero libsecret
  service    hilo de trabajo: sincronizacion, cuerpo, banderas, borrar, enviar, probar conexion
src/    (interfaz con cutefish-toolkit)
  app_controller   une core con la UI
  mail_app         ventana principal, menu de aplicacion, atajos, ventanas de redaccion
  sidebar / message_list / reader / compose_window / account_dialog
tests/  core_test (unitarias + integracion contra un servidor IMAP/SMTP real)
```

Las contrasenas **nunca** se guardan en disco: van al llavero (libsecret).
La app se niega a enviar la contrasena por una conexion sin cifrar salvo que
lo actives expresamente en la cuenta.

## Dependencias

Toolkit de Cutefish compilado e instalado, mas: `libssl-dev libsqlite3-dev libsecret-1-dev cmake pkg-config`.

## Compilar

```shell
# 1) toolkit (una vez)
cd cutefish-toolkit && scripts/fetch-skia.sh
cmake -B build -DCMAKE_INSTALL_PREFIX=$HOME/.local && cmake --build build -j$(nproc)
cmake --install build

# 2) correo
cd cutefish-mail
cmake -B build -DCMAKE_PREFIX_PATH=$HOME/.local
cmake --build build -j$(nproc)
./build/cutefish-mail          # --dark para tema oscuro
```

Solo la capa core y sus pruebas (sin toolkit):

```shell
cmake -B build -DCUTEFISH_MAIL_BUILD_APP=OFF && cmake --build build && ctest --test-dir build
```

## Configuracion y uso

- Primer arranque: se abre **Anadir cuenta**. Al escribir el correo se rellenan los servidores de Gmail/Outlook/iCloud/Yahoo; para otros dominios se propone `imap.dominio` / `smtp.dominio`.
- **Probar conexion** valida IMAP y SMTP sin guardar nada.
- Menu **Correo**: anadir cuenta, ajustes de la cuenta actual (servidores, puertos, seguridad, firma, certificados). Menu **Buzon** y **Mensaje**: acciones con atajos.
- Atajos: Ctrl+N nuevo, F5 actualizar, Ctrl+R responder, Ctrl+Shift+R responder a todos, Ctrl+Shift+F reenviar, Ctrl+Shift+U leido/no leido, Ctrl+Shift+L destacar, Supr eliminar, Ctrl+Enter enviar (en la redaccion).
- Clic derecho sobre un mensaje: menu contextual.
- Eliminar manda a la Papelera; desde la Papelera borra definitivamente (con confirmacion).
- Sincroniza al abrir y cada 3 minutos.

## Pruebas de integracion

`core_test` ejecuta, ademas de las unitarias, un recorrido completo si defines
`MAILTEST_HOST` (IMAP en 11993 TLS y 1143 STARTTLS, SMTP en 2525; cuenta `tester`/`secret`).
Se verifico con Dovecot 2.3 y un servidor SMTP de prueba.

## Limitaciones conocidas

- **Gmail/Outlook/Yahoo/iCloud**: hoy requieren contrasena de aplicacion. OAuth2 no esta implementado.
- El cuerpo se muestra como **texto**; el HTML se convierte a texto (el toolkit no trae visor web). Las imagenes remotas no se cargan nunca.
- Sin IMAP IDLE (se hace polling), sin hilos de conversacion, sin autocompletado de contactos, sin borradores automaticos, sin notificaciones de escritorio.
- Al reenviar no se reenvian los adjuntos originales.
- Por carpeta se descargan las cabeceras de los ultimos 200 mensajes (configurable por cuenta: `syncWindow`) y se listan hasta 1000.
- La UI se reviso contra los headers reales del toolkit pero **no se ha ejecutado** en un escritorio Cutefish; espera ajustes de layout.
