#!/usr/bin/env python3
"""\
@file snapshot_after_load.py
@brief Starts Firestorm, waits until the scene has loaded, saves a snapshot, and quits.

This script tests the LEAP command getLoadingCounts of the LLStats pump, and the command
saveSnapshot of the LLViewerWindow pump. It runs Firestorm with the script itself as a LEAP
plugin. You log in as usual. Then the script waits until the scene has loaded, saves a snapshot,
prints its path and its field of view, and quits Firestorm. The script prints the viewer's
progress every second, by querying getLoadingCounts. With --depth, the script also saves a depth
image.

It runs on Python 3.8 or newer. For example:

    python snapshot_after_load.py --viewer "C:/Program Files/FirestormOS-Releasex64/FirestormOS-Releasex64.exe"

The script gets the location of Firestorm using the --viewer option. It also needs the viewer's
working folder, but it can usually auto-detect it. If the script fails to auto-detect the working
folder then set it with --cwd.

Everything on the script command line after "--" goes to Firestorm's command line. For example,
you can provide a SLURL of the place to log in to.

This script both starts Firestorm, and also serves as the LEAP plugin that Firestorm starts. The
reason it needs to perform two roles is that we want it to print its progress to the terminal,
but a LEAP plugin doesn't have a terminal.
"""

import argparse
import json
import math
import os
import struct
import subprocess
import sys
import tempfile
import time
import uuid

PROGRESS_ENV = "LEAP_SNAPSHOT_PROGRESS"
OPTIONS_ENV = "LEAP_SNAPSHOT_OPTIONS"
DONE = "@@done "
PLUGIN_START_SECONDS = 120


def timestamp():
    return time.strftime("%H:%M:%S")


# ----- The launcher -----

def find_executable(viewer):
    """Returns the executable of a viewer path, which may be a Mac app bundle."""
    viewer = os.path.abspath(viewer)
    if os.path.isdir(viewer) and viewer.endswith(".app"):
        macos = os.path.join(viewer, "Contents", "MacOS")
        names = sorted(os.listdir(macos)) if os.path.isdir(macos) else []
        if names:
            return os.path.join(macos, names[0])
    return viewer


def find_working_folder(executable):
    """Returns the folder that the viewer needs as its working folder.

    An installed viewer runs in its own folder. But a build in the source tree needs indra/newview,
    because it reads its settings and its skins from there.
    """
    folder = os.path.dirname(executable)
    while True:
        newview = os.path.join(folder, "indra", "newview")
        if os.path.isdir(os.path.join(newview, "app_settings")):
            return newview
        parent = os.path.dirname(folder)
        if parent == folder:
            return os.path.dirname(executable)
        folder = parent


def plugin_path(path):
    """Returns a path for the plugin's command line.

    Firestorm splits the plugin's command line at every space, even inside quotes, and it treats
    a backslash as an escape character. So the path must have no spaces, and forward slashes. On
    Windows, a path with spaces has a short form without them, such as C:/PROGRA~1/.
    """
    path = os.path.abspath(path)
    if " " in path and os.name == "nt":
        import ctypes
        buffer = ctypes.create_unicode_buffer(32768)
        if ctypes.windll.kernel32.GetShortPathNameW(path, buffer, len(buffer)):
            path = buffer.value
    return path.replace("\\", "/")


def launcher(args, viewer_args):
    print(f"{timestamp()} Starting Firestorm with LEAP", flush=True)
    executable = find_executable(args.viewer)
    if not os.path.isfile(executable):
        print(f"{timestamp()} Firestorm isn't at {executable}", flush=True)
        return 1
    cwd = os.path.abspath(args.cwd) if args.cwd else find_working_folder(executable)
    print(f"{timestamp()} Firestorm: {executable}", flush=True)

    snapshot = os.path.abspath(args.snapshot or time.strftime("leap-snapshot-%H%M%S.jpg"))
    # The viewer can't save the snapshot in a folder that doesn't exist, and its reply doesn't
    # say why it failed. So check the folder now.
    if not os.path.isdir(os.path.dirname(snapshot)):
        print(f"{timestamp()} The snapshot's folder doesn't exist: {os.path.dirname(snapshot)}",
              flush=True)
        return 1
    progress = os.path.join(tempfile.gettempdir(), f"leap-snapshot-{uuid.uuid4().hex}.log")
    open(progress, "w").close()
    env = dict(os.environ)
    env[PROGRESS_ENV] = progress
    env[OPTIONS_ENV] = json.dumps({"snapshot": snapshot, "width": args.width,
                                   "height": args.height, "depth": args.depth,
                                   "settle": args.settle, "timeout": args.timeout,
                                   "keep": args.keep})

    python = plugin_path(sys.executable)
    script = plugin_path(__file__)
    if " " in python + script:
        print(f"{timestamp()} Firestorm can't start a plugin from a path with spaces:"
              f" {python} {script}", flush=True)
        return 1
    # With a SLURL on its command line, Firestorm hands the SLURL to another Firestorm that's
    # already running, and quits. So turn that off.
    command = [executable, "--multiple", "--set", "SLURLPassToOtherInstance", "false",
               "--leap", f"{python} {script} --plugin"] + viewer_args
    process = subprocess.Popen(command, cwd=cwd, env=env)

    result = None
    position = 0
    started = time.monotonic()
    try:
        while result is None:
            with open(progress, "r", encoding="utf-8") as f:
                f.seek(position)
                for line in f.readlines():
                    if line.startswith(DONE):
                        result = int(line[len(DONE):])
                    else:
                        print(line, end="", flush=True)
                position = f.tell()
            if result is None and process.poll() is not None:
                print(f"{timestamp()} Firestorm quit before the test ended", flush=True)
                return 1
            # The plugin writes its first line as soon as it connects
            if position == 0 and time.monotonic() - started > PLUGIN_START_SECONDS:
                print(f"{timestamp()} Firestorm didn't start the plugin. Its log says why.",
                      flush=True)
                process.terminate()
                return 1
            time.sleep(0.2)
        if not args.keep:
            process.wait()
        return result
    finally:
        os.remove(progress)


