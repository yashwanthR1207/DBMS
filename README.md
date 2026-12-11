# DBMS — ESP-NOW Disaster Management Mesh Network

An ESP32-based disaster monitoring and alert relay system built with **ESP-NOW**. A **Hazard Station** monitors environmental sensors (flame, water level, temperature, and humidity), displays live telemetry on an OLED screen, and dispatches prioritized alerts across two redundant relay nodes (**Node A** and **Node B**) to a **Base Station**, which deduplicates alerts and returns acknowledgements (`ACK`).

---

## System Architecture

```mermaid
flowchart LR
    HS["Hazard Station (ID: 2) - DHT11, Flame, Water, OLED"]
    NA["Node A (Relay A) - Forward Alert & ACK"]
    NB["Node B (Relay B) - Forward Alert & ACK"]
    BS["Base Station (ID: 1) - Deduplicate & Send ACK"]

    HS -- "PACKET_FIRE (TTL: 5)" --> NA
    HS -- "PACKET_FIRE (TTL: 5)" --> NB
    NA -- "Forward (hopCount++, ttl--)" --> BS
    NB -- "Forward (hopCount++, ttl--)" --> BS
    BS -- "PACKET_ACK (TTL: 5)" --> NA
    BS -- "PACKET_ACK (TTL: 5)" --> NB
    NA -- "Forward ACK" --> HS
    NB -- "Forward ACK" --> HS
```

### How It Works

1. **Sensing & Prioritization (`Hazard Station`)**: Every `2000 ms`, the Hazard Station samples the flame sensor, analog water sensor, and DHT11 sensor, updates the `128x64` SSD1306 OLED, and evaluates hazard bitmasks with hysteresis thresholds.
2. **Reliable Redundant Transmission**: Unreported active hazards are queued in priority order (`FLAME` > `WATER` > `HIGH TEMP` > `HIGH HUMIDITY`) and transmitted over ESP-NOW (Wi-Fi Channel `1`) to **both** `Node A` and `Node B`, retrying every `5000 ms` until acknowledged.
3. **Two-Way Relaying (`Node A` & `Node B`)**: Each relay checks packet source, destination, type, and `ttl > 0`, increments `hopCount`, decrements `ttl`, and forwards `PACKET_FIRE` upstream to the Base Station and `PACKET_ACK` downstream to the Hazard Station.
4. **Deduplication & Acknowledgement (`Base Station`)**: The Base Station accepts alerts arriving from either relay, tracks the last `10` received `messageID` values in a circular buffer (`receivedIDs[10]`) to flag duplicates from redundant paths or retries, and broadcasts `PACKET_ACK` back through both relays.

---

## Repository Structure

```text
DBMS/
├── base_station/
│   └── base_station.ino       # Central receiver, duplicate detector, and ACK sender
├── hazard_station/
│   └── hazard_station.ino     # Sensor polling, OLED UI, alert priority queue, and retry logic
├── node_a/
│   └── node_a.ino             # Primary ESP-NOW relay (Relay A)
├── node_b/
│   └── node_b.ino             # Redundant ESP-NOW relay (Relay B)
├── mac_address/
│   └── mac_address.ino        # Utility sketch to print an ESP32's Wi-Fi STA MAC address
└── lib/                       # Directory for custom packages / shared libraries
```

---

## Node Configuration & MAC Addresses

All nodes operate on **Wi-Fi Channel `1`** in `WIFI_STA` mode with ESP-NOW encryption disabled.

| Node | Sketch | Node ID | Configured STA MAC | Role |
| :--- | :--- | :---: | :--- | :--- |
| **Base Station** | [`base_station/base_station.ino`](base_station/base_station.ino) | `1` (`BASE_ID`) | `4C:C3:82:C3:3F:20` | Receives fire/hazard alerts, logs duplicates, sends `ACK` |
| **Hazard Station** | [`hazard_station/hazard_station.ino`](hazard_station/hazard_station.ino) | `2` (`HAZARD_ID`) | `00:70:07:E2:25:70` | Reads sensors, updates OLED, sends prioritized alerts |
| **Node A** | [`node_a/node_a.ino`](node_a/node_a.ino) | Relay | `C0:CD:D6:84:A1:04` | Bidirectional relay between Hazard Station and Base Station |
| **Node B** | [`node_b/node_b.ino`](node_b/node_b.ino) | Relay | `80:F3:DA:54:7C:F4` | Redundant bidirectional relay |
| **MAC Utility** | [`mac_address/mac_address.ino`](mac_address/mac_address.ino) | — | — | Prints `ESP_MAC_WIFI_STA` over Serial (`115200` baud) |

