'use client';
// Step 0: three backups. Next needs an answer on every line (a skip counts, for an SD card without firmware).
// Building the firmware file (step 2) and putting it on the card need more (logic.ts fwBackupBlock): the BACKUP app done
// or "first install", Icom's own settings backup done (always possible), the clip read done or knowingly skipped.
import type { W, Backup } from './store';

const SD_ONLY = "Skip: I'm only making an SD card, no firmware";
const ITEMS: [Backup, string, JSX.Element, [string, string, boolean][]][] = [
  ['bkapp', "BACKUP app: the radio's flash and Icom's settings memory", <>With B-ICAT already on the radio: MENU › HOMEBREW ›
    UTILITIES › BACKUP. It copies the radio's flash (16 MiB) and Icom's settings EEPROM (256 KiB) to{' '}
    <code>IC-705\BACKUP\</code>; copy that folder to your computer. It is a read-only copy for now: nothing restores it
    yet.</>,
    [['done', 'Done', false], ['first', "First install: B-ICAT isn't on the radio yet, so there is no BACKUP app", false], ['skip', SD_ONLY, true]]],
  ['icomset', "Icom's own settings backup", <>MENU › SET › SD Card › Save Setting, then copy the <code>IC-705\Setting</code>{' '}
    folder off the card. Every IC-705 can do this. Icom's updater offers the same during the update: say YES there too.</>,
    [['done', 'Done', false], ['skip', SD_ONLY, true]]],
  ['flash', 'Full recovery: a flash read with a clip', <>Read the radio's flash chip with an SOIC-8 clip and a programmer,
    twice, and check the two reads are identical. It is the only backup that brings back a radio that no longer starts.
    What happened when one did: <a href="/ham/icom/ic705/journey/14-the-radio-black-screen/" className="text-accent underline"
    target="_blank">the radio black screen</a>.</>,
    [['done', 'Done', false], ['skip', 'I have no clip and programmer, and accept the risk', true]]],
];

export default function Step0Backup({ w }: { w: W }) {
  const sdOnly = w.backup.bkapp === 'skip' || w.backup.icomset === 'skip';
  return (
    <section className="card-glass p-5">
      <h3 className="text-lg font-bold">0. Back up first</h3>
      <p className="text-white/60 text-sm mt-1">Answer every line. To build the firmware file in step 2, the first two
        need Done (or &quot;first install&quot; for the BACKUP app). The clip read is the only way back from a radio that
        no longer starts; without it you accept that risk.</p>
      {ITEMS.map(([id, title, text, opts]) => (
        <div key={id} className="mt-4 rounded-lg border border-white/10 p-3 text-sm">
          <b>{title}</b>
          <p className="text-white/60 mt-1">{text}</p>
          <div className="mt-2 flex gap-x-4 gap-y-1 flex-wrap">
            {opts.map(([v, label, warn]) => (
              <label key={v} className={`flex gap-2 items-center ${warn ? 'text-amber-200' : ''}`}>
                <input type="radio" name={`bk-${id}`} data-testid={`bk-${id}-${v}`} checked={w.backup[id] === v}
                  onChange={() => w.setBackup(b => ({ ...b, [id]: v as typeof b[typeof id] }))} />{label}</label>
            ))}
          </div>
        </div>
      ))}
      {sdOnly && <p className="mt-3 text-sm text-amber-300" data-testid="sdonly">With a skip on the first two lines, step 2
        won't build the firmware file. You can still make the SD card.</p>}
    </section>
  );
}
