# Xiaozhi activation handling

The firmware handles the two bootstrap activation modes separately:

- **Activation code:** the code is shown on the LCD. The firmware periodically repeats the bootstrap request until the server returns transport configuration without an activation code. It does not incorrectly POST the activation-code state to the challenge endpoint.
- **Activation challenge without a configured serial number:** the firmware polls the component's activation endpoint; HTTP 202 is treated as pending approval.
- **Serial-number HMAC challenge:** activation is stopped with a clear status. This build does not invent or hardcode a device signing key. A future board-specific secure key provider is required.

The activation deadline comes from the bootstrap response, with a conservative fallback if the server omits it. Credentials and activation tokens are not committed to the repository.
