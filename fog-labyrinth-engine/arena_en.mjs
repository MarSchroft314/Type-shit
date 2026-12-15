// arena.mjs — plays engine.exe (Fog Labyrinth Engine) against the bot in gray-fog-solver-en.html
//
// Usage (put this file and gray-fog-solver-en.html in the fog-labyrinth-engine folder):
//   node arena.mjs --games 10
//   node arena.mjs --games 20 --engine-ms 1000 --html-ms 1000 --threads 4 --verbose
//
// Rules of the match: steps and walls (Seals) only. Pathway powers are locked for both
// sides (engine: powerUsed=[1,1]; HTML bot: skill marked as "used") so both follow the same rules.
// Sides swap every game: in even-numbered games (2, 4, ...) the engine moves second (top side),
// in odd-numbered games (1, 3, ...) the engine moves first (bottom side).

import fs from 'node:fs';
import path from 'node:path';
import vm from 'node:vm';
import readline from 'node:readline';
import { spawn } from 'node:child_process';
import { fileURLToPath } from 'node:url';

const __dirname = path.dirname(fileURLToPath(import.meta.url));

// ---------- command-line options ----------
const argv = process.argv.slice(2);
const opt = (name, def) => {
  const i = argv.indexOf('--' + name);
  if (i < 0) return def;
  const v = argv[i + 1];
  return v === undefined || v.startsWith('--') ? true : v;
};
const GAMES = Number(opt('games', 10));
const HTML_PATH = path.resolve(String(opt('html', path.join(__dirname, 'gray-fog-solver-en.html'))));
const ENGINE_EXE = path.resolve(String(opt('engine', path.join(__dirname, 'engine', 'engine.exe'))));
const ENGINE_CMD = opt('engine-cmd', null); // for testing only, e.g. "node mock.mjs"
const ENGINE_MS = Number(opt('engine-ms', 1000));
const HTML_MS = Number(opt('html-ms', 1000));
const THREADS = Number(opt('threads', 4));
const MAX_PLIES = Number(opt('max-plies', 200));
const VERBOSE = !!opt('verbose', false);
const NO_SEALS = !!opt('engine-noseals', false); // experiment: the engine may not place walls
const OUT_FILE = String(opt('out', 'arena-results.json'));

// ---------- load the bot from the HTML file ----------
function loadHtmlBot() {
  const html = fs.readFileSync(HTML_PATH, 'utf8');
  const m = html.match(/<script id="app">([\s\S]*?)<\/script>/);
  if (!m) throw new Error('Could not find <script id="app"> in the HTML file.');
  // The bot code ends where the UI code begins. That marker is a comment written in Vietnamese
  // inside gray-fog-solver-en.html ("giao diện" = "interface"), so it must stay exactly as it is.
  const cut = m[1].indexOf('/* ---------- UI ---------- */');
  if (cut < 0) throw new Error('Could not find the UI marker in the HTML file, so the bot code cannot be separated.');
  const src = m[1].slice(0, cut);
  const ctx = { performance, Math, console };
  vm.createContext(ctx);
  vm.runInContext(
    src + `;globalThis.API={fresh,cl,solve,mk,pickMove,stateKey,setP:(w,t)=>{WV=w;T1=t;T2=t}}`,
    ctx
  );
  return ctx.API;
}

