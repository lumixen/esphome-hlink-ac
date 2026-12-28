from esphome import automation
import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.components import climate, uart
from esphome.components.climate import (
    CONF_CURRENT_TEMPERATURE,
    ClimateMode,
    ClimatePreset,
    ClimateSwingMode,
    ClimateFanMode,
)
from esphome.const import (
    CONF_ADDRESS,
    CONF_DATA,
    CONF_SUPPORTED_MODES,
    CONF_SUPPORTED_SWING_MODES,
    CONF_SUPPORTED_FAN_MODES,
    CONF_SUPPORTED_PRESETS,
    CONF_ID,
    CONF_VISUAL,
    CONF_MIN_TEMPERATURE,
    CONF_MAX_TEMPERATURE,
    CONF_TEMPERATURE_STEP,
    CONF_TARGET_TEMPERATURE,
    CONF_TRIGGER_ID,
)

CODEOWNERS = ["@lumixen"]
DEPENDENCIES = ["climate", "uart"]

hlink_ac_ns = cg.esphome_ns.namespace("hlink_ac")
HlinkAc = hlink_ac_ns.class_("HlinkAc", cg.Component, uart.UARTDevice, climate.Climate)
SendHlinkCmdResult = hlink_ac_ns.struct("SendHlinkCmdResult")
SendHlinkCmdResultConstRef = SendHlinkCmdResult.operator("ref").operator("const")

CONF_HLINK_AC_ID = "hlink_ac_id"
CONF_STATUS_UPDATE_INTERVAL = "status_update_interval"
CONF_REFERENCE_TEMPERATURE = "reference_temperature"
CONF_REMEMBER_TARGET_TEMPERATURES = "remember_target_temperatures"
CONF_POLLING_FEATURE_CRITICALITY = "polling_feature_criticality"
CONF_ON_SEND_HLINK_CMD_RESULT = "on_send_hlink_cmd_result"

PROTOCOL_MIN_TEMPERATURE = 16.0
PROTOCOL_MAX_TEMPERATURE = 32.0
PROTOCOL_TARGET_TEMPERATURE_STEP = 1.0
PROTOCOL_CURRENT_TEMPERATURE_STEP = 1.0

SUPPORT_HVAC_ACTIONS = "hvac_actions"

SUPPORTED_CLIMATE_MODES_OPTIONS = {
    "OFF": ClimateMode.CLIMATE_MODE_OFF,
    "COOL": ClimateMode.CLIMATE_MODE_COOL,
    "HEAT": ClimateMode.CLIMATE_MODE_HEAT,
    "DRY": ClimateMode.CLIMATE_MODE_DRY,
    "FAN_ONLY": ClimateMode.CLIMATE_MODE_FAN_ONLY,
    "HEAT_COOL": ClimateMode.CLIMATE_MODE_HEAT_COOL,
}

SUPPORTED_SWING_MODES_OPTIONS = {
    "OFF": ClimateSwingMode.CLIMATE_SWING_OFF,
    "VERTICAL": ClimateSwingMode.CLIMATE_SWING_VERTICAL,
    "HORIZONTAL": ClimateSwingMode.CLIMATE_SWING_HORIZONTAL,
    "BOTH": ClimateSwingMode.CLIMATE_SWING_BOTH,
}

DEFAULT_SWING_MODE_OPTIONS = [
    "OFF",
    "VERTICAL",
]

SUPPORTED_FAN_MODES_OPTIONS = {
    "AUTO": ClimateFanMode.CLIMATE_FAN_AUTO,
    "LOW": ClimateFanMode.CLIMATE_FAN_LOW,
    "MEDIUM": ClimateFanMode.CLIMATE_FAN_MEDIUM,
    "HIGH": ClimateFanMode.CLIMATE_FAN_HIGH,
    "QUIET": ClimateFanMode.CLIMATE_FAN_QUIET,
}

SUPPORTED_CLIMATE_PRESETS_OPTIONS = {
    "AWAY": ClimatePreset.CLIMATE_PRESET_AWAY,
}

FeatureTypeEnum = hlink_ac_ns.enum("FeatureType")
PollingFeatureCriticalityEnum = hlink_ac_ns.enum("PollingFeatureCriticality", True)
POLLING_FEATURE_TYPES = {
    "power_state": FeatureTypeEnum.POWER_STATE,
    "mode": FeatureTypeEnum.MODE,
    "fan_mode": FeatureTypeEnum.FAN_MODE,
    "target_temperature": FeatureTypeEnum.TARGET_TEMP,
    "current_temperature": FeatureTypeEnum.CURRENT_INDOOR_TEMP,
    "swing_mode": FeatureTypeEnum.SWING_MODE,
    "leave_home_status": FeatureTypeEnum.LEAVE_HOME_STATUS_READ,
    "activity_status": FeatureTypeEnum.ACTIVITY_STATUS,
    "remote_control_lock": FeatureTypeEnum.REMOTE_CONTROL_LOCK,
    "outdoor_temperature": FeatureTypeEnum.CURRENT_OUTDOOR_TEMP,
    "air_filter_warning": FeatureTypeEnum.AIR_FILTER_WARNING,
    "model_name": FeatureTypeEnum.MODEL_NAME,
}
POLLING_FEATURE_CRITICALITY_OPTIONS = {
    "REQUIRED": PollingFeatureCriticalityEnum.REQUIRED,
    "OPTIONAL": PollingFeatureCriticalityEnum.OPTIONAL,
}
POLLING_FEATURE_CRITICALITY_SCHEMA = cv.Schema(
    {
        cv.Optional(feature): cv.enum(POLLING_FEATURE_CRITICALITY_OPTIONS, upper=True)
        for feature in POLLING_FEATURE_TYPES
    }
)

