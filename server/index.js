import express from 'express';
import path from 'node:path';
import { fileURLToPath } from 'node:url';
import crypto from 'node:crypto';
import Razorpay from 'razorpay';
import { createClient } from '@supabase/supabase-js';

const __dirname = path.dirname(fileURLToPath(import.meta.url));
const app = express();
app.set('trust proxy', 1);
const port = Number(process.env.PORT || 3000);
const supabaseUrl = process.env.SUPABASE_URL;
const supabaseServiceKey = process.env.SUPABASE_SERVICE_ROLE_KEY;
const db = supabaseUrl && supabaseServiceKey
  ? createClient(supabaseUrl, supabaseServiceKey, { auth: { persistSession: false } })
  : null;
const razorpay = process.env.RAZORPAY_KEY_ID && process.env.RAZORPAY_KEY_SECRET
  ? new Razorpay({ key_id: process.env.RAZORPAY_KEY_ID, key_secret: process.env.RAZORPAY_KEY_SECRET })
  : null;
const isDemoPayment = !razorpay && process.env.DEMO_PAYMENTS !== 'false' && process.env.NODE_ENV !== 'production';
const isMemoryMode = !db;
const adminPassword = process.env.ADMIN_PASSWORD;
const sessionSecret = process.env.ADMIN_SESSION_SECRET;
const loginAttempts = new Map();

const seedInventory = [
  { id: 'para-500', name: 'Paracetamol 500 mg', category: 'Pain relief', price_paise: 5000, stock: 12, min_stock: 5, sku: 'MED-001', active: true },
  { id: 'cet-10', name: 'Cetirizine 10 mg', category: 'Allergy', price_paise: 8000, stock: 8, min_stock: 4, sku: 'MED-002', active: true },
  { id: 'vit-c', name: 'Vitamin C', category: 'Supplements', price_paise: 3500, stock: 15, min_stock: 6, sku: 'MED-003', active: true },
  { id: 'ors', name: 'ORS sachet', category: 'Hydration', price_paise: 2500, stock: 6, min_stock: 5, sku: 'MED-004', active: true },
];
const memory = {
  inventory: seedInventory.map((item) => ({ ...item, updated_at: new Date().toISOString() })),
  orders: [],
  device: { device_id: process.env.DEVICE_ID || 'atm-pune-01', name: 'Pune · Main unit', online: false, last_seen_at: null, firmware: '0.1.0', created_at: new Date().toISOString() },
  commands: [],
};
const nowIso = () => new Date().toISOString();
const id = () => crypto.randomUUID();
const money = (paise) => `₹${(paise / 100).toFixed(2)}`;

async function all(table, query = (q) => q) {
  if (!db) return null;
  const { data, error } = await query(db.from(table).select('*'));
  if (error) throw new Error(error.message);
  return data;
}
async function inventoryList() {
  if (!db) return memory.inventory;
  return (await all('inventory', (q) => q.order('name'))).map((item) => ({ ...item, price_paise: Number(item.price_paise) }));
}
async function orderList(limit = 20) {
  if (!db) return memory.orders.slice(0, limit).map((o) => ({ ...o, inventory: memory.inventory.find((i) => i.id === o.item_id) }));
  const { data, error } = await db.from('orders').select('*, inventory(name, sku)').order('created_at', { ascending: false }).limit(limit);
  if (error) throw new Error(error.message);
  return data;
}
async function findOrder(orderId) {
  if (!db) return memory.orders.find((o) => o.id === orderId) || null;
  const { data, error } = await db.from('orders').select('*').eq('id', orderId).maybeSingle();
  if (error) throw new Error(error.message);
  return data;
}
async function createOrder(item, quantity) {
  const order = {
    id: id(), item_id: item.id, item_name: item.name, quantity,
    amount_paise: Number(item.price_paise) * quantity,
    status: 'awaiting_payment', payment_provider: razorpay ? 'razorpay' : 'demo',
    payment_id: null, created_at: nowIso(), paid_at: null, device_id: memory.device.device_id,
  };
  if (!db) memory.orders.unshift(order);
  else {
    const { error } = await db.from('orders').insert({ id: order.id, item_id: item.id, quantity, amount_paise: order.amount_paise, status: order.status, payment_provider: order.payment_provider, device_id: order.device_id });
    if (error) throw new Error(error.message);
  }
  return order;
}
async function finalizePayment(orderId, paymentId) {
  if (db) {
    const { data, error } = await db.rpc('complete_paid_order', { p_order_id: orderId, p_payment_id: paymentId });
    if (error) throw new Error(error.message);
    return data;
  }
  const order = memory.orders.find((o) => o.id === orderId);
  if (!order) throw new Error('Order not found');
  if (order.status === 'paid' || order.status === 'dispensing' || order.status === 'completed') return order;
  const item = memory.inventory.find((i) => i.id === order.item_id);
  if (!item || item.stock < order.quantity) {
    order.status = 'payment_review';
    throw new Error('Payment received but stock changed; please contact the operator.');
  }
  item.stock -= order.quantity;
  item.updated_at = nowIso();
  order.status = 'paid';
  order.payment_id = paymentId;
  order.paid_at = nowIso();
  memory.commands.unshift({ id: id(), order_id: order.id, device_id: order.device_id, item_id: item.id, quantity: order.quantity, status: 'pending', created_at: nowIso() });
  return order;
}
async function setOrderStatus(orderId, status) {
  if (!db) {
    const order = memory.orders.find((o) => o.id === orderId);
    if (order) order.status = status;
    return order;
  }
  const { data, error } = await db.from('orders').update({ status }).eq('id', orderId).select().single();
  if (error) throw new Error(error.message);
  return data;
}

