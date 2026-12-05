/**
 * @file EdifikaNode.cpp
 * @brief Implements the event/command orchestration of the Edifika node.
 */

#include "EdifikaNode.h"
#include "../config/Secrets.h"
#include <time.h>
#include <sys/time.h>
#include <WiFi.h>

using namespace NodeConfig;

EdifikaNode::EdifikaNode()
    : Device(SAMPLING_INTERVAL_IN_MILLISECONDS),
      doorLockRelay(LOCK_RELAY_PIN, LOCK_RELAY_ACTIVE_LOW),
      buzzer(BUZZER_PIN),
      statusRgbLed(RGB_RED_PIN, RGB_GREEN_PIN, RGB_BLUE_PIN, RGB_COMMON_ANODE, RGB_PWM_FREQUENCY_IN_HERTZ),
      matrixRowLeds{Led(MATRIX_ROW_PINS[0]), Led(MATRIX_ROW_PINS[1]), Led(MATRIX_ROW_PINS[2])},
      presenceLights(PRESENCE_LIGHT_PIN, PRESENCE_LIGHT_BRIGHTNESS, PRESENCE_FADE_IN_IN_MILLISECONDS,
                     PRESENCE_FADE_OUT_IN_MILLISECONDS, PRESENCE_PWM_FREQUENCY_IN_HERTZ),
      climateSensor(DHT_PIN, DHT_MODEL, this),
      accessCardReader(RFID_SS_PIN, RFID_RESET_PIN, RFID_SCK_PIN, RFID_MISO_PIN, RFID_MOSI_PIN, this),
      presenceSensor(ULTRASONIC_TRIGGER_PIN, ULTRASONIC_ECHO_PIN, this),
      statusDisplay(OLED_I2C_ADDRESS, OLED_WIDTH, OLED_HEIGHT),
      identity(DEVICE_ID_OVERRIDE),
      roomIdentity(DEVICE_ID_OVERRIDE, ROOM_NODE_SUFFIX),
      wifiDriver(Secrets::WIFI_SSID, Secrets::WIFI_PASSWORD),
      edgeGateway(wifiDriver, wifiDriver.getNetworkSocket(), Secrets::MQTT_BROKER_HOST, Secrets::MQTT_BROKER_PORT,
                  identity.deviceId(), roomIdentity.deviceId()),
      doorPresentation(ACCESS_RESULT_TIMEOUT_IN_MILLISECONDS, DECISION_FEEDBACK_IN_MILLISECONDS),
      presenceLight(PRESENCE_DISTANCE_IN_CENTIMETERS, PRESENCE_REQUIRED_HITS, PRESENCE_HOLD_IN_MILLISECONDS),
      enrollmentOwner(LogicalNode::Entrance),
      lockOpenedTimestamp(0),
      lockOpenDurationInMilliseconds(LOCK_OPEN_DURATION_IN_MILLISECONDS),
      lastHeartbeatTimestamp{0, 0},
      lastAnnounceTimestamp{0, 0},
      brokerSessionWasActive(false),
      lastReadingsTimestamp(0),
      lastRenderTimestamp(0),
      temporaryMessageTimestamp(0),
      temporaryMessageActive(false),
      climateAvailable(false),
      lastPresenceLogTimestamp(0),
      distanceReadingsSinceLog(0),
      lastReportedLightState(-1)
{
    temporaryMessageText[0] = '\0';
}

