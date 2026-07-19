# CAN Bus Slave Generator

Desktop app (Electron) that generates configured `CanBusSlave` Arduino projects
without hand-editing firmware source. Replaces the old Python/Tkinter
generator, which is kept as a backup at
`../SlaveConfigGenerator_python_legacy` until this app is verified.

## Source-of-truth architecture

The generator never edits firmware logic. Every time you press **Create**, it:

1. Copies the current `CanBusSlave_next_gen` project folder as-is.
2. Renames the copied folder and its `.ino` file to match the Slave (e.g.
   `CanBusSlave_ID_1_Front_Controller`).
3. Rewrites only `slave_config.h` inside the copy: `SLAVE_ID`, `SLAVE_NAME`,
   `DEVICE_COUNT`, `DEVICE_NAMES`, `DEVICE_CURRENT_LIMIT_A`, and
   `DEVICE_DEFAULT_ON`, plus the fixed hardware pin/calibration arrays resized
   to match how many devices you configured.
4. Leaves every other file (`slave_can.cpp`, `slave_device.cpp`,
   `slave_protocol.cpp`, the `.ino`, headers) byte-for-byte identical to the
   source project.

Because the source project is copied fresh on every run, updating
`CanBusSlave_next_gen` automatically changes what future generated projects
contain. `CanBusSlave_next_gen` is the single source of truth — this app never
writes into it.

Fixed hardware (not editable in the UI, shown under **Advanced**):

- CAN TX: GPIO22, CAN RX: GPIO21, CAN speed: 25 kbps
- Device output pins: GPIO33, GPIO25, GPIO26, GPIO27, GPIO13
- Device current sensor pins: GPIO36, GPIO39, GPIO34, GPIO35, GPIO32

## Requirements

- macOS
- [Node.js](https://nodejs.org) 18 or later (includes `npm`)

## Terminal instructions

### 1. Open Terminal

Applications → Utilities → Terminal (or Spotlight: `Cmd+Space`, type
"Terminal").

### 2. Navigate to the project folder

```bash
cd ~/Documents/Arduino/SlaveConfigGenerator
```

### 3. Install dependencies

```bash
npm install
```

### 4. Run the app in development

```bash
npm start
```

The app window opens. On first launch:

1. Under **Source firmware project**, click **Choose…** and select your
   `CanBusSlave_next_gen` folder (defaults to
   `~/Documents/Arduino/CanBusSlave_next_gen` if it exists — the app remembers
   your choice after that).
2. Under **Save generated projects to**, confirm or change the output folder
   (defaults to `~/Documents/Arduino`).
3. Fill in each Slave card: name, ID, number of devices, and per-device name /
   current limit / default state. Use **+ Add Slave** for additional Slaves.
4. Press **Create**.

Generated projects are written to the output folder, one subfolder per Slave,
e.g.:

```
~/Documents/Arduino/CanBusSlave_ID_1_Front_Controller/
~/Documents/Arduino/CanBusSlave_ID_2_Rear_Controller/
```

### 5. Open a generated project in Arduino IDE

Arduino IDE → File → Open… → select the generated `.ino` file (it has the
same name as its containing folder, which Arduino IDE requires).

### 6. Package a standalone app (optional)

```bash
npm run build
```

Output goes to `dist/`. This step needs `electron-builder`, already listed in
`devDependencies`.

## Saving / loading a configuration

**Save Configuration** and **Load Configuration** (bottom of the summary
panel) store/restore the Slave list as JSON so you can reuse a batch of Slave
definitions later. Nothing is saved automatically — only the last-used source
and output folder paths persist between runs.

## Debug logging

Verbose logging (project copy/generate steps) is off by default. Enable it
for a single run with:

```bash
SCG_DEBUG=1 npm start
```

Logs print to the Terminal window running `npm start`, not to the app UI.

## Project structure

```
SlaveConfigGenerator/
├── package.json
├── src/
│   ├── main.js              Electron main process: windows, IPC, dialogs, settings
│   ├── preload.js            Narrow contextBridge API exposed to the renderer
│   ├── renderer/
│   │   ├── index.html
│   │   ├── app.js            UI state, rendering, validation wiring
│   │   └── styles.css
│   └── services/
│       ├── validation.js      Field/shape validation rules (no Node/Electron deps)
│       ├── configWriter.js    slave_config.h rewriting logic
│       └── projectGenerator.js  Filesystem copy/rename/generate + rollback
└── README.md
```

Electron security: `contextIsolation` is enabled, `nodeIntegration` is
disabled and `sandbox` is enabled in the renderer; all filesystem access goes
through the `preload.js` bridge into `main.js`.
