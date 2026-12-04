# Session-derived LOAD regression fixture

Exact golden bytes from the original-card audit, not synthesized test music.
Source: build/original-functionality-audit/run-session-derived/audit-current-session.btt.
4472 bytes; SHA-256 088b5e89b870a8b2604db0bb74c802500722e7e6f13ae9e0b3e8df6a1cba600e.
Embedded CRC4223378512. One32x8 pattern (stable1), BPM15500, six instrument definitions.
MIDI1/2 channel12; internal Sine3; Samples4/5/6 use test2.wav,
_new/bb1-160bpm.wav and Wav-LQ/Acid/303-02_a.wav, all under Samples/.
Root60; Fine0/0/72. Session-only view/mute/lineage are outside the BTT.
Do not regenerate, simplify or rewrite this fixture. Tests supply separate mock PCM
resources at its original paths; they do not rewrite the document or depend on a
physical card, session/legacy pattern prerequisites or files under build/.