// ---------- bridge to engine.exe (one JSON command per line, same as server.mjs) ----------
class Engine {
  constructor() {
    if (ENGINE_CMD) {
      const parts = String(ENGINE_CMD).split(' ');
      this.proc = spawn(parts[0], parts.slice(1), { stdio: ['pipe', 'pipe', 'inherit'] });
    } else {
      if (!fs.existsSync(ENGINE_EXE)) throw new Error(`Engine not found at ${ENGINE_EXE}. Run build.ps1 first.`);
      this.proc = spawn(ENGINE_EXE, [], { stdio: ['pipe', 'pipe', 'inherit'] });
    }
    this.pending = [];   // waiting for replies to synchronous commands (init/apply)
    this.goWaiters = []; // waiting for bestmove
    this.lastInfo = null;
    const rl = readline.createInterface({ input: this.proc.stdout });
    rl.on('line', (line) => {
      const t = line.trim();
      if (!t) return;
      let msg;
      try { msg = JSON.parse(t); } catch { return; }
      if (msg.type === 'info') { this.lastInfo = msg; return; }
      if (msg.type === 'bestmove') {
        const i = this.goWaiters.findIndex((w) => msg.reqId === undefined || w.reqId === msg.reqId);
        if (i >= 0) this.goWaiters.splice(i, 1)[0].resolve(msg);
        else if (VERBOSE) console.error('[ignoring stale bestmove]', t.slice(0, 200));
        return;
      }
      const w = this.pending.shift();
      if (!w) return;
      if (msg.type === 'error') w.reject(new Error(msg.message || 'Engine error'));
      else w.resolve(msg);
    });
    this.proc.on('exit', (code) => {
      const err = new Error(`engine exited (code ${code})`);
      this.pending.splice(0).forEach((w) => w.reject(err));
      this.goWaiters.splice(0).forEach((w) => w.reject(err));
    });
  }
  write(obj) { this.proc.stdin.write(JSON.stringify(obj) + '\n'); }
  sync(obj, timeout = 10000) {
    return new Promise((resolve, reject) => {
      const timer = setTimeout(() => reject(new Error(`Engine did not answer the "${obj.cmd}" command`)), timeout);
      this.pending.push({
        resolve: (v) => { clearTimeout(timer); resolve(v); },
        reject: (e) => { clearTimeout(timer); reject(e); },
      });
      this.write(obj);
    });
  }
  go(obj, timeout) {
    return new Promise((resolve, reject) => {
      const timer = setTimeout(() => reject(new Error('Engine did not return a bestmove')), timeout);
      this.goWaiters.push({
        reqId: obj.reqId,
        resolve: (v) => { clearTimeout(timer); resolve(v); },
        reject: (e) => { clearTimeout(timer); reject(e); },
      });
      this.write(obj);
    });
  }
  quit() {
    try { this.write({ cmd: 'quit' }); } catch {}
    setTimeout(() => { try { this.proc.kill(); } catch {} }, 200);
  }
}

// ---------- helpers ----------
const OK_KINDS = new Set(['STEP', 'SEAL_H', 'SEAL_V']);
const fmtInfo = (i) => {
  if (!i) return 'no info';
  const out = [];
  const walk = (o, pre) => {
    for (const [k, v] of Object.entries(o)) {
      if (k === 'type' || k === 'reqId') continue;
      if (v && typeof v === 'object') { if (!Array.isArray(v) || v.length <= 3) walk(v, pre + k + '.'); continue; }
      if (/depth|score|eval|cp|mate|nodes|nps|wdl|win/i.test(k)) out.push(`${pre}${k}=${v}`);
    }
  };
  walk(i, '');
  return out.length ? out.join(' ') : JSON.stringify(i).slice(0, 200);
};
let RAW_SHOWN = false;
const keepMoves = (ms) => (ms || []).filter((m) => OK_KINDS.has(m.kind));

// Read the move out of a bestmove message (tolerates a few different formats)
function resolveBestMove(raw, moves) {
  const cands = [raw.move, raw.best, raw.bestmove, raw.bestMove, raw.pv?.[0]?.move, raw.pv?.[0], raw.lines?.[0]?.move, raw.lines?.[0]];
  for (const c of cands) {
    if (c == null) continue;
    if (typeof c === 'number') { const m = moves.find((x) => x.id === c); if (m) return m; }
    else if (typeof c === 'string') { const m = moves.find((x) => x.label === c); if (m) return m; }
    else if (typeof c === 'object') {
      if (c.id != null) { const m = moves.find((x) => x.id === c.id); if (m) return m; }
      if (c.kind) { const m = moves.find((x) => x.kind === c.kind && x.a === c.a && x.b === c.b); if (m) return m; }
    }
  }
  return null;
}

