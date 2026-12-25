# ForkParticle effect description (.txt)

An effect is a folder under `res/forkp/effects/` holding one or more `.psb`
emitters and a `.txt` with the same name as the folder. The `.txt` places and
configures each emitter. All addresses are legouniverse.exe 1.10.64.

## How the client loads an effect

`ResourceCache::LoadEffectAssets` (0x010509c0):
1. Reads `forkp\effects\<path>.txt`.
2. Splits it into lines at CR/LF. Each line that starts with `EMITTERNAME: `
   (13 characters, case-insensitive) names the emitter
   `<folder of the .txt>\<rest of the line>.psb`.
3. If no line names an emitter, it loads `<path>.psb`, then `<path>1.psb`,
   `<path>2.psb`, … for as long as each file exists.
4. Keeps the emitter paths in a sorted set, so emitters load in path order.

`ParticleSystem::ProcessLoadedEffectData` (0x010db000) parses the `.txt` for
the current zone (`LevelGetZoneID`). It then looks up each loaded `.psb` by
its lowercased file name:
- A `.psb` with no matching record gets the defaults below.
- A record with no `.psb` is unused.

## Parser

`ParticleSystem::sub_010c8610`:
- Splits the text with `strtok` on `\n`. Blank lines vanish, and a `\r` stays
  on the end of its line.
- Tests each line with `strstr` against these keys, in this order; the first
  key found anywhere in the line wins:

  `EMITTERNAME TRANSFORM FACING ROT TRAIL TIME SE DS DIST DMIN MT CR PRIO: LOOP RSX`

- Reads the value from **the line start plus the key's length**, not from
  where the key matched, with `strtok` on `" :,\t\n"`.

The results of that rule:
- A key not at the start of its line is read from the wrong place.
  `lEMITTERNAME: flag` (3 shipped files) gives the record key `:flag`.
- A missing newline, as in `CR: 1000EMITTERNAME: x`, makes the line an
  EMITTERNAME line, so the CR value is lost.
- A TRANSFORM line with fewer than 16 values **ends the parse**: nothing after
  it is read. No shipped file has one.
- Lines that match no key (`A`, `MIN: 100`, …) are ignored.

EMITTERNAME starts a record:
- The key is the text after the first 12 characters, with every whitespace
  character removed, lowercased.
- If the key already exists, the following lines edit the existing record.
- Because spaces are removed, `dragonfire_floor glow_shock` never matches its
  `.psb` (whose name keeps the space), so that emitter runs on the defaults.

### Record (0x5c bytes, defaults from `sub_0045ca40`)

| Off | Tag | Parse | Default | Meaning |
|-----|-----|-------|---------|---------|
| 0x00 | TRANSFORM | 16 × atof | identity (0x0045cb04) | Row-major with row vectors (D3D): elements 12–14 are the position, element 15 is w (1) |
| 0x40 | PRIO | see below; capped (unsigned) at 10 | 1 | Detail level and draw bucket |
| 0x44 | DIST | atof, squared | 250² | Fade-out distance from the camera |
| 0x48 | DMIN | atof, squared | 0 | Fade out nearer than this (0 = off) |
| 0x4c | TIME | atof | 0 | With TRAIL: how long a particle must live to detach. **Not a start delay** |
| 0x50 | CR | atof | 50 | Stored, never used (see below) |
| 0x54 | FACING | atol | 0 | Only the sign is used (see below) |
| 0x58 | flags | atoi > 0 per tag | ROT | bit0 ROT, bit1 TRAIL, bit2 DS, bit3 SE, bit4 MT, bit5 LOOP, bit6 RSX |

The value after `PRIO:` is split at commas:
- A plain `N` sets the priority and parsing goes on.
- A `zone:N` entry whose zone is the current zone sets it and ends the list.

So `PRIO: 3,1100:0,4` gives 0 in zone 1100 and 4 anywhere else.

## What the fields do

Emitter instances are built in `sub_010ce480` → `sub_010ce390` →
`sub_010cdbf0`.

