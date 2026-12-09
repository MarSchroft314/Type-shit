const PATHWAYS = [
    { id: 'DOOR', label: 'Door (Phase Seal)' },
    { id: 'TYRANT', label: 'Tyrant (Dash 2)' },
    { id: 'ERROR', label: 'Error (Steal 2 Seals)' },
    { id: 'SUN', label: 'Sun (Burn Seal)' },
    { id: 'GIANT', label: 'Twilight Giant (4-Wall)' },
    { id: 'EMPEROR', label: 'Black Emperor (Rotate)' },
    { id: 'SPECTATOR', label: 'Spectator (Decoy)' },
    { id: 'DEATH', label: 'Death (Reclaim Seal)' },
    { id: 'JUSTICIAR', label: 'Justiciar (2-Turn Law)' },
    { id: 'CHAINED', label: 'Chained (Freeze Rival)' },
    { id: 'MOON', label: 'Moon (3×3 Fog)' },
    { id: 'MOTHER', label: 'Mother (Row Vine)' },
    { id: 'NONE', label: 'None' }
];

const state = {
    game: null,
    legalMoves: [],
    dist: [10, 10],
    winner: -1,
    history: [],      // array of { game, label }
    redoStack: [],
    movetime: 3500,
    threads: 8,
    multipv: 3,
    ponderEnabled: true,
    reqId: 0,
    analysis: null,   // latest SearchInfo
    hoveredPvIdx: -1, // -1 = show #1, >=0 = highlight hovered PV move
    hoverPreview: null,
    powerMode: null   // null | string (Pathway name)
};

// DOM refs
const el = {
    boardGrid: document.getElementById('boardGrid'),
    boardOverlay: document.getElementById('boardOverlay'),
    pathwayP0: document.getElementById('pathwayP0'),
    pathwayP1: document.getElementById('pathwayP1'),
    distP0: document.getElementById('distP0'),
    distP1: document.getElementById('distP1'),
    pipsP0: document.getElementById('pipsP0'),
    pipsP1: document.getElementById('pipsP1'),
    turnP0: document.getElementById('turnP0'),
    turnP1: document.getElementById('turnP1'),
    cardP0: document.getElementById('cardP0'),
    cardP1: document.getElementById('cardP1'),
    statusP0: document.getElementById('statusP0'),
    statusP1: document.getElementById('statusP1'),
    btnPowerP0: document.getElementById('btnPowerP0'),
    btnPowerP1: document.getElementById('btnPowerP1'),
    powerBanner: document.getElementById('powerBanner'),
    powerBannerText: document.getElementById('powerBannerText'),
    btnCancelPower: document.getElementById('btnCancelPower'),
    evalFillP1: document.getElementById('evalFillP1'),
    evalLabelTop: document.getElementById('evalLabelTop'),
    evalLabelBot: document.getElementById('evalLabelBot'),
    statEval: document.getElementById('statEval'),
    statDepth: document.getElementById('statDepth'),
    statNps: document.getElementById('statNps'),
    statNodes: document.getElementById('statNodes'),
    statusDot: document.getElementById('statusDot'),
    statusText: document.getElementById('statusText'),
    bestMoveName: document.getElementById('bestMoveName'),
    multipvList: document.getElementById('multipvList'),
    historyList: document.getElementById('historyList'),
    rulesDrawer: document.getElementById('rulesDrawer'),
    ruleChainedAll: document.getElementById('ruleChainedAll'),
    ruleGiantSeal: document.getElementById('ruleGiantSeal'),
    ruleEmperorLanes: document.getElementById('ruleEmperorLanes'),
    threadsSelect: document.getElementById('threadsSelect'),
    ponderToggle: document.getElementById('ponderToggle'),
    justiciarModal: document.getElementById('justiciarModal'),
    justiciarButtons: document.getElementById('justiciarButtons')
};

const cellEls = Array.from({ length: 11 }, () => Array(11));

function coordName(r, c) {
    return String.fromCharCode(65 + c) + String(11 - r);
}

function getRulesFromUI() {
    return {
        chainedBlocksAll: el.ruleChainedAll.checked,
        giantCostsSeal: el.ruleGiantSeal.checked,
        emperorLastTwoLanes: el.ruleEmperorLanes.checked
    };
}

function populatePathwaySelects() {
    for (const sel of [el.pathwayP0, el.pathwayP1]) {
        sel.innerHTML = '';
        for (const p of PATHWAYS) {
            const opt = document.createElement('option');
            opt.value = p.id;
            opt.textContent = p.label;
            sel.appendChild(opt);
        }
    }
}

