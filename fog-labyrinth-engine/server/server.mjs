import http from 'node:http';
import fs from 'node:fs';
import path from 'node:path';
import { spawn } from 'node:child_process';
import readline from 'node:readline';
import { fileURLToPath } from 'node:url';

const __filename = fileURLToPath(import.meta.url);
const __dirname = path.dirname(__filename);
const ROOT_DIR = path.resolve(__dirname, '..');
const ENGINE_EXE = path.join(ROOT_DIR, 'engine', 'engine.exe');
const UI_DIR = path.join(ROOT_DIR, 'ui');
const PORT = Number(process.env.PORT || 8765);

const MIME = {
    '.html': 'text/html; charset=utf-8',
    '.css': 'text/css; charset=utf-8',
    '.js': 'application/javascript; charset=utf-8',
    '.json': 'application/json; charset=utf-8',
    '.svg': 'image/svg+xml',
    '.png': 'image/png'
};

class EngineBridge {
    constructor() {
        this.proc = null;
        this.sseClients = new Set();
        this.pending = [];
        this.queue = Promise.resolve();
        this.start();
    }

    start() {
        if (!fs.existsSync(ENGINE_EXE)) {
            console.error(`Engine binary missing at ${ENGINE_EXE}. Run build.ps1 first.`);
            return;
        }
        this.proc = spawn(ENGINE_EXE, [], { stdio: ['pipe', 'pipe', 'pipe'] });
        const rl = readline.createInterface({ input: this.proc.stdout });

        rl.on('line', (line) => {
            const trimmed = line.trim();
            if (!trimmed) return;
            let msg;
            try {
                msg = JSON.parse(trimmed);
            } catch {
                return;
            }

            if (msg.type === 'info' || msg.type === 'bestmove') {
                this.broadcast(msg);
                return;
            }

            if (this.pending.length > 0) {
                const { resolve, reject } = this.pending.shift();
                if (msg.type === 'error') {
                    reject(new Error(msg.message || 'Engine error'));
                } else {
                    resolve(msg);
                }
            }
        });

        this.proc.stderr.on('data', (chunk) => {
            process.stderr.write(`[engine] ${chunk}`);
        });

        this.proc.on('exit', (code) => {
            while (this.pending.length > 0) {
                const { reject } = this.pending.shift();
                reject(new Error(`Engine exited with code ${code}`));
            }
            this.proc = null;
            console.error(`Engine process exited (code ${code}).`);
        });
    }

    ensureRunning() {
        if (!this.proc) this.start();
        if (!this.proc) throw new Error('engine.exe is not built or failed to start');
    }

    broadcast(msg) {
        const payload = `data: ${JSON.stringify(msg)}\n\n`;
        for (const res of this.sseClients) {
            try {
                res.write(payload);
            } catch {
                this.sseClients.delete(res);
            }
        }
    }

    sendSync(cmdObj) {
        this.queue = this.queue.then(() => new Promise((resolve, reject) => {
            try {
                this.ensureRunning();
            } catch (err) {
                reject(err);
                return;
            }
            const timer = setTimeout(() => {
                const idx = this.pending.findIndex((p) => p.resolve === wrappedResolve);
                if (idx !== -1) this.pending.splice(idx, 1);
                reject(new Error(`Engine timeout on ${cmdObj.cmd}`));
            }, 8000);

            const wrappedResolve = (val) => {
                clearTimeout(timer);
                resolve(val);
            };
            const wrappedReject = (err) => {
                clearTimeout(timer);
                reject(err);
            };
            this.pending.push({ resolve: wrappedResolve, reject: wrappedReject });
            this.proc.stdin.write(JSON.stringify(cmdObj) + '\n');
        }));
        return this.queue;
    }

    sendAsync(cmdObj) {
        this.ensureRunning();
        this.proc.stdin.write(JSON.stringify(cmdObj) + '\n');
    }

    shutdown() {
        if (this.proc) {
            try {
                this.proc.stdin.write('{"cmd":"quit"}\n');
                setTimeout(() => {
                    if (this.proc) this.proc.kill();
                }, 200);
            } catch {
                this.proc.kill();
            }
        }
    }
}

const bridge = new EngineBridge();

function readJsonBody(req) {
    return new Promise((resolve, reject) => {
        const chunks = [];
        let size = 0;
        req.on('data', (c) => {
            size += c.length;
            if (size > 2 * 1024 * 1024) {
                reject(new Error('Body too large'));
                req.destroy();
                return;
            }
            chunks.push(c);
        });
        req.on('end', () => {
            try {
                const raw = Buffer.concat(chunks).toString('utf8').trim();
                resolve(raw ? JSON.parse(raw) : {});
            } catch {
                reject(new Error('Invalid JSON body'));
            }
        });
        req.on('error', reject);
    });
}

