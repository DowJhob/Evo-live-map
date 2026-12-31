# Evo X: connecting, logging and live maps

This covers the Evo X support in Evo Live Map: what the car's ROM needs, how to write
the definition file, and what can and can't be logged. The Evo 7–9 side is unchanged.

> **Status:** the Evo X transport is new and has not been tested on a car yet. It follows the
> protocol EvoScan's Mode23 logging and Tephra's live tuner use. Please report what the connection
> log says the first time you try it.

## 1. What you need

| | |
|---|---|
| Adapter | **OpenPort 2.0** (or another J2534 adapter). The Evo X talks over CAN; the OpenPort 1.3 can't. |
| Connect & Setup | ECU type **EVO X ECU model**, RAM patch **Evo X over CAN** |
| Bus | ISO 15765 at 500 kbit/s, ECU request ID `7E0`, reply ID `7E8` |

## 2. What the ROM must allow

The app uses two diagnostic services. Whether the ECU answers them depends on the ROM.

| Service | Used for | ROM requirement |
|---|---|---|
| `0x23` ReadMemoryByAddress | ROM ID, reading the live maps, logging | **Mode23 enabled.** Use the Mode23 ROM edit (Merlin's Ralliart & Evo X tuning guide, section 2) or the RAX patch. If EvoScan's *Mode23* logging works on the car, this works too. |
| `0x3D` WriteMemoryByAddress | editing live maps, Reset RAM to ROM | A **live-tune ROM** (for example TephraX's live tune). Without it, maps can be viewed but not changed. |

If the ECU refuses, the connection log says why:

| Log message | Meaning |
|---|---|
| `refused a memory read (Mode 23): service not supported` | Mode23 is not enabled in this ROM. |
| `refused a RAM write (Mode 3D): service not supported` | The ROM has no live-tune write support. Logging still works. |
| `security access denied` | The ROM wants a security unlock first. This app does not do that. |
| `address out of range` | The address in the XML is wrong for this ROM. |
| `Could not open the CAN channel` | Wrong adapter, or the adapter driver isn't installed. |

## 3. The definition file

The app reads the ROM ID from `0x5002A` (4 bytes) and loads `xml/<ROMID>-elm.xml` (or `<ROMID>.xml`).
The file follows the same layout as the Evo 9 files, with one difference: on the Evo X,
`RAM_MUT` is **one plain block of RAM**, read in a single request. It is not a table of
pointers as on the Evo 9.

```xml
<rom>
  <romid>
    <xmlid>ROMID</xmlid>               <!-- your 8-digit ROM ID -->
    <internalidaddress>5002a</internalidaddress>
    <internalidhex>ROMID</internalidhex>
  </romid>

  <include>evoX-base</include>        <!-- your ECUFlash base definition (scalings) -->

  <!-- Reset RAM to ROM writes 0 here. Live-tune ROM specific. -->
  <live name="varDEAD" category="EvoLiveMap" address="80XXXX" />

  <!-- Values the live maps use for the "engine is here" cell, read as one block.
       number = order in the block; each value takes its scaling's size (1, 2 or 4 bytes). -->
  <live name="RAM_MUT" category="EvoLiveMap" address="80XXXX">
    <ram_mut name="Load" scaling="(a scaling from your base definition)" number="0x00"/>
    <ram_mut name="RPM"  scaling="(a scaling from your base definition)" number="0x01"/>
  </live>

  <!-- A live map: address = the table in the ROM, RAM_addr = its copy in RAM (live-tune ROM). -->
  <table name="High Octane Fuel Map" category="Fuel" address="XXXXX" type="3D"
         scaling="AFR" RAM_addr="80XXXX">
    <table name="Load" address="XXXXX" type="X Axis" elements="20" scaling="Load"
           RAM_mut_number="0x00"/>
    <table name="RPM"  address="XXXXX" type="Y Axis" elements="21" scaling="RPM"
           RAM_mut_number="0x01"/>
  </table>
</rom>
```

The `XXXX` values depend on your ROM and on the live-tune patch. Take them from the patch's own
definition (for TephraX's live tune, its `lt-memory-blk` addresses). Don't guess them: a wrong
`RAM_addr` makes the app write live-map edits into the wrong RAM.

Addresses are 24-bit, as in EvoScan's Mode23 items (engine RAM is in the `0x80xxxx` range).

## 4. Logging with EvoScan's Mode23 files

On the Logger tab, choose an **EvoScan file**. With the Evo X selected, the app picks
`Mitsubishi EvoX Mode23 USA.xml` from EvoScan's DataSettings folder by default. Any of the Mode23
files (USA, JAP/AU/EU, AUDM, RAX Patch) work.

Each Mode23 item is read straight from memory:

| EvoScan field | How the app uses it |
|---|---|
| `RequestID="23808746"` | `23` = Mode23, then the 3-byte address `0x808746` |
| `ResponseBytes="2"` | bytes to read (1, 2 or 4), big-endian, unsigned |
| `Eval="3.90625*x"` | EvoScan's formula, used as written. `x bit 4` flags and `[OtherItem]` references work. |
| `LogReference` | the CSV column name, as in EvoScan's logs |

Neighbouring addresses are read together (up to 64 bytes per request), so ticking many channels
in the same area of RAM costs little extra.

### Adding your own item

Add a `DataListItem` to a copy of the EvoScan file, or put it in a small file of its own and use
**Add file…** on the Logger tab:

```xml
<DataListItem DataLog="Y" Display="Knock Sum" LogReference="KnockSum"
              RequestID="23808A4B" ResponseBytes="1" Eval="x" Unit="count" />
```

The address comes from your ROM: EvoScan's files, the patch author's notes, or a disassembly.
For a 16-bit value use `ResponseBytes="2"` and the address of the high byte.

## 5. What can and can't be logged

| Logged | Not logged (and why) |
|---|---|
| Any `23xxxxxx` Mode23 item: engine RAM such as RPM, load, timing, knock, boost, trims, MAF, IAT, ECT, TPS, rear-O2 ADC | `CAN..` items (for example `CAN2-2`): values broadcast on the CAN bus, not read from memory. They are listed under "Not read from ECU memory". |
| Items whose formula uses other items (`[Speed]`); the referenced item is read too | SST, ACD, AYC and AWC items: those are other modules, with their own CAN IDs. |
| A wideband wired to the rear-O2 input, through its Mode23 item | EvoScan's `WDB` serial wideband item. Use the app's own wideband input instead (below). |
| | Mode `21`/`22` PID items and anything else that isn't `23` + 6 hex digits |

## 6. Wideband

The app reads a wideband itself, like EvoScan's serial wideband. In Connect & Setup, step 3:

* **From the ECU (rear O2 input)**: the wideband's 0–5 V output wired to the ECU, read as a normal
  channel. Pick the controller's voltage range so the AFR readout is right.
* **Wideband controller on a serial / USB port**:
  * AEM (30-4100/4110/2310, X-Series 30-0300/0310): the blue serial wire, 9600 baud, text values.
    The gauge sends AFR or lambda, whichever it displays.
  * Innovate MTS (LC-1, LC-2, MTX-L): serial out, 19200 baud.
  * PLX iMFD (SM-AFR): needs PLX's USB cable (the signal is 3.3 V, not RS-232).
* **OpenPort 2.0 wideband jack**: Innovate MTS into the OpenPort 2.0's 2.5 mm jack. The OpenPort 2.0
  must be the selected adapter.

A serial or jack wideband is added to the log as `WideBandAF` and `WideBandLambda`. The newest
reading is used. A cell is empty when the reading is over a second old, or while the controller is
warming up or calibrating.
