# FDB (client database) Format

**Extension:** `.fdb` (`cdclient.fdb`; `ivantest.fdb` up to 1.4.49)
**Used by:** the LEGO Universe client as its game data: items, NPCs, skills, missions and more

A read-only database file: tables of typed columns, with each table's rows in a hash table
on their first column. Everything is little-endian, and every pointer is a u32 offset from
the start of the file. There is no magic number or version.

## Layout

```
0x00  u32  table_count
0x04  u32  -> table entries

table entry (8 bytes each):
  u32  -> schema
  u32  -> row header

schema:
  u32  column_count
  u32  -> table name
  u32  -> columns: column_count x { u32 type, u32 -> column name }

row header:
  u32  bucket_count           a power of two, or 0 for an empty table
  u32  -> buckets: bucket_count x u32 -> first row link, 0xffffffff = empty

row link:
  u32  -> row info: { u32 column_count, u32 -> fields: column_count x { u32 type, u32 value } }
  u32  -> next row link in this bucket, 0xffffffff = end
```

| Type | Name | Value |
|------|------|-------|
| 0 | NOTHING | NULL; the value is 0 |
| 1 | INT32 | signed integer |
| 3 | REAL | 32-bit float |
| 4 | TEXT_4 | -> text |
| 5 | BOOL | 0 or 1 |
| 6 | INT64 | -> 8 bytes |
| 8 | TEXT_8 | -> text |

Types 2 and 7 do not occur in any file (the client's key lookup treats 7 like 6). A field has its column's type, or 0 for NULL.

**Text** is NUL-terminated Windows-1252 (`doesn\x92t`), padded to 4 bytes. The original tool
did not clear its buffer, so the padding often holds leftovers of other texts.
`FdbRow::text_padding` and `FdbTable::name_padding` keep them.

## Where a row goes

A row's bucket is the hash of its first field modulo `bucket_count`:

| Key type | Hash |
|----------|------|
| INT32 | the integer itself, unsigned |
| TEXT | Paul Hsieh's SuperFastHash of the text (`fdb_hash`) |
| INT64 | SuperFastHash of its 8 bytes; in 0.179.12, its low 32 bits |

The client does the same when it looks a key up (legouniverse.exe 0x00776950; the hash is
0x007727e0), and it holds for every row of all 16 known files. A row in the wrong bucket is one the
client cannot find by its key. Up to December 2026, `sqlite_to_fdb` used other hashes for text and
int64 keys, so FDB files it wrote before then need to be made again.

`bucket_count` is the number of different keys, rounded up to a power of two. In 8 to 10
tables of each file (ActivityRewards, Animations, mapIcon, ...) it is larger, which cannot be
worked out from the file; any number works for the client.

## Order in the file

From 0.185.20 on: the header, the table entries, then per table its schema, columns, table
name, column names, row header and buckets, then the rows, bucket by bucket and along each
chain. A row is its link, info and fields, then the texts and int64s its fields point at.
`fdb_write` writes this order.

0.179.12, the oldest file, differs: each table has 128 buckets, all its links come first,
then all infos, all fields, and last the texts, in an order that cannot be worked out from
the content.

## Corpus results

`corpus_roundtrip.py --ext .fdb` over all 16 distinct files:

| Files | `fdb_write(fdb_parse_full(file))` |
|-------|-----------------------------------|
| 15, 0.185.20 to 1.10.64 | byte-identical |
| 0.179.12 | the same tables in the newer order |

The 1.7.45 and 1.9.76 copies are SD0-compressed and carry 117 bytes of the pack file they
came from (starting with its `ff 00 00 dd 00` separator), so the sweep skips them. Their
SD0 data is complete; unpacked without those bytes, both are among the 15.

Going to SQLite and back also gives the same file, apart from the padding bytes and the
larger bucket counts, which SQLite has no place for.

## SQLite

`fdb_to_sqlite_direct` writes DarkflameServer's CDServer.sqlite schema; `sqlite_to_fdb` goes
back. Text bytes are copied as they are, so they are Windows-1252 in SQLite too
(`utf8_text` converts them, for programs that only show them). Values that
do not fit (an integer over 32 bits, text in a number column, an unknown column type) are
errors.

## References

- legouniverse.exe: CreateDataCache (0x00fae126), LoadFDBFile (0x00faa180), key to bucket
  (0x00776950), SuperFastHash (0x007727e0)
- lcdr/utils fdb_to_sqlite (github.com/lcdr/utils)
- DarkflameServer CDClient table usage (github.com/DarkflameUniverse/DarkflameServer)
