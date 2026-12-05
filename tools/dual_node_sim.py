"""Dual-node ESP32 simulator: mirrors the firmware (v0.7.0) without hardware.

One board, two logical nodes over a single MQTT session, exactly like `NodeRouting`:

- entrance `esp32-xxxxxx`   always FREE_ACCESS; speaks for the board while the room is free
- room     `esp32-xxxxxx-r` reservable, owns the RGB LED; speaks for the board while RESERVED

Usage:
    python tools/dual_node_sim.py [--mac 24:6F:28:3C:71:BF] [--host localhost] [--port 1883] [--prefix edifika-upc-202620/v1]

Then type at the prompt (or publish the same text on `edifika-sim/<entranceId>/control`):
    tap <UID>       present a card (published as access attempt by the data owner)
    status          print routing state
    quit
"""

import argparse
import json
import random
import sys
import threading
import time
from datetime import datetime, timezone

import paho.mqtt.client as mqtt

PREFIX = "edifika-upc-202620/v1"  # NodeConfig::MQTT_TOPIC_PREFIX; override with --prefix
FIRMWARE_VERSION = "v0.7.0"
ROOM_NODE_SUFFIX = "-r"
HEARTBEAT_SECONDS = 10
READINGS_SECONDS = 10
ANNOUNCE_SECONDS = 60
CAPABILITIES = ["RFID", "LOCK", "BUZZER", "OLED", "RGB_LED", "TEMPERATURE", "HUMIDITY"]
ENTRANCE, ROOM = 0, 1


def pairing_code(mac: bytes, suffix: str = "") -> str:
    """FNV-1a over the MAC and the suffix, as `NodeIdentity::pairingCodeFor`."""
    h = 2166136261
    for b in mac + suffix.encode():
        h ^= b
        h = (h * 16777619) & 0xFFFFFFFF
    return f"{h % 10000:04d}"


