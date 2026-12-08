Just enough of ESPHome's core headers to compile wled_fx.cpp on the host
without ESPHome. api_test.cpp builds it without USE_DISPLAY, the controller
only, and needs nothing more than the logging macros. lifecycle_test.cpp
defines USE_DISPLAY and builds the display front end too, against the
Component, Application, millis() and micros() declared here and the Display
in ../components/display/display.h; the test defines App, millis() and
micros() and drives the main loop itself. Each stub carries only what those
two tests call, and the parts a test reads back are marked "stub only".