void EdifikaNode::begin() {
    statusRgbLed.handle(RgbLed::TURN_OFF_COMMAND);   // the RGB LED is only lit while the door is RESERVED

    // Startup beep: if it does not sound here, the problem is the buzzer/wiring, not the RFID
    Serial.println("Probando buzzer...");
    beep(STARTUP_BEEP_DURATION_IN_MILLISECONDS);

    // Startup flash: if the white LEDs do not light here, the problem is the NPN/LED wiring, not the HC-SR04
    Serial.println("Probando luces de presencia...");
    presenceLights.handle(DimmableLed::FADE_IN_COMMAND);
    presenceLights.update(millis());
    delay(PRESENCE_FADE_IN_IN_MILLISECONDS + 600);
    presenceLights.handle(DimmableLed::FADE_OUT_COMMAND);
    presenceLights.update(millis());

    if (accessCardReader.isConnected()) {
        Serial.printf("RC522 listo (version 0x%02X)\n", accessCardReader.getFirmwareVersion());
    } else {
        Serial.println("No encuentro el RC522. Revisa cableado y que este a 3.3V");
    }

    if (!statusDisplay.isReady()) {
        Serial.println("No encuentro la OLED");
        while (true) delay(1000);
    }
    statusDisplay.setMessage("Iniciando...");
    statusDisplay.handle(OledDisplay::SHOW_MESSAGE_COMMAND);

    // Both logical nodes boot unadopted: inert until the gateway answers each one with `mode`
    Serial.printf("Nodo entrada %s  MAC %s  codigo %s\n", identity.deviceId(), identity.mac(), identity.pairingCode());
    Serial.printf("Nodo sala    %s  MAC %s  codigo %s\n", roomIdentity.deviceId(), roomIdentity.mac(), roomIdentity.pairingCode());
    syncRegistration();

    Serial.printf("Conectando a Wi-Fi \"%s\"...\n", Secrets::WIFI_SSID);
    wifiDriver.connect();                 // asynchronous; maintainNetwork() follows it up
    configTime(0, 0, NTP_SERVER);         // UTC clock for the "ts" field once Wi-Fi is up
    delay(SPLASH_DURATION_IN_MILLISECONDS);

    appendSensorToScheduler(&accessCardReader, Sensor::MEASURE_DATA_REQUESTED_EVENT_IDENTIFIER);
    appendSensorToScheduler(this, DEVICE_TICK_EVENT_IDENTIFIER);
    appendSensorToScheduler(&climateSensor, Sensor::MEASURE_DATA_REQUESTED_EVENT_IDENTIFIER);
    appendSensorToScheduler(&presenceSensor, Sensor::MEASURE_DATA_REQUESTED_EVENT_IDENTIFIER);
    // Two logical nodes double announces and heartbeats on every new session
    initializeAsynchronousEngine(TELEMETRY_QUEUE_LENGTH);
}

void EdifikaNode::on(Event event) {
    switch (event.identifier) {
        case RfidReader::CARD_DETECTED_EVENT_IDENTIFIER:
            onCardDetected();
            break;
        case Sensor::DATA_READ_EVENT_IDENTIFIER:
            // The DHT and the HC-SR04 share DATA_READ; the ultrasonic one carries its trigger pin
            if (event.sourceId == ULTRASONIC_TRIGGER_PIN) {
                onDistanceRead();
            } else {
                onClimateRead();
            }
            break;
        case DEVICE_TICK_EVENT_IDENTIFIER:
            onDeviceTick();
            break;
        default:
            break;
    }
}

void EdifikaNode::handle(Command command) {
    if (command == UNLOCK_DOOR_COMMAND) {
        unlockDoor();
    }
}

void EdifikaNode::maintainNetwork() {
    edgeGateway.maintainSession();
}

void EdifikaNode::processQueuedTelemetryData(const TelemetryPackage* rawQueueItemPayload) const {
    const auto* nodeMessage = static_cast<const NodeMessage*>(rawQueueItemPayload);
    if (!edgeGateway.publish(*nodeMessage)) {
        Serial.printf("Sin publicar (%s): sin conexion con el broker\n", nodeMessage->getChannel());
    }
}

void EdifikaNode::enqueueNodeMessage(NodeMessage* nodeMessage, LogicalNode origin) const {
    nodeMessage->setOrigin(identityOf(origin).deviceId());
    TelemetryPackage* telemetryPackage = nodeMessage;
    if (!enqueueTelemetryPayload(&telemetryPackage)) {
        delete telemetryPackage;   // queue full: the network worker is behind, drop it
    }
}