function asyncRoute(fn) { return (req, res, next) => Promise.resolve(fn(req, res, next)).catch(next); }
function safeEqual(actual, expected) {
  const a = Buffer.from(String(actual));
  const b = Buffer.from(String(expected));
  return a.length === b.length && crypto.timingSafeEqual(a, b);
}
function deviceAuthorized(req, res) {
  const expected = process.env.DEVICE_API_TOKEN;
  if (!expected && process.env.NODE_ENV === 'production') { res.status(503).json({ error: 'Device API token is not configured.' }); return false; }
  if (!expected) return true;
  if (!safeEqual(req.get('x-device-token') || '', expected)) { res.status(401).json({ error: 'Invalid device token' }); return false; }
  return true;
}
function validAdminSession(req) {
  if (!adminPassword && process.env.NODE_ENV !== 'production') return true;
  if (!adminPassword || !sessionSecret) return false;
  const cookie = (req.headers.cookie || '').split(';').map((part) => part.trim()).find((part) => part.startsWith('atm_admin='))?.slice('atm_admin='.length);
  if (!cookie) return false;
  const [expires, signature] = cookie.split('.');
  if (!expires || !signature || Number(expires) < Date.now()) return false;
  const expected = crypto.createHmac('sha256', sessionSecret).update(expires).digest('hex');
  return safeEqual(signature, expected);
}
function requireAdmin(req, res, next) {
  if (!adminPassword && process.env.NODE_ENV !== 'production') return next();
  if (!adminPassword || !sessionSecret) return res.status(503).json({ error: 'Set ADMIN_PASSWORD and ADMIN_SESSION_SECRET before enabling the production dashboard.' });
  if (!validAdminSession(req)) return res.status(401).json({ error: 'Please sign in to the operator console.' });
  next();
}

// Preserve the exact webhook body for Razorpay signature verification.
app.post('/api/payments/webhook', express.raw({ type: 'application/json' }), asyncRoute(async (req, res) => {
  const secret = process.env.RAZORPAY_WEBHOOK_SECRET;
  if (!secret) return res.status(503).send('Webhook secret is not configured');
  const signature = req.get('x-razorpay-signature') || '';
  const expected = crypto.createHmac('sha256', secret).update(req.body).digest('hex');
  if (!safeEqual(signature, expected)) return res.status(400).send('Invalid signature');
  const event = JSON.parse(req.body.toString('utf8'));
  if (event.event === 'payment.captured') {
    const payment = event.payload?.payment?.entity;
    const orderId = payment?.notes?.atm_order_id;
    const order = orderId ? await findOrder(orderId) : null;
    if (order && payment.status === 'captured' && payment.currency === 'INR' && Number(payment.amount) === Number(order.amount_paise) && payment.order_id === order.razorpay_order_id) {
      await finalizePayment(orderId, payment.id);
    }
  }
  res.json({ received: true });
}));
app.use(express.json({ limit: '32kb' }));
app.use(express.static(path.join(__dirname, '../public')));

