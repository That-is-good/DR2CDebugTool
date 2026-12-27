# Death Road to Canada Debug Tool

A game memory debugging/modification tool for *Death Road to Canada*, built with **Qt6** and C++. It reads the target process memory to display and modify character attributes, entity states, global resources, and weapon data in real time. It is suitable for game research, mod development, or advanced player analysis.

> **⚠️ Note**  
> This tool is intended for learning, research, and legitimate debugging purposes only. Do not use it for any unauthorized purposes.

---

## ✨ Features

- **Process Management**  
  Enumerate all system processes, filter by name or PID, and attach with one click. Automatically detaches when the target process exits.

- **Character Panel**  
  - Displays basic information for all characters in the current party (name, perk, trait, description)  
  - The character drop-down marks current mission party members with **★**  
  - Real-time editing of **13 core stats** (morale, attitude, composure, charisma, etc.) with base/temporary/bonus values, plus "known" checkboxes  
  - Modify character resources (None, Food, Gas, Medical, Pistol, Rifle, Shotgun, Junk — 8 types)  
  - Edit the **weapon slot count (0–3)**, which maps to the native `carrying.slot_count` (useful for normalizing characters with fewer than 3 slots), and manage each slot (weapon ID, quantity, locked state)  
  - Adjust HP, speed bonus, gender, pet flags, and status flags

