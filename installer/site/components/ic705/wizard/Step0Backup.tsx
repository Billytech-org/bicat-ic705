'use client';
// Step 0: three backups, each done or knowingly skipped. Flashing (step 2) and the firmware on the card need this step.
import type { W, Backup } from './store';

const ITEMS: [Backup, string, JSX.Element][] = [
  ['bkapp', "BACKUP app: Icom's settings memory", <>With B-ICAT already on the radio: MENU › HOMEBREW › UTILITIES › BACKUP. It
    copies the radio's flash (16 MiB) and Icom's settings EEPROM (256 KiB) to <code>IC-705\BACKUP\</code>; copy that
    folder to your computer. It is a
    read-only copy for now: nothing restores it yet. On a first install there is no BACKUP app yet: skip this one.</>],
  ['icomset', "Icom's own settings backup", <>MENU › SET › SD Card › Save Setting, then copy the <code>IC-705\Setting</code>{' '}
    folder off the card. Icom's updater offers the same during the update: say YES there too.</>],
  ['flash', 'Full recovery: a flash read with a clip', <>Read the radio's flash chip with an SOIC-8 clip and a programmer,
    twice, and check the two reads are identical. It is the only backup that brings back a radio that no longer starts.
    What happened when one did: <a href="/ham/icom/ic705/journey/14-the-radio-black-screen/" className="text-accent underline"
    target="_blank">the radio black screen</a>.</>],
];

export default function Step0Backup({ w }: { w: W }) {
  return (
    <section className="card-glass p-5">
      <h3 className="text-lg font-bold">0. Back up first</h3>
      <p className="text-white/60 text-sm mt-1">Tick each one when it is done, or skip it knowingly. Next waits until
        every line has an answer.</p>
      {ITEMS.map(([id, title, text]) => (
        <div key={id} className="mt-4 rounded-lg border border-white/10 p-3 text-sm">
          <b>{title}</b>
          <p className="text-white/60 mt-1">{text}</p>
          <div className="mt-2 flex gap-4">
            <label className="flex gap-2 items-center"><input type="radio" name={`bk-${id}`} data-testid={`bk-${id}-done`}
              checked={w.backup[id] === 'done'} onChange={() => w.setBackup(b => ({ ...b, [id]: 'done' }))} />Done</label>
            <label className="flex gap-2 items-center text-amber-200"><input type="radio" name={`bk-${id}`} data-testid={`bk-${id}-skip`}
              checked={w.backup[id] === 'skip'} onChange={() => w.setBackup(b => ({ ...b, [id]: 'skip' }))} />I skip this and accept the risk</label>
          </div>
        </div>
      ))}
    </section>
  );
}
