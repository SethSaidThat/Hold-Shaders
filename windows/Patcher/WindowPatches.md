# Windows NG · Window tables v1

Windows NG for desktop Skyrim SE and AE reads patches at game startup. A patch supplies measured panes. The renderer still checks the actual placed references. The kit contains sample rows for two fictional plugins and a separate example of arch aliases. These examples are for patch authors.

## Where a patch goes

Under Data/SKSE/Plugins/LivingWindowsNG, write to one uniquely named directory, for example Patches/80-Synthesis/. Leave the five shipped tables and Live.ini in place. The reader loads the root first, then immediate subdirectories of Patches in ascending, case-sensitive UTF-16 filename order. Use a two-digit numeric prefix to choose priority. The last valid matching entry wins. No nested search or hot reload. Restart Skyrim after regenerating a patch.

Use UTF-8 with real tab delimiters, one header row, dot decimals, LF or CRLF, and no field quoting. A UTF-8 BOM, blank lines and lines starting with # are accepted. Copy the exact case and column order of the example headers. Fill every column. Use a dash for unused descriptive text. Include only the tables you need.

## Detecting support

Read Version.tsv in the installed root before generating a patch. Copy this file into your patch folder.

```tsv
format	version
WindowsNG	1
```

The number is the table format, independent of the DLL version. If the root marker is missing, an older DLL may be installed. A patcher should ask for a compatible Windows NG build before emitting custom IDs. The new reader itself accepts unversioned v1 tables for backward compatibility. A present but unreadable, malformed or unsupported version skips that folder.

## Mapping records to files

Each folder has its own optional Plugins.tsv. Mappings never carry into another folder. The following example uses one full and one light plugin.

```tsv
prefix	plugin
05	Example.esp
06	Light.esp
```

Use two hexadecimal digits per prefix. Prefixes 00 through 04 always mean Skyrim.esm, Update.esm, Dawnguard.esm, HearthFires.esm and Dragonborn.esm in that order. Assign 05 through FD to other files. FE and FF are reserved. Split larger sets into multiple self-contained folders. Write plugin filenames with the extension and no path. A malformed name, reserved prefix or duplicate prefix invalidates a patch folder. In the root it drops custom mappings and keeps the five built-in mappings. An unavailable plugin only invalidates rows that reference it.

For each form, use the file that originally defines the record and its local FormID. Use the winning override for placement and geometry. Write exactly eight hex digits, two for the file prefix and six for the local ID, without 0x. For example, 05001234 refers to local 001234 in Example.esp. For a light file, 06000ABC refers to local ABC. Strip the runtime FE and light slot before encoding. The reader uses the loaded file's light status, including ESL-flagged ESPs. Full IDs must be 1 through FFFFFF, light IDs 1 through FFF. Runtime slots can change without rewriting these IDs. Regenerate the survey when the winning layout or record identities change.

## Matching a replacement wall to a measured arch

Starting with desktop Live 1.0.17 and Windows Only 1.0.6, a patch can supply an optional ArchAliases.tsv. Use it when a replacement wall or exterior shell keeps the original window geometry. Leave the actual replacement base in Windows.tsv or Exterior.tsv so placement checks still match the game. The alias selects the glass profile only. It does not create a pane, move the window, edit a form or alter a door.

For example, use the following Plugins.tsv for the two sample overhauls.

```tsv
prefix	plugin
05	JK's College of Winterhold.esp
06	Eli_Breezehome.esp
```

Place ArchAliases.tsv beside Plugins.tsv in the same patch directory.

```tsv
base	original
0505709A	00083171
0505709B	0008316B
050F9E13	0010967E
0515B084	000775AF
051375E5	00077606
06005E06	0003EE46
```

Both columns take **base** FormIDs. Use a custom prefix (05–FD) for the replacement and a built-in prefix (00–04) for the original. Use local IDs from your installed plugin versions. Verify the glass dimensions, material and placement before reusing a profile. The view from the street checks both the shell and the inside wall. If both bases changed, add both mappings. Keep the surveyed width and height in the pane tables. For example, the Hall of Countenance pane 00083185 stays at 86.4 × 62.56 in the table. Its matched indoor frame expands to 114 × 69.2 before adding the curved top. This particular opening is inside-only in the stock survey.

