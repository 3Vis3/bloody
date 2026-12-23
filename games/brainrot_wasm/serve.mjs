import http from 'node:http';
import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';

const __dirname = path.dirname(fileURLToPath(import.meta.url));
const repoRoot = path.resolve(__dirname, '../..');
const port = Number(process.env.PORT || process.argv[2] || 4173);
const wasmPath = process.env.WASM_PATH || process.argv[3] || '/tmp/bloody-proofs/brainrot_web_v2.wasm';
const artDir = path.join(repoRoot, 'games/brainrot_native/assets/art');
const webEngineDir = path.join(repoRoot, 'pkg/platform_wasm/web');
const indexHtml = path.join(__dirname, 'index.html');

const MIME = {
  '.html': 'text/html; charset=utf-8',
  '.js': 'application/javascript; charset=utf-8',
  '.mjs': 'application/javascript; charset=utf-8',
  '.wasm': 'application/wasm',
  '.webp': 'image/webp',
  '.png': 'image/png',
};

const server = http.createServer((req, res) => {
  const urlPath = (req.url || '/').split('?')[0];
  let filePath = null;
  if (urlPath === '/' || urlPath === '/index.html') {
    filePath = indexHtml;
  } else if (urlPath === '/brainrot_web.wasm') {
    filePath = wasmPath;
  } else if (urlPath.startsWith('/art/')) {
    const base = path.basename(urlPath);
    filePath = path.join(artDir, base);
  } else if (urlPath.startsWith('/engine/')) {
    const base = path.basename(urlPath);
    filePath = path.join(webEngineDir, base);
  }
  if (!filePath || !fs.existsSync(filePath)) {
    res.writeHead(404, { 'Content-Type': 'text/plain' });
    res.end('Not found');
    return;
  }
  const ext = path.extname(filePath);
  res.writeHead(200, {
    'Content-Type': MIME[ext] || 'application/octet-stream',
    'Cache-Control': 'no-cache',
  });
  fs.createReadStream(filePath).pipe(res);
});

server.listen(port, '127.0.0.1', () => {
  console.log(`brainrot-inferno web server listening on http://127.0.0.1:${port}`);
});
