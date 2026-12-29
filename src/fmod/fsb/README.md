# FSB (FMOD Sound Bank) Format

**Extension:** `.fsb`
**Used by:** The LEGO Universe client (98 files in audio/) to store audio sample data (MP3, PCM, etc.)

## Overview

FSB files are FMOD's sound bank format containing one or more audio samples. All 98 LU FSB files are encrypted with FMOD's cipher. After decryption, they are standard FSB4 format with sample headers and audio data.

## Encryption

LU's FSB files are fully encrypted (headers AND audio data).

```
Cipher: plaintext[i] = bit_reverse(ciphertext[i]) XOR key[i % key_len]
Key:    "1024442297" (10 ASCII bytes — FMOD project password as decimal string)
```

bit_reverse reverses all 8 bits of a byte (confirmed from fmodex.dll FUN_10040d7e).

## Binary Layout (after decryption)

### FSB4 Header (48 bytes)

```
Offset  Size  Type      Field
------  ----  ----      -----
0x00    4     u32       magic — 0x34425346 ("FSB4")
0x04    4     u32       num_samples — number of audio samples
0x08    4     u32       sample_header_size — total size of all sample headers
0x0C    4     u32       data_size — total size of audio data
0x10    4     u32       version — 0x00040000 for FSB4
0x14    4     u32       mode — options of the bank, not FMOD_MODE (see below)
0x18    8     u32[2]    bank_checksums — MD5 of the sample names, first 8 bytes
                        (see "Header checksums" below)
0x20    16    u8[16]    header_reserved (old name) — MD5 of the sample headers and this header
                        (see "Header checksums" below)
0x30    ...             (48 bytes total header)
```

### Per Sample Header (80 bytes base)

```
Offset  Size  Type      Field
------  ----  ----      -----
0x00    2     u16       size — total header entry size (base = 80)
0x02    30    char[30]  name — null-terminated sample name
0x20    4     u32       length_samples — duration in PCM samples
0x24    4     u32       compressed_size — compressed audio data size
0x28    4     u32       loop_start — in samples
0x2C    4     u32       loop_end — in samples
0x30    4     u32       mode — per-sample FMOD_MODE flags
0x34    4     u32       default_freq — sample rate in Hz
0x38    2     u16       default_vol — volume (0-255 raw)
0x3A    2     u16       default_pan — pan (0-255, 128=center)
0x3C    2     u16       default_pri — priority
0x3E    2     u16       num_channels — channel count
0x40    4     f32       min_distance — 3D min distance
0x44    4     f32       max_distance — 3D max distance
0x48    4     u32       var_freq — frequency variation (base 100)
0x4C    2     u16       var_vol — volume variation
0x4E    2     u16       var_pan — pan variation
```

When `size > 80`, extra bytes follow for codec-specific extended fields (not used in LU).

### Audio Data

Immediately follows all sample headers. Each sample's audio data is at the sum of the previous samples' compressed_size values, each rounded up to a multiple of 32 bytes.

## Bank options

`mode` at offset 0x14 is a set of options of the bank builder (the header writer of
`fmod_designercl.exe` 4.36.04 at `0x00403470` puts it together). 0x40 is always there. 0x02, 0x04,
0x08 and 0x10 follow four settings; the public FSB tools call them basic headers, encrypted,
big-endian samples and not interleaved, and 0x40 MPEG frames padded to 4 bytes. LU's banks have
0x44 (304 files) or, from older Designers, 0x40 (57). Both kinds are encrypted, so 0x04 does not
tell whether a file is.

## Header checksums

Both are written by FMOD Designer's FSB writer (`fsbank_file.cpp` in `fmod_designercl.exe` 4.32.09: `FUN_00402840` builds the bank, `FUN_004039b0` computes the bank checksum, `FUN_00403420` writes the header, `FUN_004031f0` each sample header). `fsb_writer.h` computes both.

- **`bank_checksums`** (offset 0x18, 8 bytes): the first 8 bytes of the MD5 of every sample's name run together, in sample order. A sample's name is its source file name without folders or extension, in full (the sample header keeps only its first 29 characters); a subsound built from several files gets `_et_al` appended. Designer 4.28 hashes the file name with its extension and four bytes of the sample's mode instead (`fsb_bank_checksum_428`). The FEV stores the same 8 bytes in its bank entry, as both come from the same names. `fsb_bank_checksum`; checked on the 96 1.10.64 banks whose FEV names every sample, and 107 banks of the 1.11 pre-release.
- **`header_reserved`** (offset 0x20, 16 bytes): the MD5 of the sample headers as written (without any padding after them), then of the 48-byte header with offsets 0x18-0x2F zero. The audio is not hashed. `fsb_header_md5`; matches all 98 1.10.64 FSBs and all 108 of the 1.11 pre-release. Two pre-release FSBs from an older Designer (sample names that keep their extension) do not match.

The reader keeps both as read, so files from other Designers still write back unchanged; `tests/fmod_audit.cpp` checks them against these rules.

## Version

All 98 LU client FSB files are **FSB4** format:
- Magic: `"FSB4"` (`0x34425346`)
- Version field (offset 0x10): `0x00040000`