const NodeIdentity& EdifikaNode::identityOf(LogicalNode node) const {
    return node == LogicalNode::Room ? roomIdentity : identity;
}

void EdifikaNode::syncRegistration() {
    char pending[48] = "";
    if (!routing.allRegistered()) {
        // e.g. "Sin registrar\nE 1234  S 5678"; an adopted node shows "ok" instead of its code
        snprintf(pending, sizeof(pending), "Sin registrar\nE %s  S %s",
                 routing.isRegistered(LogicalNode::Entrance) ? "ok" : identity.pairingCode(),
                 routing.isRegistered(LogicalNode::Room) ? "ok" : roomIdentity.pairingCode());
    }
    doorPresentation.setRegistration(routing.canReportData(), pending);
}

// ---------------- event reactions ----------------
void EdifikaNode::onCardDetected() {
    Serial.printf("Tarjeta: %s  (%s)\n", accessCardReader.getUid(), accessCardReader.getCardType());

    // A node that is not adopted is inert: cards are neither evaluated nor reported
    if (!doorPresentation.isRegistered()) {
        Serial.println("Nodo sin registrar: tarjeta ignorada");
        return;
    }

    // Enrollment mode: the card is reported for registration; no access is evaluated
    // and the lock stays closed (the beep comes from the presentation frame)
    if (doorPresentation.onEnrollmentCard(millis())) {
        // Reported by the node whose enrollment window is open, which is the one the cloud expects
        enqueueNodeMessage(new EnrollmentReadMessage(accessCardReader.getCompactUid()), enrollmentOwner);
        statusDisplay.setDetectedCard(accessCardReader.getUid(), accessCardReader.getCardType());
        Serial.println("Tarjeta capturada en modo registro");
        return;
    }

    if (!doorPresentation.onCardRead(millis())) {
        return;
    }

    beep(150);
    // Free room: the entrance evaluates the card; reserved room: the room's whitelist does
    LogicalNode owner = routing.dataOwner();
    Serial.printf("Intento de acceso como %s\n", identityOf(owner).deviceId());
    enqueueNodeMessage(new AccessAttemptMessage(accessCardReader.getCompactUid()), owner);
    if (UNLOCK_ON_ANY_CARD) {
        unlockDoor(LOCK_OPEN_DURATION_IN_MILLISECONDS);
    }

    statusDisplay.setDetectedCard(accessCardReader.getUid(), accessCardReader.getCardType());
    statusDisplay.setHeadline("Validando...");
    statusDisplay.handle(OledDisplay::SHOW_HEADLINE_COMMAND);
}

void EdifikaNode::onClimateRead() {
    climateAvailable = true;
    float temperature = climateSensor.getTemperatureInCelsius();
    float humidity = climateSensor.getRelativeHumidityInPercentage();
    statusDisplay.setClimate(temperature, humidity);
    Serial.printf("T=%.1f C  H=%.0f %%\n", temperature, humidity);
}

// Presence lights work even before adoption: they are plain lighting, not access control
void EdifikaNode::onDistanceRead() {
    distanceReadingsSinceLog++;
    bool wasOn = presenceLight.isOn();
    presenceLight.onDistance(presenceSensor.getDistanceInCentimeters(), millis());
    if (!wasOn && presenceLight.isOn()) {
        Serial.printf("Presencia a %.0f cm: luces encendidas\n", presenceSensor.getDistanceInCentimeters());
    }
}

