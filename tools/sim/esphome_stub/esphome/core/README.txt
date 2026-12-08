Just enough of ESPHome's core headers to compile wled_fx.cpp on the host
without ESPHome. api_test.cpp builds it without USE_DISPLAY, the controller
only, and needs nothing more than the logging macros. lifecycle_test.cpp
defines USE_DISPLAY and builds the display front end too, against the
Component, Application, millis() and micros() declared here and the Display
in ../components/display/display.h; the test defines App, millis() and
micros() and drives the main loop itself. lvgl_test.cpp also defines
USE_LVGL and USE_LVGL_CANVAS and builds wled_fx_lvgl.cpp against
../../lvgl.h, the LVGL 9 calls the layer makes over a tree of objects the
test can read back, and
../components/lvgl/lvgl_esphome.h, a page with its screen object. Each stub
carries only what those tests call, and the parts a test reads back are
marked "stub only".
