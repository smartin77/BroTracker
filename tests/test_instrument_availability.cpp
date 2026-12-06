#include "test_framework.h"
#include "bringup/instrument_commit.h"
#include <cstring>
using namespace BroTracker;
TEST_CASE(RetainedBttPreparedSampleMetadataIncludesSlotsBeyondDevelopmentTable) {
    InstrumentDefinitions definitions;
    const char* path="Samples/Wav-LQ/Acid/303-02_a.wav";
    CHECK(definitions.Append(5,1,path)); // Instrument06, beyond the five boot fixtures.
    std::int16_t pcm[4]={1,2,3,4};VariableRateSampleBindings bindings;
    bindings.count=1;bindings.bindings[0].instrument=5;
    bindings.bindings[0].type=InstrumentType::Sample;bindings.bindings[0].sample={pcm,4,44100};
    InstrumentAvailability availability[99]{};
    char reply[kPathProtocolCapacity];
    CHECK(!FormatInstrumentFacts(InstrumentDefinitionFacts(5,definitions.At(5),availability[5]),reply,sizeof(reply),3));
    RefreshInstrumentAvailability(definitions,bindings,availability);
    CHECK_EQ(availability[5],InstrumentAvailability::Ready);
    CHECK_EQ(availability[0],InstrumentAvailability::NotPrepared); // No invented preparation.
    CHECK_EQ(availability[6],InstrumentAvailability::Undefined);
    CHECK(FormatInstrumentFacts(InstrumentDefinitionFacts(5,definitions.At(5),availability[5]),reply,sizeof(reply),3));
    InstrumentFacts parsed;CHECK(ParseInstrumentFacts(reply,std::strlen(reply)-1,parsed));
    CHECK_EQ(parsed.id,5u);CHECK_EQ(parsed.type,1u);CHECK_EQ(parsed.availability,InstrumentAvailability::Ready);
    CHECK_EQ(std::string(parsed.resource),std::string(path));
    // Replacing a retained tune cannot keep stale preparation from a prior slot.
    bindings.count=0;RefreshInstrumentAvailability(definitions,bindings,availability);
    CHECK_EQ(availability[5],InstrumentAvailability::NotPrepared);
    CHECK(FormatInstrumentFacts(InstrumentDefinitionFacts(5,definitions.At(5),availability[5]),reply,sizeof(reply),3));
    RefreshInstrumentAvailability(definitions,bindings,nullptr);
}
