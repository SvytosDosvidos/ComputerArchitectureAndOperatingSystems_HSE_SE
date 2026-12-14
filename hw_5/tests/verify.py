import os
import re
import subprocess
import tempfile
from collections import Counter
from pathlib import Path
from random import Random


def initial_fields(lines, hp):
    fields = {}
    for i, line in enumerate(lines):
        if line.startswith("Раунд "):
            break
        header = re.fullmatch(r"Флот ([AB]), поле (\d+)x(\d+), палуб \d+", line)
        if not header:
            continue
        team, height, width = header.groups()
        columns = "ABCDEFGHIJKLMNO"[:int(width)]
        start = lines.index(f"{team}  {columns}", i)
        cells = {}
        for row in range(1, int(height) + 1):
            number, values = lines[start + row].split()
            assert int(number) == row and len(values) == len(columns)
            for col, value in zip(columns, values):
                cells[f"{col}{row}"] = None if value == "~" else team + value
        fields[team] = cells
    assert set(fields) == {"A", "B"}
    assert Counter(ship for board in fields.values() for ship in board.values() if ship) == hp
    return fields


def render_fields(fields, visited):
    maps = []
    for team in "AB":
        board = fields[team]
        columns = sorted({cell[0] for cell in board})
        maps.append(f"{team}  {''.join(columns)}")
        for row in range(1, len(board) // len(columns) + 1):
            values = []
            for col in columns:
                cell = f"{col}{row}"
                ship = board[cell]
                if (team, cell) in visited:
                    values.append("X" if ship else ".")
                else:
                    values.append(ship[1] if ship else "~")
            maps.append(f"{row:2d} {''.join(values)}")
    return maps


def verify(lines, fleets, shots, mode, limit):
    hp = {team + str(i): size for team, fleet in zip("AB", fleets)
          for i, size in enumerate(fleet, 1)}
    fields = initial_fields(lines, hp)
    rounds = summaries = 0
    visited = set()
    for index, line in enumerate(lines):
        if line.startswith("Раунд "):
            assert summaries == rounds
            rounds += 1
            assert line == f"Раунд {rounds} из {limit}"
            active = {ship for ship in hp if hp[ship]}
            ready = set()
            targets = {}
            reserved = set()
            applying = False
        elif " готов," in line:
            ship = line.split()[0]
            assert not applying and not targets and ship in active and ship not in ready
            assert line == f"{ship} готов, палуб {hp[ship]}, выстрелов {shots or hp[ship]}"
            ready.add(ship)
        elif line.startswith("Цели "):
            assert ready == active, f"Неверный состав готовых кораблей в раунде {rounds}"
            _, ship, *cells = line.split()
            assert not applying and ship in active and ship not in targets
            assert len(cells) == (shots or hp[ship])
            targets[ship] = cells
            for cell in cells:
                key = (ship[0], cell)
                assert mode == "repeat" or key not in reserved
                reserved.add(key)
        elif line.startswith("Все залпы приняты"):
            assert set(targets) == active and not applying
            applying = True
        elif " → " in line:
            shot, outcome = line.split(", ", 1)
            shooter, cell = shot.split(" → ")
            assert applying and targets[shooter].pop(0) == cell
            enemy = "B" if shooter[0] == "A" else "A"
            assert cell in fields[enemy]
            ship = fields[enemy][cell]
            key = (enemy, cell)
            if key in visited:
                expected = "повтор"
            elif ship is None:
                expected = "мимо"
            else:
                old = hp[ship]
                assert old > 0
                hp[ship] -= 1
                expected = f"попадание в {ship}, палуб {old} → {hp[ship]}"
                if hp[ship] == 0:
                    expected += ", уничтожен"
            assert outcome == expected, f"{shot}: {outcome}, ожидалось {expected}"
            visited.add(key)
        elif line.startswith("Итог раунда"):
            assert applying and not any(targets.values())
            expected_maps = render_fields(fields, visited)
            assert lines[index - len(expected_maps):index] == expected_maps, f"Ошибка карты раунда {rounds}"
            summaries += 1
            a, b = [sum(v for k, v in hp.items() if k[0] == team) for team in "AB"]
            assert line == f"Итог раунда {summaries}, палуб A={a} B={b}"
            assert summaries == rounds <= limit
    assert rounds == summaries > 0
    if a and b:
        assert rounds == limit and lines[-1] == "Ничья, достигнут предел раундов"
    elif a or b:
        assert lines[-1] == ("Победа A" if a else "Победа B")
    else:
        assert lines[-1] == "Ничья, оба флота уничтожены"
    return rounds


def check_false_hit():
    args = "bash run.sh 1 2 1 1 rows 1 unique AB 1 0 42".split()
    data = subprocess.check_output(args, cwd=Path(__file__).resolve().parents[1], timeout=15,
                                   env=dict(os.environ, CENTER="scan", SHIP="scan"), text=True)
    verify(data.splitlines(), [[1], [1]], 1, "unique", 1)
    changed = data.replace("Цели A1 A1", "Цели A1 B1").replace("A1 → A1,", "A1 → B1,")
    try:
        verify(changed.splitlines(), [[1], [1]], 1, "unique", 1)
    except AssertionError as error:
        assert "ожидалось мимо" in str(error)
        print("OK  Анализатор отклонил попадание в пустую клетку")
        return
    raise AssertionError("Анализатор принял ложное попадание")


def check_round_data():
    args = "bash run.sh 1 5 5 5 rows 1 unique AB 3 0 42".split()
    data = subprocess.check_output(args, cwd=Path(__file__).resolve().parents[1], timeout=15,
                                   env=dict(os.environ, CENTER="scan", SHIP="scan"), text=True)
    lines = data.splitlines()
    verify(lines, [[5], [5]], 1, "unique", 3)
    missing = [line for line in lines if " готов, палуб " not in line]
    wrong = lines.copy()
    index = next(i for i, line in enumerate(lines) if line.startswith("Итог раунда 1,"))
    assert wrong[index - 1] == " 1 X1111"
    wrong[index - 1] = " 1 ~~~~~"
    for changed, reason in [(missing, "Неверный состав"), (wrong, "Ошибка карты")]:
        try:
            verify(changed, [[5], [5]], 1, "unique", 3)
        except AssertionError as error:
            assert reason in str(error)
        else:
            raise AssertionError("Анализатор принял повреждённый журнал")
    print("OK  Анализатор распознал отсутствие готовности и подмену карты")


def main():
    check_false_hit()
    check_round_data()
    rng = Random(23)
    total = 0
    with tempfile.TemporaryDirectory() as directory:
        log = Path(directory) / "server.log"
        for seed in range(50):
            h, w = rng.randint(1, 15), rng.randint(1, 15)
            fleets = [[rng.randint(1, w) for _ in range(rng.randint(1, min(8, h)))]
                      for _ in range(2)]
            order = rng.choice(["AB", "BA"])
            mode = rng.choice(["unique", "repeat"])
            maximum = min(15, h * w // max(map(len, fleets))) if mode == "unique" else 15
            shots = rng.choice([0, 0, rng.randint(1, maximum)])
            args = ["bash", "run.sh", str(h), str(w), *[",".join(map(str, f)) for f in fleets],
                    "rows", str(shots), mode, order, "35", "0", str(seed)]
            env = dict(os.environ, CENTER=rng.choice(["scan", "random"]),
                       SHIP=rng.choice(["scan", "random"]), SERVER_LOG=str(log))
            print(f"CENTER={env['CENTER']} SHIP={env['SHIP']}", *args, flush=True)
            data = subprocess.check_output(args, cwd=Path(__file__).resolve().parents[1],
                                           env=env, timeout=15)
            assert data == log.read_bytes(), "Журналы различаются"
            total += verify(data.decode().splitlines(), fleets, shots, mode, 35)
    print(f"OK  50 партий, {total} раундов")


if __name__ == "__main__":
    main()
