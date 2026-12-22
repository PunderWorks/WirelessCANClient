// A WirelessCAN gateway: bridges this board's CAN bus (TWAI on the pins
// below) to the network, as a WirelessCAN board does, and shows the DroneCAN
// frames its own node would get. Wi-Fi must be up first; ESP-NOW rides its
// channel.
#include <Arduino.h>
#include <WiFi.h>

#include <wireless_can/esp32/wireless_can.h>

using namespace wireless_can;

static const uint8_t kChannel = 1;
static const int kTwaiTx = 5;
static const int kTwaiRx = 4;
static const uint32_t kNetworkId = 0x5EED0001;
static const uint8_t kKey[16] = {0x0f, 0x1e, 0x2d, 0x3c, 0x4b, 0x5a, 0x69, 0x78,
                                 0x87, 0x96, 0xa5, 0xb4, 0xc3, 0xd2, 0xe1, 0xf0};

static WirelessCan wcan;
static uint8_t nodeRxStorage[NodeRing::bytesFor(256)];

void setup() {
  Serial.begin(115200);
  WiFi.mode(WIFI_STA);
  WiFi.setChannel(kChannel);

  Config config;
  config.mode = Mode::Gateway;
  config.networkId = kNetworkId;
  memcpy(config.key, kKey, sizeof config.key);
  config.nodeId = 40;
  config.twaiTxPin = kTwaiTx;
  config.twaiRxPin = kTwaiRx;
  config.nodeRxStorage = nodeRxStorage;
  config.nodeRxBytes = sizeof nodeRxStorage;
  const Error err = wcan.begin(config);
  Serial.printf("WirelessCAN gateway: error %u\n", static_cast<unsigned>(err));
}

void loop() {
  CanardCANFrame f;
  while (wcan.receive(&f)) {
    Serial.printf("node rx %08lX [%u]\n", static_cast<unsigned long>(f.id & CANARD_CAN_EXT_ID_MASK),
                  f.data_len);
  }
  static uint32_t lastStats = 0;
  if (millis() - lastStats > 5000) {
    lastStats = millis();
    Stats s;
    if (wcan.stats(s)) {
      Serial.printf("state %u, peers %u, to air %lu, from air %lu, loops %lu, wire rx %lu\n",
                    static_cast<unsigned>(wcan.state()), s.link.peerCount,
                    static_cast<unsigned long>(s.link.air.framesToAir),
                    static_cast<unsigned long>(s.link.air.framesFromAir),
                    static_cast<unsigned long>(s.link.loopSuspect),
                    static_cast<unsigned long>(s.wire.rxFrames));
    }
  }
  delay(10);
}
