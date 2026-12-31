// Bookend for Libby: watches for a borrowed book's loan ticket (an .acsm file) being
// downloaded, grabs its bytes itself, and hands them to the Bookend service running on
// this same laptop (desktop/bookend_service.py), which fulfils the loan and sends the
// resulting book straight to the Kobo over the local network. No file to find in
// Downloads, no app to open by hand.
//
// NOTE: this has not been tried against the real Libby site yet -- it was written from
// how ACSM loan tickets work in general (a small XML file, historically served with the
// application/vnd.adobe.adept+xml content type, named *.acsm), not from a captured
// Libby download. If a borrow doesn't trigger it, open about:debugging, inspect this
// extension's console, and check what the real download's .url/.filename/.mime actually
// looked like -- looksLikeAcsm() below is the only place that would need adjusting.

const SERVICE_URL = "http://127.0.0.1:8765/fulfill";
const handledDownloadIds = new Set();

function looksLikeAcsm(item) {
  const url = (item.url || "").toLowerCase();
  const filename = (item.filename || "").toLowerCase();
  const mime = (item.mime || "").toLowerCase();
  return url.includes(".acsm") || filename.endsWith(".acsm") || mime.includes("adept+xml");
}

function notify(message) {
  browser.notifications.create({
    type: "basic",
    title: "Bookend",
    message: message,
  });
}

async function sendToBookend(url) {
  try {
    notify("Got your book! Sending it to your Kobo...");

    const ticketResp = await fetch(url, { credentials: "include" });
    if (!ticketResp.ok) {
      throw new Error("couldn't re-download the loan ticket (HTTP " + ticketResp.status + ")");
    }
    const ticketBytes = await ticketResp.blob();

    const serviceResp = await fetch(SERVICE_URL, { method: "POST", body: ticketBytes });
    if (!serviceResp.ok) {
      throw new Error("Bookend isn't responding on this computer");
    }
    // Bookend itself notifies once the book has actually been sent; this extension's
    // job ends at handing the ticket off.
  } catch (err) {
    notify("Couldn't send the book (" + err.message + "). Ask a grown-up to check Bookend.");
  }
}

function maybeHandle(item) {
  if (!item || !looksLikeAcsm(item) || handledDownloadIds.has(item.id)) {
    return;
  }
  handledDownloadIds.add(item.id);
  // Best-effort: keep the raw .acsm file from also cluttering Downloads. If it has
  // already finished downloading by the time we get here, this just does nothing.
  browser.downloads.cancel(item.id).catch(() => {});
  sendToBookend(item.url);
}

browser.downloads.onCreated.addListener(maybeHandle);

// Some sites only reveal the real filename/MIME type once headers arrive, after
// onCreated already fired -- catch those here too.
browser.downloads.onChanged.addListener((delta) => {
  if (!delta.filename && !delta.mime && !delta.state) return;
  browser.downloads.search({ id: delta.id }).then((items) => maybeHandle(items[0]));
});
