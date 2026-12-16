# Patcher manifests

`versions/trunk.txt`, `hotfix.txt`, `frontend.txt`: text files the patcher uses to check and
download the install. `[name]` lines start sections; `manifest_parse` reads the `[files]`
section, one file per line:

```
path,size,md5,compressed_size,compressed_md5,line_md5
client/res/BrickPrimitives/LOD2/57563.g,24692,2325857c0ea65093abc636d4fe6869bf,10174,6a7f80cab22a12c206e129cab3d51ded,4600e11982012b55dc00316f710a4b30
```

`size`/`md5` describe the installed file, `compressed_size`/`compressed_md5` its `.sd0`
download. A pack record's `uncompressed_size` and `uncompressed_hash` hold the same size and
MD5 as the manifest line.

`PackManifestIndex` names pack records: it indexes every path by its pack key
([pk/README.md](../pk/README.md#pack-key)) and, for a record, returns the path whose key, MD5
and size match. That is how a tool tells apart two paths that share a key.
