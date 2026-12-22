// A WirelessCAN monitor: joins the network (network ID and key below), shows
// every frame received over the air, and prints the link stats every few
// seconds. Wi-Fi must be up first; ESP-NOW rides its channel. Use the
// channel your WirelessCAN boards are on.
#include <Arduino.h>
#include <WiFi.h>

#include <wireless_can/esp32/wireless_can.h>

using namespace wireless_can;

static const uint8_t kChannel = 1;
static const uint32_t kNetworkId = 0x5EED0001;
static const uint8_t kKey[16] = {0x0f, 0x1e, 0x2d, 0x3c, 0x4b, 0x5a, 0x69, 0x78,
                                 0x87, 0x96, 0xa5, 0xb4, 0xc3, 0xd2, 0xe1, 0xf0};

static WirelessCan wcan;
static uint8_t monitorStorage[MonitorRing::bytesFor(256)];

void setup() {
  Serial.begin(115200);
  WiFi.mode(WIFI_STA);
  WiFi.setChannel(kChannel);

  Config config;
  config.mode = Mode::Monitor;
  config.networkId = kNetworkId;
  memcpy(config.key, kKey, sizeof config.key);
  config.monitorStorage = monitorStorage;
  config.monitorBytes = sizeof monitorStorage;
  const Error err = wcan.begin(config);
  uint8_t mac[6];
  wcan.macInUse(mac);
  Serial.printf("WirelessCAN monitor: %s, MAC %02X:%02X:%02X:%02X:%02X:%02X\n",
                err == Error::None ? "running" : "failed", mac[0], mac[1], mac[2], mac[3],
                mac[4], mac[5]);
}

void loop() {
  ReceivedFrame frames[16];
  const size_t n = wcan.readMonitor(frames, 16);
  for (size_t i = 0; i < n; i++) {
    const ReceivedFrame &rf = frames[i];
    Serial.printf("%s %08lX [%u] from node %u (%d dBm)\n", rf.frame.extended ? "ext" : "std",
                  static_cast<unsigned long>(rf.frame.id), rf.frame.dlc, rf.peerNodeId,
                  rf.rssiDbm);
  }
  static uint32_t lastStats = 0;
  if (millis() - lastStats > 5000) {
    lastStats = millis();
    Stats s;
    if (wcan.stats(s)) {
      Serial.printf("peers %u, frames from air %lu, rejected %lu, stack free %lu\n",
                    s.link.peerCount, static_cast<unsigned long>(s.link.air.framesFromAir),
                    static_cast<unsigned long>(s.link.air.packetsRejected),
                    static_cast<unsigned long>(s.taskStackFreeMin));
    }
  }
  delay(10);
}
