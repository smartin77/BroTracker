#ifdef BROTRACKER_BTT_STOPPED_LOAD
#include <Arduino.h>
#define BROTRACKER_BULK_FLASH FLASHMEM
#define BROTRACKER_BULK_LEGACY_ONLY
#include "../../../src/bulk/bulk.cpp"
#endif
