#include <WiFi.h>
#include <esp_now.h>
#include <esp_wifi.h>
#include <string.h>

#define BASE_ID 1
#define HAZARD_ID 2
#define CHANNEL 1

#define PACKET_SOS 1
#define PACKET_ACK 2
#define PACKET_FIRE 3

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

uint8_t relayAMAC[] = {
  0xC0, 0xCD, 0xD6, 0x84, 0xA1, 0x04
};

uint8_t relayBMAC[] = {
  0x80, 0xF3, 0xDA, 0x54, 0x7C, 0xF4
};

uint16_t receivedIDs[10] = {0};
uint8_t idIndex = 0;

bool addPeer(uint8_t *mac) {
  if (esp_now_is_peer_exist(mac)) return true;

  esp_now_peer_info_t peer = {};
  memcpy(peer.peer_addr, mac, 6);
  peer.channel = CHANNEL;
  peer.encrypt = false;

  return esp_now_add_peer(&peer) == ESP_OK;
}

bool isDuplicate(uint16_t id) {
  for (int i = 0; i < 10; i++) {
    if (receivedIDs[i] == id) return true;
  }

  receivedIDs[idIndex] = id;
  idIndex = (idIndex + 1) % 10;

  return false;
}

void sendACK(MeshPacket packet) {
  MeshPacket ack = {};

  ack.messageID = packet.messageID;
  ack.source = BASE_ID;
  ack.destination = HAZARD_ID;
  ack.type = PACKET_ACK;
  ack.priority = packet.priority;
  ack.ttl = 5;

  strcpy(ack.event, "ACK");

  esp_now_send(relayAMAC, (uint8_t *)&ack, sizeof(ack));
  esp_now_send(relayBMAC, (uint8_t *)&ack, sizeof(ack));

  Serial.println("ACK SENT");
}

void onDataRecv(const uint8_t *mac,
                const uint8_t *data,
                int len) {

  if (len != sizeof(MeshPacket)) return;

  if (memcmp(mac, relayAMAC, 6) != 0 &&
      memcmp(mac, relayBMAC, 6) != 0) return;

  MeshPacket packet;
  memcpy(&packet, data, sizeof(packet));

  if (packet.source != HAZARD_ID ||
      packet.destination != BASE_ID ||
      packet.type != PACKET_FIRE) return;

  Serial.println("\n========== ALERT RECEIVED ==========");

  Serial.printf("Message ID: %u\n", packet.messageID);
  Serial.printf("Alert: %s\n", packet.event);

  if (isDuplicate(packet.messageID)) {
    Serial.println("Duplicate alert");
  } else {
    Serial.println("New alert received");
  }

  sendACK(packet);

  Serial.println("====================================");
}

void setup() {
  Serial.begin(115200);

  WiFi.mode(WIFI_STA);
  WiFi.disconnect();

  esp_wifi_set_channel(CHANNEL, WIFI_SECOND_CHAN_NONE);

  Serial.println("BASE STATION STARTING");

  if (esp_now_init() != ESP_OK) {
    Serial.println("ESP-NOW ERROR");
    while (true) delay(1000);
  }

  addPeer(relayAMAC);
  addPeer(relayBMAC);

  esp_now_register_recv_cb(onDataRecv);

  Serial.println("BASE STATION READY");
  Serial.println(WiFi.macAddress());
}

void loop() {
  delay(100);
}
