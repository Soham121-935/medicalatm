# ESP32-S3 demo setup

This is a demo only: pressing **Pay** on the scanned phone page records a simulated payment in the local SQLite database. There is no Razorpay, UPI deep-link, bank transaction, or real-money charge.

## Required inputs

Keep configuration in one folder:

1. Copy `input/device_config.h` to `input/device_config.local.h`.
2. Fill the local file's Wi-Fi SSID/password, public HTTPS URL, device ID/token, and TLS root certificate.
3. Set the matching server `DEVICE_ID` and `DEVICE_API_TOKEN` in `.env` when a token is enabled.
4. Install ArduinoJson and the ricmoo `qrcode.h` library with the existing TFT and DFPlayer libraries.

Do not commit `device_config.local.h`. Its path is ignored by Git. The device validates the HTTPS certificate; do not use an insecure TLS bypass. Both the ESP32 and the customer's phone must be able to reach the configured public HTTPS URL. Use `APP_BASE_URL` on the server so the QR points to that host.

## On-device transaction

1. Customer selects a medicine and presses Submit on the ESP32.
2. ESP32 sends the item ID to `POST /api/device/orders`. The server reads the current price and available stock from SQLite and returns the order ID, amount, and hosted pay URL.
3. `drawRealQr()` encodes that URL and draws the QR on the ESP32 LCD/TFT. The operator dashboard does not display a customer QR.
4. Customer scans the LCD, sees only that order's item and amount, then presses the clearly labelled demo Pay button.
5. The server atomically records `demo_…`, reduces stock, and queues a device command. The ESP32 polls `/api/device/state` and moves to its payment-received screen.

The local demo server stores orders and stock in `data/medicine-atm.sqlite`, so demo records persist across restarts. Don't remove the database file unless you intentionally want to reset the demo.

## Safety boundary

The supplied repository has no motor driver, actuator pin mapping, pickup sensor, or jam detection. The paid command is queued and displayed, but the firmware does not claim physical dispensing. Only report a successful dispense through `POST /api/device/commands/:id/result` after the connected hardware confirms that the product was released. Never drive a motor directly from an ESP32 GPIO.
