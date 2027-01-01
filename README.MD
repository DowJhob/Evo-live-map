# Evo Live Map 2.0

Live RAM map editing, data logging and ROM patching for Mitsubishi Lancer Evolution ECUs (Evo 7/8/9 over K-line, Evo X over CAN), with OpenPort 1.3 and OpenPort 2.0 cables.

This is a **fork of [DowJhob/Evo-live-map](https://github.com/DowJhob/Evo-live-map)** ("livemap", by eulle@ya.ru). The original engine (DMA protocols, adapter drivers, definition-file parser) is still the heart of the program. Version 2.0 adds a new desktop interface, a headless engine (`livemap-core`), EvoScan-compatible logging, a ROM patcher, native wideband support, Evo X over CAN, and a long list of fixes, most of them about making live writes to the ECU safe. The changes are listed in full below.

![Evo Live Map 2.0: two live maps side by side, the engine's current cell in teal, edited cells marked in amber, and a block of the ignition map selected](docs/screenshots/live-map.png)

<sub>Screenshots show the real 2.0 interface running on simulated ECU data.</sub>

> **RAM edits are temporary.** Everything you change in the Live Map lives in the ECU's RAM and is lost at key-off. When a map is right, copy the values into your ROM in ECUFlash (or the Patcher) and flash it.

---

## Contents

- [Credits](#credits)
- [What's new in 2.0](#whats-new-in-20)
- [What you need](#what-you-need)
- [Getting it](#getting-it)
- [Quick start](#quick-start)
- [Definition files](#definition-files)
- [Live Map](#live-map)
- [Logger](#logger)
- [Wideband](#wideband)
- [Patcher](#patcher)
- [Evo X](#evo-x)
- [Live-write safety (DMA protection)](#live-write-safety-dma-protection)
- [Fixes to the original project](#fixes-to-the-original-project)
- [Building from source](#building-from-source)
- [How it fits together](#how-it-fits-together)
- [Test status](#test-status)
- [License](#license)

---

## Credits

Evo Live Map 2.0 stands on other people's work:

- **DowJhob (eulle@ya.ru / eulle@yandex.ru)**: original author of Evo-live-map / livemap: the DMA protocol layer, the J2534, FTDI and serial adapter drivers, the ECUFlash-style definition files with RAM attributes, the map model, the original wideband readers, the patcher and hex editor groundwork. Original project and Discord: [github.com/DowJhob/Evo-live-map](https://github.com/DowJhob/Evo-live-map), [Discord](https://discord.gg/MSFSn5ywRv).
- **John Banks (jcsbanks)**: the Mitsubishi DMA live-tuning and logging code (2008), published on EvolutionM.net. The `jcsbanks` protocol is the default and is what Tephra v7 DMA ROMs use. His original posts and source are kept in [`asm/jcsbanks`](asm/jcsbanks).
- **Orion4096 / nanner55**: the stock-DMA protocol implementation and the `nanner55` live patches and XDFs.
- **Tephra**: Tephra v7 ROM mods (with jcsbanks DMA) and the Evo X TephraX live-tune ROMs that Evo X writes depend on.
- **Contributors to the original project**, including cap9qd (pull request #7), l2r99gst (TephraMod definition files) and kurkulon (the 93270019 definition style).
- **EvoScan**: Evo X Mode23 logging and the EvoScan data-item file format and CSV layout that the Logger reads and writes.
- **Tactrix**: OpenPort 1.3 / 2.0 hardware and ECUFlash, whose definition format livemap extends.
- Libraries: Qt 5.15, QWT, QHexEdit, FTDI D2XX, Tauri 2.

The original READMEs are kept: [English](enREADME.MD) and [Russian](docs/README.original.ru.MD).

---

## What's new in 2.0

**New interface**
- A new Windows desktop app (Tauri) with five tabs: **Connect & Setup**, **Live Map**, **Logger**, **Patcher**, **About**. A dark theme, a plain-English log with timestamps, and an option to show technical lines.
- The engine runs as a separate process, `livemap-core`, using the same C++ sources as the classic app. The classic Qt Widgets app (`livemap.pro`) still builds from this repository and gets the same engine fixes.

**Live Map**
- Split views: auto, single, side by side, stacked and 2x2. Any map can pop out into its own window.
- The teal cell follows where the engine is running, and an amber bar marks cells you changed.
- **Multi-cell editing**:
  - Drag, Shift+click or Shift+arrows to select an area. Ctrl+click adds single cells, a row or column header selects that line, and Ctrl+A selects the whole map.
  - PgUp/PgDn step every selected cell, and Shift steps ten times.
  - Each map has its own **Step** (a fixed value or a percent), remembered between sessions.
  - Typing `1.5` sets every selected cell, `+0.5` adds, `*1.05` multiplies and `/2` divides.
- Every write is checked, read back from the ECU and confirmed before the screen shows it (see [Live-write safety](#live-write-safety-dma-protection)).

**Logger**
- Reads EvoScan's own data-item files from your EvoScan install and logs those channels straight from ECU memory over DMA, through the ROM's MUT table. The CSV is in EvoScan's format.
- Live charts for any channel, the live RAM values (the map axes) and wideband.

**Wideband**
- Built-in readers for **AEM** (9600 baud text), **Innovate MTS** (LC-1, LC-2, MTX-L) and **PLX iMFD** (SM-AFR) on any serial port, and for an Innovate controller on the **OpenPort 2.0's wideband jack**. You can also read wideband through the ECU (a MUT channel with a voltage-to-AFR preset).
- Wideband feeds the AFR readout and is logged as `WideBandAF` / `WideBandLambda`, as in EvoScan.

**Patcher**
- Applies ECUFlash-style patches (bloblist tables in a definition XML) to a **ROM file**, not the ECU. It shows each patch's state, applies and undoes them, and saves a copy. The help panel shows how a patch is structured.

**Evo X**
- A new CAN transport for the Evo X through a J2534 cable (OpenPort 2.0): ISO 15765 at 500 kbit/s, Mode 0x23 memory reads for logging and live values, and Mode 0x3D writes for live tuning on TephraX-style live-tune ROMs. It replaces the unfinished `evoX-DMA` port.
- The Logger reads EvoScan's Mode23 items by address. [docs/EvoX-logging.md](docs/EvoX-logging.md) explains what the ROM must allow and what can and can't be logged.

**Safety and fixes**
- OpenPort 1.3 works: it now connects and initialises, and it is listed once in the adapter list (details below).
- A full sanity pass over the live-map read and write path. Bad reads are no longer shown as data, and bad values are no longer written (details below).

---

## What you need

| | Evo 7 / 8 / 9 | Evo X |
|---|---|---|
| Bus | K-line (MUT / ISO 9141) | CAN (ISO 15765, 500 kbit/s) |
| Cable | OpenPort 1.3 (FTDI D2XX or its COM port), OpenPort 2.0 (J2534), or another FTDI K-line cable | OpenPort 2.0 or another J2534 CAN cable |
| ROM | A DMA ROM: Tephra v7 (jcsbanks DMA) or a ROM with the jcsbanks or nanner55 live patches applied | Mode23 enabled (Mode23 ROM edit or a RAX patch) for logging; a live-tune ROM (TephraX style) for live map writes |
| Live maps | A definition file with `RAM_addr` on the maps (see below) | A definition file with `RAM_addr`, written for your live-tune ROM |

Windows 10 or 11. Install the driver for your cable: the Tactrix driver for OpenPort 2.0, and the FTDI D2XX driver for OpenPort 1.3 (`ftd2xx.dll` ships with the app).

Definition files are included for these ROMs: 80700010, 88570008, 88582714, 88592714, 88592715, 90550001, 90552701, 93270019, 96262709, 96532706, 96533706, plus `evo7base.xml`. Any other ROM needs its own (see [Definition files](#definition-files)).

---

## Getting it

**Source** for 2.0 is on the [releases page](../../releases) and on `master`.

**Windows builds** of the new app are made by GitHub Actions. They aren't attached to the release yet because the original project has no license file. They will be added as soon as that's settled (see [License](#license)). Until then you can [build from source](#building-from-source).

The app folder looks like this:

~~~
EvoLiveMap\
  evo-live-map.exe        the app
  core\
    livemap-core.exe      the engine (started by the app)
    ftd2xx.dll, Qt DLLs
    xml\                  definition files and patches
~~~

---

## Quick start

![Connect & Setup: adapter, ECU type, RAM patch protocol, wideband source, and the connection log](docs/screenshots/connect-setup.png)

1. Plug in the cable and turn the ignition **on** (engine off is fine).
2. Start `evo-live-map.exe`. On **Connect & Setup**, pick:
   - **Cable**: the OpenPort 1.3 shows once, by name.
   - **ECU type**: Evo 7/8/9 or Evo X.
   - **RAM patch in the ROM**: `jcsbanks` (Tephra v7 and jcsbanks DMA ROMs), `nanner55` (stock-DMA patched ROMs) or the Evo X CAN protocol.
   - **Wideband** (optional): see [Wideband](#wideband).
3. Press **Connect ECU**. The app reads the ROM ID and loads `core\xml\<ROM ID>*.xml`.
4. Open **Live Map**, tick the maps you want, and start editing. Open **Logger** to record.

Your choices are remembered, so next time you only press **Connect ECU**. If a map can't be read in full at connect, it is left out and the log says so. Reconnect to try again.

---

## Definition files

Live maps are described in ECUFlash-format XML with two extra attributes. Name the file after the ROM ID (for example `88592715-elm.xml`) and put it in `core\xml`.

~~~xml
<table name="High Octane Fuel Map" category="Fuel" address="37b4d" type="3D" level="4"
       swapxy="true" scaling="AFR" RAM_addr="FFFFA04D">
    <table name="Load" address="4fdc" type="X Axis" elements="18" scaling="Load" RAM_mut_number="0x00"/>
    <table name="RPM"  address="4fb4" type="Y Axis" elements="15" scaling="RPM"  RAM_mut_number="0x02"/>
</table>
~~~

- `RAM_addr`: where the ROM's DMA code keeps this map in RAM. The app only ever writes inside the maps declared this way.
- `RAM_mut_number`: which entry of the live RAM block (`RAM_MUT`) holds this axis's current value. This drives the teal "engine is here" cell.
- The scaling's `min`/`max` (decimals are fine) limit what you can type or step to. `increment` is the default step.
- The ROM's `varDEAD` address must be declared for **Reset RAM** to work.

Folder `xdf` has TunerPro XDFs for the DMA patches, and `xml\Patches` has patch definitions for the Patcher.

---

## Live Map

**Basics**
- Tick maps in the list to show them, and choose a layout. The pop-out button opens a map in its own window.
- The **teal** cell is where the engine is now. The **amber** bar marks cells you changed this session. *Italic* cells were sent and are waiting for the ECU to confirm.
- **Reset RAM** copies the ROM's maps back into RAM, undoing every live change. The maps are re-read after the ECU has finished.

![Multi-cell editing: a block of the ignition map selected, "+-1" typed to pull one degree from every selected cell, and the Step setting in the map header](docs/screenshots/multi-cell-edit.png)

**Selecting and editing**

| Action | Keys / mouse |
|---|---|
| Select a cell | click, arrows |
| Select an area | drag, Shift+click, Shift+arrows |
| Add or remove a single cell | Ctrl+click |
| Whole row / column / map | click the row header / column header / corner, or Ctrl+A |
| Back to one cell | Esc |
| Step up / down | PgUp / PgDn (Shift: ten steps) |
| Type a value for all selected | start typing, or Enter / F2 / double-click, then Enter |
| Add / multiply / divide | type `+0.5` (or `+-2`), `*1.05`, `/2` |

**Step setting.** Each map header has a **Step** box:
- **± value**: PgUp adds the value and PgDn subtracts it. It starts at the definition file's `increment`.
- **%**: a percent of each cell's current value. +5% of 20 is 21, and −5% of 20 is 19.

**Limits.** Steps stop at the scaling's `min`/`max`, and the log says how many cells were held there. A typed value outside the range isn't written. A step smaller than the map's stored resolution can round back to the same value, so use the default step or larger.

---

## Logger

![Logger: recording EvoScan channels over DMA with native wideband, with live charts of RPM, boost, wideband AFR, timing, load and knock through repeated pulls](docs/screenshots/logger.png)

- **EvoScan channels (Evo 7/8/9).**
  - The Logger finds EvoScan's `DataSettings` folder (under Documents or Program Files) and lists its data-item files. Load one or more and tick the channels you want.
  - The channels are read through the ROM's MUT table over DMA, with no MUT requests. The table is located when you connect.
- **No EvoScan file?** The live RAM values (the map axes) are logged.
- **Formulas.** EvoScan formulas (`Eval`, `x bit N`, `[Reference]` items) are evaluated as plain arithmetic only. A formula that isn't plain arithmetic logs the raw value instead and says so in the log.
- **Output.** A CSV in EvoScan's layout, so it opens in EvoScan's viewer and the usual log viewers. Wideband is added as `WideBandAF` / `WideBandLambda` while a native wideband is running. A cell is left blank when the reading is stale or the controller isn't reporting AFR.
- **Charts.** Use the chart button next to any channel.

---

## Wideband

Choose the source on **Connect & Setup**:

| Source | Use it for |
|---|---|
| **ECU** | A wideband wired into the ECU (for example the rear O2 input). Pick the controller's voltage-to-AFR preset. |
| **Serial** | AEM (9600 baud text), Innovate MTS (LC-1, LC-2, MTX-L serial out) or PLX iMFD (SM-AFR) on a COM port. |
| **OpenPort 2.0 jack** | An Innovate controller plugged into the OpenPort 2.0's 2.5 mm wideband jack, read through J2534 while the cable also talks to the ECU. |
| **None** | No wideband. |

The current AFR is always shown at the top right. The status line shows warm-up, free-air calibration and error states (Innovate reports these), and a no-data watchdog trips after 2.5 s of silence.

---

## Patcher

![Patcher: a patch definition and ROM file loaded, each patch marked Patched, Not patched or unknown, with its bytes and the patch format help](docs/screenshots/patcher.png)

The Patcher edits a **ROM file** on disk. It does not touch the ECU.

1. Open a patch definition (an ECUFlash XML with `bloblist` tables, for example from `xml\Patches`) and a ROM file.
2. Each patch shows whether the ROM is **original**, **patched** or **unknown** (neither) at that address, with the original, patched and current bytes.
3. Apply or undo patches. **Save** writes a copy, and **Revert** goes back to the last saved state.
4. Flash the saved ROM with ECUFlash.

The help panel on the right shows how a patch is written: a `bloblist` scaling with the original and patched bytes, and a table that points at the address.

---

## Evo X

The Evo X ECU talks CAN, not K-line, so it uses a separate protocol:

- **Connection:** J2534 ISO 15765 at 500 kbit/s, request ID 7E0 and reply ID 7E8.
- **Reads (logging, live values, map reads):** Mode 0x23 `23 A2 A1 A0 LL`. They need a ROM with Mode23 enabled.
- **Writes (live maps):** Mode 0x3D. They need a live-tune ROM (TephraX style) that accepts them.
- **Logging:** EvoScan Mode23 data items are read by address (`RequestID` `23` + 6 hex digits, `ResponseBytes` bytes, big-endian).

[docs/EvoX-logging.md](docs/EvoX-logging.md) covers setup, the definition file, adding your own items, and what can and can't be logged.

---

## Live-write safety (DMA protection)

The ROM-side DMA handlers on these ECUs accept a write to **any** address. Nothing in the ECU stops a bad address or a bad value, so the app has to. Version 2.0 reviewed the whole read/write path and added these guards (in the shared engine, so the classic app has them too):

**Every write goes through one gate** (`ecu::updateRAM`):
- The value must convert cleanly to the map's storage type. Values that would wrap (300 into an 8-bit cell used to become 44), negative values into unsigned cells, NaN and infinity are refused.
- The bytes must land **entirely inside a live map declared in the definition file** (`RAM_addr` … `RAM_addr` + size). A wrong address in an XML can no longer write into unrelated RAM or registers.
- No more than 256 bytes per write, and the DMA layer refuses buffers over 1 KB.
- After writing, the app **reads the bytes back** and compares them. Only a confirmed write updates the screen. Anything else is reported in the log ("did not confirm the write … read back …") and the cell keeps its last confirmed value.
- The value shown after a write is what the ECU actually stores (after rounding to the storage type), not what you typed.
- Range checks use the definition file's `min`/`max` as decimals. Before 2.0 they were read as whole numbers ("0.68" became 0), so the check rarely ran.

**No zero-padded data:**
- The serial and FTDI drivers used to pad a timed-out read with zeros and report it as complete. Reads now say whether every byte arrived, and the DMA layer returns nothing for a short read.
- A map (or axis) that doesn't arrive in full at connect is left out. It can't be shown or edited from false zeros.
- A live sample that times out is skipped, so the teal cell keeps its last good position instead of jumping to zero.

**Correct decoding:**
- Memory decoding is bounds-checked. An out-of-range read gives "no value" (NaN), never neighbouring memory.
- 16- and 32-bit values now decode correctly (big- and little-endian). Before, only the first byte was used, which affected Evo X and some Evo 7 definitions.
- The classic UI checks the `RAM_mut_number` index before using it, so a definition file that doesn't match the live block can't crash it.

**Threading and timing:**
- Map reads at connect and after Reset RAM run on the ECU thread, like every other ECU access, instead of sharing the port with the live poller from another thread.
- After Reset RAM the app waits for the ECU to copy the maps back before re-reading them.
- Reset RAM is refused when the definition file has no `varDEAD` address.

**Formulas:**
- EvoScan formulas from data-item files run only as plain arithmetic (numbers, `x`, `+ - * / %`, brackets, `?:`, `&`, `[References]`). A crafted file can't run code or hang the app.

**Known limits:**
- A 16-bit cell is written one byte at a time, so the ECU can see a half-written value for one cycle. The Evo 9 fuel and timing maps are 8-bit and aren't affected.
- The ROM-side handler still has no address check of its own. The app-side gate is the protection.

---

## Fixes to the original project

**OpenPort 1.3 (K-line through FTDI D2XX or its COM port):**
- The OP1.3 is detected by its USB VID/PID on the D2XX driver and listed **once** by name. Its virtual-COM twin is hidden, and the device list no longer shows blank names.
- `jcsbanksDMA::connect_` now opens the cable before the 5-baud init. Before, the OP1.3 was never opened, so it could not connect.
- Serial and FTDI reads block properly with a length-based timeout, the K-line echo is auto-detected (the OP1.3 has none) instead of assumed, the 3-byte MUT init reply (`55` + 2 key bytes) is accepted, and stale bytes are flushed before each exchange.
- A failed 5-baud init is now reported as a failure.
- The serial driver uses the `COMn` from the port's friendly name and logs open errors.
- Registry string reads during device enumeration are crash-safe.

**OpenPort 2.0 / J2534:**
- The OpenPort 2.0 wideband reader re-appended old bytes on timeout. It was rewritten as a J2534 ISO9141 channel at 19200 baud on the wideband jack, which shares the cable with the ECU connection.

**Wideband (rewritten):**
- AEM was opened at 9200 baud instead of 9600. PLX packets were never parsed. Innovate always showed 0.00.
- The new parsers handle any chunking, junk bytes and multi-sensor chains, and decode Innovate status (warm-up, free-air calibration, errors). They are unit tested against real captures.

**Other:**
- Removed a startup debug hook (`ECU->test()`) that filled the map manager with dummy 90550001 tables.
- `evoX_DMA::directDMAread` returned nothing, which is undefined behaviour in C++. It now returns an empty read. Evo X uses the new CAN transport instead.
- Map colouring of non-swapped maps was fixed, along with resizing and maximising of the main window and the plain-English log messages for adapter and ECU events.
- In the new interface, a column no longer widens while you type into a cell, and long EvoScan channel names in the Logger wrap instead of being cut off.

---

## Building from source

Requirements: Windows, **Qt 5.15.2 (win32_msvc2019, 32-bit)**, Visual Studio 2019+ build tools (x86), and for the new app **Rust (stable)** and **Node.js 20**. Clone with submodules (`git clone --recursive`), because QWT and others are submodules under `3rdparty`.

**Engine (`livemap-core`)** from an x86 Visual Studio prompt:

~~~bat
mkdir build-core && cd build-core
qmake ..\core.pro CONFIG+=release
nmake
mkdir ..\core-dist
copy release\livemap-core.exe ..\core-dist\
windeployqt --release --no-translations --no-quick-import ..\core-dist\livemap-core.exe
copy ..\ftd2xx.dll ..\core-dist\
xcopy /E /I ..\xml ..\core-dist\xml
~~~

If the compiler rejects `/Arch: SSE2` or `/arch:AVX` from `livemap.pro`, remove those flags for a 32-bit build.

**App (Tauri)**:

~~~bat
cd app
npx @tauri-apps/cli@2 icon ui/icon.svg -o src-tauri/icons
npx @tauri-apps/cli@2 build --no-bundle
~~~

Put `app\src-tauri\target\release\evo-live-map.exe` in a folder and the `core-dist` contents in its `core` subfolder.

**Classic app**: `qmake livemap.pro` then `nmake`, as in the original project.

The version comes from `git describe --tags`, so builds from the `2.0` tag report 2.0.

---

## How it fits together

~~~
evo-live-map.exe (Tauri, app/)            livemap-core.exe (C++/Qt, core/ + src/)
  app/ui: HTML/CSS/JS interface  <--JSON lines over stdin/stdout-->  CoreServer
  pop-out map windows                       |- ecu (src/ecu): definition files, gate for writes
                                            |- DMA protocols (src/DMA-proto): jcsbanks, nanner55/stock, Evo X CAN
                                            |- adapters (src/comm-device-interface): J2534, FTDI D2XX, serial
                                            |- EvoScan logger (core/evoscanlog), CSV
                                            |- wideband reader (core/wideband, core/wbparsers.h)
                                            '- patch engine (core/patchset)
~~~

The core speaks one JSON object per line. The commands are `hello`, `selectDevice`, `setModel`, `setProto`, `connect`, `disconnect`, `writeCell`, `resetRam`, `logger*`, `logFiles`, `logLoad`, `logSelect`, `logMonitor`, `wbPorts`, `wbStart`, `wbStop` and `patcher*`. It replies with events (`maps`, `live`, `cellWritten{ok, value}`, `wideband`, `logChannels`, `status`, log lines). Any front end that can start a process and read its output can drive it.

---

## Test status

- **Tested on a car:** an Evo 9 running the author's flex-fuel patched ROM (8859F715: Tephra v7 base with jcsbanks DMA enabled, FreeFuel flex fuel).
- **Built and unit tested:** both apps build in CI. The wideband parsers, Evo X frame encoding and the multi-cell editing logic have unit tests. The interface passes a render test.
- **Not yet verified on a car:** the Evo X CAN transport (no Evo X has been tested) and the native wideband sources.
- **On your own car:** test on the bench or with the engine off first. Make a small change, watch the log for a confirmed write, then check it with Reset RAM.

Please report results (ROM ID, cable, protocol) in the [issues](../../issues).

---

## License

The original Evo-live-map repository does not include a license file. This fork keeps the original authors' credits and copyright notices. Its own changes are offered on the same terms as the original. Built Windows binaries will be attached to releases once the original author confirms a license for redistribution.
