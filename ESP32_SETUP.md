# ESP32-S3 connection and safety notes

The uploaded sketch has now been extended with Wi-Fi inventory/price sync, live payment-link creation, a generated QR on the TFT, and polling for a server-verified paid order. It still cannot physically dispense medicine: the repository contains no motor/solenoid driver, actuator GPIO mapping, pickup/jam sensor, or dispense sequence. The firmware deliberately does **not** claim that a payment has been physically dispensed.

## Configure the sketch

Install these Arduino libraries (in addition to the supplied TFT/DFPlayer libraries):

- ArduinoJson (6.x or 7.x)
- QRCode by ricmoo (the `qrcode.h` API)

In `medicine_atm_dfplayer.ino`, configure `WIFI_SSID`, `WIFI_PASSWORD`, `API_BASE_URL`, `DEVICE_ID`, and `DEVICE_API_TOKEN`. The API URL must be the deployed HTTPS origin with no trailing slash. Do not commit real Wi-Fi or device credentials.

Paste the PEM CA certificate that validates your API host into `SERVER_ROOT_CA`. The firmware uses TLS certificate validation; do not replace it with `setInsecure()`. Update the certificate when your server's trust chain changes. Use a public HTTPS deployment, not a local `localhost` URL—the ESP32 and customer's phone must both be able to reach the public host.

The firmware IDs/SKUs currently match the four starter rows in `supabase/schema.sql`: `para-500`/`MED-001`, `cet-10`/`MED-002`, `vit-c`/`MED-003`, and `ors`/`MED-004`. If changing inventory identities, update the machine's supported item mapping too. Prices and stock are pulled from the server at each device poll; new items require adding a matching firmware slot and validating display capacity.

## Device API

The server listens at the same origin as the dashboard. Device requests send `X-Device-Token`; production rejects device API calls without a configured token.

### Create a live payment QR from the machine

```http
POST /api/device/orders
X-Device-Token: <DEVICE_API_TOKEN>
Content-Type: application/json

{"itemId":"para-500","quantity":1}
```

The response includes an order ID, a server-calculated amount in paise, and a `payUrl` such as `https://your-host/pay/<order-id>`. The machine generates the QR code from this exact URL using the included QRCode library. The customer sees the order amount and completes payment in the browser. Price is resolved by the server; it is never trusted from the firmware.

### Sync stock and wait for verified payment

```http
GET /api/device/state?deviceId=atm-pune-01&firmware=1.0.0
X-Device-Token: <DEVICE_API_TOKEN>
```

The sketch polls at a bounded interval (4 seconds) and applies stock/prices from the response. It advances the transaction only when the server returns a dispense command for the current order, which is queued only after the Razorpay payment has been verified (or the explicitly labelled local demo payment has been simulated).

### Report physical dispense result

After connecting a safe actuator and adding a confirmed dispense sequence, report the physical result:

```http
POST /api/device/commands/<commandId>/result
X-Device-Token: <DEVICE_API_TOKEN>
Content-Type: application/json

{"success":true,"message":"motor cycle complete; pickup sensor triggered"}
```

That result call is intentionally not made by this sketch yet. Do not send `success: true` until a physical sensor confirms the product was released. Choose a properly rated motor/solenoid driver; never drive a motor directly from an ESP32 GPIO. Add interlocks, timeout/jam handling, duplicate-command protection, watchdog recovery, and a safe manual recovery path before deployment.

## Deployment checklist

1. Set up Supabase and run [`supabase/schema.sql`](supabase/schema.sql); configure the server environment as described in [`README.md`](README.md).
2. Deploy the app at a stable HTTPS host, set `APP_BASE_URL`, configure a trusted TLS certificate, and confirm QR links open on a separate phone.
3. Configure `DEVICE_ID` and a long random `DEVICE_API_TOKEN` on both the server and device. Set the Wi-Fi/server/TLS values locally in the sketch.
4. First test device heartbeat and inventory sync with the actuator physically disconnected. Confirm edits in the dashboard reach the TFT and that out-of-stock items cannot create an order.
5. Test Razorpay test mode end to end: scan the QR, complete a test payment, confirm payment and stock reservation in the console, and confirm the device receives only the paid order.
6. Integrate the actual actuator, sensor feedback, and `/result` call only after the machine's wiring and dispense mechanics have been provided and bench-tested. Keep a staffed/manual fallback while validating.

No hardware motor details were present in the repository, so the final physical release step cannot safely be guessed or enabled in software alone.
