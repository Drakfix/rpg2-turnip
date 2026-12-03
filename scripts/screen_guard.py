"""Dim the G2's OLED panel during tests and put the user's settings back afterwards.

    python scripts/screen_guard.py dim        # remember brightness + mode, set minimum, manual
    python scripts/screen_guard.py restore    # put the remembered values back
    python scripts/screen_guard.py status     # print current and remembered values

Why: test scenes are mostly static (HUD, on-screen controller) and the panel is OLED. Wear grows
with brightness x time, so batches run at minimum brightness. screencap/screenrecord capture the
frame before the backlight, so screenshots are unaffected.

Safety: `dim` never overwrites a saved state (a second dim would otherwise save the dimmed value
as "original"); `restore` does nothing if no state is saved, instead of guessing. The state file
is logs/screen_guard.json (git-ignored). Batch scripts should call dim() at the start and
restore() in a finally block. Writes only the two system settings below; both are the user's
brightness settings, changed with their consent (2026-12-02).
"""
import json, sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import eden_variant as ev  # noqa: E402

STATE = ev.ROOT / "logs" / "screen_guard.json"
KEYS = ("screen_brightness", "screen_brightness_mode")   # mode: 0 manual, 1 adaptive
MIN_BRIGHTNESS = 1


def get(key):
    v = ev.sh(f"settings get system {key}").strip()
    return v if v and v != "null" else None


def put(key, value):
    ev.sh(f"settings put system {key} {value}")


def current():
    return {k: get(k) for k in KEYS}


def dim():
    if STATE.exists():
        print(f"already dimmed (original values kept in {STATE.name}): {current()}")
        return
    cur = current()
    if cur["screen_brightness"] is None:
        sys.exit("could not read screen_brightness; not changing anything")
    STATE.parent.mkdir(exist_ok=True)
    STATE.write_text(json.dumps(cur))
    put("screen_brightness_mode", 0)
    put("screen_brightness", MIN_BRIGHTNESS)
    now = current()
    print(f"dimmed: {cur} -> {now}")
    if now["screen_brightness"] != str(MIN_BRIGHTNESS):
        print("WARNING: brightness did not read back as the minimum")


def restore():
    if not STATE.exists():
        print("nothing to restore (no saved state)")
        return
    saved = json.loads(STATE.read_text())
    if saved.get("screen_brightness_mode") is not None:
        put("screen_brightness_mode", saved["screen_brightness_mode"])
    if saved.get("screen_brightness") is not None:
        put("screen_brightness", saved["screen_brightness"])
    now = current()
    ok = all(now[k] == saved[k] for k in KEYS if saved.get(k) is not None)
    print(f"restored: {now} ({'matches' if ok else 'DOES NOT MATCH'} saved {saved})")
    if ok:
        STATE.unlink()


def main():
    cmd = sys.argv[1] if len(sys.argv) > 1 else "status"
    ev.pick_device()
    if cmd == "dim":
        dim()
    elif cmd == "restore":
        restore()
    elif cmd == "status":
        print("current:", current())
        print("saved:  ", STATE.read_text() if STATE.exists() else "none")
    else:
        sys.exit(__doc__)


if __name__ == "__main__":
    main()
