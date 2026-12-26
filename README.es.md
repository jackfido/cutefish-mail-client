# Cutefish Mail

> English version: [README.md](README.md) (ordered by version).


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

## Novedades de la v2

- **Visor HTML con cutefish-webkit** (opcional, deteccion automatica). El HTML se sanea antes de mostrarlo: sin JavaScript, sin
  `<script>/<iframe>/<object>/<form>`, sin manejadores `on*`, con una Content-Security-Policy que bloquea todo recurso remoto,
  imagenes `cid:` incrustadas, sesion web efimera (sin cookies ni cache) y la pagina **nunca navega sola**: un clic en un enlace
  solo llega a la aplicacion, que abre `http(s)` en el navegador (`xdg-open`, sin shell) o `mailto:` en la redaccion.
  Las imagenes remotas (rastreadores) estan bloqueadas por mensaje hasta pulsar "Cargar imagenes". Boton para ver como texto.
- **Diagnostico de conexion**: registro en `~/.local/state/cutefish/mail/mail.log` (sin contrasenas) y `cutefish-mail --debug`
  para verlo por stderr. Los errores de red/TLS/autenticacion ahora explican la causa y el remedio (puerto/seguridad,
  certificado, contrasena de aplicacion, OAuth2).
- **Sin servicio de llavero**: si libsecret no responde o falla, se ofrece (con consentimiento explicito) guardar la contrasena
  en `~/.config/cutefish/mail/secrets.conf` (0600, **sin cifrar**). libsecret ya no puede congelar la interfaz (limite de 8 s).
- **SMTP: autenticacion segun lo que anuncia el servidor** (PLAIN o LOGIN). Corrige servidores que solo ofrecen `AUTH LOGIN`,
  como `smtp.infinitummail.com`, donde la v2 inicial fallaba con "Se perdio la conexion".
- **Puertos equivocados**: se reconoce un servidor POP3 (995/110) o SMTP donde se esperaba IMAP y se explica; el formulario
  valida los puertos y ajusta la seguridad al escribir 993/143/465/587.
- Campos del formulario se recortan (espacios), tiempo de conexion acotado a 10 s, y si OpenSSL no encuentra las CA del
  sistema se prueban las rutas habituales de Debian, Fedora, openSUSE y Alpine.

## Novedades de la v3

- **POP3 completo** (ademas de IMAP): SSL/TLS (995) y STARTTLS/STLS (110), CAPA, UIDL, RETR, DELE. En el formulario de cuenta
  se elige "Protocolo". POP3 solo tiene buzon de entrada, asi que **Enviados, Borradores y Papelera son carpetas locales** de
  esta aplicacion (no se comparten con Thunderbird ni con otros equipos).
  - "Dejar una copia de los mensajes en el servidor" (activado por defecto, como en Thunderbird). Se recuerda por UIDL lo ya
    descargado, asi que **nada se descarga dos veces**, ni siquiera lo que borres localmente. Desactivado, cada mensaje se
    borra del servidor tras guardarse.
  - Borrar un mensaje lo manda a la Papelera local; borrarlo ahi lo elimina de forma definitiva *solo de esta aplicacion*
    (con "dejar copia" activo, el servidor no se toca).
  - Cada sincronizacion descarga como maximo los 500 mensajes nuevos mas recientes; el resto llega en las siguientes.
  - Sin UIDL en el servidor no se puede dejar copia sin duplicar: se avisa y se sugiere desactivarlo o usar IMAP.
- **Corregido un cierre inesperado (`std::bad_alloc`) al cambiar de carpeta** (p. ej. Papelera): una accion de clic recargaba la
  lista y, al hacerlo, destruia el propio callback que se estaba ejecutando, dejando una referencia colgante. Ahora los
  parametros se pasan por valor y las filas copian su callback antes de invocarlo.
- Las bases de datos existentes se migran solas (se conservan tus mensajes IMAP).

## Rediseno estilo Mail de macOS (v7)

- Ventana **translucida con desenfoque** del compositor: solo la barra lateral deja ver el fondo desenfocado; la lista y el lector se
  pintan opacos (como las apps nativas de macOS). Si el compositor no ofrece desenfoque, la barra lateral usa un fondo gris opaco.
- **Barra lateral con secciones**: *Favorites* (All Inboxes con contador, Flagged, All Drafts, All Sent) y una seccion por cuenta con
  sus carpetas, iconos de acento y contadores de no leidos. Los botones de ventana del toolkit quedan sobre la barra lateral.
- **Buzones unificados** entre cuentas (All Inboxes, Flagged, All Drafts, All Sent). Se abre en "All Inboxes".
- Encabezado de la lista con titulo y conteo ("52 messages, 13 unread"); filas de cuatro lineas: remitente + origen ("Inbox - cuenta"
  en vistas unificadas) + fecha, asunto, y **vista previa de dos lineas** (se trae al sincronizar: IMAP pide solo los primeros 4 KB del
  cuerpo; POP3 la calcula del mensaje descargado).
