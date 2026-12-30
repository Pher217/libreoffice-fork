"""Headed regression check: a program that closes or quits over URP must neither crash nor freeze the office (macOS), and a closed document takes its page along.

project#485. Such a call runs on a worker thread, while macOS views and the browser of the
sidebar belong to the main thread. Unfixed, quitting crashed every time in
WebViewPanel::cleanupPersistentBrowser(). A second fault showed only now and then: the main
loop went to sleep with the quit event still waiting, until the next key or mouse event.

  close  close(True) on the only document: no page may be left. Then terminate()
  one    two documents, close(True) on the first: exactly one page goes. Then terminate()
  early  a second document, close(True) at once, while its browser starts: exactly one page is
         left. Then terminate()
  quit   terminate() with the document open

Needs a headed macOS build that is signed (an unsigned one has no browser in the sidebar).
Do not touch mouse and keyboard while it runs, they end a freeze. Run it with the bundle's
python (no -I, or `import uno` fails):

  APP=<signed copy>/OfficeLabs.app
  $APP/Contents/Resources/python officelabs/qa/headed/urp_close_quit.py $APP close 20
  $APP/Contents/Resources/python officelabs/qa/headed/urp_close_quit.py $APP quit 20

It starts one office after the other, each with a throwaway profile and pipe. The pages are
counted at the debug port of the browser, 19422 on this computer only.
Exit 0 = each office lost the right pages and ended by itself with exit code 0; 1 = one did not.
"""

import json
import os
import shutil
import subprocess
import sys
import tempfile
import threading
import time
import urllib.request

import uno
from com.sun.star.beans import PropertyValue
from com.sun.star.uno import Exception as UnoException

APP, MODE, RUNS = sys.argv[1], sys.argv[2], int(sys.argv[3])
if MODE not in ("close", "one", "early", "quit"):
    sys.exit(__doc__)
PORT = 19422


def connect(pipe):
    local = uno.getComponentContext()
    resolver = local.ServiceManager.createInstanceWithContext("com.sun.star.bridge.UnoUrlResolver", local)
    for _ in range(1200):
        try:
            context = resolver.resolve(f"uno:pipe,name={pipe};urp;StarOffice.ComponentContext")
            desktop = context.ServiceManager.createInstanceWithContext("com.sun.star.frame.Desktop", context)
            if desktop.getCurrentComponent():
                return desktop
        except UnoException:
            pass
        time.sleep(0.05)
    raise RuntimeError("the office did not answer")


def pages():
    try:
        with urllib.request.urlopen(f"http://127.0.0.1:{PORT}/json/list", timeout=3) as answer:
            return sum(1 for target in json.load(answer) if target["type"] == "page")
    except OSError:
        return 0  # the browser has not started yet


def wait_for_pages(count, seconds):
    end = time.time() + seconds
    while pages() != count:
        if time.time() > end:
            raise RuntimeError(f"{pages()} pages instead of {count}")
        time.sleep(0.1)


def quit_office(desktop):
    try:
        desktop.setPropertyValue("SuspendQuickstartVeto", True)
        desktop.terminate()
    except UnoException:
        pass  # the office is gone before it has answered


def second_document(desktop):
    on_main_thread = PropertyValue()
    on_main_thread.Name, on_main_thread.Value = "OnMainThread", True
    return desktop.loadComponentFromURL("private:factory/swriter", "_blank", 0, (on_main_thread,))


def close_documents(desktop):
    first = desktop.getCurrentComponent()
    wait_for_pages(1, 25)
    time.sleep(2)
    if MODE == "quit":
        return
    if MODE == "early":
        second_document(desktop).close(True)
        time.sleep(4)
    elif MODE == "one":
        second_document(desktop)
        wait_for_pages(2, 25)
        time.sleep(2)
        first.close(True)
    else:
        first.close(True)
    left = 0 if MODE == "close" else 1
    wait_for_pages(left, 10)
    time.sleep(2)
    wait_for_pages(left, 0)


def run(number):
    profile = tempfile.mkdtemp(prefix="ol-urp-quit.")
    pipe = f"olurpquit{os.getpid()}n{number}"
    office = subprocess.Popen(
        [os.path.join(APP, "Contents/MacOS/soffice"), "--norestore", "--nologo", "--nofirststartwizard", "--writer",
         f"-env:UserInstallation=file://{profile}", f"--accept=pipe,name={pipe};urp;"],
        env={**os.environ, "OFFICELABS_CEF_DEBUG_PORT": str(PORT)},
        stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    try:
        desktop = connect(pipe)
        close_documents(desktop)
        threading.Thread(target=quit_office, args=(desktop,), daemon=True).start()
        return office.wait(15)
    except subprocess.TimeoutExpired:
        return "freeze"
    except (UnoException, RuntimeError) as e:
        time.sleep(1)
        return f"{type(e).__name__} {str(e)[:60]}, exit code {office.poll()}"
    finally:
        if office.poll() is None:
            office.kill()
            office.wait()
        shutil.rmtree(profile, ignore_errors=True)


results = [run(i) for i in range(RUNS)]
print(MODE, {str(r): results.count(r) for r in results}, flush=True)
os._exit(0 if set(results) == {0} else 1)
