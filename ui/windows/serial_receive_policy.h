#pragma once
// Worker-only read batches remain bounded; do not rate-limit a queued burst by
// sleeping after every batch. The caller waits only when idle or queue-blocked.
inline bool WindowsSerialReceiveWait(bool received, bool full) noexcept {
    return !received || full;
}
