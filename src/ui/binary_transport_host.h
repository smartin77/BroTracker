#pragma once

#include "bringup/binary_transport.h"

namespace BroTracker::BinaryTransport {

// BTX fixture state. The caller supplies its transport deadline and the
// activation reconciled by the existing Pattern lifecycle receiver.
class HostTransport {
public:
    bool Begin(BinaryUsb::Host& host, Packet& packet, const Command& command) {
        if (request_ || stop_ || command.operation > Operation::Gains ||
            (uncertain_ && command.operation != Operation::Query)) return false;
        const auto id = host.IssuePattern();
        if (!id) return false;
        if (!WriteCommand(host, packet, id, command)) {
            host.FinishPattern(id);
            return false;
        }
        request_ = id;
        operation_ = command.operation;
        epoch_ = host.ReadyEpoch();
        return true;
    }

    bool Stop(BinaryUsb::Host& host, BinaryUsb::Control& frame) {
        if (stop_ || !host.Stop(frame)) return false;
        TrackStop(frame.epoch, frame.request);
        return true;
    }

    void TrackStop(BinaryUsb::ConnectionSessionId epoch, RequestId id) {
        stop_ = id;
        epoch_ = epoch;
    }

    // Called after the link consumed a terminal result. The application
    // transport fence is independent of the protocol request slot.
    bool StopCompleted(BinaryUsb::ConnectionSessionId epoch, RequestId id, Result code) {
        if (!stop_ || stop_ != id || !epoch_ || epoch_ != epoch ||
            code <= Result::Accepted || code > Result::OutcomeUnknown) return false;
        stop_ = 0;
        if (code == Result::Completed) {
            stopped_through_ = id;
            state_.position.transport = PatternTransportState::Stopped;
            state_.position.consumed = {};
        } else {
            uncertain_ = true;
        }
        return true;
    }

    bool Receive(BinaryUsb::Host& host, const Frame& frame) {
        if (!epoch_ || epoch_ != host.ReadyEpoch()) return false;
        if (stop_ && frame.message == BinaryUsb::Message::Result && frame.request == stop_) {
            BinaryUsb::Control unused;
            if (!host.Receive(frame, unused)) return false;
            const auto code = Result(frame.body.data[0]);
            return code == Result::Accepted || StopCompleted(frame.epoch, frame.request, code);
        }

        Reply next;
        const auto id = request_;
        if (!id || !ReadReply(host, frame, id, operation_, next)) return false;
        request_ = 0;
        if (id > stopped_through_) {
            state_ = next;
            uncertain_ = false;
        }
        return true;
    }

    bool PositionFrame(const BinaryUsb::Host& host, const Frame& frame, uint32_t activation,
                       uint64_t origin, unsigned entry) {
        return !request_ && !stop_ && !uncertain_ &&
            ReadPosition(host, frame, activation, origin, entry, state_.position);
    }

    void LoseResult(BinaryUsb::Host& host) {
        if (epoch_ == host.ReadyEpoch()) {
            if (request_) host.FinishPattern(request_);
            if (stop_) host.FinishStop(stop_);
        }
        uncertain_ |= request_ || stop_;
        request_ = stop_ = 0;
    }

    void Disconnect() { *this = {}; }
    const Reply& State() const noexcept { return state_; }
    bool Uncertain() const noexcept { return uncertain_; }

private:
    Reply state_{};
    RequestId request_ = 0, stop_ = 0, stopped_through_ = 0;
    uint64_t epoch_ = 0;
    Operation operation_ = Operation::Query;
    bool uncertain_ = false;
};

}
