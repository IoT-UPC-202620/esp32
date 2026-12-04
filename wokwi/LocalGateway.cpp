/**
 * @file LocalGateway.cpp
 * @brief Implementa el Edge Gateway simulado (doble nodo) y la consola de comandos por el Monitor serie.
 */

#include "LocalGateway.h"
#include <ctype.h>
#include <stdio.h>
#include <string.h>

namespace {

// Separa "verbo resto": devuelve el resto (sin espacios iniciales) y termina el verbo en '\0'
char* splitVerb(char* line) {
    char* rest = line;
    while (*rest != '\0' && *rest != ' ') {
        *rest = static_cast<char>(tolower(static_cast<unsigned char>(*rest)));
        rest++;
    }
    if (*rest == ' ') {
        *rest++ = '\0';
        while (*rest == ' ') rest++;
    }
    return rest;
}

void normalizeColor(const char* text, char* destination) {
    // Acepta "#00FF88" o "00FF88"
    if (text[0] == '#') snprintf(destination, 8, "%s", text);
    else snprintf(destination, 8, "#%s", text);
}

} // namespace

LocalGateway::LocalGateway(const char* deviceId, unsigned long latencyInMilliseconds,
                           unsigned long grantedLockInMilliseconds, const char* secondaryDeviceId)
    : deviceId(deviceId),
      secondaryDeviceId(secondaryDeviceId),
      latencyInMilliseconds(latencyInMilliseconds),
      grantedLockInMilliseconds(grantedLockInMilliseconds),
      stateMutex(nullptr),
      cards{},
      cardCount(0),
      pending{},
      online(true),
      reserved(false),
      reservedColor("#00FF88"),
      commandCounter(0),
      consoleLine(""),
      consoleLength(0) {}

void LocalGateway::begin() {
    stateMutex = xSemaphoreCreateMutex();
    // UIDs de las tarjetas del lector MFRC522 de Wokwi (selector "Card" del lector)
    // Por defecto Ana (Green Card) es titular de la reserva en la sala.
    upsertCard("11223344", true, "Hola Ana (Dpto 101)", true);      // Green Card
    upsertCard("01020304", true, "Hola Luis (Dpto 202)", false);    // Blue Card
    upsertCard("C0FFEE99", true, "Conserje", false);                // Key Fob
    upsertCard("AABBCCDD", false, "Deuda pendiente", false);        // Red Card
    // Yellow Card (55667788) y NFC Tag (04112233445566) no estan registradas
    printHelp();
}

void LocalGateway::lock() {
    if (stateMutex != nullptr) xSemaphoreTake(stateMutex, portMAX_DELAY);
}

void LocalGateway::unlock() {
    if (stateMutex != nullptr) xSemaphoreGive(stateMutex);
}

bool LocalGateway::isSessionActive() const { return online; }

const char* LocalGateway::nodeIdFor(uint8_t sourceNode) const {
    if (sourceNode == 1 && secondaryDeviceId != nullptr && secondaryDeviceId[0] != '\0') {
        return secondaryDeviceId;
    }
    return deviceId;
}

uint8_t LocalGateway::nodeIndexFor(const char* originDeviceId) const {
    if (originDeviceId != nullptr && secondaryDeviceId != nullptr && strcmp(originDeviceId, secondaryDeviceId) == 0) {
        return 1;
    }
    return 0;
}

// ---------------- tarjetas ----------------
LocalGateway::CardRecord* LocalGateway::findCard(const char* uid) {
    for (uint8_t i = 0; i < cardCount; ++i) {
        if (strcasecmp(cards[i].uid, uid) == 0) return &cards[i];
    }
    return nullptr;
}

void LocalGateway::upsertCard(const char* uid, bool granted, const char* message, bool roomAllowed) {
    lock();
    CardRecord* card = findCard(uid);
    if (card == nullptr && cardCount < MAX_CARDS) card = &cards[cardCount++];
    if (card != nullptr) {
        snprintf(card->uid, sizeof(card->uid), "%s", uid);
        card->granted = granted;
        card->roomAllowed = roomAllowed;
        snprintf(card->message, sizeof(card->message), "%s", message);
    }
    unlock();
}

