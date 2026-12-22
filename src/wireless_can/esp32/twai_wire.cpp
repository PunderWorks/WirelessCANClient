#include "wireless_can/esp32/twai_wire.h"

#if defined(ESP_PLATFORM)

#include <punder_can/esp32/esp32_twai_bus.h>
#include <string.h>

#include "wireless_can/canard_frame.h"

namespace wireless_can {

bool TwaiWire::begin(int txPin, int rxPin, uint32_t txQueueLen, uint32_t rxQueueLen) {
  if (state_ != State::kOff) {
    return true;
  }
  twai_general_config_t g = TWAI_GENERAL_CONFIG_DEFAULT(
      static_cast<gpio_num_t>(txPin), static_cast<gpio_num_t>(rxPin), TWAI_MODE_NORMAL);
  g.tx_queue_len = txQueueLen;
  g.rx_queue_len = rxQueueLen;
  g.alerts_enabled = TWAI_ALERT_RX_DATA | TWAI_ALERT_TX_IDLE | TWAI_ALERT_BUS_OFF |
                     TWAI_ALERT_BUS_RECOVERED | TWAI_ALERT_ERR_PASS | TWAI_ALERT_RX_QUEUE_FULL;
  const twai_timing_config_t timing = punder_can::punderworksTiming();
  const twai_filter_config_t filter = TWAI_FILTER_CONFIG_ACCEPT_ALL();
  if (twai_driver_install(&g, &timing, &filter) != ESP_OK) {
    return false;
  }
  if (twai_start() != ESP_OK) {
    twai_driver_uninstall();
    return false;
  }
  monitor_.reset();
  state_ = State::kRunning;
  return true;
}

void TwaiWire::end() {
  if (state_ == State::kOff) {
    return;
  }
  twai_stop();
  twai_driver_uninstall();
  state_ = State::kOff;
}

bool TwaiWire::transmit(const Frame &f) {
  if (state_ != State::kRunning || monitor_.offBus()) {
    monitor_.countTx(false);
    return false;
  }
  twai_message_t m;
  memset(&m, 0, sizeof m);
  m.identifier = f.id;
  m.extd = f.extended ? 1 : 0;
  m.rtr = f.remote ? 1 : 0;
  m.data_length_code = f.dlc;
  memcpy(m.data, f.data, f.payloadLen());
  const bool ok = twai_transmit(&m, 0) == ESP_OK;
  monitor_.countTx(ok);
  return ok;
}

bool TwaiWire::receive(Frame &out) {
  if (state_ == State::kOff) {
    return false;
  }
  twai_message_t m;
  while (twai_receive(&m, 0) == ESP_OK) {
    const bool ok = m.rtr ? Frame::makeRemote(m.identifier, m.extd, m.data_length_code, out)
                          : Frame::makeData(m.identifier, m.extd, m.data, m.data_length_code, out);
    if (ok) {
      monitor_.countRx(isDronecan(out));
      return true;
    }
    monitor_.countRx(false);  // not a frame we can carry: counted as ignored
  }
  return false;
}

bool TwaiWire::idle() const {
  twai_status_info_t info;
  return state_ == State::kRunning && twai_get_status_info(&info) == ESP_OK &&
         info.msgs_to_tx == 0;
}

bool TwaiWire::waitAlert(uint32_t ticks) {
  uint32_t alerts = 0;
  return state_ != State::kOff && twai_read_alerts(&alerts, ticks) == ESP_OK && alerts != 0;
}

void TwaiWire::service(uint32_t nowMs) {
  if (state_ == State::kOff) {
    return;
  }
  twai_status_info_t info;
  if (twai_get_status_info(&info) != ESP_OK) {
    return;
  }
  punder_can::ControllerStatus s;
  switch (info.state) {
    case TWAI_STATE_RUNNING:
      s.state = punder_can::ControllerStatus::State::kRunning;
      break;
    case TWAI_STATE_BUS_OFF:
      s.state = punder_can::ControllerStatus::State::kBusOff;
      break;
    case TWAI_STATE_RECOVERING:
      s.state = punder_can::ControllerStatus::State::kRecovering;
      break;
    default:
      s.state = punder_can::ControllerStatus::State::kStopped;
      break;
  }
  s.tec = info.tx_error_counter;
  s.rec = info.rx_error_counter;
  s.txFailed = info.tx_failed_count;
  s.rxMissed = info.rx_missed_count;
  s.rxOverrun = info.rx_overrun_count;
  s.arbLost = info.arb_lost_count;
  s.busErrors = info.bus_error_count;
  switch (monitor_.update(s, nowMs)) {
    case punder_can::BusMonitor::Action::kStartRecovery:
      twai_initiate_recovery();
      state_ = State::kRecovering;
      break;
    case punder_can::BusMonitor::Action::kRestart:
      if (twai_start() == ESP_OK) {
        state_ = State::kRunning;
      }
      break;
    case punder_can::BusMonitor::Action::kNone:
      break;
  }
}

}  // namespace wireless_can

#endif  // ESP_PLATFORM
