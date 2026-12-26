# Release status

## Implemented in source
- ST7789/LVGL UI and FT6336 pointer input.
- QMI8658 diagnostics.
- FAT32 microSD storage without automatic formatting.
- GC0308 on-demand JPEG capture, local save when SD is mounted, and Xiaozhi Vision MCP tool.
- ES7210 dual-channel microphone capture, Opus uplink, ES8311 Opus playback, push-to-talk.
- Secure BLE Wi-Fi provisioning, NTP time sync, Xiaozhi bootstrap and activation polling.

## Still required
- CI success on the current PR head.
- Physical acceptance checklist on the exact board revision.
- AEC/VAD/wake-word and long-term memory.
- OTA/update rollback and recovery testing.

The firmware must not be described as hardware-verified until the checklist passes on the actual board.
