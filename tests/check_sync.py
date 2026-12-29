#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Runs the sync against stand-ins that keep what they get by the rules of each server's own source."""
import base64, http.server, json, pathlib, re, shutil, subprocess, sys, tempfile, threading, urllib.parse

ONCE, FOODS = sys.argv[1:3]
DONE, OFFLINE, REFUSED, FAILED = 2, 3, 4, 5
fail = {}      # path start: status, for a while
requests = []


class Servers:
    def __init__(self):
        self.sparky, self.out, self.schau, self.once, self.nutri = {}, {}, {}, {}, {}
        self.categories, self.values, self.states, self.influx, self.wellness, self.files, self.hooks = {}, {}, {}, {}, {}, {}, []
        self.next = 100

    def id(self):
        self.next += 1
        return self.next


S = Servers()


class Handler(http.server.BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def log_message(self, *args): pass

    def answer(self, status, data=None):
        text = b"" if data is None else json.dumps(data).encode()
        self.send_response(status)
        if status == 302: self.send_header("Location", "/elsewhere")
        self.send_header("Content-Length", str(len(text)))
        self.end_headers()
        self.wfile.write(text)

    def handle_one(self):
        body = self.rfile.read(int(self.headers.get("Content-Length") or 0)).decode()
        url = urllib.parse.urlsplit(self.path)
        kind, _, path = url.path[1:].partition("/")
        path = "/" + path
        requests.append((self.command, kind, path, body))
        for start, status in fail.items():
            if (kind + path).startswith(start): return self.answer(status, {"error": "no"})
        return getattr(self, kind)(path, urllib.parse.parse_qs(url.query), body)

    do_GET = do_POST = do_PUT = do_PATCH = do_DELETE = handle_one

    def key(self, want): return self.headers.get("Authorization") == want

    def sparky(self, path, query, body):
        if not self.key("Bearer sk"): return self.answer(401)
        if self.command == "DELETE":
            table = S.sparky if path.startswith("/api/food-entries/") else S.out
            gone = [k for k, v in table.items() if v["id"] == path.rsplit("/", 1)[1]]
            for k in gone: del table[k]
            return self.answer(200 if gone else 404, {})
        assert path == "/api/health-data"
        entries, processed = json.loads(body), []
        workouts = [e for e in entries if e["type"] == "Workout"]
        if workouts:  # preCleanEntriesBySourceAndDate
            assert self.headers["X-Workout-Model-Version"]
            days, keep = {e["date"] for e in workouts}, {e["source_id"] for e in workouts}
            for k in [k for k, v in S.out.items() if v["date"] in days and k not in keep]: del S.out[k]
        for e in entries:
            table = S.out if e["type"] == "Workout" else S.sparky
            assert e["source_id"] and re.fullmatch(r"\d{4}-\d\d-\d\d", e["date"])
            row = {"id": f"uuid-{table.get(e['source_id'], {}).get('id', '').removeprefix('uuid-') or S.id()}", **e}
            table[e["source_id"]] = row
            processed.append({"type": e["type"], "status": "success", "data": {"nested": {"id": "wrong", "x": [1, "}"]}, "id": row["id"], "source_id": e["source_id"]}})
        self.answer(200, {"message": "ok", "processed": processed, "errors": [], "skipped": []})

    def schau(self, path, query, body):
        if not self.key("Bearer stk"): return self.answer(401)
        if self.command == "POST":
            data, once = json.loads(body), self.headers["Idempotency-Key"]
            if once in S.once:
                assert S.once[once][0] == body
                return self.answer(201, S.once[once][1])
            data["id"] = S.id()
            S.once[once] = body, data
            S.schau[data["id"]] = data
            return self.answer(201, data)
        entry = int(path.rsplit("/", 1)[1])
        if entry not in S.schau: return self.answer(404)
        if self.command == "DELETE":
            del S.schau[entry]
            return self.answer(204)
        assert self.command == "PATCH"
        S.schau[entry].update(json.loads(body))
        self.answer(200, S.schau[entry])

    def nutri(self, path, query, body):
        assert path == "/api/v1/activity" and self.key("Bearer nt")
        data = json.loads(body)
        S.nutri[data["external_id"]] = data
        self.answer(201, {"ok": True, "activity_id": 1})

    def wger(self, path, query, body):
        if not self.key("Token wk"): return self.answer(403)
        if path == "/api/v2/measurement-category/":
            if self.command == "GET":
                return self.answer(200, {"count": 0, "next": None, "results": [{"id": i, "name": n} for i, n in S.categories.items() if [n] == query["name"]]})
            i = f"cat-{S.id()}"
            S.categories[i] = json.loads(body)["name"]
            return self.answer(201, {"id": i})
        data = json.loads(body)
        assert data["category"] in S.categories
        if self.command == "POST":
            assert not any((v["category"], v["date"]) == (data["category"], data["date"]) for v in S.values.values())
            i = S.id()
            S.values[i] = data
            return self.answer(201, {"id": i, **data})
        S.values[int(path.split("/")[-2])].update(data)
        self.answer(200, data)

    def ha(self, path, query, body):
        assert self.key("Bearer hk")
        S.states[path.rsplit("/", 1)[1]] = json.loads(body)
        self.answer(201, {})

    def influx(self, path, query, body):
        assert self.key("Token ik") and path == "/api/v2/write" and query == {"org": ["my org"], "bucket": ["health"], "precision": ["s"]}
        head, fields, at = body.strip().split(" ")
        S.influx[int(at)] = fields
        self.answer(204)

    def icu(self, path, query, body):
        assert self.headers["Authorization"] == "Basic " + base64.b64encode(b"API_KEY:ck").decode() and self.command == "PUT"
        S.wellness[path.rsplit("/", 1)[1]] = json.loads(body)
        self.answer(200, {})

    def dav(self, path, query, body):
        assert self.headers["Authorization"] == "Basic " + base64.b64encode(b"me:pw").decode() and self.command == "PUT"
        S.files[path] = body
        self.answer(201)

    def hook(self, path, query, body):
        assert path == "/x" and not self.headers["Authorization"]
        S.hooks.append(json.loads(body))
        self.answer(200)


web = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Handler)
threading.Thread(target=web.serve_forever, daemon=True).start()
base = f"http://127.0.0.1:{web.server_port}"
folder = pathlib.Path(tempfile.mkdtemp())
KINDS = {"sparkyfitness": "sparky key=sk", "schautrack": "schau key=stk", "nutritrace": "nutri key=nt", "wger": "wger key=wk", "homeassistant": "ha key=hk",
         "influxdb": "influx key=ik org=my_org bucket=health", "intervals": "icu key=ck", "webdav": "dav user=me password=pw", "webhook": "hook/x"}


