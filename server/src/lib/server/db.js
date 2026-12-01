import Database from 'better-sqlite3';
import { mkdirSync } from 'node:fs';
import { dirname } from 'node:path';

const SCHEMA = `
CREATE TABLE IF NOT EXISTS devices (
  id            TEXT PRIMARY KEY,          -- eFuse MAC, 12 lower-case hex; never shown publicly
  secret_hash   BLOB,                      -- sha256 of the device secret; NULL = adopt the next one
  share_code    TEXT NOT NULL UNIQUE,      -- what /d/<code> looks up
  trainer       TEXT NOT NULL DEFAULT '',
  avatar        INTEGER NOT NULL DEFAULT 0,
  fw            TEXT NOT NULL DEFAULT '',
  medals        INTEGER NOT NULL DEFAULT 0,
  badges_json   TEXT NOT NULL DEFAULT '[]',
  pet_json      TEXT,
  created_at    INTEGER NOT NULL,
  last_sync_at  INTEGER
);
CREATE TABLE IF NOT EXISTS dex (
  device_id  TEXT PRIMARY KEY REFERENCES devices(id) ON DELETE CASCADE,
  caught     BLOB NOT NULL,
  shiny      BLOB NOT NULL,
  dex_count  INTEGER NOT NULL
);
`;

// The dex numbers whose bit is set in `buf`, up to `limit`. With `prev`, only
// those NOT already set there: what a merge added.
export function setBits(buf, limit, prev = null) {
  const out = [];
  if (!buf) return out;
  const n = Math.min(limit, buf.length * 8);
  for (let d = 1; d <= n; d++) {
    const i = (d - 1) >> 3, m = 1 << ((d - 1) & 7);
    if (buf[i] & m && !(prev && i < prev.length && prev[i] & m)) out.push(d);
  }
  return out;
}

export const EV_CAUGHT = 0;
export const EV_SHINY = 1;

// Schema changes after the first release, applied once each in order and
// counted in PRAGMA user_version. Append only.
const MIGRATIONS = [
  // 1: the timeline. One row per species per kind, the first time a sync
  // carried it. The server derives it from what each merge ADDS; the firmware
  // sends no dates. Devices that already exist get their whole dex as a
  // BASELINE dated to their last sync: when they were really caught is unknown.
  (db) => {
    db.exec(`
      CREATE TABLE dex_events (
        device_id TEXT NOT NULL REFERENCES devices(id) ON DELETE CASCADE,
        dex       INTEGER NOT NULL,
        kind      INTEGER NOT NULL,           -- 0 = registered, 1 = first shiny
        at        INTEGER NOT NULL,           -- ms, server time of the sync that first carried it
        baseline  INTEGER NOT NULL DEFAULT 0, -- 1 = already set at the first sync seen: date unknown
        PRIMARY KEY (device_id, kind, dex)
      );
      CREATE INDEX dex_events_at ON dex_events(device_id, at);
    `);
    const ins = db.prepare(
      'INSERT OR IGNORE INTO dex_events (device_id, dex, kind, at, baseline) VALUES (?, ?, ?, ?, 1)'
    );
    const rows = db.prepare(
      `SELECT x.device_id, x.caught, x.shiny, x.dex_count, COALESCE(d.last_sync_at, d.created_at) AS at
         FROM dex x JOIN devices d ON d.id = x.device_id`
    ).all();
    for (const r of rows) {
      for (const d of setBits(r.caught, r.dex_count)) ins.run(r.device_id, d, EV_CAUGHT, r.at);
      for (const d of setBits(r.shiny, r.dex_count)) ins.run(r.device_id, d, EV_SHINY, r.at);
    }
  },
];

function migrate(db) {
  const have = db.pragma('user_version', { simple: true });
  for (let v = have; v < MIGRATIONS.length; v++) {
    db.transaction(() => {
      MIGRATIONS[v](db);
      db.pragma(`user_version = ${v + 1}`);
    })();
  }
}

export function openDb(path) {
  if (path !== ':memory:') mkdirSync(dirname(path), { recursive: true });
  const db = new Database(path);
  db.pragma('journal_mode = WAL');
  db.pragma('foreign_keys = ON');
  db.exec(SCHEMA);
  migrate(db);
  return db;
}

let shared;
export function getDb() {
  if (!shared) shared = openDb(process.env.DATABASE_PATH || './data/tamapoke.db');
  return shared;
}
