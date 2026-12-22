// Builds WirelessCANClient's portable core for an ESP32 and runs monitor
// mode's loop side: HELLOs out, frames and link stats in. Nothing is sent or
// received yet; the ESP-NOW adapter (src/wireless_can/esp32/) comes with
// wire protocol v2 and will replace this with a working example. CI builds
// it for the ESP32-S3 and ESP32-C3 to catch code that only compiles natively.
#include <Arduino.h>

#include <wireless_can/monitor.h>

using namespace wireless_can;

static Monitor monitor;
static uint8_t ring[MonitorRing::bytesFor(256)];

void setup() {
  Serial.begin(115200);
  Mac peer;
  peer.b[0] = 0x02;
  peer.b[5] = 0x01;
  MonitorConfig config;
  config.networkId = 0x5EED0001;
  config.bootId = static_cast<uint16_t>(esp_random());
  config.peers = &peer;
  config.peerCount = 1;
  config.ringStorage = ring;
  config.ringBytes = sizeof ring;
  if (monitor.begin(config, esp_timer_get_time()) != PeerListError::None) {
    Serial.println("bad peer list");
  }
  Serial.printf("monitor ring: %u frames\n", static_cast<unsigned>(monitor.ringCapacity()));
}

void loop() {
  uint8_t hello[MAX_PAYLOAD];
  if (monitor.poll(esp_timer_get_time(), hello) > 0) {
    // The adapter will broadcast it here.
  }
  ReceivedFrame frames[16];
  const size_t n = monitor.read(frames, 16);
  for (size_t i = 0; i < n; i++) {
    Serial.printf("%08lx from node %u\n", static_cast<unsigned long>(frames[i].frame.id),
                  frames[i].peerNodeId);
  }
  MonitorStats stats;
  if (monitor.stats(stats)) {
    static uint32_t last = 0;
    if (stats.totals.packetsRx != last) {
      last = stats.totals.packetsRx;
      Serial.printf("rx %lu foreign %lu\n", static_cast<unsigned long>(last),
                    static_cast<unsigned long>(stats.totals.packetsForeign));
    }
  }
  delay(1);
}
