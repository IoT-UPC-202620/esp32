#ifndef NODE_CONFIG_H
#define NODE_CONFIG_H

/**
 * @file NodeConfig.h
 * @brief Mapa de pines y parametros del nodo ESP32 de Edifika.
 *
 * Placa: ESP32 Dev Module (core 3.x). Monitor serie a 115200.
 */

#include <Arduino.h>
#include <DHT.h>

namespace NodeConfig {

// ---------------- DHT11 ----------------
constexpr int DHT_PIN = 4;
constexpr uint8_t DHT_MODEL = DHT11;
constexpr float HIGH_TEMPERATURE_IN_CELSIUS = 28.0f;   // fila 2 de la malla
constexpr float HIGH_HUMIDITY_IN_PERCENTAGE = 70.0f;   // fila 3 de la malla

// ---------------- OLED SSD1306 (I2C: SDA 21, SCL 22) ----------------
constexpr uint8_t OLED_I2C_ADDRESS = 0x3C;
constexpr uint8_t OLED_WIDTH = 128;
constexpr uint8_t OLED_HEIGHT = 64;

// ---------------- RFID RC522 (SPI, pines por defecto de VSPI) ----------------
constexpr int RFID_SCK_PIN = 18;
constexpr int RFID_MISO_PIN = 19;
constexpr int RFID_MOSI_PIN = 23;
constexpr int RFID_SS_PIN = 5;      // pin rotulado SDA en el modulo
constexpr int RFID_RESET_PIN = 27;

// ---------------- Buzzer pasivo (tambien suena con uno activo) ----------------
constexpr int BUZZER_PIN = 25;
constexpr int BUZZER_FREQUENCY_IN_HERTZ = 2000;
constexpr unsigned long BEEP_DURATION_IN_MILLISECONDS = 500;
constexpr unsigned long STARTUP_BEEP_DURATION_IN_MILLISECONDS = 300;

// ---------------- Rele de la cerradura (modulo SRD-05VDC-SL-C, IN1) ----------------
// La mayoria de estos modulos se activan con LOW. Si el tuyo hace clic con HIGH, pon false.
constexpr int LOCK_RELAY_PIN = 26;
constexpr bool LOCK_RELAY_ACTIVE_LOW = true;
constexpr unsigned long LOCK_OPEN_DURATION_IN_MILLISECONDS = 3000;

// ---------------- LED RGB de 4 patas (220 ohm por color) ----------------
constexpr int RGB_RED_PIN = 13;
constexpr int RGB_GREEN_PIN = 14;
constexpr int RGB_BLUE_PIN = 15;
constexpr bool RGB_COMMON_ANODE = true;     // el de este montaje enciende con la pata larga a 3V3
constexpr uint32_t RGB_PWM_FREQUENCY_IN_HERTZ = 5000;
constexpr unsigned long RGB_STEP_IN_MILLISECONDS = 10;   // 510 pasos x 10 ms = ~5 s de rojo a azul

// ---------------- Malla de LEDs 3x3 ----------------
// Cada fila la conmuta un NPN: GPIO -> 1k -> base. HIGH = fila encendida.
constexpr uint8_t MATRIX_ROW_COUNT = 3;
constexpr int MATRIX_ROW_PINS[MATRIX_ROW_COUNT] = {16, 17, 2};   // GPIO2 tambien enciende el LED azul de la placa

// ---------------- Luz de presencia: HC-SR04 + 3 LEDs blancos ----------------
// HC-SR04 a 5V. ECHO sale a 5V: entra al GPIO34 por un divisor 1k (arriba) / 2k (abajo).
// Los 3 LEDs van en paralelo desde 5V (100 ohm cada uno) y los conmuta un BC548:
// GPIO33 -> 1k -> base, emisor a GND. Duty > 0 = LEDs encendidos.
constexpr int ULTRASONIC_TRIGGER_PIN = 32;
constexpr int ULTRASONIC_ECHO_PIN = 34;      // solo entrada, sirve para el ECHO
constexpr int PRESENCE_LIGHT_PIN = 33;
constexpr float PRESENCE_DISTANCE_IN_CENTIMETERS = 80.0f;        // mas cerca que esto = hay alguien
constexpr uint8_t PRESENCE_REQUIRED_HITS = 3;                    // lecturas seguidas para encender (filtra falsos)
constexpr unsigned long PRESENCE_HOLD_IN_MILLISECONDS = 10000;   // sigue encendida tras la ultima deteccion
constexpr uint8_t PRESENCE_LIGHT_BRIGHTNESS = 255;               // 0-255
constexpr uint32_t PRESENCE_FADE_IN_IN_MILLISECONDS = 400;
constexpr uint32_t PRESENCE_FADE_OUT_IN_MILLISECONDS = 1500;
constexpr uint32_t PRESENCE_PWM_FREQUENCY_IN_HERTZ = 5000;
// true: imprime por serie la ultima distancia medida cada segundo (para calibrar el umbral)
constexpr bool PRESENCE_DEBUG_LOG = true;
constexpr unsigned long PRESENCE_DEBUG_LOG_INTERVAL_IN_MILLISECONDS = 1000;

// ---------------- Pantalla y planificador ----------------
constexpr unsigned long CARD_SCREEN_DURATION_IN_MILLISECONDS = 3000;
constexpr unsigned long DISPLAY_REFRESH_IN_MILLISECONDS = 500;
constexpr unsigned long SPLASH_DURATION_IN_MILLISECONDS = 1500;

// Periodo del timer de Device. Cada tick atiende un slot en round-robin,
// con 4 slots (RFID, reloj del nodo, DHT, ultrasonico) cada uno se atiende cada 40 ms.
constexpr unsigned long SAMPLING_INTERVAL_IN_MILLISECONDS = 10;
// Mensajes en espera de publicarse (2 nodos: 2 announces + 2 heartbeats + 3 lecturas + acks)
constexpr uint8_t TELEMETRY_QUEUE_LENGTH = 16;

// ---------------- Red (Wi-Fi + MQTT con el Edge Gateway) ----------------
// Credenciales y broker en Secrets.h. Topicos: {MQTT_TOPIC_PREFIX}/nodes/{deviceId}/{canal}
// El prefijo debe coincidir con EDGE_MQTT_TOPIC_PREFIX del Edge Gateway. Es el mismo del nodo de riego
// de Wokwi, asi el edge de la nube (broker.hivemq.com) recibe a los dos.
constexpr const char* MQTT_TOPIC_PREFIX = "edifika-upc-202620/v1";
// Identidad: el deviceId sale de la MAC del chip (esp32-xxxxxx), asi un mismo firmware sirve
// para todas las placas. Fijarlo solo para una placa registrada antes del descubrimiento.
constexpr const char* DEVICE_ID_OVERRIDE = "";
constexpr const char* DEVICE_MODEL = "door-node";
// La placa actua como dos nodos: la puerta de entrada ({deviceId}) y la sala recreativa
// ({deviceId}{sufijo}). Cada uno se adopta por separado; mientras la sala esta RESERVADA
// todo lo que publica la placa (tarjetas, lecturas) sale con el id de la sala
constexpr const char* ROOM_NODE_SUFFIX = "-r";
constexpr const char* ROOM_DEVICE_MODEL = "room-node";
constexpr const char* FIRMWARE_VERSION = "v0.7.0";
// El nodo se anuncia al conectarse y, mientras no este adoptado, cada minuto
constexpr unsigned long ANNOUNCE_INTERVAL_IN_MILLISECONDS = 60000;
constexpr unsigned long HEARTBEAT_INTERVAL_IN_MILLISECONDS = 10000;
constexpr unsigned long MIN_HEARTBEAT_GAP_IN_MILLISECONDS = 1000;   // heartbeat inmediato al reconectar, como maximo 1 por segundo
constexpr unsigned long READINGS_INTERVAL_IN_MILLISECONDS = 10000;
constexpr unsigned long ACCESS_RESULT_TIMEOUT_IN_MILLISECONDS = 5000;
constexpr unsigned long DECISION_FEEDBACK_IN_MILLISECONDS = 2000;
constexpr const char* NTP_SERVER = "pool.ntp.org";   // hora UTC para el campo "ts"

// true: cualquier tarjeta abre en el acto (modo prueba). false: solo abre cuando el
// Edge Gateway responde con el comando "unlock" tras validar la tarjeta.
constexpr bool UNLOCK_ON_ANY_CARD = false;

} // namespace NodeConfig

#endif // NODE_CONFIG_H
