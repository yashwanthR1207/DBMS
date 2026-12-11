#include <WiFi.h>
#include <esp_now.h>
#include <esp_wifi.h>
#include <esp_err.h>
#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
#include <DHT.h>
#include <string.h>

#define BASE_ID 1
#define HAZARD_ID 2
#define CHANNEL 1

#define PACKET_ACK 2
#define PACKET_FIRE 3

// Sensor pins
#define DHT_PIN 27
#define DHT_TYPE DHT11

#define FLAME_PIN 32
#define WATER_PIN 34

#define OLED_SDA 25
#define OLED_SCL 26

#define OLED_ADDRESS 0x3C

#define SCREEN_WIDTH 128
#define SCREEN_HEIGHT 64

// Thresholds
#define TEMP_ALERT_C 40.0
#define HUMIDITY_ALERT_PERCENT 75.0

#define WATER_ALERT_RAW 1800
#define WATER_CLEAR_RAW 1500

#define TEMP_CLEAR_C 37.0
#define HUMIDITY_CLEAR_PERCENT 70.0

#define SENSOR_INTERVAL 2000
#define RETRY_INTERVAL 5000

enum AlertBits : uint8_t {
  ALERT_FLAME = 1,
  ALERT_WATER = 2,
  ALERT_TEMP = 4,
  ALERT_HUMIDITY = 8
};

struct MeshPacket {
  uint16_t messageID;
  uint8_t source;
  uint8_t destination;
  uint8_t type;
  uint8_t priority;
  uint8_t hopCount;
  uint8_t ttl;
  char event[20];
};

static_assert(sizeof(MeshPacket) == 28, "Packet size error");

DHT dht(DHT_PIN, DHT_TYPE);

Adafruit_SSD1306 display(
  SCREEN_WIDTH, SCREEN_HEIGHT, &Wire, -1
);

uint8_t relayAMAC[] = {
  0xC0, 0xCD, 0xD6, 0x84, 0xA1, 0x04
};

uint8_t relayBMAC[] = {
  0x80, 0xF3, 0xDA, 0x54, 0x7C, 0xF4
};

uint8_t activeMask = 0;
uint8_t reportedMask = 0;

uint8_t pendingBit = 0;

uint16_t nextMessageID = 1;
uint16_t pendingMessageID = 0;

bool pendingAlert = false;

volatile bool ackReceived = false;
volatile uint16_t ackMessageID = 0;

float temperatureC = NAN;
float humidityPercent = NAN;

int waterRaw = 0;
bool flameDetected = false;

unsigned long lastSensorRead = 0;
unsigned long lastSend = 0;

bool addPeer(uint8_t *mac) {
  if (esp_now_is_peer_exist(mac)) return true;

  esp_now_peer_info_t peer = {};
  memcpy(peer.peer_addr, mac, 6);
  peer.channel = CHANNEL;
  peer.encrypt = false;

  return esp_now_add_peer(&peer) == ESP_OK;
}

void onDataRecv(const uint8_t *mac,
                const uint8_t *data,
                int len) {

  if (len != sizeof(MeshPacket)) return;

  if (memcmp(mac, relayAMAC, 6) != 0 &&
      memcmp(mac, relayBMAC, 6) != 0) return;

  MeshPacket packet;
  memcpy(&packet, data, sizeof(packet));

  if (packet.source == BASE_ID &&
      packet.destination == HAZARD_ID &&
      packet.type == PACKET_ACK) {

    ackMessageID = packet.messageID;
    ackReceived = true;
  }
}

const char *alertName(uint8_t bit) {
  if (bit == ALERT_FLAME) return "FLAME";
  if (bit == ALERT_WATER) return "WATER";
  if (bit == ALERT_TEMP) return "HIGH TEMP";
  if (bit == ALERT_HUMIDITY) return "HIGH HUMIDITY";

  return "UNKNOWN";
}

void updateSensors() {

  // Common flame modules output LOW on detection.
  flameDetected = digitalRead(FLAME_PIN) == LOW;

  waterRaw = analogRead(WATER_PIN);

  float t = dht.readTemperature();
  float h = dht.readHumidity();

  if (!isnan(t)) temperatureC = t;
  if (!isnan(h)) humidityPercent = h;

  if (flameDetected) {
    activeMask |= ALERT_FLAME;
  } else {
    activeMask &= ~ALERT_FLAME;
  }

  if (waterRaw >= WATER_ALERT_RAW) {
    activeMask |= ALERT_WATER;
  } else if (waterRaw <= WATER_CLEAR_RAW) {
    activeMask &= ~ALERT_WATER;
  }

  if (!isnan(temperatureC) &&
      temperatureC >= TEMP_ALERT_C) {
    activeMask |= ALERT_TEMP;
  } else if (!isnan(temperatureC) &&
             temperatureC < TEMP_CLEAR_C) {
    activeMask &= ~ALERT_TEMP;
  }

  if (!isnan(humidityPercent) &&
      humidityPercent >= HUMIDITY_ALERT_PERCENT) {
    activeMask |= ALERT_HUMIDITY;
  } else if (!isnan(humidityPercent) &&
             humidityPercent < HUMIDITY_CLEAR_PERCENT) {
    activeMask &= ~ALERT_HUMIDITY;
  }

  reportedMask &= activeMask;

  Serial.println("\n--- SENSOR READINGS ---");

  if (isnan(temperatureC)) {
    Serial.println("Temperature: DHT ERROR");
  } else {
    Serial.printf("Temperature: %.1f C\n", temperatureC);
  }

  if (isnan(humidityPercent)) {
    Serial.println("Humidity: DHT ERROR");
  } else {
    Serial.printf("Humidity: %.1f %%\n", humidityPercent);
  }

  Serial.printf("Flame: %s\n",
    flameDetected ? "DETECTED" : "NORMAL");

  Serial.printf("Water raw: %d\n", waterRaw);
  Serial.printf("Active alerts: %u\n", activeMask);
}

