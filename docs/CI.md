# Continuous integration

The firmware workflow builds with Espressif ESP-IDF 5.5.4, creates the merged ESP32-S3 binary, and uploads it as a GitHub Actions artifact.

Builds are grouped by workflow and Git ref. A newer commit on the same branch cancels its superseded build, so CI spends time on the latest source rather than several stale revisions.

A successful CI run verifies compilation and image assembly only. It does not replace physical checks listed in [VALIDATION_CHECKLIST.md](VALIDATION_CHECKLIST.md).