app.get('/api/admin/session', (req, res) => res.json({ authenticated: validAdminSession(req), required: Boolean(adminPassword) || process.env.NODE_ENV === 'production' }));
app.post('/api/admin/login', (req, res) => {
  if (!adminPassword || !sessionSecret) return res.status(503).json({ error: 'Operator login is not configured.' });
  const ip = req.ip || 'unknown';
  const attempt = loginAttempts.get(ip) || { count: 0, lockedUntil: 0 };
  if (attempt.lockedUntil > Date.now()) return res.status(429).json({ error: 'Too many sign-in attempts. Try again in 15 minutes.' });
  if (!safeEqual(String(req.body?.password || ''), adminPassword)) {
    attempt.count += 1;
    if (attempt.count >= 8) { attempt.count = 0; attempt.lockedUntil = Date.now() + 15 * 60 * 1000; }
    loginAttempts.set(ip, attempt);
    return res.status(401).json({ error: 'That password did not match.' });
  }
  loginAttempts.delete(ip);
  const expires = String(Date.now() + 8 * 60 * 60 * 1000);
  const signature = crypto.createHmac('sha256', sessionSecret).update(expires).digest('hex');
  res.setHeader('Set-Cookie', `atm_admin=${expires}.${signature}; HttpOnly; SameSite=Strict; Path=/; Max-Age=28800${process.env.NODE_ENV === 'production' ? '; Secure' : ''}`);
  res.json({ authenticated: true });
});
app.post('/api/admin/logout', (_req, res) => { res.setHeader('Set-Cookie', 'atm_admin=; HttpOnly; SameSite=Strict; Path=/; Max-Age=0'); res.json({ ok: true }); });
app.get('/api/config', (req, res) => res.json({
  adminRequired: Boolean(adminPassword) || process.env.NODE_ENV === 'production',
  database: isMemoryMode ? 'demo' : 'supabase',
  payments: razorpay ? 'razorpay' : (isDemoPayment ? 'demo' : 'unconfigured'),
  razorpayKeyId: process.env.RAZORPAY_KEY_ID || null,
  deviceId: memory.device.device_id,
  storeName: process.env.STORE_NAME || 'MEDI•MATE',
}));
app.get('/api/overview', requireAdmin, asyncRoute(async (req, res) => {
  const [items, orders] = await Promise.all([inventoryList(), orderList(100)]);
  const paid = orders.filter((o) => ['paid', 'dispensing', 'completed'].includes(o.status));
  res.json({ inventory: items, orders: orders.slice(0, 12), device: memory.device, metrics: {
    activeSkus: items.filter((i) => i.active).length,
    unitsInStock: items.reduce((sum, item) => sum + Number(item.stock), 0),
    lowStock: items.filter((i) => Number(i.stock) <= Number(i.min_stock)).length,
    revenuePaise: paid.reduce((sum, order) => sum + Number(order.amount_paise), 0),
    todayOrders: orders.filter((o) => new Date(o.created_at).toDateString() === new Date().toDateString()).length,
  } });
}));
app.get('/api/inventory', requireAdmin, asyncRoute(async (_req, res) => res.json(await inventoryList())));
app.post('/api/inventory', requireAdmin, asyncRoute(async (req, res) => {
  const { name, sku, category = 'Medicine', price_paise, stock = 0, min_stock = 0 } = req.body || {};
  const cleanName = String(name || '').trim();
  const cleanSku = String(sku || '').trim().toUpperCase();
  const price = Number(price_paise);
  const count = Number(stock);
  const minimum = Number(min_stock);
  if (!cleanName || cleanName.length > 80 || !/^[A-Z0-9-]{2,24}$/.test(cleanSku)) return res.status(400).json({ error: 'Enter a medicine name (max 80 characters) and SKU using 2–24 letters, numbers or hyphens.' });
  if (!Number.isInteger(price) || price < 1 || !Number.isInteger(count) || count < 0 || !Number.isInteger(minimum) || minimum < 0) return res.status(400).json({ error: 'Price and stock values must be valid whole numbers.' });
  const row = { id: `${cleanSku.toLowerCase()}-${id().slice(0, 6)}`, name: cleanName, category: String(category).trim().slice(0, 40) || 'Medicine', sku: cleanSku, price_paise: price, stock: count, min_stock: minimum, active: true, updated_at: nowIso() };
  if (!db) {
    if (memory.inventory.some((item) => item.sku === cleanSku)) return res.status(409).json({ error: 'That SKU already exists.' });
    memory.inventory.push(row); return res.status(201).json(row);
  }
  const { data, error } = await db.from('inventory').insert(row).select().single();
  if (error) return res.status(error.code === '23505' ? 409 : 400).json({ error: error.message });
  res.status(201).json(data);
}));
app.patch('/api/inventory/:id', requireAdmin, asyncRoute(async (req, res) => {
  const { stock, price_paise, min_stock, active } = req.body || {};
  if (stock !== undefined && (!Number.isInteger(Number(stock)) || Number(stock) < 0 || Number(stock) > 100000)) return res.status(400).json({ error: 'Stock must be a whole number between 0 and 100,000.' });
  if (price_paise !== undefined && (!Number.isInteger(Number(price_paise)) || Number(price_paise) < 1)) return res.status(400).json({ error: 'Price must be at least ₹0.01.' });
  if (min_stock !== undefined && (!Number.isInteger(Number(min_stock)) || Number(min_stock) < 0 || Number(min_stock) > 100000)) return res.status(400).json({ error: 'Minimum stock must be a whole number between 0 and 100,000.' });
  const patch = { updated_at: nowIso() };
  for (const field of ['stock', 'price_paise', 'min_stock', 'active']) if (req.body[field] !== undefined) patch[field] = field === 'active' ? Boolean(req.body[field]) : Number(req.body[field]);
  if (!db) {
    const item = memory.inventory.find((i) => i.id === req.params.id);
    if (!item) return res.status(404).json({ error: 'Medicine not found' });
    Object.assign(item, patch); return res.json(item);
  }
  const { data, error } = await db.from('inventory').update(patch).eq('id', req.params.id).select().single();
  if (error) return res.status(404).json({ error: error.message });
  res.json(data);
}));
app.get('/api/orders/:id', asyncRoute(async (req, res) => {
  const order = await findOrder(req.params.id);
  if (!order) return res.status(404).json({ error: 'Payment link not found' });
  const item = (await inventoryList()).find((i) => i.id === order.item_id);
  res.json({ ...order, item_name: order.item_name || item?.name, item_sku: item?.sku });
}));
app.post('/api/orders/:id/checkout', asyncRoute(async (req, res) => {
  const order = await findOrder(req.params.id);
  if (!order) return res.status(404).json({ error: 'Order not found' });
  if (order.status !== 'awaiting_payment') return res.status(409).json({ error: 'This payment link is no longer payable.' });
  if (razorpay) {
    const rpOrder = await razorpay.orders.create({ amount: Number(order.amount_paise), currency: 'INR', receipt: order.id.slice(0, 40), notes: { atm_order_id: order.id, item_name: order.item_name || '' } });
    if (db) {
      const { error } = await db.from('orders').update({ razorpay_order_id: rpOrder.id }).eq('id', order.id);
      if (error) throw new Error(error.message);
    } else order.razorpay_order_id = rpOrder.id;
    return res.json({ mode: 'razorpay', key: process.env.RAZORPAY_KEY_ID, razorpayOrderId: rpOrder.id, amount: rpOrder.amount, currency: rpOrder.currency, name: process.env.STORE_NAME || 'MEDI•MATE', description: order.item_name || 'Medicine order', prefill: {} });
  }
  if (isDemoPayment) return res.json({ mode: 'demo', amount: order.amount_paise, currency: 'INR' });
  res.status(503).json({ error: 'Payments are not configured. Add Razorpay credentials to enable checkout.' });
}));
app.post('/api/orders/:id/verify', asyncRoute(async (req, res) => {
  const order = await findOrder(req.params.id);
  if (!order) return res.status(404).json({ error: 'Order not found' });
  if (order.status !== 'awaiting_payment') return res.json({ order });
  if (razorpay) {
    const { razorpay_order_id: rpOrderId, razorpay_payment_id: paymentId, razorpay_signature: signature } = req.body || {};
    if (!rpOrderId || !paymentId || !signature) return res.status(400).json({ error: 'Payment confirmation is incomplete.' });
    if (rpOrderId !== order.razorpay_order_id) return res.status(400).json({ error: 'Payment does not belong to this order.' });
    const expected = crypto.createHmac('sha256', process.env.RAZORPAY_KEY_SECRET).update(`${rpOrderId}|${paymentId}`).digest('hex');
    if (!safeEqual(signature, expected)) return res.status(400).json({ error: 'Payment verification failed.' });
    const payment = await razorpay.payments.fetch(paymentId);
    if (payment.order_id !== rpOrderId || payment.amount !== Number(order.amount_paise) || payment.currency !== 'INR' || payment.status !== 'captured') return res.status(402).json({ error: 'Payment is not confirmed yet. Please wait a moment and refresh.' });
    const result = await finalizePayment(order.id, paymentId);
    return res.json({ order: result });
  }
  if (!isDemoPayment) return res.status(503).json({ error: 'Payment verification is unavailable.' });
  const result = await finalizePayment(order.id, `demo_${crypto.randomUUID()}`);
  res.json({ order: result });
}));
app.post('/api/device/orders', asyncRoute(async (req, res) => {
  if (!deviceAuthorized(req, res)) return;
  const { itemId, quantity = 1 } = req.body || {};
  const count = Number(quantity);
  if (!Number.isInteger(count) || count < 1 || count > 5) return res.status(400).json({ error: 'Quantity must be from 1 to 5.' });
  const item = (await inventoryList()).find((i) => i.id === itemId && i.active);
  if (!item) return res.status(404).json({ error: 'Medicine not found or inactive.' });
  if (Number(item.stock) < count) return res.status(409).json({ error: 'Not enough units in stock.' });
  const order = await createOrder(item, count);
  const base = process.env.APP_BASE_URL || `${req.protocol}://${req.get('host')}`;
  res.status(201).json({ orderId: order.id, amountPaise: order.amount_paise, itemName: item.name, payUrl: `${base}/pay/${order.id}` });
}));
app.get('/api/device/state', asyncRoute(async (req, res) => {
  if (!deviceAuthorized(req, res)) return;
  if (req.query.deviceId !== memory.device.device_id) return res.status(404).json({ error: 'Unknown device' });
  const items = await inventoryList();
  let command;
  if (!db) {
    command = memory.commands.find((c) => c.device_id === memory.device.device_id && c.status === 'pending');
    if (command) command.status = 'sent';
  } else {
    const { data, error } = await db.from('dispense_commands').select('*, orders(status)').eq('device_id', memory.device.device_id).eq('status', 'pending').order('created_at').limit(1).maybeSingle();
    if (error) throw new Error(error.message);
    command = data?.orders?.status === 'paid' ? data : null;
    if (command) await db.from('dispense_commands').update({ status: 'sent', sent_at: nowIso() }).eq('id', command.id);
  }
  memory.device.online = true; memory.device.last_seen_at = nowIso();
  if (db) await db.from('devices').upsert({ device_id: memory.device.device_id, name: memory.device.name, online: true, last_seen_at: memory.device.last_seen_at, firmware: req.query.firmware || 'unknown' });
  res.json({ deviceId: memory.device.device_id, serverTime: nowIso(), inventory: items.map(({ id, sku, stock, price_paise, active }) => ({ id, sku, stock, price_paise, active })), dispense: command ? { commandId: command.id, orderId: command.order_id, itemId: command.item_id, quantity: command.quantity } : null });
}));
app.post('/api/device/commands/:id/result', asyncRoute(async (req, res) => {
  if (!deviceAuthorized(req, res)) return;
  const { success, message } = req.body || {};
  const status = success ? 'completed' : 'failed';
  if (!db) {
    const command = memory.commands.find((c) => c.id === req.params.id && c.device_id === memory.device.device_id);
    if (!command) return res.status(404).json({ error: 'Command not found' });
    command.status = status; command.result_message = String(message || '').slice(0, 200); command.completed_at = nowIso();
    const order = memory.orders.find((o) => o.id === command.order_id);
    if (order) order.status = success ? 'completed' : 'dispensing_error';
    return res.json({ ok: true });
  }
  const { data, error } = await db.from('dispense_commands').update({ status, result_message: String(message || '').slice(0, 200), completed_at: nowIso() }).eq('id', req.params.id).eq('device_id', memory.device.device_id).select('order_id').single();
  if (error) return res.status(404).json({ error: error.message });
  await db.from('orders').update({ status: success ? 'completed' : 'dispensing_error' }).eq('id', data.order_id);
  res.json({ ok: true });
}));
app.get('/ESP32_SETUP.md', (_req, res) => res.sendFile(path.join(__dirname, '../ESP32_SETUP.md')));
app.get('/pay/:id', (_req, res) => res.sendFile(path.join(__dirname, '../public/index.html')));
app.get('*path', (_req, res) => res.sendFile(path.join(__dirname, '../public/index.html')));
app.use((err, _req, res, _next) => {
  console.error(err);
  res.status(500).json({ error: 'Something went wrong. Please retry.', detail: process.env.NODE_ENV === 'production' ? undefined : err.message });
});
app.listen(port, '0.0.0.0', () => console.log(`Medicine ATM dashboard listening on 0.0.0.0:${port} · ${isMemoryMode ? 'demo database' : 'Supabase'} · ${razorpay ? 'Razorpay' : isDemoPayment ? 'demo checkout' : 'payments not configured'}`));
