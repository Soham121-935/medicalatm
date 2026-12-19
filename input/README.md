# Inputs for the next setup step

All setup inputs live in this folder. Copy `input/server.env.example` to a root-level `.env` for the local app settings, and keep the ESP32-specific values here. Copy `device_config.h` to `device_config.local.h` and replace the placeholder values there. The local file is ignored by Git so Wi-Fi passwords and device tokens do not get committed.

Fill in:

- `ATM_WIFI_SSID` and `ATM_WIFI_PASSWORD`: the Wi-Fi network available to the ESP32.
- `ATM_API_BASE_URL`: the deployed HTTPS address reachable by both the device and the customer's phone, without a trailing slash.
- `ATM_DEVICE_ID`: keep `atm-pune-01` unless the server `DEVICE_ID` is changed too.
- `ATM_DEVICE_API_TOKEN`: same random value as server `DEVICE_API_TOKEN`.
- `ATM_SERVER_ROOT_CA`: the PEM root CA that validates the API host. The firmware validates TLS; do not use an insecure TLS bypass.

Install ArduinoJson and the ricmoo QRCode library in Arduino IDE as well as the existing TFT and DFPlayer libraries. The QR is encoded by the ESP32 and drawn on the LCD/TFT; the operator dashboard does not generate customer QR codes.
