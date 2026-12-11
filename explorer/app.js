//          Copyright Rein Halbersma 2026.
// Distributed under the Boost Software License, Version 1.0.
//    (See accompanying file LICENSE_1_0.txt or copy at
//          http://www.boost.org/LICENSE_1_0.txt)

// The explorer's page: a board, the moves with their values, a line to go back and forth in, a set-up mode.
// The database: ?store=<url> (a store's URL, ending in /, or the URL of the download's zip), else store/ next to the page when it is served from this
// machine (scripts/serve_explorer.py), else a zip file or a folder the user picks (github.io, file://).

'use strict';

(() => {
const $ = id => document.getElementById(id);
const E = egdb;

const state = {
        store: null,
        line: [],               // positions; line[0] the root
        moves: [],              // moves[i]: the notation of the move from line[i] to line[i + 1]
        at: 0,                  // the position shown: line[at]
        flipped: false,
        selected: -1,           // a square with a piece of the side to move, chosen to move
        setup: null,            // set-up mode: { put, pos }
        analysis: null,         // of line[at]: { value, moves }
        token: 0,               // the latest analysis asked for
        playing: false,
        showNums: true,
        notation: 'num',        // 'num' (1…18) or 'alg' (a1…f6): the companion sites' choice, shared with them
};
try { const n = localStorage.getItem('notation-v2'); if (n === 'num' || n === 'alg') state.notation = n; } catch (e) {}

// a square's name and a move's notation in the chosen notation: 13-10, 11×6 or c2-b3, e5×c3 (as the companion sites)
const alg = q => String.fromCharCode(97 + E.COL[q]) + (E.H - E.ROW[q]);
const sqName = q => state.notation === 'alg' ? alg(q) : String(q + 1);
const nota = n => n.replace(/\d+/g, d => sqName(+d - 1)).replace('x', '×');

// ---------------------------------------------------------------- the board

function drawBoard() {
        const p = state.setup ? state.setup.pos : state.line[state.at];
        const targets = new Set();
        if (state.selected >= 0 && state.analysis) for (const mv of state.analysis.moves) if (mv.from === state.selected) targets.add(mv.to);
        const last = !state.setup && state.at > 0 ? lastMove() : null;
        let s = `<svg viewBox="0 0 ${E.W} ${E.H}" xmlns="http://www.w3.org/2000/svg">`;
        for (let r = 0; r < E.H; ++r)
                for (let c = 0; c < E.W; ++c) {
                        const [x, y] = xy(r, c);
                        s += `<rect x="${x}" y="${y}" width="1" height="1" fill="var(--light)"/>`;
                }
        for (let q = 0; q < E.N; ++q) {
                const [x, y] = xy(E.ROW[q], E.COL[q]);
                s += `<rect class="sq" data-sq="${q}" x="${x}" y="${y}" width="1" height="1" fill="var(--dark)"/>`;
                if (last && (last.from === q || last.to === q)) s += `<rect x="${x}" y="${y}" width="1" height="1" fill="var(--hl)" opacity=".55" pointer-events="none"/>`;
                if (state.showNums) s += `<text x="${x + .06}" y="${y + .22}" font-size=".19" font-family="system-ui,sans-serif" fill="var(--num)" pointer-events="none">${sqName(q)}</text>`;
                const piece = (p.m[0] >> q & 1) ? 'w' : (p.k[0] >> q & 1) ? 'W' : (p.m[1] >> q & 1) ? 'b' : (p.k[1] >> q & 1) ? 'B' : null;
                const cx = x + .5, cy = y + .5;
                if (piece) {
                        const w = piece === 'w' || piece === 'W';
                        const fill = w ? 'var(--wpiece)' : 'var(--bpiece)', stroke = w ? 'var(--wstroke)' : 'var(--bstroke)';
                        s += `<g pointer-events="none"><circle cx="${cx}" cy="${cy + .035}" r=".37" fill="rgba(0,0,0,.25)"/>`;
                        s += `<circle cx="${cx}" cy="${cy}" r=".37" fill="${fill}" stroke="${q === state.selected ? 'var(--sel)' : stroke}" stroke-width="${q === state.selected ? .07 : .03}"/>`;
                        s += `<circle cx="${cx}" cy="${cy}" r=".25" fill="none" stroke="${stroke}" stroke-width=".02" opacity=".5"/>`;
                        if (piece === 'W' || piece === 'B') {
                                const col = w ? '#9a6b12' : '#e2b44a';
                                s += `<path d="M${cx - .17} ${cy + .09} L${cx - .2} ${cy - .1} L${cx - .08} ${cy - .01} L${cx} ${cy - .15} L${cx + .08} ${cy - .01} L${cx + .2} ${cy - .1} L${cx + .17} ${cy + .09} Z" fill="${col}"/>`;
                        }
                        s += '</g>';
                }
                if (targets.has(q)) s += `<circle cx="${cx}" cy="${cy}" r=".12" fill="var(--sel)" pointer-events="none"/>`;
        }
        s += '</svg>';
        $('board').innerHTML = s;
        $('bNota').textContent = state.notation === 'alg' ? 'a1…f6' : '1…18';
}
function xy(r, c) { return state.flipped ? [E.W - 1 - c, E.H - 1 - r] : [c, r]; }
function lastMove() {
        const prev = state.line[state.at - 1];
        return E.moves(prev).find(mv => mv.notation === state.moves[state.at - 1] && E.fenOf(mv.next) === E.fenOf(state.line[state.at])) || null;
}

$('board').addEventListener('click', ev => {
        const t = ev.target.closest('[data-sq]');
        if (!t) return;
        const q = +t.dataset.sq;
        stop();
        if (state.setup) { put(q); return; }
        const p = state.line[state.at];
        if (!state.analysis) return;
        const mine = (p.m[p.stm] | p.k[p.stm]) >> q & 1;
        if (state.selected >= 0) {
                const cands = state.analysis.moves.filter(mv => mv.from === state.selected && mv.to === q);
                if (cands.length) { play(cands[0]); return; }          // best first: of two captures to the same square, the better
        }
        state.selected = mine && state.analysis.moves.some(mv => mv.from === q) ? (state.selected === q ? -1 : q) : -1;
        drawBoard();
});

// ---------------------------------------------------------------- the line

function play(mv) {
        state.line.length = state.at + 1;
        state.moves.length = state.at;
        state.line.push(mv.next);
        state.moves.push(mv.notation);
        go(state.at + 1);
}
function go(i) {
        state.at = Math.max(0, Math.min(i, state.line.length - 1));
        state.selected = -1;
        writeUrl();
        show();
}
function setRoot(p) {
        state.line = [p];
        state.moves = [];
        go(0);
}

function writeUrl() {
        const root = E.fenOf(state.line[0]);
        const q = new URLSearchParams(location.search);
        q.set('fen', root);
        if (state.moves.length) q.set('line', state.moves.join(' ')); else q.delete('line');
        if (state.at !== state.moves.length) q.set('at', state.at); else q.delete('at');
        history.replaceState(null, '', '?' + q.toString().replace(/%3A/g, ':').replace(/%2C/g, ',').replace(/\+/g, '%20'));
}
function readUrl() {
        const q = new URLSearchParams(location.search);
        const root = E.parseFen(q.get('fen') || E.START_FEN) || E.parseFen(E.START_FEN);
        state.line = [root];
        state.moves = [];
        for (const n of (q.get('line') || '').split(/\s+/).filter(Boolean)) {
                const p = state.line[state.line.length - 1];
                const mv = E.moves(p).find(m => m.notation === n);
                if (!mv) break;
                state.line.push(mv.next);
                state.moves.push(n);
        }
        state.at = q.has('at') ? Math.min(+q.get('at') || 0, state.line.length - 1) : state.line.length - 1;
}

function drawLine() {
        let s = `<a data-i="0" class="${state.at === 0 ? 'cur' : ''}">start</a> `;
        for (let i = 0; i < state.moves.length; ++i) {
                const p = state.line[i];
                if (p.stm === 0) s += `${Math.floor(i / 2) + 1}. `;
                else if (i === 0) s += '1… ';
                s += `<a data-i="${i + 1}" class="${state.at === i + 1 ? 'cur' : ''}">${nota(state.moves[i])}</a> `;
        }
        $('line').innerHTML = s;
}
$('line').addEventListener('click', ev => { const a = ev.target.closest('[data-i]'); if (a) { stop(); go(+a.dataset.i); } });

// ---------------------------------------------------------------- the analysis

const cls = v => v === 0 ? 'draw' : E.isWin(v) ? 'win' : 'loss';
const valueText = v => v === 0 ? 'D' : (E.isWin(v) ? 'W' : 'L') + E.plies(v);      // W53, L22, D: plies, as the companion sites

async function show() {
        drawBoard();
        drawLine();
        const p = state.line[state.at];
        $('fen').value = E.fenOf(p);
        $('stm').textContent = p.stm ? 'Black to move' : 'White to move';
        $('err').textContent = '';
        $('bBack').disabled = state.at === 0;
        $('bStart').disabled = state.at === 0;
        $('bFwd').disabled = $('bEnd').disabled = state.at >= state.line.length - 1;
        state.analysis = null;
        const token = ++state.token;
        if (!state.store) { $('value').textContent = '—'; $('moves').innerHTML = ''; return; }
        $('value').textContent = '…';
        $('value').className = 'value';
        const t0 = performance.now(), r0 = state.store.reads;
        let a;
        try { a = await state.store.analyse(p); }
        catch (e) { if (token === state.token) { $('value').textContent = '?'; $('err').textContent = String(e.message || e); } return; }
        if (token !== state.token) return;
        state.analysis = a;
        $('value').textContent = valueText(a.value);
        $('value').className = 'value ' + cls(a.value);
        const played = state.moves[state.at];
        $('moves').innerHTML = a.moves.map((mv, i) =>
                `<tr data-i="${i}" class="${i === 0 ? 'best' : ''}${mv.notation === played ? ' played' : ''}"><td>${nota(mv.notation)}</td><td><span class="${cls(mv.value)}">${valueText(mv.value)}</span></td></tr>`).join('');
        $('bBest').disabled = !a.moves.length;
        $('stats').textContent = `${Math.round(performance.now() - t0)} ms, ${state.store.reads - r0} page reads (${state.store.reads} in all)`;
        drawBoard();
}
$('moves').addEventListener('click', ev => {
        const tr = ev.target.closest('tr[data-i]');
        if (tr && state.analysis) { stop(); play(state.analysis.moves[+tr.dataset.i]); }
});

async function bestMove() {
        if (!state.analysis) await show();
        if (state.analysis && state.analysis.moves.length) play(state.analysis.moves[0]);
}
const ICON_PLAY = '<svg viewBox="0 0 16 16" aria-hidden="true"><path d="M4 2.5v11L13.5 8z"/></svg>';
const ICON_PAUSE = '<svg viewBox="0 0 16 16" aria-hidden="true"><rect x="3.5" y="3" width="3" height="10"/><rect x="9.5" y="3" width="3" height="10"/></svg>';
function stop() { state.playing = false; $('bPlay').innerHTML = ICON_PLAY; }
// play: on through the line, then the best moves to the end of the game (a draw has no end: there it stops)
async function playOn() {
        if (state.playing) { stop(); return; }
        state.playing = true;
        $('bPlay').innerHTML = ICON_PAUSE;
        while (state.playing) {
                await new Promise(r => setTimeout(r, 900));
                if (!state.playing) break;
                if (state.at < state.line.length - 1) { go(state.at + 1); continue; }
                while (!state.analysis && state.playing) await new Promise(r => setTimeout(r, 30));
                const a = state.analysis;
                if (!state.playing || !a || !a.moves.length || a.value === 0) break;
                play(a.moves[0]);
        }
        stop();
}

// ---------------------------------------------------------------- set-up mode

function put(q) {
        const P = state.setup.pos, bit = 1 << q;
        for (const side of [0, 1]) { P.m[side] &= ~bit; P.k[side] &= ~bit; }
        const w = state.setup.put;
        if (w === 'wm' && !(E.PROMO[0] & bit)) P.m[0] |= bit;
        if (w === 'wk') P.k[0] |= bit;
        if (w === 'bm' && !(E.PROMO[1] & bit)) P.m[1] |= bit;
        if (w === 'bk') P.k[1] |= bit;
        drawBoard();
}
function setupMode(on) {
        if (on) {
                const p = state.line[state.at];
                state.setup = { put: 'wm', pos: { m: p.m.slice(), k: p.k.slice(), stm: p.stm } };
                state.selected = -1;
        } else {
                const p = state.setup.pos;
                state.setup = null;
                setRoot(p);
        }
        $('setup').classList.toggle('show', on);
        $('bSetup').classList.toggle('on', on);
        for (const b of document.querySelectorAll('[data-put]')) b.classList.toggle('on', on && b.dataset.put === 'wm');
        $('bStm').textContent = on && state.setup.pos.stm ? 'Black to move' : 'White to move';
        drawBoard();
}
for (const b of document.querySelectorAll('[data-put]'))
        b.addEventListener('click', () => {
                state.setup.put = b.dataset.put;
                for (const c of document.querySelectorAll('[data-put]')) c.classList.toggle('on', c === b);
        });
$('bStm').addEventListener('click', () => { const p = state.setup.pos; p.stm = 1 - p.stm; $('bStm').textContent = p.stm ? 'Black to move' : 'White to move'; });
$('bClear').addEventListener('click', () => { state.setup.pos = { m: [0, 0], k: [0, 0], stm: state.setup.pos.stm }; drawBoard(); });
$('bDone').addEventListener('click', () => setupMode(false));
$('bSetup').addEventListener('click', () => { stop(); setupMode(!state.setup); });

// ---------------------------------------------------------------- the buttons

$('bStart').addEventListener('click', () => { stop(); go(0); });
$('bBack').addEventListener('click', () => { stop(); go(state.at - 1); });
$('bFwd').addEventListener('click', () => { stop(); go(state.at + 1); });
$('bEnd').addEventListener('click', () => { stop(); go(state.line.length - 1); });
$('bFlip').addEventListener('click', () => { state.flipped = !state.flipped; drawBoard(); });
$('bNums').addEventListener('click', () => { state.showNums = !state.showNums; drawBoard(); });
$('bNota').addEventListener('click', () => {
        state.notation = state.notation === 'alg' ? 'num' : 'alg';
        try { localStorage.setItem('notation-v2', state.notation); } catch (e) {}
        show();
});
$('bBest').addEventListener('click', bestMove);
$('bPlay').addEventListener('click', playOn);
$('bFen').addEventListener('click', () => {
        const p = E.parseFen($('fen').value);
        if (!p) { $('err').textContent = 'not a position: ' + $('fen').value; return; }
        setRoot(p);
});
$('fen').addEventListener('keydown', ev => { if (ev.key === 'Enter') $('bFen').click(); });
document.addEventListener('keydown', ev => {
        if (ev.target.tagName === 'INPUT' || state.setup) return;
        if (ev.key.startsWith('Arrow') || ev.key === 'Home' || ev.key === 'End') stop();
        if (ev.key === 'ArrowLeft') go(state.at - 1);
        else if (ev.key === 'ArrowRight') go(state.at + 1);
        else if (ev.key === 'Home') go(0);
        else if (ev.key === 'End') go(state.line.length - 1);
        else return;
        ev.preventDefault();
});

// ---------------------------------------------------------------- the database

function useSource(src) {
        state.store = new E.Store(src);
        $('src').textContent = 'database: ' + src.name;
        $('pickbox').hidden = true;
        window.explorerStore = state.store;     // for the console and the checks
        show();
}
$('bPick').addEventListener('click', () => $('pick').click());
$('bZip').addEventListener('click', () => $('zip').click());
$('zip').addEventListener('change', async () => {
        const f = $('zip').files[0];
        if (!f) return;
        $('picked').textContent = 'reading ' + f.name + ' …';
        try {
                const src = await E.zipSource(f);
                if (!src.count) { $('picked').textContent = 'no dtm/*.dtm files in ' + f.name; return; }
                useSource(src);
        } catch (e) { $('picked').textContent = String(e.message || e); }
});
$('pick').addEventListener('change', () => {
        const src = E.filesSource($('pick').files);
        if (!src.count) { $('picked').textContent = 'no dtm/*.dtm files in that folder'; return; }
        src.name = `local folder (${src.count} files)`;
        useSource(src);
});

async function start() {
        readUrl();
        const q = new URLSearchParams(location.search);
        let base = q.get('store');      // a store's URL (e.g. a bucket), else store/ from scripts/serve_explorer.py on this machine
        if (!base && /^(localhost|127\.0\.0\.1|\[::1\])$/.test(location.hostname)) base = 'store/';
        if (base && /\.zip$/i.test(base)) {           // the download's zip on a host, read in place
                try { useSource(await E.zipSource(await E.httpFile(base))); return; }
                catch (e) { $('picked').textContent = `no database at ${base} (${e.message || e})`; }
        } else if (base) {
                const src = E.httpSource(base);
                try {
                        await src.read('dtm/02-01-01-00-00.dtm', 0, 64);
                        useSource(src);
                        return;
                } catch (e) { $('picked').textContent = `no database at ${base} (${e.message || e})`; }
        }
        $('pickbox').hidden = false;
        show();
}
start();
})();