// ---------------- comandos hacia el nodo ----------------
void LocalGateway::scheduleJson(const char* json, unsigned long delayInMilliseconds, uint8_t targetNode) {
    lock();
    PendingCommand* slot = nullptr;
    for (uint8_t i = 0; i < MAX_PENDING_COMMANDS; ++i) {
        if (!pending[i].used) {
            slot = &pending[i];
            break;
        }
    }
    if (slot != nullptr) {
        slot->used = true;
        slot->sourceNode = targetNode;
        slot->dueTimestamp = millis() + delayInMilliseconds;
        snprintf(slot->json, sizeof(slot->json), "%s", json);
    }
    unlock();
    if (slot == nullptr) Serial.println("[GW] Cola de comandos llena: comando descartado");
}

void LocalGateway::sendCommand(const char* type, JsonDocument& params, unsigned long delayInMilliseconds,
                               uint8_t targetNode) {
    JsonDocument command;
    char commandId[24];
    snprintf(commandId, sizeof(commandId), "gw-%lu", static_cast<unsigned long>(++commandCounter));
    command["commandId"] = commandId;
    command["type"] = type;
    command["params"] = params;
    char json[200];
    serializeJson(command, json, sizeof(json));
    scheduleJson(json, delayInMilliseconds, targetNode);
}

void LocalGateway::sendModeForNode(uint8_t targetNode, unsigned long delayInMilliseconds) {
    JsonDocument params;
    bool nodeReserved = (targetNode == 1) && reserved;
    params["mode"] = nodeReserved ? "RESERVED" : "FREE_ACCESS";
    if (nodeReserved) params["color"] = reservedColor;
    sendCommand("mode", params, delayInMilliseconds, targetNode);
}

bool LocalGateway::receiveRemoteCommand(NodeCommand& destination) {
    if (!online) return false;   // sin "broker" los comandos esperan
    char json[200];
    uint8_t sourceNode = 0;
    bool found = false;
    unsigned long now = millis();
    lock();
    for (uint8_t i = 0; i < MAX_PENDING_COMMANDS; ++i) {
        if (pending[i].used && static_cast<long>(now - pending[i].dueTimestamp) >= 0) {
            memcpy(json, pending[i].json, sizeof(json));
            sourceNode = pending[i].sourceNode;
            pending[i].used = false;
            found = true;
            break;
        }
    }
    unlock();
    if (!found) return false;
    printTopic("<-", nodeIdFor(sourceNode), "commands", json);
    destination = CommandParser::parse(reinterpret_cast<const uint8_t*>(json), strlen(json));
    destination.sourceNode = sourceNode;
    return true;
}

// ---------------- mensajes del nodo ----------------
void LocalGateway::printTopic(const char* direction, const char* originId, const char* channel,
                              const char* payload) const {
    Serial.printf("[MQTT %s] edifika/v1/nodes/%s/%s %s\n", direction, originId, channel, payload);
}

bool LocalGateway::publish(const NodeMessage& nodeMessage) {
    if (!online) return false;
    JsonDocument body;
    nodeMessage.serialize(body);
    String payload;
    serializeJson(body, payload);
    const char* originId = nodeMessage.getOrigin() != nullptr ? nodeMessage.getOrigin() : deviceId;
    uint8_t sourceNode = nodeIndexFor(originId);
    printTopic("->", originId, nodeMessage.getChannel(), payload.c_str());
    reactToNodeMessage(sourceNode, nodeMessage.getChannel(), body);
    return true;
}

