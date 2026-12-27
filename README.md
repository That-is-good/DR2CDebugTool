# Death Road to Canada Debug Tool

## 📖 Full Documentation (Language Versions)

- [English Version](./Readme/EN.md)  
- [中文版本](./Readme/ZH_CN.md)  
- [日本語版](./Readme/JA.md)

Each language version contains detailed feature descriptions, usage guides, project structure, and important notes.

---

> A real‑time memory debugging and editing tool for *Death Road to Canada*, built with **Qt6** and C++.  
> While the game is running, you can view and modify character attributes, entity states, global resources, and weapon data – useful for game research, mod development, or advanced data analysis.

---

## ✨ Key Features

- **Process Management** – enumerate system processes, filter by name/PID, attach/detach with one click; automatically detaches when the target process exits
- **Character Editing** – modify 13 core attributes (base/temp/bonus + known flag), 8 resources, weapon slot count (0–3, native `carrying.slot_count`) and slot contents (weapon ID, quantity, lock), health, speed, gender, pet, and status flags; party members are marked with **★** in the character drop-down
- **Weapon Inspection** – the weapon picker shows the actual weapon sprite plus raw stats (shot power, shot knockback, projectile radius `+0x114`, blast factor, reload, capacity, penetration, projectiles, aim fields, etc.) and melee/ranged DPS derived from the native formula `floor(min(power × 1..5, power_max))` with `power_max = 5.0`; a “hits per shot” control (1–3) covers penetration in two layers — the engine keeps a projectile flying after a kill based on `shoot_thru` with no power decay (one shot killed three 1-HP zombies and still took 2 HP off a 1000-HP zombie), while weapon scripts (the game's own `continue_pen`, reused by this mod's guns) spawn a new projectile at that point with power/knockback/`shoot_thru` × 0.82, `power_max` back to 5.0 and a fresh `lasthit_id`, so the same zombie loses HP twice; weapon entities spawned from the panel preview their real sprite
- **Entity Visualization** – display entities as icons on a map grid; support select / zoom / pan modes; **drag‑and‑drop to move entities** (single or multi‑selection); right‑click menu offers:
  - Set as Center (target marker with yellow circle)
  - Flags (no collision, invisible, not drawn, no hit, no pickup, glow)
  - Edit Position / Velocity / Physics / Other
  - Teleport to Center, Random Swap, Clone, Destroy, Set as Player Entity
  - Spawn (9 types: Human, Zombie, Item, Projectile, Furniture, Pickup, Weapon, Vehicle, Special Pickup)
  - Set Render Layer
  - Area drop-down dynamically lists existing areas
- **Global Resources** – adjust 8 resource types (food, gas, medical, etc.) and manage 15 storage weapon slots
- **Script Console** – send in‑game script commands (supports UTF‑8 characters)
- **Auto Refresh** – customisable refresh interval (default 500 ms); automatically pauses while editing to avoid conflicts
- **Persistent Configuration** – refresh rate and language preferences saved in `config.json`; game functions and global addresses are resolved from code signatures

🖼️ Screenshots

![Character Panel](./Readme/character.png)

![Weapon Panel](./Readme/weapon.png)

![Entity Panel](./Readme/entity.png)

![New Entity Dialog](./Readme/new_entity.png)

![Mission Panel](./Readme/mission.png)

---

## 🚀 Quick Start

### Requirements
- Windows 10/11
- CMake 3.19+, C++17 compiler (MSVC 2019+ / MinGW‑w64 8.0+)
- 32‑bit MinGW‑w64 (required for the injected Agent)
- Qt 6.5+ (components: `Core`, `Widgets`, `LinguistTools`)

### Build
Download source files.
Open `CMakeLists.txt` with Qt Creator, select a kit with Qt 6.5+, and click “Build”.  
The executable will be generated under `build/Release/` or `build/`.

The Agent is a separate 32‑bit project (`Agent/CMakeLists.txt`) and must be built with a 32‑bit MinGW toolchain:

```bat
cmake -S Agent -B Agent/build -G "MinGW Makefiles" -DCMAKE_BUILD_TYPE=Release
cmake --build Agent/build -j
```

It produces `DR2CAgent.dll` (injected module) and `DR2CInjector32.exe` (fallback injector).  
Keep both next to `DR2CDebugTool.exe`, or set the `DR2C_AGENT_DLL` / `DR2C_INJECTOR_EXE` CMake cache variables to copy them automatically.

### Run
Launch `DR2CDebugTool.exe` directly (if Qt DLLs are missing, use `windeployqt` or add Qt’s `bin` directory to your PATH).  
After startup, select the game process (usually `prog.exe`) from the process list and click “Attach” to begin.

On attach the Agent is injected automatically, trying several methods in order (CreateRemoteThread → NtCreateThreadEx → 32‑bit injector → thread hijack).  
If all of them fail, the dialog lists every attempt with its error code — in most cases it is antivirus interference or insufficient privileges.

---

## ⚠️ Important Notes

- This tool is built based on reverse‑engineering of a specific game version; offsets may change with game updates – adjust them via the “Settings” dialog.
- Memory editing carries a risk of crashes; please back up your save files beforehand.
- **Destroying an entity** in the Entity panel only removes the game‑world object (model, item, etc.); it does **not** release the bound character slot.
- When spawning non‑character entities (items, projectiles, furniture, etc.), you usually need to set a valid **Sprite ID** via the “Edit Other” dialog, otherwise they may not render correctly.
- This tool is intended for personal learning and research only. Commercial use or any action that infringes upon others’ rights is prohibited.
- Unmodified official releases may be freely redistributed. If you distribute a modified version, you assume all responsibility.

---

## 📜 License

This project is for personal learning and research purposes only. Commercial use or any form of infringement is strictly prohibited.  
For full license details, please refer to the license statements in each language document.

---

For questions or suggestions, feel free to open an Issue or submit a Pull Request.