def now_iso() -> str:
    return datetime.now(timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ")


class DualNodeBoard:
    def __init__(self, mac_text: str, host: str, port: int):
        mac = bytes(int(x, 16) for x in mac_text.split(":"))
        base = f"esp32-{mac[3]:02x}{mac[4]:02x}{mac[5]:02x}"
        self.mac_text = mac_text.upper()
        self.ids = [base, base + ROOM_NODE_SUFFIX]
        self.codes = [pairing_code(mac), pairing_code(mac, ROOM_NODE_SUFFIX)]
        self.models = ["door-node", "room-node"]
        self.registered = [False, False]
        self.room_reserved = False
        self.led_color = "#FFFFFF"
        self.lock = threading.Lock()
        self.client = mqtt.Client(callback_api_version=mqtt.CallbackAPIVersion.VERSION2, client_id=base)
        self.client.on_connect = self._on_connect
        self.client.on_message = self._on_message
        self.host, self.port = host, port

    # ---------------- routing (same rules as NodeRouting) ----------------
    def data_owner(self) -> int:
        return ROOM if self.room_reserved else ENTRANCE

    def can_report_data(self) -> bool:
        return self.registered[self.data_owner()]

    # ---------------- publishing ----------------
    def publish(self, node: int, channel: str, body: dict) -> None:
        payload = {"v": "1", "ts": now_iso(), **body}
        self.client.publish(f"{PREFIX}/nodes/{self.ids[node]}/{channel}", json.dumps(payload), qos=1)
        log(f"-> {self.ids[node]}/{channel} {json.dumps(body)}")

    def announce(self, node: int) -> None:
        self.publish(node, "announce", {
            "deviceId": self.ids[node], "mac": self.mac_text, "fw": FIRMWARE_VERSION,
            "model": self.models[node], "capabilities": CAPABILITIES, "ip": "192.168.1.99",
            "rssi": -55, "pairingCode": self.codes[node],
        })

    def heartbeat(self, node: int) -> None:
        reserved = node == ROOM and self.room_reserved
        self.publish(node, "heartbeat", {
            "deviceId": self.ids[node], "fw": FIRMWARE_VERSION,
            "mode": "RESERVED" if reserved else "FREE_ACCESS",
            "color": self.led_color if reserved else None,
        })

    def readings(self) -> None:
        if not self.can_report_data():
            return
        owner = self.data_owner()
        self.publish(owner, "readings", {"sensor": "temperature", "value": round(random.uniform(21, 25), 1), "unit": "°C"})
        self.publish(owner, "readings", {"sensor": "humidity", "value": round(random.uniform(50, 65)), "unit": "%"})
        # No `ultrasonic`: the edge reads it as a water tank level (false water alerts)

    def tap(self, uid: str) -> None:
        with self.lock:
            if not self.can_report_data():
                log(f"tarjeta {uid} ignorada: {self.ids[self.data_owner()]} sin adoptar")
                return
            owner = self.data_owner()
        log(f"tarjeta {uid}: intento de acceso como {self.ids[owner]}")
        self.publish(owner, "access", {"credentialType": "RFID", "credential": uid})

    # ---------------- MQTT ----------------
    def _on_connect(self, client, userdata, flags, reason_code, properties=None):
        for node in (ENTRANCE, ROOM):
            client.subscribe(f"{PREFIX}/nodes/{self.ids[node]}/commands", qos=1)
        client.subscribe(f"edifika-sim/{self.ids[ENTRANCE]}/control")
        log(f"MQTT conectado ({reason_code}); escuchando comandos de {self.ids}")
        for node in (ENTRANCE, ROOM):
            self.announce(node)
            self.heartbeat(node)

    def _on_message(self, client, userdata, msg):
        if msg.topic.startswith("edifika-sim/"):
            handle_line(self, msg.payload.decode().strip())
            return
        source = ROOM if f"/{self.ids[ROOM]}/" in msg.topic else ENTRANCE
        try:
            command = json.loads(msg.payload)
        except ValueError:
            log(f"<- {self.ids[source]} payload invalido")
            return
        ctype, params = command.get("type"), command.get("params") or {}
        log(f"<- {self.ids[source]} {ctype} {json.dumps(params)}")
        status, detail = "OK", ""
        with self.lock:
            if ctype == "rgb" and source != ROOM:
                status, detail = "FAILED", "no rgb on entrance"
            elif ctype == "mode":
                was_registered = self.registered[source]
                self.registered[source] = True
                if source == ROOM:
                    was_reserved = self.room_reserved
                    self.room_reserved = params.get("mode") == "RESERVED"
                    if params.get("color"):
                        self.led_color = params["color"]
                    if was_reserved != self.room_reserved:
                        log(f"** Sala {'RESERVADA' if self.room_reserved else 'libre'}: la placa publica como "
                            f"{self.ids[self.data_owner()]}")
                elif params.get("mode") == "RESERVED":
                    log("La entrada no es reservable: modo RESERVED ignorado")
                if not was_registered:
                    log(f"** Nodo {self.ids[source]} adoptado")
            elif ctype == "rgb":
                if self.room_reserved:
                    self.led_color = params.get("color", self.led_color)
                    log(f"** LED RGB = {self.led_color}")
                else:
                    status, detail = "FAILED", "not reserved"
            elif ctype == "access_result":
                granted = str(params.get("result", "")).upper() == "GRANTED"   # as CommandParser
                log(f"** {'ACCESO CONCEDIDO' if granted else 'ACCESO DENEGADO'}: {params.get('message') or params.get('name') or ''}")
            elif ctype == "unlock":
                log("** Cerradura abierta")
            elif ctype not in ("display", "buzzer", "alert", "maintenance", "time_sync", "enroll", "identify"):
                status, detail = "FAILED", "unsupported command"
        if command.get("commandId"):
            self.publish(source, "ack", {"commandId": command["commandId"], "status": status, "detail": detail})

    # ---------------- main loop ----------------
    def run(self) -> None:
        log(f"Entrada {self.ids[ENTRANCE]} codigo {self.codes[ENTRANCE]} | Sala {self.ids[ROOM]} codigo {self.codes[ROOM]}")
        self.client.connect(self.host, self.port, keepalive=30)
        self.client.loop_start()
        threading.Thread(target=self._periodic, daemon=True).start()

    def _periodic(self) -> None:
        last_hb = last_rd = last_an = time.monotonic()
        while True:
            time.sleep(1)
            t = time.monotonic()
            if t - last_hb >= HEARTBEAT_SECONDS:
                last_hb = t
                for node in (ENTRANCE, ROOM):
                    self.heartbeat(node)
            if t - last_rd >= READINGS_SECONDS:
                last_rd = t
                self.readings()
            if t - last_an >= ANNOUNCE_SECONDS:
                last_an = t
                for node in (ENTRANCE, ROOM):
                    if not self.registered[node]:
                        self.announce(node)


def log(text: str) -> None:
    print(f"{datetime.now().strftime('%H:%M:%S')} {text}", flush=True)


def handle_line(board: DualNodeBoard, line: str) -> bool:
    parts = line.split()
    if not parts:
        return True
    if parts[0] == "tap" and len(parts) == 2:
        board.tap(parts[1].upper())
    elif parts[0] == "status":
        log(f"adoptados={dict(zip(board.ids, board.registered))} sala_reservada={board.room_reserved} "
            f"publica_como={board.ids[board.data_owner()]} led={board.led_color}")
    elif parts[0] == "quit":
        return False
    else:
        log("comandos: tap <UID> | status | quit")
    return True


def main() -> None:
    global PREFIX
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--mac", default="24:6F:28:3C:71:BF")
    parser.add_argument("--host", default="localhost")
    parser.add_argument("--port", type=int, default=1883)
    parser.add_argument("--prefix", default=PREFIX, help="MQTT topic prefix (must match EDGE_MQTT_TOPIC_PREFIX)")
    args = parser.parse_args()
    PREFIX = args.prefix
    board = DualNodeBoard(args.mac, args.host, args.port)
    board.run()
    try:
        for line in sys.stdin:
            if not handle_line(board, line):
                break
        else:
            threading.Event().wait()   # stdin closed (background run): keep simulating
    except KeyboardInterrupt:
        pass


if __name__ == "__main__":
    main()