function buildBoardGrid() {
    el.boardGrid.innerHTML = '';
    for (let gr = 0; gr < 21; gr++) {
        for (let gc = 0; gc < 21; gc++) {
            const isCellRow = gr % 2 === 0;
            const isCellCol = gc % 2 === 0;

            if (isCellRow && isCellCol) {
                const r = gr / 2;
                const c = gc / 2;
                const div = document.createElement('div');
                div.className = 'cell';
                if (r === 0) div.classList.add('goal-p0');
                if (r === 10) div.classList.add('goal-p1');

                const tag = document.createElement('span');
                tag.className = 'coord-tag';
                tag.textContent = coordName(r, c);
                div.appendChild(tag);

                div.addEventListener('click', () => onCellClick(r, c));
                div.addEventListener('mouseenter', () => onCellHover(r, c));
                div.addEventListener('mouseleave', () => clearHover());
                cellEls[r][c] = div;
                el.boardGrid.appendChild(div);
            } else if (!isCellRow && isCellCol) {
                // Horizontal groove at r = (gr - 1)/2, col = gc / 2
                const r = (gr - 1) / 2;
                const c = gc / 2;
                const div = document.createElement('div');
                div.className = 'groove h-groove interactive';
                div.addEventListener('mouseenter', () => onGrooveHover('H', r, c));
                div.addEventListener('mouseleave', () => clearHover());
                div.addEventListener('click', () => onGrooveClick('H', r, c));
                el.boardGrid.appendChild(div);
            } else if (isCellRow && !isCellCol) {
                // Vertical groove at r = gr / 2, c = (gc - 1)/2
                const r = gr / 2;
                const c = (gc - 1) / 2;
                const div = document.createElement('div');
                div.className = 'groove v-groove interactive';
                div.addEventListener('mouseenter', () => onGrooveHover('V', r, c));
                div.addEventListener('mouseleave', () => clearHover());
                div.addEventListener('click', () => onGrooveClick('V', r, c));
                el.boardGrid.appendChild(div);
            } else {
                // Intersection dot
                const r = (gr - 1) / 2;
                const c = (gc - 1) / 2;
                const div = document.createElement('div');
                div.className = 'groove junction';
                const dot = document.createElement('div');
                dot.className = 'groove-dot';
                div.appendChild(dot);
                div.addEventListener('mouseenter', () => onGrooveHover('H', r, c));
                div.addEventListener('mouseleave', () => clearHover());
                div.addEventListener('click', () => onGrooveClick('H', r, c));
                el.boardGrid.appendChild(div);
            }
        }
    }
}

async function apiPost(url, body) {
    const res = await fetch(url, {
        method: 'POST',
        headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify(body || {})
    });
    const data = await res.json();
    if (!res.ok) throw new Error(data.error || 'API error');
    return data;
}

function findLegalMove(kind, a, b) {
    return state.legalMoves.find((m) => m.kind === kind && (a === undefined || m.a === a) && (b === undefined || m.b === b));
}

function resolveGrooveMove(orient, r, c) {
    if (!state.game) return null;
    if (state.powerMode === 'GIANT') {
        if (orient === 'H') {
            for (const cc of [c, c - 1, c - 2, c - 3, Math.min(c, 7)]) {
                const mv = findLegalMove('PWR_GIANT_H', r, cc);
                if (mv) return mv;
            }
        } else {
            for (const rr of [r, r - 1, r - 2, r - 3, Math.min(r, 7)]) {
                const mv = findLegalMove('PWR_GIANT_V', rr, c);
                if (mv) return mv;
            }
        }
        return null;
    }
    if (state.powerMode === 'MOTHER') {
        if (orient === 'H') {
            return findLegalMove('PWR_MOTHER', r, c);
        }
        return null;
    }
    if (state.powerMode === 'SPECTATOR') {
        if (orient === 'H') {
            return findLegalMove('PWR_SPECTATOR_H', r, Math.min(c, 9)) || findLegalMove('PWR_SPECTATOR_H', r, Math.max(0, c - 1));
        }
        return findLegalMove('PWR_SPECTATOR_V', Math.min(r, 9), c) || findLegalMove('PWR_SPECTATOR_V', Math.max(0, r - 1), c);
    }

    // Normal 2-tile Seal
    if (orient === 'H') {
        return findLegalMove('SEAL_H', r, Math.min(c, 9)) || findLegalMove('SEAL_H', r, Math.max(0, c - 1));
    }
    return findLegalMove('SEAL_V', Math.min(r, 9), c) || findLegalMove('SEAL_V', Math.max(0, r - 1), c);
}

function onGrooveHover(orient, r, c) {
    if (state.winner !== -1) return;
    if (state.powerMode && !['GIANT', 'MOTHER', 'SPECTATOR'].includes(state.powerMode)) return;
    const mv = resolveGrooveMove(orient, r, c);
    state.hoverPreview = mv ? { kind: mv.kind, a: mv.a, b: mv.b } : null;
    renderOverlay();
}

