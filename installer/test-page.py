"""Run against build/site or live Pages. Only a synthetic serial peer receives commands."""
import argparse
import functools
import hashlib
import http.server
import os
import threading
from pathlib import Path

from playwright.sync_api import sync_playwright, expect
from serial_mock import PORT, Device


def suite(browser, url, revision):
    page = browser.new_page()
    errors = []
    page.on("pageerror", lambda e: errors.append(str(e)))
    page.goto(url)
    install = page.locator("#install")
    expect(install).to_be_enabled()  # actual desktop Web Serial capability, no access
    if revision:
        expect(install).to_have_attribute("data-revision", revision)
    for width in [320, 375, 660, 768, 1280]:
        page.set_viewport_size(dict(width=width, height=800))
        assert page.evaluate("document.documentElement.scrollWidth <= innerWidth")
    page.get_by_text("Back up both stores.").click()
    assert page.locator("#backup").get_attribute("open") is not None
    page.get_by_text("Inspect the build and verify downloads").click()
    page.locator("#verify").click()
    expect(page.locator("#result")).to_contain_text("All four sizes", timeout=90000)
    build = page.request.get(url + "build.json").json()
    images = build["images"]
    assert [p["offset"] for p in images] == [0, 0x8000, 0xe000, 0x10000]

    # Replace Web Serial before any Install click. No test API in deployed JS.
    if os.getenv("TAMA_GALLERY"):
        directory=Path(os.environ["TAMA_GALLERY"])
        directory.mkdir(exist_ok=True)
        def capture(name):
            page.screenshot(path=directory/(name+".png"),full_page=True)
        page.set_viewport_size(dict(width=1180,height=900))
        page.goto(url)
        capture("installer")
        page.locator("#art-mode").select_option("portraits")
        page.locator("details:has(#clean)").evaluate("e=>e.open=true")
        capture("choices")
        page.set_viewport_size(dict(width=375,height=830))
        assert page.evaluate("document.documentElement.scrollWidth <= innerWidth")
        capture("mobile")
        page.set_viewport_size(dict(width=1180,height=900))
    device = Device()
    page.expose_function("exchange", device.exchange)
    page.add_init_script(PORT)
    page.goto(url)
    dialog = page.locator("tama-install-dialog")
    risk = dialog.locator("#risk")
    next_step, confirm = dialog.locator("#next"), dialog.locator("#confirm")
    failed = dialog.get_by_text("Installation failed", exact=True)
    done = dialog.get_by_text("Installation verified", exact=True)

    def connect(fault="", full=False):
        page.evaluate("f => window.fault = f", fault)
        device.fault = fault
        device.events.clear()
        count = page.evaluate("window.requests")
        if full:
            page.locator("details:has(#clean)").evaluate("e=>e.open=true")
            page.locator("#clean").click()
        else:
            install.click()
        assert page.evaluate("window.requests") == count + 1
        if fault != "cancel":
            expect(dialog.locator("ew-dialog")).to_be_visible()
            assert dialog.evaluate("d => d instanceof customElements.get('ewt-install-dialog')")

    def choose(full):
        expect(risk.or_(failed)).to_be_visible(timeout=25000)
        assert not failed.count(), (dialog.locator('[role=alert]').inner_text(), device.errors)
        expect(next_step).to_be_disabled()
        risk.check()
        if full:
            next_step.click()
            expect(confirm).to_be_disabled()
            dialog.locator("#phrase").fill("erase")
            expect(confirm).to_be_disabled()
            if os.getenv("TAMA_GALLERY"):
                page.screenshot(path=directory/"confirm-clean.png")
            dialog.locator("#phrase").fill("ERASE")
        elif os.getenv("TAMA_GALLERY"):
            page.screenshot(path=directory/"confirm-update.png")
        assert device.events == []

    def close():
        dialog.get_by_role("button", name="Close", exact=True).click()
        expect(install).to_be_enabled()
        assert page.evaluate("window.closes === window.opens")
        assert not errors and not device.errors, (errors, device.errors)

    def error(message):
        expect(failed).to_be_visible(timeout=150000)
        expect(dialog.locator('[role=alert]')).to_contain_text(message)
        assert not done.count()
        close()
        print("PASS rejection:", message, flush=True)

    def success(full):
        original = bytes(device.flash)
        connect(full=full)
        choose(full)
        (confirm if full else next_step).click()
        expect(dialog.get_by_text("Writing Hybrid game", exact=False)).to_be_visible(timeout=90000)
        expect(done.or_(failed)).to_be_visible(timeout=150000)
        assert not failed.count(), dialog.locator('[role=alert]').inner_text()
        events = ["erase"] if full else []
        for op in ("write", "verify"):
            events.extend((op, p["offset"], p["size"]) for p in (images if full else images[3:]))
        assert device.events == events, device.events
        expected = bytearray(b"\xff"*len(original) if full else original)
        for p in (images if full else images[3:]):
            start, size = p["offset"], p["size"]
            data = device.flash[start:start+size]
            assert hashlib.sha256(data).hexdigest() == p["sha256"]
            padded = data.ljust((size+4095)//4096*4096, b"\xff")
            expected[start:start+len(padded)] = padded
        assert device.flash == expected
        close()
        print("PASS exact 16 MiB comparison, full erase =", full, flush=True)

    success(True)
    device.flash[0x9000:0xe000] = b"N"*0x5000
    device.flash[0x310000:] = b"S"*(len(device.flash)-0x310000)
    # Optional local artifacts exercise real upgrades and the Personal exclusion.
    # CI requires no previous firmware or private edition downloads.
    for key in ("TAMA_STANDARD_3","TAMA_STANDARD_4","TAMA_PERSONAL"):
        if not os.getenv(key):
            continue
        data=Path(os.environ[key]).read_bytes()
        original=bytes(device.flash)
        device.flash[65536:65536+len(data)]=data
        if key=="TAMA_PERSONAL":
            connect()
            choose(False)
            next_step.click()
            error("Unrecognized")
            assert device.events==[]
        else:
            success(False)
        print("PASS",key,hashlib.sha256(data).hexdigest(),flush=True)
        device.flash[:]=original
    for addr, message in [(0,"bootloader"),(0x8000,"partitions"),(0xe000,"OTA"),(0x10020,"Unrecognized")]:
        device.flash[addr] ^= 1
        connect()
        choose(False)
        next_step.click()
        error(message)
        assert device.events == []
        device.flash[addr] ^= 1
    connect("read")
    choose(False)
    next_step.click()
    error("Checking bootloader")
    assert device.events == []
    success(False)
    connect("cancel")
    expect(page.locator("#serial")).to_contain_text("No port selected")
    for fault, msg in [("busy", "Port in use"), ("chip", "Wrong chip"),
                       ("size", "16 MB"), ("secure", "Protected")]:
        connect(fault)
        error(msg)
        assert device.events == []

    connect(full=True)
    choose(True)
    dialog.get_by_role("button", name="Back").click()
    expect(risk).not_to_be_checked()
    close()
    assert device.events == []

    for pattern, interrupt in [("**/manifest.json", False), ("**/build.json", False),
                                ("**/*-TamaPoke.ino.bin", False), ("**/*.bin", True)]:
        page.route(pattern, lambda r: r.abort() if interrupt else r.fulfill(body=b"wrong"))
        connect(full=True)
        choose(True)
        confirm.click()
        error("fetch" if interrupt else "SHA-256")
        assert device.events == []
        page.unroute(pattern)

    connect("erase",full=True)
    choose(True)
    confirm.click()
    error("Erasing internal")
    assert device.events == ["erase"]

    intact=bytes(device.flash)
    connect("unplug")
    choose(False)
    next_step.click()
    error("Writing")
    assert len(device.events) == 1 and device.events[0][0] == "write"

    assert device.flash[:65536]==intact[:65536] and device.flash[device.end:]==intact[device.end:]
    connect()
    choose(False)
    next_step.click()
    error("Unrecognized")
    assert device.events==[]
    device.flash[:]=intact  # restore this simulated fixture only

    connect("tail")
    choose(False)
    next_step.click()
    error("Application sector readback mismatch")
    assert "erase" not in device.events

    connect("verify")
    choose(False)
    next_step.click()
    error("Flash readback mismatch")
    assert "erase" not in device.events
    success(False)  # retry on same page, new port and fresh consent

    for ua in [None, "Mozilla/5.0 (Linux; Android 13) Chrome/130 Mobile TikTok"]:
        other = browser.new_page(**({"user_agent": ua} if ua else {}))
        other.add_init_script("Object.defineProperty(navigator, 'serial', {value:undefined})")
        other.goto(url)
        expect(other.locator("#install")).to_be_disabled()
        expect(other.locator("#serial")).to_contain_text("Open this page in a supported Chrome or Edge")
        expect(other.locator("#art-connect")).to_be_disabled()
        expect(other.locator("#art-status")).to_contain_text("desktop Chrome or Edge")
        other.close()
    print("PASS browser and protocol suite", build["revision"], browser.version, flush=True)


class Quiet(http.server.SimpleHTTPRequestHandler):
    def log_message(self, *args):
        pass


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("--channel", default="chrome")
    parser.add_argument("--folder", default="site")
    parser.add_argument("--live", action="store_true")
    args = parser.parse_args()
    if args.live:
        url = "https://nommynomnom101.github.io/TamaPoke-nommys-edition/"
    else:
        server = http.server.ThreadingHTTPServer(("127.0.0.1", 0),
                    functools.partial(Quiet, directory="build"))
        threading.Thread(target=server.serve_forever, daemon=True).start()
        url = f"http://127.0.0.1:{server.server_port}/{args.folder}/"
    with sync_playwright() as pw:
        browser = pw.chromium.launch(channel=args.channel)
        suite(browser, url, os.getenv("GITHUB_SHA"))
        browser.close()
