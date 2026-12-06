import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile


with tempfile.TemporaryDirectory(prefix="tipe-cli-test-") as temporary:
    base = Path(temporary)
    env = dict(os.environ, XDG_CONFIG_HOME=str(base / "config"),
               XDG_STATE_HOME=str(base / "state"), HOME=str(base))
    for name in ("TIPE_CANDIDATE_THEME", "TIPE_CLOUD_ENABLED", "TIPE_CLOUD_CONSENT",
                 "TIPE_CLOUD_ENDPOINT", "TIPE_CLOUD_API_KEY"):
        env.pop(name, None)

    def run(*args):
        completed = subprocess.run([sys.argv[1], *map(str, args)], env=env,
                                   capture_output=True, text=True, check=True, timeout=10)
        assert not completed.stderr
        return json.loads(completed.stdout)

    assert run("status")["theme"] == "dark"
    assert run("theme", "light")["ok"]
    assert run("status")["theme"] == "light"
    assert run("theme", "dark")["ok"]
    assert run("status")["theme"] == "dark"
    assert run("model", "local-small")["ok"]
    assert run("status")["model"] == "local-small"

    key = base / "key file"
    commands = [("model", "cloud"), ("cloud-key-file", str(key))]
    writers = [subprocess.Popen([sys.argv[1], *args], env=env,
                                stdout=subprocess.DEVNULL) for args in commands]
    assert all(writer.wait(timeout=10) == 0 for writer in writers)
    current = run("status")
    assert current["model"] == "cloud"
    assert current["cloud"]["key_file_configured"]
    assert current["cloud"]["state"] == "disabled"
    assert not key.exists()
    assert run("cloud-key-file", "--clear")["ok"]
    assert not run("status")["cloud"]["key_file_configured"]

    for command, field, expected in [
        ("pause", "paused", True), ("resume", "paused", False),
        ("disable", "enabled", False), ("enable", "enabled", True),
    ]:
        assert run("learning", command)["ok"]
        assert run("status")["learning"][field] is expected
    export = base / "learning data.tsv"
    assert run("learning", "export", export)["ok"]
    assert export.is_file()
    assert run("learning", "clear")["ok"]
    bad = subprocess.run([sys.argv[1], "learning", "clear", "extra"],
                         env=env, capture_output=True, text=True, timeout=10)
    assert bad.returncode == 2 and not bad.stdout
    assert json.loads(bad.stderr)["error"] == "invalid_arguments"
