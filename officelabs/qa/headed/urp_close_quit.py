"""Headed regression check: a program that closes or quits over URP must neither crash nor freeze the office (macOS).

project#485. Such a call runs on a worker thread, while macOS views and the browser of the
sidebar belong to the main thread. Unfixed, quitting crashed every time in
WebViewPanel::cleanupPersistentBrowser(). A second fault showed only now and then: the main
loop went to sleep with the quit event still waiting, until the next key or mouse event.

  close  close(True) on the only document, then terminate()
  quit   terminate() with the document open

Needs a headed macOS build that is signed (an unsigned one has no browser in the sidebar).
Do not touch mouse and keyboard while it runs, they end a freeze. Run it with the bundle's
python (no -I, or `import uno` fails):

  APP=<signed copy>/OfficeLabs.app
  $APP/Contents/Resources/python officelabs/qa/headed/urp_close_quit.py $APP close 20
  $APP/Contents/Resources/python officelabs/qa/headed/urp_close_quit.py $APP quit 20

It starts one office after the other, each with a throwaway profile and pipe.
Exit 0 = each office ended by itself with exit code 0; 1 = one did not.
"""

import os
import shutil
import subprocess
import sys
import tempfile
import threading
import time

import uno
from com.sun.star.uno import Exception as UnoException

APP, MODE, RUNS = sys.argv[1], sys.argv[2], int(sys.argv[3])
if MODE not in ("close", "quit"):
    sys.exit(__doc__)


def connect(pipe):
    local = uno.getComponentContext()
    resolver = local.ServiceManager.createInstanceWithContext("com.sun.star.bridge.UnoUrlResolver", local)
    for _ in range(240):
        try:
            context = resolver.resolve(f"uno:pipe,name={pipe};urp;StarOffice.ComponentContext")
            desktop = context.ServiceManager.createInstanceWithContext("com.sun.star.frame.Desktop", context)
            if desktop.getCurrentComponent():
                return desktop
        except UnoException:
            pass
        time.sleep(0.25)
    raise RuntimeError("the office did not answer")


def renderers(pid):
    lines = subprocess.run(["ps", "-axo", "ppid=,command="], capture_output=True, text=True).stdout.splitlines()
    return sum(1 for line in lines if line.split()[0] == str(pid) and "--type=renderer" in line)


def quit_office(desktop):
    try:
        desktop.setPropertyValue("SuspendQuickstartVeto", True)
        desktop.terminate()
    except UnoException:
        pass  # the office is gone before it has answered


def run(number):
    profile = tempfile.mkdtemp(prefix="ol-urp-quit.")
    pipe = f"olurpquit{os.getpid()}n{number}"
    office = subprocess.Popen(
        [os.path.join(APP, "Contents/MacOS/soffice"), "--norestore", "--nologo", "--nofirststartwizard", "--writer",
         f"-env:UserInstallation=file://{profile}", f"--accept=pipe,name={pipe};urp;"],
        stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    try:
        desktop = connect(pipe)
        end = time.time() + 25
        while not renderers(office.pid):
            if time.time() > end:
                return "no browser in the sidebar"
            time.sleep(0.25)
        time.sleep(2)
        if MODE == "close":
            desktop.getCurrentComponent().close(True)
            time.sleep(2)
        threading.Thread(target=quit_office, args=(desktop,), daemon=True).start()
        return office.wait(15)
    except subprocess.TimeoutExpired:
        return "freeze"
    except (UnoException, RuntimeError) as e:
        return f"{type(e).__name__}, exit code {office.poll()}"
    finally:
        if office.poll() is None:
            office.kill()
            office.wait()
        shutil.rmtree(profile, ignore_errors=True)


results = [run(i) for i in range(RUNS)]
print(MODE, {str(r): results.count(r) for r in results}, flush=True)
os._exit(0 if set(results) == {0} else 1)