// Lo que haria el Edge Gateway real con cada canal
void LocalGateway::reactToNodeMessage(uint8_t sourceNode, const char* channel, JsonDocument& body) {
    if (strcmp(channel, "announce") == 0) {
        Serial.printf("[GW] Nodo %s anunciado: lo adopto con su modo vigente\n", nodeIdFor(sourceNode));
        sendModeForNode(sourceNode, latencyInMilliseconds);
        return;
    }

    if (strcmp(channel, "access") == 0) {
        const char* credential = body["credential"] | "";
        bool granted = false;
        char message[33];
        lock();
        CardRecord* card = findCard(credential);
        if (card == nullptr) {
            snprintf(message, sizeof(message), "Tarjeta no registrada");
        } else if (!card->granted) {
            snprintf(message, sizeof(message), "%s", card->message);
        } else if (sourceNode == 1 && reserved && !card->roomAllowed) {
            snprintf(message, sizeof(message), "No autorizado en sala");
        } else {
            granted = true;
            snprintf(message, sizeof(message), "%s", card->message);
        }
        unlock();

        Serial.printf("[GW] [%s] Tarjeta %s -> %s (%s)\n", nodeIdFor(sourceNode), credential,
                      granted ? "GRANTED" : "DENIED", message);
        JsonDocument params;
        params["result"] = granted ? "GRANTED" : "DENIED";
        params["message"] = message;
        if (granted) params["lockMs"] = grantedLockInMilliseconds;
        sendCommand("access_result", params, latencyInMilliseconds, sourceNode);
        return;
    }

    if (strcmp(channel, "enrollment") == 0) {
        const char* credential = body["credential"] | "";
        upsertCard(credential, true, "Tarjeta nueva", sourceNode == 1);
        Serial.printf("[GW] Tarjeta %s registrada con acceso concedido\n", credential);
        return;
    }

    if (strcmp(channel, "heartbeat") == 0) {
        const char* mode = body["mode"] | "";
        const char* color = body["color"] | "";
        bool nodeReserved = strcmp(mode, "RESERVED") == 0;
        bool expectedReserved = (sourceNode == 1) && reserved;
        bool stale = nodeReserved != expectedReserved
            || (expectedReserved && strcasecmp(color, reservedColor) != 0);
        if (stale) {
            Serial.printf("[GW] Heartbeat de %s desactualizado: reenvio mode\n", nodeIdFor(sourceNode));
            sendModeForNode(sourceNode, latencyInMilliseconds);
        }
        return;
    }
    // readings y ack: solo se registran en el log
}

// ---------------- consola serie ----------------
void LocalGateway::pollConsole() {
    while (Serial.available() > 0) {
        char c = static_cast<char>(Serial.read());
        if (c == '\r' || c == '\n') {
            if (consoleLength > 0) {
                consoleLine[consoleLength] = '\0';
                consoleLength = 0;
                handleConsoleLine(consoleLine);
            }
        } else if (consoleLength < CONSOLE_LINE_SIZE - 1) {
            consoleLine[consoleLength++] = c;
        }
    }
}

