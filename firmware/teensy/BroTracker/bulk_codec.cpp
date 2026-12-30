#ifdef BROTRACKER_BTT_STOPPED_LOAD
#include <Arduino.h>
#define BROTRACKER_BULK_FLASH FLASHMEM
#include "../../../src/bulk/bulk.cpp"
#include "../../../src/bulk/binary_usb.cpp"
#include "../../../src/bulk/binary_btt.cpp"
#include "../../../src/bringup/binary_pattern.cpp"
#include "../../../src/bringup/binary_transport.cpp"
#include "../../../src/bringup/binary_session.cpp"
#include "../../../src/bringup/binary_storage.cpp"
#include "../../../src/bringup/binary_instrument.cpp"
#endif
