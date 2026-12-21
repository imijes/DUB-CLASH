# FM-1 LCD initialization: official `fm1-open` vs Sloop 3

> **Result: confirmed (2026-11-22).** The patched Sloop 3 fixed the display on the affected newer FM-1 and still works correctly on the older unit. See §9 for the builds and hardware results.
>
> **Path scope.** Paths such as `app/board/lcd.inc` refer to the `fm1-open` sources; `hal/fm1/board.c` and `fw/build.sh` refer to Sloop 3. Where a stock build is mentioned, it is an unmodified Sloop 3 revision at the same commit, used as a control.

## Purpose

This document describes the LCD initialization difference between official `fm1-open` and Sloop 3, the patch applied to Sloop 3, and the verified hardware result (§9).

Firmware changed: **Sloop 3** (<https://github.com/isod89/sloop3-fm1>)

- Hardware LCD file: `hal/fm1/board.c`
- Function changed: `lcd_init()`
- Unchanged: UI, drawing code, simulator, web build, SPI transport, pins, baud and DMA behaviour.

The observed failure mode:

- Older FM-1 unit: works with both official and third-party firmware.
- Newer FM-1 unit: works with official `fm1-open`, but has display problems with third-party firmware.
- The low-level SPI transport is essentially identical between the firmwares.
- Official `fm1-open` sends a **full ST7789 initialization table** (porch, gate, VCOM, power, frame rate, gamma, brightness), while Sloop 3 / Felucca / m-bootloader send only a **short initialization sequence** and also issue a software reset (`0x01`).

The newer panel batch needs the full vendor initialization. This was confirmed on the affected unit (§9).

---

## 1. What official `fm1-open` does

Official source in the `fm1-open` checkout:

- `app/board/fm1_lcd_hw.h` — SPI1 transport
- `app/board/lcd.inc` — ST7789 setup and drawing

There is only one hardware LCD implementation. The transport is:

- SPI1 registers at `0x11d00`
- CS = PC7, D/C = PC8, CLK = PC9, MOSI = PC10
- baud divider `4` (12 MHz at the stock 60 MHz LSB clock)
- command byte written to `SPI_BUF` (`+8`) with D/C low
- pixel data via DMA address/count registers (`+12`, `+16`)
- completion bit 15, acknowledge bit 14
- drawing with `0x2A` / `0x2B` / `0x2C`

Official initialization is in `app/board/lcd.inc`, lines 75–103:

```c
static const uint8_t display_setup[]={
    0x11,0, 0x45,120,
    0x2a,4,0,0,0,0xef, 0x2b,4,0,0x28,1,0x17,
    0xb2,5,0x0c,0x0c,0x0c,0,0x33, 0x20,0,
    0xb7,1,0x56, 0xbb,1,0x18, 0xc0,1,0x2c, 0xc2,1,1,
    0xc3,1,0x1f, 0xc4,1,0x20, 0xc6,1,0x0f, 0xd0,2,0xa6,0xa1,
    0xe0,14,0xd0,0x0d,0x14,0x0b,0x0b,0x07,0x3a,0x44,0x50,0x08,0x13,0x13,0x2d,0x32,
    0xe1,14,0xd0,0x0d,0x14,0x0b,0x0b,0x07,0x3a,0x44,0x50,0x08,0x13,0x13,0x2d,0x32,
    0x36,1,0, 0x3a,1,0x55, 0xe7,1,0, 0x51,1,255, 0x21,0
};
```

`0x45` is a pseudo-command: the next byte is a delay in milliseconds.

The actual init function is:

```c
void fm1_screen_init(void)
{
    display_finish();fm1_lcd_hw_init();fm1_lcd_baud(4);
    display_command(0x28);display_delay(100);
    for(unsigned i=0;i<sizeof display_setup;) {
        unsigned command=display_setup[i++],length=display_setup[i++];
        if(command==0x45)display_delay(length);
        else {
            uint8_t payload[16];
            for(unsigned n=0;n<length;n++)payload[n]=display_setup[i+n];
            display_command((uint8_t)command);display_data(payload,length);i+=length;
        }
    }
    fm1_screen_fill(0,0,240,240,0);display_command(0x29);
}
```

Key points:

- It starts with `0x28` (display off) and waits 100 ms.
- It sends `0x11` (sleep out) and waits 120 ms.
- It **does not send `0x01` software reset**.
- It sends the full setup: `0xB2`, `0x20`, `0xB7`, `0xBB`, `0xC0`, `0xC2`, `0xC3`, `0xC4`, `0xC6`, `0xD0`, `0xE0`, `0xE1`, `0xE7`, `0x51`.
- It ends with `0x21` (inversion on), a black fill, and `0x29` (display on).

---

## 2. What stock Sloop 3 does

Stock Sloop 3, `hal/fm1/board.c`, `lcd_init()`:

```c
void lcd_init(void)
{
    pin_out(LCD_CS, 1); pin_out(LCD_DC, 0); pin_out(LCD_CLK, 0); pin_out(LCD_MOSI, 0);
    pin_out(LCD_BL, 1);                                            /* dark until the panel is clean */
    IOMAP_CON1 |= 1u << 4;
    SPI1_CON = 0x4021u; SPI1_BAUD = 4;                             /* 12 MHz at a 60 MHz LSB */
    lcd_cmd(0x01); time_wait_us(150000);
    lcd_cmd(0x11); time_wait_us(120000);
    uint8_t v = 0x55; lcd_cmd(0x3A); lcd_data(&v, 1);
    v = 0x00; lcd_cmd(0x36); lcd_data(&v, 1);
    lcd_cmd(0x21); lcd_cmd(0x13);
    lcd_fill(0, 0, 240, 240, 0x0000);
    lcd_cmd(0x29);
    pin_set(LCD_BL, 0);
}
```

This is the same short sequence used by Felucca and by m-bootloader's FM-1 path:

- software reset `0x01`
- sleep out `0x11`
- pixel format `0x3A = 0x55`
- orientation `0x36 = 0x00`
- inversion on `0x21`
- normal display `0x13`
- clear, display on `0x29`

It omits the porch, gate, VCOM, power, voltage, frame-rate, gamma and brightness settings.

The SPI transport and baud are already correct for this comparison:

- Sloop 3 uses `SPI1_BAUD = 4`, same as official.
- Sloop 3's `time_wait_us()` uses the `lsb_mhz` passed from the bootloader, so the delays remain correct on V16 bootloaders with a 53.3 MHz LSB clock. Do not hardcode 60 MHz in the new delays.

---

## 3. Corroboration from Felucca and m-bootloader

Felucca `firmware/src/lcd.c` uses:

```c
static const uint8_t LCD_SEQ[] = {
    0x01, 0,                     /* SWRESET */
    0x00, 1, 150,
    0x11, 0,                     /* SLPOUT */
    0x00, 1, 120,
    0x3A, 1, 0x55,               /* COLMOD: RGB565 */
    0x36, 1, 0x00,               /* MADCTL */
    0x21, 0,                     /* INVON */
    0x13, 0,                     /* NORON */
};
```

m-bootloader `src/display.c` uses the same short sequence for the FM-1 (`board == 1`). Its SMK-37 path (`board == 2`) uses a full sequence with `0xB2`, `0xB7`, `0xBB`, `0xC2`–`0xC6`, `0xD0`, `0xE0`, `0xE1`.

The community bases treat the full sequence as the SMK-37 sequence; official `fm1-open` uses it on the FM-1. That divergence explains the panel-batch-dependent display difference (§9).

---

## 4. What is *not* the difference

The basic command transport is not meaningfully different:

- Official: raw SPI1 registers, one command byte via `SPI_BUF`, data via DMA, CS toggled around each command/data burst.
- Sloop 3: the same registers, same pins, same command/data scheme, same baud `4`.
- Felucca: the same.

Minor differences such as official waiting for each DMA chunk versus Sloop 3/Felucca pipelining a tile do not explain the difference between the two hardware revisions. The transport was not changed.

Also note: the commonly discussed “newer FM-1” change is the **UC25HQ80 flash chip** (`0xB36014`), which affects saving and updates, not the LCD. If the affected unit also cannot save or update, that is a separate issue. This document is only about the display.

---

## 5. Applied patch for Sloop 3

Only `hal/fm1/board.c` was changed.

### 5.1 `lcd_init()` with the official sequence (table-driven)

Sloop 3's RAM slot has only 16 bytes free, so the table-driven form below is required: a per-command helper form is ~144 bytes too large. The table follows the compact command/length/payload format of official `lcd.inc`. It deliberately **does not send `0x01`** and **does not send `0x13`**, to match official `fm1-open`.

```c
void lcd_init(void)
{
    pin_out(LCD_CS, 1); pin_out(LCD_DC, 0); pin_out(LCD_CLK, 0); pin_out(LCD_MOSI, 0);
    pin_out(LCD_BL, 1);                                            /* dark until the panel is clean */
    IOMAP_CON1 |= 1u << 4;
    SPI1_CON = 0x4021u; SPI1_BAUD = 4;                             /* 12 MHz at a 60 MHz LSB */

    /* Full ST7789 setup from M-VAVE fm1-open V14, app/board/lcd.inc
     * (GPL-3.0-only with linking exception). Sloop 3 is GPL-3.0-only.
     * No software reset: match M-VAVE's own FM-1 panel initialization. */
    lcd_cmd(0x28);                                                 /* display off */
    time_wait_us(100000);
    lcd_cmd(0x11);                                                 /* sleep out */
    time_wait_us(120000);

    /* command, length, payload... */
    static const uint8_t setup[] = {
        0xB2, 5,  0x0C, 0x0C, 0x0C, 0x00, 0x33,
        0xB7, 1,  0x56,
        0xBB, 1,  0x18,
        0xC0, 1,  0x2C,
        0xC2, 1,  0x01,
        0xC3, 1,  0x1F,
        0xC4, 1,  0x20,
        0xC6, 1,  0x0F,
        0xD0, 2,  0xA6, 0xA1,
        0xE0, 14, 0xD0, 0x0D, 0x14, 0x0B, 0x0B, 0x07, 0x3A, 0x44,
                  0x50, 0x08, 0x13, 0x13, 0x2D, 0x32,
        0xE1, 14, 0xD0, 0x0D, 0x14, 0x0B, 0x0B, 0x07, 0x3A, 0x44,
                  0x50, 0x08, 0x13, 0x13, 0x2D, 0x32,
        0x36, 1,  0x00,                                            /* orientation */
        0x3A, 1,  0x55,                                            /* RGB565 */
        0xE7, 1,  0x00,
        0x51, 1,  0xFF,                                            /* brightness */
        0x21, 0,                                                   /* inversion on */
    };
    for (unsigned i = 0; i < sizeof setup;) {
        unsigned c = setup[i++], n = setup[i++];
        lcd_cmd((uint8_t)c); lcd_data(&setup[i], (int)n); i += n;
    }

    lcd_fill(0, 0, 240, 240, 0x0000);
    lcd_cmd(0x29);                                                 /* display on */
    pin_set(LCD_BL, 0);
}
```

Notes:

- Official's initial `0x2A` / `0x2B` window and its `0x20` (inversion off) are omitted to stay inside the RAM slot. `lcd_fill()` sets its own window immediately, and the final `0x21` overrides `0x20`, so neither omission changes the resulting display state.
- This version leaves only 16 bytes free in the slot. Any later addition to the firmware may need a matching saving elsewhere.
- `0x51 = 0xFF` comes from official and is kept; community reports associate changes to `0x51`/`0x53` with wrong colours on some panels.
- The table ends with `0x21` (inversion on) and does not send `0x13`, matching official `fm1-open`.
- `SPI1_BAUD` stays at `4`; it is not part of this change.

---

## 6. Verification

### 6.1 Build and host checks

The firmware was built with the toolchain required by the Sloop 3 README:

```sh
fw/build.sh
```

PC-side checks:

```sh
make test
```

The host twin uses `host/hal.c`'s stub `lcd_init()` and is not affected by this hardware change. Build and hardware results are in §9.

---

## 7. Acceptance criteria

The applied patch met all of these criteria:

- Only the hardware LCD init path is changed; UI, audio, flash, USB and simulator behavior are untouched.
- The firmware builds with `fw/build.sh`.
- `make test` still passes.
- The old unit still displays correctly.
- The newer/affected unit is fixed; the exact variant tested is recorded in §9.
- The patch contains a comment citing the source of the table, e.g.:

```c
/* Full ST7789 setup from M-VAVE fm1-open V14, app/board/lcd.inc
 * (GPL-3.0-only with linking exception). Sloop 3 is GPL-3.0-only. */
```

`SPI1_BAUD`, the pin mapping, the DMA chunk size, and the `lcd_window()` / `lcd_fill()` drawing protocol were not changed.

---

## 8. Summary

- The official and third-party LCD **transport** is the same.
- The official and third-party LCD **initialization** is different.
- Stock Sloop 3 uses the short Felucca/m-bootloader sequence.
- The applied patch replaces `lcd_init()` in `hal/fm1/board.c` with the full official sequence above.
- Baud stays at `4`.
- Both the affected newer unit and the older unit were tested; the result is recorded in §9.
- The patch worked on both, so it is kept.

---

## 9. Verified result

### 9.1 Builds

| Checkout | Content | Commit | Result |
| --- | --- | --- | --- |
| Sloop 3, patched | patched `lcd_init()` (full init, no `0x01`, no `0x13`, `0x51` kept) | `f48b4c8` (3.4.1) | builds |
| Sloop 3, stock control | unmodified, original short init | `f48b4c8` (3.4.1) | builds |

- Toolchain: `pi32v2-llvm` 23.1.5-2, SHA-256 verified.
- Both built with `INSTALLER_E2E=0 EDITOR_E2E=0 sh fw/build.sh`; `make test` passes.
- Patched `fw.area` CRC `E5DC` versus stock CRC `1165`; the patched image has 64 more bytes of text.
- The table-driven init leaves 16 bytes free in Sloop 3's RAM slot.

### 9.2 Hardware result

The patched Sloop 3 firmware was flashed and tested on real hardware:

- **Affected newer FM-1:** the colour problem is fixed; the display is as expected.
- **Older FM-1:** still displays correctly — no regression.

No fallback variant was needed: the full init without a software reset, without `0x13`, and with `0x51 = 0xFF` works on both units. This is the version to keep.