void LocalGateway::handleConsoleLine(char* line) {
    while (*line == ' ') line++;
    if (*line == '\0') return;

    uint8_t activeNode = reserved ? 1 : 0;

    // JSON v1 tal cual, como si llegara por edifika/v1/nodes/{id}/commands
    if (*line == '{') {
        scheduleJson(line, 0, activeNode);
        return;
    }

    char* rest = splitVerb(line);
    JsonDocument params;

    if (strcmp(line, "ayuda") == 0 || strcmp(line, "help") == 0) {
        printHelp();
    } else if (strcmp(line, "reservar") == 0) {
        if (*rest != '\0') {
            char color[8];
            normalizeColor(rest, color);
            RgbColor parsed;
            if (!CommandParser::parseHexColor(color, parsed)) {
                Serial.println("[GW] Color invalido, usa #RRGGBB");
                return;
            }
            snprintf(reservedColor, sizeof(reservedColor), "%s", color);
        }
        reserved = true;
        sendModeForNode(1, 0);
    } else if (strcmp(line, "libre") == 0) {
        reserved = false;
        sendModeForNode(1, 0);
    } else if (strcmp(line, "color") == 0) {
        char color[8];
        normalizeColor(rest, color);
        if (reserved) snprintf(reservedColor, sizeof(reservedColor), "%s", color);
        params["color"] = color;
        sendCommand("rgb", params, 0, 1);
    } else if (strcmp(line, "invitar") == 0 || strcmp(line, "quitar") == 0) {
        if (*rest == '\0') {
            Serial.println("[GW] Indica un UID, ej: invitar 01020304");
            return;
        }
        bool allow = strcmp(line, "invitar") == 0;
        lock();
        CardRecord* card = findCard(rest);
        if (card != nullptr) {
            card->roomAllowed = allow;
            Serial.printf("[GW] %s (%s) %s la lista blanca de la sala\n", card->uid, card->message,
                          allow ? "agregada a" : "quitada de");
        } else {
            Serial.printf("[GW] Tarjeta %s no encontrada (usa 'tarjetas')\n", rest);
        }
        unlock();
    } else if (strcmp(line, "mant") == 0) {
        char* message = splitVerb(rest);   // "on mensaje..." / "off"
        params["active"] = strcmp(rest, "off") != 0;
        if (*message != '\0') params["message"] = message;
        sendCommand("maintenance", params, 0, activeNode);
    } else if (strcmp(line, "abrir") == 0) {
        long durationInMilliseconds = atol(rest);
        if (durationInMilliseconds > 0) params["durationMs"] = durationInMilliseconds;
        sendCommand("unlock", params, 0, activeNode);
    } else if (strcmp(line, "msg") == 0) {
        params["message"] = rest;
        sendCommand("display", params, 0, activeNode);
    } else if (strcmp(line, "alerta") == 0) {
        params["active"] = true;
        params["message"] = *rest != '\0' ? rest : "ALERTA";
        sendCommand("alert", params, 0, activeNode);
    } else if (strcmp(line, "buzzer") == 0) {
        params["pattern"] = *rest != '\0' ? rest : "granted";
        sendCommand("buzzer", params, 0, activeNode);
    } else if (strcmp(line, "registro") == 0) {
        params["active"] = strcmp(rest, "off") != 0;
        params["seconds"] = 60;
        sendCommand("enroll", params, 0, activeNode);
    } else if (strcmp(line, "identificar") == 0) {
        params["seconds"] = 5;
        sendCommand("identify", params, 0, activeNode);
    } else if (strcmp(line, "offline") == 0) {
        online = false;
        Serial.println("[GW] Gateway DESCONECTADO: las tarjetas venceran a los 5 s (Gateway no disponible)");
    } else if (strcmp(line, "online") == 0) {
        online = true;
        Serial.println("[GW] Gateway CONECTADO");
    } else if (strcmp(line, "tarjetas") == 0) {
        lock();
        Serial.printf("[GW] %u tarjetas registradas (sala=%s):\n", cardCount, reserved ? "RESERVED" : "FREE_ACCESS");
        for (uint8_t i = 0; i < cardCount; ++i) {
            Serial.printf("  %s  %-7s  sala:%-3s  %s\n", cards[i].uid, cards[i].granted ? "GRANTED" : "DENIED",
                          cards[i].roomAllowed ? "SI" : "NO", cards[i].message);
        }
        unlock();
    } else {
        Serial.printf("[GW] Comando desconocido: %s (escribe 'ayuda')\n", line);
    }
}

void LocalGateway::printHelp() {
    Serial.println();
    Serial.println("=== Gateway local simulado (doble nodo, sin backend) ===");
    Serial.println("RFID: clic en el lector, elige la tarjeta y pulsa TAP");
    Serial.println("  Entrada: Green/Blue/Key Fob = concedido, Red = moroso, Yellow/NFC = no registradas");
    Serial.println("  Sala reservada: solo lista blanca (por defecto Green 11223344)");
    Serial.println("Comandos por el Monitor serie:");
    Serial.println("  reservar [#RRGGBB]   sala (-r) RESERVED con ese color (por defecto #00FF88)");
    Serial.println("  libre                sala (-r) FREE_ACCESS (vuelve a publicar como entrada)");
    Serial.println("  color #RRGGBB        cambia el color del LED de la sala (solo en RESERVED)");
    Serial.println("  invitar <uid>        agrega una tarjeta a la lista blanca de la sala");
    Serial.println("  quitar <uid>         quita una tarjeta de la lista blanca de la sala");
    Serial.println("  mant on [mensaje]    mantenimiento / mant off");
    Serial.println("  abrir [ms]           abre la cerradura");
    Serial.println("  msg <texto>          mensaje temporal en la pantalla");
    Serial.println("  alerta [texto]       alerta con sonido");
    Serial.println("  buzzer granted|denied|alert");
    Serial.println("  registro [off]       modo registro: la siguiente tarjeta se da de alta");
    Serial.println("  identificar          parpadeo blanco + beep");
    Serial.println("  offline | online     simula la caida del gateway");
    Serial.println("  tarjetas             lista las tarjetas y si estan en la lista blanca");
    Serial.println("  {json}               comando v1 tal cual hacia el nodo activo");
    Serial.println();
}