Prefixes resolve separately for each directory. A mapping applies to every matching instance of that resolved base across the combined tables. The last valid entry wins. Missing plugins, invalid IDs, attempts to remap masters and chains of aliases are skipped. Each arch still checks its own dimensions, style and other fitting rules. A changed opening needs a new survey. Older readers ignore the optional file. The table format stays at v1.

## Combining tables

The common key is cell, ref, x, y, z in interior space. Reuse the exact coordinate strings across tables. The reader resolves file IDs, multiplies each single-precision coordinate by 100 and rounds to the nearest integer, with midpoint ties away from zero. A new key adds a pane. A matching key replaces that table's data. A change to an interior center produces a new key. To retire the original pane, include its old key in Remove.tsv.

- Windows.tsv defines a pane in a room. Supply the paired entrance references (door and linked), the placed interior reference and its base, both centers and unit normals, scale and the reference transform. Use verified or candidate for a paired pane. Use outward for an inside-only view. The shipped Live.ini enables candidate and outward rows. Material is diamond, sash or clear.
- Exterior.tsv matches the interior key to the exterior worldspace, placed shell, shell base and transform. Use status candidate and an exterior normal aligned with the room's outbound normal. Bias is 0 to 6. Supply all non-overlapping spans for a key in one folder, even when replacing just one section. A full pane has u0 = 0 and u1 = 1. The first valid span supersedes the earlier group. Later overlapping spans in the same folder are ignored.
- Shelter.tsv sets rain and snow exposure separately from 0 to 1. Supply a shell ID or a dash. A pane without a shelter entry stays dry.
- Sun.tsv uses a 221-character uppercase hex visibility mask, 13 rows of 17 samples in row order. A pane without a valid mask stays shaded. Sun and Guards entries need a matching shelter key.
- Guards.tsv supplies an enabled owner and up to six blocking references. Use 00000000 for each unused blocker. Hearthfire house cells require HearthFires.esm construction guards. Other rooms can use guards from custom plugins.

Use game units, world reference positions and Euler angles in radians for the placement checks. For a relocated exterior, update the outside target in Windows.tsv as well as the shell and opening in Exterior.tsv. If the building moved to another worldspace, use the winning worldspace and linked reference. Recheck shelter and sunlight after a move. The tables describe window placement only. New buildings need a working cell and a matched pair of entrance references.

## Removing or moving an opening

Put an optional Remove.tsv in the same patch folder as your other tables. Each row identifies one **old** pane. Use the original interior cell, placed interior reference and interior center. Translate the two form prefixes through this folder's Plugins.tsv. You can copy the first five columns from the old Exterior.tsv or extract the five fields by name from Windows.tsv.

```tsv
cell	ref	x	y	z
05ABCDEF	06000FFF	-257.3521000	-631.1000000	155.5000000
```

The example retires the old shop window at z = 155.5. Windows.tsv places its replacement at z = 187.5. To hide a pane without replacing it, supply only the removal and the applicable metadata. To keep other panes on the same reference, omit their keys. Wildcards and partial keys are invalid.

The reader discards all earlier data for that exact key, including every exterior span, shelter, sun and guard record. It then applies the current folder's ordinary tables. A replacement at the same key therefore starts with no inherited data. Include all relevant rows for the new pane. Later folders can add the pane again. Removing the patch and restarting restores the earlier data.

Only emit removals for verified changes in the current load order. A removal with a valid vanilla key can still hide that pane if a replacement row fails to resolve. Regenerate the patch when removing an overhaul. This feature changes only the live view. It leaves the original building and glass meshes intact.

For diagnostics, search the SKSE plugin log for Living Windows. Unavailable plugins, invalid manifests, unsupported versions, bad table headers and unresolved IDs are reported during loading. Confirm both directions in game before distributing a survey.
