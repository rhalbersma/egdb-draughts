//          Copyright Rein Halbersma 2026.
// Distributed under the Boost Software License, Version 1.0.
//    (See accompanying file LICENSE_1_0.txt or copy at
//          http://www.boost.org/LICENSE_1_0.txt)

// The 6x6 international draughts databases in the browser: the positions and moves of the rules, the index of the
// materials (src/materials_6x6.hpp), the .dtm probe files (syzygy_layouts: package.hpp, tables.hpp) and the lookup of
// tbgen (tbgen/tbgen.cpp: probe, move_value, value_from_successors). A port, position for position, of the C++; checked
// against `tbgen probe` (explorer/README.md).
//
// The files are read through a source: read(path, offset, length) -> Promise<Uint8Array>, path relative to the store
// (dtm/<name>.dtm). httpSource reads over HTTP with range requests (a local server, or a host such as R2); filesSource
// reads files the user picked (a folder input: works from file:// too); zipSource reads them from inside one zip file,
// stored uncompressed (no unpacking): one the user picked, or one over HTTP (httpFile: the download's zip on a host).

'use strict';

const egdb = (() => {

// ---------------------------------------------------------------- the board: 18 dark squares, PDN number n = square n - 1
// row 0 is the top (Black's back row, White promotes there); square 1 = b6, 16 = a1

const W = 6, H = 6, N = 18;
const ROW = [], COL = [];
for (let s = 0; s < N; ++s) { const r = Math.floor(s / 3); ROW.push(r); COL.push(2 * (s % 3) + (r % 2 === 0 ? 1 : 0)); }
const AT = {};                                  // "r,c" -> square
for (let s = 0; s < N; ++s) AT[ROW[s] + ',' + COL[s]] = s;
const DR = [-1, -1, 1, 1], DC = [-1, 1, -1, 1]; // up-left, up-right, down-left, down-right
const NB = [];                                  // NB[s][d]: the neighbour in direction d, -1 off the board
for (let s = 0; s < N; ++s) {
        NB.push([0, 1, 2, 3].map(d => { const t = AT[(ROW[s] + DR[d]) + ',' + (COL[s] + DC[d])]; return t === undefined ? -1 : t; }));
}
const FULL = (1 << N) - 1;
const rowMask = r => { let m = 0; for (let s = 0; s < N; ++s) if (ROW[s] === r) m |= 1 << s; return m; };
const PROMO = [rowMask(0), rowMask(H - 1)];    // White promotes on the top row, Black on the bottom
const manDir = (us, d) => us === 0 ? d < 2 : d >= 2;

const bits = x => { const a = []; for (let s = 0; s < N; ++s) if (x >> s & 1) a.push(s); return a; };
const popcount = x => { let n = 0; for (; x; x &= x - 1) ++n; return n; };

// a position: m[0], m[1] the men, k[0], k[1] the kings (bitmasks over the squares), stm 0 White, 1 Black

function parseFen(fen) {
        const f = fen.replace(/\s+/g, '');
        if (!f) return null;
        const p = { m: [0, 0], k: [0, 0], stm: f[0] === 'B' ? 1 : 0 };
        for (const part of f.split(':').slice(1)) {
                if (!part) continue;
                const side = part[0] === 'W' ? 0 : part[0] === 'B' ? 1 : -1;
                if (side < 0) return null;
                for (const item of part.slice(1).split(',')) {
                        if (!item) continue;
                        const king = item[0] === 'K';
                        const n = parseInt(king ? item.slice(1) : item, 10);
                        if (!(n >= 1 && n <= N)) return null;
                        if (king) p.k[side] |= 1 << (n - 1); else p.m[side] |= 1 << (n - 1);
                }
        }
        if (p.m[0] & PROMO[0] || p.m[1] & PROMO[1]) return null;       // a man on its own promotion row
        const all = [p.m[0], p.m[1], p.k[0], p.k[1]];
        for (let i = 0; i < 4; ++i) for (let j = i + 1; j < 4; ++j) if (all[i] & all[j]) return null;
        return p;
}

function fenOf(p) {
        let s = p.stm ? 'B' : 'W';
        for (const side of [0, 1]) {
                s += side ? ':B' : ':W';
                const items = [];
                for (let q = 0; q < N; ++q) {
                        if (p.k[side] >> q & 1) items.push('K' + (q + 1));
                        else if (p.m[side] >> q & 1) items.push(String(q + 1));
                }
                s += items.join(',');
        }
        return s;
}

const START_FEN = 'W:W13,14,15,16,17,18:B1,2,3,4,5,6';
const occ = p => p.m[0] | p.m[1] | p.k[0] | p.k[1];

// ---------------------------------------------------------------- moves (src/egdb_6x6.cpp, for_each_move): captures are
// compulsory and the one taking the most pieces wins (men capture backwards too, kings fly); the captured pieces stay on
// the board until the capture ends (they block, and are not jumped twice); a man that ends on its promotion row becomes
// a king. The same capture by another path is one move.

function moves(p) {
        const us = p.stm, them = 1 - us;
        const enemy = p.m[them] | p.k[them];
        const empty0 = FULL & ~occ(p);
        const caps = [];
        let best = 0;
        const add = (from, to, cap, n, king) => {
                if (n < best) return;
                if (n > best) { best = n; caps.length = 0; }
                for (const c of caps) if (c.from === from && c.to === to && c.captured === cap) return;
                caps.push({ from, to, captured: cap, king });
        };
        const capture = (from, king, sq, empty, cap, n) => {
                let any = false;
                const targets = enemy & ~cap;
                for (let d = 0; d < 4; ++d) {
                        if (king) {
                                let v = NB[sq][d];
                                while (v >= 0 && (empty >> v & 1)) v = NB[v][d];
                                if (v < 0 || !(targets >> v & 1)) continue;
                                for (let t = NB[v][d]; t >= 0 && (empty >> t & 1); t = NB[t][d]) {
                                        any = true;
                                        capture(from, king, t, empty, cap | 1 << v, n + 1);
                                }
                        } else {
                                const v = NB[sq][d];
                                if (v < 0) continue;
                                const t = NB[v][d];
                                if (t < 0 || !(targets >> v & 1) || !(empty >> t & 1)) continue;
                                any = true;
                                capture(from, king, t, empty, cap | 1 << v, n + 1);
                        }
                }
                if (!any && n > 0) add(from, sq, cap, n, king);
        };
        for (const sq of bits(p.m[us])) capture(sq, false, sq, empty0 | 1 << sq, 0, 0);
        for (const sq of bits(p.k[us])) capture(sq, true, sq, empty0 | 1 << sq, 0, 0);
        const out = [];
        const make = (from, to, captured, king) => {
                const q = { m: p.m.slice(), k: p.k.slice(), stm: them };
                const promotes = !king && (PROMO[us] >> to & 1);
                if (king) { q.k[us] = q.k[us] & ~(1 << from) | 1 << to; }
                else if (promotes) { q.m[us] &= ~(1 << from); q.k[us] |= 1 << to; }
                else { q.m[us] = q.m[us] & ~(1 << from) | 1 << to; }
                if (captured) { q.m[them] &= ~captured; q.k[them] &= ~captured; }
                out.push({ from, to, captured, next: q, notation: (from + 1) + (captured ? 'x' : '-') + (to + 1) });
        };
        if (best > 0) { for (const c of caps) make(c.from, c.to, c.captured, c.king); return out; }
        for (let d = 0; d < 4; ++d) {
                if (!manDir(us, d)) continue;
                for (const sq of bits(p.m[us])) { const t = NB[sq][d]; if (t >= 0 && (empty0 >> t & 1)) make(sq, t, 0, false); }
        }
        for (const sq of bits(p.k[us]))
                for (let d = 0; d < 4; ++d)
                        for (let t = NB[sq][d]; t >= 0 && (empty0 >> t & 1); t = NB[t][d]) make(sq, t, 0, true);
        return out;
}

function hasCapture(p) { const ms = moves(p); return ms.length > 0 && ms[0].captured !== 0; }

// ---------------------------------------------------------------- values: 0 a draw, 2n + 2 a win in n plies, 2n + 1 a loss
// in n plies, for the side to move (tbgen)

const win = n => 2 * n + 2, loss = n => 2 * n + 1;
const isWin = v => v !== 0 && (v & 1) === 0, isLoss = v => (v & 1) !== 0;
const plies = v => (v - 1) >> 1;
const NO_MOVE = loss(0);
const WIN_PARITY = 1;                           // a dtm win takes an odd number of plies
const fromDepth = d => d === 0 ? 0 : (d - 1) % 2 === WIN_PARITY ? win(d - 1) : loss(d - 1);
const key = v => isWin(v) ? 1000 - plies(v) : v === 0 ? 0 : -1000 + plies(v);
const better = (a, b) => key(a) >= key(b) ? a : b;
const moveValue = v => isLoss(v) ? win(plies(v) + 1) : isWin(v) ? loss(plies(v) + 1) : 0;   // for the side making the move
function showValue(v) {
        if (v === null || v === undefined) return '?';
        if (v === 0) return 'draw';
        return (isWin(v) ? 'win' : 'loss') + ' in ' + plies(v) + ' plies';
}

// ---------------------------------------------------------------- materials and their index (src/materials_6x6.hpp)

const CC = [];
for (let n = 0; n <= 64; ++n) { CC.push([1]); for (let k = 1; k <= n; ++k) CC[n].push(CC[n - 1][k - 1] + (k <= n - 1 ? CC[n - 1][k] : 0)); }
const C = (n, k) => k < 0 || k > n ? 0 : CC[n][k];

// the colex rank of x among the subsets of mask with as many squares (the squares of mask numbered from 0)
function rankIn(x, mask) {
        let r = 0, i = 0, j = 0;
        for (let s = 0; s < N; ++s) {
                if (!(mask >> s & 1)) continue;
                if (x >> s & 1) r += C(j, ++i);
                ++j;
        }
        return r;
}
function unrankIn(r, k, mask) {
        const sq = bits(mask);
        let x = 0;
        for (let i = k; i >= 1; --i) {
                let j = i - 1;
                while (C(j + 1, i) <= r) ++j;
                r -= C(j, i);
                x |= 1 << sq[j];
        }
        return x;
}

const DOM_WM = FULL & ~PROMO[0], DOM_BM = FULL & ~PROMO[1];

const materialOf = p => ({ wm: popcount(p.m[0]), wk: popcount(p.k[0]), bm: popcount(p.m[1]), bk: popcount(p.k[1]) });
const pad2 = n => String(n).padStart(2, '0');
const probeName = c => [c.wm + c.wk + c.bm + c.bk, c.wm + c.wk, c.bm + c.bk, c.wm, c.bm].map(pad2).join('-');
const stored = c => {                           // one of each pair of a material and its colour mirror
        const a = [c.bm, c.wm, c.bk, c.wk], b = [c.wm, c.bm, c.wk, c.bk];
        for (let i = 0; i < 4; ++i) if (a[i] !== b[i]) return !(a[i] < b[i]);
        return true;
};
const oneSided = c => c.wm === c.bm && c.wk === c.bk;
const sides = c => oneSided(c) ? 1 : 2;

// the colour mirror: the 180 degree rotation (square s <-> 17 - s), the colours swapped, the other side to move
const flip = x => { let y = 0; for (let s = 0; s < N; ++s) if (x >> s & 1) y |= 1 << (N - 1 - s); return y; };
const mirror = p => ({ m: [flip(p.m[1]), flip(p.m[0])], k: [flip(p.k[1]), flip(p.k[0])], stm: 1 - p.stm });
// a position as its material is stored
function buildPos(p) { const c = materialOf(p); return !stored(c) || (p.stm === 1 && oneSided(c)) ? mirror(p) : p; }

const indexes = new Map();
function matIndex(c) {
        const name = probeName(c);
        let mi = indexes.get(name);
        if (mi) return mi;
        const swm = C(popcount(DOM_WM), c.wm);
        const off = [];
        let men = 0;
        for (let r = 0; r < swm; ++r) { off.push(men); men += C(popcount(DOM_BM & ~unrankIn(r, c.wm, DOM_WM)), c.bm); }
        off.push(men);
        const e = N - c.wm - c.bm;
        const nk1 = e >= c.wk + c.bk ? C(e, c.wk) : 0, nk2 = e >= c.wk + c.bk ? C(e - c.wk, c.bk) : 0;
        mi = { c, off, nk1, nk2, size: men * nk1 * nk2 };
        indexes.set(name, mi);
        return mi;
}
function indexOf(mi, p) {
        const men = mi.off[rankIn(p.m[0], DOM_WM)] + rankIn(p.m[1], DOM_BM & ~p.m[0]);
        const free = FULL & ~p.m[0] & ~p.m[1];
        return men * (mi.nk1 * mi.nk2) + rankIn(p.k[0], free) * mi.nk2 + rankIn(p.k[1], free & ~p.k[0]);
}

// ---------------------------------------------------------------- the .dtm files (syzygy_layouts/package.hpp, tables.hpp)

const PAGE = 4096, LINE = 64, TOP = 512;
const u64 = (b, at) => { const v = new DataView(b.buffer, b.byteOffset + at, 8); return v.getUint32(0, true) + v.getUint32(4, true) * 2 ** 32; };
const u32 = (b, at) => new DataView(b.buffer, b.byteOffset + at, 4).getUint32(0, true);
const u16 = (b, at) => b[at] | b[at + 1] << 8;

// the grammar: 3 bytes per symbol, two 12-bit children; a terminal: its value and 0xfff
function grammarOf(p, n) {
        const left = new Uint16Array(n), right = new Uint16Array(n), len = new Float64Array(n), val = new Int32Array(n).fill(-1);
        const stack = [];
        for (let s0 = 0; s0 < n; ++s0) {
                stack.push(s0);
                while (stack.length) {
                        const s = stack[stack.length - 1];
                        if (len[s]) { stack.pop(); continue; }
                        const w = 3 * s;
                        const s1 = (p[w + 1] & 0xf) << 8 | p[w], s2 = p[w + 2] << 4 | p[w + 1] >> 4;
                        if (s2 === 0xfff) { len[s] = 1; val[s] = s1; stack.pop(); continue; }
                        if (s1 >= n || s2 >= n) throw new Error('grammar: bad symbol');
                        if (!len[s1]) { stack.push(s1); continue; }
                        if (!len[s2]) { stack.push(s2); continue; }
                        left[s] = s1; right[s] = s2; len[s] = len[s1] + len[s2];
                        stack.pop();
                }
        }
        return { left, right, len, val };
}

const M64 = (1n << 64n) - 1n;

class SubTable {
        constructor(file, e, front) {
                Object.assign(this, { file, isConst: e.isConst, constValue: e.constValue, positions: e.positions, W: e.codeBits, H: e.header });
                if (e.isConst) return;
                if (e.lineBytes !== LINE) throw new Error(file + ': lines are not 64 bytes');
                if (e.header !== 0 && e.header !== 3) throw new Error(file + ': a page header this reader does not know');
                this.hdrLines = e.header === 0 ? 2 : 3;
                this.datOff = e.off[4]; this.datLen = e.len[4];
                this.numPages = Math.ceil(this.datLen / PAGE);
                this.pri = [];
                for (let b = 0; b < this.numPages; ++b) this.pri.push(u64(front, e.off[3] + 8 * b));
                const nsym = u32(front, e.off[0]);
                this.g = grammarOf(front.subarray(e.off[0] + 4, e.off[0] + 4 + 3 * nsym), nsym);
                if (this.W === 0) {
                        const h = front.subarray(e.off[1], e.off[1] + e.len[1]);
                        this.minLen = h[0];
                        this.hoffset = new Array(65).fill(0); this.hbase = new Array(65).fill(0n);
                        for (let l = h[0], at = 2; l <= h[1]; ++l, at += 10) {
                                this.hoffset[l] = u16(h, at);
                                this.hbase[l] = BigInt(u32(h, at + 2)) | BigInt(u32(h, at + 6)) << 32n;
                        }
                }
                // a page inside the front part (a sub-table of one page): served from it
                this.inFront = this.datOff + this.datLen <= front.length ? front : null;
        }
        // the page of index x and x's position in it
        findPage(x) {
                let lo = 0, hi = this.numPages - 1;
                while (lo < hi) { const mid = (lo + hi + 1) >> 1; if (this.pri[mid] <= x) lo = mid; else hi = mid - 1; }
                return [lo, x - this.pri[lo]];
        }
        // the symbol holding position t of a line of Huffman codes (most significant bit first); t becomes its position in it
        huffInLine(b, at, t) {
                const g = this.g;
                const be32 = k => (b[k] << 24 | b[k + 1] << 16 | b[k + 2] << 8 | b[k + 3]) >>> 0;
                let code = BigInt(be32(at)) << 32n | BigInt(be32(at + 4));
                let ptr = at + 8, bitCnt = 0;
                for (;;) {
                        let l = this.minLen;
                        while (code < this.hbase[l]) ++l;
                        const sym = this.hoffset[l] + Number((code - this.hbase[l]) >> BigInt(64 - l));
                        const n = g.len[sym];
                        if (t < n) return [sym, t];
                        t -= n;
                        code = code << BigInt(l) & M64;
                        bitCnt += l;
                        if (bitCnt >= 32) { bitCnt -= 32; code |= BigInt(be32(ptr)) << BigInt(bitCnt); ptr += 4; }
                }
        }
        // the same for a line of W-bit codes (code k at bit W k; the last byte of the line: their number)
        codeInLine(b, at, t) {
                const g = this.g, W = this.W, n = b[at + LINE - 1];
                for (let k = 0; k < n; ++k) {
                        const bit = W * k, byte = at + (bit >> 3);
                        const s = ((b[byte] | b[byte + 1] << 8 | b[byte + 2] << 16) >> (bit & 7)) & ((1 << W) - 1);
                        if (t < g.len[s]) return [s, t];
                        t -= g.len[s];
                }
                throw new Error(this.file + ': position past the end of a line');
        }
        descend(s, t) {
                const g = this.g;
                while (g.len[s] !== 1) {
                        const a = g.left[s];
                        if (t < g.len[a]) s = a;
                        else { t -= g.len[a]; s = g.right[s]; }
                }
                return g.val[s];
        }
        async lookup(store, x) {
                if (this.isConst) return this.constValue;
                if (!(x >= 0 && x < this.positions)) throw new Error(this.file + ': index out of range');
                const [b, t0] = this.findPage(x);
                const page = await store.page(this, b);
                let t = t0, j = 0;
                if (this.H === 0) for (;; ++j) { const c = u16(page, 2 * j); if (t <= c) break; t -= c + 1; }
                else for (;; ++j) { const c = page[3 * j] | page[3 * j + 1] << 8 | page[3 * j + 2] << 16; if (t <= c) break; t -= c + 1; }
                const at = (this.hdrLines + j) * LINE;
                const [s, rel] = this.W === 0 ? this.huffInLine(page, at, t) : this.codeInLine(page, at, t);
                return this.descend(s, rel);
        }
}

const MAGIC = 'EGDBPK2';
const ENTRY = 120;                              // sizeof(PackEntry)

// a package file: its header, directory and front part (read once), its sub-tables by side to move
async function openPackage(source, path, c) {
        const head = await source.read(path, 0, 64);
        if (String.fromCharCode(...head.subarray(0, 7)) !== MAGIC) throw new Error(path + ': not a package');
        const subtables = u32(head, 8), frontBytes = u64(head, 16);
        const tag = String.fromCharCode(...head.subarray(32, 64)).replace(/\0.*$/s, '');
        if (tag !== 'international 6x6 dtm') throw new Error(path + ': a file for "' + tag + '", not "international 6x6 dtm"');
        const front = await source.read(path, 0, frontBytes);
        const side = [];
        for (let i = 0; i < subtables; ++i) {
                const a = 64 + ENTRY * i;
                const e = {
                        kind: u32(front, a), side: u32(front, a + 4), isConst: u32(front, a + 8) !== 0, constValue: u32(front, a + 12),
                        lineBytes: u32(front, a + 16), codeBits: u32(front, a + 20), header: u32(front, a + 24), pages: u32(front, a + 28),
                        positions: u64(front, a + 32), off: [], len: [],
                };
                for (let k = 0; k < 5; ++k) { e.off.push(u64(front, a + 40 + 8 * k)); e.len.push(u64(front, a + 80 + 8 * k)); }
                if (e.kind !== 1 || e.side >= sides(c) || side[e.side]) throw new Error(path + ': an unexpected sub-table');
                if (!e.isConst && e.positions !== matIndex(c).size) throw new Error(path + ': a sub-table of the wrong size');
                side[e.side] = new SubTable(path, e, front);
        }
        for (let s = 0; s < sides(c); ++s) if (!side[s]) throw new Error(path + ': a side is missing');
        return { path, side };
}

// ---------------------------------------------------------------- the store: open packages, a cache of pages, the lookups

class Store {
        constructor(source, { pages = 4096 } = {}) {
                this.source = source;
                this.packages = new Map();              // name -> Promise<package>
                this.cache = new Map();                 // "path:offset" -> Promise<Uint8Array> (least recently used first)
                this.maxPages = pages;
                this.values = new Map();                // fen -> value of a capture position (the search's result)
                this.reads = 0;
        }
        packageOf(c) {
                const name = probeName(c);
                let p = this.packages.get(name);
                if (!p) {
                        p = openPackage(this.source, 'dtm/' + name + '.dtm', c);
                        this.packages.set(name, p);
                        p.catch(() => this.packages.delete(name));
                }
                return p;
        }
        page(T, b) {
                const at = T.datOff + b * PAGE, n = Math.min(PAGE, T.datLen - b * PAGE);
                const k = T.file + ':' + at;           // the file's offset: the sub-tables of a file share it
                let p = this.cache.get(k);
                if (p) { this.cache.delete(k); this.cache.set(k, p); return p; }
                if (T.inFront) p = Promise.resolve(padded(T.inFront.subarray(at, at + n)));
                else { ++this.reads; p = this.source.read(T.file, at, n).then(padded); }
                this.cache.set(k, p);
                p.catch(() => this.cache.delete(k));
                if (this.cache.size > this.maxPages) this.cache.delete(this.cache.keys().next().value);
                return p;
        }
        // the value of a position for the side to move: the best of its captures if it has one, else one read
        async probe(p0) {
                if (!(p0.m[p0.stm] | p0.k[p0.stm])) return NO_MOVE;
                const ms = moves(p0);
                if (ms.length && ms[0].captured) {
                        const f = fenOf(p0);
                        let v = this.values.get(f);
                        if (v === undefined) {
                                v = this.best(ms);
                                this.values.set(f, v);
                                v.catch(() => this.values.delete(f));
                        }
                        return v;
                }
                const p = buildPos(p0);
                const c = materialOf(p);
                const P = await this.packageOf(c);
                return fromDepth(await P.side[p.stm].lookup(this, indexOf(matIndex(c), p)));
        }
        async best(ms) {
                if (!ms.length) return NO_MOVE;
                const vs = await Promise.all(ms.map(mv => this.probe(mv.next)));
                return vs.map(moveValue).reduce((a, b) => better(a, b));
        }
        // the position's value and every move with its value for the side making it, best first
        async analyse(p) {
                const ms = moves(p);
                const vs = await Promise.all(ms.map(mv => this.probe(mv.next)));
                const list = ms.map((mv, i) => ({ ...mv, value: moveValue(vs[i]) }));
                list.sort((a, b) => key(b.value) - key(a.value));
                const value = list.length ? list.map(x => x.value).reduce((a, b) => better(a, b)) : NO_MOVE;
                return { value, moves: list };
        }
}

function padded(b) {                            // a page and 64 zero bytes after it (a line is read a few bytes past its end)
        const out = new Uint8Array(PAGE + LINE);
        out.set(b);
        return out;
}

// ---------------------------------------------------------------- sources

// over HTTP: base is the store's URL (with a trailing slash), e.g. "dtm-store/" next to the page, or a bucket's URL
function httpSource(base) {
        return {
                name: base,
                async read(path, offset, length) {
                        if (length === 0) return new Uint8Array(0);
                        const r = await fetch(base + path, { headers: { Range: `bytes=${offset}-${offset + length - 1}` } });
                        if (r.status === 404) throw new Error('missing ' + path);
                        if (r.status !== 206 && r.status !== 200) throw new Error(path + ': HTTP ' + r.status);
                        let b = new Uint8Array(await r.arrayBuffer());
                        if (r.status === 200) b = b.subarray(offset, offset + length);  // a server without ranges: the whole file
                        if (b.length !== length) throw new Error(path + ': short read');
                        return b;
                },
        };
}

// the files of a folder the user picked (<input type=file webkitdirectory>): any file whose path ends in dtm/<name>.dtm
function filesSource(fileList) {
        const byPath = new Map();
        for (const f of fileList) {
                const rel = (f.webkitRelativePath || f.name).split('/');
                const i = rel.lastIndexOf('dtm');
                if (i >= 0 && i === rel.length - 2) byPath.set('dtm/' + rel[rel.length - 1], f);
        }
        return {
                name: 'local folder',
                count: byPath.size,
                async read(path, offset, length) {
                        const f = byPath.get(path);
                        if (!f) throw new Error('missing ' + path);
                        return new Uint8Array(await f.slice(offset, offset + length).arrayBuffer());
                },
        };
}

// a file over HTTP that zipSource can read as it reads a picked file: its size from a range request of one byte (the
// Content-Range header; a host such as R2 must expose it to the page: CORS), its bytes by range requests
async function httpFile(url) {
        const r = await fetch(url, { headers: { Range: 'bytes=0-0' } });
        if (r.status !== 206) throw new Error(url + (r.ok ? ': no range requests (or Content-Range not exposed)' : ': HTTP ' + r.status));
        const size = Number((r.headers.get('Content-Range') || '').split('/')[1]);
        if (!(size > 0)) throw new Error(url + ': no size in Content-Range');
        return {
                name: url.split('/').pop(), size,
                slice: (a, b) => ({
                        arrayBuffer: async () => {
                                const q = await fetch(url, { headers: { Range: `bytes=${a}-${b - 1}` } });
                                if (q.status !== 206) throw new Error(url + ': HTTP ' + q.status);
                                return q.arrayBuffer();
                        },
                }),
        };
}

// one zip file the user picked (or httpFile), read in place (no unpacking): its entries dtm/<name>.dtm (any folder above dtm/) must be
// stored uncompressed (zip -0, or Python's ZIP_STORED), so that each file is one stretch of the zip's bytes. Zip64 (over
// 4 GiB) included. The central directory is read once; each file's data offset from its local header on first use.
async function zipSource(file) {
        const slice = async (at, n) => new Uint8Array(await file.slice(at, at + n).arrayBuffer());
        const dv = b => new DataView(b.buffer, b.byteOffset, b.byteLength);
        const size = file.size;
        const tailLen = Math.min(size, 65536 + 22);
        const tail = await slice(size - tailLen, tailLen);
        let e = -1;                                     // the end of central directory record
        for (let i = tail.length - 22; i >= 0; --i) if (dv(tail).getUint32(i, true) === 0x06054b50) { e = i; break; }
        if (e < 0) throw new Error(file.name + ': not a zip file');
        let cdSize = dv(tail).getUint32(e + 12, true), cdOff = dv(tail).getUint32(e + 16, true);
        if (cdOff === 0xffffffff || cdSize === 0xffffffff) {    // Zip64: the locator just before, then the Zip64 record
                const l = e - 20;
                if (l < 0 || dv(tail).getUint32(l, true) !== 0x07064b50) throw new Error(file.name + ': a Zip64 file without its locator');
                const recAt = Number(dv(tail).getBigUint64(l + 8, true));
                const rec = await slice(recAt, 56);
                if (dv(rec).getUint32(0, true) !== 0x06064b50) throw new Error(file.name + ': no Zip64 record');
                cdSize = Number(dv(rec).getBigUint64(40, true));
                cdOff = Number(dv(rec).getBigUint64(48, true));
        }
        const cd = await slice(cdOff, cdSize);
        const D = dv(cd);
        const byPath = new Map();                       // dtm/<name>.dtm -> { local, size, data (offset, once known) }
        for (let i = 0; i + 46 <= cd.length && D.getUint32(i, true) === 0x02014b50; ) {
                const method = D.getUint16(i + 10, true);
                let csize = D.getUint32(i + 20, true), usize = D.getUint32(i + 24, true), local = D.getUint32(i + 42, true);
                const nlen = D.getUint16(i + 28, true), xlen = D.getUint16(i + 30, true), clen = D.getUint16(i + 32, true);
                const name = new TextDecoder().decode(cd.subarray(i + 46, i + 46 + nlen));
                for (let x = i + 46 + nlen; x + 4 <= i + 46 + nlen + xlen; ) {     // the Zip64 extra field
                        const id = D.getUint16(x, true), len = D.getUint16(x + 2, true);
                        if (id === 1) {
                                let y = x + 4;
                                if (usize === 0xffffffff) { usize = Number(D.getBigUint64(y, true)); y += 8; }
                                if (csize === 0xffffffff) { csize = Number(D.getBigUint64(y, true)); y += 8; }
                                if (local === 0xffffffff) { local = Number(D.getBigUint64(y, true)); y += 8; }
                        }
                        x += 4 + len;
                }
                const parts = name.split('/');
                if (parts.length >= 2 && parts[parts.length - 2] === 'dtm' && parts[parts.length - 1].endsWith('.dtm')) {
                        if (method !== 0 || csize !== usize) throw new Error(`${file.name}: ${name} is compressed; the zip must store the files (zip -0)`);
                        byPath.set('dtm/' + parts[parts.length - 1], { local, size: usize, data: null });
                }
                i += 46 + nlen + xlen + clen;
        }
        const dataOf = async f => {
                if (f.data === null) {
                        const h = await slice(f.local, 30);
                        if (dv(h).getUint32(0, true) !== 0x04034b50) throw new Error(file.name + ': a bad local header');
                        f.data = f.local + 30 + dv(h).getUint16(26, true) + dv(h).getUint16(28, true);
                }
                return f.data;
        };
        return {
                name: `${file.name} (${byPath.size} files)`,
                count: byPath.size,
                async read(path, offset, length) {
                        const f = byPath.get(path);
                        if (!f) throw new Error('missing ' + path);
                        if (offset + length > f.size) throw new Error(path + ': read past the end');
                        return slice(await dataOf(f) + offset, length);
                },
        };
}

return {
        N, W, H, ROW, COL, NB, PROMO, START_FEN,
        parseFen, fenOf, moves, hasCapture, materialOf, probeName, stored, mirror, buildPos, matIndex, indexOf, rankIn, unrankIn,
        win, loss, isWin, isLoss, plies, showValue, better, key, moveValue,
        Store, httpSource, filesSource, zipSource, httpFile,
};
})();

if (typeof module !== 'undefined') module.exports = egdb;
