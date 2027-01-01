# Cutefish Mail

Un cliente de correo nativo, al estilo macOS, para el escritorio **Cutefish**, construido sobre `cutefish-toolkit`
(C++20, Wayland, Skia). Habla IMAP, POP3 y SMTP, cachea el correo en SQLite, guarda las contraseñas en el llavero
del sistema, muestra el correo HTML mediante `cutefish-webkit`, y se distribuye en inglés (predeterminado) y español.

> Versión en inglés: [README.md](README.md). El [historial de versiones](#historial-de-versiones) del final lista,
> en orden, lo que añadió o corrigió cada release.

## Contenido

1. [Características](#características)
2. [Arquitectura](#arquitectura)
3. [Instalación](#instalación)
4. [Compilar desde el código fuente](#compilar-desde-el-código-fuente)
5. [Uso](#uso)
6. [Pruebas](#pruebas)
7. [Solución de problemas](#solución-de-problemas)
8. [Limitaciones conocidas](#limitaciones-conocidas)
9. [Historial de versiones](#historial-de-versiones)
10. [Capturas de pantalla](#capturas-de-pantalla)

## Características

- **Aspecto de Mail de macOS**: ventana translúcida con barra lateral desenfocada, barra lateral por secciones
  (Favoritos + una sección por cuenta), buzones unificados (Todas las bandejas de entrada, Marcados, Todos los
  borradores, Todos los enviados), filas de mensaje de cuatro líneas con vistas previas, cabecera con avatar,
  barra de herramientas de iconos con tooltips y búsqueda.
- **IMAP y POP3** (SSL/TLS o STARTTLS), **SMTP** con PLAIN/LOGIN negociado según lo que anuncia el servidor.
- Varias cuentas, firmas, adjuntos, responder / responder a todos / reenviar, marcas, leído/no leído,
  eliminar a la papelera, búsqueda.
- **Correo HTML** renderizado con `cutefish-webkit`, saneado: sin JavaScript, sin contenido remoto hasta que lo
  permitas, imágenes en línea, los enlaces nunca navegan por sí solos.
- Contraseñas en el llavero (libsecret), nunca en disco (existe una alternativa explícita y opt-in en archivo
  para escritorios sin llavero).
- Inglés predeterminado, español incluido; cambio de idioma en **Configuración…** (Ctrl+,).
- Diagnóstico: registro de conexión, `--debug`, trazas de pila automáticas ante fallos.

## Arquitectura

```
core/   sin dependencias de UI; se prueba por separado
  net        sockets TCP + TLS (OpenSSL), STARTTLS, verificación de certificado y de nombre de host, alternativas de paquetes de CA
  mime       análisis y construcción RFC 5322/2047/2231, multipart, adjuntos, HTML→texto, vistas previas, saneado UTF-8
  html       saneador de HTML para el visor (CSP, sin scripts, contenido remoto bloqueado, imágenes cid: en línea)
  imap       cliente IMAP: LIST, SELECT, FETCH (cabeceras + vista previa), STORE, MOVE/COPY, EXPUNGE, APPEND, UTF-7 modificado
  pop3       cliente POP3: CAPA, STLS, UIDL, RETR, DELE
  smtp       cliente SMTP: STARTTLS/TLS, AUTH PLAIN/LOGIN, dot-stuffing
  database   caché SQLite: carpetas, cabeceras, cuerpos, vistas previas, adjuntos, correo local POP3; consultas entre cuentas
  account    archivo de cuentas (~/.config/cutefish/mail/accounts.conf, modo 0600) + almacenes de secretos en llavero / archivo
  service    hilo trabajador: sincronización, cuerpos, marcas, borrado, envío, pruebas de conexión (rutas IMAP y POP3)
  i18n       tr() con cadenas fuente en inglés y catálogo español; ajuste de idioma guardado
  log        registro de diagnóstico + manejador de fallos con trazas de pila
src/    UI (cutefish-toolkit)
  app_controller   pegamento entre core y UI: vista actual, entradas de la barra lateral, refresco entre cuentas
  mail_app         ventana, menús, atajos, diálogos, ventanas de redacción, apertura de enlaces, aviso de reinicio
  sidebar / message_list / reader / panes     las tres columnas y piezas compartidas (paneles opacos, bandas de 52 px, avatar)
  compose_window / account_dialog / settings_dialog / icon_button / glyphs
  html_view + glib_bridge     visor WebKit y puente de bucle de eventos GLib↔toolkit (opcional, requiere cutefish-webkit)
tests/  core_test (unitarias + integración contra servidores IMAP/POP3/SMTP reales), glib_bridge_test
tools/  check_translations.py, check_glyphs.py
```

## Instalación

Cutefish Mail se distribuye como paquetes Debian desde las
[releases de GitHub](https://github.com/jackfido/cutefish-mail-client/releases). Está dirigido a **Cutefish 1.0**
(base Debian 13 «trixie») y solo funciona bajo la sesión de Cutefish: la UI es un cliente Wayland de
`cutefish-compositor`, por lo que otros escritorios no están soportados. No hay Flatpak: el sandbox de Flatpak
no puede usar el toolkit instalado por el escritorio, y empaquetar medio escritorio dentro del bundle no
aportaría nada a una aplicación exclusiva de Cutefish.

Por release se publican dos paquetes; elige uno (instalar uno sustituye al otro):

| Paquete | Correo HTML | Dependencia extra |
|---|---|---|
| `cutefish-mail_<versión>_amd64.deb` | Renderizado con `cutefish-webkit`, saneado | `cutefish-webkit` (se instala automáticamente) |
| `cutefish-mail-lite_<versión>_amd64.deb` | Se muestra como texto plano | ninguna |

```shell
sudo apt install ./cutefish-mail_0.2.0-2_amd64.deb
```

`cutefish-toolkit` ya forma parte del escritorio; apt descarga `cutefish-webkit` y el resto de librerías del
repositorio de Cutefish. Lánzala desde el menú de aplicaciones o ejecuta `cutefish-mail`. Para cambiar de
variante más adelante, instala el otro `.deb` de la misma forma.

## Compilar desde el código fuente

En Cutefish 1.0 el toolkit (y `cutefish-webkit`) ya están instalados en el sistema: salta el paso 1 y configura
mail directamente. El paso 1 solo hace falta en otros sistemas o para probar un toolkit no publicado.

Toolkit: https://github.com/cutefishos/cutefish-toolkit.git Webkit: https://github.com/cutefishos/cutefish-webkit.git

Requisitos: compilador C++20 (probado con GCC 13 y 14), CMake ≥ 3.22, `pkg-config`,
`libssl-dev libsqlite3-dev libsecret-1-dev`, el toolkit de Cutefish compilado e instalado, y opcionalmente `cutefish-webkit`.

```shell
# 1) toolkit (una vez)
cd cutefish-toolkit && scripts/fetch-skia.sh
cmake -B build -DCMAKE_INSTALL_PREFIX=$HOME/.local && cmake --build build -j$(nproc)
cmake --install build

# 2) mail
cd cutefish-mail
cmake -B build -DCMAKE_PREFIX_PATH=$HOME/.local -DCMAKE_INSTALL_PREFIX=$HOME/.local
cmake --build build -j$(nproc)
cmake --install build
```

`cmake --install` deja el ejecutable en `<prefijo>/bin`, el lanzador en `<prefijo>/share/applications/` y los iconos en
`<prefijo>/share/icons/hicolor/`. El archivo `.desktop` se genera en tiempo de configuración desde
`data/cutefish-mail.desktop.in` con la **ruta absoluta** del ejecutable instalado, así el lanzador funciona aunque
`~/.local/bin` no esté en el `PATH`.

Opciones: `-DCUTEFISH_MAIL_WITH_WEBKIT=AUTO|ON|OFF` (visor HTML; AUTO usa `cutefish-webkit` si pkg-config lo encuentra,
si no el correo HTML se muestra como texto), `-DCUTEFISH_MAIL_BUILD_APP=OFF` (compila solo `core` y sus pruebas, sin
necesidad del toolkit), `-DCUTEFISH_MAIL_BUILD_TESTS=OFF`.

Línea de comandos: `cutefish-mail [--dark] [--debug] [--lang=en|es]`.

### Empaquetado y releases

`debian/` construye ambas variantes en una sola pasada (`cutefish-mail` con WebKit, `cutefish-mail-lite` sin él):

```shell
sudo apt install debhelper
dpkg-buildpackage -us -uc -b
```

Las dependencias de `cutefish-toolkit` y `cutefish-webkit` van deliberadamente sin versión: el repositorio de
Cutefish los reconstruye cada noche, y un pin de versión tomado de la máquina de compilación rompería las
instalaciones en equipos actualizados en otro momento.

GitHub Actions (`.github/workflows/cutefish-mail.yml`) compila en un contenedor `debian:13` con el repositorio
nightly de Cutefish y sube ambos `.deb` como artefactos. Empujar un tag `v*` los publica además como release de GitHub.

## Uso

### Cuentas y proveedores

Al primer arranque se abre la hoja *Añadir cuenta*. Escribir la dirección de correo rellena los ajustes de servidor
de los proveedores conocidos. **Probar conexión** comprueba ambos servidores, entrante y saliente, sin guardar nada.
El formulario hace scroll; los botones quedan fijos abajo.

| Proveedor | Estado | Cómo |
|---|---|---|
| **Gmail (personal)** | Funciona | Activa la verificación en dos pasos, crea una *contraseña de aplicación* en `myaccount.google.com/apppasswords` y pégala (los espacios se eliminan automáticamente). Servidores: `imap.gmail.com:993`, `smtp.gmail.com:465` (SSL/TLS) o `587` (STARTTLS); el usuario es la dirección completa. |
| Google Workspace (trabajo/escuela) | No | Google no permite contraseñas de aplicación ahí: solo OAuth2. |
| **Outlook.com / Hotmail / Microsoft 365** | No | Microsoft exige OAuth2 para IMAP/SMTP. |
| **Yahoo, iCloud** | Funciona | Contraseña específica de aplicación desde los ajustes de seguridad de la cuenta. |
| Cualquier otro servidor IMAP/POP3 (Fastmail, tu propio hosting…) | Funciona | Contraseña normal o de aplicación. |

Gmail guarda su propia copia de todo lo enviado por su SMTP en *Enviados*, así que el cliente **no** sube una segunda
copia por IMAP.

Las cuentas **POP3** tienen un solo buzón en el servidor, por lo que *Enviados*, *Borradores* y *Papelera* son locales
de esta aplicación. «Dejar una copia de los mensajes en el servidor» está activado por defecto; los mensajes descargados
se recuerdan por UIDL y nunca se descargan dos veces, aunque los elimines localmente. Cada sincronización descarga como
máximo los 500 mensajes nuevos más recientes.

### La ventana

- **Barra lateral** (translúcida, redimensionable): *Favoritos* — Todas las bandejas de entrada (con contador de no
  leídos), Marcados, Todos los borradores, Todos los enviados — seguidos de una sección por cuenta con sus carpetas.
  La aplicación abre en *Todas las bandejas de entrada*.
- **Lista de mensajes**: título y contadores («52 mensajes, 13 no leídos») con botón de actualizar; las filas muestran
  remitente (o destinatario en Enviados/Borradores), origen («Bandeja de entrada – cuenta») en vistas unificadas, fecha,
  asunto, una vista previa de dos líneas e iconos de marca / adjunto. Clic derecho para el menú.
- **Lector**: barra de herramientas (marcar leído/no leído, mensaje nuevo, responder, responder a todos, reenviar,
  marcar, eliminar, buscar), luego avatar, remitente, asunto, destinatarios, fecha, adjuntos y cuerpo. El correo HTML
  puede pasarse a texto; las imágenes remotas se cargan por mensaje bajo petición.
- Tamaño mínimo de ventana: 1120 × 600.

### Idiomas

El inglés es el predeterminado. **Correo ▸ Configuración… (Ctrl+,) ▸ Idioma** cambia a español (o de vuelta); la elección
se guarda en `~/.config/cutefish/mail/settings.conf` y se aplica tras reiniciar (la aplicación ofrece reiniciar al
momento). `--lang=es` fuerza el idioma para una ejecución. Todo lo visible está traducido, incluidos los errores de red
y el texto que generan Responder y Reenviar. El registro de diagnóstico está siempre en inglés.

Para añadir un idioma: copia `core/i18n_es.cpp` a `core/i18n_xx.cpp`, tradúcelo y regístralo en `core/i18n.h` (`Language`),
`core/i18n.cpp` y `CMakeLists.txt`. Los marcadores `%1`, `%2` permiten cambiar el orden de las palabras.
`tools/check_translations.py` (también el CTest `translations`) falla si algún `tr("…")` del código carece de traducción
o si los marcadores difieren.

### Iconos

El tema de iconos de Cutefish no tiene iconos de acciones de correo (responder, reenviar, enviar, adjunto, bandeja…),
así que `src/glyphs.cpp` define 25 glifos de trazo (24×24, estilo SF-Symbols) embebidos en el ejecutable. El toolkit los
tiñe con el color del tema (claro, oscuro, deshabilitado, seleccionado). `IconButton` es un `Button` del toolkit con un
icono. `tools/check_glyphs.py` falla si el código usa un icono que no existe. Para añadir uno: una línea en
`src/glyphs.cpp` con trazos `currentColor` sobre una rejilla de 24×24.

### Atajos

Ctrl+N mensaje nuevo · F5 actualizar · Ctrl+R responder · Ctrl+Shift+R responder a todos · Ctrl+Shift+F reenviar ·
Ctrl+Shift+U leído/no leído · Ctrl+Shift+L marcar · Supr eliminar · Ctrl+, configuración · Ctrl+Q salir ·
Ctrl+Enter enviar (en el redactor).

## Pruebas

```shell
cmake -B build -DCUTEFISH_MAIL_BUILD_APP=OFF && cmake --build build && ctest --test-dir build
```

CTest ejecuta `core_unit` (MIME, saneador de HTML, vistas previas, consultas entre cuentas, cuentas, secretos, idiomas,
relanzamiento), `translations` y `glyphs`. Con `MAILTEST_HOST` definido, `core_test` ejecuta además escenarios completos
de integración contra servidores reales (Dovecot IMAP/POP3 y servidores SMTP de prueba): TLS y STARTTLS,
**verificación estricta de certificados** (`MAILTEST_STRICT=1`, `SSL_CERT_FILE=<ca.pem>`), servidores SMTP que solo
ofrecen `AUTH LOGIN`, POP3 con de-duplicación por UIDL, y vistas previas entregadas con la sincronización.
`MAILTEST_LANG=es` repite todo en español. `glib_bridge_test` (compilado con la app) comprueba el puente de bucle de
eventos GLib contra el `EventLoop` real del toolkit. Las fuentes también compilan limpiamente con GCC 14.

## Solución de problemas

- **Registro**: `~/.local/state/cutefish/mail/mail.log` (detalles de protocolo y TLS, nunca contraseñas). `--debug` lo
  refleja también en stderr. Los errores de conexión explican la causa probable (puerto o tipo de seguridad equivocados,
  certificado, contraseña de aplicación, OAuth2).
- **Los fallos** escriben una traza de pila (con nombres de función) en la terminal y en el registro. Si no:
  `gdb -batch -ex run -ex bt --args ./build/cutefish-mail`.
- **Sin servicio de llavero**: el formulario de cuenta ofrece, con tu consentimiento, guardar la contraseña en
  `~/.config/cutefish/mail/secrets.conf` (modo 0600, **sin cifrar**).
- **Primer arranque de WebKit**: si la imagen sale invertida, arranca con `CUTEFISH_MAIL_WEB_MIRROR=1`; si la rueda hace
  scroll al revés, invierte el signo de `deltaY` en `HtmlView::scroll`; una página en blanco suele significar que faltan
  `bubblewrap`/`xdg-dbus-proxy`.

## Limitaciones conocidas

- **OAuth2** no está implementado, así que Gmail Workspace, Outlook, Hotmail y Microsoft 365 no pueden iniciar sesión.
  Haría falta un flujo con PKCE y redirección loopback, SASL XOAUTH2 para IMAP/SMTP, refresco de tokens guardado en el
  llavero, y un client ID que registres tú: *Google* — cliente de escritorio en Cloud Console con el scope restringido
  `https://mail.google.com/` (en modo *Testing* los refresh tokens caducan a los 7 días; distribuir a más de 100 usuarios
  exige la verificación de Google); *Microsoft* — cliente público de Entra con `IMAP.AccessAsUser.All`, `SMTP.Send` y
  `offline_access` (hay reportes de cuentas nuevas de Outlook.com que rechazan SMTP incluso con OAuth).
- Sin IMAP IDLE (sondeo cada 3 minutos y al actualizar), sin hilos de conversación, sin autocompletado de contactos,
  sin autoguardado de borradores, sin notificaciones de escritorio. Reenviar no incluye los adjuntos originales. Por
  carpeta se obtienen las 200 cabeceras más recientes (`syncWindow`) y se listan hasta 1000 mensajes.
- Las vistas previas IMAP cubren los primeros 4 KB del cuerpo de cada mensaje; los mensajes cuyo texto empieza más tarde
  (preámbulos HTML grandes) pueden tener vista previa vacía.
- Las marcas y carpetas POP3 son locales; no hay sincronización de estado con el servidor.
- La UI se comprobó contra las cabeceras reales del toolkit y su comportamiento se probó por debajo de la UI
  (controlador, servicios, base de datos) bajo AddressSanitizer, pero la ventana en sí solo pudo comprobarse a nivel de
  compilación fuera de una sesión Cutefish.

## Historial de versiones

### v1 — Primer prototipo
- Ventana de tres paneles (barra lateral, lista de mensajes, lector) sobre `cutefish-toolkit` con datos de muestra, y un
  proyecto CMake que consume `Cutefish::Toolkit`. (Una propuesta temprana en Qt/QML se descartó al quedar claro que el
  toolkit es C++/Skia, no Qt.) Sustituido por v2.

### v2 — Backend de correo real, HTML y diagnóstico
- Nueva biblioteca `core`: sockets TLS (OpenSSL, STARTTLS), analizador/constructor MIME, clientes IMAP y SMTP, caché
  SQLite, archivo de cuentas, llavero libsecret y un servicio en hilo trabajador.
- UI: diálogo de cuenta (servidores, puertos, seguridad, firma, prueba de conexión), ventana de redacción (To/Cc/Bcc,
  adjuntos, firma), menú de aplicación con atajos, menú contextual, responder / responder a todos / reenviar, eliminar a
  la papelera, marcas y búsqueda.
- **Visor HTML con `cutefish-webkit`**: HTML saneado (sin scripts, Content-Security-Policy, contenido remoto bloqueado
  por defecto, imágenes `cid:` en línea, enlaces abiertos externamente); puente de bucle de eventos GLib, que WebKit
  requiere.
- **Diagnóstico**: `mail.log`, `--debug`, errores explicativos; alternativa opt-in en archivo cuando no hay llavero (las
  llamadas a libsecret ya no pueden congelar la UI); campos de formulario recortados; alternativas de paquetes de CA;
  timeout de conexión de 10 s.
- **La autenticación SMTP sigue lo que anuncia el servidor** (corrige servidores que solo ofrecen `AUTH LOGIN`, p. ej.
  Infinitum); detección de puerto equivocado (POP3/SMTP respondiendo donde se esperaba IMAP) con validación del formulario.
- Verificado contra Dovecot IMAP/SMTP reales, incluida verificación estricta de certificados.

### v3 — POP3
- **POP3** completo (SSL/TLS 995, STLS 110; CAPA, UIDL, RETR, DELE) con Enviados/Borradores/Papelera locales, «dejar una
  copia en el servidor», de-duplicación por UIDL (nada se descarga dos veces, ni tras borrarlo localmente) y como máximo
  500 mensajes nuevos por sincronización.
- Migración automática de bases de datos existentes.
- Primer intento de arreglo del fallo al abrir la Papelera (parámetros por valor, copias en callbacks) — resultó
  insuficiente (ver v4).

### v4 — Estabilidad e identidad
- **Causa raíz del fallo de la Papelera (`std::bad_alloc`)**: UTF-8 inválido procedente de cabeceras de spam y correo
  cacheado llegaba a los widgets de texto del toolkit. Todo el texto de red y cacheado se sanea y se acota ahora; las
  cachés antiguas se limpian al leerse; se descartan fechas imposibles; los cuerpos enormes se truncan para mostrarlos.
- **Trazas de pila automáticas ante fallos** (terminal y registro) con nombres de función.
- **Icono de la app**: un buzón con un pececito, SVG más PNG 16–512 en el tema hicolor.
- Arreglos de compilación para compiladores más estrictos: `#include`s faltantes auditados en todo el proyecto y
  verificados con GCC 14.

### v5 — Idiomas
- **Inglés predeterminado, español incluido**; **Correo ▸ Configuración… (Ctrl+,)** para cambiar; guardado en
  `settings.conf`; reiniciar lo aplica (la nueva instancia no hereda la conexión Wayland antigua). `--lang=` para
  ejecuciones puntuales.
- Todo el texto visible pasa por `tr()` con marcadores `%1`, incluidos errores de red y el texto de Responder/Reenviar;
  la detección de pérdida de conexión ya no depende del idioma; formatos de fecha según idioma.
- `tools/check_translations.py` y las pruebas ejecutan toda la suite en ambos idiomas.

### v6 — Iconos, scroll, instalador y Gmail
- **Iconos**: 25 glifos propios (el tema de Cutefish no tiene iconos de correo), `IconButton`, iconos de carpetas y
  mensajes; botones de barra solo-icono con tooltips; iconos **X** y **disquete** en Cancelar/Guardar;
  `tools/check_glyphs.py`.
- **El formulario de cuenta hace scroll** (estilo hoja: campos con scroll, botones fijos).
- **Instalador**: `include(GNUInstallDirs)`, y el `.desktop` se genera con la ruta absoluta del ejecutable.
- **Gmail**: sin copia duplicada en *Enviados* (Gmail ya la guarda), espacios de la contraseña de aplicación eliminados;
  guía de proveedores y hoja de ruta de OAuth2.

### v7 — Rediseño estilo Mail de macOS
- **Ventana translúcida con desenfoque del compositor**; solo la barra lateral muestra el fondo desenfocado, mientras
  lista y lector son paneles opacos. Cae a una barra lateral gris opaca si el compositor no ofrece desenfoque.
- **Barra lateral por secciones** (*Favoritos*, luego una sección por cuenta) con iconos en color de acento, distintivos
  de no leídos y selección suave; los botones de ventana del toolkit quedan encima.
- **Buzones unificados**: Todas las bandejas de entrada (abre por defecto), Marcados, Todos los borradores, Todos los
  enviados.
- **Lista**: cabecera con título y «N mensajes, M no leídos» (o «Sincronizando…»); filas de cuatro líneas con remitente,
  origen («Bandeja de entrada – cuenta»), fecha, asunto y una **vista previa de dos líneas** obtenida al sincronizar
  (primeros 4 KB por IMAP, calculada localmente para POP3); tarjeta de selección azul, punto de no leído, iconos de marca
  y adjunto.
- **Lector**: barra de iconos con tooltips y búsqueda, avatar con iniciales, estado «Ningún mensaje seleccionado».
- **Actualizar sincroniza todas las cuentas** (lista de carpetas, bandeja de entrada y la carpeta en vista). La
  migración de la base de datos añade la columna `preview`.
- Controlador probado bajo AddressSanitizer con navegación de vistas unificadas; nuevas pruebas cubren vistas previas y
  consultas entre cuentas.

## Capturas de pantalla


Sin webkit (.deb Version lite)
<img width="1920" height="1080" alt="Screenshot 2026-12-25 at 20 06 00" src="./screenshots/Sin web kit ligth.png" />

<img width="1920" height="1080" alt="Screenshot 2026-12-25 at 20 06 00" src="./screenshots/Sin web kit dark.png" />

<img width="1384" height="924" alt="Screenshot 2026-12-25 at 20 01 37" src="./screenshots/Sin web kit expandida.png" />

Con webkit
<img width="1384" height="924" alt="Screenshot 2026-12-25 at 20 02 43" src="./screenshots/Con webkit sin imagenes ligth.png" />

<img width="1384" height="924" alt="Screenshot 2026-12-25 at 20 02 43" src="./screenshots/Con webkit sin imagenes dark.png" />

<img width="1384" height="924" alt="Screenshot 2026-12-25 at 20 02 43" src="./screenshots/Con webkit sin imagenes expandida.png" />

<img width="1384" height="924" alt="Screenshot 2026-12-25 at 20 02 43" src="./screenshots/Con webkit con imagenes cargadas ligth.png" />