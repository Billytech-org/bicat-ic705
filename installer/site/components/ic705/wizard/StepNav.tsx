'use client';
// The step list (left, or on top on a phone) and Back / Next. Next is off while the step has a problem, and says which.
import type { W } from './store';
import { STEPS } from './store';

export function StepList({ w }: { w: W }) {
  const open = (i: number) => STEPS.slice(0, i).every((_, j) => !w.blocker(j));
  return (
    <ol className="space-y-1 text-sm" data-testid="steps">
      {STEPS.map((s, i) => (
        <li key={s}>
          <button disabled={!open(i)} onClick={() => w.setStep(i)} data-testid={`step-${i}`} aria-current={i === w.step ? 'step' : undefined}
            className={`w-full text-left rounded px-2 py-1 ${i === w.step ? 'bg-accent/15 text-accent' : 'text-white/60 hover:text-white'} disabled:opacity-40`}>
            {i}. {s}
          </button>
        </li>
      ))}
    </ol>
  );
}

export function BackNext({ w }: { w: W }) {
  const why = w.blocker(w.step);
  return (
    <div className="mt-4 flex items-center gap-3">
      <button disabled={w.step === 0} onClick={() => w.setStep(w.step - 1)} data-testid="back"
        className="rounded-lg border border-white/20 px-4 py-2 disabled:opacity-40">Back</button>
      {w.step < STEPS.length - 1 && (
        <button disabled={!!why} onClick={() => w.setStep(w.step + 1)} data-testid="next"
          className="rounded-lg bg-accent px-4 py-2 font-semibold text-ink disabled:opacity-40">Next: {STEPS[w.step + 1]}</button>
      )}
      {why && <span className="text-sm text-amber-300" data-testid="why">{why}</span>}
    </div>
  );
}
