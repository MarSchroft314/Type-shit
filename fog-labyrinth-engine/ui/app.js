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
    paths: [[], []],
    winner: -1,
    // Timeline: [{ game, dist, paths, moves, winner, label, side, moveId }]
    timeline: [],
    cursor: -1,
    pov: 0,                  // 0 = User POV (You bottom), 1 = Enemy POV (Rival bottom)
    controlMode: 'mirror',   // 'mirror' | 'threat' | 'spar'
    spiritVision: true,
    movetime: 3500,
    threads: 8,
    multipv: 3,
    ponderEnabled: true,
    reqId: 0,
    analysis: null,
    hoveredPvIdx: -1,
    hoverPreview: null,
    hoverDetour: null,       // { delta:[d0,d1], paths:[[],[]] }
    previewCache: new Map(), // key: ply+"|"+moveId -> preview response
    powerMode: null,
    pvPreview: null,         // { game, dist, paths, plyCount, movesToCommit }
    editMode: false,
    editTool: 'pawn0',
    sparAutoAppliedReqId: 0
};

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
    labelP0: document.getElementById('labelP0'),
    labelP1: document.getElementById('labelP1'),
    statusP0: document.getElementById('statusP0'),
    statusP1: document.getElementById('statusP1'),
    btnPowerP0: document.getElementById('btnPowerP0'),
    btnPowerP1: document.getElementById('btnPowerP1'),
    powerBanner: document.getElementById('powerBanner'),
    powerBannerText: document.getElementById('powerBannerText'),
    btnCommitPvPreview: document.getElementById('btnCommitPvPreview'),
    btnCancelPower: document.getElementById('btnCancelPower'),
    turnControlStrip: document.getElementById('turnControlStrip'),
    turnControlText: document.getElementById('turnControlText'),
    detourBadge: document.getElementById('detourBadge'),
    evalBar: document.getElementById('evalBar'),
    evalFillTop: document.getElementById('evalFillTop'),
    evalLabelTop: document.getElementById('evalLabelTop'),
    evalLabelBot: document.getElementById('evalLabelBot'),
    statEval: document.getElementById('statEval'),
    statDepth: document.getElementById('statDepth'),
    statNps: document.getElementById('statNps'),
    statNodes: document.getElementById('statNodes'),
    statusDot: document.getElementById('statusDot'),
    statusText: document.getElementById('statusText'),
    bestTag: document.getElementById('bestTag'),
    bestMoveName: document.getElementById('bestMoveName'),
    multipvList: document.getElementById('multipvList'),
    historyList: document.getElementById('historyList'),
    rulesDrawer: document.getElementById('rulesDrawer'),
    editorDrawer: document.getElementById('editorDrawer'),
    editSeals0: document.getElementById('editSeals0'),
    editSeals1: document.getElementById('editSeals1'),
    editUsed0: document.getElementById('editUsed0'),
    editUsed1: document.getElementById('editUsed1'),
    editSideToMove: document.getElementById('editSideToMove'),
    ruleChainedAll: document.getElementById('ruleChainedAll'),
    ruleGiantSeal: document.getElementById('ruleGiantSeal'),
    ruleEmperorLanes: document.getElementById('ruleEmperorLanes'),
    threadsSelect: document.getElementById('threadsSelect'),
    ponderToggle: document.getElementById('ponderToggle'),
    btnFlipPov: document.getElementById('btnFlipPov'),
    btnSpiritVision: document.getElementById('btnSpiritVision'),
    btnEditBoard: document.getElementById('btnEditBoard'),
    justiciarModal: document.getElementById('justiciarModal'),
    justiciarButtons: document.getElementById('justiciarButtons'),
    matchModal: document.getElementById('matchModal'),
    matchTextarea: document.getElementById('matchTextarea'),
    matchError: document.getElementById('matchError')
};

const cellEls = Array.from({ length: 11 }, () => Array(11));

function coordName(r, c) {
    return String.fromCharCode(65 + c) + String(11 - r);
}

