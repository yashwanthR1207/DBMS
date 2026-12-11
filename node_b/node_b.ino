#include <WiFi.h>
#include <esp_now.h>
#include <esp_wifi.h>
#include <string.h>

#define BASE_ID 1
#define HAZARD_ID 2
#define CHANNEL 1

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

uint8_t baseMAC[] = {
  0x4C, 0xC3, 0x82, 0xC3, 0x3F, 0x20
};

uint8_t hazardMAC[] = {
  0x00, 0x70, 0x07, 0xE2, 0x25, 0x70
};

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

  MeshPacket packet;
  memcpy(&packet, data, sizeof(packet));

  if (memcmp(mac, hazardMAC, 6) == 0 &&
      packet.source == HAZARD_ID &&
      packet.destination == BASE_ID &&
      packet.type == PACKET_FIRE) {

    if (packet.ttl == 0) return;

    packet.hopCount++;
    packet.ttl--;

    esp_now_send(baseMAC,
                 (uint8_t *)&packet,
                 sizeof(packet));

    Serial.printf("NODE B FORWARDED ALERT: %s\n",
                  packet.event);
  }

  if (memcmp(mac, baseMAC, 6) == 0 &&
      packet.source == BASE_ID &&
      packet.destination == HAZARD_ID &&
      packet.type == PACKET_ACK) {

    if (packet.ttl == 0) return;

    packet.hopCount++;
    packet.ttl--;

    esp_now_send(hazardMAC,
                 (uint8_t *)&packet,
                 sizeof(packet));

    Serial.println("NODE B FORWARDED ACK");
  }
}

void setup() {
  Serial.begin(115200);

  WiFi.mode(WIFI_STA);
  WiFi.disconnect();

  esp_wifi_set_channel(CHANNEL, WIFI_SECOND_CHAN_NONE);

  if (esp_now_init() != ESP_OK) {
    Serial.println("ESP-NOW ERROR");
    while (true) delay(1000);
  }

  addPeer(baseMAC);
  addPeer(hazardMAC);

  esp_now_register_recv_cb(onDataRecv);

  Serial.println("NODE B - RELAY B READY");
  Serial.println(WiFi.macAddress());
}

void loop() {
  delay(100);
}
