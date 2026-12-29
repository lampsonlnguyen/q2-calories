# Calories

A simple calorie tracker for the Shanling Q2 running [Q2 Pod](https://github.com/DiamondBond/q2-pod). One page for the day, few keys to press, and it works offline. It syncs with your own servers, and imports and exports files of other calorie apps.

| | | |
|---|---|---|
| ![The day](docs/screenshots/day.png) | ![Intake or Outtake](docs/screenshots/kind.png) | ![Quick typing](docs/screenshots/name-quick.png) |
| ![A corrected name](docs/screenshots/name-corrected.png) | ![The ruler](docs/screenshots/value.png) | ![History](docs/screenshots/history.png) |

## Use

Open **Library → Apps → Calories**. The page has the day's total, then **Morning**, **Noon** and **Evening**, each with its own **Add**.

1. **Intake or Outtake.** Turn the wheel or tap.
2. **Name.** What you used last is there before you type. Press each letter's key once, as in T9: `2 2 6 2` finds Banana. Pressing a key again for its next letter works too. Mistakes are corrected (*bannana*, *brocoli*). For a name of your own, pick the box that says **New**.
3. **Calories.** The usual value is set already. Slide the ruler, or turn the wheel: clockwise adds to an Intake, anticlockwise to an Outtake, whose ruler grows to the left of 0. A fast spin takes bigger steps, a slow turn never does. Push Centre to add it. 0 is fine too, as for celery or water.

| Control | Does |
|---|---|
| Wheel, Centre | Move and choose, on every page |
| Return | One step back. Held, it closes the app |
| Play/Pause, Previous, Next | Stay with your music |

Open an entry to change or delete it. With the wheel, Delete comes after 0: stop there, turn once more the same way, then push Centre twice. The total at the top opens **History**, which lists the last 30 days, with entries or not, so a forgotten one can be filled in; **Earlier Days** goes further back.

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

## Import and export

**Import & Export**, at the end of the page, works with files in the `Calories` folder at the top of the card. Q2 Pod's File Browser app or Wi-Fi File Transfer can put them there from a phone.

**Import** takes a CSV file, or a ZIP file of some, as other apps export them. It goes by the names of the columns, so it is not tied to a list of apps:

| From | What comes in |
|---|---|
| MyFitnessPal (Premium's export) | Each meal's total, as that is all it exports, and exercise |
| Cronometer | Foods and exercises, one file each |
| Lose It! | Foods and exercise |
| OpenNutriTracker (its CSV export) | Foods and activities |
| SparkyFitness (its diary export) | Foods |
| Waistline (its diary export), Fitbit | Each day's total |
| Any table with a date and calories | What it has |

A page shows what the file would bring, and from which days, before anything is added. **Undo Import** takes it back until the app is closed. The same file twice, or a longer one later, adds only what is new. When nothing in the file tells whether 1/2 is January 2 or 1 February, the page asks.

**Export** writes two files:

- `calories.csv`: everything, for a spreadsheet, for apps that import CSV, or as a backup that this app reads again.
- `opennutritracker.zip`: for OpenNutriTracker (Android, iPhone), under Settings, Export / Import App Data, as CSV. It adds to what is there, and importing it again changes nothing.

## Servers

The app syncs with these, one or several at once:

| Server | What it gets | What comes back |
|---|---|---|
| [SparkyFitness](https://github.com/CodeWithCJ/SparkyFitness) | Every food and activity | Foods and activities |
| [Schautrack](https://github.com/schaurian/schautrack) | Every food; activities as entries below 0 | All entries |
| [NutriTrace](https://github.com/TraceApps/nutritrace) | Activities only: its API takes no food that is not in its own list | Foods |
| [wger](https://github.com/wger-project/wger) | Each day's totals, as two measurements: its food diary takes only its own ingredients | |
| [Home Assistant](https://www.home-assistant.io) | Today's totals, as three sensors | |
| InfluxDB 2, or anything that takes its writes | Each day's totals, for Grafana and the like | |
| [Intervals.icu](https://intervals.icu) (not your own) | Each day's intake | |
| WebDAV: Nextcloud, a NAS | A CSV file for each month | |
| Webhook: Node-RED, n8n, a script | Every change, as JSON | |

**Other phone apps:** SparkyFitness's phone app can write what it has to Apple Health and Health Connect, and with that the Q2's diary reaches the apps that read food from there.

On a computer, copy `defaults/servers.example.ini` in the app's folder to `userdata/servers.ini` and fill in yours: the file says where each server keeps its keys. The next time the app opens with Wi-Fi on, it sends all that is in the diary, and from then on what you add, change or delete. **Sync**, at the end of the page, shows how each one is doing. Open one there to choose:

- **Send**, as it starts out.
- **Send and Get** also brings what was logged there in the last 14 days, and what comes in from one server goes on to the others.
- **Off**.

What to know:

- An entry belongs to where it was added. A change goes from there to the others, never back: a food that came from a server and is changed or deleted here stays as it was there.
- Do not turn on Send and Get for two servers that already sync with each other: each food would come twice.
- Keys are in plain text on the card, where other apps can read them. Make one just for the Q2.
- Without a Wi-Fi link nothing is lost: it goes the next time.
- Morning, Noon and Evening are breakfast, lunch and dinner there. Snacks come in by their time, or else at Noon. The app does not ask how long an activity took: servers that want to know get an estimate, from 30 minutes at the usual calories.
- An activity that is deleted here stays in NutriTrace with 0 calories, since its API can't delete.
- `userdata/sync.log` says what went wrong, without your keys.

## Files

Everything is on the card, in the app's `userdata` folder: `foods.tsv`, and a log for each month (`log-2026-12.tsv`), both plain text. It leaves the card only for the servers you set up. What you export is in the card's `Calories` folder. Updates leave them alone; removing the app deletes them.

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

To release, change `VERSION` on `main`: once the build passes, it is published with its tag, such as `v0.4.0`.

## Credits

GPL-3.0. The theme colours, drawing and input follow [q2-utilities](https://github.com/lampsonlnguyen/q2-utilities), and the program's start code is by Diamond Bond. Fonts: Liberation Sans (SIL OFL 1.1) and TeX Gyre Heros (GUST Font License); see `tools`.