- **Creation.** An emitter is created only if `PRIO ≤` the particle detail
  level (ParticleSystem+0x1c) **and SE is 0**.
- **SE: sub-emitter.** It does not start with the effect. Another emitter whose
  `.psb` names it as its reference asset starts a copy on each of its particles
  (see "Child emitters" in the [psb README](../psb/README.md#child-emitters)).
- **TRANSFORM.** Copied to the instance (+0x70); its 4th row is the position
  (+0xb0).
  - Its rotation always applies: new particles are placed with the whole
    matrix (`sub_01097c60`).
- **ROT.** The emitter also turns with the object the effect is attached to
  (`UpdateEmitterTransform` 0x010a32e0 → `sub_01094910`). With ROT 0 it only
  follows that object's position.
- **MT.** Snaps the emitter to the terrain height
  (`LWOPhysicsGetTerrainHeight`, objects included) and flattens its rotation.
- **FACING.**
  - If ≥ 0, the instance takes its facing mode from the `.psb` emitter-info
    flags (+0x68).
  - If < 0, the mode is left as it is.
  - It is not an angle or a mode number. Shipped files use 0, and −1 once.
- **DIST / DMIN** (`sub_010d3260`).
  - The emitter is frustum-tested, and drawn while d² < 1.25·DIST² + 10000.
  - It fades out beyond DIST, or nearer than DMIN when DMIN > 0, by 1/60 for
    each frame drawn (not by time). Otherwise it fades back in.
  - Beyond the limit it is neither drawn nor updated. Once faded out, it starts
    over, or goes (see the psb README).
- **PRIO.**
  - Also the draw bucket index: 5 buckets, with overflow going to higher ones.
  - Values above 4 index past the buckets, although the parser allows 10.
- **TRAIL + TIME** (`sub_01098560`). A particle whose lifetime (not its
  age) is at least TIME is moved into world space on its first update, by the
  matrix of the object the effect is attached to. From then on it no longer
  follows that object. Shorter-lived ones keep following it.
- **LOOP** (`sub_010a1a30`). The emitter restarts when its timeline ends;
  otherwise it dies.
- **RSX** (`sub_01097c60`). Each particle has a 50% chance to be mirrored in X
  (its width is negated).
- **DS and CR do nothing.** `Emitter::SetUp` (`sub_010cdbf0`) copies them to the
  instance (bit 1 of +0x28, and +0x18). In the whole particle code (0x01092000 to
  0x010d5000) +0x28 is read in four places, for bits 0 (TRAIL), 3 (MT), 4 (RSX) and
  to set bit 2, never for bit 1, and no code reads an emitter's +0x18.

## API

- `effect_parse` / `effect_write` (effect_reader.h, effect_writer.h):
  - Lossless: every shipped file round-trips byte for byte.
  - Each `EffectEmitter` holds its block's raw lines plus typed fields, read
    with the client's rules and defaults.
  - A block starts at any line containing `EMITTERNAME`, as in the client.
  - `key` is the client's record key. `loaded` says whether the loader loads
    a `.psb` for the line.
  - An emitter whose typed fields were edited is written out from the fields
    instead of its raw lines.
- `effect_client_records(text, zone)` (effect_client.h): the client's records
  after merging, keyed as the client keys them, plus the loader's `.psb`
  names. `effect_client_record_for(view, "name.psb")` returns the record a
  `.psb` gets, or the defaults if none matches.

## Corpus

`tests/forkparticle/effect_corpus_check` runs over every distinct
`forkp/effects/**/*.txt` across all clients: 2,880 files and 15,850 emitter
blocks.
- All round-trip byte-identical.
- 4 loader names have no parser record. Their names contain a space:
  `dragonfire_floor glow_*`, `racing_fv_blowing candle`.
- 7 emitter lines are not loaded because a stray character precedes
  `EMITTERNAME`: gf_falls, flag, g09_s27_r_assem_suction6, broombotgroundfoam.
- 152 emitters use `zone:prio` lists.
- Flags set: ROT 15,243; LOOP 1,218; TRAIL 905; MT 208; SE 19; FACING < 0
  once; DS and RSX in none.
