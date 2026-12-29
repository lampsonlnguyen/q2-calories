# Calories

A simple calorie tracker for the Shanling Q2 running [Q2 Pod](https://github.com/DiamondBond/q2-pod). One page for the day, few keys to press, and it works offline. It can send the diary to your own servers too.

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

The app comes with [a short list of its own](defaults/foods.tsv): some 300 common foods, and 48 activities for 30 minutes at an average weight. Those values are typical ones, rounded. Behind it are public food databases, all on the card: they need no Wi-Fi, key or account. When more is found than fits, **More** opens the whole list, with the serving and the source of each.

| Database | Foods in the app | Licence |
|---|---|---|
| [USDA FoodData Central](https://fdc.nal.usda.gov/), [Canadian Nutrient File](https://www.canada.ca/en/health-canada/services/food-nutrition/healthy-eating/nutrient-data.html), [UK CoFID](https://www.gov.uk/government/publications/composition-of-foods-integrated-dataset-cofid), [Ciqual](https://ciqual.anses.fr/) | about 18,000 | Public domain; open licences with credit |
| USDA Branded Foods | about 398,000 | Public domain |
| [Open Food Facts](https://world.openfoodfacts.org) | about 448,000, the most looked-up | [ODbL](https://opendatacommons.org/licenses/odbl/1-0/) |

[DATA-SOURCES.txt](DATA-SOURCES.txt) has the credits in full. Contains data from Open Food Facts, available under the Open Database License. Portions and recipes differ, and people type in much of the brands' data: check a value that looks odd against the package.

## Your own servers

The app can send what you log to these, one or several at once:

| Server | What it gets |
|---|---|
| [SparkyFitness](https://github.com/CodeWithCJ/SparkyFitness) | Every food and activity |
| [Schautrack](https://github.com/schaurian/schautrack) | Every food; activities as entries below 0 |
| [NutriTrace](https://github.com/TraceApps/nutritrace) | Activities only: its API takes no food that is not in its own list |
| [wger](https://github.com/wger-project/wger) | Each day's totals, as two measurements: its food diary takes only its own ingredients |
| [Home Assistant](https://www.home-assistant.io) | Today's totals, as three sensors |
| InfluxDB 2, or anything that takes its writes | Each day's totals, for Grafana and the like |
| [Intervals.icu](https://intervals.icu) (not your own) | Each day's intake |
| WebDAV: Nextcloud, a NAS | A CSV file for each month |
| Webhook: Node-RED, n8n, a script | Every change, as JSON |

On a computer, copy `defaults/servers.example.ini` in the app's folder to `userdata/servers.ini` and fill in yours: the file says where each server keeps its keys. The next time the app opens with Wi-Fi on, it sends all that is in the diary, and from then on what you add, change or delete. **Sync**, at the end of the page, shows how each one is doing.

- It goes one way. The Q2 is the original: what you change on a server stays there, until you change the same entry here.
- Keys are in plain text on the card, where other apps can read them. Make one just for the Q2.
- Without a Wi-Fi link nothing is lost: it goes the next time.
- Morning, Noon and Evening are breakfast, lunch and dinner there. The app does not ask how long an activity took: servers that want to know get an estimate, from 30 minutes at the usual calories.
- An activity that is deleted here stays in NutriTrace with 0 calories, since its API can't delete.
- `userdata/sync.log` says what went wrong, without your keys.

## Files

Everything is on the card, in the app's `userdata` folder: `foods.tsv`, and a log for each month (`log-2026-12.tsv`), both plain text. It leaves the card only for the servers you set up. Updates leave them alone; removing the app deletes them.

## Install

Unzip `q2-calories.zip` onto the root of the SD card, so that `.calories` is there.

## Build

```sh
make check                                # tests, on a computer
make screenshots                          # the pictures above (needs Pillow)
sh tools/sysroot.sh ~/.cache/q2/sysroot   # once: Q2 libraries and headers
make                                      # dist/q2-calories.zip (needs clang, lld, zip, python3 with openpyxl and xlrd)
```

The first `make` downloads about 2 GB of food data, which `tools/fooddata.py` turns into some 66 MB. `build/query defaults 22626` (after `make build/query`) shows what it answers to typed keys.

To release, set `VERSION` and push the tag, such as `v0.2.0`.

## Credits

GPL-3.0. The theme colours, drawing and input follow [q2-utilities](https://github.com/lampsonlnguyen/q2-utilities), and the program's start code is by Diamond Bond. Fonts: Liberation Sans (SIL OFL 1.1) and TeX Gyre Heros (GUST Font License); see `tools`.
