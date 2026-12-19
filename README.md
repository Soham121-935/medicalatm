# MEDI•MATE · Medicine ATM

A web control plane for the supplied ESP32-S3 Medicine ATM sketch: live stock/price management, verified INR checkout, order history, and a device polling API. For each purchase, the ESP32 creates a live order and draws its QR code on the connected TFT/LCD; the web app is the operator dashboard and the phone payment page. The supplied TFT/DFPlayer sketch and audio archive are preserved and the sketch now has the cloud/QR integration hooks.

## Run the local preview

Requirements: Node.js 20 or newer.

```bash
npm install
npm run dev
```

Open the local URL printed by the server (default `http://localhost:3000`). The first run uses clearly labelled **in-memory preview data** and a **demo payment simulator**. Nothing is written to disk, no real payment is taken, and restarting the server clears demo changes. The simulator is disabled automatically in production mode.

```bash
npm run check
```

## Connect the real database

1. Create a Supabase project.
2. In **SQL Editor**, run [`supabase/schema.sql`](supabase/schema.sql). It creates the medicine, devices, orders and dispense-command tables, seed rows, RLS, and an idempotent database function that atomically verifies the stock reservation after payment.
3. Copy `.env.example` to `.env` and set `SUPABASE_URL` and `SUPABASE_SERVICE_ROLE_KEY`. The service-role key is server-only; never put it in browser code, firmware, or Git.
4. Restart `npm run dev`. The Device & setup page should say **Supabase connected**. Set the correct stock, prices, and medicine rows in the Inventory page.

The sample inventory is starter data taken from the existing sketch; it is not a verified medicine catalogue or medical recommendation. Confirm local pricing, product identity, regulations, labelling, and dispensing safety before operating a real machine.

For production, set a strong `ADMIN_PASSWORD` and a separate random `ADMIN_SESSION_SECRET`. The console uses a signed, HTTP-only, eight-hour cookie; management APIs require an authenticated operator. Also configure `DEVICE_API_TOKEN`. Production mode intentionally refuses the dashboard/device API if those credentials are missing. Keep the app behind HTTPS.

## Enable real payments (Razorpay)

Payments need a Razorpay merchant account and server-side API credentials. There are no payment credentials in this repository, so the local preview does **not** charge money.

1. Add `RAZORPAY_KEY_ID` and `RAZORPAY_KEY_SECRET` to the server environment. Start with Razorpay **test-mode** keys.
2. Add a Razorpay webhook for `payment.captured`, pointing to `https://YOUR_PUBLIC_HOST/api/payments/webhook`, and set its signing secret as `RAZORPAY_WEBHOOK_SECRET`.
3. Set `APP_BASE_URL=https://YOUR_PUBLIC_HOST` so QR links always point to the public HTTPS deployment.
4. In production, set `NODE_ENV=production` and `DEMO_PAYMENTS=false`. Configure HTTPS, keep `.env` out of Git, and test with gateway test credentials before enabling live keys.

Each QR points to a unique `/pay/:order-id` page. The page displays the fixed order amount and opens Razorpay Checkout. The server verifies Checkout's signature **and** fetches the payment to require captured INR funds for the exact amount/order. A signed webhook is also accepted. A successful transaction and stock deduction happen together in the database function; duplicate gateway callbacks are idempotent. Scanning a QR by itself never confirms payment. The pay page polls for the device's dispense result.

## ESP32-S3

See [`ESP32_SETUP.md`](ESP32_SETUP.md) for Wi-Fi/network prerequisites, device identity, API calls, HTTPS/device token handling, and safety boundaries. The `.ino` now includes cloud inventory sync, a live order QR and payment polling. The repository still has no motor/solenoid driver or sensor mapping, so physical dispense confirmation and the command-result report need the real actuator hardware before a machine can safely release medicine.

## Project map

- `public/` — responsive operator dashboard, checkout page and QR display.
- `server/index.js` — API, Supabase persistence, payment verification and device endpoints.
- `supabase/schema.sql` — database schema, seed inventory, atomic payment/stock RPC.
- `medicine_atm_dfplayer.ino` — supplied TFT + DFPlayer firmware (unchanged).
- `Medicine_ATM_Audio.zip` — supplied 14 announcement tracks (unchanged).