void EdifikaNode::onDeviceTick() {
    doorPresentation.onBrokerSession(edgeGateway.isSessionActive());
    processRemoteCommands();
    bool sessionActive = edgeGateway.isSessionActive();
    bool sessionJustStarted = sessionActive && !brokerSessionWasActive;
    brokerSessionWasActive = sessionActive;
    updateAnnounce(sessionActive, sessionJustStarted);
    updateHeartbeat(sessionActive, sessionJustStarted);
    updateReadings();
    updateDoorLock();

    PresentationFrame frame = doorPresentation.tick(millis());

    if (frame.ledOn) {
        statusRgbLed.setColor(frame.ledColor.red, frame.ledColor.green, frame.ledColor.blue);
        statusRgbLed.handle(RgbLed::APPLY_COLOR_COMMAND);
    } else if (statusRgbLed.isActive()) {
        statusRgbLed.handle(RgbLed::TURN_OFF_COMMAND);   // off outside RESERVED
    }

    if (frame.lockShouldOpen) {
        unlockDoor(frame.lockDurationInMilliseconds > 0 ? frame.lockDurationInMilliseconds : LOCK_OPEN_DURATION_IN_MILLISECONDS);
    }

    if (frame.beep) {
        playBuzzerPattern(frame.beepPattern);
    }

    updateMatrixRows();
    updatePresenceLights();
    updateDisplay(frame);
}

// ---------------- network ----------------
// Commands arrive on the loop task and are executed here, on the hardware worker,
// so actuators are only ever touched from one task
void EdifikaNode::processRemoteCommands() {
    NodeCommand cmd;
    while (edgeGateway.receiveRemoteCommand(cmd)) {
        bool hasCommandId = (cmd.commandId[0] != '\0');
        const char* ackStatus = "OK";
        const char* ackDetail = "";
        LogicalNode source = cmd.sourceNode == 1 ? LogicalNode::Room : LogicalNode::Entrance;

        if (!NodeRouting::accepts(source, cmd.type)) {
            // The RGB LED belongs to the room: the entrance node has none
            if (hasCommandId) {
                enqueueNodeMessage(new CommandAckMessage(cmd.commandId, "FAILED", "no rgb on entrance"), source);
            }
            continue;
        }

        switch (cmd.type) {
            case NodeCommandType::AccessResult:
                doorPresentation.onAccessResult(cmd, millis());
                break;

            case NodeCommandType::Mode: {
                bool wasRegistered = routing.isRegistered(source);
                routing.onAdopted(source);
                if (source == LogicalNode::Room) {
                    // Only the room is reservable: its mode drives the LED and who speaks for the board
                    bool wasReserved = routing.isRoomReserved();
                    routing.onRoomMode(cmd.mode);
                    doorPresentation.onMode(cmd.mode, cmd.hasColor, cmd.color);
                    if (wasReserved != routing.isRoomReserved()) {
                        Serial.printf("Sala %s: la placa publica como %s\n",
                                      routing.isRoomReserved() ? "RESERVADA" : "libre",
                                      identityOf(routing.dataOwner()).deviceId());
                    }
                } else if (cmd.mode == DoorMode::Reserved) {
                    Serial.println("La entrada no es reservable: modo RESERVED ignorado");
                }
                syncRegistration();
                if (!wasRegistered) Serial.printf("Nodo %s adoptado por el gateway\n", identityOf(source).deviceId());
                break;
            }

            case NodeCommandType::Identify:
                doorPresentation.onIdentify(cmd.durationInMilliseconds, millis());
                Serial.println("Identificando placa");
                break;

            case NodeCommandType::Rgb:
                if (!doorPresentation.onRgb(cmd.color)) {
                    ackStatus = "FAILED";
                    ackDetail = "not reserved";
                }
                break;

            case NodeCommandType::Maintenance:
                doorPresentation.onMaintenance(cmd.active, cmd.message);
                break;

            case NodeCommandType::Unlock:
                unlockDoor(cmd.durationInMilliseconds > 0 ? cmd.durationInMilliseconds : LOCK_OPEN_DURATION_IN_MILLISECONDS);
                break;

            case NodeCommandType::Display:
                strncpy(temporaryMessageText, cmd.message, sizeof(temporaryMessageText) - 1);
                temporaryMessageText[sizeof(temporaryMessageText) - 1] = '\0';
                temporaryMessageTimestamp = millis();
                temporaryMessageActive = true;
                statusDisplay.setMessage(temporaryMessageText);
                statusDisplay.handle(OledDisplay::SHOW_MESSAGE_COMMAND);
                break;

            case NodeCommandType::Alert:
                if (cmd.message[0] != '\0') {
                    strncpy(temporaryMessageText, cmd.message, sizeof(temporaryMessageText) - 1);
                    temporaryMessageText[sizeof(temporaryMessageText) - 1] = '\0';
                    temporaryMessageTimestamp = millis();
                    temporaryMessageActive = true;
                    statusDisplay.setMessage(temporaryMessageText);
                    statusDisplay.handle(OledDisplay::SHOW_MESSAGE_COMMAND);
                }
                if (cmd.active) {
                    playBuzzerPattern(cmd.buzzerPattern);
                }
                break;

            case NodeCommandType::Buzzer:
                playBuzzerPattern(cmd.buzzerPattern);
                break;

            case NodeCommandType::TimeSync:
                if (cmd.epochSeconds > 0) {
                    struct timeval tv;
                    tv.tv_sec = static_cast<time_t>(cmd.epochSeconds);
                    tv.tv_usec = 0;
                    settimeofday(&tv, nullptr);
                }
                break;

            case NodeCommandType::Enroll:
                if (!doorPresentation.onEnroll(cmd.active, cmd.durationInMilliseconds, millis())) {
                    ackStatus = "FAILED";
                    ackDetail = "maintenance";
                } else {
                    if (cmd.active) enrollmentOwner = source;
                    Serial.println(cmd.active ? "Modo registro activado" : "Modo registro desactivado");
                }
                break;

            case NodeCommandType::Unsupported:
                ackStatus = "FAILED";
                ackDetail = "unsupported command";
                break;

            case NodeCommandType::Invalid:
                ackStatus = "FAILED";
                ackDetail = cmd.error;
                break;
        }

        if (hasCommandId) {
            enqueueNodeMessage(new CommandAckMessage(cmd.commandId, ackStatus, ackDetail), source);
        }
    }
}

