#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Files as other apps write them, into a diary and out of it again."""
import csv, io, pathlib, random, shutil, subprocess, sys, tempfile, zipfile

ONCE = sys.argv[1]
root = pathlib.Path(tempfile.mkdtemp())
NAMES = "ok count foods activities first last here unread day_first either".split()


def run(*args): return subprocess.run([ONCE, *map(str, args)], capture_output=True, text=True, check=True, timeout=60).stdout


def diary(folder):
    lines = [l.split("\t") for f in sorted(folder.glob("log-*.tsv")) for l in f.read_text().splitlines()]
    return sorted((d, part, way, int(cal), name) for d, part, way, cal, name, _ in lines)


def new():
    folder = pathlib.Path(tempfile.mkdtemp(dir=root))
    return folder


def load(data, folder=None, name="file.csv", *more):
    folder = folder or new()
    path = root / name
    path.write_bytes(data if isinstance(data, bytes) else data.encode())
    said = dict(zip(NAMES, map(int, run("import", path, folder, *more).split())))
    return said, diary(folder), folder


def zipped(files, how=zipfile.ZIP_DEFLATED):
    out = io.BytesIO()
    with zipfile.ZipFile(out, "w", how) as z:
        for name, text in files.items(): z.writestr(name, text)
    return out.getvalue()