function onGrooveClick(orient, r, c) {
    if (state.winner !== -1) return;
    if (state.powerMode && !['GIANT', 'MOTHER', 'SPECTATOR'].includes(state.powerMode)) return;
    const mv = resolveGrooveMove(orient, r, c);
    if (mv) submitMove(mv);
}

function onCellHover(r, c) {
    if (state.powerMode === 'MOON') {
        const mv = findLegalMove('PWR_MOON', r, c);
        state.hoverPreview = mv ? { kind: mv.kind, a: mv.a, b: mv.b } : null;
        renderOverlay();
    }
}

function clearHover() {
    if (state.hoverPreview) {
        state.hoverPreview = null;
        renderOverlay();
    }
}

function onCellClick(r, c) {
    if (state.winner !== -1) return;
    if (state.powerMode === 'DOOR') {
        const mv = findLegalMove('PWR_DOOR', r, c);
        if (mv) submitMove(mv);
        return;
    }
    if (state.powerMode === 'TYRANT') {
        const mv = findLegalMove('PWR_TYRANT', r, c);
        if (mv) submitMove(mv);
        return;
    }
    if (state.powerMode === 'MOON') {
        const mv = findLegalMove('PWR_MOON', r, c);
        if (mv) submitMove(mv);
        return;
    }
    if (state.powerMode) return;

    const mv = findLegalMove('STEP', r, c);
    if (mv) submitMove(mv);
}

async function submitMove(mv) {
    if (!state.game) return;
    state.powerMode = null;
    state.hoverPreview = null;
    state.redoStack = [];
    const prevSnapshot = structuredClone(state.game);

    try {
        const res = await apiPost('/api/apply', { state: state.game, move: mv.id });
        state.history.push({ game: prevSnapshot, label: mv.label, side: prevSnapshot.sideToMove });
        state.game = res.state;
        state.legalMoves = res.moves;
        state.dist = res.dist;
        state.winner = res.winner;
        state.analysis = null;
        state.hoveredPvIdx = -1;
        renderAll();
        triggerAutoSearch();
    } catch (err) {
        console.error(err);
    }
}

async function triggerAutoSearch() {
    if (!state.game || state.winner !== -1) {
        await apiPost('/api/stop', {}).catch(() => {});
        setEngineStatus('idle', state.winner !== -1 ? `Game Over — ${state.winner === 0 ? 'You Win!' : 'Rival Wins!'}` : 'Ready');
        return;
    }
    // If Rival's turn (sideToMove === 1) and Ponder is ON, ponder during Rival's turn!
    if (state.game.sideToMove === 1 && state.ponderEnabled) {
        await startPonder();
    } else {
        await startAnalyze();
    }
}

async function startAnalyze() {
    if (!state.game || state.winner !== -1) return;
    state.reqId += 1;
    const reqId = state.reqId;
    setEngineStatus('thinking', state.movetime === 0 ? 'Analyzing (∞)...' : `Analyzing (${(state.movetime / 1000).toFixed(1)}s)...`);
    await apiPost('/api/analyze', {
        state: state.game,
        movetime: state.movetime === 0 ? 600000 : state.movetime,
        multipv: state.multipv,
        threads: state.threads,
        reqId
    }).catch(console.error);
}

async function startPonder() {
    if (!state.game || state.winner !== -1) return;
    state.reqId += 1;
    const reqId = state.reqId;
    setEngineStatus('pondering', 'Pondering during rival turn...');
    await apiPost('/api/ponder', {
        state: state.game,
        multipv: state.multipv,
        threads: state.threads,
        reqId
    }).catch(console.error);
}

function setEngineStatus(mode, text) {
    el.statusDot.className = 'status-dot ' + mode;
    el.statusText.textContent = text;
}

function enterPowerMode(side) {
    if (!state.game || state.game.sideToMove !== side || state.winner !== -1) return;
    const pw = state.game.pathway[side];
    if (state.powerMode) {
        state.powerMode = null;
        renderAll();
        return;
    }

    if (pw === 'ERROR') {
        const mv = findLegalMove('PWR_ERROR');
        if (mv) submitMove(mv);
        return;
    }
    if (pw === 'CHAINED') {
        const mv = findLegalMove('PWR_CHAINED');
        if (mv) submitMove(mv);
        return;
    }
    if (pw === 'JUSTICIAR') {
        const opts = state.legalMoves.filter((m) => m.kind === 'PWR_JUSTICIAR');
        if (opts.length === 0) return;
        el.justiciarButtons.innerHTML = '';
        for (const m of opts) {
            const btn = document.createElement('button');
            btn.className = 'btn-primary';
            btn.textContent = m.label;
            btn.addEventListener('click', () => {
                el.justiciarModal.classList.add('hidden');
                submitMove(m);
            });
            el.justiciarButtons.appendChild(btn);
        }
        el.justiciarModal.classList.remove('hidden');
        return;
    }

    state.powerMode = pw;
    renderAll();
}