---

## Packet Protocol (`MeshPacket`)

The four mesh sketches (`base_station`, `node_a`, `node_b`, and `hazard_station`) enforce a fixed **28-byte** packet layout (`static_assert(sizeof(MeshPacket) == 28, "Packet size error")`):

```cpp
struct MeshPacket {
  uint16_t messageID;  // Unique rolling alert ID (starts at 1)
  uint8_t  source;     // Sender node ID (BASE_ID = 1, HAZARD_ID = 2)
  uint8_t  destination;// Target node ID
  uint8_t  type;       // PACKET_SOS = 1 (base), PACKET_ACK = 2, PACKET_FIRE = 3
  uint8_t  priority;   // 3 = FLAME, 2 = WATER, 1 = HIGH TEMP / HIGH HUMIDITY
  uint8_t  hopCount;   // Incremented by each relay node
  uint8_t  ttl;        // Initialized to 5; decremented per hop
  char     event[20];  // Event string ("FLAME", "WATER", "HIGH TEMP", "HIGH HUMIDITY", "ACK")
};
```

---

## Hazard Station Hardware & Thresholds

### Pin Mapping (ESP32)

| Component | Pin / Setting | Notes |
| :--- | :--- | :--- |
| **DHT11 Temp & Humidity** | GPIO `27` (`DHT_PIN`) | `DHT11` sensor type |
| **Flame Sensor** | GPIO `32` (`FLAME_PIN`) | Digital input, active `LOW` on flame detection |
| **Water Level Sensor** | GPIO `34` (`WATER_PIN`) | 12-bit analog input (`analogReadResolution(12)`) |
| **OLED Display (SSD1306)** | SDA: GPIO `25`, SCL: GPIO `26` | `128x64` I2C display at address `0x3C` |

### Alert & Hysteresis Thresholds

Hysteresis clear thresholds prevent alert oscillation near boundary values:

| Hazard | Event String | Trigger Condition | Clear Condition | Priority |
| :--- | :--- | :--- | :--- | :---: |
| **Flame** | `FLAME` | `digitalRead(FLAME_PIN) == LOW` | `HIGH` | `3` |
| **Water** | `WATER` | `waterRaw >= 1800` | `waterRaw <= 1500` | `2` |
| **Temperature** | `HIGH TEMP` | `temperatureC >= 40.0 °C` | `temperatureC < 37.0 °C` | `1` |
| **Humidity** | `HIGH HUMIDITY` | `humidityPercent >= 75.0 %` | `humidityPercent < 70.0 %` | `1` |

---

## Getting Started

### Prerequisites

- **Board Support**: ESP32 Arduino Core (`2.x` recommended for the `onDataRecv(const uint8_t *mac, const uint8_t *data, int len)` callback signature used across the sketches)
- **Libraries for `hazard_station.ino`**:
  - `Adafruit GFX Library`
  - `Adafruit SSD1306`
  - `DHT sensor library` (Adafruit)
- **Built-in ESP32 Libraries**: `WiFi`, `esp_now`, `esp_wifi`, `esp_mac`, `esp_err`, `Wire`

### Setup & Flashing

1. **Discover Board MAC Addresses** (if using your own ESP32 boards):
   - Flash [`mac_address/mac_address.ino`](mac_address/mac_address.ino) to each ESP32 and open the Serial Monitor at **`115200` baud** to record each board's STA MAC address.
2. **Update MAC Constants**:
   - Update `relayAMAC` and `relayBMAC` in `base_station/base_station.ino` and `hazard_station/hazard_station.ino`.
   - Update `baseMAC` and `hazardMAC` in `node_a/node_a.ino` and `node_b/node_b.ino`.
3. **Flash Each Node**:
   - Upload `base_station.ino`, `node_a.ino`, `node_b.ino`, and `hazard_station.ino` to their respective ESP32 devices.
4. **Monitor Serial Output**:
   - Open Serial Monitor at **`115200` baud** on any node to view sensor readings, `TX` attempts, relay forwarding logs, duplicate checks, and `ACK` confirmations.
