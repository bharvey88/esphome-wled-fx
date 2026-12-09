import esphome.codegen as cg
from esphome.components import sensor
import esphome.config_validation as cv
from esphome.const import (
    CONF_ID,
    CONF_TYPE,
    ENTITY_CATEGORY_DIAGNOSTIC,
    STATE_CLASS_MEASUREMENT,
    STATE_CLASS_TOTAL_INCREASING,
    UNIT_PERCENT,
)

# ESPHome has no microsecond constant, and Home Assistant's "duration" device
# class does not accept one either, so the unit is given and the device class
# left off.
UNIT_MICROSECOND = "µs"

from .. import CONF_WLED_FX_ID, WledFxController, WledFxDisplay, wled_fx_ns

DEPENDENCIES = ["wled_fx"]

WledFxSensor = wled_fx_ns.class_(
    "WledFxSensor", sensor.Sensor, cg.PollingComponent
)
WledFxSensorType = wled_fx_ns.enum("WledFxSensorType", is_class=True)
WledFxPowerSensor = wled_fx_ns.class_(
    "WledFxPowerSensor", sensor.Sensor, cg.PollingComponent
)

TYPES = {
    "render_time": WledFxSensorType.WLED_FX_SENSOR_TYPE_RENDER_TIME,
    "output_time": WledFxSensorType.WLED_FX_SENSOR_TYPE_OUTPUT_TIME,
    "skipped_frames": WledFxSensorType.WLED_FX_SENSOR_TYPE_SKIPPED_FRAMES,
}
TYPE_POWER = "power"

_PARENT = {cv.GenerateID(CONF_WLED_FX_ID): cv.use_id(WledFxController)}

_TIME_SCHEMA = (
    sensor.sensor_schema(
        WledFxSensor,
        unit_of_measurement=UNIT_MICROSECOND,
        accuracy_decimals=0,
        state_class=STATE_CLASS_MEASUREMENT,
        entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
    )
    .extend(_PARENT)
    .extend(cv.polling_component_schema("5s"))
)

# A count since boot, so Home Assistant can graph the rate of it.
_COUNT_SCHEMA = (
    sensor.sensor_schema(
        WledFxSensor,
        unit_of_measurement="frames",
        accuracy_decimals=0,
        state_class=STATE_CLASS_TOTAL_INCREASING,
        entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
    )
    .extend(_PARENT)
    .extend(cv.polling_component_schema("5s"))
)

# The frame's drive as a share of full white, averaged over the polling
# interval; see WledFxDisplay::power(). Only a display front end or an LVGL
# layer converts a frame itself, so the ID has to be one of those: a light
# effect's frame goes through the light's own output.
_POWER_SCHEMA = (
    sensor.sensor_schema(
        WledFxPowerSensor,
        unit_of_measurement=UNIT_PERCENT,
        accuracy_decimals=1,
        state_class=STATE_CLASS_MEASUREMENT,
        entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
    )
    .extend({cv.GenerateID(CONF_WLED_FX_ID): cv.use_id(WledFxDisplay)})
    .extend(cv.polling_component_schema("5s"))
)

CONFIG_SCHEMA = cv.typed_schema(
    {
        **{name: _TIME_SCHEMA for name in TYPES if name != "skipped_frames"},
        "skipped_frames": _COUNT_SCHEMA,
        TYPE_POWER: _POWER_SCHEMA,
    },
    lower=True,
)


async def to_code(config):
    if config[CONF_TYPE] == TYPE_POWER:
        var = cg.new_Pvariable(config[CONF_ID])
    else:
        var = cg.new_Pvariable(config[CONF_ID], TYPES[config[CONF_TYPE]])
    await sensor.register_sensor(var, config)
    await cg.register_component(var, config)
    await cg.register_parented(var, config[CONF_WLED_FX_ID])
