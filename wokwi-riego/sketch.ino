#include <ModestIoT.h>
#include <WiFi.h>
#include <PubSubClient.h>
#include <time.h>

// Riego automatico de Edifika (simulado en Wokwi).
// Los potenciometros representan la humedad del suelo de dos zonas (0% seco, 100% humedo).
// Los reles y LEDs representan los aspersores: se activan cuando la humedad baja del umbral.
//
// Publica en el broker publico HiveMQ siguiendo el contrato MQTT del Edge Gateway (v1):
//   {PREFIJO}/nodes/{deviceId}/heartbeat  {v, deviceId, ts, fw}
//   {PREFIJO}/nodes/{deviceId}/readings   {v, deviceId, ts, sensor, value, unit}
// Cada zona es un dispositivo: riego-wokwi-z1 y riego-wokwi-z2 (registrados como IRRIGATION).
// sensor "soil_moisture" (%) cada minuto o si cambia 3 puntos; "sprinkler" (1/0) en cada cambio.
// El Edge Gateway de la PC (suscrito al mismo PREFIJO) lo reenvia a la nube.

static const char* BROKER = "broker.hivemq.com";
static const char* PREFIJO = "edifika-upc-202620/v1";
static const char* FIRMWARE = "riego-0.1.0";

class Riego : public Device {
private:
  static constexpr int PIN_HUMEDAD_1 = 34;
  static constexpr int PIN_HUMEDAD_2 = 35;
  static constexpr int PIN_ASPERSOR_1 = 16;
  static constexpr int PIN_ASPERSOR_2 = 17;
  static constexpr int EVENTO_REVISAR_RIEGO = 410;
  static constexpr int UMBRAL_HUMEDAD = 35;
  static constexpr unsigned long LATIDO_MS = 15000;
  static constexpr unsigned long HUMEDAD_MS = 60000;
  static constexpr int CAMBIO_HUMEDAD = 3;

  struct Zona {
    const char* id;
    int pinHumedad;
    Led* aspersor;
    int ultimaHumedad;      // -1 = aun no enviada
    int ultimoAspersor;     // -1 = aun no enviado
    unsigned long humedadEnviadaMs;
  };

  Led aspersor1;
  Led aspersor2;
  Zona zonas[2];
  WiFiClient conexion;
  PubSubClient mqtt;
  unsigned long latidoMs = 0;

  // ts en segundos epoch si el reloj ya se sincronizo por NTP; si no, null (el gateway pone su hora)
  String marcaDeTiempo() {
    time_t ahora = time(nullptr);
    return ahora > 1700000000 ? String((long)ahora) : String("null");
  }

  void publicar(const Zona& zona, const char* canal, const String& cuerpo) {
    String topico = String(PREFIJO) + "/nodes/" + zona.id + "/" + canal;
    String mensaje = String("{\"v\":1,\"deviceId\":\"") + zona.id + "\",\"ts\":" + marcaDeTiempo() + cuerpo + "}";
    mqtt.publish(topico.c_str(), mensaje.c_str());
  }

  bool conectar() {
    if (WiFi.status() != WL_CONNECTED) return false;
    if (!mqtt.connected()) {
      String cliente = "edifika-riego-" + String((uint32_t)ESP.getEfuseMac(), HEX);
      if (!mqtt.connect(cliente.c_str())) return false;
      latidoMs = 0;
      for (Zona& zona : zonas) { zona.ultimaHumedad = -1; zona.ultimoAspersor = -1; }
    }
    mqtt.loop();
    return true;
  }

public:
  Riego()
    : Device(1000),
      aspersor1(PIN_ASPERSOR_1, false, this),
      aspersor2(PIN_ASPERSOR_2, false, this),
      zonas{{"riego-wokwi-z1", PIN_HUMEDAD_1, &aspersor1, -1, -1, 0},
            {"riego-wokwi-z2", PIN_HUMEDAD_2, &aspersor2, -1, -1, 0}},
      mqtt(conexion) {

    pinMode(PIN_HUMEDAD_1, INPUT);
    pinMode(PIN_HUMEDAD_2, INPUT);

    // Configurar red y registrar evento antes de iniciar el motor.
    mqtt.setServer(BROKER, 1883);
    WiFi.begin("Wokwi-GUEST", "", 6);
    configTime(0, 0, "pool.ntp.org");
    appendSensorToScheduler(this, EVENTO_REVISAR_RIEGO);
    initializeAsynchronousEngine();
  }

  void on(Event event) override {
    if (event.identifier != EVENTO_REVISAR_RIEGO) return;

    bool enLinea = conectar();
    unsigned long ahora = millis();
    bool latido = enLinea && (latidoMs == 0 || ahora - latidoMs >= LATIDO_MS);
    if (latido) latidoMs = ahora;

    for (Zona& zona : zonas) {
      int humedad = map(analogRead(zona.pinHumedad), 0, 4095, 0, 100);
      bool regar = humedad < UMBRAL_HUMEDAD;
      zona.aspersor->handle(regar ? Led::TURN_ON_COMMAND : Led::TURN_OFF_COMMAND);
      Serial.printf("%s: humedad %d%%, aspersor %s\n", zona.id, humedad, regar ? "ON" : "OFF");

      if (!enLinea) continue;
      if (latido) {
        publicar(zona, "heartbeat", String(",\"fw\":\"") + FIRMWARE + "\"");
      }
      if (zona.ultimaHumedad < 0 || abs(humedad - zona.ultimaHumedad) >= CAMBIO_HUMEDAD
          || ahora - zona.humedadEnviadaMs >= HUMEDAD_MS) {
        publicar(zona, "readings", ",\"sensor\":\"soil_moisture\",\"value\":" + String(humedad) + ",\"unit\":\"%\"");
        zona.ultimaHumedad = humedad;
        zona.humedadEnviadaMs = ahora;
      }
      if (zona.ultimoAspersor != (int)regar) {
        publicar(zona, "readings", String(",\"sensor\":\"sprinkler\",\"value\":") + (regar ? "1" : "0") + ",\"unit\":\"state\"");
        zona.ultimoAspersor = regar;
      }
    }
  }
};

Riego* riego;

void setup() {
  Serial.begin(115200);
  riego = new Riego();
}

void loop() {
  vTaskDelay(portTICK_PERIOD_MS);
}