void EdifikaNode::updateAnnounce(bool sessionActive, bool sessionJustStarted) {
    if (!sessionActive) return;
    // Always on a new broker session (the gateway answers an adopted node with `mode`),
    // and every minute while the node is still waiting to be adopted
    // Each logical node announces itself, so the admin adopts both from the discovery list
    unsigned long now = millis();
    for (uint8_t i = 0; i < LOGICAL_NODE_COUNT; ++i) {
        LogicalNode node = static_cast<LogicalNode>(i);
        unsigned long sinceLast = now - lastAnnounceTimestamp[i];
        bool dueBySession = sessionJustStarted
            && (lastAnnounceTimestamp[i] == 0 || sinceLast >= MIN_HEARTBEAT_GAP_IN_MILLISECONDS);
        bool dueByPeriod = !routing.isRegistered(node)
            && (lastAnnounceTimestamp[i] == 0 || sinceLast >= ANNOUNCE_INTERVAL_IN_MILLISECONDS);
        if (!dueBySession && !dueByPeriod) continue;
        lastAnnounceTimestamp[i] = now;
        const NodeIdentity& nodeIdentity = identityOf(node);
        enqueueNodeMessage(new AnnounceMessage(nodeIdentity.deviceId(), nodeIdentity.mac(), FIRMWARE_VERSION,
                                               node == LogicalNode::Room ? ROOM_DEVICE_MODEL : DEVICE_MODEL,
                                               nodeIdentity.pairingCode(), accessCardReader.isConnected(),
                                               WiFi.localIP().toString().c_str(), WiFi.RSSI()),
                           node);
    }
}