- **Entity Panel** (visual graphics view)  
  - Filter entities by area and display them as icons on a map grid  
  - Supports **Select mode** (click/rubber-band selection), **Resize/Zoom mode** (wheel zoom), and **Move mode** (drag canvas)  
  - In Select mode, entities can be **dragged directly** to a new position (coordinates are written back to memory on release)  
  - Right-click context menu provides:  
    - **Set as Center** (marks a target entity for later teleport/swap; the center entity is shown with a yellow circle marker)  
    - **Flags** (No Collision, Invisible/Unseen, Not Drawn, No Hit, No Pickup, Glow)  
    - **Edit Position / Velocity / Physics / Other** (numeric adjustment dialogs)  
    - **Teleport to Center** (move selected entities to the center entity's coordinates)  
    - **Random Swap** (randomly swap positions and areas among selected entities)  
    - **Clone** (duplicate selected entities)  
    - **Destroy** (remove entities)  
    - **Set as Player Entity** (set the selected entity as the current player entity)  
    - **New** (spawn Human, Zombie, Item, Projectile, Furniture, Pickup, Weapon, Vehicle, Special Pickup)  
    - **Set Render Layer** (set the camera area)  
  - The area drop-down dynamically shows areas that actually exist

- **Global (Mission) Panel**  
  - Modify global resources (8 types)  
  - Manage **15 storage weapon slots** (weapon ID and quantity)  
  - Script console

- **Script Console**  
  Send custom script commands to the game (requires support from the game's script system).

- **Scheduled Refresh**  
  Customizable refresh interval (default 500 ms); data is synchronized automatically. Refresh is paused while editing to avoid interfering with input.

- **Configuration Persistence**  
  Refresh frequency, language preferences, and other user settings are saved in `config.json`. Game function and global addresses are resolved from code signatures instead of fixed configuration offsets.

---

## 📦 Requirements

- **OS**: Windows (tested on Win10/11)
- **Build tools**:  
  - CMake 3.19 or later  
  - A C++17-compatible compiler (MSVC 2019+ / MinGW-w64 8.0+)
- **Qt version**: **Qt 6.5** or later (required components: `Core`, `Widgets`, `LinguistTools`)
- **Optional**: Qt Creator (recommended for project management and CMake integration)

---

## 🔧 Build and Run

### 1. Get the source
- Download source files.

### 2. Using Qt Creator (recommended)
- Open Qt Creator, choose **"Open Project"**, and select `CMakeLists.txt`.
- Select a Qt 6.5+ kit (e.g. `Desktop Qt 6.5.0 MinGW 64-bit`).
- Click **"Build"** (or press Ctrl+B). The generated executable will be under a subdirectory of `build/`.
- After building, you can find `DR2CDebugTool.exe` under `build/Release/` or `build/`.

### 3. Build the 32-bit Agent (required)
- `Agent/CMakeLists.txt` is a standalone project and **must** be built with a **32-bit MinGW** toolchain (the frontend is 64-bit):
  ```bat
  cmake -S Agent -B Agent/build -G "MinGW Makefiles" -DCMAKE_BUILD_TYPE=Release
  cmake --build Agent/build -j
  ```
- Outputs: `DR2CAgent.dll` (the injected module) and `DR2CInjector32.exe` (the 32-bit fallback injector).
- Keep both files next to `DR2CDebugTool.exe`. Optionally set the `DR2C_AGENT_DLL` / `DR2C_INJECTOR_EXE` CMake cache variables so they are copied automatically during the build.
- On attach, the Agent is injected automatically with a fallback chain (CreateRemoteThread → NtCreateThreadEx → 32-bit injector → thread hijack). If every method fails, the dialog lists each attempt with its error code — usually antivirus interference or insufficient privileges.

### 4. Deploy and run
- Run `DR2CDebugTool.exe` directly. If Qt dynamic libraries are missing, add Qt's `bin` directory to PATH or use `windeployqt`.
- On first run, `config.json` is generated automatically if it does not exist.

---

## 📖 Usage Guide

### Launch and Attach to Process
1. Start the tool. The process list is shown at the top of the main window.  
2. Enter a process name (e.g. `prog`) or PID in the filter box and press Enter to filter.  
3. Select the game process (usually `prog.exe`) from the drop-down list.  
4. Click **"Attach"**. The status bar shows the attach result and module base address.  
5. The tool begins automatic data refresh and enables the UI controls.

### Configure Memory Offsets
Click **"Settings"** to adjust pool counts, refresh frequency, and UI language. Game functions and global addresses are resolved from code signatures when attaching. If a signature is missing or ambiguous, the tool rejects the attach rather than using stale addresses.  
- Adjust the maximum counts for **Characters**, **Entities**, and **Weapons**.  
- Adjust the global refresh interval (milliseconds).  
- Switch the UI language (choose "System" or any loaded translation file; currently includes Chinese, English, and Japanese, and can be extended). A restart is required for the language change.
- Unsupported builds require updated and verified signatures; do not reuse fixed addresses from another build.

### Character Operations
- In the **"Character"** tab, select a character from the drop-down list.  
- All editable fields (text boxes, spin boxes, check boxes) can be modified directly and are written to memory automatically on commit.  
- The "Base / Temporary / Bonus" columns in the stats table can be edited by double-clicking; the effective value is calculated automatically. Note that "Temporary" values are usually controlled by status flags, so manually changing them is often not meaningful.  
- The "Known" column can be checked to change whether a character stat is known.  
- Clicking a weapon slot button opens the weapon selection dialog, where you can choose from the loaded weapon list. The dialog shows the real weapon sprite, raw stats (shot power, shot knockback, projectile radius, blast factor, reload, capacity, penetration, aim fields, etc.), and melee/ranged DPS derived from the native formula. The weapon-spawn preview also uses the real weapon sprite.  
- When modifying status flags (Status 1 / Status 2), it is recommended to understand their meaning bit by bit.
- Below the basic info, the current human character's **main event script (`main_events`)** pointer is shown. Click "Choose Script…" to pick and bind a template from the `.df` scripts read by the tool (probed with `find` against the live vocabulary by default; search and "show all script words" are supported).

### Weapon Damage and DPS Model
The right panel shows raw memory fields; DPS is derived from the native damage function (`sub_45DAE0`):

- **Damage per hit** = `floor(min(power × random 1..5, power_max))`. A normal projectile's `power_max` is written as **5.0** by the projectile initializer, so no weapon can remove more than 5 HP per hit; a higher `shot_power` only makes it more likely to reach the cap across the 5 rolls. Weapons with a scripted fire handler can rewrite this field (the mod's rifle overrides the first shot to 10 and measured 7 damage per hit); the dialog keeps the engine default of 5.0, so such weapons read higher in game than shown.
- **The firing cycle** of a gun is driven by `reload` (`cooldown` is melee-only); each shot spends `shell_count` rounds (0 counts as 1), each round fires `projectiles` pellets (0 counts as 1), and reload time is amortized over the effective capacity (`revolver` when non-zero, otherwise `ammo_max`).
- **Penetration has two layers.** Engine layer: each frame a projectile resolves against the nearest living target — if the target survives (hp > 0) the projectile is destroyed, if the target dies (hp ≤ 0) the game tests `(1 + random(0..8)/constant × shooter def) × shoot_thru > random(0..1)` to decide whether it keeps flying, and while flying its power does **not** decay (with `shoot_thru = 1.0` a single shot killed three 1-HP zombies and still removed 2 HP from a 1000-HP zombie behind them). Script layer: weapon scripts (the game's own `continue_pen` in `weapondef.df`, also reused by this mod's guns) spawn a new projectile at the old position when it goes FREE and budget remains, with power/knockback/`shoot_thru` × **0.82**, `power_max` back to 5.0 and a fresh `lasthit_id`, so the same zombie loses HP again (the original keeps its `lasthit_id` and cannot re-hit it); budget = `clamp((SHOOTING + bonus) / 3 + 1, 0, 3) + melee_jam_scale`, and a budget of 0 makes the first line of `continue_pen` destroy the projectile via `silentkillit`. The **“hits per shot” (1–3)** control models this extra script-layer hit.
- **Aiming**: weapons with `targeting = 1` get aim assist against zombies when the angle between the target and the aim direction is ≤ `range_cone × 0.5` (furniture never triggers it). There is no random hit chance — a projectile must geometrically touch the target.
- **Melee attack interval** = `clamp(cooldown, 0.6, 5.0)` seconds (further scaled by character stats; the tool assumes a factor of 1), so melee DPS is a theoretical ceiling that fatigue lowers in practice — melee is therefore not validated in-game.
- **Not included**: the native damage function does not read distance, so projectile power never decays in flight; perks are script-level modifiers of `hitcheck.power` (RETINA ×1.5, TRACHEA ×0.75, PANCREAS ×0.5, The Big Shot ×(1 + 0.17 × stat)) and are excluded from base weapon DPS; damage dealt to *other* targets by penetration is excluded from single-target DPS. Floating damage numbers are also clamped by the target's remaining HP, so measurements on low-HP targets read low by nature.
- **Tool limitation**: the entity and projectile lists only show living entities, so a killed target disappears the moment it dies and the post-kill penetration chain (hits on targets behind it) cannot be read from the tool; those conclusions come from static disassembly plus in-game shots such as the one that killed three 1-HP zombies through.

### Entity Operations (Visual View)
- In the **"Entity"** tab, first filter the area of interest via the "Area" drop-down (default is "All").  
- Three interaction modes are available at the top right of the view:  
  - **Select** (default): click or rubber-band select entities. After selection, use the right-click menu or drag them directly.  
  - **Resize/Zoom**: use the mouse wheel to zoom the view; useful for inspecting the overall layout.  
  - **Move**: drag to pan the canvas; convenient for browsing large areas.  
- Right-click any entity (or empty space) to open the context menu:  
  - If multiple entities are selected, most operations apply to all selected items.  
  - **"Set as Center"**: marks an entity as the target (used as the reference for later teleport/swap). The center entity is shown with a yellow circle marker.  
  - **"Flags"** submenu: batch enable/disable special properties (No Collision, Invisible, etc.). The displayed flag state is the logical AND of all selected entities.  
  - **"Edit Position / Velocity / Physics / Attributes"**: opens a dialog for precise numeric adjustment. The dialog shows the current values of the first selected entity.  
    > "Edit Attributes" and "New Entity" share the same dialog. In edit mode the type is locked (cannot be switched); you can adjust the sprite, hitpoints, AI state, cyoa/events/action scripts, as well as pickup amount/loot and vehicle component stats. AI state only applies to zombies; it is hidden and reset for other types.
  - **"Teleport to Center"**: moves selected entities to the center entity's coordinates.  
  - **"Random Swap"**: randomly swaps positions (including areas) among selected entities.  
  - **"Clone"**: duplicates selected entities at their current positions (if the type supports it).  
  - **"Destroy"**: completely removes entities.  
  - **"Set as Player Entity"**: sets the selected entity as the current player entity.  
  - **"New Entity…"**: spawns a new entity at the mouse position. The dialog shows sprite thumbnails or a weapon list grouped by category (Human / Zombie / Item / Projectile / Furniture / Pickup / Weapon / Vehicle / Special Pickup), and lets you set hitpoints, amount/loot and vehicle attributes directly, so no further editing is needed after spawning. When creating a **human**, the "Template" selector can copy any existing character (name, perk, stats, resources, weapons and script slots) instead of spawning a random one.  

    ![New Entity Dialog](new_entity.png)

    > **Note**: Non-character entities are displayed based on their sprite. If you create them via scripts or other means, assign a valid **Sprite ID** (via the "Edit Attributes" dialog).
    >
    > **Pickups**: besides `amount > 0` and `loot type != 0`, an item must also carry the same state as the game's `.as-pickup` script: subtype = 1, `walkover` = 1, `no_hit` = 1, `no_do_damage` = 1, mass = 0.1, `rad.z` = 2. The tool fills these automatically when writing a pickup; without them the item behaves like ordinary scenery and cannot be picked up. Loot order: 1 gas, 2 food, 3 medical, 4 bullet, 5 rifle shell, 6 shotgun shell, 7 junk.
    >
    > **Scripts**: the `cyoa / events / action` drop-downs list the game's built-in default scripts and script objects currently attached to live entities (script names cannot be resolved reliably, so they are shown as `0x…` addresses). Addresses can only be selected from the list, not typed manually. To bind a new script, click the adjacent "Choose Script…" button and pick from the `.df` script templates read by the tool (by default probed with `find` against the live vocabulary so only usable templates are listed; search or tick "show all script words"). The game interpreter binds it live and shows the resulting pointer address — immediately in Edit Attributes mode, or after spawning in New Entity mode. Leave "do not change" to keep the original value. Meaning: `cyoa` runs when a character actively interacts with the entity (choices/dialogue/shops), `events` runs when the game dispatches an event (hit, death, pickup, etc.), and `action` runs when another character performs an action on it (used/operated). They are independent and can all be set; pickups need no scripts.
    >
    > **Vehicles**: new vehicles default to a basic setup (chassis/engine/armour/speed = 1, repair 10, MPG 15) with 100 HP, and mass (`0x58`) is set to 1000, matching the game's own vehicle spawning. If the spawned vehicle still cannot be driven, the drivable state depends on mission-script data that the tool cannot reliably replicate.
  - **"Set Render Layer"**: sets the current area as the camera's render target. For example, after teleporting the player-controlled character to another area, use this function to set the new area as the render layer; otherwise the camera may stay stuck in the top-left corner.  
- While dragging entities, automatic refresh is paused. On release, the new coordinates are written back and refresh resumes. This also applies to multi-selection dragging.

### Global (Mission) Operations
- The **"Global"** tab shows global resources and storage weapons.  
- The character panel's drop-down marks current party members with **★**; member names are automatically synchronized from character data.  
- Resource tables can be edited directly. Click the table after editing to trigger the write.  
- Storage weapon slots are arranged as button + quantity spin box pairs. Click the button to choose a weapon ID, and use the spin box to adjust the quantity (range 0–999).

### Script Console
- In the command input box at the bottom of the "Global" tab, enter DeathForth code (e.g. `spawn ...`) and press Enter to send it.
- Because the game supports UTF-8, commands may contain Unicode characters (the game's built-in console cannot input such characters).
- The output panel above the input echoes every sent command and whether it was accepted; the script's own output still appears in the game's console.
- `↑` / `↓` browse command history, `Tab` completes word names from the game's `deathforth/*.df` (and mod `.df`) scripts, and the text above the caret is completed in place.
- Built-in commands (prefixed with `/`, never sent to the game): `/help [keyword]` searches both kinds (native words are marked callable, script words show file/line), `/words [keyword]` lists script words only, `/native [keyword]` lists native words only, `/history` shows this session's commands, `/clear` empties the output panel.
- Native words come from `prog.exe`'s registration table and are callable directly. Script words come from `.df` files; only words in the root namespace can be typed directly — internal words (blurb/event scripts) will report `not found`, which is expected. Tab completion prefers native words.

---

## 🗂 Project Structure

| File/Directory | Description |
|-----------|------|
| `mainwindow.cpp/.h/.ui` | Main window UI and logic, including all signals/slots, data refresh, and modification operations |
| `Setting/addrsetting.cpp/.h/.ui` | Offset settings dialog; manages configuration read/write |
| `Memory/memorymanager.cpp/.h` | Low-level wrappers for process enumeration, attach/detach, memory read/write, entity allocation/free, etc. |
| `Memory/gamedatareader.cpp/.h` | Reads/writes game data structures (characters, entities, global state, etc.) according to offsets |
| `Delegates/spinboxdelegate.cpp/.h` | Delegate that provides a QSpinBox editor for tables |
| `WeaponDialog/weapondialog.cpp/.h` | Weapon selection dialog; shows the sprite, raw stats, damage expectation capped at `power_max = 5.0`, and DPS (including the penetration chain and “hits per shot”) |
| `Languages/` | Qt translation files (`.ts`; supports English, Chinese, and Japanese) |
| `config.json` | Automatically generated/read configuration file; stores offsets, refresh interval, language, etc. |
| `CMakeLists.txt` | Main CMake project configuration file |

---

## ⚠️ Notes

- **Game Version Compatibility**: Offsets may change with game updates. If data looks incorrect, update the offsets via the "Settings" function (you can relocate them with tools such as Cheat Engine).  
- **Stability**: Memory modification carries a risk of crashing. Back up your saves in advance. If the game crashes, simply restart the game; the tool does not need to be restarted.  
- **Editing Conflicts**: While editing fields, automatic refresh is paused to prevent input interruption caused by data overwrites. However, do not use other memory modification tools at the same time to avoid conflicts.  
- **Read-Only Use**: If you only need to view data, avoid accidentally modifying fields; by default, any UI change is written to memory immediately.  
- **Language Support**: UI languages are loaded dynamically from the translations directory, supporting the system language and all available translation files (currently Chinese, English, and Japanese). You can switch freely in Settings and add custom translations.  
- **Destroying an Entity vs Deleting a Character**: Executing **"Destroy"** in the Entity panel only removes the entity object in the game world (such as a character model or item model). It does **not** release the character data (character slot) bound to that entity.
- **Exit and Reattach**: On normal exit or when switching target processes, the tool asks the Agent to stop and unload `DR2CAgent.dll`, removing the SDL event watch, exception handler and mutex registered during injection so the next injection starts cleanly.

---

## 🤝 Acknowledgements

- Thanks to Rocketcat Games and Madgarden for creating this excellent game.  
- This tool is based on reverse-engineering research; structure definitions reference publicly available community information and personal analysis.

---

## 📜 License

This project is for personal learning and research use only. Commercial use or use for infringement is prohibited.  
Unmodified official releases may be freely distributed. If you modify and distribute it, the original author assumes no responsibility.