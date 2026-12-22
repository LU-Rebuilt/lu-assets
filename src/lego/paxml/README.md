# PAXML (LEGO Palette) Format

**Extension:** `.paxml`
**Found in:** `res/BrickDefaults.paxml`; 2 versions of the file

## Overview

A PAXML file is a LEGO brick palette: bags of bricks with their materials. The client has
one, which lists 18 bricks that have more than one color, with the material of each extra
surface.

```xml
<PAXML versionMajor="1" versionMinor="0">
	<Bag>
		<Brick designID="30152" materialID="0" quantity="0">
			<SubMaterial surfaceID="0" materialID="40"/>
			<SubMaterial surfaceID="1" materialID="26"/>
		</Brick>
	</Bag>
</PAXML>
```

The 1.10.64 client reads it at `0x008f8c00` to `0x008f9400`. It also reads
`<Decoration surfaceID decorationID>` inside a brick, which neither version of the file has.
It does not read `quantity`.

## Reading and writing in lu-assets

`paxml_parse` keeps everything in order. The files are laid out by hand, so `paxml_write`
gives back the same content but not the same text. The XML tree (`common/xml`) gives back
the file byte for byte.
