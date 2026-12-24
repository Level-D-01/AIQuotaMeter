#include <Arduino.h>

// Arduino-ESP32 normally calls weak verifyOta() from initArduino() before setup(),
// which would immediately mark a newly OTA-booted app valid. Defer that decision so
// the firmware can run its own hardware/UI/store/network self-test first.
#ifdef CONFIG_APP_ROLLBACK_ENABLE
extern "C" bool verifyRollbackLater() { return true; }
#endif
