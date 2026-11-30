// Isolated generated-data CDC diagnostic. No SD/audio graph/editor/storage.
#include <Arduino.h>
#include <usb_dev.h>
#include "identity.h"
#include "tools/bulk_usb/legacy.h"
using namespace BroTracker::Bulk;
using namespace BroTracker::BulkDiagnostic;
extern "C" int brotracker_diag_serial_try_write(const void*,uint32_t);
extern volatile uint8_t usb_high_speed;
extern "C" uint8_t usb_audio_receive_setting,usb_audio_transmit_setting;
extern "C" volatile uint32_t brotracker_midi_generation;
DMAMEM Buffers buffers;
TextStorage text;
Pump pump(Role::Device,buffers,text);
Generated endpoint;
Identity identity;
struct Time final:Clock {uint32_t Micros()override{return micros();}} clock_source;
struct Cdc {
    int Read(uint8_t* p,unsigned n) {
        if(!usb_configuration||!Serial.dtr())return -1;
        unsigned count=0;while(count<n&&Serial.available()){int c=Serial.read();if(c<0)break;p[count++]=uint8_t(c);}return int(count);
    }
    int Write(const uint8_t* p,unsigned n) {
        if(!Serial.dtr())return -1;
        // USB timer/CDC flush is the only concurrent ring mutator. Other IRQs,
        // including future audio/MIDI, remain enabled. Preserve prior USB mask.
        bool enabled=NVIC_IS_ENABLED(IRQ_USB1);NVIC_DISABLE_IRQ(IRQ_USB1);
        int r=brotracker_diag_serial_try_write(p,n);
        if(enabled)NVIC_ENABLE_IRQ(IRQ_USB1);
        return r;
    }
} cdc;
ByteAdapter<Cdc> transport(cdc,endpoint.metrics);
// Explicit additional legacy/report workspace; never another frame bank.
Legacy legacy;
bool connected=false;
uint32_t last_tick=0,generation=0;
// CDC is initialized by the core; optional Serial.begin waits up to 2 seconds.
void setup() {identity.Initialize();}
void Service() {
    if(!identity.Service())return; // Bounded startup poll; USB IRQs continue.
    if(generation!=brotracker_midi_generation){
        generation=brotracker_midi_generation;
        pump.Reset(true,endpoint);legacy.Clear();connected=false;
    }
    const bool live=usb_configuration&&Serial.dtr();
    if(!live) {
        if(connected){pump.Reset(true,endpoint);legacy.Clear();}
        connected=false;return;
    }
    connected=true;
    if(pump.LinkMode()==Mode::Legacy) {
        auto facts=identity.Facts();
        legacy.Service(transport,pump,endpoint,facts.board,facts.boot,usb_high_speed,millis());
        return;
    }
    auto start=micros();auto& m=endpoint.metrics;
    if(last_tick)m.max_gap_us=std::max(m.max_gap_us,uint32_t(start-last_tick));
    last_tick=start;
    pump.Tick(transport,endpoint,clock_source,millis(),{1024,100});
    ++m.ticks;
    m.peak_slots=std::max(m.peak_slots,uint32_t(pump.Occupied()));
    if(endpoint.stats_pending) {
        // Same TX owner: this is TEXT-framed, never Serial.print in binary mode.
        static const char format[] PROGMEM="BTDIAG1 STATS %lu %lu %lu %lu %lu %lu %lu %lu %lu %lu %lu %lu %lu %u %u\n";
        int n=snprintf(legacy.reply,sizeof(legacy.reply),format,(unsigned long)m.ticks,(unsigned long)m.max_us,(unsigned long)m.max_gap_us,(unsigned long)m.peak_slots,(unsigned long)m.reads,(unsigned long)m.writes,(unsigned long)m.zero_reads,(unsigned long)m.zero_writes,(unsigned long)m.partial_writes,(unsigned long)m.stops,(unsigned long)m.cancels,(unsigned long)m.verified,(unsigned long)m.commits,unsigned(usb_audio_receive_setting),unsigned(usb_audio_transmit_setting));
        if(n>0&&unsigned(n)<sizeof(legacy.reply)&&pump.TextFragment({reinterpret_cast<const uint8_t*>(legacy.reply),uint16_t(n)}))endpoint.stats_pending=false;
    }
}

void loop() {
    const uint32_t start=micros();
    Service();
    auto& m=endpoint.metrics;
    m.max_us=std::max(m.max_us,uint32_t(micros()-start));
}