# ----- LLSD: binary from the viewer, notation to the viewer -----

def parse_binary_llsd(data):
    pos = 0
    header = b"<? LLSD/Binary ?>\n"
    if data.startswith(header):
        pos = len(header)

    def take(n):
        nonlocal pos
        chunk = data[pos:pos + n]
        pos += n
        return chunk

    def u32():
        return struct.unpack(">I", take(4))[0]

    def value():
        t = chr(take(1)[0])
        if t == "!":
            return None
        if t == "1":
            return True
        if t == "0":
            return False
        if t == "i":
            return struct.unpack(">i", take(4))[0]
        if t == "r":
            return struct.unpack(">d", take(8))[0]
        if t == "u":
            return str(uuid.UUID(bytes=take(16)))
        if t in "slk":
            return take(u32()).decode("utf-8")
        if t == "b":
            return take(u32())
        if t == "d":
            return struct.unpack("<d", take(8))[0]
        if t == "[":
            items = [value() for _ in range(u32())]
            take(1)  # ']'
            return items
        if t == "{":
            result = {}
            for _ in range(u32()):
                key = value()
                result[key] = value()
            take(1)  # '}'
            return result
        raise ValueError(f"unknown binary LLSD type {t!r} at offset {pos - 1}")

    return value()


def to_notation(v):
    if v is None:
        return "!"
    if isinstance(v, bool):
        return "true" if v else "false"
    if isinstance(v, int):
        return f"i{v}"
    if isinstance(v, float):
        return f"r{v!r}"
    if isinstance(v, str):
        return "'" + v.replace("\\", "\\\\").replace("'", "\\'") + "'"
    if isinstance(v, (list, tuple)):
        return "[" + ",".join(to_notation(x) for x in v) + "]"
    return "{" + ",".join(f"{to_notation(str(k))}:{to_notation(x)}" for k, x in v.items()) + "}"


# ----- The plugin -----

class Leap:
    """A minimal LEAP client. It sends a request, and reads messages until the reply arrives."""

    def __init__(self):
        self.stdin = sys.stdin.buffer
        self.stdout = sys.stdout.buffer
        self.next_reqid = 1
        # The viewer's first message names our reply pump, and the pump of LEAP's own commands
        first = self.read()
        self.reply_pump = first["pump"]
        self.command_pump = first["data"]["command"]

    def read(self):
        length = b""
        while True:
            c = self.stdin.read(1)
            if not c:
                raise EOFError("Firestorm closed the connection")
            if c == b":":
                break
            length += c
        data = b""
        size = int(length)
        while len(data) < size:
            chunk = self.stdin.read(size - len(data))
            if not chunk:
                raise EOFError("Firestorm closed the connection")
            data += chunk
        return parse_binary_llsd(data)

    def send(self, pump, data):
        body = to_notation({"pump": pump, "data": data}).encode("utf-8")
        self.stdout.write(f"{len(body)}:".encode("ascii") + body)
        self.stdout.flush()

    def call(self, pump, op, **params):
        reqid = self.next_reqid
        self.next_reqid += 1
        self.send(pump, dict(params, op=op, reqid=reqid, reply=self.reply_pump))
        while True:
            message = self.read()
            data = message.get("data")
            if isinstance(data, dict) and data.get("reqid") == reqid:
                return data

    def post(self, pump, op, **params):
        """Sends a request that doesn't reply"""
        self.send(pump, dict(params, op=op))


def plugin():
    progress = open(os.environ[PROGRESS_ENV], "a", encoding="utf-8")
    options = json.loads(os.environ[OPTIONS_ENV])

    def log(text):
        progress.write(f"{timestamp()} {text}\n")
        progress.flush()

    def done(code):
        progress.write(f"{DONE}{code}\n")
        progress.flush()

    try:
        leap = Leap()
        result = run(leap, options, log)
        if not options["keep"]:
            log("Quitting Firestorm")
            leap.post("LLAppViewer", "requestQuit")
        done(result)
    except EOFError:
        log("Firestorm quit before the test ended")
        done(1)
    except Exception as e:
        log(f"Error: {e}")
        done(1)


