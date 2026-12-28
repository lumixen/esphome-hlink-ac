#include "esphome/core/log.h"
#include "hlink_ac.h"

namespace esphome {
namespace hlink_ac {
static const char *const TAG = "hlink_ac";

const HlinkResponseFrame HLINK_RESPONSE_NOTHING = {HlinkResponseFrame::Status::NOTHING};
const HlinkResponseFrame HLINK_RESPONSE_PARTIAL = {HlinkResponseFrame::Status::PARTIAL};
const HlinkResponseFrame HLINK_RESPONSE_INVALID = {HlinkResponseFrame::Status::INVALID};
const HlinkResponseFrame HLINK_RESPONSE_ACK_OK = {HlinkResponseFrame::Status::OK};

HlinkAc::HlinkAc() {
  // Setup default polling features, ordering is important
  this->status_.polling_features.push_back({this->make_power_state_request_(), PollingFeatureCriticality::REQUIRED});
  this->status_.polling_features.push_back({this->make_mode_request_(), PollingFeatureCriticality::REQUIRED});
  this->status_.polling_features.push_back({this->make_target_temp_request_(), PollingFeatureCriticality::REQUIRED});
  this->status_.polling_features.push_back({this->make_current_temp_request_(), PollingFeatureCriticality::REQUIRED});
  this->status_.polling_features.push_back({this->make_fan_mode_request_(), PollingFeatureCriticality::OPTIONAL});
}

HlinkRequest HlinkAc::make_power_state_request_() {
  return {{HlinkRequestFrame::Type::MT, {FeatureType::POWER_STATE}}, [this](const HlinkResponseFrame &response) {
            auto power_state = response.p_value_as_uint16();
            if (power_state.has_value()) {
              this->hlink_entity_status_.power_state = static_cast<bool>(power_state.value());
            } else {
              this->hlink_entity_status_.power_state = {};
            }
          }};
}

HlinkRequest HlinkAc::make_mode_request_() {
  return {{HlinkRequestFrame::Type::MT, {FeatureType::MODE}}, [this](const HlinkResponseFrame &response) {
            if (!this->hlink_entity_status_.power_state.has_value()) {
              ESP_LOGW(TAG, "Can't handle climate mode response without power state data");
              return;
            }
            this->hlink_entity_status_.hlink_climate_mode = response.p_value_as_uint16();
            if (!this->hlink_entity_status_.power_state.value()) {
              // Climate mode should be off when device is turned off
              this->hlink_entity_status_.mode = esphome::climate::ClimateMode::CLIMATE_MODE_OFF;
              return;
            }
            if (this->hlink_entity_status_.hlink_climate_mode == HLINK_MODE_HEAT) {
              this->hlink_entity_status_.mode = esphome::climate::ClimateMode::CLIMATE_MODE_HEAT;
            } else if (this->hlink_entity_status_.hlink_climate_mode == HLINK_MODE_COOL) {
              this->hlink_entity_status_.mode = esphome::climate::ClimateMode::CLIMATE_MODE_COOL;
            } else if (this->hlink_entity_status_.hlink_climate_mode == HLINK_MODE_DRY) {
              this->hlink_entity_status_.mode = esphome::climate::ClimateMode::CLIMATE_MODE_DRY;
            } else if (this->hlink_entity_status_.hlink_climate_mode == HLINK_MODE_FAN) {
              this->hlink_entity_status_.mode = esphome::climate::ClimateMode::CLIMATE_MODE_FAN_ONLY;
            } else if (this->hlink_entity_status_.hlink_climate_mode == HLINK_MODE_HEAT_AUTO) {
              this->hlink_entity_status_.mode = esphome::climate::ClimateMode::CLIMATE_MODE_HEAT_COOL;
            } else if (this->hlink_entity_status_.hlink_climate_mode == HLINK_MODE_COOL_AUTO) {
              this->hlink_entity_status_.mode = esphome::climate::ClimateMode::CLIMATE_MODE_HEAT_COOL;
            } else if (this->hlink_entity_status_.hlink_climate_mode == HLINK_MODE_DRY_AUTO) {
              this->hlink_entity_status_.mode = esphome::climate::ClimateMode::CLIMATE_MODE_HEAT_COOL;
            } else if (this->hlink_entity_status_.hlink_climate_mode == HLINK_MODE_AUTO) {
              this->hlink_entity_status_.mode = esphome::climate::ClimateMode::CLIMATE_MODE_HEAT_COOL;
            }
          }};
}

HlinkRequest HlinkAc::make_target_temp_request_() {
  return {
      {HlinkRequestFrame::Type::MT, {FeatureType::TARGET_TEMP}}, [this](const HlinkResponseFrame &response) {
        if (this->hlink_entity_status_.power_state.has_value() && !this->hlink_entity_status_.power_state.value()) {
          this->hlink_entity_status_.target_temperature = NAN;
          return;
        }
        if (response.p_value_as_uint16().has_value()) {
          uint16_t target_temperature = response.p_value_as_uint16().value();
          if (this->hlink_entity_status_.hlink_climate_mode.has_value() &&
              this->is_auto_temperature_mode_(this->hlink_entity_status_.hlink_climate_mode.value()) &&
              target_temperature >= 0xFF00) {
            // In auto mode the target temperature control is not available
            // Instead, AC expects temperature offset in range [-3;+3] C
            // AUTO HEATING: FFFD -> FFFF, FFFE -> FF00, FFFF -> FF01, FF00 -> FF02, FF01 -> FF03, FF02 -> FF04,
            // FF03 -> FF05
            // AUTO COOLING: FFFD -> FFFB, FFFE -> FFFC, FFFF -> FFFD, FF00 -> FFFE, FF01 -> FFFF, FF02 -> FF00,
            // FF03 -> FF01
            // Needs testing, it's not clear if offset makes any difference in real life
            int8_t offset_temp = static_cast<int8_t>(target_temperature - 0xFF00);
            int8_t adjusted_offset = offset_temp;
            if (this->hlink_entity_status_.hlink_climate_mode == HLINK_MODE_HEAT_AUTO) {
              adjusted_offset = offset_temp - 2;
            } else if (this->hlink_entity_status_.hlink_climate_mode == HLINK_MODE_COOL_AUTO) {
              adjusted_offset = offset_temp + 2;
            }
            this->hlink_entity_status_.target_temperature =
                this->clamp_auto_temperature_(this->reference_temperature_ + adjusted_offset);
          } else if (target_temperature >= PROTOCOL_TARGET_TEMP_MIN && target_temperature <= PROTOCOL_TARGET_TEMP_MAX) {
            this->hlink_entity_status_.target_temperature = target_temperature;
          } else {
            this->hlink_entity_status_.target_temperature = NAN;
          }
        }
      }};
}

HlinkRequest HlinkAc::make_current_temp_request_() {
  return {{HlinkRequestFrame::Type::MT, {FeatureType::CURRENT_INDOOR_TEMP}},
          [this](const HlinkResponseFrame &response) {
            this->hlink_entity_status_.current_temperature = response.p_value_as_uint16();
#ifdef USE_SENSOR
            this->update_sensor_state_(this->indoor_temperature_sensor_,
                                       this->hlink_entity_status_.current_temperature.value_or(NAN));
#endif
          }};
}

HlinkRequest HlinkAc::make_fan_mode_request_() {
  return {{HlinkRequestFrame::Type::MT, {FeatureType::FAN_MODE}}, [this](const HlinkResponseFrame &response) {
            if (response.p_value_as_uint16() == HLINK_FAN_AUTO) {
              this->hlink_entity_status_.fan_mode = esphome::climate::ClimateFanMode::CLIMATE_FAN_AUTO;
            } else if (response.p_value_as_uint16() == HLINK_FAN_HIGH) {
              this->hlink_entity_status_.fan_mode = esphome::climate::ClimateFanMode::CLIMATE_FAN_HIGH;
            } else if (response.p_value_as_uint16() == HLINK_FAN_MEDIUM) {
              this->hlink_entity_status_.fan_mode = esphome::climate::ClimateFanMode::CLIMATE_FAN_MEDIUM;
            } else if (response.p_value_as_uint16() == HLINK_FAN_LOW) {
              this->hlink_entity_status_.fan_mode = esphome::climate::ClimateFanMode::CLIMATE_FAN_LOW;
            } else if (response.p_value_as_uint16() == HLINK_FAN_QUIET) {
              this->hlink_entity_status_.fan_mode = esphome::climate::ClimateFanMode::CLIMATE_FAN_QUIET;
            }
          }};
}

void HlinkAc::setup() {
  // Version must be bumped when the settings struct layout changes.
  constexpr uint32_t settings_version = 0x5E6C7A8B;
  this->rtc_ = this->make_entity_preference<HlinkAcSettings>(settings_version);
  HlinkAcSettings recovered_settings{};
  auto beeper_enabled = false;
  if (this->rtc_.load(&recovered_settings)) {
    beeper_enabled = recovered_settings.beeper_enabled;
    this->stored_target_temperatures_.heat_target_temperature = this->restore_target_temperature_(
        recovered_settings.heat_target_temperature, PROTOCOL_TARGET_TEMP_MIN, PROTOCOL_TARGET_TEMP_MAX);
    this->stored_target_temperatures_.cool_target_temperature = this->restore_target_temperature_(
        recovered_settings.cool_target_temperature, PROTOCOL_TARGET_TEMP_MIN, PROTOCOL_TARGET_TEMP_MAX);
    this->stored_target_temperatures_.heat_cool_target_temperature = this->restore_target_temperature_(
        recovered_settings.heat_cool_target_temperature, this->auto_min_temperature_(), this->auto_max_temperature_());
    this->stored_target_temperatures_.dry_target_temperature = this->restore_target_temperature_(
        recovered_settings.dry_target_temperature, PROTOCOL_TARGET_TEMP_MIN, PROTOCOL_TARGET_TEMP_MAX);
  }
#ifdef USE_SWITCH
  if (this->beeper_switch_ != nullptr && beeper_enabled != this->beeper_switch_->state) {
    this->beeper_switch_->publish_state(beeper_enabled);
  }
#endif
  this->status_.state = INIT;
  ESP_LOGI(TAG, "Component initialized.");
}

void HlinkAc::dump_config() {
  ESP_LOGCONFIG(
      TAG,
      "Hlink AC:\n"
      "  Power state: %s\n"
      "  Mode: %s\n"
      "  Fan mode: %s\n"
      "  Swing mode: %s\n"
      "  Current temperature: %s\n"
      "  Target temperature: %s\n"
      "  Model: %s",
      this->hlink_entity_status_.power_state.has_value() ? this->hlink_entity_status_.power_state.value() ? "ON" : "OFF"
                                                         : "N/A",
      this->hlink_entity_status_.mode.has_value()
          ? LOG_STR_ARG(climate_mode_to_string(this->hlink_entity_status_.mode.value()))
          : "N/A",
      this->hlink_entity_status_.fan_mode.has_value()
          ? LOG_STR_ARG(climate_fan_mode_to_string(this->hlink_entity_status_.fan_mode.value()))
          : "N/A",
      this->hlink_entity_status_.swing_mode.has_value()
          ? LOG_STR_ARG(climate_swing_mode_to_string(this->hlink_entity_status_.swing_mode.value()))
          : "N/A",
      this->hlink_entity_status_.current_temperature.has_value()
          ? std::to_string(static_cast<int16_t>(this->hlink_entity_status_.current_temperature.value())).c_str()
          : "N/A",
      this->format_target_temperature_log_(
              this->hlink_entity_status_.target_temperature,
              this->hlink_entity_status_.hlink_climate_mode.has_value() &&
                  this->is_auto_temperature_mode_(this->hlink_entity_status_.hlink_climate_mode.value()))
          .c_str(),
      this->hlink_entity_status_.model_name.has_value() ? this->hlink_entity_status_.model_name.value().c_str()
                                                        : "N/A");
#ifdef USE_SWITCH
  ESP_LOGCONFIG(TAG, "  Remote lock: %s",
                this->hlink_entity_status_.remote_control_lock.has_value()
                    ? this->hlink_entity_status_.remote_control_lock.value() ? "ON" : "OFF"
                    : "N/A");
#endif
}

void HlinkAc::set_status_update_interval(uint32_t interval_ms) {
  this->status_.status_update_interval_ms = interval_ms;
}

void HlinkAc::set_reference_temperature(float reference_temperature) {
  this->reference_temperature_ = reference_temperature;
}

void HlinkAc::set_remember_target_temperatures(bool remember) { this->remember_target_temperatures_ = remember; }

void HlinkAc::set_polling_feature_criticality(FeatureType feature, PollingFeatureCriticality criticality) {
  const bool is_core_climate_feature = feature == FeatureType::POWER_STATE || feature == FeatureType::MODE ||
                                       feature == FeatureType::TARGET_TEMP ||
                                       feature == FeatureType::CURRENT_INDOOR_TEMP;
  if (is_core_climate_feature && criticality == PollingFeatureCriticality::OPTIONAL) {
    ESP_LOGW(TAG, "Core climate polling feature [%04X] cannot be configured as optional",
             static_cast<uint16_t>(feature));
    return;
  }
  this->polling_feature_criticality_overrides_.push_back({feature, criticality});
}

void HlinkAc::refresh_non_idle_timeout_(uint32_t non_idle_timeout_limit_ms) {
  this->status_.timeout_counter_started_at_ms = this->current_time_ms();
  this->status_.non_idle_timeout_limit_ms = non_idle_timeout_limit_ms;
}

bool HlinkAc::reached_timeout_threshold_() const {
  return this->current_time_ms() - this->status_.timeout_counter_started_at_ms >
         this->status_.non_idle_timeout_limit_ms;
}

bool HlinkAc::can_send_next_frame_() const {
  // Min interval between received frame and next request frame shouldn't be less than MIN_INTERVAL_BETWEEN_REQUESTS
  // ms or AC will return NG
  return this->current_time_ms() - this->status_.last_frame_received_at_ms > MIN_INTERVAL_BETWEEN_REQUESTS;
}

bool HlinkAc::can_start_next_polling_() const {
  return (this->status_.last_status_polling_finished_at_ms + this->status_.status_update_interval_ms) <
         this->current_time_ms();
}

void HlinkAc::request_status_update_() {
  if (this->status_.state == IDLE) {
    // Launch a full polling cycle over all configured features. Completing or failing the cycle re-arms the status
    // update interval, allowing the IDLE block to start the next polling cycle on time.
    PollCycleDefinition def{};
    def.features = this->status_.polling_features;
    def.on_completed = [this]() {
      this->refresh_status_polling_finished_at_();
      return PUBLISH_UPDATE_IF_ANY;
    };
    def.on_failure = [this]() {
      this->refresh_status_polling_finished_at_();
      return IDLE;
    };
    this->start_poll_cycle_(std::move(def));
  }
}

void HlinkAc::start_poll_cycle_(PollCycleDefinition def) {
  for (const auto &override : this->polling_feature_criticality_overrides_) {
    for (auto &feature : def.features) {
      if (feature.request.request_frame.p.address == override.feature) {
        feature.criticality = override.criticality;
      }
    }
  }
  this->status_.polling_cycle.start(std::move(def));
  this->status_.state = REQUEST_NEXT_STATUS_FEATURE;
  this->refresh_non_idle_timeout_(this->status_.polling_cycle.timeout_ms());
}

/*
 * Main loop implements a state machine with the following states:
 * 1. INIT - starts a minimal polling cycle (power, mode, target and current temperature) on first boot. The cycle is
 *    retried until a minimal status is received, then the component transitions to PUBLISH_UPDATE_IF_ANY.
 * 2. IDLE - does nothing.
 * 3. REQUEST_NEXT_STATUS_FEATURE - sends a request for the next feature of the current polling cycle; the cycle
 *    definition is stored in the polling_cycle.
 * 4. READ_FEATURE_RESPONSE - reads a response for the requested hlink feature.
 * 5. POLL_DONE - all features of the current polling cycle were polled; runs the cycle completion hook which decides
 *    the next state.
 * 6. PUBLISH_UPDATE_IF_ANY - once all features are read, updates components if there are any changes.
 * 7. CAPTURE_TARGET_TEMPERATURE - stores the last seen target temperature per mode if the corresponding option is
 *    enabled.
 * 8. APPLY_REQUEST - applies the requested climate controls from the queue.
 * 9. ACK_APPLIED_REQUEST - confirms successfully applied control request.
 */
void HlinkAc::loop() {
  if (this->status_.state == INIT && this->can_send_next_frame_()) {
    PollCycleDefinition boot_definition{};
    boot_definition.features = {{this->make_power_state_request_(), PollingFeatureCriticality::REQUIRED},
                                {this->make_mode_request_(), PollingFeatureCriticality::REQUIRED},
                                {this->make_target_temp_request_(), PollingFeatureCriticality::REQUIRED},
                                {this->make_current_temp_request_(), PollingFeatureCriticality::REQUIRED}};
    boot_definition.on_completed = [this]() {
      this->refresh_status_polling_finished_at_();
      return this->hlink_entity_status_.has_minimal_hvac_status() ? PUBLISH_UPDATE_IF_ANY : INIT;
    };
    boot_definition.on_failure = [this]() {
      this->refresh_status_polling_finished_at_();
      return INIT;
    };
    this->start_poll_cycle_(std::move(boot_definition));
    return;
  }

  if (this->status_.state == REQUEST_NEXT_STATUS_FEATURE && this->can_send_next_frame_()) {
    HlinkRequest state_feature_request = this->status_.polling_cycle.current_request();
    this->status_.current_request = make_unique<HlinkRequest>(state_feature_request);
    this->write_hlink_frame_(state_feature_request.request_frame);
    this->status_.state = READ_FEATURE_RESPONSE;
    return;
  }

  if (this->status_.state == READ_FEATURE_RESPONSE) {
    HlinkResponseFrame response = this->read_hlink_frame_();
    if (this->status_.current_request == nullptr) {
      ESP_LOGW(TAG, "Received response for unknown feature");
      this->status_.reset_state();
      return;
    }
    HlinkRequest requested_feature = *this->status_.current_request;
    if (this->handle_hlink_request_response_(requested_feature, response)) {
      // NG on required features invalidates the cycle; optional feature failures must not block publishing state.
      if (response.status != HlinkResponseFrame::Status::OK &&
          this->status_.polling_cycle.current_feature_criticality() == PollingFeatureCriticality::REQUIRED) {
        this->status_.polling_cycle.mark_feature_failure();
      }
      if (this->status_.polling_cycle.has_more_features()) {
        this->status_.polling_cycle.advance();
        this->status_.state = REQUEST_NEXT_STATUS_FEATURE;
      } else {
        this->status_.state = POLL_DONE;
      }
      this->status_.current_request = nullptr;
    }
  }

  if (this->status_.state == POLL_DONE) {
    HlinkComponentState next_state = this->status_.polling_cycle.has_feature_failure()
                                         ? this->status_.polling_cycle.dispatch_failure()
                                         : this->status_.polling_cycle.dispatch_completion();
    this->status_.polling_cycle.clear();
    this->status_.state = next_state;
    return;
  }

  if (this->status_.state == PUBLISH_UPDATE_IF_ANY) {
    this->publish_updates_if_any_();
    this->status_.state = CAPTURE_TARGET_TEMPERATURE;
    return;
  }

  if (this->status_.state == CAPTURE_TARGET_TEMPERATURE) {
    this->capture_target_temperature_from_status_();
    this->status_.state = IDLE;
    return;
  }

  if (this->status_.state == APPLY_REQUEST && this->can_send_next_frame_()) {
    if (this->status_.requests_left_to_apply > 0) {
      std::unique_ptr<HlinkRequest> request_msg = this->pending_action_requests_.dequeue();
      if (request_msg != nullptr) {
        this->write_hlink_frame_(request_msg->request_frame);
        this->status_.current_request = std::move(request_msg);
        this->status_.requests_left_to_apply--;
        this->status_.state = ACK_APPLIED_REQUEST;
        return;
      } else {
        this->status_.state = IDLE;
      }
    } else {
      this->status_.state = IDLE;
    }
  }

  if (this->status_.state == ACK_APPLIED_REQUEST) {
    HlinkResponseFrame response = this->read_hlink_frame_();
    if (this->handle_hlink_request_response_(*this->status_.current_request, response)) {
      if (this->status_.requests_left_to_apply > 0) {
        this->status_.state = APPLY_REQUEST;
      } else {
        this->status_.state = IDLE;
      }
      this->status_.current_request = nullptr;
    }
    // Update status right away after the applied batch
    if (this->status_.state == IDLE) {
      this->request_status_update_();
    }
  }

  // Reset status if we reached timeout deadline
  if (this->status_.state != IDLE && this->reached_timeout_threshold_()) {
    ESP_LOGW(TAG, "Reached global timeout threshold while performing [%s] state action.",
             this->status_.state == REQUEST_NEXT_STATUS_FEATURE  ? "REQUEST_NEXT_STATUS_FEATURE"
             : this->status_.state == READ_FEATURE_RESPONSE      ? "READ_FEATURE_RESPONSE"
             : this->status_.state == POLL_DONE                  ? "POLL_DONE"
             : this->status_.state == PUBLISH_UPDATE_IF_ANY      ? "PUBLISH_UPDATE_IF_ANY"
             : this->status_.state == CAPTURE_TARGET_TEMPERATURE ? "CAPTURE_TARGET_TEMPERATURE"
             : this->status_.state == APPLY_REQUEST              ? "APPLY_REQUEST"
             : this->status_.state == ACK_APPLIED_REQUEST        ? "ACK_APPLIED_REQUEST"
                                                                 : "UNKNOWN");
    ESP_LOGW(
        TAG,
        "Component state: polling_cycle_active=%s, polling_cycle_index=%d, non_idle_timeout_limit_ms=%lu, "
        "last_status_polling_finished_at_ms=%lu, last_frame_received_at_ms=%lu, timeout_counter_started_at_ms=%lu, "
        "requests_left_to_apply=%u, pending_action_requests_size=%d, pending_low_priority_hlink_request=%s",
        this->status_.polling_cycle.is_active() ? "YES" : "NO",
        this->status_.polling_cycle.is_active() ? this->status_.polling_cycle.get_requested_feature_index_for_debug()
                                                : -1,
        this->status_.non_idle_timeout_limit_ms, this->status_.last_status_polling_finished_at_ms,
        this->status_.last_frame_received_at_ms, this->status_.timeout_counter_started_at_ms,
        this->status_.requests_left_to_apply, this->pending_action_requests_.size(),
        this->status_.low_priority_hlink_request.has_value() ? "YES" : "NO");
    if (this->status_.current_request != nullptr) {
      // ESPHome 2026.11.0 replaced format_hex_pretty(vector), which returned
      // std::string, with format_hex_pretty_to(buffer, data). The new helper
      // writes into caller-owned storage and returns char*. An H-Link payload
      // is only a few bytes, so a 64-byte buffer is ample.
      char hex_buf[64];
      ESP_LOGW(TAG, "Request time out: [%s - %04X,%s]",
               this->status_.current_request->request_frame.type == HlinkRequestFrame::Type::MT ? "MT" : "ST",
               this->status_.current_request->request_frame.p.address,
               this->status_.current_request->request_frame.p.data.has_value()
                   ? esphome::format_hex_pretty_to(
                         hex_buf, this->status_.current_request->request_frame.p.data.value())
                   : "none");
      auto timeout_callback = this->status_.current_request->timeout_callback;
      if (timeout_callback != nullptr) {
        timeout_callback();
      }
    }
    if (this->status_.state == READ_FEATURE_RESPONSE || this->status_.state == ACK_APPLIED_REQUEST) {
      ESP_LOGW(TAG, "RX buffer: %s, read size: %d", this->status_.hlink_response_buffer.c_str(),
               this->status_.hlink_response_buffer_index);
    }
    // Reset pending requests queue to avoid the infinite loop
    while (!this->pending_action_requests_.is_empty()) {
      this->pending_action_requests_.dequeue();
    }
    HlinkComponentState next_state =
        this->status_.polling_cycle.is_active() ? this->status_.polling_cycle.dispatch_failure() : IDLE;
    this->status_.reset_state();
    this->status_.state = next_state;
  }

  // If there are any pending requests - apply them ASAP
  if ((this->status_.state == IDLE || this->status_.state == REQUEST_NEXT_STATUS_FEATURE) &&
      this->pending_action_requests_.size() > 0) {
    this->status_.reset_state();
#ifdef USE_SWITCH
    // Makes beep sound if beeper switch is available and turned on
    if (this->beeper_switch_ != nullptr && this->beeper_switch_->state) {
      this->enqueue_request_(
          HlinkRequestFrame::with_uint8(HlinkRequestFrame::Type::ST, FeatureType::BEEPER, HLINK_BEEP_ACTION));
    }
#endif
    this->status_.requests_left_to_apply = this->pending_action_requests_.size();
    this->status_.state = APPLY_REQUEST;
    this->refresh_non_idle_timeout_(2000);
  }

  // Start polling cycle if we are in IDLE state and the status update interval is reached
  if (this->status_.state == IDLE && this->can_start_next_polling_()) {
    this->request_status_update_();
  }

  // Request low priority feature if idling and nothing else to do. Modeled as a single-feature polling cycle.
  if (this->status_.state == IDLE && this->status_.low_priority_hlink_request.has_value()) {
    PollCycleDefinition low_priority_definition{};
    low_priority_definition.features.push_back(
        {this->status_.low_priority_hlink_request.value(), PollingFeatureCriticality::OPTIONAL});
    low_priority_definition.on_completed = []() { return IDLE; };
    low_priority_definition.on_failure = []() { return IDLE; };
    this->status_.low_priority_hlink_request = {};
    this->start_poll_cycle_(std::move(low_priority_definition));
  }
}

bool HlinkAc::handle_hlink_request_response_(const HlinkRequest &request, const HlinkResponseFrame &response) {
  if (response.status == HlinkResponseFrame::Status::NOTHING ||
      response.status == HlinkResponseFrame::Status::PARTIAL) {
    return false;
  }
  switch (response.status) {
    case HlinkResponseFrame::Status::OK:
      if (request.ok_callback != nullptr) {
        request.ok_callback(response);
      }
      break;
    case HlinkResponseFrame::Status::NG:
      ESP_LOGW(TAG, "Received NG response for [%s - %04X]",
               request.request_frame.type == HlinkRequestFrame::Type::MT ? "MT" : "ST",
               request.request_frame.p.address);
      if (request.ng_callback != nullptr) {
        request.ng_callback();
      }
      break;
    case HlinkResponseFrame::Status::INVALID:
      if (request.invalid_callback != nullptr) {
        request.invalid_callback();
      }
      ESP_LOGW(TAG, "Received INVALID response for [%s - %04X]",
               request.request_frame.type == HlinkRequestFrame::Type::MT ? "MT" : "ST",
               request.request_frame.p.address);
      break;
    default:
      break;
  }
  return true;
}

void HlinkAc::publish_updates_if_any_() {
  if (this->hlink_entity_status_.has_minimal_hvac_status()) {
    bool should_publish_climate_state = false;
    // Mode
    if (this->mode != this->hlink_entity_status_.mode.value()) {
      this->mode = this->hlink_entity_status_.mode.value();
      if (this->mode == esphome::climate::ClimateMode::CLIMATE_MODE_OFF) {
        this->hlink_entity_status_.target_temperature = NAN;
      }
      should_publish_climate_state = true;
    }
    // Target Temp
    if (!is_nanable_equal_(this->target_temperature, this->hlink_entity_status_.target_temperature.value())) {
      this->target_temperature = this->hlink_entity_status_.target_temperature.value();
      should_publish_climate_state = true;
    }
    // Current Temp
    if (this->current_temperature != this->hlink_entity_status_.current_temperature.value()) {
      this->current_temperature = this->hlink_entity_status_.current_temperature.value();
      should_publish_climate_state = true;
    }
    // Fan Mode
    if (this->hlink_entity_status_.fan_mode.has_value() &&
        this->fan_mode != this->hlink_entity_status_.fan_mode.value()) {
      this->fan_mode = this->hlink_entity_status_.fan_mode.value();
      should_publish_climate_state = true;
    }
    // Swing Mode
    if (this->hlink_entity_status_.swing_mode.has_value() &&
        this->swing_mode != this->hlink_entity_status_.swing_mode.value()) {
      this->swing_mode = this->hlink_entity_status_.swing_mode.value();
      should_publish_climate_state = true;
    }
    // HVAC Action (actively heating, cooling, etc.)
    if (this->hlink_entity_status_.action.has_value() && this->hlink_entity_status_.action.value() != this->action) {
      this->action = this->hlink_entity_status_.action.value();
      should_publish_climate_state = true;
    }
    // Leave home mode
    if (this->hlink_entity_status_.leave_home_enabled.has_value()) {
      esphome::climate::ClimatePreset climate_preset = esphome::climate::ClimatePreset::CLIMATE_PRESET_NONE;
      if (this->hlink_entity_status_.leave_home_enabled.value() && this->hlink_entity_status_.power_state.value() &&
          this->hlink_entity_status_.target_temperature == 10) {
        climate_preset = esphome::climate::ClimatePreset::CLIMATE_PRESET_AWAY;
      }
      if (this->preset != climate_preset) {
        this->preset = climate_preset;
        should_publish_climate_state = true;
      }
    }
    if (should_publish_climate_state) {
      this->publish_state();
    }
  }
#ifdef USE_SWITCH
  if (this->remote_lock_switch_ != nullptr && this->hlink_entity_status_.remote_control_lock.has_value() &&
      this->remote_lock_switch_->state != this->hlink_entity_status_.remote_control_lock.value()) {
    this->remote_lock_switch_->publish_state(this->hlink_entity_status_.remote_control_lock.value());
  }
#endif
#ifdef USE_TEXT_SENSOR
  if (this->model_name_text_sensor_ != nullptr && this->hlink_entity_status_.model_name.has_value() &&
      this->model_name_text_sensor_->state != this->hlink_entity_status_.model_name.value()) {
    this->model_name_text_sensor_->publish_state(this->hlink_entity_status_.model_name.value());
  }
#endif
}

void HlinkAc::write_hlink_frame_(HlinkRequestFrame frame) {
  // Reset uart buffer before sending new frame
  if (this->available()) {
    ESP_LOGW(TAG,
             "UART RX buffer is not empty before sending H-link frame. Normally this shouldn't happen. Flushing it.");
    while (this->available()) {
      this->read();
    }
  }
  this->status_.reset_response_buffer();

  const char *message_type = frame.type == HlinkRequestFrame::Type::MT ? "MT" : "ST";
  uint8_t message_size = 17;  // Default message, e.g. "MT P=1234 C=1234\r"
  if (frame.p.data.has_value()) {
    message_size += frame.p.data.value().size() * 2 + 1;  // "ST P=1234,12345.. C=1234\r" +1 for comma
  }
  std::string message(message_size, 0x00);
  uint16_t checksum = 0xFFFF - (frame.p.address >> 8) - (frame.p.address & 0xFF);
  if (frame.p.data.has_value()) {
    for (const auto &byte : frame.p.data.value()) {
      checksum -= byte;
    }
  }
  if (frame.p.data.has_value()) {
    char p_data_string[frame.p.data.value().size() * 2 + 1];
    char *p_data_ptr_iterator = p_data_string;
    for (const uint8_t &byte : frame.p.data.value()) {
      sprintf(p_data_ptr_iterator, "%02X", byte);
      p_data_ptr_iterator += 2;
    }
    *p_data_ptr_iterator = '\0';
    sprintf(&message[0], "%s P=%04X,%s C=%04X\r", message_type, frame.p.address, p_data_string, checksum);
  } else {
    sprintf(&message[0], "%s P=%04X C=%04X\r", message_type, frame.p.address, checksum);
  }
  // Send the message to uart
  this->write_str(message.c_str());
}

// Returns PARTIAL state if the response is not finished yet
// Returns NOTHING state if nothing available on UART input yet
HlinkResponseFrame HlinkAc::read_hlink_frame_() {
  auto &response_buf = this->status_.hlink_response_buffer;
  auto &read_index = this->status_.hlink_response_buffer_index;
  uint32_t read_started_at_ms = this->current_time_ms();

  // Read bytes from UART until CR, timeout or full buffer
  while (this->available()) {
    // Just prevent blocking the loop if it takes too long to read the response
    if (this->current_time_ms() - read_started_at_ms > 30) {
      ESP_LOGD(TAG, "Partially read the message, [%d] bytes.", read_index);
      return HLINK_RESPONSE_PARTIAL;
    }
    if (read_index >= HLINK_MSG_READ_BUFFER_SIZE) {
      ESP_LOGE(TAG, "RX buffer overflow (>%d bytes). Buffer: [%s]", HLINK_MSG_READ_BUFFER_SIZE, response_buf.c_str());
      return HLINK_RESPONSE_INVALID;
    }
    if (!this->read_byte(reinterpret_cast<uint8_t *>(&response_buf[read_index]))) {
      ESP_LOGW(TAG, "Failed to read frame byte at index %d", read_index);
      return HLINK_RESPONSE_INVALID;
    }
    if (response_buf[read_index] == ASCII_CR) {
      if (!this->available()) {
        break;  // If we reached CR and there is no more data available, we can stop reading
      } else {
        // If there is more data available after CR, we should continue and log a warning
        ESP_LOGW(TAG, "There is more data available after CR. Buffer: %s", response_buf.c_str());
      }
    }
    read_index++;
  }

  if (read_index == 0) {
    return HLINK_RESPONSE_NOTHING;
  }
  if (read_index < HLINK_MSG_READ_BUFFER_SIZE && response_buf[read_index] != ASCII_CR) {
    return HLINK_RESPONSE_PARTIAL;
  }

  // Update the timestamp of the last successfully received frame
  this->status_.last_frame_received_at_ms = this->current_time_ms();
  std::vector<std::string> response_tokens;
  for (int i = 0, last_space_i = 0; i <= read_index; i++) {
    if (response_buf[i] == ' ' || response_buf[i] == '\r') {
      uint8_t pos_shift = last_space_i > 0 ? 2 : 0;  // Shift ahead to remove 'X=' from the tokens after initial OK/NG
      response_tokens.push_back(response_buf.substr(last_space_i + pos_shift, i - last_space_i - pos_shift));
      last_space_i = i + 1;
    }
  }
  if (response_tokens.size() == 1 && response_tokens[0] == HLINK_MSG_OK_TOKEN) {
    // ACK frame
    return HLINK_RESPONSE_ACK_OK;
  }
  if (response_tokens.size() != 3) {
    ESP_LOGW(TAG, "Invalid response: %s", response_buf.c_str());
    return HLINK_RESPONSE_INVALID;
  }

  HlinkResponseFrame::Status status;
  if (response_tokens[0] == HLINK_MSG_OK_TOKEN) {
    status = HlinkResponseFrame::Status::OK;
  } else if (response_tokens[0] == HLINK_MSG_NG_TOKEN) {
    status = HlinkResponseFrame::Status::NG;
  } else {
    ESP_LOGW(TAG, "Unexpected token in response: [%s]. Response tokens array size: %d", response_tokens[0].c_str(),
             response_tokens.size());
    for (int i = 0; i < response_tokens.size(); i++) {
      ESP_LOGW(TAG, "Token %d: %s", i, response_tokens[i].c_str());
    }
    return HLINK_RESPONSE_INVALID;
  }
  if (response_tokens[1].size() < 2 || response_tokens[1].size() % 2 != 0) {
    ESP_LOGW(TAG, "Invalid length for P= value: %s", response_tokens[1].c_str());
    return HLINK_RESPONSE_INVALID;
  }
  std::vector<uint8_t> p_value;
  for (size_t i = 0; i < response_tokens[1].size(); i += 2) {
    p_value.push_back(static_cast<uint8_t>(std::stoi(response_tokens[1].substr(i, 2), nullptr, 16)));
  }
  uint16_t checksum = std::stoi(response_tokens[2], nullptr, 16);
  // Validate checksum
  uint16_t calculated_checksum = 0xFFFF;
  for (size_t i = 0; i < p_value.size(); i++) {
    calculated_checksum -= p_value[i];
  }
  if (calculated_checksum != checksum) {
    ESP_LOGW(TAG, "Invalid checksum in the response frame: expected %04X, got %04X", calculated_checksum, checksum);
    return HLINK_RESPONSE_INVALID;
  }
  return {status, p_value, checksum};
}

void HlinkAc::reset_air_filter_clean_warning() {
  this->enqueue_request_(
      HlinkRequestFrame::with_uint8(HlinkRequestFrame::Type::ST, FeatureType::CLEAN_FILTER_WARNING_RESET, 0x01));
}

void HlinkAc::send_hlink_cmd(std::string cmd_type, std::string address, optional<std::string> data) {
  if (address.size() != 4) {
    ESP_LOGW(TAG, "Invalid address length: %s", address.c_str());
    return;
  }
  if (cmd_type != "ST" && cmd_type != "MT") {
    ESP_LOGW(TAG, "Invalid command type: %s", cmd_type.c_str());
    return;
  }
  if (cmd_type == "MT" && data.has_value()) {
    ESP_LOGW(TAG, "MT command should not have data: %s", data->c_str());
    return;
  }
  if (data.has_value() && data->size() % 2 != 0) {
    ESP_LOGW(TAG, "Invalid data length: %s", data->c_str());
    return;
  }
  auto ok_callback = [this, cmd_type, address, data](const HlinkResponseFrame &response) {
    ESP_LOGD(TAG, "Successfully applied custom request [%s:%s:%s]", cmd_type.c_str(), address.c_str(),
             data.has_value() ? data->c_str() : "no data");
    this->send_hlink_cmd_result_callback_.call(
        {HLINK_MSG_OK_TOKEN, cmd_type, address, data, response.p_value_as_string()});
  };
  auto ng_callback = [this, cmd_type, address, data]() {
    ESP_LOGD(TAG, "Failed to apply custom request [%s:%s]", cmd_type.c_str(), address.c_str());
    this->send_hlink_cmd_result_callback_.call({HLINK_MSG_NG_TOKEN, cmd_type, address, data, {}});
  };
  auto timeout_callback = [this, cmd_type, address, data]() {
    ESP_LOGD(TAG, "Timeout while applying a custom request [%s:%s]", cmd_type.c_str(), address.c_str());
    this->send_hlink_cmd_result_callback_.call({TIMEOUT, cmd_type, address, data, {}});
  };
  if (cmd_type == "MT") {
    this->enqueue_request_({HlinkRequestFrame::Type::MT, {static_cast<uint16_t>(std::stoi(address, nullptr, 16))}},
                           ok_callback, ng_callback, timeout_callback);
  } else if (cmd_type == "ST") {
    this->enqueue_request_(
        HlinkRequestFrame::with_string(HlinkRequestFrame::Type::ST,
                                       static_cast<uint16_t>(std::stoi(address, nullptr, 16)), data.value()),
        ok_callback, ng_callback, timeout_callback);
  }
}

void HlinkAc::add_send_hlink_cmd_result_callback(std::function<void(const SendHlinkCmdResult &)> &&callback) {
  this->send_hlink_cmd_result_callback_.add(std::move(callback));
}

void HlinkAc::control(const esphome::climate::ClimateCall &call) {
  climate::ClimateMode requested_mode = call.get_mode().value_or(this->mode);
  if (call.get_mode().has_value()) {
    climate::ClimateMode mode = *call.get_mode();
    uint16_t power_state = 0x0001;
    uint16_t h_link_mode = HLINK_MODE_AUTO;
    switch (mode) {
      case climate::ClimateMode::CLIMATE_MODE_OFF:
        power_state = 0x0000;
        break;
      case climate::ClimateMode::CLIMATE_MODE_COOL:
        h_link_mode = HLINK_MODE_COOL;
        break;
      case climate::ClimateMode::CLIMATE_MODE_HEAT:
        h_link_mode = HLINK_MODE_HEAT;
        break;
      case climate::ClimateMode::CLIMATE_MODE_DRY:
        h_link_mode = HLINK_MODE_DRY;
        break;
      case climate::ClimateMode::CLIMATE_MODE_FAN_ONLY:
        h_link_mode = HLINK_MODE_FAN;
        break;
      case climate::ClimateMode::CLIMATE_MODE_HEAT_COOL:
        h_link_mode = HLINK_MODE_AUTO;
        break;
      default:
        power_state = 0x0000;
        break;
    }
    this->enqueue_request_(
        HlinkRequestFrame::with_uint8(HlinkRequestFrame::Type::ST, FeatureType::POWER_STATE, power_state));
    this->enqueue_request_(HlinkRequestFrame::with_uint16(HlinkRequestFrame::Type::ST, FeatureType::MODE, h_link_mode),
                           [this, power_state, mode](const HlinkResponseFrame &response) {
                             this->hlink_entity_status_.power_state = power_state;
                             this->hlink_entity_status_.mode = mode;
                             this->mode = mode;
                             if (!power_state) {
                               this->hlink_entity_status_.target_temperature = NAN;
                               this->target_temperature = NAN;
                             }
                             this->publish_state();
                           });
    if (power_state && this->remember_target_temperatures_ &&
        (!this->hlink_entity_status_.power_state.value_or(false) ||
         this->hlink_entity_status_.mode.value_or(esphome::climate::ClimateMode::CLIMATE_MODE_OFF) != mode) &&
        !call.get_target_temperature().has_value() &&
        call.get_preset() != climate::ClimatePreset::CLIMATE_PRESET_AWAY) {
      this->enqueue_remembered_target_temperature_(mode);
    }
  }
  if (call.get_fan_mode().has_value()) {
    climate::ClimateFanMode fan_mode = *call.get_fan_mode();
    uint8_t h_link_fan_speed = HLINK_FAN_AUTO;
    switch (fan_mode) {
      case climate::ClimateFanMode::CLIMATE_FAN_AUTO:
        h_link_fan_speed = HLINK_FAN_AUTO;
        break;
      case climate::ClimateFanMode::CLIMATE_FAN_HIGH:
        h_link_fan_speed = HLINK_FAN_HIGH;
        break;
      case climate::ClimateFanMode::CLIMATE_FAN_MEDIUM:
        h_link_fan_speed = HLINK_FAN_MEDIUM;
        break;
      case climate::ClimateFanMode::CLIMATE_FAN_LOW:
        h_link_fan_speed = HLINK_FAN_LOW;
        break;
      case climate::ClimateFanMode::CLIMATE_FAN_QUIET:
        h_link_fan_speed = HLINK_FAN_QUIET;
        break;
      default:
        break;
    }
    this->enqueue_request_(
        HlinkRequestFrame::with_uint8(HlinkRequestFrame::Type::ST, FeatureType::FAN_MODE, h_link_fan_speed),
        [this, fan_mode](const HlinkResponseFrame &response) {
          this->hlink_entity_status_.fan_mode = fan_mode;
          this->fan_mode = fan_mode;
          this->publish_state();
        });
  }
  if (call.get_target_temperature().has_value()) {
    float target_temperature = call.get_target_temperature().value();
    uint16_t hlink_target_temperature = static_cast<uint16_t>(target_temperature);
    if (requested_mode == climate::ClimateMode::CLIMATE_MODE_HEAT_COOL) {
      target_temperature = this->clamp_auto_temperature_(target_temperature);
      hlink_target_temperature = this->encode_auto_temperature_(target_temperature);
    }
    this->enqueue_request_(
        HlinkRequestFrame::with_uint16(HlinkRequestFrame::Type::ST, FeatureType::TARGET_TEMP, hlink_target_temperature),
        [this, target_temperature](const HlinkResponseFrame &response) {
          this->hlink_entity_status_.target_temperature = target_temperature;
          this->target_temperature = target_temperature;
          this->publish_state();
        });
  }
  if (call.get_swing_mode().has_value()) {
    climate::ClimateSwingMode swing_mode = *call.get_swing_mode();
    uint8_t h_link_swing_mode = HLINK_SWING_OFF;
    switch (swing_mode) {
      case climate::ClimateSwingMode::CLIMATE_SWING_OFF:
        h_link_swing_mode = HLINK_SWING_OFF;
        break;
      case climate::ClimateSwingMode::CLIMATE_SWING_VERTICAL:
        h_link_swing_mode = HLINK_SWING_VERTICAL;
        break;
      case climate::ClimateSwingMode::CLIMATE_SWING_HORIZONTAL:
        h_link_swing_mode = HLINK_SWING_HORIZONTAL;
        break;
      case climate::ClimateSwingMode::CLIMATE_SWING_BOTH:
        h_link_swing_mode = HLINK_SWING_BOTH;
        break;
    }
    this->enqueue_request_(
        HlinkRequestFrame::with_uint8(HlinkRequestFrame::Type::ST, FeatureType::SWING_MODE, h_link_swing_mode),
        [this, swing_mode](const HlinkResponseFrame &response) {
          this->hlink_entity_status_.swing_mode = swing_mode;
          this->swing_mode = swing_mode;
          this->publish_state();
        });
  }
  if (call.get_preset().has_value()) {
    climate::ClimatePreset preset = *call.get_preset();
    if (preset == climate::ClimatePreset::CLIMATE_PRESET_AWAY) {
      this->enqueue_request_(
          HlinkRequestFrame::with_uint16(HlinkRequestFrame::Type::ST, FeatureType::MODE, HLINK_MODE_HEAT));
      this->enqueue_request_(HlinkRequestFrame::with_uint16(
          HlinkRequestFrame::Type::ST, FeatureType::LEAVE_HOME_STATUS_WRITE, HLINK_ENABLE_LEAVE_HOME));
      this->enqueue_request_(HlinkRequestFrame::with_uint8(HlinkRequestFrame::Type::ST, FeatureType::POWER_STATE, 0x01),
                             [this](const HlinkResponseFrame &response) {
                               this->hlink_entity_status_.power_state = true;
                               this->hlink_entity_status_.hlink_climate_mode = HLINK_MODE_HEAT;
                               this->hlink_entity_status_.mode = esphome::climate::ClimateMode::CLIMATE_MODE_HEAT;
                               this->hlink_entity_status_.target_temperature = 10;
                               this->hlink_entity_status_.leave_home_enabled = true;
                               this->mode = this->hlink_entity_status_.mode.value();
                               this->target_temperature = this->hlink_entity_status_.target_temperature.value();
                               this->preset = esphome::climate::ClimatePreset::CLIMATE_PRESET_AWAY;
                               this->publish_state();
                             });
    }
    if (preset == climate::ClimatePreset::CLIMATE_PRESET_NONE) {
      this->enqueue_request_(HlinkRequestFrame::with_uint16(
          HlinkRequestFrame::Type::ST, FeatureType::LEAVE_HOME_STATUS_WRITE, HLINK_DISABLE_LEAVE_HOME));
      this->enqueue_request_(
          HlinkRequestFrame::with_uint8(HlinkRequestFrame::Type::ST, FeatureType::POWER_STATE, 0x01));
    }
  }
}

void HlinkAc::set_supported_climate_modes(esphome::climate::ClimateModeMask modes) {
  this->traits_.add_supported_mode(climate::CLIMATE_MODE_OFF);
  this->traits_.set_supported_modes(modes);
}

HlinkRequest HlinkAc::make_swing_mode_request_() {
  return {{HlinkRequestFrame::Type::MT, {FeatureType::SWING_MODE}}, [this](const HlinkResponseFrame &response) {
            if (response.p_value_as_uint16() == HLINK_SWING_OFF) {
              this->hlink_entity_status_.swing_mode = esphome::climate::ClimateSwingMode::CLIMATE_SWING_OFF;
            } else if (response.p_value_as_uint16() == HLINK_SWING_VERTICAL) {
              this->hlink_entity_status_.swing_mode = esphome::climate::ClimateSwingMode::CLIMATE_SWING_VERTICAL;
            } else if (response.p_value_as_uint16() == HLINK_SWING_HORIZONTAL) {
              this->hlink_entity_status_.swing_mode = esphome::climate::ClimateSwingMode::CLIMATE_SWING_HORIZONTAL;
            } else if (response.p_value_as_uint16() == HLINK_SWING_BOTH) {
              this->hlink_entity_status_.swing_mode = esphome::climate::ClimateSwingMode::CLIMATE_SWING_BOTH;
            }
          }};
}

void HlinkAc::set_supported_swing_modes(esphome::climate::ClimateSwingModeMask modes) {
  this->traits_.set_supported_swing_modes(modes);
  if (modes.size() == 1 && modes.count(climate::ClimateSwingMode::CLIMATE_SWING_OFF)) {
    return;  // If the only supported swing mode is OFF, we don't need to add polling for swing mode status
  }
  this->status_.polling_features.push_back({this->make_swing_mode_request_(), PollingFeatureCriticality::OPTIONAL});
}

void HlinkAc::set_supported_fan_modes(esphome::climate::ClimateFanModeMask modes) {
  this->traits_.set_supported_fan_modes(modes);
}

HlinkRequest HlinkAc::make_leave_home_request_() {
  return {{HlinkRequestFrame::Type::MT, {FeatureType::LEAVE_HOME_STATUS_READ}},
          [this](const HlinkResponseFrame &response) {
            this->hlink_entity_status_.leave_home_enabled =
                response.p_value.has_value() && response.p_value.value().back() == HLINK_LEAVE_HOME_ENABLED;
          }};
}

void HlinkAc::set_supported_climate_presets(esphome::climate::ClimatePresetMask presets) {
  this->traits_.set_supported_presets(presets);
  if (!presets.empty()) {
    this->traits_.add_supported_preset(climate::ClimatePreset::CLIMATE_PRESET_NONE);
  }
  if (presets.count(climate::ClimatePreset::CLIMATE_PRESET_AWAY)) {
    this->status_.polling_features.push_back({this->make_leave_home_request_(), PollingFeatureCriticality::OPTIONAL});
  }
}

HlinkRequest HlinkAc::make_activity_status_request_() {
  return {{HlinkRequestFrame::Type::MT, {FeatureType::ACTIVITY_STATUS}}, [this](const HlinkResponseFrame &response) {
            if (this->hlink_entity_status_.hlink_climate_mode.has_value() &&
                this->hlink_entity_status_.power_state.has_value()) {
              auto is_powered_on = this->hlink_entity_status_.power_state.value();
              auto is_active = response.p_value_as_uint16() == HLINK_ACTIVE_ON;
              auto hlink_climate_mode = this->hlink_entity_status_.hlink_climate_mode.value();
              if (!is_powered_on) {
                this->hlink_entity_status_.action = esphome::climate::ClimateAction::CLIMATE_ACTION_OFF;
              } else if (is_active &&
                         (hlink_climate_mode == HLINK_MODE_COOL || hlink_climate_mode == HLINK_MODE_COOL_AUTO)) {
                this->hlink_entity_status_.action = esphome::climate::ClimateAction::CLIMATE_ACTION_COOLING;
              } else if (is_active &&
                         (hlink_climate_mode == HLINK_MODE_HEAT || hlink_climate_mode == HLINK_MODE_HEAT_AUTO)) {
                this->hlink_entity_status_.action = esphome::climate::ClimateAction::CLIMATE_ACTION_HEATING;
              } else if (is_active && hlink_climate_mode == HLINK_MODE_DRY) {
                this->hlink_entity_status_.action = esphome::climate::ClimateAction::CLIMATE_ACTION_DRYING;
              } else if (hlink_climate_mode == HLINK_MODE_FAN) {
                // Activity status is always 0x0000 in fan mode
                this->hlink_entity_status_.action = esphome::climate::ClimateAction::CLIMATE_ACTION_FAN;
              } else {
                this->hlink_entity_status_.action = esphome::climate::ClimateAction::CLIMATE_ACTION_IDLE;
              }
            }
          }};
}

void HlinkAc::set_support_hvac_actions(bool support_hvac_actions) {
  if (support_hvac_actions) {
    this->traits_.add_feature_flags(climate::CLIMATE_SUPPORTS_ACTION);
    this->status_.polling_features.push_back(
        {this->make_activity_status_request_(), PollingFeatureCriticality::OPTIONAL});
  }
}

esphome::climate::ClimateTraits HlinkAc::traits() {
  this->traits_.add_feature_flags(climate::CLIMATE_SUPPORTS_CURRENT_TEMPERATURE);
  return this->traits_;
}

#ifdef USE_SWITCH
HlinkRequest HlinkAc::make_remote_control_lock_request_() {
  return {{HlinkRequestFrame::Type::MT, {FeatureType::REMOTE_CONTROL_LOCK}},
          [this](const HlinkResponseFrame &response) {
            auto remote_control_lock = response.p_value_as_uint16();
            if (remote_control_lock.has_value()) {
              this->hlink_entity_status_.remote_control_lock = static_cast<bool>(remote_control_lock.value());
            } else {
              this->hlink_entity_status_.remote_control_lock = {};
            }
          }};
}

void HlinkAc::set_remote_lock_switch(switch_::Switch *sw) {
  this->remote_lock_switch_ = sw;
  if (this->hlink_entity_status_.remote_control_lock.has_value()) {
    this->remote_lock_switch_->publish_state(this->hlink_entity_status_.remote_control_lock.value());
  }
  this->status_.polling_features.push_back(
      {this->make_remote_control_lock_request_(), PollingFeatureCriticality::OPTIONAL});
}

void HlinkAc::set_remote_lock_state(bool state) {
  auto publish_current_state = [this]() {
    this->remote_lock_switch_->publish_state(this->hlink_entity_status_.remote_control_lock.value());
  };
  this->enqueue_request_(
      HlinkRequestFrame::with_uint8(HlinkRequestFrame::Type::ST, FeatureType::REMOTE_CONTROL_LOCK, state),
      [this, state](const HlinkResponseFrame &response) {
        this->hlink_entity_status_.remote_control_lock = state;
        this->remote_lock_switch_->publish_state(state);
      },
      publish_current_state, publish_current_state, publish_current_state);
}

void HlinkAc::set_beeper_switch(switch_::Switch *sw) { this->beeper_switch_ = sw; }

void HlinkAc::handle_beep_state_change(bool state) {
  if (state) {
    this->enqueue_request_(
        HlinkRequestFrame::with_uint8(HlinkRequestFrame::Type::ST, FeatureType::BEEPER, HLINK_BEEP_ACTION));
  }
  this->save_settings_();
}
#endif

#ifdef USE_SENSOR
HlinkRequest HlinkAc::make_current_outdoor_temp_request_() {
  return {{HlinkRequestFrame::Type::MT, {FeatureType::CURRENT_OUTDOOR_TEMP}},
          [this](const HlinkResponseFrame &response) {
            optional<int8_t> raw_sensor_value = response.p_value_as_int8();
            float sensor_value =
                (raw_sensor_value.has_value() && raw_sensor_value != 0x7E) ? raw_sensor_value.value() : NAN;
            this->update_sensor_state_(this->outdoor_temperature_sensor_, sensor_value);
          }};
}

void HlinkAc::set_sensor(SensorType type, sensor::Sensor *s) {
  switch (type) {
    case SensorType::OUTDOOR_TEMPERATURE:
      this->outdoor_temperature_sensor_ = s;
      this->status_.polling_features.push_back(
          {this->make_current_outdoor_temp_request_(), PollingFeatureCriticality::OPTIONAL});
      break;
    case SensorType::INDOOR_TEMPERATURE:
      this->indoor_temperature_sensor_ = s;
      if (this->hlink_entity_status_.current_temperature.has_value()) {
        this->update_sensor_state_(this->indoor_temperature_sensor_,
                                   this->hlink_entity_status_.current_temperature.value());
      }
      break;
    default:
      break;
  }
}

void HlinkAc::update_sensor_state_(sensor::Sensor *sensor, float value) {
  if (sensor != nullptr) {
    float current_state = sensor->get_raw_state();
    if (is_nanable_equal_(current_state, value)) {
      return;
    }
    sensor->publish_state(value);
  }
}
#endif
#ifdef USE_BINARY_SENSOR
HlinkRequest HlinkAc::make_air_filter_warning_request_() {
  return {{HlinkRequestFrame::Type::MT, {FeatureType::AIR_FILTER_WARNING}}, [this](const HlinkResponseFrame &response) {
            optional<int8_t> raw_sensor_value = response.p_value_as_int8();
            if (raw_sensor_value.has_value()) {
              bool sensor_value = raw_sensor_value.value() != 0;
              this->air_filter_warning_sensor_->publish_state(sensor_value);
            }
          }};
}

void HlinkAc::set_binary_sensor(BinarySensorType type, binary_sensor::BinarySensor *bs) {
  switch (type) {
    case BinarySensorType::AIR_FILTER_WARNING:
      this->air_filter_warning_sensor_ = bs;
      this->status_.polling_features.push_back(
          {this->make_air_filter_warning_request_(), PollingFeatureCriticality::OPTIONAL});
      break;
    default:
      break;
  }
}
#endif
#ifdef USE_TEXT_SENSOR
HlinkRequest HlinkAc::make_model_name_request_() {
  return {{HlinkRequestFrame::Type::MT, {FeatureType::MODEL_NAME}}, [this](const HlinkResponseFrame &response) {
            if (response.p_value.has_value()) {
              this->hlink_entity_status_.model_name = std::string(response.p_value->begin(), response.p_value->end());
            }
          }};
}

void HlinkAc::set_text_sensor(TextSensorType type, text_sensor::TextSensor *text_sensor) {
  switch (type) {
    case TextSensorType::MODEL_NAME:
      this->model_name_text_sensor_ = text_sensor;
      this->status_.polling_features.push_back({this->make_model_name_request_(), PollingFeatureCriticality::OPTIONAL});
      break;
    default:
      break;
  }
}

HlinkRequest HlinkAc::make_debug_request_(uint16_t address, text_sensor::TextSensor *sens) {
  return {{HlinkRequestFrame::Type::MT, {address}}, [sens](const HlinkResponseFrame &response) {
            if (response.p_value.has_value()) {
              std::string response_value = response.p_value_as_string().value();
              if (sens->state != response_value) {
                sens->publish_state(response_value);
              }
            }
          }};
}

void HlinkAc::set_debug_text_sensor(uint16_t address, text_sensor::TextSensor *text_sensor) {
  this->status_.polling_features.push_back(
      {this->make_debug_request_(address, text_sensor), PollingFeatureCriticality::OPTIONAL});
}

void HlinkAc::set_debug_discovery_text_sensor(text_sensor::TextSensor *ts) { this->debug_discovery_text_sensor_ = ts; }

void HlinkAc::start_debug_discovery() {
  if (this->debug_discovery_text_sensor_ == nullptr) {
    ESP_LOGW(TAG, "Debug discovery text sensor is not set.");
    return;
  }
  if (this->debug_discovery_running_) {
    ESP_LOGI(TAG, "Debug discovery is already running.");
    return;
  }
  auto create_discovery_request = std::make_shared<std::function<HlinkRequest(uint16_t)>>();
  *create_discovery_request = [this, create_discovery_request](uint16_t address) {
    return HlinkRequest{HlinkRequestFrame{HlinkRequestFrame::Type::MT, {address}},
                        [this, address, create_discovery_request](const HlinkResponseFrame &response) mutable {
                          char address_str[5];
                          sprintf(address_str, "%04X", address);
                          std::string sensor_value =
                              std::string(address_str) + ":" + response.p_value_as_string().value();
                          this->debug_discovery_text_sensor_->publish_state(sensor_value);
                          if (this->debug_discovery_running_) {
                            this->status_.low_priority_hlink_request = (*create_discovery_request)(address + 1);
                          }
                        },
                        [this, address, create_discovery_request]() mutable {
                          if (this->debug_discovery_running_) {
                            this->status_.low_priority_hlink_request = (*create_discovery_request)(address + 1);
                          }
                        },
                        [this, address, create_discovery_request]() mutable {
                          if (this->debug_discovery_running_) {
                            this->status_.low_priority_hlink_request = (*create_discovery_request)(address);
                          }
                        },
                        [this, address, create_discovery_request]() mutable {
                          if (this->debug_discovery_running_) {
                            this->status_.low_priority_hlink_request = (*create_discovery_request)(address);
                          }
                        }};
  };
  this->status_.low_priority_hlink_request = (*create_discovery_request)(0x0000);
  debug_discovery_running_ = true;
}

void HlinkAc::stop_debug_discovery() {
  if (this->debug_discovery_text_sensor_ == nullptr) {
    ESP_LOGW(TAG, "Debug discovery text sensor is not set.");
    return;
  }
  debug_discovery_running_ = false;
  this->debug_discovery_text_sensor_->publish_state("Stopped");
}

#endif
void HlinkAc::enqueue_request_(HlinkRequestFrame request_frame,
                               std::function<void(const HlinkResponseFrame &response)> ok_callback,
                               std::function<void()> ng_callback, std::function<void()> invalid_callback,
                               std::function<void()> timeout_callback) {
  this->pending_action_requests_.enqueue(std::unique_ptr<HlinkRequest>(
      new HlinkRequest{request_frame, ok_callback, ng_callback, invalid_callback, timeout_callback}));
}

void HlinkAc::save_settings_() {
  bool beeper_enabled = false;
#ifdef USE_SWITCH
  if (this->beeper_switch_ != nullptr) {
    beeper_enabled = this->beeper_switch_->state;
  }
#endif
  HlinkAcSettings settings{
      beeper_enabled,
      this->stored_target_temperatures_.heat_target_temperature.value_or(NAN),
      this->stored_target_temperatures_.cool_target_temperature.value_or(NAN),
      this->stored_target_temperatures_.heat_cool_target_temperature.value_or(NAN),
      this->stored_target_temperatures_.dry_target_temperature.value_or(NAN),
  };
  if (!this->rtc_.save(&settings)) {
    ESP_LOGW(TAG, "Failed to save settings");
  }
}

void HlinkAc::capture_target_temperature_from_status_() {
  if (!this->remember_target_temperatures_) {
    return;
  }
  if (!this->hlink_entity_status_.has_minimal_hvac_status()) {
    return;
  }
  if (!this->hlink_entity_status_.power_state.value()) {
    return;
  }
  if (std::isnan(this->hlink_entity_status_.target_temperature.value())) {
    return;
  }
  const climate::ClimateMode mode = this->hlink_entity_status_.mode.value();
  const float reported_target_temperature = this->hlink_entity_status_.target_temperature.value();
  if (mode == climate::ClimateMode::CLIMATE_MODE_HEAT && reported_target_temperature == PROTOCOL_TARGET_TEMP_MIN) {
    // Away (leave home) mode uses target temperature 10 as a marker, don't remember it.
    return;
  }
  optional<float> *target_temperature = this->stored_target_temperature_for_(mode);
  if (target_temperature == nullptr) {
    return;
  }
  if (target_temperature->has_value() &&
      this->is_nanable_equal_(target_temperature->value(), reported_target_temperature)) {
    return;
  }
  *target_temperature = reported_target_temperature;
  this->save_settings_();
}

optional<float> *HlinkAc::stored_target_temperature_for_(climate::ClimateMode mode) {
  switch (mode) {
    case climate::ClimateMode::CLIMATE_MODE_HEAT:
      return &this->stored_target_temperatures_.heat_target_temperature;
    case climate::ClimateMode::CLIMATE_MODE_COOL:
      return &this->stored_target_temperatures_.cool_target_temperature;
    case climate::ClimateMode::CLIMATE_MODE_DRY:
      return &this->stored_target_temperatures_.dry_target_temperature;
    case climate::ClimateMode::CLIMATE_MODE_HEAT_COOL:
      return &this->stored_target_temperatures_.heat_cool_target_temperature;
    default:
      // OFF and FAN_ONLY modes don't have a target temperature.
      return nullptr;
  }
}

void HlinkAc::enqueue_remembered_target_temperature_(climate::ClimateMode mode) {
  const optional<float> *stored_target_temperature = this->stored_target_temperature_for_(mode);
  if (stored_target_temperature == nullptr || !stored_target_temperature->has_value()) {
    return;
  }
  float target_temperature = stored_target_temperature->value();
  uint16_t hlink_target_temperature = static_cast<uint16_t>(target_temperature);
  if (mode == climate::ClimateMode::CLIMATE_MODE_HEAT_COOL) {
    target_temperature = this->clamp_auto_temperature_(target_temperature);
    hlink_target_temperature = this->encode_auto_temperature_(target_temperature);
  }
  this->enqueue_request_(
      HlinkRequestFrame::with_uint16(HlinkRequestFrame::Type::ST, FeatureType::TARGET_TEMP, hlink_target_temperature));
}

optional<float> HlinkAc::restore_target_temperature_(float value, float min_temperature, float max_temperature) const {
  if (std::isnan(value)) {
    return {};
  }
  if (value < min_temperature || value > max_temperature) {
    ESP_LOGW(TAG, "Stored target temperature %.1f is out of range [%.1f; %.1f], ignoring it", value, min_temperature,
             max_temperature);
    return {};
  }
  return value;
}

std::string HlinkAc::format_target_temperature_log_(optional<float> target_temperature, bool show_auto_offset) const {
  if (!target_temperature.has_value() || std::isnan(target_temperature.value())) {
    return "N/A";
  }
  std::string log = std::to_string(static_cast<int16_t>(target_temperature.value()));
  if (show_auto_offset) {
    int8_t offset = static_cast<int8_t>(target_temperature.value() - this->reference_temperature_);
    log += " (auto offset ";
    log += std::to_string(offset);
    log += ")";
  }
  return log;
}

int8_t CircularRequestsQueue::enqueue(std::unique_ptr<HlinkRequest> request) {
  if (this->is_full()) {
    ESP_LOGE(TAG, "Action requests queue is full");
    return -1;
  } else if (this->is_empty()) {
    front_++;
  }
  rear_ = (rear_ + 1) % REQUESTS_QUEUE_SIZE;
  requests_[rear_] = std::move(request);  // Transfer ownership using std::move
  size_++;
  return 1;
}

std::unique_ptr<HlinkRequest> CircularRequestsQueue::dequeue() {
  if (this->is_empty())
    return nullptr;
  std::unique_ptr<HlinkRequest> dequeued_request = std::move(requests_[front_]);
  if (front_ == rear_) {
    front_ = -1;
    rear_ = -1;
  } else {
    front_ = (front_ + 1) % REQUESTS_QUEUE_SIZE;
  }
  size_--;

  return dequeued_request;
}

bool CircularRequestsQueue::is_empty() { return front_ == -1; }

bool CircularRequestsQueue::is_full() { return (rear_ + 1) % REQUESTS_QUEUE_SIZE == front_; }

uint8_t CircularRequestsQueue::size() { return size_; }
}  // namespace hlink_ac
}  // namespace esphome
