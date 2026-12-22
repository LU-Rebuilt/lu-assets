# NetDevil Formats

Proprietary formats created by NetDevil for the LEGO Universe client.

| Directory | Format | Description |
|-----------|--------|-------------|
| [archive/pk/](archive/pk/) | PK (.pk) | NDPK archive — packed asset containers with SD0 compression |
| [archive/sd0/](archive/sd0/) | SD0 | Segmented zlib compression used inside PK archives |
| [archive/pki/](archive/pki/) | PKI (.pki) | Pack index — maps CRC hashes to pack files |
| [database/fdb/](database/fdb/) | FDB (.fdb) | Flat database — CDClient game data (converts to SQLite) |
| [common/ldf/](common/ldf/) | LDF | Key-value config format (text and binary variants) |
| [zone/luz/](zone/luz/) | LUZ (.luz) | Zone files — scenes, paths, transitions, spawn points |
| [zone/lvl/](zone/lvl/) | LVL (.lvl) | Scene/level files — objects, environment, particles (old flat and chunked layouts) |
| [zone/terrain/](zone/terrain/) | Terrain (.raw) | Heightmap terrain with texture layers and decorations |
| [zone/lutriggers/](zone/lutriggers/) | LU Triggers (.lutriggers) | XML trigger event/command definitions |
| [zone/aud/](zone/aud/) | AUD (.aud) | XML audio configuration per scene |
| [zone/evc/](zone/evc/) | EVC (.evc) | XML light, fog and sky settings per scene |
| [zone/hfv/](zone/hfv/) | HFV (.hfv) | Object groups saved from the level editor (XML) |
| [gating/](gating/) | RGV (.rgv) | Release and event gating options (XML) |
| [audio/seq/](audio/seq/) | SEQ (.seq) | Sound sequences of an early client |
| [audio/ndaudio/](audio/ndaudio/) | NDAudio (.dat) | NDAudioMixer.dat (mixer programs, per-category volume/filter/reverb) and NDAudioMetaEvents.dat (meta event sets → FMOD event GUIDs) |
| [zone/zal/](zone/zal/) | ZAL (.zal) | Zone asset lists (plain text) |
| [zone/ast/](zone/ast/) | AST (.ast) | Extra files ("A:") and objects ("L:") a zone needs (plain text) |
| [macros/scm/](macros/scm/) | SCM (.scm) | Slash-command macros (plain text) |
