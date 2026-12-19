import 'dotenv/config';
import express from 'express';
import path from 'node:path';
import fs from 'node:fs';
import crypto from 'node:crypto';
import { fileURLToPath } from 'node:url';
import Database from 'better-sqlite3';

const __dirname = path.dirname(fileURLToPath(import.meta.url));
const app = express();
app.set('trust proxy', 1);
const port = Number(process.env.PORT || 3000);
const deviceId = process.env.DEVICE_ID || 'atm-pune-01';
const databasePath = path.resolve(process.env.ATM_DB_PATH || path.join(__dirname, '../data/medicine-atm.sqlite'));
fs.mkdirSync(path.dirname(databasePath), { recursive: true });
const db = new Database(databasePath);
db.pragma('journal_mode = WAL');
db.pragma('foreign_keys = ON');
db.exec(`
  CREATE TABLE IF NOT EXISTS inventory (
    id TEXT PRIMARY KEY, name TEXT NOT NULL, category TEXT NOT NULL DEFAULT 'Medicine',
    sku TEXT NOT NULL UNIQUE, price_paise INTEGER NOT NULL CHECK(price_paise > 0),
    stock INTEGER NOT NULL DEFAULT 0 CHECK(stock >= 0), min_stock INTEGER NOT NULL DEFAULT 0 CHECK(min_stock >= 0),
    active INTEGER NOT NULL DEFAULT 1 CHECK(active IN (0,1)), updated_at TEXT NOT NULL
  );
  CREATE TABLE IF NOT EXISTS devices (
    device_id TEXT PRIMARY KEY, name TEXT NOT NULL, last_seen_at TEXT, firmware TEXT
  );
  CREATE TABLE IF NOT EXISTS orders (
    id TEXT PRIMARY KEY, item_id TEXT NOT NULL REFERENCES inventory(id), quantity INTEGER NOT NULL CHECK(quantity BETWEEN 1 AND 5),
    amount_paise INTEGER NOT NULL CHECK(amount_paise > 0), status TEXT NOT NULL DEFAULT 'awaiting_payment',
    payment_provider TEXT NOT NULL DEFAULT 'demo', payment_id TEXT UNIQUE, device_id TEXT NOT NULL REFERENCES devices(device_id),
    created_at TEXT NOT NULL, paid_at TEXT
  );
  CREATE INDEX IF NOT EXISTS orders_created_idx ON orders(created_at DESC);
  CREATE TABLE IF NOT EXISTS dispense_commands (
    id TEXT PRIMARY KEY, order_id TEXT NOT NULL UNIQUE REFERENCES orders(id), device_id TEXT NOT NULL REFERENCES devices(device_id),
    item_id TEXT NOT NULL REFERENCES inventory(id), quantity INTEGER NOT NULL, status TEXT NOT NULL DEFAULT 'pending',
    result_message TEXT, created_at TEXT NOT NULL, sent_at TEXT, completed_at TEXT
  );
`);
const now = () => new Date().toISOString();
const makeId = () => crypto.randomUUID();
const seed = [
  { id:'para-500', name:'Paracetamol 500 mg', category:'Pain relief', sku:'MED-001', price_paise:5000, stock:12, min_stock:5 },
  { id:'cet-10', name:'Cetirizine 10 mg', category:'Allergy', sku:'MED-002', price_paise:8000, stock:8, min_stock:4 },
  { id:'vit-c', name:'Vitamin C', category:'Supplements', sku:'MED-003', price_paise:3500, stock:15, min_stock:6 },
  { id:'ors', name:'ORS sachet', category:'Hydration', sku:'MED-004', price_paise:2500, stock:6, min_stock:5 },
];
if (db.prepare('SELECT count(*) AS n FROM inventory').get().n === 0) {
  const insert = db.prepare('INSERT INTO inventory (id,name,category,sku,price_paise,stock,min_stock,updated_at) VALUES (@id,@name,@category,@sku,@price_paise,@stock,@min_stock,@updated_at)');
  const seedTransaction = db.transaction(() => seed.forEach(item => insert.run({ ...item, updated_at: now() })));
  seedTransaction();
}
db.prepare('INSERT OR IGNORE INTO devices(device_id,name) VALUES (?,?)').run(deviceId, 'Pune · Main unit');

