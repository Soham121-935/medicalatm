-- Medicine ATM · Supabase schema (Postgres)
-- Run this once in Supabase → SQL Editor. Keep the service-role key server-side.
create extension if not exists pgcrypto;

create table if not exists public.inventory (
  id text primary key,
  name text not null,
  category text not null default 'Medicine',
  sku text not null unique,
  price_paise integer not null check (price_paise > 0),
  stock integer not null default 0 check (stock >= 0),
  min_stock integer not null default 0 check (min_stock >= 0),
  active boolean not null default true,
  updated_at timestamptz not null default now()
);
create table if not exists public.devices (
  device_id text primary key,
  name text not null default 'Medicine ATM',
  online boolean not null default false,
  last_seen_at timestamptz,
  firmware text,
  created_at timestamptz not null default now()
);
create table if not exists public.orders (
  id uuid primary key default gen_random_uuid(),
  item_id text not null references public.inventory(id),
  quantity integer not null check (quantity between 1 and 5),
  amount_paise integer not null check (amount_paise > 0),
  status text not null default 'awaiting_payment' check (status in ('awaiting_payment','paid','dispensing','completed','dispensing_error','payment_review','cancelled')),
  payment_provider text not null default 'razorpay',
  payment_id text unique,
  razorpay_order_id text,
  device_id text not null references public.devices(device_id),
  created_at timestamptz not null default now(),
  paid_at timestamptz
);
create index if not exists orders_created_at_idx on public.orders (created_at desc);
create index if not exists orders_device_status_idx on public.orders (device_id, status);
create table if not exists public.dispense_commands (
  id uuid primary key default gen_random_uuid(),
  order_id uuid not null unique references public.orders(id),
  device_id text not null references public.devices(device_id),
  item_id text not null references public.inventory(id),
  quantity integer not null check (quantity between 1 and 5),
  status text not null default 'pending' check (status in ('pending','sent','completed','failed')),
  result_message text,
  created_at timestamptz not null default now(),
  sent_at timestamptz,
  completed_at timestamptz
);

insert into public.devices (device_id,name) values ('atm-pune-01','Pune · Main unit') on conflict (device_id) do nothing;
insert into public.inventory (id,name,category,sku,price_paise,stock,min_stock) values
 ('para-500','Paracetamol 500 mg','Pain relief','MED-001',5000,12,5),
 ('cet-10','Cetirizine 10 mg','Allergy','MED-002',8000,8,4),
 ('vit-c','Vitamin C','Supplements','MED-003',3500,15,6),
 ('ors','ORS sachet','Hydration','MED-004',2500,6,5)
on conflict (id) do nothing;

-- Payment verification and stock reservation happen in one transaction.
-- Idempotent for repeated Razorpay callbacks and webhook retries.
create or replace function public.complete_paid_order(p_order_id uuid, p_payment_id text)
returns jsonb language plpgsql security definer set search_path = public as $$
declare
  o public.orders%rowtype;
  i public.inventory%rowtype;
begin
  select * into o from public.orders where id = p_order_id for update;
  if not found then raise exception 'Order not found'; end if;
  if o.status in ('paid','dispensing','completed') then return to_jsonb(o); end if;
  if o.status <> 'awaiting_payment' then raise exception 'Order cannot be paid in state %', o.status; end if;

  select * into i from public.inventory where id = o.item_id for update;
  if not found or not i.active or i.stock < o.quantity then
    update public.orders set status = 'payment_review', payment_id = p_payment_id, paid_at = now() where id = o.id returning * into o;
    return to_jsonb(o);
  end if;

  update public.inventory set stock = stock - o.quantity, updated_at = now() where id = i.id;
  update public.orders set status = 'paid', payment_id = p_payment_id, paid_at = now() where id = o.id returning * into o;
  insert into public.dispense_commands (order_id, device_id, item_id, quantity)
    values (o.id, o.device_id, o.item_id, o.quantity) on conflict (order_id) do nothing;
  return to_jsonb(o);
end;
$$;
revoke all on function public.complete_paid_order(uuid,text) from public, anon, authenticated;
grant execute on function public.complete_paid_order(uuid,text) to service_role;

-- The app's backend uses the Supabase service role. Browser and device clients
-- are not granted table access. Add scoped RLS policies only if direct client
-- access is intentionally introduced later.
alter table public.inventory enable row level security;
alter table public.devices enable row level security;
alter table public.orders enable row level security;
alter table public.dispense_commands enable row level security;
