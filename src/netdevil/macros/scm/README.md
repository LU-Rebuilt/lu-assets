# SCM (Slash Command Macro) Format

**Extension:** `.scm`
**Found in:** `res/macros/` (e.g. `100items.scm`, `agachieves.scm`, `perftest_ag.scm`)

## Overview

An SCM file is a plain-text list of chat slash commands, one per line, that a tester or
GM runs in one go (`/runmacro` appears in the files themselves). The commands are the
client's and server's debug/GM commands: `/gmadditem`, `/spawn`, `/completemission`,
`/addmission`, `/pause`, `/setflag`, `/teleport`, `/loadcam`, ...

## Text Layout

```
#Sentinel
/gmadditem 12020
/setinvsize 200
/pause 2
/completemission 1946
```

## What the client files contain

Measured over all 361 distinct non-empty `.scm` files in the client history:

- Every line ends in CRLF; 137 files have no newline after the last line
- 35,775 lines start with `/` (49 different command names), plus two commands indented
  by one space and one after a byte-order mark. The commonest:
  `/gmadditem` (22,063), `/spawn` (4,911), `/completemission` (3,581), `/addmission`
  (3,158), `/pause` (437), `/setemotelockstate` (333), `/setflag` (259). A few are
  misspelt in the files (`/completmission`, `/setatrr`, `/setsttr`).
- 3,687 lines end in spaces or tabs
- Besides commands: 149 `#` lines (headings like `#Sentinel`, `##Rooting`), 893 blank or
  whitespace-only lines, and 16 other lines: notes (`These are a sample of Forbidden
  Valley items`, `Done!`, `Finished`), ten `-` lines (`-Zen Bamboo Model`, `-p10`) and
  `a/teleport -500 -500`
- The two indented commands are ` /setinventorysize 1000`; the byte-order mark starts
  `halloweenmodels.scm` (UTF-8 EF BB BF, then `/gmadditem 11511`)

The 1.10.64 client does not run these files. It only knows the extension, in its table of
resource types (`0x0184d840`), and has no "macro" string and no command names. `/runmacro` is
a server command, so how `#`, `-` and other lines are treated was up to the server, which we
do not have. DarkflameServer has its own version (`RunMacro` in `DEVGMCommands.cpp`).

## Library model

`scm_parse` keeps every line as stored (`ScmFile::lines`: text and terminator);
`scm_write` writes exactly those lines, so edits reach the file and an unedited file
comes back byte for byte. `scm_commands()` returns the lines that start with `/` once a
leading byte-order mark and spaces/tabs are skipped. `scm_write` throws `ScmError` for a
line that would not read back as itself.

## Round trip

All 361 distinct non-empty `.scm` files round-trip byte for byte.

## References

- DarkflameServer (github.com/DarkflameUniverse/DarkflameServer): slash command handling
