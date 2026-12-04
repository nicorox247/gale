/**
 * wx-nowcaster: receive the board's readings and append them to this Sheet.
 *
 * Setup (once, by one person; see tools/README.md):
 *   1. In the team's Google Sheet: Extensions > Apps Script. Replace the
 *      editor's contents with this file and save.
 *   2. Deploy > New deployment > type "Web app".
 *      Execute as: Me.  Who has access: Anyone.
 *   3. Copy the Web app URL (ends in /exec). On the board, over USB:
 *        set url <that URL>
 *        reboot
 *
 * The URL is the only thing needed to add rows, so treat it like a password:
 * it is stored on the board, never in the repo.
 *
 * Each POST body is one JSON line from the board, e.g.
 *   {"device":"wx-node-01","fw":"abc1234","seq":42,"t":1765000000,...}
 * It becomes one row; the exact line is kept in the `raw` column, so nothing
 * is lost if the columns below change.
 */

const SHEET_NAME = 'readings';
const COLUMNS = ['received_at', 'device', 'fw', 'seq', 't', 'uptime_ms', 'ok',
                 'temp_c', 'rh_pct', 'p_hpa', 'gas_kohm', 'error', 'raw'];

function doPost(e) {
  const raw = e && e.postData ? e.postData.contents : '';
  let packet;
  try {
    packet = JSON.parse(raw);
  } catch (err) {
    return reply_({ ok: false, error: 'body is not JSON' });
  }
  if (typeof packet !== 'object' || packet === null || !('seq' in packet)) {
    return reply_({ ok: false, error: 'expected a packet with a seq field' });
  }

  const row = COLUMNS.map(function (column) {
    if (column === 'received_at') return new Date().toISOString();
    if (column === 'raw') return raw;
    return column in packet ? packet[column] : '';
  });

  // Serialize writers so rows never interleave (e.g. a burst of re-sent readings).
  const lock = LockService.getScriptLock();
  lock.waitLock(10000);
  try {
    readingsSheet_().appendRow(row);
  } finally {
    lock.releaseLock();
  }
  return reply_({ ok: true });
}

/** Opening the URL in a browser shows the row count and the latest row. */
function doGet() {
  const sheet = readingsSheet_();
  const last = sheet.getLastRow();
  const latest = last > 1 ? sheet.getRange(last, 1, 1, COLUMNS.length).getValues()[0] : null;
  return reply_({ rows: Math.max(0, last - 1), columns: COLUMNS, latest: latest });
}

function readingsSheet_() {
  const book = SpreadsheetApp.getActiveSpreadsheet();
  const sheet = book.getSheetByName(SHEET_NAME) || book.insertSheet(SHEET_NAME);
  if (sheet.getLastRow() === 0) {
    sheet.appendRow(COLUMNS);
    sheet.setFrozenRows(1);
  }
  return sheet;
}

function reply_(object) {
  return ContentService.createTextOutput(JSON.stringify(object))
      .setMimeType(ContentService.MimeType.JSON);
}
