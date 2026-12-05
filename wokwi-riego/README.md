# Riego automático en Wokwi

Simulación del nodo de riego (ESP32 + librería ModestIoT): dos potenciómetros son la humedad del
suelo de dos zonas y dos relés/LEDs son los aspersores. Si la humedad baja de 35 %, el aspersor riega.

## Qué publica

Broker público `broker.hivemq.com:1883`, con el contrato MQTT del Edge Gateway (v1):

| Tópico | Cuándo |
|---|---|
| `edifika-upc-202620/v1/nodes/riego-wokwi-z1/heartbeat` (y `-z2`) | cada 15 s |
| `.../readings` con `sensor: "soil_moisture"`, `unit: "%"` | cada minuto o si cambia 3 puntos |
| `.../readings` con `sensor: "sprinkler"`, `value: 1/0`, `unit: "state"` | en cada cambio |

## Cómo verlo en la web

1. En la PC, levanta el Edge Gateway contra la nube (`start-edge-cloud.ps1` del repo IoT-Gateway, con su `.env.cloud`).
2. Abre este proyecto en wokwi.com (copia `sketch.ino`, `diagram.json` y `libraries.txt`) y dale Play.
3. Mueve los potenciómetros: la página **SmartIOT → Riego automático** muestra la humedad del suelo,
   el estado del aspersor y el historial de activaciones.

Los dispositivos `riego-wokwi-z1` y `riego-wokwi-z2` deben estar registrados en IoT-Access como
tipo `IRRIGATION` en el gateway del edge; si no, el edge ignora sus mensajes.
El broker es público: cualquiera puede leer o escribir en esos tópicos. Sirve para la demo, no para producción.
