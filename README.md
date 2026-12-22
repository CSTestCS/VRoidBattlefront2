# VRoid Battlefront II

A mod for the Steam version of **Star Wars Battlefront II (2005)** that replaces any soldier or hero with your own VRoid (`.vrm`) avatars.

**[Download `dist/VRoidBattlefront2.zip`](dist/VRoidBattlefront2.zip)**, drag its `GameData` folder into the game folder, and drop `.vrm` files into `GameData/VRoid/Units/<faction>/<unit>/`. No installer, no command prompt. The full player guide is [package/README.txt](package/README.txt).

- Any number of avatars per unit; one is picked at random for every spawn
- Uses the unit's own animations, or Mixamo `.fbx` clips per game, per unit or per avatar
- Keeps the avatar's proportions and scales it to the unit's height
- Full meshes and textures, with no triangle or avatar cap; free memory is what decides
- Hair, skirts and accessories use the avatar's own VRM spring-bone physics and colliders
- Changes none of the game's files

> **Status:** tested with real VRM files, a real Mixamo clip, the game's stock human animations and a simulated game process. It has not yet been run inside the actual game.

## How it works

| Part | Source | What it does |
| --- | --- | --- |
| `VRoid Converter.exe` | `src/converter` | Reads the user's own game files for each unit's skeleton, bind pose and height. Rigs, decimates and atlases each avatar and writes model, texture, skeleton and animation `.lvl` files to `VRoid/Cache`. |
| `dinput8.dll` | `src/loader` | Passes DirectInput through, runs the converter when something changed, loads the avatars a mission needs, derives one soldier class per avatar and picks one at random in `Build`. Simulates spring bones per soldier (`src/common/physics.h`) and draws hair and cloth as extra models, so the engine's 128-bone limit does not apply. Raises the full-detail soldier budget and the bone matrix pool in memory. Disables itself if the game does not match what it expects. |

Building needs Linux and mingw-w64: `./build.sh`. `tests/mockgame.cpp` emulates the engine structures the plug-in touches; `tests/physics_test.cpp` checks the simulation.

Engine details were learned from the community projects OpenSWBF2/swbf2decomp, BF2GameExt and swbf-unmunge. No game assets are included. Third-party code: cgltf, stb, ufbx, meshoptimizer (licences in `third_party`).