function renderAll() {
    if (!state.game) return;
    const g = state.game;

    // Player cards
    el.pathwayP0.value = g.pathway[0];
    el.pathwayP1.value = g.pathway[1];
    el.distP0.textContent = `${state.dist[0]} to go`;
    el.distP1.textContent = `${state.dist[1]} to go`;

    el.turnP0.classList.toggle('hidden', g.sideToMove !== 0 || state.winner !== -1);
    el.turnP1.classList.toggle('hidden', g.sideToMove !== 1 || state.winner !== -1);
    el.cardP0.classList.toggle('active-turn', g.sideToMove === 0 && state.winner === -1);
    el.cardP1.classList.toggle('active-turn', g.sideToMove === 1 && state.winner === -1);

    renderPips(el.pipsP0, g.seals[0], 'p0');
    renderPips(el.pipsP1, g.seals[1], 'p1');

    const renderStatusBadge = (badgeEl, p) => {
        const parts = [];
        if (g.chainedTurns[p] > 0) parts.push('CHAINED');
        if (g.lawTurns[p] > 0) parts.push(`${g.lawType[p]} (${g.lawTurns[p]}t)`);
        if (parts.length) {
            badgeEl.textContent = parts.join(' · ');
            badgeEl.classList.remove('hidden');
        } else {
            badgeEl.classList.add('hidden');
        }
    };
    renderStatusBadge(el.statusP0, 0);
    renderStatusBadge(el.statusP1, 1);

    const hasPowerMove = (p) =>
        g.sideToMove === p &&
        g.powerUsed[p] === 0 &&
        g.pathway[p] !== 'NONE' &&
        state.legalMoves.some((m) => m.kind.startsWith('PWR_'));

    el.btnPowerP0.disabled = !hasPowerMove(0);
    el.btnPowerP1.disabled = !hasPowerMove(1);
    el.btnPowerP0.textContent = g.powerUsed[0] ? 'Power Used' : `${g.pathway[0]} Power`;
    el.btnPowerP1.textContent = g.powerUsed[1] ? 'Power Used' : `${g.pathway[1]} Power`;
    el.btnPowerP0.classList.toggle('targeting', state.powerMode && g.sideToMove === 0);
    el.btnPowerP1.classList.toggle('targeting', state.powerMode && g.sideToMove === 1);

    // Power banner
    if (state.powerMode) {
        const hints = {
            DOOR: 'Door: Click a purple-highlighted tile across a Seal (not last 2 lanes)',
            TYRANT: 'Tyrant: Click a purple-highlighted 2-tile straight dash destination',
            SUN: 'Sun: Click any Seal on the board to burn it away',
            DEATH: 'Death: Click one of your own 2-tile Seals to reclaim it',
            EMPEROR: 'Emperor: Click a rotatable 2-tile Seal on the board',
            GIANT: 'Twilight Giant: Hover any groove for a 4-tile wall and click to place',
            SPECTATOR: 'Spectator: Click any groove to lay a hollow decoy Seal',
            MOON: 'Moon: Click an interior tile (B2–J10) to place a 3×3 fog patch',
            MOTHER: 'Mother: Hover any row groove (gap at cursor) and click to place vine'
        };
        el.powerBannerText.textContent = hints[state.powerMode] || `Targeting ${state.powerMode}`;
        el.powerBanner.classList.remove('hidden');
    } else {
        el.powerBanner.classList.add('hidden');
    }

    // Cells & Pawns
    const legalStepSet = new Set();
    const legalPowerCellSet = new Set();
    for (const m of state.legalMoves) {
        if (!state.powerMode && m.kind === 'STEP') legalStepSet.add(`${m.a},${m.b}`);
        if (state.powerMode === 'DOOR' && m.kind === 'PWR_DOOR') legalPowerCellSet.add(`${m.a},${m.b}`);
        if (state.powerMode === 'TYRANT' && m.kind === 'PWR_TYRANT') legalPowerCellSet.add(`${m.a},${m.b}`);
        if (state.powerMode === 'MOON' && m.kind === 'PWR_MOON') legalPowerCellSet.add(`${m.a},${m.b}`);
    }

    const inFog = (r, c) => g.fogs.some((f) => f.active && Math.abs(f.r - r) <= 1 && Math.abs(f.c - c) <= 1);

    for (let r = 0; r < 11; r++) {
        for (let c = 0; c < 11; c++) {
            const cell = cellEls[r][c];
            const tag = cell.querySelector('.coord-tag');
            cell.innerHTML = '';
            if (tag) cell.appendChild(tag);

            cell.classList.toggle('legal-step', legalStepSet.has(`${r},${c}`));
            cell.classList.toggle('legal-power-cell', legalPowerCellSet.has(`${r},${c}`));
            cell.classList.toggle('in-fog', inFog(r, c));

            if (g.pR[0] === r && g.pC[0] === c) {
                const p = document.createElement('div');
                p.className = 'pawn p0';
                cell.appendChild(p);
            }
            if (g.pR[1] === r && g.pC[1] === c) {
                const p = document.createElement('div');
                p.className = 'pawn p1';
                cell.appendChild(p);
            }
        }
    }

    // If PASS is the only move, show hint in bestMoveName or auto banner
    if (state.legalMoves.length === 1 && state.legalMoves[0].kind === 'PASS') {
        el.powerBannerText.textContent = 'Locked by Law/Chain — only Pass is legal (click Apply or Space)';
        el.powerBanner.classList.remove('hidden');
    }

    renderHistory();
    renderOverlay();
}

