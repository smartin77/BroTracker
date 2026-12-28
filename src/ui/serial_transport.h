#pragma once
#include <cstdio>
#include <memory>
// Host-only nonblocking byte transport. Zero means no progress; -1 is fatal.
// Discovery must never send data to devices that do not match our identity.
class SerialTransport {
public:
    enum class OpenState { Failed, Opening, Opened };
    virtual ~SerialTransport() = default;
    virtual bool Open(FILE* log, const char* test_device) = 0;
    virtual OpenState RequestOpen(FILE* log, const char* test_device) {
        return Open(log, test_device) ? OpenState::Opened : OpenState::Failed;
    }
    // Observe an outstanding asynchronous request without starting discovery.
    virtual OpenState OpenProgress() { return OpenState::Failed; }
    // Optional platform-specific discovery result; default preserves other hosts.
    virtual bool AccessDenied() const { return false; }
    virtual void Close() = 0;
    virtual bool Healthy() = 0;
    virtual int Read(char* data, unsigned size) = 0;
    // An asynchronous Write may copy/own the payload even when it returns zero.
    // Retry the same outstanding bytes until completion; never replace them with
    // another command. Positive completion belongs to that request, <=size.
    virtual int Write(const char* data, unsigned size) = 0;
    // Opt-in diagnostic batching/log suppression. Call only with no pending write.
    // Default transports already accept bounded binary byte spans.
    virtual void BinaryMode(bool) {}
    virtual const char* Error() const = 0;
};
std::unique_ptr<SerialTransport> MakeSerialTransport();
