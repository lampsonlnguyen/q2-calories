#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Builds the food databases that the app searches on the card, from public ones that need no key.

    fooddata.py WORK OUT        downloads into WORK, writes OUT/foods.fdb, brands.fdb and openfoodfacts.fdb
    fooddata.py --sample OUT    small ones for the tests, without the network

A .fdb file, little endian: "Q2FOOD1\\0"; u32 foods, words, size of the texts; u32 0. Then for each food, the best first, the
u32 offset of its text; for each word of a name, sorted by the keys that type the name from there on, u32 food << 6 | start of
the word; and the texts: u16 calories, u8 source, name, NUL, serving, NUL. Names are ASCII. Open Food Facts has a file of its
own, as its licence (ODbL) asks for any database that takes its data in."""
import csv, gzip, html, io, json, pathlib, re, struct, sys, unicodedata, urllib.request, zipfile
from collections import Counter, defaultdict

NAME, SERVING = 55, 27                      # src/foods.h: NAME_SIZE, SERVING_SIZE, less the NUL
USDA, USDA_BRANDS, CANADA, UK, CIQUAL, OFF = range(1, 7)   # src/packs.c: pack_source()
OFF_LIMIT = 500_000
FDC = "https://fdc.nal.usda.gov/fdc-datasets/FoodData_Central_"
URLS = {
    "survey.zip": FDC + "survey_food_csv_2024-10-31.zip",
    "legacy.zip": FDC + "sr_legacy_food_csv_2018-04.zip",
    "foundation.zip": FDC + "foundation_food_csv_2026-10-29.zip",
    "branded.zip": FDC + "branded_food_csv_2026-10-29.zip",
    "cnf.zip": "https://www.canada.ca/content/dam/hc-sc/migration/hc-sc/fn-an/alt_formats/zip/nutrition/fiche-nutri-data/cnf-fcen-csv.zip",
    "cofid.xlsx": "https://assets.publishing.service.gov.uk/media/60538b91e90e07527df82ae4/McCance_Widdowsons_Composition_of_Foods_Integrated_Dataset_2021..xlsx",
    "ciqual.xls": "https://zenodo.org/api/records/4770202",
    "off.csv.gz": "https://static.openfoodfacts.org/data/en.openfoodfacts.org.products.csv.gz",
}
KEYS = str.maketrans({**dict(zip("abcdefghijklmnopqrstuvwxyz", "22233344455566677778889999")),
                      **{d: chr(ord(d) + 64) for d in "0123456789"}, " ": " "})
SPECIAL = str.maketrans({"đ": "d", "Đ": "D", "ø": "o", "Ø": "O", "ł": "l", "Ł": "L", "æ": "ae", "Æ": "AE", "œ": "oe", "Œ": "OE", "ß": "ss",
                         "ı": "i", "’": "'", "‘": "'", "“": '"', "”": '"', "–": "-", "—": "-", "®": "", "™": "", "©": "", "\xa0": " "})
csv.field_size_limit(10**9)


def ascii_name(text):
    """Plain ASCII, or "" when the name is in letters that have no such form."""
    text = unicodedata.normalize("NFD", html.unescape(text).translate(SPECIAL))
    text = "".join(c for c in text if not unicodedata.combining(c))
    plain = "".join(c if " " <= c <= "~" else "" for c in text)
    return "" if len(plain) < len(text) - 1 else re.sub(r"\s+", " ", plain).strip(" ,.-;:")


def keys(text):
    return "".join(c if c == " " or c.isalnum() and ord(c) >= 64 or "2" <= c <= "9" else "1" for c in text.lower().translate(KEYS))


def shorten(text, limit):
    return text if len(text) <= limit else text[:limit + 1].rsplit(" ", 1)[0][:limit].rstrip(" ,-(&")


def number(text):
    try:
        value = float(str(text).replace(",", ".").replace("<", ""))
        return value if value == value and value >= 0 else None
    except ValueError:
        return None


def title(text):
    """Brands shout."""
    return " ".join(w if len(w) > 1 and any(c.isdigit() for c in w) else w[:1].upper() + w[1:].lower() for w in text.split()) if text.isupper() or text.islower() else text


def write(path, foods):
    """foods: (rank, name, calories, serving, source), the lowest rank first; the first of a name is kept."""
    seen, texts, offsets, words = set(), bytearray(), [], []
    for _, name, cal, serving, source in sorted(foods, key=lambda f: (f[0], f[1])):
        low = name.lower()
        if low in seen or len(name) < 2 or not 0 <= cal <= 9999:
            continue
        seen.add(low)
        typed = keys(low)
        for start in range(len(low)):
            if not start or low[start - 1] in " -(" and low[start].isalnum():
                words.append((typed[start:], len(offsets) << 6 | start))
        offsets.append(len(texts))
        texts += struct.pack("<HB", round(cal), source) + name.encode("ascii") + b"\0" + serving.encode("ascii") + b"\0"
    words.sort()
    with open(path, "wb") as f:
        f.write(b"Q2FOOD1\0" + struct.pack("<4I", len(offsets), len(words), len(texts), 0))
        f.write(struct.pack(f"<{len(offsets)}I", *offsets))
        f.write(struct.pack(f"<{len(words)}I", *(w for _, w in words)))
        f.write(texts)
    print(f"{path}: {len(offsets)} foods, {len(words)} words, {path.stat().st_size / 1e6:.1f} MB")


def grams(value):
    return f"{value:.0f}" if value >= 10 or value == int(value) else f"{value:.1f}"


def portion(text, weight):
    text = ascii_name(text)
    full = f"{text}, {grams(weight)} g"
    return full if len(full) <= SERVING else text if 0 < len(text) <= SERVING else f"{grams(weight)} g"


# ---- USDA FoodData Central

def member(archive, name):
    path = next(n for n in archive.namelist() if n.rsplit("/", 1)[-1] == name)
    return csv.DictReader(io.TextIOWrapper(archive.open(path), "utf-8", errors="replace", newline=""))


def energy(archive, wanted):
    """kcal in 100 g. Foundation Foods has only the Atwater ones for some."""
    order = {"1008": 0, "208": 0, "2048": 1, "958": 1, "2047": 2, "957": 2}
    best = {}
    for row in member(archive, "food_nutrient.csv"):
        rank = order.get(row["nutrient_id"].split(".")[0])
        food = row["fdc_id"]
        if rank is not None and food in wanted and (food not in best or rank < best[food][0]):
            value = number(row["amount"])
            if value is not None:
                best[food] = rank, value
    return {food: value for food, (_, value) in best.items()}


NOISE = re.compile(r", (broilers or fryers|all classes|commercially prepared|commercial|all commercial varieties|all varieties|year round average|"
                   r"separable lean and fat|trimmed to [^,]*|all grades|composite of [^,]*|mature seeds|includes [^,]*|NFS|NS as to [^,]*)(?=,|$)", re.I)


def tidy(name):
    name = NOISE.sub("", re.sub(r"\s*\((?:includes|formerly)[^)]*\)", "", name, flags=re.I))
    return ascii_name(NOISE.sub("", name))


def usda(path, kind, penalty):
    with zipfile.ZipFile(path) as archive:
        names = {row["fdc_id"]: row["description"] for row in member(archive, "food.csv") if row["data_type"] == kind}
        cal = energy(archive, names)
        units = {}
        if any(n.endswith("measure_unit.csv") for n in archive.namelist()):
            units = {row["id"]: row["name"] for row in member(archive, "measure_unit.csv")}
        portions = defaultdict(list)
        for row in member(archive, "food_portion.csv"):
            weight = number(row["gram_weight"])
            text = row["portion_description"]
            if not text or "not specified" in text.lower():
                if text:
                    continue
                unit = units.get(row["measure_unit_id"], "")
                amount = number(row["amount"])
                text = " ".join(filter(None, (f"{amount:g}" if amount else "1", "" if unit == "undetermined" else unit, row["modifier"])))
            if weight and row["fdc_id"] in names:
                portions[row["fdc_id"]].append((number(row["seq_num"]) or 0, text, weight))
    for food, name in names.items():
        name = tidy(name)
        if food not in cal or not name or len(name) > NAME:
            continue
        _, text, weight = min(portions[food], default=(0, "", 100), key=lambda p: p[0])
        serving = portion(text, weight) if text else "100 g"
        yield penalty + len(name), name, cal[food] * weight / 100, serving, USDA


def usda_brands(path):
    with zipfile.ZipFile(path) as archive:
        info, by_code = {}, {}
        for row in member(archive, "branded_food.csv"):
            food = row["fdc_id"]
            old = by_code.get(row["gtin_upc"])
            if row["gtin_upc"] and old and int(old) > int(food):
                continue
            if row["gtin_upc"] and old:
                info.pop(old, None)
            by_code[row["gtin_upc"]] = food
            info[food] = (row["brand_name"] or row["brand_owner"], number(row["serving_size"]), row["serving_size_unit"].lower(), row["household_serving_fulltext"])
        names = {row["fdc_id"]: row["description"] for row in member(archive, "food.csv") if row["fdc_id"] in info}
        cal = energy(archive, names)
    foods, times = [], Counter()
    for food, name in names.items():
        if food not in cal or cal[food] > 950:
            continue
        brand, size, unit, household = info[food]
        name = branded(name, brand)
        times[name.lower()] += 1
        if size and size <= 2000 and unit in ("g", "grm", "gm", "ml", "mlt"):
            unit = "ml" if unit.startswith("ml") else "g"
            text = title(ascii_name(household)).lower()
            full = f"{text}, {grams(size)} {unit}"
            serving = full if text and len(full) <= SERVING else f"{grams(size)} {unit}"
        else:
            size, serving = 100, "100 g"
        foods.append((name, cal[food] * size / 100, serving))
    for name, kcal, serving in foods: # what has many barcodes is a common thing
        yield -min(times[name.lower()], 50) * 4 + len(name), name, kcal, serving, USDA_BRANDS


def branded(name, brand):
    name, brand = title(ascii_name(name)), title(ascii_name(brand.split(",")[0]))
    if brand and brand.lower() not in name.lower():
        brand = re.sub(r"(,? (Inc|LLC|Ltd|Co|Corp|Corporation|Company)\.?)+$", "", brand, flags=re.I)
        name = f"{shorten(name, NAME - len(brand) - 2)}, {brand}" if len(brand) <= 24 else name
    return shorten(name, NAME)


# ---- Canada, United Kingdom, France

def canada(path):
    with zipfile.ZipFile(path) as archive:
        def rows(start):
            name = next(n for n in archive.namelist() if n.rsplit("/", 1)[-1].upper().startswith(start) and n.lower().endswith(".csv"))
            return csv.DictReader(io.TextIOWrapper(archive.open(name), "cp1252", newline=""))
        names = {row["FoodID"]: row["FoodDescription"] for row in rows("FOOD NAME")}
        cal = {row["FoodID"]: number(row["NutrientValue"]) for row in rows("NUTRIENT AMOUNT") if row["NutrientID"] == "208"}
        measures = {row["MeasureID"]: row["MeasureDescription"] for row in rows("MEASURE NAME")}
        first = {}
        for row in rows("CONVERSION FACTOR"):
            factor = number(row["ConversionFactorValue"])
            if factor and row["MeasureID"] in measures:
                first.setdefault(row["FoodID"], (measures[row["MeasureID"]], factor * 100))
    for food, name in names.items():
        name = tidy(name)
        if cal.get(food) is None or not name or len(name) > NAME:
            continue
        text, weight = first.get(food, ("", 100))
        yield 26 + len(name), name, cal[food] * weight / 100, portion(text, weight) if text else "100 g", CANADA


def united_kingdom(path):
    import openpyxl
    book = openpyxl.load_workbook(path, read_only=True)
    sheet = next(s for s in book if "proximates" in s.title.lower())
    rows = sheet.iter_rows(values_only=True)
    head = [str(c or "") for c in next(rows)]
    name_at = head.index("Food Name")
    cal_at = next(i for i, c in enumerate(head) if "energy" in c.lower() and "kcal" in c.lower())
    for row in rows:
        name, cal = tidy(str(row[name_at] or "")), number(row[cal_at])
        if name and len(name) <= NAME and cal is not None:
            yield 28 + len(name), name, cal, "100 g", UK


def france(path):
    import xlrd
    sheet = xlrd.open_workbook(path).sheet_by_index(0)
    head = [str(c).replace("\n", " ") for c in sheet.row_values(0)]
    name_at = next(i for i, c in enumerate(head) if c.startswith("alim_nom"))
    energies = [i for i, c in enumerate(head) if "energy" in c.lower() and "kcal" in c.lower()]
    for i in range(1, sheet.nrows):
        row = sheet.row_values(i)
        cal = next((v for v in (number(row[e]) for e in energies) if v is not None), None)
        name = tidy(str(row[name_at]))
        if name and len(name) <= NAME and cal is not None:
            yield 32 + len(name), name, cal, "100 g", CIQUAL


# ---- Open Food Facts

def open_food_facts(path):
    foods = []
    with gzip.open(path, "rt", encoding="utf-8", errors="replace", newline="\n") as f:
        for row in csv.DictReader(f, delimiter="\t", quoting=csv.QUOTE_NONE):
            cal = number(row["energy-kcal_100g"] or "x")
            if cal is None or cal > 950 or not row["product_name"]:
                continue
            name = branded(row["product_name"], row["brands"] or "")
            if len(name) < 3:
                continue
            size = number(row["serving_quantity"] or "x")
            text = ascii_name(row["serving_size"] or "")
            if size and 0 < size <= 2000:
                serving = text if 0 < len(text) <= SERVING else f"{grams(size)} g"
            else:
                size, serving = 100, "100 g"
            foods.append((-(number(row["unique_scans_n"] or 0) or 0), name, cal * size / 100, serving, OFF))
    print("Open Food Facts:", len(foods), "products with a name and calories")
    foods.sort(key=lambda food: (food[0], len(food[1])))
    return foods[:OFF_LIMIT]


def download(work):
    for name, url in URLS.items():
        target = work / name
        if target.exists():
            continue
        if name == "ciqual.xls":
            files = json.load(urllib.request.urlopen(url, timeout=60))["files"]
            url = next(f["links"]["self"] for f in files if f["key"].endswith(".xls")).replace(" ", "%20")
        request = urllib.request.Request(url, headers={"User-Agent": "q2-calories/0.2 (https://github.com/lampsonlnguyen/q2-calories)"})
        part = target.with_suffix(".part")
        with urllib.request.urlopen(request, timeout=120) as reply, open(part, "wb") as f:
            while block := reply.read(1 << 20):
                f.write(block)
        part.rename(target)
        print("Downloaded", name, f"{target.stat().st_size / 1e6:.1f} MB", flush=True)


def enough(name, foods, least):
    try: # DEBUG
        foods = list(foods)
    except Exception as error:
        import traceback
        print("DEBUG", name, traceback.format_exc())
        return []
    print(f"{name}: {len(foods)}", flush=True)
    return foods


def main():
    if sys.argv[1] == "--sample":
        out = pathlib.Path(sys.argv[2])
        write(out / "foods.fdb", [(1, "Bananas, raw", 105, "1 medium, 118 g", USDA), (2, "Buffalo, roasted", 131, "100 g", CANADA),
                                  (3, "Jicama, raw", 46, "1 cup, 120 g", USDA), (4, "Yam, cooked", 158, "1 cup, 136 g", USDA)]
              + [(10 + i, f"Jicama dish {i}", 100 + i, "100 g", UK) for i in range(80)])
        write(out / "brands.fdb", [(1, "Honey Nut Cheerios", 140, "1 cup, 37 g", USDA_BRANDS), (2, "Jicama Wraps, Trader Joe's", 15, "2 wraps, 43 g", USDA_BRANDS)])
        write(out / "openfoodfacts.fdb", [(1, "Mi Hao Hao, Acecook", 350, "1 pack", OFF), (2, "honey nut cheerios", 110, "30 g", OFF)])
        return
    work, out = map(pathlib.Path, sys.argv[1:3])
    work.mkdir(parents=True, exist_ok=True)
    out.mkdir(parents=True, exist_ok=True)
    download(work)
    for name in URLS: # DEBUG
        if name.endswith(".zip"):
            z = zipfile.ZipFile(work / name)
            for n in z.namelist():
                if n.endswith((".csv", ".CSV")) and any(k in n.lower() for k in ("food.csv", "nutrient.csv", "portion", "food name", "nutrient amount", "measure", "conversion", "branded")):
                    with z.open(n) as f:
                        print("DEBUG", name, n, f.readline()[:300], f.readline()[:200])
                else:
                    print("DEBUG", name, n)
    import openpyxl, xlrd
    for s in openpyxl.load_workbook(work / "cofid.xlsx", read_only=True):
        rows = s.iter_rows(values_only=True)
        print("DEBUG", s.title, [next(rows, None) for _ in range(4)].__repr__()[:900])
    x = xlrd.open_workbook(work / "ciqual.xls").sheet_by_index(0)
    print("DEBUG", x.name, x.row_values(0)[:16], x.row_values(5)[:16], flush=True)
    write(out / "foods.fdb",
          enough("USDA survey foods", usda(work / "survey.zip", "survey_fndds_food", 0), 3000)
          + enough("USDA Foundation Foods", usda(work / "foundation.zip", "foundation_food", 8), 100)
          + enough("USDA SR Legacy", usda(work / "legacy.zip", "sr_legacy_food", 14), 3000)
          + enough("Canadian Nutrient File", canada(work / "cnf.zip"), 2000)
          + enough("UK CoFID", united_kingdom(work / "cofid.xlsx"), 1500)
          + enough("Ciqual", france(work / "ciqual.xls"), 1500))
    write(out / "brands.fdb", enough("USDA Branded Foods", usda_brands(work / "branded.zip"), 100_000))
    write(out / "openfoodfacts.fdb", enough("Open Food Facts", open_food_facts(work / "off.csv.gz"), 100_000))


if __name__ == "__main__":
    main()