function renderPips(container, count, cls) {
    container.innerHTML = '';
    const total = Math.max(12, count);
    for (let i = 0; i < total; i++) {
        const d = document.createElement('div');
        d.className = 'pip' + (i < count ? ` filled ${cls}` : '');
        container.appendChild(d);
    }
}

function sealRect(shape, r, c) {
    if (shape === 'SEAL_H' || shape === 'DECOY_H') {
        return { x: c * 50, y: r * 50 + 41, w: 90, h: 8 };
    }
    if (shape === 'SEAL_V' || shape === 'DECOY_V') {
        return { x: c * 50 + 41, y: r * 50, w: 8, h: 90 };
    }
    if (shape === 'GIANT_H') {
        return { x: c * 50, y: r * 50 + 41, w: 190, h: 8 };
    }
    if (shape === 'GIANT_V') {
        return { x: c * 50 + 41, y: r * 50, w: 8, h: 190 };
    }
    return null;
}

function svgEl(tag, attrs = {}) {
    const node = document.createElementNS('http://www.w3.org/2000/svg', tag);
    for (const [k, v] of Object.entries(attrs)) node.setAttribute(k, String(v));
    return node;
}

function renderOverlay() {
    const svg = el.boardOverlay;
    svg.innerHTML = '';
    if (!state.game) return;
    const g = state.game;

    // 1. Active Mother Vines
    for (let i = 0; i < 2; i++) {
        const v = g.vines[i];
        if (!v.active) continue;
        for (let c = 0; c < 11; c++) {
            if (c === v.gap) continue;
            svg.appendChild(svgEl('rect', {
                x: c * 50 + 1,
                y: v.r * 50 + 42,
                width: 38,
                height: 6,
                rx: 3,
                fill: '#10b981',
                opacity: 0.9
            }));
        }
    }

    // 2. Active Moon Fogs
    for (let i = 0; i < 2; i++) {
        const f = g.fogs[i];
        if (!f.active) continue;
        svg.appendChild(svgEl('rect', {
            x: (f.c - 1) * 50,
            y: (f.r - 1) * 50,
            width: 140,
            height: 140,
            rx: 8,
            fill: 'rgba(168, 85, 247, 0.14)',
            stroke: '#a855f7',
            'stroke-width': 2,
            'stroke-dasharray': '6 4'
        }));
    }

    // 3. Placed Seals (clickable when in SUN/DEATH/EMPEROR mode or right-click Decoy toggle)
    const clickableSealMap = new Map();
    if (state.powerMode === 'SUN' || state.powerMode === 'DEATH' || state.powerMode === 'EMPEROR') {
        const wantKind = `PWR_${state.powerMode}`;
        for (const m of state.legalMoves) {
            if (m.kind === wantKind) clickableSealMap.set(m.a, m);
        }
    }

    g.sealList.forEach((se, idx) => {
        if (!se.active) return;
        const rect = sealRect(se.shape, se.r, se.c);
        if (!rect) return;
        const isDecoy = se.shape.startsWith('DECOY');
        const isGiant = se.shape.startsWith('GIANT');
        const targetMv = clickableSealMap.get(idx);

        let fill = se.owner === 0 ? '#eab308' : '#e11d48';
        if (isGiant) fill = '#f59e0b';
        if (isDecoy) fill = 'rgba(168, 85, 247, 0.45)';

        const rEl = svgEl('rect', {
            x: rect.x,
            y: rect.y,
            width: rect.w,
            height: rect.h,
            rx: 4,
            fill,
            stroke: targetMv ? '#ffffff' : (isDecoy ? '#d8b4fe' : '#111'),
            'stroke-width': targetMv ? 2.5 : 1,
            'stroke-dasharray': isDecoy ? '5 3' : 'none',
            style: targetMv ? 'pointer-events:auto; cursor:pointer;' : 'pointer-events:auto; cursor:context-menu;'
        });

        if (targetMv) {
            rEl.addEventListener('click', (ev) => {
                ev.stopPropagation();
                submitMove(targetMv);
            });
        }
        rEl.addEventListener('contextmenu', async (ev) => {
            ev.preventDefault();
            ev.stopPropagation();
            // Toggle suspected decoy -> inactive (faded) or active
            const nextState = structuredClone(state.game);
            nextState.sealList[idx].active = !nextState.sealList[idx].active;
            state.game = nextState;
            const res = await apiPost('/api/legal', { state: state.game });
            state.legalMoves = res.moves;
            state.dist = res.dist;
            state.winner = res.winner;
            renderAll();
            triggerAutoSearch();
        });
        svg.appendChild(rEl);
    });

    // 4. Hover Preview
    if (state.hoverPreview) {
        drawSuggestedMove(svg, state.hoverPreview, 'rgba(255,255,255,0.65)', true);
    }

    // 5. Engine Recommended Move Overlay
    if (state.analysis && state.analysis.lines && state.analysis.lines.length > 0 && !state.powerMode) {
        const idx = state.hoveredPvIdx >= 0 && state.hoveredPvIdx < state.analysis.lines.length ? state.hoveredPvIdx : 0;
        const line = state.analysis.lines[idx];
        const color = idx === 0 ? '#22d3ee' : '#a78bfa';
        drawSuggestedMove(svg, { kind: line.kind, a: line.a, b: line.b }, color, false);
    }
}