function sendJson(res, status, data) {
    const body = JSON.stringify(data);
    res.writeHead(status, {
        'Content-Type': 'application/json; charset=utf-8',
        'Cache-Control': 'no-store'
    });
    res.end(body);
}

const server = http.createServer(async (req, res) => {
    const urlPath = (req.url || '/').split('?')[0];

    try {
        if (req.method === 'GET' && urlPath === '/api/events') {
            res.writeHead(200, {
                'Content-Type': 'text/event-stream; charset=utf-8',
                'Cache-Control': 'no-cache',
                'Connection': 'keep-alive'
            });
            res.write(': connected\n\n');
            bridge.sseClients.add(res);
            req.on('close', () => {
                bridge.sseClients.delete(res);
            });
            return;
        }

        if (req.method === 'POST' && urlPath === '/api/init') {
            const body = await readJsonBody(req);
            await bridge.sendSync({ cmd: 'stop' });
            const out = await bridge.sendSync({
                cmd: 'init',
                p0Pathway: body.p0Pathway || 'DOOR',
                p1Pathway: body.p1Pathway || 'DOOR',
                firstTurn: Number(body.firstTurn ?? 0),
                rules: body.rules || {}
            });
            sendJson(res, 200, out);
            return;
        }

        if (req.method === 'POST' && urlPath === '/api/legal') {
            const body = await readJsonBody(req);
            const out = await bridge.sendSync({ cmd: 'legal', state: body.state });
            sendJson(res, 200, out);
            return;
        }

        if (req.method === 'POST' && urlPath === '/api/preview') {
            const body = await readJsonBody(req);
            const out = await bridge.sendSync({ cmd: 'preview', state: body.state, move: body.move });
            sendJson(res, 200, out);
            return;
        }

        if (req.method === 'POST' && urlPath === '/api/apply') {
            const body = await readJsonBody(req);
            await bridge.sendSync({ cmd: 'stop' });
            const out = await bridge.sendSync({ cmd: 'apply', state: body.state, move: body.move });
            sendJson(res, 200, out);
            return;
        }

        if (req.method === 'POST' && urlPath === '/api/analyze') {
            const body = await readJsonBody(req);
            bridge.sendAsync({
                cmd: 'go',
                state: body.state,
                movetime: Number(body.movetime ?? 3500),
                multipv: Number(body.multipv ?? 3),
                threads: Number(body.threads ?? 8),
                reqId: Number(body.reqId ?? 0)
            });
            sendJson(res, 200, { ok: true });
            return;
        }

        if (req.method === 'POST' && urlPath === '/api/ponder') {
            const body = await readJsonBody(req);
            bridge.sendAsync({
                cmd: 'ponder',
                state: body.state,
                multipv: Number(body.multipv ?? 3),
                threads: Number(body.threads ?? 8),
                reqId: Number(body.reqId ?? 0)
            });
            sendJson(res, 200, { ok: true });
            return;
        }

        if (req.method === 'POST' && urlPath === '/api/stop') {
            const out = await bridge.sendSync({ cmd: 'stop' });
            sendJson(res, 200, out);
            return;
        }

        if (req.method === 'POST' && urlPath === '/api/clear') {
            const out = await bridge.sendSync({ cmd: 'clear' });
            sendJson(res, 200, out);
            return;
        }

        // Static UI files
        if (req.method === 'GET') {
            const safeRel = path.normalize(urlPath === '/' ? 'index.html' : urlPath.replace(/^\/+/, ''));
            const fullPath = path.resolve(UI_DIR, safeRel);
            if (!fullPath.startsWith(UI_DIR)) {
                res.writeHead(403);
                res.end('Forbidden');
                return;
            }
            if (fs.existsSync(fullPath) && fs.statSync(fullPath).isFile()) {
                const ext = path.extname(fullPath);
                res.writeHead(200, { 'Content-Type': MIME[ext] || 'application/octet-stream' });
                fs.createReadStream(fullPath).pipe(res);
                return;
            }
            res.writeHead(404);
            res.end('Not found');
            return;
        }

        res.writeHead(405);
        res.end('Method not allowed');
    } catch (err) {
        sendJson(res, 400, { error: err.message || 'Request failed' });
    }
});

setInterval(() => {
    for (const res of bridge.sseClients) {
        try {
            res.write(': ping\n\n');
        } catch {
            bridge.sseClients.delete(res);
        }
    }
}, 15000).unref();

server.listen(PORT, '127.0.0.1', () => {
    console.log(`Fog Labyrinth Engine running at http://127.0.0.1:${PORT}`);
});

function cleanup() {
    bridge.shutdown();
    server.close(() => process.exit(0));
    setTimeout(() => process.exit(0), 500);
}
process.on('SIGINT', cleanup);
process.on('SIGTERM', cleanup);