FSB3 (magic `"FSB3"`) uses a different header layout and is not present in the LU client. The reader only supports FSB4.

## Sample header padding and audio layout

Two layout details matter for byte-perfect round-trip, both found while building the writer:

- **Sample-header padding**: the audio data starts at a multiple of 32 bytes. `sample_header_size` includes the zeros that make it so: with 48 bytes of file header and 80 per sample, 16 zeros for an even number of samples and none for an odd one. True of all 361 decrypted FSB4 files in the client history. `FsbFile::sample_header_padding` holds them as read; `fsb_header_padding()` gives the number.
- **Per-sample audio alignment**: each sample's data is its `compressed_size` bytes followed by zeros up to the next multiple of 32, so `data_size` is the sum of the padded sizes. MPEG data is whole frames that end exactly at `compressed_size` in 1.10.64 and the 1.11 pre-release. Multichannel MPEG (4 and 6 channels, early pre-release builds) holds one stereo stream per channel pair, their frames alternating, each frame zero-padded to 16 bytes; `fsb_mpeg_streams` splits them. The writer still keeps the audio region as one blob (`fsb_write`); `fsb_write_samples` builds it from per-sample data instead, which with the two checksum functions rebuilds every 1.10.64 bank byte for byte from its headers and samples alone.
- **Source length and loop points** (`fsb_source`, checked with Designer 4.32.09 builds): `length_samples` is the source length rounded up to whole MPEG frames. A sample a one-shot sound plays keeps the source's loop points: a WAV `smpl` loop region, or else 0 to the source's last frame, so `loop_end + 1` is the source length. A sample a looping sound plays has its points scaled to the padded length (`p * length_samples / frames`, rounded), and with no region gets 0 to `length_samples - 1`; the FEV waveform's `length_ms` (whole milliseconds, rounded down) then narrows the source length to a range in which every value builds the same bank.
- **Putting shipped audio back** (`fsb_replace_samples`): given a bank Designer built and, per sample, a replacement header and its encoded data, it swaps in the data and the fields that follow from it (`length_samples`, `compressed_size`, loop points, `mode`, `default_freq`, `num_channels`), recomputes `data_size`, and recomputes the header MD5 if the built bank carried one. Names, order, the bank checksum and every other header field stay as built. audio-tools' `fsb_splice` uses it so a rebuilt project keeps the shipped encoding of every unchanged sound; unchanged projects then rebuild every bank of 1.10.64 and the 1.11 pre-release byte for byte.

- **Adding and removing samples** (`fsb_build`, `fsb_new_sample`, in `fsb_swap.h`): builds a bank of any samples with the options of another. All 203 banks beside the projects of 1.10.64 and the 1.11 pre-release, taken apart and built again, are the same bytes. A new sample belongs at the place its file's path has among the others' (`fev_sample_place`); the later ones move up, and both the bank and the `.fev` get a new checksum.

## Another sound for a sample

`fsb_swap.h` makes a sound file into a sample for `fsb_replace_samples`:

- An `.mp2` or `.mp3` with a constant bitrate goes in as it is, without its tags. All 98 banks of 1.10.64 hold MPEG Layer II, its frames right behind each other. One bank of the 1.11 pre-release also has Layer III (sample mode `0x10000200` instead of `0x40200`); each of those frames is padded with zeros to a multiple of 4 bytes. Without the padding FMOD plays a single frame.
- Anything else goes in as 16-bit PCM (sample mode `0x10`), as in the one PCM bank of the 1.11 pre-release.

Every sample header has its own mode, rate and number of channels, and banks of the game mix up to five rates. PCM and MPEG do not go together, though (`fsb_mix_plays`). No bank has both, and the game's FMOD Ex 4.32.06 decodes all samples of a bank as its first one is encoded:

| The bank is | First sample MPEG, a later one PCM | First sample PCM, a later one MPEG |
|---|---|---|
| loaded into memory | crash | the MPEG samples are silent |
| streamed, or decompressed into memory | the PCM sample is noise | crash when an MPEG sample is opened |

So one sample as PCM means the whole bank as PCM. This comes from banks with one or more samples replaced, played by the game's own `fmodex.dll` and `fmod_event.dll` into a file.

Also note: a sample name that is exactly 30 characters fills the fixed name field with **no** NUL terminator (e.g. `GF_Gorilla_Breathing_Mad_1.wav`), so the reader bounds the name to 30 bytes rather than scanning for a NUL (which would overrun into the next field).

## Key Details

- Little-endian byte order
- Magic (decrypted): `0x34425346` ("FSB4")
- All 98 LU client FSBs use 80-byte sample headers (no extended codec fields)
- Full-file encryption: both headers and audio data must be decrypted
- Header checksums at offset 0x18-0x2F are MD5s of the sample names and headers (see "Header checksums" above)
- Volume is normalized from raw 0-255 to float 0.0-1.0 by the reader
- Pan is converted from raw 0-255 (128=center) to signed -128..127

## References

- lcdr/lu_formats (github.com/lcdr/lu_formats) — FSB format analysis
- Ghidra RE of fmodex.dll FUN_10040d7e — encryption cipher