function drawSuggestedMove(svg, mv, color, isPreview) {
    const g = state.game;
    if (!mv) return;
    if (mv.kind === 'STEP' || mv.kind === 'PWR_DOOR' || mv.kind === 'PWR_TYRANT') {
        const side = g.sideToMove;
        const x1 = g.pC[side] * 50 + 20;
        const y1 = g.pR[side] * 50 + 20;
        const x2 = mv.b * 50 + 20;
        const y2 = mv.a * 50 + 20;

        const defs = svgEl('defs');
        const marker = svgEl('marker', {
            id: 'arrowHead',
            markerWidth: 6,
            markerHeight: 6,
            refX: 4,
            refY: 3,
            orient: 'auto'
        });
        marker.appendChild(svgEl('path', { d: 'M0,0 L6,3 L0,6 Z', fill: color }));
        defs.appendChild(marker);
        svg.appendChild(defs);

        svg.appendChild(svgEl('line', {
            x1, y1, x2, y2,
            stroke: color,
            'stroke-width': 6,
            'stroke-linecap': 'round',
            opacity: 0.9,
            'marker-end': 'url(#arrowHead)'
        }));
        svg.appendChild(svgEl('circle', {
            cx: x2, cy: y2, r: 14,
            fill: 'none',
            stroke: color,
            'stroke-width': 3,
            opacity: 0.9
        }));
        return;
    }

    const shapeMap = {
        SEAL_H: 'SEAL_H',
        SEAL_V: 'SEAL_V',
        PWR_GIANT_H: 'GIANT_H',
        PWR_GIANT_V: 'GIANT_V',
        PWR_SPECTATOR_H: 'DECOY_H',
        PWR_SPECTATOR_V: 'DECOY_V'
    };
    if (shapeMap[mv.kind]) {
        const rect = sealRect(shapeMap[mv.kind], mv.a, mv.b);
        if (rect) {
            svg.appendChild(svgEl('rect', {
                x: rect.x - 1,
                y: rect.y - 1,
                width: rect.w + 2,
                height: rect.h + 2,
                rx: 4,
                fill: isPreview ? 'rgba(255,255,255,0.3)' : 'rgba(34, 211, 238, 0.35)',
                stroke: color,
                'stroke-width': 2.5
            }));
        }
        return;
    }

    if (mv.kind === 'PWR_MOTHER') {
        for (let c = 0; c < 11; c++) {
            if (c === mv.b) continue;
            svg.appendChild(svgEl('rect', {
                x: c * 50 + 1,
                y: mv.a * 50 + 42,
                width: 38,
                height: 6,
                rx: 3,
                fill: color,
                opacity: 0.75
            }));
        }
        return;
    }

    if (mv.kind === 'PWR_MOON') {
        svg.appendChild(svgEl('rect', {
            x: (mv.b - 1) * 50,
            y: (mv.a - 1) * 50,
            width: 140,
            height: 140,
            rx: 8,
            fill: 'rgba(168, 85, 247, 0.22)',
            stroke: color,
            'stroke-width': 2.5
        }));
        return;
    }

    if (mv.kind === 'PWR_SUN' || mv.kind === 'PWR_DEATH' || mv.kind === 'PWR_EMPEROR') {
        const se = g.sealList[mv.a];
        if (se) {
            const rect = sealRect(se.shape, se.r, se.c);
            if (rect) {
                svg.appendChild(svgEl('rect', {
                    x: rect.x - 2,
                    y: rect.y - 2,
                    width: rect.w + 4,
                    height: rect.h + 4,
                    rx: 5,
                    fill: 'none',
                    stroke: color,
                    'stroke-width': 3
                }));
            }
        }
    }
}

