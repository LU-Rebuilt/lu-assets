# RGV (Gating Options) Format

**Extension:** `.rgv`
**Found in:** `res/gating/GatingOptions.rgv`; one version of the file, in several clients up to 0.189.15

## Overview

The file lists the ways content could be gated, so it only shows up from a certain release or
during an event: major releases, version numbers and holidays. The 1.10.64 client does not
have it.

```xml
<GatingOptions>
	<HolidayEvent id="3">
		<HolidayEventTag type="N/A"/>
		<HolidayEventTag type="Halloween_2010"/>
	</HolidayEvent>
</GatingOptions>
```

| Group | id | Values |
|---|---|---|
| MajorRelease | 1 | `MajorReleaseTag`: N/A, Beta2, Live1 to Live5 |
| ReleaseVersion | 2 | `ReleaseVersionID`: N/A, 186 to 191 |
| HolidayEvent | 3 | `HolidayEventTag`: N/A, Halloween_2010, Christmas_2010, ... |

## Reading and writing in lu-assets

`gating_parse` keeps the groups and their values in order. The file is laid out by hand, so
`gating_write` gives back the same content but not the same text. The XML tree
(`common/xml`) gives back the file byte for byte.
