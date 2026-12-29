# Calories

A simple calorie tracker for the Shanling Q2 running [Q2 Pod](https://github.com/DiamondBond/q2-pod). One page for the day, few keys to press, and it works offline.

| | | |
|---|---|---|
| ![The day](docs/screenshots/day.png) | ![Intake or Outtake](docs/screenshots/kind.png) | ![Quick typing](docs/screenshots/name-quick.png) |
| ![A corrected name](docs/screenshots/name-corrected.png) | ![The ruler](docs/screenshots/value.png) | ![History](docs/screenshots/history.png) |

## Use

Open **Library → Apps → Calories**. The page has the day's total, then **Morning**, **Noon** and **Evening**, each with its own **Add**.

1. **Intake or Outtake.** Turn the wheel or tap.
2. **Name.** What you used last is there before you type. Press each letter's key once, as in T9: `2 2 6 2` finds Banana. Pressing a key again for its next letter works too. Mistakes are corrected (*bannana*, *brocoli*). For a name of your own, pick the box that says **New**.
3. **Calories.** The usual value is set already. Slide the ruler left or right, or turn the wheel: a fast spin takes bigger steps. Push Centre to add it.

| Control | Does |
|---|---|
| Wheel, Centre | Move and choose, on every page |
| Return | One step back. Held, it closes the app |
| Play/Pause, Previous, Next | Stay with your music |

Open an entry to change or delete it (or turn it down to 0). The total at the top opens **History**, where past days can be changed too.

## Your own foods

What you add is remembered with your last value and is suggested first. **My Foods**, at the end of the page, lists it all: change, delete or add there. You can also edit `userdata/foods.tsv` in the app's folder on a computer, one a line, with tabs between the parts (the serving is optional):

```text
in	Mom's Soup	320	1 bowl
out	Evening Walk	110	25 min
```

The app comes with [some 300 foods and 48 activities](defaults/foods.tsv). Their values are typical ones, rounded: portions and recipes differ, and activities are for 30 minutes at an average weight. Take them as a start and set your own.

## Files

Everything stays on the card, in the app's `userdata` folder: `foods.tsv`, and a log for each month (`log-2026-12.tsv`), both plain text. Updates leave them alone; removing the app deletes them.

## Install

Unzip `q2-calories.zip` onto the root of the SD card, so that `.calories` is there.

## Build

```sh
make check                                # tests, on a computer
make screenshots                          # the pictures above (needs Pillow)
sh tools/sysroot.sh ~/.cache/q2/sysroot   # once: Q2 libraries and headers
make                                      # dist/q2-calories.zip (needs clang, lld, zip)
```

To release, set `VERSION` and push the tag, such as `v0.1.0`.

## Credits

GPL-3.0. The theme colours, drawing and input follow [q2-utilities](https://github.com/lampsonlnguyen/q2-utilities), and the program's start code is by Diamond Bond. Fonts: Liberation Sans (SIL OFL 1.1) and TeX Gyre Heros (GUST Font License); see `tools`.