# Actions

HlinkAcSendHlinkCmdAction = hlink_ac_ns.class_("HlinkAcSendHlinkCmd", automation.Action)
ResetAirFilterCleanWarningAction = hlink_ac_ns.class_(
    "ResetAirFilterCleanWarning", automation.Action
)

HLINK_BASE_ACTION_SCHEMA = automation.maybe_simple_id(
    {
        cv.GenerateID(): cv.use_id(HlinkAc),
    }
)

# Triggers

SendHlinkCmdResultTrigger = hlink_ac_ns.class_(
    "SendHlinkCmdResultTrigger",
    automation.Trigger.template(SendHlinkCmdResultConstRef),
)


@automation.register_action(
    "climate.hlink_ac.send_hlink_cmd",
    HlinkAcSendHlinkCmdAction,
    cv.Schema(
        {
            cv.GenerateID(): cv.use_id(HlinkAc),
            cv.Required(CONF_ADDRESS): cv.templatable(cv.string),
            cv.Required(CONF_DATA): cv.templatable(cv.string),
        }
    ),
    synchronous=True,
)
async def send_hlink_cmd_to_code(config, action_id, template_arg, args):
    var = cg.new_Pvariable(action_id, template_arg)
    await cg.register_parented(var, config[CONF_ID])

    address_template = await cg.templatable(config[CONF_ADDRESS], args, cg.std_string)
    data_template = await cg.templatable(config[CONF_DATA], args, cg.std_string)

    cg.add(var.set_address(address_template))
    cg.add(var.set_data(data_template))

    return var


@automation.register_action(
    "climate.hlink_ac.reset_air_filter_clean_warning",
    ResetAirFilterCleanWarningAction,
    HLINK_BASE_ACTION_SCHEMA,
    synchronous=True,
)
async def reset_air_filter_clean_warning_to_code(config, action_id, template_arg, args):
    var = cg.new_Pvariable(action_id, template_arg)
    await cg.register_parented(var, config[CONF_ID])
    return var


def validate_visual(config):
    if CONF_VISUAL in config:
        visual_config = config[CONF_VISUAL]
        if CONF_MIN_TEMPERATURE in visual_config:
            min_temp = visual_config[CONF_MIN_TEMPERATURE]
            if min_temp < PROTOCOL_MIN_TEMPERATURE:
                raise cv.Invalid(
                    f"Configured visual minimum temperature {min_temp} is lower than supported by H-Link protocol is {PROTOCOL_MIN_TEMPERATURE}"
                )
        else:
            config[CONF_VISUAL][CONF_MIN_TEMPERATURE] = PROTOCOL_MIN_TEMPERATURE
        if CONF_MAX_TEMPERATURE in visual_config:
            max_temp = visual_config[CONF_MAX_TEMPERATURE]
            if max_temp > PROTOCOL_MAX_TEMPERATURE:
                raise cv.Invalid(
                    f"Configured visual maximum temperature {max_temp} is higher than supported by H-Link protocol is {PROTOCOL_MAX_TEMPERATURE}"
                )
        else:
            config[CONF_VISUAL][CONF_MAX_TEMPERATURE] = PROTOCOL_MAX_TEMPERATURE
        if CONF_TEMPERATURE_STEP in visual_config:
            temp_step = config[CONF_VISUAL][CONF_TEMPERATURE_STEP][
                CONF_TARGET_TEMPERATURE
            ]
            if temp_step % 1 != 0:
                raise cv.Invalid(
                    f"Configured visual temperature step {temp_step} is wrong, it should be a multiple of 1"
                )
        else:
            config[CONF_VISUAL][CONF_TEMPERATURE_STEP] = {
                CONF_TARGET_TEMPERATURE: PROTOCOL_TARGET_TEMPERATURE_STEP,
                CONF_CURRENT_TEMPERATURE: PROTOCOL_CURRENT_TEMPERATURE_STEP,
            }
    else:
        config[CONF_VISUAL] = {
            CONF_MIN_TEMPERATURE: PROTOCOL_MIN_TEMPERATURE,
            CONF_MAX_TEMPERATURE: PROTOCOL_MAX_TEMPERATURE,
            CONF_TEMPERATURE_STEP: {
                CONF_TARGET_TEMPERATURE: PROTOCOL_TARGET_TEMPERATURE_STEP,
                CONF_CURRENT_TEMPERATURE: PROTOCOL_CURRENT_TEMPERATURE_STEP,
            },
        }
    return config


