# G923 LEDs para American Truck Simulator

Plugin de telemetría para **American Truck Simulator** que usa los 5 LEDs del volante **Logitech G923** como luces de aviso.

La barra queda apagada mientras conduces. Solo se enciende cuando pasa algo que conviene saber.

> *English summary below.*

## Qué hace

| Situación | LEDs |
|---|---|
| Balizas encendidas (tecla **F**) | La barra entera parpadea al ritmo de las luces del tablero |
| Aceleras con el freno de mano puesto | Parpadeo de la barra entera |
| El juego avisa de combustible bajo | Doble destello durante 3 s (no se repite antes de 45 s) |
| Activas el control de crucero | Dos destellos cortos |
| Contacto, arranque y apagado del motor | Animaciones: la barra sube, sube y baja, o se vacía |
| Botón configurable del volante | Apaga o enciende todos los LEDs |

Cada aviso se puede desactivar en `g923_leds.ini`.

## Compatibilidad

| | Estado |
|---|---|
| Logitech **G923 Xbox / PC** (USB `046d:c26e`) | Probado |
| Logitech G923 PlayStation / PC (`046d:c266`, `046d:c267`) | Sin probar |
| American Truck Simulator 64 bits | Probado |
| Euro Truck Simulator 2 64 bits | Debería funcionar (mismo SDK), sin probar |

Logitech G HUB puede seguir abierto. No hace falta ningún otro programa.

## Instalación

1. Descarga `g923_leds.dll` y `g923_leds.ini` de la sección *Releases*.
2. Cópialos en la carpeta `plugins` del juego. Si no existe, créala:
   ```
   ...\steamapps\common\American Truck Simulator\bin\win_x64\plugins\
   ```
3. Abre el juego. Al cargar plugins avisa que hay un plugin de telemetría: acepta.

Si tienes otro plugin de LEDs para Logitech (por ejemplo uno para G27/G29), quítalo de esa carpeta para que no se peleen por el volante.

## Configuración

Todo está en `g923_leds.ini`, comentado en español. Los cambios se aplican al reiniciar el juego.

### Elegir el botón para apagar o encender los LEDs

1. Deja `boton_leds=-1` (modo descubrimiento) y abre el juego.
2. Pulsa el botón del volante que quieras usar.
3. Abre `plugins\g923_leds.log` y busca la línea `Boton pulsado: N`.
4. Pon ese número en `boton_leds=N` y reinicia el juego.

### Opciones

| Clave | Qué hace |
|---|---|
| `aviso_freno_mano` | Aviso al acelerar con el freno de mano (1/0) |
| `aviso_combustible` | Aviso de combustible bajo (1/0), más su duración y pausa |
| `direccionales` | 0 = nada, 1 = balizas, 2 = balizas y direccionales (1 LED) |
| `aviso_crucero` | Destello al activar el control de crucero (1/0) |
| `animaciones` | Animaciones de contacto, arranque y apagado (1/0) |
| `anim_contacto`, `anim_arranque`, `anim_apagado` | Cuadros de cada animación: número de LEDs encendidos (0-5) |
| `intervalo_min_ms` | Tiempo mínimo entre mensajes al volante |
| `reenvio_ms` | Reenviar el estado aunque no cambie (0 = nunca, recomendado) |
| `log_nivel` | `error`, `info` o `debug` |

## Force feedback

Los mensajes de LEDs del G923 viajan por el mismo canal que el force feedback. Por eso el plugin solo escribe cuando un LED cambia y nunca más de una vez cada 150 ms. Mientras no hay avisos no envía nada. Al cerrar el juego, el log anota cuántos mensajes se enviaron en la sesión.

Si notas cortes de force feedback, mira si coinciden con un aviso. Pruébalo también sin el plugin para descartar otra causa.

## Problemas

El plugin escribe un registro en `plugins\g923_leds.log`. Para más detalle pon `log_nivel=debug`.

- **`No se encontro un volante Logitech con LEDs HID++`**: el volante no está conectado, o es un modelo que no usa este protocolo de LEDs.
- **Los LEDs no se encienden:** abre G HUB y comprueba que el volante aparece. Después reinicia el juego.

## Compilar desde el código

Hace falta [MinGW-w64](https://www.mingw-w64.org/) (`gcc` en el PATH; por ejemplo el de Strawberry Perl o MSYS2).

```
build.bat
```

Genera `build\g923_leds.dll` y `build\test_host.exe`.

### Probar sin el juego

`test_host.exe` carga el plugin igual que el juego y simula una partida: contacto, arranque, balizas, freno de mano, combustible, crucero y apagado. Así se puede ver la secuencia en el volante sin abrir ATS:

```
build\test_host.exe "C:\ruta\completa\build\g923_leds.dll" [segundos_extra]
```

`segundos_extra` deja el plugin cargado al final para probar el botón.

## Cómo funciona (notas técnicas)

El G923 Xbox/PC no acepta el comando clásico de LEDs de los G27/G29 (`F8 12 máscara`). Su barra se controla por **HID++ 2.0**, con la función **`0x807A`** (*rev strip*):

- Interfaz HID: página `0xFF43`, uso `0x0604` (reporte `0x12`, 64 bytes), dispositivo `0xFF`.
- El plugin pide el índice de `0x807A` a la función raíz (en este volante es el 18).
- `fn2` lee el estado de la barra: `0` significa apagada. `fn3` con parámetro `2` la enciende.
- `fn6` con parámetros `[0,1, 0,N, 0,nivel]` (16 bits big endian: mínimo, máximo, valor) enciende exactamente `nivel` LEDs. Un valor por debajo del mínimo (`0`) apaga la barra entera.
- La barra solo se llena de izquierda a derecha. No se puede encender un LED suelto.

La interfaz con el juego usa el SDK de telemetría de SCS (versión 1.x). Las declaraciones necesarias están escritas dentro de `src/g923_leds.c`, así que no hace falta descargar el SDK para compilar.

La documentación del proyecto [logitech-trueforce-linux-driver](https://github.com/mescon/logitech-trueforce-linux-driver) sobre la función `0x807A` fue el punto de partida para el protocolo.

## Licencia

Pendiente.

---

## English summary

A telemetry plugin for **American Truck Simulator** that turns the 5 LEDs of the **Logitech G923 (Xbox/PC, 046d:c26e)** into warning lights.

The bar stays dark while you drive and lights up only for:
- hazard lights
- throttle with the parking brake on
- the game's low-fuel warning
- cruise control activation
- engine ignition, start and stop animations

A configurable wheel button toggles all LEDs. Unlike the G27/G29, the G923 drives its LEDs through HID++ 2.0 feature `0x807A`. The plugin writes only when a LED changes, to avoid interfering with force feedback.

**Install:** copy `g923_leds.dll` and `g923_leds.ini` from *Releases* into `bin\win_x64\plugins\` of the game. All settings are in `g923_leds.ini` (comments in Spanish).