def settings(kinds=KINDS):
    lines = []
    for name in kinds:
        path, *rest = KINDS[name].split(" ")
        lines += [f"[{name}]", f"url={base}/{path}", *(r.replace("_", " ") for r in rest)]
    (folder / "servers.ini").write_text("\n".join(lines))


def log(month, *entries):
    (folder / f"log-{month}.tsv").write_text("".join("\t".join(map(str, e)) + "\n" for e in entries))


def sync(expect=DONE, today=20261229):
    requests.clear()
    text = subprocess.run([ONCE, folder, FOODS, str(today)], capture_output=True, text=True, check=True, timeout=60)
    assert "ERROR" not in text.stderr, text.stderr
    got = {line.split()[0]: int(line.split()[1]) for line in text.stdout.splitlines()}
    want = expect if isinstance(expect, dict) else dict.fromkeys(got, expect)
    assert got == {**dict.fromkeys(got, DONE), **want}, (text.stdout, (folder / "sync.log").read_text() if (folder / "sync.log").exists() else "")
    return len(requests)


D = "2026-12-29"
A = (D, "morning", "in", 100, "Apple", "a" * 16)
B = (D, "noon", "in", 420, 'Mom\'s "Stew" \\ Pho\u031b', "b" * 16)
C = (D, "evening", "out", 330, "Running", "c" * 16)
E = (D, "evening", "out", 65, "Walking", "e" * 16)
OLD = ("2026-11-30", "noon", "in", 700, "Pho")  # no id: from before there were any
try:
    settings()
    log("2026-12", A, B, C, E)
    log("2026-11", OLD, OLD)
    sync()
    assert sorted(e["calories"] for e in S.sparky.values()) == [100, 420, 700, 700] and S.sparky["q2-" + "b" * 16]["food_name"] == B[4]
    assert {e["activityType"]: (e["caloriesBurned"], e["duration"]) for e in S.out.values()} == {"Running": (330, 1800), "Walking": (65, 900)}
    assert sorted(e["calories"] for e in S.schau.values()) == [-330, -65, 100, 420, 700, 700]
    assert sorted((e["name"], e["kcal"]) for e in S.nutri.values()) == [("Running", 330), ("Walking", 65)]
    assert sorted((v["date"], v["value"]) for v in S.values.values()) == [("2026-11-30", 0), ("2026-11-30", 1400), (D, 395), (D, 520)] and len(S.categories) == 2
    assert {k: v["state"] for k, v in S.states.items()} == {"sensor.q2_calories_intake": 520, "sensor.q2_calories_outtake": 395, "sensor.q2_calories_net": 125}
    assert S.influx == {1798545600: "intake=520i,outtake=395i,net=125i", 1796040000: "intake=1400i,outtake=0i,net=1400i"}, S.influx
    assert S.wellness == {D: {"kcalConsumed": 520}, "2026-11-30": {"kcalConsumed": 1400}}
    assert f'{D},Lunch,Intake,"Mom\'s ""Stew"" \\ Pho\u031b",420\r\n' in S.files["/calories-2026-12.csv"]
    assert len(S.hooks) == 6 and S.hooks[0]["day_intake"] == 520 and S.hooks[0]["event"] == "added"

    assert sync() == 3 and all(kind == "ha" for _, kind, _, _ in requests)  # nothing new, but for Home Assistant

    # One changed, one deleted of each kind
    log("2026-12", (*A[:3], 105, *A[4:]), E)
    sync()
    assert sorted(e["calories"] for e in S.sparky.values()) == [105, 700, 700] and [e["activityType"] for e in S.out.values()] == ["Walking"]
    assert sorted(e["calories"] for e in S.schau.values()) == [-65, 105, 700, 700]
    assert S.nutri["q2-" + "c" * 16]["kcal"] == 0 and S.wellness[D]["kcalConsumed"] == 105
    assert sorted(h["event"] for h in S.hooks[6:]) == ["changed", "deleted", "deleted"]
    log("2026-12")  # all of them: the day is 0, not as it was
    sync()
    assert not S.out and len(S.sparky) == 2 and S.wellness[D]["kcalConsumed"] == 0 and sorted(v["value"] for v in S.values.values() if v["date"] == D) == [0, 0]

    # Deleted on the server: a change here makes it anew
    log("2026-12", A)
    sync()
    S.schau.clear()
    log("2026-12", (*A[:3], 111, *A[4:]))
    sync()
    assert [e["calories"] for e in S.schau.values()] == [111]

    # Failures: what was not taken goes the next time, and only once
    S.once.clear()  # a day later
    settings(["sparkyfitness", "schautrack", "webhook"])
    log("2026-12", A, B, C, E)
    fail.update({"sparky": 401, "schau": 503, "hook": 302})
    sync({"sparkyfitness": REFUSED, "schautrack": FAILED, "webhook": FAILED})
    assert "sk" not in re.findall(r"\w+", (folder / "sync.log").read_text()) and not any(k == "elsewhere" for _, k, _, _ in requests)
    fail.clear()
    sync()
    assert len(S.schau) == 4 and len(S.out) == 2 and not (folder / "sync.log").exists()
    fail["schau"] = 422  # one it will never take does not hold up the others
    log("2026-12", A, B, C)
    sync({"schautrack": FAILED})
    fail.clear()
    sync()
    assert len(S.schau) == 3

    # Another address starts over; a log that is damaged deletes nothing; no server at all
    settings(["schautrack"])
    journal = folder / "sync-schautrack.tsv"
    journal.write_text(journal.read_text().replace("server\t", "server\t1"))
    S.schau.clear(), S.once.clear()
    sync()
    assert len(S.schau) == 5
    (folder / "log-2026-12.tsv").write_bytes(b"\0\0\0")
    sync(FAILED)
    assert len(S.schau) == 5
    log("2026-12", A, B, C)
    web.shutdown(), web.server_close()
    log("2026-12", A)
    sync(OFFLINE)
    print("check_sync: ok")
finally:
    shutil.rmtree(folder)