CONFIG_SCHEMA = cv.All(
    climate.climate_schema(HlinkAc)
    .extend(
        {
            cv.GenerateID(): cv.declare_id(HlinkAc),
            cv.Optional(
                CONF_SUPPORTED_MODES,
                default=list(SUPPORTED_CLIMATE_MODES_OPTIONS.keys()),
            ): cv.ensure_list(cv.enum(SUPPORTED_CLIMATE_MODES_OPTIONS, upper=True)),
            cv.Optional(
                CONF_SUPPORTED_SWING_MODES,
                default=DEFAULT_SWING_MODE_OPTIONS,
            ): cv.ensure_list(cv.enum(SUPPORTED_SWING_MODES_OPTIONS, upper=True)),
            cv.Optional(
                CONF_SUPPORTED_FAN_MODES,
                default=list(SUPPORTED_FAN_MODES_OPTIONS.keys()),
            ): cv.ensure_list(cv.enum(SUPPORTED_FAN_MODES_OPTIONS, upper=True)),
            cv.Optional(
                CONF_SUPPORTED_PRESETS,
                default=[],
            ): cv.ensure_list(cv.enum(SUPPORTED_CLIMATE_PRESETS_OPTIONS, upper=True)),
            cv.Optional(
                SUPPORT_HVAC_ACTIONS,
                default=False,
            ): cv.boolean,
            cv.Optional(
                CONF_REFERENCE_TEMPERATURE,
                default=25,
            ): cv.All(cv.int_, cv.Range(min=PROTOCOL_MIN_TEMPERATURE, max=PROTOCOL_MAX_TEMPERATURE)),
            cv.Optional(
                CONF_REMEMBER_TARGET_TEMPERATURES,
                default=False,
            ): cv.boolean,
            cv.Optional(
                CONF_POLLING_FEATURE_CRITICALITY,
                default={},
            ): POLLING_FEATURE_CRITICALITY_SCHEMA,
            cv.Optional(
                CONF_STATUS_UPDATE_INTERVAL,
                default="5000",
            ): cv.All(cv.uint32_t, cv.Range(min=100, max=60000)),
            cv.Optional(CONF_ON_SEND_HLINK_CMD_RESULT): automation.validate_automation(
                {
                    cv.GenerateID(CONF_TRIGGER_ID): cv.declare_id(
                        SendHlinkCmdResultTrigger
                    ),
                }
            ),
        }
    )
    .extend(uart.UART_DEVICE_SCHEMA)
    .extend(cv.COMPONENT_SCHEMA),
    validate_visual,
)


FINAL_VALIDATE_SCHEMA = uart.final_validate_device_schema(
    "hlink_ac",
    baud_rate=9600,
    require_tx=True,
    require_rx=True,
    data_bits=8,
    parity="ODD",
    stop_bits=1,
)


async def to_code(config):
    var = cg.new_Pvariable(config[CONF_ID])
    await cg.register_component(var, config)
    await uart.register_uart_device(var, config)
    await climate.register_climate(var, config)

    cg.add(var.set_status_update_interval(config[CONF_STATUS_UPDATE_INTERVAL]))
    cg.add(var.set_reference_temperature(config[CONF_REFERENCE_TEMPERATURE]))
    cg.add(var.set_remember_target_temperatures(config[CONF_REMEMBER_TARGET_TEMPERATURES]))
    for feature, criticality in config[CONF_POLLING_FEATURE_CRITICALITY].items():
        cg.add(var.set_polling_feature_criticality(POLLING_FEATURE_TYPES[feature], criticality))

    if CONF_SUPPORTED_MODES in config:
        cg.add(var.set_supported_climate_modes(config[CONF_SUPPORTED_MODES]))
    if CONF_SUPPORTED_SWING_MODES in config:
        cg.add(var.set_supported_swing_modes(config[CONF_SUPPORTED_SWING_MODES]))
    if CONF_SUPPORTED_FAN_MODES in config:
        cg.add(var.set_supported_fan_modes(config[CONF_SUPPORTED_FAN_MODES]))
    if CONF_SUPPORTED_PRESETS in config:
        cg.add(var.set_supported_climate_presets(config[CONF_SUPPORTED_PRESETS]))
    if SUPPORT_HVAC_ACTIONS in config:
        cg.add(var.set_support_hvac_actions(config[SUPPORT_HVAC_ACTIONS]))

    for conf in config.get(CONF_ON_SEND_HLINK_CMD_RESULT, []):
        trigger = cg.new_Pvariable(conf[CONF_TRIGGER_ID], var)
        await automation.build_automation(
            trigger, [(SendHlinkCmdResultConstRef, "result")], conf
        )
