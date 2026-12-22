#include "wireless_can/esp32/wireless_can.h"

#if defined(ESP_PLATFORM)

#include <canard.h>
#include <esp_random.h>
#include <esp_timer.h>
#include <string.h>

#include "wireless_can/canard_frame.h"

namespace wireless_can {

static_assert(CANARD_FLAG_EFF == CANARD_CAN_FRAME_EFF, "canard_frame.h's flags are canard.h's");
static_assert(CANARD_FLAG_RTR == CANARD_CAN_FRAME_RTR, "canard_frame.h's flags are canard.h's");
static_assert(CANARD_FLAG_ERR == CANARD_CAN_FRAME_ERR, "canard_frame.h's flags are canard.h's");

namespace {

const uint8_t kBroadcast[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
// How long to wait for ESP-NOW's report on a send before giving up on it.
constexpr uint64_t kSendReportUs = 50000;
// The longest the task sleeps: a gateway services the wire this often.
constexpr uint64_t kMaxSleepUs = 1000000;
constexpr uint64_t kWireServiceUs = 100000;
constexpr uint64_t kPublishUs = 10000;
constexpr uint32_t kAlertStackBytes = 2048;
// How long end() waits for each task to exit.
constexpr TickType_t kExitWait = pdMS_TO_TICKS(1000);

// The interface ESP-NOW sends on in each Wi-Fi mode: STA whenever there is
// one, since AP_STA's two interfaces share the radio and its channel.
wifi_interface_t interfaceFor(wifi_mode_t mode) {
  return mode == WIFI_MODE_AP ? WIFI_IF_AP : WIFI_IF_STA;
}

uint64_t nowUs() { return static_cast<uint64_t>(esp_timer_get_time()); }

}  // namespace

std::atomic<WirelessCan *> WirelessCan::active_{nullptr};
std::atomic<int> WirelessCan::inCallback_{0};

Error WirelessCan::begin(const Config &config) {
  end();
  Error err = checkConfig(config);
  if (err == Error::None && config.mode == Mode::Off) {
    return Error::None;
  }
  if (err == Error::None &&
      (config.taskCore >= portNUM_PROCESSORS || config.taskPriority >= configMAX_PRIORITIES)) {
    err = Error::BadConfig;
  }
  if (err == Error::None) {
    err = start(config);
  }
  if (err != Error::None) {
    teardown();
    state_.store(static_cast<uint8_t>(State::kFailed));
    return err;
  }
  state_.store(static_cast<uint8_t>(State::kRunning));
  return Error::None;
}

void WirelessCan::end() {
  teardown();
  state_.store(static_cast<uint8_t>(State::kOff));
}

Error WirelessCan::start(const Config &c) {
  wifi_mode_t wifiMode = WIFI_MODE_NULL;
  if (esp_wifi_get_mode(&wifiMode) != ESP_OK || wifiMode == WIFI_MODE_NULL) {
    return Error::NoWiFi;
  }
  ifidx_.store(interfaceFor(wifiMode));
  if (c.channel != 0) {
    uint8_t primary = 0;
    wifi_second_chan_t second;
    if (esp_wifi_get_channel(&primary, &second) != ESP_OK) {
      return Error::NoWiFi;
    }
    if (primary != c.channel) {
      return Error::BadConfig;
    }
  }

  const bool hasMonitor = monitor_.init(c.monitorStorage, c.monitorBytes) > 0;
  const bool hasNodeRx = nodeRx_.init(c.nodeRxStorage, c.nodeRxBytes) > 0;
  nodeTx_.init(sendStore_, sizeof sendStore_);
  published_.write(TaskStats());
  uint32_t boot = 0;
  while (boot == 0) {
    boot = esp_random();
  }
  mode_ = c.mode;
  engine_.start(c, boot, hasMonitor ? &monitor_ : nullptr, hasNodeRx ? &nodeRx_ : nullptr,
                &nodeTx_, nowUs());

  packets_ = xQueueCreate(kPacketQueueLen, sizeof(RxPacket));
  exited_ = xSemaphoreCreateCounting(2, 0);
  if (packets_ == nullptr || exited_ == nullptr) {
    return Error::Task;
  }

  if (c.mode == Mode::Gateway &&
      !wire_.begin(c.twaiTxPin, c.twaiRxPin, c.twaiTxQueueLen, c.twaiRxQueueLen)) {
    return Error::Twai;
  }

  // WCBClient may have run earlier in this boot: ESP-NOW may be up already.
  esp_now_peer_num_t num;
  if (esp_now_get_peer_num(&num) == ESP_ERR_ESPNOW_NOT_INIT && esp_now_init() != ESP_OK) {
    return Error::EspNow;
  }
  if (!ensurePeer(kBroadcast)) {
    return Error::EspNow;
  }
  WirelessCan *expected = nullptr;
  if (!active_.compare_exchange_strong(expected, this)) {
    return Error::EspNow;  // another WirelessCan is running
  }
  if (esp_now_register_recv_cb(&WirelessCan::onRecv) != ESP_OK ||
      esp_now_register_send_cb(&WirelessCan::onSent) != ESP_OK) {
    return Error::EspNow;
  }
  callbacks_ = true;

  stop_.store(false);
  const uint32_t stack = c.taskStackBytes != 0 ? c.taskStackBytes : kDefaultTaskStackBytes;
  TaskHandle_t t = nullptr;
  if (xTaskCreatePinnedToCore(&WirelessCan::taskMain, "wcan", stack, this, c.taskPriority, &t,
                              c.taskCore) != pdPASS) {
    return Error::Task;
  }
  task_.store(t);
  tasks_++;
  if (c.mode == Mode::Gateway) {
    if (xTaskCreatePinnedToCore(&WirelessCan::alertMain, "wcan-twai", kAlertStackBytes, this,
                                c.taskPriority, &t, c.taskCore) != pdPASS) {
      return Error::Task;
    }
    tasks_++;
  }
  return Error::None;
}

void WirelessCan::teardown() {
  // Nothing new arrives from ESP-NOW, and no callback is still running.
  if (callbacks_) {
    esp_now_unregister_recv_cb();
    esp_now_unregister_send_cb();
    callbacks_ = false;
  }
  WirelessCan *self = this;
  active_.compare_exchange_strong(self, nullptr);
  while (inCallback_.load() != 0) {
    vTaskDelay(1);
  }
  // The tasks finish their pass and exit.
  stop_.store(true);
  wake();
  for (; tasks_ > 0; tasks_--) {
    xSemaphoreTake(exited_, kExitWait);
  }
  task_.store(nullptr);
  for (size_t i = 0; i < addedCount_; i++) {
    esp_now_del_peer(added_[i]);
  }
  addedCount_ = 0;
  wire_.end();
  engine_.stop();
  if (packets_ != nullptr) {
    vQueueDelete(packets_);
    packets_ = nullptr;
  }
  if (exited_ != nullptr) {
    vSemaphoreDelete(exited_);
    exited_ = nullptr;
  }
  mode_ = Mode::Off;
  airBusy_ = false;
  sendReport_.store(0);
}

// ---- The Wi-Fi task -----------------------------------------------------------

void WirelessCan::onRecv(const esp_now_recv_info_t *info, const uint8_t *data, int len) {
  inCallback_++;
  WirelessCan *self = active_.load();
  if (self != nullptr && info != nullptr && data != nullptr && len > 0) {
    if (len < 2 || data[0] != MAGIC_0 || data[1] != MAGIC_1) {
      self->rxForeign_++;  // WCB or other ESP-NOW traffic: not worth the queue
    } else if (static_cast<size_t>(len) > MAX_PAYLOAD) {
      self->rxRejected_++;
    } else {
      RxPacket p;
      memcpy(p.mac, info->src_addr, sizeof p.mac);
      p.rssi = info->rx_ctrl != nullptr ? static_cast<int8_t>(info->rx_ctrl->rssi) : 0;
      p.len = static_cast<uint8_t>(len);
      memcpy(p.data, data, static_cast<size_t>(len));
      if (xQueueSend(self->packets_, &p, 0) == pdTRUE) {
        self->wake();
      } else {
        self->packetQueueDropped_++;
      }
    }
  }
  inCallback_--;
}

void WirelessCan::onSent(const esp_now_send_info_t *info, esp_now_send_status_t status) {
  (void)info;
  inCallback_++;
  WirelessCan *self = active_.load();
  if (self != nullptr) {
    self->sendReport_.store(status == ESP_NOW_SEND_SUCCESS ? 1 : 2);
    self->wake();
  }
  inCallback_--;
}

void WirelessCan::wake() {
  TaskHandle_t t = task_.load();
  if (t != nullptr) {
    xTaskNotifyGive(t);
  }
}

// ---- Our task -----------------------------------------------------------------

void WirelessCan::taskMain(void *arg) {
  WirelessCan *self = static_cast<WirelessCan *>(arg);
  self->run();
  xSemaphoreGive(self->exited_);
  vTaskDelete(nullptr);
}

void WirelessCan::alertMain(void *arg) {
  WirelessCan *self = static_cast<WirelessCan *>(arg);
  while (!self->stop_.load()) {
    if (self->wire_.waitAlert(pdMS_TO_TICKS(20))) {
      self->wake();
    }
  }
  xSemaphoreGive(self->exited_);
  vTaskDelete(nullptr);
}

void WirelessCan::run() {
  RxPacket p;
  uint64_t lastPublishUs = 0;
  while (!stop_.load()) {
    const uint64_t now = nowUs();
    finishSend(now);
    while (xQueueReceive(packets_, &p, 0) == pdTRUE) {
      Mac from;
      memcpy(from.b, p.mac, sizeof from.b);
      engine_.onAirPacket(from, p.data, p.len, p.rssi, now);
    }
    engine_.pullOwnFrames(now);
    followWifiMode();
    if (mode_ == Mode::Gateway) {
      serviceWire(now);
    }
    Mac gone;
    while (engine_.takeRemoved(gone)) {
      forgetPeer(gone.b);
    }
    sendNextPacket(now);
    if (now - lastPublishUs >= kPublishUs) {
      publish(now);
      lastPublishUs = now;
    }
    ulTaskNotifyTake(pdTRUE, waitTicks(nowUs()));
  }
  publish(nowUs());
}

void WirelessCan::finishSend(uint64_t now) {
  if (!airBusy_) {
    return;
  }
  uint8_t report = sendReport_.exchange(0);
  if (report == 0) {
    if (now - airSentUs_ < kSendReportUs) {
      return;
    }
    report = 2;  // no report: count it as failed
  }
  airBusy_ = false;
  if (airUnicast_) {
    engine_.onAirSent(report == 1);  // a broadcast has no acknowledgement
  }
}

void WirelessCan::sendNextPacket(uint64_t now) {
  Outgoing where;
  while (!airBusy_ && engine_.pollAir(now, txBuf_, where)) {
    const uint8_t *to = where.broadcast ? kBroadcast : where.to.b;
    if (!where.broadcast && !ensurePeer(to)) {
      engine_.onAirSent(false);
      continue;
    }
    sendReport_.store(0);
    if (esp_now_send(to, txBuf_, where.len) != ESP_OK) {
      if (!where.broadcast) {
        engine_.onAirSent(false);
      }
      continue;
    }
    airBusy_ = true;
    airUnicast_ = !where.broadcast;
    airSentUs_ = now;
  }
}

void WirelessCan::serviceWire(uint64_t now) {
  Frame f;
  while (wire_.receive(f)) {
    engine_.onWireFrame(f, now);
  }
  wire_.service(static_cast<uint32_t>(now / 1000));
  state_.store(static_cast<uint8_t>(wire_.state() == TwaiWire::State::kRecovering
                                        ? State::kRecovering
                                        : State::kRunning));
  // One frame in the controller at a time, so the wire queue's priority
  // order holds; the TX_IDLE alert wakes the task for the next.
  if (wire_.idle() && engine_.nextWireFrame(now, f)) {
    wire_.transmit(f);
  }
}

uint32_t WirelessCan::waitTicks(uint64_t now) const {
  uint64_t until;
  if (airBusy_) {
    until = airSentUs_ + kSendReportUs;  // the report wakes it sooner
  } else {
    until = engine_.nextDeadline();
    if (until <= now) {
      return 0;
    }
  }
  if (mode_ == Mode::Gateway && until > now + kWireServiceUs) {
    until = now + kWireServiceUs;
  }
  if (until > now + kMaxSleepUs) {
    until = now + kMaxSleepUs;
  }
  const uint64_t us = until > now ? until - now : 0;
  const uint64_t tickUs = 1000ULL * portTICK_PERIOD_MS;
  return static_cast<uint32_t>((us + tickUs - 1) / tickUs);
}

void WirelessCan::publish(uint64_t now) {
  TaskStats t;
  t.link = engine_.snapshot(now);
  t.wire = wire_.stats();
  t.stackFreeMin =
      static_cast<uint32_t>(uxTaskGetStackHighWaterMark(nullptr) * sizeof(StackType_t));
  published_.write(t);
}

// ---- ESP-NOW peers ------------------------------------------------------------

void WirelessCan::followWifiMode() {
  wifi_mode_t m;
  if (esp_wifi_get_mode(&m) != ESP_OK || m == WIFI_MODE_NULL) {
    return;  // Wi-Fi is down: sends fail and are counted until it's back
  }
  const wifi_interface_t ifidx = interfaceFor(m);
  if (ifidx == ifidx_.load()) {
    return;
  }
  // The application switched the soft AP on or off with nothing else, so the
  // interface the peers were on is gone: move them all.
  ifidx_.store(ifidx);
  for (size_t i = 0; i < addedCount_; i++) {
    ensurePeer(added_[i]);
  }
  ensurePeer(kBroadcast);  // also if WCBClient left it, so it isn't in added_
}

bool WirelessCan::ensurePeer(const uint8_t mac[6]) {
  if (esp_now_is_peer_exist(mac)) {
    // Left by WCBClient, perhaps on another interface.
    esp_now_peer_info_t p;
    if (esp_now_get_peer(mac, &p) == ESP_OK && p.ifidx != ifidx_.load()) {
      p.ifidx = ifidx_.load();
      p.channel = 0;
      return esp_now_mod_peer(&p) == ESP_OK;
    }
    return true;
  }
  if (addedCount_ >= kMaxAddedPeers) {
    return false;
  }
  esp_now_peer_info_t p;
  memset(&p, 0, sizeof p);
  memcpy(p.peer_addr, mac, 6);
  p.channel = 0;  // the channel Wi-Fi is on
  p.ifidx = ifidx_.load();
  p.encrypt = false;  // every packet carries its own tag
  if (esp_now_add_peer(&p) != ESP_OK) {
    return false;
  }
  memcpy(added_[addedCount_++], mac, 6);
  return true;
}

void WirelessCan::forgetPeer(const uint8_t mac[6]) {
  for (size_t i = 0; i < addedCount_; i++) {
    if (memcmp(added_[i], mac, 6) == 0) {
      esp_now_del_peer(mac);
      memcpy(added_[i], added_[addedCount_ - 1], 6);
      addedCount_--;
      return;
    }
  }
}

// ---- The application's loop -----------------------------------------------------

bool WirelessCan::send(const CanardCANFrame &frame) {
  const State s = state();
  if ((mode_ != Mode::Node && mode_ != Mode::Gateway) ||
      (s != State::kRunning && s != State::kRecovering)) {
    return false;
  }
  Frame f;
  if (!frameFromCanard(frame.id, frame.data, frame.data_len, f) || !nodeTx_.tryPush(f)) {
    return false;
  }
  wake();
  return true;
}

bool WirelessCan::receive(CanardCANFrame *frame) {
  Frame f;
  if (frame == nullptr || mode_ == Mode::Off || nodeRx_.read(&f, 1) != 1) {
    return false;
  }
  *frame = CanardCANFrame();
  frame->id = canardIdOf(f);
  memcpy(frame->data, f.data, sizeof f.data);
  frame->data_len = f.dlc;
  return true;
}

size_t WirelessCan::readMonitor(ReceivedFrame *out, size_t max) {
  return mode_ == Mode::Off ? 0 : monitor_.read(out, max);
}

bool WirelessCan::stats(Stats &out) const {
  TaskStats t;
  if (!published_.read(t)) {
    return false;
  }
  out = Stats();
  out.mode = mode_;
  out.link = t.link;
  out.link.air.packetsForeign += rxForeign_.load();
  out.link.air.packetsRejected += rxRejected_.load();
  out.packetQueueDropped = packetQueueDropped_.load();
  out.monitorDropped = monitor_.dropped();
  out.nodeRxDropped = nodeRx_.dropped();
  out.nodeTxRefused = nodeTx_.refused();
  out.wire = t.wire;
  out.taskStackFreeMin = t.stackFreeMin;
  return true;
}

void WirelessCan::macInUse(uint8_t out[6]) const {
  wifi_interface_t ifidx = ifidx_.load();
  wifi_mode_t m;
  if (mode_ == Mode::Off && esp_wifi_get_mode(&m) == ESP_OK) {
    ifidx = interfaceFor(m);
  }
  if (esp_wifi_get_mac(ifidx, out) != ESP_OK) {
    memset(out, 0, 6);
  }
}

}  // namespace wireless_can

#endif  // ESP_PLATFORM