- Lector: barra de herramientas con iconos y tooltips (marcar leido, redactar, responder, responder a todos, reenviar, destacar,
  eliminar) y busqueda a la derecha; encabezado con avatar de iniciales, remitente, asunto, destinatarios y fecha; "No Message Selected".
- Al refrescar se sincronizan **todas las cuentas** (lista de carpetas, bandeja de entrada y la carpeta que se esta viendo).
- Migracion automatica de la base de datos (columna `preview`).

## Novedades de la v5

- Idiomas (ingles por defecto + espanol) y menu **Settings...** (ver "Idiomas").

## Novedades de la v4

- **Cierre por `std::bad_alloc` al abrir Papelera**: la primera correccion (parametros por valor y copia de callbacks) fue
  insuficiente. Se encontro que la ruta de datos entregaba **UTF-8 invalido** a los widgets de texto (asuntos y remitentes
  crudos de spam, tipicos de una Papelera). Ahora todo texto de la red y de la cache pasa por `sanitizeUtf8` (bytes
  invalidos -> U+FFFD, controles fuera) y se acota (`clampUtf8`): asunto 500 B, nombres 200 B, fechas imposibles descartadas,
  cuerpos de mas de 2 MB truncados al mostrarlos. La cache creada por versiones anteriores tambien se sanea al leerla.
- **Rastreo automatico de fallos**: si la aplicacion termina por una excepcion o senal fatal, escribe la pila de llamadas
  (con nombres de funcion) en la terminal y en `~/.local/state/cutefish/mail/mail.log`. Para un fallo reproducible tambien:
  `gdb -batch -ex run -ex bt --args ./build/cutefish-mail`.
- **Icono**: buzon con un pecesito, en `data/icons/hicolor` (SVG + PNG de 16 a 512 px), instalado por CMake y enlazado desde el `.desktop`.

## Conectar Gmail, Outlook y otros proveedores

Hoy la aplicacion inicia sesion con **contrasena** (IMAP/POP3 + SMTP). Lo que funciona y lo que no:

| Proveedor | Estado | Como |
|---|---|---|
| **Gmail personal** | Funciona | Activa la verificacion en dos pasos, crea una *contrasena de aplicacion* en `myaccount.google.com/apppasswords` y pegala (con o sin espacios) en el campo Contrasena. Servidores: `imap.gmail.com:993` y `smtp.gmail.com:465` (SSL/TLS) o `587` (STARTTLS); el usuario es el correo completo. |
| Gmail de trabajo/escuela (Workspace) | No | Google no admite contrasenas de aplicacion en estas cuentas: solo OAuth2. |
| **Outlook.com / Hotmail / Microsoft 365** | No | Microsoft exige OAuth2 para IMAP/SMTP. |
| **Yahoo, iCloud** | Funciona | Contrasena especifica de aplicacion generada en la configuracion de seguridad de la cuenta. |
| Cualquier otro IMAP/POP3 (Fastmail, hosting propio...) | Funciona | Contrasena normal o de aplicacion. |

Gmail guarda por si mismo una copia en *Enviados* de lo que sale por su SMTP, por lo que la aplicacion **no** sube una segunda copia
por IMAP (evita duplicados).

### Para soportar OAuth2 (Gmail de Workspace, Outlook, Hotmail...)

Requiere trabajo de la aplicacion (flujo de autorizacion con PKCE y redireccion local, SASL XOAUTH2 en IMAP/SMTP, renovacion de tokens
guardados en el llavero) y un identificador de cliente registrado por el usuario o el distribuidor:

- **Google**: proyecto en Google Cloud Console, cliente de tipo "Aplicacion de escritorio", alcance `https://mail.google.com/`
  (restringido). En modo *Testing* los tokens de renovacion caducan a los 7 dias; para uso personal se publica el proyecto
  (pantalla de "app no verificada"). Distribuirla a mas de 100 usuarios exige la verificacion de alcance restringido de Google.
- **Microsoft**: registro de aplicacion en Microsoft Entra, cliente publico (cuentas organizativas y personales), alcances
  `https://outlook.office.com/IMAP.AccessAsUser.All`, `https://outlook.office.com/SMTP.Send` y `offline_access`.
  Hay reportes de cuentas nuevas de Outlook.com donde el SMTP sigue rechazando la autenticacion aunque IMAP funcione.

## Iconos y desplazamiento (v6)

- El tema de iconos de Cutefish **no trae los iconos de correo** (responder, reenviar, enviar, adjunto, bandeja, destacado...; solo
  ~57 simbolicos de acciones). Por eso `src/glyphs.cpp` define un juego propio de 23 glifos de trazo (24x24, estilo SF Symbols) que
  se tinen con el color del tema (claro, oscuro, deshabilitado, seleccionado) y van dentro del ejecutable: no dependen del tema instalado.
- `src/icon_button.h`: `IconButton`, un `Button` del toolkit con icono a la izquierda (conserva hover, foco y teclado). El lector usa
  texto+icono para Responder / Responder a todos / Reenviar, y solo icono con tooltip para Destacar, Marcar leido/no leido y Eliminar.
  Las carpetas muestran su icono por funcion y la lista marca banderas y adjuntos con iconos.
