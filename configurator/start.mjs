#!/usr/bin/env node
// Crypto Wallet Leaf configurator — local app launcher (no dependencies).
// Serves index.html on http://localhost:5177 (Web Serial needs a secure
// context; localhost qualifies) and opens it in the default browser.
//   node start.mjs            (or: npm start)
import { createServer } from 'node:http';
import { readFile } from 'node:fs/promises';
import { exec } from 'node:child_process';
import { fileURLToPath } from 'node:url';
import { dirname, join } from 'node:path';

const PORT = Number(process.env.PORT) || 5177;
const here = dirname(fileURLToPath(import.meta.url));

const server = createServer(async (req, res) => {
  if (req.url !== '/' && req.url !== '/index.html') { res.writeHead(404).end('not found'); return; }
  const html = await readFile(join(here, 'index.html'));
  res.writeHead(200, { 'Content-Type': 'text/html; charset=utf-8', 'Cache-Control': 'no-store' }).end(html);
});

server.listen(PORT, '127.0.0.1', () => {
  const url = `http://localhost:${PORT}`;
  console.log(`Configurador Crypto Wallet Leaf → ${url}`);
  console.log('Ábrelo en Chrome o Edge (Web Serial). Ctrl+C para salir.');
  const open = process.platform === 'darwin' ? `open "${url}"` : process.platform === 'win32' ? `start "" "${url}"` : `xdg-open "${url}"`;
  if (!process.env.NO_OPEN) exec(open, () => {});
});
