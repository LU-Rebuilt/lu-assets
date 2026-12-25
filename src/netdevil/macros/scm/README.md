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

## Running a macro

The 1.10.64 client does not run these files. It only knows the extension, in its table of
resource types (`0x0184d840`), and has no "macro" string and no command names. A development
client has the command: `/runmacro <name>` ("Runs a macro from a file with the name provided and
the extension *.scm", `SlashCommandRunMacro`) reads `macros\<name>.scm`, splits it at line ends and
takes the lines one by one:

| Line | What happens |
|------|--------------|
| empty, or starts with `#` | nothing |
| `-p<n>` | from here on, `/pause <n>` is sent before every line |
| any other line that starts with `-` | nothing |
| everything else | sent exactly as if typed into the chat |

Spaces at the end of a line are cut first. A line without `/` is ordinary chat text, so
`Done!` at the end of a macro tells everybody around that it is done. Two of the files use `-p`:
`perftest_ag.scm` (`-p20`) and `perftest_spaceship.scm` (`-p10`), to stay longer at each place
of a performance test. What the server did with the commands is not in any client.
DarkflameServer has its own version (`RunMacro` in `DEVGMCommands.cpp`).

## Library model

`scm_parse` keeps every line as stored (`ScmFile::lines`: text and terminator);
`scm_write` writes exactly those lines, so edits reach the file and an unedited file
comes back byte for byte. `scm_commands()` returns the lines that start with `/` once a
leading byte-order mark and spaces/tabs are skipped. `scm_run_steps()` returns what running the
macro sends, each line with the pause before it. `scm_write` throws `ScmError` for a
line that would not read back as itself.

## Round trip

All 361 distinct non-empty `.scm` files round-trip byte for byte.

## References

- DarkflameServer (github.com/DarkflameUniverse/DarkflameServer): slash command handling
