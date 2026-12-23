'use client';
// Step 5: transmit and safety. B-ICAT's transmit switches, then every setting that makes an app transmit by itself,
// per app with one warning line. With tx=0 those are shown read-only at their start (off) values, and the writers
// write them so (cfgwrite valueOf: schema tx_gate).
import type { W } from './store';
import { stepOf } from './store';
import Field from './Field';

const WARN: Record<string, string> = {
  'FRNK.CFG': 'FRANKEN-Verter transmit is beta: test into a dummy load first. It refuses until the call sign and DMR ID are your own.',
  'BEAST.CFG': 'BillyBEAST beacons, answers queries, digipeats and gates to the air by itself when these are on.',
  'BBIT.CFG': 'B-BIT 2 repeats CQ, runs scripts and sends its ID by itself when these are on.',
};
const AUTO_WARN = 'The automation answers, calls CQ and finishes QSOs by itself in semi or full auto.';

export default function Step5Transmit({ w }: { w: W }) {
  const { schema } = w;
  if (!schema) return null;
  const txOn = w.get('BICAT.CFG', 'tx') === '1';
  const bicat = schema.files['BICAT.CFG'].keys.filter(k => stepOf(k) === 5);
  const apps = w.cfgFiles.filter(f => f !== 'BICAT.CFG' && schema.files[f].keys.some(k => stepOf(k) === 5));
  return (
    <section className="card-glass p-5">
      <h3 className="text-lg font-bold">5. Transmit and safety</h3>
      <p className="text-white/60 text-sm mt-1">Everything here starts off. Leave transmit off until receive works; test
        into a dummy load. You are responsible for operating within your licence.</p>
      {bicat.map(k => <Field key={k.key} w={w} f="BICAT.CFG" k={k} />)}
      {apps.map(f => (
        <div key={f} className={`mt-5 ${txOn ? '' : 'opacity-50'}`}>
          <p className="font-semibold">{schema.files[f].title} <span className="text-white/40 text-xs">{f}</span></p>
          <p className="text-xs text-amber-300">{WARN[f] ?? AUTO_WARN}{txOn ? '' : ' Needs "Apps may transmit": off until then.'}</p>
          {schema.files[f].keys.filter(k => stepOf(k) === 5).map(k => <Field key={k.key} w={w} f={f} k={k} ro={!txOn}
            note={txOn ? undefined : 'Off: "Apps may transmit" (above) is off, so this is written at its start value.'} />)}
        </div>
      ))}
    </section>
  );
}
