# Nodo Edifika en Wokwi (sin backend)

Versión del firmware para el simulador [Wokwi](https://wokwi.com). Usa ModestIoT desde la librería
`ModestIoT@wokwi:8c6d7d14…` (ver `libraries.txt`), así que esta carpeta no copia `src/ModestIoT`.

Para cargarla en Wokwi: proyecto ESP32 nuevo → menú de archivos → *Upload file(s)…* con todos los
archivos de esta carpeta (reemplazando `sketch.ino` y `diagram.json`).

## Diferencias con la placa real

| Placa real | Wokwi | Por qué |
|---|---|---|
| OLED SSD1306 (`OledDisplay`) | LCD 20x4 I2C 0x27 (`LcdStatusDisplay` sobre `CharacterLcdDisplay`) | Adafruit SSD1306/GFX no están en la lista de librerías |
| DHT11 | DHT22 | Wokwi no tiene DHT11 |
| Relé activo en bajo | Relé activo en alto | Así funciona el módulo de relé de Wokwi |
| Fundido LEDC por hardware (`ledcFade`) | Fundido por software en `DimmableLed::update` | `ledcFade` bloquea la simulación |
| Wi-Fi + MQTT con el Edge Gateway | `LocalGateway`: gateway simulado en el propio ESP32 | Wokwi no llega al broker local |

`RfidReader` (RC522 con la librería MFRC522, agregada a `libraries.txt`), `CommandParser`, `DoorPresentation`, `NodeRouting`, `PresenceLight`, `NodeIdentity`, `NodeMessages`, `Relay` y `RgbLed`
son los mismos de `src/`, solo cambian las rutas de `#include`.

## Una placa, dos nodos (entrada + sala recreativa)

Al igual que en la placa real (`v0.7.0`), el firmware simula dos nodos lógicos:
- **Entrada (`esp32-acc-01`):** publica lecturas y tarjetas mientras la sala está libre.
- **Sala recreativa (`esp32-acc-01-r`):** posee el LED RGB y las reservas. Al ejecutar `reservar` en el Monitor serie, todas las señales (tarjetas, temperatura y humedad) pasan a publicarse bajo `esp32-acc-01-r` y solo entran las tarjetas de la lista blanca (por defecto Green Card `11223344`). Ambos nodos siguen enviando `heartbeat`.

## Gateway simulado

Todo lo que el nodo publica se imprime en el Monitor serie con su tópico v1, y el gateway reacciona como el
real: adopta ambos nodos con `mode` al recibir `announce`, responde `access_result` a cada tarjeta (aplicando
la lista blanca cuando la sala está reservada), da de alta las tarjetas de `enrollment` y reenvía `mode` si el
heartbeat no coincide con la configuración.

Para pasar una tarjeta: clic en el lector RFID → elegir la tarjeta en *Card* → **TAP**.

| Tarjeta de Wokwi | UID | Entrada (libre) | Sala (reservada) |
|---|---|---|---|
| Green Card | `11223344` | GRANTED "Hola Ana (Dpto 101)", abre 5 s | GRANTED (titular en lista blanca) |
| Blue Card | `01020304` | GRANTED "Hola Luis (Dpto 202)" | DENIED hasta `invitar 01020304` |
| Key Fob | `C0FFEE99` | GRANTED "Conserje" | DENIED hasta `invitar C0FFEE99` |
| Red Card | `AABBCCDD` | DENIED "Deuda pendiente" | DENIED "Deuda pendiente" |
| Yellow Card / NFC Tag | `55667788` / `04112233445566` | DENIED "Tarjeta no registrada" (hasta registrarlas con `registro`) | DENIED |

Comandos por el Monitor serie: `ayuda`, `reservar [#RRGGBB]`, `libre`, `color #RRGGBB`,
`invitar <uid>`, `quitar <uid>`, `mant on [mensaje]` / `mant off`, `abrir [ms]`, `msg <texto>`, `alerta [texto]`, `buzzer granted|denied|alert`,
`registro [off]`, `identificar`, `offline` / `online` (simula la caída del gateway: la tarjeta vence a los 5 s
con "Gateway no disponible"), `tarjetas`, o un comando v1 en JSON tal cual.

