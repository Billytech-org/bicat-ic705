'use client';
// IC-705 B-ICAT setup wizard: back up, patch your own Icom file in this browser, check it can't boot-loop, set up
// your station and every app setting, build the SD card.
// Data: public/ic705-release/ (made by the IC705 repo's tools/mksite_ic705.py). The patcher, the boot-loop check and
// the worker are B-ICAT's own (bicatpatch.js, bootcheck.js, patch-worker.js). Nothing is uploaded anywhere.
// The parts live in components/ic705/wizard/: store.ts (state), one file per step, card.ts (SD card / zip),
// cfgwrite.ts (the settings files, the twin of the IC705 repo's tools/cfgwrite.py).
// Rollback: releases.json lists the previous releases mksite kept; ?release=NAME opens one of them (a full page load,
// so nothing of the current release's wizard state carries over). It is offered only as a small secondary link.
import { useEffect, useRef } from 'react';
import { useWizard } from './wizard/store';
import { AprsSymbols } from './wizard/Field';
import { BackNext, StepList } from './wizard/StepNav';
import LoadSetup from './wizard/LoadSetup';
import Step0Backup from './wizard/Step0Backup';
import Step1File from './wizard/Step1File';
import Step2Flash from './wizard/Step2Flash';
import Step3Station from './wizard/Step3Station';
import Step4Apps from './wizard/Step4Apps';
import Step5Transmit from './wizard/Step5Transmit';
import Step6Settings from './wizard/Step6Settings';
import Step7Write from './wizard/Step7Write';

const INSTALL = '/ham/icom/ic705/install/';
const STEP_VIEWS = [Step0Backup, Step1File, Step2Flash, Step3Station, Step4Apps, Step5Transmit, Step6Settings, Step7Write];

export default function Installer() {
  const w = useWizard();
  const { rel } = w;
  const View = STEP_VIEWS[w.step];
  // a new step: scroll to it and move the keyboard focus to its heading (not on the first load)
  const view = useRef<HTMLDivElement>(null), shown = useRef(w.step);
  useEffect(() => {
    if (shown.current === w.step) return;
    shown.current = w.step;
    const h = view.current?.querySelector('h3') as HTMLElement | null;
    view.current?.scrollIntoView({ block: 'start' });
    if (h) { h.tabIndex = -1; h.focus({ preventScroll: true }); }
  }, [w.step]);
  if (w.loadErr) return <div className="card-glass p-5 text-red-300">The installer could not load its release data: {w.loadErr}</div>;
  if (!rel) return <div className="card-glass p-5 text-white/60">Loading the release ...</div>;

  return (
    <div className="space-y-8">
      <div className="rounded-xl border border-amber-300/50 bg-amber-300/10 p-4 text-amber-100" data-testid="beta">
        <b>Beta: live code.</b> B-ICAT is operational on a real IC-705, with some minor bugs in the apps
        (known problems and reports: <a href="https://github.com/Billytech-org/bicat-ic705/issues">GitHub</a>). Every
        B-ICAT firmware this page offers has passed the random-RAM boot gate, and every one carries the A/B boot key.
        Back up first (step 0).
      </div>
      {w.isPrev ? (
        <div className="rounded-xl border border-amber-300/50 bg-amber-300/10 p-4 text-amber-100 text-sm" data-testid="prevon">
          <b>Previous release {rel.release}.</b> It is kept so you can go back to it. The current release is{' '}
          {w.currentRel}: use this one only if the current one gives you trouble.{' '}
          <a href={INSTALL} className="text-accent underline">Back to the current release</a>
        </div>
      ) : (w.index?.previous?.length ?? 0) > 0 && (
        <p className="text-xs text-white/40" data-testid="prevrel">
          Previous release, kept for rollback:{' '}
          {w.index!.previous!.map((p, i) => <span key={p.release}>{i > 0 && ', '}<a href={`${INSTALL}?release=${encodeURIComponent(p.release)}`}
            className="underline hover:text-white">{p.release}</a>{p.made ? ` (${p.made})` : ''}</span>)}.
          Use it only if the current release gives you trouble.
        </p>
      )}
      {rel.hold && (
        <div className="rounded-xl border border-red-400/50 bg-red-500/10 p-4 text-red-200">
          <b>Hold on release {rel.release}.</b> Build files to look at them, not to install them.
          <label className="mt-3 flex gap-2 items-start text-sm text-red-100">
            <input type="checkbox" checked={w.holdOK} onChange={e => w.setHoldOK(e.target.checked)} className="mt-1" />
            <span>I understand. I'm testing, and I have a full flash backup of my radio and a way to write it back.</span>
          </label>
        </div>
      )}

      {/* what goes where */}
      <section className="grid sm:grid-cols-2 gap-3 text-sm" data-testid="where">
        <div className="rounded-xl border border-amber-300/40 bg-amber-300/5 p-4">
          <b className="text-amber-200">Flashed into the radio: one file</b>
          <p className="text-white/70 mt-1">
            The patched firmware (<code>IC-705\705EBICT.dat</code> or similar): Icom's 1.40 or 1.41 + the B-ICAT runtime + the A/B
            boot key. Icom's own updater writes it to flash (MENU › SET › SD Card › Firmware Update). This is the only
            step that changes the radio, and you can skip it.
          </p>
        </div>
        <div className="rounded-xl border border-accent/40 bg-accent/5 p-4">
          <b className="text-accent">Copied to the SD card: everything else</b>
          <p className="text-white/70 mt-1">
            The apps and their data and settings, in <code>IC-705\Apps\</code>. Nothing there is flashed: B-ICAT loads an
            app from the card when you start it from HOMEBREW. Take the file off the card and the app is gone.
          </p>
        </div>
      </section>

      <LoadSetup w={w} />
      <AprsSymbols />
      <div className="grid md:grid-cols-[13rem_1fr] gap-6">
        <nav><StepList w={w} /></nav>
        <div ref={view} className="scroll-mt-4">
          <View w={w} />
          <BackNext w={w} />
        </div>
      </div>
    </div>
  );
}
