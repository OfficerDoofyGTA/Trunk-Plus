# Build

The complete source of `TrunkPlus.asi` is in `src`: `TrunkPlus.cpp` and `sites.h`. It only needs the header files of the VISE SDK (`sdk/include` from the VISE 1.0.1 source).

Built with zig 0.17.1:

```
zig c++ -target x86_64-windows-gnu -std=c++20 -O2 -s -shared -I<VISE>/sdk/include src/TrunkPlus.cpp -o TrunkPlus.dll
```

Then rename `TrunkPlus.dll` to `TrunkPlus.asi`.

SHA-256 of the released `TrunkPlus.asi` (0.1.1):

```
57ab7855b1e375023ff57b8b43351764bb33b96f8732d938c5abfeecc1c22599
```

## What it does

- Reads `TrunkPlus.ini` next to the plugin.
- Checks that the game is version 1.0.2.1, by its build stamp and by the code that reads the item table. Otherwise nothing is changed.
- Changes the limits for ammo packs, explosives packs and vests in the game's item table in memory.
- Changes how many vests each of the three vest places in the trunk takes, also in memory.
- Changes the number 3 for body armor at three places in the game's script "shared", in memory. Each place is checked first with a hash of what should be there. If one does not match, none is changed.
- Gives the ammo pack a copy of its list of ammo with the MG in it, in the game's award table in memory. This is only done if the list looks exactly like the game's own.
- Sets the limits in a small thread right after the start, before the game reads a save.
- The original values are put back when the plugin is unloaded.
- Writes a few lines to the VISE log.

## What it does not do

- No internet access.
- No files are created or changed by the plugin itself, apart from the log lines through VISE.
- No other programs are started. It only reads and writes the memory of the game it runs in.
