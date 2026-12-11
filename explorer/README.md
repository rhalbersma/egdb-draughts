# 6×6 position explorer

A board in the browser with the exact value of every position of 6×6 international draughts and of each of its moves,
read from the `.dtm` probe files of a store (`tbgen`). The opening tree, any set-up position, and a line played to the
end of the game by the best moves. No server-side code: the page decodes the files itself.

| file | what |
|---|---|
| `egdb.js` | the rules, the index of the materials and the `.dtm` decoder: a port of `src/egdb_6x6.cpp` (moves), `src/materials_6x6.hpp` (index), `syzygy_layouts/` (package, pages, Huffman codes, grammar) and `tbgen/tbgen.cpp` (lookup) |
| `index.html`, `app.js` | the page: board, moves with their values, the line (in the URL), set-up mode, best move, play to the end |
| `check.html` | the check against `tbgen probe` (below) |

## Using it

**On this machine, with a local server** (reads the store in place):

```bash
python3 scripts/serve_explorer.py ~/projects/solving_6x6/build/international-6x6
```

then open <http://localhost:8036/>. Python's own `http.server` will not do: the page reads 4 KiB pages of the files
with HTTP range requests, and the script serves those.

**From a download, without a server:** one zip of the store's `dtm/` folder, stored uncompressed (the files are
compressed already; zip would gain nothing):

```bash
cd ~/projects/solving_6x6/build && zip -0 -r international-6x6-dtm.zip international-6x6/dtm
```

(6.58 GB for international 6×6, Zip64; the `.wdl` files are not needed). The user opens the page (github.io, or
`index.html` from disk) and chooses that zip file: the page reads its directory and then the pages of the files inside
it in place (`File.slice`), without unpacking and without uploading anything. An unpacked folder works as well
(**choose database folder**).

**From a host:** `?store=<url>` with the URL of that same zip (e.g. on an R2 bucket) reads it in place with range
requests: one object to upload and keep, the same file as the download. `?store=<url>/` (ending in `/`) reads
`<url>/dtm/<name>.dtm` instead. The host must allow the page's origin (CORS) and expose `Content-Range`, e.g. for R2:

```json
[{ "AllowedOrigins": ["https://rhalbersma.github.io", "http://localhost:8036"], "AllowedMethods": ["GET", "HEAD"],
   "AllowedHeaders": ["Range"], "ExposeHeaders": ["Content-Range", "Content-Length"], "MaxAgeSeconds": 86400 }]
```

## A lookup

A position whose side to move has no capture is one read: the material's file (its colour mirror when that is the one
stored), the sub-table of the side to move, the page by a binary search in the page index, the line from the page
header, the symbol from the line's Huffman codes, the value by walking down the grammar. A capture position (a
don't-care in the `.dtm`) is the best of its captures, recursively, as `tbgen probe` does it. Each file's front part
(directory, grammars, page index) is read once; pages are cached (4,096 of them, least recently used out). A position
and its moves take tens of page reads and a few hundred milliseconds from a local disk.

## The check

```bash
python3 scripts/explorer_check.py build/international-6x6-tbgen ~/projects/solving_6x6/build/international-6x6
```

writes 700 random positions (2 to 12 pieces, half of them 9 to 12) with `tbgen probe`'s values of each position and of
every move to `explorer/check.json`; <http://localhost:8036/check.html> compares the explorer's with them (`check.html?store=<zip url>`: read from the
zip). Result on the international 6×6 store: 700 positions, 1,992 moves, 0 differ (240 files), from the files and from
the zip alike.
