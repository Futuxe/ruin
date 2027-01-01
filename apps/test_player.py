"""Drive the real player and decode locally generated silent PCM via GStreamer."""
from pathlib import Path
import os
import subprocess as sp
import tempfile
import time
import wave
from test_relay import xdo, memory, cpu_ms

APP = Path(__file__).resolve().parents[1] / "build/player"


def silent(path, seconds):
    with wave.open(str(path), "wb") as w:
        w.setparams((1, 2, 8000, 0, "NONE", ""))
        w.writeframes(bytes(int(16000 * seconds)))


def play(files, control):
    child = sp.Popen([APP, *files], env={**os.environ, "RUIN_TEST_SILENT": "1"})
    try:
        if control:
            win = xdo("search", "--onlyvisible", "--sync", "--name", "^Tempo").splitlines()[0]
            xdo("windowfocus", "--sync", win)

            def expect(mode, index):
                deadline = time.monotonic() + 4
                while time.monotonic() < deadline:
                    title = xdo("getwindowname", win)
                    if title == f"Tempo / {mode} / {index} of {len(files)}":
                        return
                    time.sleep(.025)
                raise AssertionError(title)

            expect("Playing", 1)
            xdo("key", "space")
            expect("Paused", 1)
            time.sleep(.5)
            idle = cpu_ms(child.pid)
            time.sleep(2)
            print("TEMPO", dict(bytes=APP.stat().st_size, peak_kib=memory(child.pid),
                                paused_cpu_ms=cpu_ms(child.pid) - idle))
            xdo("key", "space")
            expect("Playing", 1)
            xdo("key", "Right")
            expect("Playing", 2)
            xdo("key", "Right")
            expect("Cannot play", 3)
            xdo("key", "Left")
            expect("Playing", 2)
            xdo("key", "Escape")
        assert child.wait(timeout=8) == 0
    finally:
        if child.poll() is None:
            child.kill()
            child.wait()


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as work:
        a, b = Path(work) / "one & two.wav", Path(work) / "short.wav"
        silent(a, 20)
        silent(b, .35)
        play([a, a, Path(work) / "absent.wav"], True)
        start = time.monotonic()
        play([b, b], False)
        assert time.monotonic() - start >= .6
