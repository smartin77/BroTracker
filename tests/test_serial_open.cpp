#include "test_framework.h"
#include "ui/bringup_serial.h"
#include <string>

namespace {
class AsyncPort final : public SerialTransport {
public:
    using State = OpenState;
    State state = State::Failed;
    unsigned attempts = 0;
    unsigned closes = 0;
    std::string written;
    std::string incoming;

    bool Open(FILE* log, const char* device) override {
        return RequestOpen(log, device) == State::Opened;
    }
    State RequestOpen(FILE*, const char*) override {
        ++attempts;
        incoming.clear();
        return state = State::Opening;
    }
    State OpenProgress() override { return state; }
    void Close() override { ++closes; state = State::Failed; }
    bool Healthy() override { return state == State::Opened; }
    int Read(char* data, unsigned size) override {
        const auto count = incoming.copy(data, size);
        incoming.erase(0, count);
        return static_cast<int>(count);
    }
    int Write(const char* data, unsigned size) override {
        written.append(data, size);
        return size;
    }
    const char* Error() const override { return "test port unavailable"; }
};

struct TestLink {
    AsyncPort* port = new AsyncPort;
    BringUpSerial serial{nullptr, std::unique_ptr<SerialTransport>(port)};
};
}

TEST_CASE(AsyncOpenSendsHelloOnFirstServiceTick)
{
    TestLink link;
    link.serial.Tick(10);
    CHECK(link.port->attempts == 1);
    CHECK(link.port->written.empty());
    link.port->state = AsyncPort::State::Opened;
    link.serial.Tick(15);
    CHECK(link.port->written == "BTTEST1 HELLO\n");
    CHECK(!link.serial.Connected());
    link.port->incoming = "BTTEST1 STATE IDLE\n";
    link.serial.Tick(20);
    CHECK(link.serial.Connected());
}

TEST_CASE(SlowAsyncOpenDoesNotDuplicateDiscovery)
{
    TestLink link;
    link.serial.Tick(10);
    link.serial.Tick(1010);
    link.serial.Tick(3300);
    CHECK(link.port->attempts == 1);
    CHECK(link.port->written.empty());
    link.port->state = AsyncPort::State::Opened;
    link.serial.Tick(3305);
    CHECK(link.port->written == "BTTEST1 HELLO\n");
}

TEST_CASE(AsyncOpenFailureAndAbsenceBackOff)
{
    TestLink link;
    link.serial.Tick(10);
    link.port->state = AsyncPort::State::Failed;
    link.serial.Tick(500);
    link.serial.Tick(1499);
    CHECK(link.port->attempts == 1);
    link.serial.Tick(1500);
    link.port->state = AsyncPort::State::Failed;
    link.serial.Tick(1510);
    link.serial.Tick(2509);
    CHECK(link.port->attempts == 2);
    link.serial.Tick(2510);
    CHECK(link.port->attempts == 3);
    link.port->state = AsyncPort::State::Opened;
    link.serial.Tick(2520);
    CHECK(link.port->written == "BTTEST1 HELLO\n");
}

TEST_CASE(ExitCancelsOutstandingOpen)
{
    TestLink link;
    link.serial.Tick(10);
    link.serial.BeginExit(12);
    CHECK(link.port->closes == 1);
    link.port->state = AsyncPort::State::Opened;
    link.serial.Tick(15);
    link.serial.Tick(2000);
    CHECK(link.port->attempts == 1);
    CHECK(link.port->written.empty());
    CHECK(!link.serial.Connected());
}

TEST_CASE(AsyncReconnectRequiresFreshHandshake)
{
    TestLink link;
    link.serial.Tick(10);
    link.port->state = AsyncPort::State::Opened;
    link.port->incoming = "BTTEST1 STATE IDLE\n";
    link.serial.Tick(15);
    CHECK(link.serial.Connected());
    link.port->state = AsyncPort::State::Failed;
    link.serial.Tick(20);
    CHECK(!link.serial.Connected());
    CHECK(link.port->closes == 1);
    link.port->incoming = "BTTEST1 STATE IDLE\n";
    link.serial.Tick(1015);
    CHECK(link.port->attempts == 2);
    link.port->state = AsyncPort::State::Opened;
    link.serial.Tick(1020);
    CHECK(link.port->written == "BTTEST1 HELLO\nBTTEST1 HELLO\n");
    CHECK(!link.serial.Connected());
    link.port->incoming = "BTTEST1 STATE IDLE\n";
    link.serial.Tick(1025);
    CHECK(link.serial.Connected());
}
