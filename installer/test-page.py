"""Browser tests of the generated site. Never request device access."""
import functools
import http.server
import threading
from playwright.sync_api import sync_playwright, expect

handler = functools.partial(http.server.SimpleHTTPRequestHandler, directory="build")
server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), handler)
threading.Thread(target=server.serve_forever, daemon=True).start()
with sync_playwright() as pw:
    browser = pw.chromium.launch(channel="chrome")
    page = browser.new_page()
    errors = []
    page.on("pageerror", lambda e: errors.append(str(e)))
    page.goto(f"http://127.0.0.1:{server.server_port}/site/?install=1")
    page.wait_for_function("!!customElements.get('esp-web-install-button')")
    assert page.locator("esp-web-install-button").count() == 0
    assert page.locator(".paths button:disabled").count() == 2
    page.get_by_text("Inspect the build and verify downloads").click()
    page.locator("#verify").click()
    expect(page.locator("#result")).to_contain_text("All four sizes")
    page.route("**/*.bin", lambda r: r.fulfill(body=b"wrong"))
    page.locator("#verify").click()
    expect(page.locator("#result")).to_contain_text("failed")
    page.get_by_text("Back up both stores.").click()
    assert page.locator("#backup").get_attribute("open") is not None
    for width in [320, 375, 660, 768, 1280]:
        page.set_viewport_size(dict(width=width, height=800))
        assert page.evaluate("document.documentElement.scrollWidth <= innerWidth")
    # Exercise the actual acceptance component and dialog with a fake port.
    page.evaluate("""() => {
      Object.defineProperty(navigator, "serial", {value: {requestPort:async () =>
        ({open:async()=>{},close:async()=>{},readable:{},writable:{}})}});
      document.body.append(document.querySelector('#fresh').content.cloneNode(true));
    }""")
    page.locator('button[slot="activate"]').click()
    dialog = page.locator("ewt-install-dialog")
    dialog.get_by_text("Install TamaPoke nommys edition", exact=False).first.click()
    expect(dialog).to_have_attribute("state", "INSTALL")
    assert dialog.locator("ew-checkbox").count() == 0
    assert not errors, errors
    browser.close()
server.shutdown()