void EdifikaNode::updateHeartbeat(bool sessionActive, bool sessionJustStarted) {
    if (!sessionActive) return;

    // A new broker session (boot or reconnection) reports its state at once, so the
    // gateway can re-send the latest door mode without waiting for the next period
    // isSessionActive() also reads false while the session mutex is busy, so an early
    // heartbeat is still spaced by MIN_HEARTBEAT_GAP_IN_MILLISECONDS
    // Both nodes keep their heartbeat even while the other one speaks for the board,
    // so neither is ever marked offline. Only the room can be RESERVED
    unsigned long now = millis();
    for (uint8_t i = 0; i < LOGICAL_NODE_COUNT; ++i) {
        LogicalNode node = static_cast<LogicalNode>(i);
        unsigned long sinceLast = now - lastHeartbeatTimestamp[i];
        bool dueByPeriod = lastHeartbeatTimestamp[i] == 0 || sinceLast >= HEARTBEAT_INTERVAL_IN_MILLISECONDS;
        bool dueBySession = sessionJustStarted && sinceLast >= MIN_HEARTBEAT_GAP_IN_MILLISECONDS;
        if (!dueByPeriod && !dueBySession) continue;
        lastHeartbeatTimestamp[i] = now;

        bool reserved = node == LogicalNode::Room && routing.isRoomReserved();
        char ledColor[8] = "";
        if (reserved) CommandParser::formatHexColor(doorPresentation.reservedLedColor(), ledColor);
        enqueueNodeMessage(new HeartbeatMessage(identityOf(node).deviceId(), FIRMWARE_VERSION,
                                                reserved ? "RESERVED" : "FREE_ACCESS", ledColor),
                           node);
    }
}

void EdifikaNode::updateReadings() {
    // An unadopted node is inert: no telemetry until the gateway adopts it
    // Readings belong to whichever node speaks for the board (the room while it is reserved)
    if (!climateAvailable || !routing.canReportData() || !edgeGateway.isSessionActive()) return;
    unsigned long now = millis();
    if (lastReadingsTimestamp != 0 && now - lastReadingsTimestamp < READINGS_INTERVAL_IN_MILLISECONDS) return;
    lastReadingsTimestamp = now;
    float temperature = climateSensor.getTemperatureInCelsius();
    float humidity = climateSensor.getRelativeHumidityInPercentage();
    LogicalNode owner = routing.dataOwner();
    enqueueNodeMessage(new SensorReadingMessage("temperature", temperature, "°C"), owner);
    enqueueNodeMessage(new SensorReadingMessage("humidity", humidity, "%"), owner);
    // The HC-SR04 distance is not published: the edge reads `ultrasonic` as a water tank
    // level and a presence distance would raise false `water_level_critical` alerts
}

// ---------------- lock ----------------
// Energizes the lock lockOpenDurationInMilliseconds without blocking the rest of the node
void EdifikaNode::unlockDoor(unsigned long durationInMilliseconds) {
    lockOpenDurationInMilliseconds = durationInMilliseconds > 0 ? durationInMilliseconds : LOCK_OPEN_DURATION_IN_MILLISECONDS;
    lockOpenedTimestamp = millis();
    doorLockRelay.handle(Relay::ENERGIZE_COMMAND);
    Serial.println("Cerradura abierta");
}

void EdifikaNode::updateDoorLock() {
    if (doorLockRelay.isEnergized() && millis() - lockOpenedTimestamp >= lockOpenDurationInMilliseconds) {
        doorLockRelay.handle(Relay::RELEASE_COMMAND);
        Serial.println("Cerradura cerrada");
    }
}

// ---------------- buzzer ----------------
// tone() with a duration stops by itself, so the beep does not block
void EdifikaNode::beep(unsigned long durationInMilliseconds) {
    Serial.println("Beep");
    buzzer.setTone(BUZZER_FREQUENCY_IN_HERTZ, durationInMilliseconds);
    buzzer.handle(Buzzer::PLAY_TONE_COMMAND);
}

void EdifikaNode::playBuzzerPattern(BuzzerPattern pattern) {
    switch (pattern) {
        case BuzzerPattern::Granted:
            beep(150);
            break;
        case BuzzerPattern::Denied:
            beep(150);
            delay(200);
            beep(150);
            break;
        case BuzzerPattern::Alert:
            for (int i = 0; i < 3; ++i) {
                beep(300);
                delay(350);
            }
            break;
        case BuzzerPattern::Off:
            break;
    }
}