// POV coordinate transforms (180-degree rotation when state.pov === 1)
function toViewCell(r, c) {
    return state.pov === 1 ? { vr: 10 - r, vc: 10 - c } : { vr: r, vc: c };
}
function fromViewCell(vr, vc) {
    return state.pov === 1 ? { r: 10 - vr, c: 10 - vc } : { r: vr, c: vc };
}
function toViewSeal(shape, r, c) {
    if (state.pov === 0) return { r, c };
    if (shape === 'SEAL_H' || shape === 'DECOY_H' || shape === 'SEAL_V' || shape === 'DECOY_V') {
        return { r: 9 - r, c: 9 - c };
    }
    if (shape === 'GIANT_H') return { r: 9 - r, c: 7 - c };
    if (shape === 'GIANT_V') return { r: 7 - r, c: 9 - c };
    return { r, c };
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
                const vr = gr / 2;
                const vc = gc / 2;
                const div = document.createElement('div');
                div.className = 'cell';
                const tag = document.createElement('span');
                tag.className = 'coord-tag';
                div.appendChild(tag);

                div.addEventListener('click', () => onViewCellClick(vr, vc));
                div.addEventListener('mouseenter', () => onViewCellHover(vr, vc));
                div.addEventListener('mouseleave', () => clearHover());
                cellEls[vr][vc] = div;
                el.boardGrid.appendChild(div);
            } else if (!isCellRow && isCellCol) {
                const vr = (gr - 1) / 2;
                const vc = gc / 2;
                const div = document.createElement('div');
                div.className = 'groove h-groove interactive';
                div.addEventListener('mouseenter', () => onViewGrooveHover('H', vr, vc));
                div.addEventListener('mouseleave', () => clearHover());
                div.addEventListener('click', () => onViewGrooveClick('H', vr, vc));
                el.boardGrid.appendChild(div);
            } else if (isCellRow && !isCellCol) {
                const vr = gr / 2;
                const vc = (gc - 1) / 2;
                const div = document.createElement('div');
                div.className = 'groove v-groove interactive';
                div.addEventListener('mouseenter', () => onViewGrooveHover('V', vr, vc));
                div.addEventListener('mouseleave', () => clearHover());
                div.addEventListener('click', () => onViewGrooveClick('V', vr, vc));
                el.boardGrid.appendChild(div);
            } else {
                const vr = (gr - 1) / 2;
                const vc = (gc - 1) / 2;
                const div = document.createElement('div');
                div.className = 'groove junction';
                const dot = document.createElement('div');
                dot.className = 'groove-dot';
                div.appendChild(dot);
                div.addEventListener('mouseenter', () => onViewGrooveHover('H', vr, vc));
                div.addEventListener('mouseleave', () => clearHover());
                div.addEventListener('click', () => onViewGrooveClick('H', vr, vc));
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

function resolveViewGrooveMove(orient, vr, vc) {
    if (!state.game) return null;
    const isFlip = state.pov === 1;

    if (state.powerMode === 'GIANT') {
        if (orient === 'H') {
            const canonR = isFlip ? 9 - vr : vr;
            const baseC = isFlip ? 10 - vc : vc;
            for (const cc of [baseC, baseC - 1, baseC - 2, baseC - 3, Math.max(0, Math.min(baseC, 7))]) {
                const mv = findLegalMove('PWR_GIANT_H', canonR, cc);
                if (mv) return mv;
            }
        } else {
            const canonC = isFlip ? 9 - vc : vc;
            const baseR = isFlip ? 10 - vr : vr;
            for (const rr of [baseR, baseR - 1, baseR - 2, baseR - 3, Math.max(0, Math.min(baseR, 7))]) {
                const mv = findLegalMove('PWR_GIANT_V', rr, canonC);
                if (mv) return mv;
            }
        }
        return null;
    }

    if (state.powerMode === 'MOTHER') {
        if (orient !== 'H') return null;
        const canonR = isFlip ? 9 - vr : vr;
        const canonGap = isFlip ? 10 - vc : vc;
        return findLegalMove('PWR_MOTHER', canonR, canonGap);
    }

    if (state.powerMode === 'SPECTATOR') {
        if (orient === 'H') {
            const canonR = isFlip ? 9 - vr : vr;
            const c1 = isFlip ? 9 - vc : Math.min(vc, 9);
            const c2 = isFlip ? 10 - vc : Math.max(0, vc - 1);
            return findLegalMove('PWR_SPECTATOR_H', canonR, c1) || findLegalMove('PWR_SPECTATOR_H', canonR, c2);
        }
        const canonC = isFlip ? 9 - vc : vc;
        const r1 = isFlip ? 9 - vr : Math.min(vr, 9);
        const r2 = isFlip ? 10 - vr : Math.max(0, vr - 1);
        return findLegalMove('PWR_SPECTATOR_V', r1, canonC) || findLegalMove('PWR_SPECTATOR_V', r2, canonC);
    }

    // Normal 2-tile Seal
    if (orient === 'H') {
        const canonR = isFlip ? 9 - vr : vr;
        const c1 = isFlip ? 9 - vc : Math.min(vc, 9);
        const c2 = isFlip ? 10 - vc : Math.max(0, vc - 1);
        return findLegalMove('SEAL_H', canonR, c1) || findLegalMove('SEAL_H', canonR, c2);
    }
    const canonC = isFlip ? 9 - vc : vc;
    const r1 = isFlip ? 9 - vr : Math.min(vr, 9);
    const r2 = isFlip ? 10 - vr : Math.max(0, vr - 1);
    return findLegalMove('SEAL_V', r1, canonC) || findLegalMove('SEAL_V', r2, canonC);
}

async function onViewGrooveHover(orient, vr, vc) {
    if (!state.game) return;
    if (state.editMode) {
        const isFlip = state.pov === 1;
        if (state.editTool === 'sealH' && orient === 'H') {
            const r = isFlip ? 9 - vr : vr;
            const c = Math.max(0, Math.min(9, isFlip ? 9 - vc : vc));
            state.hoverPreview = { kind: 'SEAL_H', a: r, b: c };
            renderOverlay();
        } else if (state.editTool === 'sealV' && orient === 'V') {
            const c = isFlip ? 9 - vc : vc;
            const r = Math.max(0, Math.min(9, isFlip ? 9 - vr : vr));
            state.hoverPreview = { kind: 'SEAL_V', a: r, b: c };
            renderOverlay();
        }
        return;
    }
    if (state.winner !== -1 || state.pvPreview) return;
    if (state.powerMode && !['GIANT', 'MOTHER', 'SPECTATOR'].includes(state.powerMode)) return;

    const mv = resolveViewGrooveMove(orient, vr, vc);
    state.hoverPreview = mv ? { kind: mv.kind, a: mv.a, b: mv.b, id: mv.id } : null;
    state.hoverDetour = null;

    if (mv && state.spiritVision && (mv.kind === 'SEAL_H' || mv.kind === 'SEAL_V' || mv.kind.startsWith('PWR_GIANT') || mv.kind === 'PWR_MOTHER')) {
        const key = `${state.game.plyCount}|${mv.id}`;
        if (state.previewCache.has(key)) {
            state.hoverDetour = state.previewCache.get(key);
            updateDetourBadge();
            renderOverlay();
        } else {
            renderOverlay();
            try {
                const res = await apiPost('/api/preview', { state: state.game, move: mv.id });
                state.previewCache.set(key, res);
                if (state.hoverPreview && state.hoverPreview.id === mv.id) {
                    state.hoverDetour = res;
                    updateDetourBadge();
                    renderOverlay();
                }
            } catch {
                // ignore preview errors
            }
            return;
        }
    } else {
        updateDetourBadge();
        renderOverlay();
    }
}

function updateDetourBadge() {
    if (!state.hoverDetour) {
        el.detourBadge.classList.add('hidden');
        return;
    }
    const [d0, d1] = state.hoverDetour.delta;
    const fmt = (n) => (n > 0 ? `+${n}` : `${n}`);
    el.detourBadge.textContent = `Detour: You ${fmt(d0)} · Rival ${fmt(d1)}`;
    el.detourBadge.classList.remove('hidden');
}

function onViewGrooveClick(orient, vr, vc) {
    if (!state.game) return;
    if (state.editMode) {
        handleEditorGrooveClick(orient, vr, vc);
        return;
    }
    if (state.winner !== -1 || state.pvPreview) return;
    if (state.controlMode === 'spar' && state.game.sideToMove !== state.pov) return;
    if (state.powerMode && !['GIANT', 'MOTHER', 'SPECTATOR'].includes(state.powerMode)) return;
    const mv = resolveViewGrooveMove(orient, vr, vc);
    if (mv) submitMove(mv);
}

function onViewCellHover(vr, vc) {
    if (state.editMode || state.pvPreview) return;
    if (state.powerMode === 'MOON') {
        const { r, c } = fromViewCell(vr, vc);
        const mv = findLegalMove('PWR_MOON', r, c);
        state.hoverPreview = mv ? { kind: mv.kind, a: mv.a, b: mv.b } : null;
        renderOverlay();
    }
}

function clearHover() {
    if (state.hoverPreview || state.hoverDetour) {
        state.hoverPreview = null;
        state.hoverDetour = null;
        updateDetourBadge();
        renderOverlay();
    }
}

function onViewCellClick(vr, vc) {
    const { r, c } = fromViewCell(vr, vc);
    if (!state.game) return;
    if (state.editMode) {
        handleEditorCellClick(r, c);
        return;
    }
    if (state.winner !== -1 || state.pvPreview) return;
    if (state.controlMode === 'spar' && state.game.sideToMove !== state.pov) return;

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

function handleEditorCellClick(r, c) {
    if (state.editTool === 'pawn0') {
        if (state.game.pR[1] === r && state.game.pC[1] === c) return;
        state.game.pR[0] = r;
        state.game.pC[0] = c;
        renderAll();
    } else if (state.editTool === 'pawn1') {
        if (state.game.pR[0] === r && state.game.pC[0] === c) return;
        state.game.pR[1] = r;
        state.game.pC[1] = c;
        renderAll();
    }
}

function handleEditorGrooveClick(orient, vr, vc) {
    const isFlip = state.pov === 1;
    if (state.editTool !== 'sealH' && state.editTool !== 'sealV') return;
    const shape = state.editTool === 'sealH' ? 'SEAL_H' : 'SEAL_V';
    const r = shape === 'SEAL_H'
        ? (isFlip ? 9 - vr : vr)
        : Math.max(0, Math.min(9, isFlip ? 9 - vr : vr));
    const c = shape === 'SEAL_H'
        ? Math.max(0, Math.min(9, isFlip ? 9 - vc : vc))
        : (isFlip ? 9 - vc : vc);

    const existingIdx = state.game.sealList.findIndex(
        (s) => s.active && s.shape === shape && s.r === r && s.c === c
    );
    if (existingIdx !== -1) {
        state.game.sealList.splice(existingIdx, 1);
    } else if (state.game.sealList.length < 32) {
        state.game.sealList.push({ shape, r, c, active: true, owner: state.game.sideToMove });
    }
    renderAll();
}

function pushTimelineEntry(res, label, side, moveId) {
    state.timeline = state.timeline.slice(0, state.cursor + 1);
    state.timeline.push({
        game: structuredClone(res.state),
        dist: [...res.dist],
        paths: res.paths ? res.paths.map((p) => p.map((pt) => [...pt])) : [[], []],
        moves: res.moves,
        winner: res.winner,
        label,
        side,
        moveId
    });
    state.cursor = state.timeline.length - 1;
}

function loadCursor(idx) {
    if (idx < 0 || idx >= state.timeline.length) return;
    state.cursor = idx;
    const entry = state.timeline[idx];
    state.game = structuredClone(entry.game);
    state.dist = [...entry.dist];
    state.paths = entry.paths ? entry.paths.map((p) => p.map((pt) => [...pt])) : [[], []];
    state.legalMoves = entry.moves;
    state.winner = entry.winner;
    state.powerMode = null;
    state.pvPreview = null;
    state.analysis = null;
    state.hoveredPvIdx = -1;
    state.previewCache.clear();
    renderAll();
    triggerAutoSearch();
}

async function submitMove(mv) {
    if (!state.game) return;
    state.powerMode = null;
    state.pvPreview = null;
    state.hoverPreview = null;
    state.hoverDetour = null;
    updateDetourBadge();
    const actingSide = state.game.sideToMove;

    try {
        const res = await apiPost('/api/apply', { state: state.game, move: mv.id });
        pushTimelineEntry(res, mv.label, actingSide, mv.id);
        state.game = res.state;
        state.legalMoves = res.moves;
        state.dist = res.dist;
        state.paths = res.paths || [[], []];
        state.winner = res.winner;
        state.analysis = null;
        state.hoveredPvIdx = -1;
        state.previewCache.clear();
        renderAll();
        triggerAutoSearch();
    } catch (err) {
        console.error(err);
    }
}

async function triggerAutoSearch() {
    if (state.editMode) {
        await apiPost('/api/stop', {}).catch(() => {});
        setEngineStatus('idle', 'Editing Board...');
        return;
    }
    if (!state.game || state.winner !== -1) {
        await apiPost('/api/stop', {}).catch(() => {});
        setEngineStatus('idle', state.winner !== -1 ? `Game Over — ${state.winner === 0 ? 'You Win!' : 'Rival Wins!'}` : 'Ready');
        return;
    }

    if (state.controlMode === 'spar') {
        await startAnalyze();
        return;
    }

    if (state.controlMode === 'threat') {
        await startAnalyze();
        return;
    }

    // Mirror mode: Ponder during Enemy's turn (sideToMove === 1) when Ponder is ON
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
    const isEnemy = state.game.sideToMove === 1;
    const who = isEnemy ? 'Enemy' : 'You';
    setEngineStatus('thinking', state.movetime === 0 ? `Analyzing ${who} (∞)...` : `Analyzing ${who} (${(state.movetime / 1000).toFixed(1)}s)...`);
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
    setEngineStatus('pondering', 'Pondering during enemy turn...');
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
    if (!state.game || state.game.sideToMove !== side || state.winner !== -1 || state.editMode) return;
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

async function previewPvToStep(line, stepIdx) {
    if (!state.game || !line.pv || stepIdx < 0 || stepIdx >= line.pv.length) return;
    try {
        let curState = structuredClone(state.game);
        let lastRes = null;
        const movesToCommit = [];
        for (let i = 0; i <= stepIdx; i++) {
            const pm = line.pv[i];
            const res = await apiPost('/api/apply', { state: curState, move: pm.id });
            movesToCommit.push({ id: pm.id, label: pm.label, side: curState.sideToMove, res });
            curState = res.state;
            lastRes = res;
        }
        state.pvPreview = {
            game: lastRes.state,
            dist: lastRes.dist,
            paths: lastRes.paths || [[], []],
            lineRank: line.rank,
            stepIdx,
            movesToCommit
        };
        renderAll();
    } catch (err) {
        console.error(err);
    }
}

async function commitPvPreview() {
    if (!state.pvPreview) return;
    const commits = state.pvPreview.movesToCommit;
    state.pvPreview = null;
    for (const c of commits) {
        pushTimelineEntry(c.res, c.label, c.side, c.id);
        state.game = c.res.state;
        state.legalMoves = c.res.moves;
        state.dist = c.res.dist;
        state.paths = c.res.paths || [[], []];
        state.winner = c.res.winner;
    }
    state.analysis = null;
    state.hoveredPvIdx = -1;
    state.previewCache.clear();
    renderAll();
    triggerAutoSearch();
}

function renderAll() {
    const viewData = state.pvPreview ? {
        g: state.pvPreview.game,
        dist: state.pvPreview.dist,
        paths: state.pvPreview.paths
    } : {
        g: state.game,
        dist: state.dist,
        paths: state.paths
    };
    const g = viewData.g;
    if (!g) return;

    // POV card ordering & labels
    el.cardP1.style.order = state.pov === 0 ? '1' : '3';
    el.cardP0.style.order = state.pov === 0 ? '3' : '1';
    el.btnFlipPov.textContent = state.pov === 0 ? 'POV: User (F)' : 'POV: Enemy (F)';
    el.btnFlipPov.classList.toggle('active-toggle', state.pov === 1);
    el.btnSpiritVision.classList.toggle('active-toggle', state.spiritVision);
    el.evalBar.classList.toggle('pov-enemy', state.pov === 1);

    el.labelP0.textContent = 'You (Gold · Goal Row 11)';
    el.labelP1.textContent = 'Rival (Crimson · Goal Row 1)';

    // Player cards
    el.pathwayP0.value = g.pathway[0];
    el.pathwayP1.value = g.pathway[1];
    el.distP0.textContent = `${viewData.dist[0]} to go`;
    el.distP1.textContent = `${viewData.dist[1]} to go`;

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
        !state.editMode &&
        !state.pvPreview &&
        g.sideToMove === p &&
        g.powerUsed[p] === 0 &&
        g.pathway[p] !== 'NONE' &&
        state.legalMoves.some((m) => m.kind.startsWith('PWR_'));

    el.btnPowerP0.disabled = !hasPowerMove(0);
    el.btnPowerP1.disabled = !hasPowerMove(1);
    el.btnPowerP0.textContent = g.powerUsed[0] ? 'Power Used' : `${g.pathway[0]} Power`;
    el.btnPowerP1.textContent = g.powerUsed[1] ? 'Power Used' : `${g.pathway[1]} Power`;
    el.btnPowerP0.classList.toggle('targeting', Boolean(state.powerMode && g.sideToMove === 0));
    el.btnPowerP1.classList.toggle('targeting', Boolean(state.powerMode && g.sideToMove === 1));

    // Turn control strip
    el.turnControlStrip.classList.remove('enemy-turn', 'edit-turn');
    if (state.editMode) {
        el.turnControlStrip.classList.add('edit-turn');
        el.turnControlText.textContent = `BOARD EDITOR ACTIVE — Tool: ${state.editTool}`;
    } else if (state.pvPreview) {
        el.turnControlStrip.classList.add('edit-turn');
        el.turnControlText.textContent = `PV EXPLORER PREVIEW — Line #${state.pvPreview.lineRank}, +${state.pvPreview.stepIdx + 1} ply`;
    } else if (state.winner !== -1) {
        el.turnControlText.textContent = state.winner === 0 ? 'MATCH COMPLETE — YOU (GOLD) WIN' : 'MATCH COMPLETE — RIVAL (CRIMSON) WINS';
    } else if (g.sideToMove === 0) {
        el.turnControlText.textContent = state.controlMode === 'spar' && state.pov === 1
            ? 'ENGINE THINKING FOR YOU (GOLD)...'
            : 'YOUR TURN (GOLD) — Click tile, Seal groove, or Spacebar';
    } else {
        el.turnControlStrip.classList.add('enemy-turn');
        el.turnControlText.textContent = state.controlMode === 'spar' && state.pov === 0
            ? 'ENGINE THINKING FOR RIVAL (CRIMSON)...'
            : 'ENEMY TURN (CRIMSON) — Click Enemy move / Seal / Power';
    }

    // Power / Preview banner
    el.btnCommitPvPreview.classList.toggle('hidden', !state.pvPreview);
    if (state.pvPreview) {
        el.powerBannerText.textContent = `Previewing PV #${state.pvPreview.lineRank} (+${state.pvPreview.stepIdx + 1} plies)`;
        el.powerBanner.classList.remove('hidden');
    } else if (state.powerMode) {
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
    } else if (state.legalMoves.length === 1 && state.legalMoves[0].kind === 'PASS') {
        el.powerBannerText.textContent = 'Locked by Law/Chain — only Pass is legal (Space or click Apply)';
        el.powerBanner.classList.remove('hidden');
    } else {
        el.powerBanner.classList.add('hidden');
    }

    // Cells & Pawns (with 180-degree POV mapping)
    const legalStepSet = new Set();
    const legalPowerCellSet = new Set();
    if (!state.editMode && !state.pvPreview) {
        for (const m of state.legalMoves) {
            if (!state.powerMode && m.kind === 'STEP') legalStepSet.add(`${m.a},${m.b}`);
            if (state.powerMode === 'DOOR' && m.kind === 'PWR_DOOR') legalPowerCellSet.add(`${m.a},${m.b}`);
            if (state.powerMode === 'TYRANT' && m.kind === 'PWR_TYRANT') legalPowerCellSet.add(`${m.a},${m.b}`);
            if (state.powerMode === 'MOON' && m.kind === 'PWR_MOON') legalPowerCellSet.add(`${m.a},${m.b}`);
        }
    }

    const inFog = (r, c) => g.fogs.some((f) => f.active && Math.abs(f.r - r) <= 1 && Math.abs(f.c - c) <= 1);
    const enemyTurn = g.sideToMove === 1;

    for (let vr = 0; vr < 11; vr++) {
        for (let vc = 0; vc < 11; vc++) {
            const { r, c } = fromViewCell(vr, vc);
            const cell = cellEls[vr][vc];
            cell.innerHTML = '';

            cell.classList.toggle('goal-p0', r === 0);
            cell.classList.toggle('goal-p1', r === 10);

            const tag = document.createElement('span');
            tag.className = 'coord-tag';
            tag.textContent = coordName(r, c);
            cell.appendChild(tag);

            const isStep = legalStepSet.has(`${r},${c}`);
            cell.classList.toggle('legal-step', isStep);
            cell.classList.toggle('enemy-step', isStep && enemyTurn);
            cell.classList.toggle('legal-power-cell', legalPowerCellSet.has(`${r},${c}`));
            cell.classList.toggle('edit-clickable', state.editMode && (state.editTool === 'pawn0' || state.editTool === 'pawn1'));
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

    renderHistory();
    renderOverlay(viewData);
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

function sealRectView(shape, canonR, canonC) {
    const { r, c } = toViewSeal(shape, canonR, canonC);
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

function drawShortestPath(svg, path, color, offset = 0, opacity = 0.65) {
    if (!path || path.length < 2) return;
    const pts = path.map(([r, c]) => {
        const { vr, vc } = toViewCell(r, c);
        return `${vc * 50 + 20 + offset},${vr * 50 + 20 + offset}`;
    }).join(' ');
    svg.appendChild(svgEl('polyline', {
        points: pts,
        fill: 'none',
        stroke: color,
        'stroke-width': 3,
        'stroke-dasharray': '6 6',
        'stroke-linecap': 'round',
        'stroke-linejoin': 'round',
        opacity
    }));
}

function renderOverlay(viewDataArg) {
    const svg = el.boardOverlay;
    svg.innerHTML = '';
    const viewData = viewDataArg || (state.pvPreview ? {
        g: state.pvPreview.game,
        paths: state.pvPreview.paths
    } : {
        g: state.game,
        paths: state.paths
    });
    const g = viewData.g;
    if (!g) return;

    // 0. Spirit Vision Shortest Paths (or rerouted hover preview paths)
    if (state.spiritVision && !state.editMode) {
        const pathsToDraw = (state.hoverDetour && state.hoverDetour.paths) ? state.hoverDetour.paths : viewData.paths;
        if (pathsToDraw && pathsToDraw.length === 2) {
            drawShortestPath(svg, pathsToDraw[0], '#eab308', -2, state.hoverDetour ? 0.9 : 0.45);
            drawShortestPath(svg, pathsToDraw[1], '#fb7185', 2, state.hoverDetour ? 0.9 : 0.45);
        }
    }

    // 1. Active Mother Vines
    for (let i = 0; i < 2; i++) {
        const v = g.vines[i];
        if (!v.active) continue;
        const vr = state.pov === 1 ? 9 - v.r : v.r;
        const vGap = state.pov === 1 ? 10 - v.gap : v.gap;
        for (let vc = 0; vc < 11; vc++) {
            if (vc === vGap) continue;
            svg.appendChild(svgEl('rect', {
                x: vc * 50 + 1,
                y: vr * 50 + 42,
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
        const { vr, vc } = toViewCell(f.r, f.c);
        svg.appendChild(svgEl('rect', {
            x: (vc - 1) * 50,
            y: (vr - 1) * 50,
            width: 140,
            height: 140,
            rx: 8,
            fill: 'rgba(168, 85, 247, 0.14)',
            stroke: '#a855f7',
            'stroke-width': 2,
            'stroke-dasharray': '6 4'
        }));
    }

    // 3. Placed Seals
    const clickableSealMap = new Map();
    if (!state.editMode && !state.pvPreview && (state.powerMode === 'SUN' || state.powerMode === 'DEATH' || state.powerMode === 'EMPEROR')) {
        const wantKind = `PWR_${state.powerMode}`;
        for (const m of state.legalMoves) {
            if (m.kind === wantKind) clickableSealMap.set(m.a, m);
        }
    }

    g.sealList.forEach((se, idx) => {
        if (!se.active) return;
        const rect = sealRectView(se.shape, se.r, se.c);
        if (!rect) return;
        const isDecoy = se.shape.startsWith('DECOY');
        const isGiant = se.shape.startsWith('GIANT');
        const targetMv = clickableSealMap.get(idx);

        // In Enemy POV, a decoy placed by someone else looks real to the viewer
        const showHollowDecoy = isDecoy && (se.owner === state.pov);
        let fill = se.owner === 0 ? '#eab308' : '#e11d48';
        if (isGiant) fill = '#f59e0b';
        if (showHollowDecoy) fill = 'rgba(168, 85, 247, 0.45)';

        const rEl = svgEl('rect', {
            x: rect.x,
            y: rect.y,
            width: rect.w,
            height: rect.h,
            rx: 4,
            fill,
            stroke: targetMv ? '#ffffff' : (showHollowDecoy ? '#d8b4fe' : '#111'),
            'stroke-width': targetMv ? 2.5 : 1,
            'stroke-dasharray': showHollowDecoy ? '5 3' : 'none',
            style: (targetMv || (state.editMode && state.editTool === 'erase'))
                ? 'pointer-events:auto; cursor:pointer;'
                : 'pointer-events:auto; cursor:context-menu;'
        });

        if (state.editMode && state.editTool === 'erase') {
            rEl.addEventListener('click', (ev) => {
                ev.stopPropagation();
                state.game.sealList.splice(idx, 1);
                renderAll();
            });
        } else if (targetMv) {
            rEl.addEventListener('click', (ev) => {
                ev.stopPropagation();
                submitMove(targetMv);
            });
        }
        rEl.addEventListener('contextmenu', async (ev) => {
            ev.preventDefault();
            ev.stopPropagation();
            if (state.editMode || state.pvPreview) return;
            const nextState = structuredClone(state.game);
            nextState.sealList[idx].active = !nextState.sealList[idx].active;
            state.game = nextState;
            const res = await apiPost('/api/legal', { state: state.game });
            state.legalMoves = res.moves;
            state.dist = res.dist;
            state.paths = res.paths || [[], []];
            state.winner = res.winner;
            renderAll();
            triggerAutoSearch();
        });
        svg.appendChild(rEl);
    });

    // 4. Hover Preview
    if (state.hoverPreview) {
        const previewColor = state.editMode
            ? '#d8b4fe'
            : (g.sideToMove === 1 ? 'rgba(251, 113, 133, 0.85)' : 'rgba(250, 204, 21, 0.85)');
        drawSuggestedMove(svg, g, state.hoverPreview, previewColor, true);
    }

    // 5. Engine Recommended Move Overlay (+ numbered 1->2->3 PV Explorer when hovering PV row)
    if (state.analysis && state.analysis.lines && state.analysis.lines.length > 0 && !state.powerMode && !state.editMode && !state.pvPreview) {
        if (state.hoveredPvIdx >= 0 && state.hoveredPvIdx < state.analysis.lines.length) {
            const line = state.analysis.lines[state.hoveredPvIdx];
            const pvColors = ['#22d3ee', '#fb7185', '#a78bfa'];
            let simPawn = { pR: [...g.pR], pC: [...g.pC], sideToMove: g.sideToMove };
            const steps = line.pv.slice(0, 3);
            steps.forEach((pm, stepIdx) => {
                drawSuggestedMove(svg, simPawn, pm, pvColors[stepIdx % 3], false, stepIdx + 1);
                if (pm.kind === 'STEP' || pm.kind === 'PWR_DOOR' || pm.kind === 'PWR_TYRANT') {
                    simPawn.pR[simPawn.sideToMove] = pm.a;
                    simPawn.pC[simPawn.sideToMove] = pm.b;
                }
                simPawn.sideToMove ^= 1;
            });
        } else {
            const line = state.analysis.lines[0];
            drawSuggestedMove(svg, g, { kind: line.kind, a: line.a, b: line.b }, '#22d3ee', false, null);
        }
    }
}

function drawSuggestedMove(svg, gContext, mv, color, isPreview, stepBadge) {
    if (!mv) return;
    if (mv.kind === 'STEP' || mv.kind === 'PWR_DOOR' || mv.kind === 'PWR_TYRANT') {
        const side = gContext.sideToMove;
        const fromV = toViewCell(gContext.pR[side], gContext.pC[side]);
        const toV = toViewCell(mv.a, mv.b);
        const x1 = fromV.vc * 50 + 20;
        const y1 = fromV.vr * 50 + 20;
        const x2 = toV.vc * 50 + 20;
        const y2 = toV.vr * 50 + 20;

        const markerId = 'arrow_' + color.replace(/[^a-zA-Z0-9]/g, '');
        if (!svg.querySelector(`#${markerId}`)) {
            const defs = svgEl('defs');
            const marker = svgEl('marker', {
                id: markerId,
                markerWidth: 6,
                markerHeight: 6,
                refX: 4,
                refY: 3,
                orient: 'auto'
            });
            marker.appendChild(svgEl('path', { d: 'M0,0 L6,3 L0,6 Z', fill: color }));
            defs.appendChild(marker);
            svg.appendChild(defs);
        }

        svg.appendChild(svgEl('line', {
            x1, y1, x2, y2,
            stroke: color,
            'stroke-width': 5.5,
            'stroke-linecap': 'round',
            opacity: 0.9,
            'marker-end': `url(#${markerId})`
        }));
        svg.appendChild(svgEl('circle', {
            cx: x2, cy: y2, r: 14,
            fill: 'none',
            stroke: color,
            'stroke-width': 2.5,
            opacity: 0.9
        }));
        if (stepBadge) {
            const tx = svgEl('text', {
                x: x2 + 12,
                y: y2 - 10,
                fill: color,
                'font-size': 15,
                'font-weight': 'bold'
            });
            tx.textContent = String(stepBadge);
            svg.appendChild(tx);
        }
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
        const rect = sealRectView(shapeMap[mv.kind], mv.a, mv.b);
        if (rect) {
            svg.appendChild(svgEl('rect', {
                x: rect.x - 1,
                y: rect.y - 1,
                width: rect.w + 2,
                height: rect.h + 2,
                rx: 4,
                fill: isPreview ? 'rgba(255,255,255,0.22)' : 'rgba(34, 211, 238, 0.3)',
                stroke: color,
                'stroke-width': 2.5
            }));
            if (stepBadge) {
                const tx = svgEl('text', {
                    x: rect.x + rect.w / 2 - 4,
                    y: rect.y - 4,
                    fill: color,
                    'font-size': 15,
                    'font-weight': 'bold'
                });
                tx.textContent = String(stepBadge);
                svg.appendChild(tx);
            }
        }
        return;
    }

    if (mv.kind === 'PWR_MOTHER') {
        const vr = state.pov === 1 ? 9 - mv.a : mv.a;
        const vGap = state.pov === 1 ? 10 - mv.b : mv.b;
        for (let vc = 0; vc < 11; vc++) {
            if (vc === vGap) continue;
            svg.appendChild(svgEl('rect', {
                x: vc * 50 + 1,
                y: vr * 50 + 42,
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
        const { vr, vc } = toViewCell(mv.a, mv.b);
        svg.appendChild(svgEl('rect', {
            x: (vc - 1) * 50,
            y: (vr - 1) * 50,
            width: 140,
            height: 140,
            rx: 8,
            fill: 'rgba(168, 85, 247, 0.22)',
            stroke: color,
            'stroke-width': 2.5
        }));
        return;
    }

    if ((mv.kind === 'PWR_SUN' || mv.kind === 'PWR_DEATH' || mv.kind === 'PWR_EMPEROR') && state.game.sealList[mv.a]) {
        const se = state.game.sealList[mv.a];
        const rect = sealRectView(se.shape, se.r, se.c);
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

function formatScore(score, isWin, winIn) {
    if (isWin) {
        return winIn > 0 ? `Win in ${winIn}` : `Loss in ${Math.abs(winIn)}`;
    }
    const v = (score / 100).toFixed(2);
    return score >= 0 ? `+${v}` : v;
}

function updateAnalysisUI(msg) {
    state.analysis = msg;
    if (!msg.lines || msg.lines.length === 0) return;

    const top = msg.lines[0];
    // Convert P0-normalized score to active POV perspective
    const povFactor = state.pov === 0 ? 1 : -1;
    const povScore = top.p0Score * povFactor;
    const povWin = top.p0WinIn * povFactor;
    const evalStr = formatScore(povScore, top.isWin, povWin);

    el.statEval.textContent = evalStr;
    el.statDepth.textContent = `d${msg.depth}`;
    el.statNps.textContent = msg.nps >= 1000000
        ? `${(msg.nps / 1000000).toFixed(2)}M/s`
        : `${Math.round(msg.nps / 1000)}k/s`;
    el.statNodes.textContent = `${(msg.nodes / 1000).toFixed(0)}k · ${(msg.timeMs / 1000).toFixed(2)}s`;

    let povPct = 50;
    if (top.isWin) {
        povPct = povWin > 0 ? 98 : 2;
    } else {
        const pawns = povScore / 100;
        povPct = Math.max(4, Math.min(96, 50 + 46 * Math.tanh(pawns / 3.5)));
    }
    el.evalFillTop.style.height = `${(100 - povPct).toFixed(1)}%`;
    el.evalLabelBot.textContent = povScore >= 0 ? evalStr : '';
    el.evalLabelTop.textContent = povScore < 0 ? evalStr : '';

    const stmLabel = msg.sideToMove === 1 ? 'ENEMY' : 'YOUR';
    el.bestTag.textContent = `#1 RECOMMENDED (${stmLabel} MOVE)`;
    el.bestMoveName.textContent = top.label;

    // Multi-PV rows with clickable PV Explorer chips
    el.multipvList.innerHTML = '';
    msg.lines.forEach((line, i) => {
        const row = document.createElement('div');
        row.className = 'pv-row';
        const lScore = line.p0Score * povFactor;
        const lWin = line.p0WinIn * povFactor;
        const scoreText = formatScore(lScore, line.isWin, lWin);
        const cls = lScore >= 0 ? 'pos' : 'neg';

        const topDiv = document.createElement('div');
        topDiv.className = 'pv-top';
        topDiv.innerHTML = `
            <span class="pv-rank">#${line.rank}</span>
            <span class="pv-score ${cls}">${scoreText}</span>
            <span>${line.label}</span>
        `;
        topDiv.addEventListener('click', () => {
            if (state.controlMode === 'spar' && state.game.sideToMove !== state.pov) return;
            const mv = state.legalMoves.find((m) => m.id === line.move);
            if (mv) submitMove(mv);
        });

        const seqDiv = document.createElement('div');
        seqDiv.className = 'pv-line-seq';
        line.pv.forEach((p, stepIdx) => {
            const chip = document.createElement('span');
            chip.className = 'pv-chip';
            if (state.pvPreview && state.pvPreview.lineRank === line.rank && state.pvPreview.stepIdx === stepIdx) {
                chip.classList.add('active');
            }
            chip.textContent = `${stepIdx + 1}. ${p.label}`;
            chip.addEventListener('click', (ev) => {
                ev.stopPropagation();
                previewPvToStep(line, stepIdx);
            });
            seqDiv.appendChild(chip);
        });

        row.appendChild(topDiv);
        row.appendChild(seqDiv);

        row.addEventListener('mouseenter', () => {
            state.hoveredPvIdx = i;
            renderOverlay();
        });
        row.addEventListener('mouseleave', () => {
            state.hoveredPvIdx = -1;
            renderOverlay();
        });
        el.multipvList.appendChild(row);
    });

    if (msg.type === 'bestmove') {
        setEngineStatus('idle', `Done · Depth ${msg.depth} (${(msg.timeMs / 1000).toFixed(2)}s)`);
        // Spar vs AI auto-move when it's AI's turn (opposite of active POV)
        if (state.controlMode === 'spar' && !state.editMode && !state.pvPreview &&
            state.game && state.winner === -1 && state.game.sideToMove !== state.pov &&
            state.sparAutoAppliedReqId !== msg.reqId) {
            state.sparAutoAppliedReqId = msg.reqId;
            const bestMove = state.legalMoves.find((m) => m.id === top.move);
            if (bestMove) submitMove(bestMove);
        }
    }
    renderOverlay();
}

function renderHistory() {
    el.historyList.innerHTML = '';
    if (state.timeline.length <= 1) {
        el.historyList.innerHTML = '<div class="empty-hint">No moves yet.</div>';
        return;
    }
    for (let i = 1; i < state.timeline.length; i++) {
        const h = state.timeline[i];
        const div = document.createElement('div');
        div.className = 'hist-item' + (i === state.cursor ? ' current' : '');
        const who = h.side === 0 ? 'You' : 'Rival';
        div.innerHTML = `<span>#${i} · ${who}</span><strong>${h.label}</strong>`;
        div.addEventListener('click', () => loadCursor(i));
        el.historyList.appendChild(div);
    }
    el.historyList.scrollTop = el.historyList.scrollHeight;
}

async function applyBestMove() {
    if (state.editMode || state.pvPreview) return;
    if (!state.analysis || !state.analysis.lines || state.analysis.lines.length === 0) return;
    const bestId = state.analysis.lines[0].move;
    const mv = state.legalMoves.find((m) => m.id === bestId);
    if (mv) await submitMove(mv);
}

async function newMatch(firstTurn = 0) {
    state.editMode = false;
    el.editorDrawer.classList.add('hidden');
    state.powerMode = null;
    state.pvPreview = null;
    state.analysis = null;
    state.previewCache.clear();
    const res = await apiPost('/api/init', {
        p0Pathway: el.pathwayP0.value || 'DOOR',
        p1Pathway: el.pathwayP1.value || 'DOOR',
        firstTurn,
        rules: getRulesFromUI()
    });
    state.timeline = [];
    state.cursor = -1;
    pushTimelineEntry(res, 'Start', 0, null);
    state.game = res.state;
    state.legalMoves = res.moves;
    state.dist = res.dist;
    state.paths = res.paths || [[], []];
    state.winner = res.winner;
    renderAll();
    triggerAutoSearch();
}

async function updatePathwayOrRule() {
    if (!state.game) return;
    state.game.pathway = [el.pathwayP0.value, el.pathwayP1.value];
    state.game.rules = getRulesFromUI();
    state.powerMode = null;
    state.pvPreview = null;
    const res = await apiPost('/api/legal', { state: state.game });
    state.legalMoves = res.moves;
    state.dist = res.dist;
    state.paths = res.paths || [[], []];
    state.winner = res.winner;
    if (state.cursor >= 0 && state.timeline[state.cursor]) {
        state.timeline[state.cursor].game = structuredClone(state.game);
        state.timeline[state.cursor].moves = res.moves;
    }
    renderAll();
    triggerAutoSearch();
}

function toggleEditMode() {
    if (!state.game) return;
    if (!state.editMode) {
        state.editMode = true;
        state.powerMode = null;
        state.pvPreview = null;
        el.editSeals0.value = state.game.seals[0];
        el.editSeals1.value = state.game.seals[1];
        el.editUsed0.checked = state.game.powerUsed[0] !== 0;
        el.editUsed1.checked = state.game.powerUsed[1] !== 0;
        el.editSideToMove.value = String(state.game.sideToMove);
        el.editorDrawer.classList.remove('hidden');
        el.btnEditBoard.classList.add('active-toggle');
        renderAll();
        triggerAutoSearch();
    } else {
        finishEditMode();
    }
}

async function finishEditMode() {
    if (!state.editMode) return;
    state.game.seals[0] = Math.max(0, Math.min(20, Number(el.editSeals0.value || 0)));
    state.game.seals[1] = Math.max(0, Math.min(20, Number(el.editSeals1.value || 0)));
    state.game.powerUsed[0] = el.editUsed0.checked ? 1 : 0;
    state.game.powerUsed[1] = el.editUsed1.checked ? 1 : 0;
    state.game.sideToMove = Number(el.editSideToMove.value || 0);

    const res = await apiPost('/api/legal', { state: state.game });
    if (res.dist[0] >= 255 || res.dist[1] >= 255) {
        alert('Invalid board: one or both players have no open path to their goal row. Remove blocking Seals first.');
        return;
    }
    state.editMode = false;
    el.editorDrawer.classList.add('hidden');
    el.btnEditBoard.classList.remove('active-toggle');
    state.legalMoves = res.moves;
    state.dist = res.dist;
    state.paths = res.paths || [[], []];
    state.winner = res.winner;
    pushTimelineEntry({ state: state.game, ...res }, 'Edited Position', state.game.sideToMove, null);
    renderAll();
    triggerAutoSearch();
}

function openMatchModal() {
    el.matchError.classList.add('hidden');
    const payload = {
        version: 2,
        cursor: state.cursor,
        timeline: state.timeline.map((t) => ({
            game: t.game,
            label: t.label,
            side: t.side,
            moveId: t.moveId
        }))
    };
    el.matchTextarea.value = JSON.stringify(payload, null, 2);
    el.matchModal.classList.remove('hidden');
}

async function importMatchFromText() {
    el.matchError.classList.add('hidden');
    try {
        const parsed = JSON.parse(el.matchTextarea.value);
        if (!parsed.timeline || !Array.isArray(parsed.timeline) || parsed.timeline.length === 0) {
            throw new Error('JSON must contain a non-empty timeline array.');
        }
        const rebuilt = [];
        for (const item of parsed.timeline) {
            if (!item.game) throw new Error('Timeline entry missing game state.');
            const res = await apiPost('/api/legal', { state: item.game });
            rebuilt.push({
                game: item.game,
                dist: res.dist,
                paths: res.paths || [[], []],
                moves: res.moves,
                winner: res.winner,
                label: item.label || 'Move',
                side: item.side ?? 0,
                moveId: item.moveId ?? null
            });
        }
        state.timeline = rebuilt;
        const target = Math.max(0, Math.min(rebuilt.length - 1, Number(parsed.cursor ?? rebuilt.length - 1)));
        el.matchModal.classList.add('hidden');
        loadCursor(target);
    } catch (err) {
        el.matchError.textContent = err.message || 'Invalid match JSON';
        el.matchError.classList.remove('hidden');
    }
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
    // Control Mode
    document.querySelectorAll('#modeSelect .btn-chip').forEach((btn) => {
        btn.addEventListener('click', () => {
            document.querySelectorAll('#modeSelect .btn-chip').forEach((b) => b.classList.remove('active'));
            btn.classList.add('active');
            state.controlMode = btn.dataset.mode;
            renderAll();
            triggerAutoSearch();
        });
    });

    // Multi-PV mode
    document.querySelectorAll('#pvModeSelect .btn-chip').forEach((btn) => {
        btn.addEventListener('click', () => {
            document.querySelectorAll('#pvModeSelect .btn-chip').forEach((b) => b.classList.remove('active'));
            btn.classList.add('active');
            state.multipv = Number(btn.dataset.pv);
            triggerAutoSearch();
        });
    });

    // Think time presets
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

    el.btnFlipPov.addEventListener('click', () => {
        state.pov = state.pov === 0 ? 1 : 0;
        renderAll();
        if (state.analysis) updateAnalysisUI(state.analysis);
        if (state.controlMode === 'spar') triggerAutoSearch();
    });

    el.btnSpiritVision.addEventListener('click', () => {
        state.spiritVision = !state.spiritVision;
        renderAll();
    });

    el.btnEditBoard.addEventListener('click', toggleEditMode);
    document.getElementById('btnDoneEdit').addEventListener('click', finishEditMode);
    document.querySelectorAll('#editorTools .btn-chip').forEach((btn) => {
        btn.addEventListener('click', () => {
            document.querySelectorAll('#editorTools .btn-chip').forEach((b) => b.classList.remove('active'));
            btn.classList.add('active');
            state.editTool = btn.dataset.tool;
            renderAll();
        });
    });

    document.getElementById('btnRulesToggle').addEventListener('click', () => {
        el.rulesDrawer.classList.toggle('hidden');
    });
    document.getElementById('btnNewMatch').addEventListener('click', () => newMatch(0));
    document.getElementById('btnSwapTurn').addEventListener('click', async () => {
        if (!state.game || state.editMode) return;
        state.game.sideToMove = state.game.sideToMove === 0 ? 1 : 0;
        const res = await apiPost('/api/legal', { state: state.game });
        state.legalMoves = res.moves;
        state.dist = res.dist;
        state.paths = res.paths || [[], []];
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
    el.btnCommitPvPreview.addEventListener('click', commitPvPreview);
    el.btnCancelPower.addEventListener('click', () => {
        state.powerMode = null;
        state.pvPreview = null;
        renderAll();
    });
    document.getElementById('btnCloseJusticiar').addEventListener('click', () => {
        el.justiciarModal.classList.add('hidden');
    });

    el.btnMatchModal.addEventListener('click', openMatchModal);
    document.getElementById('btnCloseMatch').addEventListener('click', () => el.matchModal.classList.add('hidden'));
    document.getElementById('btnCopyMatch').addEventListener('click', async () => {
        await navigator.clipboard.writeText(el.matchTextarea.value).catch(() => {});
    });
    document.getElementById('btnImportMatch').addEventListener('click', importMatchFromText);

    document.getElementById('btnAnalyze').addEventListener('click', () => startAnalyze());
    document.getElementById('btnStop').addEventListener('click', async () => {
        await apiPost('/api/stop', {});
        setEngineStatus('idle', 'Stopped');
    });
    document.getElementById('btnApplyBest').addEventListener('click', applyBestMove);

    document.getElementById('btnFirst').addEventListener('click', () => loadCursor(0));
    document.getElementById('btnUndo').addEventListener('click', () => loadCursor(state.cursor - 1));
    document.getElementById('btnRedo').addEventListener('click', () => loadCursor(state.cursor + 1));
    document.getElementById('btnLast').addEventListener('click', () => loadCursor(state.timeline.length - 1));

    window.addEventListener('keydown', (e) => {
        if (['SELECT', 'INPUT', 'TEXTAREA'].includes(document.activeElement?.tagName)) return;
        if (e.code === 'Space') {
            e.preventDefault();
            applyBestMove();
        } else if (e.key === 'f' || e.key === 'F') {
            el.btnFlipPov.click();
        } else if (e.key === 'v' || e.key === 'V') {
            el.btnSpiritVision.click();
        } else if (e.key === 'z' || e.key === 'Z' || e.key === 'ArrowLeft') {
            loadCursor(state.cursor - 1);
        } else if (e.key === 'y' || e.key === 'Y' || e.key === 'ArrowRight') {
            loadCursor(state.cursor + 1);
        } else if (e.key === 'r' || e.key === 'R') {
            startAnalyze();
        } else if (e.key === 'Escape') {
            state.powerMode = null;
            state.pvPreview = null;
            el.justiciarModal.classList.add('hidden');
            el.matchModal.classList.add('hidden');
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