// engine -> HTML
function engineToHtml(m) {
  if (m.kind === 'STEP') return { t: 'm', to: m.a * 11 + m.b, id: 'm' + (m.a * 11 + m.b) };
  if (m.kind === 'SEAL_H') return { t: 'h', r: m.a, c: m.b, id: 'h' + m.a + '_' + m.b };
  if (m.kind === 'SEAL_V') return { t: 'v', r: m.a, c: m.b, id: 'v' + m.a + '_' + m.b };
  throw new Error('Unsupported engine move: ' + JSON.stringify(m));
}
// HTML -> engine (look it up in the engine's list of legal moves)
function htmlToEngine(hm, moves) {
  let kind, a, b;
  if (hm.t === 'm') { kind = 'STEP'; a = (hm.to / 11) | 0; b = hm.to % 11; }
  else if (hm.t === 'h') { kind = 'SEAL_H'; a = hm.r; b = hm.c; }
  else if (hm.t === 'v') { kind = 'SEAL_V'; a = hm.r; b = hm.c; }
  else return { err: `The HTML bot chose a move of type "${hm.t}" (skill/pass), which is outside the rules of this match.` };
  const m = moves.find((x) => x.kind === kind && x.a === a && x.b === b);
  return m ? { m } : { err: `The HTML bot's move (${kind} a=${a} b=${b}) is NOT in the engine's list of legal moves.` };
}
const descHtml = (hm) => hm.t === 'm' ? `Step (${(hm.to / 11) | 0},${hm.to % 11})` : `Seal ${hm.t.toUpperCase()}(${hm.r},${hm.c})`;

// The engine may accept "move" in several shapes; try them one by one and remember the one that works.
const MOVE_FORMS = [
  (m) => m.id,                                        // id number
  (m) => m,                                           // the whole object from the moves list
  (m) => ({ id: m.id }),                              // id only
  (m) => ({ kind: m.kind, a: m.a, b: m.b }),          // kind + coordinates
  (m) => ({ id: m.id, kind: m.kind, a: m.a, b: m.b }),
];
let GOOD_FORM = -1;
async function applyMove(eng, st, mv) {
  const order = GOOD_FORM >= 0 ? [GOOD_FORM] : MOVE_FORMS.map((_, i) => i);
  let lastErr;
  for (const i of order) {
    try {
      const r = await eng.sync({ cmd: 'apply', state: st, move: MOVE_FORMS[i](mv) });
      if (GOOD_FORM < 0) { GOOD_FORM = i; if (VERBOSE) console.log(`  (apply accepts move format #${i})`); }
      return r;
    } catch (e) { lastErr = e; if (VERBOSE) console.log(`  (apply format #${i} rejected: ${e.message})`); }
  }
  console.error('\n[!] The engine rejected every "move" format. Move tried: ' + JSON.stringify(mv));
  console.error('    State sent (shortened): ' + JSON.stringify(st).slice(0, 600));
  throw lastErr;
}

