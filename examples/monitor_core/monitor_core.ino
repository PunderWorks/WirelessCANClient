// Builds WirelessCANClient's portable core for an ESP32: it seals an
// ANNOUNCE, decodes it as a receiver would, admits the sender to the peer
// table and fills the monitor ring. Nothing goes over the air; the ESP-NOW
// adapter (src/wireless_can/esp32/) will replace this with a working example.
// CI builds it for the ESP32-S3 and ESP32-C3 to catch code that only compiles
// natively.
#include <Arduino.h>

#include <wireless_can/monitor_ring.h>
#include <wireless_can/peers.h>
#include <wireless_can/protocol.h>

using namespace wireless_can;

static MonitorRing ring;
static uint8_t ringStorage[MonitorRing::bytesFor(256)];
static PeerTable peers;
static Receiver me;

void setup() {
  Serial.begin(115200);
  ring.init(ringStorage, sizeof ringStorage);
  me.networkId = 0x5EED0001;
  for (uint8_t &b : me.key.b) {
    b = static_cast<uint8_t>(esp_random());
  }
  me.bootId = esp_random() | 1;
  Serial.printf("monitor ring: %u frames\n", static_cast<unsigned>(ring.capacity()));
}

void loop() {
  Header h;
  h.networkId = me.networkId;
  h.bootId = 0x1234;
  h.seq = static_cast<uint32_t>(millis());
  h.timeUs = static_cast<uint32_t>(esp_timer_get_time());
  Announce a;
  a.role = Role::Gateway;
  a.nodeId = 40;
  uint8_t buf[MAX_PAYLOAD];
  const size_t len = encodeAnnounce(h, a, me.key, buf);
  Packet p;
  Mac from;
  from.b[0] = 0x02;
  if (decode(buf, len, me, p) == DecodeError::None) {
    const Admit admit = peers.admit(from, p.header.bootId, esp_timer_get_time());
    if (admit.kind != Admit::Kind::Full) {
      peers.onAnnounce(admit.index, p.header, p.announce, -50, esp_timer_get_time());
      ReceivedFrame rf;
      rf.peer = from;
      rf.peerNodeId = p.announce.nodeId;
      ring.push(rf);
    }
  }
  ReceivedFrame frames[16];
  const size_t n = ring.read(frames, 16);
  for (size_t i = 0; i < n; i++) {
    Serial.printf("node %u\n", frames[i].peerNodeId);
  }
  delay(1000);
}