function formatScore(p0Score, isWin, p0WinIn) {
    if (isWin) {
        return p0WinIn > 0 ? `Win in ${p0WinIn}` : `Loss in ${Math.abs(p0WinIn)}`;
    }
    const v = (p0Score / 100).toFixed(2);
    return p0Score >= 0 ? `+${v}` : v;
}

function updateAnalysisUI(msg) {
    state.analysis = msg;
    if (!msg.lines || msg.lines.length === 0) return;

    const top = msg.lines[0];
    const evalStr = formatScore(top.p0Score, top.isWin, top.p0WinIn);

    el.statEval.textContent = evalStr;
    el.statDepth.textContent = `d${msg.depth}`;
    el.statNps.textContent = msg.nps >= 1000000
        ? `${(msg.nps / 1000000).toFixed(2)}M/s`
        : `${Math.round(msg.nps / 1000)}k/s`;
    el.statNodes.textContent = `${(msg.nodes / 1000).toFixed(0)}k · ${(msg.timeMs / 1000).toFixed(2)}s`;

    // Eval bar (sigmoid clamp from P0's perspective)
    let p0Pct = 50;
    if (top.isWin) {
        p0Pct = top.p0WinIn > 0 ? 98 : 2;
    } else {
        const pawns = top.p0Score / 100;
        p0Pct = Math.max(4, Math.min(96, 50 + 46 * Math.tanh(pawns / 3.5)));
    }
    el.evalFillP1.style.height = `${(100 - p0Pct).toFixed(1)}%`;
    el.evalLabelBot.textContent = top.p0Score >= 0 ? evalStr : '';
    el.evalLabelTop.textContent = top.p0Score < 0 ? evalStr : '';

    el.bestMoveName.textContent = top.label;

    // Multi-PV
    el.multipvList.innerHTML = '';
    msg.lines.forEach((line, i) => {
        const row = document.createElement('div');
        row.className = 'pv-row';
        const scoreText = formatScore(line.p0Score, line.isWin, line.p0WinIn);
        const cls = line.p0Score >= 0 ? 'pos' : 'neg';
        const seq = line.pv.map((p) => p.label).join(' → ');
        row.innerHTML = `
            <div class="pv-top">
                <span class="pv-rank">#${line.rank}</span>
                <span class="pv-score ${cls}">${scoreText}</span>
                <span>${line.label}</span>
            </div>
            <div class="pv-line-seq">${seq}</div>
        `;
        row.addEventListener('mouseenter', () => {
            state.hoveredPvIdx = i;
            renderOverlay();
        });
        row.addEventListener('mouseleave', () => {
            state.hoveredPvIdx = -1;
            renderOverlay();
        });
        row.addEventListener('click', () => {
            const mv = state.legalMoves.find((m) => m.id === line.move);
            if (mv) submitMove(mv);
        });
        el.multipvList.appendChild(row);
    });

    if (msg.type === 'bestmove') {
        setEngineStatus('idle', `Done · Depth ${msg.depth} (${(msg.timeMs / 1000).toFixed(2)}s)`);
    }
    renderOverlay();
}

function renderHistory() {
    el.historyList.innerHTML = '';
    if (state.history.length === 0) {
        el.historyList.innerHTML = '<div class="empty-hint">No moves yet.</div>';
        return;
    }
    state.history.forEach((h, i) => {
        const div = document.createElement('div');
        div.className = 'hist-item';
        const who = h.side === 0 ? 'You' : 'Rival';
        div.innerHTML = `<span>#${i + 1} · ${who}</span><strong>${h.label}</strong>`;
        el.historyList.appendChild(div);
    });
    el.historyList.scrollTop = el.historyList.scrollHeight;
}

async function applyBestMove() {
    if (!state.analysis || !state.analysis.lines || state.analysis.lines.length === 0) return;
    const bestId = state.analysis.lines[0].move;
    const mv = state.legalMoves.find((m) => m.id === bestId);
    if (mv) await submitMove(mv);
}

async function undoMove() {
    if (state.history.length === 0) return;
    const prev = state.history.pop();
    state.redoStack.push({ game: structuredClone(state.game) });
    state.game = prev.game;
    state.powerMode = null;
    state.analysis = null;
    const res = await apiPost('/api/legal', { state: state.game });
    state.legalMoves = res.moves;
    state.dist = res.dist;
    state.winner = res.winner;
    renderAll();
    triggerAutoSearch();
}

async function redoMove() {
    if (state.redoStack.length === 0) return;
    const nxt = state.redoStack.pop();
    state.history.push({ game: structuredClone(state.game), label: 'Redo', side: state.game.sideToMove });
    state.game = nxt.game;
    state.powerMode = null;
    state.analysis = null;
    const res = await apiPost('/api/legal', { state: state.game });
    state.legalMoves = res.moves;
    state.dist = res.dist;
    state.winner = res.winner;
    renderAll();
    triggerAutoSearch();
}