- El formulario de cuenta ahora es un "sheet": los campos van en una zona **desplazable** y los botones quedan fijos abajo.
- `python3 tools/check_glyphs.py` (y la prueba `glyphs` de CTest) falla si el codigo usa un icono que no existe.
- Para agregar un icono: una linea en `src/glyphs.cpp` (`{"mail-xxx", R"svg(...)svg"}`) con trazos `currentColor` en una rejilla 24x24.

## Idiomas

- **Ingles por defecto**, con espanol incluido. Se cambia en **Mail > Settings... (Ctrl+,) > Language**; la eleccion se guarda en
  `~/.config/cutefish/mail/settings.conf` y se aplica **al reiniciar** (la aplicacion ofrece reiniciar al momento).
- Se traduce todo lo visible: menus, botones, formularios, avisos, los mensajes de error de red/TLS/IMAP/POP3/SMTP y el texto que
  genera "Responder" y "Reenviar" (encabezados y formato de fechas incluidos). El registro de diagnostico (`mail.log`) queda siempre en ingles.
- `cutefish-mail --lang=es` (o `--lang=en`) fuerza el idioma solo para esa ejecucion, sin tocar los ajustes.
- **Agregar un idioma**: las cadenas fuente estan en ingles dentro de `tr("...")`. Copia `core/i18n_es.cpp` a `core/i18n_xx.cpp`,
  traduce, y registralo en `core/i18n.h` (enum `Language`), `core/i18n.cpp` (`spanish()`, `code`, `nativeName`, `available`) y `CMakeLists.txt`.
  Los marcadores `%1`, `%2` permiten cambiar el orden de las palabras.
- `python3 tools/check_translations.py` (tambien como prueba de CTest `translations`) falla si algun `tr("...")` del codigo no tiene
  traduccion o si los marcadores no coinciden.
- Los nombres internos de las carpetas locales de las cuentas POP3 (`Enviados`, `Borradores`, `Papelera`) son claves de almacenamiento
  y no cambian; lo que se muestra se traduce por su funcion (Sent, Drafts, Trash).

## Contrasenas

Las contrasenas **nunca** se guardan en disco: van al llavero (libsecret).
La app se niega a enviar la contrasena por una conexion sin cifrar salvo que
lo actives expresamente en la cuenta.

## Dependencias

Toolkit de Cutefish compilado e instalado, mas (y `cutefish-webkit` si quieres el visor HTML; `-DCUTEFISH_MAIL_WITH_WEBKIT=ON|OFF|AUTO`): `libssl-dev libsqlite3-dev libsecret-1-dev cmake pkg-config`.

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

## Pruebas

- `core_test`: MIME, saneado de HTML (con un correo hostil), cuentas, respaldo de contrasenas y, con `MAILTEST_HOST`, el recorrido
  completo contra IMAP/SMTP reales, **incluida la verificacion estricta de certificados** (`MAILTEST_STRICT=1` y
  `SSL_CERT_FILE=<ca.pem>`): IMAP TLS + SMTP STARTTLS (587) e IMAP STARTTLS + SMTP TLS (465).
- `glib_bridge_test`: comprueba contra el `EventLoop` real del toolkit que timeouts, idle, descriptores y fuentes anidadas de
  GLib se atienden (WebKit lo necesita).

## Primera ejecucion con WebKit: que comprobar

El visor se compilo contra los headers reales de cutefish-webkit pero **no se ha ejecutado** (WebKit tarda ~13 h de CPU en compilarse
y no hay un escritorio Cutefish donde probarlo). Si algo se ve mal, lo mas probable es:

1. **Imagen invertida verticalmente**: arranca con `CUTEFISH_MAIL_WEB_MIRROR=1`.
2. **Rueda del raton al reves**: el sentido se pasa tal cual (convencion Wayland); si esta invertido hay que negar `deltaY` en `HtmlView::scroll`.
3. **Pantalla blanca**: ejecuta con `--debug` y revisa que existan `bubblewrap` y `xdg-dbus-proxy` y que los espacios de nombres de usuario esten habilitados (requisitos del sandbox de WebKit).
4. **Copiar texto**: el portapapeles del visor depende de lo que exponga el port; el boton "Ver como texto" siempre permite copiar.

## Limitaciones conocidas

- **Gmail/Outlook/Yahoo/iCloud**: hoy requieren contrasena de aplicacion. OAuth2 no esta implementado.
- Sin cutefish-webkit, el HTML se convierte a texto. Con WebKit no hay JavaScript (por diseno) ni seleccion/menu contextual propios en el visor.
- Sin IMAP IDLE (se hace polling), sin hilos de conversacion, sin autocompletado de contactos, sin borradores automaticos, sin notificaciones de escritorio.
- Al reenviar no se reenvian los adjuntos originales.
- POP3: banderas (leido/destacado) y carpetas son locales; no hay sincronizacion de estado con el servidor.
- Por carpeta se descargan las cabeceras de los ultimos 200 mensajes (configurable por cuenta: `syncWindow`) y se listan hasta 1000.
- La UI se reviso contra los headers reales del toolkit pero **no se ha ejecutado** en un escritorio Cutefish; espera ajustes de layout.