const adminPassword = process.env.ADMIN_PASSWORD;
const sessionSecret = process.env.ADMIN_SESSION_SECRET;
const attempts = new Map();
const safeEqual = (left, right) => {
  const a = Buffer.from(String(left)); const b = Buffer.from(String(right));
  return a.length === b.length && crypto.timingSafeEqual(a, b);
};
function validAdmin(req) {
  if (!adminPassword && process.env.NODE_ENV !== 'production') return true;
  if (!adminPassword || !sessionSecret) return false;
  const token = (req.headers.cookie || '').split(';').map(x => x.trim()).find(x => x.startsWith('atm_admin='))?.slice(10);
  if (!token) return false;
  const [expires, signature] = token.split('.');
  const expected = crypto.createHmac('sha256', sessionSecret).update(expires || '').digest('hex');
  return Number(expires) > Date.now() && safeEqual(signature || '', expected);
}
function requireAdmin(req, res, next) {
  if (!adminPassword && process.env.NODE_ENV !== 'production') return next();
  if (!adminPassword || !sessionSecret) return res.status(503).json({ error:'Set ADMIN_PASSWORD and ADMIN_SESSION_SECRET for production.' });
  if (!validAdmin(req)) return res.status(401).json({ error:'Sign in to manage the dispenser.' });
  next();
}
function requireDevice(req, res) {
  const token = process.env.DEVICE_API_TOKEN;
  if (!token && process.env.NODE_ENV === 'production') { res.status(503).json({ error:'Set DEVICE_API_TOKEN for production.' }); return false; }
  if (token && !safeEqual(req.get('x-device-token') || '', token)) { res.status(401).json({ error:'Invalid device token.' }); return false; }
  return true;
}
function asyncRoute(handler) { return (req,res,next) => Promise.resolve(handler(req,res,next)).catch(next); }
function readItem(id) { return db.prepare('SELECT * FROM inventory WHERE id=?').get(id); }
function readOrder(id) {
  return db.prepare(`SELECT o.*, i.name AS item_name, i.sku AS item_sku FROM orders o JOIN inventory i ON i.id=o.item_id WHERE o.id=?`).get(id);
}
function createOrder(itemId, quantity) {
  const item = readItem(itemId);
  if (!item || !item.active) throw Object.assign(new Error('Medicine is not available.'), { status:404 });
  if (item.stock < quantity) throw Object.assign(new Error('Not enough units in stock.'), { status:409 });
  const order = { id:makeId(), item_id:item.id, quantity, amount_paise:item.price_paise*quantity, status:'awaiting_payment', payment_provider:'demo', payment_id:null, device_id:deviceId, created_at:now(), paid_at:null };
  db.prepare('INSERT INTO orders(id,item_id,quantity,amount_paise,status,payment_provider,device_id,created_at) VALUES (@id,@item_id,@quantity,@amount_paise,@status,@payment_provider,@device_id,@created_at)').run(order);
  return { ...order, item_name:item.name };
}
const payDemoOrder = db.transaction((orderId) => {
  const order = db.prepare('SELECT * FROM orders WHERE id=?').get(orderId);
  if (!order) throw Object.assign(new Error('Order not found.'), { status:404 });
  if (['paid','dispensing','completed'].includes(order.status)) return readOrder(orderId);
  if (order.status !== 'awaiting_payment') throw Object.assign(new Error('This order cannot be paid.'), { status:409 });
  const item = readItem(order.item_id);
  if (!item || !item.active || item.stock < order.quantity) throw Object.assign(new Error('Stock changed. Please start a new order from the LCD.'), { status:409 });
  const paymentId = `demo_${makeId()}`;
  const paidAt = now();
  db.prepare('UPDATE inventory SET stock=stock-@quantity, updated_at=@paidAt WHERE id=@itemId').run({ quantity:order.quantity, paidAt, itemId:order.item_id });
  db.prepare("UPDATE orders SET status='paid', payment_id=?, paid_at=? WHERE id=?").run(paymentId, paidAt, orderId);
  db.prepare("INSERT INTO dispense_commands(id,order_id,device_id,item_id,quantity,status,created_at) VALUES (?,?,?,?,?,'pending',?)").run(makeId(), order.id, order.device_id, order.item_id, order.quantity, paidAt);
  return readOrder(orderId);
});

