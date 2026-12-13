# Third-party notices

ShadesMenu's own code is under the PolyForm Noncommercial License 1.0.0 (see `LICENSE`).
The parts below belong to other people and keep their own licences.

## Code that ships in this repository

| Part | Where | Licence | Owner |
|---|---|---|---|
| Lua 5.4 | `third_party/lua` | MIT (`third_party/lua/LICENSE`) | Lua.org, PUC-Rio |
| Kerosene addon SDK header | `third_party/kerosene_sdk` | MIT (`third_party/kerosene_sdk/LICENSE`) | ACDevkit and the Kerosene contributors |
| ViceHook headers | `third_party/kerosene_sdk/vicehook` | MIT (`LICENSE` and `NOTICE.md` in that folder) | 0x000NULL / Ethan Aldrich |
| Heavy Weight addon | `addons/heavy-weight` | GPL-3.0-or-later (`LICENSE`, `LICENCES.txt`, `CREDITS.txt` in that folder) | sweetbellly and the projects named in its `CREDITS.txt`; ScriptHookVI port and the changes marked "ShadesMenu:" by nass01900, also GPL-3.0-or-later |

Heavy Weight is a separate program. It is built into its own DLL (`HeavyWeight.dll`), ShadesMenu only loads it at run
time through the Kerosene addon API, and none of its code is compiled into `ShadesMenu.asi`. The PolyForm terms do not
apply to it; the GPL terms do not apply to the rest of ShadesMenu.

## Code ported into ShadesMenu

Several ShadesMenu features are ports of features from **Kerosene 0.11.0-alpha** (MIT):
Body Shape Pro, Player+ (Heat Clear, First Person, Fight As, Animal Controls), Police & Service Vehicles,
Teleport Landing and Locations, Wear Their Look, Wardrobe 2 and its item catalog
(`src/data/imported/wardrobe_catalog.inc`, `src/data/imported/tracker_presets.inc`).
Each ported file says so in its header.

```
MIT License

Copyright (c) 2026 ACDevkit and the Kerosene contributors (https://github.com/ACDevkit/Kerosene, https://kerosene.gg)

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
```

Within those ports, credit also goes to the Kerosene contributors named in the file headers
(Gamen0ut for the heat and siren research, Marek-Codex for nitrous) and to **VISE** by letilav0 (MIT) for offsets.

## Ideas, research and data

- **ScriptHookVI and the Nod Renderer SDK** by Travers (MIT). The runtime ships in the release zip with its licence.
- **SixM** by CodingRule (MIT): the Lua runner follows its design. No SixM code is included.
- **Pocket-iOS for GTA VI** by FaZeBuns (MIT): game facts used by the In-Game Phone feature.
- **rage.tools**: the GTA VI natives database used for native names and hashes.
- **GTA VI NativeDB** by modpapi (CC BY 4.0): native names.
- **GTA VI Landmarks Data**, gtadb.org and contributors (CC BY 4.0, https://map.gtadb.org): the positions in
  `samples/ShadesData/locations.txt`, reformatted. See `samples/ShadesData/THIRD_PARTY_LICENSES.txt`.

ShadesMenu is a fan project. It is not affiliated with Rockstar Games or Take-Two, and no game files are included.
