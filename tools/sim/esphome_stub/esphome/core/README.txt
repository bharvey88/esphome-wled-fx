Just enough of ESPHome's core headers to compile wled_fx.cpp's controller,
WledFxController, on the host without ESPHome, for api_test.cpp. Without
USE_DISPLAY, which nothing here defines, wled_fx.cpp needs nothing more than
the logging macros. The display front end is not built here; the snapshot
harness and the esphome compile jobs in CI cover it.
