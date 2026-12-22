// Builds WirelessCANClient's portable core for an ESP32: a gateway and a
// monitor station, joined in memory instead of over the air, find each other
// and the monitor rings the gateway's frames. The ESP-NOW adapter
// (src/wireless_can/esp32/) will replace this with a working example. CI
// builds it for the ESP32-S3 and ESP32-C3 to catch code that only compiles
// natively.
#include <Arduino.h>

#include <wireless_can/gateway.h>
#include <wireless_can/monitor_ring.h>
#include <wireless_can/station.h>

using namespace wireless_can;

static MonitorRing ring;
static uint8_t ringStorage[MonitorRing::bytesFor(256)];

struct RingListener : StationListener {
  void onAirFrame(const ReceivedFrame &rf) override { ring.push(rf); }
};

static RingListener listener;
static Gateway *gateway = nullptr;
static Station *monitor = nullptr;
static const Mac GATEWAY_MAC = {{0x02, 0, 0, 0, 0, 1}};
static const Mac MONITOR_MAC = {{0x02, 0, 0, 0, 0, 2}};

static StationConfig configFor(Role role) {
  StationConfig c;
  c.networkId = 0x5EED0001;
  for (uint8_t &b : c.key.b) {
    b = 0x5A;
  }
  c.bootId = esp_random() | 1;
  c.role = role;
  c.nodeId = role == Role::Gateway ? 40 : 0;
  return c;
}

// Sends everything `from` has to `to`, which is the only other station.
static void deliver(Station &from, const Mac &fromMac, Station *toStation, Gateway *toGateway,
                    uint64_t now) {
  uint8_t buf[MAX_PAYLOAD];
  Outgoing where;
  while (from.pollAir(now, buf, where)) {
    if (toGateway != nullptr) {
      toGateway->onAirPacket(fromMac, buf, where.len, -50, now);
    } else {
      toStation->onAirPacket(fromMac, buf, where.len, -50, now);
    }
  }
}

void setup() {
  Serial.begin(115200);
  ring.init(ringStorage, sizeof ringStorage);
  const uint64_t now = esp_timer_get_time();
  gateway = new Gateway(configFor(Role::Gateway), now);
  monitor = new Station(configFor(Role::Monitor), now, &listener);
  Serial.printf("monitor ring: %u frames\n", static_cast<unsigned>(ring.capacity()));
}

void loop() {
  const uint64_t now = esp_timer_get_time();
  Frame f;
  const uint8_t data[] = {1, 2, 3};
  if (Frame::makeData(0x18001234, true, data, sizeof data, f)) {
    gateway->onWireFrame(f, now);
  }
  deliver(gateway->air(), GATEWAY_MAC, monitor, nullptr, now);
  deliver(*monitor, MONITOR_MAC, nullptr, gateway, now);
  ReceivedFrame frames[16];
  const size_t n = ring.read(frames, 16);
  for (size_t i = 0; i < n; i++) {
    Serial.printf("%08lx from node %u\n", static_cast<unsigned long>(frames[i].frame.id),
                  frames[i].peerNodeId);
  }
  delay(10);
}
