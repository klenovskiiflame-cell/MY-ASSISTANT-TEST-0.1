# Xiaozhi audio streaming

The persistent audio path uses I2S0 full-duplex channels at 24 kHz with 16-bit slots. Both TX and RX use stereo slot timing so their shared BCLK/WS clocks remain aligned. ES7210 input selects the two board microphone channels; the application downmixes them to mono and resamples to 16 kHz before Opus encoding. ES8311 output uses the left/mono stream slot and the server-negotiated Opus rate is resampled to the 24 kHz DAC clock when needed.

Local microphone/speaker diagnostics use I2S1 so they do not allocate the persistent Xiaozhi I2S0 channels.

The PA_EN line is active only while TTS output is playing. The microphone capture task reads ES7210 only while the user holds TALK and the Xiaozhi audio channel is open. This is half-duplex push-to-talk; AEC/VAD and wake-word detection are not yet enabled.