// ---------- one game ----------
async function playGame(eng, API, gi, engSide) {
  const init = await eng.sync({ cmd: 'init', p0Pathway: 'DOOR', p1Pathway: 'DOOR', firstTurn: 0, rules: {} });
  let st = init.state;
  st.powerUsed = [1, 1];
  let moves = keepMoves(init.moves);
  let winner = init.winner ?? -1;

  const S = API.fresh();
  S.sk = [1, 1]; S.us = [1, 1]; // lock skills on the HTML side
  const W = [16, 18, 22, 26];
  API.setP(W[(Math.random() * W.length) | 0], 3 + ((Math.random() * 3) | 0));
  const seen = new Set();
  const log = [];
  const seals = { ENGINE: 0, HTML: 0 };
  let ply = 0;

  while (winner < 0 && ply < MAX_PLIES) {
    const p = st.sideToMove;
    S.turn = p;
    let mv, who, text;

    if (p === engSide) {
      who = 'ENGINE';
      const reqId = (Math.random() * 1e9) | 0;
      eng.lastInfo = null;
      const goState = NO_SEALS ? { ...st, seals: st.seals.map((v, i) => (i === p ? 0 : v)) } : st;
      const bm = await eng.go({ cmd: 'go', state: goState, movetime: ENGINE_MS, multipv: 1, threads: THREADS, reqId }, ENGINE_MS + 8000);
      mv = resolveBestMove(bm, moves);
      if (!mv) {
        console.error('\n[!] Could not read the move from the engine\'s bestmove message. Please report this line:\n' + JSON.stringify(bm).slice(0, 1500));
        throw new Error('bestmove format');
      }
      if (VERBOSE && !RAW_SHOWN && eng.lastInfo) { RAW_SHOWN = true; console.log('  [raw engine info, first time] ' + JSON.stringify(eng.lastInfo).slice(0, 700)); }
      text = `${mv.label}  [engine: ${fmtInfo(eng.lastInfo)}]`;
    } else {
      who = 'HTML  ';
      const r = API.solve(API.cl(S), p, HTML_MS);
      const key = API.stateKey(S);
      const hm = API.pickMove(r.res, 0, seen, key, p);
      seen.add(key + '>' + hm.id);
      const conv = htmlToEngine(hm, moves);
      if (conv.err) {
        console.error(`\n[!] Game ${gi + 1}, ply ${ply}: ${conv.err}`);
        console.error('    The wall coordinate conventions (a,b) of the two sides may differ. Please report this message.');
        throw new Error('mismatch');
      }
      mv = conv.m;
      text = `${mv.label}  [${descHtml(hm)}, depth ${r.depth}]`;
    }

    // update the HTML side's board with the same move
    API.mk(S, p, engineToHtml(mv));
    S.turn = 1 - p;

    const res = await applyMove(eng, st, mv);
    st = res.state;
    st.powerUsed = [1, 1];
    moves = keepMoves(res.moves);
    winner = res.winner ?? -1;
    ply++;
    log.push(`${who.trim()} ${mv.label}`);
    if (mv.kind !== 'STEP') seals[who.trim()]++;
    if (VERBOSE) console.log(`  ${String(ply).padStart(3)}. ${p === 0 ? 'Bottom' : 'Top   '} ${who} ${text}`);

    // check that both sides still agree on the board
    for (const q of [0, 1]) {
      const eP = st.pR[q] * 11 + st.pC[q];
      if (S.pos[q] !== eP || S.wl[q] !== st.seals[q]) {
        console.error(`\n[!] Game ${gi + 1}, ply ${ply}: engine and HTML bot disagree on the board (side ${q}: engine pawn ${eP} / ${st.seals[q]} walls, HTML pawn ${S.pos[q]} / ${S.wl[q]} walls).`);
        throw new Error('desync');
      }
    }
  }
  return { winner, plies: ply, log, seals };
}

// ---------- main ----------
const API = loadHtmlBot();
const eng = new Engine();
const tally = { engine: 0, html: 0, draw: 0 };
const games = [];

const FOG_ENV = Object.fromEntries(Object.entries(process.env).filter(([k]) => k.startsWith('FOG_')));
console.log(`FOG_* variables set: ${Object.keys(FOG_ENV).length ? JSON.stringify(FOG_ENV) : '(none: engine uses its default values)'}`);
console.log(`Arena: ${GAMES} games · engine ${ENGINE_MS}ms/${THREADS} threads · HTML bot ${HTML_MS}ms`);
try {
  for (let g = 0; g < GAMES; g++) {
    const engSide = g % 2; // 0 = bottom side, moves first
    if (VERBOSE) console.log(`\nGame ${g + 1}: engine moves ${engSide === 0 ? 'FIRST (bottom)' : 'SECOND (top)'}`);
    const r = await playGame(eng, API, g, engSide);
    let res;
    if (r.winner < 0) { tally.draw++; res = 'DRAW (move limit reached)'; }
    else if (r.winner === engSide) { tally.engine++; res = 'ENGINE wins'; }
    else { tally.html++; res = 'HTML BOT wins'; }
    console.log(`Game ${String(g + 1).padStart(2)}: ${res} · ${r.plies} moves · engine moves ${engSide === 0 ? 'first' : 'second'} · walls: engine ${r.seals.ENGINE}, HTML ${r.seals.HTML}  |  Engine ${tally.engine} - ${tally.html} HTML (draws ${tally.draw})`);
    games.push({ game: g + 1, engineSide: engSide, winner: r.winner, plies: r.plies, moves: r.log });
  }
} catch (e) {
  console.error('\nStopped because of an error:', e.message);
} finally {
  fs.writeFileSync(OUT_FILE, JSON.stringify({ tally, settings: { ENGINE_MS, HTML_MS, THREADS, FOG_ENV, NO_SEALS }, games }, null, 1));
  console.log(`\nRESULT: Engine ${tally.engine} · HTML bot ${tally.html} · Draws ${tally.draw}  (saved to ${OUT_FILE})`);
  eng.quit();
  setTimeout(() => process.exit(0), 400);
}
