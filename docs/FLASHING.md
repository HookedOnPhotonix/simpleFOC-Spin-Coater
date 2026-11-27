# Building and uploading the firmware

There are two ways to get the firmware onto the Pico. **Method A (Arduino IDE) is
recommended**: fewer tools, mostly menu clicks. Method B (PlatformIO) is for people
already using VS Code.

> If a build fails, copy the **whole** error output and open an issue or ask for help
> with it. The first lines usually aren't the important ones.

## 0. Get the files

1. Go to https://github.com/HookedOnPhotonix/simpleFOC-Spin-Coater
2. Click the green **Code** button → **Download ZIP**.
3. Unzip it somewhere easy to find, e.g. `Documents/simpleFOC-Spin-Coater-main/`.

Inside you'll find:

```
SpinCoater/
  SpinCoater.ino    <- the Arduino IDE opens this
  src/              <- all of the code (config.h holds the pin map and options)
platformio.ini      <- used only by PlatformIO
docs/
```

---

## Method A: Arduino IDE

### A1. Install the IDE and the RP2040 board package (one-time)

1. Download and install **Arduino IDE 2.x** from https://www.arduino.cc/en/software
2. Open **File → Preferences** (macOS: **Arduino IDE → Settings**).
3. In **Additional boards manager URLs**, paste:
   ```
   https://github.com/earlephilhower/arduino-pico/releases/download/global/package_rp2040_index.json
   ```
   Click **OK**.
4. Open **Tools → Board → Boards Manager**, search **pico**, and install
   **"Raspberry Pi Pico/RP2040/RP2350" by Earle F. Philhower, III**.

   ⚠️ Do **not** use "Arduino Mbed OS RP2040 Boards". This firmware needs the Philhower
   package, which is what runs the Pico's second CPU core.

### A2. Install the two libraries (one-time)

1. Open **Tools → Manage Libraries**.
2. Search **Simple FOC** and install **"Simple FOC" by Simplefoc**.
3. Search **U8g2** and install **"U8g2" by oliver**.

### A3. Open the sketch

**File → Open…** → choose `SpinCoater/SpinCoater.ino`.

The editor shows only the short `SpinCoater.ino` file. The rest of the code is in
`SpinCoater/src/`, and the IDE compiles it automatically. To change a setting in
`src/config.h` (knob direction, display type, AS5600 on/off), open that file in any text
editor, save it, and re-upload.

### A4. Select the board

**Tools → Board → Raspberry Pi Pico/RP2040/RP2350 → Raspberry Pi Pico.** If your board
isn't an official Raspberry Pi Pico, pick its name from that list if it's there.

Leave the other **Tools** options at their defaults.

### A5. Compile (board not needed yet)

Click **✓ Verify** (top left). It's done when the output ends with
`Sketch uses … bytes …`.

### A6. First upload: BOOTSEL mode

1. Unplug the Pico.
2. **Hold the white BOOTSEL button**, plug in the USB cable, then release the button.
3. A USB drive named **RPI-RP2** appears on your computer.
4. **Tools → Port** → choose the entry labeled **UF2 Board**.
5. Click **→ Upload**. When it finishes, the RPI-RP2 drive disappears and the Pico
   restarts running the firmware.

**Fallback if Upload fails:**
1. **Sketch → Export Compiled Binary**.
2. **Sketch → Show Sketch Folder**, then open the `build/…` subfolder and find
   `SpinCoater.ino.uf2`.
3. Put the Pico in BOOTSEL mode (steps 1–3 above) and drag the `.uf2` file onto the
   RPI-RP2 drive.

### A7. Later uploads

No BOOTSEL needed. Plug in normally and choose the Pico's serial port under
**Tools → Port** (Windows: `COMx`; macOS: `/dev/cu.usbmodem…`; Linux: `/dev/ttyACM0`).
Then click Upload; the IDE puts the Pico into upload mode itself.

*Linux only:* if the port is missing or permission is denied, add yourself to the
`dialout` group (`sudo usermod -aG dialout $USER`, then log out and back in).

### A8. Check it's running

**Tools → Serial Monitor**, set to **115200 baud**. You should see `spin coater ready`,
and the OLED should show the main menu.

---

## Method B: VS Code + PlatformIO

1. Install **Git** (https://git-scm.com). PlatformIO uses it to download the RP2040
   board support.
   *Windows only:* in an administrator terminal, run `git config --system core.longpaths true`.
2. Install **VS Code** (https://code.visualstudio.com).
3. In VS Code: **Extensions** (four-squares icon) → search **PlatformIO IDE** → Install.
   Restart VS Code when asked.
4. **File → Open Folder…** → choose the unzipped repo folder (the one containing
   `platformio.ini`, *not* `SpinCoater/`).
5. Click **✓ Build** in the blue status bar at the bottom. The first build downloads the
   compiler, board package and libraries, which takes **5–15 minutes**. Later builds take
   seconds.
6. First upload: put the Pico in BOOTSEL mode (A6 steps 1–3), then click **→ Upload** in
   the status bar.
7. Click the **plug icon** in the status bar for the serial monitor (115200 baud is
   preset).

PlatformIO builds the same files as the Arduino IDE (`SpinCoater/src`), so edits made in
either tool apply to both.

---

## Safe first power-on

1. **First upload with the TMC6300's VIN disconnected** (motor unpowered). Check:
   - The menu appears on the OLED.
   - Turning the knob clockwise moves *down* the menu. If it goes up, set
     `ENC_REVERSE 1` in `SpinCoater/src/config.h`.
   - One click moves one item. If it jumps two, set `ENC_STEPS_PER_DETENT 2`.
   - PUSH, BACK and CONFIRM each respond.
   - Screen blank or garbled: set `OLED_IS_SH1106 0` (the module may use an SSD1306).

   Re-upload after any change.
2. Connect driver power and the motor. Put a mark on the rotor and run
   **Settings → Test: turn 1 rev**. It should turn exactly once (see the README's tuning
   section if not).
3. Try **Spin** at ~200 rpm before going faster. **Hold BACK** at any time to cut motor
   power.
