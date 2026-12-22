// A WirelessCAN air node: a full PunderCAN node with no CAN hardware, for an
// ESP32 that only has the radio (RGB lights, a periscope). Its frames go over
// the air to every other member: the gateways put them on their buses, and
// other air nodes hear them directly. It sends NodeStatus, answers
// GetNodeInfo, and prints the link's stats every few seconds.
//
// Wi-Fi must be up first, on the network's channel (Amidala's soft AP
// channel): ESP-NOW rides it, and the library never changes it.
#include <Arduino.h>
#include <WiFi.h>

#include <punder_can/app_descriptor.h>
#include <punder_can/static_node.h>
#include <wireless_can/esp32/wireless_can.h>

using namespace wireless_can;

static const uint8_t kChannel = 1;
static const uint8_t kNodeId = 60;
static const uint8_t kHwMinor = 0;
static const uint32_t kNetworkId = 0x5EED0001;
static const uint8_t kKey[16] = {0x0f, 0x1e, 0x2d, 0x3c, 0x4b, 0x5a, 0x69, 0x78,
                                 0x87, 0x96, 0xa5, 0xb4, 0xc3, 0xd2, 0xe1, 0xf0};

PUNDERCAN_APP_DESCRIPTOR(kAppDesc, "com.punderworks.example.airnode", 1, 0, 255, 0, 1, 0, 0);

static WirelessCan wcan;
static punder_can::SmallNode node;
// Frames from the air for the node, filled by the library's task. 128 frames
// cover a long loop stall on a busy network.
static uint8_t nodeRxStorage[NodeRing::bytesFor(128)];

void setup() {
  Serial.begin(115200);
  WiFi.mode(WIFI_STA);
  WiFi.setChannel(kChannel);
  // A soft AP (for a web page or firmware updates) can run alongside, and be
  // turned on and off at any time, if it's on the network's channel:
  //   WiFi.mode(WIFI_AP_STA);
  //   WiFi.softAP("periscope", "password", kChannel);

  Config config;
  config.mode = Mode::Node;
  config.networkId = kNetworkId;
  memcpy(config.key, kKey, sizeof config.key);
  config.nodeId = kNodeId;  // announced to the other members
  config.nodeRxStorage = nodeRxStorage;
  config.nodeRxBytes = sizeof nodeRxStorage;
  const Error err = wcan.begin(config);
  if (err != Error::None) {
    Serial.printf("WirelessCAN: error %u\n", static_cast<unsigned>(err));
    return;
  }

  node.setIdentity(punder_can::identityFrom(kAppDesc, kHwMinor));
  node.start(kNodeId, &wcan, millis());
}

void loop() {
  const uint32_t now = millis();
  CanardCANFrame f;
  while (wcan.receive(&f)) {
    node.onFrame(f, now);
  }
  node.tick(now);

  static uint32_t lastStats = 0;
  if (now - lastStats > 5000) {
    lastStats = now;
    Stats s;
    if (wcan.stats(s)) {
      Serial.printf("state %u, peers %u, to air %lu, from air %lu, no peer %lu\n",
                    static_cast<unsigned>(wcan.state()), s.link.peerCount,
                    static_cast<unsigned long>(s.link.air.framesToAir),
                    static_cast<unsigned long>(s.link.air.framesFromAir),
                    static_cast<unsigned long>(s.link.air.framesNoPeer));
    }
  }
  delay(1);
}
