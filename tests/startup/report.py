"""Extract the paired startup observations as CSV, including the first pair."""
import csv
import statistics
import sys

rows = []
for line in sys.stdin:
    parts = line.split()
    if not parts:
        continue
    if parts[0] == "variant":
        row = dict(pair=len(rows)//2+1, variant=parts[1])
        rows.append(row)
    elif parts[0] == "service_ms":
        row["service_ms"] = float(parts[1])
    elif parts[0] == "idle":
        row["rss_kib"], row["anon_kib"] = int(parts[2]), int(parts[5])
    elif line.startswith("0 ") and "frame 1 player" in line:
        row["page_ms"] = float(parts[1])
    elif parts[0] in ("0", "1", "2") and "mpv: frame" in line:
        row["video"+parts[0]+"_ms"] = float(parts[1])

assert len(rows) >= 4 and len(rows)%2 == 0
for i in range(0,len(rows),2):
    assert {r["variant"] for r in rows[i:i+2]} == {"lazy","default"}
    assert all(len(r) == 9 for r in rows[i:i+2])
writer = csv.DictWriter(sys.stdout, fieldnames=rows[0].keys(), lineterminator="\n")
writer.writeheader()
writer.writerows(rows)
for variant in ("lazy","default"):
    sample = [r for r in rows if r["pair"]>1 and r["variant"]==variant]
    print(variant, {k: statistics.median(r[k] for r in sample)
                    for k in list(rows[0])[2:]}, file=sys.stderr)
