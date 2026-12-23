import http from 'node:http';
import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';

const __dirname = path.dirname(fileURLToPath(import.meta.url));
const repoRoot = path.resolve(__dirname, '../..');

// Parse --port <N> / --wasm <path> from argv, fall back to env vars
function parseArgs(argv) {
  const out = {};
  for (let i = 0; i < argv.length; i++) {
    if (argv[i] === '--port' && i + 1 < argv.length) { out.port = argv[++i]; }
    else if (argv[i] === '--wasm' && i + 1 < argv.length) { out.wasm = argv[++i]; }
  }
  return out;
}

const args = parseArgs(process.argv.slice(2));
const port = Number(args.port || process.env.PORT || 4173);

// Default wasm path: /tmp/bloody-proofs/brainrot_scratch.wasm or local brainrot_web.wasm
function defaultWasmPath() {
  const scratch = '/tmp/bloody-proofs/brainrot_scratch.wasm';
  if (fs.existsSync(scratch)) return scratch;
  return path.join(__dirname, 'brainrot_web.wasm');
}
const wasmPath = args.wasm || process.env.WASM_PATH || defaultWasmPath();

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
  console.log(`  wasm: ${wasmPath}`);
  console.log(`  art:  ${artDir}`);
});
