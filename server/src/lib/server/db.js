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

export function openDb(path) {
  if (path !== ':memory:') mkdirSync(dirname(path), { recursive: true });
  const db = new Database(path);
  db.pragma('journal_mode = WAL');
  db.pragma('foreign_keys = ON');
  db.exec(SCHEMA);
  return db;
}

let shared;
export function getDb() {
  if (!shared) shared = openDb(process.env.DATABASE_PATH || './data/tamapoke.db');
  return shared;
}
