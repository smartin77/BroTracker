#pragma once

#include "bringup/binary_instrument.h"
#include "sample_waveform.h"

namespace BroTracker {

// Typed transport for the existing BTX waveform scheduler and cache.
class BinaryWaveformClient {
public:
    explicit BinaryWaveformClient(SampleWaveformTransfer& transfer) : transfer_(transfer) {}

    bool Next(BinaryUsb::Host& host, BinaryInstrument::Packet& packet, uint32_t now) {
        using BinaryInstrument::Operation;
        using Phase = SampleWaveformTransfer::Phase;
        if (!host.ReadyEpoch()) return false;
        if (epoch_ && epoch_ != host.ReadyEpoch()) Disconnect();
        epoch_ = host.ReadyEpoch();
        auto& t = transfer_;
        if (pending_) {
            const bool waiting = operation_ == Operation::WaveCancel
                ? now - cancel_sent_at_ < kWaveformResponseTimeoutMs
                : t.id_ == selection_;
            if (waiting) return false;
            host.FinishInstrument(pending_);
            pending_ = 0;
        }
        t.ranged_ = true;
        BinaryInstrument::Command command;
        SampleWaveformTransfer::Credit credit{};
        if (t.cancel_) {
            command.operation = Operation::WaveCancel;
            command.transfer = t.cancel_;
        } else if (t.phase_ == Phase::Get) {
            command.operation = Operation::WaveOpen;
            command.slot = uint8_t(t.number_ - 1);
            command.path = t.path_;
        } else if (t.phase_ == Phase::Next && !t.Deferred()) {
            credit = t.PlanCredit(BinaryInstrument::kBlockBytes);
            command.operation = credit.bounded ? Operation::WaveRange :
                credit.offset == t.cursor_ ? Operation::WaveNext : Operation::WaveResume;
            command.transfer = t.id_;
            command.offset = credit.offset;
            if (credit.bounded) command.count = uint16_t(credit.limit);
            if (!credit.bounded && !t.first_credit_ && credit.offset != t.cursor_) {
                command = {Operation::WaveOpen, uint8_t(t.number_ - 1), 0, 0, 0, t.path_};
            }
        } else return false;
        const auto id = host.IssueInstrument();
        if (!id) return false;
        if (!BinaryInstrument::WriteCommand(host, packet, id, command)) {
            host.FinishInstrument(id);
            return false;
        }
        pending_ = id;
        operation_ = command.operation;
        selection_ = operation_ == Operation::WaveOpen ? id : command.transfer;
        if (operation_ == Operation::WaveCancel) {
            t.cancel_ = 0;
            cancel_sent_at_ = now;
        } else if (operation_ == Operation::WaveOpen) t.BeginMetadata(id, true, now);
        else {
            t.requested_offset_ = credit.offset;
            t.requested_limit_ = credit.limit;
            t.first_credit_ = false;
            t.phase_ = Phase::Data;
            t.sent_at_ = now;
        }
        return true;
    }

    bool Receive(BinaryUsb::Host& host, const BinaryUsb::Frame& frame,
                 uint32_t current_source = 0) {
        using BinaryInstrument::Operation;
        auto& t = transfer_;
        if (!pending_ || epoch_ != host.ReadyEpoch()) return false;
        const auto source = t.active_ ? t.active_->Metadata() : WaveformSource{};
        BinaryInstrument::WaveReply reply;
        if (!BinaryInstrument::ReadWave(host, frame, pending_, operation_, selection_, source,
                                       t.requested_offset_, t.requested_limit_, reply)) return false;
        host.FinishInstrument(pending_);
        pending_ = 0;
        if (operation_ == Operation::WaveCancel) return true;
        if (t.id_ != selection_) return false;
        if (reply.status != BinaryInstrument::Status::Ok ||
            (current_source && reply.source.token != current_source)) {
            t.Fail();
            return false;
        }
        if (operation_ == Operation::WaveOpen) {
            t.AcceptMetadata(reply.source);
            if (t.active_) t.AcceptFingerprint(reply.source.token, reply.fingerprint);
        } else t.AcceptData(reply.offset, reply.pcm.data, reply.pcm.size);
        return true;
    }

    void Disconnect() {
        pending_ = selection_ = epoch_ = 0;
        transfer_.Disconnect();
    }

    void CancelUnsent(BinaryUsb::Host& host, BinaryUsb::RequestId staged) {
        if (!pending_ || pending_ != staged) return;
        host.FinishInstrument(pending_);
        pending_ = 0;
        if (operation_ == BinaryInstrument::Operation::WaveCancel) transfer_.cancel_ = selection_;
        else transfer_.Fail();
    }

private:
    SampleWaveformTransfer& transfer_;
    BinaryUsb::RequestId pending_ = 0, selection_ = 0;
    uint64_t epoch_ = 0;
    uint32_t cancel_sent_at_ = 0;
    BinaryInstrument::Operation operation_ = BinaryInstrument::Operation::WaveOpen;
};

}
