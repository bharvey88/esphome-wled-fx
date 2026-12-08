#pragma once
// See README.txt. The arguments are still evaluated, so a log line that names
// a variable keeps it used, as it is on a device.

namespace esphome {
namespace wfx_stub {
template<typename... Args> inline void log(const char *, const char *, Args &&...) {}
}  // namespace wfx_stub
}  // namespace esphome

#define ESP_LOGE(tag, ...) ::esphome::wfx_stub::log(tag, __VA_ARGS__)
#define ESP_LOGW(tag, ...) ::esphome::wfx_stub::log(tag, __VA_ARGS__)
#define ESP_LOGI(tag, ...) ::esphome::wfx_stub::log(tag, __VA_ARGS__)
#define ESP_LOGD(tag, ...) ::esphome::wfx_stub::log(tag, __VA_ARGS__)
#define ESP_LOGV(tag, ...) ::esphome::wfx_stub::log(tag, __VA_ARGS__)
#define ESP_LOGCONFIG(tag, ...) ::esphome::wfx_stub::log(tag, __VA_ARGS__)