async function newMatch(firstTurn = 0) {
    state.history = [];
    state.redoStack = [];
    state.powerMode = null;
    state.analysis = null;
    const res = await apiPost('/api/init', {
        p0Pathway: el.pathwayP0.value || 'DOOR',
        p1Pathway: el.pathwayP1.value || 'DOOR',
        firstTurn,
        rules: getRulesFromUI()
    });
    state.game = res.state;
    state.legalMoves = res.moves;
    state.dist = res.dist;
    state.winner = res.winner;
    renderAll();
    triggerAutoSearch();
}

async function updatePathwayOrRule() {
    if (!state.game) return;
    state.game.pathway = [el.pathwayP0.value, el.pathwayP1.value];
    state.game.rules = getRulesFromUI();
    state.powerMode = null;
    const res = await apiPost('/api/legal', { state: state.game });
    state.legalMoves = res.moves;
    state.dist = res.dist;
    state.winner = res.winner;
    renderAll();
    triggerAutoSearch();
}

function connectSSE() {
    const es = new EventSource('/api/events');
    es.onmessage = (ev) => {
        try {
            const msg = JSON.parse(ev.data);
            if (msg.reqId && msg.reqId !== state.reqId) return;
            updateAnalysisUI(msg);
        } catch {
            // ignore heartbeats
        }
    };
}

function bindEvents() {
    document.querySelectorAll('#timePresets .btn-chip').forEach((btn) => {
        btn.addEventListener('click', () => {
            document.querySelectorAll('#timePresets .btn-chip').forEach((b) => b.classList.remove('active'));
            btn.classList.add('active');
            state.movetime = Number(btn.dataset.ms);
            startAnalyze();
        });
    });

    el.threadsSelect.addEventListener('change', () => {
        state.threads = Number(el.threadsSelect.value);
        triggerAutoSearch();
    });

    el.ponderToggle.addEventListener('change', () => {
        state.ponderEnabled = el.ponderToggle.checked;
        triggerAutoSearch();
    });

    document.getElementById('btnRulesToggle').addEventListener('click', () => {
        el.rulesDrawer.classList.toggle('hidden');
    });
    document.getElementById('btnNewMatch').addEventListener('click', () => newMatch(0));
    document.getElementById('btnSwapTurn').addEventListener('click', async () => {
        if (!state.game) return;
        state.game.sideToMove = state.game.sideToMove === 0 ? 1 : 0;
        const res = await apiPost('/api/legal', { state: state.game });
        state.legalMoves = res.moves;
        state.dist = res.dist;
        state.winner = res.winner;
        renderAll();
        triggerAutoSearch();
    });

    el.pathwayP0.addEventListener('change', updatePathwayOrRule);
    el.pathwayP1.addEventListener('change', updatePathwayOrRule);
    el.ruleChainedAll.addEventListener('change', updatePathwayOrRule);
    el.ruleGiantSeal.addEventListener('change', updatePathwayOrRule);
    el.ruleEmperorLanes.addEventListener('change', updatePathwayOrRule);

    el.btnPowerP0.addEventListener('click', () => enterPowerMode(0));
    el.btnPowerP1.addEventListener('click', () => enterPowerMode(1));
    el.btnCancelPower.addEventListener('click', () => {
        state.powerMode = null;
        renderAll();
    });
    document.getElementById('btnCloseJusticiar').addEventListener('click', () => {
        el.justiciarModal.classList.add('hidden');
    });

    document.getElementById('btnAnalyze').addEventListener('click', () => startAnalyze());
    document.getElementById('btnStop').addEventListener('click', async () => {
        await apiPost('/api/stop', {});
        setEngineStatus('idle', 'Stopped');
    });
    document.getElementById('btnApplyBest').addEventListener('click', applyBestMove);
    document.getElementById('btnUndo').addEventListener('click', undoMove);
    document.getElementById('btnRedo').addEventListener('click', redoMove);

    window.addEventListener('keydown', (e) => {
        if (['SELECT', 'INPUT'].includes(document.activeElement?.tagName)) return;
        if (e.code === 'Space') {
            e.preventDefault();
            applyBestMove();
        } else if (e.key === 'z' || e.key === 'Z') {
            undoMove();
        } else if (e.key === 'y' || e.key === 'Y') {
            redoMove();
        } else if (e.key === 'r' || e.key === 'R') {
            startAnalyze();
        } else if (e.key === 'Escape') {
            state.powerMode = null;
            el.justiciarModal.classList.add('hidden');
            renderAll();
        }
    });
}

(async function init() {
    populatePathwaySelects();
    buildBoardGrid();
    bindEvents();
    connectSSE();
    await newMatch(0);
})();