// ---------------- 3x3 matrix ----------------
void EdifikaNode::updateMatrixRows() {
    bool hot = climateAvailable && climateSensor.getTemperatureInCelsius() >= HIGH_TEMPERATURE_IN_CELSIUS;
    bool humid = climateAvailable && climateSensor.getRelativeHumidityInPercentage() >= HIGH_HUMIDITY_IN_PERCENTAGE;

    switchLed(matrixRowLeds[0], doorLockRelay.isEnergized());   // row 1: lock open
    switchLed(matrixRowLeds[1], hot);                           // row 2: high temperature
    switchLed(matrixRowLeds[2], humid);                         // row 3: high humidity
}

// ---------------- presence lights ----------------
void EdifikaNode::updatePresenceLights() {
    unsigned long now = millis();
    bool turnOn = presenceLight.tick(now);
    if (presenceLights.isActive() != turnOn) {
        presenceLights.handle(turnOn ? DimmableLed::FADE_IN_COMMAND : DimmableLed::FADE_OUT_COMMAND);
        if (!turnOn) Serial.println("Sin presencia: luces apagadas");
    }
    // Report the lights state whenever it differs from the last one sent (1 = on, 0 = off): every
    // change, the state at adoption and the final state after a disconnection. Same rule as the
    // climate readings: only an adopted node with a broker session reports, under the node that
    // speaks for the board (the room while it is reserved).
    int8_t lightState = turnOn ? 1 : 0;
    if (lightState != lastReportedLightState && routing.canReportData() && edgeGateway.isSessionActive()) {
        enqueueNodeMessage(new SensorReadingMessage("light", static_cast<float>(lightState), "state"),
                           routing.dataOwner());
        lastReportedLightState = lightState;
    }
    presenceLights.update(now);
    statusDisplay.setPresence(presenceSensor.getDistanceInCentimeters(), turnOn);   // shown on the next dashboard refresh

    if (PRESENCE_DEBUG_LOG && now - lastPresenceLogTimestamp >= PRESENCE_DEBUG_LOG_INTERVAL_IN_MILLISECONDS) {
        lastPresenceLogTimestamp = now;
        // -1 cm and 0 readings = no echo ever received (check TRIG/ECHO/5V/divider)
        Serial.printf("Ultrasonico: %.1f cm, %lu lecturas nuevas en 1 s, luces %s\n",
                      presenceSensor.getDistanceInCentimeters(),
                      static_cast<unsigned long>(distanceReadingsSinceLog),
                      turnOn ? "ON" : "OFF");
        distanceReadingsSinceLog = 0;
    }
}

void EdifikaNode::switchLed(Led& led, bool turnOn) {
    if (led.isActive() != turnOn) {
        led.handle(turnOn ? Led::TURN_ON_COMMAND : Led::TURN_OFF_COMMAND);
    }
}

// ---------------- display ----------------
void EdifikaNode::updateDisplay(const PresentationFrame& frame) {
    unsigned long now = millis();
    if (temporaryMessageActive && now - temporaryMessageTimestamp >= 3000) {
        temporaryMessageActive = false;
    }

    if (temporaryMessageActive) {
        statusDisplay.setMessage(temporaryMessageText);
        statusDisplay.handle(OledDisplay::SHOW_MESSAGE_COMMAND);
        return;
    }

    if (frame.headline != nullptr) {
        statusDisplay.setHeadline(frame.headline);
        statusDisplay.handle(OledDisplay::SHOW_HEADLINE_COMMAND);
        return;
    }

    if (now - lastRenderTimestamp >= DISPLAY_REFRESH_IN_MILLISECONDS) {
        lastRenderTimestamp = now;
        statusDisplay.handle(OledDisplay::SHOW_DASHBOARD_COMMAND);
    }
}