void refreshDisplay() {

  display.clearDisplay();
  display.setTextColor(SSD1306_WHITE);
  display.setTextSize(1);
  display.setCursor(0, 0);

  display.println("HAZARD MONITOR");

  if (isnan(temperatureC)) {
    display.println("Temp: DHT ERROR");
  } else {
    display.printf("Temp: %.1f C\n", temperatureC);
  }

  if (isnan(humidityPercent)) {
    display.println("Humidity: ERROR");
  } else {
    display.printf("Humidity: %.1f %%\n", humidityPercent);
  }

  display.printf("Flame: %s\n",
    flameDetected ? "DETECTED" : "Normal");

  display.printf("Water: %d\n", waterRaw);

  display.println("---------------------");

  if (pendingAlert) {
    display.printf("Sending: %s\n", alertName(pendingBit));
    display.println("Waiting for ACK");
  } else if (activeMask != 0) {
    display.println("HAZARD DETECTED");
  } else {
    display.println("STATUS: NORMAL");
  }

  display.display();
}

void beginNextAlertIfNeeded() {

  if (pendingAlert) return;

  const uint8_t priorityOrder[] = {
    ALERT_FLAME,
    ALERT_WATER,
    ALERT_TEMP,
    ALERT_HUMIDITY
  };

  for (uint8_t bit : priorityOrder) {

    if ((activeMask & bit) &&
        !(reportedMask & bit)) {

      pendingBit = bit;
      pendingMessageID = nextMessageID++;

      if (nextMessageID == 0) nextMessageID = 1;

      pendingAlert = true;
      lastSend = 0;

      Serial.printf("New alert: %s | ID: %u\n",
                    alertName(bit), pendingMessageID);

      return;
    }
  }
}

void transmitPendingAlert() {

  if (!pendingAlert) return;

  if (lastSend != 0 &&
      millis() - lastSend < RETRY_INTERVAL) return;

  MeshPacket packet = {};

  packet.messageID = pendingMessageID;
  packet.source = HAZARD_ID;
  packet.destination = BASE_ID;
  packet.type = PACKET_FIRE;

  packet.priority =
    pendingBit == ALERT_FLAME ? 3 :
    pendingBit == ALERT_WATER ? 2 : 1;

  packet.hopCount = 0;
  packet.ttl = 5;

  strncpy(packet.event,
          alertName(pendingBit),
          sizeof(packet.event) - 1);

  esp_err_t a = esp_now_send(
    relayAMAC, (uint8_t *)&packet, sizeof(packet)
  );

  esp_err_t b = esp_now_send(
    relayBMAC, (uint8_t *)&packet, sizeof(packet)
  );

  Serial.printf("TX ID %u | %s | A:%s | B:%s\n",
                packet.messageID,
                packet.event,
                a == ESP_OK ? "Queued" : "Failed",
                b == ESP_OK ? "Queued" : "Failed");

  lastSend = millis();
}

void handleAcknowledgement() {

  if (!ackReceived) return;

  noInterrupts();

  uint16_t receivedID = ackMessageID;
  ackReceived = false;

  interrupts();

  if (pendingAlert &&
      receivedID == pendingMessageID) {

    Serial.printf("ACK RECEIVED FOR ID %u\n", receivedID);

    reportedMask |= pendingBit;

    pendingAlert = false;
    pendingBit = 0;
  }
}

void setup() {

  Serial.begin(115200);
  delay(1000);

  pinMode(FLAME_PIN, INPUT);

  analogReadResolution(12);

  dht.begin();

  Wire.begin(OLED_SDA, OLED_SCL);

  if (!display.begin(
        SSD1306_SWITCHCAPVCC,
        OLED_ADDRESS
      )) {
    Serial.println("OLED NOT FOUND");
  } else {
    display.clearDisplay();
    display.display();
  }

  WiFi.mode(WIFI_STA);
  WiFi.disconnect();

  esp_wifi_set_channel(CHANNEL, WIFI_SECOND_CHAN_NONE);

  Serial.println("\nHAZARD STATION STARTING");

  Serial.print("MAC: ");
  Serial.println(WiFi.macAddress());

  if (esp_now_init() != ESP_OK) {
    Serial.println("ESP-NOW ERROR");
    while (true) delay(1000);
  }

  addPeer(relayAMAC);
  addPeer(relayBMAC);

  esp_now_register_recv_cb(onDataRecv);

  Serial.println("HAZARD STATION READY");
}

void loop() {

  unsigned long now = millis();

  if (now - lastSensorRead >= SENSOR_INTERVAL) {

    lastSensorRead = now;

    updateSensors();
    refreshDisplay();
  }

  handleAcknowledgement();

  beginNextAlertIfNeeded();

  transmitPendingAlert();

  delay(10);
}
