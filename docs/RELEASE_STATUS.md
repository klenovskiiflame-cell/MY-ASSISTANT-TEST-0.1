# Release status

## CI status

- Latest integrated PR: #11, branch feature/assistant-hardware-suite-v2.
- Latest head: f8790968c9a0e0080aed68faa3a300c5edd1b3db.
- GitHub Actions run #69: successful; build, merged BIN creation and artifact upload all passed.
- Artifact: MY_ASSISTANT_TEST_0.1_ESP32-S3, SHA-256 75197cd77be30a5e8c43fded15a764083d5e6ce08e6294ffb5a598b6fa186698.

## Implemented in source

- ST7789/LVGL UI and read-only FT6336 pointer input.
- QMI8658 diagnostics.
- FAT32 microSD storage without automatic formatting.
- GC0308 on-demand JPEG capture, local save when SD is mounted, and Xiaozhi Vision MCP tool.
- ES7210 dual-channel microphone capture, Opus uplink, ES8311 Opus playback, push-to-talk.
- Secure BLE Wi-Fi provisioning, NTP time sync, Xiaozhi bootstrap and activation polling.

## Required on the physical board

- LCD/touch orientation and stability.
- SD mount/read/write and preservation of existing files.
- IMU identity and live samples.
- Camera capture/JPEG/standby behavior.
- Both microphone channels, I2S clock/slot alignment, speaker output and PA_EN shutdown.
- BLE provisioning, Xiaozhi account activation, push-to-talk and Vision response.
- Reboot, Wi-Fi reconnect and safe recovery checks.

CI confirms compilation and merged-image packaging only. Do not describe this firmware as hardware-verified until the checklist passes on the exact board revision. Wake word, VAD, AEC, persistent memory and OTA remain future work.