def run(leap, options, log):
    # A request to a pump that doesn't exist gets no reply at all. So first ask LEAP whether this
    # Firestorm has the command.
    api = leap.call(leap.command_pump, "getAPI", api="LLStats")
    if "getLoadingCounts" not in [op.get("name") for op in api.get("ops") or []]:
        log("This Firestorm doesn't have the LEAP command getLoadingCounts")
        return 1

    # The viewer counts frames only while it shows the world, so the first frame means that the
    # login is complete
    log("Waiting for you to log in to Firestorm...")
    while True:
        counts = leap.call("LLStats", "getLoadingCounts")
        if counts["frame"] > 0:
            break
        time.sleep(0.5)
    log("Logged in")

    # Wait until nothing is pending and the number of objects stops growing, for a few seconds.
    # The number can also go up and down by itself, for example when a script rezzes temporary
    # objects. So we wait until it stops reaching new highs.
    log("Waiting for the scene to load...")
    start = time.monotonic()
    loaded_since = None
    most_objects = -1
    most_objects_since = start
    last_print = 0.0
    while True:
        counts = leap.call("LLStats", "getLoadingCounts")
        now = time.monotonic()
        if counts["objects"] > most_objects:
            most_objects = counts["objects"]
            most_objects_since = now
        loaded = (counts["textures_pending"] == 0 and counts["meshes"] == 0 and
                  counts["skins"] == 0)
        loaded_since = (loaded_since or now) if loaded else None
        if (loaded_since is not None and now - loaded_since >= options["settle"] and
                now - most_objects_since >= options["settle"]):
            break
        if now - start > options["timeout"]:
            log(f"The scene didn't load within {options['timeout']} seconds")
            return 1

        line = (f"Loading: textures_pending={counts['textures_pending']},"
                f" meshes={counts['meshes']}, skins={counts['skins']},"
                f" objects={counts['objects']} (textures_loading={counts['textures_loading']})")
        if loaded:
            line += " - waiting to be sure that nothing more is loading"
        if now - last_print >= 1.0:
            log(line)
            last_print = now
        time.sleep(0.25)

    # The scene finished loading before the wait that confirmed it
    seconds = int(max(loaded_since, most_objects_since) - start)
    log(f"The scene loaded in {seconds // 60}:{seconds % 60:02d}")

    # Without a width and a height, the image has the window's size
    size = {}
    if options["width"]:
        size["width"] = options["width"]
    if options["height"]:
        size["height"] = options["height"]

    log("Saving a snapshot...")
    reply = leap.call("LLViewerWindow", "saveSnapshot", filename=options["snapshot"],
                      showui=False, showhud=False, **size)
    if not reply.get("ok"):
        log(f"The snapshot failed: {reply}")
        return 1
    log(f"Snapshot: {options['snapshot']}")
    log(f"Vertical field of view: {math.degrees(reply['fov']):.1f} degrees")

    if options["depth"]:
        # A JPEG would change the depth values, so the depth image is a PNG
        depth_file = os.path.splitext(options["snapshot"])[0] + "-depth.png"
        depth_type = "DEPTH" if options["depth"] == 8 else "DEPTH24"
        log(f"Saving a {options['depth']}-bit depth image...")
        reply = leap.call("LLViewerWindow", "saveSnapshot", filename=depth_file,
                          type=depth_type, showui=False, showhud=False, **size)
        if not reply.get("ok"):
            log(f"The depth image failed: {reply}")
            return 1
        log(f"Depth image: {depth_file}")
    return 0


def main():
    if "--plugin" in sys.argv[1:]:
        plugin()
        return 0

    argv = sys.argv[1:]
    viewer_args = []
    if "--" in argv:
        split = argv.index("--")
        argv, viewer_args = argv[:split], argv[split + 1:]
    parser = argparse.ArgumentParser(
        description="Start Firestorm, wait until the scene has loaded, save a snapshot, and quit.",
        epilog='Everything after "--" goes to Firestorm\'s command line.')
    parser.add_argument("--viewer", required=True,
                        help="The viewer's executable, or its app bundle on a Mac")
    parser.add_argument("--cwd", help="The viewer's working folder (default: found by itself)")
    parser.add_argument("--snapshot",
                        help="The snapshot's path. The extension sets the format: .jpg, .png or"
                             " .bmp (default: leap-snapshot-<time>.jpg)")
    parser.add_argument("--width", type=int,
                        help="The snapshot's width in pixels (default: the window's width)")
    parser.add_argument("--height", type=int,
                        help="The snapshot's height in pixels (default: the window's height)")
    parser.add_argument("--depth", type=int, choices=[8, 24],
                        help="Also save a depth image with this many bits, as"
                             " <snapshot>-depth.png")
    parser.add_argument("--settle", type=float, default=3,
                        help="How many seconds to wait to be sure that nothing more is loading"
                             " (default: 3)")
    parser.add_argument("--timeout", type=float, default=600,
                        help="How many seconds to wait for the scene (default: 600)")
    parser.add_argument("--keep", action="store_true", help="Leave Firestorm running at the end")
    return launcher(parser.parse_args(argv), viewer_args)


if __name__ == "__main__":
    sys.exit(main())
