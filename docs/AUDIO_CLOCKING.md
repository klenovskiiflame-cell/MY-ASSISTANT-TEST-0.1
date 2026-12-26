# Audio clocking notes

The ES8311 is a mono DAC. Its codec stream selects I2S slot 0 explicitly while the I2S0 transmit channel keeps stereo slot timing. This preserves the shared BCLK/WS timing with the ES7210 receive channel; only the left slot carries mono PCM. The microphone receive stream uses the two selected ES7210 mic slots. Exact clock polarity, slot alignment, and channel order must be verified with a real recording and speaker playback on the board revision.

The board's local diagnostic path remains on I2S1. It is not started automatically during Xiaozhi streaming.