try:
    # MyFitnessPal: sums of meals, and exercise, in one ZIP
    mfp = {"Nutrition-Summary-2026.csv": 'Date,Meal,Calories,Fat (g),Note\r\n2026-12-01,Breakfast,412.5,10,\r\n2026-12-01,Snacks,"1,150",3,"a\nb"\r\n2026-12-02,Dinner,700,1,\r\n',
           "Exercise-Summary-2026.csv": "Date,Exercise,Type,Exercise Calories,Exercise Minutes,Sets,Reps Per Set,Kilograms,Steps,Note\r\n2026-12-01,Running,Cardiovascular,330,30,,,,,\r\n",
           "Measurement-Summary-2026.csv": "Date,Weight\r\n2026-12-01,80\r\n"}
    want = [("2026-12-01", "morning", "in", 413, "Breakfast"), ("2026-12-01", "noon", "in", 1150, "Snacks"), ("2026-12-01", "noon", "out", 330, "Running"), ("2026-12-02", "evening", "in", 700, "Dinner")]
    for how in zipfile.ZIP_DEFLATED, zipfile.ZIP_STORED:
        said, got, folder = load(zipped(mfp, how), name="mfp.zip")
        assert got == want and said["foods"] == 3 and said["activities"] == 1 and said["unread"] == 0, (said, got)
    said, got, _ = load(zipped(mfp), folder, "mfp.zip")
    assert said["count"] == 0 and said["here"] == 4 and got == want  # again: nothing twice
    # The day went on: its sum is updated, not added
    said, got, _ = load(mfp["Nutrition-Summary-2026.csv"].replace("412.5", "500"), folder)
    assert said["count"] == 1 and got[0][3] == 500 and len(got) == 4

    # Cronometer
    said, got, _ = load('Day,Time,Group,Food Name,Amount,Energy (kcal),Alcohol (g),Category\n2026-12-01,,Breakfast,"Oats, Rolled","50.00 g",189.5,0,Cereals\n'
                        '2026-12-01,7:40 PM,Snacks,Müsli “Bar”,1 bar,120,0,Snacks\n2026-12-01,8:00 AM,,Coffee,1 cup,2,0,Drinks\n2026-12-01,8:00 AM,,Coffee,1 cup,2,0,Drinks\n')
    assert got == [("2026-12-01", "evening", "in", 120, "Müsli “Bar”"), *[("2026-12-01", "morning", "in", 2, "Coffee")] * 2, ("2026-12-01", "morning", "in", 190, "Oats, Rolled")], got
    said, got, _ = load("Day,Time,Exercise,Minutes,Calories Burned\n2026-12-01,06:00,Walking,30,-100.4\n")
    assert got == [("2026-12-01", "morning", "out", 100, "Walking")]

    # Lose It!: month first, deleted lines
    lose = "Date,Name,Icon,Type,Quantity,Units,Calories,Deleted,Fat (g)\n{0},Apple,Apple,Breakfast,1,Each,95,0,0\n{0},Gone,Apple,Lunch,1,Each,95,1,0\n{0},Running,X,Exercise,30,Minutes,-300,0,\n"
    said, got, _ = load(lose.format("12/29/2025"))
    assert got == [("2025-12-29", "morning", "in", 95, "Apple"), ("2025-12-29", "noon", "out", 300, "Running")] and not said["either"], got
    for order, day in (0, "2026-02-01"), (1, "2026-01-02"):  # nothing tells: the page asks
        said, got, _ = load(lose.format("02/01/2026"), None, "x.csv", order)
        assert said["either"] and said["day_first"] == order and got[0][0] == day
    said, got, _ = load(lose.format("29/12/2025"))
    assert said["day_first"] and got[0][0] == "2025-12-29"

    # Waistline: semicolons, decimal commas, the local way to write a day; sums of days only
    said, got, _ = load("Date;Calories (kcal);Fat (g)\n29.12.2025;1850,4;3\n30.12.2025;900;3")
    assert got == [("2025-12-29", "noon", "in", 1850, "Day's Total"), ("2025-12-30", "noon", "in", 900, "Day's Total")]
    # kJ alone; a sum is left out beside what it is the sum of
    said, got, _ = load("Date\tFood\tEnergy (kJ)\nDec 29, 2025\tPho\t1673.6\n29 December 2025\t\t9000\n")
    assert got == [("2025-12-29", "noon", "in", 400, "Pho")], got
    # Fitbit: titles, and what a day burns by itself
    said, got, _ = load('Foods\nDate,Calories In\n"2026-12-01","1,234"\n\nActivities\nDate,Calories Burned,Steps\n"2026-12-01","2,500","9,000"\n')
    assert got == [("2026-12-01", "noon", "in", 1234, "Day's Total")], got
    # SparkyFitness in French, with its mark
    said, got, _ = load("\ufeffDate;Type de repas;Nom de l'aliment;Calories (kcal);Heure\n2026-12-01;Petit-déjeuner;Crêpe;210,6;\n")
    assert got == [("2026-12-01", "morning", "in", 211, "Crêpe")]
    # Workouts whose name is their type; an id
    said, got, folder = load("id,date,type,calories_burned\n7,2026-12-01,Cycling,400\n")
    assert got == [("2026-12-01", "noon", "out", 400, "Cycling")]
    assert load("id,date,type,calories_burned\n7,2026-12-01,Cycling,400\n8,2026-13-01,Cycling,400\n", folder)[0]["unread"] == 1

    # OpenNutriTracker's CSV
    ont = {"user_intake.csv": "id,date_time,type,amount,unit,meal_code,meal_name,meal_brands,kcal_per_100g\nu-1,2026-12-01T19:05:00.000,snack,250,ml,1,Milk,Acme,61\n",
           "user_activity.csv": "id,date,duration,burned_kcal,activity_code,specific_activity,description,mets,tags,type,user_kcal\nu-2,2026-12-01T18:00:00.000,45,320,01010,\"Running, 8 km/h\",x,8,,running,350\n",
           "user_tracked_day.csv": "day,calorie_goal,calories_tracked\n2026-12-01T00:00:00.000,2000,153\n"}
    said, got, _ = load(zipped(ont), name="ont.zip")
    assert got == [("2026-12-01", "evening", "in", 153, "Milk"), ("2026-12-01", "evening", "out", 350, "Running, 8 km/h")], got

    # Ours, there and back, both files
    mine = new()
    entries = [("2026-11-30", "noon", "in", 0, "Water", "a" * 16), ("2026-12-29", "morning", "in", 420, 'Mom\'s "Stew", \\ Pho', "b" * 16), ("2026-12-29", "evening", "out", 330, "Running", "c" * 16)]
    for e in entries:
        with open(mine / f"log-{e[0][:7]}.tsv", "a") as f: f.write("\t".join(map(str, e)) + "\n")
    out = root / "Calories"
    assert run("export", mine, out).strip() == "3" and sorted(p.name for p in out.iterdir()) == ["calories.csv", "opennutritracker.zip"]
    z = zipfile.ZipFile(out / "opennutritracker.zip")
    assert z.testzip() is None and subprocess.run(["unzip", "-tq", out / "opennutritracker.zip"], capture_output=True).returncode == 0
    foods = list(csv.DictReader(io.StringIO(z.read("user_intake.csv").decode())))
    burned = list(csv.DictReader(io.StringIO(z.read("user_activity.csv").decode())))
    assert [(f["id"], f["type"], float(f["amount"]) * float(f["kcal_per_100g"]) / 100, f["meal_name"], f["date_time"]) for f in foods] == [
        ("q2-" + "a" * 16, "lunch", 0, "Water", "2026-11-30T12:30:00.000"), ("q2-" + "b" * 16, "breakfast", 420, entries[1][4], "2026-12-29T08:00:00.000")]
    assert [(b["user_kcal"], b["specific_activity"], b["activity_code"]) for b in burned] == [("330", "Running", "99999")]
    assert not list(csv.DictReader(io.StringIO(z.read("user_tracked_day.csv").decode())))
    for file in "calories.csv", "opennutritracker.zip":
        said, got, folder = load((out / file).read_bytes(), None, file)
        assert got == sorted(e[:5] for e in entries), (file, got)
        said, got, _ = load((out / file).read_bytes(), mine, file)
        assert said["count"] == 0 and said["here"] == 3 and len(got) == 3
    # Undo
    kept = diary(mine)
    assert load(zipped(mfp), mine, "mfp.zip", -1, "undo")[1] == kept

    # Nothing in it; damaged; long
    for data in b"", b"\0" * 3000, b"PK\3\4", b"hello,world\n1,2\n", b'"' * 70000, zipped(mfp)[:-30], zipped(mfp)[40:]:
        said, got, _ = load(data, name="bad.zip")
        assert not said["ok"] and not got
    random.seed(1)
    for data in zipped(mfp), zipped(ont), lose.encode():
        for _ in range(150):
            broken = bytearray(data)
            for _ in range(random.randrange(1, 8)): broken[random.randrange(len(broken))] = random.randrange(256)
            load(bytes(broken), name="broken")
    years = "date,meal,food,kcal\n" + "".join(f"{2020 + i // 12000}-{i // 1000 % 12 + 1:02}-{i // 40 % 25 + 1:02},Lunch,Food {i},{i % 900}\n" for i in range(40000))
    said, got, _ = load(years)
    assert said["count"] == len(got) == 40000
    print("check_transfer: ok")
finally:
    shutil.rmtree(root)