app.use(express.json({ limit:'32kb' }));
app.use(express.static(path.join(__dirname, '../public')));
app.get('/api/config', (_req,res) => res.json({ mode:'demo', database:'sqlite', payments:'simulated', deviceId, adminRequired:Boolean(adminPassword)||process.env.NODE_ENV==='production' }));
app.get('/api/admin/session', (req,res) => res.json({ authenticated:validAdmin(req) }));
app.post('/api/admin/login', (req,res) => {
  if (!adminPassword || !sessionSecret) return res.status(503).json({ error:'Operator login is not configured.' });
  const ip=req.ip||'unknown'; const record=attempts.get(ip)||{count:0,lockedUntil:0};
  if(record.lockedUntil>Date.now()) return res.status(429).json({error:'Too many attempts. Try again in 15 minutes.'});
  if(!safeEqual(req.body?.password||'',adminPassword)) { record.count++; if(record.count>=8){record.count=0;record.lockedUntil=Date.now()+900000;} attempts.set(ip,record); return res.status(401).json({error:'Password did not match.'}); }
  attempts.delete(ip); const expires=String(Date.now()+8*60*60*1000); const signature=crypto.createHmac('sha256',sessionSecret).update(expires).digest('hex');
  res.setHeader('Set-Cookie',`atm_admin=${expires}.${signature}; HttpOnly; SameSite=Strict; Path=/; Max-Age=28800${process.env.NODE_ENV==='production'?'; Secure':''}`); res.json({authenticated:true});
});
app.get('/api/overview', requireAdmin, (_req,res) => {
  const inventory=db.prepare('SELECT * FROM inventory ORDER BY name').all();
  const orders=db.prepare(`SELECT o.*,i.name AS item_name,i.sku AS item_sku FROM orders o JOIN inventory i ON i.id=o.item_id ORDER BY o.created_at DESC LIMIT 20`).all();
  const metrics=db.prepare(`SELECT (SELECT count(*) FROM inventory WHERE active=1) activeSkus,
    (SELECT coalesce(sum(stock),0) FROM inventory) unitsInStock,
    (SELECT count(*) FROM inventory WHERE stock<=min_stock) lowStock,
    (SELECT coalesce(sum(amount_paise),0) FROM orders WHERE status IN ('paid','dispensing','completed') AND date(paid_at)=date('now','localtime')) revenuePaise,
    (SELECT count(*) FROM orders WHERE date(created_at)=date('now','localtime')) todayOrders`).get();
  const device=db.prepare('SELECT * FROM devices WHERE device_id=?').get(deviceId);
  res.json({ inventory, orders, device:{...device,name:device?.name||'Pune · Main unit'}, metrics });
});
app.get('/api/inventory', requireAdmin, (_req,res)=>res.json(db.prepare('SELECT * FROM inventory ORDER BY name').all()));
app.post('/api/inventory', requireAdmin, (req,res)=>{
  const name=String(req.body?.name||'').trim(); const sku=String(req.body?.sku||'').trim().toUpperCase(); const category=String(req.body?.category||'Medicine').trim().slice(0,40)||'Medicine';
  const price=Number(req.body?.price_paise); const stock=Number(req.body?.stock??0); const minStock=Number(req.body?.min_stock??0);
  if(!name||name.length>80||!/^[A-Z0-9-]{2,24}$/.test(sku)) return res.status(400).json({error:'Enter a name and SKU (2–24 letters, numbers or hyphens).'});
  if(!Number.isInteger(price)||price<1||!Number.isInteger(stock)||stock<0||!Number.isInteger(minStock)||minStock<0) return res.status(400).json({error:'Enter a valid price and whole-number stock values.'});
  const row={id:`${sku.toLowerCase()}-${makeId().slice(0,6)}`,name,category,sku,price_paise:price,stock,min_stock:minStock,updated_at:now()};
  try { db.prepare('INSERT INTO inventory(id,name,category,sku,price_paise,stock,min_stock,updated_at) VALUES (@id,@name,@category,@sku,@price_paise,@stock,@min_stock,@updated_at)').run(row); res.status(201).json(row); }
  catch(error){res.status(error.code==='SQLITE_CONSTRAINT_UNIQUE'?409:400).json({error:error.code==='SQLITE_CONSTRAINT_UNIQUE'?'That SKU already exists.':error.message});}
});
app.patch('/api/inventory/:id', requireAdmin, (req,res)=>{
  const current=readItem(req.params.id); if(!current) return res.status(404).json({error:'Medicine not found.'});
  const patch={ stock:req.body?.stock===undefined?current.stock:Number(req.body.stock), price_paise:req.body?.price_paise===undefined?current.price_paise:Number(req.body.price_paise), min_stock:req.body?.min_stock===undefined?current.min_stock:Number(req.body.min_stock), active:req.body?.active===undefined?current.active:(req.body.active?1:0), updated_at:now() };
  if(!Number.isInteger(patch.stock)||patch.stock<0||!Number.isInteger(patch.price_paise)||patch.price_paise<1||!Number.isInteger(patch.min_stock)||patch.min_stock<0) return res.status(400).json({error:'Price must be positive; stock values must be whole numbers zero or greater.'});
  db.prepare('UPDATE inventory SET stock=@stock,price_paise=@price_paise,min_stock=@min_stock,active=@active,updated_at=@updated_at WHERE id=@id').run({...patch,id:req.params.id});
  res.json(readItem(req.params.id));
});
app.post('/api/device/orders', (req,res)=>{
  if(!requireDevice(req,res)) return;
  const itemId=String(req.body?.itemId||''); const quantity=Number(req.body?.quantity??1);
  if(!Number.isInteger(quantity)||quantity<1||quantity>5) return res.status(400).json({error:'Quantity must be from 1 to 5.'});
  try { const order=createOrder(itemId,quantity); const base=process.env.APP_BASE_URL||`${req.protocol}://${req.get('host')}`; res.status(201).json({orderId:order.id,amountPaise:order.amount_paise,itemName:order.item_name,payUrl:`${base}/pay/${order.id}`}); }
  catch(error){res.status(error.status||500).json({error:error.message});}
});
app.get('/api/device/state', (req,res)=>{
  if(!requireDevice(req,res)) return;
  if(req.query.deviceId!==deviceId) return res.status(404).json({error:'Unknown device.'});
  const timestamp=now();
  const transaction=db.transaction(()=>{
    db.prepare('INSERT INTO devices(device_id,name,last_seen_at,firmware) VALUES (?,?,?,?) ON CONFLICT(device_id) DO UPDATE SET last_seen_at=excluded.last_seen_at,firmware=excluded.firmware').run(deviceId,'Pune · Main unit',timestamp,String(req.query.firmware||'unknown'));
    const command=db.prepare(`SELECT c.* FROM dispense_commands c JOIN orders o ON o.id=c.order_id WHERE c.device_id=? AND c.status='pending' AND o.status='paid' ORDER BY c.created_at LIMIT 1`).get(deviceId);
    if(command) db.prepare("UPDATE dispense_commands SET status='sent',sent_at=? WHERE id=?").run(timestamp,command.id);
    return command;
  });
  const command=transaction();
  const inventory=db.prepare('SELECT id,sku,stock,price_paise,active FROM inventory ORDER BY sku').all();
  res.json({deviceId,serverTime:timestamp,inventory,dispense:command?{commandId:command.id,orderId:command.order_id,itemId:command.item_id,quantity:command.quantity}:null});
});
app.post('/api/device/commands/:id/result', (req,res)=>{
  if(!requireDevice(req,res)) return;
  const success=Boolean(req.body?.success); const message=String(req.body?.message||'').slice(0,200); const completedAt=now();
  const command=db.prepare('SELECT * FROM dispense_commands WHERE id=? AND device_id=?').get(req.params.id,deviceId);
  if(!command) return res.status(404).json({error:'Command not found.'});
  const transaction=db.transaction(()=>{
    db.prepare('UPDATE dispense_commands SET status=?,result_message=?,completed_at=? WHERE id=?').run(success?'completed':'failed',message,completedAt,command.id);
    db.prepare('UPDATE orders SET status=? WHERE id=?').run(success?'completed':'dispensing_error',command.order_id);
  }); transaction(); res.json({ok:true});
});
app.get('/api/orders/:id', (req,res)=>{const order=readOrder(req.params.id); if(!order)return res.status(404).json({error:'Order not found.'});res.json(order);});
app.post('/api/orders/:id/pay', (req,res)=>{try{res.json({order:payDemoOrder(req.params.id)});}catch(error){res.status(error.status||500).json({error:error.message});}});
app.get('/pay/:id', (_req,res)=>res.sendFile(path.join(__dirname,'../public/index.html')));
app.get('/ESP32_SETUP.md', (_req,res)=>res.sendFile(path.join(__dirname,'../ESP32_SETUP.md')));
app.get('*path', (_req,res)=>res.sendFile(path.join(__dirname,'../public/index.html')));
app.use((error,_req,res,_next)=>{console.error(error);res.status(500).json({error:'Something went wrong. Please retry.',detail:process.env.NODE_ENV==='production'?undefined:error.message});});
app.listen(port,'0.0.0.0',()=>console.log(`Medicine ATM demo listening on 0.0.0.0:${port} · SQLite: ${databasePath}`));
